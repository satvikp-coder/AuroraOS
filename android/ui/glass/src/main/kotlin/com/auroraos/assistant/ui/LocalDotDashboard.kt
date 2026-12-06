package com.auroraos.assistant.ui

import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.auroraos.assistant.model.AgentEvent
import com.auroraos.assistant.model.AgentTask
import com.auroraos.assistant.model.ApprovalRequest
import com.auroraos.assistant.model.LocalModelState
import com.auroraos.assistant.model.MemoryEntry
import com.auroraos.assistant.model.TaskState

/**
 * Native Jetpack Compose Aurora Local Dot dashboard ported from the Aurora Glass
 * design language, bound exclusively to live AuroraAgentRuntime & SqliteAgentStore state.
 */
@Composable
fun LocalDotDashboard(
    modelState: LocalModelState,
    tasks: List<AgentTask>,
    approvals: List<ApprovalRequest>,
    events: List<AgentEvent>,
    memories: List<MemoryEntry>,
    onApprove: (String) -> Unit,
    onDeny: (String) -> Unit,
    onCancelTask: (String) -> Unit,
    onDeleteMemory: (String) -> Unit,
    modifier: Modifier = Modifier,
) {
    LazyColumn(
        modifier = modifier.fillMaxWidth(),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        item {
            ModelStatusHeader(modelState = modelState)
        }

        if (approvals.isNotEmpty()) {
            item {
                SectionTitle("Pending Approvals (${approvals.size})")
            }
            items(approvals, key = { it.id }) { approval ->
                ApprovalCard(
                    approval = approval,
                    onApprove = { onApprove(approval.id) },
                    onDeny = { onDeny(approval.id) },
                )
            }
        }

        item {
            SectionTitle("Tasks (${tasks.size})")
        }
        if (tasks.isEmpty()) {
            item {
                EmptyGlassNote("No persisted tasks yet. Ask Aurora to start a workflow.")
            }
        } else {
            items(tasks, key = { it.id }) { task ->
                TaskCard(
                    task = task,
                    onCancel = { onCancelTask(task.id) },
                )
            }
        }

        item {
            SectionTitle("Saved Memories (${memories.size})")
        }
        if (memories.isEmpty()) {
            item {
                EmptyGlassNote("No user-approved memories stored.")
            }
        } else {
            items(memories, key = { it.id }) { mem ->
                MemoryCard(
                    entry = mem,
                    onDelete = { onDeleteMemory(mem.id) },
                )
            }
        }

        if (events.isNotEmpty()) {
            item {
                SectionTitle("Activity Timeline (${events.size})")
            }
            items(events.takeLast(15).reversed(), key = { it.id }) { event ->
                TimelineRow(event = event)
            }
        }
    }
}

@Composable
private fun ModelStatusHeader(modelState: LocalModelState) {
    val badgeColor =
        when (modelState) {
            LocalModelState.READY -> AuroraColors.OkGreen
            LocalModelState.LOADING -> AuroraColors.WarnAmber
            LocalModelState.ERROR -> AuroraColors.DangerRed
            LocalModelState.UNAVAILABLE -> AuroraColors.WarnAmber
        }
    Card(
        colors = CardDefaults.cardColors(containerColor = AuroraColors.GlassSurfaceDark),
        border = BorderStroke(1.dp, AuroraColors.GlassBorderDark),
        shape = RoundedCornerShape(16.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            modifier = Modifier.padding(14.dp).fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "Local AI Runtime",
                    style = MaterialTheme.typography.titleSmall,
                    color = MaterialTheme.colorScheme.onSurface,
                    fontWeight = FontWeight.SemiBold,
                )
                Text(
                    text =
                        if (modelState == LocalModelState.UNAVAILABLE) {
                            "Offline deterministic planner active (no neural weights bundled)"
                        } else {
                            "State: ${modelState.name}"
                        },
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            Surface(
                color = badgeColor.copy(alpha = 0.16f),
                shape = RoundedCornerShape(999.dp),
            ) {
                Text(
                    text = modelState.name,
                    color = badgeColor,
                    style = MaterialTheme.typography.labelSmall,
                    modifier = Modifier.padding(horizontal = 10.dp, vertical = 4.dp),
                )
            }
        }
    }
}

