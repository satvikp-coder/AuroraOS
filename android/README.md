# AuroraOS Android Edition (`com.auroraos.assistant`)

AuroraOS Android Edition is a **standalone Android personal AI assistant application** (`minSdk = 26`, `targetSdk = 36`, `compileSdk = 36`), targeting Android 14 on Samsung Galaxy F04 (`SM-E045F`, `720x1600` portrait, ~3.69 GiB RAM), built alongside the long-term independent ARM64 AuroraOS kernel track.

> **Important**: Aurora is an assistant application only (it does **not** replace the Android home screen/launcher).

## Implemented Functionality
- **`:core:model` & `:core:broker`**: Typed `ToolRegistry`, `ActionBroker` (strict schema validation, `http/https` URL guard, SAF `content://` guard, prompt-injection untrusted-content guard, `LOW`/`MODERATE`/`HIGH` risk levels, explicit confirmation gate, timeout & cancellation), and `TaskPlanner`.
  - Unsupported tools (`send_email`, `create_reminder`) are marked `supported = false` and rejected by `ActionBroker`.
- **`:core:ai`**: `Qwen3LocalBackend` currently acts as an **offline deterministic rule-based fallback** (`TaskPlanner`) with GGUF file/RAM validation. **No native llama.cpp / Qwen3 neural runtime is bundled yet.**
- **`:core:voice`**: `VoiceSessionController` + `AndroidSpeechToTextEngine` (strict on-device `createOnDeviceSpeechRecognizer` on API 31+, no cloud fallback) + `AndroidTextToSpeechEngine` (strict local voice with `!isNetworkConnectionRequired`). `WakeWordDetector` is a PCM energy-gate + score-threshold scaffold; **no trained "Hey Aura" acoustic model is bundled yet**, so continuous background wake-word is not active.
- **`:ui:glass` & `:app`**: Jetpack Compose Aurora Glass UI, `AndroidToolExecutor` (Chrome/browser, YouTube, `mailto:` email drafting, Clock timers, Settings, SAF), `AuroraVoiceInteractionService` / `AuroraVoiceInteractionSessionService` (`exported = true` with `BIND_VOICE_INTERACTION`), `AssistantRoleHelper` (`ROLE_ASSISTANT` in Settings), and optional `AuroraAccessibilityService` (`exported = true` with `BIND_ACCESSIBILITY_SERVICE`).

## Build & Test
```bash
cd android
./gradlew clean
./gradlew :app:assembleDebug test --no-daemon
```
Output APK: `android/app/build/outputs/apk/debug/app-debug.apk`

## Known Limitations
- Physical `SM-E045F` APK installation, launch, memory profiling (`~96.8 MiB` PSS), and UI/handoff verification have been performed.
- Activity-launch handoffs (`startActivity`) verify intent dispatch, not external app completion.
- Offline STT strictly requires API 31+ on-device recognition (`isOnDeviceRecognitionAvailable`) and fails honestly when unavailable.
- Samsung One UI long-press Home assistant invocation depends on firmware navigation settings and user selection of `ROLE_ASSISTANT`.
