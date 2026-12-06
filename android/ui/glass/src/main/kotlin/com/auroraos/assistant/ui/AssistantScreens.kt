package com.auroraos.assistant.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.Send
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.History
import androidx.compose.material.icons.filled.Mic
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.auroraos.assistant.model.*

enum class AuroraTab { ASSISTANT, HISTORY, SETTINGS }

@Composable
fun AuroraAssistantApp(
    messages: List<ChatMessage>,
    history: List<TaskHistoryEntry>,
    memories: List<MemoryEntry>,
    settings: AssistantSettings,
    pendingConfirmation: PlannedStep?,
    micListening: Boolean,
    isExecuting: Boolean,
    appCount: Int,
    accessibilityEnabled: Boolean,
    onSendCommand: (String) -> Unit,
    onToggleVoice: () -> Unit,
    onCancelExecution: () -> Unit,
    onConfirmStep: (Boolean) -> Unit,
    onUpdateSettings: (AssistantSettings) -> Unit,
    onClearHistory: () -> Unit,
    onDeleteMemory: (String) -> Unit,
    onClearMemories: () -> Unit,
    onOpenAccessibilitySettings: () -> Unit,
    isDefaultAssistant: Boolean = false,
    assistantRoleSupported: Boolean = false,
    onRequestDefaultAssistant: () -> Unit = {},
) {
    var tab by remember { mutableStateOf(AuroraTab.ASSISTANT) }
    var input by remember { mutableStateOf("") }

    AuroraGlassTheme(darkTheme = settings.darkTheme) {
        Box(
            modifier =
                Modifier
                    .fillMaxSize()
                    .background(auroraBackdropBrush(settings.darkTheme))
                    .systemBarsPadding(),
        ) {
            Column(modifier = Modifier.fillMaxSize()) {
                TopHeader(
                    currentTab = tab,
                    micListening = micListening,
                    onSelectTab = { tab = it },
                )

                Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
                    when (tab) {
                        AuroraTab.ASSISTANT ->
                            AssistantPane(
                                messages = messages,
                                isExecuting = isExecuting,
                                onQuickPrompt = onSendCommand,
                                onCancelExecution = onCancelExecution,
                                modifier = Modifier.fillMaxSize(),
                            )
                        AuroraTab.HISTORY ->
                            HistoryPane(
                                history = history,
                                onClearHistory = onClearHistory,
                                modifier = Modifier.fillMaxSize(),
                            )
                        AuroraTab.SETTINGS ->
                            SettingsPane(
                                settings = settings,
                                memories = memories,
                                appCount = appCount,
                                accessibilityEnabled = accessibilityEnabled,
                                isDefaultAssistant = isDefaultAssistant,
                                assistantRoleSupported = assistantRoleSupported,
                                onUpdateSettings = onUpdateSettings,
                                onDeleteMemory = onDeleteMemory,
                                onClearMemories = onClearMemories,
                                onOpenAccessibilitySettings = onOpenAccessibilitySettings,
                                onRequestDefaultAssistant = onRequestDefaultAssistant,
                                modifier = Modifier.fillMaxSize(),
                            )
                    }
                }

                if (tab == AuroraTab.ASSISTANT) {
                    CommandBar(
                        input = input,
                        micListening = micListening,
                        isExecuting = isExecuting,
                        onInputChange = { input = it },
                        onSend = {
                            if (input.isNotBlank()) {
                                onSendCommand(input.trim())
                                input = ""
                            }
                        },
                        onToggleVoice = onToggleVoice,
                        onCancel = onCancelExecution,
                    )
                }
            }

            if (pendingConfirmation != null) {
                ConfirmationDialog(
                    step = pendingConfirmation,
                    onDecision = onConfirmStep,
                )
            }
        }
    }
}

