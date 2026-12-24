# Independent tester of the final fixes: report (2026-12-23 / 2026-12-24, account B)

Work of `prompts/b-tester-FINAL-fixes.md`, in two rounds:

- **Round 1**: the fixes e609b2f, 4d748f2 and 19cd499 (head 11fe712; I started from 95f1dc8). Tests 7976b27, merged as 41765be.
- **Round 2**: items 21–23 (693469d) and the review finding `core-2`, asked for by the orchestrator's messages. Tests b47f28d. 794069d fixes a test of mine that was flaky.

The final results are for **6f9adc3** (b47f28d merged with ed65878, which only changes `STATUS.md`). The commit of this report changes no code, test or build file.

## Summary

- (Measured again at e3b27f3, see the last section.) Every fix (core-3, api-2, livelink-1, livelink-3, tooling-1, tooling-2, platform-4, items 20–23, 42 and 43) holds against tests written from the documents. Undoing any of them fails at least one of my tests. Of the 50 mutations my tests catch 49; the other one (number 7) changes nothing that can be heard or read.
- At 6f9adc3 all eight configurations are at 100 %. The real Praesidium run is `error` (the Tela units), the reference run is passed.
- I found two light defects, F1 and F2. The adversarial review found the same two on its own. Both are fixed (items 23 and 22), and their tests are in.
- Document points still open: D2 (whether the head-shadow constants belong to the owner's question O18), D3–D5, and the rest of D1 and D6.
- One of my own tests, pushed in 7976b27, failed in about 5 % of single runs until 794069d (section "Failures").
- `physics_indep_track` failed twice under load. The cause is in the physics test rig and exists at 979a121.
- The Apple glue was not compiled by me: only the pure functions are tested.

## Order of work

Round 1: the tests were written and committed (7976b27) before I opened the fixer's diff or the bodies of the fixer's tests. Three limits on that:

- Praesidium and the push came later than the commit, and the first push was rejected (the remote had moved). I read the diff in the same step as that rejected push, so a few minutes before the tests reached the remote. No round-1 expectation was changed because of it (794069d changes only when a test calls `snd_update`).
- I read the names and one-line summaries of the fixer's tests in `FINAL-fixer.md` (the brief lists it as reading), and, while looking for helpers, the top part of `livelink/test/livelink_v12_common.hpp` with the rows the fixer added to its bank.
- `endpoint_logic.hpp` and `float_conversion.hpp` are headers with the code inline, so reading the signatures showed the bodies.

Round 2 is not blind in the same way: I had read `core/src/output_profile.cpp` by then, and the review's text describes the case `core-2` in detail. The expectations come from §9.3, §9.5, D-231 and the decisions in `STATUS.md`.

## My tests

`core/test/indep_final_fixes_test.cpp` (`indep_core_final_fixes_test`), 12 tests (the last two are from round 2):

| test | what it proves | source |
| --- | --- | --- |
| `SignOfAZeroIsNoSwitchAndAValueChangeIsOne` | a live write of the other zero to each of the three cells: no count, no TRANSITIONING, no event; a changed value: one of each. Both starting signs, DAZ off and on | core-3, D-228 |
| `SubnormalsAreValuesNotZeros` | `stageAmount` to, from and between subnormals is a switch with its bits published; the smallest offsets that survive the division by 1000 too | core-3, brief 1 |
| `SignFlipInsideATransitionChangesNothing` | a flip in a running switch: same samples and flags as a run without it | core-3 |
| `NamedChainsSettleWithTheLastSwitch` | the two chains of the brief and four of mine: TRANSITIONING lasts the last switch's time, then no sample changes for 600 blocks, and the level is the last profile's | design.md 4.7 |
| `RandomChainsSettleWithTheLastSwitch` | the same for 16 generated chains of 3 to 7 switches | design.md 4.7 |
| `SlotFreedDuringAFadeAndTakenAgain` | a snapshot whose bank goes away mid-fade, its slot taken by another bank's snapshot | design.md 4.7 |
| `RetimedFadesStartFromTheCurrentValue` | no step where a fade is re-timed | design.md 4.7 「今の値から」 |
| `ReselectingASettledProfileChangesNoSample` | by id, by freezing, by the same device, by another row with the same snapshot: bit-identical | brief 3 |
| `DevicePolicyPublishesThePlayersBits` | DEVICE: 18 player values × 11 profile offsets, DAZ off and on | item 20, sonus.h |
| `OtherPoliciesPublishTheIeeeSum` | the other two policies: the bits of the double sum without FTZ / DAZ, the sign of a zero sum included (since round 2), and the same with DAZ off and on | item 20, D-231 |
| `ASignOnlyWriteIsPublishedWithTheBitsOfTheCell` | after a write that flips a zero, `stage_amount` has the cell's bits, both directions, DAZ off and on; no count, no TRANSITIONING, no event | item 21 |
| `AwayAndBackWhileSuspendedKeepsTheSettledState` | suspended, away from a settled snapshot and back, once and three times, and the mirror case: after the resume the level is the settled one and no sample changes | `core-2` |

`api/test/indep_final_fixes_test.cpp`, 4 tests: `ASubnormalLatencyIsAChangeWithItsBits` (with and without a kind change, DAZ off and on, `device_latency_seconds` too), `TheSignOfAZeroLatencyIsNoChange`, `ASubnormalLatencyOfTheDeviceIsAChange` (the game device's own latency after CHANGED), all api-2; `AnUnusableLatencyAtCreateIsZeroFromTheStart` (9 bad values, 1.3 and pre-1.3 config size, `output_latency_s` and every `audible_delay_seconds` equal to a run with latency 0; 59 s is used as it is), design.md 4.7.

`livelink/test/indep_final_fixes_test.cpp`, 6 tests: `ARecordingAfterAChainOfSwitchesReplaysEveryBlock` (3 chains, 61 recorded blocks each, audio and state; §9.5, D-239), `TheLatencyOffsetKeepsItsBitsThroughARecordAndAReplay` (3 policies, 5 start values, 8 values in the recording, DAZ off and on; item 20), `ALiveEditThatFlipsAZeroIsNoSwitch` (core-3 through `LiveSetValue`), `AStateWithASeqNotYetIssuedIsTheOldest` (q1 + 1, + 2, + 3, + 10, + 0x7FFFFFFF, + 0x80000000; §9.3). From round 2: `ARecordingAfterASignOnlyEditReplaysTheSameState` (item 21: 41 recorded blocks, 0 state and 0 audio differences, both directions) and `AStateBeforeAnyAnswerDoesNotAnswerALaterQuery` (item 22: a state 1, 3 and 0x80000000 ahead while nothing is held; readable, replaced by the real answer, never an answer). §9.3 does not define the wrap of the sequence counter, so there is no test of it.

`tool/test/indep_final_fixes_test.cpp`, 3 tests: `NumbersJustOutsideTheBuildsRangeAreRewritten` (21 numbers, DAZ off and on; 3 of them are the ones withheld for F1), `NumbersJustInsideTheBuildsRangeAreKept` (14), both project-format.md and `float_conversion.hpp`; `AnOlderAnswerDoesNotEndTheRefreshOfACommandThatOnlyJustFitted` (preview.hpp). The last one needs no guess about timing: a transport wrapper stops the client's sending, the queue is filled to exactly 40 bytes, and the frames that went out prove the precondition.

`platform/test/indep_final_fixes_test.cpp`, 3 tests: every combination of lost / wants to run / start works for the end of an interruption and for `Start()`, and a failed restart repeated by `Start()` (acceptance report 2.3 (d)).

**What the documents promise about zeros** (asked for in items 1 and 8). DEVICE: the player's bits, so -0 stays -0. The other policies: since db7a98e D-231 defines the sum as the double addition without FTZ / DAZ, rounding to nearest, so a zero sum is -0 only when both parts are -0. In round 1 no document stated that sign, and my test left it open; it now compares the bits. A cell that holds -0: `stage_amount` is published with the cell's bits (item 21); -0 is not normalised.

## The named test, and the same pattern elsewhere

`livelink/test/indep_v12_record_test.cpp`, `ApplyRecordedOutputConfigTouchesOnlyItsFields`:

- Before: `memcmp` of whole `snd_config` objects copied from the by-value `lltest::Config()`, whose padding has no defined value.
- After: the object lives in a byte buffer in which every byte is defined, and all `sizeof(snd_config)` bytes are compared, padding included. Three starts instead of one: the host config, a byte pattern and its complement, so a write of any value is seen from at least one of them. A field added later is covered. `lltest::Config()` is unchanged.
- It still fails when the function writes one more field. With an Output record (`output_downmix = 0`): `:333 byte 420 of snd_config is 00, expected 01`. Without one (`sample_rate = 48000`): `byte 8 of snd_config is 80, expected 29`. Both in gcc Debug (the tool-core build) and in clang 18 Release.

The other tests this task added:

| place | finding | done |
| --- | --- | --- |
| `tool/test/indep_output_profile_replay_test.cpp` `ParseConfigLineRefusesBadValuesOfTheNewMembers` (old lines 506, 522) | the same pattern on `snd_config` | fixed the same way. Before: `c = NonDefault(); before = c; memcmp(&c, &before)`. After: the same comparison of all bytes on defined bytes |
| `livelink/test/livelink_v12_record_test.cpp:276` `OutputFollowsBeginWithTheConfig` | the same pattern (`back` / `untouched`, both `snd_config`) | an implementer's test: reported, not changed by me. The fixer has fixed it since (dff1aa8) |

The other whole-struct comparisons are on types without padding (`snd_output_device_info` 184, `snd_output_profile_state` 96, `snd_output_device_report` 168, `BinauralParams`, `cmd::ApplySnapshot`, the build tool test's `Row`).

## Defects in the code (found in round 1, fixed in round 2)

**F1 (light, = livelink-tool-3, item 23): with DAZ on, the editor did not rewrite a negative double subnormal that is set to -0.** The document has `"stageAmount": -4.9406564584124654e-324` (the build refuses it), and `SetStage(p, preset, -0.0f)` is called on a thread with DAZ on. Expected (tooling-1; `output_profile_editor.hpp`: "whatever the thread's FTZ / DAZ state"): one undo step, `-0`, a document that builds. Observed: returns true, 0 undo steps, and the build still says `"stageAmount" must be in [0, 1] (got -4.9406564584124654e-324)`. The same for `transitionMs`, and for -2.2250738585072009e-308. Without DAZ it is right, and setting +0 is right in both.

- Cause: `tool/src/document.cpp:423` compared the two numbers with `x == y && signbit(x) == signbit(y)`; under DAZ the subnormal equals -0. The line exists since before 979a121; `SetDefaulted` and `Set` ask it after `BuildFloat` has correctly said "not the same".
- Side effect in round 1: replacing `OutsideRange` in `BuildFloat` by a plain comparison changed nothing any test saw, because this line hid it. With item 23 both our tests catch that mutation (number 20 below).
- The withheld rows (`-4.9406564584124654e-324` and `-2.2250738585072009e-308` for `stageAmount`, `-4.9406564584124654e-324` for `transitionMs`, each set to -0) are now in the test with DAZ on.

**F2 (light, = livelink-tool-2, item 22): a state with a never-issued seq that came before any real answer could answer a later query.** §9.3: such a seq is the oldest, and `WaitOutputState(seq)` is true for an answer to `seq` or a later query. Observed: q1 is issued, a state (77) with seq q1 + 1 arrives first and is kept (nothing else is there). The client then issues q2 = q1 + 1: `WaitOutputState(q2)` returns true before q2 is answered, and the real answer to q1 does not replace state 77. The real answer to q2 does.

- Cause: `livelink/src/client.cpp` kept the first state whatever its seq, and computed its age again later, when the seq had been issued. Only a peer that breaks the protocol sends such a state.
- The withheld test is now `AStateBeforeAnyAnswerDoesNotAnswerALaterQuery`.

## The changed sentences

Round 1 (4d748f2). Agree, checked against the tree: README and design.md on the ALSA channel order (no `chmap` in `platform/src/linux/`, `alsa_pcm.cpp:77` sets only a channel count, the render goes out unchanged; no text recommends 6 / 8 channels on Linux without the WAVE-order condition); the switch sentence and the four-item list of design.md 4.7; D-230 and acceptance §7.2 (measured, below); D-236's "0 なら" clause; proposal §3; acceptance §1 (surround, replay), §2.3 (a)–(c) against the code of 979a121, §5 rows, §6.1, §6.3, §7.3; the seven new marks, each on a fact that is unchecked, and the count: the grep of the brief gives **40** (33 at 110e3e1), before and after my tests. The pinna values are unchanged (`git diff 110e3e1 -- dsp/include/snd/dsp/binaural.hpp` touches the comment only; at 979a121 the file did not exist). No document says a Structor review exists; the provenance is 未確認 with the owner's decision next to it.

What the ALSA standard order is, and which PCMs use it, I could not check here (no card, and the tree has no source for it).

Disagree, with the state at 6f9adc3:

- **D1 (mostly resolved). At 11fe712 the acceptance report had nothing about item 20.** §3: 「直しは追加の項目 20 で、結果はそのあとの行に書く」, and no such row follows. The header says later commits are 「文書と `STATUS.md` だけ、または 3 節に書いた追加の直し」, but 19cd499 changes `core/src/output_profile.cpp` and is not in §3, nor in the §2.3 row that lists every fix after the review. `reports/FINAL-fixer.md` has the same hole: 「Item 20 … is the last section」, and there was no such section. db7a98e and 8924e04 add both. Still open: the report's header names e609b2f as the code of the fixes and says later commits are documents or in §3, while §3 has no result yet for the round-2 code (693469d).
- **D2. `binaural.hpp` line 18 「The other constants are Sonus-defined」, the heading 「Sonus-defined constants」, and D-236 「ほかの定数は Sonus の値」.** Lines 8–10 of the same comment say that the head-shadow form 1.05 + 0.95 cos(1.2 theta) follows the published model, and `kShadowAlphaBase` / `Depth` / `Freq` are exactly 1.05 / 0.95 / 1.2. Both cannot be right. 8924e04 now adds to line 18 that these numbers "belong to the form credited above", and changes the heading, but D-236 still says 「ほかの定数は Sonus の値」. O18 and the owner's answer name only the pinna coefficients, so whether these three numbers fall under the same question is for the owner. I looked at no outside source.
- **D3. `binaural.hpp` 「no other outside source was consulted」**: nothing in the tree shows it. Who says it, and about what, should be stated, or the clause dropped.
- **D4. D-236, right column 「Structor を通すものも無い」** reads as settled, while the left column says there is no review record for coefficients that appear to be published values.
- **D5. Acceptance §2.3 (d) 「RESUMED は出す」 while the device is lost** (still so) holds only when the session can be reactivated: with a session Sonus manages, both places return first when `session_.Reactivate()` fails (`coreaudio_output_device.cpp:324`, `:438`). The row 「どれにも、直しが無いと落ちるテストがある」 is true for platform-4's decision, not for its two call sites, which nothing compiles here.
- **D6 (mostly resolved by db7a98e). The latency offset promise.** At 11fe712 no document stated item 20's rule; D-231 does now, and my tests agree with it. `sonus.h` (a header of this task) still says the query "returns exactly the value set", which is true for policy DEVICE, and with the others only for a profile offset of 0 (and then not for -0 when the profile's zero is +0).

Round 2 (693469d, db7a98e, 8924e04). Agree: §9.3 and `client.hpp` (the test above; the sentence on seqs of other frames follows from `Issued`), D-231, the re-read rule for an unusable latency (design.md, proposal §3, acceptance §6.3 item 4; `UnusableDeviceLatencyKeepsThePreviousValue` in `api/test/indep_output_device_test.cpp`), the heading and comment in `binaural.hpp` except for D2 and D3, the Apple comments as far as the glue can be read. The numbers of the pinna and head-shadow constants are unchanged, and the mark count is still 40. **Could not check**: everything the texts now say about the kernel source (v6.6) and HDMI orders, and the syntax check of the Tela files (item 24).

`STATUS.md` and the brief say the old `EffectiveOffset` failed only in clang 18 Release. For policy DEVICE that is right. With the other two policies the old code also lost subnormals in gcc Debug and gcc Release (mutation 9); no test looked at that before 19cd499.

## Memory (D-230, acceptance §7.2)

My own program, not pushed: compiled with the public headers of 979a121 only (gcc 13.3, `struct_size` 408), `snd_config_init`, `output_kind` MANUAL, 2 channels, the rest default; its `snd_allocator` counts calls and bytes of `snd_create`. Linked to the `sonus` library of 979a121 and of 41765be (gcc Release, LP64, Opus on). Not measured again at 6f9adc3.

| virtual / real voices | 979a121 | 41765be | difference | formula |
| --- | --- | --- | --- | --- |
| 1024 / 128 (default) | 623 calls, 95,506,428 B | 625 calls, 95,609,476 B | +2, **+103,048** | 103,048 |
| 4096 / 512 | 172,889,916 | 173,275,588 | +385,672 | 385,672 |
| 256 / 32 | 76,160,556 | 76,192,948 | +32,392 | 32,392 |
| 1024 / 256 | 116,556,732 | 116,688,452 | +131,720 | 131,720 |
| 2048 / 128 | 100,250,620 | 100,419,204 | +168,584 | 168,584 |

The last two sizes are not in the documents. The sizes that differ are the ones §7.2 lists. The documents are right.

## Mutations

In a separate worktree, reverted after each; none committed. "Fixer" = the implementer's tests, "mine" = `indep_final_fixes_test` of the module. Configuration: gcc Debug with tool-core, where nothing else is said. Numbers 1–26 are on 41765be; 6, 7, 12 and 20 were run again on b47f28d, and the table shows that result; 27–31 are on b47f28d. This is the state of round 2; the table at the last code head, e3b27f3, is in the last section and replaces it.

| # | mutation | fixer | mine |
| --- | --- | --- | --- |
| 1 | core-3 reverted (bits only) | caught | caught (core, live link) |
| 2 | core-3 compares with `==` | **not caught** | caught (core, live link) |
| 3 | core-3: `transitionSeconds` alone on its bits | caught | caught (core, live link) |
| 4 | livelink-1 reverted | caught (core, record) | caught (core, live link) |
| 5 | livelink-1: early return for the same slot | caught (core, record) | caught (core, live link) |
| 6 | livelink-1: skip a slot by its value alone (`core-2`) | **not caught** | caught (core; not in round 1) |
| 7 | livelink-1: never skip a settled slot | not caught | not caught (a) |
| 8 | livelink-1: fades start at the old target | caught | caught (core) |
| 9 | item 20 reverted, clang 18 Release | caught (core, record) | caught (core, live link) |
| 9 | item 20 reverted, gcc Release and gcc Debug | caught (core) | caught (core, sums only) |
| 10 | item 20: plain float → double in the sum (gcc Debug, clang Release) | caught | caught |
| 11 | item 20: plain float → double for a tiny player offset (both) | caught | caught |
| 12 | item 20: a zero sum takes the player's sign | caught | caught (not in round 1) |
| 13 | api-2 reverted | caught | caught |
| 14 | api-2 compares bits only | caught | caught |
| 15 | api-2: only the `SetOutputLatency` decision reverted | caught | caught |
| 16 | livelink-3 reverted | caught | caught |
| 17 | livelink-3 one too many | caught | caught |
| 18 | tooling-1 reverted (no range) | caught | caught |
| 19 | tooling-1: upper, and separately lower, bound one ulp off | caught, caught | caught, caught |
| 20 | tooling-1: range compared in the thread's own mode | caught (not in round 1) | caught (not in round 1) |
| 21 | tooling-2: the line before 19d | caught | caught |
| 22 | platform-4 reverted | caught | caught |
| 23 | platform-4: RESUMED after a failed start | caught | caught |
| 24 | platform-4: the end ignores `wantRunning` | caught | caught |
| 25 | `ApplyRecordedOutputConfig` writes one more field, with a record (gcc Debug, clang Release) | caught | caught by the fixed test |
| 26 | the same, without a record (both) | **not caught** | caught by the fixed test |
| 27 | item 21 reverted | caught (core, record) | caught (core, live link) |
| 28 | item 22: an unissued state may answer a wait | caught | caught |
| 29 | item 22: an unissued state is replaced by age only | caught | caught |
| 30 | item 22: every seq counts as issued | caught | caught |
| 31 | item 23 reverted | caught | caught |

(a) I read 7 as equivalent: a ramp from a value to the same value gives that value, so no sample can differ. In round 1 I had wrongly read 6 as equivalent too; the review showed the case it matters in, two switches at one clock while suspended.

The new tests against the code of 41765be (before items 21–23), first failing lines:

```
core      :432 the cell holds 80000000, published 00000000 (DAZ 0)
live link :417 written 80000000: 41 states and 0 audio blocks of 41 differ
live link :539 seq q1 + 1: the query q1 + 1 counts as answered
live link :542 seq q1 + 1: the real answer to q1 did not replace it
tool      :125 stageAmount -4.9406564584124654e-324 set to -0 (DAZ 1): 0 undo steps, expected 1
```

and mutation 6: `core :630 settled snapshot 0, 1 rounds: 204798 samples changed after TRANSITIONING cleared`.

Mutation 9 in clang 18 Release also fails `indep_core_output_profile_test` and `api_indep_output_profile_test`, as `STATUS.md` says.

I also tried, outside the tree, a bank with the new snapshot going away in the middle of a fade (at 40, 90 and 150 blocks of a 1 s switch): nothing changed after TRANSITIONING cleared.

I also checked that the test of the create-time clamp can fail: with `LatencyUsable` always true (`api/compose/device_info.cpp:26`), `AnUnusableLatencyAtCreateIsZeroFromTheStart` fails in the statistics, the query and every beat.

## Results

At **6f9adc3** (one run each, `-j4`, nothing else running; gcc 13.3, clang 18):

| configuration | last line of ctest |
| --- | --- |
| gcc Debug | `100% tests passed, 0 tests failed out of 362` |
| clang 18 Debug | `100% tests passed, 0 tests failed out of 362` |
| address + undefined (gcc) | `100% tests passed, 0 tests failed out of 362` |
| thread sanitizer (gcc) | `100% tests passed, 0 tests failed out of 362` |
| gcc Release | `100% tests passed, 0 tests failed out of 362` |
| clang 18 Release (-O3) | `100% tests passed, 0 tests failed out of 362` |
| tool-core, gcc | `100% tests passed, 0 tests failed out of 445` |
| tool-core, clang 18 | `100% tests passed, 0 tests failed out of 445` |

One test is skipped (`platform_device_play_test`), 1 is disabled (4 with tool-core). MinGW: not run by me.

**Praesidium** at 6f9adc3 (base 979a121, clean checkout):

```
{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":1997}
```

Reference run without the Tela units (8fc4710, never pushed; never counted as passed): status passed, findings 0, 214 checks, nativeUnits 214, scope changed; not analysed: `ios_audio_session.mm`, `wasapi_endpoint_info.cpp`, `wasapi_output_device.cpp`, `wasapi_notification_client.cpp`, `macos_devices.cpp`, `macos_device_watch.cpp`, `coreaudio_output_device.cpp`.

## Failures on the way

**My test `AnUnusableLatencyAtCreateIsZeroFromTheStart` (7976b27, fixed in 794069d).** It compares the audible delay of the same beat in two runs, bit by bit. Before the fix: 5 of 100 alone, 15 of 120 four at a time, 1 of 100 under the CI condition; it was on the branch from 41765be to ed65878. I pushed it before the repetition runs, which is where it showed.

- Evidence: in 6 more failing runs the difference was +256 / 48000 s (one block) every time, with the same `clock_sample`.
- Cause: `snd_update` first takes the last published frame and then drains the event ring (`core/src/update.cpp`). My loop called it right after pumping a period, while the audio thread was publishing the next block, so the beat could be new and the frame still one block old. `platform/src/driver_core.cpp` renders and publishes a block before it writes the ring, so once the ring is full nothing is pending. The test now waits for that before every `snd_update`. No check was loosened.
- Not a defect of this task: 979a121 has the same order in `snd_update`, and the value is an estimate ("estimated time", `types.h`). A game can see the same one-block difference. I report it and changed nothing.

**`physics_indep_track`** (on the known list for `:133`; `:113` was added on my message), all at 41765be:

- clang 18 Release, whole suite with `-j2` while other configurations were being built: `:113: f.Ok()`. The second run: 362 of 362.
- gcc Release, whole suite with `-j4`: `:157: f.Ok()`, and in the same run `physics_indep_play` (known list) `indep_play_test.cpp:269: f.Ok()`. The second run: 362 of 362.
- Alone: 5 of 5 pass for both in gcc Release; `physics_indep_track` 200 of 200 in clang Release.
- Comparison with 979a121: `physics/` is unchanged. `f.Ok()` includes the bank load, and `physics/test/phys_rig.hpp:102` waits for it with a fixed 4000 iterations and no yield, so a starved loader thread loses. Among 24 busy loops on two cores in clang Release, 979a121 failed 1 of 25 (`:184: f.Ok()`) and 41765be 0 of 25. I changed nothing.

`core_binaural_load_test.cpp:188`, which the orchestrator saw once, did not fail in any of my runs.

## Repetitions

Failures / runs. CI condition = `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c <one core> <binary>`. gcc Debug; the tool binaries from tool-core. The thread sanitizer configuration has no tool-core, so the tool binaries were not run there.

| binary (code) | alone | 4 at once | CI condition | thread sanitizer |
| --- | --- | --- | --- | --- |
| `indep_core_final_fixes_test` (6f9adc3) | 0 / 100 | 0 / 120 | 0 / 100 | 0 / 20 |
| `api_indep_final_fixes_test` (6f9adc3) | 0 / 300 | 0 / 120, and 0 / 104 with 8 at once | 0 / 300 | 0 / 20 |
| `livelink_indep_final_fixes_test` (6f9adc3) | 0 / 100 | 0 / 120 | 0 / 100 | 0 / 20 |
| `tool_indep_final_fixes_test` (6f9adc3) | 0 / 100 | 0 / 120 | 0 / 100 | not run |
| `platform_indep_final_fixes_test` (41765be) | 0 / 100 | 0 / 120 | 0 / 100 | 0 / 20 |
| `livelink_indep_v12_record_test` (41765be) | 0 / 100 | 0 / 120 | 0 / 100 | 0 / 20 |
| `tool_indep_output_profile_replay_test` (41765be) | 0 / 100 | 0 / 120 | 0 / 100 | not run |

The last three test files have not changed since 41765be. In the CI-condition runs up to four different binaries ran at the same time, each pinned to its own core.

## Not checked

- The Apple glue (not compiled by me), the Windows glue, any real device or sound card, MSVC / clang-cl, 32-bit builds, the Tela screens.
- `UNVERIFIED(` facts themselves; the ALSA standard order; the pinna and head-shadow constants against any source.
- The render-time and binaural figures of acceptance §7.1–§7.3 and D-236: not measured again. The §3 counts (358 / 440) are right for e609b2f and 11fe712; they are now 362 / 445 (registered 363 / 449).
- CI.

## Independent tester: after the third narrow review, T1–T6 (2026-12-24, account B)

Asked for by the last section of `prompts/b-tester-FINAL-fixes.md`. Tests only, in my own files; nothing was removed or loosened. T7, the wrap tests and the new measurement of the whole mutation table came later and have their own sections below.

| # | new check (expected value from) | mutation, and the line it fails on (gcc Debug, tool-core) |
| --- | --- | --- |
| T1 | `CheckNumber`: before the set, `Get` shows NaN (on the bits) for a number the build refuses, else the bits the build writes into the bank; all 35 numbers, DAZ off and on (tooling-1) | `Get` without the range: tool `:140` `stageAmount 1.0000000000000002 (DAZ 0): Get shows 3f800000, expected NaN` |
| T2 | `RetimedFadesStartFromTheCurrentValue`: the level at the start of 12 blocks after the second switch, from the formula of design.md 4.7, within 1e-4 of the plain level. The slope check stays; its comment is corrected | a fade restarts halfway to its old target: core `:660` `block 1: level 0.227380753, expected 0.246246419`; only a third slot does: `:660` `level 0.256512582` |
| T3 | `TheSameMagnitudeWithTheOtherSignIsASwitch`: `latencyOffsetMs` 3 → −3 → 3 → −3, `transitionMs` 1000 → −1 → 1000 → −1: one count, one event, TRANSITIONING; the offset's sign and the time used follow the cell (D-228, bank-format.md) | `SameValue` ignores every sign: core `:448` `latencyOffsetMs -> -3: change_count +0, events +0` |
| T4 | every chain runs with the default capacity and with 3 slots for 3 snapshots; two named chains end on, and leave, the last slot (design.md 4.7) | the loop leaves the last slot out: core `:303` `ends on the last slot: level 0.309359193 …` |
| T5 | `OnlyTheFirstUnissuedStateIsKeptAndSeqZeroIsUnissued` (§9.3) | a second one replaces the first: live link `:584` `seq 6 replaced the one of seq 7`; seq 0 counts as issued: `:584` `seq 0 replaced the one of seq 7` |
| T6 | the live-link offset test compares every published offset with the sum of D-231; the size check stays | the sum leaves the profile out: live link `:333` `policy 2, row -10 ms: published 3ff0000000000000, expected 3fefae147b000000` |

At cce2575 (before the merge with the sanitizer session's test changes): gcc Debug `100% tests passed, 0 tests failed out of 362`; tool-core (gcc) `100% tests passed, 0 tests failed out of 445`; the core and live-link binaries under address + undefined (gcc): passed. Praesidium: the real run `error` (inspection incomplete, the Tela units); the reference run, never counted as passed: passed, findings 0, 218 units. The other configurations were not run as whole suites for this step.

Repetitions, failures / runs (alone; 8 at once; CI condition): the core and live-link binaries in gcc Debug and in clang 18 Release, and the tool binary in tool-core (gcc): 0 / 50, 0 / 80, 0 / 30 each. **The tool binary was not run in clang 18 Release** (no such build with the tool here).

## Independent tester: T7 and the wrap of the 32-bit seq (2026-12-24, account B)

Written from `output_profile_editor.hpp`, `document.hpp`, decision editor-6, §9.3 and `client.hpp`, before I opened the fixer's new tests for items 42 and 43. Tests fa4d01f; nothing was removed or loosened. The whole mutation table on the last head is in the last section.

| test | what it proves | shown to fail (one change at a time, gcc Debug, tool-core) |
| --- | --- | --- |
| tool `LiteralsThatUnderflowADoubleAreRewritten` | `1e-400`, `2e-324`, `0.1e-399` and their negatives in each of the three members, set to the zero of the same sign: the build refuses them, `Get` shows NaN, one undo step, the zero's text, a document that builds; DAZ off and on | `tool/src/document.cpp` of d73c3b7^ (before item 42) in the tree of 7685864: `:144` `stageAmount 1e-400 set to 0 (DAZ 0): 0 undo steps, expected 1`, and so on |
| live link `AnswersAcrossTheWrapKeepTheOrderOfTheQueries` | seqs 0xFFFFFFFE, 0xFFFFFFFF, 1, 2 (0 is skipped): an answer to a query from before the wrap answers its wait; the order stays that of the queries | without `wrapped \|\|`: `:612` `WaitOutputState(a, …)` is false |
| live link `AfterTheWrapTheNextSeqIsTheOldest` | after the wrap a state carrying a seq the client will issue next does not replace the held answer and does not answer the next query | `AgeOf` back to `seqOut - seq`: `:642` `a state of the seq 1 ahead replaced the answer that is held` |

The second wrap test rests on a reading of §9.3: once every non-zero seq has been issued, the next one was last issued a whole round ago, so it is the oldest. The text does not spell that out.

Results:

- 7262c00 (the merge with main dd91f2f): gcc Debug `100% tests passed, 0 tests failed out of 368`; tool-core (gcc) `100% tests passed, 0 tests failed out of 456`. In clang 18 Release only my four non-tool binaries: passed.
- fa4d01f (before that merge): gcc Debug 362 of 362, clang 18 Release 362 of 362, tool-core (gcc) 448 of 448; the live-link binary under address + undefined (gcc): passed. Repetitions (50 alone, 80 with 8 at once, 30 under the CI condition), 0 failures: the live-link binary in gcc Debug and clang 18 Release, the tool binary in tool-core.
- Praesidium, reference only, never counted as passed: 4ef6a74 (before the merge with main) without the Tela units and with a unit for `tool/test/patch_editor_test.cpp` added in the copy: passed, findings 0, 224 units. Without that unit the run ended in `native.configuration-required`, because d73c3b7 changed the file and it had none; 22890e4 has added it. Not run on 7262c00.

## Independent tester: do the binaural info readers meet the writes? (2026-12-24, account B)

`core/test/indep_core_binaural_info_test.cpp`, asked for after `CoreBinaural.InfoIsOneBlocksValues` turned out to depend on scheduling in two ways. Line numbers are those of 87bca6f. Test change 9a92273; no product code.

- **A run without a read that overlaps a write: real.** The writer waited after every block for a read of each reader that started after that block (`:213`-`:225`), so a run without reads could not pass. Nothing asked for a read during the write itself. With a counter of the retries put into a scratch copy of `GetBinauralInfo`, clang 18 Release, 60 runs alone: churn 0 to 7 overlaps a run (median 2), **2 of 60 runs had none and passed**; fast writer 14 to 83 (median 37). gcc Debug, 6 runs: 663 or more.
- **A bound that is reached first: not met.** The writer goes in step with the readers and has no publish bound. Its one bound is 20,000,000 yields for one block (`kMaxYieldsPerBlock`), a named failure. The most measured was 9,703 in the old test (clang 18 Release, 60 runs alone) and 18,827 in an intermediate version of the new one with the bursts (gcc Debug, 1 run). A run at nice 19 next to three busy loops was stopped because it was too slow; it gave no number. The bound is unchanged.

The change: the readers read in bursts of 64 with only the store of the copy in between, and count the writes that fell on two neighbouring reads. Each reader needs 100 (named failure; up to 120 s more for it). The scenes last at least 2 s and 10 s on top of their 240 and 4000 blocks; the fast writer has blocks of 64 frames. All earlier checks and counts stay. In a clang Release build only about one in ten of these hits really made a read retry, which is why the minimum time is needed: with the bursts alone (no minimum time) M13 failed 13 of 20 and M14 6 of 20 there.

| `WP-07.md` mutation, 20 runs each | gcc Debug | clang 18 Release |
| --- | --- | --- |
| M13, the retry removed | 20 / 20 | 20 / 20 (both scenes each time) |
| M14, `voices_full` read outside the retry | 20 / 20 | 20 / 20 (by the fast writer; 2 to 25 mixed reads a run) |

These rates were measured on an otherwise idle machine only. Under load the clang 18 Release rates of this version are lower; the section on T10 has them, and those of the old test.

Failures / runs of the changed test: alone 0 / 200, next to `core_binaural_load_test`, `core_fx_load_test` and `core_g4_load_test` (gcc Debug, in a loop, under `nice`) 0 / 200; each 100 in clang 18 Release and 100 in gcc Debug. The fewest hits of a reader: alone 252, loaded 100, which is the minimum itself, so there the additional blocks were used. CI condition on one core: 1 run in each of the two, passed. Thread sanitizer (gcc): 3 runs, no report.

87bca6f with this change: gcc Debug `100% tests passed, 0 tests failed out of 368`; tool-core (gcc) `100% tests passed, 0 tests failed out of 456`. Praesidium, reference only, never counted as passed: this one file against 87bca6f: passed, findings 0, 1 unit. The binary now takes about 12 s instead of 1 to 3 s, and more on one core.

The whole mutation table on the last head is in the last section.

## Independent tester: T8, two tool tests that were stubs on Windows (2026-12-24, account B)

Commit ec48c60. Both files used `<unistd.h>` only for the process id in a temporary directory name, so `cmake/SonusModule.cmake` replaced them by skip stubs on Windows. They now use `tooltest::ProcessId()` of `tool/test/test_process_id.hpp`. No check, expected value or wait bound changed.

| file | before (lines of 809e6bd) | after |
| --- | --- | --- |
| `tool/test/indep_output_profile_editor_test.cpp` | `:34` `#include <unistd.h>`; `:178` `::getpid()` | `:42` `#include "test_process_id.hpp"`; `:177` `tooltest::ProcessId()` |
| `tool/test/indep_output_profile_replay_test.cpp` | `:28` `#include <unistd.h>`; `:569` `::getpid()` | `:39` `#include "test_process_id.hpp"`; `:568` `tooltest::ProcessId()` |

- Tool-core, gcc Debug, clang 18 Debug and clang 18 Release: 23 of 23 and 10 of 10, no compiler warning. Whole tool-core suite in gcc Debug: `100% tests passed, 0 tests failed out of 456`.
- MinGW-w64 (cross, `SND_WERROR=OFF`, `SND_CODEC_OPUS=OFF`): both are no longer in the list of skipped tests, and both objects compile. There are warnings for `%zu` in the messages of the checks (MinGW's own printf formats). **Not linked and not run**: the link ends in `tests/framework/src/test_main.cpp:30`, `undefined reference to __imp__set_abort_behavior`, with the Debian MinGW runtime; that file is not part of this change.
- cl / clang-cl and a run on Windows: not checked (未確認).
- Praesidium, reference only, never counted as passed: the two files against 809e6bd: passed, findings 0, 2 units.

## Independent tester: T9, the stored seq again, seq 0, and seq 0 after the wrap (2026-12-24, account B)

Test d486acb on a09a338, in `livelink/test/indep_final_fixes_test.cpp`; nothing existing was changed. The expected values are from the comments above `LatestOutputState` and `WaitOutputState` in `client.hpp` and from §9.3. I did not read the fixer's new tests; I had the lines of `client.cpp` that the mutations change in view while writing.

| test | what it proves | mutation in `livelink/src/client.cpp`, and the first line that fails |
| --- | --- | --- |
| `ASecondStateOfTheStoredSeqReplacesTheFirst` | a second and a third state of the stored, issued seq replace it for `LatestOutputState` and `WaitOutputState(q)`; the answer to an older query after them does not; without and with the wrap | `<=` to `<` between the two ages: `:669` `state 2 of the stored seq did not replace it (state 1, wrap 0)` |
| `WaitingForSeqZeroIsFalse` | `WaitOutputState(0, …)` is false with nothing stored and with an issued state stored, and not before its timeout; without and with the wrap | the `if (seq != 0u)` made unconditional: `:694` `seq 0 was answered by the state of seq 2 (wrap 0)` |
| `SeqZeroIsStillUnissuedAfterTheWrap` | after the wrap a state of seq 0 does not replace the held answer and answers no query. The held answer is one to the query 0xFFFFFFFF: with an answer issued after the wrap the mutation would not show, because 0 is older than it by the numbers too | `Issued` as `wrapped \|\| (seq != 0u && seq < seqOut)`: `:719` `a state of seq 0 replaced the answer that is held (state 71)` |

Each mutation was made alone, in gcc Debug and in clang 18 Release: in both it fails its own test and no other test of the binary; without a mutation 12 of 12 pass. The line numbers are those of gcc Debug.

- Repetitions, failures / runs, in gcc Debug and in clang 18 Release each: alone 0 / 50, 8 at once 0 / 80, CI condition 0 / 30. Address + undefined (gcc): passed. No compiler warning.
- d486acb: gcc Debug `100% tests passed, 0 tests failed out of 368`; tool-core (gcc) `100% tests passed, 0 tests failed out of 456`.
- Praesidium, reference only, never counted as passed: this file against a09a338: passed, findings 0, 1 unit.

## Independent tester: T11 and T12, the last snapshot slot and the moment of the wrap (2026-12-24, account B)

Tests 6ba5774 on cef8dae, from design.md 4.7 and livelink-protocol.md §9.3. No existing check was removed or changed.

| # | new check | mutation (made alone), and the first line that fails (gcc Debug) |
| --- | --- | --- |
| T11 | core `SlotFreedDuringAFadeAndTakenAgain`: the scene runs with the default capacity and with one slot (the two snapshots are never loaded together). New: right after the second bank has taken the slot, with no profile selecting its snapshot, the level is the plain one within 1e-4 | `OutputProfileSnapshotFreed`: `if (slot + 1u >= im.cfg.snapCap) return;` → `:604` `1 slots, frame 0: level 0.258814663 after the slot was taken again, plain 0.309359193` |
| T12 (a) | live link `TheLastSeqIsIssuedAsSoonAsItsQueryIsSent`: the answer to the query 0xFFFFFFFF, before the client sends anything else, answers it | `NextSeq`: `if (seqOut == 0u) { seqOut = 1u; wrapped = true; }` and the line `if (seqOut == 0u) wrapped = true;` removed → `:739` `the answer to the seq 0xFFFFFFFF did not answer its query` (the test of (c) fails too, `:759`) |
| T12 (b) | no new test: `SeqZeroIsStillUnissuedAfterTheWrap` of T9 | `return wrapped \|\| (seq != 0u && seq < seqOut);`, nothing else changed → `:719` `a state of seq 0 replaced the answer that is held (state 71)` |
| T12 (c) | live link `TheLastSeqIsNotIssuedBeforeItsQuery`: a state of 0xFFFFFFFF that comes before that query, with nothing held, stays readable and never answers it | `if (seqOut == 0u \|\| seqOut == 0xFFFFFFFFu) wrapped = true;` → `:757` `a state from before the query 0xFFFFFFFF answered it` |

Each mutation is caught in gcc Debug and in clang 18 Release, by the tests named and no other of the two binaries.

- Both binaries, in gcc Debug and in clang 18 Release each, failures / runs: alone 0 / 50, 8 at once 0 / 80, CI condition 0 / 30. Address + undefined (gcc): passed. No compiler warning.
- 6ba5774: gcc Debug `100% tests passed, 0 tests failed out of 368`; tool-core (gcc) `100% tests passed, 0 tests failed out of 456`.
- Praesidium, reference only, never counted as passed: the two files against cef8dae: passed, findings 0, 2 units.

## Independent tester: T10, the binaural info readers under load (2026-12-24, account B)

Commit 2a231f4, merged as e3b27f3; only `core/test/indep_core_binaural_info_test.cpp` changed. The review showed that my version of 9a92273 was worse than the old test in clang 18 Release on a busy machine. The table confirms it next to 3 busy loops (M13 19 against 20 of 20, M14 12 against 19). Next to 3 heavy test binaries it was not worse than the old test, but missed M14 in 6 of 20 runs.

Cause: in 9a92273 the value returned by `GetBinauralInfo` was copied into the burst array between two reads, and that copy takes time in which no read runs. The new version builds the returned value directly in the array element (placement new), so there is no copy. No check, count or bound changed.

Caught / runs. "Old" = 9a92273^, "9a92273", "new" = 2a231f4; the product code is the same except for the mutation. In brackets: mixed reads of the fast writer in one run, lowest / median / highest. The versions took turns, so each met the same load. Measured on a virtual machine with 4 cores, Intel Xeon at 2.10 GHz.

| condition | mutation | old | 9a92273 | new |
| --- | --- | --- | --- | --- |
| clang 18 Release, idle | M13 | 19 / 20 (0 / 3 / 11) | 20 / 20 (13 / 59 / 110) | 20 / 20 (2029 / 3017.5 / 4961) |
| clang 18 Release, idle | M14 | 13 / 20 (0 / 1 / 2) | 20 / 20 (4 / 16 / 30) | 20 / 20 (302 / 522.5 / 719) |
| clang 18 Release, next to 3 busy loops | M13 | 20 / 20 (5 / 13 / 26) | 19 / 20 (0 / 3.5 / 10) | 20 / 20 (84 / 111.5 / 134) |
| clang 18 Release, next to 3 busy loops | M14 | 19 / 20 (0 / 2 / 8) | 12 / 20 (0 / 1 / 3) | 20 / 20 (18 / 25 / 41) |
| clang 18 Release, next to 3 heavy test binaries | M13 | 20 / 20 (1 / 5 / 9) | 20 / 20 (0 / 7 / 14) | 20 / 20 (120 / 203.5 / 371) |
| clang 18 Release, next to 3 heavy test binaries | M14 | 10 / 20 (0 / 0.5 / 3) | 14 / 20 (0 / 1 / 8) | 20 / 20 (12 / 41 / 96) |
| gcc Debug, idle | M13 | 20 / 20 (12 / 24.5 / 319) | 20 / 20 (527 / 1141.5 / 1687) | 20 / 20 (603 / 1057 / 1742) |
| gcc Debug, idle | M14 | 17 / 20 (0 / 3 / 6) | 20 / 20 (16 / 90 / 183) | 20 / 20 (24 / 103.5 / 205) |

The heavy binaries were `core_binaural_load_test`, `core_fx_load_test` and `core_g4_load_test` (gcc Debug, in a loop, under `nice`). In all 480 runs the exit code and the mixed reads agree: every failing run had at least one, no passing run had any. 20 of 20 is what was measured, not a proof that the test can never miss one.

Seconds for one run, lowest / median / highest (M13 and M14 together, 40 runs a cell):

| condition | old | 9a92273 | new |
| --- | --- | --- | --- |
| clang 18 Release, idle | 0.6 / 0.7 / 1.0 | 12.1 / 12.1 / 12.1 | 12.1 / 12.1 / 12.1 |
| clang 18 Release, next to 3 busy loops | 11.2 / 20.3 / 25.3 | 12.0 / 20.4 / 27.8 | 12.1 / 18.4 / 26.9 |
| clang 18 Release, next to 3 heavy test binaries | 1.5 / 3.5 / 4.7 | 12.0 / 12.0 / 12.1 | 12.0 / 12.0 / 12.1 |
| gcc Debug, idle | 3.0 / 3.3 / 5.5 | 12.1 / 12.1 / 12.1 | 12.1 / 12.1 / 12.1 |

What shows that the copy is the cause (clang 18 Release, mixed reads of the fast writer in one run, 3 or 4 runs each; separate from the table above):

| condition | mutation | old | 9a92273 | new | new, but one read at a time |
| --- | --- | --- | --- | --- | --- |
| 3 busy loops | M13 | 9 to 19 | 1 to 4 | 94 to 196 | 1 to 3 |
| 3 busy loops | M14 | 1 to 4 | 0 to 1 | 20 to 29 | 0 to 6 |

On an idle machine, M13, 3 runs: new 2009 to 3107; new with the copy put back 95 to 121. The compiled loop of 9a92273 copies the 44 bytes with three 16-byte loads from the temporary that was just written. That those loads wait for the stores is my inference; only the effect of the copy is measured.

The unmutated test, 2a231f4:

- Failures / runs, gcc Debug and clang 18 Release each: alone 0 / 50, 8 at once 0 / 80, CI condition 0 / 30 (four at a time, each on its own core). Thread sanitizer and address + undefined (gcc): 3 runs each, no report. No compiler warning.
- gcc Debug `100% tests passed, 0 tests failed out of 368`; tool-core (gcc) `100% tests passed, 0 tests failed out of 456`. Praesidium, reference only, never counted as passed: this one file: passed, findings 0, 1 unit.

On one core (the CI condition; four runs at a time, each on its own core), new version only: M13 and M14 caught in 20 / 20 each, in clang 18 Release (mixed reads of the fast writer 129 / 162 / 216 and 31 / 41 / 68) and in gcc Debug (519 / 554.5 / 591 and 228 / 268 / 305). A run takes 55 to 60 s there. The old version and 9a92273 were not measured on one core.

## Independent tester: the whole mutation table at e3b27f3 (2026-12-24, account B)

e3b27f3 is the last head with a code change. 50 mutations of the product code, one at a time, in a separate worktree, reverted after each; none committed. "gcc Debug" is the tool-core build; "clang Release" is clang 18. Where a configuration is not listed, the mutation was not run there. For each mutation the test binaries of the module it touches were run once, not the whole suite.

Numbers 1–31 are those of the section "Mutations". "Mine" = my `indep_final_fixes_test` of the module, `indep_core_binaural_info_test` (48, 49) and `indep_v12_record_test` (25, 26, with the test I fixed). The other independent tests that also ran are not in the table. The line is the first one that fails in that binary.

| # | mutation | configuration | implementer's tests | mine, first failing line |
| --- | --- | --- | --- | --- |
| 1 | core-3 revert: bits only | gcc Debug | core, live link | core `:350`, live link `:387` |
| 2 | core-3: compare with == | gcc Debug | **not caught** | core `:398`, live link `:395` |
| 3 | core-3: transitionSeconds on bits only | gcc Debug | live link | core `:350`, live link `:387` |
| 4 | livelink-1 revert: old RampSnapshot | gcc Debug | core, record | core `:300`, live link `:265` |
| 5 | livelink-1: early return for the same slot | gcc Debug | core, record | core `:300`, live link `:265` |
| 6 | livelink-1: skip when the value is at the target | gcc Debug | **not caught** | core `:716` |
| 7 | livelink-1: never skip a settled slot | gcc Debug | **not caught** | **not caught** (a) |
| 8 | livelink-1: ramps start from the old target | gcc Debug | core | core `:657` |
| 9 | item 20 revert: two returns | gcc Debug | core | core `:836`, live link `:333` |
| 9 | item 20 revert: two returns | clang Release | core, record | core `:818`, live link `:330` |
| 9 | item 20 revert: two returns | gcc Release | core | core `:836`, live link `:333` |
| 10 | item 20: plain float to double | gcc Debug | core | core `:836` |
| 10 | item 20: plain float to double | clang Release | core | core `:838` |
| 11 | item 20: plain float to double, tiny player | gcc Debug | core | core `:836` |
| 11 | item 20: plain float to double, tiny player | clang Release | core | core `:838` |
| 12 | item 20: a zero sum takes the player's sign | gcc Debug | core | core `:836`, live link `:333` |
| 12 | item 20: a zero sum takes the player's sign | clang Release | core | core `:838`, live link `:335` |
| 13 | api-2 revert: == and != | gcc Debug | api | api `:95` |
| 14 | api-2: bits only | gcc Debug | api | api `:138` |
| 15 | api-2: only the SetOutputLatency decision | gcc Debug | api | api `:103` |
| 16 | livelink-3 revert: seqOut - seq | gcc Debug | live link | live link `:642` |
| 17 | livelink-3: one too many | gcc Debug | live link | live link `:524` |
| 18 | tooling-1 revert: no range | gcc Debug | values | tool `:140` |
| 19 (upper) | tooling-1: upper bound one ulp too high | gcc Debug | values | tool `:140` |
| 19 (lower) | tooling-1: lower bound one ulp too low | gcc Debug | values | tool `:140` |
| 20 | tooling-1: range compared in the thread's mode | gcc Debug | values | tool `:140` |
| 21 | tooling-2 revert: the line before 19d | gcc Debug | router | tool `:435` |
| 22 | platform-4 revert: start whatever is lost, always commit | gcc Debug | platform | platform `:49` |
| 23 | platform-4: RESUMED after a failed start | gcc Debug | platform | platform `:49` |
| 24 | platform-4: the end ignores wantRunning | gcc Debug | platform | platform `:48` |
| 25 | ApplyRecordedOutputConfig writes one more field | gcc Debug | record | live link v12 record `:333` |
| 25 | ApplyRecordedOutputConfig writes one more field | clang Release | record | live link v12 record `:333` |
| 26 | ApplyRecordedOutputConfig (no record) writes one more field | gcc Debug | **not caught** | live link v12 record `:333` |
| 26 | ApplyRecordedOutputConfig (no record) writes one more field | clang Release | **not caught** | live link v12 record `:333` |
| 27 | item 21 revert: the selection is not stored | gcc Debug | core, record | core `:481`, live link `:426` |
| 28 | item 22: an unissued state may answer a wait | gcc Debug | live link | live link `:555` |
| 29 | item 22: an unissued state is replaced by age only | gcc Debug | live link | live link `:558` |
| 30 | item 22: every seq counts as issued | gcc Debug | live link | live link `:555` |
| 31 | item 23 revert: numbers compared by value | gcc Debug | values | tool `:144` |
| 32 | T1: Get without the range | gcc Debug | **not caught** | tool `:140` |
| 33 | T2: a fade restarts halfway to its old target | gcc Debug | core | core `:673` |
| 34 | T2: only a third slot restarts halfway | gcc Debug | **not caught** | core `:673` |
| 35 | T3: the sign of every value is ignored | gcc Debug | **not caught** | core `:448` |
| 36 | T4: the last slot is left out | gcc Debug | **not caught** | core `:303` |
| 37 | T5: a second unissued state replaces the first | gcc Debug | live link | live link `:584` |
| 38 | T5: seq 0 counts as issued | gcc Debug | live link | live link `:584` |
| 39 | T6: the sum leaves the profile out | gcc Debug | core | core `:836`, live link `:333` |
| 40 | item 42 revert: strtod | gcc Debug | values, patch editor | tool `:144` |
| 41 | item 43 revert: without wrapped | gcc Debug | live link | live link `:612` |
| 42 | T9 e: < between the ages | gcc Debug | live link | live link `:669` |
| 43 | T9 f: seq 0 is a query | gcc Debug | live link | live link `:694` |
| 44 | T9/T12 b: seq 0 issued after the wrap | gcc Debug | live link | live link `:719` |
| 45 | T11: freed last slot kept | gcc Debug | **not caught** | core `:604` |
| 46 | T12 a: wrapped one frame late | gcc Debug | **not caught** | live link `:739` |
| 47 | T12 c: wrapped one seq early | gcc Debug | **not caught** | live link `:757` |
| 48 | M13: the retry removed | gcc Debug | core binaural | binaural info `:291` |
| 48 | M13: the retry removed | clang Release | core binaural | binaural info `:275` |
| 49 | M14: voices_full outside the retry | gcc Debug | core binaural | binaural info `:275` |
| 49 | M14: voices_full outside the retry | clang Release | core binaural | binaural info `:275` |

(a) Equivalent as I read it: a ramp from a value to the same value gives that value, so no sample can differ. No test can catch it.

- **Every fix undone alone** is caught by at least one of my tests and one of the implementer's: core-3 (1), livelink-1 (4), item 20 (9), api-2 (13), livelink-3 (16), tooling-1 (18), tooling-2 (21), platform-4 (22), item 21 (27), item 22 (30, the whole rule off; 28 and 29 take parts of it out), item 23 (31), item 42 (40), item 43 (41).
- **What only my tests catch**: the rows with "not caught" in the implementer's column, except 7.
- 48 and 49 were run once each here; their rates over 20 runs are in the section on T10.
