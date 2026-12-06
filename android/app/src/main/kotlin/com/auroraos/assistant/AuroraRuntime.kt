package com.auroraos.assistant

import android.content.Context
import android.content.pm.PackageManager
import androidx.core.content.ContextCompat
import com.auroraos.assistant.broker.ActionBroker
import com.auroraos.assistant.broker.AppDiscoveryRegistry
import com.auroraos.assistant.broker.AuroraAgentRuntime
import com.auroraos.assistant.broker.ComposableTaskPlanner
import com.auroraos.assistant.broker.TaskExecutionEngine

/** Process-local composition root; persistent state lives in AndroidLocalPersistence/AndroidMemoryStore/SharedPreferencesAgentStore. */
object AuroraRuntime {
    data class State(
        val registry: AppDiscoveryRegistry,
        val memoryStore: AndroidMemoryStore,
        val persistence: AndroidLocalPersistence,
        val planner: ComposableTaskPlanner,
        val agentStore: SqliteAgentStore,
        val agentRuntime: AuroraAgentRuntime,
    )

    @Volatile
    private var state: State? = null

    @Volatile
    private var interruptedPlan: com.auroraos.assistant.model.ActionPlan? = null

    fun reviewInterruptedPlan(plan: com.auroraos.assistant.model.ActionPlan?) {
        interruptedPlan = plan
    }

    @Synchronized
    fun initialize(context: Context): State {
        state?.let { return it }
        val appContext = context.applicationContext
        val registry = AppDiscoveryRegistry()
        val memory = AndroidMemoryStore(appContext)
        val persistence = AndroidLocalPersistence(appContext)
        AndroidAppDiscovery.populateRegistry(appContext, registry)
        memory.listAll().filter { it.category == com.auroraos.assistant.model.MemoryCategory.APP_ALIAS }
            .forEach { registry.registerAlias(it.key, it.value) }
        val planner =
            ComposableTaskPlanner(
                registry,
                memory,
                isAccessibilityAvailable = { AuroraAccessibilityService.instance != null },
            )
        val agentStore = SqliteAgentStore(appContext)
        val agentRuntime =
            AuroraAgentRuntime(
                planner = planner,
                memoryStore = agentStore,
                agentStore = agentStore,
                screenObserver = AuroraAccessibilityService.instance,
            )
        agentRuntime.recoverInterruptedTasks()
        return State(registry, memory, persistence, planner, agentStore, agentRuntime).also { state = it }
    }

    fun refreshApplications(context: Context) {
        val current = initialize(context)
        AndroidAppDiscovery.populateRegistry(context.applicationContext, current.registry)
        current.registry.clearAliases()
        current.memoryStore.listAll().filter { it.category == com.auroraos.assistant.model.MemoryCategory.APP_ALIAS }
            .forEach { current.registry.registerAlias(it.key, it.value) }
    }

    fun createExecutionEngine(context: Context): TaskExecutionEngine {
        val appContext = context.applicationContext
        val current = initialize(appContext)
        val broker =
            ActionBroker(
                executor = AndroidToolExecutor(appContext, current.registry),
                permissionChecker = { permissions ->
                    permissions.all { ContextCompat.checkSelfPermission(appContext, it) == PackageManager.PERMISSION_GRANTED }
                },
                accessibilityEnabled = { AuroraAccessibilityService.instance != null },
            )
        return TaskExecutionEngine(
            planner = current.planner,
            broker = broker,
            screenObserver = AuroraAccessibilityService.instance,
            loadInterruptedPlan = { interruptedPlan },
        )
    }
}
