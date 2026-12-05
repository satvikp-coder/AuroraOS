package com.auroraos.assistant.broker

import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.PlannedStep
import com.auroraos.assistant.model.RiskLevel
import com.auroraos.assistant.model.ToolCall
import java.util.UUID

object TaskPlanner {
    private val URL_REGEX = Regex("""https?://[^\s]+""", RegexOption.IGNORE_CASE)
    private val EMAIL_REGEX = Regex("""[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}""")
    private val TIMER_MIN_REGEX = Regex("""(\d+)\s*(?:min|minute|minutes)\b""", RegexOption.IGNORE_CASE)
    private val TIMER_SEC_REGEX = Regex("""(\d+)\s*(?:sec|second|seconds)\b""", RegexOption.IGNORE_CASE)

    fun planFromCommand(command: String): ActionPlan {
        val trimmed = command.trim()
        val lower = trimmed.lowercase()
        val steps = mutableListOf<PlannedStep>()
        var idx = 0

        fun addStep(
            tool: String,
            args: Map<String, String>,
            desc: String,
            targetApp: String? = null,
        ) {
            val def = ToolRegistry.get(tool)
            steps +=
                PlannedStep(
                    stepIndex = idx++,
                    call = ToolCall(id = "${tool}_$idx", toolName = tool, arguments = args),
                    description = desc,
                    riskLevel = def?.riskLevel ?: RiskLevel.HIGH,
                    requiresConfirmation = def?.requiresConfirmation ?: true,
                    targetApp = targetApp,
                )
        }

        val urlMatch = URL_REGEX.find(trimmed)?.value

        when {
            lower.contains("youtube") -> {
                if (Regex("""(?i)^(?:please\s+)?(?:open|launch|start)\s+youtube$""").matches(trimmed)) {
                    addStep("open_app", mapOf("app_name" to "YouTube"), "Open YouTube", "YouTube")
                    return ActionPlan(
                        UUID.randomUUID().toString(),
                        trimmed,
                        "Launch YouTube",
                        steps,
                        expectedOutcome = "YouTube is foregrounded or explicitly handed off",
                    )
                }
                if (lower.contains("chrome")) {
                    addStep("open_app", mapOf("app_name" to "Chrome"), "Open Chrome", "Chrome")
                }
                if (urlMatch != null) {
                    addStep("youtube_open", mapOf("url" to urlMatch), "Open YouTube video URL", "YouTube")
                } else {
                    val q =
                        trimmed
                            .replace(Regex("""(?i)\b(open|chrome|and|play|search|on|for|youtube|video)\b"""), " ")
                            .replace(Regex("""\s+"""), " ")
                            .trim()
                            .ifEmpty { trimmed }
                    addStep("youtube_open", mapOf("query" to q), "Search YouTube for '$q'", "YouTube")
                }
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Open YouTube workflow",
                    steps = steps,
                )
            }

            lower.contains("email") || lower.contains("mail") -> {
                val (to, subject, body) = composeEmailDraft(trimmed)
                val args =
                    buildMap {
                        if (to.isNotEmpty()) put("to", to)
                        put("subject", subject)
                        put("body", body)
                    }
                addStep("draft_email", args, "Draft email: $subject", "Email")
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Draft email for user review",
                    steps = steps,
                )
            }

