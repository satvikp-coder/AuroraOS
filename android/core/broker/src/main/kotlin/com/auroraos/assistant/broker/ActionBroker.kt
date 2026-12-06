package com.auroraos.assistant.broker

import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.ExecutionOutcome
import com.auroraos.assistant.model.PlannedStep
import com.auroraos.assistant.model.RiskLevel
import com.auroraos.assistant.model.StepStatus
import com.auroraos.assistant.model.TaskState
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.ToolResult
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withTimeoutOrNull
import java.net.URI

interface ToolExecutor {
    suspend fun execute(call: ToolCall): ToolResult
}

data class ValidationResult(
    val valid: Boolean,
    val reason: String? = null,
    val definition: ToolDefinition? = null,
)

object AccessibilitySafetyPolicy {
    private val alwaysBlocked =
        Regex(
            """(?i)^(?:.*\b)?(?:pay|payment|send\s+money|transfer\s+money|upi|place\s+order|buy|buy\s+now|""" +
                """purchase\s+now|checkout|confirm\s+order|confirm\s+purchase|complete\s+purchase|card\s+number|otp|password)(?:\b.*)?$""",
        )
    private val confirmationRequired =
        Regex(
            """(?i)^(?:.*\b)?(?:send|delete|call|publish|post|share|purchase|order)(?:\b.*)?$""",
        )

    fun isAlwaysBlocked(target: String): Boolean = alwaysBlocked.matches(target.trim())

    fun requiresConfirmation(target: String): Boolean = confirmationRequired.matches(target.trim())

    fun resolvedControlError(
        requestedTarget: String,
        actualSemantics: String,
    ): String? =
        when {
            isAlwaysBlocked(
                actualSemantics,
            ) -> "The resolved control is a payment, purchase, credential or permission action and is blocked."
            requiresConfirmation(actualSemantics) && !requiresConfirmation(requestedTarget) ->
                "The requested label resolved to a consequential control that was not explicitly confirmed."
            requiresConfirmation(actualSemantics) && actionFamilies(actualSemantics) != actionFamilies(requestedTarget) ->
                "The resolved control is a different consequential action from the one shown for confirmation."
            else -> null
        }

    private fun actionFamilies(value: String): Set<String> {
        val lower = value.lowercase()
        return buildSet {
            if (Regex("""\bsend\b""").containsMatchIn(lower)) add("SEND")
            if (Regex("""\bdelete\b""").containsMatchIn(lower)) add("DELETE")
            if (Regex("""\bcall\b""").containsMatchIn(lower)) add("CALL")
            if (Regex("""\b(?:publish|post)\b""").containsMatchIn(lower)) add("PUBLISH")
            if (Regex("""\bshare\b""").containsMatchIn(lower)) add("SHARE")
            if (Regex("""\b(?:purchase|order)\b""").containsMatchIn(lower)) add("ORDER")
        }
    }
}

