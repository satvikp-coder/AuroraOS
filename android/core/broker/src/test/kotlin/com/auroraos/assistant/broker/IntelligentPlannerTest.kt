package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AppCapability
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.TaskState
import com.auroraos.assistant.model.UserGoal
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class IntelligentPlannerTest {
    private val apps =
        listOf(
            AppCapability("com.grofers.customerapp", "Blinkit", true),
            AppCapability("com.google.android.youtube", "YouTube", true),
            AppCapability("com.google.android.apps.maps", "Maps", true),
            AppCapability("com.android.chrome", "Chrome", true),
            AppCapability("com.whatsapp", "WhatsApp", true),
            AppCapability("com.spotify.music", "Spotify", true),
        )
    private val registry = AppDiscoveryRegistry(apps)

    @Test
    fun `application product query destination person and message remain separate`() {
        val planner = ComposableTaskPlanner(registry)
        val shopping = planner.understand("Open Blinkit and order Maggi")
        assertEquals("Blinkit", shopping.targetApp)
        assertEquals("Maggi", shopping.targetEntity)
        assertEquals("Maggi", shopping.parameters["product"])
        assertTrue(shopping.constraints.contains("Stop before purchase or payment"))

        val youtube = planner.understand("Open YouTube and search for AuroraOS")
        assertEquals("YouTube", youtube.targetApp)
        assertEquals("AuroraOS", youtube.targetEntity)

        val maps = planner.understand("Open Maps and navigate to the airport")
        assertEquals("Maps", maps.targetApp)
        assertEquals("airport", maps.targetEntity)

        val message = planner.understand("Open WhatsApp and message Rahul that I am coming")
        assertEquals("Rahul", message.parameters["recipient"])
        assertEquals("I am coming", message.parameters["message"])
        assertTrue(message.requiresConfirmation)
    }

    @Test
    fun `an app name inside a query stays in the query`() {
        val intent = ComposableTaskPlanner(registry).understand("Open Chrome and search for YouTube")
        assertEquals("Chrome", intent.targetApp)
        assertEquals("YouTube", intent.targetEntity)
        assertEquals(UserGoal.SEARCH, intent.goal)
    }

    @Test
    fun `missing app and incomplete message each ask one useful question`() {
        val planner = ComposableTaskPlanner(registry)
        val missing = planner.understand("Open Nonexistent and search cats")
        assertNotNull(missing.clarificationQuestion)
        assertTrue(missing.clarificationQuestion!!.contains("Nonexistent"))

        val message = planner.understand("Open WhatsApp and message Rahul")
        assertEquals("What should the message to Rahul say?", message.clarificationQuestion)
    }

    @Test
    fun `ambiguous labels are never guessed`() {
        val duplicateRegistry =
            AppDiscoveryRegistry(
                listOf(AppCapability("example.one", "Notes", true), AppCapability("example.two", "Notes", true)),
            )
        assertNotNull(ComposableTaskPlanner(duplicateRegistry).understand("Open Notes").clarificationQuestion)
    }

    @Test
    fun `explicit sequential multi-app work preserves order and real tools`() {
        val planner = ComposableTaskPlanner(registry)
        val intent = planner.understand("Open Chrome and search for documentation then open YouTube and search for AuroraOS")
        assertEquals(UserGoal.MULTI_STEP_WORKFLOW, intent.goal)
        val plan = planner.plan(intent)
        assertEquals(listOf("web_search", "youtube_open"), plan.steps.map { it.call.toolName })
        assertEquals(setOf(0), plan.steps[1].dependsOn)
        assertTrue(plan.expectedOutcome.contains("Then:"))
    }

    @Test
    fun `app-only YouTube and Maps are launches not fake searches`() {
        val planner = ComposableTaskPlanner(registry)
        listOf("Open YouTube", "Open Maps").forEach { command ->
            val intent = planner.understand(command)
            assertEquals(UserGoal.LAUNCH_APP, intent.goal)
            val plan = planner.plan(intent)
            assertEquals("open_app", plan.steps.single().call.toolName)
        }
    }

    @Test
    fun `installed check uses the discovered registry`() {
        val planner = ComposableTaskPlanner(registry)
        assertEquals("true", planner.understand("Is Blinkit installed?").parameters["installed"])
        assertEquals("false", planner.understand("Is Nonexistent installed?").parameters["installed"])
    }

    @Test
    fun `direct intent plans claim search handoff not playback or page success`() {
        val planner = ComposableTaskPlanner(registry)
        val youtube = planner.plan(planner.understand("Open YouTube and play a tutorial on linear algebra"))
        assertEquals("youtube_open", youtube.steps.single().call.toolName)
        assertTrue(youtube.expectedOutcome.contains("actual playback is claimed only if observed"))

        val spotify = planner.plan(planner.understand("Open Spotify and play my workout playlist"))
        assertEquals("media_search", spotify.steps.single().call.toolName)
        assertTrue(spotify.steps.single().verificationCondition.contains("playback not inferred"))
    }

    @Test
    fun `generic in-app search is gated by accessibility and fresh observations`() {
        val disabled = ComposableTaskPlanner(registry)
        val disabledPlan = disabled.plan(disabled.understand("Open Blinkit and order Maggi"))
        assertEquals(listOf("open_app"), disabledPlan.steps.map { it.call.toolName })

        val enabled = ComposableTaskPlanner(registry, isAccessibilityAvailable = { true })
        val enabledPlan = enabled.plan(enabled.understand("Open Blinkit and order Maggi"))
        assertEquals(
            listOf("open_app", "await_foreground", "observe_screen", "screen_click", "screen_input", "observe_screen"),
            enabledPlan.steps.map { it.call.toolName },
        )
        assertTrue(enabledPlan.steps.all { it.retryPolicy.maxAttempts <= 2 })
        assertTrue(enabledPlan.steps.drop(1).all { it.dependsOn.isNotEmpty() })
    }

    @Test
    fun `approved grocery alias is persistent planner input not a hardcoded command`() =
        runTest {
            val planner = ComposableTaskPlanner(registry)
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: com.auroraos.assistant.model.ToolCall) = error("No tool should run")
                    },
                )
            val engine = TaskExecutionEngine(planner, broker)
            val remembered = engine.execute("Whenever I say grocery shopping, use Blinkit")
            assertEquals(TaskState.COMPLETED, remembered.state)
            assertEquals(
                "com.grofers.customerapp",
                planner.memoryStore.get(MemoryCategory.APP_ALIAS, "grocery shopping")?.value,
            )
            val shopping = planner.understand("order Maggi")
            assertEquals("Blinkit", shopping.targetApp)
            assertEquals("Maggi", shopping.targetEntity)
        }

    @Test
    fun `approved product variant is applied without changing the base entity`() =
        runTest {
            val planner = ComposableTaskPlanner(registry)
            val engine =
                TaskExecutionEngine(
                    planner,
                    ActionBroker(
                        object : ToolExecutor {
                            override suspend fun execute(call: com.auroraos.assistant.model.ToolCall) = error("No tool should run")
                        },
                    ),
                )
            assertEquals(TaskState.COMPLETED, engine.execute("Remember my preferred Maggi variant is Masala").state)
            val shopping = planner.understand("Open Blinkit and order Maggi")
            assertEquals("Maggi", shopping.targetEntity)
            assertEquals("Maggi Masala", shopping.parameters["product"])
        }

    @Test
    fun `sensitive memory is refused even when explicitly requested`() =
        runTest {
            val planner = ComposableTaskPlanner(registry)
            val engine =
                TaskExecutionEngine(
                    planner,
                    ActionBroker(
                        object : ToolExecutor {
                            override suspend fun execute(call: com.auroraos.assistant.model.ToolCall) = error("No tool should run")
                        },
                    ),
                )
            val result = engine.execute("Remember that my password is correct horse battery staple")
            assertEquals(TaskState.FAILED, result.state)
            assertTrue(planner.memoryStore.listAll().isEmpty())
        }

    @Test
    fun `resume never executes an old plan automatically`() =
        runTest {
            val planner = ComposableTaskPlanner(registry)
            val old = planner.plan(planner.understand("Open Blinkit and order Maggi"))
            val engine =
                TaskExecutionEngine(
                    planner,
                    ActionBroker(
                        object : ToolExecutor {
                            override suspend fun execute(call: com.auroraos.assistant.model.ToolCall) = error("Resume must not execute")
                        },
                    ),
                    loadInterruptedPlan = { old },
                )
            val result = engine.execute("Continue the task I started earlier")
            assertEquals(TaskState.WAITING_FOR_USER, result.state)
            assertEquals(old.planId, result.plan?.planId)
            assertTrue(result.message.contains("nothing resumed automatically"))
        }

    @Test
    fun `sequential shopping retains mandatory review instead of completing`() =
        runTest {
            val planner = ComposableTaskPlanner(registry)
            val intent = planner.understand("Open Chrome and search for Maggi then open Blinkit and order Maggi")
            assertTrue(intent.requiresUserReview)
            val engine =
                TaskExecutionEngine(
                    planner,
                    ActionBroker(
                        object : ToolExecutor {
                            override suspend fun execute(call: com.auroraos.assistant.model.ToolCall) =
                                com.auroraos.assistant.model.ToolResult(
                                    call.id,
                                    call.toolName,
                                    success = true,
                                    verified = true,
                                    message = "verified local step",
                                )
                        },
                    ),
                )
            val result = engine.execute(intent.rawCommand)
            assertEquals(TaskState.WAITING_FOR_USER, result.state)
            assertTrue(result.message.contains("No purchase or message"))
        }

    @Test
    fun `communication without an app asks instead of creating an invalid launch`() {
        val intent = ComposableTaskPlanner(registry).understand("Message Rahul that I am coming")
        assertNotNull(intent.clarificationQuestion)
        assertTrue(intent.clarificationQuestion!!.contains("messaging app"))
    }

    @Test
    fun `shopping completion cannot be inferred from a successful launch`() =
        runTest {
            val planner = ComposableTaskPlanner(registry)
            val engine =
                TaskExecutionEngine(
                    planner,
                    ActionBroker(
                        object : ToolExecutor {
                            override suspend fun execute(call: com.auroraos.assistant.model.ToolCall) =
                                com.auroraos.assistant.model.ToolResult(
                                    call.id,
                                    call.toolName,
                                    success = true,
                                    verified = true,
                                    message = "Launched",
                                )
                        },
                    ),
                )
            val result = engine.execute("Open Blinkit and order Maggi")
            assertEquals(TaskState.WAITING_FOR_USER, result.state)
            assertFalse(result.message.contains("order was placed"))
            assertNull(result.plan?.steps?.single()?.failureReason)
        }
}