            lower.contains("timer") -> {
                val mins = TIMER_MIN_REGEX.find(trimmed)?.groupValues?.get(1)?.toIntOrNull()
                val secs = TIMER_SEC_REGEX.find(trimmed)?.groupValues?.get(1)?.toIntOrNull()
                val totalSec = (mins?.times(60) ?: secs ?: 60).coerceIn(1, 86_400)
                addStep(
                    "create_timer",
                    mapOf("seconds" to totalSec.toString(), "label" to "Aurora Timer"),
                    "Set timer for $totalSec seconds",
                    "Clock",
                )
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Create countdown timer",
                    steps = steps,
                )
            }

            lower.contains("maps") || lower.startsWith("directions to ") || lower.startsWith("navigate to ") -> {
                if (Regex("""(?i)^(?:please\s+)?(?:open|launch|start)\s+(?:google\s+)?maps$""").matches(trimmed)) {
                    addStep("open_app", mapOf("app_name" to "Maps"), "Open Maps", "Maps")
                    return ActionPlan(
                        UUID.randomUUID().toString(),
                        trimmed,
                        "Launch Maps",
                        steps,
                        expectedOutcome = "Maps is foregrounded or explicitly handed off",
                    )
                }
                val q =
                    trimmed
                        .replace(Regex("""(?i)^(open\s+(google\s+)?maps(\s+and\s+(search|find))?|directions\s+to|navigate\s+to)\s*"""), "")
                        .trim()
                        .ifEmpty { "Maps" }
                addStep("open_maps", mapOf("query" to q), "Open Maps for '$q'", "Maps")
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Open Maps workflow",
                    steps = steps,
                )
            }

            lower.contains("settings") || lower.contains("wi-fi") || lower.contains("wifi") || lower.contains("bluetooth") -> {
                val section =
                    when {
                        lower.contains("wi-fi") || lower.contains("wifi") -> "wifi"
                        lower.contains("bluetooth") -> "bluetooth"
                        else -> "general"
                    }
                addStep("open_settings", mapOf("section" to section), "Open Android $section settings", "Settings")
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Open system settings",
                    steps = steps,
                )
            }

            urlMatch != null -> {
                addStep("open_url", mapOf("url" to urlMatch, "browser" to "Chrome"), "Open URL in browser", "Chrome")
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Open URL in browser",
                    steps = steps,
                )
            }

            lower.startsWith("search ") || lower.contains("search the web") ||
                (lower.contains("chrome") && lower.contains("search")) -> {
                val q =
                    trimmed
                        .replace(Regex("""(?i)\b(open|launch|chrome|and|search|the|web|for)\b"""), " ")
                        .replace(Regex("""\s+"""), " ")
                        .trim()
                        .ifEmpty { trimmed }
                if (lower.contains("chrome")) {
                    addStep("open_app", mapOf("app_name" to "Chrome"), "Open Chrome", "Chrome")
                }
                addStep("web_search", mapOf("query" to q, "browser" to "Chrome"), "Search web for '$q'", "Chrome")
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Web search in Chrome",
                    steps = steps,
                )
            }

            lower.startsWith("open ") || lower.startsWith("launch ") -> {
                val app = trimmed.replace(Regex("""(?i)^(open|launch)\s+"""), "").trim()
                addStep("open_app", mapOf("app_name" to app), "Open $app", app)
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "Launch application",
                    steps = steps,
                )
            }

            else -> {
                addStep("find_apps", mapOf("query" to trimmed), "Check matching apps or assist locally")
                return ActionPlan(
                    planId = UUID.randomUUID().toString(),
                    userCommand = trimmed,
                    understoodIntent = "General local assistance",
                    steps = steps,
                )
            }
        }
    }

    private fun composeEmailDraft(command: String): Triple<String, String, String> {
        val to = EMAIL_REGEX.find(command)?.value ?: ""
        val lower = command.lowercase()

        val recipientRole =
            Regex(
                """\bto\s+(?:the\s+|my\s+)?([a-zA-Z][a-zA-Z\s]{1,30}?)(?=\s+(?:about|asking|regarding|for|to|that|$))""",
                RegexOption.IGNORE_CASE,
            )
                .find(command)?.groupValues?.get(1)?.trim()
                ?.takeIf { !it.contains("@") && it.lowercase() !in setOf("me", "send", "write", "draft") }

        val salutation =
            if (!recipientRole.isNullOrBlank()) {
                val titled =
                    recipientRole.split(" ").joinToString(" ") { w ->
                        w.replaceFirstChar { if (it.isLowerCase()) it.titlecase() else it.toString() }
                    }
                "Dear $titled,"
            } else {
                "Hello,"
            }

        val topic =
            command
                .replace(EMAIL_REGEX, "")
                .replace(
                    Regex(
                        """(?i)\b(write|draft|compose|send|create|an|a|email|mail|please|to\s+(?:the\s+|my\s+)?[a-zA-Z\s]{1,30}?(?=\s+(?:about|asking|regarding|for|$)))\b""",
                    ),
                    " ",
                )
                .replace(Regex("""(?i)^\s*(about|regarding|asking\s+for|for|that)\s+"""), "")
                .replace(Regex("""\s+"""), " ")
                .trim()
                .replaceFirstChar { if (it.isLowerCase()) it.titlecase() else it.toString() }

        val (subject, bodyParagraph) =
            when {
                lower.contains("extension") ->
                    "Request for Extension" to
                        "I am writing to respectfully request an extension for my upcoming submission. Please let me know if any additional details are needed."
                lower.contains("leave") || lower.contains("absent") || lower.contains("sick") ->
                    "Leave Request" to
                        "I am writing to inform you that I will need to take leave. I will ensure any pending work is covered and follow up upon my return."
                lower.contains("meeting") || lower.contains("schedule") || lower.contains("appointment") ->
                    "Meeting Request" to
                        "I would like to schedule a brief meeting at your convenience. Please let me know what time works best for you."
                topic.isNotBlank() ->
                    topic.take(60) to
                        "I am writing regarding $topic. Please let me know your thoughts or next steps at your convenience."
                else ->
                    "Follow-Up" to
                        "I am writing to follow up with you. Please let me know if there is anything you need from my side."
            }

        val body = "$salutation\n\n$bodyParagraph\n\nBest regards,"
        return Triple(to, subject, body)
    }
}
