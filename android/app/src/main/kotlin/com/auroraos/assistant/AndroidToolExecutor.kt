package com.auroraos.assistant

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.AlarmClock
import android.provider.Settings
import com.auroraos.assistant.broker.ToolExecutor
import com.auroraos.assistant.model.ToolCall
import com.auroraos.assistant.model.ToolResult
import java.net.URLEncoder

class AndroidToolExecutor(private val context: Context) : ToolExecutor {
    override suspend fun execute(call: ToolCall): ToolResult {
        return when (call.toolName) {
            "find_apps" -> findApps(call)
            "open_app" -> openApp(call)
            "open_url" -> openUrl(call)
            "web_search" -> webSearch(call)
            "youtube_open" -> youtubeOpen(call)
            "draft_email" -> draftEmail(call)
            "create_timer" -> createTimer(call)
            "open_settings" -> openSettings(call)
            "open_maps" -> openMaps(call)
            "read_authorized_file" -> readAuthorizedFile(call)
            "accessibility_action" -> accessibilityAction(call)
            else -> ToolResult(call.id, call.toolName, success = false, verified = false, message = "Unsupported tool: ${call.toolName}")
        }
    }

    private fun findApps(call: ToolCall): ToolResult {
        val q = call.arguments["query"]?.lowercase()?.trim().orEmpty()
        val pm = context.packageManager
        val mainIntent = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
        val apps = pm.queryIntentActivities(mainIntent, 0)
            .map { it.loadLabel(pm).toString() to it.activityInfo.packageName }
            .filter { (label, pkg) -> q.isEmpty() || label.lowercase().contains(q) || pkg.lowercase().contains(q) }
            .take(10)
        val summary = if (apps.isEmpty()) "No matching launchable apps found." else apps.joinToString { "${it.first} (${it.second})" }
        return ToolResult(call.id, call.toolName, success = true, verified = true, message = summary)
    }

    private fun openApp(call: ToolCall): ToolResult {
        val target = call.arguments["app_name"]?.trim().orEmpty()
        val pm = context.packageManager
        val mainIntent = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
        val match = pm.queryIntentActivities(mainIntent, 0).firstOrNull {
            val label = it.loadLabel(pm).toString()
            label.equals(target, ignoreCase = true) ||
                label.contains(target, ignoreCase = true) ||
                it.activityInfo.packageName.equals(target, ignoreCase = true)
        } ?: return ToolResult(call.id, call.toolName, success = false, verified = false, message = "Application '$target' is not installed.")

        val launch = pm.getLaunchIntentForPackage(match.activityInfo.packageName)
            ?.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
            ?: return ToolResult(call.id, call.toolName, success = false, verified = false, message = "Cannot create launch intent for '$target'.")

        return startVerified(call, launch, "Launched ${match.loadLabel(pm)}")
    }

