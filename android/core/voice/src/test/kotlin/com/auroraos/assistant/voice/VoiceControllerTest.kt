package com.auroraos.assistant.voice

import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class VoiceControllerTest {
    @Test
    fun `permission denial sets PERMISSION_DENIED and keeps text fallback`() = runTest {
        val ctrl = VoiceSessionController(
            stt = object : SpeechToTextEngine {
                override val isAvailable = true
                override suspend fun recognizeOnce() = "Open Chrome"
                override fun cancel() {}
            },
            tts = object : TextToSpeechEngine {
                override val isAvailable = true
                override suspend fun speak(text: String) = true
                override fun stop() {}
            },
            hasMicPermission = { false }
        )
        assertNull(ctrl.startPushToTalk())
        assertEquals(VoiceState.PERMISSION_DENIED, ctrl.state)
    }

    @Test
    fun `silence returns null and resets state to IDLE`() = runTest {
        val ctrl = VoiceSessionController(
            stt = object : SpeechToTextEngine {
                override val isAvailable = true
                override suspend fun recognizeOnce() = "   "
                override fun cancel() {}
            },
            tts = object : TextToSpeechEngine {
                override val isAvailable = true
                override suspend fun speak(text: String) = true
                override fun stop() {}
            },
            hasMicPermission = { true }
        )
        assertNull(ctrl.startPushToTalk())
        assertEquals(VoiceState.IDLE, ctrl.state)
    }

    @Test
    fun `successful recognition and TTS playback`() = runTest {
        val ctrl = VoiceSessionController(
            stt = object : SpeechToTextEngine {
                override val isAvailable = true
                override suspend fun recognizeOnce() = "Open YouTube"
                override fun cancel() {}
            },
            tts = object : TextToSpeechEngine {
                override val isAvailable = true
                override suspend fun speak(text: String) = true
                override fun stop() {}
            },
            hasMicPermission = { true }
        )
        assertEquals("Open YouTube", ctrl.startPushToTalk())
        assertTrue(ctrl.speakResponse("Opening YouTube"))
        assertEquals(VoiceState.IDLE, ctrl.state)
    }
}
