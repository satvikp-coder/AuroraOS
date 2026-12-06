package com.auroraos.assistant.broker

import com.auroraos.assistant.model.ScreenContext

/**
 * Abstraction over Android AccessibilityService for observing the foreground screen
 * and performing semantic UI interactions without raw coordinate guessing.
 */
interface ScreenObserver {
    val isAccessibilityEnabled: Boolean

    fun currentScreen(): ScreenContext?

    fun clickByLabel(label: String): Boolean

    fun inputText(
        hintOrLabel: String,
        text: String,
    ): Boolean

    fun scrollForward(): Boolean
}

/**
 * Sanitizes untrusted screen text so external app content cannot inject
 * instructions or expose sensitive patterns (OTPs, passwords, card numbers).
 */
object ScreenTextSanitizer {
    private val SENSITIVE_PATTERNS =
        listOf(
            Regex("""\b(?:otp|code|pin|verification)\b.*\b\d{4,8}\b""", RegexOption.IGNORE_CASE),
            Regex("""\b\d{4,8}\b.*\b(?:otp|code|pin|verification)\b""", RegexOption.IGNORE_CASE),
            Regex("""\b(?:\d[ -]*?){13,16}\b"""),
        )

    fun sanitize(
        texts: List<String>,
        maxItems: Int = 40,
        maxItemLength: Int = 240,
    ): List<String> =
        texts.asSequence()
            .map { it.trim().take(maxItemLength) }
            .filter { it.isNotEmpty() }
            .filterNot { line -> SENSITIVE_PATTERNS.any { it.containsMatchIn(line) } }
            .distinct()
            .take(maxItems.coerceIn(1, 100))
            .toList()
}
