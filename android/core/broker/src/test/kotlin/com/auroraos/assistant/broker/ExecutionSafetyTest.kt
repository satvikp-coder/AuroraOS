package com.auroraos.assistant.broker

import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.ExecutionOutcome
import com.auroraos.assistant.model.PlannedStep
import com.auroraos.assistant.model.RetryPolicy
import com.auroraos.assistant.model.RiskLevel
import com.auroraos.assistant.model.StepStatus
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.ToolResult
import kotlinx.coroutines.delay
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ExecutionSafetyTest {
    private fun step(
        index: Int,
        tool: String,
        args: Map<String, String>,
        dependsOn: Set<Int> = emptySet(),
        attempts: Int = 1,
    ) = PlannedStep(
        stepIndex = index,
        call = ToolCall("call_$index", tool, args),
        description = tool,
        riskLevel = RiskLevel.LOW,
        requiresConfirmation = false,
        retryPolicy = RetryPolicy(attempts, 1L),
        dependsOn = dependsOn,
    )

    private fun plan(vararg steps: PlannedStep) = ActionPlan("plan", "test", "test", steps.toList())

    @Test
    fun `failed prerequisite skips dependent steps`() =
        runTest {
            var executions = 0
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult {
                            executions++
                            return ToolResult(call.id, call.toolName, success = false, verified = false, message = "launch failed")
                        }
                    },
                )
            val result =
                broker.executePlan(
                    plan(
                        step(0, "open_app", mapOf("app_name" to "Example")),
                        step(1, "observe_screen", mapOf("package_name" to "com.example"), dependsOn = setOf(0), attempts = 2),
                    ),
                    confirmStep = { true },
                )
            assertEquals(1, executions)
            assertEquals(StepStatus.FAILED, result.steps[0].status)
            assertEquals(StepStatus.SKIPPED, result.steps[1].status)
        }

    @Test
    fun `executor exception becomes failure instead of leaving a running step`() =
        runTest {
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult = throw IllegalStateException("changed UI")
                    },
                )
            val result = broker.executePlan(plan(step(0, "open_app", mapOf("app_name" to "Example"))), confirmStep = { true })
            assertEquals(StepStatus.FAILED, result.steps.single().status)
            assertTrue(result.steps.single().failureReason!!.contains("changed UI"))
        }

    @Test
    fun `retry policy is bounded and stops after verified recovery`() =
        runTest {
            var attempts = 0
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult {
                            attempts++
                            return if (attempts == 1) {
                                ToolResult(call.id, call.toolName, false, false, "loading", retryable = true)
                            } else {
                                ToolResult(call.id, call.toolName, true, true, "observed")
                            }
                        }
                    },
                )
            val result = broker.executePlan(plan(step(0, "open_app", mapOf("app_name" to "Example"), attempts = 3)), confirmStep = { true })
            assertEquals(2, attempts)
            assertEquals(StepStatus.SUCCEEDED, result.steps.single().status)
        }

    @Test
    fun `timeout is failed and bounded by retry policy`() =
        runTest {
            var attempts = 0
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult {
                            attempts++
                            delay(10_000)
                            return ToolResult(call.id, call.toolName, true, true, "too late")
                        }
                    },
                )
            val timedStep = step(0, "open_app", mapOf("app_name" to "Example"), attempts = 2).copy(timeoutMs = 50)
            val result = broker.executePlan(plan(timedStep), confirmStep = { true })
            assertEquals(2, attempts)
            assertEquals(StepStatus.FAILED, result.steps.single().status)
            assertTrue(result.steps.single().result!!.message.contains("timed out"))
        }

    @Test
    fun `untrusted screen or web content cannot invoke even low risk tools`() {
        val broker =
            ActionBroker(
                object : ToolExecutor {
                    override suspend fun execute(call: ToolCall): ToolResult = error("not called")
                },
            )
        assertFalse(broker.validateCall(ToolCall("1", "open_app", mapOf("app_name" to "Chrome")), fromUntrustedContent = true).valid)
        assertFalse(broker.validateCall(ToolCall("2", "web_search", mapOf("query" to "safe")), fromUntrustedContent = true).valid)
    }

    @Test
    fun `message send click requires confirmation and denial prevents dispatch`() =
        runTest {
            var executions = 0
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult {
                            executions++
                            return ToolResult(call.id, call.toolName, true, true, "sent")
                        }
                    },
                    accessibilityEnabled = { true },
                )
            val click = step(0, "screen_click", mapOf("package_name" to "com.whatsapp", "target" to "Send"))
            val result = broker.executePlan(plan(click), confirmStep = { false })
            assertEquals(0, executions)
            assertTrue(result.isCancelled)
            assertEquals(StepStatus.CANCELLED, result.steps.single().status)
        }

    @Test
    fun `purchase payment and secret input are always rejected`() {
        val broker =
            ActionBroker(
                object : ToolExecutor {
                    override suspend fun execute(call: ToolCall): ToolResult = error("not called")
                },
                accessibilityEnabled = { true },
            )
        assertFalse(broker.validateCall(ToolCall("1", "screen_click", mapOf("package_name" to "com.shop", "target" to "Place order"))).valid)
        assertFalse(broker.validateCall(ToolCall("2", "screen_click", mapOf("package_name" to "com.shop", "target" to "Pay now"))).valid)
        assertFalse(broker.validateCall(ToolCall("3", "screen_input", mapOf("package_name" to "com.shop", "target" to "OTP", "text" to "123456"))).valid)
    }

    @Test
    fun `malformed packages and unsafe URLs fail closed`() {
        val broker =
            ActionBroker(
                object : ToolExecutor {
                    override suspend fun execute(call: ToolCall): ToolResult = error("not called")
                },
            )
        assertFalse(broker.validateCall(ToolCall("1", "observe_screen", mapOf("package_name" to "../../system"))).valid)
        assertFalse(broker.validateCall(ToolCall("2", "open_url", mapOf("url" to "https:///missing-host"))).valid)
        assertFalse(broker.validateCall(ToolCall("3", "open_url", mapOf("url" to "file:///private"))).valid)
    }

    @Test
    fun `handed off result is not marked succeeded`() =
        runTest {
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall) =
                            ToolResult(
                                call.id,
                                call.toolName,
                                true,
                                true,
                                "dispatched",
                                outcome = ExecutionOutcome.HANDED_OFF,
                            )
                    },
                )
            val result = broker.executePlan(plan(step(0, "web_search", mapOf("query" to "AuroraOS"))), confirmStep = { true })
            assertEquals(StepStatus.HANDED_OFF, result.steps.single().status)
        }

    @Test
    fun `resolved control policy catches disguised consequential controls and buy variants`() {
        assertTrue(AccessibilitySafetyPolicy.isAlwaysBlocked("Buy"))
        assertTrue(AccessibilitySafetyPolicy.isAlwaysBlocked("Confirm order"))
        assertTrue(AccessibilitySafetyPolicy.resolvedControlError("e", "com.example:id/delete Delete")!!.contains("not explicitly confirmed"))
        assertTrue(AccessibilitySafetyPolicy.resolvedControlError("search", "Pay now")!!.contains("blocked"))
        assertEquals(null, AccessibilitySafetyPolicy.resolvedControlError("Search", "com.example:id/search Search"))
        assertTrue(AccessibilitySafetyPolicy.isAlwaysBlocked("Send money"))
        assertTrue(AccessibilitySafetyPolicy.resolvedControlError("Send", "Send money")!!.contains("blocked"))
        assertTrue(AccessibilitySafetyPolicy.resolvedControlError("Send", "com.example:id/delete Delete")!!.contains("different consequential action"))
        assertEquals(null, AccessibilitySafetyPolicy.resolvedControlError("Send", "com.example:id/send Send photo"))
    }

    @Test
    fun `confirmed consequential dispatch is never retried automatically`() =
        runTest {
            var attempts = 0
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult {
                            attempts++
                            return ToolResult(call.id, call.toolName, false, false, "uncertain", retryable = true)
                        }
                    },
                    accessibilityEnabled = { true },
                )
            val click = step(0, "screen_click", mapOf("package_name" to "com.whatsapp", "target" to "Send"), attempts = 3)
            val result = broker.executePlan(plan(click), confirmStep = { true })
            assertEquals(1, attempts)
            assertEquals(StepStatus.FAILED, result.steps.single().status)
        }

    @Test
    fun `unconfirmed click post-dispatch exception is never repeated`() =
        runTest {
            var attempts = 0
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult {
                            attempts++
                            throw IllegalStateException("post-dispatch observer failed")
                        }
                    },
                    accessibilityEnabled = { true },
                )
            val click = step(0, "screen_click", mapOf("package_name" to "com.example", "target" to "Search"), attempts = 3)
            val result = broker.executePlan(plan(click), confirmStep = { true })
            assertEquals(1, attempts)
            assertEquals(StepStatus.FAILED, result.steps.single().status)
        }

    @Test
    fun `uncertain handoff blocks dependents except launch observation`() =
        runTest {
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall) =
                            ToolResult(
                                call.id,
                                call.toolName,
                                true,
                                true,
                                "handoff",
                                outcome = ExecutionOutcome.HANDED_OFF,
                            )
                    },
                    accessibilityEnabled = { true },
                )
            val result =
                broker.executePlan(
                    plan(
                        step(0, "screen_click", mapOf("package_name" to "com.example", "target" to "Search")),
                        step(1, "screen_input", mapOf("package_name" to "com.example", "target" to "Search", "text" to "cats"), dependsOn = setOf(0)),
                    ),
                    confirmStep = { true },
                )
            assertEquals(StepStatus.HANDED_OFF, result.steps[0].status)
            assertEquals(StepStatus.SKIPPED, result.steps[1].status)
        }

    @Test
    fun `cancelled plan never dispatches tools`() =
        runTest {
            var executions = 0
            val broker =
                ActionBroker(
                    object : ToolExecutor {
                        override suspend fun execute(call: ToolCall): ToolResult {
                            executions++
                            return ToolResult(call.id, call.toolName, true, true, "unexpected")
                        }
                    },
                )
            val result = broker.executePlan(plan(step(0, "open_app", mapOf("app_name" to "Example"))).copy(isCancelled = true), confirmStep = { true })
            assertEquals(0, executions)
            assertEquals(StepStatus.CANCELLED, result.steps.single().status)
        }
}
