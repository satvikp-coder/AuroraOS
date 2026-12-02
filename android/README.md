# AuroraOS Android Edition (`com.auroraos.assistant`)

AuroraOS Android Edition is an **automation-first personal AI assistant application** for Android 14 (targeting Samsung Galaxy F04 `SM-E045F`, `720x1600` portrait, ~3.69 GiB RAM), built alongside the long-term independent ARM64 AuroraOS kernel track.

> **Important**: Aurora is an assistant application only (it does **not** replace the Android home screen/launcher).

## Architecture
- **`:core:model`**: Domain models (`ActionPlan`, `PlannedStep`, `ToolCall`, `ToolResult`, `RiskLevel`, `AssistantSettings`, `TaskHistoryEntry`).
- **`:core:broker`**: Typed `ToolRegistry` (12 tools), `ActionBroker` (strict schema validation, `http/https` URL guard, SAF `content://` guard, prompt-injection untrusted-content guard, `LOW`/`MODERATE`/`HIGH` confirmation engine, timeout & cancellation), and `TaskPlanner`.
- **`:core:ai`**: `LocalInferenceEngine` & `Qwen3LocalBackend` (offline-first, GGUF-ready, RAM/thermal shedding, streaming + cancellation, zero cloud fallback).
- **`:core:voice`**: `VoiceSessionController` (push-to-talk, `RECORD_AUDIO` permission-gated, visible mic status, silence detection, text-only fallback).
- **`:ui:glass`**: Jetpack Compose Aurora Glass UI (Assistant, Action Previews, Confirmation Dialog, Task History, Settings & Privacy).
- **`:app`**: `AndroidToolExecutor` (Chrome/browser, YouTube, `mailto:` email drafting without auto-send, Clock timers, Settings, SAF documents) + optional `AuroraAccessibilityService`.

## Build & Test
```bash
cd android
./gradlew :app:assembleDebug test --no-daemon
```
Output APK: `android/app/build/outputs/apk/debug/app-debug.apk`

## Known Limitations
- Physical `SM-E045F` APK installation has **not** been performed (read-only reconnaissance policy).
- Local GGUF weights are imported by the user; when no weights are loaded, `Qwen3LocalBackend` routes deterministically through `TaskPlanner`.
