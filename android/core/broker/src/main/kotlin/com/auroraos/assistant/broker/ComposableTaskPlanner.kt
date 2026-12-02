package com.auroraos.assistant.broker

import com.auroraos.assistant.model.IntentRepresentation
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.UserGoal

/**
 * Composable natural-language task understanding that separates application
 * discovery from target entities, actions, and confirmation requirements.
 */
class ComposableTaskPlanner(
    private val appRegistry: AppDiscoveryRegistry,
    private val memoryStore: MemoryStore = InMemoryMemoryStore(),
) {
    fun understand(command: String): IntentRepresentation {
        val trimmed = command.trim()
        if (trimmed.isEmpty()) {
            return IntentRepresentation(
                rawCommand = command,
                goal = UserGoal.CLARIFICATION_NEEDED,
                action = "clarify",
                clarificationQuestion = "What would you like Aurora to help with?",
            )
        }

        val lower = trimmed.lowercase()
        val appMatch = appRegistry.matchAppInCommand(trimmed)
        val resolvedApp = appMatch?.app
        val remainder = appMatch?.remainderCommand ?: trimmed
        val remLower = remainder.lowercase()

        // Shopping workflow (e.g. "Open Blinkit and order Maggi")
        if (remLower.contains("order ") || remLower.contains("buy ") || remLower.contains("add to cart")) {
            val entity = remainder
                .replace(Regex("""(?i)\b(order|buy|purchase|add\s+to\s+cart|some|a|an)\b"""), " ")
                .replace(Regex("""\s+"""), " ")
                .trim()
            val preferredApp = resolvedApp ?: memoryStore.get(MemoryCategory.APP_ALIAS, "grocery shopping")
                ?.let { appRegistry.findByName(it.value) }
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.SHOPPING,
                targetApp = preferredApp?.label ?: resolvedApp?.label,
                targetAppPackage = preferredApp?.packageName ?: resolvedApp?.packageName,
                targetEntity = entity.ifEmpty { null },
                action = "shop_and_prepare_cart",
                parameters = buildMap {
                    if (entity.isNotEmpty()) put("product", entity)
                },
                requiresConfirmation = true,
                clarificationQuestion = if (entity.isEmpty()) "Which product would you like to order?" else null,
            )
        }

        // Navigation workflow (e.g. "Open Maps and navigate to the airport")
        if (remLower.contains("navigate") || remLower.contains("directions") || remLower.contains("nearest ")) {
            val dest = remainder
                .replace(Regex("""(?i)\b(navigate\s+to|directions\s+to|find\s+the|show\s+directions\s+to|the)\b"""), " ")
                .replace(Regex("""\s+"""), " ")
                .trim()
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.NAVIGATE,
                targetApp = resolvedApp?.label ?: "Maps",
                targetAppPackage = resolvedApp?.packageName,
                targetEntity = dest.ifEmpty { null },
                action = "open_maps",
                parameters = mapOf("query" to dest.ifEmpty { remainder }),
            )
        }

        // Communication workflow (e.g. "Open WhatsApp and message Rahul that I am coming")
        if (remLower.startsWith("message ") || remLower.contains("send message") || remLower.contains("whatsapp")) {
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.COMMUNICATE,
                targetApp = resolvedApp?.label ?: "WhatsApp",
                targetAppPackage = resolvedApp?.packageName,
                targetEntity = remainder,
                action = "prepare_message",
                parameters = mapOf("message_intent" to remainder),
                requiresConfirmation = true,
            )
        }

        // Search workflow (e.g. "Open YouTube and search for AuroraOS", "Open Chrome and search for the best laptops")
        if (remLower.contains("search") || remLower.contains("play ") || remLower.contains("find ")) {
            val query = remainder
                .replace(Regex("""(?i)\b(search\s+for|search|play|find|on|in)\b"""), " ")
                .replace(Regex("""\s+"""), " ")
                .trim()
                .ifEmpty { remainder }
            val defaultBrowser = if (resolvedApp == null) {
                memoryStore.get(MemoryCategory.PREFERENCE, "web_search_app")?.value ?: "Chrome"
            } else {
                resolvedApp.label
            }
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.SEARCH,
                targetApp = resolvedApp?.label ?: defaultBrowser,
                targetAppPackage = resolvedApp?.packageName,
                targetEntity = query,
                action = "search_in_app",
                parameters = mapOf("query" to query),
            )
        }

        // Launch app only
        if (resolvedApp != null && remainder.isEmpty()) {
            return IntentRepresentation(
                rawCommand = trimmed,
                goal = UserGoal.LAUNCH_APP,
                targetApp = resolvedApp.label,
                targetAppPackage = resolvedApp.packageName,
                action = "open_app",
                parameters = mapOf("app_name" to resolvedApp.label),
            )
        }

        // Fallback to existing deterministic TaskPlanner for timers, emails, etc.
        val legacyPlan = TaskPlanner.planFromCommand(trimmed)
        val firstStep = legacyPlan.steps.firstOrNull()
        return IntentRepresentation(
            rawCommand = trimmed,
            goal = when (firstStep?.call?.toolName) {
                "draft_email" -> UserGoal.DRAFT_CONTENT
                "create_timer" -> UserGoal.SCHEDULE
                else -> UserGoal.MULTI_STEP_WORKFLOW
            },
            targetApp = firstStep?.targetApp ?: resolvedApp?.label,
            targetAppPackage = resolvedApp?.packageName,
            action = firstStep?.call?.toolName ?: "unknown",
            parameters = firstStep?.call?.arguments ?: emptyMap(),
            requiresConfirmation = firstStep?.requiresConfirmation ?: false,
        )
    }
}
