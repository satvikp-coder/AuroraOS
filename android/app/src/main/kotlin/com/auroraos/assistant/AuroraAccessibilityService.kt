package com.auroraos.assistant

import android.accessibilityservice.AccessibilityService
import android.app.KeyguardManager
import android.os.Bundle
import android.view.accessibility.AccessibilityEvent
import android.view.accessibility.AccessibilityNodeInfo
import com.auroraos.assistant.broker.AccessibilitySafetyPolicy
import com.auroraos.assistant.broker.ScreenObserver
import com.auroraos.assistant.broker.ScreenSemantics
import com.auroraos.assistant.broker.ScreenTextSanitizer
import com.auroraos.assistant.broker.SensitiveMemoryGuard
import com.auroraos.assistant.model.ScreenContext
import com.auroraos.assistant.model.ScreenControl

data class AccessibilityDispatch(
    val accepted: Boolean,
    val message: String,
    val targetResourceId: String? = null,
    val targetSemantics: String? = null,
)

/** Opt-in, on-demand semantic observation. No background screen archive is maintained. */
class AuroraAccessibilityService : AccessibilityService(), ScreenObserver {
    @Volatile
    private var windowGeneration: Long = 0L

    @Volatile
    private var lastActivityName: String? = null

    override val isAccessibilityEnabled: Boolean get() = true

    override fun onServiceConnected() {
        super.onServiceConnected()
        instance = this
    }

    override fun onAccessibilityEvent(event: AccessibilityEvent?) {
        if (event?.eventType == AccessibilityEvent.TYPE_WINDOW_STATE_CHANGED) {
            lastActivityName = event.className?.toString()
        }
        windowGeneration++
    }

    override fun onInterrupt() = Unit

    override fun onDestroy() {
        if (instance === this) instance = null
        super.onDestroy()
    }

    override fun currentScreen(): ScreenContext? {
        val root = rootInActiveWindow ?: return null
        val packageName = root.packageName?.toString() ?: return null
        if (isSecureContext(packageName, root)) return null
        val controls = mutableListOf<ScreenControl>()
        val texts = mutableListOf<String>()
        val inputHints = mutableListOf<String>()
        val selected = mutableListOf<String>()
        var dialog = false
        var visited = 0

        fun visit(
            node: AccessibilityNodeInfo,
            depth: Int,
        ) {
            if (depth > 12 || visited >= 250 || node.isPassword) return
            visited++
            val text = node.text?.toString()
            val description = node.contentDescription?.toString()
            val hint = node.hintText?.toString()
            val resourceId = node.viewIdResourceName
            val className = node.className?.toString()
            if (className?.contains("Dialog", true) == true || className?.contains("Alert", true) == true) dialog = true
            if (node.isVisibleToUser) {
                listOfNotNull(text, description).forEach { if (it.isNotBlank()) texts += it }
                if (node.isEditable) listOfNotNull(hint, text, description, resourceId).forEach { if (it.isNotBlank()) inputHints += it }
                if (node.isSelected) listOfNotNull(text, description).forEach { if (it.isNotBlank()) selected += it }
                controls +=
                    ScreenControl(
                        text = text?.take(240),
                        contentDescription = description?.take(240),
                        hint = hint?.take(240),
                        resourceId = resourceId?.take(256),
                        className = className?.take(128),
                        isClickable = node.isClickable,
                        isEditable = node.isEditable,
                        isEnabled = node.isEnabled,
                        isVisible = true,
                        isSelected = node.isSelected,
                    )
            }
            for (index in 0 until node.childCount) {
                val child = node.getChild(index) ?: continue
                visit(child, depth + 1)
            }
        }
        visit(root, 0)
        val isConversation = packageName in CONVERSATION_PACKAGES
        val scopedControls =
            if (isConversation) {
                controls.filter { control ->
                    ScreenSemantics.isConversationControl(control.resourceId, control.contentDescription, control.isEditable)
                }
            } else {
                controls
            }
        val scopedTexts =
            if (isConversation) {
                scopedControls.flatMap { listOfNotNull(it.text, it.contentDescription) }
            } else {
                texts
            }
        val sanitizedTexts = ScreenTextSanitizer.sanitize(scopedTexts)
        val sanitizedControls =
            scopedControls.filter { control ->
                listOfNotNull(control.text, control.contentDescription).none { candidate ->
                    ScreenTextSanitizer.sanitize(listOf(candidate)).isEmpty()
                }
            }.take(100)
        val appLabel =
            try {
                packageManager.getApplicationLabel(packageManager.getApplicationInfo(packageName, 0)).toString()
            } catch (_: Exception) {
                packageName
            }
        return ScreenContext(
            packageName = packageName,
            appLabel = appLabel,
            activityName = lastActivityName,
            visibleTexts = sanitizedTexts,
            clickableLabels =
                ScreenTextSanitizer.sanitize(
                    sanitizedControls.filter { it.isClickable }.flatMap { listOfNotNull(it.text, it.contentDescription) },
                ),
            inputFieldHints =
                ScreenTextSanitizer.sanitize(
                    if (isConversation) {
                        sanitizedControls.filter {
                            it.isEditable
                        }.flatMap { listOfNotNull(it.contentDescription, it.resourceId) }
                    } else {
                        inputHints
                    },
                ),
            selectedItems =
                ScreenTextSanitizer.sanitize(
                    if (isConversation) {
                        sanitizedControls.filter { it.isSelected }.flatMap {
                            listOfNotNull(
                                it.text,
                                it.contentDescription,
                            )
                        }
                    } else {
                        selected
                    },
                ),
            navigationState = "window_$windowGeneration",
            hasDialog = dialog,
            controls = sanitizedControls,
        )
    }

