package com.auroraos.assistant.model

/**
 * Long-running user goal managed by AuroraAgentRuntime.
 */
data class AgentGoal(
    val id: String,
    val title: String,
    val description: String,
    val status: TaskState = TaskState.CREATED,
    val priority: Int = 1,
    val createdAtEpochMs: Long = System.currentTimeMillis(),
    val updatedAtEpochMs: Long = System.currentTimeMillis(),
)

/**
 * Persistent task checkpoint for resuming interrupted work after process death or reboot.
 */
data class TaskCheckpoint(
    val id: String,
    val taskId: String,
    val stepIndex: Int,
    val state: TaskState,
    val summary: String,
    val contextSnapshot: Map<String, String> = emptyMap(),
    val createdAtEpochMs: Long = System.currentTimeMillis(),
)

/**
 * Persistent task entity tracked by AuroraAgentRuntime.
 */
data class AgentTask(
    val id: String,
    val goalId: String? = null,
    val command: String,
    val state: TaskState = TaskState.CREATED,
    val currentStepIndex: Int = 0,
    val totalSteps: Int = 1,
    val lastCheckpointId: String? = null,
    val pendingApprovalId: String? = null,
    val createdAtEpochMs: Long = System.currentTimeMillis(),
    val updatedAtEpochMs: Long = System.currentTimeMillis(),
)

/**
 * Explicit user approval request for consequential actions (purchases, messages, payments).
 */
data class ApprovalRequest(
    val id: String,
    val taskId: String,
    val actionDescription: String,
    val targetApp: String? = null,
    val entity: String? = null,
    val approved: Boolean? = null,
    val createdAtEpochMs: Long = System.currentTimeMillis(),
    val resolvedAtEpochMs: Long? = null,
)

/**
 * Honest on-device local LLM availability state (never faked as READY without weights).
 */
enum class LocalModelState {
    UNAVAILABLE,
    LOADING,
    READY,
    ERROR,
}

/**
 * Timeline event emitted by AuroraAgentRuntime.
 */
data class AgentEvent(
    val id: String,
    val taskId: String,
    val type: String,
    val message: String,
    val timestampEpochMs: Long = System.currentTimeMillis(),
)
