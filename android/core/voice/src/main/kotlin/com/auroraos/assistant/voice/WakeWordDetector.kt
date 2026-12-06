package com.auroraos.assistant.voice

import kotlin.math.abs

data class WakeWordConfig(
    val enabled: Boolean = false,
    val sensitivity: Float = 0.65f,
    val cooldownMs: Long = 2000L,
)

class WakeWordDetector(private var config: WakeWordConfig = WakeWordConfig()) {
    private var lastTriggerMs: Long = 0L

    fun updateConfig(newConfig: WakeWordConfig) {
        config = newConfig
    }

    /**
     * Evaluates a short PCM16 frame + optional offline keyword confidence.
     * Never stores audio; suppresses false triggers during cooldown.
     */
    fun processFrame(
        pcm16: ShortArray,
        keywordScore: Float,
        nowMs: Long,
    ): Boolean {
        if (!config.enabled || pcm16.isEmpty()) return false
        if (nowMs - lastTriggerMs < config.cooldownMs) return false
        var peak = 0
        for (s in pcm16) {
            val a = abs(s.toInt())
            if (a > peak) peak = a
        }
        if (peak < 300) return false // silence / noise floor suppression
        if (keywordScore >= config.sensitivity) {
            lastTriggerMs = nowMs
            return true
        }
        return false
    }
}