    override fun clickByLabel(label: String): Boolean = performScopedAction("click", label, null).accepted

    override fun inputText(
        hintOrLabel: String,
        text: String,
    ): Boolean = performScopedAction("set_text", hintOrLabel, text).accepted

    override fun scrollForward(): Boolean {
        val root = rootInActiveWindow ?: return false
        return findScrollable(root)?.performAction(AccessibilityNodeInfo.ACTION_SCROLL_FORWARD) == true
    }

    fun performScopedAction(
        actionType: String,
        target: String,
        text: String?,
        expectedPackage: String? = null,
    ): AccessibilityDispatch {
        val root = rootInActiveWindow ?: return AccessibilityDispatch(false, "No active window is available to inspect.")
        val actualPackage = root.packageName?.toString() ?: return AccessibilityDispatch(false, "The foreground package is unavailable.")
        if (expectedPackage != null && actualPackage != expectedPackage) {
            return AccessibilityDispatch(false, "Foreground package changed; action cancelled before dispatch.")
        }
        if (isSecureContext(actualPackage, root)) {
            return AccessibilityDispatch(false, "Lock screens, system permission dialogs and secure windows are never automated.")
        }
        if (actionType.equals("click", true) && AccessibilitySafetyPolicy.isAlwaysBlocked(target)) {
            return AccessibilityDispatch(false, "Payment, purchase and credential controls are blocked.")
        }
        val node =
            findNodeByTextOrDesc(root, target, editableOnly = actionType.equals("set_text", true))
                ?: return AccessibilityDispatch(false, "No single unambiguous visible semantic control matched '$target'. Reinspect the screen.")
        val actionableNode =
            if (actionType.equals("click", true)) {
                actionableAncestor(node) ?: return AccessibilityDispatch(false, "The matched control is not currently clickable.")
            } else {
                node
            }
        val actualSemantics = semantics(actionableNode) + " " + semantics(node)
        AccessibilitySafetyPolicy.resolvedControlError(target, actualSemantics)?.let {
            return AccessibilityDispatch(false, it)
        }
        return when (actionType.lowercase()) {
            "click" ->
                AccessibilityDispatch(
                    actionableNode.performAction(AccessibilityNodeInfo.ACTION_CLICK),
                    "Click dispatch requested; its semantic postcondition must be reinspected.",
                    actionableNode.viewIdResourceName,
                    actualSemantics,
                )
            "set_text" -> {
                if (node.isPassword || !node.isEditable || !node.isEnabled) {
                    return AccessibilityDispatch(
                        false,
                        "Password, read-only and disabled fields are never edited.",
                    )
                }
                if (!SensitiveMemoryGuard.isAllowed(
                        "$target $actualSemantics",
                        text.orEmpty(),
                    )
                ) {
                    return AccessibilityDispatch(false, "Sensitive input is blocked by the resolved field semantics.")
                }
                val args =
                    Bundle().apply {
                        putCharSequence(AccessibilityNodeInfo.ACTION_ARGUMENT_SET_TEXT_CHARSEQUENCE, text.orEmpty())
                    }
                AccessibilityDispatch(
                    node.performAction(AccessibilityNodeInfo.ACTION_SET_TEXT, args),
                    "Text dispatch requested; the same field must be reinspected.",
                    node.viewIdResourceName,
                    identitySemantics(node),
                )
            }
            else -> AccessibilityDispatch(false, "Unsupported accessibility action.")
        }
    }

