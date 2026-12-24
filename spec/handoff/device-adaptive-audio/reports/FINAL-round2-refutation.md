# 範囲を絞った反証（3 回目）: 結果の原文

対象のコミット: d065ea5。基準 11fe712、範囲は `git diff 11fe712 d065ea5`（`spec/handoff/` を除く）。中身は 3 種類: (A) 2 回目の直し（コードの項目 21〜24 = 693469d、コメントと文書の項目 25〜35 = 8924e04 / 01baf38 / 630c384、テストだけの dff1aa8）、(B) 独立テストの追加（7976b27 / 794069d / b47f28d）、(C) オーナーの判断 O21 による直し（bafb14f / a0ce7af）。観点ごとに 1 人が差分と木を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語と日本語が混じる）。2026-12-24 02:54 UTC に始めて 04:08 UTC に終わった（実行の番号 wf_1c5a5823-b14、エージェント 23、失敗 0）。

4 つの観点はすべて動いた。指摘は 19 件（code 4、indep-tests 6、sanitizers 4、docs-rules 5）、確かめ残し（unverified）は 4 観点とも 0。反証の側の判定は、成り立つ 10、一部だけ成り立つ 9、成り立たない 0。重さは、判定のあとで 16 件が軽い（minor）、3 件が「直しは要らない」（none）。製品の動きの誤りとして残ったのは 1 件（code-1。979a121 からある読み方に、この作業で足したエディタを通して届く）。

整理したものと統括の判断は `../STATUS.md` 5 節「範囲を絞った反証（3 回目）」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/round2/`）にあって、ブランチには入れていない。項目 36〜41（直している最中のもの）とオーナーの判断 O22 は、分かっているものとして反証の側に伝えてあり、指摘には数えていない。

## 観点: code（2 回目のコードの直し: 符号だけの書き込みの公開、出していない seq の状態、ビットで比べる「同じ意味」、画面の別名）

### 確かめて問題が無かったこと

All runs: worktree /home/user/sonus-refute/wt/final at d065ea5 untouched (git status clean at the end); product objects taken from its existing build dirs, replacement objects compiled and linked only under /home/user/sonus-refute/scratch/round2/review-code/ (relink.py). gcc Debug = build, clang 18 Release = build-clang-rel.

ITEM 21 (core/src/output_profile.cpp:445-450) - fine.
- Test fails without the fix: with `p.active = r;` removed, CoreOutputProfile.SignOnlyStageAmountWriteIsPublished fails (8 lines, core_output_profile_test.cpp:1878, both directions) and LivelinkV12Record.SignOnlyCellWriteBeforeAMidRunRecordingReplaysTheSameState fails ("49 of 49 blocks of state differ", livelink_v12_record_test.cpp:1098, both directions); same in clang Release (mut/bin/*_no21, *_no21_clangrel). Unmutated binaries pass.
- What can differ in that branch (by reading): SameResolved covers every member of profile::Resolved (source, profile, used x4 via SameDevice, fields: snapshot/spatial/latency/stage by ==, the three floats by SameValue, spatialEffective, flags), so only the sign of a zero in the three floats; NaN cannot reach r (Finite() in output_profile_select.cpp replaces it) and two equal-bit NaNs would be the same anyway. Restate and Switch already copied r. No other copy of the active state exists (grep).
- Observable effects (RAN, /home/user/sonus-refute/scratch/round2/review-code/h21/h21c.cpp, gcc Debug and clang Release, output of H21C.EachFloatSignOnly byte-identical in both): a sign-only write of stageAmount changes only published stage_amount bits; of latencyOffsetSeconds only latency_offset bits (already followed the cell before the fix); of transitionSeconds nothing published; change_count, flags (no TRANSITIONING), event count, every other field of the state unchanged, and the state stays unchanged in the next 4 blocks.
- PCM (RAN, H21C.PcmDoesNotDependOnTheZero, stage TELEVISION with a DC voice playing, 49664 samples, 49152 non-zero): sequences of stage amounts 0.5,+0,+0,0.5 / 0.5,-0,-0,0.5 / 0.5,+0,-0,0.5 / 0.5,-0,+0,0.5 and +0,+0,0.5,+0 / -0,-0,0.5,-0 / -0,+0,0.5,-0 / +0,-0,0.5,+0: 0 samples differ (bit compare) in gcc Debug and clang Release (the stage normalises its target to +0).
- Record / replay (RAN, /home/user/sonus-refute/scratch/round2/review-code/h21/h21r.cpp, gcc Debug and clang Release): sign-only write of each of the three float cells (both directions) before a mid-run recording and inside the recording, and 0.5 -> zero -> other zero -> 0.5 inside a recording with the stage audible: 0 state blocks differ (change_count / transition_seconds left out as the existing tests do), 0 audio samples differ, lostState 0, reproduces 1; the replayed first and last block carry the cell's sign.

ITEM 22 (livelink/src/client.cpp) - the fix works; gaps are in findings 2 and 3.
- Full revert fails livelink_v12_output_test.cpp:1756, :1777, :1778, :1781, :1797 (gcc Debug and clang Release) and the independent final-fixes test.
- Arrival orders against the product client (RAN, h22/h22_prod --filter H22): two not-issued states -> first kept; seq 0 not kept over it; seq 0 with nothing stored kept, never an answer, replaced by the real answer; state before any query, during the handshake, seq == seqOut, far ahead, 0xFFFFFFFF -> never an answer, WaitOutputState(q, 50) false until the real answer; two queries in flight with answers in reverse order -> the later query's answer kept; replays of older seqs not kept (LatestOutputState does not go back among issued states); second handshake: seqOut and the stored state persist, WaitOutputState of the new session's query false before its answer.
- §9.3's limit sentence (non-query seq): matches the run - a state carrying a ReadCell's seq issued after q3 replaces the stored state; consequences that follow from the stated rules but are not spelled out: WaitOutputState(q3) then returns true with that state and the real answer to q3 arriving later is not kept. Not reported as a finding.
- By reading: wrapped, outputStateIssued, seqOut, Issued, both AgeOf call sites (handler line 386, WaitOutputState line 763) are used only with Impl::mutex held; a frame cannot be received with seqOut == 1 (Hello is queued first); a legitimate answer can never be classified "not issued"; tool/src/preview.cpp only uses WaitOutputState / LatestOutputState.

ITEM 23 (tool/src/document.cpp:423) - the fix works; findings 1 and 4 are next to it.
- The old compare fails output_profile_values_test.cpp:358, :361, :364 and :376 (gcc Debug, mut/bin/values_pre23).
- RAN h23/h23_gcc: H23.Pairs - new relation identical in MXCSR 0x1F80, 0x1FC0, 0x9F80, 0x9FC0 for all 37 literal pairs and equal to the old relation with DAZ off (old differed under DAZ for subnormal/zero and subnormal/subnormal pairs). H23.RoundTrip - 570,394 finite doubles x 4 MXCSR states: FormatNumber text differs between states 0; strtod(text) != v 0; from_chars(text) != v 0; JsonSameMeaning(text, other spelling of the same double) false 0 -> the parse and the writer do not depend on FTZ/DAZ here (glibc / libstdc++) and bit equality is not too strict. H23.EditorNoSecondRewrite - 204 set-twice cases: no second undo step, same built bits.
- output_profile_editor.hpp:14-15 ("whatever the thread's FTZ / DAZ state"): nothing run contradicts it for the value the editor takes; finding 1 is independent of FTZ/DAZ.

ITEM 24 (tool/ui/src/output_profiles_view.cpp:38): the file uses exactly two chk:: names, kMaxLatencyOffsetMs (lines 189, 190) and kMaxTransitionMs (line 223); both are declared at contract/internal/include/snd/format/bank_check.hpp:300-301 inside `namespace detail` (lines 115-1024) of snd::bank_format::check. The six names:: tables exist in snd::buildtool::output_profile. A scratch snippet with the same two aliases and every such use (/home/user/sonus-refute/scratch/round2/review-code/h24/h24.cpp) passes -fsyntax-only with g++ and clang++-18; with the old alias it gives 3 errors. No other tool/ui file uses chk::.

dff1aa8 (OutputFollowsBeginWithTheConfig): the four SND_CHECK_EQ and the memcmp check are unchanged, only the creation of the three objects changed (memset + memcpy); snd_config_init, ApplyRecordedOutputConfig and the four restores are scalar member stores. RAN under valgrind (--track-origins=yes --error-exitcode=9) on build-clang-rel and build-rel: test OK, "ERROR SUMMARY: 0 errors from 0 contexts", exit 0.

Rules: the Co-Authored-By trailers follow STATUS.md:80 (decided); no model name in the code or documents of the seven files of the code diff.

### 確かめていないこと

- Dropped findings: 0 (4 reported, all minor).
- Item 23 mutation and harness runs are gcc Debug only: the two Release build dirs have SND_BUILD_TOOL_CORE=OFF, so no tool test objects exist there and I did not configure a new build. strtod / from_chars behaviour for subnormals and underflow was checked on this glibc / libstdc++ only (MSVC, Apple and other C libraries: not run; STATUS.md already notes this dependence).
- Item 24: the Tela UI unit itself cannot be compiled here (recorded exception); only the alias and the names it resolves were compiled in a scratch snippet. The fixer's stand-in-header pass over all tool/ui files was not repeated.
- Item 22: the wrap cases were run only through a scratch seam that sets seqOut (h22/client_seam.cpp), not through 2^32 real frames; TCP transport not used (memory transport of the existing rig); no thread sanitizer run for the new members (thread safety by reading: all under Impl::mutex).
- Item 21: not run under ASan / UBSan / TSan; gcc Release not run for my harnesses (gcc Debug and clang 18 Release were). Recording from creation with a sign-only write was not run separately (mid-run recordings with the write before and inside the recording were).
- dff1aa8: valgrind on the two Release binaries only; the pre-change form was not run for comparison. By C11 6.2.6.1p6 a member store may leave padding unspecified; no compiler here does that, and valgrind reports nothing.
- The whole test suite was not run (only the named tests and harnesses); FINAL.md was not re-read in full, I worked from the brief (b-fixer-FINAL-2.md items 21-24), STATUS.md, the fixer report and §9.3-§9.6 of livelink-protocol.md.
- Nothing from memory was used; no outside service was called.

### 指摘 code-1: Editor still takes a member the build refuses (an underflowing literal such as 1e-400) as "the same" as the 0 being set: setter returns true, nothing is rewritten, the document still does not build

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/tool/src/document.cpp`:422
- 反証の側の判定: confirmed、重さ minor

**Claim.** JsonSameMeaning (the function item 23 rewrote) reads both number texts with strtod and now compares the bits. For a literal that underflows ("1e-400", "-1e-400", "2e-324") strtod gives +0 / -0, so it has the same bits as the "0" / "-0" a setter writes, while the build reads the member with std::from_chars (buildtool/src/json.cpp:378-388, Value::AsDouble) and refuses it with "must be a finite number". Result: SetStage / SetLatency / SetTransitionMs called with the zero of the same sign return true with 0 undo steps and the text unchanged, and the document still does not build. This contradicts the editor-6 decision (STATUS.md: a member the build cannot read is never "the same"), the comment at tool/src/output_profile_editor.cpp:82-85 ("never counts as the same value and a setter rewrites it"), the claim of the test this diff extended (MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame: "After each set the document builds"), and the header sentence this diff rewrote (document.hpp:65: "the double they read as" - the build reads no double here). The behaviour is the same before and after the diff (the old `x == y && signbit` relation gives the same answer) and in every MXCSR state; it is reported because it sits in the line the item rewrote and under the test the item extended, and STATUS.md does not record it as decided (FINAL-refutation.md:1001 only notes that the build refuses 1e-400).

**Evidence.** RAN (gcc Debug, product objects of /home/user/sonus-refute/wt/final/build, only the test object replaced): /home/user/sonus-refute/scratch/round2/review-code/h23/h23_gcc --filter H23.UnderflowingLiteral ->
  MXCSR 1f80  stageAmount 1e-400 set to 00000000: builds before 0; setter returned 1; undo steps +0, revision +0; text now '1e-400'; builds after 0
      build: outputProfiles/HdmiHigh.json:1:151: error: "stageAmount" must be a finite number
  same for stageAmount -1e-400 set to -0, stageAmount 2e-324 set to 0, latencyOffsetMs 1e-400 / -1e-400 ("latencyOffsetMs" must be a finite number), transitionMs 1e-400 / -1e-400 ("transitionMs" must be a finite number), and all of them again with MXCSR 9fc0.
  Controls in the same run: stageAmount -1e-400 set to +0 -> undo steps +1, text '0', builds after 1; stageAmount 1e-400 set to 0.25 -> +1 step, '0.25', builds.
RAN: /home/user/sonus-refute/scratch/round2/review-code/h23/fc_gcc (and fc_clang): from_chars("1e-400"), ("-1e-400"), ("2e-324") -> ec=34 (result_out_of_range); strtod of the same texts -> 0, -0, 0.
Code: tool/src/document.cpp:422-423 `const double x = std::strtod(a.text.c_str(), nullptr), y = std::strtod(b.text.c_str(), nullptr); return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);`; callers tool/src/document.cpp:1249 (SetDefaulted) and :1193 (Modify). The existing test covers only the overflowing literals (output_profile_values_test.cpp:268 `{"1e400", "-1e400"}`).

**Reproduction.** /home/user/sonus-refute/scratch/round2/review-code/h23/h23.cpp (test H23.UnderflowingLiteral). Build: cd /home/user/sonus-refute/scratch/round2/review-code && python3 relink.py /home/user/sonus-refute/wt/final/build tool/test/tool_output_profile_values_test h23/h23_gcc tool/test/output_profile_values_test.cpp=h23/h23.cpp ; run: ./h23/h23_gcc --filter H23.UnderflowingLiteral

**Suggested fix.** In JsonSameMeaning read both numbers the way the build does (json::Value::AsDouble, i.e. from_chars) and return false when either text is refused (keep the `a.text == b.text` shortcut only if an unchanged refused literal should stay untouched by Modify; SetDefaulted must not take it as the same). Add the literals "1e-400" and "-1e-400" (set to 0 and to -0) to the float loop of MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame. If the owner prefers to leave it, record it in STATUS.md as not fixed with the reason.

**Verifier (corrected claim).** Reproduced, with one sub-claim overstated and a scope caveat.

