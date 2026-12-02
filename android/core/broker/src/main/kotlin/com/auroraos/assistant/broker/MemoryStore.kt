package com.auroraos.assistant.broker

import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import java.util.UUID

/**
 * Offline persistent memory store for user-approved preferences, aliases, and facts.
 */
interface MemoryStore {
    fun save(entry: MemoryEntry): Boolean
    fun get(category: MemoryCategory, key: String): MemoryEntry?
    fun listAll(): List<MemoryEntry>
    fun delete(id: String): Boolean
    fun clearAll()
}

object SensitiveMemoryGuard {
    private val BLOCKED_KEYWORDS = listOf("password", "otp", "pin", "token", "cvv", "credit card", "secret")

    fun isAllowed(key: String, value: String): Boolean {
        val combined = "$key $value".lowercase()
        return BLOCKED_KEYWORDS.none { combined.contains(it) }
    }
}

class InMemoryMemoryStore : MemoryStore {
    private val entries = linkedMapOf<String, MemoryEntry>()

    @Synchronized
    override fun save(entry: MemoryEntry): Boolean {
        if (!entry.userApproved) return false
        if (!SensitiveMemoryGuard.isAllowed(entry.key, entry.value)) return false
        val id = entry.id.ifBlank { UUID.randomUUID().toString() }
        entries[id] = entry.copy(id = id)
        return true
    }

    @Synchronized
    override fun get(category: MemoryCategory, key: String): MemoryEntry? =
        entries.values.firstOrNull { it.category == category && it.key.equals(key, ignoreCase = true) }

    @Synchronized
    override fun listAll(): List<MemoryEntry> = entries.values.toList()

    @Synchronized
    override fun delete(id: String): Boolean = entries.remove(id) != null

    @Synchronized
    override fun clearAll() {
        entries.clear()
    }
}
