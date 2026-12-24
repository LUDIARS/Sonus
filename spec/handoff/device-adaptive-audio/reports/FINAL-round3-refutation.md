# 範囲を絞った反証（4 回目）: 結果の原文

対象のコミット: 249f7ea。基準 d065ea5、範囲は `git diff d065ea5 249f7ea`（`spec/handoff/` を除く）。中身は 4 種類: (A) 3 回目の反証の直し（項目 36〜48）、(B) 独立テストの追加（T1〜T7、seq の一周）とサニタイザの子の直し（S1〜S7）、(C) main（dd91f2f）の取り込み（3111d94 と、そのあとの 52b1e1d・9a85937・22890e4）、(D) 独立テストの子の 9a92273（情報の読み取りのテスト。範囲のあとの 1 コミットで、tests の観点に対象として足した）。項目 49（8b8c4e9）は範囲に入っていない（反証のあとに push された。統括が差分を読み、繰り返しを回した）。

観点は 5 つ。指摘は 18 件、確かめ残し（unverified）は 0。反証の側の判定は、成り立つ 15、一部だけ成り立つ 3、成り立たない 0。判定のあとの重さ: minor 16、none 2。 動かなかった観点は無い。

整理したものと統括の判断は `../STATUS.md` 5 節「範囲を絞った反証（4 回目）」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/round3/`）にあって、ブランチには入れていない。以下は反証の側が書いた原文（英語）で、統括が手を入れたのは 1 件だけ（指摘 docs-rules-5。原文がモデルの系列の名前を引用しているので、写さずに要約した）。

## 観点: code（3 回目の反証の直しのうちコード: 項目 36、42、43、47）

### 確かめて問題が無かったこと

All runs: gcc 13 Debug prebuilt binaries of /home/user/sonus-refute/wt/final/build unless said; mutations were compiled and linked only into /home/user/sonus-refute/scratch/round3/review-code/ (worktree `git status --porcelain`: 0 lines at the end).

ITEM 36 (c5f3596, tool test file split in four): old file vs the four new files: SND_TEST count 13 = 13, the sorted test names identical, SND_CHECK*/SND_REQUIRE* lines 223 = 223, every test body byte-identical (script item36/bodies.py); all four registered in tool/test/CMakeLists.txt:29-44 and in praesidium.json (one unit each); ran the four binaries: 4 + 4 + 4 + 1 tests, 0 failed.

ITEM 42 (d73c3b7, JsonSameMeaning reads numbers as the build does): no defect found. (1) Harness h42/numbers: json::Value::AsDouble over 40087 texts (400-digit literals, literals around half the smallest subnormal, 20000 random doubles) gives identical results under MXCSR 0x1F80/0x1FC0/0x9F80/0x9FC0 and under FE_TOWARDZERO/UPWARD/DOWNWARD (0 differences); AsDouble vs strtod: 32 texts refused, 0 accepted texts with other bits; FormatNumber -> AsDouble round trip and JsonSameMeaning(text, Number(d)) for about 199836 doubles under each MXCSR state: 0 failures; JsonSameMeaning over 360000 pairs: 0 differences from the stated definition, 364 differences from the old strtod form, all of the intended kind (a refused literal vs 0 / -0, overflow pairs, '+0'). (2) Document-level harness h42doc/harness: 7872 cases (41 initial literals x 16 float values x 3 OPRF members x 4 FTZ/DAZ states): 1312 sets refused with the document unchanged, 6232 rewrites, 0 bad (after a set the build reads exactly the value; the same set again adds 0 undo steps; a no-op adds 0; a change adds exactly 1); 72000 random cases: 0 bad; main's bus volumeDb through SetDefaulted: 1e-400 / -1e-400 / 2e-324 rewritten in 1 step and idempotent, `0.0`, `-6e0`, `-6.0000000000000001` kept as written with 0 steps. No endless-undo or no-op-becomes-a-step case found. (3) Revert to strtod (relinked): tool_output_profile_values_test fails at :395, :398, :401, :425-:428, tool_patch_editor_test at :230, :233, :234, tool_indep_final_fixes_test at :144, :147, :154, :157 - the fixer's claim and the item 48 row exactly. (4) main's suggester (tool/src/suggest/*, tool/preview/cli/*, tool/ui/src/suggest_view.cpp) calls neither JsonSameMeaning nor SetDefaulted / Modify / SetNumber, so item 42 does not change it; 17 tool editor/document/suggest tests pass at the head (ctest -j2: 100% of 17). (5) No document outside spec/handoff describes the comparison as strtod; document.hpp and output_profile_editor.hpp comments match the code.

ITEM 43 (7e52998, test-only seq setter): SetNextSeqForTesting is `LockGuard; seqOut = next;` and is referenced only in client.hpp, client.cpp and two test files (livelink_v12_output_test.cpp:1870, indep_final_fixes_test.cpp:604/:634); no tool or product caller. The state the tests reach (seqOut = 0xFFFFFFFF, wrapped = false) equals a real client's state after 0xFFFFFFFE frames (derivation), so no unreachable state is tested. The four named mutations fail as claimed: remove `issued &&` -> :1824, :1825, :1835, :1836, :1850; remove `seq != 0u &&` -> :1835, :1836, :1850; remove `wrapped ||` -> :1884, :1885; AgeOf -> `seqOut - seq` -> :1894, :1895, :1897 (the tester's indep_final_fixes_test fails for each too). The new §9.3 / client.hpp sentence matches the code. The two new tests, 40 repetitions each under the CI condition (setpriv without sys_nice, taskset -c 0): 0 failures in gcc Debug and in clang 18 Release; whole livelink_v12_output_test and livelink_v12_record_test 6 times each under that condition: 0 failures; both and livelink_indep_final_fixes_test pass in build-rel and build-clang-rel.

ITEM 47 (7685864, ClientGuard): the diff is guard lines only (the struct, 6 declarations, 6 x `ll::Client::Destroy(c)` -> `guard.Destroy()`); no check line, expected value or wait bound changed (the removed lines of the whole range in these files are exactly those six Destroy calls). At all six sites the guard is declared after the fixture / link / RawGame, so the client goes first. Forced failure of livelink_v12_record_test.cpp:415 in a scratch copy: gcc Debug `18 test(s) run, 5 failed`, exit 1, no crash; clang 18 address+undefined (detect_stack_use_after_return=1) the same with no sanitizer error other than the leak report `729504 byte(s) leaked in 32 allocation(s)` the fixer names; with the guard removed: `Segmentation fault`, exit 139, at the start of OprfStartCellWithDefaultInputsIsSnapped. Nit, not a finding: at three sites (livelink_v12_output_test.cpp:745-747, :1594-:1596, :1656-:1658) `SND_REQUIRE_EQ(c->Start(), SND_OK)` stands between Create and the guard, so a failed Start leaks a client whose thread is not running (no crash).

ITEM 48 table, rows reproduced at the head 249f7ea: item 4 (:1894, :1895, :1897), item 21 (core_output_profile_test.cpp:1878, livelink_v12_record_test.cpp:1100; clang 18 Release :1880 and :1101), item 22 (:1760, :1781, :1782, :1785, :1801, :1824, :1835, ...; the same first lines in clang 18 Release), item 42 (above), item 2 (same two messages, but at the head the lines are api_output_device_test.cpp:1345 and :1353 in gcc Debug and :1346 and :1355 in clang 18 Release; the table gives :1326/:1334 and :1327/:1336 for 0b365ba). The 19-line shift comes from main's test WebAudioBackendIsPlatformAndUnknown, merged after 0b365ba; the table names its commit and STATUS.md:1228 records that the table is rerun at the later head, so this is a note for that rerun, not a finding. The table's sentence "0b365ba (the code of the final head; only documents after it)" no longer holds at 249f7ea (the merge of main, 189dbd1, fa4d01f, 22890e4, 9a92273 follow it) - to be reworded at the same rerun.

ITEM 49: not present. `git log d065ea5..249f7ea -- core/test/core_binaural_test.cpp` prints nothing; STATUS.md:1631 records it as still to do. Commit 9a92273 changes the independent tester's core/test/indep_core_binaural_info_test.cpp, not the fixer's test.

No fact in this report came from memory.

### 確かめていないこと

Findings dropped: 0 (two reported; the leak-on-failed-Start nit and the item 48 line shift are in checkedAndFine as notes).
Not run / not checked: (1) the other rows of the item 48 table (items 1, 3, 5, 7, 20, 23) and the clang 18 Release column for items 1 and 20; (2) thread sanitizer for the changed live-link tests (address+undefined was run only for the forced failure of item 47); (3) the mutation study in clang (all item 43 mutants ran in gcc Debug only; rows 2, 21, 22 also in clang 18 Release); (4) item 49, because no commit for it exists in the range, so CoreBinaural.InfoIsOneBlocksValues is unchanged and still as STATUS.md §5 describes it; (5) commit 9a92273 (the tester's indep_core_binaural_info_test.cpp) was only identified, not reviewed for weakened checks - outside this lens; (6) FINAL.md was not re-read in full: the brief (prompts/b-fixer-FINAL-2.md items 36-49), the fixer's report (items 42-48), STATUS.md entries for the binaural test, the code and the diffs were; (7) from_chars of other standard libraries (MSVC, libc++) - only libstdc++ of gcc 13 and clang 18 here; (8) a process locale with a decimal comma: FormatNumber (snprintf/strtod, unchanged since 979a121) then writes `0,5`, which AsDouble refuses (shown with a scratch-generated de_DE locale); no product code calls setlocale, but the Tela UI cannot be compiled here, so whether the UI process ever sets LC_NUMERIC is unverified - pre-existing, not introduced by item 42; (9) tool tests in the Release builds (tool not built in build-rel / build-clang-rel); (10) repetition of the changed tool tests under the CI condition; (11) members read with AsU64/AsI64 (\"2.0\" vs \"2\" counts as the same in JsonSameMeaning outside the OPRF priority path) - main's D-177b design, unchanged by this package, not examined further.

### 指摘 code-1: Item 43: after the wrap, "seq 0 is never issued" is pinned by no test (Issued() can count 0 as issued once wrapped, every test green)

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/livelink/test/livelink_v12_output_test.cpp`:1863
- 反証の側の判定: confirmed、重さ minor

