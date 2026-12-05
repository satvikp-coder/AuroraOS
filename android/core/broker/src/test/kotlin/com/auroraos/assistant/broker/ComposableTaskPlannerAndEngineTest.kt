package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AppCapability
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.ScreenContext
import com.auroraos.assistant.model.TaskState
import com.auroraos.assistant.model.UserGoal
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ComposableTaskPlannerAndEngineTest {
    private val registry =
        AppDiscoveryRegistry(
            listOf(
                AppCapability("com.grofers.customerapp", "Blinkit", isLaunchable = true),
                AppCapability("com.google.android.youtube", "YouTube", isLaunchable = true),
                AppCapability("com.google.android.apps.maps", "Maps", isLaunchable = true),
                AppCapability("com.android.chrome", "Chrome", isLaunchable = true),
                AppCapability("com.whatsapp", "WhatsApp", isLaunchable = true),
            ),
        )

    @Test
    fun `understands shopping, search, navigation, and communication intents accurately`() {
        val planner = ComposableTaskPlanner(registry)

        val shop = planner.understand("Open Blinkit and order Maggi")
        assertEquals(UserGoal.SHOPPING, shop.goal)
        assertEquals("Blinkit", shop.targetApp)
        assertEquals("Maggi", shop.targetEntity)
        assertTrue(shop.requiresConfirmation)

        val yt = planner.understand("Open YouTube and search for AuroraOS")
        assertEquals(UserGoal.SEARCH, yt.goal)
        assertEquals("YouTube", yt.targetApp)
        assertEquals("AuroraOS", yt.targetEntity)

        val maps = planner.understand("Open Maps and navigate to the airport")
        assertEquals(UserGoal.NAVIGATE, maps.goal)
        assertEquals("Maps", maps.targetApp)
        assertEquals("airport", maps.targetEntity)

        val chrome = planner.understand("Open Chrome and search for the best laptops")
        assertEquals(UserGoal.SEARCH, chrome.goal)
        assertEquals("Chrome", chrome.targetApp)
        assertEquals("the best laptops", chrome.targetEntity)

        val wa = planner.understand("Open WhatsApp and message Rahul that I am coming")
        assertEquals(UserGoal.COMMUNICATE, wa.goal)
        assertEquals("WhatsApp", wa.targetApp)
        assertTrue(wa.requiresConfirmation)
    }

    @Test
    fun `engine never marks shopping task completed merely because app launched`() =
        runTest {
            val planner = ComposableTaskPlanner(registry)
            val observer =
                object : ScreenObserver {
                    override val isAccessibilityEnabled: Boolean = false

                    override fun currentScreen(): ScreenContext? = null

                    override fun clickByLabel(label: String): Boolean = false

                    override fun inputText(
                        hintOrLabel: String,
                        text: String,
                    ): Boolean = false

                    override fun scrollForward(): Boolean = false
                }
            val handoffExecutor =
                object : ToolExecutor {
                    override suspend fun execute(call: com.auroraos.assistant.model.ToolCall) =
                        com.auroraos.assistant.model.ToolResult(
                            callId = call.id,
                            toolName = call.toolName,
                            success = true,
                            verified = true,
                            message = "Application launch handed off",
                            outcome = com.auroraos.assistant.model.ExecutionOutcome.HANDED_OFF,
                        )
                }
            val engine = TaskExecutionEngine(planner, ActionBroker(handoffExecutor), observer)

            val result = engine.execute("Open Blinkit and order Maggi")
            assertEquals(TaskState.WAITING_FOR_USER, result.state)
            assertFalse(result.stateHistory.contains(TaskState.OBSERVING))
            assertTrue(result.stateHistory.contains(TaskState.VERIFYING))
        }

    @Test
    fun `memory store saves approved preferences and blocks sensitive secrets`() {
        val store = InMemoryMemoryStore()
        assertTrue(
            store.save(
                MemoryEntry(
                    id = "pref_1",
                    category = MemoryCategory.PREFERENCE,
                    key = "theme",
                    value = "dark mode",
                    userApproved = true,
                ),
            ),
        )
        assertEquals("dark mode", store.get(MemoryCategory.PREFERENCE, "theme")?.value)

        // Block unapproved or sensitive entries
        assertFalse(
            store.save(
                MemoryEntry(
                    id = "sec_1",
                    category = MemoryCategory.FACT,
                    key = "bank_otp",
                    value = "123456",
                    userApproved = true,
                ),
            ),
        )
        assertNull(store.get(MemoryCategory.FACT, "bank_otp"))

        assertTrue(store.delete("pref_1"))
        assertNull(store.get(MemoryCategory.PREFERENCE, "theme"))
    }

    @Test
    fun `screen text sanitizer strips OTPs and card numbers`() {
        val sanitized =
            ScreenTextSanitizer.sanitize(
                listOf(
                    "Search for Maggi",
                    "Your verification OTP is 482910",
                    "4111 2222 3333 4444",
                    "Add to Cart",
                ),
            )
        assertEquals(listOf("Search for Maggi", "Add to Cart"), sanitized)
    }
}
