package com.auroraos.assistant

import android.content.Intent
import android.os.Bundle
import android.speech.RecognitionListener
import android.speech.SpeechRecognizer
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.async
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.supervisorScope
import kotlinx.coroutines.yield
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class AndroidSpeechToTextEngineTest {
    private class FakeHandle : SpeechRecognizerHandle {
        var listener: RecognitionListener? = null
        var started = false
        var cancelled = false
        var destroyed = false

        override fun setRecognitionListener(listener: RecognitionListener) {
            this.listener = listener
        }

        override fun startListening(intent: Intent) {
            started = true
        }

        override fun cancel() {
            cancelled = true
        }

        override fun destroy() {
            destroyed = true
        }
    }

    private fun testBackend(
        available: Boolean,
        nextResult: String? = null,
        handleFactory: () -> SpeechRecognizerHandle?,
    ): OnDeviceSpeechBackend =
        object : OnDeviceSpeechBackend {
            override fun isOnDeviceAvailable(): Boolean = available

            override fun createOnDeviceRecognizer(): SpeechRecognizerHandle? = handleFactory()

            override fun createRecognitionIntent(): Intent = Intent()

            override fun extractTopResult(results: Bundle?): String? = nextResult
        }

    @Test
    fun `reports available and returns recognized text when on-device recognizer is available`() =
        runBlocking {
            val handle = FakeHandle()
            val engine =
                AndroidSpeechToTextEngine(
                    backend = testBackend(available = true, nextResult = "open chrome") { handle },
                )
            assertTrue(engine.isAvailable)

            val deferred = async { engine.recognizeOnce() }
            while (!handle.started) yield()
            handle.listener?.onResults(null)
            assertEquals("open chrome", deferred.await())
            assertTrue(handle.destroyed)
        }

    @Test
    fun `reports unavailable and fails when on-device recognizer is unavailable`() =
        runBlocking {
            val engine =
                AndroidSpeechToTextEngine(
                    backend = testBackend(available = false) { null },
                )
            assertFalse(engine.isAvailable)

            val result = runCatching { engine.recognizeOnce() }
            assertTrue(result.isFailure)
            assertTrue(result.exceptionOrNull()?.message?.contains("unavailable", ignoreCase = true) == true)
        }

    @Test
    fun `never falls back when general recognizer is available but on-device is unavailable`() =
        runBlocking {
            var createCalled = false
            val engine =
                AndroidSpeechToTextEngine(
                    backend =
                        testBackend(available = false) {
                            createCalled = true
                            FakeHandle()
                        },
                )
            assertFalse(engine.isAvailable)
            val result = runCatching { engine.recognizeOnce() }
            assertTrue(result.isFailure)
            assertFalse(createCalled)
        }

    @Test
    fun `fails cleanly when recognizer creation throws or returns null`() =
        runBlocking {
            val engine =
                AndroidSpeechToTextEngine(
                    backend = testBackend(available = true) { throw IllegalStateException("binder dead") },
                )
            val result = runCatching { engine.recognizeOnce() }
            assertTrue(result.isFailure)
            assertTrue(result.exceptionOrNull()?.message?.contains("Failed to create", ignoreCase = true) == true)
        }

    @Test
    fun `returns null on speech timeout and no match`() =
        runBlocking {
            val handle1 = FakeHandle()
            val handle2 = FakeHandle()
            val handles = ArrayDeque(listOf(handle1, handle2))
            val engine =
                AndroidSpeechToTextEngine(
                    backend = testBackend(available = true) { handles.removeFirst() },
                )

            val d1 = async { engine.recognizeOnce() }
            while (!handle1.started) yield()
            handle1.listener?.onError(SpeechRecognizer.ERROR_SPEECH_TIMEOUT)
            assertNull(d1.await())

            val d2 = async { engine.recognizeOnce() }
            while (!handle2.started) yield()
            handle2.listener?.onError(SpeechRecognizer.ERROR_NO_MATCH)
            assertNull(d2.await())
        }

    @Test
    fun `fails with clear message when language pack is unavailable`() =
        runBlocking {
            supervisorScope {
                val handle = FakeHandle()
                val engine =
                    AndroidSpeechToTextEngine(
                        backend = testBackend(available = true) { handle },
                    )
                val deferred = async { engine.recognizeOnce() }
                while (!handle.started) yield()
                handle.listener?.onError(SpeechRecognizer.ERROR_LANGUAGE_UNAVAILABLE)

                val result = runCatching { deferred.await() }
                assertTrue(result.isFailure)
                assertTrue(result.exceptionOrNull()?.message?.contains("language pack", ignoreCase = true) == true)
            }
        }

    @Test
    fun `cancellation cancels and destroys recognizer and propagates CancellationException`() =
        runBlocking {
            val handle = FakeHandle()
            val engine =
                AndroidSpeechToTextEngine(
                    backend = testBackend(available = true) { handle },
                )
            val deferred = async { engine.recognizeOnce() }
            while (!handle.started) yield()
            deferred.cancel(CancellationException("user cancelled"))
            val result = runCatching { deferred.await() }
            assertTrue(result.exceptionOrNull() is CancellationException)
            assertTrue(handle.cancelled)
            assertTrue(handle.destroyed)
        }

    @Test
    fun `stale callbacks from previous session do not affect newer session`() =
        runBlocking {
            val handle1 = FakeHandle()
            val handle2 = FakeHandle()
            val handles = ArrayDeque(listOf(handle1, handle2))
            val engine =
                AndroidSpeechToTextEngine(
                    backend = testBackend(available = true, nextResult = "second session") { handles.removeFirst() },
                )

            val d1 = async { engine.recognizeOnce() }
            while (!handle1.started) yield()
            d1.cancel()

            val d2 = async { engine.recognizeOnce() }
            while (!handle2.started) yield()

            // Stale callback on handle1 must be ignored.
            handle1.listener?.onError(SpeechRecognizer.ERROR_NETWORK)
            handle2.listener?.onResults(null)

            assertEquals("second session", d2.await())
        }

    @Test
    fun `cancel cleans up active recognizer`() =
        runBlocking {
            val handle = FakeHandle()
            val engine =
                AndroidSpeechToTextEngine(
                    backend = testBackend(available = true) { handle },
                )
            val deferred = async { engine.recognizeOnce() }
            while (!handle.started) yield()
            engine.cancel()
            assertTrue(handle.cancelled)
            assertTrue(handle.destroyed)
            deferred.cancel()
        }
}
