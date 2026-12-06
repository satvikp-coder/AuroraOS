package com.auroraos.assistant

import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.speech.RecognitionListener
import android.speech.RecognizerIntent
import android.speech.SpeechRecognizer
import android.speech.tts.TextToSpeech
import android.util.Log
import com.auroraos.assistant.voice.SpeechToTextEngine
import com.auroraos.assistant.voice.TextToSpeechEngine
import kotlinx.coroutines.suspendCancellableCoroutine
import java.util.Locale
import java.util.concurrent.atomic.AtomicLong
import kotlin.coroutines.resume

/**
 * Abstraction over Android's on-device SpeechRecognizer for strict offline STT and unit testing.
 */
interface OnDeviceSpeechBackend {
    fun isOnDeviceAvailable(): Boolean

    fun createOnDeviceRecognizer(): SpeechRecognizerHandle?

    fun createRecognitionIntent(): Intent =
        Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
            putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
            putExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE, true)
            putExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 1)
        }

    fun extractTopResult(results: Bundle?): String? = results?.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION)?.firstOrNull()
}

interface SpeechRecognizerHandle {
    fun setRecognitionListener(listener: RecognitionListener)

    fun startListening(intent: Intent)

    fun cancel()

    fun destroy()
}

private class AndroidOnDeviceSpeechBackend(private val context: Context) : OnDeviceSpeechBackend {
    override fun isOnDeviceAvailable(): Boolean =
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.S &&
            SpeechRecognizer.isOnDeviceRecognitionAvailable(context)

    override fun createOnDeviceRecognizer(): SpeechRecognizerHandle? {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return null
        val sr = SpeechRecognizer.createOnDeviceSpeechRecognizer(context)
        return object : SpeechRecognizerHandle {
            override fun setRecognitionListener(listener: RecognitionListener) = sr.setRecognitionListener(listener)

            override fun startListening(intent: Intent) = sr.startListening(intent)

            override fun cancel() = sr.cancel()

            override fun destroy() = sr.destroy()
        }
    }
}

/**
 * Strict offline SpeechRecognizer wrapper:
 * - On API 31+ (Android 12+), requires SpeechRecognizer.isOnDeviceRecognitionAvailable(context)
 *   and uses SpeechRecognizer.createOnDeviceSpeechRecognizer(context).
 * - Never falls back to a general network-capable recognizer.
 * - On API < 31, reports unavailable.
 */
