package com.auroraos.assistant.broker

import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import java.util.UUID

/** Only explicitly approved, bounded, non-secret memories may be saved. */
interface MemoryStore {
    fun save(entry: MemoryEntry): Boolean

    fun get(
        category: MemoryCategory,
        key: String,
    ): MemoryEntry?

    fun listAll(): List<MemoryEntry>

    fun delete(id: String): Boolean

    fun clearAll(): Boolean
}

object SensitiveMemoryGuard {
    private val blockedWords =
        Regex(
            """(?i)(?<![A-Za-z0-9])(?:password|passcode|otp|pin|token|cvv|secret|api[_ -]?key|private[_ -]?key|credit[_ -]?card|debit[_ -]?card|auth(?:entication)?[_ -]?code)(?![A-Za-z0-9])""",
        )
    private val cardNumber = Regex("""(?<!\d)(?:\d[ -]*?){13,19}(?!\d)""")
    private val jwt = Regex("""\beyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}\b""")
    private val privateKey = Regex("""-----BEGIN (?:RSA |EC |OPENSSH )?PRIVATE KEY-----""")

    fun isAllowed(
        key: String,
        value: String,
    ): Boolean {
        val combined = "$key $value"
        return !blockedWords.containsMatchIn(combined) &&
            !cardNumber.containsMatchIn(combined) &&
            !jwt.containsMatchIn(combined) &&
            !privateKey.containsMatchIn(combined)
    }
}

class InMemoryMemoryStore : MemoryStore {
    private val entries = linkedMapOf<String, MemoryEntry>()

    @Synchronized
    override fun save(entry: MemoryEntry): Boolean {
        if (!entry.userApproved || entry.key.isBlank() || entry.key.length > 128 || entry.value.length > 2048) return false
        if (!SensitiveMemoryGuard.isAllowed(entry.key, entry.value)) return false
        val existing = entries.values.firstOrNull { it.category == entry.category && it.key.equals(entry.key, true) }
        val id = entry.id.ifBlank { existing?.id ?: UUID.randomUUID().toString() }
        entries.values.removeAll { it.category == entry.category && it.key.equals(entry.key, true) && it.id != id }
        entries[id] = entry.copy(id = id, userApproved = true)
        return true
    }

    @Synchronized
    override fun get(
        category: MemoryCategory,
        key: String,
    ): MemoryEntry? =
        entries.values.filter { it.category == category && it.key.equals(key, ignoreCase = true) }
            .maxByOrNull { it.updatedAtEpochMs }

    @Synchronized
    override fun listAll(): List<MemoryEntry> = entries.values.sortedByDescending { it.updatedAtEpochMs }

    @Synchronized
    override fun delete(id: String): Boolean = entries.remove(id) != null

    @Synchronized
    override fun clearAll(): Boolean {
        entries.clear()
        return true
    }
}