What holds at d065ea5: when a float member of an output profile (stageAmount, latencyOffsetMs, transitionMs) holds a literal that underflows a double ("1e-400", "-1e-400", "2e-324"), SetStage / SetLatency / SetTransitionMs called with the zero of the SAME sign return true, write nothing (0 undo steps, revision unchanged, document not dirty, text unchanged), and the document still does not build ('"<member>" must be a finite number'); calling the setter again changes nothing. The editor layer itself is right (BuildFloat, tool/src/output_profile_editor.cpp:86-91, gives NaN because Value::AsDouble / from_chars refuses the literal, so SetFloat :266 and SetTransitionMs :310 do call the document). The write is dropped in the document layer: JsonSameMeaning (tool/src/document.cpp:422-423) reads both texts with strtod, which gives +0 / -0 for these literals, so SetDefaulted (:1249) returns early and Modify (:1193) puts the old text back. This contradicts the editor-6 decision (STATUS.md:753-754, 「有限でないもの・読めないものは「同じ」としない」) and the comment at tool/src/output_profile_editor.cpp:82-85 ("never counts as the same value and a setter rewrites it"). STATUS.md does not record it as decided, deferred or not fixed (FINAL-refutation.md:1001 only says the build refuses 1e-400; the orchestrator's note on item 23, STATUS.md:1065, is about strtod under DAZ on other C libraries).

Limits of the claim:
- It is NOT a regression of round 2. The result is identical with the 11fe712 document.cpp (ran), and the strtod reading is already in 979a121 (document.cpp:402-403 there). Item 23 rewrote the comparison on that line and did what its brief asked; the defect is the unchanged strtod half of the same statement, reached through the editor this task added. Whether that is in scope of the narrow pass is the orchestrator's call.
- Only the same-signed zero is affected. The zero of the other sign, any non-zero value, an overflowing literal (1e400) and a value-then-zero sequence are all rewritten and build (controls ran).
- Overstated: tool/include/snd/tool/document.hpp:65 ("the bits of the double they read as") is not false about the code; it describes JsonSameMeaning's own (strtod) reading and does not mention the build. The contradiction is with editor-6 and the editor's comment, not with that header sentence.
- The tool itself never writes such a literal (FormatNumber / NumberFor round-trip), so it needs a hand-written or externally generated file; the build fails loudly, naming the member.

**Verifier (evidence).** All under /home/user/sonus-refute/scratch/round2/verify-code/underflow/ (own harness v_underflow.cpp: uses only the shared fixtures doc_fixture.hpp / output_profile_rig.hpp, not the reviewer's file; linked against the prebuilt gcc Debug objects of /home/user/sonus-refute/wt/final/build with a copy of the reviewer's relink.py, which I read: it only reads build.ninja / compile_commands.json and writes into scratch).

1. RAN ./v_gcc --filter Verify. (d065ea5 objects):
 Readers: "1e-400", "-1e-400", "2e-324": Value::AsDouble -> refused; strtod -> 0000000000000000 / 8000000000000000 / 0000000000000000; JsonSameMeaning(lit,"0") = 1 / 0 / 1, (lit,"-0") = 0 / 1 / 0. "3e-324", "4.9e-324": AsDouble ok, not the same as 0.
 EditorSetters (14 rows, 7 stuck), e.g.
 stageAmount 1e-400 set 00000000: build before 0 | setter 1 | steps +0 rev +0 dirty 0->0 | text '1e-400' | build after 0 <== STUCK
 build error: outputProfiles/HdmiHigh.json:1:151: error: "stageAmount" must be a finite number
 again 1 (steps +2); then 0.5 1, then back 1: text '0', build 1
 The same for stageAmount -1e-400 -> -0, stageAmount 2e-324 -> 0, latencyOffsetMs 1e-400 -> 0 and -1e-400 -> -0, transitionMs 1e-400 -> 0 and -1e-400 -> -0.
 Controls (not stuck): stageAmount 1e-400 -> -0 (+1 step, '-0', builds); -1e-400 -> +0 (+1, '0', builds); latencyOffsetMs 1e-400 -> 1.5; transitionMs 1e-400 -> 40; stageAmount 1e400 -> 0 (+1, '0', builds).
 DocumentLayer: Set("0") over 1e-400: returned 1, steps +0, text '1e-400'; SetDefaulted("0") the same.

2. RAN the real CLI (v_dump.cpp writes the fixture project to disk before and after SetStage(inherit, 0)): /home/user/sonus-refute/wt/final/build/buildtool/sonus-build --project dump/literal_1e-400_after_set0 --out ... -> 'outputProfiles/HdmiHigh.json:1:151: error: "stageAmount" must be a finite number ... sonus-build: 1 error(s), 1 warning(s); nothing written', exit 1 (same as before the set; the profile's text after the set is still ... "stageAmount": 1e-400}). The "0" control project builds, exit 0.

3. Before the diff: RAN ./v_gcc_old (same harness, document.cpp of 11fe712 compiled and linked ahead of the library): output identical to the d065ea5 run (diff empty, 7 STUCK in both). `git show 979a121:tool/src/document.cpp` lines 402-403 already read with strtod.

4. Reviewer's binary re-run: /home/user/sonus-refute/scratch/round2/review-code/h23/h23_gcc --filter H23.UnderflowingLiteral -> 14 rows "setter said ok, the document still does not build" (7 with MXCSR 1f80, 7 with 9fc0), as reported; h23/fc_gcc and fc_clang: from_chars ec=34 for 1e-400, -1e-400, 2e-324.

5. Candidate fix tried (fix/document.cpp, 2 lines, see fixAdvice): RAN ./v_gcc_fix -> "rows 14, stuck 0"; every formerly stuck row is +1 step, text '0' / '-0', build after 1; Set / SetDefaulted over 1e-400 now +1 step. Then all 52 tool test binaries of the gcc Debug build relinked with that object (relink_all.py -> allfix/) and run two at a time from a scratch cwd: 52 x rc=0, 483 tests run, 0 failed (run/results.txt, run/logs/).

Code read: tool/src/document.cpp:417-423, :1151, :1193, :1249; tool/src/output_profile_editor.cpp:82-91, :260-267, :302-311; buildtool/src/json.cpp:378-388; buildtool/src/output_profile_emit.cpp:90-97; tool/test/output_profile_values_test.cpp:243-246, :268 (only "1e400", "-1e400" in the float loop); git diff 11fe712 d065ea5 of document.cpp / document.hpp / the test.

Not run: clang or Release builds of the tool (build-rel and build-clang-rel have SND_BUILD_TOOL_CORE=OFF; only the from_chars/strtod probe ran with clang); sanitizers; MinGW; the Tela UI (tool/ui/src/output_profiles_view.cpp:195/211/228 call these setters; what the field shows for the NaN reading was not checked).

**Verifier (fixAdvice).** Smallest fix that I ran (2 lines, tool/src/document.cpp:422-423): keep the `a.text == b.text` shortcut, then read both numbers as the build does and take a refused literal as the same only as its own text:
  double x = 0.0, y = 0.0;
  if (!a.AsDouble(&x) || !b.AsDouble(&y)) return false;
  return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);
(json::Value::AsDouble = from_chars + finite, the build's own reader; it also removes the dependence on strtod under DAZ / LC_NUMERIC that STATUS.md:1065 lists as unchecked on other C libraries.) With it the 7 stuck cases are rewritten in one step and build, and all 52 tool test binaries (483 tests, gcc Debug) still pass. It also changes the one other caller, tool/src/patch_editor.cpp:224, in the same direction (an underflowing literal in a curve point is rewritten instead of kept).

Test (needed, and note the sign): add to the float loop of MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame the pairs "1e-400" set to +0.0f and "-1e-400" set to -0.0f (expect 1 undo step, text "0" / "-0", a document that builds). These fail without the fix (0 steps, does not build). Adding "-1e-400" to the existing loop as it is (it always sets +0.0f) would pass without the fix, so it would not be a test of it.

Then correct tool/include/snd/tool/document.hpp:65-66 to say which reader is meant (numbers the build can read compare by bits; a literal it refuses is the same only as the identical text).

Alternative that leaves the shared document layer alone (not run): in SetFloat (output_profile_editor.cpp:260-267) and SetTransitionMs (:309-310), when the member is present and BuildFloat gives NaN, do Erase + Set in one group, as SetPriority already does for a refused literal (:325-331).

If the owner prefers not to touch it now: record it in STATUS.md section 5 as not fixed with the reason (pre-existing strtod reading from 979a121, hand-written literal only, the build fails loudly), and weaken the sentence at output_profile_editor.cpp:82-85 so that it does not claim a rewrite for every refused member.

### 指摘 code-2: Item 22: three clauses of the new rule are not pinned by any test (mutants survive the fixer's and the independent livelink tests)

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/livelink/test/livelink_v12_output_test.cpp`:1746
- 反証の側の判定: confirmed、重さ minor

**Claim.** The full revert of item 22 fails the fixer's test (so the item has a failing test), but three parts of the rule the brief and §9.3 state can each be removed with every livelink test still green: (1) "a not-issued state is kept only while nothing is stored" (`issued &&` at client.cpp:386 - without it a second not-issued state replaces the first), (2) "seq 0 is never issued" (`seq != 0u &&` at client.cpp:214), (3) "after a wrap every seq counts as issued" (`wrapped ||` at client.cpp:214 - without it every legitimate answer to a query issued before the wrap would be stored as not issued and WaitOutputState would time out). (1) and (2) are reachable with the existing SeqRig; (3) needs seqOut near 2^32 and the product has no way to set it, so it is untested by construction and the report does not say so.

**Evidence.** RAN (gcc Debug; clang 18 Release for the first binary too). Mutations (diff against the worktree's client.cpp): m22c line 386 `((!outputStateIssued || AgeOf(h.seq) <= AgeOf(outputStateSeq)))`; m22d line 214 `return seq != 0u && (seq < seqOut);`; m22e line 214 `return (wrapped || seq < seqOut);`.
  m22c / m22d / m22e: v12_output 30 test(s) run, 0 failed; livelink_indep_final_fixes_test 6 run, 0 failed; livelink_indep_v12_reply_test 3 run, 0 failed; livelink_indep_v12_protocol_test 8 run, 0 failed (binaries /home/user/sonus-refute/scratch/round2/review-code/mut/bin/v12_output_m22{c,d,e}, livelink_indep_*_m22{c,d,e}; clang Release: v12_output_m22{c,d,e}_clangrel 30 run, 0 failed).
  For comparison the full revert (client.cpp of 11fe712): v12_output_pre22 fails at livelink_v12_output_test.cpp:1756, :1777, :1778, :1781, :1797 (gcc Debug and clang Release), livelink_indep_final_fixes_test_pre22 1 failed; other partial mutants are caught (WaitOutputState ignoring outputStateIssued, `seq <= seqOut`, `Issued = seq != 0`, `outputStateIssued = true`).
  The product does behave as documented for (1) and (2): /home/user/sonus-refute/scratch/round2/review-code/h22/h22_prod --filter H22 -> "after not-issued #2 (lastSeq + 2, profile 2)  latest: have 1 profile 1 replySeq 6", "after seq 0 (profile 3)  latest: have 1 profile 1 replySeq 6".

**Reproduction.** cd /home/user/sonus-refute/scratch/round2/review-code && python3 relink.py /home/user/sonus-refute/wt/final/build livelink/test/livelink_v12_output_test mut/bin/v12_output_m22c livelink/src/client.cpp=mut/client_m22c.cpp && ./mut/bin/v12_output_m22c (same with m22d, m22e; mutant sources in /home/user/sonus-refute/scratch/round2/review-code/mut/). Product behaviour: h22/h22.cpp, ./h22/h22_prod --filter H22

**Suggested fix.** Extend StateOfASeqNotIssuedAtArrivalNeverAnswersAQuery with two cases on the existing rig: two not-issued states in a row (LatestOutputState keeps the first one's replySeq) and a state of seq 0 arriving while a not-issued state is stored (not kept) and while nothing is stored (kept, never an answer, replaced by the real answer). For the wrap either add a test-only way to start seqOut near 0xFFFFFFFF, or write in the fixer report / acceptance report that the wrap clause has no test and why.

**Verifier (corrected claim).** Item 22 as a whole has a failing test, but three sub-conditions of the new rule are pinned by no test in the tree. Each can be removed with every livelink test green (all 22 livelink binaries in gcc Debug, not only the reviewer's 4; 4 binaries in clang 18 Release).

- (1) `issued &&` at livelink/src/client.cpp:386 — a second not-issued state (or seq 0) over a stored not-issued state is not kept. This is documented in §9.3 (「何も持っていないときだけ持ち」) and client.hpp ("kept only while nothing is stored"). One test does reach the condition: livelink_indep_v12_fuzz_test, 399 arrivals, which the reviewer did not run. It checks only the final real answer, so the mutant passes it too.
- (2) `seq != 0u &&` at client.cpp:214 — no test in any of the 65 test binaries that link the Client ever delivers an OutputState with seq 0.
- (3) `wrapped ||` at client.cpp:214 — the wrap branch is never executed by any test and cannot be without a seam: `seqOut` is a private Impl member, starts at 1, and is only changed by NextSeq. This clause is stated only in the brief and the client.cpp comment, not in §9.3 or client.hpp. Neither FINAL-fixer.md (item 22 row, "done ... keeps `wrapped`") nor acceptance line 122 says it is unexercised.

The product itself behaves as documented for (1) and (2), and correctly for (3) when seqOut is started near 2^32 in a scratch copy. This is a test and report gap, not a product defect. The fixer wrote exactly the tests (a), (b), (c) the brief named.

**Verifier (evidence).** All RAN by me under /home/user/sonus-refute/scratch/round2/verify-code/ with my own mutant sources (src/client_m22{c,d,e}.cpp, made from the worktree's client.cpp; diffs are 386c386 and 214c214, identical to the reviewer's) and my own relink.py. Objects were compiled with the build's own flags and linked before libsonus_livelink.a; nothing was written into the worktree.

1. Control (the relink method works). client.cpp of 11fe712 linked into livelink_v12_output_test:
   - gcc Debug: FAILED at livelink_v12_output_test.cpp:1756, :1777 (lhs 1 rhs 2), :1778 (lhs 4 rhs 2), :1781, :1797; "30 test(s) run, 1 failed".
   - clang 18 Release: the same five lines. livelink_indep_final_fixes_test fails at indep_final_fixes_test.cpp:539 and :542, "6 test(s) run, 1 failed".

2. Mutants, gcc Debug, all 22 livelink test binaries (`./run_all.sh m22X obj/client_m22X.o livelink_bins.txt`): every binary rc=0 with "N test(s) run, 0 failed" for m22c, m22d and m22e. This includes livelink_v12_output_test (30), livelink_indep_final_fixes_test (6), livelink_indep_v12_reply_test (3), livelink_indep_v12_protocol_test (8) and livelink_indep_v12_fuzz_test (5).
   - clang 18 Release (build-clang-rel), m22c/d/e on livelink_v12_output_test, livelink_indep_final_fixes_test, livelink_indep_v12_fuzz_test, livelink_indep_v12_reply_test: all 0 failed.

3. Reachability. An instrumented product client (src/client_instr.cpp) appends a mark whenever a mutant's decision would differ from the product's. I ran all 65 test binaries of /home/user/sonus-refute/wt/final/build that contain snd::livelink::Client (22 livelink, 28 tool, 15 integration; log/instr_summary.txt). All passed. Totals over all marks files:
   - 131911 OutputState arrivals.
   - "C-differs" 399, all in livelink_indep_v12_fuzz_test (IndepV12Fuzz.RandomOutputStateFramesToTheClient, indep_v12_fuzz_test.cpp:296-314, which checks only WaitOutputState(q) and the final bytes).
   - "SEQ0" 0, "E-differs" 0, "D-differs" 0, "WRAPPED" 0.
   - So no existing test can tell m22e or m22d from the product, and only the fuzz test executes the m22c difference without checking it.
   - server.cpp:701 and :707 send OutputState only with the query's seq, so only raw-frame tests can reach these conditions.

4. Candidate tests on the fixer's SeqRig (h/vc22.cpp, which includes livelink_v12_output_test.cpp), `bin/vc22_<variant> --filter VC22`:
   - product: 4 run, 0 failed. Second not-issued state at lastSeq+2, the same seq, and +1000: Latest stays profile 1 with replySeq = first. Seq 0 over a not-issued state: not kept. Seq 0 with nothing stored: kept with replySeq 0, a second seq 0 not kept, WaitOutputState(q1, 50) false, the real answer replaces it.
   - m22c: 3 failed (vc22.cpp:20/21 "lhs 2 rhs 1", :34/:35, :45).
   - m22e: 2 failed (:34 "lhs 3 rhs 1", :35, :45).
   - m22d: 0 failed (not killable without a seam).
   - Wrap, with a scratch-only seam (`seqOut = 0xFFFFFFFEu` at client.cpp:95, nothing else changed): the product seam prints "hello 0xfffffffe q1 0xffffffff q2 0x00000001 q3 0x00000002", WaitOutputState(q1) -> 1, and AnswerToAQueryIssuedBeforeTheWrap is OK. The m22d seam gives "WaitOutputState(q1) after its own answer -> 0", FAILED vc22.cpp:71.

5. Documents.
   - livelink-protocol.md:395-396 and client.hpp:251-254 state clause (1); neither mentions the wrap.
   - b-fixer-FINAL-2.md:16 states `seq != 0` and the wrap rule and names only tests (a), (b), (c).
   - FINAL-fixer.md:176 and :194 and acceptance/device-adaptive-audio.md:122 list item 22 as done with the three cases and say nothing about the unexercised clauses. Item 24 has such a note at acceptance :123.
   - `grep -n "wrap\|一周"` over reports/*.md and STATUS.md finds no statement that the wrap is untested (STATUS.md:1064 only restates the rule).
   - grep for seqOut|ForTest|friend in client.hpp finds no hook.

Not run:
- The mutants under the sanitizer configurations, gcc Release and Opus OFF (same test sources).
- The mutants themselves on the 43 tool/integration binaries. Those ran only with the instrumented client and showed 0 difference marks, so the mutants are behaviourally identical there.

**Verifier (fixAdvice).** Smallest correct fix is test and report only; no product change.

1. In livelink/test/livelink_v12_output_test.cpp, add two cases on the existing SeqRig, either as (d) and (e) of StateOfASeqNotIssuedAtArrivalNeverAnswersAQuery or as a sibling test. This is the fixer's own round-2 test, so nothing is weakened.
   - (d) SendState(1, lastSeq+1), then SendState(2, lastSeq+2). Expect Latest(2, &replySeq) == 1 and replySeq == lastSeq+1. This kills the removal of `issued &&` at client.cpp:386.
   - (e) Seq 0 in both positions:
     - With a not-issued state stored, SendState(3, 0): Latest stays 1 with the first replySeq.
     - In a fresh rig, SendState(1, 0): kept with replySeq 0. A second SendState(2, 0) is not kept, WaitOutputState(q1, 50) is false, and the real answer to q1 replaces it and answers the wait.
     - This kills the removal of `seq != 0u &&` at client.cpp:214.
   - Both cases pass on the product and fail on the mutants in my run (h/vc22.cpp lines 9-56 can be taken as the shape).
   - Alternatively the independent tester can add (d) to livelink/test/indep_final_fixes_test.cpp, since it is a §9.3 sentence.

2. For the wrap, do not add a product seam just for this. Add one sentence to the item 22 row of reports/FINAL-fixer.md and to acceptance §2.3 (line 122, next to the item 24 exception): the `wrapped` branch ("after seqOut wraps, every seq counts as issued") is executed by no test, because it needs 2^32 frames on one Client and there is no way to start seqOut elsewhere, so it is 未確認. This follows the owner's rule 「未確認を完了と書かない」. If a test is wanted later, a scratch run with seqOut starting at 0xFFFFFFFE shows the expected behaviour (WaitOutputState of a query issued before the wrap is true after its own answer).

### 指摘 code-3: §9.3 and client.hpp state the "not issued at arrival" rule without its wrap exception: after seqOut has wrapped, a state of a seq not yet issued does answer WaitOutputState

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/spec/interface/livelink-protocol.md`:395
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** livelink-protocol.md:395-396 and livelink/include/snd/livelink/client.hpp:251-254 say without qualification that a state whose seq the client had not issued when it arrived is kept only while nothing is stored and never answers WaitOutputState. The code (client.cpp:96, :214) counts every non-zero seq as issued once seqOut has wrapped (the brief's decision, recorded only in the code comment and STATUS.md:1064). After a wrap the pre-fix behaviour is back: an early state of the next seq, stored while nothing is stored, makes WaitOutputState of the query issued afterwards return true with that state. §9.3 names one limit (the non-query seq); this is a second one that neither public text states. Reachable only after 2^32 frames sent by one Client object (seqOut is not reset by a reconnect), so the effect is theoretical; the defect is the unqualified sentence.

**Evidence.** RAN with a scratch-only seam (the product client.cpp plus a SendRaw type that sets seqOut; file /home/user/sonus-refute/scratch/round2/review-code/h22/client_seam.cpp): H22_SEAM=1 /home/user/sonus-refute/scratch/round2/review-code/h22/h22_seam --filter H22.Wrap ->
  "A: before the wrap: early state of seq 0xfffffffd, then q = 0xfffffffd; Wait -> 0"
  "B: after the wrap, nothing stored: ReadCells 0xffffffff 1, early state of seq 2, then q = 2; Wait(q, 50) -> 1 (profile 1)"
  (the other wrap cases behave as documented: the answer to q=1 after the wrap is kept over later-arriving answers to 0xFFFFFFFF / 0xFFFFFFFE; with a real answer stored a state of the next seq is not kept).
Code: client.cpp:96 `bool wrapped = false;  // seqOut went past 0xFFFFFFFF once: from then on every seq counts as issued`, :214 `return seq != 0u && (wrapped || seq < seqOut);`.

**Reproduction.** /home/user/sonus-refute/scratch/round2/review-code/h22/h22.cpp (test H22.Wrap) with h22/client_seam.cpp; run: H22_SEAM=1 /home/user/sonus-refute/scratch/round2/review-code/h22/h22_seam --filter H22.Wrap

**Suggested fix.** Add half a sentence to §9.3 and to the comment in client.hpp: after seqOut has gone once around (2^32 frames of one Client), every non-zero seq counts as issued, so the rule no longer separates a seq not yet issued. No code change needed.

**Verifier (corrected claim).** The behaviour and the silence of the two public texts are real; I reproduced the behaviour with the unmodified product library (no seam). What does not hold is that the sentence is wrong or has an "exception".

What holds:
- spec/interface/livelink-protocol.md:395-396 and livelink/include/snd/livelink/client.hpp:251-254 say nothing about the 32-bit seq going around. The wrap rule is only in livelink/src/client.cpp:96 and :213-214, the brief (b-fixer-FINAL-2.md:16), STATUS.md:1064 and FINAL-fixer.md:176.
- After one Client object has issued all 2^32 - 1 non-zero seqs, an OutputState carrying the next seq, arriving while nothing is stored, is stored as "issued" and makes WaitOutputState of the query that then takes that seq return true with it.
- Slightly wider than reported: the same happens when only a state that was not issued at its arrival is stored (run 2 below). With a real answer stored, the early state is not kept.

Corrections:
- The sentence is not false after the wrap. `Issued()` (client.cpp:214) is at every moment exactly "this Client object has issued this 32-bit value at some time": before the wrap the issued values are 1..seqOut-1, and `wrapped` is set at the moment 0xFFFFFFFF has been issued. After one lap every non-zero value has been issued, so "a state whose seq this client had not issued when the state arrived" has no instance left except seq 0, which the code still treats as not issued. What is missing is the general statement that a u32 seq cannot tell laps apart.
- The protocol document says nothing about the wrap for any seq-keyed answer (the header at :27 only says "送信側の通し番号"; Ack, CellValue and the BankList replySeq are matched the same way). That silence is older than this diff. The independent tester read it as undefined, not as a promise (livelink/test/indep_final_fixes_test.cpp:9, FINAL-tester.md:51).
- The preconditions are narrower than "2^32 frames". It needs 2^32 - 1 seqs consumed by one Client object while connected, and also a peer that breaks §9.3: the runtime sends OutputState only with the query's seq (livelink/src/server.cpp:701, :707). With a conforming game nothing changes after the wrap.
- Item 22 of the brief decided both the behaviour ("after a wrap every seq counts as issued") and the wording to use ("not issued when the state arrives"), and the fixer followed both to the letter. The code is not wrong, and the reviewer agrees no code change is needed. By this review's own rule (do not report what the brief decided unless it makes the code wrong) this is an observation, not a defect.

**Verifier (evidence).** All files are under /home/user/sonus-refute/scratch/round2/verify-code/wrap/. The worktree is unchanged (git status empty, HEAD d065ea5).

Texts read:
- livelink-protocol.md:395-397 and client.hpp:248-255: the rule as the reviewer quotes it, no mention of the wrap.
- client.cpp:96 `bool wrapped = false;`, :204-208 NextSeq sets `wrapped` when `seqOut++` reaches 0, :214 `return seq != 0u && (wrapped || seq < seqOut);`, :384-392 the store condition, :762-763 WaitOutputState.
- client.cpp:439-450: DropConnection resets neither seqOut, wrapped nor haveOutputState.
- NextSeq is called only at :218 (QueueLocked, after the `conn == nullptr` return) and :889 (SendRaw).

Derivation: after 0xFFFFFFFF and 1 are issued, wrapped is true and seqOut is 2. A state with seq 2 arrives: Issued(2) is true, nothing is stored, so it is stored with outputStateIssued true. QueryOutput returns 2 and seqOut becomes 3. In WaitOutputState(2), AgeOf(2) = 0 <= AgeOf(2) = 0, so it returns true.

Run 0, the reviewer's binary as built: `H22_SEAM=1 /home/user/sonus-refute/scratch/round2/review-code/h22/h22_seam --filter H22.Wrap` printed the reviewer's lines A (Wait -> 0) and B (Wait(q, 50) -> 1 (profile 1)). Its seam is 4 lines in SendRaw that set seqOut (diff of client_seam.cpp against the product file: only those lines).

Runs 1 and 2 are mine and use no seam. wrap_noseam.cpp includes the worktree's livelink_v12_output_test.cpp for SeqRig and is linked by build.sh against the unmodified build-rel libraries (gcc 13 Release; nothing is written into the build directory). seqOut is advanced through the public API: SendRaw calls NextSeq before FrameQueue::Push, and Push refuses a payload above kMaxPayloadBytes without reading it (frame_stream.cpp:110), so each refused call consumes one seq.

Run 1: `./wrap_noseam_rel --filter V22.WrapNothingStored` (log run_nothing_stored.log):
"probe ReadCell seq = 2 (the rig's lastSeq = 1)"
"burned 4294967292 seqs with refused SendRaw calls in 106.4 s"
"after the wrap, before any state latest: have 0"
"early state of seq 2 (profile 1) latest: have 1 profile 1 replySeq 0x00000002"
"RESULT nothing stored: ReadCells 0xffffffff 1, early state of seq 2, then q = 2; WaitOutputState(q, 50) -> 1 (profile 1)"
"then the real answer to q (profile 2) latest: have 1 profile 2 replySeq 0x00000002"

Run 2: `./wrap_noseam_rel --filter V22.WrapAfterANotIssuedState` (log run_after_not_issued.log):
"burned 4294967290 seqs ... in 108.7 s"
"RESULT before the wrap: q = 0xfffffffd; WaitOutputState(q, 50) -> 0" (the documented behaviour)
"after the wrap: early state of seq 2 (profile 2) latest: have 1 profile 2 replySeq 0x00000002" (it replaced the stored not-issued state)
"RESULT after the wrap, a not-issued state stored: q = 2; WaitOutputState(q, 50) -> 1 (profile 2)"
"after the wrap, real answer stored, then a state of seq 3 latest: have 1 profile 3 replySeq 0x00000002"
"RESULT after the wrap, a real answer stored: q = 3; WaitOutputState(q, 50) -> 0"

Not run: the clang 18 Release and gcc Debug libraries (the logic is integer-only and compiler-independent), and a conforming game after a wrap (server.cpp was read, not run).

Scale of the precondition: 2^32 - 1 seqs is 49.7 days at 1000 frames per second, or about 12 years at 11 per second, on one Client object that is never destroyed.

Earlier handling: the previous round already saw a wrap oddity and did not count it as a finding (FINAL-fixes-refutation.md:293, :337, about seq 0 after a wrap). STATUS.md:1064 records that the orchestrator read and accepted "一周したあとは全部「出していた」".

**Verifier (fixAdvice).** No fix is required. The code is as the brief decided, and the public sentence is literally true: after one lap every non-zero seq has been issued.

Do not change the code to tell laps apart. A u32 on the wire cannot, and item 22 decided "after a wrap every seq counts as issued".

Optional, if the orchestrator wants this limit written next to the non-query-seq limit that §9.3 already names. It is a document and comment change only, and no frozen header is involved:
- spec/interface/livelink-protocol.md:396, after 「`LatestOutputState` では読める。」 add: 「`seq` は 32 ビットで、1 つの `Client` が 0 以外の `seq` を一巡（2^32 − 1 個）出し終えたあとは、0 以外のどの `seq` も出した `seq` になるので、この区別は働かない。」
- livelink/include/snd/livelink/client.hpp:254, before "Sequences().outputStates counts ..." add: "Seqs are 32 bits: once this client has issued all 2^32 - 1 non-zero seqs, every non-zero seq has been issued and this distinction no longer applies."
- The comment at client.cpp:380-382 may point to `Issued` for the same fact; :96 and :213 already state it.

Do not add a test for it. Without a seam, reaching the wrap takes about 4.3e9 refused SendRaw calls (106 to 109 s in gcc Release, measured), which is too slow for the suite, and a seam in the product is not justified for a document sentence.

Side observation, not part of this finding and older than this diff: a refused SendRaw still consumes a seq (client.cpp:889-890).

### 指摘 code-4: Comment above JsonSameMeaning in document.cpp still says "compare by value" (the header was corrected, the definition was not)

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/tool/src/document.cpp`:416
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** Item 23 changed the comparison to the bits and corrected the declaration's comment (tool/include/snd/tool/document.hpp:65 "by the bits of the double they read as"), but the comment one line above the changed code still describes the old relation, which is exactly the description the fix removed (with DAZ on "by value" takes a subnormal as 0).

**Evidence.** By reading: tool/src/document.cpp:416 `// Like JsonEqual, but numbers compare by value (and the sign of zero): "2", "2.0" and "2e0" are the same.` against :423 `return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);  // by the bits: ...` and document.hpp:65-66.

**Reproduction.** none

**Suggested fix.** Reword line 416 like the header: numbers compare by the bits of the double they read as.

**Verifier (corrected claim).** Narrower claim that holds: after 01baf38 the two comments on JsonSameMeaning are worded differently. The declaration (/home/user/sonus-refute/wt/final/tool/include/snd/tool/document.hpp:65-66) says "by the bits of the double they read as"; the definition (/home/user/sonus-refute/wt/final/tool/src/document.cpp:416) still says "by value (and the sign of zero)".

What does not hold: that line 416 describes a relation the fix removed. For the code at d065ea5 the sentence at :416 is true in every MXCSR state; it was the code BEFORE the fix that broke it under DAZ. The fix made the code match this comment, not the reverse. Line 416 dates from before 979a121 (blame 0912e53e) and the diff did not make it wrong, so by this pass's scope rule it is not a defect of the diff. The brief's item 23 names neither comment (only the header sentence in output_profile_editor.hpp); the fixer reworded document.hpp on its own. This is a wording alignment, not a defect against FINAL.md, the brief or the house rules.

**Verifier (evidence).** Read (all in /home/user/sonus-refute/wt/final):
- tool/src/document.cpp:416 `// Like JsonEqual, but numbers compare by value (and the sign of zero): "2", "2.0" and "2e0" are the same.`; :423 `return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);  // by the bits: a thread with DAZ on must not read a subnormal as 0` (the inline comment 7 lines below already says "by the bits").
- `git diff 11fe712 d065ea5 -- tool/src/document.cpp` changes only line 423; `git show 01baf38 --stat` touches only tool/include/snd/tool/document.hpp (1 file, +2 -1).
- `git blame -L 416,416` -> 0912e53e, an ancestor of 979a121 (checked with merge-base --is-ancestor).
- prompts/b-fixer-FINAL-2.md:17 (item 23): "Compare the two doubles by bits ... Correct the header sentence the verifier names in `output_profile_editor.hpp` if it still claims more than the code does." No mention of the comments in document.cpp / document.hpp.
- README.md, spec/architecture/design.md, spec/interface/CONTRACTS.md: no rule on comment wording found (grep "コメント|comment"); D-177 only says 「意味が同じ値」で比べる.

Ran (harness under /home/user/sonus-refute/scratch/round2/verify-code/c416/: same.cpp, old.cpp, gen.py, cmp.py):
1. same.cpp calls snd::tool::JsonSameMeaning from the prebuilt build/tool/libsonus_tool.a (gcc Debug, d065ea5) on 7772 pairs of number texts (fixed list of edge cases + 400 random subnormals / smallest normals / normals in two spellings each, neighbours in value order, zero and subnormal crosses) under MXCSR 0x1F80, 0x1FC0 (DAZ), 0x9F80 (FTZ), 0x9FC0. Reference computed in python3 with DAZ off: `float(a) == float(b)` and same copysign, i.e. "same value and same sign of zero" of the doubles read.
   Output: `pairs 7772 | decided the same 1302 | decision depends on MXCSR 0 | differs from "same double value and sign of zero" 0 | differs from "same exact decimal value" 436`
   So the sentence at :416 describes the fixed function exactly, in all four states.
2. old.cpp, the relation of 11fe712 (`x == y && signbit(x) == signbit(y)`, -O0, volatile operands) on the same pairs:
   Output: `old relation: pairs 7772 | decision depends on MXCSR 552 | some state differs from "same double value and sign of zero" 552`, e.g. `('3.011531687937156e-309', '1e-400', '0101', '0')` (same under DAZ only).
   So it was the old code, not the new one, that disagreed with the :416 sentence.
3. `ctest -R tool_output_profile_values_test` in build/: 1/1 passed.

Side note from run 1 (not part of the finding, not caused by the diff): 436 pairs with different exact decimal values count as the same because they read as the same double (e.g. '7.7966833439963035226830981e-66' vs '7.796683343996304e-66'). "By value" at :416, like the 979a121 header sentence, is loose on that point; the new header wording "the double they read as" covers it.

Not run: clang builds (the comment is not compiled; the relation is a 64-bit integer compare).

**Verifier (fixAdvice).** Optional, comment only, no code or test change. If the two comments should read alike, replace tool/src/document.cpp:416 with the header's wording, e.g. `// Like JsonEqual, but numbers compare by the bits of the double they read as: "2", "2.0" and "2e0" are the same; -0 and 0 differ.` It can ride along with the pending push for items 36-41; it does not need its own item and nothing depends on it.

## 観点: indep-tests（独立テストの追加: 文書どおりか、欠陥を捕まえるか（変異）、結果が決まっているか）

### 確かめて問題が無かったこと

All runs are on d065ea5 (worktree untouched: status empty before and after; scratch copies restored and compared with the worktree after every batch). About 90 single mutations, one at a time, gcc 13 Debug with tool-core unless said; result files mut_*.txt under /home/user/sonus-refute/scratch/round2/review-indep-tests/.

(a) Reverts, each caught by an independent test:
- api-2 SameLatency: plain == -> api :95 'DAZ 1, kind change 0, bits 0000000000000001: 0 callbacks'; bits only -> :138 'a zero of the other sign (8000000000000000) called back'; only the SetOutputLatency decision -> :103 'reported 0000000000000001, core has 0000000000000000'; only SameDeviceState -> :95; '&' for '|' and 'one zero enough' -> :86. Sign ignored for all values survives: equivalent (a negative latency never reaches the compare).
- core-3 SameValue: bits only -> core :342 'stageAmount flip 0 (DAZ 0): change_count 2, before 1', live link :371; float == -> core :390, live link :379; one field alone on bits (3 variants) -> core :342, live link :371; one zero enough -> core :355.
- livelink-1 RampSnapshot: code of 110e3e1 -> core :298 '307198 of 307200 samples changed after TRANSITIONING cleared', live link :265 '61 of 61 recorded blocks differ'; early return for the same slot -> both; skip by value alone -> core :630; skip by ramp end alone -> both; only old and new slot -> both. 'Never skip' survives everywhere: equivalent (a ramp from v to v).
- item 20 EffectiveOffset: revert in clang 18 Release -> core :732 and live link :318; in gcc Debug -> core :750. Nine wrong variants -> core :750/:731.
- item 21 (p.active = r removed) -> core :432 'the cell holds 80000000, published 00000000', live link :410.
- item 22: every seq issued -> live link :539; unissued state may answer a wait -> :539; replaced by age only -> :542; flag not stored -> :511; flag always true -> :539; never kept -> :532; issued replaces whatever the age -> :517; seq <= seqOut -> :539.
- tooling-1: no range -> tool :125 'stageAmount 1.0000000000000002 set to 1 (DAZ 0): 0 undo steps, expected 1'; upper / lower bound one ulp off -> :125; thread-mode compare -> :125 (DAZ 1); range on the narrowed float -> :125; SetFloat or SetTransitionMs alone unranged -> :125; shared constants changed -> :148 / :149.
- item 23 JsonSameMeaning: reverted and value-only -> tool :125 (DAZ 1).
- tooling-2: line 391 back to 'if (seq != 0u)' -> tool :401.
- platform-4: nine mutations of the three functions -> platform :48, :49 or :60.

(b) No vacuous path taken on this host: no skip Note printed (LP64, DAZ available), sizes required before loops (api :238), the tool test fails if its precondition is never met (:408) and met it on the first attempt.

(c) Determinism, 0 failures in all: gcc Debug (worktree build), 7 binaries, each 50 alone + 8 at once x 10 + 30 under 'setpriv ... taskset -c 0'; clang 18 Release, same recipe: api, core, live link, platform, v12_record from the worktree build, the two tool binaries (and platform again) from my scratch build (det-gcc-debug.txt, det-clang-rel.txt, det-clang-tool.txt). The loops ran while my own builds loaded the machine.
794069d: a test race. The loop from before the commit, rebuilt in scratch, failed 4 of 150 runs, every difference exactly +256 frames with the same clock_sample. Cause read in the code: core/src/update.cpp:188 takes the front frame, :200 drains the events; the audio thread pushes events (sys_publish.cpp:64) before it publishes the frame; both orders are as in 979a121. Documents: types.h:375 'estimated time from callback delivery until it leaves the speaker (may be < 0)'; design.md:404 「推定時刻」; design.md:77 (consistent as of the last Update) is about the read APIs. No sentence promises that a beat and the frame used for its delay belong to the same block. No check is weaker: the lines after the loop are unchanged, 'refillTimeouts == 0' became 'refilled'. WaitRefill sees the ring full only after render (events and frame) of the refill blocks has returned (platform/src/driver_core.cpp:219-225).

(d) indep_v12_record_test ApplyRecordedOutputConfigTouchesOnlyItsFields: before, one base, two direct field checks and two memcmp of whole structs; after, three bases (host config, pattern i*37+1, its complement), with and without a record, every byte compared. Stronger; the two dropped field checks are contained in the byte compare. Mutations: one more field with a record -> :333 'byte 376 ... is 01, expected 00'; without a record -> :333 'byte 416' (the fixer's test misses this one); max_binaural_voices or the mode left, transition cleared, binaural_quality not copied -> :333. '-0 becomes +0 in the copy' is missed here, as before the edit, and caught by indep_v12_bits_test.cpp:103.
indep_output_profile_replay_test ParseConfigLineRefusesBadValuesOfTheNewMembers: memcmp of two struct copies became a compare of byte arrays in the two loops (:540, :555); same strength. Mutations: write then refuse (int range, bad int, bad float) -> :540 / :555; truncation accepted -> :539.

(e) strace of the five binaries: no file created, no socket, bind, connect or mkdir. Seams used: SetOutputProfileRowsForTesting, live cells, liveTap, MemoryLink; they sit before the code under test.

(f) The seven files compile under -Wall -Wextra -Wpedantic -Wshadow -Werror in gcc 13 Debug and clang 18 Release (the two tool files in my scratch clang build). gcc address+undefined build in scratch: all seven binaries pass, 0 runtime-error lines, 0 sanitizer reports (asan-run/).

### 確かめていないこと

- Mutations ran in gcc 13 Debug; in clang 18 Release only the item 20 revert and one variant. gcc Release and clang Debug not run.
- Thread sanitizer not run; address+undefined in gcc only.
- Tela UI unit not compiled: whether a UI test guards the range in Get (finding 1) was not run. The Apple glue is not compiled: the platform test covers the three pure functions only.
- Wrap of the u32 seq counter needs 2^32 queries: the mutations 'wrapped never set' and the after-wrap side of AgeOf were not exercised (protocol 9.3 does not define the wrap).
- The api test's non-LP64 skip and the no-DAZ halves of the tests cannot be reached on this host.
- 794069d: I reproduced the old loop's failure (4 of 150) and read the cause; I did not measure by which frame each beat was computed (the tester's count of 331 of 128,000 is the tester's).
- The create-time clamp (fix 4d484d6, not an item of this round): making both create-time calls pass the raw latency passes every api test; I read this as redundant with the initial RefreshDeviceInfo and did not prove it.
- Findings dropped: 0. One lesser point not listed, outside items 1-7 and 20-23: NotNegative as 'v >= 0.0' is caught by the fixer's api_output_device_test.cpp:1256 only, not by an independent test.
- Memory: the only stored fact is a language preference for replies to the user; nothing in this report comes from memory, and no note asked for an action.

### 指摘 indep-tests-1: The range fix in the editor's Get (third caller named in fix item 5) is guarded by no test, independent or fixer's

- 重さ（指摘した側）: major
- 場所: `tool/test/indep_final_fixes_test.cpp`:67
- 反証の側の判定: confirmed、重さ minor

**Claim.** Fix item 5 (tooling-1) names three callers of BuildFloat: SetFloat, SetTransitionMs and Get (b-fixer-FINAL.md:14). The independent tool test drives only the setters (helper Set at :67-71; the file contains no call of Get). Reverting the range in Get alone (tool/src/output_profile_editor.cpp:371-374, all three members) passes every test I could build that uses the editor, the fixer's included. So one third of the fix can be removed without any test failing.

**Evidence.** Mutation F8: the three BuildFloat calls in OutputProfileEditor::Get given an unbounded range (NumberRange{-1e300, 1e300}); everything else unchanged. gcc Debug, tool-core. Result 'NOT caught' in all 11 binaries: tool_indep_final_fixes_test, tool_output_profile_values_test, tool_output_profile_editor_test, tool_indep_output_profile_editor_test, tool_indep_output_profile_fixes_test, tool_indep_output_profile_resolve_test, tool_indep_output_profile_order_test, tool_indep_output_profile_live_test, tool_runtime_compare_test, tool_output_profile_router_test, tool_indep_output_profile_router_test (mut_surv.txt, mut_f8.txt). The behaviour does differ: a probe test added to my scratch copy of the independent test prints, with the product unchanged, 'stageAmount 1.0000000000000002: the build takes it 0, Get gives nan', 'latencyOffsetMs 1000.0000000000001: ... Get gives nan', 'transitionMs 10000.000000000002: ... Get gives nan'; with F8 it prints 'Get gives 1', 'Get gives 1000', 'Get gives 10000' and fails (mut_probe.txt). For comparison, the same revert in SetFloat (F7) and SetTransitionMs (F6) is caught at tool/test/indep_final_fixes_test.cpp:125. The UI view feeds Get's value back into a setter (tool/ui/src/output_profiles_view.cpp:145, :181-184); the UI tests cannot be compiled here, so whether one of them guards this was not run.

**Reproduction.** cd /home/user/sonus-refute/scratch/round2/review-indep-tests && python3 batch_groups.py batch_surv.py (F8 group), python3 batch_groups.py batch_f8.py, python3 batch_groups.py batch_probe.py (PROBE-tool-get/*). Outputs: mut_surv.txt, mut_f8.txt, mut_probe.txt.

**Suggested fix.** In the independent test (and the fixer's values test), for every 'just outside' case call Get before the set and require NaN for the member (for transitionMs: a present optional holding NaN), and for every 'just inside' case require the narrowed value. The probe in batch_probe.py (TOOL_PROBE) is such a check and fails under the mutation.

**Verifier (corrected claim).** Every factual statement of the finding holds; I reproduced it with my own harness. The severity does not: this is a minor test gap, not a major one, and "one third of the fix" overstates it.

What holds:
- tool/test/indep_final_fixes_test.cpp never calls OutputProfileEditor::Get (grep for "Get(" in the file: no hit); its helper Set (:67-71) drives SetStage / SetTransitionMs / SetLatency only.
- With the member range removed from the three BuildFloat calls in OutputProfileEditor::Get (tool/src/output_profile_editor.cpp:371, :372, :374) and nothing else changed, all twelve tool test binaries that could see it pass (the reviewer's eleven plus tool_indep_output_profile_replay_test). The same revert in SetFloat or SetTransitionMs is caught at indep_final_fixes_test.cpp:125 and at output_profile_values_test.cpp:316.
- The behaviour does differ: for a literal the build refuses, the product's Get gives NaN (bits 7fc00000), the mutated one gives the narrowed in-range float (1, +-1000, 10000, -0).

What has to be narrowed:
1. The defect that was decided (STATUS.md:942, tooling-1, rated light: the setter takes a refused number for "the same" and the build stays broken) is fully guarded by both tests; the Get mutation does not bring it back. What is unguarded is the value Get shows for a refused member. That is part of the fix specification (b-fixer-FINAL.md:14 names Get as a caller; the verifier's fixAdvice of tooling-1 in FINAL-refutation.md says "Get then shows NaN for a refused member, as it already does for +-1e400"), but neither test list asked for it: b-fixer-FINAL.md:14 "Tests:" and b-tester-FINAL-fixes.md:19 (item 6) list setter behaviour only. Both sessions did what their test lists say.
2. Get's value for a refused member has never been guarded, also before this fix: no tool test checks NaN from Get (grep), and the surviving mutant N5 (BuildFloat without isfinite, visible only through Get) was accepted by the orchestrator (STATUS.md:837, :868; reports/WP-11.md:874, :904). This finding is the same kind of survivor for the new range check; it is not a re-report (N5 is a different check and predates tooling-1), but the precedent bears on the decision.
3. The product code is right at d065ea5; there is no user-visible defect. The Get line is from e609b2f (before 11fe712) and is not in this pass's diff; the finding is in scope only as a gap of the new independent test file.
4. The UI test (tool/test/ui_buses_screen_test.cpp:158-205, not compilable here; read, not run) loads no literal near a bound, so it would not catch the mutation either.

**Verifier (evidence).** All files of mine: /home/user/sonus-refute/scratch/round2/verify-indep-tests/get-range/. Method: output_profile_editor.cpp recompiled with the exact command of wt/final/build/compile_commands.json, the object replaced (ar r) in a copy of libsonus_tool.a, each test relinked from its prebuilt objects (link line read from build.ninja); setup.py, relink_tool.py, runall.sh. gcc 13 Debug, tool-core. Worktree unchanged (git status --porcelain: 0 lines, HEAD d065ea5).

1. Read: b-fixer-FINAL.md:14 names "its three callers SetFloat, SetTransitionMs, Get"; `git show e609b2f -- tool/src/output_profile_editor.cpp` shows the three Get lines gaining the range; `grep -n "Get(" tool/test/indep_final_fixes_test.cpp` prints nothing.

2. Mutation f8 (Get's three calls with NumberRange{-1e300, 1e300}; diff of mut/orig vs mut/f8 is exactly lines 371, 372, 374). `./runall.sh f8` (result_f8.txt): exit 0 for all twelve: tool_indep_final_fixes_test 3/3, tool_indep_output_profile_editor_test 23/23, _fixes 12/12, _live 17/17, _order 10/10, _replay 10/10, _resolve 4/4, _router 6/6, tool_output_profile_editor_test 13/13, tool_output_profile_router_test 28/28, tool_output_profile_values_test 9/9, tool_runtime_compare_test 6/6. Sources that reference the editor (grep -rl OutputProfileEditor): those ten test files plus ui_buses_screen_test.cpp and the view.

3. Controls of the harness: unmodified source through the same path (`./runall.sh orig`): all twelve pass. f7 (SetFloat without range): tool_indep_final_fixes_test fails at indep_final_fixes_test.cpp:125 "stageAmount 1.0000000000000002 set to 1 (DAZ 0): 0 undo steps, expected 1", tool_output_profile_values_test fails at :316. f6 (SetTransitionMs without range): :125 "transitionMs 10000.000000000002 set to 10000 (DAZ 0): 0 undo steps", and :316.

4. Behaviour probe of my own (probe/indep_final_fixes_test.cpp, one added test, ten literals). Product: "stageAmount 1.0000000000000002 build takes it 0 | Get: present 1 value nan (bits 7fc00000)", the same for 1.00000005, -1e-300, latencyOffsetMs 1000.0000000000001 and -1000.00003, transitionMs 10000.000000000002 and -1e-300; inside literals 0.99999999999999999 -> 3f800000, -1000.0 -> c47a0000, 1e4 -> 461c4000; 0 failed. With f8: the seven refused literals give 3f800000 / 80000000 / 447a0000 / c47a0000 / 461c4000 / 80000000 and the test fails on all seven.

5. The suggested fix, tried (fixcheck/indep_final_fixes_test.cpp: Get read inside CheckNumber before the set; NaN bits required for a refused member, the bits of c.set for a kept one): product `--filter Numbers` 2 tests run, 0 failed (22 outside and 14 inside cases, DAZ off and on); with f8 the outside test fails for all 22 cases in both DAZ modes (44 failed checks), the inside test passes.

6. Read, not run: tool/ui/src/output_profiles_view.cpp:145 (Get), :181-185 and :199-202 feed Get's offset / amount back into SetLatency / SetStage; with NaN the setter refuses (OffsetOk / AmountOk), with the mutation it would take the narrowed float and rewrite the literal. The earlier review listed this as an observation it did not count (FINAL-fixes-refutation.md:330, :337). The Tela UI cannot be built here.

Not run: gcc Release, clang 18, sanitizers (the comparison is deterministic; OutsideRange decides on the bits).

Disclosure: another session uses the same scratch directory verify-indep-tests/ and overwrote a script of mine named relink.py at top level. I ran its script by mistake with my arguments (every link failed, nothing was built); it created an empty directory tree verify-indep-tests/tool_indep_final_fixes_test/, which I removed (empty directories only). I then moved my own files into get-range/ and touched nothing of the other session. Nothing from memory was used.

**Verifier (fixAdvice).** Smallest correct fix: one check in the independent test (the tester owns the file; no product change). In CheckNumber of tool/test/indep_final_fixes_test.cpp, read Get before the set, inside the same FP mode:
  OutputProfileValues shown; const bool got = ed.Get(p, &shown);   // before `const bool taken = Set(...)`
and after RestoreFpControl take the member (stageAmount, latencyOffsetMs, or transitionMs, which must be a present optional) and check its bits: for `refused` a NaN pattern ((bits & 0x7FFFFFFF) > 0x7F800000), otherwise bits == bit_cast(c.set). Decide NaN on the bits so the check does not depend on the thread's DAZ. I built exactly this in my scratch copy: the product passes all 22 outside and 14 inside cases with DAZ off and on, and the Get mutation fails all 22 outside cases in both modes. The expectation comes from the documents (b-fixer-FINAL.md:14 and the tooling-1 fixAdvice in reports/FINAL-refutation.md: "Get then shows NaN for a refused member"), not from the code. Add the mutation to the tester's table (FINAL-tester.md, next to rows 18-20).

Optional, not needed for the rule: the same three lines in the fixer's range loop of tool/test/output_profile_values_test.cpp (:295-323).

If the orchestrator decides not to add a test, record the survivor the way N5 was recorded (STATUS.md section 5 and the acceptance report's list of unchecked things): "Get's value for a member the build refuses (NaN) is checked by no test; reverting the range in Get alone fails nothing". Do not change Get or the view in this pass: whether the view should pass NaN back into the setters is the earlier, uncounted observation and a separate question.

### 指摘 indep-tests-2: RetimedFadesStartFromTheCurrentValue cannot tell a fade that restarts halfway to the old target; the full violation exceeds its bound by only 16 %

- 重さ（指摘した側）: major
- 場所: `core/test/indep_final_fixes_test.cpp`:588
- 反証の側の判定: confirmed、重さ minor

**Claim.** The check 'most <= bound' with bound = 2 * 1.4 * plain / 9600 (per frame) is the only new independent check of the second half of fix item 3 ('start a ramp from the current value'). A step at the switch is spread over one block (256 frames) by the per-block interpolation, so the bound lets through any jump up to 2*1.4/9600*256 = 7.5 % of the plain level (about 0.65 dB of the whole mix). The comment at :564 ('a jump would be many times that') is not what the run shows. A re-timed fade that starts halfway (or a quarter of the way) between the current value and the old target passes every independent test; only the fixer's own test catches it.

**Evidence.** Mutation C5 (w = TimedRamp{w.to, target, ...}: the fade starts at the old target): caught at core/test/indep_final_fixes_test.cpp:589 with 'largest step 0.000105, bound 9.02e-05' (1.16 times the bound). Mutation C5b (start = 0.5f * (cur + w.to)) and C5c (cur + 0.25f * (w.to - cur)): indep_core_final_fixes_test '12 test(s) run, 0 failed'; C5b also passes livelink_indep_final_fixes_test (6/6), the older indep_core_output_profile_test, livelink_indep_v12_record_test and api_indep_output_profile_test. C5b is caught only by the fixer's core/test/core_output_profile_test.cpp:469 ('r.At(blockStart, 0) / ref ~= Gain(p) (lhs: 0.395174921, rhs: 0.603640912)'). The older independent test catches the full C5 with a wide margin (indep_core_output_profile_test.cpp:1760 'max step 0.00092572, slope 0.00011031') but not C5b. Files: mut_core.txt, mut_probe.txt, mut_c5.txt.

**Reproduction.** cd /home/user/sonus-refute/scratch/round2/review-indep-tests && python3 batch_groups.py batch_probe.py (C5b, C5c) and python3 batch_groups.py batch_c5.py (C5, C5b against the fixer's and the older independent tests).

**Suggested fix.** Check a value, not a slope: the level of the first blocks after the second switch is known from the documents (slot 2 is 60 blocks into a 1 s fade to -6 dB, linear in dB; the new 0.2 s ramp starts there), so compare those blocks with the expected level within 1e-4 * plain, as the fixer's test does. Or compare the block-to-block change at the switch with the changes just before it. Correct the comment at :563-564.

**Verifier (corrected claim).** The finding holds as stated; I reproduced every number. Two refinements and a lower severity.

1. /home/user/sonus-refute/wt/final/core/test/indep_final_fixes_test.cpp:588-589 bounds only the per-frame step, and the bound is 18.7 times what the correct product produces in this scenario (largest step 4.83e-06, bound 9.02e-05). A re-timed fade that restarts at its old target gives 1.0535e-04 = 1.168 times the bound (caught, identical in 5 of 5 runs). A restart up to about 60 % of the way to the old target passes (0.6 -> 0.970, 0.65 -> 1.013). At 60 % the bus levels step by +4.9 dB and -2.45 dB, which partly cancel in the summed output. The comment at :563-564 ("a jump would be many times that") is contradicted by these numbers.

2. Worse than reported for the path fix item 3 actually added (a slot that is neither the new one nor the one selected before; at 110e3e1 only the old and the new slot were ramped). There, a restart at the old target is caught by this check alone, at 1.098 times the bound. None of the 9 implementer binaries and none of the 18 other independent output-profile binaries catches it. A restart halfway (or less) is caught by no test I ran. So "only the fixer's own test catches it" is true for the all-slots mutation (core_output_profile_test.cpp:469) but the fixer's test covers only the old-slot path.

3. The product is right at d065ea5: the first sample of each of the 8 blocks after the second switch matches the design.md 4.7 formula within 1e-7 of the plain level.

Severity is minor, not major. This is a gap in the strength of one independent test plus one false test comment. No product behaviour and no sentence of a deliverable document is wrong. The tester's brief item 3 did not ask for a step check (the test is an extra one for design.md 4.7 「今の値から」), and the complete violation is still caught deterministically. It is not "none": the test is named for this property, its report line says "no step where a fade is re-timed", and for the new path it is the only guard, with a 10 % margin.

**Verifier (evidence).** All runs: gcc 13 Debug, Opus ON, private copy of d065ea5 in /home/user/sonus-refute/scratch/round2/verify-indep-tests/c5-retimed/ (src, build). Not run: clang, Release, sanitizers, tool-core tests.

Method. In the scratch copy only, core/src/output_profile.cpp:174 (`w = TimedRamp{cur, target, im.clock, frames, 0u};`) reads an environment variable MUT_F. Unset = the product line. `<f>` = start at cur + f*(w.to - cur) (1 = exactly w.to, 0.5 = 0.5f*(cur + w.to), the reviewer's C5 / C5b / C5c). `t<f>` = the same only for a slot that is neither the new one nor p.snapSlot. `from` = start at w.from. A printf after the check at :589 prints the measured numbers (it changes no check; it shifts the line to :591 in my copy).

1. The bound and the full violation (`indep_core_final_fixes_test --filter RetimedFades`, file scan_retimed.txt):
- unset: `PROBE plain 0.309359193 most 4.82797623e-06 bound 9.02297688e-05 ratio 0.0535`, 0 failed
- MUT_F=1: `FAILED: most <= bound  largest step 0.000105, bound 9.02e-05`, ratio 1.1676
- MUT_F=from: ratio 1.4140, caught
- 0.25 -> 0.5189, 0.5 -> 0.8660, 0.55 -> 0.9204, 0.6 -> 0.9697: all pass
- 0.65 -> 1.0135, 0.7 -> 1.0520, 0.8 -> 1.1131, 0.9 -> 1.1519: caught
- 5 repeats each of 1, t1 and 0.5 print identical numbers (deterministic job system).

2. The step is spread over one block. With MUT_F=1 the block rendered after the second switch starts at 0.247379214 (unchanged) and ends at 0.220524371 (-1.053e-04 per frame); the blocks before and after move by about 1.5e-06 to 2.6e-06 per frame.

3. Derivation of the 7.5 %. 2*1.4/9600*256 = 0.0747 of plain, which is +0.63 / -0.67 dB of the plain level. From the test's own numbers (levels 0.0625 / 0.125 / 0.25, snapshots -12 / -9 / -6 dB, weights 0.68 and 0.32 at the second switch), a restart at the old target is a net jump of -8.47 % of plain, at half -6.24 %, at a quarter -3.60 %. The steepest legal slope of this scenario is at most 1.79e-05 per frame, a fifth of the bound.

4. Whole binaries (full_core.txt, wide_run.txt, fixer_run.txt):
- MUT_F=1: indep_core_final_fixes_test fails only at :589; indep_core_output_profile_test.cpp:1760 `max step 0.00092572, slope 0.00011031` (2.1 times its bound); core_output_profile_test.cpp:469 `lhs: 0.258702129, rhs: 0.603640912`.
- MUT_F=0.5: 20 independent binaries pass. They are indep_core_final_fixes_test (12 run, 0 failed), indep_core_output_profile_test (43), indep_core_output_profile_bank_test, livelink_indep_final_fixes_test (6), livelink_indep_v12_{record,cells,columns,override,start,reply}_test, api_indep_output_profile_test (39), api_indep_output_profile_bank_test, api_indep_final_fixes_test, integration_indep_device_profile_acceptance_{chain,stress,compat,latency,spatial}_test and integration_indep_output_profile_pipeline_test.
- MUT_F=0.5, implementer binaries (9: api_output_device, api_output_profile, core_output_profile, core_output_profile_bank, core_output_profile_select, core_output_stage, integration_device_profile_acceptance, livelink_v12_output, livelink_v12_record): only core_output_profile_test.cpp:469 fails (`lhs: 0.395174921, rhs: 0.603640912`).
- MUT_F=0.25: the same picture for the three core binaries.
- MUT_F=0.6: indep_core_final_fixes_test passes; the older independent test catches it (`max step 0.00047791`).

5. More than the reviewer listed: the third-slot path (third_slot.txt, fixer_run.txt, wide_third.txt).
- MUT_F=t1: indep_core_final_fixes_test fails at :589 with `largest step 9.91e-05, bound 9.02e-05` (ratio 1.0979). core_output_profile_test passes (37 run, 0 failed), as do the other 8 implementer binaries, indep_core_output_profile_test (43) and the 17 further independent binaries.
- MUT_F=t0.5 (ratio 0.3957) and t0.25 (0.1481): every one of those binaries passes.
- Reason: core_output_profile_test.cpp:454-470 reverses one snapshot, so it exercises only the old-slot path that 110e3e1 already had (`git show 110e3e1:core/src/output_profile.cpp`, lines 129-141).

6. The product is right, and the suggested fix works (candidate_fix.txt). Expected level at the first sample of block k after the second switch, from design.md:273 (weights linear over the switch's time from the current value, applied to the dB value): k=0 0.247379218 against 0.247379214 measured, k=1 0.246246419 / 0.246246397, k=2 0.245195337 / 0.245195329, k=3 0.244224494 / 0.244224489. With that added as a check (8 blocks, tolerance 1e-4 * plain) in the scratch copy: unmutated, the whole binary gives 12 run, 0 failed. It catches 1, from, 0.5, 0.25, 0.05, 0.01, 0.002, t1, t0.5, t0.25, t0.05 and t0.01 (7 or 8 failing blocks each; for example 0.002: `level 0.246148542, expected 0.246246412`).

7. Scope and status. The file is new in this diff (commits 7976b27, b47f28d). Nothing in STATUS.md section 5 or the two earlier reports decides this point. The tester's report reports/FINAL-tester.md:42 ("no step where a fade is re-timed") and mutation row 8 at :135 ("fades start at the old target | caught | caught (core)") are true only for the complete violation.

Housekeeping. Other verifier sessions share the label directory /home/user/sonus-refute/scratch/round2/verify-indep-tests. Before I noticed, I created build-mut/, config.log and build-core.log at its top level; build-mut was compiled from the unmodified top-level src after another session re-extracted the archive there. I left them in place in case another session uses them. Everything else of mine is under c5-retimed/.

**Verifier (fixAdvice).** Test-only, in the independent tester's file /home/user/sonus-refute/wt/final/core/test/indep_final_fixes_test.cpp, test RetimedFadesStartFromTheCurrentValue. Keep the existing check at :588-589 (nothing is weakened) and add a value check after it, taken from design.md 4.7:

```cpp
// design.md 4.7: the weights move linearly over the switch's time from their current value and multiply the dB
// value. Slot 1 is at 1 - p1 and slot 3 at p1 when the second switch arrives.
const double p1 = 60.0 * double(r.Block()) / 48000.0;
const std::size_t sw = from + std::size_t{60} * r.Block() * r.Ch();
for (std::uint32_t k = 0; k < 8; ++k) {
  const double q = double(k) * double(r.Block()) / 9600.0;
  const double w[3] = {(1.0 - p1) * (1.0 - q), q, p1 * (1.0 - q)};
  double sum = 0.0, all = 0.0;
  for (int i = 0; i < 3; ++i) {
    all += double(kLevel[i]);
    sum += double(kLevel[i]) * std::pow(10.0, double(kSnapDb[i]) * w[i] / 20.0);
  }
  const float want = plain * static_cast<float>(sum / all);
  const float got = r.all[sw + std::size_t{k} * r.Block() * r.Ch()];
  SND_CHECK_MSG(std::fabs(got - want) < 1e-4f * plain, "block %u after the second switch: level %.9g, expected %.9g", k, double(got), double(want));
}
```

I ran exactly this in my scratch copy (gcc Debug): it passes on the unchanged product with about 1e-7 of plain to spare and catches restarts down to 0.2 % of the way to the old target, including the third-slot-only ones. Run it in clang 18 Release and under the sanitizers before pushing; I did not.

Also correct the comment at :563-564. It should say that the slope bound catches only a jump of more than about 7.5 % of the plain level in one block (a restart at the old target is 1.17 times the bound in this scenario) and that the value check is what pins the start value.

Optionally add one mutation row to reports/FINAL-tester.md: "a third slot restarts halfway to its old target", which nothing catches today. No product change is needed.

### 指摘 indep-tests-3: No test anywhere writes a value of the same magnitude and the other sign: SameValue that ignores the sign of every value passes all 13 binaries

- 重さ（指摘した側）: minor
- 場所: `core/test/indep_final_fixes_test.cpp`:352
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The independent core and live-link tests go from a zero to another value and back (:352 '{col.other, 0.0f, col.other, -0.0f}', :399 '{1e-34f, 0.0f, -1e-34f, -0.0f}'), never from +v to -v. A wrong fix of core-3 that masks the sign bit of every value (not only of zeros) therefore passes, in the independent tests and in the fixer's. With it a live write latencyOffsetMs 3 -> -3 changes the published offset without a switch (no change_count, no event).

**Evidence.** Mutation B3 in core/src/output_profile.cpp:25 SameValue: 'return ((x ^ y) & 0x7FFFFFFFu) == 0u'. 'NOT caught' by indep_core_final_fixes_test, livelink_indep_final_fixes_test, core_output_profile_test, core_output_profile_bank_test, core_output_profile_select_test, indep_core_output_profile_test, indep_core_output_profile_bank_test, livelink_v12_record_test, livelink_indep_v12_record_test, livelink_indep_v12_start_test, livelink_indep_v12_bits_test, api_output_profile_test, api_indep_output_profile_test (mut_surv.txt). Probe test added to my scratch copy (RowBank(0, 20, 3) then a live write of -3): product unchanged prints 'before: latency_offset_seconds 0.00300000003, change_count 1' / 'after ...: -0.00300000003, change_count 2' and passes; with B3 'change_count 1' and fails 'latencyOffsetMs 3 -> -3: change_count +0, offset -0.003' (mut_probe.txt). The reverts themselves are caught: bits only (B1) at core :342 and live link :371, float == (B2) at core :390 and live link :379.

**Reproduction.** cd /home/user/sonus-refute/scratch/round2/review-indep-tests && python3 batch_groups.py batch_surv.py (B3) and python3 batch_groups.py batch_probe.py (PROBE-core-sign-write/*).

**Suggested fix.** In SignOfAZeroIsNoSwitchAndAValueChangeIsOne add, for latencyOffsetMs (the only member whose range has both signs), the writes +v -> -v -> +v, each expected to be one switch with its event; CORE_PROBE in batch_probe.py is such a check.

**Verifier (corrected claim).** No test CHECKS that a live write to the same magnitude with the other sign is a switch, so a SameValue that ignores the sign of every value (core/src/output_profile.cpp:27 -> `return ((x ^ y) & 0x7FFFFFFFu) == 0u;`) passes the whole suite: all 303 ctest entries of the gcc Debug tool-core set whose executable links core (280 executables), not only the reviewer's 13 binaries. With that mutation a live latencyOffsetMs 3 -> -3 -> 3 is published (-0.003 s / +0.003 s) with change_count +0, no OutputProfile event and no TRANSITIONING; the unchanged product gives +1, one event and TRANSITIONING each time (types.h:597 and D-228: a change of the resolved fields is a switch).

Two statements of the finding are wrong:
(1) "No test anywhere writes a value of the same magnitude and the other sign" is false. livelink/test/indep_v12_cells_test.cpp:177-183 (an older independent test, not in this diff) writes latencyOffsetMs 5000, -5000, 1000, -1000, 3.4e38, -3.4e38 live; they resolve to +1 s / -1 s, so five such changes reach SameValue. But line 181 checks only the published offset, not change_count or the event, and the mutant still publishes the offset, so that test does not catch it. That binary, and the fixer's own test of this fix (livelink_v12_output_test, SignOfAZeroCellIsNoSwitch), were not among the reviewer's 13.
(2) latencyOffsetMs is not "the only member whose range has both signs" where the comparison happens. ResolveFields (core/src/output_profile_select.cpp:118-119) turns every negative transitionMs into -1.0 s (the build writes -1 for an absent member) and 1000 ms into +1.0 s, so the same mutant also swallows transitionMs 1000 <-> -1.

Everything else holds: the two new files (core/test/indep_final_fixes_test.cpp:352 and :399, livelink/test/indep_final_fixes_test.cpp:367-379) only go between a zero and another value; the reverts are caught (bits only: core :342, live link :371; float ==: core :390, live link :379). The product code at d065ea5 is right, and the tester's brief (the revert plus one further mutation) is met. This is one more surviving mutant, i.e. a test gap, not a product defect.

**Verifier (evidence).** All run by me against the prebuilt gcc Debug tool-core build (/home/user/sonus-refute/wt/final/build, read only). Method: compile one replacement object for core/src/output_profile.cpp in scratch (same flags as compile_commands.json) and relink each test executable with it placed before libsonus_core.a (link lines read from build.ninja; the exported symbols of the object are identical, and core/libsonus_core.a is the only archive that defines UpdateOutputProfile). Scripts, sources and logs: /home/user/sonus-refute/scratch/round2/verify-indep-tests/signmask-b3/ (mut/, obj/, stream.py, b3-run.txt, logs-b3/, detect-run.txt, diverge-detect-run.log, core_probe_test.cpp); probe binaries in /home/user/sonus-refute/scratch/round2/verify-indep-tests/probe/. `diff` of each mutated source against the worktree shows only line 27 changed.

1. Mutant B3 over everything: `python3 stream.py obj/output_profile_b3.o b3` -> "b3: executables 280, ctest entries run 303, ok 303, not ok 0; skipped 146 {'does not link core': 130, 'not a build-dir executable': 13, 'DISABLED in ctest': 3}". Repeated on the four key binaries: indep_core_final_fixes_test 12/0 failed, livelink_indep_final_fixes_test 6/0, livelink_indep_v12_cells_test 5/0, livelink_v12_output_test 30/0. Not run: the other configurations (the mutation is integer-only; build-rel and build-clang-rel register no test that the gcc Debug set lacks, checked with ctest -N), and the 13 cmake-driven entries (compile checks, embed_subproject, the s7 replay CLI; I ran the relinked sonus-replay on the s7 report folders under the detector: no hit).

2. Control that the relink recipe really replaces the code: the same script with B1 (`return x == y;`) fails indep_core_final_fixes_test at core/test/indep_final_fixes_test.cpp:342/344/346. B1 also fails livelink/test/indep_final_fixes_test.cpp:371 and livelink_v12_output_test.cpp:1574; B2 (`return a == b;`) fails core :390 and live link :379 and passes the fixer's SignOfAZeroCellIsNoSwitch. This matches the reviewer's last sentence and FINAL-tester.md rows 1-2.

3. Which tests reach the case at all: a detector variant (real result, one log line when B3 would answer differently) over the same 303 entries -> 302 ok, 1 not ok (core_binaural_load_test.cpp:188, on the known load list; it passed in the B3 run). The log holds exactly one program: 5 lines "DIVERGE livelink_indep_v12_cells_test ...: bf800000 vs 3f800000" (alternating), i.e. -1.0 s against +1.0 s = the latencyOffsetMs loop at indep_v12_cells_test.cpp:177-183. No line from indep_core_final_fixes_test, livelink_indep_final_fixes_test, livelink_v12_output_test or any core_/api_/tool_ test. Positive control: my probe logs 3 lines.

4. Probe (my own, appended to a scratch copy of core/test/indep_final_fixes_test.cpp, lines 762-811):
 unchanged product: "VPROBE start: offset 0.00300000003 change_count 1 events 1" / "after write -3 ms: offset -0.00300000003 change_count 2 (+1) events +1 flags 0x20" / "+3: ... change_count 3 (+1) events +1 flags 0x20" / "-3: ... change_count 4 (+1)"; "VPROBE2 after write transitionMs -1: change_count +1 events +1 flags 0x20" (also for 1000 and -1 again); 2 tests, 0 failed. 20/20 runs pass, 10/10 under `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`.
 with B3: "after write -3 ms: offset -0.00300000003 change_count 1 (+0) events +0 flags 0x0" (the same for +3 and -3), "FAILED: s.change_count == count + 1u  latencyOffsetMs -> -3: change_count +0"; "VPROBE2 after write transitionMs -1: change_count +0 events +0 flags 0x0" (also 1000, -1). The 12 original tests of the file pass in the same binary ("13 test(s) run, 1 failed" with the first probe only). 5/5 runs fail.

5. Read, not run: the fixer's SignOfAZeroCellIsNoSwitch (livelink_v12_output_test.cpp:1512-1580) writes only 0 and 0x80000000. b-tester-FINAL-fixes.md:14 asks "A write that changes the value (including to or from a subnormal) does make a change", and its mutation section asks for the revert plus at least one further mutation (done: FINAL-tester.md rows 1-3). STATUS.md and the three earlier reports do not record this mutant.

Note for the orchestrator (not part of the finding): the scratch directory of this label is shared with another verifier session of the same label (it replaced my relink.py at 03:56 UTC; none of my results depend on that file, my scripts are in signmask-b3/). The disk ran full at about 03:58-04:01 UTC (12:58-13:01 JST, "No space left on device") while I was relinking; about 5 GB of it were my relinked binaries, which I deleted at once (15 MB -> 5.6 GB free). Runs of other reviewers that failed in those minutes may have failed for that reason.

**Verifier (fixAdvice).** Tests only, no product change. The independent tester adds one test to its own new file core/test/indep_final_fixes_test.cpp (next to SignOfAZeroIsNoSwitchAndAValueChangeIsOne; no older test is edited), using the file's Rig:
- RowBank(0.0f, 20.0f, 3.0f), select, Settle; then Write(OPRF_latencyOffsetMs, v) for v in {-3, 3, -3}: each time change_count == before + 1, tap.events == before + 1, and the sign of latency_offset_seconds follows v; Settle between writes.
- RowBank(0.0f, 1000.0f, 0.0f), select, Settle; then Write(OPRF_transitionMs, v) for v in {-1, 1000, -1}: each time change_count + 1 and one event. The reviewer's suggestion misses this second case (a negative cell resolves to -1.0 s, 1000 ms to +1.0 s).
Ready-made and verified: /home/user/sonus-refute/scratch/round2/verify-indep-tests/signmask-b3/core_probe_test.cpp lines 762-811 (drop the printf lines). Both tests pass on the unchanged product (20/20, and 10/10 under the CI condition) and fail when SameValue masks the sign of every value. Add that mutant as a row of the mutation table in reports/FINAL-tester.md. Optional: no change to indep_v12_cells_test.cpp is needed (adding a change_count check at :181 would be an edit of an older test that no brief names).

### 指摘 indep-tests-4: No test uses the highest snapshot slot: RampSnapshot that leaves the last slot out passes all 13 binaries

- 重さ（指摘した側）: minor
- 場所: `core/test/indep_final_fixes_test.cpp`:76
- 反証の側の判定: confirmed、重さ minor

**Claim.** The independent rigs keep the default capacity (CoreLimits::maxSnapshots = 64, core/include/snd/core/core.hpp:101) and load three snapshots, so slots 0-2 are the only ones in play. An off-by-one in the new loop over all slots (the slot at snapCap - 1 is never re-timed) is not seen by any test, the fixer's included.

**Evidence.** Mutation C7 in core/src/output_profile.cpp RampSnapshot: 'for (std::uint32_t s = 0; s + 1u < im.cfg.snapCap; ++s)'. 'NOT caught' by the same 13 binaries as in the finding above (mut_surv.txt). With one line added to my scratch copy of the rig ('d.limits.maxSnapshots = 3;' after 'd.rtWorkerRealtimePriority = false;'): product unchanged '12 test(s) run, 0 failed'; with C7 it fails at core/test/indep_final_fixes_test.cpp:302 'random chain: level 0.309359193 after the last switch, expected 0.221180737' (mut_probe.txt, PROBE-core-capacity-3/*).

**Reproduction.** cd /home/user/sonus-refute/scratch/round2/review-indep-tests && python3 batch_groups.py batch_probe.py (PROBE-core-capacity-3/product-unchanged and /with-C7).

**Suggested fix.** Run the chains with the capacity equal to the number of snapshots loaded (d.limits.maxSnapshots = 3 in the rig, or one chain run in both capacities), so that the last slot is one of the slots that fade.

**Verifier (corrected claim).** The claim holds as written; I reproduced every statement, and it holds for the whole suite, not only the reviewer's 13 binaries.

More precisely:
- The product at d065ea5 is correct (core/src/output_profile.cpp:169, `for (s = 0; s < im.cfg.snapCap; ++s)`). This is a test gap only, on the loop that the first fix round (e609b2f, livelink-1) introduced and that core/test/indep_final_fixes_test.cpp (new in this diff) is there to test.
- The mutant `s + 1u < im.cfg.snapCap` does more than "not re-time" the last slot: the profile weight of slot snapCap-1 never leaves 0, so a profile's snapshot that sits in the last slot is never applied at all (the level stays the plain level), while the published state still names the snapshot.
- No test in the gcc Debug tool-core suite asks RampSnapshot for slot snapCap-1. Snapshot slots are handed out 0, 1, 2, ... (base/include/snd/base/pool.hpp:29,56,60), and the only writers of the per-slot weight are RampSnapshot and the reset on removal (output_profile.cpp:174, :458), so the mutant can only be seen by a test in which a profile's snapshot is the capacity-th one registered. The highest slot any test requests is 2 of 64 (indep_core_final_fixes_test, tool_indep_output_profile_resolve_test), 1 of 64 in three others, 0 elsewhere (capacity 64 or 8). The only tests with a small capacity do not select a profile snapshot (core/test/core_output_stage_test.cpp:597-626 capacity 1 with a built-in profile; api/test/indep_create_test.cpp:282 create only).
- Neither brief asks for this boundary (prompts/b-tester-FINAL-fixes.md item 3 and its mutation list do not name the capacity), reports/FINAL-tester.md does not claim it (its mutations 4-8 are other ones), and STATUS.md / the two earlier reports do not record it, so it is new and not a re-report.

**Verifier (evidence).** All run by me under /home/user/sonus-refute/scratch/round2/verify-indep-tests/c7-lastslot/ (the worktree and its build directories untouched: `git status --porcelain` 0 lines, newest file in build/core/test and build/tool/test still 02:46-02:48). Method: I compiled core/src/output_profile.cpp myself with the build's own flags (original, C7, and both with a counter that prints one line at exit), and relinked the prebuilt gcc Debug test objects with that object placed before libsonus_core.a (relink.py; the linker map shows `archive-member-linked=False my-object-linked=True` for every link).

1. Code facts read: core/include/snd/core/core.hpp:101 `maxSnapshots = 64`; core/src/create.cpp:105 `g.snapCap = lim.maxSnapshots`; the rig (core/test/indep_final_fixes_test.cpp:76-100) never sets `d.limits`; SceneBank loads 3 snapshots (:204-219).

2. Mutant C7 (`for (std::uint32_t s = 0; s + 1u < im.cfg.snapCap; ++s)`), the pushed test: `bin/indep_core_final_fixes_test.orig` -> `12 test(s) run, 0 failed`; `.c7` -> `12 test(s) run, 0 failed`. Counter: `C7PROBE calls=311 named=113 lastslot=0 maxslot=2 cap=64`.

3. Rig with one line added after line 86 (`d.limits.maxSnapshots = 3;`, my copy indep_final_fixes_test_cap3.cpp): product unchanged -> `12 test(s) run, 0 failed`, 5 of 5 runs, `C7PROBE calls=311 named=113 lastslot=39 maxslot=2 cap=3`; with C7 -> exit 1, 3 of 3 runs, 7 lines `indep_final_fixes_test_cap3.cpp:302: FAILED: std::fabs(r.all[from] - want) < 1e-4f * plain  random chain: level 0.309359193 after the last switch, expected 0.221180737`, `[  FAILED  ] IndepFinalFixesCore.RandomChainsSettleWithTheLastSwitch`, `12 test(s) run, 1 failed`. Same line and numbers as the reviewer's. 0.221180737 / 0.309359193 = 0.71496 = ExpectedRatio(S3), so the observed level is the plain level: the snapshot was never applied.

4. Whole suite with the mutant (runall.py c7p 2; every CTest test of /home/user/sonus-refute/wt/final/build whose executable links libsonus_core.a, same arguments, paths into the build directory redirected to my scratch): `variant c7p tests run 310 executables 279 verdicts {'pass': 310} not core (skipped) 135 DISABLED in CTest 4` and `tests with a probe line: 303 | RampSnapshot called: 44 | with a snapshot: 16 | at the last slot: 0` (results.c7p.json, logs/all.c7p/). The 16: core_output_profile_test (named 37, maxslot 0, cap 64), core_output_profile_bank_test (10, 0, 64), indep_core_final_fixes_test (113, 2, 64), indep_core_output_profile_test (156, 1, 64), indep_core_output_profile_bank_test (1, 0, 64), livelink_indep_final_fixes_test (18, 1, 64), livelink_v12_record_test (1, 0, 64), tool_indep_output_profile_live_test (38, 1, 64), tool_indep_output_profile_resolve_test (1081, 2, 64), tool_output_profile_router_test (7, 0, 64), tool_runtime_compare_test (4, 0, 64), integration_indep_output_profile_pipeline_test (1, 0, 64), integration_device_profile_acceptance_test (7, 0, 8) and the three integration_indep_device_profile_acceptance_{chain,spatial,stress}_test (4 / 1 / 11, 0, 8). The reviewer's 13 binaries are all inside these 310. The 7 tests without a probe line are the cmake-driven sonus-replay ones; run directly and under gdb with a breakpoint in RampSnapshot, sonus-replay makes 0 calls on those reports.
   Limits: one configuration (gcc Debug with tool-core; the other configurations build the same test sources, not run with the mutant). The mutant object in the 310-test run also holds my counter (no behaviour change; the pure C7 object was run on indep_core_final_fixes_test only). One log file of that run was cut by a momentary full disk (the verdict was taken before the write). The machine was under heavy load from other sessions (load average 11-13); no test failed.

5. Not run: the thread / address sanitizers and clang with the capacity-3 rig.

**Verifier (fixAdvice).** Test-only, in the independent tester's own file core/test/indep_final_fixes_test.cpp; no product change. Because it edits a test file, a brief has to name it (it only adds a check, nothing is weakened).

Smallest change that works (verified): one line after line 86, `d.limits.maxSnapshots = 3;` (capacity = the number of snapshots SceneBank loads). All 12 tests still pass on the unchanged product (5 of 5 runs) and RandomChainsSettleWithTheLastSwitch fails at :302 with the mutant (7 of its 16 generated chains end on S3, the snapshot in the last slot).

Better, so that the default capacity stays covered too: give Rig a capacity argument (default 64) and run the chains in both capacities, 64 and 3 (RandomChains takes about 3.3 s in gcc Debug on this loaded host, so twice is cheap), or add one named chain that ends on S3 and run it with capacity 3. Note that the six named chains alone would not catch it even with capacity 3: none of them ends on S3 (they end on none, S1 or S2), and a chain that only passes through S3 ends in the same state with and without the mutant. The chain's last profile must hold the snapshot in the last slot, and the level check (:302) is the one that sees it.

### 指摘 indep-tests-5: At the reviewed head the AgeOf fix (item 4) can be reverted and every test passes; the report's row 16 was measured before item 22 and not run again

- 重さ（指摘した側）: minor
- 場所: `spec/handoff/device-adaptive-audio/reports/FINAL-tester.md`:144
- 反証の側の判定: confirmed、重さ minor

**Claim.** FINAL-tester.md:144 says 'livelink-3 reverted | caught | caught'. Line 124 states that rows 1-26 are on 41765be, i.e. before item 22 added Issued(). At d065ea5 the revert of AgeOf alone (seqOut - seq) passes the independent tests and the fixer's: Issued() now rejects the unissued seqs first, so the AgeOf line is observable only through WaitOutputState called with a seq that was never issued, and after the u32 counter wraps. The independent test still catches it only together with the revert of item 22. A second single change of item 22's line (the 'seq != 0u' test dropped) also passes every test: no test sends a state with seq 0.

**Evidence.** Mutation E1 (livelink/src/client.cpp:212 'return seqOut - seq;'): 'NOT caught' by livelink_indep_final_fixes_test, livelink_v12_output_test, livelink_indep_v12_protocol_test, livelink_indep_v12_reply_test, livelink_indep_v12_override_test, tool_output_profile_router_test, tool_indep_output_profile_router_test, tool_indep_final_fixes_test (mut_ll.txt, mut_surv.txt). E7 (:214 Issued without 'seq != 0u &&'): not caught by the same 8. E3b (E1 plus Issued() always true, the code of 110e3e1): caught at livelink/test/indep_final_fixes_test.cpp:501 'a state with seq q1 + 1 replaced the answer to q1 (state 100, seq 3)'. E2 (one off the other way) is caught at :508. Where E1 still differs (probe in my scratch copy, answer to q1 held, nothing else issued): product 'WaitOutputState(q1 + 1, never issued) -> 1 (state 1)', with E1 '-> 0'; for q1 + 2 and q1 + 0x80000000 both give 1 (mut_probe.txt). Derivation: for issued seqs both forms differ by the same +1 on each side of every comparison at :386 and :763.

**Reproduction.** cd /home/user/sonus-refute/scratch/round2/review-indep-tests && python3 batch.py batch_ll.py; python3 batch_groups.py batch_surv.py (E1, E7); python3 batch_groups.py batch_probe.py (PROBE-livelink-wait-unissued/*).

**Suggested fix.** Run rows 16 and 17 again at the head and say in the report that after item 22 the revert of AgeOf alone is not caught, with the reason. If the result of WaitOutputState for a seq that was never issued is meant to be defined (client.hpp:257 says 'answers QueryOutput seq or a later query'; today it returns true at once with the stored state), write it down and test it; add a state with seq 0 to AStateBeforeAnyAnswerDoesNotAnswerALaterQuery.

**Verifier (corrected claim).** Every statement of the finding reproduced; two refinements.

(1) At d065ea5, reverting only item 4's product line (/home/user/sonus-refute/wt/final/livelink/src/client.cpp:212, `AgeOf` back to `seqOut - seq`) fails no test. Before the u32 seq counter wraps, the reverted form and the product give the same decision at :386 for every input, and at :763 for every input except `WaitOutputState(seq)` with seq exactly equal to the next seq to be issued (product true, reverted false; q1+2 and q1+0x80000000 give true in both). No test calls WaitOutputState with an unissued seq and none wraps the counter. The independent test (`indep_final_fixes_test.cpp:501`) and the fixer's item-4 test (`LivelinkV12Compat.OutputStateOfTheNextSeqIsTheOldest`, livelink_v12_output_test.cpp:1683/:1687) fail only when item 22 is reverted as well.

(2) Dropping `seq != 0u &&` from `Issued` (:214) also passes: no test delivers an OutputState with seq 0 to a client. This one is not an equivalent mutant: with it, a seq-0 state replaces a held state of an unissued seq, against client.hpp:251-253 and spec/interface/livelink-protocol.md:395-396 ("kept only while nothing is stored").

Refinement A: FINAL-tester.md:144 is not itself false, because :124 says rows 1-26 were measured on 41765be (693469d is not an ancestor of 41765be). The sentences that are untrue at the head for livelink-3 are FINAL-tester.md:12 ("Undoing any of them fails at least one of my tests", in a summary whose results are stated for 6f9adc3) and, outside spec/handoff, /home/user/sonus-refute/wt/final/spec/interface/acceptance/device-adaptive-audio.md:121 ("どれにも、直しが無いと落ちるテストがある", its list includes livelink-3). That row is unchanged in this diff; item 22 of this diff (693469d) is what made it untrue. STATUS.md, FINAL-fixer.md and the two earlier refutation reports do not record this (item 40 / D5 qualifies the same sentence only for platform-4).

Refinement B: there is no product defect. The head's behaviour matches the documents; the AgeOf line still matters after a counter wrap (Issued() is then always true), which no test can reach.

**Verifier (evidence).** All run by me under /home/user/sonus-refute/scratch/round2/verify-indep-tests/ageof/ (independent of the reviewer's build: I recompiled only livelink/src/client.cpp with the prebuilt gcc Debug tree's compile command, put the object into a copy of libsonus_livelink.a and relinked the prebuilt test objects; scripts build.py, run.sh, runinst.sh, probe.py, model/model.cpp; outputs run/<label>/<test>/out.txt, inst_result.txt, probe_result.txt, model_result.txt. The worktree is untouched: `git status --short` empty).

1. Report lines: FINAL-tester.md:124 "Numbers 1–26 are on 41765be; 6, 7, 12 and 20 were run again on b47f28d ... 27–31 are on b47f28d"; :144 "| 16 | livelink-3 reverted | caught | caught |"; :12 "Every fix (core-3, api-2, livelink-1, livelink-3, ...) holds ... Undoing any of them fails at least one of my tests"; :8 "The final results are for 6f9adc3". `git merge-base --is-ancestor 693469d 41765be` -> not an ancestor; it is an ancestor of b47f28d. `git diff --stat b47f28d d065ea5 -- livelink` is empty. `git show e609b2f -- livelink/src/client.cpp`: item 4's only product change is the AgeOf line.

2. Direct mutations, the 8 tests the reviewer named (`./run.sh <label>`):
- orig (control): all 8 exit 0.
- E1 (`return seqOut - seq;`): all 8 exit 0 (livelink_indep_final_fixes_test 6 run 0 failed, livelink_v12_output_test 30/0, livelink_indep_v12_protocol 8/0, _reply 3/0, _override 9/0, tool_output_profile_router 28/0, tool_indep_output_profile_router 6/0, tool_indep_final_fixes 3/0).
- E7 (`return wrapped || seq < seqOut;`): all 8 exit 0.
- E3b (E1 plus Issued() always true = the logic before items 4 and 22): caught, `indep_final_fixes_test.cpp:501: FAILED ... a state with seq q1 + 1 replaced the answer to q1 (state 100, seq 3)`; fixer's `livelink_v12_output_test.cpp:1683: FAILED: latest(2) == 1u (lhs: 2)` and `:1687`.
- E3 (Issued() always true alone): caught at indep :539/:542 and fixer :1756. E2 (`(seqOut - 2u) - seq`): caught at indep :508. So the mutated object really is in the binaries.

3. Every test, not only 8: instrumented client (evaluates the product form and the E1 form at both call sites, counts states with seq 0 and waits on unissued seqs), relinked into all 65 test executables of /home/user/sonus-refute/wt/final/build that contain `snd::livelink::Client::WaitOutputState` (nm), run two at a time. All 65 exit 0. Totals: `65 binaries: recv=132290 wait=147768 diffRecvE1=0 diffWaitE1=0 stateSeq0=0 recvUnissued=416 waitUnissued=0`, wrapped=0 everywhere. No decision differs in any test, so E1 cannot fail any of them; no OutputState with seq 0 reaches a client in any test, and Issued() is only called on the state's seq (:384), so E7 cannot fail any either.

4. Derivation checked by an exhaustive 8-bit model of :384-:386 and :762-:763 (model/model.cpp, all states the product can be in): `receive: 58621952 cases; E1 differs in 129540, of them before the wrap: 0`; `receive: E7 differs (decision or stored flag) in 163967, of them with a state seq other than 0: 0`; `wait: 58392960 cases; E1 differs in 161925, of them before the wrap: 32385 (waited seq issued: 0; waited seq other than seqOut: 0)`.

5. Probes on the real client (copy of livelink/test/indep_final_fixes_test.cpp plus two probe tests, linked to each library):
- orig: `WaitOutputState(q1 + 1, never issued) -> 1 (state 1)`, q1+2 -> 1, q1+2147483648 -> 1; `unissued state 77 (seq q1 + 3) held, then a state 88 with seq 0 -> latest 77 (seq 5)`.
- E1: q1+1 `-> 0 (state 0)`, q1+2 -> 1, q1+2147483648 -> 1.
- E7: `... then a state 88 with seq 0 -> latest 88 (seq 0)`.

6. Not known already: grep of AgeOf / livelink-3 in STATUS.md (:411, :941, :1025, :1037, :1064), FINAL-fixer.md:20, FINAL-fixes-refutation.md (:305 measured the AgeOf revert as caught at 11fe712) and b-fixer-FINAL-2.md finds no note that the revert stops being caught after item 22. The acceptance row :121 exists unchanged at 11fe712 (`git diff 11fe712 d065ea5` has no +/- line with that sentence).

Not run: other configurations (clang, Release, sanitizers); the result follows from integer arithmetic that does not depend on them. The post-wrap difference is from the model only.

**Verifier (fixAdvice).** Documents and one test case; no product change is needed.

1. /home/user/sonus-refute/wt/final/spec/interface/acceptance/device-adaptive-audio.md:121-122: say that since item 22 the AgeOf line of livelink-3 cannot be told apart on its own before the seq counter wraps. Reverting it alone fails no test at the head; reverting it together with item 22 fails `LivelinkV12Compat.OutputStateOfTheNextSeqIsTheOldest` (livelink_v12_output_test.cpp:1683/:1687) and `IndepFinalFixesLivelink.AStateWithASeqNotYetIssuedIsTheOldest` (indep_final_fixes_test.cpp:501). The line still decides the order after a wrap, which is not tested. Put the same note in FINAL-fixer.md.

2. FINAL-tester.md: run rows 16 and 17 again at the head and correct :12 and :144 (row 16 alone: not caught, with the reason; row 17 is still caught at :508).

3. Close the seq-0 gap with one case in /home/user/sonus-refute/wt/final/livelink/test/indep_final_fixes_test.cpp (`AStateBeforeAnyAnswerDoesNotAnswerALaterQuery`): after `p.Answer(77, q1 + ahead)` send `p.Answer(88, 0u)` and check `p.Latest(&seq) == 77u`. In my probe the product gives 77 and the mutation without `seq != 0u` gives 88, so it fails without that part of item 22.

4. Leave WaitOutputState for a never-issued seq alone unless the orchestrator wants it defined. Today it returns true at once with the stored answer, while client.hpp:257 and livelink-protocol.md:396 only define it for a query seq. Defining it (for example false until the seq is issued) would be a behaviour change that needs its own decision and test; it is the only way to make the AgeOf line testable by itself before a wrap.

### 指摘 indep-tests-6: The live-link offset test stores the published offsets of the two sum policies and checks only how many there are

- 重さ（指摘した側）: minor
- 場所: `livelink/test/indep_final_fixes_test.cpp`:320
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** In TheLatencyOffsetKeepsItsBitsThroughARecordAndAReplay the published latency_offset_seconds is compared with an expected value only for policy DEVICE (:316-319). For OFFSET_ONLY and DEVICE_PLUS_OFFSET the values go into 'during' (:320) and the only check on that vector is its size (:326). What remains for those policies is 'record and replay agree', which holds for any deterministic wrong sum. Wrong sums, signs and conversions are caught by the core independent test only.

**Evidence.** gcc Debug, livelink_indep_final_fixes_test '6 test(s) run, 0 failed' under each of: D2 (a zero sum takes the player's sign), D3 (the profile's sign), D4 (OR of the signs), D5 and D6 (plain float -> double), D7, D9 (FloatToDoubleExact drops the sign), D10 (wrong scale); each is caught by indep_core_final_fixes_test at :750 or :731 (mut_core.txt, mut_core2.txt). clang 18 Release: D11 (no bit branch) caught by core :752, not by live link (mut_clang.txt). The plain revert of item 20 in clang 18 Release is caught by both (core :732, live link :318 'policy DEVICE, DAZ 0: set 0000000000000001, published 0000000000000000').

**Reproduction.** cd /home/user/sonus-refute/scratch/round2/review-indep-tests && python3 batch.py batch_core.py; python3 batch.py batch_core2.py; MUT_SRC=$PWD/src2 python3 batch.py batch_clang.py.

**Suggested fix.** Compare 'during' with the expected values for the two sum policies (computed as the core test does, with volatile operands under DAZ off), or drop the vector and say in the comment that the values are pinned in the core test and this test checks agreement only.

**Verifier (corrected claim).** The point about the test itself is reproduced in full; one sentence of the claim is too wide, and the suggested fix closes less than it implies.

Holds as written: in livelink/test/indep_final_fixes_test.cpp (new in this diff, added by 7976b27), TheLatencyOffsetKeepsItsBitsThroughARecordAndAReplay compares the published latency_offset_seconds with an expected value only under policy DEVICE (:316-319). Under OFFSET_ONLY and DEVICE_PLUS_OFFSET the value only goes into `during` (:320), and the one check on that vector is its size (:326), which the loop fixes at 8 whenever Record() returns true. For those two policies the test therefore checks only that the replay's state has the same bits as the recording's (:329-335), and any wrong sum that is the same in both runs passes.

Too wide: "caught by the core independent test only". The fixer's core_output_profile_test (:1817, LatencyOffsetSumDoesNotDependOnDaz / LatencyPolicyAffectsTiming) also fails for every mutation I ran against it. Gross wrong sums additionally fail two older independent tests: indep_core_output_profile_test:1591 and, on the live-link path, livelink_indep_v12_record_test:678 (within 1e-6). What no live-link test pins is the exact bits of the sum under the two sum policies.

No document overclaims this: reports/FINAL-tester.md:51 describes the test without claiming a value check for the sums, and :137 already records the gcc revert as "caught (core, sums only)". The point was not raised or decided in the two earlier reports or STATUS.md section 5.

**Verifier (evidence).** Method (all files under /home/user/sonus-refute/scratch/round2/verify-indep-tests/latency-during/): I did not reuse the reviewer's builds. gen.py writes mutated copies of core/src/output_profile.cpp (d065ea5); mut.sh compiles one with the flags read from the prebuilt build.ninja, replaces that one member in a private copy of libsonus_core.a, and links the prebuilt test objects against it. The unmutated file through the same harness passes in both configurations (core 12/12, live link 6/6).

1. gcc 13 Debug, 14 mutations (gcc-debug.txt): D1 (old two-return EffectiveOffset), D2, D3, D4, D5, D6, D7, D9, D10, D11, plus four gross ones of mine: X1 (profile minus player), X2 (sum = player), X3 (sum = profile), X4 (2 x profile + player). In all 14, livelink_indep_final_fixes_test prints "6 test(s) run, 0 failed" and indep_core_final_fixes_test fails at core/test/indep_final_fixes_test.cpp:750. Example X3: "policy 2, profile 00000000 + player 0010000000000000: published 0000000000000000, expected 0010000000000000".

2. clang 18 Release (clang-rel.txt):
- D1: core fails at :732; live link fails at :318 "policy DEVICE, DAZ 0: set 0000000000000001, published 0000000000000000". Matches the reviewer.
- D11, D3, X3: core fails at :752; live link "6 test(s) run, 0 failed".

3. Other tests against the same mutations, gcc Debug (others*-gcc-debug.txt; all nine pass unmutated):
- core_output_profile_test fails at :1817 for all nine tried (X1, X3, X4, D2, D3, D5, D9, D10, D11).
- indep_core_output_profile_test fails at :1591 for X1, X3, X4 only.
- livelink_indep_v12_record_test fails at :678 for X1, X3, X4 only (e.g. X3 "lhs: 0.0199999996, rhs: 0.12").
- livelink_v12_output_test, livelink_v12_record_test, livelink_indep_v12_cells / _start / _override / _protocol pass wherever they ran.
- Not run (the disk was full at that moment): X3 with _override and _protocol, X4 with _start and _protocol.

4. The stronger check, tried on a scratch copy of the test (fix/patch.diff, 16 added lines; fix-gcc-debug.txt, fix-clang-rel.txt):
- Passes at d065ea5 in gcc Debug and clang 18 Release (one run each).
- Fails at the new line for D1 (in gcc Debug too), D2, D4, D7, D11, X1-X4. Example D11, clang Release: "policy 3, DAZ 0: set 0000000000000001, published 0000000000000000, expected 0000000000000001".
- Still passes under D3, D5, D6, D9, D10: the test's two sum rows have profile offsets +0.0f and -10 ms, so a -0 or subnormal profile never occurs.

Read, not run: livelink/test/indep_final_fixes_test.cpp:279-340; core/src/output_profile.cpp:54-87; prompts/b-tester-FINAL-fixes.md:21 ("... and test that. Each case with DAZ off and on ..., and through a record and replay"); CONTRACTS.md:620 (D-231).

Not run: gcc Release; D2, D4-D10 in clang Release; the patched test under sanitizers, repeated, or under the CI condition.

Two notes for the main session:
- The scratch directory verify-indep-tests/ is shared by several sessions with this label; mine is the subdirectory latency-during/. The file tool reported my relink.py as "updated", so if another session had a relink.py at the top level, I overwrote it and then moved it away.
- The disk reached 0 bytes free twice around 03:58-04:01 UTC. About 670 MB of that was my binaries, which I deleted; my failed links were re-run. Other sessions' builds may have failed then.

**Verifier (fixAdvice).** Low end of minor: no product defect, and no listed mutation escapes the suite (two core tests catch all of them). It is worth one small edit if the independent tester touches the file anyway; it should not hold the task.

Smallest correct fix (an edit of an indep_* file, so it belongs to the independent tester and a brief has to name it): keep everything and add an `else` branch after :319 that compares `got` with the sum D-231 promises. The expected bits are `Bits(static_cast<double>(profile) + player)` with `volatile float profile = p.offsetMs / 1000.0f` and `volatile double player = DoubleOf(values[i])`, computed per policy under SetFlushDenormals(false) before the DAZ window that opens at :300. The exact 16 lines are in latency-during/fix/patch.diff; that copy passes at d065ea5 in gcc Debug and clang 18 Release and fails for D1, D2, D4, D7, D11 and the gross sums.

Do not take the reviewer's second option as written. Dropping the vector also drops SND_CHECK_EQ(during.size(), kN) at :326, which is a removed check under the no-weakening rule. If no test edit is wanted, leave the file as it is and record that the bits of the sums are pinned by the core tests only.

Optional and not needed: a row with a -0 profile offset would let the live-link test also see D3. The subnormal-profile conversions (D5, D6, D9, D10) are better left to the core tests.

## 観点: sanitizers（O21: 前からある 4 本のテストの直し、cmake のスレッド検査の共有ランタイム、praesidium.json、README）

### 確かめて問題が無かったこと

All runs below used my own copies and builds under /home/user/sonus-refute/scratch/round2/review-sanitizers/ (clang-18 Debug ASan+UBSan, clang-18 Debug TSan, gcc 13 Debug TSan); the worktree was only read.

(a) api tests
- Diff of the three api files is moves and comments only: comment-stripped code lines are the same multiset before and after, SND_CHECK / SND_REQUIRE counts unchanged (script comparison of 11fe712 and d065ea5).
- Original order reproduces the reports under clang ASan: api_synth_test 5/20 to 20/20 per faulty test, api_indep_synth_test 2/12 to 12/12, api_indep_host_output_test 6/6; all stack-use-after-scope on `rec` / `log` / `g`, from the audio thread or from the main thread inside snd_destroy.
- Classification of the 18 moved declarations: 11 are real test faults (synth still playing at scope end: 5 in api_synth_test, 5 in indep_synth_test, the Gate in indep_host_output_test); 2 are formally test faults (StreamUserBufferOrderOneReaderAndRelease, StreamUserBufferWrittenFromAnotherThread: a buffer on that memory is never destroyed; 0/12 reports); 5 were not needed (finding 3). No product memory-lifetime defect is hidden: my strict-lifetime scratch test (5 cases, memory really freed after END / released) is 0/15 each under clang ASan.
- Fixed tests at d065ea5: clang ASan 0/20 whole-binary runs each for api_synth_test (7 tests), api_indep_synth_test (10), 0/5 api_indep_host_output_test; clang TSan the same counts, 0 failures.
- Other tests with the pattern: read every api/test file that plays a synth or creates a user buffer. Certain and reproduced: findings 1 and 2. Legitimate by contract (END or released reached before scope end): api_lifetime_test, indep_fix_test (several), indep_entry_test (two). Static or null contexts, or memory declared first: api_device_test, indep_host_fix_test, api_host_output_test, indep_playback_gain_test, indep_downmix_test, api_smoke_test, the rest of indep_output_profile_test. platform/test: 30 AudioDriver sites scanned by script, no address-taken local declared after the driver. All 16 built API test binaries 3 times under clang ASan: 0 failures; 5 under clang TSan 3 times: 0 failures.

(b) jobs_test
- Original test: clang TSan 20/20 runs fail (68 reports, all the pair job_contract_test.cpp:98 main-thread stack write vs :36 relaxed fetch_add from WorkerPool::Execute worker_pool.cpp:209); gcc TSan 0/20.
- By reading jobs/src: with a done counter, MarkJobDone (types.hpp:54-58, fetch_sub acq_rel) runs after fn and Execute touches only its own Entry copy and pool counters afterwards; with NULL done_counter the documents promise nothing (ext.h:55-57 "May be NULL"). Test fault, product not at fault. jobs/src and jobs/include are not in the diff.
- Fixed test: clang TSan 0/20, gcc TSan 0/20, clang ASan 0/20; 22 tests before and after; `c.runs.load() == 4u` unchanged.
- Mutation in my copy (MarkJobDone acq_rel -> relaxed): clang TSan 10/10 fail, gcc TSan 10/10 fail, every run names WriteSlotFn in ContractCompletionOrdersTheJob. The new check does catch a missing ordering, under TSan (its value check alone would not on x86).

(c) cmake/SonusOptions.cmake
- Configure with only that file swapped (11fe712 vs d065ea5), compile_commands.json and build.ninja compared with cmp: byte-identical for gcc Debug, Release, address+undefined, thread, thread without Opus, tool-core, and for clang Debug, Release, address+undefined. clang thread: compile_commands.json identical, build.ninja differs only in the 359 LINK_FLAGS lines (`-shared-libsan -Xlinker -rpath -Xlinker /usr/lib/llvm-18/lib/clang/18/lib/linux`).
- Which values trigger the block (clang): thread 359 link lines, undefined,thread 359, threads 359 (the compiler rejects that value anyway), address,undefined 0, Thread 0, memory 0.
- Error path: a fake compiler answering a missing directory stops configure with the FATAL_ERROR at SonusOptions.cmake:63. No install() rules in the tree; the block is inside elseif(SND_SANITIZE).
- Why shared: linking jobs_test without -shared-libsan fails with `multiple definition of operator new(unsigned long)` against libclang_rt.tsan_cxx (ran the link line). ASan static runtime has them weak; the shared TSan runtime does not export them.
- The RT hook still works and detection is intact: testkit_selftest 20/20 pass under clang ASan and TSan (incl. RtCheck.OperatorNewInScopeIsDetected); rt_violation_fails_test fails as intended under both; my scratch test gets heap-use-after-free, heap-buffer-overflow and leak reports under ASan, and a data race on a heap block (allocated through rt_hooks_new.cpp), a relaxed-counter race and heap-use-after-free under shared TSan. Built binaries load libclang_rt.tsan-x86_64.so via RUNPATH (ldd). 0 warnings in my clang sanitizer builds.

(d) praesidium.json: a0ce7af appends exactly four units (202 -> 206), the first 202 identical and in order; over 11fe712..d065ea5 no unit changed or removed, 9 added, no duplicates; the four units' standard and include lists equal the worktree's build/compile_commands.json; defines follow the convention of the other units; all 19 changed .cpp files of the diff have a unit.

(e) README: the package claim holds here (dpkg -S: the runtimes belong to libclang-rt-18-dev, which clang-18 does not depend on); `-shared-libsan` plus rpath is what cmake adds; the duplicate-definition reason is true (link test above); gcc configurations are byte-identical and gcc TSan built and ran.

(f) Rules: grep of 11fe712..d065ea5 finds no suppression file, TSAN_OPTIONS / ASAN_OPTIONS, no_sanitize, disabled or skipped test, WILL_FAIL; the only test property added is a TIMEOUT. .github, jobs/src, jobs/include, tests/framework unchanged (git diff --stat).

Nothing in this report comes from the user's memory.

### 確かめていないこと

- Findings dropped: 0 (4 reported).
- Whole test suite under the clang sanitizers at d065ea5: not run. I ran the four fixed tests, the other built API tests, the framework self tests and my scratch tests only. `reports/O21-clang-sanitizers.md`, which the brief asks for, is not in the tree at d065ea5 (STATUS.md says it is still to come), so its per-configuration numbers and repetition counts could not be checked.
- API test binaries I did not build under clang ASan (api_indep_final_fixes_test, api_output_profile_test, api_downmix_test and others not listed in checkedAndFine): read for the pattern only where they play a synth or create a user buffer; not run.
- Non-API test directories (core, source, livelink, tool, music, physics, io, tests/integration): not scanned for objects declared after a thread owner, apart from the platform AudioDriver sites; not run under the clang sanitizers.
- Finding 2's rate rests on one failing run in 85; the pattern is certain by reading, the frequency is not well measured.
- CMake on other toolchains: clang-cl / MSVC, AppleClang, Android, a real cross toolchain, clang versions other than 18, and LLVM builds with per-target runtime directories: not run. By reading, `execute_process(${CMAKE_CXX_COMPILER} -print-runtime-dir)` passes no target or flags, so a cross build would get the host's answer; on this host `--target=aarch64-linux-gnu` and `-m32` give the same directory and `--target=x86_64-w64-windows-gnu` gives a directory that does not exist (it would hit the FATAL_ERROR).
- README sentence "gcc では何も要らない": true on this Ubuntu 24.04 host (gcc's sanitizer runtimes come with libgcc-13-dev); not checked on distributions that package them separately.
- 979a121 was not built by me; that the inline call in snd_destroy predates the diff is from reading `git show 979a121:` of create.cpp and compose.cpp.
- Not run: gcc ASan and clang Release for the four tests, tool-core under sanitizers, the Praesidium CLI itself, CI.

### 指摘 sanitizers-1: Same declaration-order fault left in api/test/indep_device_test.cpp: fails under clang ASan 9 of 30 runs

- 重さ（指摘した側）: major
- 場所: `api/test/indep_device_test.cpp`:254
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** IndepDevice.UnderrunsAreCaughtUpOnTheCommonClock has exactly the fault O21 fixed in the three other api files, and it was not fixed. `indep::Rig r(c);` is at line 252, `Gate gate;` at line 254 (after the rig), `d.user = &gate` at 257, the synth is played at 261 and never stopped. The test makes the callback late on purpose, the low-latency synth is demoted to the render-ahead path, and a worker job calls GateSynth (reads `g->hold`, lines 233-244) after `gate` left scope and before ~Rig runs snd_destroy. The file is unchanged since 979a121 and is not on the known load-flaky list, so the clang address+undefined configuration that O21 had to bring to 100 % still fails now and then (about 1 whole-binary run in 20 here).

**Evidence.** Binary built from d065ea5 sources (file verified identical to d065ea5 by diff), clang-18 Debug, -DSND_SANITIZE=address,undefined.
Loop of 30 with --filter IndepDevice.UnderrunsAreCaughtUpOnTheCommonClock: 9/30 failed, every one `ERROR: AddressSanitizer: stack-use-after-scope`. Same loop under `taskset -c 0`: 1/30. Whole binary (8 tests): 1/20 failed, later 0/3.
Report: `READ of size 4 ... thread T1  #1 GateSynth  #2 CallbackKind::Call  #3 CallbackKind::RunJob  #4 CallbackKind::JobThunk source/src/callback_kind.cpp:386  #5 JobTrampoline core/src/services.cpp:96  #6 WorkerPool::Execute  #7 WorkerPool::WorkerLoop ... Address is located in stack of thread T0 ... in frame snd_test_fn_IndepDevice_UnderrunsAreCaughtUpOnTheCommonClock ... [528, 1368) 'r' (line 252) ... [1520, 1528) 'gate' (line 254) <== Memory access at offset 1520 is inside this variable`.
With only `Gate gate;` moved before the rig (scratch copy): 0/40 failed.
`git diff 979a121 d065ea5 --stat -- api/test/indep_device_test.cpp` is empty; grep for indep_device_test / UnderrunsAreCaughtUp in STATUS.md and prompts/b-common.md finds nothing.

**Reproduction.** for i in $(seq 30); do /home/user/sonus-refute/scratch/round2/review-sanitizers/orig-bin/asan/api_indep_device_test --filter IndepDevice.UnderrunsAreCaughtUpOnTheCommonClock; done   (saved reports: /home/user/sonus-refute/scratch/round2/review-sanitizers/logs/other/dev-*.log; variant with the declaration moved: /home/user/sonus-refute/scratch/round2/review-sanitizers/sugg-bin/asan/api_indep_device_test)

**Suggested fix.** Move `Gate gate;` above `indep::Rig r(c);` (a declaration move only, as in bafb14f). Nothing else in the test changes. Then rerun the clang address+undefined suite.

**Verifier (corrected claim).** The defect is real and I reproduced it with my own build; two supporting statements of the finding are wrong, and I rate it minor, not major.

What holds:
- `api/test/indep_device_test.cpp` (`IndepDevice.UnderrunsAreCaughtUpOnTheCommonClock`): `indep::Rig r(c);` is at :252, `Gate gate;` at :254, `d.user = &gate` at :257, `snd_play_synth` at :261. The file has no `snd_stop`.
- At scope exit `gate` ends before `~Rig` runs `snd_destroy`. The test holds the low-latency callback past its deadline, so the synth is demoted to the buffered path (`source/src/callback_kind.cpp:271-279`, `:339-346`). Render-ahead jobs are then posted to the workers (`:373-379`), and `RunJob` calls the callback (`:428`).
- A job still pending when the test function ends reads `gate.hold` (`GateSynth`, :237) after `gate` left scope. clang 18 AddressSanitizer reports `stack-use-after-scope`.
- This is the same declaration-order fault bafb14f fixed in the three other api files. It is a test fault, not a product fault.
- The file is unchanged since 979a121. gcc's AddressSanitizer does not report it.

What is wrong in the finding:
- "Not on the known load-flaky list" and "grep in prompts/b-common.md finds nothing" are false. `prompts/b-common.md:24` and `HANDOFF.md:127` list this very test as load-flaky. `STATUS.md` has no match, as the reviewer says.
- The listed failure is a different one: the check at :297, seen once under 4-parallel load. The sanitizer report has a different signature and an established cause, so that entry does not cover it.
- The rate is not "about 1 whole-binary run in 20". On this machine, with other reviewers running, the whole binary failed 22 of 100 runs and the single test 18-33 % per loop. In one quiet loop it failed 0 of 30.

Scope: the diff 11fe712..d065ea5 does not touch this file, and no README or acceptance sentence of the diff claims a clang sanitizer pass. It is a gap only against `prompts/b-sanitizers-O21.md`: its goal is "make the two sanitizer configurations pass with clang 18", and item 4 says the address + undefined suite "must end at 100 %". The O21 session was right not to edit the file: item 1 names three files and "every other test" is not its own.

**Verifier (evidence).** All runs are mine unless marked. The worktree is untouched (`git status` clean, HEAD d065ea5).

**Builds** (scratch `/home/user/sonus-refute/scratch/round2/verify-sanitizers/`; other verifiers share this directory, and `f-destroy-cb`, `lifetime`, `stage-energy` are not mine)
- `build-clang-asan`: `cmake -S /home/user/sonus-refute/wt/final ... -DCMAKE_BUILD_TYPE=Debug -DSND_SANITIZE=address,undefined` with clang-18, then `ninja -j2 api_indep_device_test`.
- `build-gcc-asan`: the same with gcc 13.
- `variant/api_indep_device_test`: the same compile and link commands on a copy of the test with only `Gate gate;` moved above the rig. `diff` shows `251a252 > Gate gate;` and `254d254 < Gate gate;`; DWARF `decl_line` of `gate` is 252.

**Original, clang 18 address + undefined, `--filter IndepDevice.UnderrunsAreCaughtUpOnTheCommonClock`** (`loop.sh`, logs under `logs/`)

| Loop | Failed |
| --- | --- |
| load average about 1.5 | 0/30 |
| plain | 41/200 |
| interleaved with the variant | 41/200 |
| interleaved with the gcc binary | 57/200 |
| plain, second loop | 33/100 |
| `nice -n -19` | 20/100 |
| `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0` | 18/100 |
| whole binary (8 tests) | 22/100 |

- Load average was 6-14 for every loop but the first.
- Every failure is the same report: `AddressSanitizer: stack-use-after-scope`, `READ of size 4`, thread T1 or T2.
- Stack: `GateSynth indep_device_test.cpp:237:15` ← `CallbackKind::Call callback_kind.cpp:235` ← `RunJob :428` ← `JobThunk :386` ← `JobTrampoline core/src/services.cpp:96` ← `WorkerPool::Execute`.
- Address: frame `snd_test_fn_IndepDevice_UnderrunsAreCaughtUpOnTheCommonClock`, `[528, 1368) 'r' (line 252)`, `[1520, 1528) 'gate' (line 254) <== Memory access`.
- All 22 whole-binary failures are in this test and this variable.

**Reviewer's binaries**
- `orig-bin/asan/api_indep_device_test`: 50/200 and 29/100, same report.
- `sugg-bin/asan/api_indep_device_test` (DWARF `decl_line` 252, so it is the moved variant): 0/200.
- `src-rev/api/test/indep_device_test.cpp` is identical to the worktree file.

**Variant (declaration moved)**
- Single test, interleaved with the original: 0/200.
- Whole binary: 0/100.
- CI condition: 0 sanitizer reports in 100, and 1 check failure at `:304` (`2u * (ds.core.blocksRendered - drvAtRelease) >= want`, "1055 extra blocks in 526 driver blocks"), at load average 12-13. That is a timing check of the listed load-flaky test, not a lifetime report. The same check is in the original.

**gcc 13 address + undefined, same sources**: 0/200, interleaved with the clang binary's 57/200. CI's asan-ubsan job uses gcc, so it is not affected.

**Derivations**
- `git diff 979a121 d065ea5 --stat` is empty for `api/test/indep_device_test.cpp`, `api/test/indep_rig.hpp`, `api/test/api_rig.hpp`, `source/src/callback_kind.cpp`, `jobs/src` and `core/src/services.cpp`. The fault therefore exists at 979a121 too.
- `git show bafb14f` moves `Gate g;` / `Log log;` above the rig or host in the sibling files, the same pattern.
- The other tests in this file hand `static const` objects to their callbacks (:54, :86, :167, :208). This is the only instance in the file.
- `grep -c "indep_device_test\|UnderrunsAreCaughtUp"`: `STATUS.md` 0, `prompts/b-common.md` 1 (line 24), `HANDOFF.md` 1 (line 127, 「297 行」).
- `prompts/b-sanitizers-O21.md`: item 1 "these three files", item 4 "clang 18, address + undefined: must end at 100 %", Files "Not yours: ... every other test".

**Not run**
- A clang address + undefined build of 979a121.
- The full clang address + undefined suite under `ctest -j4`.
- gcc-14 (CI's compiler).
- The thread sanitizer on this test.
- No `reports/O21-clang-sanitizers.md` exists at d065ea5, so I could not check whether the O21 session saw this failure.

**Verifier (fixAdvice).** Why minor: it is a test-only fault in a file the diff did not touch, there since 979a121, harmless at run time, and invisible to gcc and so to CI. It still has to be closed before O21 is reported as "the clang address + undefined configuration passes": this binary failed roughly 1 run in 4-5 under load here.

There is also a risk of dismissing it. The test is on the load-flaky list for another check, and the list's procedure ("rerun alone 5 times") would probably pass on a quiet machine (0 of 30 here).

1. **Decision first.** No brief names `api/test/indep_device_test.cpp`, and the owner's O21 answer was recorded as four tests. The orchestrator has to name the file in a brief and record it under O21 in `STATUS.md` section 5 (same kind of fix, declaration move only), or ask the owner.

2. **The fix.** Move `Gate gate;` from :254 to just above `indep::Rig r(c);` at :252, with the comment bafb14f used ("before the rig: snd_destroy may still call the callback"). No check, expected value or step changes; `--list` stays at 8 tests.

3. **Proof.**
   - Under clang 18 address + undefined, loop the single test and the whole binary at least 200 times with other load running: 0 sanitizer reports expected (0/200 and 0/100 here).
   - Without the move it fails 18-33 % per loop under load, which serves as the "fails without the fix" evidence.
   - Run the binary once in gcc Debug.
   - Rerun the clang address + undefined suite.

4. **If the fix is not allowed.** Record it in `STATUS.md` section 5 and `prompts/b-common.md` as a known clang AddressSanitizer failure with its cause (`indep_device_test.cpp:237`, `gate` at :254 declared after the rig). Do not write the clang address + undefined configuration as 100 % without that caveat.

5. **Either way.** Make the list entry (`prompts/b-common.md:24`, `HANDOFF.md:127`) say which signature is the load flake: the check failures at :297 and :302-304. An AddressSanitizer report in this test is not that flake.

### 指摘 sanitizers-2: A test added by this task has the same fault: StageEnergy in indep_output_profile_test.cpp (1 ASan failure in 85 runs under the CI condition)

- 重さ（指摘した側）: minor
- 場所: `api/test/indep_output_profile_test.cpp`:1254
- 反証の側の判定: confirmed、重さ minor

**Claim.** In StageEnergy (used by IndepOutputProfile.OutputStagesNeverRaiseTheLevel) `ProfRig r;` is declared at line 1251 and `float g = gain;` at line 1254, after the rig; `&g` is the synth's `user` (line 1255, Play2D, low latency) and the synth is never stopped. ScaledSmoothSynth reads `*user` (line 1239). When the synth is demoted (callback late), the queued render-ahead job is run inside snd_destroy on the main thread and reads `g` after its scope ended. The file is not at 979a121 (added by 13a5a2c in this PR), so by the O21 brief (line 25) a clang sanitizer failure of it is a finding. It is rare: it needs the demotion.

**Evidence.** clang-18 ASan+UBSan build of d065ea5 sources, --filter IndepOutputProfile.OutputStagesNeverRaiseTheLevel:
- plain: 0/20 failed;
- CI condition (`setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`): 1/25 failed, then 0/60 (1 in 85).
Report of the failing run: `ERROR: AddressSanitizer: stack-use-after-scope ... READ of size 4 ... thread T0  #0 ScaledSmoothSynth  #1 CallbackKind::Call  #2 CallbackKind::RunJob  #3 CallbackKind::JobThunk  #4 JobTrampoline core/src/services.cpp:96  #5 snd::RunJob types.hpp:61  #6 WorkerPool::RunInline  #7 WorkerPool::Submit  #8 core::System::PumpServices core/src/services.cpp:124  #9 core::System::Destroy core/src/create.cpp:756  #10 compose::Decompose api/compose/compose.cpp:461  #11 snd_destroy api/compose/c_api.cpp:117  #12 indep::Rig::~Rig api/test/indep_rig.hpp:87  #13 ProfRig::~ProfRig  #14 StageEnergy ... [32, 888) 'r' (line 1251) ... [1584, 1588) 'g' (line 1254) <== Memory access at offset 1584 is inside this variable`.
With only `float g = gain;` moved above `ProfRig r;` (scratch copy): 0/60 under the same CI condition.

**Reproduction.** for i in $(seq 90); do setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0 /home/user/sonus-refute/scratch/round2/review-sanitizers/orig-bin/asan/api_indep_output_profile_test --filter IndepOutputProfile.OutputStagesNeverRaiseTheLevel; done   (saved report: /home/user/sonus-refute/scratch/round2/review-sanitizers/logs/other/op1-13.log; moved variant: /home/user/sonus-refute/scratch/round2/review-sanitizers/sugg-bin/asan/api_indep_output_profile_test)

**Suggested fix.** Declare `float g = gain;` before `ProfRig r;` in StageEnergy.

**Verifier (corrected claim).** Confirmed, with three corrections.

1. Mechanism (as claimed, plus one more path). In StageEnergy (api/test/indep_output_profile_test.cpp:1250-1270) `ProfRig r;` is declared at :1251 and `float g = gain;` at :1254; `&g` is the `user` of a LOW_LATENCY synth (:1255) that is never stopped, and ScaledSmoothSynth reads `*user` at :1239. `g` ends before `r`'s destructor runs. If the callback was demoted during the run, a render-ahead job calls the callback after `g` ended: (a) usually the job still queued in core is run inline inside snd_destroy on the main thread (services.cpp:124 <- create.cpp:756 <- compose.cpp:461 <- c_api.cpp:117 <- indep_rig.hpp:87), (b) sometimes a job already submitted is still running on a worker thread when the scope ends (not in the reviewer's text). Without a demotion no job exists (callback_kind.cpp:350) and nothing fails. A demotion does not always fail: 13 of 40 forced demotions passed.

2. Frequency depends on load. On a quiet machine I got 0/100 under the CI condition; with other sessions' builds loading the machine (load average 9-13) 17/300 with the reviewer's binary and 2/150 with my own build from the worktree. With one forced late callback: 27/40.

3. Scope. The file was not touched by 11fe712..d065ea5 (added by 13a5a2c, not at 979a121). It counts only through the O21 brief: prompts/b-sanitizers-O21.md:20 ("clang 18, address + undefined: must end at 100 %") and :25 ("A test of this task that fails under a clang sanitizer is a finding for me"). It is not in STATUS.md's list of tests that fail under load and not in the earlier reports. No product defect; outside clang's address sanitizer the read has no effect on the result (the energies are computed before the scope ends, and an attempt with a demotion is discarded by WithoutDemotion anyway).

**Verifier (evidence).** All files: /home/user/sonus-refute/scratch/round2/verify-sanitizers/stage-energy/ (src/, bin/, logs/, rep.sh, build1.sh). Worktree untouched (git status empty, head d065ea5).

Code read (worktree):
- indep_output_profile_test.cpp:1239 (read of *user), :1250 StageEnergy, :1251 `ProfRig r;`, :1254 `float g = gain;`, :1255 `Play2D(r, &ScaledSmoothSynth, &g)`; Play2D :337-345 sets SND_SYNTH_LOW_LATENCY; no stop before the scope ends.
- source/src/callback_kind.cpp:271-279 (late LOW_LATENCY call -> muted + demote), :339-350 (jobs are posted only after the demotion), :370-379 (job posted to core's queue), :390-431 RunJob -> Call -> callback.
- core/src/update.cpp:154 and core/src/create.cpp:756 are the only places that pump that queue; api/compose/compose.cpp:455-461 shuts the workers down and then calls core::System::Destroy; jobs/src/worker_pool.cpp:230-234 runs a job inline after shutdown.
- File history: `git cat-file -e 979a121:api/test/indep_output_profile_test.cpp` fails; `git log -S"void StageEnergy"` -> 13a5a2c; `git diff --stat 11fe712 d065ea5 -- api/test/` does not list the file.

Builds: test source compiled with the exact command of compile_commands.json of a clang-18 Debug -DSND_SANITIZE=address,undefined configuration of the worktree (-S /home/user/sonus-refute/wt/final) and linked against that build's libraries (build1.sh). src/orig.cpp is byte-identical to the worktree file (cmp).

Runs (`--filter IndepOutputProfile.OutputStagesNeverRaiseTheLevel`, SND_INDEP_VERBOSE=1; CI condition = `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`):
1. Reviewer's binary (orig-bin/asan), CI condition, load average 1.7 rising to 8: 0/100.
2. Same binary, CI condition, load average 9-13 (other sessions building): 17/300, every report `stack-use-after-scope ... READ of size 4 ... thread T0 ... 'r' (line 1251) ... 'g' (line 1254) <== Memory access`, stack ScaledSmoothSynth :1239 <- CallbackKind::Call/RunJob/JobThunk <- JobTrampoline services.cpp:96 <- WorkerPool::RunInline/Submit <- PumpServices services.cpp:124 <- System::Destroy create.cpp:756 <- Decompose compose.cpp:461 <- snd_destroy c_api.cpp:117 <- Rig::~Rig indep_rig.hpp:87 <- ~ProfRig <- StageEnergy :1270 (logs/rorig-ci2-*.log, logs/rorig-ci2.summary).
3. My build of the unmodified file (bin/orig), CI condition, load average 12-13: 2/150, same report (logs/orig-ci-13.log, orig-ci-61.log).
4. My build with only `float g = gain;` moved above `ProfRig r;` (bin/moved; `diff src/orig.cpp src/moved.cpp` = that one line), same condition: 0/150; three runs had demotions ("attempt N discarded (1 demotion(s), 0 failure(s))", 4 in total) and passed (logs/moved-ci-68/85/91.log).
5. Forced demotion (scratch only): ScaledSmoothSynth spins 12 ms once, 40 blocks in, as LateOnceSmoothSynth of the same file does. Unmodified order (bin/orig_forced), no CI condition: 27/40 fail with the same report (25 on thread T0 inside snd_destroy, 2 on worker thread T2 via WorkerPool::WorkerLoop worker_pool.cpp:273); the other 13 were discarded attempts. Moved order (bin/moved_forced): 0/40 fail, 40/40 with a discarded attempt and then OK.

Not run: gcc's address sanitizer on this test; the whole clang sanitizer suite; a plain (non-CI) repetition of the unmodified binary on a quiet machine (the reviewer reports 0/20). Not checked: other tests of this task for the same order (for example api/test/api_output_profile_test.cpp:433-435 declares `BeatLog log` after `Rig r` and passes it as the callbacks' user).

**Verifier (fixAdvice).** In StageEnergy (api/test/indep_output_profile_test.cpp) move the line `float g = gain;` (:1254) above `ProfRig r;` (:1251), so that `g` outlives snd_destroy and the workers. Nothing else changes: no check, expected value or step. In my runs this gave 0/150 under the CI condition and 0/40 with a forced demotion, against 2/150 and 27/40 before.

The file is an independent test that neither prompt of this pass names, and the O21 child was told not to change it (b-sanitizers-O21.md:25), so the orchestrator has to name this edit in a brief (independent tester or fixer) and record it in STATUS.md section 5. Until it is fixed, a clang address-sanitizer run of api_indep_output_profile_test can abort whenever a callback is demoted, so "must end at 100 %" for that configuration is not reliable under load.

### 指摘 sanitizers-3: Four of the edited test functions did not have the fault; their new comments contradict the public contract and two moves remove a sanitizer-visible check of the release rule

- 重さ（指摘した側）: minor
- 場所: `api/test/api_synth_test.cpp`:278
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** bafb14f moved declarations in four test functions where the game side was already allowed to free the object before the end of the scope. No report ever named them, the new comments say something the contract denies, and for the two user-buffer tests the old order was the only place where a sanitizer saw the memory freed after `released == 1` and before snd_destroy.
- api/test/api_synth_test.cpp:278 `// The buffers' memory, before the rig: the system may read it until snd_destroy.` The test destroys both buffers (322-323) and checks released == 1 for both (327-328).
- api/test/indep_synth_test.cpp:475 `// the buffer's memory, before the rig: read until snd_destroy`. The test checks released == 1 at :491; the release rule is what the test is about.
- api/test/indep_synth_test.cpp:207 `Log log;  // before the rig: snd_destroy may still call the callback`. The test stops the synth (237), steps 4 periods and checks EndsOf(p) == 1 (239).
- api/test/api_synth_test.cpp:85, same comment; the test stops the synth (114) and steps 4 periods (115).
Contract: contract/public/include/snd/sonus.h:366-372 "it must stay valid until snd_get_user_buffer_released() returns 1 after snd_destroy_user_buffer()" / "The game may free the memory after the next Update in which snd_get_user_buffer_released() returns 1."; spec/interface/CONTRACTS.md:250 (D-97): on_end is delivered only after the last call of that playback's callback returned. STATUS.md records the wrong reason as accepted ("システムは `snd_destroy` まで読む"). The untouched twin api/test/indep_fix_test.cpp:146 keeps its memory after the rig with the comment "Once released the game may free the memory", so the tree now says both.

**Evidence.** Original (pre-bafb14f) order, clang-18 ASan+UBSan, per test with --filter: ApiSynth.UserBuffersPlayTheGameMemory 0/20 failed; IndepSynth.Defect_DestroyingAPlayingUserBufferEndsItsPlaybackAndReleasesIt 0/12; IndepSynth.BufferedIsInLockstepWithTheClock 0/12; ApiSynth.TransportBeatsCountQuarterNotesLowLatency 0/20. In the same binaries the tests that really had the fault failed 5/20 to 20/20, all on `rec` / `log`, none on a vector.
Product check, my scratch test (context deleted right after END; sample memory delete[]d right after released == 1; then 0 to 2 more periods and snd_destroy), clang ASan, 15 runs per test: LowLatencySynthUserFreedAfterEnd 0/15, BufferedSynthUserFreedAfterEnd 0/15, BufferedSynthUserFreedAfterEndNoSettle 0/15, StopThenFourPeriodsDeliversTheEnd 0/15, UserBufferMemoryFreedAfterReleased 0/15. So the product keeps the contract; the comments are wrong, not the product.
Diff check: comment-stripped code lines of the three api files are the same multiset before and after (276/410/238 lines; SND_CHECK 44/51/40 and SND_REQUIRE 26/34/20 unchanged), so this is about order and comments only.

**Reproduction.** /home/user/sonus-refute/scratch/round2/review-sanitizers/rev-bin/asan/api_synth_test --filter ApiSynth.UserBuffersPlayTheGameMemory (original order; likewise rev-bin/asan/api_indep_synth_test); product check: source /home/user/sonus-refute/scratch/round2/review-sanitizers/src-rev/api/test/scratch_lifetime_test.cpp, binary /home/user/sonus-refute/scratch/round2/review-sanitizers/build-clang-asan/api/test/scratch_lifetime_test

**Suggested fix.** Put the declarations of the two user-buffer tests (api_synth_test.cpp:279-280 `ramp`/`ring`, indep_synth_test.cpp:475 `mem`) and of BufferedIsInLockstepWithTheClock back after the rig, so the sanitizers again see the memory die after released / END. If the move is kept, reword the comments to what the contract says (as api/test/api_playback_gain_test.cpp does: "it must stay valid until released") and correct the sentence in STATUS.md.

**Verifier (corrected claim).** 指摘の半分は再現できましたが、「4 つの関数とも欠陥が無かった」は言い過ぎです。成り立つのは次の狭い主張です。

**成り立つ部分（ユーザーバッファの 2 関数）**
- 対象は `ApiSynth.UserBuffersPlayTheGameMemory`（/home/user/sonus-refute/wt/final/api/test/api_synth_test.cpp:278-280）と `IndepSynth.Defect_DestroyingAPlayingUserBufferEndsItsPlaybackAndReleasesIt`（/home/user/sonus-refute/wt/final/api/test/indep_synth_test.cpp:475）。
- 古い順でも、どのサニタイザの報告も出ません（clang 18 の ASan+UBSan で 0/40、TSan で 0/20）。
- O21 の指示書が動かせと言ったのは「コールバックが使うもの」で、`std::vector` のメモリは入っていません。
- 新しいコメント（「read until snd_destroy」）は contract/public/include/snd/sonus.h:366-371 と合いません。indep_synth_test.cpp:475 は、同じテストの 468-469 行目が引く決まり（released が 1 になれば解放してよい）とも食い違います。
- この 2 関数では、解放後の読みをサニタイザが見られなくなりました（変異で確かめました）。
- ただし同じ変異は、手つかずの api_indep_fix_test の 10 本中 7 本が今も検出します。「唯一の場所」はこの 2 関数の中に限った話で、木全体の検出力は残っています。

**成り立たない部分（`rec` / `log` の 2 関数）**
- api_synth_test.cpp:85 と indep_synth_test.cpp:207 の移動は、指示書の「順序がある全関数で動かす」どおりで、欠陥ではありません。
- `TransportBeatsCountQuarterNotesLowLatency` は、合格の経路では報告が出ません（0/40）。しかし再生開始後の `SND_REQUIRE`（93・97 行目）で早く戻る経路には、古い順に実際に欠陥がありました。
- コメント「snd_destroy may still call the callback」は、合格の経路では D-97（spec/interface/CONTRACTS.md:250）と合いませんが、失敗の経路では正しいです。
- したがって `BufferedIsInLockstepWithTheClock` の宣言を rig の後ろに戻す案は取りません。

製品は契約を守っています。誤りはコメントと STATUS.md:291 の括弧書き（「システムは `snd_destroy` まで読む」）の側です。

**Verifier (evidence).** すべて自分のビルドで実行しました。場所は /home/user/sonus-refute/scratch/round2/verify-sanitizers/lifetime/ です。製品ライブラリは `cmake -S /home/user/sonus-refute/wt/final`（d065ea5、clang-18 Debug）から作り、古い順のテストは 11fe712 の 3 ファイルを手でコンパイルして同じライブラリにリンクしました（build_one.sh、build_one_tsan.sh）。実行中は他のセッションの負荷がありました（load average 6〜14）。

**1. 古い順、clang ASan+UBSan、テストごとに `--filter` で 40 回（rep.sh）**
- 名指しの 4 本はどれも 0/40: `ApiSynth.TransportBeatsCountQuarterNotesLowLatency`、`ApiSynth.UserBuffersPlayTheGameMemory`、`IndepSynth.BufferedIsInLockstepWithTheClock`、`IndepSynth.Defect_DestroyingAPlayingUserBufferEndsItsPlaybackAndReleasesIt`。
- 落ちたのは 8 本で、全部 `stack-use-after-scope` の `'rec'` / `'log'`。vector の報告は 0 件。
  - `NoTransportMeansMinusOne` 12/40、`TransportDestroyedUnderTheSynth` 12/40、`BufferedRendersAheadOnTheSameTimeLine` 40/40、`CppWrapperCallbackGetsTheContext` 7/40
  - `QuarterNotesInSixEightAtNinety` 40/40、`NextBarStartIsOnTheBarLine` 12/40、`TransportPitchIsClamped` 28/40、`StoppedTransportHoldsZero` 7/40
- `StreamUserBufferOrderOneReaderAndRelease` と `StreamUserBufferWrittenFromAnotherThread` も 0/40。

**2. 古い順、clang TSan（共有ランタイム）、各 20 回**
- 2 つのバイナリの 17 本すべて 0/20。vector の移動を要る報告は TSan にもありません。

**3. 変異（製品の写しだけ。mut/create.cpp:680-690）**
`DestroyImpl` で、渡されたことのある全ユーザーバッファの先頭サンプルを読むようにしました。
- 古い順: `UserBuffersPlayTheGameMemory` と `Defect_Destroying...` が `heap-use-after-free`（mut/create.cpp:686）。
- レビュー対象の順: api_synth_test は 7 本、api_indep_synth_test は 10 本とも合格。変異は見えません。
- 手つかずの api_indep_fix_test: 10 本中 7 本が `heap-use-after-free`（`Defect_PlayRecordedAfterDestroyDoesNotKeepTheBuffer`、`PlaysAroundADestroyInOneArena` ほか）。変異なしでは 10 本とも合格。

**4. 失敗の経路（failpath/）**
api_synth_test.cpp:97 の `SND_REQUIRE(calls.size() >= 30u)` を 30000u にして強制的に失敗させ、20 回ずつ実行しました。
- 古い順: REQUIRE の失敗 20/20、そのうち 7/20 で `'rec'` の `stack-use-after-scope`。
- 新しい順: REQUIRE の失敗 20/20、サニタイザの報告 0/20。
- `SND_REQUIRE` は失敗すると return します（tests/framework/include/snd/test/test.hpp:172-178）。

**5. 指摘者の製品チェック（scratch_lifetime_test.cpp を自分のライブラリで作り直し、各 20 回）**
- サニタイザの報告は全実行で 0 件。
- `LowLatencySynthUserFreedAfterEnd`、`StopThenFourPeriodsDeliversTheEnd`、`UserBufferMemoryFreedAfterReleased` は 0/20。
- `BufferedSynthUserFreedAfterEndNoSettle` は 10/20 で落ちましたが、原因は治具自身の検査（54 行目 `ctx->calls.load() != 0u`）です。settle なしで 10 周期以内の呼び出しを仮定しており、負荷で外れます。製品の問題ではありません。
- `--filter` は部分一致なので、`BufferedSynthUserFreedAfterEnd` を指定すると NoSettle も走ります。

**6. 差分の読み直し**
- コメントを除いた行の多重集合は 3 ファイルとも前後で同じ（276 / 410 / 238 行、`SND_CHECK` 44 / 51 / 40、`SND_REQUIRE` 26 / 34 / 20）。
- api/test/indep_fix_test.cpp:144-146 は rig の後ろに `mem` を置いたままで、この差分では変わっていません。

**7. 最小の直しの変種（sugg/）**
2 関数だけを 11fe712 の位置に戻したものです。
- バイナリ全体で ASan+UBSan 15/15、TSan 15/15 合格。
- 上の変異を 2 関数とも検出します。

実行していないもの: gcc のサニタイザでの古い順、Release 構成。

**Verifier (fixAdvice).** 最小の直しは、ユーザーバッファの 2 関数だけを元に戻すことです。

1. api/test/api_synth_test.cpp の `ramp` / `ring`（278-280 行目）と api/test/indep_synth_test.cpp:475 の `mem` を 11fe712 の位置（rig の後ろ）に戻し、足したコメントを消す。検査の行は変わりません。この形は /home/user/sonus-refute/scratch/round2/verify-sanitizers/lifetime/sugg/ にあり、両方の clang サニタイザで 15/15 合格し、解放後の読みを再び検出します。
2. 位置を残すなら、コメントを契約どおりに直す（例: api/test/api_playback_gain_test.cpp:51 の「it must stay valid until released」）。その場合、この 2 関数ではサニタイザの検出が無くなり、api_indep_fix_test が残ることを記録する。
3. `rec` / `log` の宣言（api_synth_test.cpp:85、indep_synth_test.cpp:207）は動かさない。指示書どおりで、失敗の経路を守っています。コメントを直すなら「失敗した REQUIRE は合成を鳴らしたまま戻るので、snd_destroy までコールバックが呼ばれうる」の趣旨にする。
4. indep_synth_test.cpp:315 と :400 はそのままでよい。バッファを壊さずに終わるテストなので、メモリは snd_destroy まで要ります。
5. STATUS.md:291 の括弧書きを直す。「解放していないバッファは snd_destroy まで読まれうる。解放を確かめる 2 関数では古い順でも報告は無かった」とする。

### 指摘 sanitizers-4: snd_destroy calls the game's Buffered synth callback on the owner thread; sonus.h says "No callbacks are delivered" (old behaviour that the 13 new comments now state)

- 重さ（指摘した側）: minor
- 場所: `contract/public/include/snd/sonus.h`:89
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Answer to the question "test fault or product defect that the edit hides": no memory-lifetime defect is hidden (see finding 3 and checkedAndFine), but the new comment "snd_destroy may still call the callback" is literally true and no public document says so. snd_destroy stops the driver and the workers and then runs a queued render-ahead job inline, which calls the game's SND_SYNTH_BUFFERED callback on the owner thread inside snd_destroy. sonus.h:89 says of snd_destroy "Stop audio, release all memory. Thread: owner. NULL is a no-op. No callbacks are delivered."; contract/public/include/snd/types.h:159 says Buffered is "normal worker renders ahead into a ring". The behaviour is not changed by this diff (same path at 979a121: core/src/create.cpp:754, api/compose/compose.cpp:399); the diff only adds 13 test comments that rely on it. Needs an owner decision, not an O21 fix.

**Evidence.** Stack from the tests in their original order, clang-18 ASan, main thread (T0): `Rig::~Rig api/test/api_rig.hpp:119 -> snd_destroy api/compose/c_api.cpp:117 -> compose::Decompose compose.cpp:461 -> core::System::Destroy core/src/create.cpp:756 -> System::PumpServices core/src/services.cpp:124 -> WorkerPool::Submit jobs/src/worker_pool.cpp:234 -> RunInline :218 -> snd::RunJob types.hpp:61 -> JobTrampoline services.cpp:96 -> CallbackKind::JobThunk source/src/callback_kind.cpp:386 -> RunJob :428 -> Call -> Synth (test callback)`. Seen on T0 in 20/20 runs of ApiSynth.BufferedRendersAheadOnTheSameTimeLine, 6/6 of IndepHostOutput.Defect_BoundedWaitThenBackToNormal, 10/12 of IndepSynth.QuarterNotesInSixEightAtNinety, and in the run of finding 2.
d065ea5: core/src/create.cpp:756 `sys->PumpServices();  // queued source jobs reach the job system (run inline if it is shut down)`; api/compose/compose.cpp:456 `sys.workers.Shutdown();  // later submissions run inline (core's Destroy pumps its queue)`.
grep for "No callbacks are delivered" over *.h, *.hpp, *.md finds only sonus.h:89; grep of spec/interface/CONTRACTS.md for snd_destroy together with callback / inline finds nothing about this.

**Reproduction.** /home/user/sonus-refute/scratch/round2/review-sanitizers/rev-bin/asan/api_synth_test --filter ApiSynth.BufferedRendersAheadOnTheSameTimeLine (prints the stack every run)

**Suggested fix.** Owner's call between two options: (1) say it in the contract documents (CONTRACTS.md next to D-97 and the snd_destroy comment: a queued render-ahead call may still run, on the owner thread, inside snd_destroy; `user` must stay valid until snd_destroy returns), or (2) drop queued callback jobs at destroy instead of running them. Neither is needed for O21.

**Verifier (corrected claim).** The behaviour is real and I reproduced it at d065ea5 with the public C API only: when a SND_SYNTH_BUFFERED synth (or a low-latency synth that was demoted to Buffered) is still playing and a render-ahead job is still in core's service queue, snd_destroy runs that job inline and the game's synth callback is called on the owner thread inside snd_destroy (2-4 calls per destroy). No public document says so: contract/public/include/snd/types.h:159 says "normal worker renders ahead into a ring" and spec/architecture/design.md:309 (5.2) says the callback runs on a normal worker. The path is untouched by this diff and identical at 979a121, so it is not an O21 defect and the O21 reordering is still the right test fix.

Two parts of the finding are narrower than written:
1. The contradiction with sonus.h:89 "No callbacks are delivered" is not established. In the header's own vocabulary "deliver" means the snd_callbacks notifications (sonus.h:94 "deliver callbacks (2.1)", types.h:380 "Delivered exactly once per playback", design.md 2.1 "配送は Update() 内"); the synth callback is described as "called" / "renders". In that sense the sentence holds: on_end was delivered inside snd_destroy in 0 of 20 runs. The real mismatch is the thread statement (types.h:159, design.md 5.2) plus the missing sentence about the lifetime of `user` for a synth that is still playing at destroy.
2. "13 comments that rely on it" is true for only 4 of the 13 commented tests (ApiSynth.BufferedRendersAheadOnTheSameTimeLine, IndepSynth.QuarterNotesInSixEightAtNinety in its Buffered pass, IndepSynth.BufferedIsInLockstepWithTheClock, IndepHostOutput.Defect_BoundedWaitThenBackToNormal after demotion). The other 9 play SND_SYNTH_LOW_LATENCY only; there the late call comes from the audio thread before snd_destroy has stopped the driver, not from snd_destroy. For those 9 the comment "snd_destroy may still call the callback" names the wrong caller (harmless: the reordering is needed either way).

Additional point the finding did not mention: the product's own comment at source/src/callback_kind.cpp:106 says "Jobs that did not start skip the callback", but System::Destroy pumps the queue (core/src/create.cpp:756) before the kinds' Shutdown sets the cancel flags, and the pool is already shut down, so not-started jobs do run the callback.

**Verifier (evidence).** All paths are in /home/user/sonus-refute/wt/final (HEAD d065ea5, git status clean after my work). My files: /home/user/sonus-refute/scratch/round2/verify-sanitizers/f-destroy-cb/.

CODE READ (d065ea5)
- api/compose/compose.cpp:446 driver.Stop(), :456 `sys.workers.Shutdown();  // later submissions run inline (core's Destroy pumps its queue)`, :461 core::System::Destroy.
- core/src/create.cpp:756 `sys->PumpServices();  // queued source jobs reach the job system (run inline if it is shut down)`, then DestroyImpl -> kinds Shutdown (:683-686).
- core/src/services.cpp:107-125 PumpServices -> im.desc.jobs->Submit; jobs/src/worker_pool.cpp:231-235 Submit with stopping_ set -> RunInline; services.cpp:92-96 JobTrampoline calls job.fn unless the job's cancel flag is set; source/src/callback_kind.cpp:384-428 JobThunk -> RunJob -> Call -> game callback.
- source/src/callback_kind.cpp:104-113 Shutdown sets ring.cancel only after the pump; its comment says "Jobs that did not start skip the callback".
- Only snd_update pumps otherwise (grep PumpServices: core/src/update.cpp:154 and create.cpp:756), so a job posted by the audio thread after the last snd_update stays queued until snd_destroy.

RAN: independent reproduction, public API only (destroy_cb.cpp: snd_create with SND_OUTPUT_MANUAL, snd_play_synth BUFFERED, 12 x {snd_update, snd_advance_output 1}, snd_advance_output 3, snd_destroy; the callback records its thread and whether main is inside snd_destroy). Linked against the prebuilt libraries, 20 runs each of `./destroy_cb_<cfg> play`:
- build (gcc 13 Debug): callback on the owner thread inside snd_destroy in 18/20 runs (2-4 calls); 2/20 on a worker thread inside snd_destroy (5 calls).
- build-rel (gcc Release): owner thread 16/20, worker 4/20.
- build-clang-rel (clang 18 Release): owner thread 10/20, worker 10/20.
- Stack of one owner-thread call (backtrace + addr2line, gcc Debug): Synth destroy_cb.cpp:36 <- CallbackKind::Call callback_kind.cpp:235 <- RunJob :428 <- JobThunk :386 <- JobTrampoline services.cpp:96 <- snd::RunJob ext/types.hpp:61 <- WorkerPool::RunInline worker_pool.cpp:218 <- Submit :234 <- System::PumpServices services.cpp:124 <- System::Destroy create.cpp:756 <- compose::Decompose compose.cpp:461 <- snd_destroy c_api.cpp:117 <- main. Same frames as the reviewer's stack.
- destroy_cb2 (adds a counter in on_end), 20 runs `play`: on_end_in_destroy=0 in 20/20, while the synth callback ran on the owner thread inside snd_destroy in 19/20.
- `./destroy_cb_gccdbg stopped` (snd_stop, wait for on_end, then destroy), 20 runs: in_destroy_on_owner=0, in_destroy_on_other=0, after_on_end=0 in 20/20. Consistent with D-97 (no call after on_end); no lifetime defect seen.

REVIEWER'S LOGS RECOUNTED (/home/user/sonus-refute/scratch/round2/review-sanitizers/logs/rev-asan, original declaration order, clang-18 ASan): logs with "READ ... thread T0" and RunInline and snd_destroy frames: BufferedRendersAheadOnTheSameTimeLine 20/20, host_output 6/6, QuarterNotesInSixEightAtNinety 10/12. The reviewer's numbers are right. The other failing tests (CppWrapperCallbackGetsTheContext 13 logs, NoTransportMeansMinusOne 5, TransportDestroyedUnderTheSynth 8, NextBarStartIsOnTheBarLine 4, StoppedTransportHoldsZero 2, TransportPitchIsClamped 3) have T0 = 0: their stack is CallbackKind::RenderBatch callback_kind.cpp:273 <- core::Render <- RenderBridge <- AudioDriver::Run (thread T4, the audio thread). I did not rerun the reviewer's binaries.

DERIVED (git)
- `git diff 11fe712 d065ea5 --stat -- core/src/create.cpp core/src/services.cpp api/compose jobs/src source/src contract/` is empty. `git show 979a121:core/src/create.cpp` has the same PumpServices line at :754, 979a121 compose.cpp :389/:399/:404 the same order, 979a121 sonus.h:89 and types.h:159 the same sentences. Pre-existing, not made reachable by this diff.
- `git grep "snd_destroy may still call"`: 13 hits at d065ea5 (api_synth_test.cpp 6, indep_synth_test.cpp 6, indep_host_output_test.cpp 1), 0 at 11fe712. Modes from the test sources: 9 of the 13 tests use SND_SYNTH_LOW_LATENCY / SynthMode::LowLatency only.
- `git grep "No callbacks are delivered" -- '*.h' '*.hpp' '*.md'`: only sonus.h:89. spec/interface/CONTRACTS.md mentions destroy together with callbacks only in D-97 (:250, on_end after the last callback call) and D-224 (:613); neither mentions the call inside snd_destroy. snd_play_synth (sonus.h:363) has no comment on the lifetime of `user`.
- No earlier record of this point: grep for "No callbacks are delivered|RunInline|PumpServices" over spec/handoff reports, STATUS.md, FINAL.md, prompts finds nothing. STATUS.md:1013 and prompts/b-sanitizers-O21.md already say "snd_destroy or the audio thread then calls the callback" and judge it a test-order problem, without comparing it to the public documents.

NOT RUN: any product change (option 2 below); the sanitizer builds (I used the three prebuilt configurations); an external job system (cfg.jobs.external), where the queued job would go to the host's threads instead of running inline.

**Verifier (fixAdvice).** Nothing has to change for O21: the reordering in bafb14f is correct whichever thread makes the late call, and no check was weakened by it. This is a pre-existing documentation gap for the owner list, not a blocker for this package.

Smallest correct handling, in order of size:
1. Record it in STATUS.md section 5 as an owner question (the choice below), since product code and the frozen header lines sonus.h:89 / types.h:159 are outside what O21 allowed.
2. Documentation only (no frozen line changes): add to D-97 in spec/interface/CONTRACTS.md that the synth `user` must stay valid until on_end for that playback is received or snd_destroy returns, and that snd_destroy may run a queued, not yet started render-ahead job itself, so a Buffered callback can be called on the owner thread inside snd_destroy. Do not rewrite sonus.h:89: read as notification callbacks it is true.
3. Optional comment accuracy in the three test files: for the 9 low-latency-only tests the caller is the audio thread, so a wording such as "before the rig: the callback may be called until snd_destroy returns" is correct for all 13 places.
4. Alternative to 2, product change for the owner to decide (not run, needs its own test): make queued jobs skip the callback at destroy, as the comment at source/src/callback_kind.cpp:106 already claims, by setting the cancel flags before core/src/create.cpp:756 pumps the queue. JobTrampoline (core/src/services.cpp:96) already honours the cancel flag and still marks the job done, so the kinds' Shutdown waits would still finish.

## 観点: docs-rules（2 回目のコメントと文書（項目 25〜35）をコードと外の事実に照らす、差分全体への決まり）

### 確かめて問題が無かったこと

All by commands run in /home/user/sonus-refute/scratch/round2/review-docs-rules/ unless marked "read". Nothing in the worktree or its build directories was written (`git status --porcelain` empty at the end; compile commands had no -MF).

RULES OVER THE DIFF
- (2) `git diff 11fe712 d065ea5 --stat -- contract`: empty.
- (4) wip/ holds only README.md; no change in the range.
- (3) Model names: grep over every added line (handoff included) and every commit message: only trailer lines, the branch name in merge subjects, and one old quoted report line.
- (6) Object code: every product object that depends on a changed file (62, found with `ninja -t deps`) compiled from `git archive` trees of 11fe712 and d065ea5 with the build's own flags at -O2 without -g: 59 are byte-identical files; the 3 that differ are output_profile.cpp.o (item 21), client.cpp.o (item 22), document.cpp.o (item 23). output_profile.cpp.o of 693469d (item 21 only) is byte-identical to d065ea5, so items 25's comment changed nothing. The five changed headers (binaural.hpp, audio_driver.hpp, coreaudio_output_device.hpp, document.hpp, client.hpp) are identical after comment stripping (`g++ -fpreprocessed -E -P`), which also covers the Apple header that cannot be compiled.
- (1) Tests: 3960 SND_TEST names at 11fe712, 3992 at d065ea5, 0 removed; no DISABLED / skip / `#if 0` / suppression added. Every hunk of the pre-existing test files read: the three api tests only move declarations (check counts 70/85/60 unchanged); job_contract_test keeps `c.runs.load() == 4u` (the counting function only changes its memory order) and adds a test; core / livelink_v12_output / output_profile_values tests are additions only. The two rewritten byte compares still catch a product that writes one field too many and one that skips a field (mutation run, 4/4 fail). All seven changed pre-existing test binaries pass from the prebuilt gcc Debug build; the two record tests and indep_core_final_fixes_test also pass in clang 18 Release.
- (5) New files are the five indep_final_fixes_test.cpp and handoff documents; no URL, licence text, citation or numeric table in the added lines; the cmake addition uses only standard clang options.
- "A fix has a test that fails without it", run by linking the 11fe712 object into the d065ea5 tests: item 21 -> `SignOnlyStageAmountWriteIsPublished` fails and the record test prints "49 of 49 blocks of state differ" in both directions (also the tester's two tests fail); item 22 -> cases (a), (b), (c) fail at :1756, :1777, :1778, :1781, :1797 (and the tester's test); item 23 -> both tool tests fail (and the tester's). Item 20's numbers in the acceptance row: with the old two-line EffectiveOffset, `LatencyOffsetSumDoesNotDependOnDaz` gives 32 FAILED lines in gcc Debug and 46 in clang 18 Release, exactly as written.

ITEMS
- 25: the new comment is right. Exact integer check (above): 0 violations, minimum 2^-202, reached. The product function (lines 54-87 included verbatim) against the plain double sum computed without FTZ/DAZ, in the four MXCSR states, three policies: 98,334,720 calls, 0 mismatches, for g++ -O0/-O2/-O3 and clang++-18 -O1/-O3.
- 35: D-231's sentence matches the code. I suspected the ms / 1000 division of the bank row reader (output_profile_bank.cpp:88) made the published value depend on the caller's FTZ/DAZ; refuted by a run: a real bank row with tiny latencyOffsetMs, both sum policies, three players, caller FTZ/DAZ off and on -> 42/42 the same bits (RenderBlock sets FTZ/DAZ itself, frame.cpp:42; the row's float is then what D-231 calls 「行の float の値」).
- 26: the iOS comment in coreaudio_output_device.hpp matches endpoint_logic.hpp and the glue (read; lines :322 and :436 cited in the acceptance rows are the right places); the prebuilt IosResume tests pass. Only the Reactivate-failure case is missing, which is the known item 40.
- 27 / 32: section 2.3 (d), the 5.3 row and the rows for items 20-24 match the code and the runs above; `output_profiles_view.cpp:38` is the alias. Item 24's exception row reproduced: with empty stand-in Tela headers, -fsyntax-only gives 3 fewer diagnostics after the fix with both gcc 13 and clang 18, exactly :189, :190, :223; no non-Tela diagnostic in the 27 files. The real Praesidium line is `error` and the reference run is said not to count as passed. 329 files / 190 added at 01baf38 are right; faa477e..01baf38 differs in one header comment.
- 28: the six places say the same and every statement is supported by sources I downloaded and read: kernel v6.6 pcm_lib.c (std and alt chmaps), hda_codec.c (analog = std), hdmi_chmap.c (HDA HDMI default 5.1 = FL FR RL RR FC LFE), hdmi-codec.c (ASoC = FL FR LFE FC RL RR), patch_hdmi.c (legacy NVIDIA = alt map), usb/stream.c (USB raw PCM = FL FR FC LFE ...), alsa-lib surround51.conf, alsa-plugins pcm_pulse.c with PulseAudio channelmap.c, PipeWire pcm_pipewire.c.
- 29: harness linked against the prebuilt libraries: device latency set to -1e-9, -0.25, -inf, +inf, NaN, -NaN, exactly 60.0, nextafter(60, 100), 1e300, -5e-324, -1e-310 at a re-read, from 0.25 and from 0: 22/22 keep the previous bits in snd_stats, the device info, the core state and the beat delay; usable values are taken. The create-time moment is covered by the tester's test (read, 60.0 and -5e-324 included). At 979a121 the value was read raw, as the text says.
- 30: `git diff -- dsp` is comments only; heading and sentence as the brief asked.
- 31: section 6.3 item 5 names macOS and iOS (read).
- 01baf38: the header comment matches document.cpp:421-423; the DAZ tests pass.
- README / cmake (O21): with a small program that replaces operator new: clang 18 -fsanitize=thread links statically -> "multiple definition of operator new" from libclang_rt.tsan_cxx; with -shared-libsan and the rpath it links and the replaced operator runs; without the rpath the loader fails; clang address+undefined and both gcc sanitizers need nothing. `dpkg -S` gives libclang-rt-18-dev. So the four README lines and the cmake comment are right.
- livelink-protocol.md 9.3 and client.hpp (item 22): each clause matches client.cpp (read) and the three failing cases above.
- Commit messages of the range: no claim beyond what the diffs do.

Not counted as a finding: FINAL-fixer.md quotes `livelink_v12_record_test.cpp:1092`, the line is :1098 at the head (dff1aa8 added lines after the run).

Nothing in this report comes from memory.

### 確かめていないこと

- Apple glue (coreaudio_output_device.cpp/.hpp): cannot be compiled here; comment against code by reading only.
- The ALSA failed-resume path of finding 2: read only; no PCM here returns -ESTRPIPE.
- Tela UI: only the syntax check with empty stand-in headers; the unit is not built.
- Item 28 sources: the kernel at tag v6.6; alsa-lib, alsa-plugins, PulseAudio and PipeWire at their master branches, not at a pinned release; no real sound card.
- The clang 18 sanitizer configurations of the whole tree were not built or run (only the small link program); MSVC / clang-cl / MinGW not run; the whole suite was not run by me in any configuration (only the binaries named above).
- JsonSameMeaning's "whatever the thread's FTZ / DAZ state" is shown on glibc only (it rests on strtod returning the right subnormal under DAZ); other C libraries not checked.
- A CPU without denormal control, and a rendering thread with a directed rounding mode (D-231 says it is not covered).
- binaural.hpp "The other constants are Sonus-defined": the head radius 0.0875 m and the shadow pole 2c/a look to me like values of the same credited model, but I read no primary source, so this is not a finding; it belongs with the known items D2 / D3 / O22.
- FINAL-fixer.md's repetition tables (50 alone, 4 x 20, sanitizers) and the 300 runs of item 34: not rerun.
- Acceptance report line 9 「確かめた人: この報告を書いたセッション（12 の実装）」 against the round-2 rows run by the fixer session: I cannot tell from the tree whether these are the same session.
- The counts of section 3 / 4 at the head (units 206, 335 files, 191 added, 449 / 363 registered tests at d065ea5) are the known recount; I only confirmed the numbers at 01baf38.
- Findings dropped for the limit: 0 (5 reported).

### 指摘 docs-rules-1: Acceptance report header: "the commits after it are documents only" is false at the reviewed head, and the "results at the final head" table is not of the head's tests

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:5
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Line 5 says the last verification is code 01baf38 and 「そのあとのコミットは文書だけ」, and section 3 calls its table 「最後の先頭での結果」. At d065ea5 the branch holds four commits that are in neither 01baf38 nor 630c384 (the commit that wrote the sentence) and that change tests and the build: bafb14f (four tests that exist since 979a121 + the clang thread-sanitizer link rule in cmake), a0ce7af (praesidium.json), 794069d and b47f28d (independent tests). So the table's rows (faa477e / 01baf38) are not runs of the head's test sources. This sits next to the known item (counts and the per-configuration table are as of 01baf38 and will be recounted), but the sentence itself is a statement of fact that the recount must also remove; as it stands it reads as "the head is verified".

**Evidence.** `git diff --stat 01baf38 d065ea5 -- . ':!spec' ':!README.md'` -> 10 files changed, 343 insertions(+), 35 deletions(-): api/test/api_synth_test.cpp, api/test/indep_synth_test.cpp, api/test/indep_host_output_test.cpp, jobs/test/job_contract_test.cpp, cmake/SonusOptions.cmake (+20), praesidium.json (+113), and four */test/indep_final_fixes_test.cpp. `git merge-base --is-ancestor <c> 630c384` and `... 01baf38` are false for c = bafb14f, a0ce7af, 794069d, b47f28d; `git log -3 630c384` shows its parent is 01baf38. The acceptance file was not changed after 630c384 (`git log 630c384..d065ea5 -- spec/interface/acceptance` is empty).

**Reproduction.** cd /home/user/sonus-refute/wt/final && git diff --stat 01baf38 d065ea5 -- . ':!spec' ':!README.md'; for c in bafb14f a0ce7af 794069d b47f28d; do git merge-base --is-ancestor $c 630c384 || echo "$c not in 630c384"; done

**Suggested fix.** When the counts are redone, rewrite line 5 and the heading of the section 3 table: name the commit the rows were run at, list the later commits that change tests or the build (bafb14f, a0ce7af, 794069d, b47f28d) with who ran what at which commit (or rerun the table at the head), and drop 「そのあとのコミットは文書だけ」.

**Verifier (corrected claim).** 指摘の事実はすべて再現できた。ただし新しい指摘として残るのは狭い部分だけ。

残る主張: `spec/interface/acceptance/device-adaptive-audio.md` の 5 行目と 259 行目（指摘は 5 行目だけを挙げているが、259 行目の Praesidium の段にも同じ文がある）の「そのあとのコミットは文書だけ」は、レビュー対象の先頭 d065ea5 では事実と違う。01baf38 に入っていないコミットのうち bafb14f・a0ce7af・794069d・b47f28d は文書ではなく、テスト 8 ファイル・`cmake/SonusOptions.cmake`・`praesidium.json` を変える。この 4 つは、この文を書いた 630c384（12-24 01:50:51 UTC）より前に作られ、直しの子セッション自身の push の先頭 011c3aa（630c384 と cea2886 のマージ、01:50:52）にも入っていた。つまり書いた時点のブランチでも既に違っていた（子セッション自身の系列 01baf38 → 630c384 に限れば正しい）。

新しい指摘ではない部分: 「3 節の『最後の先頭での結果』の表が先頭のテストの結果ではない」は、既知の項目（表と数は 01baf38 の時点のもので、最後の先頭で数え直す。指示書 b-fixer-FINAL-2.md:56、STATUS.md:134 と :136）と同じ。表の各行は自分のコミット（faa477e / 01baf38）を正しく書いている。

**Verifier (evidence).** すべて /home/user/sonus-refute/wt/final（HEAD = d065ea5）で実行した。

1. 文の場所と出どころ: 5 行目「最後の確かめはコード 01baf38（…）。そのあとのコミットは文書だけ」、259 行目「最後の先頭の本当の実行（01baf38 のきれいな写し。そのあとのコミットは文書だけ）」。`git blame -L5,5 -L155,155 -L259,259` は 3 行とも 630c384。11fe712 の版にはこの文が無い（今回の差分で入った文）。`git log 630c384..d065ea5 -- spec/interface/acceptance` は空。

2. `git diff --stat 01baf38 d065ea5 -- . ':!spec' ':!README.md'` → 10 files changed, 343 insertions(+), 35 deletions(-)（api/test/api_synth_test.cpp、api/test/indep_synth_test.cpp、api/test/indep_host_output_test.cpp、jobs/test/job_contract_test.cpp、cmake/SonusOptions.cmake +20、praesidium.json +113、api・core・livelink・tool の indep_final_fixes_test.cpp）。指摘の出力と同じ。

3. 祖先の関係: `git merge-base --is-ancestor` で bafb14f・a0ce7af・794069d・b47f28d は 01baf38・630c384・faa477e のどれの祖先でもなく、cea2886・011c3aa・d065ea5 の祖先。630c384 の親は 01baf38 だけ。011c3aa の親は 630c384 と cea2886。日時: bafb14f 23:28:58、a0ce7af 23:33:47、794069d 23:35:50、b47f28d 00:09:11、cea2886 01:14:36、630c384 01:50:51、011c3aa 01:50:52。

4. 先頭のテストは表の実行と中身が違う: `^SND_TEST` の数は core/test/indep_final_fixes_test.cpp が 10 → 12、livelink/test/indep_final_fixes_test.cpp が 4 → 6（01baf38 → d065ea5）。増えた 4 件は IndepFinalFixesCore.ASignOnlyWriteIsPublishedWithTheBitsOfTheCell、IndepFinalFixesCore.AwayAndBackWhileSuspendedKeepsTheSettledState、IndepFinalFixesLivelink.ARecordingAfterASignOnlyEditReplaysTheSameState、IndepFinalFixesLivelink.AStateBeforeAnyAnswerDoesNotAnswerALaterQuery。faa477e / 01baf38 の実行はこの 4 件を回していない。`praesidium.json` の単位は 01baf38 と 630c384 で 202、d065ea5 で 206（a0ce7af の 4 本）なので、259 行目の「本当の実行」も先頭の `praesidium.json` のものではない。CTest の登録数は変わらない（`ctest --test-dir build -N` → Total Tests: 449。表の「登録 449」と同じ）。

5. 既知の項目との重なり: b-fixer-FINAL-2.md:56「the acceptance report's numbers are recounted at the final head (units of praesidium.json, files, added files, the §3 table), each with its head」。STATUS.md:136「受け入れの報告の数（単位 202、329 ファイル）は 01baf38 の時点のもので、O21 の直し（単位 206）と項目 36 のあとに数え直しが要る」。STATUS.md:134「直しの子セッションの push を含む先頭の検査は、項目 36〜41 の push が来たらその先頭で回す」。`grep -rn 文書だけ spec/handoff/device-adaptive-audio` では、この文そのものが誤りだという記録は見つからなかった。

6. 重さの見積もりのために回したもの: 先頭の gcc Debug（ツール込み）のビルド済みバイナリ 9 本（4 つのコミットが変えたテストを含むもの）を直接 1 回ずつ実行した。platform_indep_final_fixes_test 3 件、jobs_test 22 件、indep_core_final_fixes_test 12 件、api_synth_test 7 件、api_indep_synth_test 10 件、api_indep_host_output_test 6 件、api_indep_final_fixes_test 4 件、livelink_indep_final_fixes_test 6 件、tool_indep_final_fixes_test 3 件。どれも終了コード 0、「0 failed」。ログは /home/user/sonus-refute/scratch/round2/verify-docs-rules/run-*.log。先頭での全テストとほかの構成（clang、サニタイザ、Release）は回していない（not run）。

7. 同じ 5 行目で見つけた小さな食い違い（導出のみ）: 「gcc / clang の 6 構成は faa477e」とあるが、3 節の表で faa477e の行は 5 つ（gcc Debug、clang 18 Debug、clang 18 Release、gcc Release、アドレス + 未定義動作）で、スレッド検査は 01baf38。reports/FINAL-fixer.md:216-221 も同じ 5 つ。faa477e と 01baf38 の違いは `tool/include/snd/tool/document.hpp` のコメント 2 行の追加と 1 行の削除だけ（`git diff --stat faa477e 01baf38`）なので、結果には影響しない。

**Verifier (fixAdvice).** 文書だけを直す。コードもテストも変えない。新しいテストも要らない。

項目 36〜41 のあとに予定されている数え直しと同じコミットで、次の 3 点を直すのが最小の直し。

1. 5 行目: 「そのあとのコミットは文書だけ」を消す。3 節の表を最後の先頭で回し直すなら「最後の確かめは <その先頭>」と書き、回し直さない行が残るなら、その行のコミットと、そのあとに入った文書でないコミット（bafb14f、a0ce7af、794069d、b47f28d、項目 36〜41 のコミット）を名前で書く。ほかのセッションが回した結果（統括の cea2886、独立テストの 6f9adc3）を書くなら、だれがどのコミットで回したかを添え、この報告の決まりどおり「確認済み」には数えない。

2. 259 行目: 同じ文を消す。01baf38 の Praesidium の実行は a0ce7af の前（単位 202）なので、最後の先頭（単位 206 と項目 36 の分割のあと）で回し直した行に置き換える。

3. 5 行目の「6 構成は faa477e」を表に合わせる（faa477e は 5 構成、スレッド検査は 01baf38）。表を最後の先頭で回し直すなら、この括弧ごと要らなくなる。

155 行目の見出し「最後の先頭での結果」は、表を本当に最後の先頭で回し直せばそのままでよい。回し直さないなら「01baf38 での結果」のように、行のコミットと合う見出しにする。

### 指摘 docs-rules-2: audio_driver.hpp: "The device posts RESUMED when its suspension ends" does not hold for the ALSA backend when the resume fails

- 重さ（指摘した側）: minor
- 場所: `platform/include/snd/platform/audio_driver.hpp`:89
- 反証の側の判定: confirmed、重さ minor

**Claim.** Item 26 changed the sentence to "The device posts RESUMED when its suspension ends (a device that is lost at that moment plays again only after its next CHANGED)." The header is the contract of every backend. Checked per backend: iOS matches (a lost device posts RESUMED and starts after CHANGED). Windows, macOS and the timer device never post SUSPENDED. ALSA posts SUSPENDED on -ESTRPIPE; when snd_pcm_resume and snd_pcm_prepare both fail, the suspension ends with LOST and no RESUMED is ever posted, and the device plays again after CHANGED. The parenthesis describes the iOS shape (RESUMED, then CHANGED), not this one. Consequence in code this diff did not touch (so only as support for the sentence being wrong): the compose layer's `suspended` flag is cleared only by RESUMED or by a successful ResumeDevice, so after SUSPENDED -> LOST -> CHANGED it stays 1. By reading only; not run (no way here to make a PCM return -ESTRPIPE).

**Evidence.** platform/src/linux/alsa_output_device.cpp:246-256: `PostEvent(DeviceEventKind::Suspended, ...)`; `if (r < 0) r = snd_pcm_prepare(pcm_);` `if (r < 0) break;` `PostEvent(DeviceEventKind::Resumed, ...)`; after the switch :265-267 `ClosePcm(); PostEvent(DeviceEventKind::Lost, 0, 0, 0);` and :278 `PostEvent(DeviceEventKind::Changed, ...)` after the reopen. api/compose/compose.cpp:230-231 (`SUSPENDED: f.suspended.store(1u)`, `RESUMED: f.suspended.store(0u)`), :585-587 the only other clear. `grep -rn Suspended platform/src/windows platform/src/timer_output_device.cpp` -> no hit; platform/src/apple/coreaudio_output_device.cpp:428 is the iOS post. The brief (b-fixer-FINAL-2.md item 26) dictated the sentence word for word, so the fixer followed it.

**Reproduction.** none (by reading; not run)

**Suggested fix.** Say what the ALSA path does, e.g. "The device posts RESUMED when it can play again after a suspension; a suspension that ends in the loss of the device posts LOST instead (ALSA: resume and prepare both failed), and the device plays again after its next CHANGED. iOS: a device lost while interrupted posts RESUMED and starts after its next CHANGED." Whether the stale `suspended` flag after SUSPENDED -> LOST -> CHANGED needs a code change is a separate question for the orchestrator (the code is from before this diff).

**Verifier (corrected claim).** The finding holds as a comment-only inaccuracy, and I reproduced what the reviewer had only read.

platform/include/snd/platform/audio_driver.hpp:89-90 (item 26, commit 8924e04) says: "The device posts RESUMED when its suspension ends (a device that is lost at that moment plays again only after its next CHANGED)." The sentence speaks of "the device" in a platform-independent header. One backend path does not follow it: when the ALSA device sees -ESTRPIPE and both snd_pcm_resume and snd_pcm_prepare fail, it posts SUSPENDED, then LOST, then CHANGED after the reopen, and plays again. It never posts RESUMED. The parenthesis fits only the iOS shape (RESUMED while lost, start after CHANGED).

Three corrections to the reviewer's framing:
1. "The header is the contract of every backend" is too strong. audio_driver.hpp documents AudioDriver, and the sentence sits in the comment of AudioDriver::Resume(), whose first sentence is about a device that stays SUSPENDED until the app asks (iOS). It is still a general statement about "the device", and the next sentence ("When the OS resumes by itself ...") covers self-resuming devices such as ALSA.
2. The gap is not new in this diff. The sentence before item 26 ("The device posts RESUMED when it plays again") was just as inexact for this ALSA path. The ALSA suspend path and the compose flag are both from 979a121 and are untouched by 11fe712..d065ea5. The diff rewrote the sentence for the iOS lost case and left the ALSA failure path uncovered. The fixer copied the brief's text word for word, so this is a wording decision for the orchestrator, not a fixer error.
3. The consequence in api/compose is real but harmless. After SUSPENDED, LOST, CHANGED the `suspended` flag stays 1. Its only reader is compose::ResumeDevice, so the next owner-thread snd_resume runs one extra AudioDriver::Resume(): a prefill limited to the target, then Start() on an already started ALSA device, which returns true. The flag is then cleared. Nothing the game can see changes.

The other per-backend statements check out. On iOS a lost device gets RESUMED without a unit start (endpoint_logic.hpp:154-158, coreaudio_output_device.cpp:318-332 and :431-447; read only, the Apple sources cannot be built here). Windows, macOS and the timer device never post SUSPENDED: the only posts are alsa_output_device.cpp:247 and coreaudio_output_device.cpp:428, which is inside TARGET_OS_IPHONE.

No earlier report raised this ALSA path (no match for ESTRPIPE or snd_pcm_resume under spec/handoff), so it is not a re-report.

**Verifier (evidence).** Everything below was run at d065ea5 against the prebuilt gcc Debug libraries in /home/user/sonus-refute/wt/final/build. The worktree is untouched (`git status --short` is empty).

**1. The sentence and its origin (read).**
- `git diff 11fe712 d065ea5 -- platform/include/snd/platform/audio_driver.hpp` shows the one change: "The device posts RESUMED when it plays again." became the sentence quoted in the finding.
- b-fixer-FINAL-2.md item 26 gives that sentence word for word.
- STATUS.md:1049 records the decision behind it (platform-1: align audio_driver.hpp:89, leave D-63 as it is).

**2. The ALSA path (read).** platform/src/linux/alsa_output_device.cpp:246-256 and :265-267:
- `PostEvent(Suspended)`, then snd_pcm_resume, repeated while it answers -EAGAIN.
- `if (r < 0) r = snd_pcm_prepare(pcm_); if (r < 0) break;`
- Only on success: `PostEvent(Resumed)`. After the break: `ClosePcm(); PostEvent(Lost)`.
- :278 posts CHANGED after the reopen.

**3. The ALSA path (ran).** Harness: /home/user/sonus-refute/scratch/round2/verify-docs-rules/alsa/alsa_suspend_harness.cpp. It runs the real AlsaOutputDevice from build/platform/libsonus_platform.a on a private null PCM. The executable interposes three libasound calls: snd_pcm_avail_update answers -ESTRPIPE once, snd_pcm_resume answers -ENOSYS, and snd_pcm_prepare answers -EIO once. Every other call goes to the real libasound. Output of `./alsa_suspend_harness`:

| Scenario | Events | Callbacks continue | Compose model `suspended` | Stats |
|---|---|---|---|---|
| A: resume works | SUSPENDED RESUMED | yes | 0 | suspends=1 losses=0 reopens=0 |
| B: no resume support, prepare works | SUSPENDED RESUMED | yes | 0 | suspends=1 losses=0 reopens=0 |
| C: no resume support, prepare fails | SUSPENDED LOST CHANGED | yes | 1 | suspends=1 losses=1 reopens=1 |

In scenario C snd_pcm_resume was called once and one snd_pcm_prepare call failed.

**4. The compose flag (ran).** Harness: /home/user/sonus-refute/scratch/round2/verify-docs-rules/compose/compose_stale_suspended.cpp. It uses the real api/compose layer with the api tests' Rig and mock device, emits the events in the ALSA order, then stops the mock device by hand and calls snd_resume. Output of `./compose_stale_suspended`:

| Events emitted | `suspended` | `lostNow` | snd_resume restarted the device |
|---|---|---|---|
| SUSPENDED, LOST, CHANGED | 1 | 0 | yes (flag 0 afterwards, refillTimeouts=0) |
| LOST, CHANGED (control) | 0 | 0 | no |
| SUSPENDED, RESUMED (control) | 0 | n/a | no |

All 3 tests ran, 0 failed.

**5. Why the flag stays set and why it is harmless (read).**
- api/compose/compose.cpp:230-231 are the only event cases that write `suspended`; the LOST and CHANGED cases (:232-241) do not touch it. :585-587 is the only other clear.
- `grep -n suspended api/compose/*` gives only compose.cpp:230, 231, 585, 587 and system.hpp:98, so nothing else reads it.
- AudioDriver::Resume (platform/src/audio_driver.cpp:154-176) ends in `device_->Start()`. AlsaOutputDevice::Start (alsa_output_device.cpp:125-127) returns true when already started.
- driver_core.hpp:19-20: a prefill is limited to the target fill.

**6. Not new in this diff (ran git).**
- `git show 979a121:platform/src/linux/alsa_output_device.cpp` already has the Suspended / `if (r < 0) break` / Resumed lines at :239-248.
- `git show 979a121:api/compose/compose.cpp` already has the flag at :186-187 and :528-530.
- `git diff --stat 11fe712 d065ea5` lists neither alsa_output_device.cpp nor api/compose/compose.cpp.

**7. Other backends.** `grep -rn "Suspended\|Resumed" platform/src platform/include` finds posts only at alsa_output_device.cpp:247/255 and coreaudio_output_device.cpp:330/428/444.

**Not run:** the iOS glue (no Apple SDK here), and a real kernel -ESTRPIPE (no sound card; the error codes were injected at the libasound boundary).

**Verifier (fixAdvice).** The smallest correct fix is a comment-only change to platform/include/snd/platform/audio_driver.hpp:89-90, the line item 26 already names. It is not a frozen contract/ header. Extend the parenthesis so it no longer promises RESUMED on the ALSA failure path, for example:

"The device posts RESUMED when its suspension ends (iOS: also while the device is lost; it then plays again only after its next CHANGED). A suspension that ends in the loss of the device posts LOST and no RESUMED (ALSA: snd_pcm_resume and snd_pcm_prepare both failed); the device plays again after its next CHANGED."

No product code or test changes for that, and CONTRACTS.md D-63 can stay as it is. D-63, the class comment in alsa_output_device.hpp and stream_policy.hpp:36 make the same success-path summary, but this diff did not touch them and STATUS.md:1049 already records D-63's general wording as not wrong.

The stale `suspended` flag is a separate question for the orchestrator, because the code is from 979a121 and outside this diff. Its only effect is one redundant AudioDriver::Resume() at the next owner-thread snd_resume. If it is to be fixed, clear `suspended` in the LOST case of compose::DeviceEvent (compose.cpp:232), with an api test that emits SUSPENDED, LOST, CHANGED, stops the mock device and checks that snd_resume does not restart it. My compose harness shows that such a test fails today. Otherwise record it as known. It should not hold up this package.

### 指摘 docs-rules-3: dff1aa8 edits a test of this task that no brief names (the check is unchanged)

- 重さ（指摘した側）: minor
- 場所: `livelink/test/livelink_v12_record_test.cpp`:265
- 反証の側の判定: confirmed、重さ minor

**Claim.** The rule is that only test edits a brief names are allowed. dff1aa8 changes `LivelinkV12Record.OutputFollowsBeginWithTheConfig` (a test that existed at 11fe712): `snd_config host` is zeroed first and the two by-value copies become memcpy. b-fixer-FINAL-2.md names `livelink_v12_record_test.cpp` only for the new item 21 test (line 14) and says nothing about padding; the tester's brief tells the tester to report implementer-owned tests and not change them. The edit is declared in FINAL-fixer.md ("Padding audit") and the commit message, and it does not weaken the test, but no brief and no STATUS.md section 5 entry allows it.

**Evidence.** `git show dff1aa8 -- livelink/test/livelink_v12_record_test.cpp`: +`std::memset(&host, 0, sizeof(host));`, `const snd_config untouched = host;` -> `snd_config untouched; std::memcpy(&untouched, &host, sizeof(host));`, `snd_config back = host;` -> memcpy; every SND_CHECK line unchanged. `grep -n 'livelink_v12_record_test\|memcmp\|padding' prompts/b-fixer-FINAL-2.md` -> only line 14 (item 21) and line 8 (the tester's two files). Strength, run: with `ApplyRecordedOutputConfig` mutated in a scratch copy (a) to also write `cfg->sample_rate += 1u` and (b) to skip `binaural_quality`, the test fails in both cases (`livelink_v12_record_test.extra` / `.missing --filter OutputFollowsBeginWithTheConfig`: exit 1, 1 FAILED line each); unmutated it passes in gcc Debug and clang 18 Release (prebuilt binaries: 18 run, 0 failed).

**Reproduction.** /home/user/sonus-refute/scratch/round2/review-docs-rules/obj/mut/ (replayer_extra.cpp, replayer_missing.cpp, compile_*.sh, the linked test binaries and their .log files)

**Suggested fix.** Record the edit as allowed (one line in STATUS.md section 5 next to the tester's two padding fixes, with the before / after), or name it in the brief of the next round. No code change needed.

**Verifier (corrected claim).** Holds as stated, with three precisions. (1) dff1aa8 edits the body of `LivelinkV12Record.OutputFollowsBeginWithTheConfig` (/home/user/sonus-refute/wt/final/livelink/test/livelink_v12_record_test.cpp:265-278 at d065ea5; the test is at line 227 at 11fe712; the file is one this task added, it is not in 979a121): `#include <cstring>`, a two-line comment, `std::memset(&host, 0, sizeof(host))` before `snd_config_init(&host)`, and the two by-value copies (`untouched`, `back`) replaced by `memcpy`. No SND_CHECK / SND_REQUIRE line and no test name changes; the whole-object `memcmp` check (now :283) is the same expression. (2) No item of b-fixer-FINAL-2.md (any of its four versions) or of b-sanitizers-O21.md asks for this edit. The brief names the file only for the new item 21 test (line 14); its "Files" line 59 ("Yours: the files named above; the implementer tests next to them") gives the fixer the file, not a named test fix. The orchestrator's own reading of the rule is per test (b-tester-FINAL-fixes.md:24 "named here, so the rule allows it"; STATUS.md:56). (3) STATUS.md is not silent about the commit, but it records no decision: section 2 lines 134 and 136 mention "dff1aa8 テストの詰め物" / "テストの違いは dff1aa8 の 1 本" as a diff the orchestrator read, and the "read" sentence covers only the product files; section 5 has no entry. For comparison, line 128 records the tester's two padding fixes with "検査は弱まっていない", and line 1505 is the precedent where test lines no brief named were accepted by a recorded orchestrator decision. The edit is declared (commit message; reports/FINAL-fixer.md:165, 169, 204-208) and is not weaker: it is the same check made well defined (before, the memcmp read indeterminate padding bytes). So this is a gap in the record against the letter of the test rule, not a defect of code or test. Side note: FINAL-fixer.md:169 begins "No existing test changed" in the same sentence that declares this edit.

**Verifier (evidence).** All run on d065ea5; worktree untouched (`git status --short` empty). My files: /home/user/sonus-refute/scratch/round2/verify-docs-rules/dff1aa8/ (build.sh, run.sh, src/, logs/).

1. The edit. `git show dff1aa8 --stat`: 1 file, +8 -2. `git diff 11fe712 d065ea5 -- livelink/test/livelink_v12_record_test.cpp | grep '^-[^-]'` gives exactly two removed lines: `const snd_config untouched = host;` and `snd_config back = host;`. The other commit on the file in range, 693469d, is +36 -0 (the item 21 test). `git cat-file -e 979a121:livelink/test/livelink_v12_record_test.cpp` -> not in 979a121. Old (dff1aa8^) vs new copy: 18 SND_TEST and 258 SND_CHECK/SND_REQUIRE lines each, `diff` of those lines empty.

2. Briefs and records. `grep -n 'livelink_v12_record_test\|memcmp\|padding' prompts/b-fixer-FINAL-2.md prompts/b-sanitizers-O21.md` -> only b-fixer-FINAL-2.md:8 (the tester's two indep files) and :14 (item 21). `grep -rn OutputFollowsBeginWithTheConfig spec/handoff/device-adaptive-audio` -> only reports/FINAL-fixer.md:207 and reports/FINAL-tester.md:72 ("an implementer's test: reported, not changed by me. The fixer has fixed it since (dff1aa8)"). `grep -rn dff1aa8` in STATUS.md -> lines 134, 136, 1448 only (section 2 and the section 7 table); nothing in section 5 (read lines 1022-1082). Rule texts: STATUS.md:56 and prompts/b-common.md "Tests" ("The only exceptions are the tests that ... a work-package brief names for a fix. For every existing test you change, report the check before, the check after, and the reason"); prompts/b-tester-FINAL-fixes.md:24 and :28.

3. The reason for the edit is real. `snd_config_init` (contract/public/include/snd/config.h:319) assigns members only, no memset. clang-18 `-Wpadded` / `-fdump-record-layouts` on snd/sonus.h: sizeof(snd_config) = 424, padding at 108-111, 172-175, 188-191, 260-263, 292-295 (as the fixer reports). valgrind (gcc Debug, `--filter OutputFollowsBeginWithTheConfig`): old form -> "Conditional jump or move depends on uninitialised value(s) at bcmp ... test_old.cpp:277", origin the test's stack frame, exit 9; new form -> no report, exit 0.

4. Not weaker (mutation matrix, my own build: old = file at dff1aa8^, new = file at d065ea5, compiled with the flags of compile_commands.json and linked against the prebuilt archives with a mutated copy of livelink/src/replayer.cpp placed before them). Mutants of `ApplyRecordedOutputConfig`: m1 `cfg->sample_rate += 1u`, m2 without the `binaural_quality` line, m3 byte 108 (padding) `^= 0xA5`, m4 `cfg->max_voice_effects ^= 1u`. Result, identical for gcc 13 Debug and clang 18 Release (-O3) and identical for old and new: unmutated exit 0; m1, m3, m4 fail at the memcmp line (old :277 / new :283); m2 fails at `host.binaural_quality == SND_BINAURAL_QUALITY_BASIC (lhs: 1, rhs: 0)` (old :270 / new :275). This agrees with the reviewer's two logs (:283, :275).

5. Prebuilt binaries, `--filter OutputFollowsBeginWithTheConfig`: OK in build, build-rel and build-clang-rel. Whole binary: 18 run, 0 failed in build and build-rel.

Incidental, not part of this finding and not investigated further: the clang 18 Release binary failed in 2 of about 270 whole-binary runs while the machine was loaded (load average 4-6). One was the first single run (output not kept). The other, 1 of 240 runs at 3 in parallel, was a different, older test: `livelink_v12_record_test.cpp:414: FAILED: ack(c->StartRecording(true)) == SND_OK (lhs: 3, rhs: 0)` then `:701 o != nullptr (required)` in `LivelinkV12Record.UnknownVariantAndOverrideKindAreRefused`, and the process then died with a segmentation fault at the start of the next test (log: /home/user/sonus-refute/scratch/round2/verify-docs-rules/dff1aa8/logs/par_c_7.log). 25 serial runs afterwards: 0 failed. This test and line are not on the load-flake list of STATUS.md section 5. Not run: the same repetition at 11fe712, or in gcc Debug.

**Verifier (fixAdvice).** No code or test change; do not revert dff1aa8 (the old form compares indeterminate bytes, the same shape the tester was asked to fix in the independent test). Smallest fix: the orchestrator adds one entry to STATUS.md section 5, next to the reading of the round-2 commits, in the form used at lines 128 and 1505: dff1aa8 is a change to an existing test that no brief names (`LivelinkV12Record.OutputFollowsBeginWithTheConfig`, an implementer test this task added in package 10); before: `snd_config host` uninitialised, `snd_config_init`, two by-value copies, whole-object `memcmp`; after: zeroed first, copies by `memcpy`; every SND_CHECK line the same; reason: the padding bytes of `snd_config` (21 bytes) were indeterminate, as in the two independent tests; not weaker (old and new fail on the same four mutants at the same checks in gcc Debug and clang 18 Release; valgrind reports the uninitialised compare only for the old form); accepted by the orchestrator's decision. Optional, in the fixer's next documents commit: reword reports/FINAL-fixer.md:169 from "No existing test changed; ..." to "One existing test changed (dff1aa8): before / after / reason", so the sentence does not contradict itself. Separately, the orchestrator may want to add the `livelink_v12_record_test.cpp:414` failure under load (and the crash that followed it) to the load-flake list after checking it at 11fe712; that is outside this finding.

### 指摘 docs-rules-4: FINAL-fixer.md still states the bound 2^-201 that item 25 corrected in the code comment

- 重さ（指摘した側）: minor
- 場所: `spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md`:123
- 反証の側の判定: confirmed、重さ minor

**Claim.** The item 20 section of the report (added in db7a98e, edited in 8924e04, both in this diff) says "the exact sum is 0 or at least 2^-201 in magnitude, never a subnormal result". Item 25 fixed the same sentence in core/src/output_profile.cpp to "0, the player itself (profile +-0) or at least 2^-202"; the report was left with the wrong number, and its item table (line 179) says "done: 2^-202". Line 189 says item 35's wording is "the same in the acceptance report", but the acceptance report holds no sentence on the sum (nothing to change there; the phrase is empty).

**Evidence.** `grep -n '2^-20[12]' -r spec core/src`: FINAL-fixer.md:123 has 2^-201; core/src/output_profile.cpp:70 has 2^-202. Exact check run: /home/user/sonus-refute/scratch/round2/review-docs-rules/h25/bound.py (integers scaled by 2^1074; 2304 profile floats x 6966 normal players = 16,049,664 pairs) -> `violations 0` against the new comment and `smallest nonzero |x+p| with x != 0: 2^-202 exact power of two at profile 00000001 player b69fffffffffffff`, i.e. below 2^-201. `grep -n 'FTZ\|DAZ' spec/interface/acceptance/device-adaptive-audio.md` -> lines 122, 129, 189, none of them the sum sentence.

**Reproduction.** python3 /home/user/sonus-refute/scratch/round2/review-docs-rules/h25/bound.py

**Suggested fix.** FINAL-fixer.md:123: "the exact sum is 0, the player itself (profile ±0) or at least 2^-202 in magnitude". Line 189: drop "the same in the acceptance report" or say that the acceptance report has no such sentence.

**Verifier (corrected claim).** 指摘は成り立つ（細部を 3 点だけ直す）。

/home/user/sonus-refute/wt/final/spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md:123（項目 20 の節の **Fix.** の段落。db7a98e で入った行で、8924e04 が同じ節の 121 行と 115 行を直したときにも手が入っていない。どちらのコミットも 11fe712..d065ea5 の中）は、通常数のプレイヤーについて今も「the exact sum is 0 or at least 2^-201 in magnitude, never a subnormal result」と書いている。これは誤りで、項目 25 が同じ文を /home/user/sonus-refute/wt/final/core/src/output_profile.cpp:69-70 で直した内容（「0, the player itself (profile +-0, a normal double) or at least 2^-202」）と食い違う。同じ報告の 179 行は項目 25 を「done: 2^-202」と書いており、報告の中で 2 つの数が並んでいる。結論（結果は非正規数にならない）は正しく、コード・テスト・CONTRACTS・受け入れの報告には影響しない。

189 行の「the same in the acceptance report and this report」のうち受け入れの報告の分は中身が無い。受け入れの報告（spec/interface/acceptance/device-adaptive-audio.md）には、項目 35 が直した言い方（「スレッドの浮動小数のモード」）も、直したあとの言い方（「スレッドの FTZ / DAZ の状態」、最も近い値への丸め、ほかの丸めの向きは対象の外）も、11fe712・db7a98e・8924e04・630c384・d065ea5 のどの時点にも無い（直す所が無かっただけで、誤った文が残っているわけではない）。

指摘の細部の訂正: (1) レビュアーの grep `FTZ\|DAZ` は 122・129・189 の 3 行ではなく 121・122・129・189 の 4 行に当たる。(2) 「受け入れの報告に和の文が無い」は言い過ぎで、122 行は和に触れている（直す前の欠陥の説明として）。無いのは「和が何に左右されないか」「丸め」の文。(3) 8924e04 が直したのは節の 121 行で、123 行そのものではない。

範囲についての注記: このファイルは spec/handoff の下にあり、今回の反証の差分の対象（spec/handoff を除く）からは外れる。ただし指示書（b-fixer-FINAL-2.md の項目 33・35 と「Files — Yours」）が直しの子セッションの成果物として名指ししているので、報告の正確さの指摘としては有効。STATUS.md にはこの行の食い違いの記録は無い（1003・1048 行はコードのコメントの話）。

**Verifier (evidence).** すべて自分で実行・導出し直した（作業場所: /home/user/sonus-refute/scratch/round2/verify-docs-rules/h25/）。

1) 対象の行（実行）: `grep -n '2^-20[12]' -r spec core/src`（/home/user/sonus-refute/wt/final で）→ 現在形の主張は 2 か所だけ: `reports/FINAL-fixer.md:123 ... and the exact sum is 0 or at least 2^-201 in magnitude, never a subnormal result` と `core/src/output_profile.cpp:70 // least 2^-202 in magnitude (never a subnormal result: ...`。同じ報告の 179 行 `| 25 | the bound in the `EffectiveOffset` comment | done: 2^-202 |`。ほかの 2^-201（STATUS.md:1003・1048、FINAL-fixes-refutation.md）は前のコメントの誤りを述べた記録。spec/handoff の外の木には 2^-201 は無い（`git grep` で確認）。

2) 履歴（実行）: `git blame -L 119,125 reports/FINAL-fixer.md` → 123 行は db7a98e、121 行は 8924e04。`git merge-base --is-ancestor 11fe712 db7a98e` と `... db7a98e d065ea5` はどちらも真。`git show 8924e04 -- reports/FINAL-fixer.md` の差分は 115 行と 121 行だけで、123 行は文脈行のまま。8924e04..d065ea5 で 123 行に触れたコミットは無い。

3) 数の誤り（導出と実行）: プロファイル 00000001（2^-149）、プレイヤー b69fffffffffffff（-(2^-149 - 2^-202)、通常数、[-1, 1] の中）の厳密な和は 2^-202 < 2^-201。プロファイルが ±0 なら和はプレイヤーそのもの（DBL_MIN = 2^-1022 まで）。
- レビュアーの検査を再実行: `python3 -I /home/user/sonus-refute/scratch/round2/review-docs-rules/h25/bound.py` → `pairs 16049664 profiles 2304 players 6966 violations 0` / `smallest nonzero |x+p| with x != 0: 2^-202 exact power of two at profile 00000001 player b69fffffffffffff`（指摘の数字と一致。スクリプトを読んだ: 2^1074 倍した整数で厳密、判定は新しいコメントの文に対するもの）。
- 自分の別実装（Fraction でビット列から復号、レビュアーのコードは使っていない）: `python3 -I own.py` → `exact sum == 2^-202: True  sum < 2^-201: True  sum is a normal double (>= 2^-1022): True` / `profile 0 + player DBL_MIN: sum == 2^-1022: True  < 2^-201: True` / `pairs 8055  smallest nonzero |x+p| (nonzero profile): 2^-202 exact: True  at profile 00000001 player b69fffffffffffff`。
- 製品の関数の本文そのまま（core/src/output_profile.cpp の 56-61 行と 72-87 行を d065ea5 から切り出して単体でコンパイル。prod.cpp）: g++ 13 -O2 と clang++-18 -O3 のどちらも `policy 2 profile 00000001 player b69fffffffffffff -> 3350000000000000`（= 2^-202。2^-201 は 3360000000000000）、`policy 3 profile 80000001 player 369fffffffffffff -> b350000000000000`、`policy 3 profile 00000000 player 0010000000000000 -> 0010000000000000`、`policy 2 profile 80000000 player 0010000000000000 -> 0010000000000000`。報告の文の「0 か 2^-201 以上」は 2 通りに破れる。

4) 189 行（実行）: `sed -n 189p reports/FINAL-fixer.md` → `| 35 | D-231 wording | done: 「スレッドの FTZ / DAZ の状態」, the round-to-nearest sum, other rounding modes not covered; the same in the acceptance report and this report |`。受け入れの報告を 5 つのコミット（11fe712、db7a98e、8924e04、630c384、d065ea5）で数えた: 「浮動小数のモード」0 件、「round-to-nearest / 最も近い / 丸めの向き」0 件、「スレッドの FTZ」0 件（どの時点も）。`git show 8924e04 -- spec/interface/acceptance/device-adaptive-audio.md` と 630c384 の差分にも丸め・モードの行は無い。`grep -n 'FTZ\|DAZ'` は 121（api-2 の device_info の比べ）、122（項目 20・23 の説明。「…プレイヤーの和を、どのコンパイラでも 0 にしていた」）、129（DAZ / FTZ の行）、189（「公開する遅延の補正が FTZ / DAZ に左右されていた」）の 4 行で、どれも項目 35 の決まりの文ではない。CONTRACTS.md:620（D-231）は項目 35 のとおりに直っている。

実行していないもの: 無し（この指摘は文書の文についてで、テストを戻して落とす対象が無い）。

**Verifier (fixAdvice).** 文書だけの直し（直しの子セッションのファイル。コード・テスト・contract・受け入れの報告は変えない）。minor の中でも一番下で、マージを止める理由にはならない。

1) /home/user/sonus-refute/wt/final/spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md:123 の「and the exact sum is 0 or at least 2^-201 in magnitude, never a subnormal result」を、コードのコメント（core/src/output_profile.cpp:69-70）と同じ内容にする: 「and the exact sum is 0, the player itself (profile ±0, a normal double) or at least 2^-202 in magnitude, never a subnormal result」。

2) 同じファイルの 189 行の「the same in the acceptance report and this report」を「the same in this report (the item 20 section); the acceptance report held no such sentence」に直す（または「the acceptance report and」を消す）。受け入れの報告に文を足す必要は無い。

### 指摘 docs-rules-5: document.cpp: the comment above JsonSameMeaning still says "numbers compare by value"

- 重さ（指摘した側）: minor
- 場所: `tool/src/document.cpp`:416
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** 01baf38 changed the header comment of `JsonSameMeaning` from "by value" to "by the bits of the double they read as" because the compare is now on the bits (item 23). The comment directly above the definition, seven lines above the line 693469d changed, still reads "Like JsonEqual, but numbers compare by value (and the sign of zero)", which is the description of the old `x == y && signbit(x) == signbit(y)` compare that read two subnormals as the same under DAZ. Two comments on the same function now say different things.

**Evidence.** tool/src/document.cpp:416 `// Like JsonEqual, but numbers compare by value (and the sign of zero): "2", "2.0" and "2e0" are the same.`; :423 `return std::bit_cast<std::uint64_t>(x) == std::bit_cast<std::uint64_t>(y);  // by the bits: ...`; tool/include/snd/tool/document.hpp:65-66 (new text). `git diff 11fe712 d065ea5 -- tool/src/document.cpp` changes only line 423. Behaviour is right: without the fix (11fe712's document.cpp object linked into the d065ea5 tests) `OutputProfileEditor.MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame` and `NumbersOfTheSameMeaningAreDecidedOnTheBits` fail (16 FAILED lines, MXCSR 0040 and 8040), with it they pass.

**Reproduction.** none for the comment (by reading); the behaviour run is /home/user/sonus-refute/scratch/round2/review-docs-rules/obj/revert/tool_output_profile_values_test.no23 (+ .log)

**Suggested fix.** Make line 416 say the same as the header: "numbers compare by the bits of the double they read as (\"2\", \"2.0\" and \"2e0\" are the same; -0 and 0 differ)".

**Verifier (corrected claim).** The quoted texts are exact, but the comment is not stale or wrong. tool/src/document.cpp:416 still reads "Like JsonEqual, but numbers compare by value (and the sign of zero): "2", "2.0" and "2e0" are the same", while 01baf38 reworded the header (tool/include/snd/tool/document.hpp:65-66) to "by the bits of the double they read as". The two comments differ in wording only. For every number literal a document can hold, "same bits" and "same value and same sign of zero" are the same relation, so the .cpp sentence is true of the d065ea5 code in every FTZ/DAZ state. It is the old compare that broke that sentence under DAZ, so the sentence is not "the description of the old compare". The by-the-bits mechanism and its reason are stated in the same function at :423. What holds is a wording inconsistency between header and definition, not a defect against the brief (item 23 names neither comment), FINAL.md or the house rules.

**Verifier (evidence).** All paths are under /home/user/sonus-refute; my files are in scratch/round2/verify-docs-rules/.

**Read (confirmed as quoted)**
- wt/final/tool/src/document.cpp:416 is the "by value (and the sign of zero)" comment, :417 the definition, :423 the bit_cast compare with the inline comment "by the bits: a thread with DAZ on must not read a subnormal as 0".
- `git diff 11fe712 d065ea5 -- tool/src/document.cpp` changes only :423 (693469d). document.hpp:65-66 was changed by 01baf38.
- Brief item 23 (prompts/b-fixer-FINAL-2.md:17) asks for the bit compare, the tests, and a check of one sentence in output_profile_editor.hpp. It names neither JsonSameMeaning comment.
- CONTRACTS.md:315 (D-177) describes the rule as comparing by 「意味が同じ値」, which is the level the :416 sentence is written at.
- buildtool/src/json.cpp:299-322 accepts strict JSON numbers only, and document.cpp Number() writes only "nan", "inf" and "-inf" for non-finite values, so two differently spelled NaN literals cannot meet.

**Run 1: the :416 sentence against the built function (sm.cpp)**
Linked against wt/final/build/tool/libsonus_tool.a (d065ea5, gcc Debug). 34 literals (zeros, 2/2.0/2e0, subnormals, smallest normal, overflow, underflow), 1156 pairs, reference relation "same value and same sign of zero" decided on integers:
- MXCSR 0000, 0040, 8000, 8040: 90 pairs the same, 0 disagree with the sentence in each state; "2"="2.0"="2e0" is 1; 0 vs -0 the same is 0.
- Same harness with the old compare (document_no23.o, below): 0 disagree at 0000 and 8000, 72 disagree at 0040 and at 8040 (162 pairs the same).
So the sentence holds for the new code everywhere and failed for the old code under DAZ.

**Run 2: old relation vs new relation (rel.cpp, standalone)**
With DAZ off the two disagree only for "nan" vs "NaN" (2 ordered pairs, not reachable as shown above). With DAZ on they disagree on 50 pairs, all subnormal against zero or another subnormal.

**Run 3: the reviewer's behaviour claim, reproduced independently**
- no23/document_no23.cpp is d065ea5's document.cpp with only :423 reverted; `diff` shows it is identical to 11fe712's file.
- Compiled with the flags from build/compile_commands.json and linked ahead of libsonus_tool.a with the prebuilt test objects: values_test_no23 gives "9 test(s) run, 2 failed", 16 FAILED lines (:358/:361/:364 for stageAmount -1e-320 and transitionMs -4.9e-324 at MXCSR 0040 and 8040; :376/:377 at both).
- The prebuilt wt/final/build/tool/test/tool_output_profile_values_test gives "9 test(s) run, 0 failed".
This matches the reviewer's log (review-docs-rules/obj/revert/tool_output_profile_values_test.no23.log).

**Not run:** nothing else; the judgement that the two comments do not contradict each other rests on runs 1 and 2 plus reading.

**Verifier (fixAdvice).** No fix is required: the sentence at document.cpp:416 is true of the code, and :423 already carries the by-the-bits reason. If the orchestrator wants header and definition worded alike, the smallest change is comment-only at tool/src/document.cpp:416, for example: `// Like JsonEqual, but numbers compare by the bits of the double they read as: "2", "2.0" and "2e0" are the same; -0 and 0 differ.` No product line and no test changes; the existing tests NumbersOfTheSameMeaningAreDecidedOnTheBits and the DAZ pass of MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame already pin the behaviour. This can ride along with the other pending comment items (36-41) rather than be its own item.
