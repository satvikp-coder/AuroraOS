package com.auroraos.assistant

import android.content.ContentValues
import android.content.Context
import android.database.sqlite.SQLiteDatabase
import android.database.sqlite.SQLiteOpenHelper
import com.auroraos.assistant.broker.LocalAgentStore
import com.auroraos.assistant.broker.MemoryStore
import com.auroraos.assistant.broker.SensitiveMemoryGuard
import com.auroraos.assistant.model.AgentEvent
import com.auroraos.assistant.model.AgentGoal
import com.auroraos.assistant.model.AgentTask
import com.auroraos.assistant.model.ApprovalRequest
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.TaskCheckpoint
import com.auroraos.assistant.model.TaskState
import org.json.JSONObject
import java.util.UUID

/**
 * Authoritative offline SQLite (WAL) store for AuroraAgentRuntime and MemoryStore.
 * Enforces SensitiveMemoryGuard on memories, checkpoints, and events, and performs
 * a one-shot idempotent migration from legacy SharedPreferencesAgentStore.
 */
class SqliteAgentStore(
    context: Context,
) : SQLiteOpenHelper(context.applicationContext, DB_NAME, null, DB_VERSION),
    LocalAgentStore,
    MemoryStore {
    private val appContext = context.applicationContext

    init {
        setWriteAheadLoggingEnabled(true)
        migrateLegacyIfNeeded()
    }

    override fun onConfigure(db: SQLiteDatabase) {
        super.onConfigure(db)
        db.setForeignKeyConstraintsEnabled(true)
    }

    override fun onCreate(db: SQLiteDatabase) {
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS goals (
                id TEXT PRIMARY KEY,
                title TEXT NOT NULL,
                description TEXT NOT NULL,
                status TEXT NOT NULL,
                priority INTEGER NOT NULL,
                created_at INTEGER NOT NULL,
                updated_at INTEGER NOT NULL
            )
            """.trimIndent(),
        )
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS tasks (
                id TEXT PRIMARY KEY,
                goal_id TEXT,
                command TEXT NOT NULL,
                state TEXT NOT NULL,
                current_step_index INTEGER NOT NULL,
                total_steps INTEGER NOT NULL,
                last_checkpoint_id TEXT,
                pending_approval_id TEXT,
                created_at INTEGER NOT NULL,
                updated_at INTEGER NOT NULL
            )
            """.trimIndent(),
        )
        db.execSQL("CREATE INDEX IF NOT EXISTS idx_tasks_state ON tasks(state)")
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS checkpoints (
                id TEXT PRIMARY KEY,
                task_id TEXT NOT NULL,
                step_index INTEGER NOT NULL,
                state TEXT NOT NULL,
                summary TEXT NOT NULL,
                context_json TEXT NOT NULL,
                created_at INTEGER NOT NULL
            )
            """.trimIndent(),
        )
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS approvals (
                id TEXT PRIMARY KEY,
                task_id TEXT NOT NULL,
                action_description TEXT NOT NULL,
                target_app TEXT,
                entity TEXT,
                approved INTEGER,
                created_at INTEGER NOT NULL,
                resolved_at INTEGER
            )
            """.trimIndent(),
        )
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS events (
                seq INTEGER PRIMARY KEY AUTOINCREMENT,
                id TEXT NOT NULL,
                task_id TEXT NOT NULL,
                type TEXT NOT NULL,
                message TEXT NOT NULL,
                timestamp_ms INTEGER NOT NULL
            )
            """.trimIndent(),
        )
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS task_steps (
                step_id TEXT PRIMARY KEY,
                task_id TEXT NOT NULL,
                ordinal INTEGER NOT NULL,
                action_type TEXT NOT NULL,
                params_json TEXT NOT NULL,
                postcondition_spec TEXT NOT NULL,
                is_consequential INTEGER NOT NULL,
                status TEXT NOT NULL,
                attempt_count INTEGER NOT NULL,
                idempotency_key TEXT NOT NULL
            )
            """.trimIndent(),
        )
        db.execSQL("CREATE INDEX IF NOT EXISTS idx_task_steps_task_id ON task_steps(task_id, ordinal)")
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS notification_dedup (
                dedup_key TEXT PRIMARY KEY,
                last_notified_ms INTEGER NOT NULL
            )
            """.trimIndent(),
        )
        db.execSQL(
            """
            CREATE TABLE IF NOT EXISTS memories (
                id TEXT PRIMARY KEY,
                category TEXT NOT NULL,
                mem_key TEXT NOT NULL,
                mem_value TEXT NOT NULL,
                user_approved INTEGER NOT NULL,
                updated_at INTEGER NOT NULL,
                UNIQUE(category, mem_key)
            )
            """.trimIndent(),
        )
    }

    override fun onUpgrade(
        db: SQLiteDatabase,
        oldVersion: Int,
        newVersion: Int,
    ) {
        // Non-destructive additive migrations only.
        onCreate(db)
    }

    private fun migrateLegacyIfNeeded() {
        val meta = appContext.getSharedPreferences("aurora_sqlite_meta", Context.MODE_PRIVATE)
        if (meta.getBoolean("migrated_v1", false)) return
        runCatching {
            val legacy = SharedPreferencesAgentStore(appContext)
            legacy.listGoals().forEach { saveGoal(it) }
            legacy.listTasks().forEach { saveTask(it) }
            legacy.listPendingApprovals().forEach { saveApproval(it) }
            legacy.listEvents().forEach { appendEvent(it) }
            legacy.listAll().forEach { save(it) }
            AndroidMemoryStore(appContext).listAll().forEach { save(it) }
            meta.edit().putBoolean("migrated_v1", true).apply()
        }
    }

    @Synchronized
    override fun saveGoal(goal: AgentGoal) {
        val cv =
            ContentValues().apply {
                put("id", goal.id)
                put("title", goal.title.take(200))
                put("description", goal.description.take(1000))
                put("status", goal.status.name)
                put("priority", goal.priority)
                put("created_at", goal.createdAtEpochMs)
                put("updated_at", goal.updatedAtEpochMs)
            }
        writableDatabase.insertWithOnConflict("goals", null, cv, SQLiteDatabase.CONFLICT_REPLACE)
    }

    @Synchronized
    override fun listGoals(): List<AgentGoal> =
        runCatching {
            readableDatabase.rawQuery("SELECT * FROM goals ORDER BY priority ASC, created_at DESC", null).use { c ->
                buildList {
                    while (c.moveToNext()) {
                        add(
                            AgentGoal(
                                id = c.getString(c.getColumnIndexOrThrow("id")),
                                title = c.getString(c.getColumnIndexOrThrow("title")),
                                description = c.getString(c.getColumnIndexOrThrow("description")),
                                status = runCatching { TaskState.valueOf(c.getString(c.getColumnIndexOrThrow("status"))) }.getOrDefault(TaskState.FAILED),
                                priority = c.getInt(c.getColumnIndexOrThrow("priority")),
                                createdAtEpochMs = c.getLong(c.getColumnIndexOrThrow("created_at")),
                                updatedAtEpochMs = c.getLong(c.getColumnIndexOrThrow("updated_at")),
                            ),
                        )
                    }
                }
            }
        }.getOrDefault(emptyList())

    @Synchronized
    override fun saveTask(task: AgentTask) {
        val cv =
            ContentValues().apply {
                put("id", task.id)
                put("goal_id", task.goalId)
                put("command", task.command.take(500))
                put("state", task.state.name)
                put("current_step_index", task.currentStepIndex)
                put("total_steps", task.totalSteps)
                put("last_checkpoint_id", task.lastCheckpointId)
                put("pending_approval_id", task.pendingApprovalId)
                put("created_at", task.createdAtEpochMs)
                put("updated_at", task.updatedAtEpochMs)
            }
        writableDatabase.insertWithOnConflict("tasks", null, cv, SQLiteDatabase.CONFLICT_REPLACE)
    }

    @Synchronized
    override fun getTask(taskId: String): AgentTask? = listTasks().firstOrNull { it.id == taskId }

    @Synchronized
    override fun listTasks(): List<AgentTask> =
        runCatching {
            readableDatabase.rawQuery("SELECT * FROM tasks ORDER BY updated_at DESC", null).use { c ->
                buildList {
                    while (c.moveToNext()) {
                        add(
                            AgentTask(
                                id = c.getString(c.getColumnIndexOrThrow("id")),
                                goalId = c.getString(c.getColumnIndexOrThrow("goal_id")),
                                command = c.getString(c.getColumnIndexOrThrow("command")),
                                state = runCatching { TaskState.valueOf(c.getString(c.getColumnIndexOrThrow("state"))) }.getOrDefault(TaskState.FAILED),
                                currentStepIndex = c.getInt(c.getColumnIndexOrThrow("current_step_index")),
                                totalSteps = c.getInt(c.getColumnIndexOrThrow("total_steps")),
                                lastCheckpointId = c.getString(c.getColumnIndexOrThrow("last_checkpoint_id")),
                                pendingApprovalId = c.getString(c.getColumnIndexOrThrow("pending_approval_id")),
                                createdAtEpochMs = c.getLong(c.getColumnIndexOrThrow("created_at")),
                                updatedAtEpochMs = c.getLong(c.getColumnIndexOrThrow("updated_at")),
                            ),
                        )
                    }
                }
            }
        }.getOrDefault(emptyList())

    @Synchronized
    override fun saveCheckpoint(checkpoint: TaskCheckpoint) {
        if (!SensitiveMemoryGuard.isAllowed("checkpoint", checkpoint.summary)) return
        val snap = JSONObject()
        for ((k, v) in checkpoint.contextSnapshot) {
            if (SensitiveMemoryGuard.isAllowed(k, v)) {
                snap.put(k, v.take(300))
            }
        }
        val cv =
            ContentValues().apply {
                put("id", checkpoint.id)
                put("task_id", checkpoint.taskId)
                put("step_index", checkpoint.stepIndex)
                put("state", checkpoint.state.name)
                put("summary", checkpoint.summary.take(500))
                put("context_json", snap.toString())
                put("created_at", checkpoint.createdAtEpochMs)
            }
        writableDatabase.insertWithOnConflict("checkpoints", null, cv, SQLiteDatabase.CONFLICT_REPLACE)
    }

    @Synchronized
    override fun getCheckpoint(checkpointId: String): TaskCheckpoint? =
        runCatching {
            readableDatabase.rawQuery("SELECT * FROM checkpoints WHERE id = ?", arrayOf(checkpointId)).use { c ->
                if (!c.moveToFirst()) return@use null
                val snapObj = runCatching { JSONObject(c.getString(c.getColumnIndexOrThrow("context_json"))) }.getOrNull()
                val snapshot =
                    buildMap {
                        if (snapObj != null) {
                            val keys = snapObj.keys()
                            while (keys.hasNext()) {
                                val k = keys.next()
                                put(k, snapObj.optString(k))
                            }
                        }
                    }
                TaskCheckpoint(
                    id = c.getString(c.getColumnIndexOrThrow("id")),
                    taskId = c.getString(c.getColumnIndexOrThrow("task_id")),
                    stepIndex = c.getInt(c.getColumnIndexOrThrow("step_index")),
                    state = runCatching { TaskState.valueOf(c.getString(c.getColumnIndexOrThrow("state"))) }.getOrDefault(TaskState.FAILED),
                    summary = c.getString(c.getColumnIndexOrThrow("summary")),
                    contextSnapshot = snapshot,
                    createdAtEpochMs = c.getLong(c.getColumnIndexOrThrow("created_at")),
                )
            }
        }.getOrNull()

    @Synchronized
    override fun saveApproval(approval: ApprovalRequest) {
        val cv =
            ContentValues().apply {
                put("id", approval.id)
                put("task_id", approval.taskId)
                put("action_description", approval.actionDescription.take(500))
                put("target_app", approval.targetApp)
                put("entity", approval.entity)
                if (approval.approved == null) putNull("approved") else put("approved", if (approval.approved == true) 1 else 0)
                put("created_at", approval.createdAtEpochMs)
                if (approval.resolvedAtEpochMs == null) putNull("resolved_at") else put("resolved_at", approval.resolvedAtEpochMs)
            }
        writableDatabase.insertWithOnConflict("approvals", null, cv, SQLiteDatabase.CONFLICT_REPLACE)
    }

    @Synchronized
    override fun getApproval(approvalId: String): ApprovalRequest? = listApprovals("WHERE id = ?", arrayOf(approvalId)).firstOrNull()

    @Synchronized
    override fun listPendingApprovals(): List<ApprovalRequest> = listApprovals("WHERE approved IS NULL", null)

    private fun listApprovals(
        where: String,
        args: Array<String>?,
    ): List<ApprovalRequest> =
        runCatching {
            readableDatabase.rawQuery("SELECT * FROM approvals $where ORDER BY created_at DESC", args).use { c ->
                buildList {
                    while (c.moveToNext()) {
                        val appIdx = c.getColumnIndexOrThrow("approved")
                        val resIdx = c.getColumnIndexOrThrow("resolved_at")
                        add(
                            ApprovalRequest(
                                id = c.getString(c.getColumnIndexOrThrow("id")),
                                taskId = c.getString(c.getColumnIndexOrThrow("task_id")),
                                actionDescription = c.getString(c.getColumnIndexOrThrow("action_description")),
                                targetApp = c.getString(c.getColumnIndexOrThrow("target_app")),
                                entity = c.getString(c.getColumnIndexOrThrow("entity")),
                                approved = if (c.isNull(appIdx)) null else c.getInt(appIdx) == 1,
                                createdAtEpochMs = c.getLong(c.getColumnIndexOrThrow("created_at")),
                                resolvedAtEpochMs = if (c.isNull(resIdx)) null else c.getLong(resIdx),
                            ),
                        )
                    }
                }
            }
        }.getOrDefault(emptyList())

    @Synchronized
    override fun appendEvent(event: AgentEvent) {
        if (!SensitiveMemoryGuard.isAllowed(event.type, event.message)) return
        val db = writableDatabase
        db.beginTransaction()
        try {
            val cv =
                ContentValues().apply {
                    put("id", event.id)
                    put("task_id", event.taskId)
                    put("type", event.type)
                    put("message", event.message.take(500))
                    put("timestamp_ms", event.timestampEpochMs)
                }
            db.insert("events", null, cv)
            db.execSQL("DELETE FROM events WHERE seq NOT IN (SELECT seq FROM events ORDER BY seq DESC LIMIT 200)")
            db.setTransactionSuccessful()
        } finally {
            db.endTransaction()
        }
    }

    @Synchronized
    override fun listEvents(taskId: String?): List<AgentEvent> =
        runCatching {
            val sql =
                if (taskId == null) {
                    "SELECT * FROM events ORDER BY seq ASC"
                } else {
                    "SELECT * FROM events WHERE task_id = ? ORDER BY seq ASC"
                }
            val args = if (taskId == null) null else arrayOf(taskId)
            readableDatabase.rawQuery(sql, args).use { c ->
                buildList {
                    while (c.moveToNext()) {
                        add(
                            AgentEvent(
                                id = c.getString(c.getColumnIndexOrThrow("id")),
                                taskId = c.getString(c.getColumnIndexOrThrow("task_id")),
                                type = c.getString(c.getColumnIndexOrThrow("type")),
                                message = c.getString(c.getColumnIndexOrThrow("message")),
                                timestampEpochMs = c.getLong(c.getColumnIndexOrThrow("timestamp_ms")),
                            ),
                        )
                    }
                }
            }
        }.getOrDefault(emptyList())

    @Synchronized
    override fun save(entry: MemoryEntry): Boolean {
        if (!entry.userApproved) return false
        if (entry.key.length > 100 || entry.value.length > 1000) return false
        if (!SensitiveMemoryGuard.isAllowed(entry.key, entry.value)) return false
        val existing = get(entry.category, entry.key)
        val stableId = existing?.id ?: entry.id.ifBlank { UUID.randomUUID().toString() }
        val cv =
            ContentValues().apply {
                put("id", stableId)
                put("category", entry.category.name)
                put("mem_key", entry.key.trim())
                put("mem_value", entry.value.trim())
                put("user_approved", 1)
                put("updated_at", entry.updatedAtEpochMs)
            }
        writableDatabase.insertWithOnConflict("memories", null, cv, SQLiteDatabase.CONFLICT_REPLACE)
        return true
    }

    @Synchronized
    override fun get(
        category: MemoryCategory,
        key: String,
    ): MemoryEntry? = listAll().firstOrNull { it.category == category && it.key.equals(key.trim(), ignoreCase = true) }

    @Synchronized
    override fun listAll(): List<MemoryEntry> =
        runCatching {
            readableDatabase.rawQuery("SELECT * FROM memories ORDER BY updated_at DESC", null).use { c ->
                buildList {
                    while (c.moveToNext()) {
                        add(
                            MemoryEntry(
                                id = c.getString(c.getColumnIndexOrThrow("id")),
                                category = MemoryCategory.valueOf(c.getString(c.getColumnIndexOrThrow("category"))),
                                key = c.getString(c.getColumnIndexOrThrow("mem_key")),
                                value = c.getString(c.getColumnIndexOrThrow("mem_value")),
                                userApproved = c.getInt(c.getColumnIndexOrThrow("user_approved")) == 1,
                                updatedAtEpochMs = c.getLong(c.getColumnIndexOrThrow("updated_at")),
                            ),
                        )
                    }
                }
            }
        }.getOrDefault(emptyList())

    @Synchronized
    override fun delete(id: String): Boolean = writableDatabase.delete("memories", "id = ?", arrayOf(id)) > 0

    @Synchronized
    fun shouldNotify(
        dedupKey: String,
        cooldownMs: Long,
        nowMs: Long = System.currentTimeMillis(),
    ): Boolean =
        runCatching {
            readableDatabase.rawQuery(
                "SELECT last_notified_ms FROM notification_dedup WHERE dedup_key = ?",
                arrayOf(dedupKey),
            ).use { c ->
                if (!c.moveToFirst()) return@use true
                val lastMs = c.getLong(0)
                (nowMs - lastMs) >= cooldownMs
            }
        }.getOrDefault(true)

    @Synchronized
    fun markNotified(
        dedupKey: String,
        nowMs: Long = System.currentTimeMillis(),
    ) {
        val cv =
            ContentValues().apply {
                put("dedup_key", dedupKey)
                put("last_notified_ms", nowMs)
            }
        writableDatabase.insertWithOnConflict("notification_dedup", null, cv, SQLiteDatabase.CONFLICT_REPLACE)
    }

    @Synchronized
    override fun clearAll(): Boolean {
        writableDatabase.delete("memories", null, null)
        return true
    }

    companion object {
        private const val DB_NAME = "aurora_local_dot.db"
        private const val DB_VERSION = 2
    }
}
