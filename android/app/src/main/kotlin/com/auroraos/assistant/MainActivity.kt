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
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.Job
import kotlinx.coroutines.launch
import java.util.UUID

class MainActivity : ComponentActivity() {
    private val aiBackend = Qwen3LocalBackend()
    private lateinit var broker: ActionBroker
    private var activeJob: Job? = null

    private val micPermLauncher = registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        if (!granted) {
            appendSystemMessage("Microphone permission denied. Text input remains available.")
        }
    }

    private val messages = mutableStateListOf<ChatMessage>()
    private val history = mutableStateListOf<TaskHistoryEntry>()
    private var settings by mutableStateOf(AssistantSettings())
    private var pendingConfirmation by mutableStateOf<PlannedStep?>(null)
    private var confirmDeferred: CompletableDeferred<Boolean>? = null
    private var micListening by mutableStateOf(false)
    private var isExecuting by mutableStateOf(false)

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        broker = ActionBroker(
            executor = AndroidToolExecutor(applicationContext),
            accessibilityEnabled = { AuroraAccessibilityService.instance != null }
        )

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
                }
            )
        }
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
            val finalStatus = if (finalPlan.isCancelled) StepStatus.CANCELLED
            else if (finalPlan.steps.all { it.status == StepStatus.SUCCEEDED }) StepStatus.SUCCEEDED
            else StepStatus.FAILED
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
        }
    }

    private fun handleVoiceToggle() {
        val granted = ContextCompat.checkSelfPermission(this, Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
        if (!granted) {
            micPermLauncher.launch(Manifest.permission.RECORD_AUDIO)
            return
        }
        micListening = !micListening
        if (!micListening) {
            appendSystemMessage("Voice capture stopped.")
        }
    }

    private fun cancelActive() {
        activeJob?.cancel()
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
