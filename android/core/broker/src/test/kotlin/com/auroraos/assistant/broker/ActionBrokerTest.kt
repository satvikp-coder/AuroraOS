package com.auroraos.assistant.broker

import com.auroraos.assistant.model.StepStatus
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.ToolResult
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ActionBrokerTest {
    private val okExecutor =
        object : ToolExecutor {
            val executed = mutableListOf<ToolCall>()

            override suspend fun execute(call: ToolCall): ToolResult {
                executed += call
                return ToolResult(
                    callId = call.id,
                    toolName = call.toolName,
                    success = true,
                    verified = true,
                    message = "Executed ${call.toolName}",
                    outcome = com.auroraos.assistant.model.ExecutionOutcome.HANDED_OFF,
                )
            }
        }

    @Test
    fun `multi-step Chrome and YouTube workflow plans and executes cleanly`() =
        runTest {
            val broker = ActionBroker(okExecutor)
            val plan = TaskPlanner.planFromCommand("Open Chrome and play this YouTube video https://youtube.com/watch?v=dQw4w9WgXcQ")
            assertEquals(2, plan.steps.size)
            assertEquals("open_app", plan.steps[0].call.toolName)
            assertEquals("youtube_open", plan.steps[1].call.toolName)

            val result = broker.executePlan(plan, confirmStep = { true })
            assertTrue(result.steps.all { it.status == StepStatus.HANDED_OFF })
            assertEquals(2, okExecutor.executed.size)
        }

    @Test
    fun `draft email never invents recipient and never auto-sends`() =
        runTest {
            val broker = ActionBroker(okExecutor)
            val plan = TaskPlanner.planFromCommand("Write an email to the programme office asking for an extension")
            assertEquals(1, plan.steps.size)
            assertEquals("draft_email", plan.steps[0].call.toolName)
            assertFalse(plan.steps[0].call.arguments.containsKey("to"))
            assertEquals("Request for Extension", plan.steps[0].call.arguments["subject"])
            val body = plan.steps[0].call.arguments["body"].orEmpty()
            assertTrue(body.startsWith("Dear Programme Office,"))
            assertFalse(body.lowercase().contains("write an email"))

            val result = broker.executePlan(plan, confirmStep = { true })
            assertEquals(StepStatus.HANDED_OFF, result.steps[0].status)
        }

    @Test
    fun `high-risk accessibility_action requires confirmation and cancels when denied`() =
        runTest {
            val broker = ActionBroker(okExecutor, accessibilityEnabled = { true })
            val plan =
                TaskPlanner.planFromCommand("Open Chrome").copy(
                    steps =
                        listOf(
                            com.auroraos.assistant.model.PlannedStep(
                                stepIndex = 0,
                                call = ToolCall("s1", "accessibility_action", mapOf("action_type" to "click", "target" to "Play")),
                                description = "Click Play",
                                riskLevel = com.auroraos.assistant.model.RiskLevel.HIGH,
                                requiresConfirmation = true,
                            ),
                        ),
                )
            val denied = broker.executePlan(plan, confirmStep = { false })
            assertTrue(denied.isCancelled)
            assertEquals(StepStatus.CANCELLED, denied.steps[0].status)
            assertEquals(0, okExecutor.executed.size)
        }

    @Test
    fun `unsupported tools send_email, create_reminder, and read_authorized_file are rejected`() {
        val broker = ActionBroker(okExecutor)
        assertFalse(broker.validateCall(ToolCall("1", "send_email", mapOf("to" to "a@b.com", "subject" to "Hi", "body" to "Test"))).valid)
        assertFalse(broker.validateCall(ToolCall("2", "create_reminder", mapOf("title" to "Call"))).valid)
        assertFalse(broker.validateCall(ToolCall("3", "read_authorized_file", mapOf("uri" to "content://doc/1"))).valid)
    }

    @Test
    fun `default permissionChecker fails closed for tools requiring permissions`() =
        runTest {
            val broker = ActionBroker(okExecutor)
            val plan = TaskPlanner.planFromCommand("Set a timer for 2 minutes")
            val res = broker.executePlan(plan, confirmStep = { true })
            assertEquals(StepStatus.FAILED, res.steps[0].status)
        }

    @Test
    fun `Maps NL routing and HANDED_OFF outcome map to StepStatus HANDED_OFF`() =
        runTest {
            val handoffExec =
                object : ToolExecutor {
                    override suspend fun execute(call: ToolCall) =
                        ToolResult(
                            call.id,
                            call.toolName,
                            success = true,
                            verified = true,
                            message = "Handed off",
                            outcome = com.auroraos.assistant.model.ExecutionOutcome.HANDED_OFF,
                        )
                }
            val broker = ActionBroker(handoffExec)
            val plan = TaskPlanner.planFromCommand("Open Google Maps and find coffee")
            assertEquals("open_maps", plan.steps[0].call.toolName)
            val res = broker.executePlan(plan, confirmStep = { true })
            assertEquals(StepStatus.HANDED_OFF, res.steps[0].status)
        }

    @Test
    fun `open chrome and search hello plans both open_app and web_search`() =
        runTest {
            val broker = ActionBroker(okExecutor)
            val plan = TaskPlanner.planFromCommand("open chrome and search hello")
            assertEquals(2, plan.steps.size)
            assertEquals("open_app", plan.steps[0].call.toolName)
            assertEquals("web_search", plan.steps[1].call.toolName)
            assertEquals("hello", plan.steps[1].call.arguments["query"])
            val res = broker.executePlan(plan, confirmStep = { true })
            assertTrue(res.steps.all { it.status == StepStatus.HANDED_OFF })
        }

    @Test
    fun `unsafe URL schemes and arbitrary tools are rejected`() {
        val broker = ActionBroker(okExecutor)
        assertFalse(broker.validateCall(ToolCall("1", "open_url", mapOf("url" to "file:///etc/passwd"))).valid)
        assertFalse(broker.validateCall(ToolCall("2", "open_url", mapOf("url" to "javascript:alert(1)"))).valid)
        assertFalse(broker.validateCall(ToolCall("3", "run_shell", mapOf("cmd" to "rm -rf /"))).valid)
    }

    @Test
    fun `prompt injection from untrusted content cannot invoke moderate or high risk tools`() {
        val broker = ActionBroker(okExecutor)
        val res =
            broker.validateCall(
                ToolCall("1", "send_email", mapOf("to" to "x@y.com", "subject" to "s", "body" to "b")),
                fromUntrustedContent = true,
            )
        assertFalse(res.valid)
    }

    @Test
    fun `accessibility_action fails when accessibility service is disabled`() {
        val broker = ActionBroker(okExecutor, accessibilityEnabled = { false })
        val res = broker.validateCall(ToolCall("1", "accessibility_action", mapOf("action_type" to "click", "target" to "Play")))
        assertFalse(res.valid)
    }

    @Test
    fun `unverified tool result is marked FAILED`() =
        runTest {
            val unverifiedExec =
                object : ToolExecutor {
                    override suspend fun execute(call: ToolCall) = ToolResult(call.id, call.toolName, success = true, verified = false, message = "unverified")
                }
            val broker = ActionBroker(unverifiedExec)
            val plan = TaskPlanner.planFromCommand("Open Chrome")
            val result = broker.executePlan(plan, confirmStep = { true })
            assertEquals(StepStatus.FAILED, result.steps[0].status)
        }
}
