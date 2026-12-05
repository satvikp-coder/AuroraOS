package com.auroraos.assistant

import android.annotation.SuppressLint
import android.content.Context
import com.auroraos.assistant.broker.InMemoryMemoryStore
import com.auroraos.assistant.broker.MemoryStore
import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.AssistantSettings
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.TaskHistoryEntry
import kotlinx.serialization.decodeFromString
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json

/** Private-app-storage persistence for explicitly approved non-secret memories. */
@SuppressLint("ApplySharedPref") // Small explicit writes are committed so durability failures are returned honestly.
class AndroidMemoryStore(context: Context) : MemoryStore {
    private val preferences = context.applicationContext.getSharedPreferences("aurora_approved_memory", Context.MODE_PRIVATE)
    private val json = Json { ignoreUnknownKeys = true }
    private val delegate = InMemoryMemoryStore().also { store ->
        readEntries().forEach { store.save(it) }
    }

    @Synchronized
    override fun save(entry: MemoryEntry): Boolean {
        if (!delegate.save(entry)) return false
        return persist()
    }

    @Synchronized
    override fun get(category: com.auroraos.assistant.model.MemoryCategory, key: String): MemoryEntry? = delegate.get(category, key)

    @Synchronized
    override fun listAll(): List<MemoryEntry> = delegate.listAll()

    @Synchronized
    override fun delete(id: String): Boolean = delegate.delete(id) && persist()

    @Synchronized
    override fun clearAll() {
        delegate.clearAll()
        persist()
    }

    private fun readEntries(): List<MemoryEntry> = try {
        preferences.getString(KEY_ENTRIES, null)?.let { json.decodeFromString<List<MemoryEntry>>(it) }.orEmpty()
    } catch (_: Exception) {
        emptyList()
    }

    private fun persist(): Boolean = try {
        preferences.edit().putString(KEY_ENTRIES, json.encodeToString(delegate.listAll())).commit()
    } catch (_: Exception) {
        false
    }

    private companion object {
        const val KEY_ENTRIES = "entries_v1"
    }
}

/** Settings/history contain no raw screen snapshots or temporary conversation context. */
@SuppressLint("ApplySharedPref") // Small explicit writes are committed so durability failures are returned honestly.
class AndroidLocalPersistence(context: Context) {
    private val preferences = context.applicationContext.getSharedPreferences("aurora_local_state", Context.MODE_PRIVATE)
    private val json = Json { ignoreUnknownKeys = true }

    fun loadSettings(): AssistantSettings = decode(SETTINGS_KEY) ?: AssistantSettings()
    fun saveSettings(settings: AssistantSettings): Boolean = encode(SETTINGS_KEY, settings)

    fun loadHistory(): List<TaskHistoryEntry> = decode(HISTORY_KEY) ?: emptyList()
    fun saveHistory(history: List<TaskHistoryEntry>): Boolean = encode(HISTORY_KEY, history.take(50))

    fun loadInterruptedPlan(): ActionPlan? = decode(INTERRUPTED_PLAN_KEY)
    fun saveInterruptedPlan(plan: ActionPlan): Boolean = encode(INTERRUPTED_PLAN_KEY, plan)
    fun clearInterruptedPlan(): Boolean = preferences.edit().remove(INTERRUPTED_PLAN_KEY).commit()

    private inline fun <reified T> decode(key: String): T? = try {
        preferences.getString(key, null)?.let { json.decodeFromString<T>(it) }
    } catch (_: Exception) {
        null
    }

    private inline fun <reified T> encode(key: String, value: T): Boolean = try {
        preferences.edit().putString(key, json.encodeToString(value)).commit()
    } catch (_: Exception) {
        false
    }

    private companion object {
        const val SETTINGS_KEY = "settings_v1"
        const val HISTORY_KEY = "history_v1"
        const val INTERRUPTED_PLAN_KEY = "interrupted_plan_v1"
    }
}
