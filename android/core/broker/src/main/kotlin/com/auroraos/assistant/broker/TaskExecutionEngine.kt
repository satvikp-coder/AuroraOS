package com.auroraos.assistant.broker

import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.IntentRepresentation
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.PlannedStep
import com.auroraos.assistant.model.ScreenContext
import com.auroraos.assistant.model.StepStatus
import com.auroraos.assistant.model.TaskState
import com.auroraos.assistant.model.UserGoal
import java.util.UUID

data class TaskExecutionResult(
    val state: TaskState,
    val intent: IntentRepresentation,
    val message: String,
    val observedScreen: ScreenContext? = null,
    val stateHistory: List<TaskState> = emptyList(),
    val plan: ActionPlan? = null,
)

/** Coordinates understanding, typed planning, broker execution and honest terminal state. */
class TaskExecutionEngine(
    private val planner: ComposableTaskPlanner,
    private val broker: ActionBroker,
    private val screenObserver: ScreenObserver? = null,
    private val loadInterruptedPlan: () -> ActionPlan? = { null },
) {
    suspend fun execute(
        command: String,
        confirmStep: suspend (PlannedStep) -> Boolean = { false },
        onUpdate: (ActionPlan) -> Unit = {},
    ): TaskExecutionResult {
        val history = mutableListOf(TaskState.CREATED, TaskState.UNDERSTANDING)
        val intent = planner.understand(command)
        intent.clarificationQuestion?.let { question ->
            history += TaskState.WAITING_FOR_USER
            return TaskExecutionResult(TaskState.WAITING_FOR_USER, intent, question, stateHistory = history)
        }

        if (intent.goal == UserGoal.INFORMATION_RETRIEVAL && intent.action == "check_app_installed") {
            history += TaskState.COMPLETED
            val installed = intent.parameters["installed"].toBoolean()
            return TaskExecutionResult(
                TaskState.COMPLETED,
                intent,
                if (installed) "${intent.targetApp} is installed and launchable." else "${intent.targetApp} is not present in the visible launchable-app registry.",
                stateHistory = history,
            )
        }

        if (intent.goal == UserGoal.REMEMBER) {
            val category =
                runCatching { MemoryCategory.valueOf(intent.parameters.getValue("category")) }.getOrElse {
                    history += TaskState.FAILED
                    return TaskExecutionResult(TaskState.FAILED, intent, "Unknown memory category.", stateHistory = history)
                }
            val entry =
                MemoryEntry(
                    id = UUID.randomUUID().toString(),
                    category = category,
                    key = intent.parameters.getValue("key"),
                    value = intent.parameters.getValue("value"),
                    userApproved = true,
                )
            val saved = planner.memoryStore.save(entry)
            if (saved && category == MemoryCategory.APP_ALIAS) {
                planner.appRegistry.registerAlias(entry.key, entry.value)
            }
            history += if (saved) TaskState.COMPLETED else TaskState.FAILED
            return TaskExecutionResult(
                history.last(),
                intent,
                if (saved) "Saved your approved memory locally. You can inspect or delete it in Settings." else "I couldn't save that memory because it was empty, too large, or looked sensitive.",
                stateHistory = history,
            )
        }

        if (intent.goal == UserGoal.RESUME_TASK) {
            val previous = loadInterruptedPlan()
            history += TaskState.WAITING_FOR_USER
            return TaskExecutionResult(
                TaskState.WAITING_FOR_USER,
                intent,
                previous?.let {
                    "I found an earlier task for review: ${it.understoodIntent}. Verify its current app state before continuing; nothing resumed automatically."
                }
                    ?: "There is no saved interrupted task to resume.",
                stateHistory = history,
                plan = previous,
            )
        }

        history += TaskState.PLANNING
        val initialPlan = planner.plan(intent)
        if (initialPlan.steps.isEmpty()) {
            history += TaskState.FAILED
            return TaskExecutionResult(
                TaskState.FAILED,
                intent,
                "This request has no supported execution path yet.",
                stateHistory = history,
                plan = initialPlan,
            )
        }
        onUpdate(initialPlan)

        val finalPlan =
            broker.executePlan(
                initialPlan = initialPlan,
                confirmStep = confirmStep,
                onUpdate = onUpdate,
                onStateChange = { state -> if (history.lastOrNull() != state) history += state },
            )
        val firstFailure = finalPlan.steps.firstOrNull { it.status == StepStatus.FAILED }
        val cancelled = finalPlan.isCancelled || finalPlan.steps.any { it.status == StepStatus.CANCELLED }
        val requiresReview = finalPlan.steps.any { it.status == StepStatus.HANDED_OFF || it.result?.requiresUserInteraction == true }
        val needsContinuation = intent.requiresUserReview || intent.goal in setOf(UserGoal.SHOPPING, UserGoal.COMMUNICATE)
        val observed =
            if (needsContinuation && screenObserver?.isAccessibilityEnabled == true) {
                screenObserver.currentScreen()?.takeIf { it.packageName == intent.targetAppPackage }
            } else {
                null
            }

        val terminal =
            when {
                cancelled -> TaskState.CANCELLED
                firstFailure != null -> TaskState.FAILED
                needsContinuation || requiresReview -> TaskState.WAITING_FOR_USER
                else -> TaskState.COMPLETED
            }
        history += terminal
        val message =
            when {
                cancelled -> "Task cancelled. No remaining steps were executed."
                firstFailure != null -> firstFailure.result?.message ?: firstFailure.failureReason ?: "A required step failed."
                needsContinuation && screenObserver?.isAccessibilityEnabled != true && intent.requiredCapabilities.contains("screen_observation") -> {
                    "${intent.targetApp} was handed off. Enable Aurora Accessibility to inspect controls; you can continue manually. No purchase or message was completed."
                }
                needsContinuation -> {
                    val options =
                        finalPlan.steps.lastOrNull { it.result?.data?.containsKey("options") == true }?.result?.data?.get(
                            "options",
                        )
                    val suffix = options?.takeIf { it.isNotBlank() }?.let { " Visible options: $it" }.orEmpty()
                    "I stopped for your selection and review. No purchase or message was sent.$suffix"
                }
                requiresReview ->
                    finalPlan.steps.lastOrNull { it.result != null }?.result?.message
                        ?: "The action was handed off. Review it in the target app; completion is not assumed."
                else -> finalPlan.steps.lastOrNull()?.result?.message ?: "The verified requested action completed."
            }
        return TaskExecutionResult(terminal, intent, message, observed, history, finalPlan)
    }
}
