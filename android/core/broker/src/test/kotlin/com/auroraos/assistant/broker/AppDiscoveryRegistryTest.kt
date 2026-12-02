package com.auroraos.assistant.broker

import com.auroraos.assistant.model.AppCapability
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class AppDiscoveryRegistryTest {

    private val registry = AppDiscoveryRegistry(
        listOf(
            AppCapability("com.grofers.customerapp", "Blinkit", isLaunchable = true),
            AppCapability("com.google.android.youtube", "YouTube", isLaunchable = true),
            AppCapability("com.google.android.apps.maps", "Maps", isLaunchable = true),
            AppCapability("com.android.chrome", "Chrome", isLaunchable = true),
        )
    )

    @Test
    fun `distinguishes Blinkit app from Maggi product`() {
        val match = registry.matchAppInCommand("Open Blinkit and order Maggi")
        assertNotNull(match)
        assertEquals("Blinkit", match!!.app.label)
        assertEquals("order Maggi", match.remainderCommand)
    }

    @Test
    fun `distinguishes YouTube app from AuroraOS search query`() {
        val match = registry.matchAppInCommand("Open YouTube and search for AuroraOS")
        assertNotNull(match)
        assertEquals("YouTube", match!!.app.label)
        assertEquals("search for AuroraOS", match.remainderCommand)
    }

    @Test
    fun `distinguishes Maps app from airport destination`() {
        val match = registry.matchAppInCommand("Open Maps and navigate to the airport")
        assertNotNull(match)
        assertEquals("Maps", match!!.app.label)
        assertEquals("navigate to the airport", match.remainderCommand)
    }

    @Test
    fun `distinguishes Chrome app from best laptops search query`() {
        val match = registry.matchAppInCommand("Open Chrome and search for the best laptops")
        assertNotNull(match)
        assertEquals("Chrome", match!!.app.label)
        assertEquals("search for the best laptops", match.remainderCommand)
    }

    @Test
    fun `returns null gracefully for missing application`() {
        assertNull(registry.findByName("NonExistentApp"))
        assertNull(registry.matchAppInCommand("Open NonExistentApp and do something"))
    }
}
