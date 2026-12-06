package com.auroraos.assistant

import android.annotation.SuppressLint
import android.content.Context
import com.auroraos.assistant.broker.InMemoryMemoryStore
import com.auroraos.assistant.broker.MemoryStore
import com.auroraos.assistant.model.AssistantSettings
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.StepStatus
import com.auroraos.assistant.model.TaskHistoryEntry
import kotlinx.serialization.Serializable
import kotlinx.serialization.builtins.ListSerializer
import kotlinx.serialization.decodeFromString
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json

/** Private-app-storage persistence for explicitly approved non-secret memories. */
@SuppressLint("ApplySharedPref") // Small explicit writes are committed so durability failures are returned honestly.
class AndroidMemoryStore(context: Context) : MemoryStore {
    private val preferences = context.applicationContext.getSharedPreferences("aurora_approved_memory", Context.MODE_PRIVATE)
    private val json = Json { ignoreUnknownKeys = true }
    private val delegate =
        InMemoryMemoryStore().also { store ->
            readEntries().forEach { store.save(it) }
        }

    @Synchronized
    override fun save(entry: MemoryEntry): Boolean {
        val before = delegate.listAll()
        if (!delegate.save(entry)) return false
        if (persist()) return true
        restore(before)
        return false
    }

    @Synchronized
    override fun get(
        category: com.auroraos.assistant.model.MemoryCategory,
        key: String,
    ): MemoryEntry? = delegate.get(category, key)

    @Synchronized
    override fun listAll(): List<MemoryEntry> = delegate.listAll()

    @Synchronized
    override fun delete(id: String): Boolean {
        val before = delegate.listAll()
        if (!delegate.delete(id)) return false
        if (persist()) return true
        restore(before)
        return false
    }

    @Synchronized
    override fun clearAll(): Boolean {
        val before = delegate.listAll()
        delegate.clearAll()
        if (persist()) return true
        restore(before)
        return false
    }

    private fun restore(entries: List<MemoryEntry>) {
        delegate.clearAll()
        entries.forEach { delegate.save(it) }
        persist()
    }

    private fun readEntries(): List<MemoryEntry> =
        try {
            preferences.getString(KEY_ENTRIES, null)?.let { json.decodeFromString<List<MemoryEntry>>(it) }.orEmpty()
        } catch (_: Exception) {
            emptyList()
        }

    private fun persist(): Boolean =
        try {
            preferences.edit().putString(KEY_ENTRIES, json.encodeToString(delegate.listAll())).commit()
        } catch (_: Exception) {
            false
        }

    private companion object {
        const val KEY_ENTRIES = "entries_v1"
    }
}

@Serializable
private data class StoredTaskHistoryEntry(
    val planId: String,
    val understoodIntent: String,
    val timestampMs: Long,
    val finalStatus: StepStatus,
    val toolNames: List<String>,
)

/** History persistence is redacted to status, timestamps and tool names only. */
@SuppressLint("ApplySharedPref") // Small explicit writes are committed so durability failures are returned honestly.
class AndroidLocalPersistence(context: Context) {
    private val preferences = context.applicationContext.getSharedPreferences("aurora_local_state", Context.MODE_PRIVATE)
    private val json = Json { ignoreUnknownKeys = true }

    var lastHistoryError: String? = null
        private set

    fun loadSettings(): AssistantSettings = decode(SETTINGS_KEY) ?: AssistantSettings()

    fun saveSettings(settings: AssistantSettings): Boolean = encode(SETTINGS_KEY, settings)

    fun loadHistory(): List<TaskHistoryEntry> =
        decode<List<StoredTaskHistoryEntry>>(HISTORY_KEY).orEmpty().map { saved ->
            TaskHistoryEntry(
                planId = saved.planId,
                userCommand = "Saved task (request and results redacted)",
                understoodIntent = saved.understoodIntent,
                timestampMs = saved.timestampMs,
                finalStatus = saved.finalStatus,
                summary = saved.finalStatus.name,
                steps = emptyList(),
            )
        }

    fun saveHistory(history: List<TaskHistoryEntry>): Boolean {
        val redacted =
            history.take(50).map { entry ->
                StoredTaskHistoryEntry(
                    planId = entry.planId,
                    understoodIntent = entry.understoodIntent,
                    timestampMs = entry.timestampMs,
                    finalStatus = entry.finalStatus,
                    toolNames = entry.steps.map { it.call.toolName },
                )
            }
        return try {
            val encoded = json.encodeToString(ListSerializer(StoredTaskHistoryEntry.serializer()), redacted)
            preferences.edit().putString(HISTORY_KEY, encoded).commit().also { committed ->
                lastHistoryError = if (committed) null else "SharedPreferences commit returned false"
            }
        } catch (error: Exception) {
            lastHistoryError = "${error.javaClass.simpleName}: ${error.message ?: "no detail"}"
            false
        }
    }

    private inline fun <reified T> decode(key: String): T? =
        try {
            preferences.getString(key, null)?.let { json.decodeFromString<T>(it) }
        } catch (_: Exception) {
            null
        }

    private inline fun <reified T> encode(
        key: String,
        value: T,
    ): Boolean =
        try {
            preferences.edit().putString(key, json.encodeToString(value)).commit()
        } catch (_: Exception) {
            false
        }

    private companion object {
        const val SETTINGS_KEY = "settings_v1"
        const val HISTORY_KEY = "history_v1"
    }
}
