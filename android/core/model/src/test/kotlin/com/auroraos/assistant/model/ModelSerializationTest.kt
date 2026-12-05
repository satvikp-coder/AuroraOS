package com.auroraos.assistant.model

import kotlinx.serialization.decodeFromString
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ModelSerializationTest {
    private val json = Json { ignoreUnknownKeys = true }

    @Test
    fun `approved memory round trips with category and consent`() {
        val entry = MemoryEntry("id", MemoryCategory.APP_ALIAS, "grocery shopping", "com.example.shop", userApproved = true, updatedAtEpochMs = 1L)
        val restored = json.decodeFromString<MemoryEntry>(json.encodeToString(entry))
        assertEquals(entry, restored)
        assertTrue(restored.userApproved)
    }

    @Test
    fun `structured app capabilities round trip without inventing workflows`() {
        val app =
            AppCapability(
                packageName = "com.example.shop",
                label = "Shop",
                isLaunchable = true,
                launchActivity = "com.example.shop.MainActivity",
                exportedActivities = setOf("com.example.shop.MainActivity"),
                supportedSchemes = setOf("https"),
                supportedMimeTypes = setOf("text/plain"),
            )
        val restored = json.decodeFromString<AppCapability>(json.encodeToString(app))
        assertEquals(app, restored)
        assertTrue(restored.knownWorkflows.isEmpty())
    }

    @Test
    fun `history persistence is opt in by default`() {
        val settings = json.decodeFromString<AssistantSettings>(json.encodeToString(AssistantSettings()))
        assertFalse(settings.persistTaskHistory)
        assertTrue(settings.offlineOnlyMode)
    }
}
