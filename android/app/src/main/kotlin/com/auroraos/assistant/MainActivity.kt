package com.auroraos.assistant

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Bundle
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Tab
import androidx.compose.material3.TabRow
import androidx.compose.material3.Text
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import com.auroraos.assistant.model.ActionPlan
import com.auroraos.assistant.model.AssistantSettings
import com.auroraos.assistant.model.ChatMessage
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.PlannedStep
import com.auroraos.assistant.model.StepStatus
import com.auroraos.assistant.model.TaskHistoryEntry
import com.auroraos.assistant.model.TaskState
import com.auroraos.assistant.ui.AuroraAssistantApp
import com.auroraos.assistant.ui.AuroraGlassTheme
import com.auroraos.assistant.ui.LocalDotDashboard
import com.auroraos.assistant.voice.VoiceSessionController
import com.auroraos.assistant.voice.VoiceState
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import java.util.UUID

class MainActivity : ComponentActivity() {
    private lateinit var runtime: AuroraRuntime.State
    private lateinit var sttEngine: AndroidSpeechToTextEngine
    private lateinit var ttsEngine: AndroidTextToSpeechEngine
    private lateinit var voiceController: VoiceSessionController
    private var activeJob: Job? = null
    private var activePlan: ActionPlan? = null
    private var voiceJob: Job? = null

