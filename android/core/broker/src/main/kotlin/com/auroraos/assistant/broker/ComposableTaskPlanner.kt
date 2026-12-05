package com.auroraos.assistant.broker

import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.IntentRepresentation
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.PlannedStep
import com.auroraos.assistant.model.RetryPolicy
import com.auroraos.assistant.model.RiskLevel
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.UserGoal
import java.util.UUID

/** Deterministic, composable understanding and typed planning. It does not claim neural inference. */
class ComposableTaskPlanner(
    internal val appRegistry: AppDiscoveryRegistry,
    internal val memoryStore: MemoryStore = InMemoryMemoryStore(),
    private val isAccessibilityAvailable: () -> Boolean = { false },
) {
    fun understand(command: String): IntentRepresentation {
        val trimmed = command.trim()
        if (trimmed.isEmpty()) return clarification(command, "What would you like Aurora to help with?")
        val lower = trimmed.lowercase()

        if (lower.startsWith("continue ") || lower == "continue" || lower.contains("task i started earlier") || lower.contains("task we were working on")) {
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.RESUME_TASK,
                action = "review_interrupted_task",
                expectedOutcome = "A previous task is shown for review; no risky action resumes automatically.",
                clarificationQuestion = null,
            )
        }

        parseMemoryRequest(trimmed)?.let { return it }

        parseInstalledQuery(trimmed)?.let { return it }

        val sequentialCommands = trimmed.split(Regex("""\s+then\s+""", RegexOption.IGNORE_CASE), limit = 2)
        if (sequentialCommands.size == 2) {
            val first = understand(sequentialCommands[0])
            val second = understand(sequentialCommands[1])
            first.clarificationQuestion?.let { return clarification(trimmed, "For the first step: $it") }
            second.clarificationQuestion?.let { return clarification(trimmed, "For the second step: $it") }
            if (first.goal == UserGoal.REMEMBER || second.goal == UserGoal.REMEMBER || first.goal == UserGoal.RESUME_TASK || second.goal == UserGoal.RESUME_TASK) {
                return clarification(trimmed, "Please handle memory or task-resume requests separately from app actions.")
            }
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.MULTI_STEP_WORKFLOW,
                targetApp = first.targetApp,
                targetAppPackage = first.targetAppPackage,
                targetEntity = second.targetEntity ?: first.targetEntity,
                action = "multi_application_workflow",
                parameters = mapOf("subcommand_0" to sequentialCommands[0], "subcommand_1" to sequentialCommands[1]),
                constraints = first.constraints + second.constraints,
                rememberedPreferences = first.rememberedPreferences + second.rememberedPreferences,
                requiredCapabilities = first.requiredCapabilities + second.requiredCapabilities,
                preconditions = first.preconditions + second.preconditions,
                expectedOutcome = "${first.expectedOutcome} Then: ${second.expectedOutcome}",
                requiresConfirmation = first.requiresConfirmation || second.requiresConfirmation,
                requiresUserReview = first.requiresUserReview || second.requiresUserReview,
                confirmationReason = listOfNotNull(first.confirmationReason, second.confirmationReason).joinToString(" ").ifEmpty { null },
            )
        }

        val matches = appRegistry.matchAppsInCommand(trimmed)
        val firstPositionMatches = matches.filter { it.startIndex == matches.firstOrNull()?.startIndex }
        val ambiguousPackages = firstPositionMatches.map { it.app.packageName }.distinct()
        if (ambiguousPackages.size > 1) {
            return clarification(
                trimmed,
                "Several installed apps share that name. Which one do you mean: ${ambiguousPackages.joinToString()}?",
            )
        }
        if (matches.map { it.app.packageName }.distinct().size > 1) {
            return clarification(trimmed, "Which app should I handle first: ${matches.joinToString(" or ") { it.app.label }}?")
        }

        val appMatch = matches.firstOrNull()
        val resolvedApp = appMatch?.app
        val remainder = appMatch?.remainderCommand ?: trimmed
        val remLower = remainder.lowercase()
        val remembered = memoryStore.listAll().associate { "${it.category.name}:${it.key}" to it.value }

        if (resolvedApp == null && Regex("""(?i)^(?:please\s+)?(?:open|launch|start)\s+""").containsMatchIn(trimmed)) {
            val missing =
                trimmed.replace(Regex("""(?i)^(?:please\s+)?(?:open|launch|start)\s+"""), "")
                    .split(Regex("""(?i)\s+(?:and|then)\s+""")).first().trim()
            return clarification(trimmed, "I couldn't find an installed app named '$missing'. Which installed app should I use?")
        }

        if (containsAction(remLower, "order", "buy", "purchase", "add to cart")) {
            val entity = cleanEntity(remainder, Regex("""(?i)\b(?:order|buy|purchase|add\s+to\s+cart|some)\b"""))
            val preferredApp =
                resolvedApp ?: memoryStore.get(MemoryCategory.APP_ALIAS, "grocery shopping")
                    ?.let { appRegistry.findByPackage(it.value) ?: appRegistry.findByName(it.value) }
            if (preferredApp == null) {
                return clarification(trimmed, "Which installed shopping app should I use?")
            }
            if (entity.isEmpty()) {
                return clarification(trimmed, "Which product would you like to find in ${preferredApp.label}?")
            }
            val variantKey = "${entity.lowercase().replace(' ', '_')}_variant"
            val preferredVariant = memoryStore.get(MemoryCategory.PREFERENCE, variantKey)?.value
            val productQuery = listOfNotNull(entity, preferredVariant).joinToString(" ")
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.SHOPPING,
                targetApp = preferredApp.label,
                targetAppPackage = preferredApp.packageName,
                targetEntity = entity,
                action = "prepare_shopping_options",
                parameters = mapOf("product" to productQuery),
                constraints = setOf("Do not fabricate products, prices or stock", "Stop before purchase or payment"),
                rememberedPreferences = remembered,
                requiredCapabilities = setOf("app_launch", "screen_observation", "user_product_selection"),
                preconditions = setOf("App is installed", "Search controls must be observed before use"),
                expectedOutcome = "Real matching options are shown for user selection; no order is placed.",
                requiresConfirmation = true,
                requiresUserReview = true,
                confirmationReason = "A purchase or payment always requires a separate explicit confirmation.",
            )
        }

        if (remLower.contains("navigate") || remLower.contains("directions") || remLower.contains("nearest ")) {
            val destination =
                cleanEntity(
                    remainder,
                    Regex("""(?i)\b(?:navigate\s+to|directions\s+to|show\s+directions\s+to|find\s+the|find|the)\b"""),
                )
            if (destination.isEmpty()) return clarification(trimmed, "Where would you like directions to?")
            val maps = resolvedApp ?: appRegistry.findByName("Google Maps") ?: appRegistry.findByName("Maps")
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.NAVIGATE,
                targetApp = maps?.label ?: "Maps",
                targetAppPackage = maps?.packageName,
                targetEntity = destination,
                action = "open_maps",
                parameters = mapOf("query" to destination),
                requiredCapabilities = setOf("maps_intent"),
                expectedOutcome = "A Maps search or route request is handed off for user review; arrival is not claimed.",
            )
        }

        if (remLower.startsWith("message ") || remLower.contains("send message")) {
            val messagePattern = Regex("""(?i)^(?:message|send(?:\s+a)?\s+message(?:\s+to)?)\s+(.+?)(?:\s+that\s+(.+))?$""")
            val match = messagePattern.find(remainder)
            val recipient = match?.groupValues?.get(1)?.trim().orEmpty()
            val message = match?.groupValues?.getOrNull(2)?.trim().orEmpty()
            if (recipient.isEmpty()) return clarification(trimmed, "Who should the message be addressed to?")
            if (message.isEmpty()) return clarification(trimmed, "What should the message to $recipient say?")
            val messagingApp =
                resolvedApp ?: memoryStore.get(MemoryCategory.APP_ALIAS, "messaging")
                    ?.let { appRegistry.findByPackage(it.value) }
                    ?: return clarification(trimmed, "Which installed messaging app should I use?")
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.COMMUNICATE,
                targetApp = messagingApp.label,
                targetAppPackage = messagingApp.packageName,
                targetEntity = recipient,
                action = "prepare_message",
                parameters = mapOf("recipient" to recipient, "message" to message),
                constraints = setOf("Never send without explicit confirmation", "Do not read unrelated personal messages"),
                requiredCapabilities = setOf("app_launch", "screen_observation", "message_confirmation"),
                expectedOutcome = "Only a recipient search is attempted. The message body stays in temporary context and is not entered or sent by this plan.",
                requiresConfirmation = true,
                requiresUserReview = true,
                confirmationReason = "Sending a message is consequential and requires explicit confirmation.",
            )
        }

        if (remLower.contains("search") || remLower.contains("play ") || remLower.startsWith("find ")) {
            val query = extractQuery(remainder)
            if (query.isEmpty()) return clarification(trimmed, "What should I search for?")
            val defaultBrowser = memoryStore.get(MemoryCategory.PREFERENCE, "web_search_app")?.value ?: "Chrome"
            val target = resolvedApp ?: appRegistry.findByName(defaultBrowser)
            val isPlayback = remLower.contains("play ")
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.SEARCH,
                targetApp = target?.label ?: resolvedApp?.label ?: "Default browser",
                targetAppPackage = target?.packageName,
                targetEntity = query,
                action = if (isPlayback) "find_media" else "search_in_app",
                parameters = mapOf("query" to query),
                rememberedPreferences = remembered,
                requiredCapabilities = setOf("search_handoff_or_observed_ui"),
                preconditions = setOf("A supported intent or an observed search control is required"),
                expectedOutcome =
                    if (isPlayback) {
                        "Relevant media results are opened; actual playback is claimed only if observed."
                    } else {
                        "A real search is handed off or entered into an observed search field."
                    },
            )
        }

        if (resolvedApp != null && remainder.isEmpty()) {
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.LAUNCH_APP,
                targetApp = resolvedApp.label,
                targetAppPackage = resolvedApp.packageName,
                action = "open_app",
                parameters = mapOf("app_name" to resolvedApp.label),
                requiredCapabilities = setOf("app_launch"),
                expectedOutcome = "The requested app is foregrounded, or honestly reported as an unverified handoff.",
            )
        }

        val legacyPlan = TaskPlanner.planFromCommand(trimmed)
        val firstStep = legacyPlan.steps.firstOrNull()
        return IntentRepresentation(
            rawCommand = trimmed,
            goal =
                when (firstStep?.call?.toolName) {
                    "draft_email" -> UserGoal.DRAFT_CONTENT
                    "create_timer", "create_reminder" -> UserGoal.SCHEDULE
                    "open_settings" -> UserGoal.DEVICE_SETTINGS
                    else -> UserGoal.MULTI_STEP_WORKFLOW
                },
            targetApp = firstStep?.targetApp ?: resolvedApp?.label,
            targetAppPackage = resolvedApp?.packageName,
            targetEntity = firstStep?.call?.arguments?.get("query"),
            action = firstStep?.call?.toolName ?: "unknown",
            parameters = firstStep?.call?.arguments ?: emptyMap(),
            expectedOutcome = legacyPlan.expectedOutcome.ifEmpty { legacyPlan.understoodIntent },
            requiresConfirmation = firstStep?.requiresConfirmation ?: false,
            clarificationQuestion =
                if (firstStep?.call?.toolName == "find_apps") {
                    "I don't understand that request yet. What app or action would you like me to use?"
                } else {
                    null
                },
        )
    }

    fun plan(intent: IntentRepresentation): ActionPlan {
        if (intent.action == "multi_application_workflow") return planSequential(intent)
        val steps = mutableListOf<PlannedStep>()
        var index = 0

        fun add(
            tool: String,
            args: Map<String, String>,
            description: String,
            confirm: Boolean = false,
            retries: Int = 1,
            verification: String = "Tool-specific postcondition",
        ) {
            val def = ToolRegistry.get(tool)
            val previous = index - 1
            steps +=
                PlannedStep(
                    stepIndex = index,
                    call = ToolCall(id = "${tool}_${UUID.randomUUID()}", toolName = tool, arguments = args),
                    description = description,
                    riskLevel = def?.riskLevel ?: RiskLevel.HIGH,
                    requiresConfirmation = confirm || def?.requiresConfirmation == true,
                    targetApp = intent.targetApp,
                    requiredCapability = intent.requiredCapabilities.firstOrNull(),
                    preconditions = intent.preconditions,
                    verificationCondition = verification,
                    retryPolicy = RetryPolicy(maxAttempts = retries.coerceIn(1, 3), backoffMs = 250L),
                    timeoutMs = def?.timeoutMs,
                    dependsOn = if (previous >= 0) setOf(previous) else emptySet(),
                )
            index++
        }

        fun openApp() {
            val args =
                buildMap {
                    intent.targetApp?.let { put("app_name", it) }
                    intent.targetAppPackage?.let { put("package_name", it) }
                }
            add(
                "open_app",
                args,
                "Open ${intent.targetApp}",
                verification = "Foreground package matches or result remains explicitly HANDED_OFF",
            )
        }

        fun observe(description: String) {
            add(
                "observe_screen",
                mapOf("package_name" to intent.targetAppPackage.orEmpty()),
                description,
                retries = 2,
                verification = "A fresh bounded snapshot matches the requested foreground package",
            )
        }

        fun semanticSearch(query: String) {
            openApp()
            if (isAccessibilityAvailable() && intent.targetAppPackage != null) {
                val packageName = requireNotNull(intent.targetAppPackage)
                add("await_foreground", mapOf("package_name" to packageName), "Wait for ${intent.targetApp}", retries = 2)
                observe("Inspect the current screen")
                add(
                    "screen_click",
                    mapOf("package_name" to packageName, "target" to "search", "expected" to "search_field"),
                    "Find and activate the observed search control",
                    retries = 2,
                    verification = "Search field is observed after activation",
                )
                add(
                    "screen_input",
                    mapOf("package_name" to packageName, "target" to "search", "text" to query),
                    "Enter '$query' in the observed search field",
                    retries = 2,
                    verification = "The observed editable field contains the query",
                )
                observe("Inspect visible results; do not infer availability or prices")
            }
        }

        when (intent.goal) {
            UserGoal.LAUNCH_APP -> openApp()
            UserGoal.SHOPPING -> semanticSearch(intent.parameters.getValue("product"))
            UserGoal.COMMUNICATE -> semanticSearch(intent.parameters.getValue("recipient"))
            UserGoal.SEARCH -> {
                val query = intent.parameters.getValue("query")
                when {
                    intent.targetApp?.contains("YouTube", ignoreCase = true) == true ->
                        add(
                            "youtube_open",
                            mapOf("query" to query),
                            "Open YouTube results for '$query'",
                            verification = "YouTube intent dispatched; results/playback not inferred",
                        )
                    intent.targetApp?.contains("Spotify", ignoreCase = true) == true ->
                        add(
                            "media_search",
                            mapOf("query" to query, "app_name" to "Spotify"),
                            "Open Spotify results for '$query'",
                            verification = "Spotify search intent dispatched; playback not inferred",
                        )
                    isBrowser(intent.targetApp, intent.targetAppPackage) ->
                        add(
                            "web_search",
                            mapOf("query" to query, "browser" to intent.targetApp.orEmpty()),
                            "Search the web for '$query'",
                            verification = "Browser search intent dispatched; page content not inferred",
                        )
                    else -> semanticSearch(query)
                }
            }
            UserGoal.NAVIGATE ->
                add(
                    "open_maps",
                    mapOf("query" to intent.parameters.getValue("query")),
                    "Open Maps for '${intent.targetEntity}'",
                )
            UserGoal.DRAFT_CONTENT,
            UserGoal.SCHEDULE,
            UserGoal.DEVICE_SETTINGS,
            UserGoal.MULTI_STEP_WORKFLOW,
            -> {
                TaskPlanner.planFromCommand(intent.rawCommand).steps.forEach { legacy ->
                    val args = legacy.call.arguments
                    add(legacy.call.toolName, args, legacy.description, legacy.requiresConfirmation)
                }
            }
            else -> Unit
        }

        return ActionPlan(
            planId = UUID.randomUUID().toString(),
            userCommand = intent.rawCommand,
            understoodIntent = intent.action.replace('_', ' '),
            steps = steps,
            expectedOutcome = intent.expectedOutcome,
        )
    }

    private fun planSequential(intent: IntentRepresentation): ActionPlan {
        val combined = mutableListOf<PlannedStep>()
        listOf(intent.parameters.getValue("subcommand_0"), intent.parameters.getValue("subcommand_1")).forEach { subcommand ->
            val subPlan = plan(understand(subcommand))
            val offset = combined.size
            val previousOverall = combined.lastIndex
            subPlan.steps.forEach { step ->
                val dependencies = step.dependsOn.map { it + offset }.toMutableSet()
                if (step.dependsOn.isEmpty() && previousOverall >= 0) dependencies += previousOverall
                combined += step.copy(stepIndex = combined.size, dependsOn = dependencies)
            }
        }
        return ActionPlan(
            planId = UUID.randomUUID().toString(),
            userCommand = intent.rawCommand,
            understoodIntent = intent.action.replace('_', ' '),
            steps = combined,
            expectedOutcome = intent.expectedOutcome,
        )
    }

    private fun parseInstalledQuery(command: String): IntentRepresentation? {
        val match = Regex("""(?i)^(?:is|check whether|check if)\s+(.+?)\s+(?:is\s+)?installed\??$""").find(command.trim()) ?: return null
        val name = match.groupValues[1].removePrefix("my ").trim()
        val apps = appRegistry.findAllByName(name)
        return IntentRepresentation(
            rawCommand = command,
            goal = UserGoal.INFORMATION_RETRIEVAL,
            targetApp = apps.singleOrNull()?.label ?: name,
            targetAppPackage = apps.singleOrNull()?.packageName,
            action = "check_app_installed",
            parameters = mapOf("installed" to apps.isNotEmpty().toString(), "app_name" to name),
            expectedOutcome = "Answer from the current PackageManager-backed registry.",
            clarificationQuestion = if (apps.size > 1) "More than one installed app matches '$name'. Which package do you mean?" else null,
        )
    }

    private fun parseMemoryRequest(command: String): IntentRepresentation? {
        val alias = Regex("""(?i)^whenever\s+i\s+say\s+(.+?),?\s+use\s+(.+)$""").find(command)
        if (alias != null) {
            val key = alias.groupValues[1].trim()
            val appName = alias.groupValues[2].trim()
            val app = appRegistry.findByName(appName) ?: return clarification(command, "I couldn't find '$appName' installed. Which installed app should I use?")
            return memoryIntent(command, MemoryCategory.APP_ALIAS, key, app.packageName, "Use ${app.label} for '$key'")
        }
        if (!Regex("""(?i)^remember\b""").containsMatchIn(command)) return null
        val darkMode = Regex("""(?i)prefer\s+(dark|light)\s+mode""").find(command)
        if (darkMode != null) {
            return memoryIntent(
                command,
                MemoryCategory.PREFERENCE,
                "theme",
                darkMode.groupValues[0].removePrefix("prefer "),
                "Remember theme preference",
            )
        }
        val browser =
            Regex(
                """(?i)^remember\s+(?:that\s+)?use\s+(.+?)\s+(?:when|for)\s+(?:i\s+ask\s+you\s+to\s+)?search\s+the\s+web$""",
            ).find(command)
        if (browser != null) {
            val appName = browser.groupValues[1].trim()
            val app = appRegistry.findByName(appName) ?: return clarification(command, "I couldn't find '$appName' installed. Which browser should I use?")
            return memoryIntent(command, MemoryCategory.PREFERENCE, "web_search_app", app.label, "Remember web search app")
        }
        val variant = Regex("""(?i)^remember\s+(?:that\s+)?my\s+preferred\s+(.+?)\s+(?:is|=)\s+(.+)$""").find(command)
        if (variant != null) {
            val key = variant.groupValues[1].trim().lowercase().replace(' ', '_')
            return memoryIntent(command, MemoryCategory.PREFERENCE, key, variant.groupValues[2].trim(), "Remember approved preference")
        }
        val value = command.replace(Regex("""(?i)^remember\s+(?:that\s+)?"""), "").trim()
        if (value.isEmpty()) return clarification(command, "What would you like me to remember?")
        return memoryIntent(
            command,
            MemoryCategory.FACT,
            "explicit_fact_${System.currentTimeMillis()}",
            value,
            "Remember explicitly approved fact",
        )
    }

    private fun memoryIntent(
        command: String,
        category: MemoryCategory,
        key: String,
        value: String,
        action: String,
    ) = IntentRepresentation(
        rawCommand = command,
        goal = UserGoal.REMEMBER,
        action = action,
        parameters = mapOf("category" to category.name, "key" to key, "value" to value),
        constraints = setOf("Store only this explicitly approved, non-secret value"),
        expectedOutcome = "The approved memory is stored locally and can be inspected or deleted.",
    )

    private fun extractQuery(remainder: String): String =
        remainder
            .replace(Regex("""(?i)^\s*(?:search\s+for|search|play|find)\s*"""), "")
            .replace(Regex("""(?i)^\s*(?:on|in)\s+"""), "")
            .trim()

    private fun cleanEntity(
        value: String,
        pattern: Regex,
    ): String =
        value
            .replace(pattern, " ")
            .replace(Regex("""\s+"""), " ")
            .trim()

    private fun containsAction(
        value: String,
        vararg actions: String,
    ): Boolean =
        actions.any {
            Regex("""\b${Regex.escape(it)}\b""", RegexOption.IGNORE_CASE).containsMatchIn(value)
        }

    private fun isBrowser(
        label: String?,
        packageName: String?,
    ): Boolean =
        label?.contains("chrome", true) == true || label?.contains("browser", true) == true ||
            packageName == "com.android.chrome"

    private fun clarification(
        command: String,
        question: String,
    ) = IntentRepresentation(
        rawCommand = command,
        goal = UserGoal.CLARIFICATION_NEEDED,
        action = "clarify",
        expectedOutcome = "One missing detail is requested without guessing.",
        clarificationQuestion = question,
    )
}
