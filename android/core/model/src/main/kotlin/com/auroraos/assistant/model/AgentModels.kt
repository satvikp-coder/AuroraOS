package com.auroraos.assistant.model

/**
 * Structured capability metadata for an installed Android application.
 */
data class AppCapability(
    val packageName: String,
    val label: String,
    val isLaunchable: Boolean,
    val supportedSchemes: Set<String> = emptySet(),
    val supportedMimeTypes: Set<String> = emptySet(),
    val knownWorkflows: Set<String> = emptySet(),
    val lastSuccessEpochMs: Long? = null,
)

/**
 * Structured representation of the currently visible foreground screen
 * observed via AccessibilityService (never persisted with sensitive content).
 */
data class ScreenContext(
    val packageName: String,
    val appLabel: String,
    val visibleTexts: List<String> = emptyList(),
    val clickableLabels: List<String> = emptyList(),
    val inputFieldHints: List<String> = emptyList(),
    val hasDialog: Boolean = false,
    val observationTimestampMs: Long = System.currentTimeMillis(),
)

/**
 * High-level user goal categories for composable NLU planning.
 */
enum class UserGoal {
    LAUNCH_APP,
    SEARCH,
    NAVIGATE,
    COMMUNICATE,
    DRAFT_CONTENT,
    SHOPPING,
    SCHEDULE,
    DEVICE_SETTINGS,
    INFORMATION_RETRIEVAL,
    MULTI_STEP_WORKFLOW,
    CLARIFICATION_NEEDED,
}

/**
 * Intermediate representation of a natural-language user request.
 */
data class IntentRepresentation(
    val rawCommand: String,
    val goal: UserGoal,
    val targetApp: String? = null,
    val targetAppPackage: String? = null,
    val targetEntity: String? = null,
    val action: String,
    val parameters: Map<String, String> = emptyMap(),
    val requiresConfirmation: Boolean = false,
    val clarificationQuestion: String? = null,
)

/**
 * Explicit lifecycle states for the autonomous task execution engine.
 */
enum class TaskState {
    CREATED,
    UNDERSTANDING,
    PLANNING,
    WAITING_FOR_PERMISSION,
    EXECUTING,
    OBSERVING,
    VERIFYING,
    WAITING_FOR_USER,
    COMPLETED,
    FAILED,
    CANCELLED,
}

/**
 * Category for user-approved persistent offline memory.
 */
enum class MemoryCategory {
    PREFERENCE,
    APP_ALIAS,
    WORKFLOW,
    FACT,
    FREQUENT_APP,
}

data class MemoryEntry(
    val id: String,
    val category: MemoryCategory,
    val key: String,
    val value: String,
    val userApproved: Boolean = true,
    val updatedAtEpochMs: Long = System.currentTimeMillis(),
)
