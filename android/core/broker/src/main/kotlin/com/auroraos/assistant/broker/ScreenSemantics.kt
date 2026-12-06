package com.auroraos.assistant.broker

/** Pure matching/postcondition predicates shared by Android observation and JVM tests. */
object ScreenSemantics {
    private val searchField = Regex("search|find|query", RegexOption.IGNORE_CASE)
    private val conversationControl =
        Regex(
            "search|contact|name|title|send|attach|camera|call|back",
            RegexOption.IGNORE_CASE,
        )

    fun isSearchField(vararg values: String?): Boolean = values.filterNotNull().any(searchField::containsMatchIn)

    fun isConversationControl(
        resourceId: String?,
        contentDescription: String?,
        isEditable: Boolean,
    ): Boolean = isEditable || contentDescription != null || resourceId?.let(conversationControl::containsMatchIn) == true

    fun identitiesMatch(
        expected: String?,
        actual: String,
    ): Boolean = !expected.isNullOrBlank() && expected == actual

    fun <T> uniqueMatch(
        values: List<T>,
        exact: (T) -> Boolean,
        partial: (T) -> Boolean,
    ): T? {
        val exactMatches = values.filter(exact)
        if (exactMatches.size == 1) return exactMatches.single()
        if (exactMatches.size > 1) return null
        return values.filter(partial).singleOrNull()
    }
}
