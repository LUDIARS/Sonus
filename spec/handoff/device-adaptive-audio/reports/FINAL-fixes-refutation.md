# 最後の直しの差分への反証: 結果の原文

対象のコミット: 11fe712（最後の差分全体への反証のあとの直し。項目 1〜20）。基準 110e3e1、範囲は `git diff 110e3e1 11fe712`（`spec/handoff/` を除く）。観点ごとに 1 人が差分と木を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語と日本語が混じる）。2026-12-23 21:1x UTC に始め、22:0x UTC に終わった。4 つの観点とも結果を返し、指摘 14 件はどれも反証の側が判定した（未検証 0 件）。

整理したものと統括の判断は `../STATUS.md` 5 節「最後の直しの差分への反証」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/fixes/`）にあって、ブランチには入れていない。独立テストの追加（7976b27）は、この反証の対象に入っていない（並行して書かれた）。

## 観点: core（core と api の直し: ゼロの符号とサブノーマルの比べ、切り替えが続くときのスナップショットのフェード、FTZ/DAZ とコンパイラをまたぐ遅延の補正）

### 確かめて問題が無かったこと

Scope: git diff 110e3e1 11fe712 -- core api dsp (dsp: comment only). Nothing in the worktree was changed; everything I wrote is under /home/user/sonus-refute/scratch/fixes/review-core/. No fact from the user's memory was used.

Item 20 (EffectiveOffset)
- Standalone harness on the product text (lines 54-86 verbatim), 137,895 input triples x 8 results (MXCSR off / DAZ / FTZ / both, noinline and inlined call) for all 3 policies; profiles: +-0, float subnormals, FLT_MIN, near +-1, ms/1000 values, random; players: +-0, subnormals, DBL_MIN, around 2^-149 and 2^-126, +-1, random, per-profile cancellations (-x, neighbours, -x/2). Compared with an exact rational reference (Python fractions, round to nearest even): 0 mismatches with g++-13 -O0, -O3 and clang++-18 -O0, -O1, -O2, -O3; the six outputs are byte-identical (md5 123975f4...). Sensitivity: the 110e3e1 function gives 36,528 mismatches with clang -O3 and 11,628 with gcc -O3.
- Through the real library (SetOutputProfileRowsForTesting + SetOutputLatencyOffset + RenderBlock + state): 11,538 cases, 0 mismatches against the reference in gcc Debug, gcc Release and clang 18 Release; the three outputs are byte-identical.
- Comment statements: FloatToDoubleExact exact; \"x + tiny rounds to x\" true in round-to-nearest; zero-sign rule equals IEEE; \"never a subnormal result\" true; folding gives the same bits for a normal player. Only the 2^-201 number is wrong (finding 4).
- NaN/inf cannot reach it: player checked finite and in [-1, 1] at c_api_profile.cpp:52, recorder.cpp:1026-1029, output_profile.cpp variant 4, livelink command_check.cpp:121-125; profile offset is Clamp(Finite(x, 0), -1, 1) decided on bits.
- No product code changes the rounding mode (grep; only platform/src/cpu.cpp sets FTZ/DAZ).
- No second computation of profile + player exists: record/replay carries the player's bits and goes through the same function; the live link OutputState is the same status. timing_latency_seconds adds the device latency by plain arithmetic (decided in STATUS.md, not reported).
- Test fails without the fix: full revert -> LatencyOffsetSumDoesNotDependOnDaz fails in gcc Debug (33 lines) and clang Release (47 lines); four partial mutants (cast instead of FloatToDoubleExact, zero sign, subnormal branch off, cast inside it) are all caught in both builds.

Item 1 (SameValue) and item 2 (SameLatency)
- Bit logic checked for +-0, subnormals, normals; NaN never reaches SameLatency (RefreshDeviceInfo keeps only usable values).
- Tests fail without the fix: SameFields reverted -> SignOfAZeroCellIsNoSwitch 54 failed lines; each single field reverted -> 18 lines each. Item 2: `==` in SameDeviceState -> api_output_device_test.cpp:1326/:1327; `!=` at line 218 -> :1334/:1336; plain bit compare -> :1343/:1344 (gcc Debug and clang Release).
- Siblings: pattern search over core, api, dsp, contract found no other compiler-foldable `(cond ? zero : a) + b` on a published value and no other DAZ-sensitive compare on the values that reach the api latency checks.
- Both changed files compile without diagnostics with clang++-18 -O0 and x86_64-w64-mingw32-g++ -O2 (build's own flags).

Item 3 (RampSnapshot)
- Tests fail without the fix: full revert and \"old early return kept\" -> OlderSnapshotFadesEndWithTheLastSwitch (:1748, :1751) and LivelinkV12Record.OlderSnapshotFadeEndsBeforeAMidRunRecording (:1057, 49 of 49 blocks).
- My scenarios on the product (gcc Debug and clang Release, same output): a game-started 1.5 s snapshot fade is untouched by three profile switches (0 of 226,304 samples differ from the control); a game fade on the same snapshot the profile uses: worst deviation 8.9e-08; 60 random chains over 6 rows / 2 snapshots / transition times {0.02, 1, 0, 3, 0.3, inherit}: constant after TRANSITIONING + 1 block, right final level, largest sample step/ref 0.00195 (old code: 11 of 60 chains bad); bank of a fading snapshot unloaded mid-chain and reloaded: right levels, flags 0x0, no stuck slot; zero transition frames (short_fade_ms 0) covered by the chains with time 0.
- Record/replay: recording started 0, 1, 2 blocks after TRANSITIONING clears, single switch and chain: lostState 0, 0 of 49 recorded blocks differ (old code: chain 49 of 49).
- Cost, Release, block of a switch vs plain block (median): snapCap 64: gcc 13.6 vs 13.2 us, clang 15.9 vs 15.5 us; 4096: 18.6 vs 12.0 / 22.3 vs 15.7; 65535 (the limit): 114 vs 13 us (max 284 us), about 2 % of a 5.33 ms block, once per switch. The loop is bounded by snapCap and allocation free (by reading).
- The fixer's note that Refresh with slot -> none re-times ramps without TRANSITIONING: not reachable by my reading (OutputProfileSnapshotFreed sets snapSlot to none exactly where the slot is removed).

Documents: design.md 4.7's added sentence matches the code (also for the late-bank Refresh, where TRANSITIONING is extended to the same end); CONTRACTS.md D-231 unchanged and not contradicted.

Suites at 11fe712: the filter output_profile|output_device|output_stage|v12|oprf|binaural|device_profile|api_indep_output|acceptance with -j2: gcc Debug 49/49, gcc Release 39/39, clang 18 Release all but livelink_indep_v12_record_test (the known padding item).

### 確かめていないこと

- Whole suite: not run (only the profile / device / live link v1.2 subsets above, -j2).
- Sanitizer and valgrind runs of my harnesses: not run. The clang -O3 assembly of the product's EffectiveOffset was not read; behaviour was checked through the library instead.
- MSVC / clang-cl, Apple clang, 32-bit x86 (x87) and ARM (FPCR FZ): no such compiler or host here. The MinGW check was compile only.
- A directed rounding mode set by the game on the thread that renders: not tested. There \"x + tiny = x\" would differ from an IEEE add; the brief asks only for independence from compiler, optimisation and FTZ/DAZ.
- Item 2 on a real OS device thread (WASAPI etc.): not run; only through the test backend and the host report path.
- TransitionFrames narrows a double to float; whether a subnormal transition time with short_fade_ms 0 could differ across compilers was not tested (code the fixes did not touch).
- The tool's own candidate reader (tool/src/output_profile_editor.cpp:420, the same ms/1000 division) and the tool's compare of cell values are outside this lens.
- Finding 1's fix variant and finding 2's mutant were run in gcc Debug only.
- No findings were dropped (4 reported, limit 8).

### 指摘 core-1: Item 1 (core-3): after a sign-only write the published stage_amount keeps the old zero, so a mid-run recording replays with a different state in every block (new with the fix)

- 重さ（指摘した側）: minor
- 場所: `core/src/output_profile.cpp`:445
- 反証の側の判定: confirmed（重さ minor）

**Claim.** With SameValue, a live write that only flips the sign of the zero in the OPRF stageAmount cell takes the last branch of the classification (output_profile.cpp:444-446, `Refresh(im, offset)`), which does not store r in p.active. The published stage_amount keeps the sign of the last real switch while the cell (and the start cell of a recording) holds the new sign. A replay of a mid-run recording made after such a write applies the start cell, switches to the row and publishes the cell's sign, so stage_amount differs by bits in every recorded block, with lostState 0 and ReproducesRecordedRun() true. spec/interface/livelink-protocol.md:451 (9.5) says that for a recording not started inside a transition the other fields of the state agree; the tests compare the state with memcmp (livelink/test/livelink_v12_common.hpp:197-199). At 110e3e1 (bit compare, the flip was a switch) the same scenario replays with 0 differing blocks, so this mismatch is new with the fix. The fixer knew the sign is not followed (reports/FINAL-fixer.md:115: the verifier's optional `p.active = r` "was not done") but did not record the replay consequence, and the sentence there ("the published sign stays the one of the last real switch until the next one") is not true for latency_offset_seconds, which follows the cell at once because EffectiveOffset gets the new r. No sound changes (audio differences 0); only the sign bit of a published zero.

**Evidence.** All run on the gcc Debug build (wt/final/build libraries, test object replaced by my copy of livelink_v12_record_test.cpp with one added test).
1) Product at 11fe712: `rec_variant_build --filter RevRecord.ZeroSignCellThenMidRunRecording` prints
  cell 80000000: before the recording change_count 2 -> 2, flags 0x0, published stage_amount 00000000
  cell 80000000: lostState 0, conditions 0x4, reproduces 1; StateDifferences (change_count and transition_seconds ignored) 49 of 49 blocks; audio differences 0; first recorded block stage_amount: recorded 00000000, replayed 80000000
  cell 00000000: ... 49 of 49 blocks ... recorded 80000000, replayed 00000000
2) Same test with the pre-fix SameFields (mut/m1_full_build/output_profile.cpp.o linked first): change_count 2 -> 3, StateDifferences 0 of 49 blocks, recorded 80000000 / replayed 80000000 (and 00000000 / 00000000).
3) Core only (lib/lib_harness.cpp `Rev.ZeroSignFlipPublishes`, row DEVICE_PLUS_OFFSET, player -0, then the three float cells flipped +0 -> -0): before: change_count 1 flags 0x0 stage_amount 00000000 latency_offset 0000000000000000; after: change_count 1 flags 0x0 stage_amount 00000000 latency_offset 8000000000000000; OutputProfile events +0. So one published field follows the cell and the other does not.
4) Fix variant (`p.active = r;` before `Refresh(im, offset);` in that branch, mut/fix1_active.py): the record test gives change_count 2 -> 2 and 0 of 49 blocks differ for both zeros; relinked existing tests all pass: core_output_profile_test 36/36, livelink_v12_output_test 29/29 (includes SignOfAZeroCellIsNoSwitch), livelink_v12_record_test 17/17, indep_core_output_profile_bank_test 14/14, indep_core_output_profile_test 43/43, integration_indep_output_profile_pipeline_test 2/2.

**Reproduction.** cd /home/user/sonus-refute/scratch/fixes/review-core/rec && ./build_rec.py build && ./rec_variant_build --filter RevRecord.ZeroSignCellThenMidRunRecording (test at rec_variant.cpp:1310). Pre-fix: ./build_rec.py build /home/user/sonus-refute/scratch/fixes/review-core/mut/m1_full_build/output_profile.cpp.o ; fix variant: ./build_rec.py build /home/user/sonus-refute/scratch/fixes/review-core/mut/fix1_active_build/output_profile.cpp.o (each prints the path of the binary to run with the same filter). Core-only: /home/user/sonus-refute/scratch/fixes/review-core/lib/lib_harness_build --filter Rev.ZeroSignFlipPublishes

**Suggested fix.** In the last branch of the classification (core/src/output_profile.cpp:444-446) store the selection before refreshing: `p.active = r; Refresh(im, offset);`. SameResolved holds there, so only the sign of a zero in the three floats can differ (every member of Resolved and Fields is covered by SameResolved). This is the verifier's optional advice (reports/FINAL-refutation.md:270); it does not normalise -0 and does not touch the owner's open decision. Add a record test (live sign-only write of stageAmount, mid-run recording, replay, states compared bit for bit). If the owner prefers to leave the code, state the limit in livelink-protocol.md 9.5 and correct FINAL-fixer.md:115 for latency_offset_seconds.

**Verifier (corrected claim).** The finding holds as written; every cited line is right (core/src/output_profile.cpp:444-446, livelink/test/livelink_v12_common.hpp:197-199, spec/interface/livelink-protocol.md:451, reports/FINAL-fixer.md:115, reports/FINAL-refutation.md:270).

At 11fe712 a live write that only flips the sign of a zero in the OPRF stageAmount cell of the active row takes the last branch of the classification, `Refresh(im, offset)`, which does not store r in p.active. PublishStatus publishes p.active.fields.stageAmount, so stage_amount keeps the zero of the last real switch while the cell, and the start Cell of a later mid-run recording, holds the other zero. The replay starts from a fresh System, applies the start Cell, switches from neutral to the row and publishes the cell's zero. So stage_amount differs by its sign bit in every recorded block, with lostState 0, conditions = kReplayMidRun only, ReproducesRecordedRun() true and 0 audio samples differing.

Details the finding leaves out or that I narrowed:
- The only undocumented difference is the sign bit of stage_amount. change_count and transition_seconds also differ in those blocks, but those are the two exceptions section 9.5 names.
- Sign-only writes of the latencyOffsetMs and transitionMs cells cause no replay mismatch. latency_offset_seconds follows the cell at once because EffectiveOffset gets the new r; transition_seconds is the length of the last switch.
- The mismatch is new with item 1. With the real 110e3e1 output_profile.cpp, and with only the SameValue line reverted to a bit compare, the same scenario gives 0 differing blocks.
- It is the same on gcc Debug, gcc Release and clang 18 Release.
- It contradicts livelink-protocol.md 9.5 ("for a recording not started inside a transition the other fields agree"), which the record tests read as bit for bit (memcmp; test comment at livelink_v12_record_test.cpp:952).
- The -0 publication itself is not in question: STATUS.md:272 records the owner's answer that it stays as it is.
- The sentence at FINAL-fixer.md:115 ("the published sign stays the one of the last real switch until the next one") is inaccurate for latency_offset_seconds, which changes on the sign-only write itself.

Reach is small: dev-only LiveLink cell writes, a sign-only write of a zero, then a mid-run recording. No sound changes, and OutputProfile events do not carry stageAmount. Only a bit-for-bit compare of snd_get_output_profile_state sees it.

**Verifier (evidence).** All runs are mine, in /home/user/sonus-refute/scratch/fixes/verify-core/; the worktree is untouched (git status clean, HEAD 11fe712).

Harness: vc_record.cpp includes the worktree's livelink_v12_record_test.cpp for its helpers and adds VcRecord.SignOnlyWriteThenMidRunRecording. Each case sets kindMask to all bits, writes the float cell once (a real switch), writes it again (the write under test), makes a mid-run recording, replays it with the same bank, and prints which state fields differ per block and the start Cell bits read back from the recording. Built with build.py (the test's own compile command, linked against the prebuilt libraries). Run: `./vc_record_cur --filter VcRecord`.

1) Product at 11fe712, gcc Debug (wt/final/build):
- stageAmount +0 -> -0: live run change_count 2 -> 2, flags 0x0, stage_amount 00000000 -> 00000000. Recording start Cell 80000000, lostState 0. Replay conditions 0x4, reproduces 1, bitExact 1, audio samples differing 0. State blocks differing without change_count / transition_seconds: 49 of 49; differing fields "stage_amount transition_seconds change_count". First block: recorded 00000000, replayed 80000000.
- stageAmount -0 -> +0: the mirror image (recorded 80000000, replayed 00000000), 49 of 49.
- Control, -0 written twice: 0 of 49.
- Control, 0.25 -> -0 (a real switch): 0 of 49.
- latencyOffsetMs +0 -> -0 and back, with player offset -0 and DEVICE_PLUS_OFFSET: change_count 2 -> 2; latency_offset_seconds 0000000000000000 -> 8000000000000000 on the write itself (and back); replay 0 of 49.
- transitionMs +0 <-> -0: 0 of 49.

2) Same harness against gcc Release (build-rel) and clang 18 Release (build-clang-rel): both stageAmount cases 49 of 49, recorded/replayed bits as above.

3) Product variants, compiled in scratch with the core's own compile command and linked before libsonus_core.a (gcc Debug):
- var/old.o = `git show 110e3e1:core/src/output_profile.cpp`: sign-only write gives change_count 2 -> 3, stage_amount follows the cell, replay 0 of 49 in all 8 cases.
- var/bitcmp.o = 11fe712 with only SameValue's return changed to `x == y`: same as old, 0 of 49.
- var/fix.o = 11fe712 plus `p.active = r;` before `Refresh(im, offset);` (one added line at 445): sign-only write gives change_count 2 -> 2, flags 0x0, stage_amount 00000000 -> 80000000 (and back); replay 0 of 49 in all 8 cases.

4) Existing tests with var/fix.o (relink.py, gcc Debug): 38 binaries relinked and run, all 0 failed. These are the core output_profile tests (5), api output device/profile tests (5), livelink v12 tests (11, including livelink_v12_output_test 29/29 with SignOfAZeroCellIsNoSwitch and livelink_v12_record_test 17/17), tool output_profile tests (10) and the integration pipeline/acceptance tests (7). The fixer's item-1 test (livelink_v12_output_test.cpp:1510-1579) checks change_count, TRANSITIONING, events and the cell bits; it does not pin the published sign.

5) The reviewer's binaries, re-run (review-core/rec/rec_variant_build, _m1_full_build, _fix1_active_build, filter RevRecord.ZeroSignCellThenMidRunRecording): 49 of 49, 0 of 49 and 0 of 49, as reported.

Derivation: SameResolved covers every member of profile::Resolved (output_profile.hpp:83-90), so in the last branch r and p.active can differ only in the sign of a zero in the three floats. Switch (:230) and Restate (:265) store p.active = r; Refresh (:242-259) does not.

Not run: the fix variant on Release or sanitizer builds; the tool-to-game path end to end.

**Verifier (fixAdvice).** Smallest correct fix: in core/src/output_profile.cpp, in the last branch of the classification (lines 444-446), store the selection before refreshing:

    } else {
      p.active = r;  // SameResolved holds: only the sign of a zero in the three floats can differ
      Refresh(im, offset);
    }

This restores the invariant that held before item 1: p.active is bit for bit the result of the last selection. It makes stage_amount behave like latency_offset_seconds (the published zero follows the cell without a count, TRANSITIONING or an event), does not normalise -0, and so does not touch the owner's recorded decision on the -0 publication. With it, the scenario replays with 0 differing blocks and 38 existing output-profile binaries pass on gcc Debug.

Add a test that fails without the line, for example in livelink_v12_record_test.cpp: live kindMask all bits; stageAmount set to one zero (a real switch) and then to the other zero (change_count unchanged); mid-run recording; replay; StateDifferences(rec, rp, true, true) == 0 and the published stage_amount bits equal the cell after the sign-only write. Run it for both directions.

In the fixer's report, correct the sentence at reports/FINAL-fixer.md:115: latency_offset_seconds already follows the cell at once.

If the code is left as it is instead, state the limit in spec/interface/livelink-protocol.md 9.5: after a sign-only write of a zero stageAmount, the sign of the published stage_amount of a mid-run recording can differ from its replay.

### 指摘 core-2: Item 3 (livelink-1): the `w.to == target` half of the skip condition in RampSnapshot has no test

- 重さ（指摘した側）: minor
- 場所: `core/src/output_profile.cpp`:172
- 反証の側の判定: confirmed（重さ minor）

**Claim.** `if (cur == target && w.to == target) continue;` needs both halves. With only `cur == target` a switch away from a snapshot and back at the same clock (two profile inputs while the system is suspended, the clock does not move) leaves the ramp {from 1, to 0} in place, and the active profile's snapshot fades out after resume. No test of the fixer's set (or any existing one) fails when the second half is removed, so a later simplification of that line would pass the suite.

**Evidence.** Mutant m3_b (line 172 replaced by `if (cur == target) continue;`, recompiled with the build's own command, linked before the archives, gcc Debug): core_output_profile_test 36 test(s) run, 0 failed; livelink_v12_record_test 17 run, 0 failed. My test `Rev.SuspendedSameClockReselect` (Suspend; device -> row with snapshot Quiet settled before; while suspended switch to a row without snapshot and back; Resume): product: `after resume: waited 4 blocks, level/ref 0.251189 (Quiet = 0.251189)` OK; mutant m3_b: `lib_harness.cpp:332: FAILED ... (lhs: 1, rhs: 0.251188643)`, `level/ref 1.000000`. (For comparison: reverting the whole fix, m3_full, and keeping the old early return, m3_d, are both caught by OlderSnapshotFadesEndWithTheLastSwitch at core_output_profile_test.cpp:1748/:1751 and by LivelinkV12Record.OlderSnapshotFadeEndsBeforeAMidRunRecording at :1057 "49 of 49 recorded blocks differ".)

**Reproduction.** cd /home/user/sonus-refute/scratch/fixes/review-core && python3 mut/mut.py build m3_b core/src/output_profile.cpp mut/m3_b.py core/test/core_output_profile_test livelink/test/livelink_v12_record_test, run the two printed binaries; then lib/lib_harness_build --filter Rev.SuspendedSameClockReselect (product) and lib/lib_harness_build_m3_b_build --filter Rev.SuspendedSameClockReselect (mutant). Test source: lib/lib_harness.cpp:298

**Suggested fix.** Add a test to core_output_profile_test.cpp: settle on a row with a snapshot, Suspend, send a device that selects a row without the snapshot, render, send the first device again, render, Resume, and check that the snapshot's level is kept (and that no sample changes after TRANSITIONING clears).

**Verifier (corrected claim).** The claim holds as stated, and I can state it more precisely. In `RampSnapshot` (core/src/output_profile.cpp:172) the two forms `cur == target && w.to == target` and `cur == target` differ only when a slot's ramp was started at the very clock of the current call (`RampValue` returns `from` for `clock <= startClock`, core/src/core_impl.hpp:1079) with `from == target` and `to != target`. That needs two switches at one clock, which happens only while the system is suspended: `RenderBlock` still applies commands and selects (core/src/sys_apply.cpp:1313 "also while suspended") but the clock does not move (core/src/frame.cpp:50-58). In that case the second half is what keeps the sound right: without it, "away from the settled snapshot and back" leaves {from 1, to 0} running and the active profile's snapshot fades out after Resume (and the mirror case fades a snapshot IN that no profile asks for). The product code is correct. No test in the gcc Debug tool-core ctest set reaches that state at all, so none can fail when the second half is removed. The first half (`cur == target`) IS covered. This is a test gap for one clause of item 3 ("...and the ramp's end is the target"), not a product defect; the brief's rule "each fix needs a test that fails without it" is met for item 3 as a whole.

**Verifier (evidence).** All run by me in /home/user/sonus-refute/scratch/fixes/verify-core/m3 (own scripts mkobj.py / link.py / t/build.py; the reviewer's harness was only cross-checked). gcc 13 Debug, objects compiled with the build's own command line and linked before the archives; worktree untouched (`git status --short`: 0 lines; test writes went to a private overlay in scratch).

1. Mutant m3_b (line 172 -> `if (cur == target) continue;`), relinked by me:
   - core_output_profile_test: `36 test(s) run, 0 failed`
   - livelink_v12_record_test: `17 test(s) run, 0 failed`
   Control (unmutated source through the same relink path): `36 test(s) run, 0 failed`.

2. My own tests, appended to a scratch copy of core_output_profile_test.cpp (t/extra.inc; uses the file's own Rig): settle on row A (snapshot Quiet, 20 ms), Suspend, device -> row B (no snapshot, 1 s), Step, device -> A, Step, Resume.
   - product (archive and relinked control): `waited 4 blocks; level/ref at +1 block 0.251189, at the end 0.251189 (Quiet = 0.251189); 0 samples changed` -> OK; mirror test OK (level/ref 1.000000).
   - m3_b: `FAILED: changed == 0u  64000 samples of 250 blocks changed after TRANSITIONING cleared`, `FAILED ... (lhs: 1, rhs: 0.251188643, |diff| 0.749 > tol 2e-05)`; mirror: `(lhs: 0.251188636, rhs: 1 ...)` -> 2 of 2 failed.
   The reviewer's binaries give the same: product OK `level/ref 0.251189`, mutant `lib_harness.cpp:332: FAILED ... (lhs: 1, rhs: 0.251188643)`.

3. "Or any existing one": I added a probe at line 172 that logs every call with `cur == target && w.to != target` (the only state where product and mutant differ), relinked all 276 executables that link core/libsonus_core.a (the object reaches binaries only through that archive; all 276 are ctest commands) and ran their 302 ctest tests with the build's own properties, -j2: `100% tests passed, 0 tests failed out of 299` (3 are Disabled in the build's own set: tool_indep_s7_defects_test, tool_indep_s7_live_defects_test, tool_indep_s7_live_hang_test), 331 s, probe hits: 0 files, 0 lines. Probe self-check on my test binary: `HIT clock=4608 start=4608 frames=48000` twice (plus the testkit's "RT violation: file-io", so a hit would also have failed the test). Hence the mutant behaves identically to the product in every existing test.

4. Derivation that only the same clock can reach the state: ramps written here end at 0 or 1; for `clock > startClock` a ramp with `to != target` gives `from + (to - from) * t` with t > 0, which equals the target only for t <= 2^-25 (needs a ramp of over 33 million frames per frame elapsed; the maximum is 10 s x rate); `durationSamples == 0` or a finished ramp returns `to`. The only test source that suspends and feeds profile inputs, api/test/indep_output_profile_test.cpp:1666, sends one device change while suspended and uses built-ins without a snapshot.

5. "Needs both halves": mutant m3_e (`if (w.to == target) continue;`) is caught: core_output_profile_test.cpp:1748 and :1751 (both chains), livelink_v12_record_test.cpp:1057 `49 of 49 recorded blocks differ`.

Not run: Release and clang builds (same test sources; the Debug tool-core set is the superset), the three Disabled tests, the public C API path (snd_suspend forwards to core Suspend, api/compose/c_api.cpp:160; reproduced at core level only).

**Verifier (fixAdvice).** No product change. Add one test (about 45 lines) to core/test/core_output_profile_test.cpp next to `SettledSnapshotIsLeftAloneBySwitches`, or to the independent tester's file: rows A (SPEAKERS, snapshot Quiet, 0.02 s) and B (LINE_OUT, no snapshot, 1.0 s); play the DC voice, take `ref`; device -> A, wait until TRANSITIONING clears, check level/ref = Gain(1.0); `Suspend()`, Step; device -> B, Step (profile 0x72, change_count + 1); device -> A, Step (profile 0x71, change_count + 2); `Resume()`, Step; wait until TRANSITIONING clears, one more Step, then 250 blocks (longer than B's 188) in which no sample changes bit for bit and level/ref = Gain(1.0) within 2e-5. A working version is /home/user/sonus-refute/scratch/fixes/verify-core/m3/t/extra.inc (`VerifyCore.SameClockAwayAndBackKeepsTheSnapshot`): it passes on 11fe712 and fails on the mutant at three checks. The mirror (`SameClockToSnapshotAndBackStaysOff`: start on a row without the snapshot, go to the snapshot row and back) is optional and catches the same mutant.

Two things to mind when adding it: (a) the Rig comment at core_output_profile_test.cpp:111 says `Frames()` equals the clock "(never suspended here)"; the new test must use `Frames()` only as a sample index, or the comment needs the exception noted; (b) the 250-block window must be longer than B's transition, otherwise the mutant's fade is still running at the last check only by tolerance.

### 指摘 core-3: Item 20 is missing from the acceptance report and from the fixer's report although both refer to it

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:164
- 反証の側の判定: confirmed（重さ minor）

**Claim.** At 11fe712 the EffectiveOffset change (commit 19cd499, core/src/output_profile.cpp) is product code changed after the packages were completed, but the row that lists such changes (acceptance report line 121, "最後の差分全体への反証のあとの直し") names only core-3, livelink-1, api-2, livelink-3, tooling-1, tooling-2 and platform-4. Line 164 (clang 18 Release) says the fix is item 20 and "結果はそのあとの行に書く", but there is no such row: the next row is MSVC / clang-cl. reports/FINAL-fixer.md line 3 says "Item 20 (clang 18 Release) is the last section" and line 9 "item 20 — see its section", and the file has no item 20 section. The documents do not claim a result that was not obtained (they say it is still to be written), so this is incomplete bookkeeping, not a false completion; it has to be filled before the report is called final.

**Evidence.** `grep -n "項目 20\|EffectiveOffset\|19cd499" spec/interface/acceptance/device-adaptive-audio.md` gives line 164 only. `grep -n -i "item 20\|EffectiveOffset" spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md` gives lines 3 and 9 only. `git log --oneline 110e3e1..11fe712 -- core/src/output_profile.cpp` shows 19cd499 (item 20) after e609b2f. What the missing row would say, from my run at 11fe712 in build-clang-rel: `ctest -R "output_profile|output_device|output_stage|v12|oprf|binaural|device_profile|api_indep_output|acceptance" -j2` fails only 288 - livelink_indep_v12_record_test (the known padding item); gcc Debug 49/49 and gcc Release 39/39 of the same filter pass.

**Reproduction.** none (by reading; the greps and the ctest command above)

**Suggested fix.** Add the item 20 change to the row at line 121 (EffectiveOffset: the player's zero or subnormal offset is chosen on the bits; after 07), add the clang 18 Release result row that line 164 announces (with the commit it was run at and the one known failing test), and add the item 20 section to FINAL-fixer.md or remove the two references.

**Verifier (corrected claim).** Every statement of the finding holds at 11fe712, with two refinements.

1. In scope is the acceptance report, `spec/interface/acceptance/device-adaptive-audio.md` (a product document inside the reviewed diff). `reports/FINAL-fixer.md` lies under `spec/handoff/` (bookkeeping, outside the reviewed diff), so its two dangling references to an "item 20 section" are a note on the fixer's report, not a defect of the diff.

2. The gap is wider than one missing row. Both documents were last committed in 4d748f2 (19:12:03 UTC), 32 seconds before the item 20 code commit 19cd499 (19:12:35 UTC), and were not touched afterwards. So for item 20 the acceptance report lacks:
- the fix in the §2.3 row "最後の差分全体への反証のあとの直し" (line 121);
- the clang 18 Release result row that line 164 announces (line 165 is MSVC / clang-cl);
- any §3 result line at the final code: every §3 row is at e609b2f / 7ad4242, and header line 5 still names e609b2f as the code of the fixes.

Brief item 19 asks for exactly these "after your last code commit" (result lines and hash of the final head, every fix in the place the report keeps changes made after a review).

No document claims a result that was not obtained: line 164 says the result is still to be written. This is incomplete documentation, not a false completion.

**Verifier (evidence).** All run or read in /home/user/sonus-refute/wt/final (HEAD 11fe712, no tracked changes).

**The documents**
- `grep -n "項目 20\|EffectiveOffset\|19cd499" spec/interface/acceptance/device-adaptive-audio.md` gives line 164 only. Line 164 ends "直しは追加の項目 20 で、結果はそのあとの行に書く"; line 165 is "| MSVC / clang-cl | — | 未実行（この環境に無い） | — |".
- Line 121 lists core-3, livelink-1, api-2, livelink-3, tooling-1, tooling-2 and platform-4 only.
- Line 5: "最後の差分全体への反証のあとの直しのコードは e609b2f（…そのあとのコミットは文書と STATUS.md だけ、または 3 節に書いた追加の直し）". The §3 rows (156-162) are all at e609b2f or 7ad4242.
- `grep -n -i "item 20\|EffectiveOffset" spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md` gives lines 3 ("Item 20 (clang 18 Release) is the last section") and 9 ("item 20 — see its section") only. The headings (`grep -n "^#"`) end with "## What I did not check" and "## Things in the documents or the review that were wrong or different"; there is no item 20 section. The Results table has no clang 18 Release row.

**The history**
- `git log -- core/src/output_profile.cpp` over 110e3e1..11fe712: e609b2f, then 19cd499 (34 lines in `core/src/output_profile.cpp`, 44 in `core/test/core_output_profile_test.cpp`, nothing else).
- `git log -3 -- <each document>`: last commit 4d748f2 for both (commit date 2026-12-23 19:12:03 UTC); 19cd499 has commit date 19:12:35 UTC.
- `git diff 19cd499 11fe712 --stat`: only `STATUS.md` and `b-common.md`.
- STATUS.md has no row for a run at 19cd499; its last clang 18 Release row (line 1307, at 49e1394) is "項目 20 の直し … の前".

**The brief**
- `prompts/b-fixer-FINAL.md` item 19: "after your last code commit, §3 and §4 with the result lines and the hash of your final head, the new test counts, and every fix of this list in the place the report keeps changes made after a review".
- "Report back" asks, per item, for the test, the line it fails on without the fix, and the result line of every configuration with the commit hash.
- `b-tester-FINAL-fixes.md:9` records that item 20 was added to the same fixer by message.

**The reviewer's test evidence, re-run** with `ctest --test-dir <dir> -R "output_profile|output_device|output_stage|v12|oprf|binaural|device_profile|api_indep_output|acceptance" -j2`
- build-clang-rel: "97% tests passed, 1 tests failed out of 39"; the failure is 288 - livelink_indep_v12_record_test. Run directly, it fails at `indep_v12_record_test.cpp:313` and `:327` in `IndepV12Record.ApplyRecordedOutputConfigTouchesOnlyItsFields` (the known padding item).
- build (gcc Debug): "100% tests passed, 0 tests failed out of 49".
- build-rel (gcc Release): "100% tests passed, 0 tests failed out of 39".
- `build-clang-rel/core/test/core_output_profile_test --filter LatencyOffsetSumDoesNotDependOnDaz`: OK. The same binary with `--filter InvalidVariantIsDropped`: OK.

**Not run**
- The full suites at 11fe712 in any configuration.
- The item 20 test with the fix reverted.

**Verifier (fixAdvice).** Documents only; no code change.

In `spec/interface/acceptance/device-adaptive-audio.md`:
1. Line 121: add item 20 to the row. `core/src/output_profile.cpp` `EffectiveOffset`: a player offset that is ±0 or subnormal is decided on its bits, and the profile's float offset is widened from its bits (`FloatToDoubleExact`), so the published offset does not depend on the compiler, the optimisation level or FTZ/DAZ. Changed after 07. Test: `CoreOutputProfile.LatencyOffsetSumDoesNotDependOnDaz`.
2. After line 164: add the announced clang 18 Release row with the verbatim result line, the commit it was run at, and the one known failing test (`livelink_indep_v12_record_test`, the padding compare, until the independent tester's fix is in).
3. Line 5 and the §3 rows: brief item 19 and "Verification you owe" ask for the result lines at the final head. Re-run the configurations at the head that contains 19cd499 and replace or append the rows with that hash, or state per row that the row is for e609b2f and was not re-run after 19cd499. Name 19cd499 in line 5.

In `reports/FINAL-fixer.md` (bookkeeping): add the item 20 section the file refers to twice, or remove the two references. The section needs:
- what changed (file:line, "changed after package 07 was complete");
- whether the same pattern exists elsewhere (STATUS.md line 950 asked for that search);
- the test and the line it fails on without the fix, as run in clang 18 Release;
- the result lines with the hash;
- the repetitions of `core_output_profile_test`.

Keep the judgement words unchanged: nothing may be written as 確認済み for a configuration that was not run at the stated commit.

### 指摘 core-4: Item 20: the comment's bound on the exact sum is wrong (2^-201; the minimum is 2^-202, and with a zero profile the sum is the player itself)

- 重さ（指摘した側）: minor
- 場所: `core/src/output_profile.cpp`:69
- 反証の側の判定: confirmed（重さ minor）

**Claim.** The comment says that for a normal player "the exact sum is 0 or at least 2^-201 in magnitude". With a nonzero profile the smallest nonzero exact sum is 2^-202; with a zero profile the sum is the player, which can be any normal double down to 2^-1022. The conclusion the code relies on ("never a subnormal result") is still true, so the code is right and only the stated number is wrong.

**Evidence.** Derivation: the profile x is a multiple of 2^-149 with |x| >= 2^-149. If |p| < 2^-150 then |x + p| > 2^-150. Otherwise p is a normal double with exponent >= -150, so a multiple of 2^-202, and x + p is a multiple of 2^-202: nonzero means >= 2^-202. Reached by profile bits 00000001 (2^-149) and player bits B69FFFFFFFFFFFFF (-(2^-149 - 2^-202), a normal double inside [-1, 1]). Harness on the product text (clang++-18 -O3, same in all six compiler configurations): `2 00000001 b69fffffffffffff 3350000000000000 ...` (3350000000000000 = 2^-202) and `3 80000001 369fffffffffffff b350000000000000`; zero profile: `2 00000000 0010000000000000 0010000000000000` (sum = DBL_MIN). eo/ref.py prints the smallest nonzero |exact sum| of the nonzero-profile cases as 2^-202.000.

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-core/eo/ (eo_harness.cpp includes extracted.inc = output_profile.cpp lines 54-86 verbatim; binaries eo_clang-18_O3 etc.; outputs out_eo_*.txt; reference ref.py): grep '^2 00000001 b69fffffffffffff' out_eo_clang-18_O3.txt

**Suggested fix.** Reword, e.g.: "... so no input is subnormal; the exact sum is 0, the player itself (profile 0), or at least 2^-202 in magnitude, never a subnormal result".

**Verifier (corrected claim).** 指摘はそのまま成り立つ。/home/user/sonus-refute/wt/final/core/src/output_profile.cpp:68-70（項目 20 のコミット 19cd499 で入ったコメント）は、通常数の player について「the exact sum is 0 or at least 2^-201 in magnitude」と書いているが、誤り。(a) プロファイルが非ゼロのとき、ゼロでない厳密な和の最小は 2^-202（profile ビット 00000001 = 2^-149、player ビット B69FFFFFFFFFFFFF = -(2^-149 - 2^-202)。符号反転の組も同じ）。(b) プロファイルが +-0 のとき、和は player そのもので、2^-1022 まで小さくなれる（例: profile 0、player = DBL_MIN や 1e-300。公開 API snd_set_output_latency_offset は [-1, 1] の有限値を受けるので普通に届く）。コードが頼っている結論「結果は決してサブノーマルにならない（だから FTZ/DAZ に左右されない）」は正しく、動作に誤りは無い。誤っているのはコメントの数値と場合分けだけ。

**Verifier (evidence).** 1) 対象の確認: `sed -n 66,70p core/src/output_profile.cpp` → 69 行目に「(|x| >= 2^-149), so no input is subnormal and the exact sum is 0 or at least 2^-201 in magnitude」。`git diff 110e3e1 11fe712 -- core/src/output_profile.cpp` で追加行（+）であることを確認（審査範囲内）。2^-201 / 2^-202 は spec/handoff を含め他のどこにも書かれていない（grep で 0 件）。

2) 導出（自分でやり直した）: 非ゼロの float x は 2^-149 の倍数で |x| >= 2^-149。|p| < 2^-150 なら |x+p| > 2^-150。そうでなければ p は指数 >= -150 の通常数で 2^-202 の倍数、x も 2^-202 の倍数なので、x+p は 2^-202 の倍数 → ゼロでなければ >= 2^-202。2^-149 のすぐ下の double（指数 -150 の binade、ulp 2^-202）で実際に達する。コメントの 2^-201 は同じ binade（ulp 2^-201）の隣だけを見た値（player B6A0000000000001 で和 = -2^-201）。

3) 厳密有理数での探索（自作、/home/user/sonus-refute/scratch/fixes/verify-core/eo/minsum.py、`python3 -I minsum.py`）: 全 float 指数 × 端・中央・乱数の仮数 × 両符号について -x の両隣の通常 double を調べた出力:
`min nonzero |x+p| = 2^-202.000 at profile 00000001 player b69fffffffffffff`
`pairs with 0 < |x+p| < 2^-201 among subnormal floats m=1..64: [('0x1','0xb69fffffffffffff',-202.0), ('0x80000001','0x369fffffffffffff',-202.0)]`
`zero profile, player DBL_MIN: sum = 2^-1022`

4) 製品コードそのものを実行（自作ハーネス /home/user/sonus-refute/scratch/fixes/verify-core/eo/h.cpp。product_54_86.inc = `sed -n 54,86p core/src/output_profile.cpp`、レビュアの extracted.inc と diff で一致）。g++-13 と clang++-18 の -O0/-O1/-O2/-O3 の 8 本、MXCSR 4 状態（なし / DAZ / FTZ / FTZ+DAZ）。8 本の出力の md5 は全て同じ。`./h_clang++-18_O3 < cases.txt`:
`2 00000001 b69fffffffffffff 3350000000000000 3350000000000000 3350000000000000 3350000000000000`（3350000000000000 = 2^-202）
`3 80000001 369fffffffffffff b350000000000000 ×4`
`2 00000000 0010000000000000 0010000000000000 ×4`（和 = DBL_MIN = 2^-1022）
`2 00000001 b6a0000000000001 b360000000000000 ×4`（= -2^-201、コメントの値の出どころ）

5) 「コードは正しい」の確認: 44,886 件（policy 1/2/3 × float 174 種 × double 82 種 + 打ち消しの組）を 5 本（g++-13 O0/O3、clang++-18 O0/O1/O3）× 4 MXCSR 状態で実行し、FTZ/DAZ なしの IEEE 加算（python）と照合（gen.py / chk.py）: 各 `179544 results, 0 mismatches, 0 subnormal sums from a normal player`。

6) レビュアの再現手順も実行: `grep '^2 00000001 b69fffffffffffff' out_eo_clang-18_O3.txt` → 8 列すべて 3350000000000000。out_eo_*.txt 6 本の md5 は同一。

7) 到達性: player は recorder.cpp:1026-1029 と output_profile.cpp:388 で「有限かつ [-1, 1]」だけを検査するので、B69FFFFFFFFFFFFF も DBL_MIN も通る。profile は F32 の latencyOffsetMs（有限、±1000 以内）/ 1000.0f（output_profile_bank.cpp:88）なので 0 が普通で、(b) の場合は通常の使い方で起きる。

実行していないもの: 実機のオーディオスレッド上（System 経由）での再現はしていない（関数本文を同じテキストで単体実行した）。

**Verifier (fixAdvice).** コメントだけを直す（コードとテストは変えない）。core/src/output_profile.cpp:68-70 を例えば次のように:
"// bits. For a normal player the addition does not depend on FTZ/DAZ: the profile (read from its bits) is +-0 or a float value
// (|x| >= 2^-149), so no input is subnormal, and the exact sum is 0, the player itself (profile +-0, a normal double) or at
// least 2^-202 in magnitude (never a subnormal result); there, folding the branch into the addition gives the same bits."
根拠を一言添えるなら「x and a player with |p| >= 2^-150 are both multiples of 2^-202; a smaller player leaves |x + p| > 2^-150」。動作への影響は無いので、マージを止める理由にはならない（最小の重大度）。

## 観点: livelink-tool（ライブリンクのクライアントの直し（AgeOf）、ビルドツールと編集画面で共有する数の範囲、ルーターの柵）

### 確かめて問題が無かったこと

Reviewed commit 11fe712 in /home/user/sonus-refute/wt/final; `git status --porcelain` there is empty before and after. All harnesses are under /home/user/sonus-refute/scratch/fixes/review-livelink-tool/.

(a) AgeOf (livelink/src/client.cpp:202-208, call sites :375 and :749)
- Derivation plus an 8-bit model of NextSeq/AgeOf over three laps (h1/ageof_model.py): the last issued seq has age 0, issue order is kept, the next seq is the oldest at every step including the wrap. One anomaly, not a finding: after one full wrap (2^32 frames on one Client) the never-issued seq 0 counts as newer than seqs issued before the wrap.
- Fuzz against a reference with a real answer stored first (h1/fuzz2_test, 300 rounds x 150 steps): 0 differences for WaitOutputState and LatestOutputState, with the gcc Debug libs and the clang 18 Release libs.
- The tool has no age arithmetic of its own (tool/src/preview.cpp uses only WaitOutputState / LatestOutputState). A 1.1 peer gets seq 0 from QueryOutput and WaitOutputState(0) times out; it does not wait forever.

(b) Ranges
- Editor reading equals build reading: h2/ranges_test, 3 members x about 330 literals (bounds, 1-3 double ulps either side, float neighbours, ties, +-0, double and float subnormals, 1e+-400, integer and exponent forms, long digit strings, non-numbers, null, random), CSR 0x0000 and 0x8040: 1966 cases, `reading mismatches 0`, gcc Debug and the scratch clang 18 Release tool-core build. `floats tried 534, taken 238, problems 0`: every float the setters take builds with the same bits.
- snd::buildtool::OutsideRange against a bit-level reference (h3/outside_range.cpp): 288,434,176 checks, 0 differences, gcc -O0, gcc -O3, clang 18 -O3, CSR 0x0000 / 0x0040 / 0x8000 / 0x8040.
- The build's ReadNumber (buildtool/src/output_profile_emit.cpp:90-107, :128-133) takes its bounds from the moved constants; its body is unchanged. buildtool_output_profile_test 12/12 and buildtool_indep_output_profile_test 27/27 in gcc Debug, gcc Release and clang 18 Release.
- Layering: float_conversion.hpp now includes snd/format/bank_check.hpp (contract/internal). Every user (buildtool, tool, tests) already had that include path; core does not include buildtool headers; no CMake or praesidium.json change was needed.
- Copies of the bounds: there is no second copy for the reading (build and BuildFloat share float_conversion.hpp:40-42). The same bounds also exist as the checker's floats (bank_check.hpp:300-301, :942-944), which the editor's setters and the view use, as the literal 0/1 for stageAmount (editor.cpp:113, bank_check.hpp:943, view :204-205; decided in the WP-11 refutation), and as core's clamps in seconds (core/src/output_profile_select.cpp:116-119). The build's doubles and the checker's floats are not tied at compile time. They are equal today (h3/tie.cpp: static_asserts hold with gcc and clang). WP-09 added such a static_assert for the row limit; the same could be done here. Observation, not a finding.

(c) Every fix has a test that fails without it (one source recompiled with the exact flags of wt/final/build, object replaced in a copy of the library, test relinked; mut/mutate.py)
- AgeOf back to `seqOut - seq`: livelink_v12_output_test.cpp:1681 (lhs 2) and :1685 fail; unmodified control passes.
- BuildFloat without the range check: output_profile_values_test.cpp:315 / :318 / :321 fail for the six cases; control 8/8.
- preview.cpp:391 back to `if (seq != 0u) lastQuery_ = seq;`: output_profile_router_test.cpp:1192 fails 8 of 8 under the CI condition; the unmodified binary passes 8 of 8.
- SameFields back to plain bits: SignOfAZeroCellIsNoSwitch fails at livelink_v12_output_test.cpp:1572 and :1576 for all six member/sign cases.
- RampSnapshot back to the old body: livelink_v12_record_test.cpp:1057 `49 of 49 recorded blocks differ`.
- The failing lines the fixer names in FINAL-fixer.md match these runs.
- No test was removed or weakened: the 7 removed lines of the diff are helper signatures that gained defaulted parameters (livelink_v12_common.hpp, livelink_v12_record_test.cpp).

Test runs
- gcc 13 Debug, tool-core (wt/final/build): `ctest -R '^(livelink|tool_)' -j2`: `100% tests passed, 0 tests failed out of 109` (3 disabled).
- clang 18 Release (build-clang-rel), same filter: 26 of 27; the one failure is the known open item livelink_indep_v12_record_test (indep_v12_record_test.cpp:313, :327).
- `ctest -R '^(buildtool|bank)' -j1` in build (42 tests) and build-clang-rel (42), `'^(buildtool|bank|livelink)'` in build-rel (69): the output ends with the Disabled list and has no "The following tests FAILED" section. I cut the percent line with `tail -4`, so 0 failures is read from that, not from the summary line.
- Scratch clang 18 Release tool-core build (build-clang-tool): tool_output_profile_values_test 8/8, tool_output_profile_router_test 28/28, tool_output_profile_editor_test 13/13, tool_indep_output_profile_editor_test 23/23, tool_indep_output_profile_fixes_test 12/12, tool_indep_output_profile_router_test 6/6.
- Scratch thread-sanitizer build (build-tsan): livelink_v12_output_test 29/29, tool_output_profile_router_test 28/28, tool_output_profile_values_test 8/8; 0 ThreadSanitizer reports.
- New tests repeated under the CI condition (`setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`), while other sessions were loading the host: OutputStateOf* 40/40 (gcc Debug) and 40/40 (clang Release); the 19d (c) router test 25/25 and 25/25; SignOfAZero 20/20 and 20/20; OlderSnapshotFade 20/20 and 20/20; the values test 20/20 (clang Release).

(d) Documents
- livelink-protocol.md §9.3 (:395-:396), client.hpp:249-256 and the comment at client.cpp:206-207 say what AgeOf now does for the case with a state stored (the gap is finding 2). §9.5 and §9.6 were read against replayer.cpp:105 and the two livelink tests above; nothing found.
- Acceptance report :121 (livelink-3, tooling-1, tooling-2, "どれにも、直しが無いと落ちるテストがある") agrees with the mutation runs; :162 (444 registered with the tool) agrees with `ctest -N` in wt/final/build.

Nothing from memory was used in this review.

### 確かめていないこと

- The Tela UI (tool/ui) was not compiled: this host has no Tela headers. Finding 1 rests on compiling the three expressions alone; the rest of output_profiles_view.cpp and the other UI files are unverified.
- UI consequence of the fix, read and not run: output_profiles_view.cpp:181-185 and :199-202 pass Get's latencyOffsetMs / stageAmount back into SetLatency / SetStage when the user picks a latency policy or a stage. For a member the build refuses, Get now gives NaN also for near-bound literals such as 1000.0000000000001 (before: only for values like 1001 or 1e400), so the pick is refused without a message until the number is edited. The same path existed before for clearly out-of-range numbers, in code the fix did not touch, so I did not count it.
- The address and undefined-behaviour sanitizers were not run. The thread sanitizer was run only for three test binaries.
- The whole suite was not run in any configuration, only the subsets listed. MinGW, MSVC and Apple were not built. Praesidium was not run (known to return error on this host).
- AgeOf after 2^32 issued frames: model only, not run on the real client.
- The suggested fix for finding 2 was not built. The one for finding 3 was tried only against two harnesses and tool_output_profile_values_test.
- Whether the runtime can send an OutputState left in its bulk queue to a newly connected client (a natural source of a not-yet-issued seq for finding 2) was not examined.
- Side effect to disclose: my ctest runs in wt/final/build, build-rel and build-clang-rel wrote ctest's own Testing/Temporary logs there. Another session ran ctest in the same directories at the same time, so those log files are not a reliable record of my runs. Nothing else outside my scratch directory was written.
- Findings dropped: 0. Observations I did not count as findings: the untied bound definitions, seq 0 after a wrap, the NaN pick in the view, and Get showing a non-number transitionMs as "not authored" while the build refuses it (older than the fix).

### 指摘 livelink-tool-1: Outside this package's diff, found while tracing the users of the shared bounds: tool/ui/src/output_profiles_view.cpp cannot compile (the checker's limits are named in the wrong namespace)

- 重さ（指摘した側）: major
- 場所: `/home/user/sonus-refute/wt/final/tool/ui/src/output_profiles_view.cpp`:189
- 反証の側の判定: confirmed（重さ major）

**Claim.** Scope note first: the fix (110e3e1..11fe712) did not touch this file. The lines were written in 4af0f48 ("書いたがビルドしていない") and are the same at 110e3e1, and the acceptance report lists the Tela tab as 未確認. By the task's rule this is out of scope; I report it because it is certain and a one-line fix, and leave the ranking to the main session.

The view names the bank checker's limits through `namespace chk = ::snd::bank_format::check;` (:38) as `chk::kMaxLatencyOffsetMs` (:189, :190) and `chk::kMaxTransitionMs` (:223). Both constants are declared in `snd::bank_format::check::detail` (bank_check.hpp:115 opens `namespace detail`, :300-:301 declare them, :1024 closes it). There is no using-directive or using-declaration that brings them into `check`. So these three lines are compile errors on any host that has the Tela headers. The editor core names them correctly (`namespace chk = bf::check::detail;`, tool/src/output_profile_editor.cpp:26).

**Evidence.** /home/user/sonus-refute/wt/final/tool/ui/src/output_profiles_view.cpp:38 `namespace chk = ::snd::bank_format::check;`; :189 `os.minValue = -static_cast<double>(chk::kMaxLatencyOffsetMs);`; :190; :223 `ts.maxValue = static_cast<double>(chk::kMaxTransitionMs);`.
/home/user/sonus-refute/wt/final/contract/internal/include/snd/format/bank_check.hpp:115 `namespace detail {`, :300 `inline constexpr float kMaxLatencyOffsetMs = 1000.0f;`, :301 `inline constexpr float kMaxTransitionMs = 10000.0f;`, :1024 `}  // namespace detail`.
`git grep -n "kMaxLatencyOffsetMs\|kMaxTransitionMs" -- ':!spec'` finds only bank_check.hpp, output_profile_editor.cpp:111/:114 and the three view lines. `git grep "using namespace detail\|using detail::\|inline namespace detail"` finds nothing in bank_check.hpp.
RAN: the include of :22, the alias of :38 and the three expressions alone (the file itself cannot be built here, no Tela headers). g++ 13: `error: 'kMaxLatencyOffsetMs' is not a member of 'chk'; did you mean 'snd::bank_format::check::detail::kMaxLatencyOffsetMs'?` twice, and the same for kMaxTransitionMs. clang++-18: `error: no member named 'kMaxLatencyOffsetMs' in namespace 'snd::bank_format::check'` twice, the same for kMaxTransitionMs, `3 errors generated.`
`git log -S"chk::kMaxLatencyOffsetMs" -- tool/ui/src/output_profiles_view.cpp` gives 4af0f48. `git diff 110e3e1 11fe712 --stat -- tool/ui` is empty.

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-livelink-tool/h3/view_names.cpp ; W=/home/user/sonus-refute/wt/final ; g++ -std=c++20 -fsyntax-only -I$W/contract/internal/include -I$W/contract/public/include -I$W/base/include view_names.cpp (and the same with clang++-18)

