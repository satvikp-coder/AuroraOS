package com.auroraos.assistant

import android.app.role.RoleManager
import android.content.Context
import android.content.Intent
import android.os.Build
import android.provider.Settings

data class AssistantRoleStatus(
    val roleSupported: Boolean,
    val isDefaultAssistant: Boolean,
)

object AssistantRoleHelper {
    fun getStatus(context: Context): AssistantRoleStatus {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) {
            return AssistantRoleStatus(roleSupported = false, isDefaultAssistant = false)
        }
        val rm =
            context.getSystemService(RoleManager::class.java)
                ?: return AssistantRoleStatus(roleSupported = false, isDefaultAssistant = false)
        val avail = rm.isRoleAvailable(RoleManager.ROLE_ASSISTANT)
        val held = avail && rm.isRoleHeld(RoleManager.ROLE_ASSISTANT)
        return AssistantRoleStatus(roleSupported = avail, isDefaultAssistant = held)
    }

    fun createSelectAssistantIntent(context: Context): Intent {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val rm = context.getSystemService(RoleManager::class.java)
            if (rm != null && rm.isRoleAvailable(RoleManager.ROLE_ASSISTANT)) {
                return rm.createRequestRoleIntent(RoleManager.ROLE_ASSISTANT)
            }
        }
        return Intent(Settings.ACTION_VOICE_INPUT_SETTINGS)
    }
}
