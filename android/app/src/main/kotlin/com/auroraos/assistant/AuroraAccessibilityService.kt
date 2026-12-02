package com.auroraos.assistant

import android.accessibilityservice.AccessibilityService
import android.os.Bundle
import android.view.accessibility.AccessibilityEvent
import android.view.accessibility.AccessibilityNodeInfo

class AuroraAccessibilityService : AccessibilityService() {
    override fun onServiceConnected() {
        super.onServiceConnected()
        instance = this
    }

    override fun onAccessibilityEvent(event: AccessibilityEvent?) {
        // Scoped on-demand inspection only; never logs or collects background screen content.
    }

    override fun onInterrupt() {}

    override fun onDestroy() {
        if (instance === this) instance = null
        super.onDestroy()
    }

    fun performScopedAction(actionType: String, target: String, text: String?): Boolean {
        val root = rootInActiveWindow ?: return false
        val node = findNodeByTextOrDesc(root, target) ?: return false
        return when (actionType.lowercase()) {
            "click" -> node.performAction(AccessibilityNodeInfo.ACTION_CLICK)
            "set_text" -> {
                if (node.isPassword) return false
                val args = Bundle().apply {
                    putCharSequence(AccessibilityNodeInfo.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, text.orEmpty())
                }
                node.performAction(AccessibilityNodeInfo.ACTION_SET_TEXT, args)
            }
            else -> false
        }
    }

    private fun findNodeByTextOrDesc(node: AccessibilityNodeInfo, target: String): AccessibilityNodeInfo? {
        val t = node.text?.toString()
        val d = node.contentDescription?.toString()
        if ((t != null && t.contains(target, ignoreCase = true)) ||
            (d != null && d.contains(target, ignoreCase = true))
        ) {
            return node
        }
        for (i in 0 until node.childCount) {
            val child = node.getChild(i) ?: continue
            val found = findNodeByTextOrDesc(child, target)
            if (found != null) return found
        }
        return null
    }

    companion object {
        @Volatile
        var instance: AuroraAccessibilityService? = null
            private set
    }
}
