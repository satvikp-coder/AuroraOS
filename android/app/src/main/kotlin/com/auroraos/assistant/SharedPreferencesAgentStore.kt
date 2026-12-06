package com.auroraos.assistant

import android.content.Context
import android.content.SharedPreferences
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
import org.json.JSONArray
import org.json.JSONObject
import java.util.UUID

/**
 * Offline durable storage backed by SharedPreferences + JSON for AuroraAgentRuntime
 * and MemoryStore. Survives process death and device reboot without network access.
 */
class SharedPreferencesAgentStore(context: Context) : LocalAgentStore, MemoryStore {
    private val prefs: SharedPreferences =
        context.applicationContext.getSharedPreferences("aurora_local_dot_store", Context.MODE_PRIVATE)

    @Synchronized
    override fun saveGoal(goal: AgentGoal) {
        val map = loadMap(KEY_GOALS)
        map[goal.id] =
            JSONObject().apply {
                put("id", goal.id)
                put("title", goal.title)
                put("description", goal.description)
                put("status", goal.status.name)
                put("priority", goal.priority)
                put("createdAtEpochMs", goal.createdAtEpochMs)
                put("updatedAtEpochMs", goal.updatedAtEpochMs)
            }
        saveMap(KEY_GOALS, map)
    }

    @Synchronized
    override fun listGoals(): List<AgentGoal> =
        loadMap(KEY_GOALS).values.map { o ->
            AgentGoal(
                id = o.getString("id"),
                title = o.getString("title"),
                description = o.getString("description"),
                status = TaskState.valueOf(o.getString("status")),
                priority = o.getInt("priority"),
                createdAtEpochMs = o.getLong("createdAtEpochMs"),
                updatedAtEpochMs = o.getLong("updatedAtEpochMs"),
            )
        }

    @Synchronized
    override fun saveTask(task: AgentTask) {
        val map = loadMap(KEY_TASKS)
        map[task.id] =
            JSONObject().apply {
                put("id", task.id)
                put("goalId", task.goalId ?: "")
                put("command", task.command)
                put("state", task.state.name)
                put("currentStepIndex", task.currentStepIndex)
                put("totalSteps", task.totalSteps)
                put("lastCheckpointId", task.lastCheckpointId ?: "")
                put("pendingApprovalId", task.pendingApprovalId ?: "")
                put("createdAtEpochMs", task.createdAtEpochMs)
                put("updatedAtEpochMs", task.updatedAtEpochMs)
            }
        saveMap(KEY_TASKS, map)
    }

    @Synchronized
    override fun getTask(taskId: String): AgentTask? = listTasks().firstOrNull { it.id == taskId }

    @Synchronized
    override fun listTasks(): List<AgentTask> =
        loadMap(KEY_TASKS).values.map { o ->
            AgentTask(
                id = o.getString("id"),
                goalId = o.optString("goalId").ifEmpty { null },
                command = o.getString("command"),
                state = TaskState.valueOf(o.getString("state")),
                currentStepIndex = o.getInt("currentStepIndex"),
                totalSteps = o.getInt("totalSteps"),
                lastCheckpointId = o.optString("lastCheckpointId").ifEmpty { null },
                pendingApprovalId = o.optString("pendingApprovalId").ifEmpty { null },
                createdAtEpochMs = o.getLong("createdAtEpochMs"),
                updatedAtEpochMs = o.getLong("updatedAtEpochMs"),
            )
        }

    @Synchronized
    override fun saveCheckpoint(checkpoint: TaskCheckpoint) {
        val map = loadMap(KEY_CHECKPOINTS)
        val snapshotJson = JSONObject()
        for ((k, v) in checkpoint.contextSnapshot) {
            snapshotJson.put(k, v)
        }
        map[checkpoint.id] =
            JSONObject().apply {
                put("id", checkpoint.id)
                put("taskId", checkpoint.taskId)
                put("stepIndex", checkpoint.stepIndex)
                put("state", checkpoint.state.name)
                put("summary", checkpoint.summary)
                put("contextSnapshot", snapshotJson)
                put("createdAtEpochMs", checkpoint.createdAtEpochMs)
            }
        saveMap(KEY_CHECKPOINTS, map)
    }

    @Synchronized
    override fun getCheckpoint(checkpointId: String): TaskCheckpoint? {
        val o = loadMap(KEY_CHECKPOINTS)[checkpointId] ?: return null
        val snapObj = o.optJSONObject("contextSnapshot")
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
        return TaskCheckpoint(
            id = o.getString("id"),
            taskId = o.getString("taskId"),
            stepIndex = o.getInt("stepIndex"),
            state = TaskState.valueOf(o.getString("state")),
            summary = o.getString("summary"),
            contextSnapshot = snapshot,
            createdAtEpochMs = o.getLong("createdAtEpochMs"),
        )
    }

    @Synchronized
    override fun saveApproval(approval: ApprovalRequest) {
        val map = loadMap(KEY_APPROVALS)
        map[approval.id] =
            JSONObject().apply {
                put("id", approval.id)
                put("taskId", approval.taskId)
                put("actionDescription", approval.actionDescription)
                put("targetApp", approval.targetApp ?: "")
                put("entity", approval.entity ?: "")
                put("approved", approval.approved?.toString() ?: "")
                put("createdAtEpochMs", approval.createdAtEpochMs)
                put("resolvedAtEpochMs", approval.resolvedAtEpochMs ?: -1L)
            }
        saveMap(KEY_APPROVALS, map)
    }

