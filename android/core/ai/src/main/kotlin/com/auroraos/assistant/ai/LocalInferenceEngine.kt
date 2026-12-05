package com.auroraos.assistant.ai

import com.auroraos.assistant.broker.TaskPlanner
import com.auroraos.assistant.model.ActionPlan
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flow
import java.io.File

enum class ModelState {
    UNLOADED,
    LOADING,
    READY,
    RUNTIME_UNAVAILABLE,
    SHED_LOW_MEMORY,
    ERROR,
}

data class ModelConfig(
    val modelPath: String,
    val contextTokens: Int = 1024,
    val maxMemoryMb: Long = 1024L,
)

data class InferenceStats(
    val loadTimeMs: Long = 0L,
    val peakMemoryMb: Long = 0L,
    val tokensPerSec: Double = 0.0,
    val firstTokenLatencyMs: Long = 0L,
)

interface LocalInferenceEngine {
    val state: ModelState
    val stats: InferenceStats
    val isOfflineOnly: Boolean get() = true
    val isNeuralInference: Boolean get() = false

    suspend fun loadModel(
        config: ModelConfig,
        availableRamMb: Long,
    ): Boolean

    fun unloadModel()

    fun onMemoryPressure(availableRamMb: Long)

    fun streamResponse(prompt: String): Flow<String>

    suspend fun generatePlan(command: String): ActionPlan
}

/**
 * Offline-first deterministic rule-based assistant backend.
 *
 * NOTE: No native GGUF / llama.cpp Qwen3-0.6B inference runtime is bundled yet.
 * loadModel() validates user-imported GGUF files and RAM budgets; generatePlan()
 * and streamResponse() route deterministically through TaskPlanner with zero
 * cloud fallback.
 */
class Qwen3LocalBackend : LocalInferenceEngine {
    override var state: ModelState = ModelState.UNLOADED
        private set
    override var stats: InferenceStats = InferenceStats()
        private set
    private var activeConfig: ModelConfig? = null

    override suspend fun loadModel(
        config: ModelConfig,
        availableRamMb: Long,
    ): Boolean {
        state = ModelState.LOADING
        val file = File(config.modelPath)
        if (!file.exists() || !file.isFile || file.length() < 1024L || !hasValidGgufHeader(file)) {
            state = ModelState.ERROR
            return false
        }
        val estimatedMb = (file.length() / (1024L * 1024L)).coerceAtLeast(64L)
        if (estimatedMb + 256L > availableRamMb || estimatedMb > config.maxMemoryMb) {
            state = ModelState.SHED_LOW_MEMORY
            return false
        }
        // Header validation and RAM estimation are preflight only. No neural Android runtime
        // is bundled, so a GGUF file must never produce a fake READY state.
        activeConfig = null
        stats = InferenceStats()
        state = ModelState.RUNTIME_UNAVAILABLE
        return false
    }

    private fun hasValidGgufHeader(file: File): Boolean =
        try {
            file.inputStream().buffered().use { input ->
                val header = ByteArray(8)
                if (input.read(header) != header.size) return@use false
                header.copyOfRange(0, 4).decodeToString() == "GGUF" &&
                    (header[4].toInt() and 0xff) in 1..3 && header[5] == 0.toByte() && header[6] == 0.toByte() && header[7] == 0.toByte()
            }
        } catch (_: Exception) {
            false
        }

    override fun unloadModel() {
        activeConfig = null
        state = ModelState.UNLOADED
    }

    override fun onMemoryPressure(availableRamMb: Long) {
        if (state == ModelState.READY && availableRamMb < 384L) {
            activeConfig = null
            state = ModelState.SHED_LOW_MEMORY
        }
    }

    override fun streamResponse(prompt: String): Flow<String> =
        flow {
            val plan = generatePlan(prompt)
            val summary = "Understood: ${plan.understoodIntent} (${plan.steps.size} step(s))."
            for (word in summary.split(" ")) {
                try {
                    delay(5L)
                } catch (ce: CancellationException) {
                    throw ce
                }
                emit("$word ")
            }
        }

    override suspend fun generatePlan(command: String): ActionPlan {
        return TaskPlanner.planFromCommand(command)
    }
}