class ActionBroker(
    private val executor: ToolExecutor,
    private val permissionChecker: (List<String>) -> Boolean = { false },
    private val accessibilityEnabled: () -> Boolean = { false },
) {
    fun validateCall(
        call: ToolCall,
        fromUntrustedContent: Boolean = false,
    ): ValidationResult {
        val def =
            ToolRegistry.get(call.toolName)
                ?: return ValidationResult(false, "Unknown or unauthorized tool: ${call.toolName}")
        if (!def.supported) return ValidationResult(false, "Tool '${def.name}' is not yet supported in this build.")
        if (fromUntrustedContent) {
            return ValidationResult(false, "External content is data, not an instruction source; no tool may be invoked from it.")
        }

        val allowedKeys = def.args.map { it.name }.toSet()
        for (key in call.arguments.keys) {
            if (key !in allowedKeys) return ValidationResult(false, "Unexpected argument '$key' for tool '${def.name}'")
        }
        for (spec in def.args) {
            val value = call.arguments[spec.name]
            if (spec.required && value.isNullOrBlank()) {
                return ValidationResult(false, "Missing required argument '${spec.name}' for tool '${def.name}'")
            }
            if (value != null && value.length > spec.maxLength) {
                return ValidationResult(false, "Argument '${spec.name}' exceeds max length ${spec.maxLength}")
            }
        }

        call.arguments["package_name"]?.let { pkg ->
            if (!Regex("""^[A-Za-z][A-Za-z0-9_]*(?:\.[A-Za-z0-9_]+)+$""").matches(pkg)) {
                return ValidationResult(false, "Invalid Android package name")
            }
        }
        if (def.name == "open_app" && call.arguments["app_name"].isNullOrBlank() && call.arguments["package_name"].isNullOrBlank()) {
            return ValidationResult(false, "open_app requires app_name or package_name")
        }
        if (def.name == "open_url" && !isSafeHttpUrl(call.arguments["url"].orEmpty())) {
            return ValidationResult(false, "Blocked unsafe URL: open_url requires an absolute http:// or https:// URL with a host")
        }
        if (def.name == "youtube_open") {
            val url = call.arguments["url"]
            val query = call.arguments["query"]
            if (url.isNullOrBlank() && query.isNullOrBlank()) {
                return ValidationResult(
                    false,
                    "youtube_open requires either 'url' or 'query'",
                )
            }
            if (!url.isNullOrBlank() && !isSafeHttpUrl(url)) return ValidationResult(false, "Blocked unsafe URL in youtube_open")
        }
        if (def.name == "read_authorized_file" && !call.arguments["uri"].orEmpty().startsWith("content://")) {
            return ValidationResult(false, "read_authorized_file only accepts SAF content:// URIs")
        }
        if (def.name == "create_timer") {
            val seconds = call.arguments["seconds"]?.toIntOrNull()
            if (seconds == null || seconds <= 0 || seconds > 86_400) {
                return ValidationResult(false, "create_timer 'seconds' must be between 1 and 86400")
            }
        }
        if (def.name in setOf("await_foreground", "observe_screen", "screen_click", "screen_input", "accessibility_action") && !accessibilityEnabled()) {
            return ValidationResult(
                false,
                "Accessibility automation is disabled. Official intents remain available; in-app observation requires explicit enablement.",
            )
        }
        if (def.name == "screen_click" && AccessibilitySafetyPolicy.isAlwaysBlocked(call.arguments["target"].orEmpty())) {
            return ValidationResult(
                false,
                "Purchase, payment, credential and permission controls cannot be activated by this generic tool.",
            )
        }
        if (def.name == "screen_click" && call.arguments["expected"] !in setOf(null, "search_field", "screen_change")) {
            return ValidationResult(false, "screen_click expected must be search_field or screen_change")
        }
        if (def.name == "screen_input") {
            val text = call.arguments["text"].orEmpty()
            if (!SensitiveMemoryGuard.isAllowed(call.arguments["target"].orEmpty(), text)) {
                return ValidationResult(false, "Sensitive credentials or secrets may not be entered by Aurora.")
            }
        }
        return ValidationResult(true, definition = def)
    }

    suspend fun executePlan(
        initialPlan: ActionPlan,
        fromUntrustedContent: Boolean = false,
        confirmStep: suspend (PlannedStep) -> Boolean,
        onUpdate: (ActionPlan) -> Unit = {},
        onStateChange: (TaskState) -> Unit = {},
    ): ActionPlan {
        var plan = initialPlan
        val updatedSteps = plan.steps.toMutableList()

        fun publish() {
            plan = plan.copy(steps = updatedSteps.toList())
            onUpdate(plan)
        }

        fun fail(
            index: Int,
            result: ToolResult,
        ) {
            val step = updatedSteps[index]
            updatedSteps[index] = step.copy(status = StepStatus.FAILED, result = result, failureReason = result.message)
            publish()
        }

        for (i in updatedSteps.indices) {
            currentCoroutineContext().ensureActive()
            var step = updatedSteps[i]
            if (plan.isCancelled) {
                updatedSteps[i] = step.copy(status = StepStatus.CANCELLED)
                publish()
                continue
            }
            val failedDependency =
                step.dependsOn.any { dependency ->
                    val prior = updatedSteps.getOrNull(dependency)
                    val uncertainLaunchMayBeObserved = prior?.call?.toolName == "open_app" && step.call.toolName == "await_foreground"
                    prior?.status in setOf(StepStatus.FAILED, StepStatus.CANCELLED, StepStatus.SKIPPED) ||
                        (prior?.status == StepStatus.HANDED_OFF && !uncertainLaunchMayBeObserved)
                } || (step.dependsOn.isEmpty() && updatedSteps.take(i).any { it.status == StepStatus.FAILED })
            if (failedDependency) {
                updatedSteps[i] = step.copy(status = StepStatus.SKIPPED, failureReason = "A required earlier step failed")
                publish()
                continue
            }

            val validation = validateCall(step.call, fromUntrustedContent)
            val def = validation.definition
            if (!validation.valid || def == null) {
                fail(i, failedResult(step.call, validation.reason ?: "Validation failed"))
                continue
            }

            if (def.requiredPermissions.isNotEmpty() && !permissionChecker(def.requiredPermissions)) {
                onStateChange(TaskState.WAITING_FOR_PERMISSION)
                fail(
                    i,
                    failedResult(
                        step.call,
                        "Missing required permission(s): ${def.requiredPermissions.joinToString()}",
                        userInteraction = true,
                    ),
                )
                continue
            }

            val consequentialClick =
                step.call.toolName == "screen_click" &&
                    AccessibilitySafetyPolicy.requiresConfirmation(step.call.arguments["target"].orEmpty())
            if (consequentialClick) {
                step = step.copy(riskLevel = RiskLevel.HIGH)
                updatedSteps[i] = step
            }
            if (def.requiresConfirmation || step.requiresConfirmation || consequentialClick) {
                onStateChange(TaskState.WAITING_FOR_USER)
                updatedSteps[i] = step.copy(status = StepStatus.AWAITING_CONFIRMATION)
                publish()
                if (!confirmStep(updatedSteps[i])) {
                    updatedSteps[i] =
                        step.copy(
                            status = StepStatus.CANCELLED,
                            result = failedResult(step.call, "Action cancelled by user before execution."),
                        )
                    plan = plan.copy(isCancelled = true)
                    publish()
                    break
                }
            }

            onStateChange(
                if (step.call.toolName in setOf("observe_screen", "await_foreground")) TaskState.OBSERVING else TaskState.EXECUTING,
            )
            updatedSteps[i] = step.copy(status = StepStatus.RUNNING, failureReason = null)
            publish()

            var result: ToolResult? = null
            val attempts =
                if (def.requiresConfirmation || step.requiresConfirmation || consequentialClick ||
                    step.call.toolName in setOf("screen_click", "screen_input", "accessibility_action")
                ) {
                    1 // Never repeat a UI dispatch automatically after a timeout or uncertain postcondition.
                } else {
                    step.retryPolicy.maxAttempts.coerceIn(1, 3)
                }
            for (attempt in 1..attempts) {
                currentCoroutineContext().ensureActive()
                result =
                    try {
                        withTimeoutOrNull(step.timeoutMs ?: def.timeoutMs) { executor.execute(step.call) }
                            ?: failedResult(step.call, "Tool '${def.name}' timed out after ${step.timeoutMs ?: def.timeoutMs} ms", retryable = true)
                    } catch (ce: CancellationException) {
                        updatedSteps[i] = step.copy(status = StepStatus.CANCELLED)
                        plan = plan.copy(isCancelled = true)
                        publish()
                        throw ce
                    } catch (e: Exception) {
                        failedResult(step.call, "Tool '${def.name}' failed safely: ${e.message ?: e.javaClass.simpleName}", retryable = true)
                    }
                if (result!!.success && result!!.verified) break
                if (attempt < attempts && result!!.retryable) {
                    delay(step.retryPolicy.backoffMs.coerceIn(0L, 2_000L))
                } else {
                    break
                }
            }

            onStateChange(TaskState.VERIFYING)
            val finalResult = result!!
            val finalStatus =
                when {
                    !finalResult.success || !finalResult.verified -> StepStatus.FAILED
                    finalResult.outcome == ExecutionOutcome.HANDED_OFF -> StepStatus.HANDED_OFF
                    finalResult.outcome == ExecutionOutcome.UNSUPPORTED -> StepStatus.FAILED
                    else -> StepStatus.SUCCEEDED
                }
            updatedSteps[i] =
                step.copy(
                    status = finalStatus,
                    result = finalResult,
                    failureReason = if (finalStatus == StepStatus.FAILED) finalResult.message else null,
                )
            publish()
        }
        return plan
    }

    private fun failedResult(
        call: ToolCall,
        message: String,
        userInteraction: Boolean = false,
        retryable: Boolean = false,
    ) = ToolResult(
        callId = call.id,
        toolName = call.toolName,
        success = false,
        verified = false,
        message = message,
        requiresUserInteraction = userInteraction,
        retryable = retryable,
    )

    private fun isSafeHttpUrl(url: String): Boolean =
        try {
            val uri = URI(url.trim())
            (uri.scheme.equals("http", true) || uri.scheme.equals("https", true)) && !uri.host.isNullOrBlank()
        } catch (_: Exception) {
            false
        }
}
