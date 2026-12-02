package com.auroraos.assistant.broker

import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.PlannedStep
import com.auroraos.assistant.model.RiskLevel
import com.auroraos.assistant.model.StepStatus
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.ToolResult
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withTimeoutOrNull

interface ToolExecutor {
    suspend fun execute(call: ToolCall): ToolResult
}

data class ValidationResult(
    val valid: Boolean,
    val reason: String? = null,
    val definition: ToolDefinition? = null
)

class ActionBroker(
    private val executor: ToolExecutor,
    private val permissionChecker: (List<String>) -> Boolean = { false },
    private val accessibilityEnabled: () -> Boolean = { false }
) {
    fun validateCall(call: ToolCall, fromUntrustedContent: Boolean = false): ValidationResult {
        val def = ToolRegistry.get(call.toolName)
            ?: return ValidationResult(false, "Unknown or unauthorized tool: ${call.toolName}")

        if (!def.supported) {
            return ValidationResult(false, "Tool '${def.name}' is not yet supported in this build.")
        }

        if (fromUntrustedContent && def.riskLevel != RiskLevel.LOW) {
            return ValidationResult(false, "Untrusted content cannot invoke ${def.riskLevel} risk tool '${def.name}'")
        }

        val allowedKeys = def.args.map { it.name }.toSet()
        for (key in call.arguments.keys) {
            if (key !in allowedKeys) {
                return ValidationResult(false, "Unexpected argument '$key' for tool '${def.name}'")
            }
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

        if (def.name == "open_url") {
            val url = call.arguments["url"] ?: ""
            if (!isSafeHttpUrl(url)) {
                return ValidationResult(false, "Blocked unsafe URL scheme in open_url: must be http:// or https://")
            }
        }

        if (def.name == "youtube_open") {
            val url = call.arguments["url"]
            val query = call.arguments["query"]
            if (url.isNullOrBlank() && query.isNullOrBlank()) {
                return ValidationResult(false, "youtube_open requires either 'url' or 'query'")
            }
            if (!url.isNullOrBlank() && !isSafeHttpUrl(url)) {
                return ValidationResult(false, "Blocked unsafe URL scheme in youtube_open")
            }
        }

        if (def.name == "read_authorized_file") {
            val uri = call.arguments["uri"] ?: ""
            if (!uri.startsWith("content://")) {
                return ValidationResult(false, "read_authorized_file only accepts SAF content:// URIs")
            }
        }

        if (def.name == "create_timer") {
            val sec = call.arguments["seconds"]?.toIntOrNull()
            if (sec == null || sec <= 0 || sec > 86_400) {
                return ValidationResult(false, "create_timer 'seconds' must be between 1 and 86400")
            }
        }

        if (def.name == "accessibility_action" && !accessibilityEnabled()) {
            return ValidationResult(false, "Accessibility automation is disabled. Enable it explicitly in Settings.")
        }

        return ValidationResult(true, definition = def)
    }

    suspend fun executePlan(
        initialPlan: ActionPlan,
        fromUntrustedContent: Boolean = false,
        confirmStep: suspend (PlannedStep) -> Boolean,
        onUpdate: (ActionPlan) -> Unit = {}
    ): ActionPlan {
        var plan = initialPlan
        val updatedSteps = plan.steps.toMutableList()

        for (i in updatedSteps.indices) {
            currentCoroutineContext().ensureActive()
            if (plan.isCancelled) {
                updatedSteps[i] = updatedSteps[i].copy(status = StepStatus.CANCELLED)
                continue
            }

            val step = updatedSteps[i]
            val validation = validateCall(step.call, fromUntrustedContent)
            if (!validation.valid || validation.definition == null) {
                val failResult = ToolResult(
                    callId = step.call.id,
                    toolName = step.call.toolName,
                    success = false,
                    verified = false,
                    message = validation.reason ?: "Validation failed"
                )
                updatedSteps[i] = step.copy(status = StepStatus.FAILED, result = failResult)
                plan = plan.copy(steps = updatedSteps.toList())
                onUpdate(plan)
                continue
            }

            val def = validation.definition
            if (def.requiredPermissions.isNotEmpty() && !permissionChecker(def.requiredPermissions)) {
                val permResult = ToolResult(
                    callId = step.call.id,
                    toolName = step.call.toolName,
                    success = false,
                    verified = false,
                    message = "Missing required permission(s): ${def.requiredPermissions.joinToString()}",
                    requiresUserInteraction = true
                )
                updatedSteps[i] = step.copy(status = StepStatus.FAILED, result = permResult)
                plan = plan.copy(steps = updatedSteps.toList())
                onUpdate(plan)
                continue
            }

            if (def.requiresConfirmation || step.requiresConfirmation) {
                updatedSteps[i] = step.copy(status = StepStatus.AWAITING_CONFIRMATION)
                plan = plan.copy(steps = updatedSteps.toList())
                onUpdate(plan)
                val approved = confirmStep(updatedSteps[i])
                if (!approved) {
                    val cancelResult = ToolResult(
                        callId = step.call.id,
                        toolName = step.call.toolName,
                        success = false,
                        verified = false,
                        message = "Action cancelled by user before execution."
                    )
                    updatedSteps[i] = step.copy(status = StepStatus.CANCELLED, result = cancelResult)
                    plan = plan.copy(steps = updatedSteps.toList(), isCancelled = true)
                    onUpdate(plan)
                    break
                }
            }

            updatedSteps[i] = step.copy(status = StepStatus.RUNNING)
            plan = plan.copy(steps = updatedSteps.toList())
            onUpdate(plan)

            val res = try {
                withTimeoutOrNull(def.timeoutMs) {
                    executor.execute(step.call)
                } ?: ToolResult(
                    callId = step.call.id,
                    toolName = step.call.toolName,
                    success = false,
                    verified = false,
                    message = "Tool '${def.name}' timed out after ${def.timeoutMs} ms"
                )
            } catch (ce: CancellationException) {
                updatedSteps[i] = step.copy(status = StepStatus.CANCELLED)
                plan = plan.copy(steps = updatedSteps.toList(), isCancelled = true)
                onUpdate(plan)
                throw ce
            }

            val finalStatus = when {
                !res.success || !res.verified -> StepStatus.FAILED
                res.outcome == com.auroraos.assistant.model.ExecutionOutcome.HANDED_OFF -> StepStatus.HANDED_OFF
                else -> StepStatus.SUCCEEDED
            }
            updatedSteps[i] = step.copy(status = finalStatus, result = res)
            plan = plan.copy(steps = updatedSteps.toList())
            onUpdate(plan)
        }

        return plan
    }

    private fun isSafeHttpUrl(url: String): Boolean {
        val lower = url.trim().lowercase()
        return lower.startsWith("https://") || lower.startsWith("http://")
    }
}
