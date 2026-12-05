# Local AI feasibility and measured status

## What actually runs

The active Android planner is deterministic and offline. `ComposableTaskPlanner` creates a structured request and typed plan; `ActionBroker` validates all tool arguments and confirmation boundaries. No cloud service is called. No Android neural runtime, model weights, tokenizer or GGUF inference backend is bundled.

`Qwen3LocalBackend` is retained only as a compatibility-named deterministic fallback. Its model-file method performs GGUF header/RAM preflight and then returns `RUNTIME_UNAVAILABLE`. A file cannot produce a fake `READY` state. No token/s, latency, RAM or battery inference measurement is claimed.

## Galaxy F04 constraints

The repository contains historical read-only reconnaissance for `SM-E045F`: Android 14, ARM64 MediaTek MT6765, about 3.69 GiB total RAM and about 1.4 GiB available at one idle reading. Those figures were not reproduced in this session; physical-device access is prohibited by repository policy.

A small quantized 0.5–0.6B GGUF model is the only plausible local LLM class to investigate on this device. Depending on quantization and runtime, weights alone would likely consume several hundred MiB, with additional KV-cache, tensor buffers, application/Compose, speech and Android memory. A larger model is not a credible target for this memory envelope.

## Runtime evaluation

- **llama.cpp / GGUF (ARM64 CPU):** best initial candidate because of ARM64 support, quantized formats and controllable context/thread/memory use. Requires a real JNI/runtime integration, model licensing/download flow, signed/checksummed artifacts and measurements. Not integrated here.
- **LiteRT / TensorFlow Lite:** useful for supported small architectures, but arbitrary GGUF LLM support/operator compatibility must be proven; no existing Android dependency or working model is present.
- **ONNX Runtime Mobile:** possible with a compatible exported model, but model conversion, package size and operator/memory costs need evidence. Not integrated.
- **Vendor acceleration/NNAPI/GPU:** cannot be assumed from ARM64 or the SoC name. Availability and actual delegation must be measured; CPU fallback and thermal/battery cost matter.

## Required experiment before any claim

On an explicitly authorized emulator first, then hardware only if repository policy changes: pin a licensed Q4-class model and runtime commit; verify ARM64; use a bounded 512–1024 token context; measure cold load, first-token latency, decode tokens/s, peak PSS, low-memory shedding, thermal/battery behavior and task-planning accuracy. Compare against deterministic parsing. Do not ship silent cloud fallback.

The deterministic validated executor remains useful even if the device cannot reliably run a model. Neural output would remain an untrusted proposal and could never bypass the broker.
