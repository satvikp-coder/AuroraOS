package com.auroraos.assistant.ai

import kotlinx.coroutines.flow.toList
import kotlinx.coroutines.test.runTest
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File

class LocalInferenceTest {
    @Test
    fun `missing or invalid model file fails cleanly without cloud fallback`() = runTest {
        val engine = Qwen3LocalBackend()
        assertTrue(engine.isOfflineOnly)
        val ok = engine.loadModel(ModelConfig("/nonexistent/qwen3.gguf"), availableRamMb = 2048L)
        assertFalse(ok)
        assertEquals(ModelState.ERROR, engine.state)
    }

    @Test
    fun `model exceeding available RAM is shed cleanly`() = runTest {
        val tmp = File.createTempFile("qwen3_test", ".gguf").apply {
            writeBytes(ByteArray(2048))
            deleteOnExit()
        }
        val engine = Qwen3LocalBackend()
        val ok = engine.loadModel(ModelConfig(tmp.absolutePath, maxMemoryMb = 1024L), availableRamMb = 128L)
        assertFalse(ok)
        assertEquals(ModelState.SHED_LOW_MEMORY, engine.state)
    }

    @Test
    fun `valid model loads, streams offline response, and sheds on memory pressure`() = runTest {
        val tmp = File.createTempFile("qwen3_ok", ".gguf").apply {
            writeBytes(ByteArray(2048))
            deleteOnExit()
        }
        val engine = Qwen3LocalBackend()
        assertTrue(engine.loadModel(ModelConfig(tmp.absolutePath), availableRamMb = 2048L))
        assertEquals(ModelState.READY, engine.state)

        val tokens = engine.streamResponse("Open Chrome").toList()
        assertTrue(tokens.isNotEmpty())

        engine.onMemoryPressure(availableRamMb = 200L)
        assertEquals(ModelState.SHED_LOW_MEMORY, engine.state)
    }
}
