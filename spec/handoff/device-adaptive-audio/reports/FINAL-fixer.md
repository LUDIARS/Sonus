# Final fixer: progress report (stopped on the owner's instruction, 2026-12-05, account B)

The owner asked to stop and save the work. **No code was pushed.** `physics_indep_final` failed when run alone (see "Why no code was pushed"), and the orchestrator's rule for that case is "push no code". Everything is saved as two unverified patches in `wip/`:

- `wip/FINAL-fixer-code.patch` — the local commit `1762f09` (`git format-patch` of it; apply with `git am` or `git apply --3way`). It holds the code and tests for items 1–8. It sat on top of 4dea889.
- `wip/FINAL-fixer-docs.patch` — the uncommitted document edits for items 9–18 (`git diff` against 1762f09; it touches only documents and `dsp/include/snd/dsp/binaural.hpp` comments). It still holds the placeholders `@@MEM@@` / `@@MEMDETAIL@@`, which wait for the memory measurement of item 10.

## Status per item

| # | Item | Status | Where |
| --- | --- | --- | --- |
| 1 | core-3 `SameFields` ±0 | done (not pushed) | code patch: `core/src/output_profile.cpp` `SameValue`; test `LivelinkV12Live.SignOfAZeroCellIsNoSwitch` |
| 2 | api-2 latency compares and DAZ | done (not pushed) | code patch: `api/compose/device_info.cpp` `SameLatency` (SameDeviceState and the SetOutputLatency decision); test `ApiOutputDevice.SubnormalLatencyIsAChangeWhateverDaz` |
| 3 | livelink-1 `RampSnapshot` | done (not pushed) | code patch; tests `CoreOutputProfile.OlderSnapshotFadesEndWithTheLastSwitch`, `CoreOutputProfile.SettledSnapshotIsLeftAloneBySwitches` (guard, passes with and without the fix), `LivelinkV12Record.OlderSnapshotFadeEndsBeforeAMidRunRecording` (bank helper `ProfileBank(..., snapRows)` in `livelink_v12_common.hpp`) |
| 4 | livelink-3 `AgeOf` | done (not pushed) | code patch; new test `LivelinkV12Compat.OutputStateOfTheNextSeqIsTheOldest` (a separate test with heartbeat and timeout of 600 s, so that no Ping takes a seq between q1 and q1+1; the existing test is unchanged) |
| 5 | tooling-1 `BuildFloat` range | done (not pushed) | code patch: `NumberRange`, `kLatencyOffsetMsRange` / `kStageAmountRange` / `kTransitionMsRange` and `OutsideRange` moved to `buildtool/include/snd/buildtool/float_conversion.hpp` (the build uses them, no behaviour change); `BuildFloat(v, range)`; test extension of `MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame` |
| 6 | tooling-2 19d (c) test | done (not pushed) | code patch: `OutputProfileEditor.ACommandWhoseBarrierAndQueryCannotBeSentDoesNotEndTheRefreshOnAnOlderAnswer` (fill from `Stats().bytesOut`, precondition `framesOut + 1`, up to 10 tries) |
| 7 | platform-4 iOS interruption / `Start()` | done in code, glue not compiled | code patch: `IosResumePlan`, `IosInterruptionEndAction`, `IosStartWhileInterruptedAction`, `IosResumeCommits` in `endpoint_logic.hpp`; glue calls them with `UNVERIFIED(` marks; test `OsGlueApple.IosResumeAfterInterruption`. Apple file: **not compiled** (no stub-header attempt). Acceptance §2.3 text is in the docs patch |
| 8 | `UNVERIFIED(` marks | done (not pushed) | code patch: 7 new marks, count 33 → 40 (`coreaudio_output_device.cpp` :293, :322, :436, :492, :522; `wasapi_endpoint_info.cpp:140`; `wasapi_notification_client.cpp:64`, line numbers as in 1762f09) |
| 9 | core-1 Linux channel order | partly done | docs patch: README (both places), design.md 4.7, acceptance §1, §5.4 row, §6.1, O17 row |
| 10 | api-1 memory for existing games | partly done | docs patch: D-236 narrowed; acceptance §6.3 item 2 / §7.2, proposal §3 item 2, design.md 4.7 written with placeholders. **Missing:** the re-measurement (harness and 979a121 worktree were prepared in the scratch dir only, not built) and the D-230 text |
| 11 | api-3 create-time clamp | done in docs patch | proposal §3 item 4, acceptance §6.3 item 4, design.md 4.7 (「4つ」) |
| 12 | rules-1 Apple changes since 979a121 | done in docs patch | acceptance §2.3 (a)–(d), §6.3 item 5 |
| 13 | rules-2 M19 / apple-2 | done in docs patch | acceptance §6.1 「確かめていないこと」, §2.3 apple-2 row, the optional bug-report line |
| 14 | rules-3 checklist and count | done in docs patch | acceptance §5.1 / §5.2 / §5.3 rows with the marks' file:line, new §5.2 default-switch row, count sentence 40; also corrected the shifted `:445`/`:468` → `:461`/`:484` |
| 15 | tester's two points | done in docs patch | acceptance §1 surround row split, replay paragraph |
| 16 | core-2 sentence | done in docs patch | acceptance §7.3 |
| 17 | rules-4 pinna coefficients | done in docs patch | `binaural.hpp` header comment, D-236, proposal §2 item 7; O10 / O18 rows in acceptance §6.2. Values unchanged |
| 18 | livelink-1 design sentence | done in docs patch | design.md 4.7 |
| 19 | acceptance §3 / §4 numbers and hashes | not started | — |

