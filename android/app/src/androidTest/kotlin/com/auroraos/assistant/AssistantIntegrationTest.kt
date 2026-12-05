package com.auroraos.assistant

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import com.auroraos.assistant.model.AssistantSettings
import com.auroraos.assistant.model.MemoryCategory
import com.auroraos.assistant.model.MemoryEntry
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class AssistantIntegrationTest {
    private val context = InstrumentationRegistry.getInstrumentation().targetContext

    @Before
    fun clearStores() {
        context.getSharedPreferences("aurora_approved_memory", Context.MODE_PRIVATE).edit().clear().commit()
        context.getSharedPreferences("aurora_local_state", Context.MODE_PRIVATE).edit().clear().commit()
    }

    @After
    fun cleanup() = clearStores()

    @Test
    fun packageManagerRegistryContainsOwnLaunchableApp() {
        val runtime = AuroraRuntime.initialize(context)
        AuroraRuntime.refreshApplications(context)
        val own = runtime.registry.findByPackage(context.packageName)
        assertNotNull(own)
        assertTrue(own!!.isLaunchable)
        assertNotNull(own.launchActivity)
    }

    @Test
    fun approvedMemorySurvivesStoreRecreationAndCanBeUpdatedAndDeleted() {
        val first = AndroidMemoryStore(context)
        assertTrue(first.save(MemoryEntry("one", MemoryCategory.PREFERENCE, "theme", "dark mode", userApproved = true)))
        val second = AndroidMemoryStore(context)
        assertEquals("dark mode", second.get(MemoryCategory.PREFERENCE, "theme")?.value)
        assertTrue(second.save(MemoryEntry("two", MemoryCategory.PREFERENCE, "theme", "light mode", userApproved = true)))
        assertEquals("light mode", AndroidMemoryStore(context).get(MemoryCategory.PREFERENCE, "theme")?.value)
        assertEquals(1, second.listAll().count { it.category == MemoryCategory.PREFERENCE && it.key == "theme" })
        val id = second.get(MemoryCategory.PREFERENCE, "theme")!!.id
        assertTrue(second.delete(id))
        assertNull(AndroidMemoryStore(context).get(MemoryCategory.PREFERENCE, "theme"))
    }

    @Test
    fun sensitiveMemoryIsNotPersisted() {
        val store = AndroidMemoryStore(context)
        assertFalse(store.save(MemoryEntry("secret", MemoryCategory.FACT, "bank_otp", "123456", userApproved = true)))
        assertFalse(store.save(MemoryEntry("unapproved", MemoryCategory.FACT, "city", "Delhi", userApproved = false)))
        assertTrue(AndroidMemoryStore(context).listAll().isEmpty())
    }

    @Test
    fun settingsPersistAndHistoryIsOptInByDefault() {
        val persistence = AndroidLocalPersistence(context)
        assertFalse(persistence.loadSettings().persistTaskHistory)
        assertTrue(persistence.saveSettings(AssistantSettings(darkTheme = false, persistTaskHistory = true)))
        val restored = AndroidLocalPersistence(context).loadSettings()
        assertFalse(restored.darkTheme)
        assertTrue(restored.persistTaskHistory)
        assertTrue(AndroidLocalPersistence(context).loadHistory().isEmpty())
    }

    @Test
    fun assistantRoleAndProtectedServicesAreDeclared() {
        val status = AssistantRoleHelper.getStatus(context)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val intent = AssistantRoleHelper.createSelectAssistantIntent(context)
            assertNotNull(intent.action)
        } else {
            assertFalse(status.roleSupported)
        }
        val flags = if (Build.VERSION.SDK_INT >= 33) PackageManager.PackageInfoFlags.of(PackageManager.GET_SERVICES.toLong()) else null
        @Suppress("DEPRECATION")
        val info = if (flags != null) context.packageManager.getPackageInfo(context.packageName, flags)
        else context.packageManager.getPackageInfo(context.packageName, PackageManager.GET_SERVICES)
        val services = info.services.orEmpty().associateBy { it.name }
        assertEquals("android.permission.BIND_VOICE_INTERACTION", services["com.auroraos.assistant.AuroraVoiceInteractionService"]?.permission)
        assertEquals("android.permission.BIND_ACCESSIBILITY_SERVICE", services["com.auroraos.assistant.AuroraAccessibilityService"]?.permission)
    }
}