    private fun openUrl(call: ToolCall): ToolResult {
        val url = call.arguments["url"] ?: return fail(call, "Missing url")
        val intent = Intent(Intent.ACTION_VIEW, Uri.parse(url)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        if (call.arguments["browser"]?.equals("Chrome", ignoreCase = true) == true) {
            intent.setPackage("com.android.chrome")
        }
        return startVerified(call, intent, "Opened URL: $url")
    }

    private fun webSearch(call: ToolCall): ToolResult {
        val q = call.arguments["query"] ?: return fail(call, "Missing query")
        val encoded = URLEncoder.encode(q, "UTF-8")
        val intent = Intent(Intent.ACTION_VIEW, Uri.parse("https://www.google.com/search?q=$encoded"))
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return startVerified(call, intent, "Opened web search for '$q'")
    }

    private fun youtubeOpen(call: ToolCall): ToolResult {
        val url = call.arguments["url"]
        val query = call.arguments["query"]
        val uri = if (!url.isNullOrBlank()) {
            Uri.parse(url)
        } else {
            val encoded = URLEncoder.encode(query ?: "", "UTF-8")
            Uri.parse("https://www.youtube.com/results?search_query=$encoded")
        }
        val intent = Intent(Intent.ACTION_VIEW, uri).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return startVerified(call, intent, if (!url.isNullOrBlank()) "Opened YouTube URL" else "Opened YouTube search for '$query'")
    }

    private fun draftEmail(call: ToolCall): ToolResult {
        val to = call.arguments["to"].orEmpty()
        val subject = call.arguments["subject"].orEmpty()
        val body = call.arguments["body"].orEmpty()
        val intent = Intent(Intent.ACTION_SENDTO).apply {
            data = Uri.parse("mailto:${Uri.encode(to)}")
            putExtra(Intent.EXTRA_SUBJECT, subject)
            putExtra(Intent.EXTRA_TEXT, body)
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        return startVerified(call, intent, "Opened email compose draft (review and send manually).", requiresUser = true)
    }

    private fun createTimer(call: ToolCall): ToolResult {
        val sec = call.arguments["seconds"]?.toIntOrNull() ?: return fail(call, "Invalid seconds")
        val label = call.arguments["label"] ?: "Aurora Timer"
        val intent = Intent(AlarmClock.ACTION_SET_TIMER).apply {
            putExtra(AlarmClock.EXTRA_LENGTH, sec)
            putExtra(AlarmClock.EXTRA_MESSAGE, label)
            putExtra(AlarmClock.EXTRA_SKIP_UI, false)
            addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        return startVerified(call, intent, "Timer ($sec s) handed off to Clock app.")
    }

    private fun openSettings(call: ToolCall): ToolResult {
        val section = call.arguments["section"]?.lowercase() ?: "general"
        val action = when (section) {
            "wifi" -> Settings.ACTION_WIFI_SETTINGS
            "bluetooth" -> Settings.ACTION_BLUETOOTH_SETTINGS
            else -> Settings.ACTION_SETTINGS
        }
        val intent = Intent(action).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return startVerified(call, intent, "Opened Android $section settings.", requiresUser = true)
    }

    private fun openMaps(call: ToolCall): ToolResult {
        val q = call.arguments["query"] ?: return fail(call, "Missing query")
        val uri = Uri.parse("geo:0,0?q=${Uri.encode(q)}")
        val intent = Intent(Intent.ACTION_VIEW, uri).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        return startVerified(call, intent, "Handed off '$q' to Maps.", requiresUser = true)
    }

    private fun readAuthorizedFile(call: ToolCall): ToolResult {
        val uriStr = call.arguments["uri"] ?: return fail(call, "Missing uri")
        val text = context.contentResolver.openInputStream(Uri.parse(uriStr))?.bufferedReader()?.use {
            it.readText().take(2048)
        } ?: return fail(call, "Could not read authorized document")
        return ToolResult(call.id, call.toolName, success = true, verified = true, message = "Read ${text.length} chars", data = mapOf("preview" to text))
    }

    private fun accessibilityAction(call: ToolCall): ToolResult {
        val svc = AuroraAccessibilityService.instance
            ?: return fail(call, "Accessibility automation service is not active.")
        val ok = svc.performScopedAction(
            actionType = call.arguments["action_type"].orEmpty(),
            target = call.arguments["target"].orEmpty(),
            text = call.arguments["text"]
        )
        return if (ok) {
            ToolResult(call.id, call.toolName, success = true, verified = true, message = "Accessibility action completed.")
        } else {
            fail(call, "Target control not found or action blocked by safety policy.")
        }
    }

    private fun startVerified(call: ToolCall, intent: Intent, okMsg: String, requiresUser: Boolean = false): ToolResult {
        return try {
            if (intent.resolveActivity(context.packageManager) == null) {
                intent.setPackage(null)
            }
            context.startActivity(intent)
            ToolResult(
                callId = call.id,
                toolName = call.toolName,
                success = true,
                verified = true,
                message = okMsg,
                requiresUserInteraction = requiresUser,
                outcome = com.auroraos.assistant.model.ExecutionOutcome.HANDED_OFF
            )
        } catch (t: Throwable) {
            fail(call, "Failed to launch target: ${t.message ?: "no handler"}")
        }
    }

    private fun fail(call: ToolCall, msg: String) =
        ToolResult(call.id, call.toolName, success = false, verified = false, message = msg)
}