"done (not pushed)" means: code, test and the mutation check below are in the code patch; the whole-suite runs are listed under "Results". None of it is on the branch.

## Tests that fail without each fix (run on 1762f09, gcc Debug or tool-core)

- core-3 (SameValue reverted to a plain bit compare): `livelink_v12_output_test.cpp:1572: FAILED: ... stageAmount -> 80000000, block 0: change_count 3 (before 2), flags 0x0`; `:1576 ... an OutputProfile event was posted` for all three cells, both directions.
- livelink-1 (old `RampSnapshot`): `core_output_profile_test.cpp:1747: FAILED: changed == 0u  chain 1: 64000 samples of 250 blocks changed after TRANSITIONING cleared (2 blocks after the last switch)` (chain 2 the same, 5 blocks); `livelink_v12_record_test.cpp:1057: FAILED: blocks == 0u  49 of 49 recorded blocks differ (25088 samples)`.
- livelink-3 (`seqOut - seq`): `livelink_v12_output_test.cpp:1681: FAILED: latest(2) == 1u (lhs: 2, rhs: 1)`; `:1685: FAILED: !c->WaitOutputState(q2, 50, &got)`.
- api-2, SameDeviceState reverted: `api_output_device_test.cpp:1326: FAILED: ... DAZ 1, kind change 0, bits 0000000000000001: 0 callbacks (expected 1)`. Line-211 compare reverted: `:1334: FAILED: ... device_latency_seconds bits 0000000000000000, expected 0000000000000001` (both subnormals, with and without a kind change).
- tooling-1 (no range in `BuildFloat`): `output_profile_values_test.cpp:315: FAILED: doc.UndoCount() == steps + 1u  stageAmount 1.0000000000000002 -> 1: 0 steps` (and `:318`, `:321` for all six cases).
- tooling-2 (`if (seq != 0u) lastQuery_ = seq;`): `output_profile_router_test.cpp:1192: FAILED: router.refreshing()  the refresh ended on the answer to a query sent before the command (try 1)` — 5/5 plain, 5/5 under `setpriv ... taskset -c 0`. With the fix: 10/10 pass under that condition.
- platform-4 (the pure functions returning the 979a121 behaviour): `os_glue_logic_test.cpp:581: FAILED: ... end: lost 1 want 1 startOk 1 -> start 1 resumed 1`, `:590 ... Start(): lost 1 startOk 1 -> start 1 resumed 1`, `:595`–`:599`. This proves the decision only; the Apple call sites are not compiled.

No existing test was changed. No frozen-header line was changed.

## Results (commit 1762f09, the code patch; not on the branch)

- gcc Debug: `100% tests passed, 0 tests failed out of 358`
- clang 18: build 0 warnings; `100% tests passed, 0 tests failed out of 358`
- tool-core: `99% tests passed, 1 tests failed out of 440` — `physics_indep_final` (`indep_final_test.cpp:635`, `IndepFinal.ResourceExhaustionPaths`, `f.Ok()` = bank load).
- gcc Release, address+undefined, thread sanitizer, MinGW: **not run** (the Release run was stopped by its time limit before it built).
- Praesidium: **not run**.
- Repetitions the brief asks for: **not run**, except the router test above (10× CI condition) and the physics runs below.

## Why no code was pushed: `physics_indep_final`

`physics/` is unchanged since 979a121 (`git diff 979a121 -- physics/` is empty). Runs of the tool-core binary on 1762f09: 20 alone pass; 40 in 4-parallel pass; then 5 alone with 1 failure, and 30 alone with 1 failure at `indep_final_test.cpp:474: FAILED: full.fallback_commands > 0u` (`IndepFinal.CoreA005_ResumeSurvivesSuspendedFlood`). gcc Debug binary: 5 alone, 5 pass. Two different cases fail, both in setup-like steps that depend on timing (bank load bounded by 4000 manual advances; the fallback counter after a flood while suspended). Cause not known; not checked whether it also fails at 979a121. Per the orchestrator's rule ("if it fails alone, push no code"), the code stays in `wip/`.

## What is left

- Decide on `physics_indep_final` (run it at 979a121 to see whether it is pre-existing).
- Apply the code patch, run gcc Release, both sanitizers, MinGW, Praesidium (and the reference run), the repetitions, then push.
- Item 10: measure the old-header game delta (979a121 vs the patch, a harness compiled against the 979a121 public headers), fill `@@MEM@@` / `@@MEMDETAIL@@`, write D-230 (also its right column 「少し増える」).
- Item 19: acceptance §3 / §4 with the final hash and counts.
- Item 7: optionally compile `coreaudio_output_device.cpp` against stub headers in a scratch dir.
- Note for the documents: D-236 / acceptance line numbers in the docs patch refer to 1762f09.
