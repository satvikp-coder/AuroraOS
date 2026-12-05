# Aurora Assistant — Play Store Readiness & Privacy Disclosures

- **Application ID**: `com.auroraos.assistant`
- **Build target**: `compileSdk/targetSdk 36`, `minSdk 26`; Android 14 (API 34) emulator coverage is configured. Samsung Galaxy F04 compatibility is not currently revalidated.
- **Role**: Standalone Digital Assistant (`VoiceInteractionService`, `ROLE_ASSISTANT`). Does **not** replace the Android home screen.

## Permission Justifications
1. `RECORD_AUDIO`: Requested only after an explicit microphone tap in the app. The assistant session opens voice controls but does not start capture itself. Audio is processed locally by an available on-device recognizer and is not stored continuously or uploaded. No continuous wake-word mode is active.
2. `SET_ALARM`: Used when the user asks Aurora to set a countdown timer in the system Clock app.
3. `BIND_ACCESSIBILITY_SERVICE` (Optional): Disabled by default. Used only for user-approved cross-app UI steps; never bypasses lock screens, permission dialogs, or payments.

## Default Assistant & Home Button Activation
- Declares `VoiceInteractionService` + `VoiceInteractionSessionService` (`supportsAssist="true"`).
- Users can select Aurora via Android's `RoleManager.ROLE_ASSISTANT` prompt or Settings -> Apps -> Default apps -> Digital assistant app.
- Long-press Home invocation depends on Android navigation mode and Samsung One UI firmware support.
