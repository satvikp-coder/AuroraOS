package com.auroraos.assistant

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import com.auroraos.assistant.broker.AppDiscoveryRegistry
import com.auroraos.assistant.model.AppCapability

/**
 * Discovers launchable installed applications via PackageManager while
 * respecting Android 11+ package visibility (<queries>) rules.
 */
object AndroidAppDiscovery {
    fun discoverLaunchableApps(context: Context): List<AppCapability> {
        val pm = context.packageManager
        val mainIntent = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
        val resolved = pm.queryIntentActivities(mainIntent, PackageManager.MATCH_DEFAULT_ONLY)
        return resolved
            .mapNotNull { info ->
                val pkg = info.activityInfo?.packageName ?: return@mapNotNull null
                val label = info.loadLabel(pm)?.toString()?.trim().orEmpty().ifEmpty { pkg }
                AppCapability(
                    packageName = pkg,
                    label = label,
                    isLaunchable = true,
                )
            }
            .distinctBy { it.packageName }
    }

    fun populateRegistry(context: Context, registry: AppDiscoveryRegistry) {
        registry.replaceAll(discoverLaunchableApps(context))
    }
}
