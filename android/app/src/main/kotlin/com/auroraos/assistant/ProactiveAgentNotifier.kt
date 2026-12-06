package com.auroraos.assistant

import android.Manifest
import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat

/**
 * Proactive local agent notifier for incomplete tasks and pending approvals.
 * Respects Android 13+ POST_NOTIFICATIONS permission and never monitors unrelated apps.
 */
object ProactiveAgentNotifier {
    private const val CHANNEL_ID = "aurora_local_dot_tasks"
    private const val NOTIFICATION_ID = 3210

    fun notifyPendingWorkIfPermitted(context: Context): Boolean {
        val appContext = context.applicationContext
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val granted =
                ContextCompat.checkSelfPermission(
                    appContext,
                    Manifest.permission.POST_NOTIFICATIONS,
                ) == PackageManager.PERMISSION_GRANTED
            if (!granted) return false
        }

        val state = AuroraRuntime.initialize(appContext)
        val incomplete = state.agentRuntime.incompleteTasks()
        val pendingApprovals = state.agentStore.listPendingApprovals()
        if (incomplete.isEmpty() && pendingApprovals.isEmpty()) return false

        val manager =
            appContext.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager
                ?: return false

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val channel =
                NotificationChannel(
                    CHANNEL_ID,
                    "Aurora Local Dot",
                    NotificationManager.IMPORTANCE_DEFAULT,
                )
            manager.createNotificationChannel(channel)
        }

        val summary =
            buildString {
                if (pendingApprovals.isNotEmpty()) {
                    append("${pendingApprovals.size} pending approval(s). ")
                }
                if (incomplete.isNotEmpty()) {
                    append("${incomplete.size} incomplete task(s).")
                }
            }.trim()

        val notification =
            NotificationCompat.Builder(appContext, CHANNEL_ID)
                .setSmallIcon(android.R.drawable.ic_dialog_info)
                .setContentTitle("Aurora Local Dot")
                .setContentText(summary)
                .setAutoCancel(true)
                .build()

        manager.notify(NOTIFICATION_ID, notification)
        return true
    }
}
