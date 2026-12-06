package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AgentEvent
import com.auroraos.assistant.model.AgentGoal
import com.auroraos.assistant.model.AgentTask
import com.auroraos.assistant.model.ApprovalRequest
import com.auroraos.assistant.model.TaskCheckpoint
import com.auroraos.assistant.model.TaskState

/**
 * Durable local storage interface for AuroraAgentRuntime state.
 * Implementations must work offline and survive process death.
 */
interface LocalAgentStore {
    fun saveGoal(goal: AgentGoal)

    fun listGoals(): List<AgentGoal>

    fun saveTask(task: AgentTask)

    fun getTask(taskId: String): AgentTask?

    fun listTasks(): List<AgentTask>

    fun saveCheckpoint(checkpoint: TaskCheckpoint)

    fun getCheckpoint(checkpointId: String): TaskCheckpoint?

    fun saveApproval(approval: ApprovalRequest)

    fun getApproval(approvalId: String): ApprovalRequest?

    fun listPendingApprovals(): List<ApprovalRequest>

    fun appendEvent(event: AgentEvent)

    fun listEvents(taskId: String? = null): List<AgentEvent>
}

class InMemoryLocalAgentStore : LocalAgentStore {
    private val goals = linkedMapOf<String, AgentGoal>()
    private val tasks = linkedMapOf<String, AgentTask>()
    private val checkpoints = linkedMapOf<String, TaskCheckpoint>()
    private val approvals = linkedMapOf<String, ApprovalRequest>()
    private val events = mutableListOf<AgentEvent>()

    @Synchronized override fun saveGoal(goal: AgentGoal) {
        goals[goal.id] = goal
    }

    @Synchronized override fun listGoals(): List<AgentGoal> = goals.values.toList()

    @Synchronized override fun saveTask(task: AgentTask) {
        tasks[task.id] = task
    }

    @Synchronized override fun getTask(taskId: String): AgentTask? = tasks[taskId]

    @Synchronized override fun listTasks(): List<AgentTask> = tasks.values.toList()

    @Synchronized override fun saveCheckpoint(checkpoint: TaskCheckpoint) {
        checkpoints[checkpoint.id] = checkpoint
    }

    @Synchronized override fun getCheckpoint(checkpointId: String): TaskCheckpoint? = checkpoints[checkpointId]

    @Synchronized override fun saveApproval(approval: ApprovalRequest) {
        approvals[approval.id] = approval
    }

    @Synchronized override fun getApproval(approvalId: String): ApprovalRequest? = approvals[approvalId]

    @Synchronized override fun listPendingApprovals(): List<ApprovalRequest> = approvals.values.filter { it.approved == null }

    @Synchronized override fun appendEvent(event: AgentEvent) {
        events += event
    }

    @Synchronized override fun listEvents(taskId: String?): List<AgentEvent> = if (taskId == null) events.toList() else events.filter { it.taskId == taskId }
}

fun List<AgentTask>.incompleteTasks(): List<AgentTask> = filter { it.state !in setOf(TaskState.COMPLETED, TaskState.FAILED, TaskState.CANCELLED) }
