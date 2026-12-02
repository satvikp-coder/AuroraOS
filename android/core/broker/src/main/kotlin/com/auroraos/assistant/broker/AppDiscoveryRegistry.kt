package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AppCapability

data class AppMatchResult(
    val app: AppCapability,
    val matchedAlias: String,
    val remainderCommand: String,
)

/**
 * Maintains a structured registry of discoverable installed applications
 * and separates application names from arbitrary entities/queries in user commands.
 */
class AppDiscoveryRegistry(
    initialApps: List<AppCapability> = emptyList(),
) {
    private val appsByPackage = linkedMapOf<String, AppCapability>()
    private val userAliases = linkedMapOf<String, String>()

    init {
        replaceAll(initialApps)
    }

    @Synchronized
    fun replaceAll(apps: List<AppCapability>) {
        appsByPackage.clear()
        for (app in apps) {
            appsByPackage[app.packageName] = app
        }
    }

    @Synchronized
    fun registerAlias(alias: String, packageName: String) {
        val norm = alias.trim().lowercase()
        if (norm.isNotEmpty()) {
            userAliases[norm] = packageName
        }
    }

    @Synchronized
    fun allApps(): List<AppCapability> = appsByPackage.values.toList()

    @Synchronized
    fun findByPackage(packageName: String): AppCapability? = appsByPackage[packageName]

    @Synchronized
    fun findByName(name: String): AppCapability? {
        val norm = name.trim().lowercase()
        if (norm.isEmpty()) return null
        userAliases[norm]?.let { pkg -> appsByPackage[pkg]?.let { return it } }
        return appsByPackage.values.firstOrNull { it.label.equals(norm, ignoreCase = true) }
            ?: appsByPackage.values.firstOrNull { it.label.lowercase().contains(norm) }
    }

    /**
     * Extracts the target application and the remaining action/entity clause from a command.
     * Example: "Open Blinkit and order Maggi" -> app=Blinkit, remainder="order Maggi".
     */
    @Synchronized
    fun matchAppInCommand(command: String): AppMatchResult? {
        val trimmed = command.trim()
        if (trimmed.isEmpty()) return null
        val lower = trimmed.lowercase()

        // Sort candidates by label length descending so longer specific names win.
        val candidates = buildList {
            for ((alias, pkg) in userAliases) {
                appsByPackage[pkg]?.let { add(alias to it) }
            }
            for (app in appsByPackage.values) {
                add(app.label.lowercase() to app)
            }
        }.sortedByDescending { it.first.length }

        for ((labelLower, app) in candidates) {
            val regex = Regex("""\b${Regex.escape(labelLower)}\b""", RegexOption.IGNORE_CASE)
            val match = regex.find(lower) ?: continue
            val before = trimmed.substring(0, match.range.first)
                .replace(Regex("""(?i)\b(open|launch|start|use|in|on|from)\s*$"""), "")
                .trim()
            val after = trimmed.substring(match.range.last + 1)
                .replace(Regex("""(?i)^\s*(and|then|to)\b\s*"""), "")
                .trim()
            val remainder = listOf(before, after).filter { it.isNotEmpty() }.joinToString(" ").trim()
            return AppMatchResult(
                app = app,
                matchedAlias = trimmed.substring(match.range),
                remainderCommand = remainder,
            )
        }
        return null
    }
}
