package com.auroraos.assistant

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.AlarmClock
import android.provider.Settings
import com.auroraos.assistant.broker.AppDiscoveryRegistry
import com.auroraos.assistant.broker.ScreenSemantics
import com.auroraos.assistant.broker.ToolExecutor
import com.auroraos.assistant.model.ExecutionOutcome
import com.auroraos.assistant.model.ScreenContext
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.ToolResult
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import java.net.URLEncoder

class AndroidToolExecutor(
    private val context: Context,
    private val appRegistry: AppDiscoveryRegistry,
) : ToolExecutor {
    override suspend fun execute(call: ToolCall): ToolResult =
        withContext(Dispatchers.Main.immediate) {
            when (call.toolName) {
                "find_apps" -> findApps(call)
                "open_app" -> openApp(call)
                "open_url" -> openUrl(call)
                "web_search" -> webSearch(call)
                "youtube_open" -> youtubeOpen(call)
                "media_search" -> mediaSearch(call)
                "draft_email" -> draftEmail(call)
                "create_timer" -> createTimer(call)
                "open_settings" -> openSettings(call)
                "open_maps" -> openMaps(call)
                "await_foreground" -> awaitForeground(call)
                "observe_screen" -> observeScreen(call)
                "screen_click" -> screenClick(call)
                "screen_input" -> screenInput(call)
                "accessibility_action" -> accessibilityAction(call)
                else -> fail(call, "Unsupported tool: ${call.toolName}")
            }
        }

    private fun findApps(call: ToolCall): ToolResult {
        val query = call.arguments["query"]?.lowercase()?.trim().orEmpty()
        val apps =
            appRegistry.allApps().filter {
                query.isEmpty() || it.label.lowercase().contains(query) || it.packageName.lowercase().contains(query)
            }.take(10)
        return ToolResult(
            call.id,
            call.toolName,
            success = true,
            verified = true,
            message = if (apps.isEmpty()) "No matching launchable apps found." else apps.joinToString { "${it.label} (${it.packageName})" },
        )
    }

    private suspend fun openApp(call: ToolCall): ToolResult {
        val requestedPackage = call.arguments["package_name"]?.takeIf { it.isNotBlank() }
        val requestedLabel = call.arguments["app_name"]?.trim().orEmpty()
        val target = requestedPackage ?: requestedLabel
        val app =
            if (requestedPackage != null) {
                appRegistry.findByPackage(requestedPackage) ?: return fail(call, "Package '$requestedPackage' is not installed or not visible to Aurora; no label fallback was attempted.")
            } else {
                appRegistry.findByName(requestedLabel)
            } ?: return fail(call, "Application '$target' is not installed or not visible to Aurora.")
        if (requestedLabel.isNotEmpty() && appRegistry.findByName(requestedLabel)?.packageName != app.packageName) {
            return fail(call, "Requested app label and package identify different applications; launch cancelled.")
        }
        val launch =
            context.packageManager.getLaunchIntentForPackage(app.packageName)
                ?.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                ?: return fail(call, "Cannot create a launch intent for '${app.label}'.")
        val dispatched = startVerified(call, launch, "Launch dispatched for ${app.label}; foreground verification follows.")
        if (!dispatched.success) return dispatched
        val observed = waitForForeground(app.packageName, 1_800L)
        return if (observed != null) {
            AndroidAppDiscovery.markInteractionSuccess(appRegistry, app.packageName)
            ToolResult(call.id, call.toolName, true, true, "${app.label} is visible in the foreground.")
        } else {
            ToolResult(
                call.id,
                call.toolName,
                success = true,
                verified = true,
                message = "${app.label} launch was dispatched, but its foreground state was not observed. Review it manually.",
                requiresUserInteraction = true,
                outcome = ExecutionOutcome.HANDED_OFF,
            )
        }
    }

    private fun openUrl(call: ToolCall): ToolResult {
        val url = call.arguments["url"] ?: return fail(call, "Missing url")
        val intent = Intent(Intent.ACTION_VIEW, Uri.parse(url)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        call.arguments["browser"]?.takeIf { it.equals("Chrome", true) }?.let { intent.setPackage("com.android.chrome") }
        return startVerified(call, intent, "URL handed off to a browser; page loading is not assumed.")
    }

    private fun webSearch(call: ToolCall): ToolResult {
        val query = call.arguments["query"] ?: return fail(call, "Missing query")
        val intent =
            Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/search?q=${encode(query)}"))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        call.arguments["browser"]?.takeIf { it.isNotBlank() }?.let { browser ->
            appRegistry.findByName(browser)?.packageName?.let(intent::setPackage)
        }
        return startVerified(call, intent, "Web search for '$query' was handed off; results were not inferred.")
    }

    private fun youtubeOpen(call: ToolCall): ToolResult {
        val url = call.arguments["url"]
        val query = call.arguments["query"]
        val uri =
            if (!url.isNullOrBlank()) {
                Uri.parse(
                    url,
                )
            } else {
                Uri.parse("https://www.youtube.com/results?search_query=${encode(query.orEmpty())}")
            }
        val intent = Intent(Intent.ACTION_VIEW, uri).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        if (appRegistry.findByPackage("com.google.android.youtube") != null) intent.setPackage("com.google.android.youtube")
        val message = if (!url.isNullOrBlank()) "YouTube URL handed off; playback is not assumed." else "YouTube search for '$query' handed off; results and playback are not assumed."
        return startVerified(call, intent, message)
    }

    private fun mediaSearch(call: ToolCall): ToolResult {
        val query = call.arguments["query"].orEmpty()
        val installed = appRegistry.findByPackage("com.spotify.music") != null
        val uri =
            if (installed) {
                Uri.parse(
                    "spotify:search:${Uri.encode(query)}",
                )
            } else {
                Uri.parse("https://open.spotify.com/search/${Uri.encode(query)}")
            }
        val intent = Intent(Intent.ACTION_VIEW, uri).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        if (installed) intent.setPackage("com.spotify.music")
        return startVerified(call, intent, "Spotify search for '$query' handed off; playlist matching and playback are not assumed.")
    }

    private fun draftEmail(call: ToolCall): ToolResult {
        val intent =
            Intent(Intent.ACTION_SENDTO).apply {
                data = Uri.parse("mailto:${Uri.encode(call.arguments["to"].orEmpty())}")
                putExtra(Intent.EXTRA_SUBJECT, call.arguments["subject"].orEmpty())
                putExtra(Intent.EXTRA_TEXT, call.arguments["body"].orEmpty())
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
        return startVerified(call, intent, "Email compose handed off for review. Aurora did not send it.", requiresUser = true)
    }

    private fun createTimer(call: ToolCall): ToolResult {
        val seconds = call.arguments["seconds"]?.toIntOrNull() ?: return fail(call, "Invalid seconds")
        val intent =
            Intent(AlarmClock.ACTION_SET_TIMER).apply {
                putExtra(AlarmClock.EXTRA_LENGTH, seconds)
                putExtra(AlarmClock.EXTRA_MESSAGE, call.arguments["label"] ?: "Aurora Timer")
                putExtra(AlarmClock.EXTRA_SKIP_UI, false)
                addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            }
        return startVerified(call, intent, "Timer handed off to Clock for review; creation is not assumed.", requiresUser = true)
    }

    private fun openSettings(call: ToolCall): ToolResult {
        val section = call.arguments["section"]?.lowercase() ?: "general"
        val action =
            when (section) {
                "wifi" -> Settings.ACTION_WIFI_SETTINGS
                "bluetooth" -> Settings.ACTION_BLUETOOTH_SETTINGS
                else -> Settings.ACTION_SETTINGS
            }
        return startVerified(
            call,
            Intent(action).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
            "Android $section settings handed off.",
            requiresUser = true,
        )
    }

    private fun openMaps(call: ToolCall): ToolResult {
        val query = call.arguments["query"] ?: return fail(call, "Missing query")
        val intent = Intent(Intent.ACTION_VIEW, Uri.parse("geo:0,0?q=${Uri.encode(query)}")).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return startVerified(call, intent, "Maps query for '$query' handed off; routes and arrival are not assumed.", requiresUser = true)
    }

    private suspend fun awaitForeground(call: ToolCall): ToolResult {
        val packageName = call.arguments["package_name"].orEmpty()
        val screen = waitForForeground(packageName, 4_000L)
        return if (screen != null) {
            ToolResult(call.id, call.toolName, true, true, "Foreground package verified as $packageName.")
        } else {
            fail(
                call,
                "Foreground package was not observed as $packageName. It may be loading, changed, blocked, or Accessibility may be disabled.",
                retryable = true,
            )
        }
    }

    private fun observeScreen(call: ToolCall): ToolResult {
        val packageName = call.arguments["package_name"].orEmpty()
        val service = AuroraAccessibilityService.instance ?: return fail(call, "Accessibility observation is disabled; no screen content was read.")
        val screen = service.currentScreen() ?: return fail(call, "No safe current screen snapshot is available.", retryable = true)
        if (screen.packageName != packageName) {
            return fail(
                call,
                "Screen changed to ${screen.packageName}; expected $packageName.",
                retryable = true,
            )
        }
        return observedResult(
            call,
            screen,
            "Observed ${screen.visibleTexts.size} text item(s) and ${screen.controls.size} control(s) in $packageName.",
        )
    }

    private suspend fun screenClick(call: ToolCall): ToolResult {
        val packageName = call.arguments["package_name"].orEmpty()
        val target = call.arguments["target"].orEmpty()
        val service = AuroraAccessibilityService.instance ?: return fail(call, "Accessibility automation is disabled.")
        val before = service.currentScreen() ?: return fail(call, "No safe current screen snapshot is available.")
        if (before.packageName != packageName) return fail(call, "Foreground package changed before click; action cancelled.")
        val dispatch = service.performScopedAction("click", target, null, packageName)
        if (!dispatch.accepted) return fail(call, dispatch.message)
        val expected = call.arguments["expected"] ?: "screen_change"
        val after =
            if (expected == "search_field") {
                waitForSearchField(packageName, 2_000L)
            } else {
                waitForChange(packageName, fingerprint(before), 2_000L)
            }
        return if (after != null && expected == "search_field") {
            AndroidAppDiscovery.markInteractionSuccess(appRegistry, packageName)
            observedResult(call, after, "An editable search field was observed after activating '$target'.")
        } else {
            ToolResult(
                call.id,
                call.toolName,
                success = true,
                verified = true,
                message =
                    if (after == null) {
                        "Click was dispatched but its planned postcondition is uncertain. Review the app; it will not be retried automatically."
                    } else {
                        "Click was followed by a semantic screen change, but the external workflow result is not proven."
                    },
                requiresUserInteraction = true,
                outcome = ExecutionOutcome.HANDED_OFF,
            )
        }
    }

    private suspend fun screenInput(call: ToolCall): ToolResult {
        val packageName = call.arguments["package_name"].orEmpty()
        val target = call.arguments["target"].orEmpty()
        val text = call.arguments["text"].orEmpty()
        val service = AuroraAccessibilityService.instance ?: return fail(call, "Accessibility automation is disabled.")
        val before = service.currentScreen() ?: return fail(call, "No safe current screen snapshot is available.")
        if (before.packageName != packageName) return fail(call, "Foreground package changed before text input; action cancelled.")
        val dispatch = service.performScopedAction("set_text", target, text, packageName)
        if (!dispatch.accepted) return fail(call, dispatch.message)
        val after = waitForText(packageName, text, dispatch.targetResourceId, dispatch.targetSemantics, 2_000L)
        return if (after != null) {
            AndroidAppDiscovery.markInteractionSuccess(appRegistry, packageName)
            observedResult(call, after, "The query was verified in the same observed editable field; result relevance is not assumed.")
        } else {
            ToolResult(
                call.id,
                call.toolName,
                success = true,
                verified = true,
                message = "Text input was dispatched but the same field could not be verified. Review it; it will not be retried automatically.",
                requiresUserInteraction = true,
                outcome = ExecutionOutcome.HANDED_OFF,
            )
        }
    }

    private suspend fun accessibilityAction(call: ToolCall): ToolResult {
        val service = AuroraAccessibilityService.instance ?: return fail(call, "Accessibility automation service is not active.")
        val packageName = call.arguments["package_name"] ?: service.currentScreen()?.packageName ?: return fail(call, "No safe foreground package to scope the action.")
        val before = service.currentScreen() ?: return fail(call, "No safe current screen snapshot is available.")
        val dispatch =
            service.performScopedAction(
                call.arguments["action_type"].orEmpty(),
                call.arguments["target"].orEmpty(),
                call.arguments["text"],
                packageName,
            )
        if (!dispatch.accepted) return fail(call, dispatch.message)
        val changed = waitForChange(packageName, fingerprint(before), 2_000L)
        return ToolResult(
            call.id,
            call.toolName,
            success = true,
            verified = true,
            message =
                if (changed == null) {
                    "Action dispatch is uncertain and requires review; it will not be retried automatically."
                } else {
                    "Action was followed by a semantic screen change, but the external workflow result is not proven."
                },
            requiresUserInteraction = true,
            outcome = ExecutionOutcome.HANDED_OFF,
        )
    }

    private suspend fun waitForForeground(
        packageName: String,
        timeoutMs: Long,
    ): ScreenContext? {
        val service = AuroraAccessibilityService.instance ?: return null
        val deadline = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < deadline) {
            val screen = service.currentScreen()
            if (screen?.packageName == packageName) return screen
            delay(100L)
        }
        return null
    }

    private suspend fun waitForChange(
        packageName: String,
        before: String,
        timeoutMs: Long,
    ): ScreenContext? {
        val service = AuroraAccessibilityService.instance ?: return null
        val deadline = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < deadline) {
            delay(100L)
            val screen = service.currentScreen()
            if (screen?.packageName == packageName && fingerprint(screen) != before) return screen
        }
        return null
    }

    private suspend fun waitForSearchField(
        packageName: String,
        timeoutMs: Long,
    ): ScreenContext? {
        val service = AuroraAccessibilityService.instance ?: return null
        val deadline = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < deadline) {
            delay(100L)
            val screen = service.currentScreen()
            val searchField =
                screen?.controls?.any { control ->
                    control.isEditable &&
                        ScreenSemantics.isSearchField(control.resourceId, control.contentDescription, control.hint, control.text)
                } == true
            if (screen?.packageName == packageName && searchField) return screen
        }
        return null
    }

    private suspend fun waitForText(
        packageName: String,
        text: String,
        resourceId: String?,
        resolvedIdentity: String?,
        timeoutMs: Long,
    ): ScreenContext? {
        val service = AuroraAccessibilityService.instance ?: return null
        val deadline = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < deadline) {
            delay(100L)
            val screen = service.currentScreen()
            val sameField =
                screen?.controls?.any { control ->
                    control.isEditable && control.text == text &&
                        if (!resourceId.isNullOrBlank()) {
                            control.resourceId == resourceId
                        } else {
                            ScreenSemantics.identitiesMatch(
                                resolvedIdentity,
                                listOfNotNull(control.resourceId, control.contentDescription, control.hint).joinToString(" "),
                            )
                        }
                } == true
            if (screen?.packageName == packageName && sameField) return screen
        }
        return null
    }

    private fun fingerprint(screen: ScreenContext): String =
        listOf(
            screen.packageName,
            screen.visibleTexts,
            screen.clickableLabels,
            screen.inputFieldHints,
            screen.selectedItems,
            screen.hasDialog,
            screen.controls,
        ).joinToString("|")

    private fun observedResult(
        call: ToolCall,
        screen: ScreenContext,
        message: String,
    ): ToolResult =
        ToolResult(
            call.id,
            call.toolName,
            success = true,
            verified = true,
            message = message,
            data =
                mapOf(
                    "package_name" to screen.packageName,
                    "observed_at" to screen.observationTimestampMs.toString(),
                    "options" to screen.visibleTexts.take(12).joinToString(" | "),
                ),
        )

    private fun startVerified(
        call: ToolCall,
        intent: Intent,
        okMsg: String,
        requiresUser: Boolean = false,
    ): ToolResult =
        try {
            if (intent.resolveActivity(context.packageManager) == null) {
                fail(call, "No permitted installed activity can handle this intent.")
            } else {
                context.startActivity(intent)
                ToolResult(
                    call.id,
                    call.toolName,
                    success = true,
                    verified = true,
                    message = okMsg,
                    requiresUserInteraction = requiresUser,
                    outcome = ExecutionOutcome.HANDED_OFF,
                )
            }
        } catch (e: ActivityNotFoundException) {
            fail(call, "No activity accepted the intent: ${e.message ?: "not found"}")
        } catch (e: SecurityException) {
            fail(call, "Android denied the intent: ${e.message ?: "permission denied"}")
        }

    private fun encode(value: String): String = URLEncoder.encode(value, "UTF-8")

    private fun fail(
        call: ToolCall,
        message: String,
        retryable: Boolean = false,
    ) = ToolResult(
        call.id,
        call.toolName,
        success = false,
        verified = false,
        message = message,
        retryable = retryable,
    )
}