class AndroidSpeechToTextEngine(
    private val context: Context? = null,
    private val backend: OnDeviceSpeechBackend =
        AndroidOnDeviceSpeechBackend(
            requireNotNull(context) { "Context is required when using default AndroidOnDeviceSpeechBackend" },
        ),
) : SpeechToTextEngine {
    private var recognizer: SpeechRecognizerHandle? = null
    private val sessionCounter = AtomicLong(0L)

    override val isAvailable: Boolean
        get() = backend.isOnDeviceAvailable()

    private fun runOnMain(block: () -> Unit) {
        val mainLooper = runCatching { Looper.getMainLooper() }.getOrNull()
        if (mainLooper == null || Looper.myLooper() == mainLooper) {
            block()
        } else {
            Handler(mainLooper).post(block)
        }
    }

    override suspend fun recognizeOnce(): String? =
        suspendCancellableCoroutine { cont ->
            runOnMain {
                if (!backend.isOnDeviceAvailable()) {
                    cont.resumeWith(
                        Result.failure(
                            IllegalStateException("On-device offline speech recognition is unavailable on this device."),
                        ),
                    )
                    return@runOnMain
                }

                // Clean up any previous session before starting a new one.
                cancel()
                val sessionId = sessionCounter.incrementAndGet()

                val sr =
                    try {
                        backend.createOnDeviceRecognizer()
                    } catch (t: Throwable) {
                        runCatching { Log.w("AuroraSpeech", "Failed to create on-device SpeechRecognizer", t) }
                        null
                    }
                if (sr == null) {
                    cont.resumeWith(
                        Result.failure(
                            IllegalStateException("Failed to create on-device offline speech recognizer."),
                        ),
                    )
                    return@runOnMain
                }
                recognizer = sr

                val intent = backend.createRecognitionIntent()
                sr.setRecognitionListener(
                    object : RecognitionListener {
                        override fun onReadyForSpeech(params: Bundle?) {}

                        override fun onBeginningOfSpeech() {}

                        override fun onRmsChanged(rmsdB: Float) {}

                        override fun onBufferReceived(buffer: ByteArray?) {}

                        override fun onEndOfSpeech() {}

                        override fun onPartialResults(partialResults: Bundle?) {}

                        override fun onEvent(
                            eventType: Int,
                            params: Bundle?,
                        ) {}

                        override fun onError(error: Int) {
                            if (sessionCounter.get() != sessionId) return
                            runCatching { Log.w("AuroraSpeech", "On-device SpeechRecognizer onError=$error") }
                            sr.destroy()
                            if (recognizer === sr) recognizer = null
                            if (!cont.isActive) return
                            when (error) {
                                SpeechRecognizer.ERROR_NO_MATCH,
                                SpeechRecognizer.ERROR_SPEECH_TIMEOUT,
                                -> cont.resume(null)
                                SpeechRecognizer.ERROR_LANGUAGE_NOT_SUPPORTED,
                                SpeechRecognizer.ERROR_LANGUAGE_UNAVAILABLE,
                                ->
                                    cont.resumeWith(
                                        Result.failure(
                                            IllegalStateException("On-device speech language pack is unavailable (error $error)."),
                                        ),
                                    )
                                else ->
                                    cont.resumeWith(
                                        Result.failure(IllegalStateException("On-device speech recognizer error code $error")),
                                    )
                            }
                        }

                        override fun onResults(results: Bundle?) {
                            if (sessionCounter.get() != sessionId) return
                            val text = backend.extractTopResult(results)
                            sr.destroy()
                            if (recognizer === sr) recognizer = null
                            if (cont.isActive) cont.resume(text)
                        }
                    },
                )
                cont.invokeOnCancellation {
                    if (sessionCounter.get() == sessionId) {
                        sessionCounter.incrementAndGet()
                    }
                    runOnMain {
                        sr.cancel()
                        sr.destroy()
                        if (recognizer === sr) recognizer = null
                    }
                }
                sr.startListening(intent)
            }
        }

    override fun cancel() {
        sessionCounter.incrementAndGet()
        runOnMain {
            recognizer?.cancel()
            recognizer?.destroy()
            recognizer = null
        }
    }
}

class AndroidTextToSpeechEngine(context: Context) : TextToSpeechEngine {
    private var ready = false
    private val tts =
        TextToSpeech(context.applicationContext) { status ->
            ready = (status == TextToSpeech.SUCCESS)
        }

    override val isAvailable: Boolean
        get() {
            if (!ready) return false
            val local =
                tts.voices?.firstOrNull {
                    !it.isNetworkConnectionRequired && it.locale.language == Locale.getDefault().language
                } ?: tts.voices?.firstOrNull { !it.isNetworkConnectionRequired }
            return local != null
        }

    override suspend fun speak(text: String): Boolean {
        if (!ready || text.isBlank()) return false
        tts.language = Locale.getDefault()
        val localVoice =
            tts.voices?.firstOrNull {
                !it.isNetworkConnectionRequired && it.locale.language == Locale.getDefault().language
            } ?: tts.voices?.firstOrNull { !it.isNetworkConnectionRequired } ?: return false
        tts.voice = localVoice
        if (tts.voice?.isNetworkConnectionRequired != false) return false
        return tts.speak(text, TextToSpeech.QUEUE_FLUSH, null, "aurora_tts") == TextToSpeech.SUCCESS
    }

    override fun stop() {
        tts.stop()
    }

    fun shutdown() {
        tts.shutdown()
    }
}
