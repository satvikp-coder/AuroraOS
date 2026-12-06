package com.auroraos.assistant.voice

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class WakeWordTest {
    @Test
    fun `disabled wake-word never triggers`() {
        val d = WakeWordDetector(WakeWordConfig(enabled = false))
        val frame = ShortArray(160) { 2000 }
        assertFalse(d.processFrame(frame, keywordScore = 0.99f, nowMs = 5000L))
    }

    @Test
    fun `silence is suppressed even with high score`() {
        val d = WakeWordDetector(WakeWordConfig(enabled = true, sensitivity = 0.6f))
        val silence = ShortArray(160) { 10 }
        assertFalse(d.processFrame(silence, keywordScore = 0.99f, nowMs = 5000L))
    }

    @Test
    fun `valid Hey Aura triggers once and respects cooldown`() {
        val d = WakeWordDetector(WakeWordConfig(enabled = true, sensitivity = 0.65f, cooldownMs = 2000L))
        val speech = ShortArray(160) { 3000 }
        assertTrue(d.processFrame(speech, keywordScore = 0.80f, nowMs = 5000L))
        assertFalse(d.processFrame(speech, keywordScore = 0.95f, nowMs = 5500L))
        assertTrue(d.processFrame(speech, keywordScore = 0.80f, nowMs = 7500L))
    }
}