**Suggested fix.** Change :38 to `namespace chk = ::snd::bank_format::check::detail;` (as output_profile_editor.cpp:26 does), or write `chk::detail::` at the three uses. With the alias changed to detail, the same three expressions compile (checked with h3/tie.cpp, which uses that alias). The rest of the view stays unbuilt and 未確認.

**Verifier (corrected claim).** Confirmed as stated, including its own scope note. tool/ui/src/output_profiles_view.cpp:38 aliases `chk = ::snd::bank_format::check`, and :189, :190 and :223 name `chk::kMaxLatencyOffsetMs` / `chk::kMaxTransitionMs`. Both constants exist only in `snd::bank_format::check::detail` (bank_check.hpp:115 opens it, :300-:301 declare them, :1024 closes it), and nothing brings them into `check`. The three lines are hard compile errors that do not depend on Tela, so `sonus_tool_ui` (tool/CMakeLists.txt:56-82) and everything that links it cannot build in a SND_BUILD_TOOL=ON configuration.

Scope: this is not a defect of the FINAL-fixes package. `git diff 110e3e1 11fe712` touches neither tool/ui nor bank_check.hpp, and no fix makes the lines reachable. The lines come from 4af0f48 (a WP-11 fix, "書いたがビルドしていない") and are identical at 110e3e1. It is a new defect in the task's diff 979a121..11fe712, and none of the 20 fix items is wrong because of it.