    private val micPermLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            if (granted) startVoiceCapture() else appendSystemMessage("Microphone permission denied. Text input remains available.")
        }
    private val roleLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { refreshRoleStatus() }

    private val messages = mutableStateListOf<ChatMessage>()
    private val history = mutableStateListOf<TaskHistoryEntry>()
    private val memories = mutableStateListOf<MemoryEntry>()
    private var settings by mutableStateOf(AssistantSettings())
    private var pendingConfirmation by mutableStateOf<PlannedStep?>(null)
    private var confirmDeferred: CompletableDeferred<Boolean>? = null
    private var micListening by mutableStateOf(false)
    private var isExecuting by mutableStateOf(false)
    private var roleStatus by mutableStateOf(AssistantRoleStatus(roleSupported = false, isDefaultAssistant = false))
    private var appCount by mutableStateOf(0)
    private var accessibilityEnabled by mutableStateOf(false)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        runtime = AuroraRuntime.initialize(applicationContext)
        settings = runtime.persistence.loadSettings()
        if (settings.persistTaskHistory) history += runtime.persistence.loadHistory()
        refreshMemories()
        applyRememberedPreferences()
        sttEngine = AndroidSpeechToTextEngine(applicationContext)
        ttsEngine = AndroidTextToSpeechEngine(applicationContext)
        voiceController =
            VoiceSessionController(
                stt = sttEngine,
                tts = ttsEngine,
                hasMicPermission = {
                    ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
                },
            )
        refreshRoleStatus()

        setContent {
            val initialTab =
                if (intent.hasExtra("aurora_task_id") || intent.hasExtra("aurora_approval_id")) {
                    1
                } else {
                    0
                }
            var selectedTab by remember { mutableIntStateOf(initialTab) }
            val dotTasks by runtime.agentRuntime.tasksFlow.collectAsState()
            val dotApprovals by runtime.agentRuntime.approvalsFlow.collectAsState()
            val dotEvents by runtime.agentRuntime.eventsFlow.collectAsState()
            val dotMemories by runtime.agentRuntime.memoriesFlow.collectAsState()

            AuroraGlassTheme {
                Surface(
                    modifier = Modifier.fillMaxSize(),
                    color = MaterialTheme.colorScheme.background,
                ) {
                    Column(modifier = Modifier.fillMaxSize()) {
                        TabRow(selectedTabIndex = selectedTab) {
                            Tab(
                                selected = selectedTab == 0,
                                onClick = { selectedTab = 0 },
                                text = { Text("Assistant") },
                            )
                            Tab(
                                selected = selectedTab == 1,
                                onClick = { selectedTab = 1 },
                                text = { Text("Local Dot (${dotTasks.size})") },
                            )
                        }
                        if (selectedTab == 0) {
                            AuroraAssistantApp(
                                messages = messages,
                                history = history,
                                memories = memories,
                                settings = settings,
                                pendingConfirmation = pendingConfirmation,
                                micListening = micListening,
                                isExecuting = isExecuting,
                                appCount = appCount,
                                accessibilityEnabled = accessibilityEnabled,
                                onSendCommand = { command -> runCommand(command) },
                                onToggleVoice = { handleVoiceToggle() },
                                onCancelExecution = { cancelActive() },
                                onConfirmStep = { approved ->
                                    confirmDeferred?.complete(approved)
                                    confirmDeferred = null
                                    pendingConfirmation = null
                                },
                                onUpdateSettings = { updated -> updateSettings(updated) },
                                onClearHistory = { clearHistory() },
                                onDeleteMemory = { id -> deleteMemory(id) },
                                onClearMemories = { clearMemories() },
                                onOpenAccessibilitySettings = { startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS)) },
                                isDefaultAssistant = roleStatus.isDefaultAssistant,
                                assistantRoleSupported = roleStatus.roleSupported,
                                onRequestDefaultAssistant = { roleLauncher.launch(AssistantRoleHelper.createSelectAssistantIntent(this@MainActivity)) },
                            )
                        } else {
                            LocalDotDashboard(
                                modelState = runtime.agentRuntime.localModelState,
                                tasks = dotTasks,
                                approvals = dotApprovals,
                                events = dotEvents,
                                memories = dotMemories,
                                onApprove = { id -> runtime.agentRuntime.resolveApproval(id, approved = true) },
                                onDeny = { id -> runtime.agentRuntime.resolveApproval(id, approved = false) },
                                onCancelTask = { id -> runtime.agentRuntime.cancelTask(id) },
                                onDeleteMemory = { id ->
                                    runtime.agentStore.delete(id)
                                    runtime.agentRuntime.refreshSnapshot()
                                },
                                modifier = Modifier.fillMaxSize().padding(16.dp),
                            )
                        }
                    }
                }
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
    }

    override fun onResume() {
        super.onResume()
        AuroraRuntime.refreshApplications(applicationContext)
        appCount = runtime.registry.allApps().count { it.isLaunchable }
        accessibilityEnabled = AuroraAccessibilityService.instance != null
        refreshRoleStatus()
        refreshMemories()
    }

    override fun onPause() {
        super.onPause()
        if (micListening) {
            voiceJob?.cancel()
            voiceController.cancelAll()
            micListening = false
        }
    }

    override fun onDestroy() {
        if (isChangingConfigurations && isExecuting) AuroraRuntime.reviewInterruptedPlan(activePlan)
        ttsEngine.shutdown()
        super.onDestroy()
    }

    private fun refreshRoleStatus() {
        roleStatus = AssistantRoleHelper.getStatus(this)
    }

    private fun runCommand(command: String) {
        if (isExecuting || command.isBlank()) return
        messages += ChatMessage(UUID.randomUUID().toString(), true, command, System.currentTimeMillis())
        val messageId = UUID.randomUUID().toString()
        messages += ChatMessage(messageId, false, "Understanding your request…", System.currentTimeMillis())
        activeJob =
            lifecycleScope.launch {
                isExecuting = true
                activePlan = null
                try {
                    val engine = AuroraRuntime.createExecutionEngine(applicationContext)
                    val result =
                        engine.execute(
                            command = command,
                            confirmStep = { step ->
                                val deferred = CompletableDeferred<Boolean>()
                                confirmDeferred = deferred
                                pendingConfirmation = step
                                deferred.await()
                            },
                            onUpdate = { plan ->
                                activePlan = plan
                                updatePlanMessage(messageId, plan)
                            },
                        )
                    updatePlanMessage(messageId, result.plan, result.message)
                    recordHistory(command, result.plan, result.state, result.message)
                    AuroraRuntime.initialize(applicationContext).agentRuntime.recordExecutionResult(command, result)
                    if (result.state == TaskState.WAITING_FOR_USER) {
                        ProactiveAgentNotifier.notifyPendingWorkIfPermitted(applicationContext)
                    }
                    if (result.state == TaskState.WAITING_FOR_USER && result.intent.requiresUserReview) {
                        AuroraRuntime.reviewInterruptedPlan(result.plan)
                    } else if (result.state in setOf(TaskState.COMPLETED, TaskState.FAILED, TaskState.CANCELLED)) {
                        AuroraRuntime.reviewInterruptedPlan(null)
                    }
                    refreshMemories()
                    applyRememberedPreferences()
                    voiceController.speakResponse(result.message)
                } catch (cancelled: CancellationException) {
                    AuroraRuntime.reviewInterruptedPlan(activePlan)
                    updatePlanMessage(messageId, null, "Task interrupted. Review it before continuing; no remaining steps were executed.")
                } catch (error: Exception) {
                    updatePlanMessage(messageId, null, "Aurora stopped safely: ${error.message ?: error.javaClass.simpleName}")
                } finally {
                    confirmDeferred?.cancel()
                    confirmDeferred = null
                    pendingConfirmation = null
                    isExecuting = false
                    activeJob = null
                }
            }
    }

    private fun updatePlanMessage(
        id: String,
        plan: ActionPlan?,
        text: String? = null,
    ) {
        val index = messages.indexOfFirst { it.id == id }
        if (index < 0) return
        messages[index] =
            messages[index].let { current ->
                current.copy(text = text ?: current.text, plan = plan ?: current.plan)
            }
    }

    private fun recordHistory(
        command: String,
        plan: ActionPlan?,
        state: TaskState,
        summary: String,
    ) {
        val status =
            when (state) {
                TaskState.COMPLETED -> StepStatus.SUCCEEDED
                TaskState.CANCELLED -> StepStatus.CANCELLED
                TaskState.FAILED -> StepStatus.FAILED
                TaskState.WAITING_FOR_USER ->
                    if (plan?.steps?.any {
                            it.status == StepStatus.HANDED_OFF
                        } == true
                    ) {
                        StepStatus.HANDED_OFF
                    } else {
                        StepStatus.AWAITING_CONFIRMATION
                    }
                else -> StepStatus.RUNNING
            }
        val entry =
            TaskHistoryEntry(
                plan?.planId ?: UUID.randomUUID().toString(),
                command,
                plan?.understoodIntent ?: "Request",
                System.currentTimeMillis(),
                status,
                summary,
                plan?.steps.orEmpty(),
            )
        if (settings.persistTaskHistory && !runtime.persistence.saveHistory(listOf(entry) + history)) {
            appendSystemMessage("Task history could not be persisted; it was left in this in-memory session only.")
        }
        history.add(0, entry)
    }

    private fun updateSettings(updated: AssistantSettings) {
        if (!runtime.persistence.saveSettings(updated)) {
            appendSystemMessage("Settings could not be saved; the previous persisted settings remain active.")
            return
        }
        settings = updated
        val historySaved =
            if (!updated.persistTaskHistory) {
                runtime.persistence.saveHistory(emptyList())
            } else {
                runtime.persistence.saveHistory(history)
            }
        if (!historySaved) appendSystemMessage("History preference was saved, but history storage could not be updated.")
    }

    private fun clearHistory() {
        if (runtime.persistence.saveHistory(emptyList())) {
            history.clear()
        } else {
            appendSystemMessage("Saved history could not be cleared; no deletion success is claimed.")
        }
    }

    private fun refreshMemories() {
        memories.clear()
        memories += runtime.memoryStore.listAll()
    }

    private fun applyRememberedPreferences() {
        val theme = runtime.memoryStore.get(MemoryCategory.PREFERENCE, "theme")?.value?.lowercase()
        val dark =
            when {
                theme?.contains("dark") == true -> true
                theme?.contains("light") == true -> false
                else -> return
            }
        if (settings.darkTheme != dark) updateSettings(settings.copy(darkTheme = dark))
    }

    private fun deleteMemory(id: String) {
        if (runtime.memoryStore.delete(id)) {
            AuroraRuntime.refreshApplications(applicationContext)
            refreshMemories()
        } else {
            appendSystemMessage("Memory could not be deleted; it remains saved.")
        }
    }

    private fun clearMemories() {
        if (runtime.memoryStore.clearAll()) {
            AuroraRuntime.refreshApplications(applicationContext)
            refreshMemories()
        } else {
            appendSystemMessage("Memories could not be cleared; no deletion success is claimed.")
        }
    }

    private fun handleVoiceToggle() {
        if (micListening) {
            voiceJob?.cancel()
            voiceController.cancelAll()
            micListening = false
            return
        }
        if (!settings.voiceEnabled) {
            appendSystemMessage("Voice is disabled in Settings. Text input remains available.")
            return
        }
        if (ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            micPermLauncher.launch(Manifest.permission.RECORD_AUDIO)
            return
        }
        startVoiceCapture()
    }

    private fun startVoiceCapture() {
        voiceJob?.cancel()
        voiceJob =
            lifecycleScope.launch {
                micListening = true
                try {
                    val transcript = voiceController.startPushToTalk()
                    if (!transcript.isNullOrBlank()) {
                        runCommand(transcript)
                    } else if (voiceController.state != VoiceState.IDLE || voiceController.lastError != null) {
                        appendSystemMessage(voiceController.lastError ?: "Voice input unavailable. Use text input.")
                    }
                } finally {
                    micListening = false
                }
            }
    }

    private fun cancelActive() {
        activeJob?.cancel()
        voiceJob?.cancel()
        voiceController.cancelAll()
        confirmDeferred?.complete(false)
        confirmDeferred = null
        pendingConfirmation = null
        micListening = false
    }

    private fun appendSystemMessage(text: String) {
        messages += ChatMessage(UUID.randomUUID().toString(), false, text, System.currentTimeMillis())
    }
}
