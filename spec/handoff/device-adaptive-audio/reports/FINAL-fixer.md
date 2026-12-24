# Final fixer: report (2026-12-05 / 2026-12-23, account B)

Work of `prompts/b-fixer-FINAL.md`, items 1–19, resumed on 2026-12-23 after the owner's stop of 2026-12-05 (the progress report of that day is in the git history of this file, 6353a1a). Item 20 (clang 18 Release) has its own section; round 2 (`prompts/b-fixer-FINAL-2.md`, items 21–35) is the last section.

## Commits

- e609b2f — code and tests of items 1–8 (the saved `wip/FINAL-fixer-code.patch` = 1762f09, re-applied on 110e3e1, plus one test-only change: the dead store `deadcode.DeadStores` at `api/test/api_output_device_test.cpp:1312` that the Praesidium reference run found; `count` is now initialised with 0u, nothing else changed). The used patch is deleted in it and `wip/README.md` updated. Pushed as part of 7ad4242 (merge with the orchestrator's 3252978).
- the documents commit after it — items 9–19 (the saved `wip/FINAL-fixer-docs.patch`, with the memory figures filled in, item 17 reworded after the owner's decision of 2026-12-23, §3 / §4 of the acceptance report), this report; the used docs patch is deleted in it.
- item 20 — see its section.

"Changed after package NN was complete" for every code change: core-3 and livelink-1 in `core/src/output_profile.cpp` (after 07 and 10), api-2 in `api/compose/device_info.cpp` (after 05 and 10), livelink-3 in `livelink/src/client.cpp` (after 10), tooling-1 in `buildtool/include/snd/buildtool/float_conversion.hpp`, `buildtool/src/output_profile_emit.cpp`, `tool/src/output_profile_editor.cpp` (after 09 and 11), platform-4 in `platform/src/apple/endpoint_logic.hpp` and `coreaudio_output_device.cpp` (after 03). No frozen-header line changed. No existing test changed (only tests were added, and one helper `ProfileBank(..., snapRows = false)` got a defaulted parameter that leaves its old bytes unchanged).

## Items

| # | Item | Status |
| --- | --- | --- |
| 1 | core-3 `SameFields` ±0 | done: `SameValue` (equal bits, or `((x \| y) & 0x7FFFFFFF) == 0`); `ResolveFields` unchanged. Test `LivelinkV12Live.SignOfAZeroCellIsNoSwitch` |
| 2 | api-2 latency compares | done: `SameLatency` (equal bits, or `((x \| y) << 1) == 0`) in `SameDeviceState` and the `SetOutputLatency` decision; `timing_latency_seconds` unchanged. Test `ApiOutputDevice.SubnormalLatencyIsAChangeWhateverDaz` |
| 3 | livelink-1 `RampSnapshot` | done: every unsettled slot re-timed to this switch's frames; a slot at its target with its ramp ending there is left alone. Tests `CoreOutputProfile.OlderSnapshotFadesEndWithTheLastSwitch`, `CoreOutputProfile.SettledSnapshotIsLeftAloneBySwitches` (a guard: it passes with and without the fix), `LivelinkV12Record.OlderSnapshotFadeEndsBeforeAMidRunRecording` |
| 4 | livelink-3 `AgeOf` | done: `(seqOut - 1u) - seq`, comment "0 = the last one". Test `LivelinkV12Compat.OutputStateOfTheNextSeqIsTheOldest` — a new test next to `OutputStateOfASeqNeverIssuedIsTheOldest`, not an extension of it: the client's heartbeat Ping takes a seq every second, so "q1 + 1 is the next seq" holds only with the heartbeat and timeout set long (600 s), which the existing test does not do |
| 5 | tooling-1 | done: `NumberRange`, `kLatencyOffsetMsRange` / `kStageAmountRange` / `kTransitionMsRange` and `OutsideRange` in `snd/buildtool/float_conversion.hpp`; the build reads its bounds from them (same values, no behaviour change); `BuildFloat(v, range)` returns NaN outside them. Test: the extension of `MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame` (6 cases + the 0.99999999999999999 control) |
| 6 | tooling-2 | done (test only): `OutputProfileEditor.ACommandWhoseBarrierAndQueryCannotBeSentDoesNotEndTheRefreshOnAnOlderAnswer`. Fill from `Stats().bytesOut` until about 40 bytes stay free, precondition `framesOut + 1`, up to 10 fresh tries, `SND_CHECK` + `SND_REQUIRE` that one met it |
| 7 | platform-4 | done: `IosResumePlan`, `IosInterruptionEndAction(lost, wantRunning)`, `IosStartWhileInterruptedAction(lost)`, `IosResumeCommits(plan, started)`; the glue calls them, `UNVERIFIED(` marks at both call sites; test `OsGlueApple.IosResumeAfterInterruption`. Apple file: syntax-checked against my own stub declarations (below); not built against the SDK. Acceptance §2.3 (d) with 「戻す」 |
| 8 | `UNVERIFIED(` marks | done: 7 new marks; `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h .` (tracked files) = **40** (33 before). New: `coreaudio_output_device.cpp:293` (HAL delivers a change made during the read to a listener added before it), `:322` and `:436` (iOS resume call sites), `:492` (O20, AUHAL `CurrentDevice`; the comment no longer states the ordering as a fact), `:522` (the same HAL fact on the rebuild path), `wasapi_endpoint_info.cpp:140` (jack 0), `wasapi_notification_client.cpp:64` (the four keys and the device id) |
| 9 | core-1 channel order | done: README (both places), design.md 4.7, acceptance §1, §5.4 row, §6.1, O17 row |
| 10 | api-1 memory | done: measured (below); D-230, D-236 narrowed, proposal §3 item 2, acceptance §6.3 item 2 and §7.2, design.md 4.7 |
| 11 | api-3 clamp | done: proposal §3 item 4, acceptance §6.3 item 4, design.md 4.7 「4つ」 |
| 12 | rules-1 | done: acceptance §2.3 (a)–(d) with 「戻す」, §6.3 item 5 |
| 13 | rules-2 | done: acceptance §6.1 「確かめていないこと」 (M19, §9.6 unreachable, no test), §2.3 apple-2 row; the optional bug-report line. No SNPV item |
| 14 | rules-3 / platform-1/2/3 | done: §5.1 / §5.2 / §5.3 rows name the marks' file:line, new §5.2 row for a successful default switch (`:492`), new §5.3 row for the iOS interruption, count sentence 40; shifted line numbers `:445` / `:468` → `:461` / `:484` |
| 15 | tester's two points | done: §1 surround row split; replay paragraph |
| 16 | core-2 | done: §7.3 |
| 17 | rules-4 | done, then reworded after the owner's decision of 2026-12-23: `binaural.hpp` header comment, D-236, proposal §2 item 7, acceptance §2.1 row 7, §6.2 O10 / O18. Values unchanged; the paper was not looked up |
| 18 | livelink-1 design sentence | done: design.md 4.7 |
| 19 | acceptance §3 / §4 | done: §3 table for e609b2f / 7ad4242, §4 real line and reference run |

## Tests that fail without each fix (as run)

- core-3 (`SameValue` → plain bit compare): `livelink_v12_output_test.cpp:1572: FAILED: ... stageAmount -> 80000000, block 0: change_count 3 (before 2), flags 0x0`; `:1576 ... an OutputProfile event was posted` — for all three cells, both directions (9 lines each).
- livelink-1 (old `RampSnapshot`): `core_output_profile_test.cpp:1747: FAILED: changed == 0u  chain 1: 64000 samples of 250 blocks changed after TRANSITIONING cleared (2 blocks after the last switch)`, chain 2 the same (5 blocks), `:1750` level; `livelink_v12_record_test.cpp:1057: FAILED: blocks == 0u  49 of 49 recorded blocks differ (25088 samples)`.
- livelink-3 (`seqOut - seq`): `livelink_v12_output_test.cpp:1681: FAILED: latest(2) == 1u  (lhs: 2, rhs: 1)`; `:1685: FAILED: !c->WaitOutputState(q2, 50, &got)`.
- api-2, `SameDeviceState` reverted: `api_output_device_test.cpp:1326: FAILED: ... DAZ 1, kind change 0, bits 0000000000000001: 0 callbacks (expected 1)`. The `SetOutputLatency` decision reverted: `:1334: FAILED: ... device_latency_seconds bits 0000000000000000, expected 0000000000000001` (both subnormals, with and without a kind change).
- tooling-1 (no range in `BuildFloat`): `output_profile_values_test.cpp:315: FAILED: doc.UndoCount() == steps + 1u  stageAmount 1.0000000000000002 -> 1: 0 steps`, and `:318` (text), `:321` (build error) for all six cases.
- tooling-2 (`if (seq != 0u) lastQuery_ = seq;`): `output_profile_router_test.cpp:1192: FAILED: router.refreshing()  the refresh ended on the answer to a query sent before the command (try 1)` — 5/5 plain and 5/5 under the CI condition; with the line as it is, 10/10 pass under the CI condition.
- platform-4 (the pure functions returning the 979a121 behaviour: start = wantRunning / always, commit always): `os_glue_logic_test.cpp:581: FAILED: ... end: lost 1 want 1 startOk 1 -> start 1 resumed 1`, `... end: lost 0 want 1 startOk 0 -> start 1 resumed 1`, `:590 ... Start(): lost 1 startOk 1 -> start 1 resumed 1`, `:595`–`:599`. This proves the decision; the call sites are only syntax-checked.

(Line numbers are those of the files at the time of the run; the tests are unchanged since.)

## Document sentences added or changed (summary; the diff of the documents commit has every word)

- README 「できないこと」 and 「サラウンドの機器で後方へ配置するには」: the ALSA WAVE-order paragraph (L R C LFE BL BR [SL SR] written unchanged, no channel map read or set; ALSA standard order FL FR RL RR FC LFE [SL SR] for surround51/71, HDA and HDMI, PulseAudio / PipeWire `default`; 6 / 8 channels reach the rear only on a PCM that takes WAVE order, e.g. USB Audio Class, not confirmed; O16 / O17). The unconditional 「自分で `output_channels` を 6 / 8 にして作る」 was removed.
- design.md 4.7: the same channel-order sentence; the old-game list 「の4つ」 (memory: 2 more calls, about 100 KiB at the defaults, D-230; the create-time latency clamp); 「切り替えは、前の切り替えで始まってまだ終わっていないスナップショットのフェードも、今の値からこの切り替えの時間で引き直す」.
- CONTRACTS D-230: 「出力段とランプの分は … 4352 バイト」 plus the whole delta for an earlier-header game with its formula and the measured +103,048 bytes and configuration; right column 「確保が増えること（量は左の欄）」. D-236: the constants' source (04 brief; pinna coefficients appear to be Brown & Duda (1998) as reproduced in a secondary source, 2 of 5 rows compared, original not checked, no Structor review record; the owner decided on 2026-12-23 to keep them with the source stated, O18); 「0 ならバイノーラルの状態のメモリを取らない。ボイスごとの配列のバイノーラルの項目は 0 でも確保する」.
- Proposal §2 item 7 (source, owner decision), §3 item 2 (memory with the number), new §3 item 4 (clamp, the suggested text).
- `binaural.hpp` lines 1–20: "No HRTF set and no code from a library"; the provenance paragraph as in D-236; "no other outside source was consulted".
- Acceptance report: header (commits, dates); §1 surround split and replay paragraph; §2.1 row 7; §2.3 (a)–(d) in 「979a121 から変えた動き（03）」, the `UNVERIFIED(` row with all seven marks, a new apple-2 row (exception to the rule), a new row 「最後の差分全体への反証のあとの直し（2026-12-05）」 listing every fix; §3 and §4 for the final code; §5.1 / §5.2 / §5.3 / §5.4 rows; the count 40; §6.1 Linux bullet and 「確かめていないこと」; §6.2 O10 and O17–O20 (O18: 未確認 for the provenance, with the owner's decision to keep the values); §6.3 items 2, 4, 5; §7.2 the measured whole delta; §7.3 the core-2 sentence.

## Item 10: how the memory was measured

A small game (scratch only, never in the tree) compiled against the 979a121 public headers only: `snd_config_init`, `output_kind = SND_OUTPUT_MANUAL`, `output_channels = 2`, the rest default (struct_size 408, so the shorter layout: mode OFF, binaural 0, downmix 0). Its own `snd_allocator` counts every call and byte of `snd_create`. Linked once to the `sonus` of 979a121 and once to that of fd38495 (the same code as e609b2f; `add_subdirectory` of each tree, gcc 13 Release, LP64, Opus on).

| virtual / real voices | 979a121 | fd38495 | delta |
| --- | --- | --- | --- |
| 1024 / 128 (defaults) | 623 calls, 95,506,428 B | 625 calls, 95,609,476 B | +2 calls, **+103,048 B** |
| 4096 / 512 | 172,889,916 B | 173,275,588 B | +385,672 B |
| 256 / 32 | 76,160,556 B | 76,192,948 B | +32,392 B |

The multiset of (tag, size) differs exactly in: `VoiceSpatialMix` 118,784 → 184,320; `ItemInput` ×2 254,592 → 269,824; `System::Impl` 8,512 → 9,920; `snd_system` 9,024 → 10,112; the new 1,536 (Tables) and 2,816 (DspPool); and one Misc allocation 288 → 488, which is `ManualOutputDevice` (sizeof 288 at 979a121, 488 now, checked with a sizeof program against each tree). So the review's 102,848 B plus 200 B for the MANUAL device object; the review's harness used a different output. All three sizes match 64·V + 224·(R + 8) + 2,496 + 4,352 + 200.

## Item 7: the Apple file

`platform/src/apple/coreaudio_output_device.cpp` was compiled with `-fsyntax-only` by gcc 13 (`-Wall -Wextra -Wshadow`) and clang 18 (the same with `-Werror`), with `-D__APPLE__` and `TARGET_OS_IPHONE` 0 and 1, against stand-in headers I wrote in the scratch directory (`AudioToolbox/AudioToolbox.h`, `CoreAudio/CoreAudio.h`, `TargetConditionals.h`, `os/object.h`, `os/workgroup.h`, `dispatch/dispatch.h`, each including one file of typedefs and declarations for the names the file uses; not copied from Apple's headers, never committed). No error, no warning, both branches (the preprocessed output contains the new calls). Not linked, not run, and the stand-in types are not checked against the real SDK: the acceptance judgement stays 未確認.

## Results

On e609b2f (7ad4242 for asan, tsan and MinGW; the same code):

| configuration | result line |
| --- | --- |
| gcc 13 Debug | `100% tests passed, 0 tests failed out of 358` |
| clang 18 Debug | `100% tests passed, 0 tests failed out of 358` |
| address + undefined | `100% tests passed, 0 tests failed out of 358` |
| thread sanitizer | `100% tests passed, 0 tests failed out of 358` |
| gcc Release | `100% tests passed, 0 tests failed out of 358` |
| tool-core | `100% tests passed, 0 tests failed out of 440` |
| MinGW `sonus_platform sonus` | exit 0, 2 warnings (the known `-Wnon-virtual-dtor` at `wasapi_notification_client.hpp:26`) |
| Praesidium (real) | `{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":2959}` (cause: `header package not installed on inspection host`, the Tela units) |
| Praesidium reference run without the Tela units (086ed37, never pushed; never counted as passed) | status passed, findings 0, 208 checks passed, nativeUnits 208, scope changed; not analysed: `ios_audio_session.mm`, `wasapi_endpoint_info.cpp`, `wasapi_output_device.cpp`, `wasapi_notification_client.cpp`, `macos_devices.cpp`, `macos_device_watch.cpp`, `coreaudio_output_device.cpp` |

Failures on the way, all rerun alone: fd38495 gcc Debug `api_indep_runtime_test` (known list; 5/5 alone pass); fd38495 gcc Release `physics_playback_test` (known; 5/5) and `physics_indep_stall` (**not on the known list**; `indep_stall_test.cpp:361 f.Ok()` = bank load in the setup; 35/35 alone pass; physics unchanged since 979a121; a load failure, cause not known); 1762f09 tool-core `physics_indep_final` (now on the known list; exists at 979a121). The first reference run on fd38495 was `failed` on my dead store (fixed in e609b2f); one reference run made while the suites ran ended `error` with one unit `terminated` (rerun alone: passed).

Repetitions of every test binary I changed (gcc Debug, tool binaries from tool-core; CI condition = `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`):

| binary | alone ×50 | 4 parallel ×20 (80) | CI condition ×50 | thread sanitizer ×10 |
| --- | --- | --- | --- | --- |
| `core_output_profile_test` | 0 failed | 0 | — | 0 |
| `api_output_device_test` | 0 | 0 | — | 0 |
| `livelink_v12_output_test` | 0 | 0 | 0 | 0 |
| `livelink_v12_record_test` | 0 | 0 | 0 | 0 |
| `platform_os_glue_logic_test` | 0 | 0 | — | 0 |
| `tool_output_profile_values_test` | 0 | 0 | — | not built (no tool-core in the tsan configuration) |
| `tool_output_profile_router_test` | 0 | 0 | 0 | not built (same) |

(binaries of e609b2f / 7ad4242.)

## What I did not check

MSVC / clang-cl; the Apple glue against the real SDK; any real device; 32-bit builds; the Tela UI. The CI jobs (started by the orchestrator).

## Things in the documents or the review that were wrong or different

- The memory figure: the review's 102,848 B is right for its harness; with the MANUAL output it is 103,048 B (the device object grew by 200 B). Both are written with their configuration.
- Item 4: the brief says to extend `OutputStateOfASeqNeverIssuedIsTheOldest`; that test runs with the default heartbeat, so a Ping can take q1 + 1; I added a separate test with a long heartbeat instead.
- Item 3: `Refresh` also calls `RampSnapshot`. When a bank goes away (slot → none) the re-timed ramps run without TRANSITIONING, as the outgoing slot already did before this change (pre-existing; not changed).
- Item 1: the optional `p.active = r` in the Refresh path was not done in this round, so after a sign-only write of a zero cell the published `stage_amount` (and `transition_ms`) kept the zero sign of the last real switch until the next one; `latency_offset_seconds` already followed the cell at once (it is read from the refreshed fields). (Corrected 2026-12-23: the earlier sentence said "the published sign" without naming which field; round 2 item 21 adds `p.active = r` — see that section.)

## Item 20: clang 18 Release — the latency offset under FTZ/DAZ (2026-12-23)

Commit 19cd499 (pushed in 11fe712). `core/src/output_profile.cpp` `EffectiveOffset`, changed after package 07 was complete, and a new test in `core/test/core_output_profile_test.cpp`.

**Promise (D-231, `types.h` `latency_offset_seconds`).** With policy DEVICE the player's bits pass through; with DEVICE_PLUS_OFFSET and OFFSET_ONLY the value is profile offset + player offset. The documents did not say what the sum is for subnormals or signed zeros. I chose: the IEEE double sum of the row's float value and the player's double, the round-to-nearest sum as computed without FTZ/DAZ (the result every compiler gives in the default floating-point environment, and the one "[-1, 1] passes bit for bit" already implies for DEVICE), and wrote that sentence into D-231. What was verified is the FTZ / DAZ state, the compiler and the optimisation level; a thread that renders with another rounding mode is not covered and was not tested (round 2 item 35 made D-231 say so).

**Fix.** A player offset that is ±0 or subnormal never goes through floating-point arithmetic: DEVICE returns its bits; a nonzero profile x returns x (x + tiny rounds to x exactly, since x is a float value, |x| ≥ 2^-149, so a double subnormal is far below half an ulp of x; x + ±0 = x); a zero profile returns the player's bits, and two zeros give -0 only when both are -0 (selected on the bits). For a normal player the remaining `profile + player` does not depend on FTZ/DAZ: no input is subnormal (the profile float is converted to double from its bits, so a float subnormal — a normal double — is not read as 0 by a DAZ conversion), and the exact sum is 0, the player itself (profile ±0) or at least 2^-202 in magnitude, never a subnormal result (the bound as the code comment says; corrected 2026-12-24 from "0 or at least 2^-201"). There, clang's folding of `DEVICE ? player : profile + player` into `(DEVICE ? -0.0 : profile) + player` is harmless, so nothing relies on the optimiser keeping a branch.

**Proof (clang 18 Release, `-O3`).** On 7ad4242 (before), alone: `indep_core_output_profile_test.cpp:1351: FAILED: s.latency_offset_seconds == x  (lhs: 0, rhs: 4.94065646e-324)` (and :1352); `core_output_profile_test.cpp:960` (2 lines); `api_indep_output_profile_test` `indep_output_profile_test.cpp:494` (2); `livelink_v12_record_test.cpp:1076` (2; :1017 / :1032 in the orchestrator's tree before my added test shifted the lines). After the fix all four pass. New directed test `CoreOutputProfile.LatencyOffsetSumDoesNotDependOnDaz` (3 policies × 7 profile floats × 8 player doubles, expected = the double sum computed on the test thread with DAZ off, checked): without the fix it fails 46 cases in clang Release (e.g. `policy 1, profile 00000000, player 0000000000000001: offset 0000000000000000, expected 0000000000000001` — DEVICE, the clang fold) and 32 cases in gcc Debug (`policy 2, profile 00000000, player 0000000000000001: offset 0000000000000000, expected 0000000000000001` — the sum path: DAZ read a subnormal player, or a subnormal float profile, as 0 on every compiler). So the defect was not only clang's: with DEVICE_PLUS_OFFSET / OFFSET_ONLY and a zero (or subnormal float) profile, a subnormal player offset was published as 0 by gcc too; no existing test covered that case.

**The fifth binary is something else.** `livelink_indep_v12_record_test` (`IndepV12Record.ApplyRecordedOutputConfigTouchesOnlyItsFields`, `:313` / `:327`) fails in clang Release before and after the fix: it `memcmp`s whole `snd_config` copies whose padding (21 bytes that `snd_config_init` leaves unset: 108–111, 172–175, 188–191, 260–263, 292–295, 402) comes from the by-value return of `lltest::Config()`; the product writes only the four fields. An independent test, not mine to change (the orchestrator gave it to the tester's brief).

**Same shape elsewhere (checked by reading the task's diff in `core/src`, `api/compose`, `livelink/src`, `platform/src/common|linux`).** Bits must pass on one path and floating point runs on another, on a thread with FTZ/DAZ or a caller's thread:
- `core/src/output_profile.cpp`: `SameValue`, `SameFields` (integer only); `RampSnapshot` (`cur == target` with weights 0 / 1 and ramp values in [0, 1]: a decision only, the stored ramp is the value it already had; not a pass-through); `TransitionFrames` (seconds of normal values clamped to [shortFade, 10]; a subnormal authored time is "not authored" by the bit test of `TransitionSeconds`); `OutputTimingLatency` (`(policy != OFFSET_ONLY ? dev : 0.0) + offset`, owner thread, documented as computed in the owner's floating-point mode, `snd_timing` only — not a bit promise; not changed); `ApplyOutputProfileVariant` latency check (`x < -1.0 || x > 1.0`: a subnormal compares as 0 under DAZ, which is in range either way, the same decision); `InitOutputProfile` (bit test).
- `core/src/output_profile_select.cpp`: `Clamp` (subnormals decided on the bits first; the remaining compares on normals), `BelowZero` (bits).
- `api/compose/device_info.cpp`: `NotNegative`, `LatencyUsable`, `SameLatency` (bits); `timing_latency_seconds` of `snd_get_output_profile_state` (`dev + offset` on the querying thread: documented as the querying thread's mode, the review accepted it; not changed).
- `livelink/src`: the recorded offset and `LatencyOffsetOf` / the command check are bits; `ApplyRecordedOutputConfig` copies bits.
- `buildtool` / `tool` (`OutsideRange`, `ToFloat`, `BuildFloat`): bits for subnormals, integer rounding.
No other place found where a value promised bit for bit goes through an add.

**Results on 19cd499 (11fe712 for the runs after the push).**

| configuration | result line |
| --- | --- |
| gcc 13 Debug | `100% tests passed, 0 tests failed out of 358` |
| tool-core (gcc) | `100% tests passed, 0 tests failed out of 440` |
| clang 18 Release (-O3) | `99% tests passed, 1 tests failed out of 358` — only `livelink_indep_v12_record_test` (the padding test above) |
| clang 18 Debug | `100% tests passed, 0 tests failed out of 358` |
| gcc Release | `99% tests passed, 1 tests failed out of 358` — `livelink_indep_s7_live_test` (known list; 5/5 alone pass) |
| tool-core (clang 18) | `99% tests passed, 1 tests failed out of 440` — `api_indep_runtime_test` (known list; 5/5 alone pass) |
| address + undefined | `100% tests passed, 0 tests failed out of 358` |
| thread sanitizer | `99% tests passed, 2 tests failed out of 358` — `dsp_test_scalar` and `bank_struct_fuzz_test`, both Timeout (part of the run overlapped the duplicate run described below); rerun alone under ctest: both passed (615.7 s and 542.0 s). Neither binary touches the code of item 20 |
| MinGW | exit 0 (an incremental rebuild of the changed files; it printed no warning; the two known `-Wnon-virtual-dtor` warnings come from files item 20 did not touch) |
| Praesidium (real) | `{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":2209}` (Tela) |
| Praesidium reference (f9ef3ad, never pushed) | passed, findings 0, 208 checks, nativeUnits 208, the same 7 not analysed |

Earlier clang 18 Release run of the fix in a side worktree (f35c486, same code, while asan ran beside it): `core_g1_scene_test` failed once at `core_g1_scene_test.cpp:98: FAILED: us < budget * 0.30` (a CPU budget check; 5/5 alone pass).

Repetitions of `core_output_profile_test` (the only binary item 20 changed): gcc Debug 50 alone 0 failed, 4 parallel × 20 (80) 0 failed; clang 18 Release 20 alone 0 failed; thread sanitizer ×10 0 failed.

Note on the runs: by mistake a second copy of my verification script ran asan, tsan and clang tool-core on the same build directories at the same time as the runs above (I believed it stopped). Its own results (asan: `bank_struct_fuzz_test` timeout; tsan: `dsp_test_scalar` timeout) were made at twice the load and are not counted; the table holds the runs listed, and the timeouts were rerun alone (below).

## Round 2: `prompts/b-fixer-FINAL-2.md`, items 21–35 (2026-12-23)

### Commits

- 693469d — code and tests of items 21–24 (pushed in 4cef9e6).
- 8924e04 — documents and comments of items 25–31 and 35, the item 32 rows of acceptance §2.3, the corrections in this report (line 115, the rounding sentence of item 20).
- dff1aa8 — test only: the padding audit (below) found one test of this task that compares whole `snd_config` copies made by value; it now zeroes and copies with `memcpy`.
- 01baf38 — comment only: `JsonSameMeaning` in `tool/include/snd/tool/document.hpp` (item 23).
- the documents commit after the final verification — acceptance §3 / §4 at the final head, this section's results.

"Changed after package NN was complete": item 21 in `core/src/output_profile.cpp` (after 07); item 22 in `livelink/src/client.cpp` and `livelink/include/snd/livelink/client.hpp` (comment) (after 10); item 23 in `tool/src/document.cpp` (after 11); item 24 in `tool/ui/src/output_profiles_view.cpp` (after 11). No frozen-header line changed. One existing test changed (dff1aa8): `LivelinkV12Record.OutputFollowsBeginWithTheConfig` in `livelink_v12_record_test.cpp`. Before: `const snd_config untouched = host;` and `snd_config back = host;` (by-value copies, padding bytes undefined), then `memcmp`. After: `host` zeroed with `memset` before `snd_config_init`, `untouched` and `back` copied with `memcpy`; the `memcmp` and every check line unchanged. Reason: the same padding hazard that failed the independent test in clang 18 Release; it had not failed here (the orchestrator accepted it, `STATUS.md` section 5). All other test changes of this round are additions.

### Items

| # | Item | Status |
| --- | --- | --- |
| 21 | core-1 sign-only write | done: `p.active = r;` before `Refresh(im, offset);` in the last classification branch; -0 not normalised. Tests `CoreOutputProfile.SignOnlyStageAmountWriteIsPublished` (both directions: `change_count`, TRANSITIONING and the events unchanged, the published `stage_amount` has the cell's bits), `LivelinkV12Record.SignOnlyCellWriteBeforeAMidRunRecordingReplaysTheSameState` (`StateDifferences(...) == 0`, both directions). Report line 115 corrected |
| 22 | livelink-tool-2 seq not issued at arrival | done: the client keeps `wrapped` (set when `seqOut` wraps to 0) and, with the stored state, `outputStateIssued` (`seq != 0 && (wrapped \|\| seq < seqOut)` at arrival). A stored state that was not issued is replaced by any issued one whatever the ages, and never satisfies `WaitOutputState`; `LatestOutputState` still returns it. Test `LivelinkV12Compat.StateOfASeqNotIssuedAtArrivalNeverAnswersAQuery` (cases a, b, c; long heartbeat and timeout). Wording "not issued when the state arrives" in `livelink-protocol.md` §9.3, `client.hpp`, `client.cpp`; the limit of the verifier's run 7 (a state with the seq of an issued non-query frame replaces the answer to an earlier query) written as one sentence in §9.3, code not changed for it. The wrap clause (after the first wrap of `seqOut` every non-zero seq counts as issued) and the clauses "kept only while nothing is stored" and "seq 0 is never issued" were not pinned by that test (the third review found each removable with every test green); item 43 adds a test for each, the wrap through the test-only `Client::SetNextSeqForTesting` (see the items 42–48 section) |
| 23 | livelink-tool-3 the same meaning under DAZ | done: `JsonSameMeaning` compares `std::bit_cast<std::uint64_t>` of the two doubles. Tests: the DAZ pass (MXCSR 0x0040 and 0x8040) in `MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame`, and `NumbersOfTheSameMeaningAreDecidedOnTheBits`. The sentence the verifier names (`output_profile_editor.hpp:14–15`, "whatever the thread's FTZ / DAZ state") holds after the fix (the new DAZ pass covers it); not changed. The comment of `JsonSameMeaning` in `tool/include/snd/tool/document.hpp` said "by value"; it now says "by the bits" |
| 24 | livelink-tool-1 the namespace alias | done: `namespace chk = ::snd::bank_format::check::detail;`. Scratch syntax-only compile of every `tool/ui/src/*.cpp` and `tool/ui/**/*.hpp` (below). Exception to the test rule written in acceptance §2.3 next to apple-2 |
| 25 | the bound in the `EffectiveOffset` comment | done: 2^-202 |
| 26 | the interruption rule text | done: `coreaudio_output_device.hpp`, `audio_driver.hpp` (RESUMED; a device lost at that moment plays again only after its next CHANGED) |
| 27 | acceptance §2.3 (d), §5.3 row | done (the app does not want the unit running) |
| 28 | the HDMI wording | done at the six places, and the rear-reach sentence in README and design |
| 29 | latency wording | done: proposal §3 item 4, acceptance §6.3 item 4, design (two places) |
| 30 | `binaural.hpp` constants heading | done, and the sentence on the head-shadow numbers 1.05 / 0.95 / 1.2 |
| 31 | §6.3 item 5 | done: 「（macOS・iOS）」 |
| 32 | acceptance report at the final code | done: §2.3 rows (items 20–24, the item 24 exception), §3 (a real clang 18 Release row, every configuration at the final head with its hash, the header), §4 (Praesidium at the final head), the recounted 「ファイル」「本」 |
| 33 | this report | done: the item 20 section (above) and this section |
| 34 | `core_binaural_load_test` under load | not reproduced in 300 runs; nothing changed (below) |
| 35 | D-231 wording | done: 「スレッドの FTZ / DAZ の状態」, the round-to-nearest sum, other rounding modes not covered; the same in this report. (Corrected 2026-12-24: this row said "the same in the acceptance report"; the acceptance report has no sentence on the sum or the rounding, so nothing changed there.) |

### Tests that fail without each fix (as run, gcc 13 Debug unless said)

- item 21 (no `p.active = r`): `core_output_profile_test.cpp:1878: FAILED: ... 00000000 -> 80000000, block 0: stage_amount bits 00000000`; `livelink_v12_record_test.cpp:1092 (`:1100` at the final head): FAILED: ... 00000000 -> 80000000: 49 of 49 blocks of state differ` — both directions.
- item 22 (the handler and `WaitOutputState` as at 4cef9e6's parent): `livelink_v12_output_test.cpp:1756: FAILED: !r.c->WaitOutputState(q1, 50, &got)  (a) the early state answered q1`; `:1777: FAILED: r.Latest(2, &replySeq) == 2u (lhs 1)`; `:1778: FAILED: replySeq == q1 (lhs 4, rhs 2)`; `:1781`; `:1797 (c) the state of the handshake answered q1`. (At the final head these lines are 4 higher: item 47 added one line before each of four earlier tests; e.g. `:1760`, `:1801`.)
- item 23 (`x == y && signbit(x) == signbit(y)`, the old compare): `output_profile_values_test.cpp:358: FAILED: ... MXCSR 0040, stageAmount -1e-320 -> -0: 0 steps` (and `:361`, and `transitionMs`, and MXCSR 8040); `:376: FAILED: !JsonSameMeaning(a, b)  MXCSR 0040: two subnormals the same`; `:377 a subnormal and 0 the same`.
- item 24: no test in the tree can fail (no configuration here or in CI compiles a Tela unit). Scratch compile (`-fsyntax-only -fmax-errors=0`, the tool core's include flags, empty stand-in headers for `<tela/...>` written in the scratch directory, never committed, nothing copied from Tela). Before: clang 18 `output_profiles_view.cpp:189:43` and `:190:42` `no member named 'kMaxLatencyOffsetMs' in namespace 'snd::bank_format::check'`, `:223:42` `'kMaxTransitionMs'`; gcc 13 the same three lines, `is not a member of 'chk'; did you mean 'snd::bank_format::check::detail::…'`. After: none of these. The other diagnostics all name Tela types or come from the stand-ins (`safe_drawing.hpp:41:63` / `:42:61` excess elements in a `tela::Stroke` initialiser, `app.cpp:23:7` the `PointerRouter` constructor of the Tela base, `safe_drawing.cpp:57` / `:67` Tela types); each of them names a Tela type or the Tela base class, so it cannot be written in a snippet with only Tela-free headers; they are 未確認 (they depend on the real Tela declarations, which are not on this host). The Tela tab stays 「書いたがビルドしていない」 / 未確認.

### Item 34: `core_binaural_load_test` under load

Reproduction: a scratch copy of the test (never committed) that prints, per limit, the worst kernel count, the number of blocks with held voices and the most voices held, and, when `worst > limit`, a ±8-block window of `voicesBinaural`, `voicesFull`, `heldVoices`, the voice limit, the kernel cap and the kernel peak. gcc 13 Debug, `--filter Real128VoicesWithBinaural`, 4 copies at once, with 4 busy loops (one per core) and 2 loops of `-j` builds running the whole time (4-core machine). 75 rounds × 4 = **300 runs, 0 failed**; `worst == limit` in every run for every limit (16 / 32 / 64 / 128), never above.

Held voices were common in every run, also before the load: unloaded, 192 / 225 / 112 / 218 blocks with held voices (limits 16 / 32 / 64 / 128), at most 32 held; under load, e.g. 101 / 148 / 255 / 215 blocks, at most 16–32 held; the wall p99 was 13–29 ms (the 128-binaural case up to 36 ms max). So held voices alone do not take the kernel count above the limit here, and case (b) is not shown by numbers. The brief's rule applies: not reproduced in 300 runs under load, the check was not changed. The one failure at 41765be stays unexplained (未確認).

### Padding audit

The tests this task added or changed that `memcmp` a struct: the compared types are `snd_output_profile_state`, `snd_binaural_info`, `snd_output_device_info`, `snd::TimedRamp`, `snd::cmd::ApplySnapshot`, `snd::dsp::BinauralParams` / `BinauralEar`, float arrays, and `snd_config`. clang 18 `-Wpadded` on the headers: only `snd_config` (and its members `snd_memory_config`, `snd_jobs_config`, `snd_dev_reserve_config`) has padding. Places that compare `snd_config` bytes:
- `livelink/test/livelink_v12_record_test.cpp` (`LivelinkV12Record.OutputFollowsBeginWithTheConfig`, the "copies exactly the four values" lines): by-value copies `const snd_config untouched = host;` and `snd_config back = host;` — fixed in dff1aa8 (zero, then `memcpy`). It had not failed in any configuration here.
- independent tests (not mine, listed only): `livelink/test/indep_v12_record_test.cpp` (`ApplyRecordedOutputConfigTouchesOnlyItsFields`, fixed by the tester); `api/test/indep_config13_test.cpp:234` compares only the tail after `end`, which the test itself checks has no padding — no problem found.

### Results at the final head

The final head is 011c3aa (my commits up to 630c384 merged with the orchestrator's and the tester's commits, among them b47f28d, the tester's tests of round 2, and bafb14f / a0ce7af, test and build changes for the clang sanitizers). Each configuration run once.

| configuration | commit | result line |
| --- | --- | --- |
| gcc 13 Debug | 011c3aa | `100% tests passed, 0 tests failed out of 362` |
| clang 18 Debug | 011c3aa | `100% tests passed, 0 tests failed out of 362` |
| clang 18 Release (-O3) | 011c3aa | `100% tests passed, 0 tests failed out of 362` |
| gcc Release | 011c3aa | `100% tests passed, 0 tests failed out of 362` |
| address + undefined | 011c3aa | `100% tests passed, 0 tests failed out of 362` |
| thread sanitizer | 011c3aa | `100% tests passed, 0 tests failed out of 362` |
| tool-core (gcc) | 011c3aa | `99% tests passed, 1 tests failed out of 445` — `physics_indep_recheck` (`IndepRecheck.NoEmitterLeakOverALongRun`, `physics/test/indep_recheck_test.cpp:274: FAILED: f.loaded`; the known list names this test, but with another line (`:113`); this line (`:274`) was seen for the first time on 2026-12-24; physics not changed by this task); alone 20/20, CI condition 20/20, ctest 1/1 passed |
| tool-core (clang 18) | 011c3aa | `100% tests passed, 0 tests failed out of 445` |
| MinGW | 011c3aa | exit 0 (incremental; no warning printed) |
| Praesidium (real, clean worktree of 011c3aa) | 011c3aa | `{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":2488}` (Tela) |
| Praesidium reference (36cdf1f, never pushed; not counted as passed) | 011c3aa code | passed, findings 0, 218 checks passed, nativeUnits 218, the same 7 not analysed, durationMs 962473 |

Before the merge, at 01baf38 (gcc / clang configurations at faa477e, which differs only by a comment line of a tool header): all eight configurations 100 % (362 / 445), MinGW exit 0, Praesidium real `error` (durationMs 2473), reference 8e358b2 passed with 214 checks.

Repetitions (binaries of 01baf38, nothing else running; the product code and my tests are the same at 011c3aa):

| binary | 50 alone | 4 parallel × 20 | CI condition × 50 | thread sanitizer × 10 |
| --- | --- | --- | --- | --- |
| `core_output_profile_test` | 0 | 0 | — | 0 |
| `api_output_device_test` | 0 | 0 | — | 0 |
| `livelink_v12_output_test` | 0 | 0 | 0 | 0 |
| `livelink_v12_record_test` | 0 | 0 | 0 | 0 |
| `platform_os_glue_logic_test` | 0 | 0 | — | 0 |
| `tool_output_profile_values_test` | 0 | 0 | — | not built (no tool-core in the tsan configuration) |
| `tool_output_profile_router_test` | 0 | 0 | 0 | not built (same) |

Counts at 011c3aa: `git diff --name-only 979a121` 334 files, 190 added, all under a `spec/domains/*.domain.json` `pathPattern`; frozen headers: 10 lines removed or changed since 979a121 (unchanged); `praesidium.json` 206 units, no duplicate, none missing.

### Not checked

MSVC / clang-cl; the Apple glue against the real SDK; any real device; 32-bit builds; the Tela UI (beyond the scratch syntax check of item 24); a rendering thread with a directed rounding mode; the CI jobs (started by the orchestrator).

## Round 2, added on 2026-12-24: items 36–41

### Commits

- c5f3596 — item 36: `tool/test/output_profile_editor_test.cpp` split in four, `tool/test/CMakeLists.txt` and `praesidium.json` (one unit per new file) in the same commit.
- 1b99051 — items 37–41: comments and documents only (`binaural.hpp`, `coreaudio_output_device.hpp`, `sonus.h`, `types.h`, D-236, the proposal §2.7, the acceptance report).
- 8ce9dc1 — merge with the orchestrator's ba7fb78 (`STATUS.md` only). The verification below is at 8ce9dc1.

### Item 36: the analyzer pass per file

Measured with the pass Praesidium runs: the last pass of `nativeInvocation` (`native.mjs`, Revisor 89ebdab) built from the file's unit in `praesidium.json`, started by a small scratch script (never committed), one file at a time, nothing else running on this 4-core host. This host is faster than the orchestrator's: the old file took 99.3 s here and 140 s there, so I aimed at no more than about 40 s here.

| file | before | after |
| --- | --- | --- |
| `tool/test/output_profile_editor_test.cpp` (13 tests) | 99.3 s | 11.0 s (4 tests: the document kind, the editor model) |
| `tool/test/output_profile_resolve_test.cpp` (new) | — | 13.0 s (4 tests: Resolve / Matrix / Diagnostics, the member table and live rules) |
| `tool/test/output_profile_live_test.cpp` (new) | — | 10.4 s (4 tests: live edits against the 1.2 game) |
| `tool/test/output_profile_live_columns_test.cpp` (new) | — | 8.2 s (1 test: every OPRF column of a hand-made bank against core's edit rule) |
| `tool/test/output_profile_values_test.cpp` | 15.0 s | unchanged |
| `tool/test/output_profile_router_test.cpp` | 19.7 s | unchanged |

Why four files: a first split in three put `EveryOprfColumnOfAHandMadeBankMirrorsCoresEditRule` in the live file, which took 48.4 s. Alone that test takes 6.8 s; after `LiveEditsReachTheGame…` 8.8 s, after `TiesAcrossBanks…` 8.7 s, before `LiveSyncSaysWhichRevision…` 8.5 s, but followed by `LiveSyncSaysWhichRevision…` 43.5 s, and appended to the resolve file 50.2 s. I did not find the cause (the analyzer's cost depends on which functions share the unit, not on their sum). The test got its own file, so the result does not depend on that.

Proof that the tests moved as they were: the sorted `--list` of the old binary (13 names) equals the sorted union of the four new binaries' lists (`diff` empty); `SND_TEST` 13 and `SND_CHECK*` / `SND_REQUIRE*` lines 223, before and after; each test's text from `SND_TEST(` to its closing `}` is byte for byte the same (scripted compare). The shared rig stays in `tool/test_fixtures/output_profile_rig.hpp`; the one local helper (`Keys`) is used only by the first file and stays there. The file comments name the new files.

The other units of `tool/test` and the large test files this task added (more than 700 lines), same measurement. Nothing is above 80 s; the slowest: `core/test/indep_core_output_profile_test.cpp` 52.2 s, `api/test/indep_output_profile_test.cpp` 41.5 s, `tool/test/indep_output_profile_editor_test.cpp` 40.6 s, `tool/test/indep_output_profile_live_test.cpp` 35.7 s, `livelink/test/livelink_v12_output_test.cpp` 34.8 s, `core/test/indep_core_binaural_test.cpp` 29.3 s, `core/test/core_output_profile_test.cpp` 28.2 s, `bank/test/indep_oprf_test.cpp` 26.5 s, `buildtool/test/output_profile_build_test.cpp` 26.4 s, `buildtool/test/indep_output_profile_test.cpp` 24.2 s, `livelink/test/livelink_v12_record_test.cpp` 23.8 s, `tool/test/indep_output_profile_fixes_test.cpp` 22.7 s, `livelink/test/indep_s7_live_test.cpp` 21.7 s; all the others below 20 s. Times 1.4 (the ratio of the two machines for the old file), the first one is about 73 s on the orchestrator's machine: under the 120 s limit but above half of it. It is an independent test (not mine to split); I list it for the orchestrator. `tool/test/ui_buses_screen_test.cpp` (a Tela unit) cannot be measured here.

### Items 37–41

- 37 (D2): D-236, the proposal §2.7, `binaural.hpp` and the acceptance report (§2.1 row 7, a new O22 row in §6.2) now say: the other constants are Sonus's values, except the three numbers of the head-shadow form (`kShadowAlphaBase` / `kShadowAlphaDepth` / `kShadowAlphaFreq` = 1.05 / 0.95 / 1.2), which are those of the published form as secondary sources describe it (the paper not checked, no Structor review record); the owner decided on 2026-12-24 to treat them like O18 (O22). Nothing outside the tree was looked at.
- 38 (D3): 「no other outside source was consulted」 is now "the task's records name no other outside source (not checked independently)", the same in D-236, the proposal §2.7 and the acceptance report.
- 39 (D4): D-236's right column no longer says 「Structor を通すものも無い」: no HRTF data and no third-party code, so the dependency table and D-56 are unchanged; the coefficients that appear to be published values have no Structor review record and the owner decided to keep them (O18; the head-shadow numbers O22). The proposal §2.7 says 「Structor で持ち込んだものは無い」 instead of 「Structor は通していない」 for the same reason; §2.8 (Lorica) did not claim anything about Structor and is unchanged.
- 40 (D5): with a session Sonus manages, both iOS call sites (`coreaudio_output_device.cpp:324`, `Start()` while interrupted, and `:438`, the end of the interruption) return first when `session_.Reactivate()` fails: nothing posted, still SUSPENDED (`Start()` false). Said in §2.3 (d), the §5.3 row and the comment of `coreaudio_output_device.hpp`. The §2.3 sentence 「どれにも、直しが無いと落ちるテストがある」 now says that for platform-4 this holds for the decision functions, and the two call sites are compiled by nothing here and were only read (未確認).
- 41 (D6): `sonus.h` (`snd_set_output_latency_offset`) and `types.h` (`latency_offset_seconds`) now follow D-231: the player's value exactly under DEVICE, the round-to-nearest double sum with the profile's offset under the other policies. Changed lines of `contract/`: `contract/public/include/snd/sonus.h` lines 170–172 (the comment; lines 170–171 came from 6ff5b76 of this task, none existed at 979a121) and `contract/public/include/snd/types.h` lines 601–602 (the comment of a 1.3 field from 6ff5b76). The C++ wrapper (`sonus.hpp`, `SetOutputLatencyOffset`) has no comment; nothing to change. Frozen-header lines removed or changed since 979a121: still 10.

### Results at 8ce9dc1 (run once each; nothing else running during Praesidium)

| configuration | result line |
| --- | --- |
| gcc 13 Debug | `100% tests passed, 0 tests failed out of 362` |
| tool-core (gcc) | `99% tests passed, 1 tests failed out of 448` — `dsp_indep_s7d_test` (`dsp/test/indep_convolution_test.cpp:1253`, `middle.slot == a.slot + 1u && end.slot == middle.slot + 1u`; on the known list; convolution not changed by this task); alone 20/20 and ctest 1/1 passed |
| tool-core (clang 18) | `100% tests passed, 0 tests failed out of 448` |
| Praesidium (real, clean worktree of 8ce9dc1) | `{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":3048}` (Tela; it stops before analysis, so no `terminated` and no `native.configuration-required`) |
| Praesidium reference (c782d37, never pushed; not counted as passed) | passed, findings 0, 221 checks all passed (the four new units and the other two output-profile test units included; no `terminated`, no `native.configuration-required`), nativeUnits 221, the same 7 not analysed, durationMs 1024996 |

The other configurations (clang 18 Debug and Release, gcc Release, asan, tsan, MinGW) were not rerun at 8ce9dc1: their last results are those at 011c3aa above (all 100 %, MinGW exit 0); between 011c3aa and 8ce9dc1 only comments, documents and the tool tests (built only by tool-core) changed. Counts at 8ce9dc1: 339 files changed since 979a121, 195 added (all under a domain `pathPattern`), frozen-header lines removed or changed 10, `praesidium.json` 209 units (no duplicate, none missing); registered tests 363 (tool-core 452).


## Round 2, added on 2026-12-24: items 42–48 (from the third narrow review)

### Commits

- d73c3b7 — item 42 (`tool/src/document.cpp` `JsonSameMeaning`, changed after package 11 was complete; tests in `output_profile_values_test.cpp` and `patch_editor_test.cpp`; comments in `document.cpp`, `document.hpp`, `output_profile_editor.hpp`).
- 7e52998 — item 43 (the test-only `Client::SetNextSeqForTesting` in `livelink/include/snd/livelink/client.hpp` / `livelink/src/client.cpp`; tests in `livelink_v12_output_test.cpp`; the sentence in `livelink-protocol.md` §9.3 and `client.hpp`).
- 7685864 — item 47 (`ClientGuard` in `livelink_v12_common.hpp`, used in six places).
- 1ca4884 — items 44, 45 and most of 46 (comments and documents).
- 29c9bbd — item 48's table and this section; the acceptance report's head and Praesidium paragraph (the rest of item 46) are item 53, done at the head the orchestrator names.

### Item 42: `JsonSameMeaning` reads numbers the way the build does

Before: both texts read with `strtod`; a literal that underflows a double (`1e-400`, `-1e-400`, `2e-324`, `-2e-324`) read as the zero of its sign, while the build (`json::Value::AsDouble`: `from_chars`, finite) refuses it. So `SetStage` / `SetLatency` / `SetTransitionMs` given that zero returned true, wrote nothing, and the document still did not build. After: identical texts are the same; if either text is refused by `AsDouble`, not the same; otherwise compare the doubles' bits (the reviewer's form). The same holds for every caller: the curve points of `PatchEditor::SetCurve` (D-177b), `ProjectDocument::Modify` (an edit that writes a refused literal over a value that only looks equal is now a change; before it was dropped as "no change" — that is why the patch test starts its point at 0.5) and `SetNumber`.

Tests (they fail without the fix; each was run with the old line put back):
- `OutputProfileEditor.MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame`: for each of the three float members, `1e-400` and `2e-324` set to `+0.0f`, `-1e-400` and `-2e-324` set to `-0.0f` (signs matched, so the case is a real test of the fix), with MXCSR 0x0000, 0x0040, 0x8040: one undo step, the zero's text, a document that builds. Without the fix: 120 failed lines, e.g. `output_profile_values_test.cpp:395: FAILED: doc.UndoCount() == steps + 1u  MXCSR 0000, latencyOffsetMs -1e-400 -> -0: 0 steps`.
- `OutputProfileEditor.NumbersOfTheSameMeaningAreDecidedOnTheBits`: `1e-400` is not the same as `0`, `-1e-400` not as `-0`, `1e400` not as `2e400`; two identical texts are, in the three CSR states.
- `PatchEditor.ACurvePointTheBuildRefusesIsRewrittenWhenTheSameCurveIsSet`: a curve point `1e-400` (the build refuses it: `AsDouble` false), then `SetCurve` with that point at 0: one undo step, the point written `0`. Behaviour before: the setter returned true and wrote nothing (`patch_editor_test.cpp:230: FAILED: doc.UndoCount() == steps + 1u  0 steps`, `:233`, `:234`); after: rewritten.

`strtod` after the fix: `JsonSameMeaning` no longer uses it. It remains in `FormatNumber` (`document.cpp`: the shortest text whose `strtod` gives the same bits back — writing, decided on the bits), in `NumberFor` (`output_profile_editor.cpp`: only normal floats reach it), in `OutOfBank` (`document.cpp`, from 979a121: non-finite or beyond the largest float) and in `recording_report.cpp` (not output profiles). The reviewer's unchecked sentence "`JsonSameMeaning`'s 'whatever the thread's FTZ / DAZ state' is shown on glibc only (it rests on `strtod` …)" becomes: "shown by the DAZ / FTZ tests with gcc 13's libstdc++ `from_chars` (both compilers here use libstdc++); other standard libraries not checked" — the same words are now in `output_profile_editor.hpp`.

### Item 43: the clauses of item 22 that no test pinned

The test-only `Client::SetNextSeqForTesting(next)` writes the client's next seq under the client's mutex and nothing else (0 is skipped by `NextSeq` as always); the tool does not call it (`grep` finds it only in `client.hpp`, `client.cpp` and the test); a client that does not call it behaves as before. Tests in `livelink_v12_output_test.cpp` (long heartbeat and timeout, as in item 22), each clause removed alone:

| clause removed | test that fails (line at the run) |
| --- | --- |
| `issued &&` in the `OutputState` handler | `StatesOfSeqsNotIssuedAndOfSeqZeroAreTheOldest` (a): `:1820: FAILED: r.Latest(2, &replySeq) == 1u  (a) a second state of a seq not issued replaced the first`, `:1821`; also (b) `:1831`, `:1832` |
| `seq != 0u &&` in `Issued` | (b): `:1831: FAILED: … (b) a state of seq 0 replaced a stored one`, `:1832`, `:1846 … (b) a second state of seq 0 replaced the first` |
| `wrapped ||` in `Issued` | `OutputStateOrderAcrossTheWrapOfTheSeq` (c1): `:1880: FAILED: r.c->WaitOutputState(q1, 2000, &got)  (c1) the answer to the query issued before the wrap did not answer it`, `:1881` |
| `AgeOf` back to `seqOut - seq` | (c2): `:1890: FAILED: r.Latest(3, &replySeq) == 2u  (c2) the state of the next seq replaced the real answer`, `:1891`, `:1893` |

(c3): after `0xFFFFFFFF` the next frame takes seq 1, and the game receives the frames with those seqs. What the documents say about the seq across a second handshake: nothing (`livelink-protocol.md` says only "送信側の通し番号"; `client.hpp` says senders return "seq or 0"); so I added no test that `wrapped` stays set over a second handshake (the code never resets `seqOut` or `wrapped`). (d): the sentence "seq is 32 bits; once this client has issued all 2^32 − 1 non-zero seqs, every non-zero seq has been issued and the distinction no longer applies" is in §9.3 and in `client.hpp`.

### Item 44: `Resume()` in `audio_driver.hpp`

Now: when the suspension ends the device posts RESUMED, unless it ends in the loss of the device: then LOST and no RESUMED, playing again after its next CHANGED (ALSA: `-ESTRPIPE` posts SUSPENDED; when `snd_pcm_resume` and `snd_pcm_prepare` both fail, LOST — `alsa_output_device.cpp:246–267`, read); iOS posts RESUMED also while the device is lost and plays again only after its next CHANGED. Comment only; `api/compose` not changed.

### Item 45: head radius and speed of sound

`binaural.hpp`, D-236, the proposal §2.7 and the acceptance report (§2.1 row 7): `kHeadRadiusM` (0.0875 m) and `kBinauralSoundSpeed` (343 m/s) are commonly used textbook figures (the head radius is the average the public head models use), not values Sonus chose; the pole `2c / a` and the Woodworth ITD are the public models' forms; no paper was read; the task's records name no other outside source. `git diff -- dsp` of this item: comments only.

### Item 46: documents

- docs-rules-1: not yet done at 1ca4884. (Corrected later: this line said the acceptance report's header and Praesidium paragraph already named the heads; at 249f7ea both places still had 「そのあとのコミットは文書だけ」 (header line 5, the Praesidium paragraph). The correction is item 53, made at the head the orchestrator names; the commits after the results that are not documents are named there.)
- docs-rules-4: the item 20 section now says "0, the player itself (profile ±0) or at least 2^-202", as the code comment does. Item 35's row said "the same in the acceptance report": the acceptance report has no sentence on the sum or its rounding, so nothing changed there; the row now says so.
- docs-rules-3: the round 2 commits paragraph now says "one existing test changed (dff1aa8)" with before / after / reason.
- `livelink_v12_record_test.cpp:1092` is `:1100` at the final head (noted next to the line); the item 22 row names the wrap clause and the tests of item 43; the `physics_indep_recheck` line says that the list names the test with another line (`:113`) and that `:274` was first seen on 2026-12-24.

### Item 47: the client outlives its fixture after a failed `SND_REQUIRE`

`ClientGuard` (in `livelink_v12_common.hpp`) destroys the client on every way out of the scope; declared after the fixture / link (and after a `RawGame` declared right after the client), so the client goes first. Used in: `livelink_v12_record_test.cpp` `RecordMidRun`, `RecordMidRunWith`; `livelink_v12_output_test.cpp` `NewToolAgainstAnOlderGameSendsNothingNew`, `LatestOutputStateNeverGoesBack`, `OutputStateOfASeqNeverIssuedIsTheOldest`, `OutputStateOfTheNextSeqIsTheOldest`. The other clients of these files are in `Game` and `SeqRig`, whose destructors already destroy them before their members. The explicit `ll::Client::Destroy(c)` became `guard.Destroy()` (same moment). No check line, expected value or wait bound changed; the 4000-step wait of `UntilT` is not lengthened (for the orchestrator's list of load-sensitive tests: `livelink_v12_record_test` `:414`, cause: the fixed 4000-step wait for the Ack under load).

Proof (scratch copy, `:415` at the head — the line the review calls `:414` — forced to fail with `+ 1`): with the guards, gcc Debug and address + undefined both end with `18 test(s) run, 5 failed` and exit code 1, no crash (under the address sanitizer the leak check then reports 729,504 bytes in 32 allocations: the `Replay` helper of the same file creates a `Replayer` at `:140` and returns at its failed `SND_REQUIRE` at `:148` without destroying it — a leak on the failure path only, no crash; not changed, since item 47 is about clients; listed for the orchestrator); without them, gcc Debug ends with `Segmentation fault` (exit 139) at the start of `OprfStartCellWithDefaultInputsIsSnapped`, and the address sanitizer reports `stack-use-after-return … livelink/src/client.cpp:464 in snd::livelink::Client::Impl::Run()`.

Other files with the same shape (a bare `Client::Create` … `Client::Destroy` with `SND_REQUIRE`s between; not changed, not mine): `livelink/test/indep_v12_fuzz_test.cpp` (:281–:314), `indep_v12_protocol_test.cpp` (:326–:384), `indep_v12_reply_test.cpp` (:371–:448) (added by this task's tester); `indep_s7_fuzz_test.cpp` (:368–:428) and `indep_s7_live_test.cpp` (:111–:168) (from 979a121); and three clients in `livelink_v11_live_test.cpp` (:32, :163, :183; the file is from 979a121, this task changed five other lines of it). `indep_final_fixes_test.cpp` destroys its client in a destructor (fine).

### Item 48: every fix reverted alone, at 0b365ba

Each product fix was put back to its earlier form by itself (a scratch script edits the one file, rebuilds, runs `ctest -R 'output_profile|output_device|v12|os_glue|final_fixes|patch_editor|document|device_hook|api_create|output_stage|device_profile'`, then restores the file; the tree was clean afterwards). Code at 0b365ba. After it, commits that are not documents came: 189dbd1 (the sanitizer session: jobs / livelink tests), the merge of main (3111d94) and the commits after it, 8b8c4e9 / fde00d9 (item 49, a test) and a09a338 (items 50–51, tests); none of them changes the product files of these fixes, but the table was measured at 0b365ba, not at a later head. gcc 13 Debug for every item; clang 18 Release (-O3) also for the items whose result depends on the compiler or on floating point (1, 2, 20, 21). The tool items (5, 23, 42) in tool-core (gcc). The first failing line of each implementer test is given (independent tests that also fail are named).

| item (revert) | gcc Debug | clang 18 Release |
| --- | --- | --- |
| 1 core-3 (`SameValue` → equal bits only) | `core_output_profile_test.cpp:1881: s.change_count == count (3 vs 2)`, `:1882`, `:1884`; `livelink_v12_output_test.cpp:1576: … stageAmount -> 80000000, block 0: change_count 3 (before 2)`, `:1580 an OutputProfile event was posted`; also `indep_core_final_fixes_test`, `livelink_indep_final_fixes_test` | the same four binaries (`core_output_profile_test.cpp:1881`, `livelink_v12_output_test.cpp:1578`; clang reports the last line of a multi-line check) |
| 2 api-2 (`SameLatency` → `a == b`, both sites) | `api_output_device_test.cpp:1326: rec.calls.size() == calls + 1u  DAZ 1, kind change 0, bits 0000000000000001: 0 callbacks (expected 1)`, `:1334 … device_latency_seconds bits 0000000000000000, expected 0000000000000001`; also `api_indep_final_fixes_test` | the same (`:1327`, `:1336`) |
| 3 livelink-1 (`RampSnapshot` as at 110e3e1) | `core_output_profile_test.cpp:1748: changed == 0u  chain 1: 64000 samples of 250 blocks changed after TRANSITIONING cleared`, `:1751`; `livelink_v12_record_test.cpp:1066: blocks == 0u  49 of 49 recorded blocks differ`; also `indep_core_final_fixes_test`, `livelink_indep_final_fixes_test` | not run (no floating-point mode involved) |
| 4 livelink-3 (`AgeOf` → `seqOut - seq`) | `livelink_v12_output_test.cpp:1894: r.Latest(3, &replySeq) == 2u  (c2) the state of the next seq replaced the real answer`, `:1895`, `:1897` (item 43's test; before item 43 no test failed, as the review found) | not run |
| 5 tooling-1 (no range in `BuildFloat`) | `output_profile_values_test.cpp:316: doc.UndoCount() == steps + 1u  stageAmount 1.0000000000000002 -> 1: 0 steps`, `:319`, `:322`, `:358` (the DAZ pass); also `tool_indep_final_fixes_test` | tool not built there |
| 6 tooling-2 | test only (no product code to revert) | — |
| 7 platform-4 (the decision functions return the 979a121 behaviour) | `os_glue_logic_test.cpp:581: … end: lost 0 want 1 startOk 0 -> start 1 resumed 1`, `:590`, `:595`, `:597`–`:599`; also `platform_indep_final_fixes_test`. The two Apple call sites are compiled by nothing here (未確認) | not run |
| 20 `EffectiveOffset` (as at 7ad4242) | `core_output_profile_test.cpp:1817: … policy 2, profile 00000000, player 0000000000000001: offset 0000000000000000, expected 0000000000000001`; also `indep_core_final_fixes_test`, `livelink_indep_final_fixes_test` | six binaries: `core_output_profile_test.cpp:961`, `:1821`; `livelink_v12_record_test.cpp:1120` (required), `:1135 … replayed 0x0p+0`; also `indep_core_output_profile_test.cpp:1351`, `api_indep_output_profile_test` `:494`, `indep_core_final_fixes_test`, `livelink_indep_final_fixes_test` |
| 21 (no `p.active = r`) | `core_output_profile_test.cpp:1878: … 00000000 -> 80000000, block 0: stage_amount bits 00000000`; `livelink_v12_record_test.cpp:1100: StateDifferences(...) == 0u  … 49 of 49 blocks of state differ`; also the two independent binaries | the same (`:1880`, `:1101`) |
| 22 (handler and `WaitOutputState` as at 3632714) | `livelink_v12_output_test.cpp:1760: !r.c->WaitOutputState(q1, 50, &got)  (a) the early state answered q1`, `:1781`, `:1782`, `:1785`, `:1801`, `:1824`, `:1835`; also `livelink_indep_final_fixes_test` | not run |
| 23 (bits → `x == y && signbit`) | `output_profile_values_test.cpp:358: … MXCSR 0040, stageAmount -1e-320 -> -0: 0 steps`, `:361`, `:364`, `:414`, `:415`; also `tool_indep_final_fixes_test` | tool not built there |
| 42 (`AsDouble` → `strtod`) | `output_profile_values_test.cpp:395: … MXCSR 0000, latencyOffsetMs 1e-400 -> 0: 0 steps`, `:398`, `:401`, `:425`–`:428`; `patch_editor_test.cpp:230`, `:233`, `:234` | tool not built there |

So every product fix of items 1–7, 20–23 and 42 has an implementer test that fails without it (item 6 changed no product code). The test-only function of item 43 is not a fix. For platform-4 the test covers the decision functions; the two Apple call sites are only read.

## Items 49–54 (2026-12-24, after the merge of main)

### Item 49: `CoreBinaural.InfoIsOneBlocksValues` and scheduling

The two modes (old test, 5b08c93): (1) the writer reaches its bound of 200,000,000 publishes before a reader has its 200,000 reads; (2) both readers finish their reads before the writer has published once (`note: 0 publishes`), so no read ran next to a write, and only the last check (`kernelPeak == 8`) noticed. The readers counted every read, the writer was bounded by a publish count and never paused, and nothing made the three threads start together.

What the test does now (fde00d9; `core/test/core_binaural_test.cpp`, the test only; `GetBinauralInfo` and `BinauralPublishInfo` unchanged):
- the three threads start together (each waits, yielding, until all three are there);
- a read counts only when the publish counter moved since the reader's previous read (the writer published while it ran or since then); reads that do not count are still checked (`mixed == 0`, `voices_full > voices_binaural` never). So a run in which the readers read while the writer did not publish cannot pass;
- the writer's bound is the readers' counts (both at 200,000 counted reads), not a number of publishes; a wall-clock limit of 600 s (below CTest's 1500 s) only turns a hang into a named failure (`… (time limit reached)`);
- the writer publishes 16 times back to back, then waits for each reader to complete a read: a busy wait of at most 4096 turns, then one `yield` if a reader has not read (it is not running); a reader that finds nothing new since its previous read yields. So where the threads wait for each other they hand the processor over.
- Every other check is as it was (200,000 reads per reader and the check that they were reached, `mixed == 0`, no `voices_full > voices_binaural`, `kernelPeak == 8` and `capacity == 16` read back at the end).

On one core (the CI condition) a read overlaps a write only when the writer is preempted inside a publish; the pass does not depend on that. There the test shows that every read returns one of the two published sets while the sets keep changing between reads (each counted read follows a new publish), and that the retry loop leaves no mixed read; it does not show that a read running at the same moment as a write is caught (that needs two processors; M13 / M14 under the CI condition are below).

What I tried, with the numbers (single runs unless said; "loaded" = next to `indep_core_binaural_info_test`, `dsp_indep_s7d_test` and `api_indep_host_output_test` in loops, all under `nice`, 4 cores):

| variant | alone (gcc Debug) | loaded | clang 18 tsan | one core (CI condition) | kept? |
| --- | --- | --- | --- | --- | --- |
| a read counts only if the counter moved during it; writer yields every 1024 publishes; 120 s limit | 0.2 s | 41 s (200k counted of 160M reads) | — | — | dropped: too few reads overlap under load |
| counted since the reader's previous read, same writer | — | 22–37 s | — | — | dropped (slow) |
| the same without the writer's yield | 0.2 s | 17–23 s | 567 s (readers starve against a writer that never pauses) | — | dropped |
| bursts of 16, writer waits (yield loop) until each reader has read; readers spin | 0.2 s | 610 s, failed (3.2 billion reads, 1.45M publishes: the spinning readers took the processors from the waiting writer) | 14.7 s | — | dropped |
| bursts of 1024, readers yield when idle | 1.4 s | — | 488 s (one counted read per burst under tsan) | — | dropped |
| bursts of 16, both yield (writer: yield loop) | 1.6 s | 61 s, 144 s | 38 s | — | dropped (slow under load) |
| bursts of 16, writer busy-waits ≤ 4096 turns, nobody yields (pushed in 8b8c4e9) | 0.24 s | 43–92 s | 14 s | the orchestrator: 600 s, failed (one counted read per time slice) | dropped |
| **bursts of 16, writer busy-waits ≤ 4096 turns then yields once, readers yield when idle (fde00d9)** | 0.73 s | 23–91 s | 14.3 s | 8.1 s (gcc Debug), 0.67 s (clang 18 Release) | **kept** |

(fde00d9 was pushed after my single CI-condition runs passed and before the 100 repetitions below had finished; they passed afterwards.)

Repetitions of the kept version and of the old test (5b08c93) under the same loads. "mode 1" = `the readers did not reach … reads`, "mode 2" = a failure with `0 publishes` (the `kernelPeak` check):

| configuration | condition | new | old |
| --- | --- | --- | --- |
| gcc 13 Debug | alone | 0 of 200 failed | 0 of 200 |
| gcc 13 Debug | loaded | 0 of 30 failed (about 23–91 s a run, so 30, not 200) | 9 of 200 failed, all mode 2 (`0 publishes`) |
| gcc 13 Debug | CI condition | 0 of 100 | 0 of 100 |
| clang 18 Release | alone | 0 of 200 | 0 of 200 |
| clang 18 Release | loaded | 0 of 30 | 12 of 200 failed: 1 mode 1, 11 mode 2 |
| clang 18 Release | CI condition | 0 of 100 | 0 of 100 |
| clang 18 address + undefined | alone | 0 of 20 | 0 of 20 |
| clang 18 thread | alone | 0 of 20 (about 14 s a run) | 0 of 3 (618 s for the 3: about 200 s a run, 44–79 million publishes; 3 runs, not 20, for the time) |

So both modes reproduced with the old test under load (mode 1 once, in clang 18 Release; mode 2 20 times, in both), and neither with the new one. The loaded condition was run 30 times for the new test, not 200: one run takes 23–91 s there (the counted reads need the writer and a reader on processors at the same time, against six other busy threads), so 200 runs would have taken about four hours per configuration. That is less than the brief asks.

M13 (the retry removed) and M14 (`voices_full` read outside the retry) with the kept version: 20 of 20 failed in gcc Debug and in clang 18 Release (`core_binaural_test.cpp:1629: FAILED: mixed[0].load() + mixed[1].load() == 0u`, e.g. `lhs: 292751` / `213`). Under the CI condition (one core) they mostly pass: M13 1 of 20 failed in gcc Debug, 0 of 20 in clang 18 Release; M14 0 of 20 in both (each run: `3200000 publishes; reads during publishes 200000 / 200000 (all reads 400000 / 400001); mixed 0 / 0`; 20 runs took 160–178 s in gcc Debug, 13–14 s in clang 18 Release). That is what the paragraph above says the test cannot show on one core: there a read overlaps a write only when the writer is preempted inside a publish. On one processor the test passes without showing anything about the seqlock: M13 and M14 pass there; the check needs two processors (a comment at the hand-over in the test says the same).

The product code: in real use the audio thread publishes once per rendered block, so a reader collides at most with one write per block; a reader that collides 64 times yields and retries. I found nothing that shows a reader starved by the product code (the starvation needed a writer publishing back to back), so nothing is reported there.

The independent tester's `core/test/indep_core_binaural_info_test.cpp` ("churn", "fast writer"), read only: mode 1 cannot happen there in the same form — the writer renders real blocks and after each block waits until every reader has completed a read (up to 20,000,000 yields; a starved reader fails with "completed no read … within 20000000 yields", a bound counted in yields, which depends on load in the same way); mode 2: at 7e300d3 the readers read in bursts of 64 and count "hits" (neighbouring reads of different tuples), and the writer goes on until every reader has `kMinHits` = 100 (bounded by 120 s), so a run without reads next to writes no longer passes there either (before 7e300d3 it could pass without such reads; M13 failed 20/20 in "fast writer" and 12/20 in "churn" in the tester's runs).

### Item 53: the acceptance report at e3b27f3

Sections 3 and 4 of the acceptance report now start with the results this session ran on e3b27f3; the results at 8ce9dc1, 011c3aa and earlier are under the records of earlier points. The commits after e3b27f3 change only documents under `spec/`.

| configuration | result at e3b27f3 (last line of ctest) |
| --- | --- |
| gcc 13 Debug, clang 18 Debug, clang 18 Release, gcc Release, gcc address + undefined | `100% tests passed, 0 tests failed out of 368` each (369 registered, 1 disabled, 1 skipped) |
| tool-core with gcc, with clang 18 | `100% tests passed, 0 tests failed out of 456` each (460 registered, 4 disabled, 1 skipped) |
| gcc thread | **`99% tests passed, 1 tests failed out of 368`**: `livelink_indep_s7_live_test`, `IndepS7Audition.StopAllStopsOnlyAuditions`, `indep_s7_live_test.cpp:546`, `VoiceCount(f) == 3u` with 2. No sanitizer report in the log. Alone: 20 of 20 passed, and once with ctest |
| MinGW, compile only | exit 0, the two known `-Wnon-virtual-dtor` warnings |

- The first thread-sanitizer run was cut off at 95 of 369 tests by a 2-hour limit on the whole batch, with no failure up to there. The row above is a complete run from the start, on the tree of 1552deb (only `spec/` differs from e3b27f3). A whole thread-sanitizer run at 100 % on e3b27f3 was not made by this session. The cause of the `:546` failure is the orchestrator's finding (`STATUS.md` section 5), not checked here beyond reading the order of the two calls in `server.cpp`.
- Praesidium, unmodified, clean copy of e3b27f3: `error` with both bases (dd91f2f and 979a121). **Not passed.** Causes: more units than the limit of 256 (267 and 311), and the Tela units.
- Praesidium reference in three chunks (not a pass): chunk 1 passed (101 units), chunk 2 passed (93 units, the 7 Windows / Apple units not analysed), chunk 3 `failed`: 55 of 56 passed, `preview_engine.hpp` `compiler-failed`. No findings in any. The failure comes from the reduced copy: the first unit that sees the header there is `tool/preview/cli/sonus_suggest.cpp`, which has no `core/include`. Running the header with only its own source file still failed for the same reason; with the three `tool/preview/cli/` units removed as well it passed.
- `git diff --name-only dd91f2f e3b27f3`: 350 files; against 979a121: 431. `UNVERIFIED(`: 41. The other counts are in the acceptance report.