It was not reported or decided before:
- FINAL-refutation.md:988 says "No missing or mismatched call was found", by reading only.
- WP-11-refutation.md:583 says "compiles by inspection".
- STATUS.md section 6 and the acceptance report (line 20) list the Tela tab as 未確認, so no document claims it was built.
- It is not one of O16-O21.

**Verifier (evidence).** All paths are under W=/home/user/sonus-refute/wt/final (HEAD 11fe712; `git status --porcelain` printed 0 lines after my runs). My files are in /home/user/sonus-refute/scratch/fixes/verify-livelink-tool/.

**Read**
- output_profiles_view.cpp:38 is `namespace chk = ::snd::bank_format::check;`. `grep -n chk` on the file gives only :38, :189, :190, :223.
- bank_check.hpp: :32 `namespace snd::bank_format::check {`, :115 `namespace detail {`, :300 `inline constexpr float kMaxLatencyOffsetMs = 1000.0f;`, :301 `kMaxTransitionMs = 10000.0f;`, :1024 `}  // namespace detail`, :1044 closes `check`.
- `git grep` for `kMaxLatencyOffsetMs|kMaxTransitionMs` outside spec finds only bank_check.hpp (:300, :301, :942, :944), tool/src/output_profile_editor.cpp (:111, :114) and the three view lines.
- `git grep` for `namespace check|using namespace detail|using detail::|inline namespace` finds nothing in or for `snd::bank_format::check`.
- The editor core uses `namespace chk = bf::check::detail;` (tool/src/output_profile_editor.cpp:26).

**Ran 1: the three expressions with the view's Tela-free headers** (t1/names_in_place.cpp)
- The file includes every Tela-free snd header the view pulls in, in the view's order, then the alias and the three expressions inside `namespace snd::tool::ui { namespace {`. Include flags are those of the tool core in build/compile_commands.json.
- g++ 13.3: `error: 'kMaxLatencyOffsetMs' is not a member of 'snd::tool::ui::{anonymous}::chk'; did you mean 'snd::bank_format::check::detail::kMaxLatencyOffsetMs'?` twice, and the same for kMaxTransitionMs; exit 1.
- clang++-18: `error: no member named 'kMaxLatencyOffsetMs' in namespace 'snd::bank_format::check'` twice, and the same for kMaxTransitionMs; `3 errors generated.`
- With -DFIXED (alias to `check::detail`), both compilers exit 0.

**Ran 2: the real file against empty Tela stand-ins** (t2/)
- The stand-ins are empty guarded headers for the nine `<tela/...>` includes, kept in my scratch directory only.
- Command: `g++ -std=c++20 -fsyntax-only -fmax-errors=0 ... $W/tool/ui/src/output_profiles_view.cpp`.
- gcc reports `output_profiles_view.cpp:189:43`, `:190:42` and `:223:42` with the "is not a member of ...chk" text. clang++-18 reports the same three positions with "no member named ... in namespace 'snd::bank_format::check'".
- These are the only errors either compiler reports inside the view before line 386. The first other error is `386:34: 'Document' is not a member of 'tela'`, caused by the stand-ins.

**Ran 3: the suggested fix on a scratch copy** (t3/view_fixed.cpp)
- The copy differs from the worktree file only at line 38 (`...::check::detail;`).
- With the same commands, gcc and clang report 0 errors in lines 1-385 and no error naming kMax. The errors left are from the stand-ins.

**Ran 4: the reviewer's own commands**
- h3/view_names.cpp gives 3 errors with g++ and 3 with clang++-18. h3/tie.cpp exits 0 with both.

**History**
- `git log -S"chk::kMaxLatencyOffsetMs" -- tool/ui/src/output_profiles_view.cpp` gives 4af0f48. Its diff replaces the literals -1000.0 / 1000.0 / 10000.0 and adds the alias.
- bank_check.hpp at 4af0f48 already had the constants inside `detail`, at the same line numbers.
- The file does not exist at 979a121.
- `git diff 110e3e1 11fe712 --stat -- tool/ui contract/internal/include/snd/format/bank_check.hpp` is empty.
- STATUS.md (results of the WP-11 review) records the decision 「上限は `chk` の定数から取る」; the view applied it with the wrong namespace.

**Not run**
- A real build with Tela: there is no Tela on this host, and .github/workflows has no SND_BUILD_TOOL configuration. That the error appears with the real Tela headers is a derivation: qualified lookup in `snd::bank_format::check` does not search the nested `detail`, and only a header that declares into that namespace could change this.
- Praesidium's handling of the unit (praesidium.json:4448) on a host that has the Tela headers.

**Verifier (fixAdvice).** Severity is judged for the task as a whole: a certain build break of the Tela UI library, and so of sonus-tool and the ui_* tests, on any machine that has Tela. CI does not build that configuration, so it would land unnoticed. For the FINAL-fixes package it is out of scope and counts against none of items 1-20. Track it as an added item.

Smallest correct fix, one line:
- Change tool/ui/src/output_profiles_view.cpp:38 to `namespace chk = ::snd::bank_format::check::detail;`, the alias tool/src/output_profile_editor.cpp:26 already uses.
- `chk` is used only at :189, :190 and :223, so nothing else changes.
- Product code already names `check::detail` elsewhere (buildtool/src/output_profile_emit.hpp:22, core/src/output_profile_bank.cpp:30).
- This keeps the STATUS.md decision 「上限は chk の定数から取る」 and the comment at :189.

Optional alternative, which goes beyond the smallest fix and is the orchestrator's call: take the bounds from `::snd::buildtool::kLatencyOffsetMsRange` / `kTransitionMsRange` / `kStageAmountRange` in snd/buildtool/float_conversion.hpp. Item 5 exported these, and sonus_tool_ui links sonus_buildtool PUBLIC. It would also replace the 0.0 / 1.0 literals at :207-:208.

Bookkeeping for the fix:
- The file is still not built here. The commit must keep 「書いたがビルドしていない」 and the acceptance report must keep the Tela tab 未確認.
- No test that fails without the fix can be added on this host or in CI, because no configuration compiles a Tela unit. Record that as an exception in STATUS.md, in the same way as apple-2.
- Do not commit stand-in Tela headers. A syntax check against empty stand-ins outside the repo, as in my t2/ and t3/, is enough to show the three names resolve.

