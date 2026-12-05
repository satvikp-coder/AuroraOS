# Security review — intelligent Android assistant

Scope: commits `b551a00`, `2f5e8cd`, `e343595` and subsequent fixes on the same draft branch. Solo-maintainer self-review; no external review or physical-device validation claimed.

## Trust and authorization

- Production requests flow through `ComposableTaskPlanner` -> typed `ActionPlan` -> `ActionBroker`; external screen text is never used as a plan/instruction source.
- `fromUntrustedContent=true` rejects every tool, including low-risk launches/searches.
- Every schema rejects unknown/missing/oversized arguments. URLs require an absolute HTTP(S) URI and host. Package names are syntactically validated.
- Accessibility calls require the service to be active, an exact foreground package, a fresh safe snapshot and semantic nodes. No coordinates are used.
- Send/delete/call/publish/share/order-like clicks force confirmation. Payment/purchase/credential controls are always rejected by the generic click tool. Confirmation displays actual arguments and applies to one step.
- Password nodes are excluded from snapshots and edits. Lock screens, SystemUI, package installer and permission-controller contexts are denied.
- Conversation packages use a reduced semantic snapshot rather than general visible-message collection. No background event archive exists.
- Secrets, credentials, OTPs, cards, tokens and private keys are rejected by memory/input guards. Unapproved memories are rejected.

## Failure behavior

- Timeouts and executor exceptions become failed steps, not stuck running steps.
- Failed prerequisites skip dependents. Retries are capped at three; planner-generated observation steps use at most two.
- Activity dispatch is `HANDED_OFF`; it does not prove search results, playback, route creation, message delivery, timer creation, purchase or payment.
- Accessibility dispatch is verified only by a subsequent matching screen change or observed field contents.
- Shopping and communication stop for user review/continuation. No order is placed and no message is proven sent.
- Resume only presents an interrupted plan for review; it never auto-executes old steps.

## Privacy and storage

- Private SharedPreferences contain approved non-secret memories and settings. Task history is opt-in and off by default. Raw screen snapshots and temporary context are not persisted.
- Backup and device-transfer extraction are disabled. Memory can be inspected, updated and deleted in Settings.
- Microphone permission is requested only for push-to-talk. STT requires Android's on-device recognizer; TTS selects a non-network voice. No continuous wake-word listener is active.

## Negative regression evidence

Executed JVM tests (86 tests, 0 failures/errors/skips) cover untrusted low-risk tool rejection, resolved-control deception and Buy/Confirm-order variants, no-repeat consequential dispatch, payment/purchase blocks, sensitive input/memory, malformed packages, unsafe URLs, denied confirmation, cancelled plans, prerequisite failure, uncertain-handoff blocking, exception safety, bounded timeout/retry, handoff-versus-success, sequential review propagation, app/entity ambiguity, missing apps and no automatic resume. See `ExecutionSafetyTest`, `IntelligentPlannerTest`, `ActionBrokerTest`, `AppDiscoveryRegistryTest` and speech tests.

Instrumentation adds real Android SharedPreferences recreation/update/delete, sensitive-memory rejection, opt-in settings/history, PackageManager discovery and protected manifest service checks. These tests are compiled locally and executed by the Android 14 CI emulator job; local AVD execution is unavailable because no AVD is configured.

## Remaining risks

- Accessibility node semantics differ by app and Android version; real changing-layout behavior needs controlled-app emulator tests beyond the current integration checks.
- Keyword/pattern secret detection is defense-in-depth, not a guarantee that all sensitive text is recognized. Least-privilege observation and not persisting snapshots remain necessary.
- Generic product/result extraction must not treat visible text as verified price/stock without app-specific evidence. Current output labels observations as untrusted options and stops for review.
- Role enrollment, Samsung gestures, offline language packs and physical RAM/performance are not validated on the Galaxy F04.
