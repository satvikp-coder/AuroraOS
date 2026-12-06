# Aurora intelligent assistant master checklist

Legend: `[x]` implemented with the noted evidence; `[~]` partial or verification pending; `[ ]` not complete.

## Audit and architecture
- [x] Audit active planner, broker, executor, speech, assistant role, accessibility, persistence, tests, CI and docs.
- [x] Unify composable understanding/planning with the production execution path.
- [x] Record why the previous app behaved as a launcher.

## Discovery and understanding
- [x] Structured launchable app registry, exported activity/deep-link/MIME metadata, permitted visibility and package-change refresh.
- [x] App versus product/query/destination/person/message tests, including app names inside queries.
- [x] Ambiguous/missing app clarification and structured IR.
- [x] Explicit sequential multi-app plans with dependencies and review propagation.

## Execution and observation
- [x] Typed steps, prerequisites, bounded retries/timeouts, cancellation and failure recovery in the broker.
- [x] Real bounded `ScreenContext`, semantic node resolution and foreground-package scoping.
- [x] Resolved-control confirmation/payment/credential policy and no automatic repeat after confirmed dispatch.
- [x] Foreground/search-field/same-field postconditions; uncertain work becomes review-required handoff.
- [ ] Controlled-app changing-layout, loading, network-error and dialog instrumentation (not yet implemented).

## Memory and AI
- [x] Approved persistent memory with update/delete UI, rollback on write failure and process/store recreation instrumentation.
- [x] Opt-in redacted history; no requests, drafts, arguments, result data or raw screen snapshots persisted.
- [x] Sensitive-memory rejection and separate volatile task context.
- [x] Honest deterministic local fallback; no cloud fallback or fake model-ready state.
- [ ] Actual neural inference and measured Galaxy F04 RAM/token/battery evidence (blocked: no runtime; physical-device access prohibited).

## Android integration and UX
- [x] Assistant role and protected voice-interaction declarations.
- [x] Assistant session opens the shared app for text or explicit microphone tap; external apps cannot trigger voice capture.
- [x] Progress, argument-rich confirmation, cancellation, honest handoffs and error explanations.
- [x] Memory and app-discovery settings UI.
- [ ] Full product-selection/message-draft continuation and app-specific workflows.

## Delivery
- [x] Baseline and changed JVM regression suites executed locally.
- [x] Android lint, debug APK and androidTest APK builds executed locally.
- [x] Kotlin formatting/static-analysis gate configured.
- [x] Android 14 emulator instrumentation: all 7 tests passed in CI run `47589282997`.
- [ ] Draft PR updated and all required CI checks green.
- [ ] Physical-device validation (prohibited by repository policy; not claimed).
