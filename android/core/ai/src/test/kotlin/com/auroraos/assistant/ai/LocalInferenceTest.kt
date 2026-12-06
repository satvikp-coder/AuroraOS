package com.auroraos.assistant.ai

import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class LocalInferenceTest {
    private fun modelFile(prefix: String): File =
        File.createTempFile(prefix, ".gguf").apply {
            writeBytes("GGUF".toByteArray() + byteArrayOf(3, 0, 0, 0) + ByteArray(2040))
            deleteOnExit()
        }

    @Test
    fun `missing or invalid model file fails cleanly without cloud fallback`() =
        runTest {
            val engine = Qwen3LocalBackend()
            assertTrue(engine.isOfflineOnly)
            assertFalse(engine.isNeuralInference)
            assertFalse(engine.loadModel(ModelConfig("/nonexistent/qwen3.gguf"), availableRamMb = 2048L))
            assertEquals(ModelState.ERROR, engine.state)

            val arbitrary =
                File.createTempFile("not_a_model", ".gguf").apply {
                    writeBytes(ByteArray(2048))
                    deleteOnExit()
                }
            assertFalse(engine.loadModel(ModelConfig(arbitrary.absolutePath), availableRamMb = 2048L))
            assertEquals(ModelState.ERROR, engine.state)
        }

    @Test
    fun `model exceeding available RAM is shed during preflight`() =
        runTest {
            val engine = Qwen3LocalBackend()
            val ok = engine.loadModel(ModelConfig(modelFile("qwen3_test").absolutePath, maxMemoryMb = 1024L), availableRamMb = 128L)
            assertFalse(ok)
            assertEquals(ModelState.SHED_LOW_MEMORY, engine.state)
        }

    @Test
    fun `valid GGUF preflight never fakes neural READY without a runtime`() =
        runTest {
            val engine = Qwen3LocalBackend()
            assertFalse(engine.loadModel(ModelConfig(modelFile("qwen3_ok").absolutePath), availableRamMb = 2048L))
            assertEquals(ModelState.RUNTIME_UNAVAILABLE, engine.state)
            assertEquals(0L, engine.stats.peakMemoryMb)
            assertEquals(0.0, engine.stats.tokensPerSec, 0.0)
            assertFalse(engine.isNeuralInference)
        }

    @Test
    fun `deterministic fallback remains available and honestly separate from inference`() =
        runTest {
            val engine = Qwen3LocalBackend()
            val tokens = engine.streamResponse("Open Chrome").toList()
            assertTrue(tokens.isNotEmpty())
            assertTrue(tokens.joinToString("").contains("Understood"))
            assertFalse(engine.isNeuralInference)
            assertEquals(ModelState.UNLOADED, engine.state)
        }
}