**Claim.** Item 43 (b) pins "seq 0 is never issued" only before the wrap (StatesOfSeqsNotIssuedAndOfSeqZeroAreTheOldest at :1814, states of seq 0 at :1833/:1841/:1849; the tester's /home/user/sonus-refute/wt/final/livelink/test/indep_final_fixes_test.cpp:592), and (c) pins the wrap only with non-zero seqs (:1863-:1898; indep_final_fixes_test.cpp:599-:650). The combination that the new sentence of item 43 (d) states (spec/interface/livelink-protocol.md:396 and client.hpp:254-255: after all 2^32-1 non-zero seqs were issued, every NON-ZERO seq has been issued, so 0 stays not issued) is tested nowhere. Changing /home/user/sonus-refute/wt/final/livelink/src/client.cpp:214 from `return seq != 0u && (wrapped || seq < seqOut);` to `return wrapped || (seq != 0u && seq < seqOut);` leaves every test green; with that change a state of seq 0 that arrives after the wrap replaces a stored real answer. This is the same kind of gap item 43 was written to close ("clauses of the rule that can be removed with every test green"). The product code is right; only the test is missing.

**Evidence.** Ran (gcc 13 Debug; the mutated client.cpp compiled into scratch with the build's own compile line, prebuilt test objects relinked; the worktree was not written): mutant o_seq0_after_wrap -> livelink_v12_output_test `[==========] 32 test(s) run, 0 failed`, livelink_indep_final_fixes_test `[==========] 9 test(s) run, 0 failed`, and 39 further binaries (every other livelink test binary and the tool tests that use the client or the audition router) all `exit 0, 0 failed lines` (/home/user/sonus-refute/scratch/round3/review-code/mut/o_all.out: 39 results, 0 not green). A demonstration test built from the file's own SeqRig (SetNextSeqForTesting(0xFFFFFFFF); QueryOutput -> 0xFFFFFFFF; ReadCell -> seq 1; SendState(1, q1); SendState(9, 0)) passes at the head (`3 test(s) run, 0 failed`) and fails on the mutant: `demo43/demo43_test.cpp:86: FAILED: r.Latest(2, &replySeq) == 1u  (o) after the wrap a state of seq 0 replaced the stored answer (profile 9)` and `:87: FAILED: replySeq == q1  (lhs: 0 (0x0), rhs: 4294967295 (0xffffffff))`.

**Reproduction.** cd /home/user/sonus-refute/scratch/round3/review-code/mut && python3 item43.py o_seq0_after_wrap livelink_v12_output_test,livelink_indep_final_fixes_test ; python3 demo43.py   (demonstration test source: /home/user/sonus-refute/scratch/round3/review-code/demo43/demo43_test.cpp, test Demo43.SeqZeroAfterTheWrapIsStillNotIssued)

**Suggested fix.** Test only: in OutputStateOrderAcrossTheWrapOfTheSeq, after (c1) (the answer to q1 = 0xFFFFFFFF is stored and the counter has wrapped), send a state of seq 0 and check that LatestOutputState still gives profile 1 with replySeq q1. Three lines; it fails on the mutant above and passes at the head.

**Verifier (correctedClaim).** Confirmed as a test-only gap; the product code at 249f7ea is right. No test pins "seq 0 is never issued" after the 32-bit seq has wrapped: changing /home/user/sonus-refute/wt/final/livelink/src/client.cpp:214 from `return seq != 0u && (wrapped || seq < seqOut);` to `return wrapped || (seq != 0u && seq < seqOut);` leaves livelink_v12_output_test (32 tests) and livelink_indep_final_fixes_test (9 tests) green, and no other test binary can tell the two forms apart (see evidence).

Two corrections to the report:
1. The behaviour of the mutant is narrower than "a state of seq 0 that arrives after the wrap replaces a stored real answer". It replaces the stored answer only while that answer's seq comes from the lap before the wrap (AgeOf(0) = seqOut-1 <= AgeOf(stored)), or while nothing / a not-issued state is stored. Once an answer to a query issued after the wrap is stored, the mutant does not replace it either. So a pinning test must send the seq 0 state right after (c1) and before (c2); placed after (c2) it passes on the mutant.
2. The suggested fix is not "three lines" as written. SeqRig::Latest(n) waits on Sequences().outputStates, which counts every OutputState received, so one more state after (c1) makes the later `r.Latest(2, ...)` (:1891) and `r.Latest(3, ...)` (:1894) return too early. Inserted literally, the test becomes racy at the head (11 of 20 runs failed for me). The two counts must move to 3 and 4, or the check goes into its own test.

Scope note: the brief's item 43 (a), (b), (c1)-(c3) are all implemented and each of the four clauses the fixer's table lists still fails its test when removed; no sentence of the fixer's or tester's report is made false. This mutant is a re-association of the two clauses, which the brief did not name. The scenario it guards needs 2^32-1 seqs issued by one Client object plus a peer that sends an OutputState with seq 0 (the product runtime only answers with the query's seq).

**Verifier (evidence).** All run by me, gcc 13 Debug, with my own scripts under /home/user/sonus-refute/scratch/round3/verify-code/item43/ (build.py, run_o.py, demo.py, demo_c.py): a mutated copy of client.cpp compiled outside the worktree with the build's own compile line from /home/user/sonus-refute/wt/final/build/compile_commands.json, and the build's prebuilt test objects relinked with that object ahead of the libraries. The worktree was not written: `git status --porcelain` empty and HEAD 249f7ea before and after.

1. Mutant green (python3 run_o.py):
- head_copy (unchanged client.cpp built the same way): livelink_v12_output_test `[==========] 32 test(s) run, 0 failed`; livelink_indep_final_fixes_test `[==========] 9 test(s) run, 0 failed`.
- o_seq0_after_wrap (`return wrapped || (seq != 0u && seq < seqOut);`): `32 test(s) run, 0 failed` and `9 test(s) run, 0 failed`.
- Control, to show the relinked binaries really use the mutated client: b_seq_ne_0 (`seq != 0u &&` dropped) fails as the fixer's table says: `livelink/test/livelink_v12_output_test.cpp:1835: FAILED: r.Latest(2, &replySeq) == 1u  (b) a state of seq 0 replaced a stored one`, `:1836`, `:1850`, and `livelink/test/indep_final_fixes_test.cpp:584: FAILED ... a state of the unissued seq 0 replaced the one of seq 7 (state 75)`.

2. Why no other binary can fail (derived, checkable; I did not re-run the reviewer's 39 other binaries — their o_all.out shows 39 of 39 `exit 0, 0 failed lines`):
- `Issued(` is called at one place, client.cpp:384 (the OutputState handler). The two forms differ only when `wrapped && seq == 0`.
- `wrapped` is written only at client.cpp:207 (NextSeq, when seqOut becomes 0). `seqOut` is written only at :205-206 and :842 (SetNextSeqForTesting).
- SetNextSeqForTesting is called only at livelink/test/livelink_v12_output_test.cpp:1870 and livelink/test/indep_final_fixes_test.cpp:604, :634 (grep over the tree outside spec/handoff). In every other binary `wrapped` stays false and the two expressions are identical.
- In those three tests no OutputState with seq 0 is sent after the wrap: :1882 sends q1 = 0xFFFFFFFF, :1890 q2 = 2, :1893 q2+1; indep :611-:625 send a, c, b, d (0xFFFFFFFE, 1, 0xFFFFFFFF, 2); :639-:647 send 1, 2, 3, 1001, 2. The states of seq 0 are all before any wrap (:1833, :1841, :1849; indep :581, :592).

3. A pinning test exists and discriminates (python3 demo.py; a copy of livelink_v12_output_test.cpp with the check inserted, run with `--filter OutputStateOrderAcrossTheWrapOfTheSeq`, 3 runs each):
- Variant A (after (c1): `SendState(9u, 0u)`, then `r.Latest(2, &zSeq) == 1u` and `zSeq == q1`; counts of (c2) moved to 3 and 4): head client 3/3 `1 test(s) run, 0 failed`; mutant 3/3 fail with `demo_A_after_c1/livelink_v12_output_test.cpp:1889: FAILED: r.Latest(2, &zSeq) == 1u  (c4) after the wrap a state of seq 0 replaced the stored answer` and `:1890: FAILED: zSeq == q1  (lhs: 0 (0x0), rhs: 4294967295 (0xffffffff))`.
- Variant B (the same check after (c2), stored answer = q2 issued after the wrap): head 3/3 green and mutant 3/3 green — it does not discriminate. Derivation: with seqOut = 3, AgeOf(0) = 2 > AgeOf(2) = 0; after (c1) with seqOut = 2, AgeOf(0) = 1 <= AgeOf(0xFFFFFFFF) = 2.
- Variant C (python3 demo_c.py; the lines after (c1) with the later counts NOT moved), head client: `11 of 20 runs failed`, first failure `demo_C_counts_not_moved/livelink_v12_output_test.cpp:1894: FAILED: r.Latest(2, &replySeq) == 2u  (lhs: 1 (0x1), rhs: 2 (0x2))`.

4. Documents and records read:
- The sentence the gap is measured against: livelink/include/snd/livelink/client.hpp:254-255 ("once this client has issued all 2^32 - 1 non-zero seqs, every non-zero seq has been issued") and spec/interface/livelink-protocol.md:396; with the general rule above it (a state whose seq the client had not issued counts as the oldest) seq 0 stays not issued after the wrap, which the head code does.
- Not a re-report of a decided item: STATUS.md section 5, code-2, was decided "fix" for the three clauses named there; FINAL-fixes-refutation.md:293 noted "after one full wrap the never-issued seq 0 counts as newer than seqs issued before the wrap" as an observation at 11fe712, before `Issued()` existed. Since item 22 the position of `seq != 0u &&` outside `wrapped ||` is the only thing that prevents exactly that, and no test holds it there.
- The fixer's brief item 43 (prompts/b-fixer-FINAL-2.md:63-68) and the tester's T5 (prompts/b-tester-FINAL-fixes.md:65) do not ask for seq 0 after the wrap; neither report says it is untested.

Not run: clang 18 builds (integer logic only); the 39 other binaries (covered by the derivation in 2).

**Verifier (fixAdvice).** Test only; no product change. Smallest correct form, in LivelinkV12Compat.OutputStateOrderAcrossTheWrapOfTheSeq (/home/user/sonus-refute/wt/final/livelink/test/livelink_v12_output_test.cpp): directly after (c1) (after :1885, before the (c2) comment at :1886) add
  SND_REQUIRE(r.SendState(9u, 0u));
  std::uint32_t zSeq = 0;
  SND_CHECK_MSG(r.Latest(2, &zSeq) == 1u, "... after the wrap a state of seq 0 replaced the stored answer");
  SND_CHECK_EQ(zSeq, q1);
and move the two later counts by one: `r.Latest(2, &replySeq)` at :1891 becomes `r.Latest(3, ...)` and `r.Latest(3, &replySeq)` at :1894 becomes `r.Latest(4, ...)`. Latest(n) waits on Sequences().outputStates, which counts every OutputState received; without the shift the test fails at the head in about half the runs (11 of 20 here). These two edits keep the existing checks the same (they wait for the same states), so they are not a weakening.

The check must sit after (c1) and before (c2): after (c2) the mutant passes. An equally small alternative that touches no existing line is a separate test with its own SeqRig (SetNextSeqForTesting(0xFFFFFFFF); QueryOutput -> 0xFFFFFFFF; ReadCell -> 1; SendState(1, q1); Latest(1); SendState(9, 0); Latest(2) == 1 with replySeq q1), as in /home/user/sonus-refute/scratch/round3/review-code/demo43/demo43_test.cpp.

Verified here: with the form above the test passes at the head (3/3) and fails on `return wrapped || (seq != 0u && seq < seqOut);` (3/3). If the fixer's table in reports/FINAL-fixer.md (item 43) is kept, add this form as a fifth row. Not blocking for the merge.

### 指摘 code-2: Item 43: two more clauses of the output-state rule survive a mutation with every test green (a second state of the stored seq; WaitOutputState(0))

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/livelink/src/client.cpp`:386
- 反証の側の判定: confirmed、重さ minor

**Claim.** (e) client.cpp:386 `AgeOf(h.seq) <= AgeOf(outputStateSeq)` can become `<` with every test green: a second state that carries the same issued seq as the stored one would then be dropped. The documents say only a state that answers an OLDER query is not kept (client.hpp:250-252; livelink-protocol.md §9.3), so the equal case is "kept", but no test sends two states of one issued seq. (f) client.cpp:760 `if (seq != 0u)` in WaitOutputState can become unconditional with every test green: WaitOutputState(0, ...) would then return true whenever an issued state is stored (before the wrap AgeOf(0) is the largest age). No test calls WaitOutputState with 0 (the tool's callers and the rig's Game::Query at /home/user/sonus-refute/wt/final/livelink/test/livelink_v12_common.hpp:249-251 check for 0 themselves), and neither §9.3 nor the comment of WaitOutputState (client.hpp:260) says what it returns for seq 0. Caveat for (e): the 1.2 server sends one OutputState per query (server.cpp:701/:707), so this is the boundary of the written rule, reachable only with a game that repeats a seq. Both are test/document gaps; the product code is as documented.

**Evidence.** Ran (gcc 13 Debug, same technique as above): mutants e_handler_lt and f_wait_seq0 -> 0 failed lines in livelink_v12_output_test, livelink_indep_final_fixes_test, livelink_indep_v12_protocol_test, livelink_indep_v12_reply_test, livelink_indep_v12_override_test, and in 36 further binaries each (/home/user/sonus-refute/scratch/round3/review-code/mut/ef_all.out: 72 results, all `exit 0, 0 failed lines`). Demonstration tests pass at the head and fail on the mutants: `demo43/demo43_test.cpp:99: FAILED: r.Latest(2) == 2u  (e) the second state of the same seq was not kept (profile 1)`; `demo43/demo43_test.cpp:111: FAILED: !r.c->WaitOutputState(0u, 50, &got)  (f) WaitOutputState(0) was answered`. For comparison, the four mutations the fixer names do fail (see checkedAndFine), as do five others I tried (`<=` -> `<` in WaitOutputState, no skip of 0 in NextSeq, `seq <= seqOut` in Issued, dropping `outputStateIssued` in WaitOutputState, dropping `!outputStateIssued ||`).

**Reproduction.** cd /home/user/sonus-refute/scratch/round3/review-code/mut && python3 item43.py e_handler_lt,f_wait_seq0 livelink_v12_output_test,livelink_indep_final_fixes_test ; python3 demo43.py   (tests Demo43.AStateOfTheSameSeqReplaces and Demo43.WaitOnSeqZeroIsNeverAnswered in /home/user/sonus-refute/scratch/round3/review-code/demo43/demo43_test.cpp)

**Suggested fix.** Tests only: in StatesOfSeqsNotIssuedAndOfSeqZeroAreTheOldest (or next to it) add (1) two states with the same issued seq, the second is the one LatestOutputState returns; (2) with an issued state stored, `!WaitOutputState(0, 50, &got)`. For (2) also add half a sentence at WaitOutputState in client.hpp ("0 is no query: never answered"), or state that it is not part of the rule.

**Verifier (correctedClaim).** Holds, with one sentence corrected and the framing narrowed.

(e) /home/user/sonus-refute/wt/final/livelink/src/client.cpp:386 `AgeOf(h.seq) <= AgeOf(outputStateSeq)` can become `<` and (f) client.cpp:760 `if (seq != 0u)` in WaitOutputState can become unconditional with every test green: I ran both mutants against all 67 test executables of the gcc 13 Debug build that contain the client (the reviewer ran 34 of them, plus 7 that do not contain the client): 134 runs, 0 failed lines. At the head a second state carrying the stored, issued seq replaces the stored one, and WaitOutputState(0) is false after the timeout; mutant (e) drops the second state, mutant (f) answers WaitOutputState(0) at once with the stored state.

Correction: "no test sends two states of one issued seq" is not true. tool/test/output_profile_router_test.cpp:1042 and :1061 send `looksDone` twice with q1Seq while it is the stored state (my probe: 1 such arrival in tool_output_profile_router_test, none in the 66 others). Both payloads are identical and the test only waits for `Sequences().outputStates` to change, so it cannot tell which one is held. The true statement is: no test can observe whether a second state of the stored seq is kept. "No test calls WaitOutputState with 0" is true (probe: 0 calls in 67 binaries).

Framing: (e) is the boundary of the written rule by inference only: §9.3 and client.hpp:249-252 list what is dropped (an answer to an older query; a not-issued seq while something is stored) and never state the equal case; client.cpp:377 says "kept only when it answers a query not older than the stored one's", which the head matches. A conforming 1.2 game never reaches it (one OutputState per query: server.cpp:701 or :707). (f) is not a clause of any written rule: no document says what WaitOutputState(0) returns, and no caller in the tree passes 0 (tool/src/preview.cpp:231 and :443, livelink/test/livelink_v12_common.hpp:249-251 check for 0 first).

Scope: neither line belongs to this package. `git diff d065ea5 249f7ea -- livelink/src/client.cpp` adds only the 5 lines of SetNextSeqForTesting; the `<=` comes from a3d8ea9 (12-04), the `seq != 0u` check from c5d2e1b (12-03). Item 43's brief names clauses (a)-(d) only and the fixer's report claims only those four, so nothing the fixer wrote is contradicted. This is an extension of round 2's code-2 (same kind of gap), not a gap against the brief, FINAL.md or a house rule. The product code is as documented; no product change is needed.

**Verifier (evidence).** All files under /home/user/sonus-refute/scratch/round3/verify-code/ (nothing written into the worktree). Machine load 11-13 during the runs; gcc 13 Debug only (clang 18 Release: not run).

1. Code read (head 249f7ea): client.cpp:384-392 (handler: `if (!haveOutputState || (issued && (!outputStateIssued || AgeOf(h.seq) <= AgeOf(outputStateSeq))))`), :757-770 (WaitOutputState: `if (seq != 0u) { ... AgeOf(outputStateSeq) <= AgeOf(seq) ... }`), :204-214 (NextSeq / AgeOf / Issued). AgeOf is injective, so equal ages mean the same seq: mutant (e) changes only "stored state issued, incoming seq == stored seq". `git blame`: :386 693469d (item 22 wrapped the older comparison of a3d8ea9), :760 a3d8ea9/c5d2e1b. server.cpp:694-712 OnQueryOutput queues exactly one OutputState per query (control at :701, else bulk at :707).

2. Mutants (mutants.py: the mutated client.cpp compiled with the build's own command; run_mut.py: each test relinked with that object in front of libsonus_livelink.a; every linked binary checked with nm for a marker symbol only the mutated object defines: "marker yes" in all runs).
   Controls on livelink_v12_output_test and livelink_indep_final_fixes_test (ctl.out):
   - none (marker only): 32 run 0 failed; 9 run 0 failed.
   - ctl_ageof (`return seqOut - seq;`): livelink_v12_output_test.cpp:1894, :1895, :1897 FAILED; indep_final_fixes_test.cpp:642, :647 FAILED.
   - ctl_wait_lt (`<` in WaitOutputState): 20 and 19 failed lines (:466, :516, :547, :1313, :1628 ...; indep :527, :559, :562, :590 ...).
   - e: "exit 0, 0 failed lines; 32 test(s) run, 0 failed" and "9 test(s) run, 0 failed". f: the same.
   Full set: client_targets.txt = the 67 test executables (of 422 built) in which `nm -C --defined-only` shows snd::livelink::Client::WaitOutputState (22 livelink, 30 tool, 15 integration; sonus-replay left out, its source never opens a client). `python3 run_mut.py e,f rest_targets.txt 2` -> ef_rest.out: 130 lines, all "marker yes, exit 0, 0 failed lines". Total 67 binaries x 2 mutants = 134 runs, 566 tests per mutant, 0 failed.
   Reviewer's coverage (from review-code/mut/ef_all.out): 41 binaries, of which 7 hold no client code (livelink_test, livelink_fuzz_test, livelink_indep_unit_test, livelink_v11_unit_test, livelink_indep_s7_unit_test, livelink_indep_v12_record_test, tool_indep_output_profile_editor_test); 33 binaries with client code were not run there (e.g. tool_output_profile_live_test, integration_device_profile_acceptance_test, the integration_*livelink* tests). They are green too in my run.

3. My own demonstration (demo/vdemo_test.cpp, `python3 demo.py`, output in demo.out), linked in place of livelink_v12_output_test's object:
   head and "none": "(e) after state #2 (profile 22, seq q1=2): latest profile 22 replySeq 2, receivedNs changed"; "(f) the answer to q1=2 stored: WaitOutputState(0, 50) -> 0 after 50 ms"; 2 run, 0 failed.
   mutant e: "latest profile 11 replySeq 2, receivedNs unchanged"; "(e) WaitOutputState(q1) -> profile 11"; demo/vdemo_test.cpp:78: FAILED: s.profile == 22u.
   mutant f: "WaitOutputState(0, 50) -> 1 after 0 ms (out.profile 11)"; demo/vdemo_test.cpp:103: FAILED: !after.
   The reviewer's prebuilt binaries re-run: demo_head 3 run 0 failed; demo_mutant_e "demo43_test.cpp:99: FAILED: r.Latest(2) == 2u"; demo_mutant_f "demo43_test.cpp:111: FAILED: !r.c->WaitOutputState(0u, 50, &got)" - as quoted.

4. Probe (m_gcc_probe: the head's client plus one stderr line when an OutputState carries the seq of the stored issued state, and when WaitOutputState is called with 0; `python3 run_probe.py client_targets.txt 2` -> probe.out): 67 binaries, all exit 0, 0 failed lines. Only hit: "tool/test/tool_output_profile_router_test: same-seq arrivals: 1 with the stored content, 0 with other content; WaitOutputState(0) calls: 0". Every other binary: 0 / 0 / 0. Source of the hit: tool/test/output_profile_router_test.cpp:1042 and :1061 (same `looksDone`, same q1Seq).

5. Documents read: livelink-protocol.md §9.3 (lines 393-397), client.hpp:248-260 (the comment of WaitOutputState at :259 says only "answers QueryOutput `seq` or a later query (false on timeout)"; :203 says the 1.2 senders return 0 for an older game). b-fixer-FINAL-2.md item 43 lists (a), (b), (c1)-(c3), (d); reports/FINAL-fixer.md "Item 43" claims four clauses. STATUS.md records code-2 / code-3 / indep-5 as decided for those clauses only; (e) and (f) were not reported before (FINAL-fixes-refutation.md:295 mentions that WaitOutputState(0) times out, as checked and fine). README / design.md §14 / FINAL.md contain no rule that every clause needs a test that fails under mutation.

**Verifier (fixAdvice).** Tests and one comment; no product change. This is the lowest tier: both lines predate the package and no brief asks for it, so recording it as "not fixed, with the reason" (unreachable from a conforming 1.2 game and from every caller in the tree) is also defensible. If fixed, the smallest form is:

1. In livelink/test/livelink_v12_output_test.cpp, next to StatesOfSeqsNotIssuedAndOfSeqZeroAreTheOldest, on the existing SeqRig (additions only):
   - (e) q1 = QueryOutput; SendState(1, q1); Latest(1) == 1; SendState(2, q1); Latest(2, &replySeq) == 2 and replySeq == q1; WaitOutputState(q1) gives profile 2. With `<` at client.cpp:386 this fails (my demo/vdemo_test.cpp:78 does). The two payloads must differ: the existing double send in tool/test/output_profile_router_test.cpp:1042/:1061 uses the same payload and shows nothing.
   - (f) with that state stored: `!WaitOutputState(0u, 50, &got)`. With the check at client.cpp:760 removed this fails (demo/vdemo_test.cpp:103). The same call before anything is stored passes on the mutant too and is no test of the line.
2. livelink/include/snd/livelink/client.hpp, the comment of WaitOutputState (not a frozen header): add "0 (what QueryOutput returns when nothing was sent) is no query: false after the timeout". Optionally one clause in §9.3 / client.hpp that a state carrying the stored seq again replaces it, since the documents now state only what is dropped.
3. If the independent tester mirrors it, the same two cases in livelink/test/indep_final_fixes_test.cpp, written from the amended sentence.

## 観点: tests（独立テストの追加 T1〜T7 と seq の一周のテスト、サニタイザの子の S1〜S7、情報の読み取りのテスト 2 本）

### 確かめて問題が無かったこと

All runs in my scratch directory /home/user/sonus-refute/scratch/round3/review-tests/ (copy of 249f7ea by git archive); the worktree was only read and its built binaries executed (git status clean, HEAD 249f7ea at the end). Nothing in this report comes from memory.

(B) T1-T7 and the wrap tests.
- Expected values (by reading): T2 formula follows from design.md 4.7 (weights linear from the current value over this switch's time, multiplying dB); T3 from types.h / D-228 / bank-format (negative transitionMs = not authored, so the create-time 100 ms); T5 from 9.3 ('何も持っていないときだけ持ち'); T6 from D-231; T7 from the JsonSameMeaning contract in document.hpp; the wrap expectations from 9.3's order-of-issue rule. No expectation is taken from the product's output except T1's non-refused branch, which compares Get with the cell the real build writes (the brief asked for that).
- Mutation, one at a time, gcc 13 Debug scratch build (Opus off), independent tests only: 56 mutants built, 47 caught. Lines the brief named: JsonSameMeaning back to strtod -> LiteralsThatUnderflowADoubleAreRewritten :144/:147/:154/:157 x36 each ('stageAmount 1e-400 set to 0 (DAZ 0): 0 undo steps, expected 1'); 'wrapped ||' removed -> :612/:613; AgeOf = seqOut - seq -> :642 x3, :647; 'issued &&' removed -> :584 x10; 'seq != 0u &&' removed -> :584 x2; EffectiveOffset as a plain sum -> core :823 x24 and livelink :333 x40 (float sum :823 x142); SameValue by == -> :398 x14 and livelink :395; slot bound off by one in the loop and in SnapSlotOf -> :303 x8; fade retimed from the target -> :644 and :660 x11. Wrong fixes also caught: range removed from Get per member and per side (:140), from BuildFloat, SetFloat, SetTransitionMs; overflow-only check in JsonSameMeaning; sign ignored for all members, for the offset, for transitionMs (:448/:450/:454); zero-sign variants of the offset; a fade restarted 1 % and 0.5 % off the current value (:660, 0.246002063 against 0.246246419, so the comment's tolerance claim holds); a third slot keeping its old end time; wrap handled by numeric order; seq 0 not skipped.
- 9 survivors: 4 are real gaps (findings 2 and 3). 5 I judge equivalent or outside the documents: sign of stageAmount ignored (the resolved amount is clamped to [0,1], core/src/output_profile_select.cpp:117; a scratch test writing -0.5 / 0.5 passes on the mutant too); the stored 'issued' flag not refreshed (haveOutputState is never reset); refused literal accepted in the second argument only (every caller passes the setter's own number there; by reading); WaitOutputState accepting an unissued stored state after the wrap (the limitation 9.3 declares); '<=' to '<' for an equal seq (one answer per query).
- Vacuity: no self-compare, no early return that skips a check; the DAZ halves are skipped only without denormal control (core prints a Note, tool :199/:209/:237 and livelink :307 skip silently; the non-DAZ half always runs).
- Determinism, 0 failures everywhere: each of the three binaries 50 times alone, 8 at once x 10 (80 runs), 30 times under the CI condition, in gcc Debug and clang 18 Release (core and livelink clang binaries from the worktree's build-clang-rel; the tool clang binary from my scratch build).
- '-' lines of test files in cce2575 / fa4d01f: the Rig constructor gained a defaulted parameter; RunChain became RunChainWith and RunChain now runs both capacities; 'const bool builtBefore = BuildDocument(doc).ok;' became two lines keeping the build; 4 comment lines reworded. No check line removed or loosened.

(C) S1-S7.
- All are test faults under the published rules: rt_workers.hpp:20-70 (a late chunk may run after Run(); safe point IsQuiescent / Shutdown) for S6; S7's dead link is reached only after a failed SND_REQUIRE (a passing run calls StopServer); S1/S2 are synths still playing at scope exit, called by a worker until snd_destroy stops audio (decision O23 covers the callback inside snd_destroy); S3's order matches sonus.h's user-buffer rule and both tests check released == 1 before the memory dies. I found no product fault hidden by a move.
- Diffs: for the 7 touched test files the multiset of non-comment lines is equal between d065ea5 and 249f7ea and the check lines are identical and in the same order (script); the two S3 functions are byte-identical to 11fe712.
- Reproduced two reports with clang 18, -DSND_SANITIZE=address,undefined, move reverted in a scratch copy: S1 (IndepDevice.UnderrunsAreCaughtUpOnTheCommonClock, 8 at once) 21 of 80 runs 'stack-use-after-scope ... indep_device_test.cpp:237 in GateSynth' on 'gate', reader = a worker-pool thread running the buffered synth job; with the move 0 of 80. S6 with a worker kept 20 ms in its chunk: 7 of 80 'heap-use-after-free ... adv_rt_workers_test.cpp:67 in OnceFn', freed by ~unique_ptr at the end of the test; with the move 0 of 80; the plain revert without forcing 0 of 80.
- Same pattern in a passing run: text scan of all test files for a callback user pointer (direct and through the helper functions) declared after the object that owns the system or pool: every hit either is a notification callback (delivered only inside snd_update) or stops its synth and checks its end before scope exit; the other pool-before-context tests in jobs/test reach Shutdown or IsQuiescent first. None found.

(D) 9a92273.
- Every old check is still there and applies to all 64 reads of a burst; thresholds unchanged; core_binaural_test.cpp and binaural_host.cpp did not change in the range.
- Block size 64: per run 3946 blocks change the tuple and 3767 have voices in a ramp, against 3917 and 3537 before; kept tuples 11838 against 11751. No loss by these counts (mutant detection: finding 1).
- No run with zero retried reads in 105 instrumented runs. No hang: CI condition 20 + 20 runs pass (gcc Debug 42-124 s, clang Release 54-158 s, core 0 shared with other jobs of mine), next to three busy loops 20 + 20 pass (12-54 s). clang 18 thread sanitizer build of this one test: 58.5 s and 71.0 s, and 242 s under the CI condition; ctest timeout is 600 s. The kept-tuple cap (2^20 per reader) was not approached (at most about 62000 per reader).

### 確かめていないこと

- Findings dropped: 0 (three reported; the limit of 8 was not reached).
- The machine was shared and I ran several of my own jobs at once: load average 3.5 to 20 on 4 cores. All times and rates are for that load, none for an idle machine. Finding 1's rates depend on the load; I could not hold it constant, only run old and new in turn.
- M13 / M14 on the whole binary in gcc Debug: not run (the churn test alone fails 20 of 20 for both, and the binary contains it). Instrumented whole binary in gcc Debug: 5 runs, not 30 (30 runs exist for the churn test alone). M13 / M14 in clang Debug and under the sanitizers: not run. M14 under the CI condition: not run (stopped to save time). A run of old against new next to busy loops (script dcmpD.sh): written, not run.
- Why the changed test detects less under saturation is an inference from block counts; the old-block-size variant was run only 12 rounds and does not separate the causes.
- Mutations were run in gcc Debug only, not clang Release. Four first attempts did not compile under -Werror and were rewritten (T-onlyA, T-buildfloat-norange, C-offset-zeropos, C-fade-third-keeps-time; the rewritten ones are counted). The survivors were run against three more binaries (livelink_v12_output_test, core_output_profile_test, indep_core_output_profile_test), not against the whole suite.
- All scratch builds had -DSND_CODEC_OPUS=OFF (git archive leaves third_party/opus empty). The clang Release tool binary is from my scratch build; the worktree has none.
- S2 and S7: not reproduced (read only). S1 and S6 not run under the thread sanitizer. The whole api suite was not run under a sanitizer to look for the same pattern; the search was a text scan and can miss forms it does not match (lambdas, members, pointers passed on).
- That the existing SlotFreedDuringAFadeAndTakenAgain would still miss the mutation with a small capacity (it checks only the settled level): by reading, not run.
- Windows, macOS, MinGW, Tela UI, Web Audio: not run.

### 指摘 tests-1: Binaural info test (9a92273): on a saturated machine in the optimised build it lets M13 and M14 through, more often than the version it replaced

- 重さ（指摘した側）: minor
- 場所: `core/test/indep_core_binaural_info_test.cpp`:193
- 反証の側の判定: confirmed、重さ minor

**Claim.** Three things, all measured. (1) A 'hit' (two neighbouring reads of a burst with different tuples, :193, minimum 100 per reader :126/:279) is not a read that overlapped a write: in clang 18 Release the churn scene has about 300 hits but only 11 to 29 reads that the seqlock really retried. (2) M13 and M14 do NOT fail the test 20 of 20 in clang Release: M13 14 of 20, M14 3 of 20 (whole binary, load average 11 to 20 on 4 cores). In gcc Debug the churn test alone fails 20 of 20 for both. (3) Run alternately with the test file as it was before 9a92273, under the same load, the changed test catches both mutations less often (M13 22/27 against 27/27, M14 15/27 against 22/27). Cause as far as measured: the scene time (2 s / 10 s) is a minimum, not more writes; when the cores are taken the fast writer still does exactly kBlocks = 4000 writes, and detection falls. When cores are free the same scene does 130000 to 190000 blocks and both mutations fail every run. The product at 249f7ea is right; no check line was removed (the commit message's 'No check or count is lowered' is literally true). I saw no run with zero retried reads.

**Evidence.** Retry counter added to a scratch copy of System::GetBinauralInfo (core/src/binaural_host.cpp:491-512; 'changed' = count differed after the fields were read, 'odd' = count odd at the start), printed at exit. clang Release, churn test only, 30 runs (load 11.5-17.0): hits summed over 3 readers 302-337; changed min/median/max 11/21/29; odd 0/0/11; runs with no retry 0. gcc Debug, churn only, 30 runs (load 15.3-16.4): hits 302-355; changed 309/335.5/366; odd 100/724.5/1863. clang Release whole binary, 30 runs (load 9.1-18.9): changed 282/345/572, odd 0/9.5/228. clang Release, CI condition (one core), 10 runs: changed 258/280.5/315, odd 0. gcc Debug whole binary, 5 runs only: changed 23960-34829.
Mutants (WP-07.md:504-505; M13 = the recheck of the count removed, M14 = voices_full read after the loop). gcc Debug, churn test only: M13 20/20 fail, M14 20/20 fail. clang Release whole binary, 20 runs each: M13 14/20 (load 11.3-13.4), M14 3/20 (load 10.7-20.1); churn test only: M13 6/20, M14 1/20. clang Release, CI condition: M13 5/6. Message of a failing run: 'indep_core_binaural_info_test.cpp:287: FAILED: false  churn: 1 reads mixed two blocks (no block has their tuple)' (1 to 5 reads per failing run).
Old against new, clang Release, same binary set run in turn (old = git show 9a92273^:core/test/indep_core_binaural_info_test.cpp), 27 rounds, load 6.2-8.1, fast-writer blocks = 4000 in these runs: M13 old 27/27 fail, new 22/27; M14 old 22/27, new 15/27 (one-sided Fisher 0.026 and 0.039). Fast-writer test alone: M13 27/27 against 21/27, M14 22/27 against 14/27.
Third batch, 12 rounds, load 3.5-9.7: runs where the fast writer reached 131495-188130 blocks: M13 6/6 fail, M14 6/6 fail; runs where it stayed at 4000-6340 blocks: M13 6/6 fail (4 of them in one test only), M14 3/6 fail. A variant with the old block size (blockSize 0) was not clearly better under load (M14 2/5), so the 64-frame block is not shown to be the cause.
Unmutated test: passes in every run I made (clang Release CI condition 20/20, 54-158 s; gcc Debug CI condition 20/20, 42-124 s; next to three busy loops clang Release 20/20, 12.1-53.9 s, gcc Debug 20/20, 24.2-39.7 s).

**Reproduction.** /home/user/sonus-refute/scratch/round3/review-tests/: variants of the product file in src-d/core/src/binaural_host.cpp.{inst,m13,m14}; binaries dbin/{cr,gd}-{inst,m13,m14,orig}, dbin/*-churn (fast-writer test left out), dbin/cr-{orig,m13,m14}-oldtest (test file of 9a92273^), dbin/cr-*-bs0; runners drun.sh, dcmp.sh, dcmpB.sh, dcmpC.sh; one line per run in dlog/*.log, dcmp.log, dcmpB.log, dcmpC.log; outputs in dout/, dcmp/, dcmpB/, dcmpC/. Scratch builds: gcc 13 Debug (build-gd) and clang 18 Release (build-cr), both with -DSND_CODEC_OPUS=OFF.

**Suggested fix.** Make the guaranteed quantity the number of reads that really straddle a write, not hits or seconds: a reader can tell (the published counter, or the product's own count, differs before and after one read), so count those and go on writing until each reader has a minimum of them, with the existing time bound and a named failure. Keep the per-read checks. Then show M13 and M14 in clang Release under load (for example 20 runs next to three busy loops, and inside ctest -j4) and write the numbers into the tester's report; if 20 of 20 cannot be reached for M14, say so there instead of leaving the rate unstated.

**Verifier (correctedClaim).** The three measured statements hold; the stated cause does not explain the regression, and the suggested fix would not remove it.

What holds (clang 18 Release, machine load 4 to 12 on 4 cores, my own binaries built from the 249f7ea sources):

1. A "hit" (core/test/indep_core_binaural_info_test.cpp:193, minimum 100 per reader at :126 / :279) is not a read that overlapped a write. In the churn scene the three readers had 372 to 1061 hits in a run, while 22 to 104 reads were retried by the seqlock. The test's own comment (:107-109) says as much. I saw no run without a retried read.

2. The test at head does not catch the two WP-07 mutations in every run:
   - M13 (recheck of the count removed): fails 8 of 12 runs.
   - M14 (voices_full read after the loop): fails 7 of 18 runs.
   - In gcc Debug both fail every run (4 of 4 each).

3. The version before 9a92273, run in turn under the same load, catches them more often:
   - M13: 12 of 12 runs.
   - M14: 12 of 18 runs.
   - Mixed reads per run in the fast-writer scene under M13: 21 to 78 before, 0 to 16 (median 1) at head.

What is different from the report:

- The cause is not the number of blocks. The old test also wrote exactly 4000 blocks in every run. The number of reads that see the count move is also the same in both versions (about 400 to 600 per run).
- The cause is the reader loop that 9a92273 introduced, specifically the copy at :181, `burst[n] = h.sys->GetBinauralInfo();`. With the old reader loop the mixed reads are 58 to 94 per run with either block size; with the burst loop they are 0 to 4 with either block size.
- Replacing only line :181 by a construction in place gives 97 to 346 mixed reads per run under M13 and 26 to 36 under M14, and both mutations fail 5 of 5 runs.

Limits of the finding:

- The product at 249f7ea is right, and no check line was removed.
- The five CI jobs are all Debug builds (.github/workflows/ci.yml:31-47), where both mutations are still caught.
- The effect was measured on one machine (Xeon 2.1 GHz, 4 cores) and depends on the processor.
- reports/FINAL-tester.md at 249f7ea has no entry for 9a92273, so the M13 / M14 evidence the orchestrator asked for (STATUS.md:1227) is not recorded.

**Verifier (evidence).** All files are under /home/user/sonus-refute/scratch/round3/verify-tests/. I did not use the reviewer's binaries.

Build (build.sh):
- Product variants in src/: bh_m13.cpp (binaural_host.cpp:510 `break;` without the recheck), bh_m14.cpp (line :508 moved after the loop), bh_inst.cpp (unmutated, counts retries), bh_m13i.cpp (M13 plus a count of reads whose count moved).
- Tests: test_new.cpp = 249f7ea, test_old.cpp = `git show 9a92273^:core/test/indep_core_binaural_info_test.cpp`.
- Compiled with the flags of compile_commands.json and linked ahead of the prebuilt archives of /home/user/sonus-refute/wt/final/build-clang-rel (clang 18 -O3) and /home/user/sonus-refute/wt/final/build (gcc 13 Debug).
- Runner rounds.sh runs the binaries one after another per round and writes one line per run; sum.py summarises. Logs: log/A.log, B.log, C.log, D.log, E.log; outputs in out/.

Batch A: clang Release, 12 rounds, load 5.8 to 11.7, whole binary.

| binary | failing runs | mixed reads per run, fast-writer scene |
| --- | --- | --- |
| M13, head test | 8/12 | 3 2 0 0 4 1 0 0 1 3 16 1 |
| M13, test of 9a92273^ | 12/12 | 55 50 52 66 21 33 76 78 64 33 30 29 |
| M14, head test | 4/12 | 2 1 0 0 0 0 0 0 0 1 1 0 |
| M14, test of 9a92273^ | 7/12 | 3 0 0 2 0 1 0 1 3 1 1 0 |

- The old test also failed its relation check (test_old.cpp:233) in 6 of the 12 M13 runs.
- The old test wrote 4000 fast-writer blocks in all 24 runs; the head test wrote 4000 to 20753.
- Unmutated instrumented product: head test 12/12 pass with 287 to 2755 retried reads per run (median about 415); old test 12/12 pass with 70 to 432.
- Failure message: `test_new.cpp:287: FAILED: false  fast writer: 3 reads mixed two blocks (no block has their tuple)`.

Batch B: M13 with the count, 6 rounds, load 4.4 to 7.5. Reader loop against block size.

| reader loop | block | reads whose count moved | mixed reads per run |
| --- | --- | --- | --- |
| burst (head) | 64 frames (head) | 503-611 | 2 2 1 2 2 4 |
| single read (9a92273^) | default | 399-622 | 77 88 94 84 83 58 |
| single read | 64 frames | 68-582 | 10 71 85 75 64 10 |
| burst | default | 536-1575 | 2 0 0 2 2 3 |

- Consecutive block tuples differ in 2 or 3 fields in about 3600 to 3900 of 4000 blocks with either block size (VERIFY-FIELDS line), so the scene is not the difference.

Batch D: 5 rounds, load 6.1 to 9.0.
- src/test_newS_nocopy.cpp differs from the head test only at :181: `::new (static_cast<void*>(&burst[n])) Info(h.sys->GetBinauralInfo());`.
- M13 with that line: 5/5 fail, mixed 165 191 146 346 97.
- M14 with that line: 5/5 fail, mixed 36 29 26 34 28.
- Same rounds: head test M14 2/5 (0 1 3 0 0), old test M14 4/5 (7 7 1 0 1).
- Batch C (one round, next to three busy loops): head M14 failed (4), old M14 failed (5).
- M14 totals over A, C and D: head 7/18, old 12/18.

Batch E: 4 rounds, load 7.7 to 10.2.
- gcc Debug, head test: M13 4/4 fail (mixed 399-557 fast writer, 17-25 churn); M14 4/4 fail (47-165 and 0-5).
- In-place variant on the unmutated product, clang Release: 4/4 pass.
- Per scene, clang Release (VERIFY-SCENE lines of out/E/cr-inst2-new2-*.txt):
  - churn: hits 125/124/123 with 22 retried reads; 131/130/146 with 24; 149/144/152 with 41; 360/353/348 with 104.
  - fast writer at 4000 blocks: about 6400 to 6900 hits with 295 to 326 retried reads.
- Per scene, gcc Debug: churn 320 to 438 hits with 332 to 451 retried reads, plus 334 to 2042 reads that found the count odd.

Why the copy matters:
- `objdump -d obj/cr-test_new.o` shows the burst loop as the call followed by `movups 0x5c(%rsp),%xmm0; movups 0x6c(%rsp),%xmm1; movdqu 0x78(%rsp),%xmm2`: 16-byte loads of the return slot that the callee has just written with 4-byte stores.
- My reading, not shown by an experiment: those loads wait for the stores, so the field loads of one read complete together.
- Shown by the experiment: changing only that line multiplies the mixed reads by about 50 to 100.

Other checks:
- The reviewer's Fisher values recompute to 0.0255 and 0.0386. Mine for batch A alone are 0.047 (M13) and 0.21 (M14).
- The reviewer's logs agree with the claim: dcmp.log and dcmpB.log give M13 old 27/27 against new 22/27 and M14 22/27 against 15/27; the mixed reads in dcmp/ are 11 to 51 (old) against 0 to 24 (new).
- Record read: WP-07.md:470 gives the old test's rates (M13 fast writer 20/20, M14 17/20). `grep -n "9a92273\|binaural_info" reports/FINAL-tester.md` finds nothing.

Not run by me:
- A free machine (the load never fell below about 4 while I worked). The reviewer's dcmpC outputs show 131000 to 188000 blocks and every run failing there.
- The one-core CI condition.
- Series of 20 runs.

**Verifier (fixAdvice).** Smallest fix, in the tester's own file /home/user/sonus-refute/wt/final/core/test/indep_core_binaural_info_test.cpp:

1. Line :181: write each read of the burst in place instead of assigning a returned copy:
   `for (std::uint32_t n = 0; n < kBurst; ++n) ::new (static_cast<void*>(&burst[n])) Info(h.sys->GetBinauralInfo());` and add `#include <new>`.
   - Info is a plain struct of 11 32-bit fields, so nothing else changes; every check, count and bound stays as it is.
   - It compiles with clang 18 and gcc 13 under the project's warning flags (my scratch copy src/test_newS_nocopy.cpp).
   - On the unmutated product it passed 4 of 4 runs in clang Release.
   - Under load it failed M13 and M14 in 5 of 5 runs each, with 97 to 346 and 26 to 36 mixed reads per run.

2. Correct the comment at :103-109. It presents "nothing but the store of the copy between two reads" as the design; that copy is what hides the mixed reads in the optimised build.

3. Because the effect depends on the processor, measure it and record it:
   - M13 and M14, 20 runs each, in clang 18 Release under load (for example next to three busy loops and inside `ctest -j4`) and in gcc Debug.
   - The same runs for the test of 9a92273^, side by side.
   - Write the rates into reports/FINAL-tester.md, which has no entry for 9a92273 yet. If M14 does not reach 20 of 20, state the rate there.

Do not take the reviewer's proposal (count the reads that straddle a write and wait for a minimum of them) as the fix:
- The test cannot see such a read. `published` (:250) is raised after the block, not at the write, and the product's count is private (core/src/core_impl.hpp:859).
- The number of such reads did not fall: it is about 500 per run in both versions.

If the in-place loop does not hold up on another machine, the fallback is to keep the single-read step of 9a92273^ in the reader next to the bursts. In my runs that gave only 5 to 50 mixed reads per run under M13, so it is the weaker option.

### 指摘 tests-2: T4 leaves the last snapshot slot uncovered in OutputProfileSnapshotFreed: an off-by-one there passes every test I ran

- 重さ（指摘した側）: minor
- 場所: `core/test/indep_final_fixes_test.cpp`:573
- 反証の側の判定: confirmed、重さ minor

**Claim.** T4 (commit cce2575) pins the last slot in RampSnapshot's loop and in SnapSlotOf (both mutations are caught at :303), but the third place with the same bound, OutputProfileSnapshotFreed (core/src/output_profile.cpp:457 'if (slot >= im.cfg.snapCap) return;'), is exercised only by SlotFreedDuringAFadeAndTakenAgain, which uses the default capacity of 64 (:573 'Rig r(Cfg());') and 2 slots. With the bound changed to 'slot + 1u >= im.cfg.snapCap' the last slot keeps its weight when its bank goes away, and the next snapshot that takes the slot is applied although no profile selects it. No test fails.

**Evidence.** Mutation C-slot-freed in a scratch copy (gcc Debug): indep_core_final_fixes_test rc=0 (13 tests), livelink_indep_final_fixes_test rc=0, core_output_profile_test rc=0, indep_core_output_profile_test rc=0 (mut-gd.log, mut-gd3.log). The neighbouring mutations are caught: C-slot-loop and C-slot-of fail NamedChains/RandomChainsSettleWithTheLastSwitch at :303 x8 ('ends on the last slot: level 0.309359193 ... expected 0.2...').
That the mutation is not harmless: a scratch-only test (capacity 1, snapshot S1 fading out, its bank unloaded, another bank's snapshot loaded into the same slot, no profile selecting a snapshot, 4 blocks) passes on the unmutated product and fails on the mutant: 'FAILED: std::fabs(r.out[0] - plain) < 1e-4f * plain  capacity 1: level 0.259660512 with no snapshot selected, plain 0.309359193'. The product at 249f7ea is right.

**Reproduction.** /home/user/sonus-refute/scratch/round3/review-tests/: python3 mut.py $PWD/build-gd C-slot-freed (independent tests only) and C-slot-freed+wide; the added test is gap/core-add.txt (appended to a scratch copy of the test file for the run, then removed); output in mut-gd3.log.

**Suggested fix.** In SlotFreedDuringAFadeAndTakenAgain run the scene also with the snapshot capacity equal to the number of snapshots loaded at one time (Rig r(Cfg(), 1u)), and add a check right after the freed slot is taken again and before any profile selects it: the level is the plain one. Keep the default-capacity run.

**Verifier (correctedClaim).** Reproduced, with three corrections of detail. (1) At 249f7ea no registered test frees the last snapshot slot, so an off-by-one in the guard of OutputProfileSnapshotFreed (/home/user/sonus-refute/wt/final/core/src/output_profile.cpp:457, `slot >= im.cfg.snapCap` -> `slot + 1u >= im.cfg.snapCap`) passes the whole tree, not only the 4 binaries the reviewer ran: 10 test binaries call the function (19 calls in all), every call at slot 0 or 1 of 64, or slot 0 of 8. (2) SlotFreedDuringAFadeAndTakenAgain (/home/user/sonus-refute/wt/final/core/test/indep_final_fixes_test.cpp:572-613, `Rig r(Cfg());` at :573) uses ONE slot, not two: slot 0 of 64 is freed and taken again (the free list is LIFO, base/include/snd/base/pool.hpp:55-60); and it is not the only test that reaches the function, only the only one in the independent final-fixes files. (3) The mutant's effect is transient: the stale weight of the last slot is applied to the next snapshot that takes the slot only until the old fade ends (at most the transition time); after that it is 0. The product at 249f7ea is right, the tester's report makes no false statement (T4's brief named only the loop, and the tester did what it asked); this is a residual coverage gap of the same family as indep-4, on a guard that is purely defensive (its one caller, core/src/bank_registry.cpp:655, always passes a slot below the capacity).

**Verifier (evidence).** All work under /home/user/sonus-refute/scratch/round3/verify-tests/slotfreed/ (own copy of 249f7ea via git archive, gcc 13 Debug, tool-core, Opus OFF; the worktree was not changed).

1. Code read. output_profile.cpp:136 (SnapSlotOf), :169 (RampSnapshot loop) and :457 (OutputProfileSnapshotFreed) carry the same bound. The only caller of :455 is bank_registry.cpp:655 (a snapshot's refCount reaches 0). Slots are handed out ascending from 0 and reused LIFO (pool.hpp:55-60), so slot cap-1 is used only when `cap` snapshots are loaded at once. sys_dsp.cpp:525-537 applies snapWeight[s] only to live snapshot rows, so a stale weight shows only once another snapshot takes the slot.

2. Mutation run (one line changed, diff at :457 only): indep_core_final_fixes_test rc=0 `13 test(s) run, 0 failed`; core_output_profile_test `37 test(s) run, 0 failed`; indep_core_output_profile_test `43 ... 0 failed`; livelink_indep_final_fixes_test `9 ... 0 failed`; core_output_profile_bank_test `10 ... 0 failed`; indep_core_output_profile_bank_test `14 ... 0 failed` (mut-*.log).

3. Controls, same build, unchanged test file (ctl-*.log): C-slot-loop rc=1 and C-slot-of rc=1, both failing NamedChainsSettleWithTheLastSwitch and RandomChainsSettleWithTheLastSwitch at indep_final_fixes_test.cpp:303 x8 (`A(S1) -> S2 long -> S3 short (ends on the last slot): level 0.309359193 after the last switch, expected 0.221180737`); C-slot-freed rc=0 `13 test(s) run, 0 failed`. So the reviewer's statement about the two neighbours holds.

4. Whole tree, without rebuilding it: every registered test of /home/user/sonus-refute/wt/final/build (ctest --show-only=json-v1: 460 tests) whose executable contains the symbol was run under gdb with a breakpoint on snd::core::OutputProfileSnapshotFreed printing slot and im.cfg.snapCap (probe.gdb, sweep.py, sweep.log): 241 ran (240 exited normally, tool_replay_cli_bad_input exited 2 as its WILL_FAIL expects), 202 have no such symbol, 4 are DISABLED, 13 are cmake/compiler driven. `total calls 19 calls at the last slot 0`. Callers: indep_g3_mix_test 1 (maxslot 0, cap 64), indep_core_output_profile_test 2 (1, 64), indep_core_final_fixes_test 1 (0, 64), core_output_profile_test 1 (0, 64), core_output_profile_bank_test 1 (0, 64), tool_output_profile_live_test 1 (0, 64), tool_indep_output_profile_live_test 8 (1, 64), integration_indep_output_profile_pipeline_test 1 (0, 64), integration_device_profile_acceptance_test 1 (0, 8), integration_indep_device_profile_acceptance_stress_test 2 (0, 8). The 7 sonus-replay command lines of tool_indep_s7_live_cli_* run directly under the same probe: 0 calls each. The mutant differs from the product only for slot == cap-1, so none of these runs can tell them apart. Not run: embed_subproject (it builds a host project), the 4 DISABLED tests, any configuration other than gcc Debug.

5. The mutant is not equivalent. Scratch-only tests appended to a copy of the test file (gap-add.txt; the body of SlotFreedDuringAFadeAndTakenAgain with a capacity argument and one optional check after `r.Load("two", ...)` and before `r.Dev(kKinds[2])`):
 - mutant (gap-mut.log): A_ExistingChecksWithCapacityOne OK; B_SuggestedFixDefaultCapacity OK; C_SuggestedFixCapacityOne FAILED `indep_final_fixes_test.cpp:873: FAILED: std::fabs(r.out[0] - plain) < 1e-4f * plain  capacity 1: level 0.258814663 right after the freed slot is taken again, plain 0.309359193`; `16 test(s) run, 1 failed`.
 - product 249f7ea (gap-orig-1..3.log): `16 test(s) run, 0 failed`, 3 of 3.
 So capacity 1 alone does not show it (A passes on the mutant) and the new check alone at the default capacity does not either (B passes); both together do. The scene is deterministic: 256-frame blocks, 3 blocks until unloaded, 2 blocks to load the second bank, i.e. about 35 blocks into a 187-block fade, stale weight about 0.8.

6. The expected value of the added check comes from a document, not from the code: design.md 4.7 (/home/user/sonus-refute/wt/final/spec/architecture/design.md, 「スナップショットの重ね方」): the profile's weight adds to the game's, and when the profile's bank is removed the snapshot's contribution is gone without waiting for the transition time; a snapshot that neither the game nor a profile applies has weight 0, so the level is the plain one.

7. Brief and report: prompts/b-tester-FINAL-fixes.md:64 (T4) asks for the loop case only; reports/FINAL-tester.md:255 claims only that; STATUS.md:1122 rated the parent finding indep-4 as 軽い.

**Verifier (fixAdvice).** Test-only, in the tester's own file /home/user/sonus-refute/wt/final/core/test/indep_final_fixes_test.cpp (the edit has to be named in a brief, as the rules require; it only adds checks). In SlotFreedDuringAFadeAndTakenAgain: run the existing body for two capacities, `for (std::uint32_t slots : {0u, 1u}) { Rig r(Cfg(), slots); ... }` (the scene bank has no snapshot and the two snapshot banks are never loaded together, so capacity 1 fits), and add one check between `r.Load("two", ...)` and `r.Dev(kKinds[2])`: `std::fabs(r.out[0] - plain) < 1e-4f * plain` with the capacity in the message, expectation from design.md 4.7. Both parts are needed: capacity 1 without the check and the check at the default capacity each pass on the mutant; together they fail on it at the new line (level 0.258814663 against plain 0.309359193) and pass on 249f7ea 3 of 3. Keep the default-capacity run and every existing check. No product change; the guard at output_profile.cpp:457 is correct. Optionally add the row to the mutation table of reports/FINAL-tester.md.

### 指摘 tests-3: The wrap tests pin the order across the wrap but not the moment the wrap takes effect: three boundary mutations pass

- 重さ（指摘した側）: minor
- 場所: `livelink/test/indep_final_fixes_test.cpp`:599
- 反証の側の判定: confirmed、重さ minor

**Claim.** AnswersAcrossTheWrapKeepTheOrderOfTheQueries (:599) and AfterTheWrapTheNextSeqIsTheOldest (:629) catch the removal of 'wrapped ||' and the old AgeOf, but three plausible wrong forms of the same lines (livelink/src/client.cpp:205-214) pass them, and also pass the implementer's LivelinkV12Compat.OutputStateOrderAcrossTheWrapOfTheSeq. (a) 'wrapped' set one frame late (only when the next seq is taken): while seqOut is 0 nothing counts as issued, so the answer to seq 0xFFFFFFFF that arrives before the client sends its next frame never answers WaitOutputState. This is the defect item 43 fixed, left in one state. (b) seq 0 counted as issued after the wrap ('wrapped || (seq != 0u && seq < seqOut)'), against livelink-protocol.md 9.3 ('0 でないどの seq も出したものになり': only non-zero seqs). (c) 'wrapped' set one seq early (when seqOut reaches 0xFFFFFFFF): a state of 0xFFFFFFFF that came before that seq was issued then answers the query that takes it. The product at 249f7ea is right in all three.

**Evidence.** Scratch copy, gcc Debug: L-wrap-late, L-seq0-afterwrap, L-wrap-early: livelink_indep_final_fixes_test rc=0 (9 tests) and livelink_v12_output_test rc=0 for each (mut-gd.log, mut-gd2.log, mut-gd3.log). For comparison L-wrapped fails :612/:613 and L-ageof fails :642 x3 and :647.
Scratch-only tests written with the file's own Pair helper pass on the unmutated product and fail on the mutants (mut-gd4.log): (a) 'FAILED: p.c->WaitOutputState(q, 500, &got)  the answer to seq 0xFFFFFFFF did not answer the wait'; (b) 'FAILED: p.Latest(&seq) == 1u && seq == a  after the wrap a state of seq 0 replaced the answer (state 9, seq 0)'; (c) 'FAILED: !p.c->WaitOutputState(b, 100, &got)  a state that came before seq 0xFFFFFFFF was issued answered it (state 9)'.
On the tester's reading of 9.3 for AfterTheWrapTheNextSeqIsTheOldest: 9.3 defines 'latest' by the order in which the client issued the seqs and says that after 2^32 - 1 seqs every non-zero seq is an issued one; the seq the client would take next was then issued a whole round ago, so it is the oldest. I found no second reading of the text under which the test's expectation is wrong; the limitation 9.3 declares (a stale state can answer a later wait after the wrap) is not pinned by the test.

**Reproduction.** /home/user/sonus-refute/scratch/round3/review-tests/: python3 mut.py $PWD/build-gd L-wrap-late+gap L-seq0-afterwrap+gap L-wrap-early+gap; added tests in gap/ll-add.txt (G1) and gap/ll-add2.txt (G2b, G3b), appended to a scratch copy of the test file for the run and removed afterwards.

**Suggested fix.** Add three short cases to the independent wrap tests: (1) SetNextSeqForTesting(0xFFFFFFFF), one query, answer it at once, WaitOutputState is true; (2) after the wrap, with the answer to the query issued before the wrap held, a state of seq 0 does not replace it; (3) SetNextSeqForTesting(0xFFFFFFFE), one query, a state of 0xFFFFFFFF with nothing held, then the query that takes 0xFFFFFFFF is not answered by it.

**Verifier (correctedClaim).** Reproduced as stated, with one wording correction. At 249f7ea three wrong forms of livelink/src/client.cpp:205-214 pass every test that can reach the wrap (the only callers of Client::SetNextSeqForTesting are livelink/test/indep_final_fixes_test.cpp:604/:634 and livelink/test/livelink_v12_output_test.cpp:1870; without that setter a test would need 2^32 - 2 frames, so no other test in the tree can tell them apart):
(a) 'wrapped' set only when the next seq is taken (`if (seqOut == 0u) { seqOut = 1u; wrapped = true; }`): while seqOut is 0, Issued() is false for every seq, so an answer that arrives after seq 0xFFFFFFFF was issued and before the client sends its next frame never answers WaitOutputState. Against 9.3 (the seq was issued when the answer arrived).
(b) `return wrapped || (seq != 0u && seq < seqOut);`: after the wrap a state of seq 0 counts as issued; it replaces a held answer to a query issued before the wrap and, with nothing held, answers waits. Against 9.3 ('0 でないどの seq も出したものになり').
(c) 'wrapped' set one seq early (`if (seqOut == 0u || seqOut == 0xFFFFFFFFu) wrapped = true;`): a state of 0xFFFFFFFF that arrives before 0xFFFFFFFF is issued, with nothing held, later answers the query that takes 0xFFFFFFFF. Against 9.3 (a seq not issued at arrival never answers WaitOutputState).
The reason is the same in all three: both wrap tests (:599, :629) and the implementer's OutputStateOrderAcrossTheWrapOfTheSeq issue every seq across the boundary before the first state is sent, and none sends seq 0 after the wrap.
Correction: the sentence 'This is the defect item 43 fixed, left in one state' is not exact. Item 43 (7e52998) changed no product behaviour (it added the 4-line setter, tests and one document sentence); the 'wrapped' logic came with item 22. What is left unpinned in one state is the clause item 43 (c1) was written to pin. The product at 249f7ea is right in all three cases; no statement in the tester's report (reports/FINAL-tester.md:263-273) or in the acceptance report is made false by this gap; the clauses the briefs name ('wrapped ||', AgeOf, 0 skipped) are pinned.

**Verifier (evidence).** Independent reproduction, method different from the reviewer's (no scratch build of the tree): mutated copies of livelink/src/client.cpp compiled in my scratch directory with the flags of /home/user/sonus-refute/wt/final/build/compile_commands.json, then linked in front of the prebuilt libsonus_livelink.a together with the prebuilt test objects of that build (scripts: /home/user/sonus-refute/scratch/round3/verify-tests/wrapb/mk.py and /home/user/sonus-refute/scratch/round3/verify-tests/wrapb/link.sh; logs in /home/user/sonus-refute/scratch/round3/verify-tests/wrapb/log/). The worktree was not touched (git status --porcelain: 0 lines).

1. Controls (prove the mutated object is the one in effect, and match the reviewer's line numbers):
- unmutated: livelink_indep_final_fixes_test '9 test(s) run, 0 failed', livelink_v12_output_test '32 test(s) run, 0 failed'.
- without 'wrapped ||': indep_final_fixes_test.cpp:612 and :613 FAILED (AnswersAcrossTheWrapKeepTheOrderOfTheQueries); livelink_v12_output_test.cpp:1884/:1885 FAILED.
- AgeOf back to 'seqOut - seq': indep_final_fixes_test.cpp:642 x3 and :647 FAILED (AfterTheWrapTheNextSeqIsTheOldest); livelink_v12_output_test.cpp:1894/:1895/:1897 FAILED.

2. The three mutants against the existing tests (whole binaries): wrap-late, seq0-afterwrap, wrap-early: livelink_indep_final_fixes_test rc=0 '9 test(s) run, 0 failed' and livelink_v12_output_test rc=0 '32 test(s) run, 0 failed' for each. Repeated 5 times each with --filter Wrap / OutputStateOrderAcrossTheWrapOfTheSeq / StatesOfSeqsNotIssuedAndOfSeqZeroAreTheOldest: rc=0 every time; under the CI condition (setpriv ... taskset -c 0) the indep binary: rc=0 for each mutant.

3. Derivation a reader can check: AnswersAcrossTheWrapKeepTheOrderOfTheQueries (:604-:609) issues a, b, c, d (0xFFFFFFFE, 0xFFFFFFFF, 1, 2) before the first Answer at :610; AfterTheWrapTheNextSeqIsTheOldest (:634-:638) issues 0xFFFFFFFF and 1 before the first Answer; the implementer's test issues 0xFFFFFFFF and then ReadCell (seq 1) at livelink_v12_output_test.cpp:1871-1873 before SendState at :1882. So when the first state arrives, seq 1 has always been taken ('wrapped' is true in the product and in (a) and (c) alike), and no test sends seq 0 after the wrap ((b)). grep shows seqOut/wrapped are written only at client.cpp:95-96, :205-207 and :842.

4. Scratch-only cases written with the file's own Pair helper (/home/user/sonus-refute/scratch/round3/verify-tests/wrapb/t/indep_final_fixes_gap_test.cpp, appended to a scratch copy of the test file; 5 cases). On the unmutated product: '5 test(s) run, 0 failed' (0 failures in 20 runs alone and 15 under the CI condition). On the mutants (caught in 15 of 15 runs):
- wrap-late: ':663: FAILED: p.c->WaitOutputState(q, 500, &got)  the answer to seq 0xFFFFFFFF did not answer the wait' and ':664 got.profile == 7u (lhs: 0)'.
- seq0-afterwrap: ':679: FAILED: st == 1u && seq == a  after the wrap a state of seq 0 replaced the answer (state 9, seq 0)'; also, with nothing held, ':691: FAILED: !p.c->WaitOutputState(a, 100, &got)  after the wrap a state of seq 0 answered the wait for the query before the wrap'.
- wrap-early: ':705: FAILED: !p.c->WaitOutputState(b, 100, &got)  a state that came before seq 0xFFFFFFFF was issued answered it (state 9)'. (A variant with the answer to 0xFFFFFFFE held does not catch this mutant: AgeOf keeps the held answer; the 'nothing held' form is the one that discriminates.)

5. Documents: spec/interface/livelink-protocol.md:394-397 (9.3) supports all three expectations; livelink/include/snd/livelink/client.hpp:253-256 says the same ('every non-zero seq'). Item 43's commit 7e52998 touches the product only at client.cpp:840-843 (the setter).

Not run: other compilers/configurations (the logic is integer arithmetic under a mutex; nothing configuration-dependent).

**Verifier (fixAdvice).** Tests only; no product change. Add three short cases to livelink/test/indep_final_fixes_test.cpp (the independent tester's file; the existing Pair helper is enough, heartbeat is already 600000 ms so no frame takes a seq in between), expectations taken from 9.3:
(1) SetNextSeqForTesting(0xFFFFFFFF); q = QueryOutput (REQUIRE q == 0xFFFFFFFF); Answer(7, q) at once, before any other frame; WaitOutputState(q) is true with profile 7.
(2) SetNextSeqForTesting(0xFFFFFFFF); a = QueryOutput, b = QueryOutput (0xFFFFFFFF, 1); Answer(1, a); Answer(9, 0); LatestOutputState still gives state 1 with seq a. (Optionally also: with nothing held after the wrap, a state of seq 0 answers neither WaitOutputState(a) nor (b).)
(3) SetNextSeqForTesting(0xFFFFFFFE); a = QueryOutput; Answer(9, 0xFFFFFFFF) with nothing held; b = QueryOutput (REQUIRE b == 0xFFFFFFFF); WaitOutputState(b, short timeout) is false. Use the 'nothing held' form: with an answer held, AgeOf alone keeps it and the early-wrap form is not caught.
Working text for all three is in /home/user/sonus-refute/scratch/round3/verify-tests/wrapb/t/indep_final_fixes_gap_test.cpp (cases V1, V2, V2n, V3): passes on 249f7ea, fails on each wrong form. Nothing existing needs to be removed or loosened. If the orchestrator prefers not to open another tester round, this can be recorded as a known limit of the wrap tests instead: the product is right and the path needs 2^32 - 1 frames from one Client.

## 観点: merge-text（main の取り込みを文字として見る: 衝突、両方が変えたファイル、番号の付け替え、ビルドのファイル、テスト台帳）

### 確かめて問題が無かったこと

All by commands in scratch (/home/user/sonus-refute/scratch/round3/review-merge-text/); the worktree was not changed (`git status --short` empty at the end).

(a) Classification redone over base 979a121 / branch 508810d / main dd91f2f / result 249f7ea: 933 paths untouched and equal; 84 main-only (80 equal to main, 4 differ: 3 .augur files, web_audio_output_device.hpp = one comment block with UNVERIFIED); 253 branch-only (213 equal, 40 differ: every hunk read, only renumbering, same-set range rewrites, the new WebAudio API test, FakeDeviceSetup::backend with unchanged default Alsa, 3 files from later branch commits); 21 both-changed. `git merge-file --diff3` redone for the 21: 9 equal to the automatic merge, the rest differ only by the intended resolutions; both sides' hunks present. No conflict markers, no duplicate headings or section numbers, no mode changes, submodule pointer equal on all three, main's only deletion is ci.yml (kept, O25).
(b) Outside spec/handoff every `D-22[0-4]` hit has main's meaning (plus one quotation of the reserved range in the proposal); D-240..D-244 match the table in 39 files; every rewritten range denotes the same decision set; CONTRACTS.md rows 196 / 216 / 204 -> 224, none lost or doubled; main's row "1.2（physics 衝突音）" kept.
(c) `git diff 508810d 249f7ea -- contract`: 7 files, 21 lines each way, all on lines the task added; code identical after stripping comments except the message string of one static assertion (contract/test/indep_contract13_test.cpp:197 "D-221" -> "D-241"), so the commit's "コメントだけ" is off by that one string.
(d) Tests: scratch configures of all three trees, gcc Debug: plain 363 / 309 / 369, tool-core 452 / 386 / 460; union == merged, 0 missing, 0 extra; names equal `ctest -N` of the worktree's build; command and properties of all 460 tests equal to the side they come from (ctest json). MinGW configure: 446 / 377 / 451, union == merged after normalising the "(Disabled)" suffix. SND_TEST definitions 3995 / 3042 -> 4033 = union + 4 new, none missing, none doubled; check lines of replay_test.cpp identical to the branch. The 12 branch tool tests that become real Windows tests through main's changes compile with MinGW (built in scratch, -j2).
(e) Build files: SND_* cache options equal the union; add_library / add_executable / snd_add_test declarations 280 / 250 -> 285, none doubled, none missing; in 11 CMake files each source-file token occurs base + branch delta + main delta times (covers the Tela-only parts). Per-object compile flags and per-target link flags compared for gcc Debug, clang-18 Debug, clang-18 thread and MinGW (compile_commands.json and build.ninja of 12 scratch configures): 1019 objects, none of either side missing; differences only the intended ones (platform_alsa_test include, main's split of the build-tool edge tests, replay_test includes). Thread sanitizer: link flags equal the branch's on every target (main's targets also get -shared-libsan and the rpath), compile flags equal both sides. cmake/SonusOptions.cmake equals the automatic merge; /wd4127 and the clang thread block are in different branches of the if.
(f) praesidium.json: 254 units, none doubled, all 211 branch and 64 main units present, main's 64 unchanged, no branch unit lost a define or standard; the only per-unit setting that changed is `platforms` of build_edge_test.cpp and json_wav_edge_test.cpp (main's entry, reported; their POSIX include is behind #if). Every changed .c / .cpp of `git diff 979a121 249f7ea` (216) has a unit; the only changed source without one is platform/src/apple/ios_audio_session.mm. All 234 units that the Linux tool-core build compiles were compared with /home/user/sonus-refute/wt/final/build/compile_commands.json, not just ten: no unit lacks an include directory the build uses; defines equal except the Windows trio and SND_PLATFORM_HAVE_ALSA=1 on 9 platform units (main's form); string-valued defines are dropped by main's tool. All 83 units whose include lists changed are among them. A static include-closure check over all 254 units (also Tela, Windows, Apple, Web) finds every repository header reachable. The 30 units neither side had: 29 files main changed, 1 the branch changed; 22890e4 adds exactly tool/test/patch_editor_test.cpp. Ledger: every registered, enabled test is listed except the 8 reported ones; every test whose name starts with a module name is listed under that module; tests.jsonl, timing-tests.json and layers.json regenerate identically on Linux; every ledger target and test exists in a Windows (MinGW) configuration.
(g) .anatomia/layers.json: 116 tracked directories, 116 globs, none missing, none stale; the 9 directories new since 979a121 each have a layer.
(h) ci.yml identical to 508810d. The two locale tests: pass here by building the locale with localedef; with localedef absent (PATH = empty directory) and with a localedef that exits 1 both FAIL ("... locale not available; provision it for the POSIX locale lane"), they do not skip. ci.yml does not install `locales`; GitHub's ubuntu-24.04 toolset list has it, so the jobs should pass (not run on a runner). main's other new tests need no extra package.
(i) The four commit messages match what I found, apart from the two imprecisions named in finding 1 and in (c); model names only in trailer lines; none in the tree outside spec/handoff.
Cross-side reading for code that cannot be built here: the branch added no virtual function that main's WebAudioOutputDevice would have to implement (same override set as the other backends); in tool headers main changed only kScreenCount / kTabOrder, the branch only comments and AuditionRouter::SetTarget (same signature); the screen lists in tool/test/CMakeLists.txt contain `suggest`.

### 確かめていないこと

Not run: anything on Windows (cl, clang-cl, `sync_ledger.mjs --check` there, the Augur run); tools/augur/run_test.cmake (needs CMake 3.29, here 3.28.3; that unknown test names are ignored by `ctest --tests-from-file` is from CTest's documentation, not a run); Emscripten (the Web Audio backend and its unit); the Tela UI and app (read and token-counted only); Apple code; a hosted GitHub runner (the five jobs); a real Praesidium run (Revisor is outside my directories); MSVC behaviour of the %zu format warnings MinGW prints for the newly real tool tests. I did not rerun the whole test suite or the sanitizer suites: I ran the two locale tests from the existing build, configured twelve build trees and compiled 14 objects with MinGW. Whether main's ledger at dd91f2f is clean under `--check` on Windows is assumed from main's README, not checked.

Dropped findings: 0. Observations I did not count because they are main's own or older than the merge: README.md:132-134 has TAB characters inside three Windows commands (main's text); README.md:246 refers to a `[mingw]` label that does not exist (already so at 508810d:233); CONTRACTS.md:324 (D-186) still says 12 screens although main added Suggest (13); main's two locale tests never remove /tmp/sonus-test-locales-<pid> (285 such directories, 812 MB, in this container from all sessions; I removed only the four my own runs created); main's history row "1.2（physics 衝突音）" dated 2026-12-14 now sits in a document whose version is 1.3 (text only, reported in MERGE-main.md section 6).

Memory: nothing from memory was used. Nothing new worth saving beyond what this report states.

### 指摘 merge-text-1: `.augur/domain-tests.json` is a post-processed hybrid: not the tool's output on Linux, and not "main's Windows form" either (104 domain entries of 15 of main's own tests changed)

- 重さ（指摘した側）: minor
- 場所: `.augur/domain-tests.json`:
- 反証の側の判定: confirmed、重さ minor

**Claim.** Commit 3111d94 says the ledger is the output of tools/augur/sync_ledger.mjs "main と同じ Windows の形に合わせた", and MERGE-main.md section 4 says the Linux output was "put into main's form" (8 tests and 6 targets left out) and only that Windows-stubbed tests "may get fewer domains". The tree itself shows it is not main's form. The committed file equals the Linux output minus those 8 tests / 6 targets and nothing else. For 15 tests that main's Windows-generated ledger already lists (the POSIX-only stubs: api_indep_create_test, api_indep_host_fix_test, api_indep_host_fs_test, codec_opus_test, codec_indep_opus_robust_test, integration_indep_io_reopen_test, integration_indep_source_reload_test, integration_indep_source_reload2_test, io_adv_stress_test, io_reload_test, jobs_adv_rt_workers_test, jobs_indep_rt_contract11_test, jobs_rt_stack_test, platform_indep_audio_driver_test, source_parallel_test) the merge replaced main's entry (own module + build-system + contract, as tools/augur/README.md:33 describes) by the Linux link relations: 104 (domain, test) pairs added to main's entries. The two branch tests that are stubs on Windows (tool_indep_output_profile_editor_test, tool_indep_output_profile_replay_test) are listed under 18 domains instead of 3, and two branch tests that CMake does not register with cl / clang-cl (contract_indep13_c11_header, contract_indep13_cxx17_header, contract/test/CMakeLists.txt:47 `if(NOT MSVC)`) are listed although the report's rule was to leave out what Windows does not register (tools/augur/run_test.cmake:61-67 configures with Visual Studio on Windows). So `sync_ledger.mjs --check` is stale on Linux (run) and, by this derivation, also on the Windows host that main generates the ledger on (not run). tools/augur/README.md:25 says "台帳を手で編集しない". Practical effect is small: on Windows a domain run builds and runs a few more stubs (reported Skipped) and unknown names are ignored by `ctest --tests-from-file`; on a Linux host the 8 left-out tests (among them platform_alsa_test and platform_indep_alsa_test, which cover ALSA code this task changed) are never selected by a domain bundle.

**Evidence.** Run in scratch (script inline in my session, data under /home/user/sonus-refute/scratch/round3/review-merge-text/): comparing `git show dd91f2f:.augur/domain-tests.json`, the committed file and a Linux regeneration in a scratch clone (`node tools/augur/sync_ledger.mjs` in .../clone): "main tests 363 whose domain set grew in the merged file: 15 shrank: 0"; e.g. "api_indep_create_test main: ['api','build-system','contract'] | merged: 17 | linux regen: 17"; "entries (domain,test) added for tests main already listed: 104 {'bank': 6, 'base': 15, 'buildtool': 6, 'codec': 6, 'core': 6, 'dsp': 6, 'io': 7, 'jobs': 9, 'livelink': 3, 'music': 3, 'platform': 12, 'source': 5, 'test-support': 12, 'vendored-third-party': 8}"; "tests whose domains differ between merged and Linux regeneration: 0". `node tools/augur/sync_ledger.mjs --check` in the scratch clone: `stale: .augur/domain-tests.json, praesidium.json`; the regenerated domain file differs from the committed one by exactly 8 tests and 6 targets. MinGW configure of the merged tree (cfg-final-mingw.log): "Sonus: 25 POSIX-only tests are not built on this platform" = main's 21 + core_binaural_load_test, core_output_stage_load_test, tool_indep_output_profile_editor_test, tool_indep_output_profile_replay_test. Ledger: contract_indep13_c11_header -> ['build-system','contract'] (main: not listed). spec/handoff/device-adaptive-audio/reports/MERGE-main.md:43,46 and the body of 3111d94 for the claims. Not run: anything on Windows; run_test.cmake (needs CMake 3.29, here 3.28.3).

**Reproduction.** python3 over the three JSON files as described (git show dd91f2f:.augur/domain-tests.json vs /home/user/sonus-refute/wt/final/.augur/domain-tests.json vs /home/user/sonus-refute/scratch/round3/review-merge-text/clone/.augur/domain-tests.json); /home/user/sonus-refute/scratch/round3/review-merge-text/cfg-final-mingw.log and cfg-main-mingw.log for the stub lists

**Suggested fix.** Either regenerate the three generated files with `node tools/augur/sync_ledger.mjs` on the Windows host main uses and commit that output, or keep the file and say exactly what it is in MERGE-main.md section 4 and the PR text: Linux output minus 8 tests and 6 targets; 15 of main's tests and 2 branch tests carry Linux domain sets, 2 branch header tests are not registered under MSVC; `--check` is expected stale on both platforms until regenerated on Windows.

**Verifier (correctedClaim).** Every factual statement of the finding reproduces; I could not refute any of it. Precisely:

1. `.augur/domain-tests.json` at 249f7ea is, byte for byte, the Linux output of `tools/augur/sync_ledger.mjs` with 8 tests and 6 targets removed and nothing else changed.
2. It is not main's Windows form. For 15 tests that main's committed ledger already lists (the POSIX-only stubs), the merge replaced main's 3-domain entry by the Linux link closure: 104 (domain, test) pairs added to main's own entries, 0 removed. The two branch stubs (`tool_indep_output_profile_editor_test`, `tool_indep_output_profile_replay_test`) carry 18 domains instead of 3 (30 more pairs). Total 134 pairs more than a Windows-toolchain regeneration of the same tree, in 17 tests; the test-name and target-name sets are otherwise identical to that regeneration (435 / 401).
3. `contract_indep13_c11_header` and `contract_indep13_cxx17_header` are registered only under `if(NOT MSVC)` (contract/test/CMakeLists.txt:47) and are listed (in `build-system` and `contract`); main's files were generated with an MSVC front end (main's praesidium.json has `_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN`, which only cmake/SonusOptions.cmake:92 inside `if(MSVC)` sets), so a regeneration there would not list them. Derived, not run under MSVC.
4. So `--check` is stale on Linux (run) and would be stale on main's Windows host too (derived with a calibrated MinGW proxy, see evidence; real Windows not run). tools/augur/README.md:25 「台帳を手で編集しない」 and :33 (stub tests get only their own module) are as quoted.

Refinements to the reviewer's text (none changes the verdict):
- The line reference is tools/augur/run_test.cmake:65-69, not 61-67.
- On Windows the committed file is a strict superset of the Windows form (nothing under-selected there); all 401 listed targets exist under a Windows toolchain (stubs are real executables, cmake/SonusModule.cmake:141-148), so no domain run breaks. The effect is 17 stub tests built and run (exit 77, Skipped) in more domain runs, and 2 names that MSVC does not register.
- The "8 left-out tests are never selected on a Linux host" part is inherited from main's own file (the same 8 are missing at dd91f2f) and is the disclosed, necessary choice (run_test.cmake:75-78 builds the listed targets by name, so ALSA / POSIX targets would break a Windows run). That part is not a defect of the merge.
- MERGE-main.md:43 did disclose the scratch-script post-processing, and :46 did say "Not checked: --check on Windows ... may get fewer domains". What is wrong is the unqualified wording: "put the Linux output into main's form" (MERGE-main.md:43), "main と同じ Windows の形に合わせた" (body of 3111d94), and STATUS.md:1212, which describes the change to main's `.augur/domain-tests.json` only as 「台帳に作業ブランチのテストを足した」 although 15 of main's own entries changed. The difference was checkable here without Windows (diff against main's committed file), so "may" understates a known fact.

**Verifier (evidence).** All run in /home/user/sonus-refute/scratch/round3/verify-merge-text/ (my own clones of the worktree's repository; nothing written to the worktree). I did not reuse the reviewer's clone or data.

A. Committed vs main (cmp.py over `git show dd91f2f:.augur/domain-tests.json` and `git show 249f7ea:.augur/domain-tests.json`): "main tests 363 merged tests 435", "main tests missing in merged []", "grew 15 shrank 0", "pairs added 104 {'bank': 6, 'base': 15, 'buildtool': 6, 'codec': 6, 'core': 6, 'dsp': 6, 'io': 7, 'jobs': 9, 'livelink': 3, 'music': 3, 'platform': 12, 'source': 5, 'test-support': 12, 'vendored-third-party': 8}"; e.g. "api_indep_create_test main: ['api','build-system','contract'] | merged n= 17". The 15 names are exactly the reviewer's list. Both branch stubs: 18 domains; `contract_indep13_c11_header` / `_cxx17_header`: ['build-system','contract'], main: [].

B. Linux regeneration (clone-final at 249f7ea, `node tools/augur/sync_ledger.mjs`): "19 domain records (443 CTest tests; 13 timing tests ...)". On the pristine committed files `node tools/augur/sync_ledger.mjs --check` prints "stale: .augur/domain-tests.json, praesidium.json (run node tools/augur/sync_ledger.mjs)", exit 1. cmp2.py committed vs regen: only in regen = the 8 tests (3 buildtool_*_posix_test, codec_runtime_has_no_encoder, platform_alsa_test, platform_indep_alsa_test, tool_indep_s7_live_Defect_ReplayOfAHugeBlockNumberDoesNotEnd, tool_indep_s7_live_hang_small) and 6 targets; "common tests whose domain set differs: 0". Byte check: regen with those 8 tests / 6 targets filtered out and re-serialised as the tool does (`JSON indent 1 + newline`) == committed file: True (354783 bytes both).

C. Windows form, by a calibrated proxy. I configured `build-augur-debug` with the MinGW cross toolchain (-DCMAKE_SYSTEM_NAME=Windows, x86_64-w64-mingw32-g++-posix; so `WIN32` is true and the stub logic of cmake/SonusModule.cmake:124-148 runs) and then ran the unchanged `sync_ledger.mjs`.
 - Calibration at dd91f2f (clone-main-mingw): "21 POSIX-only tests", "19 domain records (363 CTest tests; 11 timing ...)", and `git status --short` shows only ` M praesidium.json` -> the regenerated `.augur/domain-tests.json` (and tests.jsonl, timing-tests.json, layers.json) is byte-identical to what main committed. So the proxy reproduces main's Windows domain file exactly.
 - At 249f7ea (clone-final-mingw): "25 POSIX-only tests", "435 CTest tests", ` M .augur/domain-tests.json`. cmp2.py committed vs proxy: tests 435 / 435, none only on one side; "common tests whose domain set differs: 17" = the 15 main stubs + the 2 branch stubs, always committed-minus-proxy non-empty and proxy-minus-committed empty; targets 401 / 401, same 17 differ. Per domain the committed file has 134 extra pairs (base 17, platform 14, test-support 14, jobs 11, vendored-third-party 10, io 9, bank/buildtool/codec/core/dsp 8 each, source 7, livelink 5, music 5, api 2; build-system, contract, physics, tool 0).
 - Main's 363 tests in the proxy at 249f7ea vs main's committed file: "common tests whose domain set differs: 0" -> the merged tree does not change any link relation of main's tests under a Windows toolchain; the 104 changed pairs come only from using Linux output.
 - Linux regeneration at dd91f2f alone (clone-main-linux): `--check` stale (exit 1); differs from main's file by the same 8 tests / 6 targets AND the same 15 stub tests' domain sets. So the Linux/Windows difference has two parts and the merge's script removed only the first.

D. Read, not run: contract/test/CMakeLists.txt:47 `if(NOT MSVC)` (added by this task; `git show dd91f2f:contract/test/CMakeLists.txt | grep MSVC` is empty); cmake/SonusOptions.cmake:92; tools/augur/run_test.cmake:65-69 (Visual Studio, `-A x64`) and :100-104 (`ctest --tests-from-file ... --no-tests=error`); tools/augur/README.md:25, :33; MERGE-main.md:43, :46; body of 3111d94; STATUS.md:1193, :1212.

Not run: anything on real Windows / MSVC; `run_test.cmake` itself (`--tests-from-file` needs CMake 3.29, here 3.28.3) - that names not registered are ignored is from the CMake documentation of that option, not from a run. The MinGW proxy is not MSVC: the two `if(NOT MSVC)` tests are registered in it, so the claim about them is a derivation from the CMake text.

**Verifier (fixAdvice).** No product code and no test is affected; nothing breaks on either platform (on Windows the file is a superset of the Windows form, all listed targets exist). The defect is a generated file that no platform's tool reproduces plus wording that says more than was done.

Smallest correct fix (text only, possible here): keep the file and state exactly what it is in MERGE-main.md section 4 (lines 43 and 46), in the PR text (the PR is squash-merged, so the PR text is what stays, not the body of 3111d94) and in STATUS.md:1212: "Linux output of sync_ledger.mjs minus 8 tests and 6 targets. The 17 tests that Windows only stubs (15 of main's, 2 of the branch) carry their Linux domain sets: 134 (domain, test) pairs more than a Windows-toolchain regeneration, 104 of them added to main's own entries. `contract_indep13_c11_header` and `contract_indep13_cxx17_header` are not registered under MSVC. `sync_ledger.mjs --check` is expected to be stale on Linux and on Windows until the files are regenerated on the Windows host." Do not write "main's form" / "main と同じ Windows の形" without that qualification.

Complete fix (needs the Windows host main uses, cannot be done here): run `node tools/augur/sync_ledger.mjs` there and commit the three generated files; then `--check` is clean on that host.

Optional, if the owner wants the file closer to main's form before that: do not hand-edit. Configure `build-augur-debug` with a Windows toolchain and run the unchanged tool (the MinGW configure reproduces main's domain-tests.json byte for byte at dd91f2f; at the head it differs from the committed file in exactly those 17 tests). That output still lists the two `if(NOT MSVC)` header tests and has MinGW defines in praesidium.json, so it must still be reported as "not checked on Windows (MSVC)" and praesidium.json must not be taken from it.

### 指摘 merge-text-2: The acceptance record still says main is not merged and lists the merge as an open question

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:140
- 反証の側の判定: confirmed、重さ minor

**Claim.** The file was touched by the merge only for the renumbering. Three places are false since 3111d94: line 138 ("main は取り込んでいない" as the reason for `--base 979a121`), line 140 (row "main（608b615）の取り込み | — | 取り込んでいない（既定）| main を取り込むと `.github/workflows/ci.yml` が消え、`praesidium.json` が衝突する") and lines 489-490 (the list of open questions ends with "main（608b615）を取り込むか（2.3）"). The tree that contains this text is the merge of dd91f2f, ci.yml was kept and praesidium.json was rebuilt. The file is outside spec/handoff and goes to main with the squash. This is not the section 3 / 4 recount that is already planned.

**Evidence.** `sed -n 138,140p` and `sed -n 489,490p` of /home/user/sonus-refute/wt/final/spec/interface/acceptance/device-adaptive-audio.md (quoted above); `git grep -n "取り込んでいない" 249f7ea -- . ':!spec/handoff'` gives only these lines; `git log --format=%P -1 3111d94` has dd91f2f as second parent.

**Reproduction.** none

**Suggested fix.** When the report is recounted at the final head, rewrite the two rows of 2.3 and the closing list: main dd91f2f was merged on 2026-12-24 (3111d94), ci.yml kept (O25), decisions renumbered D-240..D-244 (O24), the Praesidium base and what it returned against dd91f2f and 979a121 as MERGE-main.md section 7 records.

**Verifier (correctedClaim).** At 249f7ea, /home/user/sonus-refute/wt/final/spec/interface/acceptance/device-adaptive-audio.md (outside spec/handoff, so it goes to main) still states in three places that main is not merged / that merging main is an open owner question, although the tree is a merge of main dd91f2f: line 138 ("...main は取り込んでいない" as the reason for `--base 979a121`), line 140 (row "main（608b615）の取り込み | — | 取り込んでいない（既定） | main を取り込むと `.github/workflows/ci.yml` が消え、`praesidium.json` が衝突する | 取り込むかどうか…") and lines 489-490 (section 6.2's closing list of things for the owner to decide ends with "main（608b615）を取り込むか（2.3）"). The merge commits changed this file only for the D-number renumbering. Two nuances the finding does not state: (1) the whole record is still keyed to pre-merge commits (header line 5: last checks at 8ce9dc1 / 011c3aa, neither contains dd91f2f), so these rows were true for the commits the record reports and became stale, not wrong when written; (2) a post-merge update is planned in general terms (STATUS.md:1167, :1185 recount at the final head; STATUS.md:1220 the fixer is to list "取り込みで変える必要のある文書の箇所"), but no brief names these three prose places - the fixer brief defines the recount as numbers only (b-fixer-FINAL-2.md:56 and :79: units, files, added files, the section 3 table). Also the reason cell of line 140 is only half outdated: praesidium.json did conflict (one of the 8 conflicts) and ci.yml did not disappear only because of O25.

**Verifier (evidence).** All run read-only in /home/user/sonus-refute/wt/final (HEAD 249f7ea).
1) Text present: `sed -n 138,140p` and `sed -n 489,490p spec/interface/acceptance/device-adaptive-audio.md` show exactly the quoted rows (138: "main が 2026-12-04 に 608b615 へ進み…main は取り込んでいない | 「main（608b615）の取り込み」の行"; 140: "main（608b615）の取り込み | — | 取り込んでいない（既定） | …"; 489-490: "ほかに 2.2 の表（…）、main（608b615）を取り込むか（2.3）と、Praesidium と Tela の扱い（4 節）。" under heading 6.2 "オーナーに決めてほしいこと").
2) Only occurrences: `git grep -n "取り込んでいない" 249f7ea -- . ':!spec/handoff'` -> only lines 138 and 140 of that file; `git grep -n 608b615 249f7ea -- . ':!spec/handoff'` -> only lines 138, 140, 490. The file contains no "dd91f2f", "3111d94", "O24" or "O25" at all (grep), i.e. nowhere says the merge happened.
3) The tree is the merge: `git log --format='%h %p' -1 3111d94` -> parents 2b2c478 dd91f2f; `git merge-base --is-ancestor dd91f2f 249f7ea` -> true (608b615 too).
4) Merge touched the file only for renumbering: `git diff --word-diff=porcelain 2b2c478 3111d94 -- <file>` -> exactly 4 changed tokens (D-223->D-243, D-224->D-244, D-221->D-241, D-220〜D-239 -> D-225〜D-244). The file does not exist on dd91f2f. The count of "取り込んでいない" lines is 2 and of "608b615" is 3 at each of 2b2c478, 3111d94, 52b1e1d, 9a85937, 22890e4, 249f7ea; 22890e4 and 249f7ea do not touch the file (`git log d065ea5..249f7ea -- <file>`).
5) Side facts in the finding hold: `.github/workflows/ci.yml` is in 249f7ea and identical to the pre-merge branch (`git diff --quiet 2b2c478 249f7ea -- .github` -> no difference); reports/MERGE-main.md:12 and :42 say praesidium.json was rebuilt with main's sync_ledger.mjs; MERGE-main.md section 7 (lines 61-83) records the Praesidium real run ending in `error` at 22890e42 against both dd91f2f and 979a121 (256-unit cap) and the chunked reference runs.
6) Not already decided/planned specifically: STATUS.md section 5 "main の取り込みと PR のマージ" (1151-1235) has no entry naming section 2.3's two rows or the 6.2 list; b-merge-main.md names the acceptance documents only for the renumbering (line 19); b-fixer-FINAL-2.md:56/:79 scope the recount to numbers; reports/FINAL-fixer.md and MERGE-main.md contain no list of merge-related document places. The only general hook is STATUS.md:1220.
7) Context: `git merge-base --is-ancestor dd91f2f 8ce9dc1` and `... 011c3aa` are both false, so the record's reported commits are pre-merge.
Nothing behavioural to run; this is a text finding. Not run: none needed.

**Verifier (fixAdvice).** Documentation only, one file, to be done in the same pass as the planned recount at the final head (add it explicitly to the fixer's list, since the brief's recount covers numbers only). In spec/interface/acceptance/device-adaptive-audio.md: (a) line 140: retitle the row to main (dd91f2f) and state what was done - merged on 2026-12-24 by 3111d94 (owner's instruction of 12-24 to merge the PR once the CI passes), 8 conflicts, `.github/workflows/ci.yml` kept only until the CI has run and then removed in one commit (O25), praesidium.json rebuilt with main's tools/augur/sync_ledger.mjs, this task's D-220..D-224 renumbered to D-240..D-244 (O24); put in the last column only what is still open (e.g. the merge method). (b) line 138: keep the historical fact that the runs up to 8ce9dc1 used `--base 979a121`, delete "main は取り込んでいない", add what the merged tree returns against dd91f2f and against 979a121 exactly as MERGE-main.md section 7 records (real run `error`, unit cap 256; chunked reference runs never counted as passed), and update the cross-reference in the last cell to the renamed row. (c) lines 489-490: remove "main（608b615）を取り込むか（2.3）" from the list of open owner questions (or replace it by what remains open). While there, align the two sentences that depend on the same fact: section 4 lines 259-260 ("指示書の `--base origin/main` は使わない。main が 979a121 の先へ進んだため") and header line 4/5 (base and reported commits), which the recount rewrites anyway. Write only what was actually run at the final head; anything about the CI jobs or the removal of .github/ that has not happened yet must be worded as pending, not done.

### 指摘 merge-text-3: Two of the task's tool tests (33 SND_TESTs) stay skipped on Windows only because of one `::getpid()`; the merge applied main's helper to replay_test.cpp alone

- 重さ（指摘した側）: minor
- 場所: `tool/test/indep_output_profile_editor_test.cpp`:34
- 反証の側の判定: confirmed、重さ minor

**Claim.** main added tool/test/test_process_id.hpp (`tooltest::ProcessId()`, marked `sonus: posix-includes-guarded`) so that tool tests no longer count as POSIX-only on Windows. The merge used it for the one line that conflicted (tool/test/replay_test.cpp:711) but left tool/test/indep_output_profile_editor_test.cpp:34,178 and tool/test/indep_output_profile_replay_test.cpp:28,569 with `#include <unistd.h>` and `::getpid()` (the only POSIX use in each file, for a temp directory name). Under cmake/SonusModule.cmake:58-59 both become stubs on Windows: 23 + 10 SND_TESTs of the output-profile editor and replay are reported Skipped there. Not a regression against 508810d (they were stubs there too) and README.md:141 states the rule, so this is a missed join of the two sides, not a lost test.

**Evidence.** MinGW configure of the merged tree in scratch (cfg-final-mingw.log:16 ff.): "tool_indep_output_profile_editor_test: tool/test/indep_output_profile_editor_test.cpp", "tool_indep_output_profile_replay_test: tool/test/indep_output_profile_replay_test.cpp" in the list of 25 POSIX-only tests; ctest json: both have SKIP_RETURN_CODE 77. `grep -c '^SND_TEST'`: 23 and 10. Scratch copies with the include replaced by "test_process_id.hpp" and the call by `tooltest::ProcessId()` compile with x86_64-w64-mingw32-g++-posix using the flags of a sibling tool test: "unistd includes 1 getpid calls 1 | MinGW compile rc 0" for both (objects in /home/user/sonus-refute/scratch/round3/review-merge-text/pidfix/). Compile only; not linked, not run (MinGW test executables do not link, known).

**Reproduction.** /home/user/sonus-refute/scratch/round3/review-merge-text/pidfix/ (the two edited copies and their .obj); /home/user/sonus-refute/scratch/round3/review-merge-text/cfg-final-mingw.log

**Suggested fix.** In both files include "test_process_id.hpp" instead of <unistd.h> and call tooltest::ProcessId(); regenerate the ledger afterwards (on Windows their domain sets change). core_binaural_load_test and core_output_stage_load_test really need clock_gettime / sysconf, like main's core_load_test, and can stay.

**Verifier (correctedClaim).** 指摘は成り立つ（再現した）。249f7ea では tool/test/indep_output_profile_editor_test.cpp:34,178 と tool/test/indep_output_profile_replay_test.cpp:28,569 だけが、tool/test の中で `#include <unistd.h>` と `::getpid()`（一時ディレクトリ名に使うだけ）を直接持ったまま残っている。そのため Windows では cmake/SonusModule.cmake:58-59 の規則で 2 本とも「77 を返すスタブ」になり、23 + 10 = 33 個の SND_TEST はビルドも登録もされず、CTest の 2 件が Skipped になる。main のヘルパー tool/test/test_process_id.hpp（`tooltest::ProcessId()`、`sonus: posix-includes-guarded`）に置き換えれば 2 本ともスタブでなくなる。取り込みがこのヘルパーを当てたのは、ぶつかった tool/test/replay_test.cpp:711 の 1 行だけ。508810d でも同じくスタブだったので退行ではなく、README.md:141 の決まりどおりの動きでもある。

指摘への訂正と追加（3 点）:
1. 指摘が書いていない帰結がある。main のスクリプト tests/ci/ctest_report.py の `--enforce-tool-core`（Windows のツールコアの基準。main のまま変わっていない）は、Skipped になった tool_ のテストを :188-190 で「unexpected tool skip」、configure の除外一覧にある tool_ のターゲットを :199-201 で「tool source omitted at configure」とエラーにする。取り込んだ木では 2 本 × 2 規則 = 4 件のエラーになる（main だけの木と、直した写しでは 0 件）。ただしこの検査は scripts/verify.cmd からも文書からも呼ばれておらず（スクリプト自身の説明文にあるだけ）、Windows の実機でしか回せない。
2. 「MinGW compile rc 0」は `-DSND_WERROR=OFF` のときだけ。既定の SND_WERROR=ON では MinGW の gcc が `%zu` の書式の警告 79 件で止まる。これは直しのせいではなく、すでに Windows で有効な隣のテスト（tool_output_profile_editor_test）も同じ 2 種類の警告で止まる、MinGW の gcc だけの現象。
3. 直したあとに台帳を作り直す必要は無い。Linux では生成物が直す前後で 1 バイトも変わらない。コミットされている .augur/domain-tests.json は、この 2 本をすでに「リンクしている全ドメイン」（18 個）に載せており、それは直したあとの Windows の姿のほうに合っている。

**Verifier (evidence).** 作業場所: /home/user/sonus-refute/scratch/round3/verify-merge-text/（以下 $S）。作業ツリーは読んだだけ。

【文面】`git grep -n 'unistd\|getpid\|ProcessId\|test_process_id' 249f7ea -- tool/test`: `::getpid()` が残るのは indep_output_profile_editor_test.cpp:178 と indep_output_profile_replay_test.cpp:569 だけ（各ファイルの `<unistd.h>` は :34 と :28）。replay_test.cpp:19,114,237,711 は `tooltest::ProcessId()`、508810d の :710 は `::getpid()`。test_process_id.hpp は dd91f2f にあり 508810d / 2b2c478 には無い（main の 8261519。そのコミット文に "do not include PR #17"）。`git diff 508810d 249f7ea -- <2 ファイル> cmake/SonusModule.cmake` は空（SonusModule.cmake は 979a121 から同じ）なので、508810d でもスタブ。

【Windows でスタブになること（実行した）】249f7ea の写し $S/src を MinGW で configure（`-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DSND_BUILD_TOOL_CORE=ON`）: `-- Sonus: 25 POSIX-only tests are not built on this platform:`、その中に `tool_indep_output_profile_editor_test: tool/test/indep_output_profile_editor_test.cpp (同)` と `tool_indep_output_profile_replay_test: ...`。`ctest --show-only=json-v1`: tool_ で SKIP_RETURN_CODE 77 を持つのはこの 2 件だけ。生成されたスタブは `int main() { std::puts("tool_indep_output_profile_editor_test: POSIX-only, skipped"); return 77; }`。main だけ（/home/user/sonus-refute/wt/main-dd91f2f を $S/cfg-main へ configure）: 21 件、tool_ / buildtool_ は 0 件。

【直した写し（実行した）】$S/src-fixed（各ファイル 2 行: `<unistd.h>` を外して `#include "test_process_id.hpp"`、`::getpid()` を `tooltest::ProcessId()`）を同じ条件で configure: `23 POSIX-only tests`、2 本は本物のターゲット（`ninja -t targets all` に両方の .cpp.obj）。

【数】`/home/user/sonus-refute/wt/final/build/tool/test/tool_indep_output_profile_editor_test --list | wc -l` = 23、replay = 10。

【POSIX の使用が getpid だけであること】約 120 個の POSIX の名前（unistd.h の関数、pid_t、clock_gettime、mkdtemp、popen、pthread_* など）をコメントと文字列を除いた本文で探すと、各ファイル 1 件（:178、:569 の getpid）だけ。直した 2 ファイルを `clang++-18 --target=x86_64-w64-mingw32 -fsyntax-only` に、プロジェクトのフラグ（-Wall -Wextra -Wpedantic -Wshadow ... -Werror）のまま通すと rc 0、診断 0。前処理の結果に `return ::_getpid();` があり、unistd.h はどこからも入っていない。

【MinGW の gcc】既定（SND_WERROR=ON）では 2 つの .obj が rc 1: エラー 79 件はすべて `unknown conversion type character 'z' in format`（53）と `too many arguments for format`（26）。同じ条件で、すでに有効な隣の tool_output_profile_editor_test.cpp.obj も rc 1（同じ 2 種類）。`-DSND_WERROR=OFF` では rc 0（警告は同じ 79 件、エラー 0）。

【Linux での実行】直した 2 ファイルを /home/user/sonus-refute/wt/final/build のフラグでコンパイルし、作ってあるライブラリにリンク（出力は $S/native-fixed/）: `23 test(s) run, 0 failed`、`10 test(s) run, 0 failed`。

【main の基準の検査（main の関数を実行した）】$S/gate/gate_omissions.py が tests/ci/test_profiles.py の `read_omissions` と ctest_report.py の `is_tool` を configure のログに当てる: 取り込んだ木 → `['tool_indep_output_profile_editor_test', 'tool_indep_output_profile_replay_test']`（ctest_report.py:201 のエラー 2 件）、直した写し → `[]`、main → `[]`。生成されたスタブを同じ登録（SKIP_RETURN_CODE 77）でネイティブにビルドして `ctest --output-junit`: `1 - tool_indep_output_profile_editor_test (Skipped)`、JUnit は status notrun / message `SKIP_RETURN_CODE=77`、`ctest_report.classify` は `Skipped` → :190 の「unexpected tool skip」。`git grep 'enforce-tool-core\|ctest_report'`: スクリプト自身と reports/MERGE-main.md:36 のほかに参照は無い。scripts/verify.cmd は素の `ctest`。

【台帳（実行した）】$S/clone（249f7ea の clone）で `node tools/augur/sync_ledger.mjs` を直す前後に実行: .augur/domain-tests.json、tests.jsonl、timing-tests.json、.anatomia/layers.json、praesidium.json の 5 つとも同一。コミットされている domain-tests.json では 2 本とも 18 ドメイン（tool_replay_test と同じ）。Windows で作った main の台帳では、スタブのテストは自分のモジュールだけ（dd91f2f の source_parallel_test: build-system、contract、source。tools/augur/README.md:33）。

【決定済みでないこと】STATUS.md と以前の 3 つの報告に getpid / POSIX 専用 / このヘルパーの記録は無い。STATUS.md 5 節の判断 2 は「両方が同じものに触れている所は、作業ブランチの側を合わせる」。

【回していないもの】cl / clang-cl でのコンパイル、Windows での実行（wine は無く、MinGW のテストの実行ファイルは既知のとおりリンクできない）、`ctest_report.py --enforce-tool-core` そのもの（Windows の実機が要る）。

**Verifier (fixAdvice).** 最小の直しは各ファイル 2 行、合わせて 4 行。
- tool/test/indep_output_profile_editor_test.cpp: :34 の `#include <unistd.h>` を外し、引用符のインクルードの並びに `#include "test_process_id.hpp"` を足す。:178 の `::getpid()` を `tooltest::ProcessId()` にする。
- tool/test/indep_output_profile_replay_test.cpp: :28 と :569 を同じように。

CMake、台帳（.augur/）、praesidium.json は変えなくてよい（Linux の生成物は直す前後で同一。単位も増えない）。core_binaural_load_test と core_output_stage_load_test は `clock_gettime(CLOCK_PROCESS_CPUTIME_ID)` と `sysconf` を本当に使うので（main の core_load_test と同じ）、そのままでよい。

注意すること:
- これは独立テストのファイルの編集なので、依頼書に名前を挙げて行う。検査の行は変わらない（変わるのは一時ディレクトリ名に入れるプロセス番号の取り方だけ。取り込みが replay_test.cpp:711 にしたのと同じ置き換え）。
- 直すと、この 2 本は Windows で初めてコンパイルされ、scripts/verify.cmd の `ctest` でも実行されるようになる。ここで確かめられたのは、MinGW の gcc（`-DSND_WERROR=OFF`）でのコンパイル、clang 18 の Windows 向けターゲットでの構文検査（-Werror つき）、Linux での 33 テストの通過まで。cl / clang-cl でのビルドと Windows での実行は「未確認」と書く（README.md:144-146 の今の書き方と同じ扱い）。
- 今は直さないと決める場合は、README か最後の報告に、この 2 本が Windows で Skipped になること、main の `ctest_report.py --enforce-tool-core` を取り込んだ木で回すとこの 2 本でエラーが 4 件出ることを書いておく。

## 観点: merge-meaning（main の取り込みを動きとして見る: Web Audio の出力、衝突音、Windows の変更、形式と版）

### 確かめて問題が無かったこと

All scratch files are under /home/user/sonus-refute/scratch/round3/review-merge-meaning/ (called $S below). The worktree was not modified. Nothing in this report comes from memory.

(g) Tests in /home/user/sonus-refute/wt/final/build:
- Whole suite, `ctest -j2 --timeout 600`: "100% tests passed, 0 tests failed out of 456" (460 registered; 4 Disabled aggregates, `platform_device_play_test` Skipped), 979 s. Log: $S/ctest_full.log.
- Earlier targeted run (`ctest -j2 -R` over main's impact, Web, posix, symlink and suggester tests and this task's device, profile, binaural and spatial tests): 66 of 66 passed. Log: $S/ctest_g.log.
- main's classifier `tests/ci/ctest_report.py build --list --profile native` on the merged build: exit 0, "linux/native: 456 requested, 0 dependencies, 4 not selected". Every test of this task gets an owner.
- Test registrations by name at 979a121 / 508810d / dd91f2f / 249f7ea: 241 / 276 / 245 / 280. Merged equals the union; nothing from either side is missing.

(a) WebAudio = 6:
- Every `OutputBackend` use in product code read: the factory and name table cover WebAudio; compose only tests for SilentTimer / Manual; no backend ids in livelink, core, bank, buildtool or the tool's device simulation. No numeric backend casts anywhere.
- The real Web device class against the fake, for what the test asserts: `Backend()` returns WebAudio and the class never calls `PublishDeviceInfo` or `PostEvent`, so source PLATFORM, all facts unknown and the host report refused follow by derivation. The differences (latency value, no events at all) are in finding 2.
- `clang++-18 -fsyntax-only -D__EMSCRIPTEN__` of platform/src/web/web_audio_output_device.cpp, output_device_factory.cpp, platform_output_device.cpp and api/compose/device_info.cpp, c_api_device.cpp against a stand-in `<emscripten/webaudio.h>` I wrote ($S/emstub): no diagnostics. This shows only that the class is still concrete against the merged interface, not that it builds with Emscripten.
- wasm32 layout: a freestanding copy of the config_check.hpp static_asserts and the sizes 184 / 168 / 96 passes for wasm32, x86_64-linux and x86_64-mingw ($S/ilp32). The other static_asserts this task added use fixed-width fields only (read).
- The device callback path got no new lock from this task (the info lock is taken only by publish / query, never in the callback).

(b) Impact sounds and physics:
- All physics tests pass in the merged tree. The impact module calls nothing of snd_system; it reaches the engine only through `snd_play_synth`.
- Scratch harness $S/impact/impact_stage.cpp, linked against the built libraries: main's impact player as a synth voice on the manual device. Unknown device: rms 0.283504, stage OFF. Built-in speaker reported: stage COMPACT_SPEAKER, rms 0.077-0.084, finite. Headphones reported: spatial BINAURAL, rms 0.283504 (the 2D voice is unchanged). Same result in LOW_LATENCY mode and in BUFFERED mode paced at 6 ms per block.
- Files changed by both sides contain no physics test or golden; `core_render_baseline_test` passes.

(c) Suggester against the tool work:
- End to end in scratch: a project with an `outputProfile` document; `sonus-suggest text "explosion" --count 2 --project proj --add 1 --name "SE/Boom"` exits 0 and only adds events/SE/Boom.json (`diff -r`); `sonus-build` then writes the bank (format 2.2, 0 warnings).
- `PreviewConfig()` uses `snd_config_init`, so the 1.3 members get defaults; the suggester renders on its own engine with an unknown device (neutral profile).
- Screen ids: 13 values, `kScreenCount` 13, `kTabOrder` 13, no duplicate; both sides' view sources are in tool/CMakeLists.txt (read only, not compiled).
- Decision numbers: the 77 pre-merge references to D-220..D-224 map one to one to D-240..D-244; the ranges were rewritten as correct sets; the 18 remaining D-22x references are all main's Web Audio / impact meaning; no broken range.

(d) Windows:
- MinGW-w64 cross-compile in scratch (`-DSND_WERROR=OFF -DSND_CODEC_OPUS=OFF`), targets `sonus_platform` and `sonus`: exit 0, exactly 2 warnings, both the known `-Wnon-virtual-dtor` at platform/src/windows/wasapi_notification_client.hpp:26. No new warning.
- Added `-DSND_BUILD_TOOL_CORE=ON` and linked main's `sonus-suggest.exe` and `sonus-replay.exe` against this task's WASAPI code: exit 0, 0 warnings. Imports include AVRT.dll and ole32.dll, as the README says.

(e) core/src/sys_dsp.cpp: merged functions read whole. main's max-distance fade sits in `SpatialAt`; this task's listener contribution and profile weight sit in `ListenerMix` / `EvaluateDspParams`; no overlap. The binaural path takes its gain from the common path, so the fade applies to both. All related tests pass.

(f) clang-18 with `-DSND_SANITIZE=thread` in scratch ($S/build-clang-tsan): `testkit_selftest` 20 run, 0 failed (it requires `NewHooksActive()`); `platform_device_info_publish_test` 6 run, 0 failed. `nm` shows `operator new[]` / `delete[]` defined in the executable, and `ldd` shows the shared TSan runtime. main's change to rt_hooks_new.cpp is inside the `_WIN32` branch only.

### 確かめていないこと

- Web Audio backend: not built or run (no Emscripten on this machine). Only read, plus the stand-in-header syntax check described above. AudioWorklet threading, events and suspend / resume on a real browser: not run.
- Tela UI (tool/ui, tool/app): not compiled; cross-checked by grep and reading only.
- Windows: no MSVC or clang-cl, and no way to run Windows binaries here (no wine). `ctest_report.py --enforce-tool-core` needs win32 and was not run; finding 1 derives its outcome from the script text and from main's parser run on my configure logs. MinGW test executables were not linked (known limitation).
- Apple backends and any real device: not checked.
- 32-bit: no 32-bit C++ standard library here; only the layout static_asserts were replicated freestanding.
- Impact sounds as a 3D voice through the binaural renderer: not run. The harness synth had no event template, so it was 2D; only the output stage and the binaural mode with a 2D voice were exercised.
- Observation left out as outside this lens and not compared with main alone: in the harness, a BUFFERED synth gave silence when the manual device was advanced in a tight loop with no real-time pacing (rms 0.000000 in all three phases); paced at 6 ms per block or in LOW_LATENCY mode it plays.
- Thread sanitizer: only two test executables built and run, not the suite.
- Augur ledger, Praesidium and the CI workflow: not examined (listed as known or decided).
- Dropped findings: 0 (three reported).

### 指摘 merge-meaning-1: Two of this task's tool tests are left out on Windows, which main's Windows tool baseline rejects

- 重さ（指摘した側）: major
- 場所: `/home/user/sonus-refute/wt/final/tool/test/indep_output_profile_editor_test.cpp`:34
- 反証の側の判定: confirmed、重さ minor

**Claim.** `tool_indep_output_profile_editor_test` and `tool_indep_output_profile_replay_test` include `<unistd.h>` only to call `::getpid()` for a temp directory name. main's configure scan therefore replaces both with skip stubs on Windows. main moved every tool test off `<unistd.h>` (`tool/test/test_process_id.hpp`, commit 8261519), and its Windows check `tests/ci/ctest_report.py --enforce-tool-core` reports an error for any tool test that is skipped or omitted at configure. main alone has 0 such tool tests; the merged tree has 2. So main's Windows Tool Core baseline cannot pass on the merged tree, and the independent tests of the output-profile editor and of recording/replay never run on Windows. The merge made this replacement in the conflicted `tool/test/replay_test.cpp` but not in these two branch-only files. Scope: test partition only, no product code; Linux is unaffected (all tests pass).

**Evidence.** Sources: tool/test/indep_output_profile_editor_test.cpp:34 `#include <unistd.h>`, :178 `std::to_string(::getpid())`; tool/test/indep_output_profile_replay_test.cpp:28 and :569 (same). grep for fork / pid_t / usleep / mkdtemp / signal / sys/ in both files: nothing else.
Rule: cmake/SonusModule.cmake:58-59 (`SND_POSIX_ONLY_INCLUDE_RE` matches `<unistd.h>`); tests/ci/ctest_report.py:188-190 (`unexpected tool skip: {name}`) and :199-201 (`tool source omitted at configure: {name}`); `is_tool` = name starts with `tool_` / `buildtool_` (:48-49).
Ran (configure only, MinGW, tests ON, tool core ON), merged tree vs main: `-- Sonus: 25 POSIX-only tests are not built on this platform:` vs `21`. The four extra, all this task's: core_binaural_load_test, core_output_stage_load_test, tool_indep_output_profile_editor_test, tool_indep_output_profile_replay_test.
Ran main's own parser (`test_profiles.read_omissions`) on both configure logs: `final 25 omitted; tool/buildtool among them: ['tool_indep_output_profile_editor_test', 'tool_indep_output_profile_replay_test']` / `main-dd91f2f 21 omitted; tool/buildtool among them: []`.
Same pattern already fixed by the merge: tool/test/replay_test.cpp:19, :114, :237 use `tooltest::ProcessId()` (MERGE-main.md:16 says why).
Not run: `ctest_report.py --enforce-tool-core` itself (it requires win32) and any MSVC / clang-cl build; the two error lines are derived from the script text plus the parser output above. The two core load tests are not part of this finding: they use `sysconf` like main's `core_load_test`, which main also leaves out on Windows.

**Reproduction.** S=/home/user/sonus-refute/scratch/round3/review-merge-meaning; for t in final main-dd91f2f: `cmake -S /home/user/sonus-refute/wt/$t -B $S/cfg-mingw-$t -G Ninja -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DSND_BUILD_TESTS=ON -DSND_BUILD_TOOL_CORE=ON -DSND_WERROR=OFF -DSND_CODEC_OPUS=OFF` (logs: $S/cfg-mingw-final.log, $S/cfg-mingw-main-dd91f2f.log; sorted lists $S/posix_final.txt, $S/posix_main.txt). Parser: `python3 -B` with tests/ci on sys.path, `test_profiles.read_omissions(Path(log))`.

**Suggested fix.** In both files replace `#include <unistd.h>` with `#include "test_process_id.hpp"` and `::getpid()` with `tooltest::ProcessId()`, as the merge did in replay_test.cpp. No check is removed. I tried this on scratch copies ($S/winfix/*.cpp): both pass `x86_64-w64-mingw32-g++-posix -fsyntax-only` with the flags and include paths of a neighbouring tool test (exit 0, 0 errors). MSVC / clang-cl: not run.

**Verifier (correctedClaim).** The finding holds; I reproduced every checkable statement. Two wording corrections and a lower severity.

What holds: on a Windows configure of the merged tree (249f7ea) the two tool targets `tool_indep_output_profile_editor_test` and `tool_indep_output_profile_replay_test` become skip stubs (exit 77), because their sources include `<unistd.h>` directly (indep_output_profile_editor_test.cpp:34, indep_output_profile_replay_test.cpp:28). The only use is `::getpid()` (:178 and :569). main alone (dd91f2f) has 0 tool/buildtool targets stubbed, the merged tree has 2. 33 test cases (23 + 10) of this task therefore do not run on Windows. main's gate `tests/ci/ctest_report.py --enforce-tool-core` would add four error lines for them (two `unexpected tool skip`, two `tool source omitted at configure`) and return 1. The merge replaced the same pattern in the conflicted tool/test/replay_test.cpp (:711) but not in these two branch-only files.

Corrections:
1. The configure scan is not main's. `SND_POSIX_ONLY_INCLUDE_RE` and the stub logic are already in 979a121 (cmake/SonusModule.cmake:58). What main added in 8261519 is `tool/test/test_process_id.hpp`, the port of the tool fixtures, and the gate script. So the two files were stubs on Windows before the merge too; the merge is where they began to break a rule, because main's rule (no tool test skipped or omitted) arrived with it.
2. "main moved every tool test off `<unistd.h>`" is true only for tests registered on Windows. main still has `tool/test/indep_s7_live_hang_test.cpp` and `indep_isolate.hpp` with POSIX headers, registered under `if(UNIX)` (tool/test/CMakeLists.txt:100).
3. "main's Windows Tool Core baseline cannot pass" means that one script. It is run by hand on native Windows; nothing calls it (not scripts/verify.cmd, not the workflow, not the README). Plain `ctest`, which scripts/verify.cmd uses, still exits 0 with the two stubs reported as Skipped. The README (:141) correctly says POSIX-header tests are Skipped on Windows.

Related inaccuracy in the merge report: spec/handoff/device-adaptive-audio/reports/MERGE-main.md:36 says "a new test carries nothing extra". That is wrong for a tool test: it must not include a POSIX-only header directly, or main's gate rejects it. The gate is also missing from the report's "Not checked" list.

Severity: minor, not major. No product code and no product behaviour is involved; Linux, the five CI jobs and scripts/verify.cmd are unaffected; the gate is manual and Windows-only; and the merged tree has not been built natively on Windows at all (README:144-146 says so). It is, however, certain rather than load-dependent, it is a regression against main (0 errors on this rule at dd91f2f, 4 on the merged tree), and it misses the merge brief's "Register the branch's tests the way main registers its own". The fix is four lines, so it should be made before the PR is merged.

**Verifier (evidence).** All files I wrote are under /home/user/sonus-refute/scratch/round3/verify-merge-meaning/ ($S below). The worktree is unchanged (`git status --short` empty afterwards).

1. Sources (read). /home/user/sonus-refute/wt/final/tool/test/indep_output_profile_editor_test.cpp:34 `#include <unistd.h>`, :178 `::getpid()`; indep_output_profile_replay_test.cpp:28 and :569. Both are registered by `_snd_tool_test` with that single source (tool/test/CMakeLists.txt:139-145). Rule: cmake/SonusModule.cmake:58-59 and :125-150 (a test left without sources becomes a stub returning 77 with SKIP_RETURN_CODE 77). `git show 3111d94 -- tool/test/replay_test.cpp` shows the merge changing the branch's `::getpid()` to `tooltest::ProcessId()`; 508810d had `::getpid()` at :113, :236, :710.

2. MinGW configure of both trees (my own run, the reviewer's command; logs $S/cfg-mingw-final.log, $S/cfg-mingw-main-dd91f2f.log):
- final: `-- Sonus: 25 POSIX-only tests are not built on this platform:`
- main-dd91f2f: `-- Sonus: 21 POSIX-only tests are not built on this platform:`
- The four extra are core_binaural_load_test, core_output_stage_load_test, tool_indep_output_profile_editor_test, tool_indep_output_profile_replay_test.

3. main's parser `test_profiles.read_omissions` on those logs:
- `final 25 omitted; tool/buildtool: ['tool_indep_output_profile_editor_test', 'tool_indep_output_profile_replay_test']`
- `main-dd91f2f 21 omitted; tool/buildtool: []`

4. `ctest --show-only=json-v1` in the two MinGW configure directories:
- final: 451 tests, 100 tool/buildtool, SKIP_RETURN_CODE 77 on exactly those two.
- main: 377 tests, 84 tool/buildtool, none with 77.
- The same three aggregate tests are DISABLED in both.

5. The gate's two rules, run on real data. I built the two generated stub sources ($S/cfg-mingw-final/tool/test/*_posix_only_stub.cpp) natively in a scratch CMake project that registers them as SonusModule.cmake does ($S/stubproj).
- `ctest --output-junit`: both `***Skipped`, `100% tests passed, 0 tests failed out of 2`, exit 0. So plain ctest and scripts/verify.cmd do not fail.
- JUnit: `status="notrun"` with `<skipped message="SKIP_RETURN_CODE=77"/>`; `ctest_report.classify` returns `Skipped` for both.
- Applying tests/ci/ctest_report.py:185-201 to that result and to the omissions of step 3 gives, for final: `unexpected tool skip: tool_indep_output_profile_editor_test`, `unexpected tool skip: tool_indep_output_profile_replay_test`, `tool source omitted at configure: tool_indep_output_profile_editor_test`, `tool source omitted at configure: tool_indep_output_profile_replay_test`. For main-dd91f2f: `[]`.

6. The proposed fix, on a scratch copy of 249f7ea ($S/src, `git archive`; only the two files changed: include line and the `getpid` call, `diff -u` shows exactly 2 lines each).
- MinGW configure: `-- Sonus: 23 POSIX-only tests are not built on this platform:`; parser `fixed: 23 omitted; tool/buildtool: []`; inventory `tool tests 100 skip77 []`.
- MinGW compile of the two objects only (`ninja -j2 ...cpp.obj`, -DSND_WERROR=OFF): exit 0, 0 errors. Warnings are only `-Wformat=` (53) and `-Wformat-extra-args` (26) for `%zu`, the kind MERGE-main.md section 9 already lists for test files.
- `ninja -t deps` on both objects: 22 and 62 repository headers in the closure. The only one with a POSIX-only include is tool/test/test_process_id.hpp (guarded). No `unistd.h`, `poll.h` or `sys/*.h` system header is pulled in. So `getpid` was the only POSIX dependency.
- Native gcc 13 Debug with the build's own flags from build/compile_commands.json (including -Werror): both compile (exit 0) and link against the prebuilt libraries of /home/user/sonus-refute/wt/final/build. Run: `[==========] 23 test(s) run, 0 failed` and `[==========] 10 test(s) run, 0 failed`; `--list` gives 23 / 23 and 10 / 10 against the prebuilt originals, which also pass.

7. Not decided or known before. No hit for unistd / getpid / test_process_id / enforce-tool-core in STATUS.md or the three refutation reports. `grep -rn "enforce-tool-core\|ctest_report"` over the tree finds only the script itself and MERGE-main.md:36.

Not run: `ctest_report.py --enforce-tool-core` itself (it needs native win32; `native_platform` refuses a cross-compiled build), any cl / clang-cl build, running the two tests on Windows, `sync_ledger.mjs --check` on Windows.

**Verifier (fixAdvice).** Smallest correct fix: four lines in two test files, no product code.

- tool/test/indep_output_profile_editor_test.cpp:34 and tool/test/indep_output_profile_replay_test.cpp:28: replace `#include <unistd.h>` with `#include "test_process_id.hpp"`.
- :178 and :569: replace `::getpid()` with `tooltest::ProcessId()`.

This is what the merge did in tool/test/replay_test.cpp and what main did in its own tool tests. No SND_CHECK / SND_REQUIRE, expected value or wait bound changes; the temp directory name keeps the process id. These are test edits, so a brief has to name the two files.

Nothing else needs to change with it:
- praesidium.json: both units already list `tool/test` in `includes`.
- CMake: no change; the scan then keeps both sources.
- .augur/domain-tests.json already lists both tests as real tests.

What I verified for this fix on a scratch copy: MinGW configure goes from 25 to 23 omitted with 0 tool targets; both MinGW objects compile; on Linux both build with -Werror, link against the prebuilt libraries and pass 23/23 and 10/10.

Not verified: cl / clang-cl. After the fix the two files are compiled on Windows for the first time, like the other 14 tool tests this task added, so a compile or run-time problem there can only show on a native Windows run. Under MinGW they add `-Wformat` `%zu` warnings of the already known kind; these matter only with SND_WERROR=ON.

Also correct the merge report (the merge session's own file): MERGE-main.md:36 should say that a tool test must not include a POSIX-only header directly (use tool/test/test_process_id.hpp), because `tests/ci/ctest_report.py --enforce-tool-core` rejects a skipped or omitted tool test, and section 10 should list that gate as not run here.

Do it before the PR is merged: otherwise the first run of main's Windows gate on main reports the four errors.

### 指摘 merge-meaning-2: Web: the 1.3 query gives a latency figure of one render quantum, while the documents say everything is unknown there

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/spec/interface/CONTRACTS.md`:639
- 反証の側の判定: confirmed、重さ minor

**Claim.** With main's Web Audio backend, `snd_get_output_device_info().output_latency_seconds` is one render quantum (quantum / sample rate, e.g. 128 / 48000 = 2.67 ms) with no flag. The same value goes to core and to the latency policy's `device_latency_seconds`. main's own comment says the browser's output latency is not in it. The host cannot replace it, because the source is PLATFORM and `snd_report_output_device` answers UNSUPPORTED; the only correction left is `snd_set_output_latency_offset`. The user-facing documents do not say this: D-226 and design.md say all contents are unknown on the Web, and the README lists latency among the facts that can be queried. The merge brief asked for "no latency figure" on the Web. The fake device in `ApiOutputDevice.WebAudioBackendIsPlatformAndUnknown` returns 10 ms and the test does not look at the latency, so no test pins the value. The behaviour is recorded only in spec/handoff (MERGE-main.md:32, "Its latency stays main's one quantum").

**Evidence.** platform/src/web/web_audio_output_device.cpp:167-171 (`// The browser adds its own output latency, which the API does not expose to wasm; one quantum is the part this device knows.` then `periodFrames_ / sampleRate_`), :88 and :109 (`periodFrames_` = `emscripten_audio_context_quantum_size`).
api/compose/device_info.cpp:36-43 (`SourceOf`: every backend except SilentTimer and Manual is PLATFORM), :73 (`ReportAllowed` = source != PLATFORM), :209-219 (device latency taken unless a host latency exists; `sys.core->SetOutputLatency`). api/compose/c_api_device.cpp:47 (UNSUPPORTED).
api/test/api_output_device_test.cpp:864-877 (checks source, kind, transport, layout, mask, name, the LATENCY_REPORTED flag and the refusal; not the latency value); api/test/fake_platform_device.hpp:33 (`latencySeconds = 0.010`).
spec/interface/CONTRACTS.md:639 (`出どころは PLATFORM、中身は全部不明`); spec/architecture/design.md:124 (`公開せず全部「不明」のままにする`); README.md:19-20 (latency listed as queryable) and :29-30 (Web bullet: kind, connection, layout, name; nothing on latency).
spec/handoff/device-adaptive-audio/prompts/b-merge-main.md:27 (`kind UNKNOWN, no latency figure`).

**Reproduction.** none (by reading; the Web backend cannot be built on this machine)

**Suggested fix.** Say it where the user reads it: in the README Web bullet, D-226 and design 2.6 add that on the Web the latency is one render quantum only, does not include the browser's output latency, is unverified, and that the game can correct it only with `snd_set_output_latency_offset`. Whether the page should instead be allowed to report (treat WebAudio like the fact-less silent and manual devices, so `AudioContext.outputLatency` can be passed) is a decision for the owner, not a code change to make silently.

**Verifier (correctedClaim).** Holds, with three narrowings. (1) Behaviour: when the built-in device is the Web Audio backend, the 1.3 query returns output_latency_seconds = one render quantum (periodFrames_/sampleRate_, 128/48000 = 2.667 ms), flags without LATENCY_REPORTED, source PLATFORM; the same value is core's device latency and the profile state's device_latency_seconds; snd_report_output_device is refused (UNSUPPORTED), so the page cannot pass a better figure. The timing effect itself is main's own (dd91f2f already feeds the same value to core at api/compose/compose.cpp:313/:363); what the merged tree adds is the public query fields and the refusal of the host report. (2) Documents: no user-facing document says that the Web figure is one quantum, excludes the browser's output latency and cannot be replaced by a report. "Say everything is unknown" is only literally true for two sentences the merge added (CONTRACTS.md:639 "中身は全部不明", design.md:124 "全部「不明」のままにする" right after a list that includes 遅延); in the repository's vocabulary "facts/中身" means what PublishDeviceInfo carries (kind, transport, mask, name), and the README Web bullet (README.md:29-30) and web_audio_output_device.hpp name exactly those four, so this is imprecise wording plus an omission, not a false statement about a verified feature. General disclaimers on latency accuracy exist (design.md:404 "機種ごとの精度は要確認", :405, README.md:265). (3) The brief's literal "no latency figure" (b-merge-main.md:27) was not met; the merge kept main's value and disclosed it only in MERGE-main.md:32; STATUS.md records no decision on it. The public struct has no "unknown latency" value (types.h:501 "estimate fed to core (8.1); >= 0"), so the brief's wording could only have been met by returning 0, which would change main's beat-timing behaviour that the same brief says to keep: a documentation and decision gap, not a code defect. Two side statements are weaker than written: "the only correction left is snd_set_output_latency_offset" overlooks a bank output-profile row's latency policy / latencyOffsetMs chosen with snd_select_output_profile (bank-format.md:567; neither path changes output_latency_seconds or snd_stats.output_latency_s); and "no test pins the value" is true but a test double cannot pin the real backend's figure (the PLATFORM pass-through is already pinned at api/test/api_output_device_test.cpp:794), so that is not a gap this task can close natively.

**Verifier (evidence).** Read (worktree /home/user/sonus-refute/wt/final at 249f7ea):
- platform/src/web/web_audio_output_device.cpp:88,109 (periodFrames_ = emscripten_audio_context_quantum_size), :167-171 (comment "The browser adds its own output latency, which the API does not expose to wasm; one quantum is the part this device knows." and return periodFrames_/sampleRate_). Not built, not run (Emscripten 3.1.6 here lacks webaudio.h).
- api/compose/device_info.cpp:35-42 (SourceOf: everything but SilentTimer/Manual is PLATFORM), :47-50 (PLATFORM path never reads a host report, hostLatency stays -1), :73 (ReportAllowed), :209-219 (device latency -> info and core->SetOutputLatency); api/compose/c_api_device.cpp:47 (UNSUPPORTED); core/src/output_profile.cpp:490-492 (device_latency_seconds = core's device latency).
- Documents: spec/interface/CONTRACTS.md:639, spec/architecture/design.md:124 and :126, README.md:19-20 and :29-30; `git diff 508810d 249f7ea` shows all three Web sentences were added by the merge. No hit for "Web"/"Emscripten" in spec/interface/acceptance/device-adaptive-audio.md. STATUS.md has no entry deciding the Web latency (grep "Web Audio|量子|quantum": lines 8, 1154-1235, none about latency except :1213 noting the test checks the flag only).
- Brief/report: prompts/b-merge-main.md:27 ("kind UNKNOWN, no latency figure, ..."; same brief: main's product behaviour is kept), reports/MERGE-main.md:32 ("Its latency stays main's one quantum").
- Test: api/test/api_output_device_test.cpp:864-877 does not read output_latency_seconds; api/test/fake_platform_device.hpp:33 default 0.010.
- main alone: /home/user/sonus-refute/wt/main-dd91f2f/api/compose/compose.cpp:313,:363 already pass OutputLatencySeconds() to core; no query / report API there.

Ran (compose path with the test double; harness /home/user/sonus-refute/scratch/round3/verify-merge-meaning/web_latency_probe.cpp, compiled with the api_output_device_test flags and linked against the prebuilt gcc Debug libraries in build/; backend id WebAudio, period 128, device latency 128/48000):
$ ./web_latency_probe
info: source=1 kind=0 transport=0 layout=0 mask=0 flags=0x0 sample_rate=48000 channels=2 latency=0.002666667
state: policy=1 device_latency=0.002666667 offset=0.000000000 timing=0.002666667
snd_report_output_device(latency 0.040) -> -15 (UNSUPPORTED=-15)
after the refused report + update: latency=0.002666667 flags=0x0
snd_set_output_latency_offset -> 0
after the offset: info latency=0.002666667 | state policy=1 device=0.002666667 offset=0.037333333 timing=0.040000000
stats.output_latency_s=0.013333334
[==========] 1 test(s) run, 0 failed
So: the figure reaches both queries unflagged, a host latency report is refused, and the player offset moves only timing_latency_seconds (the info field and the stats keep the one-quantum value).
Not run: the real Web backend in a browser; how large the browser's own output latency is (general knowledge only); a bank-row latency correction on the Web.

**Verifier (fixAdvice).** Documents only, no code change. (a) README.md Web bullet (the "できないこと・確かめていないこと" list, lines 29-30): add that on the Web the reported latency is one render quantum (128 frames at the context's rate), does not include the browser's own output latency, is unverified, and that because a report is refused the game can correct only the reported timing (snd_set_output_latency_offset, or a bank profile row's latency policy / offset), not the queried value. (b) CONTRACTS.md D-226 and design.md 2.6: replace "中身は全部不明" / "全部「不明」" with the four facts that are unknown (種類・接続・配置・名前) and add the latency sentence. (c) Record the choice in STATUS.md as a decision ("kept main's one quantum although the merge brief said 'no latency figure'; the info struct has no 'unknown' latency"), and put to the owner the open question the reviewer names: whether the page should be allowed to report on the Web (so AudioContext.outputLatency can be passed) or the backend should read it itself; neither is to be changed silently. Optionally list the Web latency under the unverified items of the acceptance report. No new test is needed: a test double cannot pin the real backend's value, and the PLATFORM pass-through is already tested.

### 指摘 merge-meaning-3: The acceptance report has no row for the Web backend, although the README sends the reader there

- 重さ（指摘した側）: minor
- 場所: `/home/user/sonus-refute/wt/final/spec/interface/acceptance/device-adaptive-audio.md`:20
- 反証の側の判定: confirmed、重さ minor

**Claim.** README.md:26 says the details of "できないこと・確かめていないこと" are in the acceptance report, and the list under it has a Web bullet (README.md:29-30) that states behaviour as fact, including that manual selection works. The acceptance report does not mention Web, Emscripten or the browser at all. Its detection rows cover Linux, the pure decisions, Windows, macOS / iOS, Android and real devices. That the Web backend was never built together with contract 1.3 is written only in a source comment and under spec/handoff. The Web path is covered only by the catch-all "それ以外のすべて" in line 20 and by "32 ビットのビルドと実行はしていない" in line 8, neither of which names it.

**Evidence.** `grep -n -i "web\|emscripten\|ブラウザ\|webaudio" spec/interface/acceptance/device-adaptive-audio.md` prints nothing. Rows 32-37 of that file: Linux, pure decisions, Windows (compile only), macOS / iOS, Android, real devices.
README.md:26, :29-30. platform/src/web/web_audio_output_device.hpp:14-15 (`UNVERIFIED(not built with this interface: the distribution's Emscripten 3.1.6 has no <emscripten/webaudio.h> ...): only reviewed.`).
The only test of the Web case is the fake device with backend id WebAudio on Linux (api/test/api_output_device_test.cpp:864-877); it does not exercise manual selection.

**Reproduction.** none (by reading; the grep above)

**Suggested fix.** Add a row to the detection part of the acceptance table: Web Audio (Emscripten), 未確認, not built with 1.3 (Emscripten 3.1.6 lacks the header); checked only through a fake device with the WebAudio backend id (`ApiOutputDevice.WebAudioBackendIsPlatformAndUnknown`: source PLATFORM, all unknown, host report refused). Add "未確認（ビルドしていない）" to the README Web bullet.

**Verifier (correctedClaim).** 249f7ea の受け入れの記録（spec/interface/acceptance/device-adaptive-audio.md）には、Web Audio（Emscripten）のバックエンドについての行が 1 つも無い。README.md:26 は「できないこと・確かめていないこと」の詳細をこの記録に送っており、その一覧の Web の項目（README.md:29-30、取り込みコミット 3111d94 が足した行）は読み手が記録で裏を取れない。取り込んだ木の Web のバックエンドが契約 1.3 のインターフェースでは一度もビルドされていないことは、ソースのコメント（platform/src/web/web_audio_output_device.hpp:14-15）と spec/handoff/ の中（MERGE-main.md 3 節・10 節、STATUS.md:1191・:1235）にしか書かれていない。加えて、記録の 5 節（:423-424）は「UNVERIFIED( の印は 40 か所、上の表の行が全部を覆っている」と書くが、249f7ea で同じ grep は 41 を返し、41 個目（Web のヘッダの印）を覆う行は無い。

指摘のうち言い過ぎ・ずれている点（結論は変わらない）: (1) 「確認済み」と偽って書いた箇所は無い。未確認の定義（:20「それ以外のすべて」）が形の上では Web も含むので、これは抜けであって、虚偽の記載ではない。(2) README の「手動の選択は使える」は誤りではない。バックエンドの id を WebAudio にした偽の機器で手動の選択が通ることを、こちらのハーネスで確かめた（リポジトリのテストはこの組み合わせを回していない）。(3) 検知の行は :31〜:37（指摘は 32-37）、テストは :864-879。(4) Web に触れるテストはもう 1 本ある（main の platform_web_audio_backend_test）が、ネイティブのビルドに Web のバックエンドが「無い」ことを見るだけで、Web の場合の動きは見ていない。

**Verifier (evidence).** すべて /home/user/sonus-refute/wt/final（HEAD = 249f7ea77a49）で実行。

1) 記録に Web が無い（実行）: `grep -n -i "web\|emscripten\|ブラウザ\|webaudio" spec/interface/acceptance/device-adaptive-audio.md` → 出力なし、exit 1。`wasm|ウェブ|browser|OutputBackend` も 0 件。検知の行は :31 対応表、:32 Linux、:33 判断の関数、:34 Windows（コンパイルのみ）、:35 macOS / iOS、:36 Android、:37 実機。:8 は「32 ビットのビルドと実行はしていない」、:10-12 の判定と :20 の未確認の例示（Apple のソース、実機、MSVC / clang-cl、聞こえ方、Tela のタブ）にも Web は無い。

2) README（読んだ）: :26「くわしくは `spec/interface/acceptance/device-adaptive-audio.md`」、:29-30 が Web の項目（「いつも「不明」になる」「ゲームが機器を報告することもできない（手動の選択 `snd_select_output_profile` は使える）」）。`git blame -L 29,30 README.md` → 3111d94b（取り込みコミット = このパッケージの範囲）。:43-44 の最後の項目は「Windows のコードは MinGW でのコンパイルだけ、macOS / iOS のコードはこの環境ではビルドしていない」で、Web は挙げていない。

3) 「ビルドしていない」の書き場所（実行）: spec/handoff と build を除いた *.md / ソースを `grep -rn -i "webaudio\|web audio\|emscripten"` → 文書は CONTRACTS.md:605（main の D-220）、:639（D-226）、design.md:124、README.md:14・:29・:116 だけ。どれも 1.3 でビルドしていないとは書いていない。書いてあるのは platform/src/web/web_audio_output_device.hpp:14-15 の `UNVERIFIED(not built with this interface: ...)` と、spec/handoff/device-adaptive-audio/reports/MERGE-main.md:34・:115、STATUS.md:1191（「最後の報告に「未確認」と書く」）・:1235。統括自身が「未確認と書く」と記録しているが、249f7ea の記録にはまだ入っていない。STATUS.md 5 節で「決めた・オーナーに回した・直さない」とされた項目ではない。

4) 記録の自己記述とのずれ（実行、指摘には無い追加の根拠）: 記録 :423-424「`UNVERIFIED(` の印は、最後の直しのコミットで 40 か所ある（grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h .）。上の表の行が全部を覆っている」。同じ grep を今の木で回すと 41（build 配下は 0）。`git grep -n "UNVERIFIED(" <rev> -- '*.cpp' '*.hpp' '*.mm' '*.h' | wc -l` → 508810d（取り込み前）40、249f7ea 41、dd91f2f 0。増えた 1 つは platform/src/web/web_audio_output_device.hpp:14 で、記録に `web_audio` を含む行は無い。

5) Web のコード（実行）: `git diff dd91f2f 249f7ea -- platform/src/web` → ヘッダのコメント 6 行だけ（.cpp は main と同じ）。web/*.cpp に PublishDeviceInfo の呼び出しは無い。api/compose/device_info.cpp:36-41 は SilentTimer / Manual 以外を PLATFORM とし、:73 と c_api_device.cpp:47 が PLATFORM のときホストの報告を UNSUPPORTED で断る。よって README の動きの記述は、読み合わせと偽の機器の上では正しい。

6) 既存のテスト（実行）: `./build/api/test/api_output_device_test --filter WebAudio`、build-rel、build-clang-rel とも `ApiOutputDevice.WebAudioBackendIsPlatformAndUnknown` OK（1 test(s) run, 0 failed）。`./build/platform/test/platform_web_audio_backend_test` → 2 test(s) run, 0 failed（ネイティブに無いことだけ）。`setup.backend = ...WebAudio` を使うテストは api_output_device_test.cpp:866 の 1 か所だけで、手動の選択は回していない。

7) 手動の選択のハーネス（実行）: /home/user/sonus-refute/scratch/round3/verify-merge-meaning/web-row/harness_profile_test.cpp（api_output_profile_test.cpp の写しに 1 テストを足し、build の出来合いのライブラリにリンク）。`./harness_profile_test --filter HarnessWeb` → `auto: mode 0 device_kind 0 source 1 spatial_effective 1 stage 1 flags 0x0` / `manual: mode 1 device_kind 4 source 1 spatial_effective 2 stage 1 flags 0x0` / `[ OK ] HarnessWeb.ManualSelectionWithWebAudioBackendId`、1 test(s) run, 0 failed。偽の機器（id WebAudio、公開なし）で `snd_select_output_profile(HEADPHONES, 0)` が MANUAL・バイノーラルになり、機器の情報は PLATFORM・不明のまま。

確かめていないこと: 本物の Emscripten でのビルドとブラウザでの実行（この環境ではできない。not run）。

補足: 自分の scratch ディレクトリには、同じラベルの別の作業のファイル（cfg-mingw-*、inv-*.json）が先に置かれていた。触っていない。自分のファイルは web-row/ の下だけ。

**Verifier (fixAdvice).** 文書だけの直しで足りる（コードとテストは変えない）。

1. spec/interface/acceptance/device-adaptive-audio.md の 1 節、Android の行（:36）の次に 1 行足す: 部分「Web（Emscripten、Web Audio）」、状態「未確認（ビルドしていない）」、根拠「契約 1.3 のインターフェースではビルドしていない（配布の Emscripten 3.1.6 に `<emscripten/webaudio.h>` と `std::atomic_ref` が無い）。ブラウザでも動かしていない。このバックエンドは機器の情報を公開しない（D-226）。確認済みなのは、偽の機器にバックエンドの id WebAudio を付けたときの照会だけ（出どころ PLATFORM、種類・接続・配置・名前は不明、ホストの報告は `SND_ERR_UNSUPPORTED`）: `api_output_device_test` の `ApiOutputDevice.WebAudioBackendIsPlatformAndUnknown`（構成とコミットを書く）」。
2. 同じ記録の 5 節に、`UNVERIFIED(not built with this interface …)`（`platform/src/web/web_audio_output_device.hpp:14`）の行を足し、:423 の数を最後の先頭で 41 に直す（または「40 は取り込み前のコミットの数」と書き、Web の 1 つを別に挙げる）。そうしないと :424 の「上の表の行が全部を覆っている」が今の木で成り立たない。
3. :10-12 の判定と :20 の未確認の例示に「Web Audio のバックエンド（ビルドしていない）」を足す。
4. README.md:29-30 の Web の項目に「このバックエンドは契約 1.3 ではビルドしていない（未確認）」を足すか、:44 の文を「macOS / iOS と Web Audio のコードはこの環境ではビルドしていない」にする。

「手動の選択は使える」は誤りではないので消さなくてよい。根拠をテストで持たせたいなら、WebAudio の id の偽の機器で `snd_select_output_profile` を回すテストを 1 つ足せる（任意。上のハーネスの形で通る）。

## 観点: docs-rules（コメントと文書の項目 37〜41、44〜46 をコードに照らす、取り込んだあとの文書、差分全体への決まり）

### 確かめて問題が無かったこと

All run or derived at 249f7ea in /home/user/sonus-refute/wt/final (read only); my files are under /home/user/sonus-refute/scratch/round3/review-docs-rules/.

Items 37-39, 45 (origin statements): binaural.hpp, CONTRACTS.md D-236, proposal 2.7, acceptance 2.1 row 7 and the O18/O22 rows say the same thing about the pinna rows, the head-shadow numbers 1.05/0.95/1.2, the head radius 0.0875 m and 343 m/s; none claims a paper was read or a Structor record exists; the old sentences ("no other outside source was consulted") are gone (grep). No value changed: comment-stripped binaural.hpp identical, and binaural.cpp compiled against the old and the new header gives identical objects (cmp).
Item 40 (iOS): the sentences in acceptance 2.3 (d), 5.3 and coreaudio_output_device.hpp match IosResumePlan / IosInterruptionEndAction / IosStartWhileInterruptedAction / IosResumeCommits and both call sites (coreaudio_output_device.cpp:313-333, :420-447). With an app-managed session (manageSession_ false) no reactivation is attempted and the plan alone decides. Two wording nits, not reported: at the interruption-end site a failed Reactivate() skips the block rather than returning (a pending route change in the same pass is still handled), and the header's "-> setActive:YES" does not say it happens only with a Sonus-managed session. platform_os_glue_logic_test run: 24 tests, 0 failed.
Item 41: the comments of snd_set_output_latency_offset (sonus.h:171-172) and latency_offset_seconds (types.h:601-602) agree with D-231 and with EffectiveOffset (core/src/output_profile.cpp) for DEVICE, DEVICE_PLUS_OFFSET and OFFSET_ONLY (INHERIT never survives resolution); derivation of "no subnormal result" re-checked by hand; core_output_profile_test run: 37 tests, 0 failed. Both lines are absent at 979a121.
Item 44: audio_driver.hpp Resume() comment against ALSA (HandleError), iOS, WASAPI (no SUSPENDED/RESUMED), the mock and Web Audio (posts no events): no false "every backend" statement.
Item 46, the other parts: 2^-202 wording matches the code comment; row 35 and the dff1aa8 sentence are as claimed; cited test lines (:1100, :1894) are right at head.
Web Audio additions of the merge: SourceOf gives PLATFORM, everything unknown, host report refused; api_output_device_test --filter WebAudio and the whole binary (36 tests) pass; platform_web_audio_backend_test passes; "CurrentDeviceInfo returns generation 0" matches platform_output_device.cpp:59-63; README, design.md 2.6 and D-226 agree with that. Stand-in syntax check of the web backend passes with gcc 13 and clang 18 (see finding 3).
Decision numbers: every D-220..D-224 outside spec/handoff has main's meaning except proposal:53 (finding 6); the rewritten ranges (D-225..D-244; D-225, D-226, D-241..D-244; ...) are set-correct; CONTRACTS.md section 7 rows cover D-225..D-244.
Rule 1 (tests): configured (no build) the exported trees d065ea5, 508810d, 249f7ea and main in scratch (tool-core, gcc, Opus off) and compared `ctest -N` and `--show-only=json-v1`: no test name of d065ea5 (449), 508810d (452) or main (386) is missing at head (460); no property changed except build paths; DISABLED 4 = 4 = 4, WILL_FAIL unchanged; new names only the three split tool tests. The split c5f3596: 13 tests before, 4+4+4+1 after, the multiset of the 236 SND_TEST/CHECK/REQUIRE lines and of all code lines is identical; the four binaries pass. Every removed check line in the round's diff is either main's own hunk (file byte-identical to main), a moved line, or the two re-formed SND_TEST lines of 9a92273 (which adds a check and lowers none). Files only main changed are byte-identical to main; in merged test files main's hunks are present (indep_s7_live_test, replay_test, the CMake lists); merge-session changes to source files outside main's are comment-only by comment-stripped hash, except the added WebAudio test, the selectable backend of fake_platform_device.hpp and the testers' additions.
Rule 2 (contract/): 10 lines of 979a121 changed in contract/public + contract/internal (the recorded 10); comment-stripped config.h, sonus.h, sonus.hpp, types.h identical between d065ea5 and head; main changed nothing under contract/.
Rule 3: no model name in added lines outside spec/handoff or in commit message bodies (finding 5 is the handoff exception).
Rule 4: wip/ holds only README.md.
Rule 5: files added by the task this round are three test files and four handoff documents; no Emscripten stand-in, no third_party or .gitmodules change, no binary file; .github/workflows/ci.yml unchanged (O25).
Rule 6: no added line with SND_TEST_DISABLED, DISABLED, SKIP, suppression, *SAN_OPTIONS, no_sanitize, WILL_FAIL, set_tests_properties, NOLINT, -Wno- or #if 0 that is not main's own line (scripted against dd91f2f).
No fact in this report comes from memory; memory held no instruction bearing on this step.

### 確かめていないこと

Not run: the Apple sources (no SDK; the two iOS call sites were read only), the Web Audio backend with a real Emscripten or in a browser (only a syntax check against my own stand-in declarations), the Tela screens, MSVC/clang-cl, the whole test suite, clang and sanitizer configurations (I ran 12 prebuilt gcc Debug binaries directly and did configure-only comparisons). The test-name comparison used Opus off, so the Opus test names were not compared across commits. Not examined: the content of the rebuilt praesidium.json and the .augur ledger files, sections 4-7 of MERGE-main.md (Praesidium, ledger, result tables) and its test counts beyond the 460 of the prebuilt build, the PR description. The origin statements themselves (that the numbers are Brown and Duda's, that 0.0875 m and 343 m/s are textbook figures) were checked only for consistency between documents, not against any source. That Emscripten 3.1.6 lacks webaudio.h was not verified (Emscripten is not installed here; apt only confirms the distribution's version is 3.1.6). Acceptance report sections 3/4 counts were left alone as known to be recounted. Findings dropped: none; the two iOS wording nits are in checkedAndFine instead of the list. One of my commands (an rmdir on a scratch path) was refused by the shell's safety check and did not run; nothing was removed anywhere. Scratch now also holds exports of three commits and four configure-only build directories. /home/user/sonus-refute/wt/main-dd91f2f shows `T third_party/opus` in git status: that symlink is dated 04:43 UTC, before my session touched the tree (I only pointed cmake -S at it with the build directory in scratch).

### 指摘 docs-rules-1: FINAL-fixer.md reports item 46 (docs-rules-1) as done; the two sentences it says are gone are still in the acceptance report, and they are false

- 重さ（指摘した側）: minor
- 場所: `spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md`:340
- 反証の側の判定: confirmed、重さ minor

**Claim.** FINAL-fixer.md:340 says in the present tense: "docs-rules-1: the acceptance report's header and Praesidium paragraph now name the head each row ran on and the non-document commits after it (no more 「そのあとのコミットは文書だけ」 where it was false ...)". At 249f7ea the acceptance report still has that sentence in exactly those two places (header line 5 and the Praesidium paragraph line 262), both for 8ce9dc1, and both are false. This is a correction written as finished that was not made (owner's rule: 未実装・未確認を完了と書かない). The same report contradicts itself at :304 ("the documents commit after the verification — item 48's table, the acceptance report's head and the rest of item 46", i.e. still to come; no such commit exists at 249f7ea). FINAL-fixer.md:352 "Code at 0b365ba (the code of the final head; only documents after it)" is stale in the same way.

**Evidence.** Ran in /home/user/sonus-refute/wt/final: `grep -n "文書だけ" spec/interface/acceptance/device-adaptive-audio.md` -> line 5 "...最後の確かめは 8ce9dc1（gcc Debug・ツール込み・Praesidium）と 011c3aa（...）。そのあとのコミットは文書だけ。" and line 262 "**最後の先頭の本当の実行**（8ce9dc1 のきれいな写し。そのあとのコミットは文書だけ）". The commits that touched the report this round: 3a28b6d (05:24, wrote the 8ce9dc1 form of both sentences), 1ca4884 (2+/2-, no such line), 29c9bbd (2+/1-, only the two §2.3 rows), merges (renumbering only: `git diff 508810d 249f7ea -- spec/interface/acceptance/...` shows 4 changed lines, all D-22x -> D-24x). Non-document commits after 8ce9dc1 (04:00), from `git rev-list --no-merges 8ce9dc1..249f7ea --not dd91f2f` filtered to non-spec/non-.md files: cce2575 04:20 (3 test files), 89dab76 04:22 (6), 189dbd1 05:01 (3), d73c3b7 05:29 (product: tool/src/document.cpp), 7e52998 05:31 (product: livelink/src/client.cpp, client.hpp), 7685864 05:34, fa4d01f 05:37, 22890e4, 9a92273; plus the merge 3111d94 of main's 10 commits (142 files). cce2575 and 89dab76 were already on the branch when 3a28b6d wrote the sentence.

**Reproduction.** cd /home/user/sonus-refute/wt/final && grep -n "文書だけ" spec/interface/acceptance/device-adaptive-audio.md && git show --format= --numstat 29c9bbd 1ca4884 -- spec/interface/acceptance/device-adaptive-audio.md && sed -n 304p spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md

**Suggested fix.** Either make the correction (header line 5 and line 262: name the head each result ran on and list the non-document commits after it, including the merge of dd91f2f) or change FINAL-fixer.md item 46 to say it is not done yet. Reword FINAL-fixer.md:352 to "the code at 0b365ba" without "the final head; only documents after it".

**Verifier (correctedClaim).** 中心の主張は成り立つ（自分で再現した）。249f7ea で `spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md:340`（29c9bbd が書いた行）は、docs-rules-1 を「受け入れの報告の冒頭と Praesidium の段は、各行を回した先頭と、そのあとの文書でないコミットを書いている。事実と違った『そのあとのコミットは文書だけ』はもう無い（bafb14f、a0ce7af、794069d、b47f28d、cce2575、89dab76 …）」と現在形で書いている。しかし `spec/interface/acceptance/device-adaptive-audio.md` の 5 行目と 262 行目には 8ce9dc1 についての同じ文が残っていて、挙げられた 6 つのコミットはどれも受け入れの報告に名前が無い。その文は 249f7ea では事実と違い（8ce9dc1 のあとに製品のコード d73c3b7・7e52998、テストのコミット、main の取り込みがある）、:340 を書いた 29c9bbd の時点でも既に違っていた。同じ報告の :304 は、この直しを「確かめのあとの文書のコミット」に入れる（＝まだ）と書いていて、:340 と食い違う。

狭める点が 3 つある。
1. 直しそのものは、指示書（`prompts/b-fixer-FINAL-2.md:72`「At the final head, write only what is true」）と STATUS.md:1129・1185・1207・1220 で「main の取り込みのあとの最後の先頭での数え直しのとき」に置かれている。受け入れの報告に文が残っていること自体は、統括が知っている予定どおりの未了。新しい欠陥は、していない直しを「済み」と書いた :340 の 1 行（未実装を完了と書かない、に反する）。
2. 指摘の `:352` は実際は `:355`。「Code at 0b365ba (the code of the final head; only documents after it)」は、書いた時点（29c9bbd = 0b365ba + 文書 2 ファイル）では正しく、249f7ea に対して古くなっただけ（0b365ba のあとに 189dbd1・fa4d01f・22890e4・9a92273 と main の取り込み）。「済み」の偽りではない。
3. 「3a28b6d が文を書いた時にもう cce2575 と 89dab76 がブランチにあった」は、3a28b6d 自身の履歴には当てはまらない（親は 8ce9dc1 だけ。2 つは同じ分の取り込み a8bb9be で入った）。:340 の前半（各行を回した先頭を書く）は 3a28b6d でできている。

**Verifier (evidence).** すべて /home/user/sonus-refute/wt/final（HEAD 249f7ea、`git status --short` は 0 行）で実行した。作業ツリーは変えていない。

1. 文が残っている: `grep -n "文書だけ" spec/interface/acceptance/device-adaptive-audio.md` → 5 行目「…最後の確かめは 8ce9dc1（gcc Debug・ツール込み・Praesidium）と 011c3aa（…）。そのあとのコミットは文書だけ。」、262 行目「**最後の先頭の本当の実行**（8ce9dc1 のきれいな写し。そのあとのコミットは文書だけ）」。`git blame -L5,5 -L262,262` は両方 3a28b6d（12-24 05:24）。
2. 「済み」と書いた行: `sed -n 340p reports/FINAL-fixer.md` → "docs-rules-1: the acceptance report's header and Praesidium paragraph now name the head each row ran on and the non-document commits after it (no more 「そのあとのコミットは文書だけ」 where it was false; bafb14f, a0ce7af, 794069d, b47f28d, cce2575, 89dab76 are test or build commits of other sessions)."。`git blame` は 29c9bbd（05:59）。:304 は "the documents commit after the verification — item 48's table, the acceptance report's head and the rest of item 46."（同じ 29c9bbd）。
3. 書いた時点でも偽: `git show 29c9bbd:spec/interface/acceptance/device-adaptive-audio.md | grep -n 文書だけ` → 5 行目と 262 行目に同じ文。`git merge-base --is-ancestor` で cce2575・89dab76 は 29c9bbd に入っていて 8ce9dc1 には入っていない。d73c3b7・7e52998・7685864 は 0b365ba（29c9bbd の親）に入っている。
4. 名前が無い: 受け入れの報告で bafb14f / a0ce7af / 794069d / b47f28d / cce2575 / 89dab76 / 189dbd1 / d73c3b7 / 7e52998 / 7685864 / fa4d01f を `grep -c` すると全部 0。0b365ba だけが 121 行目に 1 回。
5. 8ce9dc1 のあとの文書でないコミット（`git rev-list --no-merges 8ce9dc1..249f7ea --not dd91f2f` を spec/ と *.md 以外のファイルで絞った）: cce2575（テスト 3）、89dab76（テスト 5 + praesidium.json）、189dbd1（テスト 2 + praesidium.json）、d73c3b7（`tool/src/document.cpp` +7/-3 ほか）、7e52998（`livelink/src/client.cpp` +5、`client.hpp` +8/-1、テスト）、7685864（テスト 3）、1ca4884（ヘッダ 2 本のコメント）、fa4d01f（テスト 2）、22890e4（praesidium.json）、9a92273（テスト 1）。`git diff --shortstat 8ce9dc1 249f7ea -- . ':!spec' ':!*.md'` → 157 files changed, 24040 insertions(+), 5715 deletions(-)（main の取り込みを含む）。
6. 今回、受け入れの報告に触れたコミット: `git show --numstat` で 3a28b6d 21+/18-（8ce9dc1 の形の文を書いた）、1ca4884 2+/2-（86 行目と 171 行目の次の行だけ）、29c9bbd 2+/1-（2.3 節の行だけ。項目 42 の製品の直しの行を足している＝同じ文書の中で 5 行目と食い違う）。`git diff --numstat 508810d 249f7ea -- <同じファイル>` は 4/4 で、決定の番号の付け替えだけ。
7. 予定の記録: STATUS.md:1129「docs-rules-1 … **直す**（項目 46。最後の先頭での数え直しのときに、事実に合う文にする）」、:1185「受け入れの報告の数え直しは、main の取り込みが入ったあとの最後の先頭で」、:1196「残りは項目 47・48 と最後の数え直し」、:1220「直しは数え直しを待つ」。:340 が先に「済み」と書いていることを記した行は STATUS.md に無い（`grep -n 'docs-rules-1'` は :1129 だけ）。
8. :355 について: `git diff --name-only 0b365ba 29c9bbd` は FINAL-fixer.md と受け入れの報告の 2 ファイルだけ（書いた時点では正しい）。0b365ba のあとの文書でないコミットは 189dbd1・fa4d01f・22890e4・9a92273 と main の取り込み。

回していないもの: ビルドとテスト（この指摘は文書と履歴だけの話なので不要）。レビュー側の作業ディレクトリにこの指摘専用のハーネスは無く、上は全部自分で実行し直した。

**Verifier (fixAdvice).** 文書だけを直す。コードもテストも変えない。新しいテストも要らない。マージを止めるほどではないが、受け入れの報告は `spec/handoff/` の外の製品の文書なので、偽の 2 文を残したままマージしない。

1. いま（直しの子セッションのファイル）: `reports/FINAL-fixer.md:340` を事実に合わせる。「各行を回した先頭は書いた（3a28b6d）。『そのあとのコミットは文書だけ』（5 行目と 262 行目）はまだ残っている。最後の先頭の数え直しで直す」。:304 と同じ言い方にそろえる。:355 の「(the code of the final head; only documents after it)」は「(表を測った時点の自分の先頭 29c9bbd = 0b365ba + 文書)」にする。
2. 最後の先頭の数え直しのとき（項目 46 の予定どおり）: 受け入れの報告の 5 行目と 262 行目から「そのあとのコミットは文書だけ」を消す。全構成と Praesidium を最後の先頭で回し直すなら「最後の確かめは <その先頭>」とだけ書く。回し直さない行が残るなら、その行のコミットと、そのあとの文書でないコミットを名前で書く（cce2575、89dab76、189dbd1、d73c3b7、7e52998、7685864、fa4d01f、22890e4、9a92273、コメントの 1ca4884、main dd91f2f の取り込み 3111d94、項目 49 が入ればそのコミット）。ほかのセッションが回した結果は、だれがどのコミットで回したかを添え、「確認済み」に数えない。
3. 統括の最後の確認に 1 行足す: 最後の先頭で `grep -n 文書だけ spec/interface/acceptance/device-adaptive-audio.md` を回し、残った文がその先頭で本当かを `git log <書いてあるコミット>..HEAD` で確かめる。直しの報告の「済み」は、受け入れの報告の行を自分で見てから受け取る。

### 指摘 docs-rules-2: Acceptance report still says main is not merged and asks the owner whether to merge it; it has no sentence about the merge of dd91f2f

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:140
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Outside the §3/§4 counts (known to be recounted), these sentences are false at 249f7ea and nothing in the report says main was merged: :138 "...main は取り込んでいない"; :140 "| main（608b615）の取り込み | — | 取り込んでいない（既定） | main を取り込むと `.github/workflows/ci.yml` が消え、`praesidium.json` が衝突する | 取り込むかどうか..."; :490 lists "main（608b615）を取り込むか（2.3）" among the questions still open for the owner. Related stale text: :4 "基準 979a121（この作業を始めた時点の main）" with no mention that the tree now contains dd91f2f; :259-260 "`--base 979a121` ...（指示書の `--base origin/main` は使わない。main が 979a121 の先へ進んだため）" (the reference runs of the merged head use dd91f2f, STATUS.md:1232); :268 gives Tela as the only cause of the Praesidium `error`, while for the merged head MERGE-main.md:65 records `native analysis unit limit` (UNIT_LIMIT 256).

**Evidence.** `git merge-base --is-ancestor dd91f2f 249f7ea` -> true (3111d94 has parents 2b2c478 and dd91f2f; 608b615 is an ancestor of dd91f2f; main moved 10 commits). `.github/workflows/ci.yml` is still in the tree (O25) and `praesidium.json` was rebuilt, so the consequences stated in :140 did not happen as written. `grep -n -E "Web|Emscripten|WebAudio|dd91f2f|O24|O25|取り込|マージ" spec/interface/acceptance/device-adaptive-audio.md` returns only lines 107, 109, 138, 140, 490: no line names dd91f2f, the Web Audio backend, the renumbering (O24) or the kept CI file (O25). The merge sessions changed only 4 lines of this file (decision numbers).

**Reproduction.** cd /home/user/sonus-refute/wt/final && sed -n '138p;140p;490p' spec/interface/acceptance/device-adaptive-audio.md && git merge-base --is-ancestor dd91f2f 249f7ea && echo merged

**Suggested fix.** In the recount at the final head: replace rows :138/:140 by what was done (dd91f2f merged in 3111d94/52b1e1d/9a85937, ci.yml kept by O25, praesidium.json rebuilt, D-220..D-224 -> D-240..D-244 by O24), drop the open question at :490, state the base(s) used for Praesidium and the unit-limit cause, and add the Web Audio backend to the platform rows.

**Verifier (correctedClaim).** 中心の主張は再現できた。249f7ea の spec/interface/acceptance/device-adaptive-audio.md は、main を取り込んだ木（3111d94 の親は 2b2c478 と dd91f2f）の上にあるのに、(a) :138 の理由の欄で「main は取り込んでいない」、(b) :140 の行で「main（608b615）の取り込み | — | 取り込んでいない（既定）| … | 取り込むかどうか…」、(c) :489-490（6.2「オーナーに決めてほしいこと」）で「main（608b615）を取り込むか（2.3）」を未決として挙げている。このファイルに dd91f2f・O24・O25・取り込みを書いた文は 1 つも無い（spec/handoff の外全体でも dd91f2f は 0 件）。取り込みの側がこのファイルで変えたのは決定番号の 4 行（:83 :84 :92 :467）だけ。§3/§4 の数え直し（既知）にも、項目 46（「そのあとのコミットは文書だけ」）にも入らない文で、1 回目の反証の report-2 で足した行が 3111d94 によって事実と違うものになった（決定済みの指摘の言い直しではない）。

狭める点（報告者の文のうち成り立たないもの）:
1. 「:140 に書いた結果は書いたとおりには起きなかった」は半分だけ正しい。praesidium.json は予告どおり衝突した（取り込みを再現して確かめた）。ci.yml は main が消しており、残っているのは O25 で CI を回すあいだだけ。:140 で事実と違うのは「取り込んでいない（既定）」と「取り込むかどうか」の欄で、理由の欄ではない。
2. :4「基準 979a121（この作業を始めた時点の main）」は誤りではない（書き足しが無いだけ）。
3. :259-260 と :268 は §4 の中で、実行したコミット（8ce9dc1、取り込みの前）を名指しした記録であり、その実行については正しい。取り込んだ先頭の原因（単位の上限 256）を書くのは、既知の「最後の先頭での §4 のやり直し」と項目 46 の範囲。
4. 「Web Audio を機種の行に足す」は任意の提案で、今の報告にバックエンドの一覧についての誤った文は無い。

報告者が挙げていない同じ種類の 1 件: :119 の `UNVERIFIED(` の数「33 から 40」は、取り込みで 41 になった（platform/src/web/web_audio_output_device.hpp:14 が取り込みで足した印）。

**Verifier (evidence).** すべて /home/user/sonus-refute/wt/final（HEAD = 249f7ea、読み取りだけ）で実行。

1. 文面: `sed -n '138p;140p;490p' spec/interface/acceptance/device-adaptive-audio.md` → :138「…`origin/main` では関係の無い変更で `error` になる。main は取り込んでいない」、:140「| main（608b615）の取り込み | — | 取り込んでいない（既定） | main を取り込むと `.github/workflows/ci.yml` が消え、`praesidium.json` が衝突する | 取り込むかどうか、取り込むなら CI の代わりに Revisor のレビューで確かめるか |」、:490「…main（608b615）を取り込むか（2.3）と、Praesidium と Tela の扱い（4 節）。」。:463 の見出しは「6.2 オーナーに決めてほしいこと」。
2. 取り込み済み: `git merge-base --is-ancestor dd91f2f 249f7ea` → 真、`git merge-base --is-ancestor 608b615 dd91f2f` → 真、`git log --format='%h %p' -1 3111d94` → 親 2b2c478 dd91f2f、`git log --oneline 979a121..dd91f2f` → 10 コミット。
3. 取り込みを書いた文が無い: `git grep -n -E "608b615|取り込んでいない|main を取り込" 249f7ea -- ':!spec/handoff'` → 上の 3 行だけ。`git grep -n dd91f2f 249f7ea -- ':!spec/handoff'` → 0 件。報告者の grep も再現（107, 109, 138, 140, 490 だけ。107 と 109 は別の話）。`grep -n -E "\bO2[0-9]\b"` → O20 と O22 だけで、O24・O25 は無い。
4. 取り込みの側の変更は番号だけ: `git diff 508810d 249f7ea -- <このファイル>` → 4 行（D-223→D-243、D-224→D-244、D-221→D-241、「D-220〜D-239」→「D-225〜D-244」）。
5. もう未決ではない: STATUS.md:77・:136・:1153 にオーナーの指示（12-24「おわってCI通ったらマージね」）、:1160 に統括の判断 1（dd91f2f を git merge で取り込む）、:1165 に squash の答え（12-24 07:36 UTC）。
6. 決定済み・保留の扱いか: STATUS.md:1167・:1185 は「受け入れの報告の数え直しは最後の先頭で」、:1220 は直しの子セッションに「取り込みで変える必要のある文書の箇所を挙げる」よう頼んだとあるだけで、箇所の一覧も :138/:140/:490 の名指しも無い。prompts/b-merge-main.md は受け入れの文書について番号の付け替えしか指示していない（:19）。prompts/b-fixer-FINAL-2.md:56/:79 は「numbers are recounted」。:140 の行は 1 回目の反証の report-2（STATUS.md:914「足す」）で入ったもの。
7. 報告者の誤り（:140 の理由の欄）: 自分の作業用の裸の写し（/home/user/sonus-refute/scratch/round3/verify-docs-rules/repo.git、--shared）で `git merge-tree --write-tree --name-only 2b2c478 dd91f2f` → 衝突 8 ファイル。`CONFLICT (content): Merge conflict in praesidium.json`、`CONFLICT (modify/delete): .github/workflows/ci.yml deleted in dd91f2f and modified in 2b2c478` を含む。praesidium.json の衝突は予告どおり起きている。
8. §4 の文: :259-268 は「8ce9dc1 のきれいな写し」の実行と明記。上限は /home/user/revisor-89ebdab/src/praesidium/native.mjs:27（`UNIT_LIMIT = 256`）と :1456 を読んで確認。取り込みの前の範囲が 235（上限の下）だったことと、取り込んだ先頭の原因が `native analysis unit limit` であることは MERGE-main.md:65-66 と STATUS.md:1230 の記述による（Praesidium は自分では回していない: not run）。
9. 追加: `git grep -c 'UNVERIFIED(' <commit> -- ':!spec' ':!*.md'` の合計は 508810d で 40、249f7ea で 41。増えた 1 つは platform/src/web/web_audio_output_device.hpp:14（dd91f2f の platform/src/web には 0 件）。受け入れの報告 :119 は「33 から 40」のまま。

報告者の作業ディレクトリ（review-docs-rules/）には、この指摘のためのスクリプトは無かった（テスト名の比較などだけ）。

**Verifier (fixAdvice).** コードは変えない。受け入れの報告（直しの子セッションのファイル）を、予定されている最後の先頭での数え直しと同じコミットで直す。最小の直し:
1. :140 の行を事実に書き換える: 「main（dd91f2f）の取り込み | — | 取り込んだ（3111d94。12-24 のオーナーの指示による）。`.github/workflows/ci.yml` は CI を回すあいだだけ残す（O25）。`praesidium.json` は衝突し、両側の単位を合わせて作り直した。この作業の D-220〜D-224 は D-240〜D-244 に付け替えた（O24）| … | —」。
2. :138 の理由の欄から「main は取り込んでいない」を外し、「979a121 を基準にしたのは取り込みの前の実行（名指ししたコミット）」と、取り込んだ先頭で使った基準を書く。
3. :489-490 の未決の一覧から「main（608b615）を取り込むか（2.3）」を外す（O24・O25 を載せるなら「統括の既定の案、オーナーに知らせた」として）。
4. 冒頭（:4-5）に、木が dd91f2f を含むことと、3 節・4 節の各結果がどのコミットのものか（取り込みの前か後か）を 1 文足す。
5. 同じ数え直しの中で: :119 の `UNVERIFIED(` を 41 に（Web Audio のヘッダの印を名指し）、§4 と :9 に取り込んだ先頭の `error` の原因（単位の上限 256 と Tela）を書く。Web（Emscripten）の行（ここではコンパイルしていない、機器の情報はいつも不明）を足すかは任意だが、「未確認を完了と書かない」に沿うなら 1 行あるほうがよい。
:140 の理由の欄（ci.yml が消える、praesidium.json が衝突する）は起きたことと合っているので、過去形にするだけでよい。

### 指摘 docs-rules-3: "UNVERIFIED( は 40 か所、上の表の行が全部を覆っている" is false after the merge: 41 marks, the new one (Web Audio backend not built with the 1.3 interface) is in no row, and neither the report nor the README says so

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:423
- 反証の側の判定: confirmed、重さ minor

**Claim.** The merge session added `UNVERIFIED(not built with this interface: the distribution's Emscripten 3.1.6 has no <emscripten/webaudio.h> and no std::atomic_ref): only reviewed.` at platform/src/web/web_audio_output_device.hpp:14. The acceptance report :423-424 still says there are 40 marks and that the rows of section 5 cover all of them. No row of section 5 and no bullet of 6.1 (残った穴 / 確かめていないこと) mentions the Web backend; the report does not contain the words Web or Emscripten at all. The README states the Web behaviour as fact (lines 29-30) and has an explicit "not built yet" sentence for Windows cl/clang-cl (:144-146) and macOS/iOS (:44), but none for the Web backend, which was not compiled with the merged PlatformOutputDevice.

**Evidence.** Ran the report's own command in the worktree: `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h . | grep -v '^./build' | wc -l` -> 41 (`git grep` at 508810d: 40; at dd91f2f: 0). `git grep -n "UNVERIFIED(" 249f7ea -- platform/src/web` -> web_audio_output_device.hpp:14. The fact itself is honest and consistent elsewhere (MERGE-main.md section 10 "Not checked: The Web Audio backend with a real Emscripten"). What I could run: with a reviewer-written stand-in header in scratch (declarations inferred from the .cpp; not Emscripten's), `g++-13 -std=c++20 -fsyntax-only -DSND_PLATFORM_HAVE_WEBAUDIO=1` and `clang++-18 -fsyntax-only` accept web_audio_output_device.cpp, output_device_factory.cpp and platform_output_device.cpp at head (exit 0) — so no missing override against the 1.3 base class, but that is not a build with Emscripten. `apt-cache policy emscripten` here: candidate 3.1.6~dfsg-7, not installed.

**Reproduction.** cd /home/user/sonus-refute/wt/final && grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h . | grep -v '^./build' | wc -l; sed -n 423,424p spec/interface/acceptance/device-adaptive-audio.md. Stand-in syntax check: /home/user/sonus-refute/scratch/round3/review-docs-rules/standin/emscripten/webaudio.h

**Suggested fix.** Count 41; add a row (section 5 or 6.1) "Web Audio backend: not built with the 1.3 interface (no Emscripten with webaudio.h here), not run in a browser — 未確認" citing web_audio_output_device.hpp:14, and one sentence to the README's できないこと・確かめていないこと list.

**Verifier (correctedClaim).** At 249f7ea the tree has 41 `UNVERIFIED(` marks, not 40. The 41st (platform/src/web/web_audio_output_device.hpp:14, "not built with this interface ... only reviewed") was added by the merge commit 3111d94 and is cited by no row of the acceptance report. spec/interface/acceptance/device-adaptive-audio.md:423-424 still says 40 and "上の表の行が全部を覆っている".

One nuance against the title: the count sentence is anchored ("最後の直しのコミットで 40 か所ある"), and 40 is true for the pre-merge commits, so that sentence is stale rather than false. What is false at the head is the unanchored second sentence, and the grep command printed next to it now returns 41.

The acceptance report contains no occurrence of Web / Emscripten / ブラウザ at all. The README has no "not built" sentence for the Web backend, although it has one for the same situation on Windows (README.md:144-146) and for macOS / iOS (README.md:44).

The fact itself is recorded honestly in the code mark, in reports/MERGE-main.md section 10 and in STATUS.md:1191 / :1235 ("最後の報告に「未確認」と書く"). So this is two in-repo documents left behind by the merge, not a concealed gap. It is not covered by the pending recount: prompts/b-fixer-FINAL-2.md:56 lists only the praesidium.json units, files, added files and the section 3 table.

**Verifier (evidence).** All run in /home/user/sonus-refute/wt/final at 249f7ea; worktree unchanged (`git status --porcelain` empty afterwards).

**Count**
- The report's own command, `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h . | grep -v '^./build' | wc -l` -> 41.
- `git grep -n "UNVERIFIED(" <commit> -- '*.cpp' '*.hpp' '*.mm' '*.h' | wc -l`: 249f7ea 41, 3111d94 41, 508810d 40, d065ea5 40, 2b2c478 40, dd91f2f 0.

**Origin of the new mark**
- `git grep -n UNVERIFIED 249f7ea -- platform/src/web` -> only web_audio_output_device.hpp:14.
- `git diff --stat dd91f2f 249f7ea -- platform/src/web` -> that header only, 6 inserted comment lines.
- `git log -m -S'UNVERIFIED(not built with this interface'` -> first appears in 3111d94 relative to both parents, so it was written in the merge resolution.

**Coverage**
- Script /home/user/sonus-refute/scratch/round3/verify-docs-rules/cover.py checks, for each of the 41 marks, whether one line of the acceptance report names the file's basename and `:line`.
- Result: 40 covered, 1 NOT-COVERED = platform/src/web/web_audio_output_device.hpp:14.
- `grep -n -i "web\|emscripten\|ブラウザ\|wasm\|worklet" spec/interface/acceptance/device-adaptive-audio.md` -> no output.
- `sed -n 423,424p` of the report gives the two sentences quoted in the finding.
- `git diff 508810d 249f7ea` on the report: 4 lines changed, all D-22x -> D-24x renumbering.

**Rule that makes it a defect**
- FINAL.md:453: unverified facts and unbuilt code paths are marked `UNVERIFIED(<what>):` and "WP-12 collects them with grep for the acceptance report. Never write 'done' for something not observed."
- platform/src/common/device_kind.cpp:3: "the acceptance report lists them".

**README**
- Web appears only at :14, :29-30 (behaviour: kind/transport/layout/name always unknown, no host report) and :116 (how to build).
- :44 says "Windows のコードは MinGW でのコンパイルだけ、macOS / iOS のコードはこの環境ではビルドしていない" with no Web clause.
- :144-146 (added by the merge) says main's MSVC / clang-cl check predates contract 1.3 and that `cl` / `clang-cl` has not been built yet. There is no such sentence for Web.
- `git grep -i "emscripten\|web audio"` outside spec/handoff finds no document saying the Web backend is unbuilt against the merged interface.

**Why the row matters**
- Main's commit 959d6b1 states "Emscripten (emsdk) で -Werror のまま sonus と sonus::platform がビルドできる: 確認済み". That confirmation predates the extended PlatformOutputDevice, so the merge lowered the backend's verified status, as it did for Windows.

**Is the mark honest and the risk low**
- `apt-cache policy emscripten`: Installed (none), Candidate 3.1.6~dfsg-7; no emcc on PATH.
- Re-ran the reviewer's stand-in check: `g++-13 -std=c++20 -fsyntax-only -DSND_PLATFORM_HAVE_WEBAUDIO=1` with the repository include directories plus the reviewer's 23-line stand-in `emscripten/webaudio.h` accepts web_audio_output_device.cpp, output_device_factory.cpp and platform_output_device.cpp (exit 0 each). This is a type check against a stand-in, not a build.
- `std::atomic_ref` is not a new requirement of this task: 76 uses at 979a121, at dd91f2f and at 508810d.
- Not run: a real Emscripten build, a browser.

**Not already decided or deferred**
- STATUS.md:1191 and :1235 record the intent to write 「未確認」 for Web Audio in the final report.
- No entry assigns the acceptance-report row, the count at :423 or a README sentence.
- The fixer's recount list (b-fixer-FINAL-2.md:56 and :79) does not include the `UNVERIFIED(` count.
- The known item given for this review covers the report's section 3 / section 4 counts only.

**Verifier (fixAdvice).** Documents only; no code change. Do it in the same pass as the pending recount of the acceptance report at the final head.

1. **spec/interface/acceptance/device-adaptive-audio.md:423-424** — re-run the grep at the final head and write that number with the head's hash (41 at 249f7ea). Say that the merge of main added one mark. Line 119's "33 から 40" is history of the fix round and can stay, with "main の取り込みで 1 つ足した" added.

2. **Same file, section 5.5 table** (or a 6.1 bullet under 確かめていないこと) — add one row so that "the rows cover all" is true again. Content: the Web Audio output (main's D-220) with the contract 1.3 output-device interface; expected: builds with Emscripten and device information stays unknown; result: 未確認. State that it was not built (the distribution's Emscripten 3.1.6 has no `<emscripten/webaudio.h>` and no `std::atomic_ref`), that it was only type-checked against a stand-in header, that it was not run in a browser, and that main's emsdk confirmation predates the merge. Cite `UNVERIFIED(not built with this interface …)`, `platform/src/web/web_audio_output_device.hpp:14`.

3. **README.md:44** — add a clause such as "Web Audio（Emscripten）のコードは、契約 1.3 を取り込んだ木ではビルドしていない（main での確認は取り込みの前のもの）", mirroring the Windows sentence at :144-146.

Add the `UNVERIFIED(` count to the list of numbers the final recount covers, so a later mark is not missed the same way.

### 指摘 docs-rules-4: Acceptance report: "「§7 へ移す」の印は残っていない" is no longer true for the merged CONTRACTS.md

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:252
- 反証の側の判定: confirmed、重さ minor

**Claim.** Lines 251-252 state about CONTRACTS.md: "7 節に段階 7 から移した行と 1.3 の 3 行、「§7 へ移す」の印は残っていない". After the merge CONTRACTS.md:621 (main's impact-sound section) reads "変更履歴（§7 に移す 1 行）:" followed by the row "1.2（physics 衝突音） | 2026-12-14 | D-221〜D-224 ..." at :625, which is not in section 7 (section 7, lines 406-430, ends with the three 1.3 rows and has no row for D-220 or D-221..D-224). The text is main's, but the sentence that claims none is left is this task's.

**Evidence.** `grep -n "§7" spec/interface/CONTRACTS.md` -> 329, 459, 485, 558, 595 "（§7 へ移した）" and 621 "変更履歴（§7 に移す 1 行）:". `sed -n 406,431p spec/interface/CONTRACTS.md`: last rows are "1.3", "1.3（バンク形式 2.2）", "1.3（ライブリンク 1.2）"; no physics 衝突音 row.

**Reproduction.** cd /home/user/sonus-refute/wt/final && grep -n "§7" spec/interface/CONTRACTS.md && sed -n 251,252p spec/interface/acceptance/device-adaptive-audio.md

**Suggested fix.** Either move main's one history row into section 7 and change the mark at :621 to （§7 へ移した） (bookkeeping only, if the orchestrator allows touching main's section), or reword acceptance :252 to say that one mark from main's impact-sound section (D-221..D-224) remains.

**Verifier (correctedClaim).** At 249f7ea, spec/interface/acceptance/device-adaptive-audio.md:251-252 still says of CONTRACTS.md that "「§7 へ移す」の印は残っていない". That is no longer true: the merge 3111d94 brought in main's impact-sound section, whose line spec/interface/CONTRACTS.md:621 reads "変更履歴（§7 に移す 1 行）:" and whose row at :625 ("1.2（physics 衝突音） | 2026-12-14 | D-221〜D-224 ...") is not in section 7 (:406-430). The sentence was written on 2026-12-05 (494cd887), when it was true (508810d has only "（§7 へ移した）" marks); the merge edited the same file (8 lines, the D-number renumbering) and left the sentence. The wording difference (に vs へ) does not save it: FINAL.md:386 defines the marks as 「§7 へ移す」/「§7 に移す」, and this task itself turned the identically worded mark of 979a121 (CONTRACTS.md:589 "変更履歴（§7 に移す 1 行）:") into "（§7 へ移した）" (now :595). The reviewer's remark that section 7 has no D-220 row is true but irrelevant: main never wrote a history row for D-220.

**Verifier (evidence).** All run in /home/user/sonus-refute/wt/final (HEAD 249f7ea), read-only.

1. `grep -n "§7" spec/interface/CONTRACTS.md` -> 329, 459, 485, 558, 595 "（§7 へ移した）" and 621 "変更履歴（§7 に移す 1 行）:". `grep -c "§7 に移す"` = 1; `grep -c "§7 へ移す"` = 0 (literal spelling only).
2. Section 7 is :406-430 (`grep -n '^## '`: "## 7. 変更履歴" at 406, next heading at 432). Its last rows are :428 "1.3", :429 "1.3（バンク形式 2.2）", :430 "1.3（ライブリンク 1.2）". An awk over 406-430 for 衝突音 / D-22[0-4] / Web Audio prints nothing. The row itself is at :625, under "## 物理モデルの衝突音（設計書 9.6）" (:607).
3. Origin of the mark: main dd91f2f has it at CONTRACTS.md:622; `git show 508810d:spec/interface/CONTRACTS.md | grep -n "§7"` shows only "（§7 へ移した）" marks (329, 457, 483, 555, 592); `git diff 508810d 249f7ea -- spec/interface/CONTRACTS.md` adds "+変更履歴（§7 に移す 1 行）:". So the merge introduced it; reports/MERGE-main.md:13 says main's text was kept as is.
4. The sentence: `git blame -L 251,252` -> 494cd887 (2026-12-05). `git show 3111d94 --stat` -> acceptance/device-adaptive-audio.md changed (8 lines), these two lines untouched. The sentence sits in section 3 under "ほかの確かめ（指示書 5 節、先頭で）" and carries no commit label, unlike the neighbouring counts ("8ce9dc1 で数え直した").
5. Same kind of mark by the task's own definition: FINAL.md:385-387 "move every pending change-log line marked 「§7 へ移す」/「§7 に移す」 ... leaving 「（§7 へ移した）」 at the old place"; wp/WP-12-docs-acceptance.md:165 requires the check "no 「§7 へ移す」 marker is left"; base979 CONTRACTS.md:589 "変更履歴（§7 に移す 1 行）:" became head :595 "変更履歴（§7 へ移した）".
6. Not already decided: grep for the mark in STATUS.md, the three FINAL refutation reports, MERGE-main.md and FINAL-fixer.md finds nothing (only WP-12-refutation.md:20, which confirmed the check before the merge).

Limits: nothing here is behaviour, so nothing to execute beyond grep/blame/diff. The orchestrator's "known" note covers the counts of sections 3/4 being recounted at the final head; this sentence is a yes/no check, not a count, so I do not treat it as covered, but it belongs to the same list and the same pass. Context outside this finding (not verified further): the same report still says at :138 and :140 that main is not merged ("main は取り込んでいない"), i.e. the report has not been brought up to the merged head at all.

**Verifier (fixAdvice).** Smallest correct fix: reword spec/interface/acceptance/device-adaptive-audio.md:251-252 only, when the section 3 checks are redone at the final head. For example: keep "7 節に段階 7 から移した行と 1.3 の 3 行" and replace the last clause with a statement that the marks of the stage 7 sections are all "（§7 へ移した）", and that one mark from main remains: CONTRACTS.md:621 "変更履歴（§7 に移す 1 行）" in main's impact-sound section (D-221〜D-224), left as main wrote it. No change to CONTRACTS.md is needed.

Not recommended as the fix: moving main's row into section 7 and changing :621. It edits main's section, and it would place a row labelled "1.2（physics 衝突音）" dated 2026-12-14 below the 1.3 rows dated 2026-12-01..03, which is a version-bookkeeping decision for the orchestrator or owner, not for a wording fix.

### 指摘 docs-rules-5: STATUS.md の 4 行が、子セッションのモデルの系列の名前を書いている（決まり「文書にモデル名を書かない」に反する）

- 重さ（指摘した側）: minor
- 場所: `spec/handoff/device-adaptive-audio/STATUS.md`（249f7ea の 138、1195、1223、1234 行）
- 反証の側の判定: confirmed、重さ minor

この指摘の原文は、その名前そのものを引用しているので、ここには写さない（統括が要約した。原文に手を入れたのはこの 1 件だけ）。中身: d065ea5 から 249f7ea のあいだに足した 4 行が、定期確認の記録として子セッションのモデルの系列を名前で書いていた。反証の側は、差分に足された 27,082 行を名前の一覧で調べ、コーデックやビルドのオプションの名前を除くと、この 4 行だけが残ることを確かめた。直し方の案は「名前を外して『指定どおり』とだけ書く」。統括は反証の途中で自分でも見つけ、af78b47 で直した（`STATUS.md` の 5 か所と `reports/FINAL-refutation.md` の 1 行）。

### 指摘 docs-rules-6: Proposal section 4 still says the D-220.. numbers were reserved and asks whether to renumber, although the decisions were renumbered (O24)

- 重さ（指摘した側）: minor
- 場所: `spec/interface/proposals/2026-12-01-device-adaptive-audio.md`:53
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** Line 5 was updated by the merge to "決定: D-225〜D-244", but line 53 still reads "D-220 以降も統合の決定用に取ってあった（`spec/handoff/parallel/HQ-integration.md:64`）。付け替えが要るなら指示してほしい。" In the merged tree D-220 is main's Web Audio decision and D-221..D-224 are main's impact sounds; this task's five decisions became D-240..D-244. The sentence now reads as an open request about numbers the document no longer uses, with no note that the renumbering happened. Acceptance :467 (O1) has the new range but also no word on the renumbering.

**Evidence.** `git grep -nE "D-22[0-4]" 249f7ea -- . ':!spec/handoff'`: every other hit has main's meaning (CONTRACTS.md:605 D-220, :614-617 D-221..D-224, :625, README Web line, tests citing D-220 for Web Audio); the proposal's line 53 is the only one in this task's text. MERGE-main.md:53 records it as a quotation and left it.

**Reproduction.** cd /home/user/sonus-refute/wt/final && sed -n '5p;53p' spec/interface/proposals/2026-12-01-device-adaptive-audio.md | cut -c1-400

**Suggested fix.** Append one sentence to line 53: main used D-220..D-224 in the meantime (Web Audio, impact sounds), so this task's D-220..D-224 were renumbered D-240..D-244 at the merge (owner decision O24).

**Verifier (correctedClaim).** The reviewer's observations reproduce, but the defect they infer does not hold.

True: the merge (3111d94) changed line 5 of /home/user/sonus-refute/wt/final/spec/interface/proposals/2026-12-01-device-adaptive-audio.md from "D-220〜D-239" to "D-225〜D-244" and left line 53 byte-identical to 508810d. Outside spec/handoff/ no text says why five of this task's rows carry D-240..D-244; only CONTRACTS.md:629 notes the order ("表の最初の 5 行が D-240〜D-244").

Not true: that line 53 "reads as an open request about numbers the document no longer uses".
- "D-220 以降" is an open-ended range ("from D-220 on"), quoted from spec/handoff/parallel/HQ-integration.md:64, which still reads "D-220 から" at that line in the merged tree. It is not this task's old decision D-220.
- All 20 of this task's decisions (D-225..D-244) still lie inside that range, so the sentence is still correct.
- The request "付け替えが要るなら指示してほしい" is owner question O1, which is still open at its default (acceptance :465-467). O24 settled a different thing: the collision with main's rows.

No brief or house rule is broken. The merge brief (b-merge-main.md:19, :34) forbids D-220..D-224 "with the branch's meaning" outside spec/handoff/; line 53 uses D-220 as the start of the reserved range. CONTRACTS.md:45 asks a proposal for files, reason and affected modules only. What remains is an optional clarifying sentence, not a defect.

**Verifier (evidence).** All commands were run read-only in /home/user/sonus-refute/wt/final (HEAD = 249f7ea77a49); no build or test was needed (documents only). My notes: /home/user/sonus-refute/scratch/round3/verify-docs-rules/notes.txt. The reviewer's scratch directory holds no harness for this finding.

1. RAN `git show 249f7ea:spec/interface/proposals/2026-12-01-device-adaptive-audio.md | sed -n '5p;53p'` and the same at 508810d.
   - Line 5: "決定: D-220〜D-239" at 508810d, "決定: D-225〜D-244" at 249f7ea.
   - Line 53: sha256 of the line is identical at both commits. It ends "D-220 以降も統合の決定用に取ってあった（`spec/handoff/parallel/HQ-integration.md:64`）。付け替えが要るなら指示してほしい。"
   - `git diff d065ea5 249f7ea` on the file shows only line 5 and the item-7 wording (item 37-41 work) changed.

2. RAN `git show 249f7ea:spec/handoff/parallel/HQ-integration.md | sed -n '64p'`: "- 合わせたことは、統合の決定として記録する（D-220 から）。" The citation is still exact, and the reserved range is open-ended. main-dd91f2f has the same line.

3. RAN an awk over CONTRACTS.md:630-660 for the `| D-nnn |` rows of the "契約 1.3" section: rows D-240..D-244 (:633-637), then D-225..D-239 (:638-652); minimum 225, maximum 244. Every decision of this task is at or above D-220, so "D-220 以降" still covers what line 5 names.

4. RAN `git grep -nE "D-22[0-4]" 249f7ea -- . ':!spec/handoff'`: same result as the reviewer's.
   - Main's meanings: README.md:116, CONTRACTS.md:605, :614-617, :625, :639, the platform files, api/test/api_output_device_test.cpp:862.
   - The only other hit is proposal :53, where D-220 is the start of the reserved range, not the branch's old "contract version 1.3" decision.

5. READ spec/handoff/device-adaptive-audio/prompts/b-merge-main.md:19 and :34: "no line outside spec/handoff/ uses D-220–D-224 with the branch's meaning". Line 53 meets this. reports/MERGE-main.md:53 lists the line as a quotation of the range HQ-integration.md:64 reserved, which matches step 2.

6. READ spec/interface/acceptance/device-adaptive-audio.md:465-467: O1 is in the table headed "オーナーに決めてほしいこと（…どれも既定のまま…）", with "決定は D-225〜D-244". So the request on line 53 is still an open owner question, not one that O24 answered.

7. READ STATUS.md:1160-1162: O24 is recorded under "統括の判断（既定の案。オーナーに知らせる）", to be recorded there and in the final report. The mapping notes are at FINAL.md:3 and HANDOFF.md:3 inside spec/handoff/. The reviewer's suggested wording "(owner decision O24)" would therefore be inaccurate.

8. RAN `grep -nE "proposals/|変更提案" README.md spec/architecture/design.md spec/interface/CONTRACTS.md`: the only rule on a proposal's content is CONTRACTS.md:45 (files to change, reason, affected modules). Nothing requires a renumbering history in the proposal.

**Verifier (fixAdvice).** No fix is required. Do not change "D-220 以降" on line 53: it quotes HQ-integration.md:64 ("D-220 から"), and rewriting it to D-240 would make it false.

If a clarifying note is wanted, the smallest correct one is a single sentence appended to line 53 of spec/interface/proposals/2026-12-01-device-adaptive-audio.md, for example:
「その後 main が D-220〜D-224（Web Audio の出力、衝突音）を使ったので、この変更の決定は D-225〜D-244 にある（表の最初の 5 行は main の取り込みのときに D-240〜D-244 へ付け替えた）。」

Do not write "owner decision O24" as the reviewer suggests: STATUS.md:1160-1162 records O24 as the orchestrator's default judgement that the owner is informed of. Nothing else needs to change; acceptance :467 and CONTRACTS.md:629 are already correct.

### 指摘 docs-rules-7: binaural.hpp calls every constant a "tuning value" one sentence after saying two of them are not values Sonus chose; D-236 says they are not tuning values

- 重さ（指摘した側）: minor
- 場所: `dsp/include/snd/dsp/binaural.hpp`:28
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** Item 45 made the header say (lines 22-26) that kHeadRadiusM (0.0875 m) and kBinauralSoundSpeed (343 m/s) are "commonly used textbook figures ..., not values Sonus chose", and D-236 (CONTRACTS.md:649) says "Sonus が選んだ調整の値ではない". The header then keeps the older sentence at :28-29: "The other constants are Sonus-defined. All of them are tuning values (FINAL O10): change them only together with the analytic tests". Read literally, "All of them" covers the pinna rows (O18), the head-shadow numbers (O22), the radius and the speed of sound, i.e. it calls tuning values what D-236 says are not. Wording only; no value differs.

**Evidence.** `sed -n 22,29p dsp/include/snd/dsp/binaural.hpp` and `sed -n 649p spec/interface/CONTRACTS.md`. Object-code check that item 45 changed no value: dsp/src/binaural.cpp compiled with g++-13 -std=c++20 -O2 -g0 against the header of d065ea5 and of 249f7ea gives byte-identical objects (`cmp`), and the comment-stripped header is identical (md5).

**Reproduction.** cd /home/user/sonus-refute/wt/final && sed -n 22,29p dsp/include/snd/dsp/binaural.hpp

**Suggested fix.** Change :28 to "The other constants are Sonus-defined tuning values (FINAL O10). Change any constant only together with the analytic tests in dsp/test/binaural_test.cpp."

**Verifier (correctedClaim).** The quoted texts are accurate and item 45 changed comments only, but the header does not contradict D-236. What holds is narrower: the pronoun in "All of them are tuning values (FINAL O10)" at dsp/include/snd/dsp/binaural.hpp:28 is ambiguous, and under one of its two readings the word "tuning values" sits loosely next to D-236's "Sonus が選んだ調整の値ではない" for the head radius and the speed of sound. No statement is false under either reading, and no rule or brief item is broken.

- Reading 1 (nearest antecedent): "them" = "The other constants". The header then calls only the Sonus-defined constants tuning values, which agrees with D-236.
- Reading 2 (the historical intent): "them" = every constant. "Tuning values (FINAL O10)" then says what may be done with the values, while D-236 says where two of them come from: not tuning values that Sonus chose. The reviewer's title drops "Sonus chose" from D-236. The header itself says "not values Sonus chose", as does the acceptance report.

The part of the claim about the pinna rows and the head-shadow numbers is not new with this diff: the sentence has stood over the borrowed pinna values since 4d748f2, and the first review's verifier advised that wording.

**Verifier (evidence).** All paths are under /home/user/sonus-refute/wt/final (249f7ea); my files are under /home/user/sonus-refute/scratch/round3/verify-docs-rules/.

**Confirmed as quoted**
- `sed -n 22,29p dsp/include/snd/dsp/binaural.hpp`: lines 22-25 say the head radius and the speed of sound "are commonly used textbook figures ..., not values Sonus chose"; lines 27-29 say "The other constants are Sonus-defined. All of them are tuning values (FINAL O10): change them only together with the analytic tests in dsp/test/binaural_test.cpp."
- spec/interface/CONTRACTS.md:649 (D-236) and spec/interface/proposals/2026-12-01-device-adaptive-audio.md:33 say "Sonus が選んだ調整の値ではない". spec/interface/acceptance/device-adaptive-audio.md:89 says "Sonus が選んだ値ではない", the same as the header.
- `git diff d065ea5 249f7ea -- dsp/include/snd/dsp/binaural.hpp` is comments only (commits 1b99051 and 1ca4884).
- Reproduced independently: dsp/src/binaural.cpp compiled with `g++-13 -std=c++20 -O2 -g0` against the d065ea5 header and the 249f7ea header gives identical objects (`cmp` equal, sha256 85789cf8... for both; `-M` shows each build used its own header copy). `g++-13 -fpreprocessed -dD -E -P` of the two headers gives the same md5 (19b67fd8...).

**Why it is not a contradiction**
- The sentence two lines before "All of them" is "The other constants are Sonus-defined."; that is the nearest plural antecedent.
- History (`git show <c>:dsp/include/snd/dsp/binaural.hpp`): b9b12d1 had "the numbers are Sonus-defined ... They are tuning values (FINAL O10)". 4d748f2 (first fix round, O18) changed it to "The other constants are Sonus-defined. All of them are tuning values (FINAL O10)", so the sentence has covered borrowed pinna values since then.
- spec/handoff/device-adaptive-audio/reports/FINAL-refutation.md:1490 (first review, verifier advice) says of the pinna coefficients: "Say they are kept as Sonus's starting tuning values under FINAL O10".
- spec/handoff/device-adaptive-audio/FINAL.md:549 (O10) is about "Binaural constants (pinna table, head-shadow form) ... tuned later by listening". The O10 reference therefore names exactly the borrowed constants; "tuning value" there means a value open to later tuning, not a value Sonus originated.
- The brief's item 45 (prompts/b-fixer-FINAL-2.md:70) is about origin: "'The other constants are Sonus-defined' is not exact for ...". It asks for the same words about what was checked in four places; all four have them.
- The instruction "change them only together with the analytic tests" is true for every constant: dsp/test/binaural_test.cpp:236-246 (`Binaural.ConstantsAreTheModel`) pins `kHeadRadiusM == 0.0875` and `kBinauralSoundSpeed == 343.0` at :237-238 along with the others. Ran `build/dsp/test/dsp_test --filter Binaural.ConstantsAreTheModel`: 1 test run, 0 failed.

**Small inaccuracies in the finding**
- "one sentence after": two sentences stand between the "not values Sonus chose" sentence and "All of them".
- The suggested fix would attach "(FINAL O10)" only to "the other constants" and so detach it from the pinna table and head-shadow form, the constants O10 names. That would create a new mismatch with FINAL.md:549 and with the first review's advice.

**Not checked**
- I did not search FINAL-fixes-refutation.md or FINAL-round2-refutation.md beyond a grep for "tuning value" and "All of them" under spec/handoff (no hit in either report); STATUS.md records no decision on this sentence.

**Verifier (fixAdvice).** No fix is required: nothing is false, the tests pin every constant, and item 45's content is present in the header, D-236, the proposal and the acceptance report.

If the header is touched again, make the pronoun explicit and keep the O10 reference on all constants. Do not use the reviewer's wording, which moves "(FINAL O10)" off the pinna table and head-shadow form that O10 names. Replace binaural.hpp:27-29 from "The other constants are Sonus-defined. All of them are tuning values (FINAL O10): change them only together with ..." with:

"The other constants are Sonus-defined. Whatever their origin, all the constants here are starting values that may be tuned later (FINAL O10): change any of them only together with the analytic tests in dsp/test/binaural_test.cpp."

This is a comment-only change in dsp/ (not a frozen contract/ header); `git diff -- dsp` stays comments only and the object file stays identical. D-236 and the proposal need no change.
