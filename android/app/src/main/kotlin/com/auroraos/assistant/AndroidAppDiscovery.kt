package com.auroraos.assistant

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ResolveInfo
import android.net.Uri
import android.os.Build
import com.auroraos.assistant.broker.AppDiscoveryRegistry
import com.auroraos.assistant.model.AppCapability

/** PackageManager-backed discovery; unsupported workflows are never inferred from installation. */
object AndroidAppDiscovery {
    private val discoverableSchemes = listOf("https", "http", "geo", "mailto", "spotify")

    fun discoverLaunchableApps(context: Context): List<AppCapability> {
        val pm = context.packageManager
        val launcherIntent = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
        val launchActivities = query(pm, launcherIntent)
        val deepLinkHandlers =
            discoverableSchemes.flatMap { scheme ->
                val uri = if (scheme == "geo") Uri.parse("geo:0,0") else Uri.parse("$scheme://")
                val intent = Intent(Intent.ACTION_VIEW, uri).addCategory(Intent.CATEGORY_BROWSABLE)
                query(pm, intent).map { scheme to it }
            }

        return launchActivities.groupBy { it.activityInfo.packageName }.mapNotNull { (pkg, activities) ->
            val first = activities.firstOrNull() ?: return@mapNotNull null
            val label = first.loadLabel(pm)?.toString()?.trim().orEmpty().ifEmpty { pkg }
            val exported =
                try {
                    val info =
                        if (Build.VERSION.SDK_INT >= 33) {
                            pm.getPackageInfo(pkg, PackageManager.PackageInfoFlags.of(PackageManager.GET_ACTIVITIES.toLong()))
                        } else {
                            @Suppress("DEPRECATION")
                            pm.getPackageInfo(pkg, PackageManager.GET_ACTIVITIES)
                        }
                    info.activities.orEmpty().filter { it.exported }.map { it.name }.toSet()
                } catch (_: Exception) {
                    emptySet()
                }
            val links = deepLinkHandlers.filter { it.second.activityInfo.packageName == pkg }
            AppCapability(
                packageName = pkg,
                label = label,
                isLaunchable = pm.getLaunchIntentForPackage(pkg) != null,
                launchActivity = first.activityInfo.name,
                exportedActivities = exported,
                supportedSchemes = links.map { it.first }.toSet(),
                supportedMimeTypes =
                    links.mapNotNull { it.second.filter }
                        .flatMap { filter -> filter.typesIterator()?.asSequence()?.toList().orEmpty() }
                        .toSet(),
                knownWorkflows = emptySet(),
            )
        }.sortedBy { it.label.lowercase() }
    }

    fun populateRegistry(
        context: Context,
        registry: AppDiscoveryRegistry,
    ) {
        val previous = registry.allApps().associateBy { it.packageName }
        registry.replaceAll(
            discoverLaunchableApps(context).map { app ->
                app.copy(lastSuccessEpochMs = previous[app.packageName]?.lastSuccessEpochMs)
            },
        )
    }

    fun markInteractionSuccess(
        registry: AppDiscoveryRegistry,
        packageName: String,
        timestampMs: Long = System.currentTimeMillis(),
    ) {
        val app = registry.findByPackage(packageName) ?: return
        registry.replaceAll(
            registry.allApps().map { if (it.packageName == packageName) app.copy(lastSuccessEpochMs = timestampMs) else it },
        )
    }

    private fun query(
        pm: PackageManager,
        intent: Intent,
    ): List<ResolveInfo> =
        try {
            if (Build.VERSION.SDK_INT >= 33) {
                pm.queryIntentActivities(intent, PackageManager.ResolveInfoFlags.of(PackageManager.MATCH_DEFAULT_ONLY.toLong()))
            } else {
                @Suppress("DEPRECATION")
                pm.queryIntentActivities(intent, PackageManager.MATCH_DEFAULT_ONLY)
            }
        } catch (_: Exception) {
            emptyList()
        }
}

class AppChangeReceiver : BroadcastReceiver() {
    override fun onReceive(
        context: Context,
        intent: Intent,
    ) {
        if (intent.action in setOf(Intent.ACTION_PACKAGE_ADDED, Intent.ACTION_PACKAGE_REMOVED, Intent.ACTION_PACKAGE_REPLACED)) {
            AuroraRuntime.refreshApplications(context.applicationContext)
        }
    }
}
