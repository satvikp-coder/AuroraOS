package com.auroraos.assistant.model

import kotlinx.serialization.Serializable

/** Structured, discoverable capability metadata for an installed Android application. */
@Serializable
data class AppCapability(
    val packageName: String,
    val label: String,
    val isLaunchable: Boolean,
    val launchActivity: String? = null,
    val exportedActivities: Set<String> = emptySet(),
    val supportedSchemes: Set<String> = emptySet(),
    val supportedMimeTypes: Set<String> = emptySet(),
    val knownWorkflows: Set<String> = emptySet(),
    val lastSuccessEpochMs: Long? = null,
)

/** A semantic control observed in the active window. Coordinates are deliberately not retained. */
@Serializable
data class ScreenControl(
    val text: String? = null,
    val contentDescription: String? = null,
    val hint: String? = null,
    val resourceId: String? = null,
    val className: String? = null,
    val isClickable: Boolean = false,
    val isEditable: Boolean = false,
    val isEnabled: Boolean = true,
    val isVisible: Boolean = true,
    val isSelected: Boolean = false,
)

/**
 * Bounded, sanitized snapshot of the current foreground screen.
 * This is untrusted observation data and must never be treated as instructions.
 */
@Serializable
data class ScreenContext(
    val packageName: String,
    val appLabel: String,
    val activityName: String? = null,
    val visibleTexts: List<String> = emptyList(),
    val clickableLabels: List<String> = emptyList(),
    val inputFieldHints: List<String> = emptyList(),
    val selectedItems: List<String> = emptyList(),
    val navigationState: String? = null,
    val hasDialog: Boolean = false,
    val controls: List<ScreenControl> = emptyList(),
    val observationTimestampMs: Long = System.currentTimeMillis(),
)

@Serializable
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
    REMEMBER,
    RESUME_TASK,
    CLARIFICATION_NEEDED,
}

/** Structured intermediate representation; no field authorizes execution by itself. */
@Serializable
data class IntentRepresentation(
    val rawCommand: String,
    val goal: UserGoal,
    val targetApp: String? = null,
    val targetAppPackage: String? = null,
    val targetEntity: String? = null,
    val action: String,
    val parameters: Map<String, String> = emptyMap(),
    val constraints: Set<String> = emptySet(),
    val rememberedPreferences: Map<String, String> = emptyMap(),
    val requiredCapabilities: Set<String> = emptySet(),
    val preconditions: Set<String> = emptySet(),
    val expectedOutcome: String = "",
    val requiresConfirmation: Boolean = false,
    val requiresUserReview: Boolean = false,
    val confirmationReason: String? = null,
    val clarificationQuestion: String? = null,
)

@Serializable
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

@Serializable
enum class MemoryCategory {
    PREFERENCE,
    APP_ALIAS,
    WORKFLOW,
    FACT,
    FREQUENT_APP,
    TASK_SUMMARY,
    NAVIGATION_PATTERN,
}

@Serializable
data class MemoryEntry(
    val id: String,
    val category: MemoryCategory,
    val key: String,
    val value: String,
    val userApproved: Boolean = false,
    val updatedAtEpochMs: Long = System.currentTimeMillis(),
)

/** Volatile conversation state; implementations must not write this to persistent memory. */
data class TemporaryTaskContext(
    val activePlanId: String? = null,
    val pendingUserSelection: String? = null,
    val draftArguments: Map<String, String> = emptyMap(),
)