@Composable
private fun ApprovalCard(
    approval: ApprovalRequest,
    onApprove: () -> Unit,
    onDeny: () -> Unit,
) {
    Card(
        colors = CardDefaults.cardColors(containerColor = AuroraColors.GlassSurfaceElevated),
        border = BorderStroke(1.dp, AuroraColors.WarnAmber.copy(alpha = 0.6f)),
        shape = RoundedCornerShape(16.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column(modifier = Modifier.padding(14.dp)) {
            Text(
                text = approval.targetApp ?: "Consequential Action",
                style = MaterialTheme.typography.labelMedium,
                color = AuroraColors.WarnAmber,
                fontWeight = FontWeight.Bold,
            )
            Spacer(modifier = Modifier.height(4.dp))
            Text(
                text = approval.actionDescription,
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurface,
            )
            Spacer(modifier = Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(
                    onClick = onApprove,
                    colors = ButtonDefaults.buttonColors(containerColor = AuroraColors.AuroraBlue),
                ) {
                    Text("Approve")
                }
                OutlinedButton(onClick = onDeny) {
                    Text("Deny")
                }
            }
        }
    }
}

@Composable
private fun TaskCard(
    task: AgentTask,
    onCancel: () -> Unit,
) {
    val active = task.state !in setOf(TaskState.COMPLETED, TaskState.FAILED, TaskState.CANCELLED)
    Card(
        colors = CardDefaults.cardColors(containerColor = AuroraColors.GlassSurfaceDark),
        border = BorderStroke(1.dp, AuroraColors.GlassBorderDark),
        shape = RoundedCornerShape(14.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            modifier = Modifier.padding(12.dp).fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = task.command,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurface,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(
                    text = "State: ${task.state.name} • Step ${task.currentStepIndex}/${task.totalSteps}",
                    style = MaterialTheme.typography.labelSmall,
                    color = AuroraColors.AuroraTeal,
                )
            }
            if (active) {
                Spacer(modifier = Modifier.width(8.dp))
                TextButton(onClick = onCancel) {
                    Text("Cancel", color = AuroraColors.DangerRed)
                }
            }
        }
    }
}

@Composable
private fun MemoryCard(
    entry: MemoryEntry,
    onDelete: () -> Unit,
) {
    Card(
        colors = CardDefaults.cardColors(containerColor = AuroraColors.GlassSurfaceDark),
        border = BorderStroke(1.dp, AuroraColors.GlassBorderDark),
        shape = RoundedCornerShape(12.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            modifier = Modifier.padding(12.dp).fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "${entry.category.name}: ${entry.key}",
                    style = MaterialTheme.typography.labelMedium,
                    color = AuroraColors.AuroraBlue,
                )
                Text(
                    text = entry.value,
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurface,
                )
            }
            TextButton(onClick = onDelete) {
                Text("Delete", color = AuroraColors.DangerRed)
            }
        }
    }
}

@Composable
private fun TimelineRow(event: AgentEvent) {
    Card(
        colors = CardDefaults.cardColors(containerColor = AuroraColors.DeepSlate),
        border = BorderStroke(1.dp, AuroraColors.GlassBorderDark),
        shape = RoundedCornerShape(10.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Column(modifier = Modifier.padding(10.dp)) {
            Text(
                text = event.type,
                style = MaterialTheme.typography.labelSmall,
                color = AuroraColors.AuroraTeal,
            )
            Text(
                text = event.message,
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun SectionTitle(title: String) {
    Text(
        text = title,
        style = MaterialTheme.typography.titleSmall,
        color = MaterialTheme.colorScheme.onBackground,
        fontWeight = FontWeight.SemiBold,
    )
}

@Composable
private fun EmptyGlassNote(text: String) {
    Text(
        text = text,
        style = MaterialTheme.typography.bodySmall,
        color = MaterialTheme.colorScheme.onSurfaceVariant,
    )
}
