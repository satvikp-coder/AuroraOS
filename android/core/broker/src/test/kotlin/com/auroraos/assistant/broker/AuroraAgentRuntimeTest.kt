package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AppCapability
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.TaskState
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AuroraAgentRuntimeTest {
    private val registry =
        AppDiscoveryRegistry(
            listOf(
                AppCapability("com.grofers.customerapp", "Blinkit", isLaunchable = true),
                AppCapability("com.android.chrome", "Chrome", isLaunchable = true),
            ),
        )

    @Test
    fun `manages goals, checkpoints, approvals, and survives runtime recreation`() =
        runBlocking {
            val memoryStore = InMemoryMemoryStore()
            memoryStore.save(
                MemoryEntry(
                    id = "mem_1",
                    category = MemoryCategory.PREFERENCE,
                    key = "grocery shopping",
                    value = "Blinkit",
                    userApproved = true,
                ),
            )
            val agentStore = InMemoryLocalAgentStore()
            val planner = ComposableTaskPlanner(registry, memoryStore)

            val runtime1 =
                AuroraAgentRuntime(
                    planner = planner,
                    memoryStore = memoryStore,
                    agentStore = agentStore,
                    appLauncher = { true },
                )

            val goal =
                runtime1.createGoal(
                    title = "Exam Preparation",
                    description = "Help me prepare for my examination",
                    priority = 1,
                )
            assertEquals(1, agentStore.listGoals().size)

            val task = runtime1.submitTask("Open Blinkit and order Maggi", goalId = goal.id)
            assertEquals(TaskState.WAITING_FOR_USER, task.state)
            assertNotNull(task.lastCheckpointId)
            assertNotNull(task.pendingApprovalId)

            // Simulate process death: create a fresh runtime backed by the same durable store.
            val runtime2 =
                AuroraAgentRuntime(
                    planner = planner,
                    memoryStore = memoryStore,
                    agentStore = agentStore,
                    appLauncher = { true },
                )
            assertEquals(1, runtime2.incompleteTasks().size)
            assertTrue(runtime2.statusSummary().contains("Pending approvals: 1"))

            val approved = runtime2.resolveApproval(task.pendingApprovalId!!, approved = true)
            assertEquals(TaskState.EXECUTING, approved?.state)
            assertEquals(1, runtime2.incompleteTasks().size)
        }

    @Test
    fun `cancelling a task updates state and emits timeline event`() =
        runBlocking {
            val agentStore = InMemoryLocalAgentStore()
            val runtime =
                AuroraAgentRuntime(
                    planner = ComposableTaskPlanner(registry),
                    memoryStore = InMemoryMemoryStore(),
                    agentStore = agentStore,
                    appLauncher = { true },
                )
            val task = runtime.submitTask("Open Blinkit and order Maggi")
            val cancelled = runtime.cancelTask(task.id)
            assertEquals(TaskState.CANCELLED, cancelled?.state)
            assertTrue(agentStore.listEvents(task.id).any { it.type == "CANCELLED" })
        }
}
