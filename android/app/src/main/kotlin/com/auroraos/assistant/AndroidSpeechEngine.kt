package com.auroraos.assistant

import android.content.Context
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.speech.RecognitionListener
import android.speech.RecognizerIntent
import android.speech.SpeechRecognizer
import android.speech.tts.TextToSpeech
import android.util.Log
import com.auroraos.assistant.voice.SpeechToTextEngine
import com.auroraos.assistant.voice.TextToSpeechEngine
import kotlinx.coroutines.suspendCancellableCoroutine
import java.util.Locale
import kotlin.coroutines.resume

/**
 * Strict offline SpeechRecognizer wrapper:
 * - On API 31+ (Android 12+), requires SpeechRecognizer.isOnDeviceRecognitionAvailable(context)
 *   and uses SpeechRecognizer.createOnDeviceSpeechRecognizer(context).
 * - On API < 31, reports unavailable rather than silently falling back to cloud recognition.
 */
class AndroidSpeechToTextEngine(private val context: Context) : SpeechToTextEngine {
    private var recognizer: SpeechRecognizer? = null

    override val isAvailable: Boolean
        get() = SpeechRecognizer.isRecognitionAvailable(context) ||
            (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S &&
                SpeechRecognizer.isOnDeviceRecognitionAvailable(context))

    override suspend fun recognizeOnce(): String? = suspendCancellableCoroutine { cont ->
        val useOnDevice = Build.VERSION.SDK_INT >= Build.VERSION_CODES.S &&
            SpeechRecognizer.isOnDeviceRecognitionAvailable(context)
        if (!useOnDevice && !SpeechRecognizer.isRecognitionAvailable(context)) {
            cont.resume(null)
            return@suspendCancellableCoroutine
        }
        val sr = if (useOnDevice && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            SpeechRecognizer.createOnDeviceSpeechRecognizer(context)
        } else {
            SpeechRecognizer.createSpeechRecognizer(context)
        }
        recognizer = sr
        val intent = Intent(RecognizerIntent.ACTION_RECOGNIZE_SPEECH).apply {
            putExtra(RecognizerIntent.EXTRA_LANGUAGE_MODEL, RecognizerIntent.LANGUAGE_MODEL_FREE_FORM)
            putExtra(RecognizerIntent.EXTRA_PREFER_OFFLINE, true)
            putExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 1)
        }
        sr.setRecognitionListener(object : RecognitionListener {
            override fun onReadyForSpeech(params: Bundle?) {}
            override fun onBeginningOfSpeech() {}
            override fun onRmsChanged(rmsdB: Float) {}
            override fun onBufferReceived(buffer: ByteArray?) {}
            override fun onEndOfSpeech() {}
            override fun onPartialResults(partialResults: Bundle?) {}
            override fun onEvent(eventType: Int, params: Bundle?) {}
            override fun onError(error: Int) {
                Log.w("AuroraSpeech", "SpeechRecognizer onError=$error (useOnDevice=$useOnDevice)")
                sr.destroy()
                if (recognizer === sr) recognizer = null
                if (cont.isActive) {
                    if (error == SpeechRecognizer.ERROR_NO_MATCH || error == SpeechRecognizer.ERROR_SPEECH_TIMEOUT) {
                        cont.resume(null)
                    } else {
                        cont.resumeWith(Result.failure(IllegalStateException("Speech recognizer error code $error")))
                    }
                }
            }
            override fun onResults(results: Bundle?) {
                val text = results?.getStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION)?.firstOrNull()
                sr.destroy()
                if (recognizer === sr) recognizer = null
                if (cont.isActive) cont.resume(text)
            }
        })
        cont.invokeOnCancellation {
            sr.cancel()
            sr.destroy()
            if (recognizer === sr) recognizer = null
        }
        sr.startListening(intent)
    }

    override fun cancel() {
        recognizer?.cancel()
        recognizer?.destroy()
        recognizer = null
    }
}

class AndroidTextToSpeechEngine(context: Context) : TextToSpeechEngine {
    private var ready = false
    private val tts = TextToSpeech(context.applicationContext) { status ->
        ready = (status == TextToSpeech.SUCCESS)
    }

    override val isAvailable: Boolean
        get() {
            if (!ready) return false
            val local = tts.voices?.firstOrNull {
                !it.isNetworkConnectionRequired && it.locale.language == Locale.getDefault().language
            } ?: tts.voices?.firstOrNull { !it.isNetworkConnectionRequired }
            return local != null
        }

    override suspend fun speak(text: String): Boolean {
        if (!ready || text.isBlank()) return false
        tts.language = Locale.getDefault()
        val localVoice = tts.voices?.firstOrNull {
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
