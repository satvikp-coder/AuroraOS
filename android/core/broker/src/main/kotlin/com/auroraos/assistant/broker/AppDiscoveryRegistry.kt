package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AppCapability

data class AppMatchResult(
    val app: AppCapability,
    val matchedAlias: String,
    val remainderCommand: String,
    val startIndex: Int = 0,
)

/** Resolves only discovered apps and approved aliases in application-target positions. */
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
        apps.filter { it.packageName.isNotBlank() && it.label.isNotBlank() }
            .forEach { appsByPackage[it.packageName] = it }
    }

    @Synchronized
    fun registerAlias(
        alias: String,
        packageName: String,
    ) {
        val normalized = normalize(alias)
        if (normalized.isNotEmpty() && appsByPackage.containsKey(packageName)) {
            userAliases[normalized] = packageName
        }
    }

    @Synchronized
    fun removeAlias(alias: String) {
        userAliases.remove(normalize(alias))
    }

    @Synchronized
    fun clearAliases() {
        userAliases.clear()
    }

    @Synchronized
    fun allApps(): List<AppCapability> = appsByPackage.values.toList()

    @Synchronized
    fun findByPackage(packageName: String): AppCapability? = appsByPackage[packageName]

    @Synchronized
    fun findByName(name: String): AppCapability? {
        val normalized = normalize(name)
        if (normalized.isEmpty()) return null
        userAliases[normalized]?.let { pkg -> appsByPackage[pkg]?.let { return it } }
        appsByPackage.values.firstOrNull { normalize(it.label) == normalized }?.let { return it }
        val partial = appsByPackage.values.filter { normalize(it.label).contains(normalized) }
        return partial.singleOrNull()
    }

    @Synchronized
    fun findAllByName(name: String): List<AppCapability> {
        val normalized = normalize(name)
        if (normalized.isEmpty()) return emptyList()
        userAliases[normalized]?.let { pkg -> return listOfNotNull(appsByPackage[pkg]) }
        val exact = appsByPackage.values.filter { normalize(it.label) == normalized }
        if (exact.isNotEmpty()) return exact
        return appsByPackage.values.filter { normalize(it.label).contains(normalized) }
    }

    /**
     * Returns targets in utterance order. Labels following "for", "about", or a destination
     * preposition are entities, not application targets: "Open Chrome and search for YouTube"
     * therefore resolves Chrome, not YouTube.
     */
    @Synchronized
    fun matchAppsInCommand(command: String): List<AppMatchResult> {
        val trimmed = command.trim()
        if (trimmed.isEmpty()) return emptyList()
        val lower = trimmed.lowercase()
        val candidates =
            buildList {
                for ((alias, pkg) in userAliases) {
                    appsByPackage[pkg]?.let { add(alias to it) }
                }
                for (app in appsByPackage.values) add(normalize(app.label) to app)
            }.distinctBy { it.first to it.second.packageName }

        val matches = mutableListOf<AppMatchResult>()
        for ((label, app) in candidates) {
            if (label.isBlank()) continue
            val regex = Regex("""\b${Regex.escape(label)}\b""", RegexOption.IGNORE_CASE)
            for (match in regex.findAll(lower)) {
                val prefix = trimmed.substring(0, match.range.first).trim()
                val targetVerb = targetVerb(prefix, match.range.first == 0) ?: continue
                val after =
                    trimmed.substring(match.range.last + 1)
                        .replace(Regex("""(?i)^\s*(?:and|then)\b\s*"""), "")
                        .trim()
                val leadingAction =
                    when (targetVerb) {
                        "search", "play", "message" -> targetVerb
                        else -> ""
                    }
                val remainder =
                    listOf(leadingAction, after).filter { it.isNotEmpty() }
                        .joinToString(" ").trim()
                matches +=
                    AppMatchResult(
                        app = app,
                        matchedAlias = trimmed.substring(match.range),
                        remainderCommand = remainder,
                        startIndex = match.range.first,
                    )
            }
        }
        return matches.sortedWith(compareBy<AppMatchResult> { it.startIndex }.thenByDescending { it.matchedAlias.length })
    }

    fun matchAppInCommand(command: String): AppMatchResult? = matchAppsInCommand(command).firstOrNull()

    private fun targetVerb(
        prefix: String,
        atStart: Boolean,
    ): String? {
        if (atStart) return "start"
        if (Regex("""(?i)(?:^|\s)(?:for|about|regarding|to)\s*$""").containsMatchIn(prefix)) return null
        return Regex("""(?i)(?:^|\s)(open|launch|start|use|using|search|play|message|from|in|on)\s*$""")
            .find(prefix)?.groupValues?.get(1)?.lowercase()
    }

    private fun normalize(value: String): String = value.trim().lowercase().replace(Regex("""\s+"""), " ")
}
