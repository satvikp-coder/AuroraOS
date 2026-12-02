# Aurora Assistant — Play Store Readiness & Privacy Disclosures

- **Application ID**: `com.auroraos.assistant`
- **Target**: Android 14 (API 34/35), Samsung Galaxy F04 (`SM-E045F`, ~3.69 GiB RAM)
- **Role**: Standalone Digital Assistant (`VoiceInteractionService`, `ROLE_ASSISTANT`). Does **not** replace the Android home screen.

## Permission Justifications
1. `RECORD_AUDIO`: Requested only when the user taps the microphone or explicitly enables optional "Hey Aura" wake-word mode. Audio is processed locally and never stored continuously or uploaded.
2. `SET_ALARM`: Used when the user asks Aurora to set a countdown timer in the system Clock app.
3. `BIND_ACCESSIBILITY_SERVICE` (Optional): Disabled by default. Used only for user-approved cross-app UI steps; never bypasses lock screens, permission dialogs, or payments.

## Default Assistant & Home Button Activation
- Declares `VoiceInteractionService` + `VoiceInteractionSessionService` (`supportsAssist="true"`).
- Users can select Aurora via Android's `RoleManager.ROLE_ASSISTANT` prompt or Settings -> Apps -> Default apps -> Digital assistant app.
- Long-press Home invocation depends on Android navigation mode and Samsung One UI firmware support.