### 指摘 livelink-tool-2: livelink-3 is incomplete: an OutputState of a seq the client has not issued yet, stored while nothing is stored, later answers WaitOutputState early and hides the real answer

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/livelink/src/client.cpp`:375
- 反証の側の判定: confirmed（重さ minor）

**Claim.** The fix makes a never-issued seq the oldest only when it is compared with a stored state. With nothing stored, `!haveOutputState ||` (client.cpp:375) keeps a state of any seq. Once the client issues that seq, AgeOf treats the stored state as the answer to an issued frame. Two effects, both run:
(1) `WaitOutputState(q1)` returns true before the game has answered q1. The very next QueryOutput is enough, also when the state arrives during the handshake. The note in FINAL-refutation.md livelink-3 ("needs the seq to be issued much later", marked not run) is wrong about that.
(2) A state of a seq further ahead, once the client has issued up to it, makes the real answer to an earlier real query be dropped. LatestOutputState keeps the fabricated state.

This contradicts livelink-protocol.md §9.3 (:395-:396, "Client が出していない seq は一番古いとみなす"; WaitOutputState is true when the client has the answer to seq or a later query), STATUS.md decision 4b (:537), the comment of the existing test (livelink_v12_output_test.cpp:1583-1584, "does not hide the answer to a real query") and the comment of the new test (:1639-1641, "not taken as answered before its own reply comes").

Limits: only a peer that sends an OutputState with a seq the client has not issued yet triggers it (a buggy game or a fuzzer; the runtime echoes the query's seq). Such a peer could also lie in a real answer, so this is a correctness gap and not a security one. The behaviour is the same with the pre-fix AgeOf; the fix neither caused nor closed it. STATUS.md records no decision on this case.

**Evidence.** /home/user/sonus-refute/wt/final/livelink/src/client.cpp:375 `if (!haveOutputState || AgeOf(h.seq) <= AgeOf(outputStateSeq)) {`; :749 `if (impl_->haveOutputState && impl_->AgeOf(impl_->outputStateSeq) <= impl_->AgeOf(seq)) {`; the OutputState case of OnFrame has no client-state check.
RAN h1/preseed_test (gcc Debug libs of wt/final/build; the same failures with the clang 18 Release libs of build-clang-rel):
`helloSeq=1 q1=2` / `WaitOutputState(q1) before any answer to q1: 1 (profile 7); LatestOutputState: have=1 replySeq=2` -> `preseed_test.cpp:75: FAILED: !early`
NextSeqStateDuringTheHandshake: `WaitOutputState(q1) before any answer to q1: 1 (profile 9)` -> FAILED :90
AheadSeqStateThenOtherFrames (seq next+3, three ReadCell, then the query gets that seq): `helloSeq=1 q1=5`, early true (profile 11) -> FAILED :110
ControlRealAnswerFirst: OK.
RAN h1/hide_test (gcc Debug and clang Release libs): state of seq 5 sent first, QueryOutput q1=2, three ReadCell (seqs 3..5), then the real answer to q1 (profile 22): `after the real answer to q1: LatestOutputState have=1 profile=11 replySeq=5; WaitOutputState(q1)=1 profile=11` -> `hide_test.cpp:87: FAILED ... the real answer to q1 was not kept (profile 11, seq 5)` and :89. Control without the three frames: OK.
With a real answer stored first there is no difference from a reference model: h1/fuzz2_test, 300 rounds x 150 steps (random / next / ahead / 0 / issued seqs), 0 differences for WaitOutputState and LatestOutputState, gcc Debug and clang Release libs.

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-livelink-tool/h1/preseed_test.cpp and h1/hide_test.cpp ; build with h1/build.sh <src> <out> [/home/user/sonus-refute/wt/final/build-clang-rel] ; run ./preseed_test and ./hide_test

**Suggested fix.** Remember with the stored state whether its seq had been issued when it arrived (before the first wrap: seq != 0 and seq < seqOut). A state that was never issued at arrival stays readable through LatestOutputState (the existing test pins "nothing stored before: kept" at livelink_v12_output_test.cpp:1618) but (a) is replaced by any state whose seq was issued at its arrival, whatever the ages, and (b) never satisfies WaitOutputState. Add the two cases to the test: the next seq pre-seeded before the first QueryOutput, and an ahead seq followed by frames and then the real answer. Not built or run by me.

**Verifier (corrected claim).** I could not refute it. Both effects reproduce on 11fe712 with the gcc Debug and the clang 18 Release libraries, and the code and the documents read as the reviewer says, with one citation wrong and the preconditions narrower than stated.

What holds:
- livelink/src/client.cpp:375 stores an OutputState of any seq while nothing is stored (`!haveOutputState ||`), and the client does not remember whether that seq had been issued when the state arrived. Once the client issues that seq, AgeOf (:208) gives it the age of an issued frame.
- Effect 1: `WaitOutputState(q1)` (:749) returns true before the game answers q1. The very next QueryOutput is enough, also when the state arrives before HelloReply (the OutputState case at :371-382 has no state check). The note at FINAL-refutation.md:952 ("needs the seq to be issued much later", not run) is wrong for seq = next.
- Effect 2: a state of a seq a few ahead, once the client has issued up to it, makes the real answer to an earlier query be dropped at :375. LatestOutputState and WaitOutputState(q1) give the fabricated state.
- This goes against livelink-protocol.md:395-396 and STATUS.md:537 (a seq the Client has not issued counts as the oldest; WaitOutputState is true when the client holds the answer to seq or to a later query) and against the test comment at livelink_v12_output_test.cpp:1583-1584 ("does not hide the answer to a real query").
- It is not a regression. The same pre-seed cases fail with the 110e3e1 client.cpp. STATUS.md records no decision on this case (:899 decides only the AgeOf change).

Corrections:
- The comment of the new test (:1638-1641) is not contradicted. Its sentence is conditional on "after the real answer to q1", and that case holds.
- "livelink-3 is incomplete" is true against the rule the fix was meant to restore (§9.3, decision 4b), not against the brief. Item 4 of b-fixer-FINAL.md is implemented to the letter. The path at fault (:375 with no memory of issue status at arrival) was not touched by the fix.
- The window is once per Client object, not once per session. `haveOutputState` is set only at :379 and never cleared, and DropConnection (:426-437) resets neither it nor seqOut. After any state of an issued seq is stored, a never-issued seq can never replace it (its age is larger than every issued age until the 2^32 wrap).
- Effect 2 also needs the fabricated seq to be issued before the first real answer arrives, and it ends when a query issued after that seq is answered. In effect 1 the real answer to q1 does replace the fabricated state when it arrives (equal ages, `<=`).
- Only a peer that breaks §9.3 triggers it: server.cpp:701 and :707 always echo the query's seq.

**Verifier (evidence).** Everything below is under /home/user/sonus-refute/scratch/fixes/verify-livelink-tool/h1/. The worktree and its build directories were not changed (git status clean, HEAD 11fe712).

Derivation (client.cpp:202-208, :375, :749). Hello takes seq 1, so seqOut = 2. A state with seq 2 arrives and is stored because nothing is stored. QueryOutput returns q1 = 2, seqOut = 3. At :749 AgeOf(2) <= AgeOf(2) is true. For effect 2: a state with seq 5 is stored; q1 = 2; three ReadCells take 3..5; seqOut = 6. The real answer to q1 has AgeOf(2) = 3 against AgeOf(5) = 0, so :375 drops it.

Run 1, the reviewer's harnesses rebuilt by me from copies of the sources against wt/final/build (gcc Debug): `./build.sh $PWD/preseed_test.cpp $PWD/preseed_test && ./preseed_test --filter <name>`, `./hide_test`.
- NextSeqStateBeforeTheFirstQuery: `helloSeq=1 q1=2`, `WaitOutputState(q1) before any answer to q1: 1 (profile 7); LatestOutputState: have=1 replySeq=2`, `preseed_test.cpp:75: FAILED: !early`
- NextSeqStateDuringTheHandshake: `preseed_test.cpp:90: FAILED: !early ... (handshake pre-seed, profile 9)`
- AheadSeqStateThenOtherFrames: `helloSeq=1 q1=5`, `preseed_test.cpp:110: FAILED: !early ... (profile 11)`
- ControlRealAnswerFirst: OK
- AheadSeqStateHidesTheRealAnswer: `helloSeq=1 q1=2 lastOtherSeq=5`, `after the real answer to q1: LatestOutputState have=1 profile=11 replySeq=5; WaitOutputState(q1)=1 profile=11`, `hide_test.cpp:87: FAILED` and `:89: FAILED`
- ControlAheadSeqStillNotIssued: OK

Run 2, the same against wt/final/build-clang-rel (clang 18 Release; preseed_test_clangrel, hide_test_clangrel): the same four failures and two OKs.

Run 3, not a regression: old/client.cpp is `git show 110e3e1:livelink/src/client.cpp` (it differs from 11fe712 only in :206-208), compiled with the compile_commands flags into a copy of libsonus_livelink.a. old/preseed_test and old/hide_test: the three pre-seed cases and the hide case fail with the same lines. ControlRealAnswerFirst also fails there (:124), which is the case the fix closed.

Run 4, the window (limits_test.cpp, mine): AfterAReconnectTheWindowIsClosed answers q1 in session 1, calls Disconnect(), and in session 2 sends a state of the next seq first. Output: `hello1=1 q1=2 hello2=3 q2=4: WaitOutputState(q2)=0; latest have=1 profile=1 replySeq=2`, OK.

Run 5, the reviewer's fuzz against a reference model. fuzz2_test (a real answer stored first, 300 rounds x 150 steps, gcc Debug): `WaitOutputState differs from the reference 0 time(s), LatestOutputState differs 0 time(s)`. preseed_test FuzzAgainstReference (nothing stored first): `WaitOutputState differs from the reference 4 time(s), LatestOutputState differs 1 time(s)`, FAILED. fuzz2 against the clang Release libraries: not run by me.

Run 6, a candidate fix (fix/client.cpp, diff in fix/candidate.diff, 4 changed lines and 2 new members). Compiled with the gcc Debug flags and with the clang 18 Release flags, -Werror, both clean. Against it:
- preseed_test: all 5 OK, FuzzAgainstReference included (0 and 0). hide_test: 2 OK (`LatestOutputState have=1 profile=22 replySeq=2`). fuzz2_test: 0 and 0. The four pre-seed cases and hide_test are also OK with the clang Release build of the candidate.
- Existing tests relinked from the worktree's objects (fix/bin/, gcc Debug): livelink_v12_output_test 29/29, livelink_indep_v12_fuzz_test 5/5, indep_v12_protocol 8/8, reply 3/3, cells 5/5, override 9/9, tool_output_profile_router_test 28/28, tool_indep_output_profile_router_test 6/6, tool_indep_output_profile_live_test 17/17.
- Not run with the candidate: the full ctest set, the sanitizer configurations, MinGW.

Run 7, a limit that stays with any fix of this kind (limits_test IssuedNonQuerySeqReplacesTheRealAnswer): a state carrying the seq of an issued ReadCell replaces the real answer to the earlier query (`q1=2 readCellSeq=3: latest profile=2 replySeq=3`), on 11fe712 and with the candidate. The client orders by issued seq and does not track which seqs were queries (client.cpp:372-374). This is outside the finding.

Read, not run: STATUS.md has no entry on the empty-store case (grep for the rule and for client.cpp; :899 and :376 only). tool/src/preview.cpp:430 sends the first QueryOutput in the Tick that sees a new session, and :443-449 keep a periodic query going, so in the tool the effect lasts until the next answered query.

**Verifier (fixAdvice).** The orchestrator has two ways to close it. I recommend the code fix: it is small, needs no edit to an existing test, and makes §9.3 true as written.

Code fix (tried in run 6; the reviewer's idea plus the wrap detail), in livelink/src/client.cpp:
1. Add `bool outputStateIssued = false;` next to haveOutputState and `bool wrapped = false;` next to seqOut. In NextSeq set `wrapped = true` when `seqOut++` reaches 0.
2. Add `bool Issued(std::uint32_t seq) const noexcept { return seq != 0u && (wrapped || seq < seqOut); }`.
3. At :375 keep the state when `!haveOutputState || (issued && (!outputStateIssued || AgeOf(h.seq) <= AgeOf(outputStateSeq)))`, with `issued = Issued(h.seq)` taken at arrival, and store `outputStateIssued = issued`.
4. At :749 add `impl_->outputStateIssued &&` to the condition.

For a peer that echoes query seqs nothing changes: every state is issued at arrival, so both conditions reduce to today's. The pinned "nothing stored before: kept" (livelink_v12_output_test.cpp:1618) still holds.

Tests to add in livelink_v12_output_test.cpp, with the long heartbeat and timeout of OutputStateOfTheNextSeqIsTheOldest. Both fail on 11fe712 and pass with the fix:
- The next seq sent before the first QueryOutput: `WaitOutputState(q1, 50)` is false, and after the real answer it is true with the real state.
- A seq three ahead, then QueryOutput and three ReadCells, then the real answer to q1: LatestOutputState gives the real answer with replySeq q1.

Wording: say "not issued when the state arrives" at livelink-protocol.md:395, client.hpp:251 and client.cpp:374.

Alternative without code: record in STATUS.md section 5 that the case is accepted (only a peer that breaks §9.3, once per Client object, ends with the next answered query), and narrow the sentence at livelink-protocol.md:395, client.hpp:251 and the test comment at :1583-1584 so that they do not claim more than the code does. Leaving the documents as they are is the one option I would rule out.

A smaller variant, dropping a never-issued state at arrival, needs an edit to the existing check at :1618 and a change of the documented rule, so it is not the smallest once the test rule is counted.

### 指摘 livelink-tool-3: tooling-1 does not hold on a thread with DAZ on: a negative double-subnormal stageAmount / transitionMs set to -0 is still not rewritten

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/tool/src/output_profile_editor.cpp`:266
- 反証の側の判定: confirmed（重さ minor）

**Claim.** After the fix, BuildFloat returns NaN for a member the build refuses, so SetFloat (:261-:267) and SetTransitionMs (:302-:311) reach `doc.SetDefaulted` / `doc_.Set`. The document layer then asks its own "same meaning" question with `x == y && signbit(x) == signbit(y)` on the strtod doubles (tool/src/document.cpp:417-:423, used at :1249 and :1193; not touched by the fix). With DAZ on (MXCSR 0x0040), a negative double subnormal compares equal to -0 with the same sign. So for `"stageAmount": -1e-320` (or -4.9e-324, -2.2250738585072009e-308; the same for transitionMs), `SetStage(g, preset, -0.0f)` / `SetTransitionMs(g, -0.0f)` returns true, files no undo step, leaves the text as it is, and the project still does not build. That is the outcome tooling-1 was meant to remove.

Without DAZ (CSR 0x0000 and FTZ-only 0x8000) the fix works for these literals, and the brief's own case -1e-300 (a normal double) works in every state. The editor's header promises DAZ independence (output_profile_editor.hpp:14-15, "whatever the thread's FTZ / DAZ state"), and the values test already has DAZ passes for other cases (output_profile_values_test.cpp:79-:103, :145-:160). The new RangeCase block (:287-:322) runs with DAZ off only and has no double-subnormal case.

Edge of an edge: a hand-written negative double subnormal, a thread with DAZ on, and the value -0. latencyOffsetMs is not affected (a negative subnormal is inside [-1000, 1000]). Set(+0.0f) does rewrite (the sign differs).

**Evidence.** RAN h2/daz_negsub_test (gcc Debug; the same 12 cases fail against the scratch clang 18 Release tool-core build):
`csr 0000 stageAmount  -1e-320  build before 0, Get 7fc00000, Set(-0) -> 1, steps +1, text '-0', build after 1`
`csr 0040 stageAmount  -1e-320  build before 0, Get 7fc00000, Set(-0) -> 1, steps +0, text '-1e-320', build after 0`
`csr 0040 transitionMs -4.9e-324  ... Set(-0) -> 1, steps +0, text '-4.9e-324', build after 0`
`csr 8040 stageAmount  -2.2250738585072009e-308  ... steps +0, text '-2.2250738585072009e-308', build after 0`
`csr 0040 stageAmount  -1e-300  ... steps +1, text '-0', build after 1` (the brief's case passes)
CSR 0x8000: all steps +1. In total 12 cases with steps +0: 3 literals x 2 members x CSR 0x0040 and 0x8040.
The wider differential h2/ranges_test (1966 literal cases x CSR 0x0000 and 0x8040) reports `reading mismatches 0, setter problems 16`; all 16 are this class (CSR 8040, negative double subnormal, Set(80000000) -> 1, steps +0, build refused).
Code: /home/user/sonus-refute/wt/final/tool/src/output_profile_editor.cpp:266 `return doc.SetDefaulted(p.guid, member, Number(NumberFor(value)), Number(NumberFor(def)));`, :310 `return doc_.Set(p->guid, "transitionMs", Number(NumberFor(*ms)));`; /home/user/sonus-refute/wt/final/tool/src/document.cpp:422 `return x == y && std::signbit(x) == std::signbit(y);`, :1249 `if (JsonSameMeaning(cur != nullptr ? *cur : def, value)) return true;  // D-177b`.
At 110e3e1 the outcome for this sub-case was the same by another path (the old BuildFloat gave -0.0f and SameFloat returned early), so the fix did not make it worse; it is incomplete under DAZ.

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-livelink-tool/h2/daz_negsub_test.cpp (build: h2/build.sh <src> <out>; run ./daz_negsub_test) and h2/ranges_test.cpp

**Suggested fix.** Make the document's number comparison independent of DAZ: in JsonSameMeaning compare the bits of the two strtod results (`std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y)`; for finite doubles this is the same relation as `x == y` with equal sign bits when DAZ is off). Tried in a scratch copy (mut/samebits: document.cpp recompiled with the flags of wt/final/build, object replaced in a copy of libsonus_tool.a): h2/daz_negsub_test passes (0 cases with steps +0), h2/ranges_test reports `setter problems 0`, tool_output_profile_values_test passes 8/8. The other tool tests were not run against that variant. Alternative inside the editor only: when the present member is one the build refuses (BuildFloat is NaN), Erase and Set in one group, as SetPriority does. Add a RangeCase under WithDaz(true) with `"stageAmount": -1e-320` and `"transitionMs": -4.9e-324` set to -0.0f.

**Verifier (corrected claim).** The finding holds as stated; I reproduced it with the reviewer's harness rebuilt from source and with a separate harness of my own.

After the tooling-1 fix, BuildFloat (tool/src/output_profile_editor.cpp:86-92) returns NaN for a member the build refuses, so SetFloat (:261-267) and SetTransitionMs (:302-311) go on to ProjectDocument::SetDefaulted / Set. The document layer then decides "same meaning" with `x == y && std::signbit(x) == std::signbit(y)` on the strtod doubles (tool/src/document.cpp:423, used at :1249 and :1193). With DAZ on, a negative double subnormal compares equal to -0. So for a stageAmount or transitionMs literal that is a negative double subnormal (-1e-320, -4.9e-324, -2.2250738585072009e-308), SetStage(..., -0.0f) / SetTransitionMs(-0.0f) returns true, files no undo step, leaves the text, and the build still fails with '"stageAmount" must be in [0, 1] (got -1e-320)'.

It happens only with DAZ set (MXCSR 0x0040 and 0x8040), only for those two members, and only when the value set is -0.0f. With DAZ off (0x0000, 0x8000) the same literals are rewritten. The brief's case -1e-300 is rewritten in every state, latencyOffsetMs is not affected, and Set(+0.0f) rewrites.

Corrections to the framing:
1. It is not a regression. With the editor source of 110e3e1 the same setter was a no-op for these literals in all four MXCSR states (32 of my 96 cases, -1e-300 included). The fix reduced that to 12, all with DAZ on. The fix is incomplete for this sub-case; the fix is also what routes the input to the DAZ-dependent line (before it, SameFloat returned early).
2. The line the reviewer quotes as document.cpp:422 is :423.
3. The header sentence at output_profile_editor.hpp:14-15 is about which values the setters take, and that part holds (-0.0f is taken). What the behaviour goes against is:
   - the editor-3 / W2 decision that setter results must not depend on the thread's DAZ / FTZ (STATUS.md:662, :699-702);
   - the editor-6 rule that "the same value" follows the build's reading (STATUS.md:711);
   - BuildFloat's own comment, "never counts as the same value and a setter rewrites it" (output_profile_editor.cpp:82-85);
   - the acceptance report row spec/interface/acceptance/device-adaptive-audio.md:127, which says package 11's results do not depend on DAZ / FTZ and lists only the build tool's old columns and the pre-1.3 command rules as old dependencies left unfixed.

It is in scope and not already decided: FINAL-refutation.md tooling-1 covered only normal doubles (its verifier wrote "does not depend on FTZ/DAZ for these normal values"), and STATUS.md O16-O21 do not cover it.

**Verifier (evidence).** All harness files are under /home/user/sonus-refute/scratch/fixes/verify-livelink-tool/. Everything was linked against the prebuilt gcc 13 Debug libraries of /home/user/sonus-refute/wt/final/build (libsonus_tool.a and its editor object, 12-23 20:00, are newer than the sources). The in-tree tool_output_profile_values_test passes 8/8.

Code read at 11fe712:
- tool/src/output_profile_editor.cpp:266 `return doc.SetDefaulted(p.guid, member, Number(NumberFor(value)), Number(NumberFor(def)));`
- tool/src/output_profile_editor.cpp:310 `return doc_.Set(p->guid, "transitionMs", Number(NumberFor(*ms)));`
- tool/src/document.cpp:423 `return x == y && std::signbit(x) == std::signbit(y);`
- tool/src/document.cpp:1249 (SetDefaulted) and :1193 (Modify puts `before` back when the meaning is the same).
- buildtool/include/snd/buildtool/float_conversion.hpp:48-55: OutsideRange places a double subnormal by its sign bit, so the build refuses the literal whatever the DAZ state.
- JsonSameMeaning is unchanged since 979a121; the fix (110e3e1..11fe712) did not touch document.cpp.

Runs:
1. Reviewer's harness, rebuilt from its source (h/reviewer_daz_negsub_test): `FAILED: stillBroken == 0  setter returned true but the build still fails: 12 case(s)`. Example line: `csr 0040 stageAmount -1e-320 build before 0, Get 7fc00000, Set(-0) -> 1, steps +0, text '-1e-320', build after 0`. With csr 0000 and 8000 every line has steps +1; -1e-300 has steps +1 in all four states.
2. My harness, h/own_test.cpp (output in h/own_test.out):
   - Part A, the cause alone: `A csr 0040 -1e-320 bits 80000000000007e8 SameMeaning(-0) 1 SameMeaning(0) 0 build OutsideRange[0,1] 1`; with csr 0000 and 8000, SameMeaning(-0) is 0. The smallest normal double (-2.2250738585072014e-308) and -1e-300 give 0 in every state.
   - Part B, 96 cases (4 MXCSR states x 3 members x 4 literals x Set(-0 / +0)): `B total 96, refused before + setter true + still refused after: 12`. The 12 are 3 subnormal literals x stageAmount / transitionMs x csr 0040 / 8040 x Set(-0): steps +0, revision +0, dirty 0->0, text kept, Get 7fc00000, the build error unchanged.
   - In the other 84: Set(+0) always writes one step and builds; latencyOffsetMs builds before and after in every state.
   - Part C, the way round with csr 8040: `Set(+0) -> 1 text '0'; Set(-0) -> 1 text '-0'; steps +2; build 1`.
3. clang 18 -O3 -DNDEBUG objects of document.cpp and output_profile_editor.cpp, linked ahead of the archive (h/own_test_clangobj): output identical, 12 cases. The clang code of JsonSameMeaning uses `ucomisd`.
4. Before the fix: `git show 110e3e1:tool/src/output_profile_editor.cpp`, compiled with the tool's flags and linked ahead of the archive (h/own_test_old): `B total 96, ... : 32`. Every stageAmount / transitionMs literal with Set(-0), in all four states.
5. Candidate fix, bit comparison at document.cpp:423 (fix/document_samebits.cpp, object linked ahead of the archive):
   - my harness: `B total 96, ... : 0`, 3 tests run, 0 failed;
   - the reviewer's differential (h/reviewer_ranges_test, 1966 literal cases x csr 0000 / 8040): `setter problems 16` on the current code, all csr 8040 with a negative double subnormal and Set(80000000); `reading mismatches 0, setter problems 0` with the variant;
   - all 51 tool test executables of build/tool/test relinked with the variant object (fix/relink.py reads build.ninja only) and run with two jobs: 51 exit 0, 479 tests, 0 failed (fix/run/logs-samebits/_summary.txt).

Not run: a full cmake build of the variant (the object was replaced at link time only), the sanitizers, MinGW, gcc Release (build-rel has no tool-core).

**Verifier (fixAdvice).** Smallest correct fix: one line, tool/src/document.cpp:423.

Replace `return x == y && std::signbit(x) == std::signbit(y);` with `return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);` (`<bit>` is already included).

- Without DAZ this is the same relation for every pair of number literals. Equal value and equal sign means equal bits for finite doubles and infinities; the only NaN text is the tool's own "nan", which the text comparison at :421 catches first.
- With DAZ it stops treating a subnormal as 0, and two different subnormals as each other.
- It is the same technique already applied to FormatNumber in the same file for W2 (document.cpp:381-395).
- It changes a line that exists since 979a121, but in tool code, not a frozen contract header.
- Checked in scratch: my 96 cases go from 12 failures to 0, the reviewer's differential from 16 to 0, and all 51 tool test executables (479 tests) pass with the variant object.

Test to add: extend MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame (tool/test/output_profile_values_test.cpp, RangeCase block from :287) with a pass under WithCsr(0x0040) and WithCsr(0x8040), or WithDaz(true):
- `"stageAmount": -1e-320` set -0.0f, and `"transitionMs": -4.9e-324` set -0.0f;
- each expects one undo step, text "-0" and a document that builds.
This fails on 11fe712 and passes with the one-line change.

If the document layer must stay untouched, the editor-only alternative is larger: when the present member is refused (BuildFloat is NaN), Erase then Set in one group, as SetPriority does at :322-331. It must be Set, not SetDefaulted: after the Erase, SetDefaulted would write nothing when the value is the default, and the existing case 1.0000000000000002 -> "1" expects the text "1". SetTransitionMs would also need its own group.

If neither is done, the residual has to be written down rather than left implied: add the document's number comparison to the old dependencies in spec/interface/acceptance/device-adaptive-audio.md:127, and soften "never" in the BuildFloat comment (output_profile_editor.cpp:82-85).

## 観点: platform（Apple の割り込みと機器を失ったときの計画、確かめていない OS の動きの印）

### 確かめて問題が無かったこと

All scratch files are under /home/user/sonus-refute/scratch/fixes/review-platform/ ; the worktree was not modified. No user memory facts were used; nothing new worth saving.

(a) Table. Read platform/src/apple/endpoint_logic.hpp:141-158 against brief item 7, STATUS.md §5 (:902) and acceptance §2.3 (d). All 8 rows of the interruption end (lost x wantRunning x start ok) and 4 rows of Start() match the brief. Prebuilt platform_os_glue_logic_test run in build (gcc Debug), build-rel (gcc Release), build-clang-rel (clang 18 Release): 24 tests, 0 failed each.

(b) Glue, by running the REAL coreaudio_output_device.cpp (iOS branch) and coreaudio_unit.cpp against my own stand-in SDK headers and a fake AudioUnit/session/serial queue (fake/, gcc 13, -Wall -Wextra clean), old glue (110e3e1) and new glue (11fe712) side by side, with a model of compose's suspended/lostNow and snd_resume. 22 named scenarios (fake/scenarios.txt): lost/not lost, wantRunning/not, ShouldResume/not, failing StartUnit, failing setActive, Start() and Stop() during an interruption, route change clearing lost between began and ended, coalesced began/ended/route, media lost/reset. Exhaustive depth 6 over 16 actions, 16,777,216 sequences for manageSession on and off (fake/explore6.txt, explore6b.txt). On the new glue: AudioOutputUnitStart while lost = 0 (old 602,586); start on an uninitialised unit = 0 (old 77,262); RESUMED without SUSPENDED = 0; second SUSPENDED while suspended = 0 (old 24,460); interrupted_ set but game not suspended = 0; game suspended but interrupted_ clear = 0 (old 754,400); RESUMED last event, wanted, not lost, unit not running = 0 (old 132,046). No event emitted twice or dropped at the two fixed sites. Remaining states on the new glue are all outside the fix and already known/decided: 'wanted, not running, game sees neither SUSPENDED nor LOST' only with an injected StartUnit failure and only entered through a CHANGED restart (O19: :248, :416, :533); 'unit running while lost' after mediaLost (pre-existing); 'unit running while interrupted_' after the media-reset rebuild (pre-existing known item; 1,458,056 old vs 1,459,002 new).
By reading: interrupted_, lost_, wantRunning_ are read/written only under control_ (Start/Stop/ProcessEvents); notification threads only set atomics and schedule the queue; the plan functions get the lost state of that moment. unit_.Stop() is still called before the plan when lost (brief only forbids StartUnit; no-op in the harness) - not a finding. wantRunning_ stays true after a failed Start() in the interrupted branch (as at 979a121); via AudioDriver::Resume() that is consistent (driver still started), and AudioDriver::Start() failure closes the device (audio_driver.cpp:121-133) - not a finding. interrupted_ is never reset in Open/Close (known pre-existing, not re-reported).
macOS unchanged: comment-stripped diff (g++ -fpreprocessed -dD -E -P) of coreaudio_output_device.cpp 110e3e1 vs 11fe712 differs only in the two iOS blocks inside #if TARGET_OS_IPHONE; wasapi_endpoint_info.cpp and wasapi_notification_client.cpp are byte-identical after stripping comments. O19 sites (:248, :416, :533 ignore the StartUnit result) and O20 (:496 unit_.CurrentDevice(), RefreshRoute :156) unchanged and match acceptance §6.2 lines 429-430 and STATUS.md :260-261. Syntax check of the Apple file with the project's warning flags and -Werror against my stand-in headers: gcc 13 and clang 18, iOS and macOS branch, exit 0 (weak check: my own declarations, not an SDK).

(c) Acceptance §2.3 (a)-(d): every old-vs-new difference found by the exhaustive run (111 kinds) is at ended(ShouldResume) or Start()/snd_resume with interrupted_ set and is described by (d); (a)-(c) are from earlier work and the stripped diff shows no code change there. One wording issue reported (finding 2). CONTRACTS.md D-63 was not amended; the change is recorded in acceptance §2.3 (d) with 「戻す」 as the brief chose - not reported.

(d) Marks: grep -rn "UNVERIFIED(" platform api core | wc -l = 40; the fixer's tree-wide grep over *.cpp/*.hpp/*.mm/*.h = 40; matches FINAL-fixer.md and acceptance lines 119 and 367 (33 -> 40, 7 added). New marks at coreaudio_output_device.cpp:293, :322, :436, :492 (O20, reworded so it no longer states the ordering as fact), :522, wasapi_endpoint_info.cpp:140 (jack 0), wasapi_notification_client.cpp:64 (four keys / deviceId); the three named unmarked reliances are now marked; wasapi_endpoint_logic.hpp:55-63 accepts exactly the four keys the mark names. No mark claims more than 'not built' / 'not run'.

(e) MinGW cross-compile in scratch (mingw/build-mingw, FINAL.md [mingw] recipe, targets sonus_platform sonus, -j2): exit 0, 164/164, 0 errors, 2 warnings, both the known wasapi_notification_client.hpp:26 -Wnon-virtual-dtor. Matches the fixer's report.

(f) Mutation of the table (mut/run_mut.sh, mutated copy of endpoint_logic.hpp ahead of platform/src, test compiled with g++ and linked to the prebuilt libs): control 24/0 failed; 10 mutants, all killed in OsGlueApple.IosResumeAfterInterruption. Reverting all three functions to the 979a121 behaviour fails at os_glue_logic_test.cpp:581 (x3), :590 (x3), :595, :597, :598, :599.

Other: platform/test has 0 removed lines in the range; no model names in added platform lines; contract/ has no diff in the range.

### 確かめていないこと

Not run: anything on a real iPhone, Mac or Windows machine (no Apple SDK, no Windows here); the Apple glue was only compiled against my own stand-in headers and driven by a fake OS, so every result about iOS depends on the fake's assumptions (AudioOutputUnitStart fails on an uninitialised unit; setActive/Start failures are injected knobs; notifications arrive as the fake sends them). The real behaviour behind the UNVERIFIED marks (ordering of HAL notifications during the read, AUHAL CurrentDevice after a default switch, WASAPI jack 0, which property keys Windows reports) stays unverified. The macOS branch was not executed in the harness (verified by comment-stripped diff and a syntax check only). MinGW binaries were built, not run. Exploration is bounded at depth 6 and has no Close/Open actions; sequences longer than 6 steps and reopen paths were not explored. Sanitizer and thread-sanitizer builds of the logic test were not run by me. Tela UI / Praesidium not touched. I did not re-examine files outside `git diff 110e3e1 11fe712 -- platform` except the documents and upper-layer code needed to judge it (api/compose, audio_driver). Findings dropped: 0.

### 指摘 platform-1: Device header still documents the old iOS interruption-end rule (RESUMED unconditionally after 'restart if started')

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/coreaudio_output_device.hpp`:31
- 反証の側の判定: confirmed（重さ minor）

**Claim.** The fix changed the two iOS resume sites in coreaudio_output_device.cpp and documented the new rule in endpoint_logic.hpp:141-158 and in the .cpp, but the class's event-mapping comment in the header (not touched by 110e3e1..11fe712) still states the 979a121 rule: 'ended with ShouldResume -> setActive:YES, restart if started -> RESUMED; ended without it -> stays SUSPENDED until the app calls Start() again'. After the fix that is wrong in two cases: (1) not lost and the restart fails -> no RESUMED, the device stays SUSPENDED; (2) lost -> no restart at all, RESUMED still posted, and Start() during the interruption returns true without starting the unit. The same omission is in platform/include/snd/platform/audio_driver.hpp:89 ('The device posts RESUMED when it plays again': in the lost case RESUMED is posted while nothing plays). Documentation only; the code does what the brief (item 7) asked.

**Evidence.** platform/src/apple/coreaudio_output_device.hpp:30-33 (unchanged; `git diff --stat 110e3e1 11fe712 -- platform` lists only coreaudio_output_device.cpp, endpoint_logic.hpp, two wasapi .cpp and os_glue_logic_test.cpp). Code: coreaudio_output_device.cpp:431-447 and :318-332 commit (clear interrupted_, post RESUMED) only when IosResumeCommits(plan, started). Run on the real glue with a fake OS (scratch harness, scenarios.txt): T2 'not lost, start fails at ended(ShouldResume)' -> events [] , I=1, game suspended=1; T4/T5 'lost, ended(ShouldResume)' -> events [R], AUStart=0; T6 'lost, Start() during the interruption' -> Start()=1, events [R], AUStart=0.

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-platform/fake/build.sh && /home/user/sonus-refute/scratch/fixes/review-platform/fake/harness (output kept in fake/scenarios.txt, scenarios T2, T4, T5, T6)

**Suggested fix.** Reword the header lines to the table: 'ended with ShouldResume -> setActive:YES; lost: RESUMED without a restart (the unit starts when the device is back); otherwise restart if started and RESUMED only when the restart succeeded (else stays SUSPENDED)'; same for Start() after an interruption. In audio_driver.hpp:89 say 'posts RESUMED when the suspension ends (while the device is lost it does not play until CHANGED)'. Comment-only change.

**Verifier (corrected claim).** The finding holds as a comment-only defect. The fix (110e3e1..11fe712) changed both iOS resume sites in platform/src/apple/coreaudio_output_device.cpp but left the class's event-mapping comment in platform/src/apple/coreaudio_output_device.hpp:30-33 as it was at 979a121: "ended with ShouldResume -> setActive:YES, restart if started -> RESUMED".

Two corrections to the reviewer's wording:
- Case (2), lost, is a real contradiction: the unit is no longer restarted although the app started it, and RESUMED is still posted. The same holds for Start() while interrupted_ is set: it returns true and posts RESUMED with no AudioOutputUnitStart.
- Case (1), not lost and the restart fails, is an omission rather than a false statement. The header has always summarised the success path only (it never mentioned the setActive failure branch either). It was exact at 979a121 only because RESUMED was then posted whatever the restart returned.
- The reviewer's "T6 = Start() during the interruption" is mislabelled. T6 is snd_resume after an ended without ShouldResume; T11 and T21 are Start() during the interruption. All three take the same branch (interrupted_ set) and give the same result.

The audio_driver.hpp:89 part ("The device posts RESUMED when it plays again") is literally inexact only for iOS while lost. It is a weaker nit in a platform-independent header.

The fixer followed the brief: item 7 and the "Yours" file list name only the .cpp and endpoint_logic.hpp, so the gap comes from the brief. Not in the finding, same root: spec/interface/CONTRACTS.md:198 (D-63) still carries the old sentence and was not changed in the range. That matches how the earlier lost-state changes (a)-(c) were handled (acceptance report §2.3 only), so it is the orchestrator's call.

**Verifier (evidence).** All paths are under /home/user/sonus-refute/wt/final unless absolute.

1. The header is unchanged by the fix.
- `git diff --stat 110e3e1 11fe712 -- platform` lists exactly five files: apple/coreaudio_output_device.cpp, apple/endpoint_logic.hpp, windows/wasapi_endpoint_info.cpp, windows/wasapi_notification_client.cpp, test/os_glue_logic_test.cpp.
- `git diff 110e3e1 11fe712 --stat -- platform/src/apple/coreaudio_output_device.hpp platform/include/snd/platform/audio_driver.hpp` is empty.
- `git diff 979a121 11fe712 -- platform/src/apple/coreaudio_output_device.hpp` shows lines 30-33 as context, i.e. identical to 979a121.
- Text at platform/src/apple/coreaudio_output_device.hpp:31: "ended with ShouldResume -> setActive:YES, restart if started -> RESUMED;".

2. The new code (read).
- coreaudio_output_device.cpp:440-445: plan = IosInterruptionEndAction(lost_.lost, wantRunning_); started = plan.startUnit && StartUnit(); interrupted_ is cleared and Resumed posted only if IosResumeCommits(plan, started).
- coreaudio_output_device.cpp:326-331: the same in Start() with IosStartWhileInterruptedAction(lost_.lost); `return false` when it does not commit.
- endpoint_logic.hpp:152-158: startUnit = !lost && wantRunning (or !lost for Start()); commits = !startUnit || started.
- So when lost there is no StartUnit and RESUMED is posted; when not lost and StartUnit fails, nothing is posted and interrupted_ stays set.
- The 110e3e1 code (from the diff) cleared interrupted_ first, did `if (wantRunning_) StartUnit();` and posted Resumed unconditionally. That is what the header describes.

3. Run: the real glue against a fake OS.
- I rebuilt the reviewer's harness in my own directory: /home/user/sonus-refute/scratch/fixes/verify-platform/build.sh, output in /home/user/sonus-refute/scratch/fixes/verify-platform/scenarios.txt.
- It compiles the worktree's coreaudio_output_device.cpp and coreaudio_unit.cpp unmodified with -D__APPLE__ -DTARGET_OS_IPHONE=1. The old variant uses the two files from `git show 110e3e1:`, which are byte-identical to the reviewer's copies.
- I read the fake: the SDK stubs are hand-written, and the fake session's Forward() matches ios_audio_session.mm.
- Results, new glue:
  - T2 (not lost, start fails at ended(ShouldResume)): ev[], I=1, game suspended=1. Old: ev[R], I=0.
  - T4 (lost by failed re-init) and T5 (media services lost), ended(ShouldResume): ev[R], AUStart=0, run=0. Old: AUStart=1 while lost.
  - T6 (lost, ended without ShouldResume, then snd_resume): Start()=1, ev[R], AUStart=0, run=0.
  - T11 and T21 (Start() during the interruption, lost): Start()=1, ev[R], AUStart=0.
  - In T4, T5 and T6 the unit starts only at the later route change or media reset: ev[C], AUStart=1.

4. The pure rule on Linux: `platform_os_glue_logic_test --filter IosResumeAfterInterruption` passes in build, build-rel and build-clang-rel (1 test run, 0 failed each).

5. audio_driver.hpp:89 reads "The device posts RESUMED when it plays again". In T6, T11 and T21, RESUMED is posted inside Start() with run=0 and AUStart=0.

6. Where the new rule is documented correctly: endpoint_logic.hpp:141-151, coreaudio_output_device.cpp:319-323 and :432-437, acceptance report spec/interface/acceptance/device-adaptive-audio.md:118 item (d) and :335.

7. Precedent: the earlier fix of the same kind (ffb5c14, the 03 lost state) did update this header's summary (the "Lost state" paragraph, lines 43-47).

Not run: nothing was built against a real Apple SDK or run on a device. The Apple glue cannot be compiled here.

**Verifier (fixAdvice).** Comment-only change; no behaviour, no test, no Praesidium unit.

In platform/src/apple/coreaudio_output_device.hpp, replace lines 31-33 with the rule the code now follows, for example:

//       ended with ShouldResume -> setActive:YES, then (endpoint_logic.hpp IosResumePlan):
//         lost: no restart, RESUMED (the lost-state path starts the unit when the device is back);
//         otherwise restart if started, RESUMED only when no restart was needed or it succeeded
//         (a failed restart posts nothing and the device stays SUSPENDED);
//       ended without it -> stays SUSPENDED until the app calls Start() again (AudioDriver::Resume),
//       which follows the same rule (lost: true and RESUMED without a start; a failed start: false,
//       still SUSPENDED); began / ended coalesced: the last one wins;

Optionally, in the same commit, change platform/include/snd/platform/audio_driver.hpp:89 to "The device posts RESUMED when its suspension ends (a device that is lost at that moment plays again only after its next CHANGED)."

Leave CONTRACTS.md D-63 (line 198) to the orchestrator. The acceptance report §2.3 (d) already records the change as one the owner may revert, like the other lost-state changes (a)-(c). If D-63 is touched, one appended sentence is enough.

### 指摘 platform-2: Acceptance §2.3 (d) states the not-lost rule wider than the code: RESUMED is also posted without any unit start when the app does not want it running

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:118
- 反証の側の判定: confirmed（重さ minor）

**Claim.** Row '979a121 から変えた動き' (d) says: '失っていないときは、ユニットを起こせたときだけ SUSPENDED を終えて RESUMED を出す（起こせなければ何も出さず…）'. For the interruption end this holds only when wantRunning is true. With wantRunning false and not lost, IosInterruptionEndAction(false,false).startUnit is false and IosResumeCommits returns true, so the glue ends SUSPENDED and posts RESUMED with no AudioOutputUnitStart (unchanged from 979a121, and the fixer's own test comment says so: os_glue_logic_test.cpp:559-560 'the app does not want it running: resume without a start (as at 979a121)'). So one sentence on the owner's list describes something the code does not do in that row. Everything else in (d) matches: an exhaustive old-vs-new comparison found no changed behaviour outside (d). Reach through the real driver is small (AudioDriver::Stop() closes the device, so wantRunning=false with an open device is the window between Open and Start).

**Evidence.** platform/src/apple/endpoint_logic.hpp:141-158 (startUnit = !lost && wantRunning; commits = !plan.startUnit || started); platform/test/os_glue_logic_test.cpp:576-581 expects resumed=1 for lost 0, want 0. Run on the real glue (fake OS): scenario T3 'began ; Stop() ; ended(ShouldResume)' -> 'ev[R] AUStart=0 | I=0 lost=0 W=0 run=0 | game: suspended=0' (fake/scenarios.txt:16-20). Depth-6 exhaustive run (16 actions, 16,777,216 sequences per mode, old 110e3e1 glue vs new 11fe712 glue): 111 kinds of first difference, all at ended(ShouldResume) processing or Start()/snd_resume with interrupted_ set, all of the forms described in (d) (fake/explore6.txt, fake/explore6b.txt).

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-platform/fake/harness (T3, T12, T22 in fake/scenarios.txt); /home/user/sonus-refute/scratch/fixes/review-platform/fake/harness 6 6 for the exhaustive comparison (about 55 s, single thread)

**Suggested fix.** In (d) write '失っていなくてアプリが再生を求めているときは、ユニットを起こせたときだけ…' and add '求めていないとき（Stop() のあと）は起こさずに RESUMED を出す（979a121 と同じ）'. Text only.

**Verifier (corrected claim).** Every statement of the finding checks out; it is a text-only inaccuracy, not a behaviour defect. spec/interface/acceptance/device-adaptive-audio.md:118 (d) says for the not-lost case 「ユニットを起こせたときだけ SUSPENDED を終えて RESUMED を出す（起こせなければ何も出さず…）」. That is true for Start() while interrupted (Start() sets wantRunning_ first) and for an interruption end with wantRunning_ true. For an interruption that ends with ShouldResume while not lost and wantRunning_ is false, the glue makes no AudioOutputUnitStart call and still clears interrupted_ and posts RESUMED. This sub-case is unchanged from 979a121 (979a121 lines 409-412: `interrupted_ = false; unit_.Stop(); if (wantRunning_) StartUnit(); PostEvent(Resumed…)`) and is exactly what the previous verifier's fix advice asked for (FINAL-refutation.md, platform-4: `if (!wantRunning_ || StartUnit()) { interrupted_ = false; PostEvent(Resumed…); }`), so the code is right and the report sentence dropped the condition. Addition the reviewer did not name: the same short form is in the §5.3 checklist row the same fix added, device-adaptive-audio.md:335 (「失っていなければユニットを起こし、起きたら RESUMED」). Reach through the real driver is small, as the reviewer says: observers are registered in Open (coreaudio_output_device.cpp:273), wantRunning_ becomes true only in Start (:316), AudioDriver::Stop() stops and closes (audio_driver.cpp:144-148) and api/compose never stops the device without closing it (compose.cpp:446 is teardown), so wantRunning_ == false with an open device is the Open -> Start window of AudioDriver::Start (or a host that drives IOutputDevice itself and calls Stop() without Close()).

**Verifier (evidence).** All run or read by me in /home/user/sonus-refute/scratch/fixes/verify-platform/ (worktree untouched).

1. Text: `sed -n 118p spec/interface/acceptance/device-adaptive-audio.md` contains 「(d) iOS: … 失っていないときは、ユニットを起こせたときだけ SUSPENDED を終えて RESUMED を出す（起こせなければ何も出さず、`Start()` は false。979a121 では失っていてもユニットを起こし、割り込みの終わりでは起こせなくても RESUMED を出した。…platform-4）」. No wantRunning condition anywhere in the row. Line 335 has the same short form.

2. Code: platform/src/apple/endpoint_logic.hpp:154-158 (`IosInterruptionEndAction(lost, wantRunning)` = `{!lost && wantRunning}`; `IosResumeCommits(plan, started)` = `!plan.startUnit || started`); glue coreaudio_output_device.cpp:440-445 (`plan = IosInterruptionEndAction(lost_.lost, wantRunning_); started = plan.startUnit && StartUnit(); if (IosResumeCommits(plan, started)) { interrupted_ = false; PostEvent(Resumed…) }`). The header comment :147-152 and the test comment os_glue_logic_test.cpp:559-560 ("the app does not want it running: resume without a start (as at 979a121)") state the rule correctly; the test loop :576-581 expects resumed for lost 0 / want 0.

3. Pure decision, my own program d/plan.cpp compiled against the worktree header (`g++ -std=c++20 -I$W/platform/src -I$W/contract/internal/include -I$W/contract/public/include … plan.cpp && ./plan`):
   `lost=0 wantRunning=0 startWouldSucceed=0 -> AudioOutputUnitStart called=0 RESUMED posted=1`
   `lost=0 wantRunning=0 startWouldSucceed=1 -> AudioOutputUnitStart called=0 RESUMED posted=1`
   `lost=0 wantRunning=1 startWouldSucceed=0 -> AudioOutputUnitStart called=1 RESUMED posted=0`
   `lost=0 wantRunning=1 startWouldSucceed=1 -> AudioOutputUnitStart called=1 RESUMED posted=1`
   Start() while interrupted, lost=0: called=1, RESUMED only when the start succeeds (matches the sentence).

4. Built test: `build/platform/test/platform_os_glue_logic_test --filter IosResumeAfterInterruption` -> `[       OK ] OsGlueApple.IosResumeAfterInterruption`, 1 run, 0 failed.

5. Real glue on a fake OS: I read the reviewer's harness (fake SDK, fake session whose Forward() is the plain C++ body, driver that compiles the worktree's coreaudio_output_device.cpp and coreaudio_unit.cpp unchanged with -D__APPLE__ -DTARGET_OS_IPHONE=1, and 110e3e1's two files as the old variant), took my own copy of the 110e3e1 files with `git show` (cmp: identical to the reviewer's), rebuilt everything in my scratch directory and ran it. Scenario T3 (began ; Stop() ; ended(ShouldResume) ; Start()):
   `ended(ShouldResume)          new: ev[R   ] Start()=-1 AUStart=0(lost:0 uninit:0) | I=0 lost=0 uf=0 W=0 run=0 unitStarted=0 | game: suspended=0 lostNow=0`
   with no OLD line for that step (old and new identical). T22 (lost, W=0) likewise posts R with AUStart=0.

6. Exhaustive comparison rerun: `./fake/harness 6` (39.5 s) -> `exploration depth 6 manageSession=1: 16777216 sequences, 481200 differ old vs new`, `differences old -> new, by first differing step (111 kinds)`. The three kinds at ended(ShouldResume) all have W=1 before the step (`before: I=1 lost=0 W=1 | startFails=1 | old: ev[R] … -> new: ev[] … I=1`; `lost=1 W=1` twice: AUStart 1 -> 0); `grep "at ended(ShouldResume).*W=0"` gives nothing, so the wantRunning=false end is unchanged. The other kinds are Start()/snd_resume with I=1 before, and drains of held notifications. The manageSession=0 half (the reviewer's explore6b.txt) I did not rerun.

7. 979a121: `git show 979a121:platform/src/apple/coreaudio_output_device.cpp | sed -n 403,414p` shows the same wantRunning_-gated start followed by an unconditional RESUMED.

Not run: any real iOS device or Apple SDK build (not possible here); the fake's behaviour of AudioOutputUnitStart is an assumption, but this finding does not depend on it (no start call is made in the case at issue).

**Verifier (fixAdvice).** Document text only; no code, no test. Low end of minor: the row is the owner's list of changes since 979a121 and the missing case is an unchanged one with a small reach, so no owner decision depends on it, but the sentence as written states a rule the code does not follow.

(1) spec/interface/acceptance/device-adaptive-audio.md:118, in (d), replace 「失っていないときは、ユニットを起こせたときだけ SUSPENDED を終えて RESUMED を出す（起こせなければ何も出さず、`Start()` は false。」 with, for example: 「失っていないときは、ユニットを起こし、起こせたときだけ SUSPENDED を終えて RESUMED を出す（起こせなければ何も出さず、`Start()` は false）。ただし割り込みの終わりで、アプリが再生を求めていないとき（`Start()` の前、または `Stop()` のあと）は、ユニットを起こさずに RESUMED を出す（979a121 と同じ）。（」 and keep the rest of the parenthesis (the 979a121 comparison and the platform-4 reference) as it is.

(2) Same edit for consistency in the §5.3 checklist row at :335: 「失っていなければユニットを起こし、起きたら RESUMED（起きなければ何も出さず SUSPENDED のまま）」 -> add 「アプリが再生を求めていないときの割り込みの終わりは、起こさずに RESUMED」.

Leave endpoint_logic.hpp, the glue and the test alone: they already implement and state the rule the previous verifier specified.

## 観点: docs-rules（文書の直し（項目 9〜19）とコード・外の事実との照合、メモリの増え方の測り直し、作業の決まり）

### 確かめて問題が無かったこと

Everything below was checked at 11fe712 in /home/user/sonus-refute/wt/final; files I wrote are under /home/user/sonus-refute/scratch/fixes/review-docs-rules/.

(1) O17, code part: correct. platform/src/linux/alsa_output_device.cpp and alsa_pcm.cpp read in full; grep for chmap in platform/src/linux and platform/include has no hit; my harness alsa/chan_order (ALSA backend on a private file PCM) shows slot c of every recorded frame equals callback channel c for 6 and 8 channels. Mock tests the README names, run from the prebuilt gcc build: integration_indep_device_profile_acceptance_spatial_test RearPlacementFollowsTheRenderOnly OK, integration_device_profile_acceptance_test SurroundNeedsAWideRender OK ('BL 93.1883 BR 93.1883'), api_output_profile_test SurroundRecipe OK. Outside facts confirmed from primary sources: surround51/71 (local alsa-lib conf), kernel snd_pcm_std_chmaps, HDA analog, generic HDA HDMI, PulseAudio and PipeWire ALSA plugins. The HDMI generalisation is finding 2.

(2) Item 10 memory: correct. Built 979a121 (Release) in scratch, compiled one small game against the 979a121 public headers, linked it to 979a121 and to head: 623 -> 625 calls, 95,506,428 -> 95,609,476 bytes = +103,048 (defaults, 2 ch, MANUAL). 4096/512 voices: +385,672; 256/32: +32,392. Per-allocation differences match the report (VoiceSpatialMix 116 -> 180 per voice, ItemInput 1872 -> 1984, 8512 -> 9920, 9024 -> 10112, new 1536 + 2816, device 288 -> 488). The formula held in every other configuration tried: 6 ch (+107,144), 8 ch (+109,192), max_snapshots 1 (+101,536), 8 ch / snapshots 1 / virtual 300 / real 77 / fade 3 (+48,800), fade 0 and 64, listeners 1, SILENT kind, and a game-owned device (+102,848, no built-in device object). D-236's '0 でも確保する' confirmed (max_binaural_voices 0 with head headers gives the old-game figures).

(3) Latency: raw value never appears in snd_stats.output_latency_s or audible_delay_seconds, at create or after a change; 60.0 refused, largest double below 60 passes; 979a121 showed raw values. Wording issue is finding 3.

(4) O18: binaural.hpp diff is one comment hunk, no numeric value changed; header, D-236, proposal 2.7, acceptance 2.1 row 7 / O10 / O18 state the provenance as required (two of five rows compared in a secondary source, original not checked, owner decision 2026-12-23). Leftovers are finding 4.

(5) Acceptance sections 3/4: the real Praesidium line is quoted as status error; the reference run (086ed37) is labelled 'passed には数えない'; the sentence that CI does not build the tool configuration matches .github/workflows/ci.yml (five PR jobs, no SND_BUILD_TOOL_CORE); no clang Release pass is claimed. Test counts confirmed with ctest -N: 359 registered / 1 disabled, 444 / 4 with tool core. UNVERIFIED( count: 33 at 110e3e1, 40 at e609b2f and head; all 40 marks are cited in section 5 with the right file:line (script). Design 4.7 livelink-1 sentence, the 2.3 descriptions of core-3 / api-2 / livelink-3 / tooling-1 / platform-4 and (d), M19 at value_applier.cpp:298-301, the 'bad config line' note, and the named tests all match the code.

(6) Rules. Tests: only additions except these changed lines in existing test files, none of which weakens a check -- livelink_v12_common.hpp: ProfileBank gets 'bool snapRows = false'; the row lambda gets 'snd::Id snapshot = 0u' and writes it instead of the literal 0u; 'if (rows) w.AddTable(op)' becomes 'if (rows || snapRows)'. livelink_v12_record_test.cpp: Replay gets 'bool snapRows = false' and loads ProfileBank(rows) unless snapRows; MidRunPlan gets 'snapRows = false' and RecordMidRunWith the same conditional. core_output_profile_test.cpp: one added include. With the defaults the old callers build the same bank. All edited test files are ones the brief names. git diff 110e3e1 11fe712 -- contract: empty (10 changed frozen lines since 979a121, as STATUS records). Model names: none in added lines or commit bodies outside trailer lines ('no-opus' is the CI job / codec; 'claude/...' is the branch name in merge subjects). wip/ holds only README.md; both patches were deleted in the range. praesidium.json: unchanged, 197 units, no duplicate, every changed .cpp has exactly one unit, no unit points to a missing file, no new file in the range. No external code or data in the code diff (OutsideRange was moved between Sonus files; the binaural change is a comment).

Not raised as findings: the documents label the 6-channel order 'L R C LFE BL BR' while dsp/include/snd/dsp/pan.hpp:7 calls channels 4/5 'SL SR'; FINAL-fixer.md says 'no existing test changed' while three helper signatures did (behaviour-preserving, listed above); the output-stage allocation also depends on the block size (D-230 states 256-frame blocks). No finding was dropped for the limit of 8.

No fact in this report comes from the user's memory.

### 確かめていないこと

Not run by me: the full suites at head in any configuration (only the 13 clang 18 Release tests matching 'output_profile|v12_record', and single tests from the gcc builds); the fixer's result lines for e609b2f / 7ad4242 (gcc Debug, clang Debug, both sanitizers, gcc Release, tool core, MinGW) and the 'fails without each fix' mutation runs; Praesidium in any form. Not checkable here: the Apple and Windows glue (not compilable on this host; statements about them were compared with the source by reading only), any real sound card or HDMI / USB device, kernels other than the v6.6 sources I fetched (the tag of patch_hdmi.c was not re-checked) and distribution-specific ALSA configurations. The Brown & Duda paper was not consulted; the head-shadow part of finding 4 rests on the header's own wording and the refutation report. Sentences of the acceptance report that this range did not touch (for example '315 ファイル' / '177 本' in section 3, which are 320 / 182 at head) were not reviewed. Orchestrator-owned handoff files (STATUS.md, FINAL.md, NEXT-SESSION.md) were read only as far as the checks needed.

One side effect to report: the ctest call above ran in the worktree's existing build-clang-rel directory and rewrote its Testing/Temporary/LastTest.log, LastTestsFailed.log and CTestCostData.txt (untracked build output; git status is clean, HEAD unchanged). All other runs executed prebuilt binaries directly or used my scratch directory. Scratch also holds public kernel / alsa-plugins / PipeWire / PulseAudio source files fetched for check (1) (ext/), nothing of which entered the worktree.

### 指摘 docs-rules-1: Acceptance report has no result for the final code: item 20 is promised a row that does not exist, and is missing from the list of post-review code changes

- 重さ（指摘した側）: major
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:164
- 反証の側の判定: confirmed（重さ minor）

**Claim.** At 11fe712 the code differs from the code the acceptance report covers. Item 20 (19cd499: core/src/output_profile.cpp EffectiveOffset, +34/-3, plus 44 test lines) came in after e609b2f, but: (a) the clang 18 Release row says the fix is item 20 and '結果はそのあとの行に書く' -- the next row is MSVC, no such row exists; (b) every result line of section 3 and both Praesidium runs of section 4 are for e609b2f / 7ad4242 / 086ed37, i.e. code without item 20, while the header (line 5) says later commits are 'documents and STATUS.md only, or the additional fix written in section 3' -- section 3 contains nothing about it except the dangling sentence; (c) the section 2.3 row that lists every code change made after the review (line 121) lists core-3, livelink-1, api-2, livelink-3, tooling-1, tooling-2, platform-4 and not item 20; (d) reports/FINAL-fixer.md lines 3 and 9 point to an item-20 section ('Item 20 ... is the last section', 'item 20 -- see its section') that is not in the file (last heading: 'Things in the documents or the review that were wrong or different'). Brief item 19 asks for sections 3/4 'after your last code commit ... the hash of your final head ... every fix of this list in the place the report keeps changes made after a review'. Nothing stated about e609b2f is false, but no product document records any test result for the code at head, and item 20 is recorded nowhere outside STATUS.md (which says of clang Release at line 972: '通るはず（まだ確かめていない）').

**Evidence.** git diff e609b2f 11fe712 --stat -- ':!spec' ':!README.md' -> core/src/output_profile.cpp 34 +++, core/test/core_output_profile_test.cpp 44 +, dsp/include/snd/dsp/binaural.hpp (comment). git grep -n '19cd499|項目 20|EffectiveOffset' in README.md, spec/architecture, spec/interface -> only acceptance:164. acceptance:5, :121, :153-165 (all rows '(e609b2f)' or '(7ad4242)'), :222 and :230 (Praesidium for e609b2f / 086ed37). FINAL-fixer.md headings (grep '^#'): Commits, Items, Tests that fail without each fix, Document sentences, Item 10, Item 7, Results ('On e609b2f ...'), What I did not check, Things ... wrong or different. RAN at 11fe712 (prebuilt clang 18 Release build): ctest --test-dir /home/user/sonus-refute/wt/final/build-clang-rel -j2 -R 'output_profile|v12_record' -> '92% tests passed, 1 tests failed out of 13', failed: 288 - livelink_indep_v12_record_test (the known padding-compare test); core_output_profile_test, indep_core_output_profile_test, api_indep_output_profile_test, livelink_v12_record_test passed. So the missing row would read 'the four item-20 tests pass, one known test still fails' -- that is not written anywhere. The full suites and Praesidium on a commit containing 19cd499: not run by me.

**Reproduction.** sed -n 160,166p spec/interface/acceptance/device-adaptive-audio.md; sed -n 121p (same file); grep -n '^#' spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md; ctest --test-dir build-clang-rel -j2 -R 'output_profile|v12_record'

**Suggested fix.** After item 20: add the promised clang 18 Release row with the real result line and hash (including the one known failing test by name), re-run and record the six configurations and the real Praesidium line on a commit that contains 19cd499 (or say explicitly which rows were not re-run and that only core/src/output_profile.cpp and its test changed), add item 20 to the section 2.3 row (what changed: the published latency offset no longer depends on the compiler / DAZ; test that fails without it), correct the header line 5, and add the item-20 section to FINAL-fixer.md or remove the two references.

**Verifier (corrected claim).** All four parts of the finding hold at 11fe712; only the severity and one number need correcting.

- **(a) Dangling row.** `spec/interface/acceptance/device-adaptive-audio.md:164` (clang 18 Release) ends with 「直しは追加の項目 20 で、結果はそのあとの行に書く」. Line 165 is the MSVC row, and nothing else in section 3 (lines 148-216) mentions item 20.
- **(b) No result for head code.** Every result in sections 3 and 4 is for e609b2f, 7ad4242, 086ed37 or 2cf6b7c. Head also contains 19cd499, which changes `EffectiveOffset` in `core/src/output_profile.cpp` and adds 44 test lines. The header at line 5 names no hash for it and points to "the additional fix written in section 3", which is only that dangling sentence.
- **(c) Section 2.3 omits item 20.** Line 121 lists core-3, livelink-1, api-2, livelink-3, tooling-1, tooling-2 and platform-4, and says each has a test that fails without it. Item 20 is a change to package 07's file after 07 was complete and is not listed.
- **(d) Fixer report points to a missing section.** `reports/FINAL-fixer.md` lines 3 and 9 refer to an item-20 section. The last heading is "Things in the documents or the review that were wrong or different" (line 110), and its Results section covers e609b2f / 7ad4242 only.

Corrections to the finding:
- The product diff of 19cd499 is +31/-3 (34 changed lines), not +34/-3.
- Line 5 is not false: its hedge does cover a later fix. It is incomplete.
- No statement in the report is untrue and nothing unverified is written as done, so the owner's rule 「未実装・未確認を完了と書かない」 is not broken. The gap is against brief item 19 ("after your last code commit ... the hash of your final head") and the fixer's own forward references.

I rate it minor, not major.

**Verifier (evidence).** All commands were run against `/home/user/sonus-refute/wt/final` (HEAD = 11fe712, tree clean).

**The documents were not updated after the item-20 commit**
- `git log 110e3e1..11fe712 -- spec/interface/acceptance/device-adaptive-audio.md spec/handoff/.../reports/FINAL-fixer.md` returns only 4d748f2 (committed 19:12:03).
- 19cd499 has parent 49e1394, the merge that contains 4d748f2; `git merge-base --is-ancestor 4d748f2 19cd499` succeeds.
- `git diff --stat 19cd499 11fe712` shows only `STATUS.md` and `prompts/b-common.md`.

**Head code differs from the reported code**
- `git diff e609b2f 11fe712 --stat -- ':!spec' ':!README.md'` lists `core/src/output_profile.cpp` (34), `core/test/core_output_profile_test.cpp` (44) and `dsp/include/snd/dsp/binaural.hpp` (28).
- `git show --numstat 19cd499` gives 31/3 for `output_profile.cpp` and 44/0 for the test.
- The diff is real audio-thread logic: a new `FloatToDoubleExact` and a rewritten `EffectiveOffset` that selects on bits.

**Item 20 is recorded nowhere else**
- `git grep -nE '19cd499|項目 20|EffectiveOffset|item 20' 11fe712 -- README.md spec/architecture spec/interface` returns only acceptance:164.
- `git grep -c 19cd499 11fe712 -- spec/handoff` returns nothing; `STATUS.md` has no row for 19cd499.
- `STATUS.md:972` still reads 「Release は上の項目 20 の直しのあとに通るはず（まだ確かめていない）」.
- `STATUS.md:950` asked the fixer to also check for the same shape elsewhere (「同じ形がほかに無いかも調べさせる」); that result is not written down either.

**Cited lines checked**
- Lines 5, 121, 153, 164, 165, 222 and 230 of the acceptance report read as the finding says.
- `grep -n 'e609b2f\|7ad4242\|086ed37'` hits lines 5, 153, 157-164, 167, 222, 230 and 233.
- `grep -n '^#' reports/FINAL-fixer.md` shows nine headings, none for item 20; lines 3 and 9 are as quoted.
- Brief item 19 is at `prompts/b-fixer-FINAL.md:38`.

**Tests run at 11fe712 on the prebuilt binaries**
- `ctest --test-dir build-clang-rel -j2 -R 'output_profile|v12_record'`: `92% tests passed, 1 tests failed out of 13`. The failure is 288 `livelink_indep_v12_record_test`, the known padding-compare test.
- The same filter in `build` (gcc Debug, tool-core): `100% tests passed, 0 tests failed out of 23`.
- The same filter in `build-rel` (gcc Release): `100% tests passed, 0 tests failed out of 13`.
- `build-clang-rel/core/libsonus_core.a` is newer than `core/src/output_profile.cpp`, and CMakeCache shows Release with clang++-18.

**Not run:** the full suites in the six configurations, MinGW, and Praesidium on a commit containing 19cd499.

**Why minor rather than major**
- Nothing written is false and product behaviour is unaffected.
- `STATUS.md` rated the earlier missing-row findings on this same report (rules-1, rules-3) as 軽い.
- The rows have to be refreshed again anyway once the independent tester's padding-test commit moves the head.
- It still has to be closed before the fixes are marked complete: brief item 19 is explicit, and the acceptance report is the product document the owner reads.

**Verifier (fixAdvice).** One documents-only commit, made after the last code or test commit (best after the independent tester's padding-test fix lands, so the hash is final):

1. **Acceptance section 3.** Replace the dangling sentence at line 164 with a real clang 18 Release row: the verbatim ctest result line and the hash of a commit containing 19cd499, naming `livelink_indep_v12_record_test` if it still fails.
2. **Other configurations and Praesidium.** For gcc Debug, clang Debug, asan/ubsan, tsan, gcc Release, tool-core, MinGW and section 4, either re-run and record with that hash, or say explicitly that they were not re-run on 19cd499 and that only `core/src/output_profile.cpp` (`EffectiveOffset`) and `core/test/core_output_profile_test.cpp` changed since e609b2f.
3. **Section 2.3.** Add item 20 beside line 121: file and function, "changed after 07 was complete", what changed (the published latency offset no longer depends on the compiler, optimisation level or FTZ/DAZ), and the test that fails without it and in which configuration (clang 18 Release only).
4. **Header line 5.** Name 19cd499 as the additional code commit.
5. **`reports/FINAL-fixer.md`.** Add the item-20 section that lines 3 and 9 promise: what changed, the test that fails without it, results, and the outcome of the "same shape elsewhere" search `STATUS.md:950` asked for. Otherwise remove the two references.

No code change is needed.

### 指摘 docs-rules-2: O17 text states as fact that 'HDMI' takes the ALSA standard order and that only WAVE-order PCMs reach the rear; kernel sources show HDMI PCMs with other orders

- 重さ（指摘した側）: minor
- 場所: `README.md`:36
- 反証の側の判定: partially-confirmed（重さ minor）

**Claim.** README:35-39 and :326-330, design.md:274, acceptance :46, :345, :382-385 say (no 未確認 mark on this part) that 'surround51 / surround71、HDA と HDMI（カーネルの標準のマップ）、PulseAudio / PipeWire の default' take FL FR RL RR FC LFE, that on such PCMs the rear of a 6/8-channel render comes out of centre and LFE, and that the render reaches the rear speakers 'only' (だけ) on a WAVE-order PCM. For HDMI this is true only for the generic HDA HDMI path. (i) The generic ASoC HDMI codec (used by SoC / DRM-bridge HDMI outputs) offers for 6 channels only CEA order FL FR LFE FC RL RR: there Sonus' rear lands on the rear speakers and C/LFE are swapped. (ii) The legacy NVIDIA HDA HDMI codec registers snd_pcm_alt_chmaps, which is FL FR FC LFE RL RR [SL SR] -- exactly Sonus' render order. So 'HDMI' as a class and 'だけ' are wrong as written; the statement came from the brief and was not checked. Code part is correct: the backend writes the callback order unchanged and never touches a channel map.

**Evidence.** Primary sources (fetched to /home/user/sonus-refute/scratch/fixes/review-docs-rules/ext/, Linux v6.6 tree; the tag of patch_hdmi.c was not re-checked): sound/soc/codecs/hdmi-codec.c:65 hdmi_codec_8ch_chmaps, :98-100 '{ .channels = 6, /* CA_ID 0x0B */ .map = { FL, FR, LFE, FC, RL, RR } }' (no 6-channel entry in ALSA order); sound/pci/hda/patch_hdmi.c:3695-3697 'snd_pcm_add_chmap_ctls(info->pcm, SNDRV_PCM_STREAM_PLAYBACK, snd_pcm_alt_chmaps, 8, 0, &chmap)' in nvhdmi_7x_8ch_build_controls; sound/core/pcm_lib.c:2381-2399 'alternative channel maps with CLFE <-> surround swapped' = FL FR FC LFE RL RR (SL SR). Confirmed as the documents say: /usr/share/alsa/pcm/surround51.conf and surround71.conf (alsa-lib 1.2.11); pcm_lib.c:2360-2378 snd_pcm_std_chmaps; sound/pci/hda/hda_codec.c:3077 (HDA analog uses snd_pcm_std_chmaps unless the codec sets one); sound/hda/hdmi_chmap.c:77-91 ('ALSA sequence is ... ch2 rear left, ch3 rear right, ch4 center, ch5 LFE'); alsa-plugins pulse/pcm_pulse.c:697 pa_channel_map_init_auto(..., PA_CHANNEL_MAP_ALSA) with pulseaudio channelmap.c:254-286; PipeWire pcm_pipewire.c set_default_channels (6: FL FR RL RR FC LFE). USB example: /usr/share/alsa/cards/USB-Audio.conf:381-387 routes surround51 (ttable 2->4, 3->5, 4->2, 5->3), so a USB card's surround51: PCM takes ALSA order and only its hw: PCM takes descriptor order (sound/usb/stream.c:242 uac1_maps) -- the documents hedge this one with '確かめていない'. RAN for the code part: scratch harness alsa/chan_order (ALSA backend on a private file PCM, callback writes (c+1)/16 into channel c): 'asked 6 ch: device 6 ch ... slots [0]=1 [1]=2 [2]=3 [3]=4 [4]=5 [5]=6 ... not equal to their callback channel: 0', same for 8 ch; grep -rn 'chmap' platform/src/linux platform/include -> no hit; integration_indep_device_profile_acceptance_spatial_test --filter RearPlacementFollowsTheRenderOnly OK ('behind, no report: L 0.000 R 0.000 SL 172.489 SR 172.489').

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-docs-rules/alsa/chan_order <dir> (source chan_order.cpp next to it); sed -n 95,101p ext/hdmi-codec.c; sed -n 3693,3698p ext/patch_hdmi.c; sed -n 2381,2399p ext/pcm_lib.c

**Suggested fix.** In the six places: name what was checked ('surround51 / surround71, HDA のアナログ, HDA の HDMI の既定のマップ, PulseAudio / PipeWire の default'), say that other HDMI drivers take other orders (ASoC の HDMI は CEA の順 FL FR LFE FC RL RR、一部は WAVE の順) and that which order a PCM takes depends on the driver and the PCM (未確認、実物のカードで確かめる), and drop 'だけ' (replace by 'WAVE の順を取る PCM のとき').

**Verifier (corrected claim).** The core of the finding holds; two of its sub-statements are too broad.

HOLDS (re-derived from primary sources I fetched myself): all six places written by fix item 9 name "HDMI" as a class of PCM that takes the ALSA standard order FL FR RL RR FC LFE [SL SR], and state it flatly while hedging only the USB example with 「確かめていない」: README.md:36 (「HDA と HDMI（カーネルの標準のマップ）」), README.md:328 (「HDA と HDMI のカーネルの標準のマップ」), spec/architecture/design.md:274, spec/interface/acceptance/device-adaptive-audio.md:46, :345 and :382 (the last two say just 「HDA と HDMI」). In Linux v6.6 this is true for HDA analog and for the generic HDA HDMI path only. It is false for (i) the generic ASoC HDMI codec (sound/soc/codecs/hdmi-codec.c:65-180: every 6-channel entry is CEA order, 5.1 = FL FR LFE FC RL RR; used e.g. by vc4, drivers/gpu/drm/vc4/vc4_hdmi.c:2662-2777, and alsa-lib's cards/vc4-hdmi.conf adds no route), where Sonus' render gives C->LFE, LFE->FC, rear->rear; and (ii) the legacy NVIDIA MCP77/78/79 HDA HDMI codec (sound/pci/hda/patch_hdmi.c:3695-3697 registers snd_pcm_alt_chmaps = FL FR FC LFE RL RR [SL SR], i.e. exactly Sonus' order).

NARROWER THAN REPORTED:
(a) The sentence "the render reaches the rear speakers only (だけ) on a WAVE-order PCM" exists in only two of the six places: README.md:38-39 and design.md:274. It is strictly false there (on a CEA-order PCM the render's slots 4/5 land on RL RR). README.md:329-330 and acceptance :383-384 say instead that building 6 / 8 channels is "meaningful only" (だけ意味がある / 意味があるのは…だけ) on a WAVE-order PCM, which is correct (on CEA order C and LFE are swapped), and acceptance :46 and :345 have no だけ at all. So "drop だけ in the six places" is wrong advice for four of them.
(b) "no 未確認 mark on this part" is imprecise: acceptance :46 and :345 are table rows whose result column is 未確認, README:35-39 sits under 「できないこと・確かめていないこと」 and acceptance :382 under 6.1 「残った穴」. What is true is that inside those passages only the USB example carries 「確かめていない」, so the HDMI classification reads as a checked fact.
(c) The text is not a fixer deviation: it reproduces brief item 9 (prompts/b-fixer-FINAL.md:28, "HDA and HDMI through the kernel's standard map") and STATUS.md:258 word for word. The error is inherited from the brief, whose own source marked exactly this fact as unchecked: reports/FINAL-refutation.md:110 "Not run (from knowledge of the upstream source): ... that HDA and HDMI expose snd_pcm_std_chmaps".

The code part is correct as the finding says (the backend writes the callback order unchanged, no channel map is read or set).

**Verifier (evidence).** All files I wrote are under /home/user/sonus-refute/scratch/fixes/verify-docs-rules/.

1. Document text (read in the worktree at 11fe712, added by the diff 110e3e1..11fe712 - `git diff 110e3e1 11fe712 -- README.md spec/architecture/design.md spec/interface/acceptance/device-adaptive-audio.md | grep '^+' | grep 'HDA と HDMI'` shows all of them as added lines):
- README.md:36-39: 「…surround51 / surround71、HDA と HDMI（カーネルの標準のマップ）、PulseAudio / PipeWire の `default` はこの順を取る。そういう PCM では 6 / 8 チャンネルの描画の後ろの音がセンターと LFE に出る。6 / 8 チャンネルで作った描画が後ろのスピーカーに届くのは、WAVE の順を取る PCM（たとえば USB Audio Class の機器。確かめていない）だけ。」
- README.md:327-330: 「…surround51 / surround71、HDA と HDMI のカーネルの標準のマップ、PulseAudio / PipeWire の `default`）の PCM では…後ろの音はセンターと LFE に出る。`output_channels` を 6 / 8 にして作るのは、WAVE の順を取る PCM（…）のときだけ意味がある。」
- design.md:274: 「…HDA と HDMI（カーネルの標準のマップ）…がこの順を取るので…6 / 8チャンネルで作って後ろへ届くのは、WAVE の順を取る PCM（…確かめていない）だけ。」
- acceptance :46 (result column 未確認): 「…（surround51 / surround71、HDA と HDMI のカーネルの標準のマップ、PulseAudio / PipeWire の `default`）では…センターと LFE に出る」; :345 (result 未確認): 「標準の順…の PCM（surround51 / surround71、HDA と HDMI、PulseAudio / PipeWire の `default`）では後ろの音がセンターと LFE に出る」; :382-384: 「…HDA と HDMI、…の PCM では…センターと LFE に出る。6 / 8 チャンネルで作って意味があるのは WAVE の順を取る PCM（…確かめていない）だけ。」

2. Outside facts, fetched independently (curl from raw.githubusercontent.com/torvalds/linux/v6.6/..., saved under ext/): `cmp` against the reviewer's copies -> identical for hdmi-codec.c, patch_hdmi.c, pcm_lib.c, hdmi_chmap.c, hda_codec.c, stream.c (so the reviewer's patch_hdmi.c is the v6.6 file; that open point is closed).
- sound/soc/codecs/hdmi-codec.c:65 hdmi_codec_8ch_chmaps; `grep -n 'channels = 6'` -> eight entries, CA 0x04..0x0B, all with slot 2 = LFE/NA, slot 3 = FC/NA, slots 4,5 = RC or RL RR; :98-100 '{ .channels = 6, /* CA_ID 0x0B */ .map = { FL, FR, LFE, FC, RL, RR } }'; :129-132 CA 0x13 = FL FR LFE FC RL RR RLC RRC. No reference to snd_pcm_std_chmaps in the file; :528/:535 hw_params sets cea.channel_allocation = ca_id and chmap_idx = ca_id (fixed map, no reorder).
- drivers/gpu/drm/vc4/vc4_hdmi.c:2662-2664, :2774 (v6.6): vc4 registers HDMI_CODEC_DRV_NAME with max_i2s_channels = 8, so a real, common HDMI output uses this table. /usr/share/alsa/cards/vc4-hdmi.conf (alsa-lib 1.2.11 on this host): hdmi and default are iec958/plug/softvol over hw with no route/ttable.
- sound/pci/hda/patch_hdmi.c:3682-3711 nvhdmi_7x_8ch_build_controls: 'snd_pcm_add_chmap_ctls(info->pcm, SNDRV_PCM_STREAM_PLAYBACK, snd_pcm_alt_chmaps, 8, 0, &chmap)'; :3724 installed by patch_nvhdmi_8ch_7x; :4517-4522 used for 0x10de0002..0007 (MCP77/78/79 HDMI).
- sound/core/pcm_lib.c:2360-2378 snd_pcm_std_chmaps (6 ch: FL FR RL RR FC LFE); :2381-2399 snd_pcm_alt_chmaps (6 ch: FL FR FC LFE RL RR; 8 ch adds SL SR).
- Confirms the documents for the HDA cases: hda_codec.c:3077 'elem = hinfo->chmap ? hinfo->chmap : snd_pcm_std_chmaps'; hdmi_chmap.c:77-91 comment 'ALSA sequence is ... ch2 rear left, ch3 rear right, ch4 center, ch5 LFE' and :109 '[0x0b] = { 0x00, 0x11, 0x24, 0x35, 0x43, 0x52, ... }'.
- Still true on today's master (fetched): hdmi-codec.c:100-102 CA 0x0B = FL FR LFE FC RL RR; sound/hda/codecs/hdmi/nvhdmi-mcp.c:268 snd_pcm_alt_chmaps.

3. Derivation, RAN: `python3 -I order_table.py` (maps Sonus' slots L R C LFE BL BR [SL SR] one-to-one onto each map):
 std: 'L->FL R->FR C->RL LFE->RR BL->FC BR->LFE' (rear comes out of FC LFE - as the documents say)
 alt (legacy NVIDIA HDMI): 'L->FL R->FR C->FC LFE->LFE BL->RL BR->RR'
 hdmi-codec CA 0x0B: 'L->FL R->FR C->LFE LFE->FC BL->RL BR->RR'; CA 0x13: '... SL->RLC SR->RRC'
 So on two HDMI driver families the rear does not come out of centre/LFE, and on the CEA one the rear reaches the rear speakers although the PCM is not WAVE order (README:38-39 and design.md:274 だけ is strictly false; README:329-330 and acceptance :383-384 'meaningful only' stays true).

4. Code part, RAN: /home/user/sonus-refute/scratch/fixes/review-docs-rules/alsa/chan_order <my dir> -> 'asked 6 ch: device 6 ch, callback 6 ch ... [0]=1 [1]=2 [2]=3 [3]=4 [4]=5 [5]=6 (x 1/16); slots not equal to their callback channel: 0', same for 8 ch, exit 0 (harness read: private file PCM over null, compares every recorded frame; sound). `grep -rn 'chmap\|set_chmap\|query_chmaps' platform/src/linux platform/include` -> no hit. platform/src/linux/alsa_output_device.cpp:95-100 opens the option's name, else the enumerated one, else "default".

5. Provenance: prompts/b-fixer-FINAL.md:28 and STATUS.md:258 contain the same HDMI wording; reports/FINAL-refutation.md:110 lists 'that HDA and HDMI expose snd_pcm_std_chmaps' under 'Not run (from knowledge of the upstream source)'.

Not run: nothing on real sound hardware (none here); the claim about which order a given card's PCM actually plays is from kernel and alsa-lib sources only.

**Verifier (fixAdvice).** Documents only; no code or test change. The wording came from the brief, so the orchestrator should decide it (and may want to correct the same sentence in STATUS.md:258, where the owner reads O17).

Smallest correct change:
1. In the six places (README.md:36 and :328, design.md:274, acceptance :46, :345, :382) replace 「HDA と HDMI（カーネルの標準のマップ）」 / 「HDA と HDMI のカーネルの標準のマップ」 / 「HDA と HDMI」 by what the kernel source actually supports, and mark the rest as not confirmed, e.g. 「HDA のアナログ出力と HDA の HDMI（既定の対応）」, followed once per passage by: 「HDMI でもドライバによって順が違う（カーネルのソースでは、ASoC の HDMI は CEA の順 FL FR LFE FC RL RR で、センターと LFE が入れ替わる。古い NVIDIA の HDA の HDMI は FL FR FC LFE RL RR）。どの PCM がどの順を取るかは実物のカードでは確かめていない。」
2. Only at README.md:38-39 and design.md:274, change the rear-reach sentence so that it no longer says "only": e.g. 「6 / 8 チャンネルで作った描画がそのまま正しいスピーカーに出るのは、WAVE の順を取る PCM（たとえば USB Audio Class の機器。確かめていない）のときだけ。」 (all channels land correctly only on a WAVE-order PCM - true for std, alt and CEA maps).
3. Leave README.md:329-330 and acceptance :383-384 (「…だけ意味がある」 / 「意味があるのは…だけ」) as they are: they are correct. Do not apply the reviewer's "drop だけ in six places".
4. Keep the result column 未確認 on acceptance :46 and :345; in :345 the instruction to write down the order per PCM can name HDMI as well as USB (「WAVE の順や CEA の順を取る PCM（USB Audio Class、HDA 以外の HDMI など）を書き留める」).

O17 itself (do nothing about the order until checked on real cards) is unaffected.

### 指摘 docs-rules-3: Old-game item 4 says an unusable device latency is 'treated as 0 from snd_create on'; after a device change the previous value is kept, not 0

- 重さ（指摘した側）: minor
- 場所: `spec/interface/proposals/2026-12-01-device-adaptive-audio.md`:45
- 反証の側の判定: confirmed（重さ minor）

**Claim.** The new sentence (proposal section 3 item 4, acceptance :444-445, design.md:276) reads '負・NaN・無限・60 秒以上のとき、snd_create の時点から 0 として扱い ...'. At snd_create that is what happens. When the device returns such a value later (after a CHANGED), the code does not use 0: it keeps the last usable value (api/compose/device_info.cpp:214 'in.latency = LatencyUsable(latency) ? latency : sys.deviceInfo.output_latency_seconds;'; existing test api_output_device_test.cpp:479 'An unusable device value keeps the previous one'). No product document describes the later case, so the sentence is the only description and says something the code does not do. The second half of the sentence is correct: the raw value is never shown in snd_stats.output_latency_s or snd_timing.audible_delay_seconds, at create or later. Boundary as documented: exactly 60.0 is refused, the largest double below 60 is shown as is.

**Evidence.** RAN /home/user/sonus-refute/scratch/fixes/review-docs-rules/lat/lat_test (head Debug libraries, game device via the mock NullOutputDevice, struct_size 408 and sizeof). At create: dev=60, 60.000000000000007, 61, 1e9, DBL_MAX, +-inf, +-nan, -0.5, -1e-300, -4.9e-324 -> 'stats.output_latency_s=0.0106666666 info.latency=0 state.device_latency=0 ... beat residual=0.010666666666666666' (render-ahead only); dev=59.999999999999993 -> 'stats.output_latency_s=60.0106659 ... beat residual=60.010666666666658'. After a CHANGED (device said 0.02 at create): the same unusable values -> 'stats.output_latency_s=0.0306666661 info.latency=0.02 state.device_latency=0.02 timing_latency=0.02 beat residual=0.030666666666666668' (previous value, not 0). 979a121 for comparison (lat/lat979, built from the 979a121 worktree): 60 -> 60.0106659, 1e9 -> 1e+09, inf -> inf, nan -> nan, -0.5 -> -0.489333332, i.e. '前は生の値' is correct.

**Reproduction.** /home/user/sonus-refute/scratch/fixes/review-docs-rules/lat/lat_test and lat/lat979 (sources lat_test.cpp, lat979.cpp in the same directory)

**Suggested fix.** Reword in the three places: '... のとき、その値を使わない（snd_create では 0、あとの機器の変化では直前の使える値のまま）。snd_stats.output_latency_s と snd_timing.audible_delay_seconds に生の値を出さない（前は生の値 ...）'.

**Verifier (corrected claim).** 指摘は再現できた。文書の文は、あとから使えない値が返ったときの動きと合わない。直しが 3 か所（提案 3 節の 4 = proposal:45、受け入れ 6.3 の 4 = acceptance:444-445、design.md:276）に足した文は「負・NaN・無限・60 秒以上のとき、snd_create の時点から 0 として扱い…」。

- snd_create のときは文のとおり 0 になる。
- 作成後の読み直し（CHANGED）で使えない値が返ったときは 0 にならず、直前に公開していた値のまま残る（api/compose/device_info.cpp:214）。
- この「あとの場合」を書いた製品文書はほかに無い（README、design.md、CONTRACTS.md の D-223〜D-226 と D-231、contract/ のヘッダ、受け入れ、提案を検索した）。design.md:126 の「遅延の読み直し」も使えない値には触れていない。
- 文の後半（生の値を出さない）と境界（60.0 ちょうどは拒否、60 のすぐ下は通る）は正しい。

指摘への訂正は 2 点。
1. 残るのは「直前の使える値」ではなく「直前の値」。作成時に 0 に置き換えた値や、ホストが前に報告した値のこともある。
2. この文は指示書 b-fixer-FINAL.md:30（項目 11）の Suggested text と一字一句同じで、FINAL.md:290-292 と :352 も同じ言い方。直しの子セッションは指示どおりに書いており、不正確なのは指示書と FINAL.md の文言のほう。STATUS.md:909 の決定（文書に 4 つめを足す、コードは変えない）とは食い違わない。

文は、作成時から使えない値を返し続ける機器については正確（api-3 が対象にした場合）。ずれるのは、使える値のあとで使えない値に変わる場合だけ。

**Verifier (evidence).** ワークツリーは変更していない（git status --short は 0 行）。自分のファイルは /home/user/sonus-refute/scratch/fixes/verify-docs-rules/lat/ にある。

**コード（読んだ）**
- api/compose/device_info.cpp:214 `in.latency = LatencyUsable(latency) ? latency : sys.deviceInfo.output_latency_seconds;`
- :26 `LatencyUsable` = isfinite && NotNegative && v < 60.0。
- 作成時は compose.cpp:369 と :419 の `UsableLatency`（device_info.cpp:71、使えなければ 0）と、initial の RefreshDeviceInfo（sys.deviceInfo は 0 初期化）で 0 になる。
- 979a121 は compose.cpp:313 と :363 で作成時に生の値を 1 回読むだけで、読み直しは無い。

**既存テスト（実行した）**
- `build/api/test/api_output_device_test --filter DeviceLatencyRefresh`: OK（gcc Debug と build-clang-rel の両方）。:479-484 が「An unusable device value keeps the previous one」（0.05 のあと NaN で 0.05 のまま）を固定している。
- `--filter UnusableLatencyAtCreate`: OK。

**自分のハーネス v_lat.cpp（build の Debug ライブラリにリンク、ゲームの機器はモックの NullOutputDevice、struct_size 408 と sizeof の両方で同じ結果）**
- A: 作成時 NaN → info=0、stats=0.0106666666（先読みだけ）。
- CHANGED inf → 0 のまま。
- CHANGED 0.05 → info=0.05、stats=0.0606666654。
- CHANGED NaN / -0.5 / 60 / 1e9 → どれも info=0.05、stats=0.0606666654 のまま。
- CHANGED 0 → 0。
- B: 作成時 0.02（stats=0.0306666661）のあと CHANGED NaN / inf / -inf / -0.5 / 60 / 61 → どれも info=0.02、stats=0.0306666661。文のとおりなら 0.0106666666 になるはず。

**自分のハーネス v_lat2.cpp**
- 機器がずっと NaN、ホストが 0.2 を報告 → info=0.2、flags=0x20。
- 続けてホストが -1 を報告 → info=0.2、flags=0、stats=0.210666671。残るのは直前の値で、機器の使える値とは限らない。

**指摘側のハーネス**
- lat_test.cpp をソースから自分で作り直し（rev_lat_test）、元のバイナリと出力が完全に一致した（diff で差分なし）。
- 作成時: 60、60.000000000000007、61、1e9、DBL_MAX、±inf、±nan、-0.5、-1e-300、-4.9e-324 → stats=0.0106666666、info=0、beat residual=0.010666666666666666。59.999999999999993 → 60.0106659。
- CHANGED 後（作成時 0.02）: 同じ使えない値 → stats=0.0306666661、info=0.02、device_latency=0.02、timing_latency=0.02、beat residual=0.030666666666666668。「changed」34 行のうち 26 行が info=0.02。
- lat979 は指摘側のバイナリをそのまま実行した（作り直していない）: 60 → 60.0106659、1e9 → 1e+09、inf → inf、nan → nan、-0.5 → -0.489333332。979a121 のコードの読みと合う。

**文書（検索した）**
- `grep -n "NaN|無限|60 秒|60秒|[0, 60)"` を README.md、design.md、CONTRACTS.md、受け入れ、提案、contract/public/include/snd/*.h に掛けた。遅延についての該当は、問題の 3 か所、D-225（ホストの報告の拒否）、sonus.h:158、types.h:521 だけ。
- 「使えない / 前の値 / 直前の値」の検索でも、あとの場合の記述は無い。
- 文の出どころ: b-fixer-FINAL.md:30、FINAL-refutation.md:498（前回の検証側の fixAdvice）、FINAL.md:290-292 と :352。

**Verifier (fixAdvice).** 文書だけを直す。コードは変えない。あとの場合を 0 にすると既存テスト ApiOutputDevice.DeviceLatencyRefresh（api_output_device_test.cpp:479-484）と矛盾し、STATUS.md:909 の「コードは変えない」にも反する。新しいテストも要らない（:479-484 と UnusableLatencyAtCreate が両方の場合を固定している）。

**3 か所の文を次の内容に置き換える**（proposal:45、acceptance:444-445、design.md:276。design.md は字間なしの書き方に合わせる）:

「ゲームの出力機器が返す遅延が負・NaN・無限・60 秒以上のとき、その値を使わない。`snd_create` では 0 として扱い、そのあとの読み直し（CHANGED）では直前の値のままにする。どちらでも `snd_stats.output_latency_s` と `snd_timing.audible_delay_seconds` に生の値を出さない（前は `snd_create` で読んだ生の値。NaN・無限はそのまま出ていた）。」

指摘側の案の「直前の使える値」は「直前の値」にする。作成時に 0 に置き換えた値や、ホストが前に報告した値のこともあるため。

**合わせて直すとよいもの（任意）**
- FINAL.md:290-292 と :352 の同じ文（spec/handoff の帳簿）。
- design.md:126「遅延の読み直し」に 1 節を足す:「読み直した値が使えない（負・NaN・無限・60秒以上）ときは直前の値のまま」。あとの場合を書く場所としてはここが自然。

### 指摘 docs-rules-4: binaural.hpp still labels the block that holds the pinna coefficients 'Sonus-defined constants'; 'the other constants are Sonus-defined' contradicts the same comment's credit for the head-shadow numbers

- 重さ（指摘した側）: minor
- 場所: `dsp/include/snd/dsp/binaural.hpp`:44
- 反証の側の判定: partially-confirmed（重さ minor）

**Claim.** The fix rewrote the header comment (lines 1-23, comment only; no numeric value changed) to say the pinna coefficients appear to be the Brown & Duda (1998) values. The section heading at line 44, '// ---- Sonus-defined constants ----', was left; kPinnaRho / kPinnaA / kPinnaB / kPinnaD / kPinnaTimeBase (lines 84-88) sit under it with no other heading in between, so the file still calls these values Sonus-defined. Second, lines 18-19 ('The other constants are Sonus-defined') and CONTRACTS.md D-236 ('ほかの定数は Sonus の値') cover kShadowAlphaBase 1.05, kShadowAlphaDepth 0.95, kShadowAlphaFreq 1.2 (lines 70-72), while lines 8-10 of the same comment say the head-shadow form '(1.05 + 0.95 cos(1.2 theta), minimum at 150 deg) ... follow the published structural model of Brown & Duda (1998)'; FINAL-refutation.md:1490 (verifier) identifies these as the paper's alpha_min = 0.1, theta_min = 150 deg. Outside the product files, spec/handoff/device-adaptive-audio/FINAL.md:406 still reads 'バイノーラルのモデルと定数（Sonus の値）' (orchestrator-owned).

**Evidence.** By reading and grep (no behaviour involved): git diff 110e3e1 11fe712 -- dsp/include/snd/dsp/binaural.hpp has one hunk '@@ -1,17 +1,23 @@' (comment). sed -n 44p -> '// ---- Sonus-defined constants ----'; sed -n 81,88p -> '// Pinna echoes (quality 1): ...' then the five arrays {0.5,-1.0,0.5,-0.25,0.25}, {1,5,5,5,5}, {2,4,7,11,13}, {0.85,0.35,0.35,0.35,0.35}, 44100.0. git grep -n -i 'Sonus-defined|Sonus の値|no table from' (third_party excluded) -> binaural.hpp:19, binaural.hpp:44, FINAL.md:406, CONTRACTS.md:625 (D-236, with the pinna provenance), the WP-04 brief (history). The original paper was not consulted by me (the brief forbids the fixer to; I did not need it for this finding).

**Reproduction.** none (reading): sed -n 1,23p and 44p and 68,88p dsp/include/snd/dsp/binaural.hpp; git grep -n -i 'Sonus-defined' -- . ':!third_party'

**Suggested fix.** Rename the line-44 heading to '---- Constants (where they come from: see the top of the file) ----' or put the provenance sentence above the pinna arrays; in the header and D-236 say 'the other constants are Sonus's choices except the head-shadow form's 1.05 / 0.95 / 1.2, which follow the same published model (secondary sources, original not checked)'. Comment-only; the values stay. Tell the orchestrator about FINAL.md:406.

**Verifier (corrected claim).** Narrower claim that holds: fix item 17 (rules-4 / O18) is incomplete in dsp/include/snd/dsp/binaural.hpp.

The file's only section heading, line 44 `// ---- Sonus-defined constants ----`, still stands over every constant, including kPinnaRho / kPinnaA / kPinnaB / kPinnaD / kPinnaTimeBase at lines 84-88. The fix did not touch it (it was line 38 at 110e3e1; the fix's single hunk is `@@ -1,17 +1,23 @@`). The rewritten header (lines 11-19) now says those five "appear to be the Brown & Duda (1998) pinna-model values" and sets them apart from "the other constants", which "are Sonus-defined". So one place in the file still labels the pinna coefficients Sonus-defined. That is the statement STATUS.md:259 calls wrong (「どの定数も Sonus が決めた値」) and that the owner's decision at STATUS.md:271 wants stated honestly (出どころは正直に書く). It is comment-only: no value, behaviour or test is affected. The brief (b-fixer-FINAL.md item 17) named only "lines 1–14", so the gap comes from the brief as much as from the fixer.

Not upheld as a defect of this fix: the second half ("the other constants are Sonus-defined" contradicts the head-shadow credit). The texts are as quoted, and the wording is loose, but:
- The sentence at lines 18-19 and D-236's 「ほかの定数は Sonus の値」 do cover kShadowAlphaBase / Depth / Freq. These are at lines 72-74, not 70-72 as the finding says.
- The pre-fix header said the same thing ("the numbers are Sonus-defined", 110e3e1 lines 9-12).
- The WP-04 brief :94-95 ("record it as Sonus-defined") and FINAL.md:545 (O10, corrected only for the pinna table) record the head-shadow form as Sonus-defined on purpose.
- The earlier verifier looked at exactly this and judged it "already credited" (FINAL-refutation.md:1490). The finding cites that line without those words.
- Item 17 and O18 cover the pinna coefficients only.
- The same comment (lines 8-10) says where the head-shadow form and its numbers come from, so a reader of the header is not misled.

That part is a wording nit that predates the fix. FINAL.md:406 「バイノーラルのモデルと定数（Sonus の値）」 is as quoted, but it is orchestrator-owned bookkeeping outside the reviewed diff.

**Verifier (evidence).** All run in /home/user/sonus-refute/wt/final (read-only; head 11fe712). No behaviour is involved, so the evidence is reading, grep and one arithmetic check.

**Part 1 (heading) — reproduced**
- `cat -n dsp/include/snd/dsp/binaural.hpp | sed -n 1,100p`: line 44 is `// ---- Sonus-defined constants ----`. Lines 84-88 are kPinnaRho {0.5,-1.0,0.5,-0.25,0.25}, kPinnaA {1,5,5,5,5}, kPinnaB {2,4,7,11,13}, kPinnaD {0.85,0.35,0.35,0.35,0.35}, kPinnaTimeBase 44100.0.
- `grep -n -- '// ----' dsp/include/snd/dsp/binaural.hpp` gives only line 44 (file has 140 lines). No later heading ends its scope; only a blank line (80) and the "Pinna echoes (quality 1)" formula comment (81-82) sit between it and the arrays.
- `git diff 110e3e1 11fe712 -- dsp/include/snd/dsp/binaural.hpp`: one hunk `@@ -1,17 +1,23 @@`, comment only.
- `git show 110e3e1:dsp/include/snd/dsp/binaural.hpp | grep -n -e '// ----' -e 'Sonus-defined'` gives 5 ("Every constant below is a Sonus-defined value"), 12, and 38 (the heading). The heading is the section-level copy of the line-5 statement the fix removed.
- Lines 11-19 at 11fe712: "The pinna-echo coefficients (kPinnaRho, kPinnaA and kPinnaB ..., and kPinnaD = 0.85 / 0.35) appear to be the Brown & Duda (1998) pinna-model values ... The other constants are Sonus-defined."
- `git grep -n -i 'Sonus-defined' 11fe712 -- dsp core api platform livelink tool buildtool source contract tests README.md spec/architecture spec/interface` gives only binaural.hpp:19 and :44. No test or tool reads the heading.
- `git cat-file -e 979a121:dsp/include/snd/dsp/binaural.hpp` fails: the file is new in this task and is not under contract/, so the frozen-header rule does not block a comment edit.
- STATUS.md:259 names the header's 「どの定数も Sonus が決めた値」 as wrong; STATUS.md:271 (O18, owner 2026-12-23): 値は今のまま使う。出どころは正直に書く.
- b-fixer-FINAL.md item 17 names "`binaural.hpp` lines 1–14" only; FINAL-fixer.md:55 reports "lines 1–20".

**Part 2 (head-shadow wording) — texts confirmed, not a defect of the fix**
- binaural.hpp:8-10: "The head-shadow form (1.05 + 0.95 cos(1.2 theta), minimum at 150 deg) and the pinna-echo structure follow the published structural model of Brown & Duda (1998) as secondary sources describe it."
- binaural.hpp:72-74: kShadowAlphaBase 1.05, kShadowAlphaDepth 0.95, kShadowAlphaFreq 1.2. The finding's "lines 70-72" is off by two; 70-71 are comment lines.
- CONTRACTS.md:625 (D-236): 「…ほかの定数は Sonus の値。」 The word diff against 110e3e1 shows the fix inserted the pinna provenance and changed 「定数は Sonus の値とする」 to this.
- 110e3e1 lines 9-12 already said "the numbers are Sonus-defined and no agreement with the paper is claimed".
- WP-04-dsp-binaural-kernel.md:93-95: "The 1.05 / 0.95 / 150° form follows the published structural model (Brown & Duda 1998) as far as it could be checked from secondary sources: **record it as Sonus-defined**".
- FINAL.md:545 (O10): "Binaural constants (pinna table, head-shadow form) are Sonus-defined ... Corrected 2026-12-05: the pinna table values ... not Sonus-defined". Only the pinna row is corrected.
- FINAL-refutation.md:1490: "The head-shadow 1.05 / 0.95 / 150 deg form is the paper's alpha_min = 0.1, theta_min = 150 deg and is already credited."
- Arithmetic (python3, run): 1 + 0.1/2 = 1.05, 1 − 0.1/2 = 0.95, 180/150 = 1.2; alpha(150°) = 0.1, alpha(90°) = 0.75643, normalised range 0.132 .. 2.644. This matches the header's own "minimum at 150 deg" and "[0.132, 2.644]", so the three constants are a function of the two parameters (0.1, 150°).
- Outside fact, not verified by me: one WebSearch (standard) found the paper's record ([dblp](https://dblp.uni-trier.de/rec/journals/taslp/BrownD98.html), [eScholarship PDF](https://escholarship.org/content/qt0cr9d23p/qt0cr9d23p_noSplash_c6f0ae8be6c4003ba4f479c6ef3d369b.pdf)) and that the head shadow is a one-pole / one-zero filter with an azimuth-dependent alpha, but not the equation or its parameters. That 0.1 / 150° are the paper's values rests on the tree's own statements (header :8-10, WP-04 :94, FINAL-refutation :1490).

**Other**
- FINAL.md:406 reads 「D-236 | バイノーラルのモデルと定数（Sonus の値）…」 as quoted. It is under spec/handoff and excluded from the reviewed diff.
- The reviewer's scratch directory has no harness for this finding (reading only), as the finding says.

**Verifier (fixAdvice).** Smallest correct fix: one comment line in dsp/include/snd/dsp/binaural.hpp:44. Change `// ---- Sonus-defined constants ----` to `// ---- Constants (where they come from: see the top of this file) ----`. No value changes, no test changes (nothing reads the heading), and the file is not under contract/.

Optional, in the same edit, to remove the loose wording (not required by item 17 / O18):
- Lines 18-19: "The other constants are Sonus-defined (the head-shadow numbers 1.05 / 0.95 / 1.2 belong to the form credited above)."
- If the orchestrator wants D-236 to match, add the same half-sentence after 「ほかの定数は Sonus の値」. That is the orchestrator's call, because WP-04 :94-95 and FINAL.md O10 record the head-shadow form as Sonus-defined on purpose.

For the orchestrator (spec/handoff, not the fixer's files): FINAL.md:406 still says 「定数（Sonus の値）」, and FINAL.md:340 still ends with 「オーナーの判断待ち … 定数は Sonus の値として D-236 に書く」 although the owner decided on 2026-12-23 (STATUS.md:271).

### 指摘 docs-rules-5: Acceptance 6.3 item 5 names Windows among the OS backends whose LOST count and recovery changed; nothing of that changed in the Windows backend

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:446
- 反証の側の判定: confirmed（重さ minor）

**Claim.** The new item reads 'Sonus の OS のバックエンド（Windows・macOS・iOS）: on_error(SND_ERR_NO_DEVICE)（LOST）の回数と、初期化し直しに失敗したあとに音が戻るかが、ヘッダの版にかかわらずどのゲームでも変わる（2.3 の ... (a)〜(d)）'. The cited (a)-(d) are macOS / iOS only, and the Windows backend's loss and re-initialisation handling is unchanged since 979a121: the only Windows changes are the endpoint-info read / publish and a CHANGED after a property change. The sentence says more than the code does for Windows (the brief's item 12 says 'the OS backends', it does not name Windows).

**Evidence.** git diff 979a121 11fe712 -- platform/src/windows/wasapi_output_device.cpp: 45 added lines, 0 removed -- includes, 'notify_.SetEndpointIdHash / ReadEndpointRaw / PublishDeviceInfo' after a successful open, MaybeRefreshEndpoint() (posts DeviceEventKind::Changed only), the wait computation; no line that posts Lost or changes Reopen. wasapi_notification_client.cpp: OnPropertyValueChanged now remembers a property change. git diff 979a121 11fe712 --stat -- platform/src: every file with removed lines is under platform/src/apple except wasapi_guids.hpp and wasapi_notification_client.cpp (signature line). acceptance:118 row '979a121 から変えた動き（03）' lists iOS and macOS items only. By reading; the Windows glue cannot be run here.

**Reproduction.** none (reading): git diff 979a121 11fe712 -- platform/src/windows/wasapi_output_device.cpp | grep '^[-+]'

**Suggested fix.** Write '（macOS・iOS）' in item 5; if a Windows change is meant (a CHANGED when the endpoint's properties change), state it as its own clause, since it is not a LOST and not a recovery change.

**Verifier (corrected claim).** Confirmed as stated, with one addition that makes it a contradiction between documents and not only an overstatement. /home/user/sonus-refute/wt/final/spec/interface/acceptance/device-adaptive-audio.md:446-447 (added by this package, commit 4d748f2; absent at 110e3e1) says that for Sonus's OS backends "(Windows・macOS・iOS)" the number of on_error(SND_ERR_NO_DEVICE) (LOST) and whether the sound comes back after a failed re-initialisation change for every game, and cites 2.3 (a)-(d). (1) The cited row (same file :118) names only macOS and iOS in (a)-(d) and in the three items before them. (2) The Windows backend's loss and re-open handling is byte-identical to 979a121: nothing was removed from wasapi_output_device.cpp, the three LOST posts and the timed re-open are untouched, and the only added event post is a CHANGED after a property re-read, which is skipped while the device is lost. The API layer still delivers exactly one on_error per LOST and a CHANGED cannot raise one. (3) The common design, which the heading of 6.3 cites ("FINAL.md 1.6"), says "Sonus's own OS backends (iOS / macOS)" for this very sentence (spec/handoff/device-adaptive-audio/FINAL.md:293-295), and the brief's item 12 is titled "changes since 979a121 in the Apple glue" and asks for "an item for the OS backends" without naming Windows. So "Windows" in item 5 is not backed by the code, by the row it cites, or by FINAL.md 1.6. The parenthesis cannot be read as a mere list of Sonus's OS backends either: Linux (ALSA, platform/src/linux) is one and is left out.

**Verifier (evidence).** All by reading and git (the Windows glue cannot be run on this host: not run). Commands run in /home/user/sonus-refute/wt/final (read-only):

1. The sentence and its origin: `sed -n 446,447p spec/interface/acceptance/device-adaptive-audio.md` -> "5. Sonus の OS のバックエンド（Windows・macOS・iOS）: `on_error(SND_ERR_NO_DEVICE)`（LOST）の回数と、初期化し直しに失敗したあとに音が戻るかが、ヘッダの版にかかわらずどのゲームでも変わる（2.3 の「979a121 から変えた動き（03）」の (a)〜(d)。実機では確かめていない）。" `git blame -L446,447` -> 4d748f2 (2026-12-23); `git merge-base --is-ancestor 110e3e1 4d748f2` and `... 4d748f2 11fe712` both true; `git show 110e3e1:<file> | grep -c 'Windows・macOS・iOS）: `on_error'` -> 0. So it is this package's text.

2. The cited row, :118: "(a) macOS: ... (b) iOS: ... (c) macOS（既定に従うとき）と iOS: ... (d) iOS: ..."; the three items before (a) are iOS, macOS, macOS. `grep -n 'Windows\|WASAPI\|wasapi'` over the whole acceptance report finds no row that records a Windows change of LOST or of recovery (the Windows rows are :138 the place of the property re-read, :143 R-4 "979a121 から", and the 5.1 checklist).

3. The Windows code since 979a121: `git diff 979a121 11fe712 --numstat -- platform/src/windows` -> wasapi_output_device.cpp 45 added / 0 removed; wasapi_notification_client.cpp 15/2 (signature line + comment); wasapi_guids.hpp 41/1 (comment line); the rest are new files or 0 removed. `git diff 979a121 11fe712 -- platform/src/windows/wasapi_output_device.cpp | grep -c '^-[^-]'` -> 0. Added lines of platform/src/windows matching `DeviceEventKind::Lost|lost_ =|nextReopenNs_|reopenOnLoss_ =|HandleError` -> none; added lines with `PostEvent` -> exactly one, `PostEvent(DeviceEventKind::Changed, ...)` in MaybeRefreshEndpoint (wasapi_output_device.cpp:455). The LOST sites at 979a121 (lines 405, 412) and now (414, 421) are the same statements `if (!lost_) PostEvent(DeviceEventKind::Lost, 0, 0, 0);` in HandleError and Reopen; the retry `if (!quit && wantRunning_ && lost_ && (reopenOnLoss_ || followDefault_) && MonotonicNanoseconds() >= nextReopenNs_) Reopen();` (now :540-542) is unchanged.

4. The added code cannot change a LOST or a recovery: in OpenStream the three new calls sit after the last failure exit and before `return true` (:311-317), all noexcept and void / value-returning (wasapi_endpoint_info.hpp:22,25); Reopen adds only `propertyPending_ = false` on the success path (:427); DecideEndpointRefresh returns {read=false} when `lost` (wasapi_endpoint_logic.hpp:104) and EndpointRefreshWaitMs returns kNoEndpointWait (= INFINITE) when `lost || streamRunning` (:118), so the wait of the lost state (50 ms) and of a running stream (2000 ms) is never shortened; the new WAIT_TIMEOUT branch only calls MaybeRefreshEndpoint with no stream running.

5. Above the backend: `git diff 979a121 11fe712 --numstat -- platform/src/*.cpp` -> only platform_output_device.cpp 16/0 (PublishDeviceInfo / CurrentDeviceInfo / one stat). api/compose/compose.cpp: LOST still does `f.lost.fetch_add(1u)` (:233) and DeliverDeviceErrors ("unchanged since 1.2", :592-603) calls on_error(SND_ERR_NO_DEVICE, SND_DEVICE_EVENT_LOST) once per counted LOST; the CHANGED case only stores lostNow = 0 and bumps infoDirty (:239-243). `grep -rn SND_ERR_NO_DEVICE api/ core/src platform/src` shows no other on_error site. So on Windows the number of on_error(SND_ERR_NO_DEVICE) and the behaviour after a failed re-open are what they were at 979a121.

6. Other documents: `sed -n 293,295p spec/handoff/device-adaptive-audio/FINAL.md` -> "- Sonus's own OS backends (iOS / macOS) changed some behaviour since 979a121 for every game, whatever its header: the lost state and reason 7 (WP-03), which changes how many `on_error(SND_ERR_NO_DEVICE)` a game sees and whether the sound comes back after a failed re-initialisation (added 2026-12-05, final review rules-1; the acceptance report §2.3 lists them)." The heading of acceptance 6.3 is "既存のゲームで変わること（`FINAL.md` 1.6）". Brief prompts/b-fixer-FINAL.md item 12: "rules-1 — changes since 979a121 in the Apple glue. ... §6.3: add an item for the OS backends (...)". STATUS.md:910 likewise does not name Windows. `ls platform/src` -> apple, linux, windows (so the parenthesis is not the full list of OS backends).

7. What this package itself changed under platform/src/windows (`git diff 110e3e1 11fe712 -- platform/src/windows`): 6 added lines, all `// UNVERIFIED(not run on Windows)` comments. No behaviour.

The reviewer's numbers (45 added / 0 removed; only a CHANGED is posted; (a)-(d) macOS / iOS only) were all reproduced. Nothing in the reviewer's scratch directory was needed. No memory notes were used.

**Verifier (fixAdvice).** In spec/interface/acceptance/device-adaptive-audio.md:446 change "Sonus の OS のバックエンド（Windows・macOS・iOS）" to "Sonus の OS のバックエンド（macOS・iOS）" - the same scope as FINAL.md 1.6 (:293) and as the row (a)-(d) it cites. Nothing else has to change (no code, no test; README, design.md, CONTRACTS.md and the proposal do not carry the sentence). Optional, and only as a separate clause so it is not read as a LOST or recovery change: "Windows: 端点のプロパティ（形・スピーカーの構成・端子・名前）が変わると CHANGED が 1 つ増える（LOST の回数と開き直しは 979a121 と同じ。2.3 の「WASAPI のプロパティの読み直しの場所」の行）". The orchestrator's FINAL.md needs no edit; if the acceptance report quotes this item elsewhere (PR text), use the same wording there.
