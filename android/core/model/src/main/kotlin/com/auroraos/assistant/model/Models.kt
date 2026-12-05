package com.auroraos.assistant.model

import kotlinx.serialization.Serializable

@Serializable
enum class RiskLevel {
    LOW,
    MODERATE,
    HIGH,
}

@Serializable
enum class StepStatus {
    PENDING,
    AWAITING_CONFIRMATION,
    RUNNING,
    HANDED_OFF,
    SUCCEEDED,
    FAILED,
    CANCELLED,
    SKIPPED,
}

@Serializable
data class ToolCall(
    val id: String,
    val toolName: String,
    val arguments: Map<String, String> = emptyMap(),
)

@Serializable
enum class ExecutionOutcome {
    HANDED_OFF,
    COMPLETED,
    FAILED,
    UNSUPPORTED,
}

@Serializable
data class ToolResult(
    val callId: String,
    val toolName: String,
    val success: Boolean,
    val verified: Boolean,
    val message: String,
    val requiresUserInteraction: Boolean = false,
    val outcome: ExecutionOutcome = if (success && verified) ExecutionOutcome.COMPLETED else ExecutionOutcome.FAILED,
    val retryable: Boolean = false,
    val data: Map<String, String> = emptyMap(),
)

@Serializable
data class RetryPolicy(
    val maxAttempts: Int = 1,
    val backoffMs: Long = 0L,
)

@Serializable
data class PlannedStep(
    val stepIndex: Int,
    val call: ToolCall,
    val description: String,
    val riskLevel: RiskLevel,
    val requiresConfirmation: Boolean,
    val targetApp: String? = null,
    val requiredCapability: String? = null,
    val preconditions: Set<String> = emptySet(),
    val verificationCondition: String = "Tool result reports a verified outcome",
    val retryPolicy: RetryPolicy = RetryPolicy(),
    val timeoutMs: Long? = null,
    val dependsOn: Set<Int> = emptySet(),
    val status: StepStatus = StepStatus.PENDING,
    val result: ToolResult? = null,
    val failureReason: String? = null,
)

@Serializable
data class ActionPlan(
    val planId: String,
    val userCommand: String,
    val understoodIntent: String,
    val steps: List<PlannedStep>,
    val expectedOutcome: String = "",
    val isCancelled: Boolean = false,
)

@Serializable
data class ChatMessage(
    val id: String,
    val isUser: Boolean,
    val text: String,
    val timestampMs: Long,
    val plan: ActionPlan? = null,
    val isStreaming: Boolean = false,
)

@Serializable
data class TaskHistoryEntry(
    val planId: String,
    val userCommand: String,
    val understoodIntent: String,
    val timestampMs: Long,
    val finalStatus: StepStatus,
    val summary: String,
    val steps: List<PlannedStep>,
)

@Serializable
data class AppTarget(
    val packageName: String,
    val label: String,
)

@Serializable
data class AssistantSettings(
    val darkTheme: Boolean = true,
    val voiceEnabled: Boolean = true,
    val accessibilityAutomationEnabled: Boolean = false,
    val offlineOnlyMode: Boolean = true,
    val persistTaskHistory: Boolean = false,
    val modelPath: String? = null,
    val maxContextTokens: Int = 1024,
)
