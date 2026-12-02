package com.auroraos.assistant

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Bundle
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.*
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import com.auroraos.assistant.ai.Qwen3LocalBackend
import com.auroraos.assistant.broker.ActionBroker
import com.auroraos.assistant.model.*
import com.auroraos.assistant.ui.AuroraAssistantApp
import com.auroraos.assistant.voice.VoiceSessionController
import com.auroraos.assistant.voice.VoiceState
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import java.util.UUID

class MainActivity : ComponentActivity() {
    private val aiBackend = Qwen3LocalBackend()
    private lateinit var broker: ActionBroker
    private lateinit var sttEngine: AndroidSpeechToTextEngine
    private lateinit var ttsEngine: AndroidTextToSpeechEngine
    private lateinit var voiceController: VoiceSessionController
    private var activeJob: Job? = null
    private var voiceJob: Job? = null

    private val micPermLauncher = registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        if (granted) {
            startVoiceCapture()
        } else {
            appendSystemMessage("Microphone permission denied. Text input remains available.")
        }
    }

    private val roleLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        refreshRoleStatus()
    }

    private val messages = mutableStateListOf<ChatMessage>()
    private val history = mutableStateListOf<TaskHistoryEntry>()
    private var settings by mutableStateOf(AssistantSettings())
    private var pendingConfirmation by mutableStateOf<PlannedStep?>(null)
    private var confirmDeferred: CompletableDeferred<Boolean>? = null
    private var micListening by mutableStateOf(false)
    private var isExecuting by mutableStateOf(false)
    private var roleStatus by mutableStateOf(AssistantRoleStatus(roleSupported = false, isDefaultAssistant = false))

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        sttEngine = AndroidSpeechToTextEngine(applicationContext)
        ttsEngine = AndroidTextToSpeechEngine(applicationContext)
        voiceController = VoiceSessionController(
            stt = sttEngine,
            tts = ttsEngine,
            hasMicPermission = {
                ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
            }
        )
        broker = ActionBroker(
            executor = AndroidToolExecutor(applicationContext),
            permissionChecker = { perms ->
                perms.all { p ->
                    ContextCompat.checkSelfPermission(this, p) == PackageManager.PERMISSION_GRANTED
                }
            },
            accessibilityEnabled = { AuroraAccessibilityService.instance != null }
        )
        refreshRoleStatus()

        setContent {
            AuroraAssistantApp(
                messages = messages,
                history = history,
                settings = settings,
                pendingConfirmation = pendingConfirmation,
                micListening = micListening,
                isExecuting = isExecuting,
                onSendCommand = { cmd -> runCommand(cmd) },
                onToggleVoice = { handleVoiceToggle() },
                onCancelExecution = { cancelActive() },
                onConfirmStep = { approved ->
                    confirmDeferred?.complete(approved)
                    pendingConfirmation = null
                },
                onUpdateSettings = { settings = it },
                onClearHistory = { history.clear() },
                onOpenAccessibilitySettings = {
                    startActivity(Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS))
                },
                isDefaultAssistant = roleStatus.isDefaultAssistant,
                assistantRoleSupported = roleStatus.roleSupported,
                onRequestDefaultAssistant = {
                    roleLauncher.launch(AssistantRoleHelper.createSelectAssistantIntent(this))
                }
            )
        }
    }

    override fun onResume() {
        super.onResume()
        refreshRoleStatus()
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
        ttsEngine.shutdown()
        super.onDestroy()
    }

    private fun refreshRoleStatus() {
        roleStatus = AssistantRoleHelper.getStatus(this)
    }

    private fun runCommand(command: String) {
        messages += ChatMessage(
            id = UUID.randomUUID().toString(),
            isUser = true,
            text = command,
            timestampMs = System.currentTimeMillis()
        )
        activeJob?.cancel()
        activeJob = lifecycleScope.launch {
            isExecuting = true
            val plan = aiBackend.generatePlan(command)
            val msgId = UUID.randomUUID().toString()
            messages += ChatMessage(
                id = msgId,
                isUser = false,
                text = "Executing ${plan.understoodIntent}...",
                timestampMs = System.currentTimeMillis(),
                plan = plan
            )
            val finalPlan = broker.executePlan(
                initialPlan = plan,
                confirmStep = { step ->
                    val def = CompletableDeferred<Boolean>()
                    confirmDeferred = def
                    pendingConfirmation = step
                    def.await()
                },
                onUpdate = { updated ->
                    val idx = messages.indexOfFirst { it.id == msgId }
                    if (idx >= 0) messages[idx] = messages[idx].copy(plan = updated)
                }
            )
            val finalStatus = when {
                finalPlan.isCancelled -> StepStatus.CANCELLED
                finalPlan.steps.all { it.status == StepStatus.SUCCEEDED } -> StepStatus.SUCCEEDED
                finalPlan.steps.all { it.status == StepStatus.SUCCEEDED || it.status == StepStatus.HANDED_OFF } -> StepStatus.HANDED_OFF
                else -> StepStatus.FAILED
            }
            history.add(
                0,
                TaskHistoryEntry(
                    planId = finalPlan.planId,
                    userCommand = command,
                    understoodIntent = finalPlan.understoodIntent,
                    timestampMs = System.currentTimeMillis(),
                    finalStatus = finalStatus,
                    summary = finalPlan.steps.lastOrNull()?.result?.message ?: finalStatus.name,
                    steps = finalPlan.steps
                )
            )
            isExecuting = false
            val spoken = finalPlan.steps.lastOrNull()?.result?.message ?: finalPlan.understoodIntent
            voiceController.speakResponse(spoken)
        }
    }

    private fun handleVoiceToggle() {
        if (micListening) {
            voiceJob?.cancel()
            voiceController.cancelAll()
            micListening = false
            return
        }
        val granted = ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
        if (!granted) {
            micPermLauncher.launch(Manifest.permission.RECORD_AUDIO)
            return
        }
        startVoiceCapture()
    }

    private fun startVoiceCapture() {
        voiceJob?.cancel()
        voiceJob = lifecycleScope.launch {
            micListening = true
            val transcript = voiceController.startPushToTalk()
            micListening = false
            if (!transcript.isNullOrBlank()) {
                runCommand(transcript)
            } else if (voiceController.state != VoiceState.IDLE || voiceController.lastError != null) {
                appendSystemMessage(voiceController.lastError ?: "Voice input unavailable. Use text input.")
            }
        }
    }

    private fun cancelActive() {
        activeJob?.cancel()
        voiceJob?.cancel()
        voiceController.cancelAll()
        micListening = false
        confirmDeferred?.complete(false)
        pendingConfirmation = null
        isExecuting = false
    }

    private fun appendSystemMessage(text: String) {
        messages += ChatMessage(
            id = UUID.randomUUID().toString(),
            isUser = false,
            text = text,
            timestampMs = System.currentTimeMillis()
        )
    }
}
