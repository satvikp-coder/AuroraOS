package com.auroraos.assistant.voice

import kotlinx.coroutines.launch
import kotlinx.coroutines.test.runTest
import kotlinx.coroutines.yield
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class VoiceControllerTest {
    @Test
    fun `permission denial sets PERMISSION_DENIED and keeps text fallback`() =
        runTest {
            val ctrl =
                VoiceSessionController(
                    stt =
                        object : SpeechToTextEngine {
                            override val isAvailable = true

                            override suspend fun recognizeOnce() = "Open Chrome"

                            override fun cancel() {}
                        },
                    tts =
                        object : TextToSpeechEngine {
                            override val isAvailable = true

                            override suspend fun speak(text: String) = true

                            override fun stop() {}
                        },
                    hasMicPermission = { false },
                )
            assertNull(ctrl.startPushToTalk())
            assertEquals(VoiceState.PERMISSION_DENIED, ctrl.state)
        }

    @Test
    fun `silence returns null and resets state to IDLE`() =
        runTest {
            val ctrl =
                VoiceSessionController(
                    stt =
                        object : SpeechToTextEngine {
                            override val isAvailable = true

                            override suspend fun recognizeOnce() = "   "

                            override fun cancel() {}
                        },
                    tts =
                        object : TextToSpeechEngine {
                            override val isAvailable = true

                            override suspend fun speak(text: String) = true

                            override fun stop() {}
                        },
                    hasMicPermission = { true },
                )
            assertNull(ctrl.startPushToTalk())
            assertEquals(VoiceState.IDLE, ctrl.state)
        }

    @Test
    fun `successful recognition and TTS playback`() =
        runTest {
            val ctrl =
                VoiceSessionController(
                    stt =
                        object : SpeechToTextEngine {
                            override val isAvailable = true

                            override suspend fun recognizeOnce() = "Open YouTube"

                            override fun cancel() {}
                        },
                    tts =
                        object : TextToSpeechEngine {
                            override val isAvailable = true

                            override suspend fun speak(text: String) = true

                            override fun stop() {}
                        },
                    hasMicPermission = { true },
                )
            assertEquals("Open YouTube", ctrl.startPushToTalk())
            assertTrue(ctrl.speakResponse("Opening YouTube"))
            assertEquals(VoiceState.IDLE, ctrl.state)
        }

    @Test
    fun `repeated recognition sessions and cancellation recover cleanly`() =
        runTest {
            var calls = 0
            val ctrl =
                VoiceSessionController(
                    stt =
                        object : SpeechToTextEngine {
                            override val isAvailable = true

                            override suspend fun recognizeOnce(): String? {
                                calls++
                                return if (calls == 1) null else "Open Settings"
                            }

                            override fun cancel() {}
                        },
                    tts =
                        object : TextToSpeechEngine {
                            override val isAvailable = false

                            override suspend fun speak(text: String) = false

                            override fun stop() {}
                        },
                    hasMicPermission = { true },
                )
            assertNull(ctrl.startPushToTalk())
            assertEquals(VoiceState.IDLE, ctrl.state)
            assertEquals("Open Settings", ctrl.startPushToTalk())
            assertEquals(false, ctrl.speakResponse("Opening Settings"))
            ctrl.cancelAll()
            assertEquals(VoiceState.IDLE, ctrl.state)
        }

    @Test
    fun `coroutine cancellation propagates, cancels recognizer, and recovers for next session`() =
        runTest {
            var cancelled = false
            var calls = 0
            val ctrl =
                VoiceSessionController(
                    stt =
                        object : SpeechToTextEngine {
                            override val isAvailable = true

                            override suspend fun recognizeOnce(): String? {
                                calls++
                                if (calls == 1) kotlinx.coroutines.awaitCancellation()
                                return "Open Maps"
                            }

                            override fun cancel() {
                                cancelled = true
                            }
                        },
                    tts =
                        object : TextToSpeechEngine {
                            override val isAvailable = true

                            override suspend fun speak(text: String) = true

                            override fun stop() {}
                        },
                    hasMicPermission = { true },
                )
            val job = launch { ctrl.startPushToTalk() }
            yield()
            job.cancel()
            job.join()
            assertTrue(job.isCancelled)
            assertTrue(cancelled)
            assertEquals(VoiceState.IDLE, ctrl.state)
            assertEquals("Open Maps", ctrl.startPushToTalk())
        }
}
