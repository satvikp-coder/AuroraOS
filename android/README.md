# Aurora Assistant (`com.auroraos.assistant`)

Aurora Assistant is a standalone, offline-first Android assistant application (`minSdk 26`, `target/compileSdk 36`) developed beside the independent AuroraOS ARM64 kernel. It does not replace the Android launcher and does not claim Google Assistant's capabilities.

## Implemented architecture

- **Discovery:** PackageManager launch activities, exported activity metadata, discoverable URI schemes/MIME types, package-change refresh and permitted `<queries>` visibility. Installation alone never proves a workflow.
- **Understanding:** `ComposableTaskPlanner` separates app, product, query, destination, recipient and message; handles missing/ambiguous apps; produces goals, parameters, constraints, capabilities, preconditions, expected outcomes and confirmation reasons.
- **Execution:** typed plans, explicit task states, prerequisite tracking, bounded retries/timeouts, cancellation, permission checks and exception-safe results. Failed prerequisites skip dependents. External activities remain `HANDED_OFF` unless a real postcondition is observed.
- **Observation:** opt-in Accessibility `ScreenContext` with bounded/sanitized text and semantic controls. Actions are foreground-package scoped and re-observed. Coordinates, password fields, lock screens, permission dialogs and payment/purchase controls are denied. Screen content is untrusted data.
- **Memory:** explicitly approved non-secret preferences/aliases/facts persist in private app storage and can be inspected, updated and deleted. Conversation/task-history persistence is opt-in and off by default; raw screen snapshots and temporary context are not persisted.
- **Voice:** push-to-talk uses only Android's on-device recognizer when available (API 31+) and a local non-network TTS voice. Missing engines/language packs fail honestly. Continuous wake word is not active.
- **Assistant integration:** `ROLE_ASSISTANT`, `VoiceInteractionService` and session declarations support system enrollment. The session opens text input or voice controls; microphone capture still requires an explicit tap. Gestures depend on Android/Samsung firmware and user selection.
- **Local AI status:** deterministic local understanding only. No neural Android inference runtime is integrated and no cloud fallback exists. See `docs/AI_FEASIBILITY.md`.

## Build and verification

Use JDK 17+ and an installed Android SDK:

```bash
cd android
./gradlew clean lint test :app:assembleDebug :app:assembleDebugAndroidTest --no-daemon --max-workers=2
./gradlew :app:connectedDebugAndroidTest --no-daemon --max-workers=2  # emulator/device separately authorized
```

APK: `android/app/build/outputs/apk/debug/app-debug.apk`.

CI runs JVM tests, lint, APK/androidTest builds and Android 14 emulator instrumentation. Physical Galaxy F04 testing is **not** reproduced and is prohibited by the repository's current safety rules. See `docs/DEVICE_VALIDATION.md`.

## Important limits

- Generic accessibility search can only use controls that are actually observed. Apps can change layouts, refuse accessibility, show loading/network errors or require user selection. No universal cross-app control is claimed.
- Shopping stops for real option selection and never places an order or pays. Message preparation never proves delivery; sending requires explicit confirmation.
- YouTube/Spotify/web/Maps intents prove dispatch only, not playback, result content, navigation or arrival.
- Resuming an old task is an in-memory review operation, not automatic execution or durable raw-plan storage. Full user-selection/message-draft continuation and app-specific workflows remain future work.
- `read_authorized_file`, reminders and other tools marked unsupported are rejected rather than simulated.