@Composable
private fun TopHeader(
    currentTab: AuroraTab,
    micListening: Boolean,
    onSelectTab: (AuroraTab) -> Unit,
) {
    Row(
        modifier =
            Modifier
                .fillMaxWidth()
                .padding(horizontal = 16.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        Column {
            Text(
                text = "Aurora",
                style = MaterialTheme.typography.titleLarge,
                fontWeight = FontWeight.Bold,
                color = AuroraColors.AuroraTeal,
            )
            if (micListening) {
                Text(
                    text = "Mic: Listening",
                    style = MaterialTheme.typography.labelSmall,
                    color = AuroraColors.WarnAmber,
                )
            }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(
                selected = currentTab == AuroraTab.ASSISTANT,
                onClick = { onSelectTab(AuroraTab.ASSISTANT) },
                label = { Text("Assistant") },
            )
            IconButton(onClick = { onSelectTab(AuroraTab.HISTORY) }) {
                Icon(Icons.Default.History, contentDescription = "History")
            }
            IconButton(onClick = { onSelectTab(AuroraTab.SETTINGS) }) {
                Icon(Icons.Default.Settings, contentDescription = "Settings")
            }
        }
    }
}

@Composable
private fun AssistantPane(
    messages: List<ChatMessage>,
    isExecuting: Boolean,
    onQuickPrompt: (String) -> Unit,
    onCancelExecution: () -> Unit,
    modifier: Modifier = Modifier,
) {
    LazyColumn(
        modifier = modifier.padding(horizontal = 14.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
        contentPadding = PaddingValues(vertical = 8.dp),
    ) {
        if (messages.isEmpty()) {
            item {
                Column(
                    modifier = Modifier.fillMaxWidth().auroraGlassCard(true).padding(20.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    Text(
                        "Hi! I'm Aurora.",
                        style = MaterialTheme.typography.headlineSmall,
                        fontWeight = FontWeight.Bold,
                        color = AuroraColors.AuroraTeal,
                    )
                    Text(
                        "Tap the mic to speak, or try one of these:",
                        style = MaterialTheme.typography.bodyMedium,
                    )
                    val quickPrompts =
                        listOf(
                            "Open Chrome and search hello",
                            "Search YouTube for ARM64",
                            "Open Google Maps and find coffee",
                            "Set a timer for 5 minutes",
                            "Write an email asking for an extension",
                        )
                    quickPrompts.forEach { prompt ->
                        FilledTonalButton(
                            onClick = { onQuickPrompt(prompt) },
                            modifier = Modifier.fillMaxWidth(),
                            shape = RoundedCornerShape(14.dp),
                        ) {
                            Text(prompt, modifier = Modifier.fillMaxWidth())
                        }
                    }
                }
            }
        }
        items(messages, key = { it.id }) { msg ->
            Column(
                modifier =
                    Modifier
                        .fillMaxWidth()
                        .auroraGlassCard()
                        .padding(14.dp),
            ) {
                Text(
                    text = if (msg.isUser) "You" else "Aurora",
                    style = MaterialTheme.typography.labelMedium,
                    color = if (msg.isUser) AuroraColors.AuroraBlue else AuroraColors.AuroraTeal,
                )
                Spacer(Modifier.height(4.dp))
                Text(msg.text, style = MaterialTheme.typography.bodyMedium)
                msg.plan?.let { plan ->
                    Spacer(Modifier.height(8.dp))
                    ActionPlanCard(plan = plan)
                }
            }
        }
        if (isExecuting) {
            item {
                Row(
                    modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(12.dp),
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.SpaceBetween,
                ) {
                    Text("Executing action plan...", style = MaterialTheme.typography.bodyMedium)
                    TextButton(onClick = onCancelExecution) {
                        Icon(Icons.Default.Close, contentDescription = "Cancel")
                        Spacer(Modifier.width(4.dp))
                        Text("Cancel")
                    }
                }
            }
        }
    }
}

@Composable
private fun ActionPlanCard(plan: ActionPlan) {
    Column(
        modifier =
            Modifier
                .fillMaxWidth()
                .background(Color(0x33000000), RoundedCornerShape(12.dp))
                .padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Text("Plan: ${plan.understoodIntent}", style = MaterialTheme.typography.labelMedium, fontWeight = FontWeight.Bold)
        plan.steps.forEach { step ->
            val (statusLabel, statusColor) =
                when (step.status) {
                    StepStatus.SUCCEEDED -> "Done" to AuroraColors.OkGreen
                    StepStatus.HANDED_OFF -> "Opened" to AuroraColors.AuroraBlue
                    StepStatus.FAILED -> "Could not complete" to AuroraColors.DangerRed
                    StepStatus.CANCELLED -> "Cancelled" to AuroraColors.WarnAmber
                    StepStatus.RUNNING -> "Working..." to AuroraColors.AuroraTeal
                    else -> "Pending" to AuroraColors.AuroraBlue
                }
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text("${step.stepIndex + 1}. ${step.description}", style = MaterialTheme.typography.bodySmall)
                    step.result?.message?.let { m ->
                        Text(m, style = MaterialTheme.typography.labelSmall, color = statusColor)
                    }
                }
                Text(statusLabel, style = MaterialTheme.typography.labelSmall, fontWeight = FontWeight.SemiBold, color = statusColor)
            }
        }
    }
}

@Composable
private fun CommandBar(
    input: String,
    micListening: Boolean,
    isExecuting: Boolean,
    onInputChange: (String) -> Unit,
    onSend: () -> Unit,
    onToggleVoice: () -> Unit,
    onCancel: () -> Unit,
) {
    Row(
        modifier =
            Modifier
                .fillMaxWidth()
                .padding(12.dp)
                .auroraGlassCard()
                .padding(horizontal = 10.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        IconButton(onClick = onToggleVoice) {
            Icon(
                Icons.Default.Mic,
                contentDescription = "Voice",
                tint = if (micListening) AuroraColors.WarnAmber else MaterialTheme.colorScheme.onSurface,
            )
        }
        OutlinedTextField(
            value = input,
            onValueChange = onInputChange,
            modifier = Modifier.weight(1f),
            placeholder = { Text("Ask Aurora...") },
            singleLine = true,
        )
        if (isExecuting) {
            IconButton(onClick = onCancel) {
                Icon(Icons.Default.Close, contentDescription = "Cancel")
            }
        } else {
            IconButton(onClick = onSend) {
                Icon(Icons.AutoMirrored.Filled.Send, contentDescription = "Send")
            }
        }
    }
}

@Composable
private fun HistoryPane(
    history: List<TaskHistoryEntry>,
    onClearHistory: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Column(modifier = modifier.padding(14.dp)) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text("Task History", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
            TextButton(onClick = onClearHistory) { Text("Clear All") }
        }
        Spacer(Modifier.height(8.dp))
        LazyColumn(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            items(history, key = { it.planId }) { item ->
                Column(modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(12.dp)) {
                    Text(item.userCommand, style = MaterialTheme.typography.bodyMedium, fontWeight = FontWeight.SemiBold)
                    Text("${item.finalStatus.name} — ${item.summary}", style = MaterialTheme.typography.bodySmall)
                }
            }
        }
    }
}

@Composable
private fun SettingsPane(
    settings: AssistantSettings,
    memories: List<MemoryEntry>,
    appCount: Int,
    accessibilityEnabled: Boolean,
    isDefaultAssistant: Boolean,
    assistantRoleSupported: Boolean,
    onUpdateSettings: (AssistantSettings) -> Unit,
    onDeleteMemory: (String) -> Unit,
    onClearMemories: () -> Unit,
    onOpenAccessibilitySettings: () -> Unit,
    onRequestDefaultAssistant: () -> Unit,
    modifier: Modifier = Modifier,
) {
    LazyColumn(
        modifier = modifier.padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        item {
            Text("Settings & Privacy", style = MaterialTheme.typography.titleMedium, fontWeight = FontWeight.Bold)
        }
        item {
            Row(
                modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(14.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("Dark Glass Theme")
                Switch(
                    checked = settings.darkTheme,
                    onCheckedChange = { onUpdateSettings(settings.copy(darkTheme = it)) },
                )
            }
        }
        item {
            Column(modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(14.dp)) {
                Text("Local deterministic understanding", fontWeight = FontWeight.SemiBold)
                Text(
                    "No cloud fallback and no neural Android model runtime is integrated. Aurora validates every proposed tool deterministically.",
                    style = MaterialTheme.typography.bodySmall,
                )
            }
        }
        item {
            Row(
                modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(14.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text("Voice interaction")
                    Text("Uses only an available on-device recognizer and local TTS voice.", style = MaterialTheme.typography.labelSmall)
                }
                Switch(checked = settings.voiceEnabled, onCheckedChange = { onUpdateSettings(settings.copy(voiceEnabled = it)) })
            }
        }
        item {
            Row(
                modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(14.dp),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Column(modifier = Modifier.weight(1f)) {
                    Text("Save task history on this device")
                    Text("Off by default. Only redacted status, timestamps and tool names are saved—never requests, drafts, arguments or screen text.", style = MaterialTheme.typography.labelSmall)
                }
                Switch(checked = settings.persistTaskHistory, onCheckedChange = { onUpdateSettings(settings.copy(persistTaskHistory = it)) })
            }
        }
        item {
            Column(modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(14.dp)) {
                Text("Application discovery", fontWeight = FontWeight.SemiBold)
                Text("$appCount launchable apps are currently visible through permitted PackageManager queries.", style = MaterialTheme.typography.bodySmall)
            }
        }
        item {
            Column(modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(14.dp)) {
                Text("Accessibility Automation (Optional)", fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(4.dp))
                Text(
                    if (accessibilityEnabled) {
                        "Enabled. Aurora can inspect the active task's foreground screen; no background archive is kept."
                    } else {
                        "Disabled. Official intents still work; in-app observation and semantic controls require explicit enablement."
                    },
                    style = MaterialTheme.typography.bodySmall,
                )
                Spacer(Modifier.height(4.dp))
                Text("Lock screens, permission dialogs, password fields and payment controls are denied.", style = MaterialTheme.typography.bodySmall)
                Spacer(Modifier.height(8.dp))
                Button(onClick = onOpenAccessibilitySettings) { Text("Open Android Accessibility Settings") }
            }
        }
        item {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text("Approved memories", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                TextButton(onClick = onClearMemories, enabled = memories.isNotEmpty()) { Text("Delete all") }
            }
        }
        if (memories.isEmpty()) {
            item { Text("No approved memories saved. Aurora never saves every conversation automatically.", style = MaterialTheme.typography.bodySmall) }
        } else {
            items(memories, key = { it.id }) { memory ->
                Row(
                    modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(12.dp),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text("${memory.category.name}: ${memory.key}", style = MaterialTheme.typography.labelMedium)
                        Text(memory.value, style = MaterialTheme.typography.bodySmall)
                    }
                    TextButton(onClick = { onDeleteMemory(memory.id) }) { Text("Delete") }
                }
            }
        }
        item {
            Column(modifier = Modifier.fillMaxWidth().auroraGlassCard().padding(14.dp)) {
                Text("Default Digital Assistant", fontWeight = FontWeight.SemiBold)
                Spacer(Modifier.height(4.dp))
                Text(
                    when {
                        isDefaultAssistant -> "Aurora is currently set as your default digital assistant."
                        assistantRoleSupported -> "Set Aurora as your default assistant to invoke it via supported system gestures."
                        else -> "Assistant role prompt unavailable; use Android Voice Input settings."
                    },
                    style = MaterialTheme.typography.bodySmall,
                )
                Spacer(Modifier.height(8.dp))
                Button(onClick = onRequestDefaultAssistant, enabled = !isDefaultAssistant) {
                    Text(if (isDefaultAssistant) "Default Assistant Active" else "Set Aurora as default assistant")
                }
            }
        }
    }
}

@Composable
private fun ConfirmationDialog(
    step: PlannedStep,
    onDecision: (Boolean) -> Unit,
) {
    AlertDialog(
        onDismissRequest = { onDecision(false) },
        title = { Text("Confirm ${step.riskLevel.name}-Risk Action") },
        text = {
            Column {
                Text(step.description)
                Spacer(Modifier.height(6.dp))
                Text("Tool: ${step.call.toolName}", style = MaterialTheme.typography.labelSmall)
                step.call.arguments.forEach { (key, value) ->
                    Text("$key: $value", style = MaterialTheme.typography.bodySmall)
                }
                Text("Approval applies to this step only.", style = MaterialTheme.typography.labelSmall)
            }
        },
        confirmButton = {
            Button(onClick = { onDecision(true) }) { Text("Approve") }
        },
        dismissButton = {
            TextButton(onClick = { onDecision(false) }) { Text("Cancel") }
        },
    )
}
