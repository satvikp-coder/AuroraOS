# Device validation

## Current status

No physical-device validation was performed in this session. Repository policy explicitly prohibits ADB, fastboot, flashing and physical-device access, including the connected Samsung Galaxy F04. User instructions cannot override that repository safety rule in this session.

Therefore this report contains **no** Galaxy F04 screenshot, RAM, PSS, token-rate, battery, assistant-gesture, microphone, offline-language-pack or cross-app success claim. Earlier documentation statements are historical and were not reproduced.

## Non-device build evidence

The final local clean build ran `ktlintCheck`, Android lint, JVM tests, debug APK assembly and androidTest APK assembly successfully. JVM XML results contain 91 tests with zero failures/errors/skips. Seven instrumentation tests were compiled locally because no AVD is configured. The Android 14 CI emulator then executed all 7 tests successfully in run `47589282997` (`BUILD SUCCESSFUL`). This is emulator evidence, not physical-device evidence.

Local APK at the final code commit `e7ea01a`: `android/app/build/outputs/apk/debug/app-debug.apk`, 16,150,670 bytes, SHA-256 `55205B28E856060872A197D9E652DE96DA38EAFE2B22965515EFB142AC6D6C23`. This is build evidence, not device compatibility evidence.

## Acceptable future evidence

On an explicitly authorized Android emulator, record API level/ABI, app version/commit, role enrollment, accessibility disabled/enabled behavior, offline STT/TTS availability, task cancellation/recovery, process-restart memory restoration, screenshots and logcat test summaries. Use only synthetic accounts/data and controlled test apps; never OTPs, passwords, payment data or personal messages.

Physical Samsung measurements require a separate change to the governing repository policy and explicit authorization; they must not be inferred from emulator or host results.
