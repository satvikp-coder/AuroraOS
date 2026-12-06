package com.auroraos.assistant.broker

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ScreenSemanticsTest {
    @Test
    fun `normal search metadata matches without a literal pipe`() {
        assertTrue(ScreenSemantics.isSearchField("com.example:id/search"))
        assertTrue(ScreenSemantics.isSearchField(null, "Find products"))
        assertTrue(ScreenSemantics.isSearchField(null, null, "Search query"))
        assertFalse(ScreenSemantics.isSearchField("com.example:id/email", "Recipient"))
    }

    @Test
    fun `conversation controls retain semantic actions not arbitrary static messages`() {
        assertTrue(ScreenSemantics.isConversationControl("com.whatsapp:id/contact_name", null, false))
        assertTrue(ScreenSemantics.isConversationControl(null, "Send", false))
        assertTrue(ScreenSemantics.isConversationControl(null, null, true))
        assertFalse(ScreenSemantics.isConversationControl("com.whatsapp:id/message_text", null, false))
    }

    @Test
    fun `id-less verification requires exact nonblank resolved identity`() {
        assertTrue(ScreenSemantics.identitiesMatch("Search hint", "Search hint"))
        assertFalse(ScreenSemantics.identitiesMatch("Search hint", "Other field"))
        assertFalse(ScreenSemantics.identitiesMatch("", ""))
        assertFalse(ScreenSemantics.identitiesMatch(null, ""))
    }

    @Test
    fun `node selection rejects ambiguous exact and partial matches`() {
        val nodes = listOf("Search", "Search results", "Delete")
        assertEquals("Delete", ScreenSemantics.uniqueMatch(nodes, { it == "Delete" }, { it.contains("Delete") }))
        assertEquals("Delete", ScreenSemantics.uniqueMatch(nodes, { it == "Del" }, { it.contains("Del") }))
        assertEquals("Search", ScreenSemantics.uniqueMatch(nodes, { it == "Search" }, { it.contains("Search") }))
        assertNull(ScreenSemantics.uniqueMatch(listOf("Search", "Search"), { it == "Search" }, { it.contains("Search") }))
        assertNull(ScreenSemantics.uniqueMatch(nodes, { it == "Missing" }, { it.contains("Search") }))
    }
}
