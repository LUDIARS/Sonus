# Final fixer: report (2026-12-05 / 2026-12-23, account B)

Work of `prompts/b-fixer-FINAL.md`, items 1–19, resumed on 2026-12-23 after the owner's stop of 2026-12-05 (the progress report of that day is in the git history of this file, 6353a1a). Item 20 (clang 18 Release) is the last section.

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
- Item 1: the optional `p.active = r` in the Refresh path (so the published zero sign follows the cell) was not done: the published sign stays the one of the last real switch until the next one (the smallest change; the -0 publication is an owner decision that stays as it is).
