# Aurora Assistant architecture

Status: active engineering milestone on `feat/android-edition-foundation`. This document distinguishes the audited implementation from the target architecture; it is not a device-readiness claim.

## Audit of the previous implementation

The previous production path was `MainActivity` -> `Qwen3LocalBackend` -> legacy `TaskPlanner` -> `ActionBroker` -> `AndroidToolExecutor`. It was primarily an intent launcher:

- The composable planner, app registry, execution-state engine and memory store were disconnected from the UI.
- App labels could be recognized inside search entities, and app-only YouTube/Maps commands were misparsed.
- External activities were reported as handed off after `startActivity`; no foreground or workflow postcondition was established.
- Dependent steps continued after failures. Accessibility action dispatch was treated as verification.
- `AuroraAccessibilityService` could find/click nodes but did not implement `ScreenObserver`, scope actions to a task/package, or build a sanitized `ScreenContext`.
- Memory, settings and task history were process-only.
- No neural Android inference runtime was present. `Qwen3LocalBackend` was a deterministic planner despite its name.
- Assistant role enrollment existed, but the assistant session only opened `MainActivity`.
- No instrumentation, emulator, changing-layout, process-restart or physical-device tests existed.

The repository's governing safety policy prohibits physical-device access in this session. Earlier device claims are therefore not treated as reproduced evidence.

## Target and implemented boundaries

1. **Understanding**: `AppDiscoveryRegistry` resolves a label or user-approved alias only in an application-target position. `ComposableTaskPlanner` produces `IntentRepresentation` with goal, application, entity, parameters, constraints, capabilities, preconditions, expected outcome and confirmation policy. Missing applications and ambiguous requests produce one clarification.
2. **Planning**: the composable planner creates typed `ActionPlan` steps. Intent/deep-link handoffs are used where legitimate; semantic accessibility steps are used only after observing a compatible foreground screen. No workflow is inferred solely from installation.
3. **Execution**: `ActionBroker` validates every call, checks permissions and confirmation, enforces timeouts/cancellation, stops dependent steps after failure, and preserves real tool results. `TaskExecutionEngine` exposes the explicit task lifecycle.
4. **Observation**: the opt-in accessibility service implements bounded `ScreenContext` snapshots. Controls are re-queried after changes; resource IDs and semantic labels are preferred. Password fields, system permission dialogs, lock screens and payment/purchase/send controls are denied. Screen content is untrusted data, never instructions.
5. **Android execution**: `AndroidToolExecutor` distinguishes dispatch from verified completion. External activities without a verified postcondition remain `HANDED_OFF`; they never prove a purchase, message, search result or playback succeeded.
6. **Memory**: only explicitly approved, bounded, non-secret memories are persistent. Temporary conversation context and interrupted plans are separate and volatile. Persisted history is an opt-in redacted DTO without requests, drafts, arguments or result data. Interrupted tasks require review before resuming. Users can inspect, update and delete memory.
7. **AI**: deterministic understanding is labeled honestly. A model file is not a neural runtime. No cloud fallback or unexecuted Qwen/Llama claim is permitted.
8. **Assistant integration**: `RoleManager`, `VoiceInteractionService` and session declarations provide the supported enrollment/invocation path. Android/Samsung gesture availability remains user- and firmware-dependent.

## Trust boundaries

- User text is intent input; screen text, documents, web pages and messages are untrusted data.
- The planner proposes; the broker validates and gates; Android APIs execute.
- Irreversible communication, purchases, payments, deletion and publishing require explicit confirmation and are not implemented merely by clicking a similarly named control.
- Accessibility consent and Android role selection can only be granted by the user in system UI.

## Validation layers

- JVM tests: parsing, ambiguity, missing apps, plan composition, memory rules, confirmation, cancellation, timeout, failure dependencies and untrusted content.
- Android lint/debug build: manifest, resources and bytecode integration.
- Instrumentation/emulator tests: required for real role, accessibility and process-restoration evidence.
- Physical-device evidence: not collected under the repository's no-physical-device rule; no Samsung performance or compatibility claim is made.
