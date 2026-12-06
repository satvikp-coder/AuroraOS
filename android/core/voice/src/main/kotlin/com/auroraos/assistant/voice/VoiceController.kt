package com.auroraos.assistant.voice

enum class VoiceState {
    IDLE,
    LISTENING,
    PROCESSING,
    SPEAKING,
    PERMISSION_DENIED,
    UNAVAILABLE,
    ERROR,
}

interface SpeechToTextEngine {
    val isAvailable: Boolean

    suspend fun recognizeOnce(): String?

    fun cancel()
}

interface TextToSpeechEngine {
    val isAvailable: Boolean

    suspend fun speak(text: String): Boolean

    fun stop()
}

class VoiceSessionController(
    private val stt: SpeechToTextEngine,
    private val tts: TextToSpeechEngine,
    private val hasMicPermission: () -> Boolean,
) {
    var state: VoiceState = VoiceState.IDLE
        private set
    var lastError: String? = null
        private set

    suspend fun startPushToTalk(): String? {
        if (!hasMicPermission()) {
            state = VoiceState.PERMISSION_DENIED
            lastError = "Microphone permission is required for voice input. Text input remains available."
            return null
        }
        if (!stt.isAvailable) {
            state = VoiceState.UNAVAILABLE
            lastError = "Offline speech recognition is unavailable. Use text input."
            return null
        }
        state = VoiceState.LISTENING
        val transcript =
            try {
                stt.recognizeOnce()
            } catch (ce: kotlinx.coroutines.CancellationException) {
                stt.cancel()
                state = VoiceState.IDLE
                throw ce
            } catch (t: Exception) {
                state = VoiceState.ERROR
                lastError = t.message ?: "Speech recognition failed"
                return null
            }
        if (transcript.isNullOrBlank()) {
            state = VoiceState.IDLE
            lastError = "No speech detected (silence)."
            return null
        }
        state = VoiceState.IDLE
        lastError = null
        return transcript.trim()
    }

    suspend fun speakResponse(text: String): Boolean {
        if (!tts.isAvailable || text.isBlank()) return false
        state = VoiceState.SPEAKING
        val ok = tts.speak(text)
        state = VoiceState.IDLE
        return ok
    }

    fun cancelAll() {
        stt.cancel()
        tts.stop()
        state = VoiceState.IDLE
    }
}