    @Synchronized
    override fun getApproval(approvalId: String): ApprovalRequest? = listApprovals().firstOrNull { it.id == approvalId }

    @Synchronized
    override fun listPendingApprovals(): List<ApprovalRequest> = listApprovals().filter { it.approved == null }

    private fun listApprovals(): List<ApprovalRequest> =
        loadMap(KEY_APPROVALS).values.map { o ->
            val approvedStr = o.optString("approved")
            val resolvedAt = o.optLong("resolvedAtEpochMs", -1L)
            ApprovalRequest(
                id = o.getString("id"),
                taskId = o.getString("taskId"),
                actionDescription = o.getString("actionDescription"),
                targetApp = o.optString("targetApp").ifEmpty { null },
                entity = o.optString("entity").ifEmpty { null },
                approved =
                    when (approvedStr) {
                        "true" -> true
                        "false" -> false
                        else -> null
                    },
                createdAtEpochMs = o.getLong("createdAtEpochMs"),
                resolvedAtEpochMs = if (resolvedAt >= 0L) resolvedAt else null,
            )
        }

    @Synchronized
    override fun appendEvent(event: AgentEvent) {
        val arr = runCatching { JSONArray(prefs.getString(KEY_EVENTS, "[]") ?: "[]") }.getOrElse { JSONArray() }
        arr.put(
            JSONObject().apply {
                put("id", event.id)
                put("taskId", event.taskId)
                put("type", event.type)
                put("message", event.message)
                put("timestampEpochMs", event.timestampEpochMs)
            },
        )
        // Bounded retention: keep most recent 200 events.
        val trimmed = JSONArray()
        val start = (arr.length() - 200).coerceAtLeast(0)
        for (i in start until arr.length()) {
            trimmed.put(arr.getJSONObject(i))
        }
        prefs.edit().putString(KEY_EVENTS, trimmed.toString()).commit()
    }

    @Synchronized
    override fun listEvents(taskId: String?): List<AgentEvent> {
        val arr = JSONArray(prefs.getString(KEY_EVENTS, "[]") ?: "[]")
        val list =
            buildList {
                for (i in 0 until arr.length()) {
                    val o = arr.getJSONObject(i)
                    add(
                        AgentEvent(
                            id = o.getString("id"),
                            taskId = o.getString("taskId"),
                            type = o.getString("type"),
                            message = o.getString("message"),
                            timestampEpochMs = o.getLong("timestampEpochMs"),
                        ),
                    )
                }
            }
        return if (taskId == null) list else list.filter { it.taskId == taskId }
    }

    @Synchronized
    override fun save(entry: MemoryEntry): Boolean {
        if (!entry.userApproved) return false
        if (!SensitiveMemoryGuard.isAllowed(entry.key, entry.value)) return false
        val id = entry.id.ifBlank { UUID.randomUUID().toString() }
        val map = loadMap(KEY_MEMORIES)
        map[id] =
            JSONObject().apply {
                put("id", id)
                put("category", entry.category.name)
                put("key", entry.key)
                put("value", entry.value)
                put("userApproved", entry.userApproved)
                put("updatedAtEpochMs", entry.updatedAtEpochMs)
            }
        saveMap(KEY_MEMORIES, map)
        return true
    }

    @Synchronized
    override fun get(
        category: MemoryCategory,
        key: String,
    ): MemoryEntry? = listAll().firstOrNull { it.category == category && it.key.equals(key, ignoreCase = true) }

    @Synchronized
    override fun listAll(): List<MemoryEntry> =
        loadMap(KEY_MEMORIES).values.map { o ->
            MemoryEntry(
                id = o.getString("id"),
                category = MemoryCategory.valueOf(o.getString("category")),
                key = o.getString("key"),
                value = o.getString("value"),
                userApproved = o.getBoolean("userApproved"),
                updatedAtEpochMs = o.getLong("updatedAtEpochMs"),
            )
        }

    @Synchronized
    override fun delete(id: String): Boolean {
        val map = loadMap(KEY_MEMORIES)
        val removed = map.remove(id) != null
        if (removed) saveMap(KEY_MEMORIES, map)
        return removed
    }

    @Synchronized
    override fun clearAll(): Boolean {
        prefs.edit().remove(KEY_MEMORIES).apply()
        return true
    }

    private fun loadMap(key: String): LinkedHashMap<String, JSONObject> {
        val result = linkedMapOf<String, JSONObject>()
        val raw = prefs.getString(key, "{}") ?: "{}"
        runCatching {
            val root = JSONObject(raw)
            val keys = root.keys()
            while (keys.hasNext()) {
                val k = keys.next()
                result[k] = root.getJSONObject(k)
            }
        }
        return result
    }

    private fun saveMap(
        key: String,
        map: Map<String, JSONObject>,
    ) {
        val root = JSONObject()
        for ((k, v) in map) {
            root.put(k, v)
        }
        prefs.edit().putString(key, root.toString()).commit()
    }

    companion object {
        private const val KEY_GOALS = "goals"
        private const val KEY_TASKS = "tasks"
        private const val KEY_CHECKPOINTS = "checkpoints"
        private const val KEY_APPROVALS = "approvals"
        private const val KEY_EVENTS = "events"
        private const val KEY_MEMORIES = "memories"
    }
}
