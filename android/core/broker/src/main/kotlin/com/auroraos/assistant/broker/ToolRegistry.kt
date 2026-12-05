package com.auroraos.assistant.broker

import com.auroraos.assistant.model.RiskLevel

data class ArgSpec(
    val name: String,
    val required: Boolean = true,
    val maxLength: Int = 512,
)

data class ToolDefinition(
    val name: String,
    val description: String,
    val args: List<ArgSpec>,
    val riskLevel: RiskLevel,
    val requiresConfirmation: Boolean,
    val requiredPermissions: List<String> = emptyList(),
    val timeoutMs: Long = 10_000L,
    val supported: Boolean = true,
)

object ToolRegistry {
    private val tools: Map<String, ToolDefinition> =
        listOf(
            ToolDefinition(
                name = "find_apps",
                description = "Discover launchable installed applications matching a query.",
                args = listOf(ArgSpec("query", required = false, maxLength = 128)),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "open_app",
                description = "Launch an installed application by name or package.",
                args =
                    listOf(
                        ArgSpec("app_name", required = false, maxLength = 128),
                        ArgSpec("package_name", required = false, maxLength = 256),
                    ),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "open_url",
                description = "Open an http/https URL in Chrome or the default browser.",
                args =
                    listOf(
                        ArgSpec("url", required = true, maxLength = 2048),
                        ArgSpec("browser", required = false, maxLength = 64),
                    ),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "web_search",
                description = "Open a web search query in Chrome or the default browser.",
                args =
                    listOf(
                        ArgSpec("query", required = true, maxLength = 512),
                        ArgSpec("browser", required = false, maxLength = 64),
                    ),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "youtube_open",
                description = "Open a YouTube video URL or search YouTube.",
                args =
                    listOf(
                        ArgSpec("url", required = false, maxLength = 2048),
                        ArgSpec("query", required = false, maxLength = 512),
                    ),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "draft_email",
                description = "Prepare an email draft and open the installed email app compose screen. Never sends automatically.",
                args =
                    listOf(
                        ArgSpec("to", required = false, maxLength = 256),
                        ArgSpec("subject", required = true, maxLength = 256),
                        ArgSpec("body", required = true, maxLength = 4096),
                    ),
                riskLevel = RiskLevel.MODERATE,
                requiresConfirmation = false,
                supported = true,
            ),
            ToolDefinition(
                name = "send_email",
                description = "Send an email (requires explicit user confirmation).",
                args =
                    listOf(
                        ArgSpec("to", required = true, maxLength = 256),
                        ArgSpec("subject", required = true, maxLength = 256),
                        ArgSpec("body", required = true, maxLength = 4096),
                    ),
                riskLevel = RiskLevel.HIGH,
                requiresConfirmation = true,
                supported = false,
            ),
            ToolDefinition(
                name = "create_timer",
                description = "Create a countdown timer in the system Clock app.",
                args =
                    listOf(
                        ArgSpec("seconds", required = true, maxLength = 16),
                        ArgSpec("label", required = false, maxLength = 128),
                    ),
                riskLevel = RiskLevel.MODERATE,
                requiresConfirmation = false,
                requiredPermissions = listOf("com.android.alarm.permission.SET_ALARM"),
            ),
            ToolDefinition(
                name = "create_reminder",
                description = "Create a reminder entry.",
                args =
                    listOf(
                        ArgSpec("title", required = true, maxLength = 256),
                        ArgSpec("when", required = false, maxLength = 128),
                    ),
                riskLevel = RiskLevel.MODERATE,
                requiresConfirmation = false,
                supported = false,
            ),
            ToolDefinition(
                name = "open_settings",
                description = "Open a specific Android system settings screen.",
                args = listOf(ArgSpec("section", required = true, maxLength = 64)),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "open_maps",
                description = "Open Maps to search or navigate to a location.",
                args = listOf(ArgSpec("query", required = true, maxLength = 256)),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "read_authorized_file",
                description = "Read a user-selected document via Storage Access Framework content URI.",
                args = listOf(ArgSpec("uri", required = true, maxLength = 2048)),
                riskLevel = RiskLevel.MODERATE,
                requiresConfirmation = false,
                supported = false,
            ),
            ToolDefinition(
                name = "media_search",
                description = "Open media search results in an installed media app; never claims playback.",
                args =
                    listOf(
                        ArgSpec("query", required = true, maxLength = 512),
                        ArgSpec("app_name", required = true, maxLength = 64),
                    ),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
            ),
            ToolDefinition(
                name = "await_foreground",
                description = "Wait briefly for the requested foreground package using Accessibility observation.",
                args = listOf(ArgSpec("package_name", required = true, maxLength = 256)),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
                timeoutMs = 6_000L,
            ),
            ToolDefinition(
                name = "observe_screen",
                description = "Read a fresh bounded semantic snapshot of the requested foreground app.",
                args = listOf(ArgSpec("package_name", required = true, maxLength = 256)),
                riskLevel = RiskLevel.LOW,
                requiresConfirmation = false,
                timeoutMs = 4_000L,
            ),
            ToolDefinition(
                name = "screen_click",
                description = "Click an observed semantic control in a scoped foreground package; never uses coordinates.",
                args =
                    listOf(
                        ArgSpec("package_name", required = true, maxLength = 256),
                        ArgSpec("target", required = true, maxLength = 256),
                        ArgSpec("expected", required = false, maxLength = 32),
                    ),
                riskLevel = RiskLevel.MODERATE,
                requiresConfirmation = false,
                timeoutMs = 5_000L,
            ),
            ToolDefinition(
                name = "screen_input",
                description = "Enter non-secret text into an observed editable control in a scoped foreground package.",
                args =
                    listOf(
                        ArgSpec("package_name", required = true, maxLength = 256),
                        ArgSpec("target", required = true, maxLength = 256),
                        ArgSpec("text", required = true, maxLength = 512),
                    ),
                riskLevel = RiskLevel.MODERATE,
                requiresConfirmation = false,
                timeoutMs = 5_000L,
            ),
            ToolDefinition(
                name = "accessibility_action",
                description = "Legacy confirmed scoped UI automation action via the optional Accessibility Service.",
                args =
                    listOf(
                        ArgSpec("action_type", required = true, maxLength = 64),
                        ArgSpec("target", required = true, maxLength = 256),
                        ArgSpec("text", required = false, maxLength = 512),
                        ArgSpec("package_name", required = false, maxLength = 256),
                    ),
                riskLevel = RiskLevel.HIGH,
                requiresConfirmation = true,
            ),
        ).associateBy { it.name }

    fun get(name: String): ToolDefinition? = tools[name]

    fun all(): Collection<ToolDefinition> = tools.values
}
