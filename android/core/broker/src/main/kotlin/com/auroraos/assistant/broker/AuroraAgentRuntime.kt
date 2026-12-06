package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AgentEvent
import com.auroraos.assistant.model.AgentGoal
import com.auroraos.assistant.model.AgentTask
import com.auroraos.assistant.model.ApprovalRequest
import com.auroraos.assistant.model.ExecutionOutcome
import com.auroraos.assistant.model.LocalModelState
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.TaskCheckpoint
import com.auroraos.assistant.model.TaskState
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.ToolResult
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.util.UUID

/**
 * Central persistent local agent runtime ("Aurora Local Dot").
 * Coordinates NLU, memory, goal/task persistence, checkpoints, approvals,
 * and the observe-verify-checkpoint control loop.
 */
class AuroraAgentRuntime(
    private val planner: ComposableTaskPlanner,
    private val memoryStore: MemoryStore,
    private val agentStore: LocalAgentStore,
    private val screenObserver: ScreenObserver? = null,
    private val permissionChecker: (List<String>) -> Boolean = { false },
    private val appLauncher: (String) -> Boolean = { false },
    val localModelState: LocalModelState = LocalModelState.UNAVAILABLE,
) {
    private val _tasksFlow = MutableStateFlow(agentStore.listTasks())
    val tasksFlow: StateFlow<List<AgentTask>> = _tasksFlow.asStateFlow()

    private val _approvalsFlow = MutableStateFlow(agentStore.listPendingApprovals())
    val approvalsFlow: StateFlow<List<ApprovalRequest>> = _approvalsFlow.asStateFlow()

    private val _eventsFlow = MutableStateFlow(agentStore.listEvents())
    val eventsFlow: StateFlow<List<AgentEvent>> = _eventsFlow.asStateFlow()

    private val _memoriesFlow = MutableStateFlow(memoryStore.listAll())
    val memoriesFlow: StateFlow<List<MemoryEntry>> = _memoriesFlow.asStateFlow()

    fun refreshSnapshot() {
        _tasksFlow.value = agentStore.listTasks()
        _approvalsFlow.value = agentStore.listPendingApprovals()
        _eventsFlow.value = agentStore.listEvents()
        _memoriesFlow.value = memoryStore.listAll()
    }

    fun createGoal(
        title: String,
        description: String,
        priority: Int = 1,
    ): AgentGoal {
        val goal =
            AgentGoal(
                id = "goal_${UUID.randomUUID()}",
                title = title.trim(),
                description = description.trim(),
                status = TaskState.PLANNING,
                priority = priority,
            )
        agentStore.saveGoal(goal)
        return goal
    }

    suspend fun submitTask(
        command: String,
        goalId: String? = null,
    ): AgentTask {
        val taskId = "task_${UUID.randomUUID()}"
        var task =
            AgentTask(
                id = taskId,
                goalId = goalId,
                command = command.trim(),
                state = TaskState.UNDERSTANDING,
            )
        agentStore.saveTask(task)
        emit(taskId, "UNDERSTANDING", "Understanding request: ${task.command}")

        val intent = planner.understand(command)
        val target = intent.targetAppPackage ?: intent.targetApp
        val (finalState, summary) =
            if (intent.requiresConfirmation) {
                val launched = if (!target.isNullOrBlank()) appLauncher(target) else false
                if (!launched) {
                    TaskState.FAILED to "${intent.targetApp ?: target ?: "App"} is not installed or could not be launched."
                } else {
                    TaskState.WAITING_FOR_USER to "Opened ${intent.targetApp ?: target} for '${intent.targetEntity ?: intent.action}'. Explicit user confirmation is required before completing."
                }
            } else {
                val broker =
                    ActionBroker(
                        executor =
                            object : ToolExecutor {
                                override suspend fun execute(call: ToolCall): ToolResult {
                                    val t = call.arguments["app_name"] ?: call.arguments["package_name"] ?: call.toolName
                                    val ok = appLauncher(t)
                                    return ToolResult(
                                        callId = call.id,
                                        toolName = call.toolName,
                                        success = ok,
                                        verified = false,
                                        outcome = if (ok) ExecutionOutcome.HANDED_OFF else ExecutionOutcome.FAILED,
                                        message = if (ok) "Launched $t" else "Failed to launch $t",
                                    )
                                }
                            },
                        permissionChecker = permissionChecker,
                    )
                val engine = TaskExecutionEngine(planner, broker, screenObserver)
                val result = engine.execute(task.command)
                result.state to result.message
            }

        val checkpointId = "ckpt_${UUID.randomUUID()}"
        val checkpoint =
            TaskCheckpoint(
                id = checkpointId,
                taskId = taskId,
                stepIndex = 1,
                state = finalState,
                summary = summary,
                contextSnapshot =
                    buildMap {
                        intent.targetApp?.let { put("targetApp", it) }
                        intent.targetEntity?.let { put("targetEntity", it) }
                        put("action", intent.action)
                    },
            )
        agentStore.saveCheckpoint(checkpoint)

        var approvalId: String? = null
        if (finalState == TaskState.WAITING_FOR_USER && intent.requiresConfirmation) {
            approvalId = "appr_${UUID.randomUUID()}"
            agentStore.saveApproval(
                ApprovalRequest(
                    id = approvalId,
                    taskId = taskId,
                    actionDescription = summary,
                    targetApp = intent.targetApp,
                    entity = intent.targetEntity,
                ),
            )
            emit(taskId, "APPROVAL_REQUESTED", summary)
        } else {
            emit(taskId, finalState.name, summary)
        }

        task =
            task.copy(
                state = finalState,
                currentStepIndex = 1,
                lastCheckpointId = checkpointId,
                pendingApprovalId = approvalId,
                updatedAtEpochMs = System.currentTimeMillis(),
            )
        agentStore.saveTask(task)
        return task
    }

    fun recordExecutionResult(
        command: String,
        result: TaskExecutionResult,
        goalId: String? = null,
    ): AgentTask {
        val taskId = "task_${UUID.randomUUID()}"
        val checkpointId = "ckpt_${UUID.randomUUID()}"
        val stepCount = result.plan?.steps?.size ?: 0
        val checkpoint =
            TaskCheckpoint(
                id = checkpointId,
                taskId = taskId,
                stepIndex = stepCount,
                state = result.state,
                summary = result.message,
                contextSnapshot =
                    buildMap {
                        result.intent.targetApp?.let { put("targetApp", it) }
                        result.intent.targetEntity?.let { put("targetEntity", it) }
                        put("action", result.intent.action)
                    },
            )
        agentStore.saveCheckpoint(checkpoint)
        val task =
            AgentTask(
                id = taskId,
                goalId = goalId,
                command = command.trim(),
                state = result.state,
                currentStepIndex = stepCount,
                totalSteps = stepCount.coerceAtLeast(1),
                lastCheckpointId = checkpointId,
            )
        agentStore.saveTask(task)
        emit(taskId, result.state.name, result.message)
        return task
    }

    fun resolveApproval(
        approvalId: String,
        approved: Boolean,
    ): AgentTask? {
        val approval = agentStore.getApproval(approvalId) ?: return null
        val resolved = approval.copy(approved = approved, resolvedAtEpochMs = System.currentTimeMillis())
        agentStore.saveApproval(resolved)
        val task = agentStore.getTask(approval.taskId) ?: return null
        val nextState = if (approved) TaskState.EXECUTING else TaskState.CANCELLED
        val updated =
            task.copy(
                state = nextState,
                pendingApprovalId = null,
                updatedAtEpochMs = System.currentTimeMillis(),
            )
        agentStore.saveTask(updated)
        emit(
            task.id,
            nextState.name,
            if (approved) "User approved action; ready for verified execution." else "User declined action.",
        )
        return updated
    }

    fun cancelTask(taskId: String): AgentTask? {
        val task = agentStore.getTask(taskId) ?: return null
        val cancelled = task.copy(state = TaskState.CANCELLED, updatedAtEpochMs = System.currentTimeMillis())
        agentStore.saveTask(cancelled)
        emit(taskId, "CANCELLED", "Task cancelled by user.")
        return cancelled
    }

    fun incompleteTasks(): List<AgentTask> = agentStore.listTasks().incompleteTasks()

    /**
     * Startup recovery: classifies interrupted non-terminal tasks.
     * Consequential tasks interrupted mid-execution are marked FAILED/paused for user review
     * and never automatically re-executed.
     */
    fun recoverInterruptedTasks(): List<AgentTask> {
        val recovered = mutableListOf<AgentTask>()
        for (task in incompleteTasks()) {
            if (task.state == TaskState.EXECUTING) {
                val updated =
                    task.copy(
                        state = TaskState.WAITING_FOR_USER,
                        updatedAtEpochMs = System.currentTimeMillis(),
                    )
                agentStore.saveTask(updated)
                emit(
                    task.id,
                    "RECOVERY_REVIEW",
                    "Task interrupted mid-execution; review before continuing to avoid duplicate side effects.",
                )
                recovered += updated
            }
        }
        return recovered
    }

    fun statusSummary(): String {
        val incomplete = incompleteTasks()
        val pendingApprovals = agentStore.listPendingApprovals()
        val memories = memoryStore.listAll()
        return "Active tasks: ${incomplete.size}, Pending approvals: ${pendingApprovals.size}, Saved memories: ${memories.size}"
    }

    private fun emit(
        taskId: String,
        type: String,
        message: String,
    ) {
        agentStore.appendEvent(
            AgentEvent(
                id = "evt_${UUID.randomUUID()}",
                taskId = taskId,
                type = type,
                message = message,
            ),
        )
        refreshSnapshot()
    }
}
