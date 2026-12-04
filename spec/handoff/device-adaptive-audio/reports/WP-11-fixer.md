# WP-11 fixer: live-link / core / replay part (2026-12-04, account B)

Brief: `prompts/b-fixer-WP-11.md`. Items: W3 (OPRF `id` write), the FTZ comment in core's row reader,
replay-2, replay-3, replay-4 (STATUS.md section 5, items 15–17 and "直しの子セッションへ渡すもの").

## Commits

- `3eb860b` test(livelink): OPRF の id 列への書き込みを確かめる（W3。§9.6 に同じ値のときを書く）
- `50ba23e` fix(tool): 再生の落ち着きの段を文書にし、記録の説明は最初の Output を使う（11 の反証 replay-2〜4）
- `d523081`, `ebcb8aa` merges of the remote branch (conflict in `tool/test/replay_test.cpp`: both sides kept — the
  implementer's W5 test `EveryFiniteConfigFloatReadsBackExactly` first, then my three tests)
- `0a29535` docs(core,tool): 候補の読みの割り算が描画の FTZ/DAZ の中で走ることを書き、ブロック番号の理由に整列の無効も入れる
- `c92376c` merge of the remote branch (STATUS.md only)

## Item 1 — W3: OPRF `id` column (no code change; W3 withdrawn)

**W3 did not reproduce at a05e9d9.** Evidence:
- Code path: `core/src/live_link.cpp` `System::WriteCell` → `CheckEdit`: the `id` column (U32) is not in `kU32Rules`,
  so a different value returns `SND_ERR_UNSUPPORTED` before anything is written; the same value returns `SND_OK` at
  `if ((bits & mask) == old) return SND_OK;  // unchanged: any column` (the general rule of every column, which is §5's
  "同じ値なら可"). `ValueApplier::SetValue` returns on the first refusal; `Remember(..., changed = false)` keeps no
  entry. None of `core/src/live_link.cpp`, `livelink/src/value_applier.cpp`, `server.cpp`, `runtime.cpp` changed
  after a3d8ea9 (before the tester's f702642).
- The tester's own case (`IndepOutputProfileLive.LiveCellSetIsCoresSet`, id ^ 1 with the GUID): with a temporary
  local `fprintf` next to its `if (column == col::OPRF_id) continue;` (never committed, file restored), tool-core
  build of a05e9d9: `PROBE id result -15 bits 50eb2085 sent 50eb2084` in 20/20 runs, and 10/10 under
  `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`. −15 = `SND_ERR_UNSUPPORTED`.
- The tester then withdrew W3 (8497a0c: its first probe had written the same id).

What changed:
- Test `LivelinkV12Live.OprfIdIsNotEditable` (`livelink/test/livelink_v12_output_test.cpp:887`): ids `HpRow ^ 1`, 99
  and 0 each get `SND_ERR_UNSUPPORTED`; `ReadCell` answers `SND_OK`, 1 cell, current = original = the bank's id, not
  `kCellOverridden`; the selection keeps the row and `change_count`, not TRANSITIONING. The same id gets `SND_OK` and
  changes nothing (not overridden, same `change_count`). `RevertValue` then has nothing to revert (`SND_OK`, cell and
  selection unchanged, not overridden).
- It passes on the unchanged code, so it was proven by a mutation instead of a revert: the id column added to
  `kU32Rules` (`{ch::OPRF, co::OPRF_id, bf::kNone}`) → it fails at
  `livelink_v12_output_test.cpp:900: FAILED: g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_id, other))) == SND_ERR_UNSUPPORTED  id d820eada`
  (and :904–:911: ReadCell NOT_FOUND, profile 0xd820eada, change_count 2 vs 1). Mutation reverted.
- `spec/interface/livelink-protocol.md` §9.6 (line 471), before: 「`id` は書けない（SND_ERR_UNSUPPORTED）。」 after:
  「`id` は書けない（SND_ERR_UNSUPPORTED。セルは変わらず、戻す項目も残らない）。今と同じ値の書き込みは、ほかの列と同じく
  SND_OK で何も変えない（§5 の「同じ値なら可」）。」 This is the existing general rule of the code; nothing else.

## Item 2 — FTZ comment in `core/src/output_profile_select.cpp` (changed after 07 was complete)

**Changed after 07 was complete:** `core/src/output_profile_select.cpp` (comment only, lines 24–30; no behaviour change,
so no test).

Callers followed (at a05e9d9):
- `ForEachOutputProfileRow` (`core/src/output_profile_bank.cpp:54`, divides `latencyOffsetMs / 1000` and, via
  `TransitionSeconds`, `transitionMs / 1000`) ← only `SelectNow` (`core/src/output_profile.cpp:222`, call at :236) ←
  (a) `InitOutputProfile` (`output_profile.cpp:267`, call at :290; called by `core/src/create.cpp:550` on the
  creating thread) and (b) `UpdateOutputProfile` (`output_profile.cpp:367`, call at :376) ← `ApplyCommands`
  (`core/src/sys_apply.cpp:1313`) ← `System::RenderBlock` (`core/src/frame.cpp:47`).
- (b): `RenderBlock` itself calls `platform::SetFlushDenormals(true)` at `frame.cpp:42` before `ApplyCommands` and
  restores at :56 / :95 — the same as `ScopedFlushDenormals`. `RenderBlock` is called on the audio thread
  (`platform/src/audio_driver.cpp`, via `System::Render`), in device callbacks, by the tool's `RuntimeHost`
  (`tool/preview/src/runtime_host.cpp:209/213/238`, the replay host and the preview on the tool's thread), by api
  compose (`api/compose/compose.cpp:178/182`) and by tests. Those are not all the audio thread, but every one runs the
  selection inside RenderBlock's flush scope.
- (a): at create no bank is `Registered` (`BankAudioState::Free`) and `testRowCount` is 0, so no row is visited and
  nothing is divided.
- `System::SelectOutputProfile` (`core/src/recorder.cpp:1018`) only records a command.

Conclusion: no path divides outside flush mode. I reported the non-audio-thread callers to the orchestrator before
writing; it accepted the wording and asked for the no-denormal-control sentence. The added comment:

```
// The milliseconds -> seconds division of the row reader (ForEachOutputProfileRow, output_profile_bank.cpp)
// is outside these helpers. Core selects only inside System::RenderBlock (UpdateOutputProfile; at create
// no row exists, so nothing is divided), which sets FTZ/DAZ itself on whatever thread renders (audio
// thread, device callback, the tool's hosts, compose): the seconds are computed in the render's mode, so a
// subnormal quotient is flushed exactly where the CPU flushes. On a CPU without denormal control
// platform::SetFlushDenormals changes nothing and the quotient stays subnormal (the same in the tool once
// its candidate reader holds ScopedFlushDenormals).
```

The existing first sentence of that comment ("The selection runs on the audio thread with FTZ/DAZ on") is left as 07
wrote it (smallest change); strictly it is "inside RenderBlock", as the new lines say.

## Item 3 — replay-2: the settle step and the reason text

- `tool/preview/include/snd/tool/preview/replay_host.hpp:9-17` (sequence at the top), now: "Replay: the banks load
  first. For a mid-run recording, blocks are then rendered until the published output-profile state is not
  TRANSITIONING (loading the banks may switch the profile; at most 11 s of blocks plus one, beyond that the replay fails
  with SND_ERR_NOT_READY). Then blocks are rendered until the next block is the recording's first block minus the lead
  blocks (the recorded block numbers are kept when alignBlockNumbers is on, bank loading and the settle blocks together
  took fewer blocks, and the gap is within maxAlignBlocks: ReplayRun::blockNumbersKept; with alignBlockNumbers off
  nothing is rendered here), Start, and Blocks() blocks (+ extraBlocks) are rendered."
  The `alignBlockNumbers` part covers the implementer's 526065f (the orchestrator asked for it, 16:16 UTC).
- `ReplayRun::result` comment (`tool/include/snd/tool/recording_report.hpp:125`), before: "snd_result of the replay's
  set-up (Replayer::Create, bank loading)"; after: "snd_result of the replay's set-up (Replayer::Create, bank loading,
  settling the output profile)" (moved to its own line above the member for the line length).
- Reason text (`tool/src/recording_report.cpp:414-418`), before:
  `"the replay could not keep the recorded block numbers (bank loading took longer)"`; after:
  `"the replay did not keep the recorded block numbers (loading the banks and settling the output profile took more
  blocks than the recording's start allows, the start is beyond maxAlignBlocks, or the alignment was turned off)"`.
  "could not" became "did not" because the fourth cause is the caller's choice.
- No existing test pinned the old text (grep over `tool/`, `tests/`). New test `ToolReplay.LostBlockNumbersNameEveryCause`
  (`tool/test/replay_test.cpp:785`): `CompareRuns` with one run's `blockNumbersKept = false` has exactly the new
  reason; with both kept no reason mentions block numbers. With the old text restored it fails at
  `replay_test.cpp:794: FAILED: std::find(c.reasons.begin(), c.reasons.end(), want) != c.reasons.end()`.
- Not done (optional in the verifier's advice): a `ReplayRun::settleBlocks` field to name the actual cause.

## Item 4 — replay-3

- Test `ToolReplay.DescriptionPrintsTheRecordedTransitionToTheBit` (`tool/test/replay_test.cpp:801`): a from-creation
  recording with `output_profile_transition_ms = 0.1f`; the Output record holds the bits of 0.1f and `Text()` contains
  `transition 0.100000001 ms`. With `%g` instead of `%.9g` it fails at
  `replay_test.cpp:811: FAILED: text.find("transition 0.100000001 ms") != std::string::npos`.
- Comment next to the mid-run condition (`tool/preview/src/replay_host.cpp:177-178`): "From-creation recordings are not
  settled: their banks load inside the recording (kReplayBankChanges, outside design.md 2.5)." The brief said
  "outside §2.5 of the brief"; the WP-11 brief has no §2.5, the verifier's "2.5" is design.md 2.5 (the header of this
  file says "design.md 2.5"), so I wrote that.
- No test comparing against a replay without the settle step (as the brief says).

## Item 5 — replay-4

- `DescribeRecording` (`tool/src/recording_report.cpp:253-259`): the first `Output` record is used; each further one
  increments the new member `RecordingDescription::extraOutputs` (`tool/include/snd/tool/recording_report.hpp:91-95`,
  with a comment; a tool header, not `contract/`). No position check was copied.
- `Text()` (`recording_report.cpp:313-316`) adds, after the output-profile line, `N extra Output record(s) (a replay
  refuses this recording, §9.4)`.
- Test `ToolReplay.SecondOutputRecordIsCountedNotUsed` (`tool/test/replay_test.cpp:816`): a second Output record
  (AUTO, 7 voices, PINNA, 900 ms) inserted right after the first. The description, `ReplayConfigFor` and
  `MakeBugReport(..., nullptr, ...)`'s config use the first (OFF, 3, BASIC, 40 ms); `extraOutputs` = 1; the text has the
  normal output line and `\n1 extra Output record (a replay refuses this recording, §9.4)\n`; the bug report summary
  says it; the unmodified recording has 0 and no such line; `Replay` refuses with `SND_ERR_CORRUPT`. Without the fix
  (last Output wins, no count) it fails at `replay_test.cpp:843: FAILED: d.extraOutputs == 1u (lhs: 0)` and :844–:846
  (mode 0, voices 7, quality 1), and the config / bug-report checks.

## Existing tests changed

None. (The merge conflict in `replay_test.cpp` was resolved by keeping both sides unchanged.)

## Frozen headers (`contract/`)

None changed.

## Verification

ctest result lines (each `ctest -j4`, whole suite):

| configuration | commit | result |
| --- | --- | --- |
| gcc Debug | 0a29535 | `100% tests passed, 0 tests failed out of 352` |
| tool-core (`-DSND_BUILD_TOOL_CORE=ON`, gcc Debug) | 0a29535 | `100% tests passed, 0 tests failed out of 429` |
| clang 18 | ebcb8aa | `100% tests passed, 0 tests failed out of 352` (0a29535: built, no warnings; suite not rerun) |
| gcc Release | ebcb8aa | `100% tests passed, 0 tests failed out of 352` (0a29535: built; suite not rerun) |
| address+undefined | c92376c | `100% tests passed, 0 tests failed out of 352` |
| thread | c92376c | `100% tests passed, 0 tests failed out of 352` |

0a29535 → c92376c changes only STATUS.md. Earlier rounds: 50ba23e gcc Debug 352/352, tool-core 429/429;
d523081 gcc Debug 352/352, tool-core 429/429.

Praesidium (Revisor 89ebdab, `--base 979a121`, on a clean worktree of 0a29535):
- actual: `{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":2240}`
  (the Tela units, b-common.md).
- reference run without the Tela units (scratch copy: `tool/ui` and `tool/test/ui_buses_screen_test.cpp` back at
  bf53967^, `output_profiles_view.cpp` removed, its 3 Tela units `output_profiles_view.cpp`, `buses_view.cpp`,
  `ui_buses_screen_test.cpp` removed from `praesidium.json`; never pushed): `status passed`, findings 0, nativeUnits
  192, nativeNotAnalyzed the 7 Windows/Apple files (`ios_audio_session.mm`, `wasapi_endpoint_info.cpp`,
  `wasapi_output_device.cpp`, `wasapi_notification_client.cpp`, `macos_devices.cpp`, `macos_device_watch.cpp`,
  `coreaudio_output_device.cpp`). `replay_host.hpp` and `recording_report.hpp` were analysed (`passed`). Not counted as
  passed. Every changed `.cpp` already had a unit.

Repetitions (tool-core gcc Debug binaries at c92376c):
- `livelink_v12_output_test`: 50 alone 0 failures; 20 × 4 in parallel 0; 100 under
  `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0` 0.
- `tool_replay_test`: 50 alone 0; 20 × 4 parallel 0; 100 under the CI condition 0.
- thread sanitizer, 10 runs each: `livelink_v12_output_test` (build-tsan, c92376c) 0 failures; `tool_replay_test` (a tsan + tool-core build of that target only, c92376c sources) 0 failures, no ThreadSanitizer report.

## Not checked

- MSVC / clang-cl (the `§` in the new description string relies on `/utf-8`, which `cmake/SonusOptions.cmake` sets).
- The Tela UI (not buildable here).
- Clang and Release suites on 0a29535 itself (built only; the change since ebcb8aa is comments, one string and tests).

## Where I think the review or the documents are wrong

- W3 (tester): not a defect, as above (withdrawn).
- Brief item 4: "§2.5 of the brief" — there is no such section; design.md 2.5 is meant.
- Brief item 2: "the selection runs only on the audio thread inside ScopedFlushDenormals" — it also runs on other
  threads (tool hosts, compose, tests), always inside `RenderBlock`'s own flush scope; reported before writing.
