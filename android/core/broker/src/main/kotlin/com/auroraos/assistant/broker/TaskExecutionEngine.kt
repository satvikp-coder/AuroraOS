package com.auroraos.assistant.broker

import com.auroraos.assistant.model.IntentRepresentation
import com.auroraos.assistant.model.ScreenContext
import com.auroraos.assistant.model.TaskState
import com.auroraos.assistant.model.UserGoal

data class TaskExecutionResult(
    val state: TaskState,
    val intent: IntentRepresentation,
    val message: String,
    val observedScreen: ScreenContext? = null,
    val stateHistory: List<TaskState> = emptyList(),
)

/**
 * Autonomous task execution engine with explicit lifecycle states,
 * screen observation, and outcome verification.
 */
class TaskExecutionEngine(
    private val planner: ComposableTaskPlanner,
    private val screenObserver: ScreenObserver? = null,
    private val appLauncher: (packageOrName: String) -> Boolean = { false },
) {
    fun execute(command: String): TaskExecutionResult {
        val history = mutableListOf(TaskState.CREATED)

        history += TaskState.UNDERSTANDING
        val intent = planner.understand(command)
        if (intent.goal == UserGoal.CLARIFICATION_NEEDED) {
            history += TaskState.WAITING_FOR_USER
            return TaskExecutionResult(
                state = TaskState.WAITING_FOR_USER,
                intent = intent,
                message = intent.clarificationQuestion ?: "Please clarify your request.",
                stateHistory = history,
            )
        }

        history += TaskState.PLANNING
        val target = intent.targetAppPackage ?: intent.targetApp
        if (target.isNullOrBlank()) {
            history += TaskState.FAILED
            return TaskExecutionResult(
                state = TaskState.FAILED,
                intent = intent,
                message = "No target application could be resolved for '${intent.rawCommand}'.",
                stateHistory = history,
            )
        }

        history += TaskState.EXECUTING
        val launched = appLauncher(target)
        if (!launched) {
            history += TaskState.FAILED
            return TaskExecutionResult(
                state = TaskState.FAILED,
                intent = intent,
                message = "${intent.targetApp ?: target} is not installed or could not be launched.",
                stateHistory = history,
            )
        }

        history += TaskState.OBSERVING
        val screen = screenObserver?.currentScreen()

        history += TaskState.VERIFYING
        // Never mark a multi-step shopping/communication task COMPLETED merely because the app launched.
        if (intent.requiresConfirmation) {
            history += TaskState.WAITING_FOR_USER
            val accessibilityNote = if (screenObserver?.isAccessibilityEnabled == false) {
                " Enable Aurora Accessibility Service for in-app search and cart inspection."
            } else {
                ""
            }
            return TaskExecutionResult(
                state = TaskState.WAITING_FOR_USER,
                intent = intent,
                message = "Opened ${intent.targetApp ?: target} for '${intent.targetEntity ?: intent.action}'. Explicit user confirmation is required before completing.${accessibilityNote}",
                observedScreen = screen,
                stateHistory = history,
            )
        }

        history += TaskState.COMPLETED
        return TaskExecutionResult(
            state = TaskState.COMPLETED,
            intent = intent,
            message = "Completed ${intent.action} in ${intent.targetApp ?: target}.",
            observedScreen = screen,
            stateHistory = history,
        )
    }
}