    private fun findNodeByTextOrDesc(
        root: AccessibilityNodeInfo,
        target: String,
        editableOnly: Boolean,
    ): AccessibilityNodeInfo? {
        val nodes = mutableListOf<AccessibilityNodeInfo>()

        fun collect(
            node: AccessibilityNodeInfo,
            depth: Int,
        ) {
            if (depth > 12 || nodes.size >= 250) return
            if (node.isVisibleToUser && node.isEnabled && (!editableOnly || node.isEditable)) nodes += node
            for (index in 0 until node.childCount) node.getChild(index)?.let { collect(it, depth + 1) }
        }
        collect(root, 0)

        fun candidates(node: AccessibilityNodeInfo): List<String> =
            listOfNotNull(
                node.viewIdResourceName,
                node.text?.toString(),
                node.contentDescription?.toString(),
                node.hintText?.toString(),
            )
        ScreenSemantics.uniqueMatch(
            nodes,
            exact = { node -> candidates(node).any { it.equals(target, true) } },
            partial = { node -> candidates(node).any { it.contains(target, true) } },
        )?.let { return it }
        if (target.equals("search", true)) {
            return nodes.filter { node ->
                candidates(node).any { value -> SEARCH_SYNONYMS.any { synonym -> value.contains(synonym, true) } }
            }.singleOrNull()
        }
        return null
    }

    private fun semantics(node: AccessibilityNodeInfo): String =
        listOfNotNull(
            node.viewIdResourceName,
            node.text?.toString(),
            node.contentDescription?.toString(),
            node.hintText?.toString(),
        ).joinToString(" ")

    private fun identitySemantics(node: AccessibilityNodeInfo): String =
        listOfNotNull(
            node.viewIdResourceName,
            node.contentDescription?.toString(),
            node.hintText?.toString(),
        ).joinToString(" ")

    private fun actionableAncestor(node: AccessibilityNodeInfo): AccessibilityNodeInfo? {
        var current: AccessibilityNodeInfo? = node
        repeat(5) {
            val value = current ?: return null
            if (value.isVisibleToUser && value.isEnabled && value.isClickable) return value
            current = value.parent
        }
        return null
    }

    private fun findScrollable(root: AccessibilityNodeInfo): AccessibilityNodeInfo? {
        if (root.isScrollable && root.isVisibleToUser) return root
        for (index in 0 until root.childCount) {
            root.getChild(index)?.let { child -> findScrollable(child)?.let { return it } }
        }
        return null
    }

    private fun isSecureContext(
        packageName: String,
        root: AccessibilityNodeInfo,
    ): Boolean {
        val keyguard = getSystemService(KeyguardManager::class.java)
        if (keyguard?.isKeyguardLocked == true) return true
        if (packageName == "com.android.systemui" || packageName.contains("permissioncontroller") || packageName.contains("packageinstaller")) return true
        val texts = mutableListOf<String>()

        fun collect(
            node: AccessibilityNodeInfo,
            depth: Int,
        ) {
            if (depth > 6 || texts.size >= 50) return
            node.text?.toString()?.let(texts::add)
            for (index in 0 until node.childCount) node.getChild(index)?.let { collect(it, depth + 1) }
        }
        collect(root, 0)
        val combined = texts.joinToString(" ").lowercase()
        return combined.contains("permission") && (combined.contains("allow") || combined.contains("deny"))
    }

    companion object {
        private val SEARCH_SYNONYMS = listOf("search", "find", "query", "खोज", "खोजें")
        private val CONVERSATION_PACKAGES =
            setOf(
                "com.whatsapp",
                "com.whatsapp.w4b",
                "com.google.android.apps.messaging",
                "com.samsung.android.messaging",
                "com.android.messaging",
                "org.telegram.messenger",
                "com.facebook.orca",
            )

        @Volatile
        var instance: AuroraAccessibilityService? = null
            private set
    }
}
