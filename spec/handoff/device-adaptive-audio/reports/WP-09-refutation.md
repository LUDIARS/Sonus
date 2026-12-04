# WP-09: 反証の結果の原文

対象のコミット: 1836072（基準 979a121）。観点ごとに 1 人が差分を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語）。2026-12-03 10:50 UTC に始め、利用上限で 2 つの観点が落ちたので、12-04 にその部分だけをやり直した（返っていた format の観点の結果はそのまま使った）。3 つの観点とも返り、落ちたものと確かめられなかった指摘は 0。

整理したものは `../STATUS.md` 5 節「09（バンク形式 2.2）の反証の結果」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/wp09/`）にあって、ブランチには入れていない。

## 観点: format（形式のヘッダ、検査、敵対的なバンク、互換）

### 確かめて問題が無かったこと

No blocker or major defect found in the format headers, the checker, the core reader or compatibility. Everything below was run unless marked "by reading". Harnesses and outputs are under /home/user/sonus-refute/scratch/wp09/review-format/ (h/ sources, out/ binaries and logs).

(1) Removed lines. `git diff 979a121 1836072 -- contract/internal/include/snd/format | grep -E '^-[^-]'` prints 7 lines:
- bank_check.hpp `c.def = static_cast<std::uint64_t>(info->defaultValue);` (Checker::C()): 10 existing columns get different default bits under the new rule, all F32 with a non-zero default (CLIP.weight, PARM.maxValue, DUCK.attackMs, DUCK.releaseMs, SYNP.frequencyHz, SYNP.duty, SYNP.density, SYNP.lengthMs, MPLE.weight, MTMP.bpm). No I64 or negative default existed before. None of them is read through C() on the default path (the only F32 reads are in the granular loop, guarded by `col.p &&`). Differential run of the 979a121 and head checkers: 50 real banks give identical verdicts, and 51,017 lines from 3,000 re-signed mutations of each of 17 2.1 banks are byte-identical (md5 97145c46..., including 9,091 column-drop mutations of which 1,092 were accepted).
- The implementer's undefined-behaviour claim is real: the old line applied to OPRF.transitionMs (-1, the only negative default) under -fsanitize=float-cast-overflow reports `-1 is outside the range of representable values of type 'long unsigned int'` (h/ub_cast.cpp).
- bank_check.hpp `fourcc == bf::chunk::PTCH;` (OptionalChunk): only affects a chunk whose fourcc is OPRF.
- bank_format.hpp kFormatMinor, the ALIS `K(...)` line, the `COL(ALIS, kind ...)` line, the NameKind line: values 0..7 and all 220 existing column entries are unchanged.
- livelink_protocol.hpp kProtocolMinor belongs to WP-10.

(2) Generated tables of base and head compared programmatically (h/tables_dump.cpp): the only differences are kFormatMinor 1->2, known chunks 40->41, sizeof(CheckedBank) 9728->9968, appended chunk 40 OPRF and appended columns 220..232. No index moved. The buildtool appends `&t.oprf` last.

(3) Hostile OPRF. My own raw writer and oracle (h/oprf_attack.cpp): 48,341 cases, 0 failures; clean under ASan+UBSan (0 reports) and valgrind (11,337 cases, 0 errors). Covered: missing, duplicated and extra columns, element sizes, offset lies, row counts 0..65537 and lying counts up to 0xFFFFFFFF, masks and enums, floats (±0, subnormals, ±FLT_MAX, ±inf, 8 NaN patterns, each bound and its neighbours), truncation at every byte, two OPRF chunks, versions 0 / 2 / 0xFFFF, minors 0 / 1 / 2 / 3 / 0xFFFF, the dev overlay. Chunk, column and row are right in every case. Every §8.5 rule is enforced and nothing beyond the document is enforced for OPRF. The limit is checked before the scan: 4,194,304 unique rows are rejected in 304 ms against 294 ms for one CRC pass.

(4) and (v) Core reader (h/reader_feed.cpp: real ParseBank view, cells poked afterwards, snd::core::ForEachOutputProfileRow and profile::Resolve; clean under ASan and valgrind). No out-of-bounds read. A checked bank cannot contain non-finite or out-of-range floats. When such cells are forced in, the reader passes them on and the selection output has 0 non-finite or out-of-range values. Every negative or NaN transitionMs, including -FLT_MAX and negative subnormals, reads as -1 (not authored). A cell of -0.0 reads as an authored 0.

(5) Compatibility, with real 979a121 code. 2.2 banks with OPRF, NAME kind 8 and ALIS kind 8 pass the 979a121 header checker (same view hash for the 40 old chunks) and the 979a121 bank library ParseBank (built in scratch; OPRF not visible). Of 12,004 mutated 2.2 banks, the 221 verdict differences are all head = CORRUPT in chunk OPRF. 2.1 banks built by the 979a121 buildtool pass the head ParseBank with 0 OPRF rows. Sample project without a profile, head tool against 979a121 tool, in dev / release / strip / LNX_: every bank differs only at offset 6 (01->02, formatMinor) and 52..55 (headerChecksum); ids.json, sonus_ids.h and streams are identical. With a profile added, dependent banks differ only in projectBuildHash (32..39), contentHash (40..47), checksum (48..51), headerChecksum (52..55) and Dependency[0].buildHash (136..143). The 979a121 buildtool refuses a project that contains an outputProfile with a clear error (`missing or unknown "type" 'outputProfile'`); the project format allows additions without a version bump.

(6) bank-format.md against the header: 0 mismatches over 41 chunks and 233 columns. §6.1 values match snd/types.h (by reading). The limits in §6 and §8.5 match the checker constants. The §3 minor row and the §7 2.2 row are right.

Tester's open points. (iii) The `row = 0` mutant is equivalent: `row` is used only at output_profile_select.cpp:73 after bankSerial equality, rows are offered in ascending order and the selector keeps the first of equals (by reading). (iv) No window: UnregisterBank sets AwaitEpoch (bank_registry.cpp:596) before anything else, the reader skips AwaitEpoch, the only caller is the selection in UpdateOutputProfile, which runs right after ProcessBanks (sys_apply.cpp:1312-1313), candidates are copies without pointers into the bank, and memory is released only from AwaitEpoch after a block boundary (sys_apply.cpp:1133-1137). By reading, plus the AwaitEpoch slot in reader_feed. (i) and (ii) are in the findings.

In-tree tests, executed directly from the existing build (binaries newer than every relevant source): 23 binaries, all pass (contract_test 46, contract_indep11 5, contract_indep13 10, bank_test 31, bank_validate_edge 5, bank_indep_oprf 21, bank_overlay 4, bank_struct_fuzz 6, bank_fuzz 1, bank_roundtrip 3, bank_build_readback 8, bank_contract11 3, bank_indep_check11 4, core_output_profile_bank 7, indep_core_output_profile_bank 11, buildtool_output_profile 7, buildtool_indep_output_profile 21, buildtool_test 13, buildtool_self_check 2, buildtool_build_edge 19, integration_indep_output_profile_pipeline 1, integration_build_pipeline 6, integration_indep_format11 5). ASan+UBSan builds of bank_indep_oprf_test, core_output_profile_bank_test and indep_core_output_profile_bank_test pass with 0 reports.

Buildtool limits, run: latencyOffsetMs ±1000, stageAmount 0 and 1, transitionMs 0 and 10000 are accepted; the next values outside, 1e999, NaN and Infinity are rejected; a negative transitionMs is an error; an all-default column is elided and read back through the default (-1).

### 確かめていないこと

Dropped findings: 0 (5 reported, all minor).

Seen but not reported as findings because they predate this package or are inherent:
- §8.4 does not state that overlapping column arrays are rejected.
- Reserved fields of ChunkEntry / TableChunkHeader / ColumnEntry are not checked.
- A 2.1 bank that used the fourcc 'OPRF' for a private chunk would now be read as the known chunk (true of any chunk added under the §7 rules).
- `sends: "string"` and `values: null` are silently ignored for old kinds.

Not checked or not run:
- MSVC, Windows, MinGW, big-endian, 32-bit. My harnesses were built with gcc only; clang and TSan were not used.
- The whole ctest suite and the tool-included configuration: only the 23 binaries listed were run, directly rather than through ctest, so as not to write into the worktree's build directory.
- bank_struct_fuzz_test against the row-limit mutant (it needs the buildtool library rebuilt with the mutant).
- Open point (iv) end to end through the public API with SND_UNLOAD_STOP_AND_UNLOAD: settled by reading plus a unit harness, not by a system run.
- No automated test uses a real 2.1 reader. BankValidate.OutputProfilesSkippedAsAnUnknownChunk models it by renaming the fourcc; the real 979a121 checker and bank library were run by hand only, by the implementer and by me.
- Live edits of OPRF cells through the dev override layer and live link (WP-10), including whether out-of-range values written at run time are validated. I only confirmed that the selection sanitises what the reader hands it.
- The authoring tool: tool/src/document.cpp keeps its own kind list without outputProfile (the implementer's handoff to WP-11). I did not check what opening and saving a project with an outputProfile does.
- WP-07 code (matching with mask bits, `1u << kind` for unknown kinds, the output stage) was not reviewed, per the brief.
- FINAL.md lines 379 onwards were only grepped (D-233 / D-234, S6 / S7 / S11), not read in full.
- The 979a121 dev overlay (PrepareBank) on a 2.2 dev bank was not run; only CheckBank and ParseBank of 979a121 were.

To rebuild the base-header harnesses, the 979a121 worktree has to be recreated; I removed it as instructed (`git worktree list` shows it gone, wt/wp09 is still at 1836072 with a clean status). The compiled binaries out/check_cli_base, out/parse_base, out/tables_dump_base and base-build/buildtool/sonus-build remain in scratch.

### 指摘 format-1: No in-tree test pins that the 64-row limit runs before the O(n^2) id scan: a mutant with the limit moved after the loops passes every bank test

- 場所: `bank/test/indep_oprf_test.cpp:412`
- 指摘した側の重さ: minor
- 反証の判定: confirmed

**Claim.** The code is right (contract/internal/include/snd/format/bank_check.hpp:911-914 rejects rows > 64 before the duplicate scan at :917-925), but the property the brief names (WP-09 brief :65-66, "id unique within the chunk (O(n^2), n <= 64)") is checked by neither the implementer's nor the independent tests. Every >64-row case uses otherwise valid rows (indep_oprf_test.cpp:412-418 ValidRows(65/66/1000); corruption_cases.hpp:145 "OPRF 65 rows" expects kNoCell/kNoCell), so a checker that scans first and applies the limit last returns the same code, chunk, column and row. Such a regression turns a hostile bank into a load-time stall.

**Evidence.** Mutant: in a scratch copy of bank_check.hpp the `if (rows > kMaxOutputProfileRows)` block was moved from before `const Col id = ...` to just before the final `return SND_OK` of CheckOutputProfiles; sonus_bank sources and the bank tests were recompiled against it with the flags of build/compile_commands.json. Results: bank_indep_oprf_test `21 test(s) run, 0 failed`, bank_test `31 test(s) run, 0 failed`, bank_validate_edge_test `5 test(s) run, 0 failed`, bank_fuzz_test `1 test(s) run, 0 failed` (bank_struct_fuzz_test not linked, needs the buildtool; not run). My own harness against the same mutant: `timing: 65536 unique rows (524544 bytes): CORRUPT in 1128.43 ms (one CRC pass 4.58 ms)` versus head `CORRUPT in 4.60 ms (one CRC pass 4.57 ms)`; 262144 rows: mutant 19242.23 ms, head 18.62 ms. At head 4,194,304 unique rows are rejected in 304 ms (CRC pass 294 ms), so the shipped order is correct.

**Reproduction.** /home/user/sonus-refute/scratch/wp09/review-format/mut/inc/snd/format/bank_check.hpp (the mutant), mut/compile.sh (14 compiles), binaries mut/indep_oprf, mut/bank_test, mut/validate_edge, mut/fuzz; timing: `OPRF_TIMING_ROWS=65536 out/oprf_attack_mut` versus `OPRF_TIMING_ROWS=65536 out/oprf_attack` (source h/oprf_attack.cpp)

**Suggested fix.** Add one deterministic case to the checker tests: 65 rows where row 0 has kindMask 0 and rows 0 and 1 share an id must be reported as the row limit (chunk OPRF, kNoCol, kNoRow), not as a row violation. That kills the mutant without a timing assertion.

**Verifier (corrected claim).** Confirmed, with one wording fix. The code at head is correct. contract/internal/include/snd/format/bank_check.hpp:911-914 rejects more than 64 rows (kMaxOutputProfileRows = 64, :299) before the kindMask / duplicate-id scan at :917-925. No in-tree test pins that order. A mutant that moves the limit after the scan and the range loops passes every bank test that could see it.

The wording fix: not every >64-row case uses valid rows. Every >64-row case that reaches CheckOutputProfiles does:
- indep_oprf_test.cpp:412-418 uses ValidRows(65/66/1000) and asserts only the code and err.chunk.
- corruption_cases.hpp:145 uses OprfRows(b, 65), whose ids 1..65 are unique and whose kinds are non-zero, and expects kNoCell/kNoCell.
- indep_oprf_test.cpp:586-588 has 70 rows with kindMask 0 at row 3, but its chunk version is 2, so the chunk is ignored and never checked.
- indep_oprf_test.cpp:395 declares 0x40000000 rows, which the structural check rejects first.
- The core, integration and livelink tests use at most 64 rows.
- The buildtool 65-profile tests (output_profile_build_test.cpp:323) stop in the emitter and never reach the checker.

Neither the brief's test list (WP-09 brief, "Implementer tests") nor the tester's 36 mutations (report:194-232) include this order mutation. So the brief's own stated bound (brief :65-66, "id unique within the chunk (O(n²), n <= 64)") has no test. This is a test gap, not a code defect.

**Verifier (evidence).** I built my own mutant and did not reuse the reviewer's binaries. I copied bank_check.hpp to /home/user/sonus-refute/scratch/wp09/verify-format/inc/snd/format/ and moved the `if (rows > kMaxOutputProfileRows)` block from before `const Col id` to after the range loop. A diff against the worktree shows only that move.

/home/user/sonus-refute/scratch/wp09/verify-format/mkmut.py rewrites the compile lines from `ninja -t commands` to put -I<mutant> first and write into my scratch directory. It rebuilt the 6 sonus_bank sources and the bank tests and relinked them against the mutant library. The worktree's `git status` stayed clean.

Mutant test results (all from /home/user/sonus-refute/scratch/wp09/verify-format/bin):

| Binary | Tests run | Failed |
|---|---|---|
| bank_test | 31 | 0 |
| bank_indep_oprf_test | 21 | 0 |
| bank_validate_edge_test | 5 | 0 |
| bank_fuzz_test | 1 | 0 |
| bank_indep_check11_test | 4 | 0 |
| bank_struct_fuzz_test (the reviewer did not run it) | 6 | 0 |
| bank_build_readback_test | 8 | 0 |

My probe is /home/user/sonus-refute/scratch/wp09/verify-format/order_probe.cpp. It is linked once against the head libraries (bin/order_probe_head) and once against the mutant (bin/order_probe_mut), and calls both CheckBank and ParseBank from the library.

Case "65 rows, kindMask 0 in row 0, rows 0 and 1 share an id":
- head: `r=-12 chunk=4652504f col=ffffffff row=ffffffff msg='OPRF: 65 output profiles (limit 64)'`
- mutant: `col=00000001 row=00000000 msg='OPRF col 1 row 0: kindMask is 0'`

Case "65 rows, shared id only": the mutant reports `col=00000000 row=00000001 'profile id 00000001 also in row 0'`.

Case "65 valid rows" (the shape the in-tree tests use): head and mutant give the identical result `ffffffff/ffffffff 'limit 64'`. This is why the suite cannot see the mutant.

Timing (Debug build, unique valid rows):

| Rows | Bank size | Head CheckBank | Mutant CheckBank | Mutant ParseBank |
|---|---|---|---|---|
| 65 | 896 B | 0.03 ms | 0.06 ms | |
| 4096 | | 0.07 ms | 73 ms | |
| 65536 | 524544 B | 1.13 ms | 16989 ms | 17452 ms |
| 262144 | | 2.29 ms | 264736 ms | |

Time grows about 16² for 16× the rows, so the mutant is quadratic. My absolute numbers are larger than the reviewer's (1128 ms and 19242 ms), most likely because my probe is unoptimised Debug. The qualitative claim holds.

The code line numbers check out: :906 is the function start, :911-914 the limit, :915-916 the column setup, :917-925 the kindMask and duplicate scan.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Leave bank_check.hpp as it is. Add one deterministic corruption case to bank/test/corruption_cases.hpp, which the runtime and the buildtool self-check share, next to "OPRF 65 rows" at :145:

`at("OPRF 65 rows, row 0 kindMask 0 and a duplicate id", [](B& b) { OprfRows(b, 65); b.SetU32(ch::OPRF, c::OPRF_kindMask, 0, 0); b.SetU32(ch::OPRF, c::OPRF_id, 1, 1); }, kNoCell, kNoCell);`

At head this case yields (OPRF, kNoCol, kNoRow). Both "limit after the scan" variants instead yield (kindMask, row 0) or (id, row 1), so the case kills them without a timing assertion. I verified this with bin/order_probe_head and bin/order_probe_mut, which use the same rows through the fixture writer. Optionally, add the same assertion of chunk, column and row to IndepOprf.RowCounts0And64PassAnd65IsCorrupt in bank/test/indep_oprf_test.cpp.

### 指摘 format-2: The OPRF table of bank-format.md is tied to the header by no test; the brief's statement that BuildPipeline.* compares the document's tables with the headers is not true

- 場所: `tests/integration/build_pipeline_test.cpp:328`
- 指摘した側の重さ: minor
- 反証の判定: confirmed

**Claim.** The brief's definition of done (WP-09 brief :202) says "`BuildPipeline.*` integration tests pass (they compare bank-format.md tables with the headers)". The only test that opens bank-format.md is BuildPipeline.BankFormatEffectTableMatchesDsp (:328), and it reads only the §6.4 effect ids. The chunk table and the 33 column tables, including the new OPRF table, can drift from SND_BANK_CHUNKS / SND_BANK_COLUMNS without any test failing. contract/test/format_test.cpp:153-190 and IndepOprf.FormatDeclaresTheDocumentedChunkAndColumns pin the header against literals copied into the tests, not against the document. Today the document and the header do agree.

**Evidence.** Copy of spec/interface/bank-format.md with three OPRF cells broken (chunk row `OPRF | Table | 0` -> `OPRX | Blob | kChunkStrippable`; `| 9 | stageAmount | F32 | 任意 | 1 |` -> `| 9 | stageAmountX | U64 | 必須 | 7 |`; transitionMs id 10 -> 12 and default -1 -> 0). tests/integration/build_pipeline_test.cpp recompiled with the build's own flags and `-DSND_SPEC_DIR` pointing at the copy, linked with the build's objects: `[       OK ] BuildPipeline.BankFormatEffectTableMatchesDsp` ... `[==========] 6 test(s) run, 0 failed`. My parser of the document's tables reports exactly these three on the copy (`CHUNK MISMATCH 40`, `COLUMN MISMATCH OPRF` x2) and, on the real document at head, 0 mismatches over 41 chunks and 233 columns in 33 tables (id, name, type, required, default).

**Reproduction.** /home/user/sonus-refute/scratch/wp09/review-format/spec-broken/interface/bank-format.md, out/bp_compile.sh, out/build_pipeline_broken (run it: 6/6 pass); `python3 h/doc_vs_header.py <bank-format.md> out/tables_head.txt` (tables dump from h/tables_dump.cpp)

**Suggested fix.** Either add a test that parses the §6 chunk table and the `#### \`XXXX\`` column tables and compares them with kChunks / kColumns (h/doc_vs_header.py shows the parsing is about 80 lines and passes today), or correct the claim in the brief and the report so nobody relies on a guard that does not exist.

**Verifier (corrected claim).** Every factual statement holds. No test ties the bank-format.md chunk table or any of its 33 column tables (the new OPRF table included) to SND_BANK_CHUNKS / SND_BANK_COLUMNS. The brief's definition-of-done remark (WP-09 brief :202, "they compare bank-format.md tables with the headers") is wrong.

- The only code that opens bank-format.md is BuildPipeline.BankFormatEffectTableMatchesDsp (tests/integration/build_pipeline_test.cpp:328-348).
- That test compares the §6.4 effect rows with dsp's effect table (snd/dsp/effects.hpp, dsp::GetEffectInfo). It compares nothing with bank_format.hpp or bank_check.hpp.
- Today the document and the header agree.

Two additions to the reviewer's account:
1. The gap is not new in this package. It applies to all 41 chunk rows and 33 column tables, and WP-09's code introduces nothing broken. The brief (:166-168) told the implementer not to edit build_pipeline_test.cpp unless a pin in it failed.
2. The implementer's report does not repeat the claim. Its only statement is report :27 "build_pipeline_test.cpp untouched (no pin failed)", which is true. Only the brief needs correcting, not the report.

**Verifier (evidence).** All of this was run under /home/user/sonus-refute/scratch/wp09/verify-format/. I did not reuse the reviewer's binary.

1. **Which tests read the document.** Grep over the worktree (excluding build/):
   - The `.md"` literal appears in code only at tests/integration/build_pipeline_test.cpp:329.
   - SND_SPEC_DIR is defined only for integration_build_pipeline_test (tests/integration/CMakeLists.txt:13).
   - The BuildPipeline suite has 6 tests (:58, :125, :199, :270, :328, :360). Only :328 reads the document. It does `md.find("| \`name\` | \`0x%08X\` |")` for each dsp EffectKind and checks the paramCount cell.

2. **What the existing format tests pin.** contract/test/format_test.cpp:153 (BankFormat.Format22OutputProfiles) and bank/test/indep_oprf_test.cpp:229 (IndepOprf.FormatDeclaresTheDocumentedChunkAndColumns) compare kChunks / kColumns with literal arrays in the test source, not with the document.

3. **Broken copy of the document.** I made my own copy, spec-mine/interface/bank-format.md, and broke these cells:
   - chunk row `OPRF | Table | 0` became `OPRX | Blob | kChunkStrippable`
   - `| 1 | kindMask | U32 | 必須 | — |` became `| 1 | kindMaskZ | F64 | 任意 | 3 |`
   - `| 10 | transitionMs | F32 | 任意 | -1 |` became `| 14 | transitionMs | U8 | 任意 | 99 |`
   - §7 "13 列" became "7 列"
   - §8 "64 行まで" became "5 行まで"

   I compiled build_pipeline_test.cpp with the exact flags from `ninja -t commands` and `-DSND_SPEC_DIR="<scratch>/spec-mine"`, and linked it with the build's libraries. Running ./bp_mine gave `[==========] 6 test(s) run, 0 failed`.

4. **Positive control.** In the same copy I changed the echo id 0x3D8A2D0F to 0x3D8A2D0E. `./bp_mine --filter BankFormat` then failed with `build_pipeline_test.cpp:338: FAILED ... lacks | \`snd.fx.echo\` | \`0x3D8A2D0F\` |` and `found == kinds (14 vs 15)`. So the binary does read the copy, and only the effect rows are guarded. The unmodified build/tests/integration/integration_build_pipeline_test also passes 6/6.

5. **Document against header today.** I wrote my own dumper (dump_tables.cpp, which prints kChunks / kColumns) and parser (cmp_doc.py). On the real document: `chunks doc 41 hdr 41 ; tables doc 33 hdr 33 ; doc columns 233 ; mismatches 0`. On the broken copy it reports exactly 3 mismatches: CHUNK 40 OPRX/Blob/2, plus 2 OPRF column mismatches.

6. **Context from the house documents.**
   - bank-format.md:4-5 says the header is authoritative and the §6 column tables were generated mechanically from SND_BANK_COLUMNS. Any discrepancy is a contract defect to be reported. The repository has no automated check of this.
   - CONTRACTS.md D-53 ("同期テストは削除") concerns the old copy shared by the bank validator and the buildtool self-check (acceptance stage1.md A1-13). It is not a doc-to-header test, so it does not explain the gap.
   - STATUS.md §5 does not correct the brief line.
   - The worktree is a shallow clone. No visible commit of tests/integration ever used kColumns.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Smallest correct fix: change the parenthetical in the WP-09 brief at :202. It should say that BuildPipeline checks only the §6.4 standard-effect ids and parameter counts against dsp, and nothing in the chunk or column tables. With that, nobody counts on a check that does not exist. The package's code and its report need no change.

Optional follow-up, if the project wants the promise in bank-format.md:4-5 enforced:
- Add a new test that parses the §6 chunk table and the "#### `XXXX`" tables and compares id, name, type, 必須/任意 and default with kChunks / kColumns. Parse "none (0xFFFFFFFF)" defaults by the hex value. The parser is about 50 lines and passes on head today (0 mismatches).
- Put it in a new file with its own SND_SPEC_DIR define, for example contract/test/bank_format_doc_test.cpp, or a new integration test. Do not put it in build_pipeline_test.cpp: the brief (:166-168) limits edits there to a failing pin, and that file's string define does not fit Praesidium.
- This covers all 41 chunk rows and 33 tables, not only OPRF. It is a separate improvement, not a WP-09 defect.

### 指摘 format-3: Open point (i) settled: null = omitted is the buildtool's convention for every kind since 979a121; project-format.md never states it, so the document is the side to fix

- 場所: `spec/interface/project-format.md:127`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed

**Claim.** project-format.md:127 lists "数値が範囲の外、数でない、有限でない" as errors of outputProfile, yet `null` for latencyOffsetMs / stageAmount / transitionMs / priority / spatial / latency / stage / snapshot / transports / speakerLayouts builds and reads as omitted. This is not new behaviour of the package: Project::Num, U64, Bool, Str and Enum (buildtool/src/project.cpp:512, 524, 535, 546, 557) and the reference readers (build.cpp:727, 1223, 1256, 1420, 1488 ...) treat null as absent for all kinds, identically at 979a121. The word null does not occur anywhere in project-format.md. The outputProfile reader (output_profile_emit.cpp:35, 69, 87, 110, 124) follows the convention and is stricter where it matters: the required deviceKinds with null is an error. So the code is consistent and the document is incomplete; the error list is accurate for every other non-number.

**Evidence.** Ran head and 979a121 buildtools on copies of the sample project (h/null_cases.py, out/null_cases.txt). outputProfile at head: each optional member = null -> rc 0 and the default in the bank (e.g. transitionMs null -> cell -1, stageAmount null -> 1, spatial null -> 0, transports null -> mask 0); `deviceKinds: null` -> `error: outputProfile needs "deviceKinds"`; `name: null` and `aliases: null` -> error; string / boolean / array / object in a number member -> `must be a finite number`; `priority` 1.5, -1, "0", 4294967296, 0.0, 1e3 -> error; a duplicate key next to an explicit null -> `error: duplicate member "stageAmount"` (§1 rule). Pre-existing kinds, same result in both tools: `attackMs: null`, `volumeDb: null`, `master: null`, `sends[0].levelDb: null`, `steal: null` -> rc 0; even the documented-required numbers `amountDb: null` (ducking) and `maxVoices: null` (voiceLimitGroup) -> rc 0; `attackMs: "10"` -> `must be a number`. Arrays are not uniform in old kinds either: `effects: null`, `dependsOn: null`, `aliases: null` -> error, `sends: null`, `values: null` -> accepted. No in-tree test asserts either reading of null for outputProfile.

**Reproduction.** python3 /home/user/sonus-refute/scratch/wp09/review-format/h/null_cases.py (writes projects under proj/n_*, outputs under out/n_*; the 979a121 tool is base-build/buildtool/sonus-build); recorded output out/null_cases.txt

**Suggested fix.** Keep the code. Add one sentence to project-format.md §1 ("an optional member written as null is read as if it were absent; a required member written as null is an error"), and add a test that pins it for outputProfile (null number -> default cell, deviceKinds null -> error). The acceptance of null for required numbers of old kinds (ducking.amountDb, voiceLimitGroup.maxVoices) predates this package and belongs in a separate task.

**Verifier (corrected claim).** Narrower claim that holds: for the outputProfile kind, writing JSON null for any optional member (latencyOffsetMs, stageAmount, transitionMs, priority, spatial, latency, stage, snapshot, transports, speakerLayouts, bank, notes) produces exactly the same bank as leaving the member out. Writing null for the required deviceKinds gives the same error as leaving it out. This matches what the shared reader helpers Project::Num, U64, Bool, Str and Enum (project.cpp:512/524/535/546/557) have done since 979a121. project-format.md never mentions null, and its error bullet at line 127 ("数でない", "not a number") is the only text that contradicts the code. So the document is the side to fix, at severity minor.

Two parts of the finding are too broad:
- (a) Null is not read as omitted for every member of every kind.
  - Optional arrays treat null as an error, while leaving them out is fine: `effects`, `dependsOn`, `scope`, and the common member `aliases`, which applies to outputProfile too.
  - Old kinds check that a required member is present with `Find(..) == nullptr` (build.cpp:1507 and 2113). So null for ducking.amountDb or voiceLimitGroup.maxVoices passes and writes 0, while leaving the member out is an error.
- (b) The proposed sentence for §1 ("an optional member written as null is read as if it were absent; a required member written as null is an error") would be false for all of the above. That includes outputProfile's own `aliases`. So it cannot go into §1 as a rule for every kind.

**Verifier (evidence).** I ran everything myself. I used the in-tree sample project (JSON identical to buildtool/test/data/sample) with the generated audio inputs. Tools: the head buildtool at wt/wp09/build/buildtool/sonus-build, and my own 979a121 buildtool, built from a fresh worktree in scratch/wp09/verify-format/null-i/base-build (worktree removed afterwards). The scripts are h/nullcmp.py and h/dupnull.py, with output in out/nullcmp.txt and out/dupnull.txt, all under /home/user/sonus-refute/scratch/wp09/verify-format/null-i/. For each member, the script builds the project three ways: member = null, member removed, and member given a wrong type. It then compares the written banks byte for byte.

outputProfile on head:
- For each of latencyOffsetMs, stageAmount, transitionMs, priority, spatial, latency, stage, snapshot, transports, speakerLayouts, bank and notes: null gives rc=0, and "null-vs-absent banks identical: True".
- `deviceKinds`: null and removed both give `error: outputProfile needs "deviceKinds" (a non-empty array of names)`.
- `name: null` gives `"name" must be a string`.
- `aliases`: null gives `error: "aliases" must be an array of strings`, while removing it gives rc=0. This is an optional member whose null is not the same as leaving it out.
- A string in a number member gives `must be a finite number`. The reason is that AsDouble returns false for any non-Number type (json.cpp:378-385), so every type other than null is rejected.
- A duplicate key next to an explicit null gives `duplicate member "stageAmount"`, in either order and also for null twice.
- null inside the arrays (`deviceKinds [null]`, `["hdmi",null]`, `transports [null]`, `speakerLayouts [null]`) gives `unknown ... name (non-string)`.

Old kinds, with the same results on head and 979a121:
- null gives a bank byte-identical to leaving the member out for attackMs, steal, volumeDb, sends[0].levelDb, category.ignorePause, parameter.max and snapshot.values.
- amountDb null gives rc=0, but removing it gives `ducking needs "source", "target" and "amountDb"`. Likewise maxVoices null gives rc=0, but removing it gives `a voice limit group needs "maxVoices"`. The cause is the presence checks at build.cpp:1507 and 2113, which test `Find(..) == nullptr` and not IsNull.
- effects, aliases, dependsOn and scope: null is an error, but removing the member is rc=0 (or, for dependsOn, a different, downstream error).

Source:
- `git show 979a121:buildtool/src/project.cpp` has the same `v == nullptr || v->IsNull()` early return in Num, U64, Bool, Str and Enum (base lines 508/520/531/542/553), so the helpers are unchanged by this package.
- `grep -i null spec/interface/project-format.md` finds nothing.
- The brief (WP-09 brief, the error list at line 124) asks only for "number out of range or not finite". It does not ask for "not a number", so 数でない is the implementer's own addition. STATUS.md:280 leaves the decision to this review.
- No test in the tree pins null handling of a member. The only null literals in buildtool/test are JSON parser tests (buildtool_test.cpp:123, json_wav_edge_test.cpp:273 and 338).

The reviewer's line references (output_profile_emit.cpp:35/69/87/110/124; build.cpp:727/1223/1256/1420/1488) are correct.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Keep the code. Write the rule in the outputProfile section of project-format.md (around line 124-127), not in §1:
- Change the error bullet so it says that null in an optional member (transports, speakerLayouts, snapshot, spatial, latency, latencyOffsetMs, stage, stageAmount, transitionMs, priority) is the same as not writing it, and that null in deviceKinds is an error, as if it were missing. For example: 「数値が範囲の外、数でない（`null` は書かないのと同じ）、有限でない」.
- Add a sentence saying that null for `deviceKinds` is the same as missing.

Add one buildtool test that pins this. It should check two things:
- A profile with latencyOffsetMs/stageAmount/transitionMs/priority = null gives the same OPRF row as the same profile without them (transitionMs -1, stageAmount 1).
- `deviceKinds: null` gives the "needs deviceKinds" error.

Do not add the proposed general sentence to §1 ("optional null = absent, required null = error"). The pre-existing code contradicts it for aliases, effects, dependsOn and scope (null is an error) and for ducking.amountDb and voiceLimitGroup.maxVoices (null is accepted and writes 0). Make the old kinds consistent in a separate task, outside WP-09; the change there is `IsNull` in the presence checks at build.cpp:1507 and 2113, and the array readers. Only after that can a §1 rule be written.

Housekeeping note for the main session: the shared scratch directory scratch/wp09/verify-format already held another agent's files. I reran cmake there once with the same options, which overwrote its base-configure.log; I did nothing else to its files. My files are in verify-format/null-i/ plus h/dump_oprf.cpp and out/dump_oprf.

### 指摘 format-4: Open point (ii) settled: the NAME alias row of a renamed profile carries the current id, as for every other kind; neither the document nor a test pins it

- 場所: `buildtool/test/indep_output_profile_test.cpp:720`
- 指摘した側の重さ: minor
- 反証の判定: confirmed

**Claim.** For a renamed output profile the buildtool writes NAME rows (current id, old name, kind 6) and ALIS rows (old id -> current id, kind 8). That is the same rule as for snapshots, events, buses (build.cpp:2277 `AddName(t, o.id, a.text, bf::NameKind::Alias)`), and it is what the runtime needs: BankView::Name(id) returns the first row of `id` whose kind is not Alias (bank/src/bank_view.cpp:78), which only makes sense if alias rows carry the current id. project-format.md §5 (:22, :343) does not say which id the row carries, and the independent test accepts both (`id == H("NewName") || id == H("OldName")`), so a change to the old id would pass.

**Evidence.** Built a project with profile HeadphonesBT (aliases Headphones, Cans) and snapshot PauseMix (alias Pause) and dumped the bank: `NAME[6] id=5bc39ec8 kind=8`, `NAME[8] id=5bc39ec8 kind=6`, `NAME[9] id=5bc39ec8 kind=6`, `NAME[10] id=c4a04169 kind=6`, `ALIS[0] old=1d23bcc2 id=5bc39ec8 kind=8`, `ALIS[1] old=44f9bf2d id=c4a04169 kind=4`, `ALIS[2] old=89a2ef46 id=5bc39ec8 kind=8` (hashes: HeadphonesBT 5bc39ec8, Headphones 89a2ef46, Cans 1d23bcc2, PauseMix c4a04169, Pause 44f9bf2d). Release and --strip-strings builds keep the ALIS rows; sonus_ids.h has `id_Headphones = 0x5BC39EC8u;  // alias "Headphones" -> "HeadphonesBT"`. These banks pass the 979a121 checker and bank library too. The runtime resolves ALIS only for events (core/src/core_util.cpp:59), so a manual selection by an old profile id is not resolved at run time; that is the same as for snapshots and is covered by the generated header constant pointing at the current id.

**Reproduction.** /home/user/sonus-refute/scratch/wp09/review-format/proj/alias built with the head sonus-build into out/alias_dev, out/alias_release, out/alias_strip; `out/dump_oprf out/alias_dev/Common.sndb` (source h/dump_oprf.cpp)

**Suggested fix.** Add to project-format.md §5: the NAME row of an alias carries the current id (kind = Alias). Tighten indep_output_profile_test.cpp:720 to `id == H("NewName")`.

**Verifier (corrected claim).** Confirmed, with three corrections to how the finding argues it.

What holds: for a renamed output profile the buildtool writes NAME rows (current id, old name, kind 6) and ALIS rows (old id -> current id, kind 8). This is the same unchanged loop as for every other kind: WP-09 (4e3a6b8) only added `Kind::OutputProfile` to the `here` list and the NameKind switch at build.cpp:2272-2273 and :2283; line 2277 is from cdbbf7c9. project-format.md §5 (:22, :343), bank-format.md:527 and design.md 10.1 do not say which id the NAME alias row carries. No test pins it for output profiles.

Corrections:
1. "It is what the runtime needs" goes too far. Nothing in core, livelink, tool or api reads the id of a NAME alias row. BankView::Name has no caller outside tests, and tool/src/live_sync.cpp:489/513/643 and doc_build.cpp:1021 treat NAME as a whole chunk. The Alias filter at bank_view.cpp:78 would also mean something with old-id rows: Name(oldId) would return null. The current id is right because it is the established convention, not because something functionally depends on it. The stronger evidence for that convention:
   - the brief, WP-09-bank-buildtool-profiles.md:120: "names / GUIDs / aliases with NameKind::OutputProfile ... like the other kinds";
   - the pre-task bank fixture, bank/test/fixture_bank.cpp:107-109 (414099f): the alias row 'SE/OldExplosion' carries HashId("SE/Explosion");
   - the comment at bank_view.hpp:233: "first non-alias name of `id`".
2. "Neither a test pins it" is true only for output profiles. For the older kinds the independent test IndepOutputProfileBuild.ProjectWithoutProfilesMatchesThe979a121Build pins it indirectly: it compares the output byte for byte with a 979a121 build.
3. The point is already recorded as a planned 09 fix in STATUS.md:281, so the finding repeats a known open item.

**Verifier (evidence).** All of this was run under /home/user/sonus-refute/scratch/wp09/verify-format/.

(1) Dumps. I copied the reviewer's alias project to proj_alias/ and built it with the head binary /home/user/sonus-refute/wt/wp09/build/buildtool/sonus-build in dev, --release, and --release --strip-strings modes. My own dump_names.cpp prints the NAME strings and checks each id against an FNV-1a hash of its string. It is linked against the head build's libsonus_bank.a and the other prebuilt libraries. `./dump_names out/dev/Common.sndb` gives:
- `NAME[6] id=5bc39ec8 kind=8 str='HeadphonesBT' (id == hash of string)`
- `NAME[8] id=5bc39ec8 kind=6 str='Headphones' fnv=89a2ef46`
- `NAME[9] id=5bc39ec8 kind=6 str='Cans'`
- `NAME[10] id=c4a04169 kind=6 str='Pause'`
- `ALIS[0] old=1d23bcc2 id=5bc39ec8 kind=8`, `ALIS[1] old=44f9bf2d id=c4a04169 kind=4`, `ALIS[2] old=89a2ef46 id=5bc39ec8 kind=8`
- `Name(Headphones)=(null) ResolveAlias=5bc39ec8`

The release bank is identical. The stripped bank has NAME=0 and ALIS=1 with the same three rows. Level1 shows the same rule for an event (`id=a6c87191 [SE/Explosion] str='SE/Boom'`) and an asset (`id=3d2135ba str='wav/ambience_old'`). All hashes were recomputed with python and match the reviewer's.

sonus_ids.h:47 is `id_Headphones = 0x5BC39EC8u;  // alias "Headphones" -> "HeadphonesBT"`. ids.json lists the alias entry with its old id 0x89A2EF46 and aliasOf.

(2) 979a121 compatibility. I extracted 979a121 with `git archive` into base/, built only libsonus_bank and its dependencies (-j2, Opus off), and linked dump_names_base.cpp against them. ParseBank=0 for out/dev/Common.sndb and out/strip/Common.sndb, with the same NAME, ALIS and ResolveAlias results.

(3) Mutation on the head tree (`git archive 1836072` into mut/, own build in mut-build/), three test binaries: buildtool_indep_output_profile_test, buildtool_output_profile_test and bank_build_readback_test.
- Mutation A: build.cpp:2277 changed to `AddName(t, HashId(a.text), ...)` for all kinds. Only IndepOutputProfileBuild.ProjectWithoutProfilesMatchesThe979a121Build fails ("Dep.sndb / Main.sndb / ids.json differs from the 979a121 build"). BuildReadback.AliasRows passes and only notes "alias row: id 91622aa0 (the old id)".
- Mutation B: the same change limited to `o.kind == Kind::OutputProfile`. All three binaries pass: 21/21, 7/7 and 8/8, including RenamedProfileKeepsItsOldNameAsAlias (indep_output_profile_test.cpp:720 accepts both ids) and OutputProfileBuild.AliasesAndUnknownMembers (output_profile_build_test.cpp:393-394 checks only the OPRF id and ResolveAlias).

A grep shows that the only tests that write profile aliases are output_profile_build_test.cpp:385 and indep_output_profile_test.cpp:705. The generic NAME walks (bank/test/spec_walk.hpp:499, fuzz_test.cpp:42) only add up values and assert nothing about ids. The checker does not check NAME ids either (bank_check.hpp:883 checks only the string offset).

(4) Runtime. ResolveAlias has exactly one caller, core/src/core_util.cpp:59 (ResolveEvent). Snapshot ids (bank_registry.cpp:469) and OPRF ids (output_profile_bank.cpp:42) are read without alias resolution. That matches the finding: a manual selection by an old profile id is not resolved, the same as for snapshots. FINAL.md and the brief demand no runtime alias resolution for profiles.

**Verifier (severity).** minor

**Verifier (fixAdvice).** The build output is correct; leave the code as it is. The gap is in the documents and the tests, and the fix is three edits:

1. One sentence in project-format.md §5:343, e.g. "NAME の別名の行は現在の ID を持ち（文字列は旧名、kind = Alias）、旧 ID は ALIS にだけ現れる".
2. The same note in the NAME kind column of bank-format.md:527 ("aliases use kind Alias and the current id"). bank-format.md is the byte-level specification, so the rule belongs there too.
3. Tighten indep_output_profile_test.cpp:720 to `id == H("NewName") && kind == 6u`. Alternatively, add the same check to OutputProfileBuild.AliasesAndUnknownMembers (output_profile_build_test.cpp:394).

With item 3, the profile-only mutation B is killed. STATUS.md:281 already lists this as part of the 09 fixes.

### 指摘 format-5: bank/include/snd/bank/validate.hpp still documents the 2.1 rules: OPRF missing from the optional-chunk list and from the list of checks

- 場所: `bank/include/snd/bank/validate.hpp:30`
- 指摘した側の重さ: minor
- 反証の判定: confirmed

**Claim.** The header that states ParseBank's contract says "a known chunk with an unknown ChunkEntry.version is ignored when it is optional (STRS, NAME, GUID, PTCH) and rejected otherwise" (:29-31) and its check list item 5 (:19-27) ends with "PHYS ranges, DSPN size". After this package OPRF is a fifth optional chunk (bank_check.hpp OptionalChunk) and ParseBank enforces the OPRF rules of bank-format.md §8.5. The package changed no file under bank/include or bank/src, so the comment was left behind.

**Evidence.** `git diff 979a121 1836072 --stat -- bank/include bank/src` prints nothing. Behaviour, run: an OPRF chunk with version 2 and invalid rows is ignored by CheckBank and ParseBank (my harness, versions 0 / 2 / 0xFFFF, and IndepOprf.UnknownChunkVersionIsIgnoredEvenWithInvalidRows passes), and the OPRF rules are enforced (48,341 generated cases, 0 disagreements with an oracle written from §5 / §6 / §8).

**Reproduction.** none (by reading); behaviour from /home/user/sonus-refute/scratch/wp09/review-format/out/oprf_attack 20000 20000 1

**Suggested fix.** Update the comment: optional chunks (STRS, NAME, GUID, PTCH, OPRF) and add the OPRF rules (at most 64 rows, kindMask non-zero, unique ids, three float ranges) to item 5.

**Verifier (corrected claim).** Confirmed as stated, with one refinement. bank/include/snd/bank/validate.hpp:29-31 lists the optional chunks as "(STRS, NAME, GUID, PTCH)". That was accurate at 979a121 and became wrong with this package: commit 25c596f added OPRF to bf::check::OptionalChunk (bank_check.hpp:293-296), and ParseBank delegates to that checker. Check-list item 5 (:19-26) leaves out the OPRF rules. The refinement is that item 5 was already incomplete before the package, because it also leaves out the 2.0 ALIS rules (CheckAliases, bank_check.hpp:884-896, present at 979a121:868). So the list was never exhaustive, and saying it "still documents the 2.1 rules" overstates how accurate it was. The package's real regression is the closed list on line 31. The missing OPRF entry in item 5 is the same kind of gap as the missing ALIS entry. The brief did not list this file among WP-09's owned files, and no package in FINAL.md §2 owns it, so editing it would not break the ownership rule. Behaviour is correct, and the normative document bank-format.md §8.5 (lines 805-808) already lists the ALIS and OPRF rules. Only the header comment is stale.

**Verifier (evidence).** I read the code (worktree at 1836072):
- validate.hpp:19-26: item 5 ends with "PHYS ranges, DSPN size." and mentions neither ALIS nor OPRF.
- validate.hpp:29-31: "a known chunk with an unknown ChunkEntry.version is ignored when it is optional (STRS, NAME, GUID, PTCH)".
- bank_check.hpp:293-296: `OptionalChunk` returns true for STRS, NAME, GUID, PTCH and OPRF.
- bank_check.hpp:449-450: an optional chunk whose `e.version != 1` is skipped with `continue`.
- bank_check.hpp:903-937: `CheckOutputProfiles` enforces at most 64 rows, a non-zero kindMask, unique ids, and finite values inside the three ranges.
- bank/src/validate.cpp:43-46: ParseBank calls `bf::check::CheckBank`.
- At 979a121, `OptionalChunk` returned only STRS, NAME, GUID and PTCH (`git show 979a121:contract/internal/include/snd/format/bank_check.hpp`), so line 31 was correct before the package.
- The ALIS check already existed at base (979a121 bank_check.hpp:868) and was not in item 5 then either.
- `git diff 979a121 1836072 --stat -- bank/include bank/src` prints nothing. `git log -- bank/include/snd/bank/validate.hpp` shows only 414099f.
- grep finds no other place in the tree that lists the optional chunks.

Commands I ran:
- `/home/user/sonus-refute/scratch/wp09/review-format/out/oprf_attack 20000 20000 1` ended with "TOTAL 48341 cases, 0 failures". Its version cases at h/oprf_attack.cpp:663-674 build OPRF chunks with versions 0, 2 and 0xFFFF holding invalid rows or rowCount 0xFFFFFFFF and expect SND_OK from both CheckBank and ParseBank.
- `build/bank/test/bank_indep_oprf_test --filter UnknownChunkVersion` printed "[ OK ] IndepOprf.UnknownChunkVersionIsIgnoredEvenWithInvalidRows".

The code therefore treats OPRF as optional and enforces the §8.5 OPRF rules, while the header comment describes neither.

**Verifier (severity).** minor

**Verifier (fixAdvice).** This is a comment-only change to bank/include/snd/bank/validate.hpp. No package owns the file, so it can go in WP-09's fix commit; WP-12's docs pass would also work.
1. Line 31: change "(STRS, NAME, GUID, PTCH)" to "(STRS, NAME, GUID, PTCH, OPRF; bf::check::OptionalChunk)". Pointing at the function keeps the next minor version from leaving the list behind again.
2. Item 5: add the same rules that bank-format.md §8.5 states. ALIS: oldId strictly increasing, ids non-zero, oldId != id. OPRF (2.2): at most 64 rows, kindMask non-zero, ids unique within the chunk, latencyOffsetMs in [-1000, 1000], stageAmount in [0, 1] and transitionMs <= 10000, all finite. Enum values and unknown mask bits are not rejected.
The ALIS entry fixes the gap that existed before this package in the same edit. No code or test change is needed.

## 観点: core（core の読み手、バンクをまたぐ優先、オーディオのスレッド、テストの質）

### 確かめて問題が無かったこと

All my harnesses, scripts and logs are under /home/user/sonus-refute/scratch/wp09/review-core/. The worktree was not modified, and the mutated copy is mut/; its header was restored and diffs clean against the worktree.

(1) RT rules and thread ownership
- TSan stress (stress.cpp, stress-tsan.log): an owner thread ran 30000 rounds with an audio thread pumping the null device and a third thread reading snd_get_output_profile_state. Totals: 1767 loads, 1766 unloads, 11352 device reports, 1903 manual selects, 122406 audio pumps, 1288731 concurrent state reads. Every published id was defined by some bank (0 bad ids), the final state was the built-in, and there were 0 ThreadSanitizer reports.
- ASan+UBSan stress: 1161 loads, 1161 unloads, 20571 pumps, 355793 reads, 0 reports.
- The implementer, independent and integration binaries are clean under TSan (tsan-run1.log).
- My harness is built with SND_RT_CHECKS=1, and ManyRowsUnderTheRtHooks passes.
- The reader is noexcept, allocates nothing, and is bounded by maxBanks x 64 row reads.

(iv) Unloading window: there is none.
- UnregisterBank (core/src/bank_registry.cpp:590-600) sets AwaitEpoch and marks the profile dirty. sys_apply.cpp:1311-1313 runs ProcessBanks and then UpdateOutputProfile in the same ApplyCommands.
- The record is released only after the epoch and the Release event, and the active profile holds value copies, not pointers.
- Rows of a bank in the Unloading state are offered, as D-233 requires. IndepOutputProfileBank.ABankThatIsUnloadingStillOffersItsRows covers this.

(v) Negative transitionMs
- -FLT_MAX, -1e30, -10000, -10001, -1, -1e-3 and -FLT_MIN all read as the configured time.
- +0 and -0 both read as an authored zero (minimum fade).
- No transition is ever negative. The only exception is negative subnormals (finding 1).

(iii) The row = 0 mutant (m12) is equivalent. Rows are offered in increasing order and the Selector keeps the first of equal candidates. rc EqualRowsOfOneBankLowerRowWins passes under the mutant with both row orders.

Other equivalent survivors
- m05 (no clamp): unreachable, because the checker caps at 64.
- m10 (bankSerial = b.order): both counters step together, at bank_registry.cpp:574 and output_profile.cpp:421.
- c08 (rows == 0 shortcut removed): the loops do not run.

Mutation results
- Reader, 20 mutants (m01-m20; mutants_reader.log): 15 killed, 3 equivalent, plus m14 (finding 2) and m06. m06 (Registered only) is killed only by the independent test, not by the implementer's tests.
- Checker, 11 mutants (mutants_checker.log): all killed except c08, which is equivalent.
- c01, which reverts the Checker::C() binary32 default fix, is killed by 2 bank_test tests, 1 IndepOprf test and 2 + 12 buildtool tests. The fix is required.
- c11 (reject a kindMask with only unknown bits) is killed only by IndepOprf.UnknownMaskBitsAndEnumValuesAreAccepted.
- c02, c03, c04, c05, c06, c07, c09 and c10 are killed by the implementer's tests and the independent tests.

(2) Field mapping and defaults
- Absent optional columns read their documented defaults through the reader (rc AbsentOptionalColumnsThroughTheReader).
- Enum values above the known ones read as the built-in (INHERIT), and unknown mask bits do not stop a match (rc UnknownEnumsAndMaskBitsThroughTheLoadPath).
- A transportMask with only unknown bits has specificity 2 and never matches. That is sensible for forward compatibility, but the spec's wording 'ignore unknown bits' is loose. This is a note, not a finding.

(3) Precedence
- All 6 load orders are covered by the independent test LastRegisteredBankWinsInEveryLoadAndUnloadOrder, and the same id in two banks is covered too.
- All 8 bank slots are read (rc EveryBankSlotOffersItsRows). Re-registration gives a new serial.
- Hot reload (livelink/src/server.cpp:744-751) unloads and then loads again, so the reloaded bank gets a new serial and wins ties it lost before. This is consistent with the 'registered last' rule and only affects development. Note only.

Unload fallback ramp
- I added a check that is not in the implementer's tests (rc_unload ProfileBankUnloadRampsBack). After the profile bank is unloaded, the TRANSITIONING flag (0x20) is set and the transition is 0.1 s. The signal ramps from 0.2512 to 1.0 over 19 blocks of 256 frames, with a largest sample step of 0.000093 against a full step of 0.2647.
- core_output_profile_bank_test.cpp:238-264 checks profile ids only. However, unloading has no ramp code of its own (OutputProfileBankUnregistered only sets dirty), so the generic ramp path covers it.

(4) Snapshot references across banks work. A snapshot bank leaving while active gives a one-block ramp; that is WP-07's documented limit, not a WP-09 finding.

(5) Bank rows equal setter rows: re-derived. All 48 states and the audio are identical (rc BankRowsEqualSetterRowsEveryRowWins).

(i) Null handling, by reading only: the emitter follows the project's own convention of reading null as the default (project.cpp:510-530, output_profile_emit.cpp:69 and 87). The document is the side to fix.

(ii) Profile aliases, by reading only: the runtime never resolves them. ResolveAlias is used only for events (core_util.cpp:59), the same as for buses and snapshots.

core_render_baseline_test passes and has not been edited since it was created in a5a8885.

### 確かめていないこと

Not run:
- Any clang, MSVC or Windows build.
- The ARM64 FPCR flush path for finding 1. I expect the same result, because FZ also flushes inputs on AArch64, but this is not verified.
- Whether the build tool can actually emit a negative subnormal from a project file (for example transitionMs -1e-45).
- The live-link cell-edit path and the real ReloadBank path. I only read server.cpp:744-751.
- The buildtool lens in depth: (i) and (ii) were checked by reading only.

Limits of what was run:
- The checker mutants ran against 6 binaries (bank_test, bank_indep_oprf_test, contract_test, bank_build_readback_test, buildtool_output_profile_test, buildtool_indep_output_profile_test), not the full ctest suite.
- Each stress run used one fixed seed and 30000 rounds per sanitizer.
- The rmut/*.rc binaries were linked before EveryBankSlotOffersItsRows was added for every mutant except m14. That test was run against the m14 binary only.

Housekeeping: the scratch copy's build directory /home/user/sonus-refute/scratch/wp09/review-core/mut/build still holds objects compiled with the last checker mutant (c11), although the header was restored. Rebuild it before any reuse.

Dropped as findings and kept as notes, 4 in all:
- The hot-reload serial change.
- The transport mask with only unknown bits.
- The snapshot bank leaving with a one-block ramp (a WP-07 limit).
- Implementer-only test gaps: m06, c11 and the unload ramp. The independent tests cover these, or the generic path covers them.


### 指摘 core-6: A negative subnormal transitionMs is read as an authored 0 ms fade instead of 'not authored'

- 場所: `core/src/output_profile_bank.cpp:31`
- 指摘した側の重さ: minor
- 反証の判定: confirmed

**Claim.** TransitionSeconds decides 'authored' with `ms >= 0.0f`. It runs on the audio thread, where RenderBlock turns on FTZ/DAZ. Under DAZ a negative subnormal (bit patterns 0x80000001..0x807FFFFF, 2^23-1 values) compares as -0, so `-0 >= 0` is true. The row is then treated as an authored 0 ms transition and gets the minimum fade (0.005 s), not the configured time (0.1 s in the test). The spec says any value below 0 means not authored, and the checker accepts these values because they are finite and at most 10000. So the checker (no DAZ) and the reader (DAZ) classify the same bits differently. Every other negative value, and +0 / -0, behaves as documented, and no transition is ever negative.

**Evidence.** core/src/output_profile_bank.cpp:31 `float TransitionSeconds(float ms) noexcept { return ms >= 0.0f ? ms / 1000.0f : -1.0f; }`. The reader runs inside RenderBlock: core/src/frame.cpp:42 `platform::SetFlushDenormals(true)`, platform/src/cpu.cpp:111-112 `_mm_setcsr(... kFtz | kDaz ...)`. spec/interface/bank-format.md:567 `transitionMs | F32 | 任意 | -1 | 有限で 10000 以下。0 未満 = 書かれていない`. The checker range is `{c::OPRF_transitionMs, std::numeric_limits<float>::lowest(), kMaxTransitionMs}` (contract/internal/include/snd/format/bank_check.hpp, CheckOutputProfiles), so the value passes the load path. Run: /home/user/sonus-refute/scratch/wp09/review-core/rc_test (linked against the unmodified /home/user/sonus-refute/wt/wp09/build) prints `rc_test.cpp:143: FAILED: s.transition_seconds == 0.1f  transitionMs -1.4013e-45 (bits 80000001): transition_seconds 0.00499999989, expected 0.1`. The other values in the same loop (-FLT_MAX, -1e30, -10000, -10001, -1, -1e-3, -FLT_MIN) all give 0.1. Same failure under ASan+UBSan (stress-asan.log line 8).

**Reproduction.** /home/user/sonus-refute/scratch/wp09/review-core/rc_test --filter NegativeTransitionIsNotAuthored (source: /home/user/sonus-refute/scratch/wp09/review-core/rc_test.cpp:127-162; build: build_rc.sh /home/user/sonus-refute/wt/wp09/build rc_test.cpp rc_test)

**Suggested fix.** Decide on the bits so that DAZ cannot change the result, for example `const std::uint32_t b = std::bit_cast<std::uint32_t>(ms); return b > 0x80000000u ? -1.0f : ms / 1000.0f;`. This makes every negative nonzero value 'not authored' and keeps -0 as an authored 0. Add the -denorm_min row to the independent reader test. An alternative is to have the checker reject negative subnormals, but that would need a spec change, because they are currently valid.

**Verifier (corrected claim).** Confirmed, with two small corrections. core/src/output_profile_bank.cpp:31 decides "authored" with `ms >= 0.0f`. The reader runs inside RenderBlock after FTZ/DAZ is switched on (frame.cpp:42, then ApplyCommands, then sys_apply.cpp:1313 UpdateOutputProfile, which reaches ForEachOutputProfileRow via output_profile.cpp:236). Under DAZ every negative subnormal transitionMs (0x80000001..0x807FFFFF, 8,388,607 patterns) compares as -0. The reader passes -0 s, the selection keeps it as an authored 0, and TransitionFrames clamps it to the minimum fade (shortFadeFrames/rate = 0.005 s). The spec says such a value is "not authored". Not authored means the snapshot's action fade if the row's snapshot has one, otherwise output_profile_transition_ms (output_profile.cpp:115-121).

Correction 1: the fallback is not always "the configured time"; it can be the snapshot's action fade.

Correction 2: "the checker runs without DAZ" is only true in the unit tests and tools. In the runtime, PrepareBank runs on a normal worker (bank_manager.hpp:14), and WorkerPool turns FTZ/DAZ on by default (worker_pool.hpp:59, worker_pool.cpp:268). This does not change the conclusion: the checker accepts all of these values with DAZ on and with DAZ off.

The rest of the claim holds. Every other negative value reads as not authored, +0 and -0 read as an authored 0, and the reader never outputs a negative time.

Reach: the buildtool cannot write these values, because output_profile_emit.cpp:93/123 rejects x < 0 as a double. They come only from hand-built or hostile bank bytes that pass the checker, or from a live-link F32 cell write (live_link.cpp:170-175 checks only isfinite; that code is reviewed separately).

**Verifier (evidence).** 1) The reviewer's test, re-run: /home/user/sonus-refute/scratch/wp09/review-core/rc_test --filter NegativeTransitionIsNotAuthored prints "rc_test.cpp:143: FAILED: ... (bits 80000001): transition_seconds 0.00499999989, expected 0.1". +0 and -0 both give 0.00499999989.

2) My own standalone check of the exact expression, /home/user/sonus-refute/scratch/wp09/verify-core/mech.cpp, built at -O0 and -O2. It toggles MXCSR FTZ|DAZ (0x8040, the same bits as platform/src/cpu.cpp:87-88) and tests every negative subnormal:
- DAZ off: the checker accepts 8388607, the reader marks 0 as authored, the brief's formula marks 0.
- DAZ on: the checker accepts 8388607, the reader marks 8388607 as authored (output bits 80000000), the brief's formula `ms < 0 ? -1 : ms/1000` also marks 8388607.
- No negative time other than -0 is output in either mode.
- The suggested bit-based fix marks 0 as authored in both modes, and keeps -0 as an authored -0.

3) My own full-path harness, /home/user/sonus-refute/scratch/wp09/verify-core/vc_test.cpp. It follows the real path: LoadBankAsync, ParseBank and the checker, registration, RenderBlock. The config time is 250 ms. It is linked against the unmodified /home/user/sonus-refute/wt/wp09/build with -Wl,--wrap=_ZN3snd8platform17SetFlushDenormalsEb, so the same binary can render with DAZ as shipped or with DAZ forced off (VC_DAZ=0).
- As shipped: bits 80000001, 80000002, 80400000 and 807fffff all load (state 2, LOADED), are selected, and give transition_seconds 0.00499999989. 80800000 (-FLT_MIN) and bf800000 (-1) give 0.25. 80000000, 0 and 00000001 give 0.005. 100 ms gives 0.1.
- With VC_DAZ=0: the four negative subnormals give 0.25, and everything else is unchanged.
- This isolates DAZ as the sole cause.
- The one harness failure line ("bank bytes do not hold bf800000") is my own over-strict byte check: -1 is the column default and the writer leaves it out. It is not a finding.

4) Spec and tests:
- spec/interface/bank-format.md:567 says "0 未満 = 書かれていない" ("below 0 = not authored").
- The checker range is bank_check.hpp:931/935-936 {lowest, 10000}.
- design.md:111 requires FTZ/DAZ on the audio thread, so the reader must expect DAZ.
- bank/test/indep_oprf_test.cpp:552 accepts 0x80000001 with the comment "a negative one = not authored", but no run-time test covers that meaning. Neither core_output_profile_bank_test.cpp nor indep_core_output_profile_bank_test.cpp has a negative-subnormal row; they test only -1, 0, 50, 300, 500 and 10000. This answers the tester's open point (v): not every negative value reads as not authored.

5) The worktree is unchanged: git status is empty and HEAD is still 1836072.

Severity, my judgement: minor. There is no memory-safety, real-time or determinism impact, and the result is always a valid fade of at least 5 ms. But it contradicts the documented meaning, and the checker and the reader classify the same bits differently.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Smallest correct fix, in core/src/output_profile_bank.cpp:31: decide on the bits so that DAZ cannot affect the result.

`float TransitionSeconds(float ms) noexcept { const std::uint32_t b = std::bit_cast<std::uint32_t>(ms); return b > 0x80000000u ? -1.0f : ms / 1000.0f; }`

This needs `<bit>` and `<cstdint>`. It does the following:
- Every sign-set nonzero pattern (negative normals, negative subnormals, negative NaN) gives -1.
- -0 stays an authored 0.
- Positive values are unchanged. A positive NaN still becomes -1 in ResolveFields' Finite().
- Verified by mech.cpp: 0 of 8388607 negative subnormals are marked authored, with DAZ on or off.

Do not use `std::signbit(ms) && ms != 0.0f`. Under DAZ, `ms != 0` is false for a negative subnormal, so the bug would remain.

Update the comment on line 30 (and the brief's formula, if it is kept as a reference) to say the test is on the bits because the reader runs under FTZ/DAZ.

Add a run-time row through the load path with transitionMs 0x80000001 and 0x807FFFFF, expecting the not-authored time, to core/test/core_output_profile_bank_test.cpp. The independent reader test should get the same row. No change to the spec or the checker is needed.

The same `t < 0.0f` blind spot exists in output_profile_select.cpp:93 and output_profile.cpp:115 (WP-07, not this package). Once the reader is fixed, those lines receive only -1 or values >= -0 from banks, so they need no change for this package.

### 指摘 core-7: The last bank slot is never covered: skipping slot maxBanks-1 survives every existing test

- 場所: `core/src/output_profile_bank.cpp:38`
- 指摘した側の重さ: minor
- 反証の判定: confirmed

**Claim.** I mutated the reader loop to skip the last bank slot. The mutant is not equivalent: a profile bank that lands in slot maxBanks-1 has its rows silently ignored. Yet it passes all three existing binaries: the implementer's core test, the independent core test and the independent pipeline integration test. None of them fills every slot, so no profile bank ever sits in the last slot (the core harness has max_banks = 8, core/test/harness.hpp:32, and the tests load at most 3-4 banks).

**Evidence.** Mutant m14 changes `for (std::uint32_t s = 0; s < im.cfg.maxBanks; ++s) {` to `for (std::uint32_t s = 0; s + 1 < im.cfg.maxBanks; ++s) {`. From /home/user/sonus-refute/scratch/wp09/review-core/mutants_reader.log: `m14_last_slot_skipped impl exit=0 failed=0`, `indep exit=0 failed=0`, `integ exit=0 failed=0`. My test kills it: `./rmut/m14_last_slot_skipped.rc --filter EveryBankSlot` gives `rc_test.cpp:365: FAILED: St(h).profile == HashId("Slot7")  (lhs: 2814078949 (0xa7bb6fe5), rhs: 2797301330 (0xa6bb6e52))`, meaning Slot6's row won because Slot7's bank was not read. The same test passes on the unmodified build (rc_test: EveryBankSlotOffersItsRows OK).

**Reproduction.** /home/user/sonus-refute/scratch/wp09/review-core/rmut/m14_last_slot_skipped.rc --filter EveryBankSlotOffersItsRows (mutant source rmut/m14_last_slot_skipped.cpp; test at /home/user/sonus-refute/scratch/wp09/review-core/rc_test.cpp:352-368)

**Suggested fix.** Add a reader test that fills all max_banks slots with one profile bank each and puts the winning row (highest priority) in the bank loaded last, which takes the last free slot. Assert that it wins, then unload it and assert the next one wins. The test at rc_test.cpp:352-368 can be used as is.

**Verifier (corrected claim).** Confirmed, with one detail corrected. The production loop in core/src/output_profile_bank.cpp:38 (`s < im.cfg.maxBanks`) is correct. `im.ap.banks` has maxBanks entries (core/src/create.cpp:434), and the bound matches every other bank-slot loop in core. The finding is a test gap, not a code defect.

BankManager::RequestLoad hands out the lowest free slot (bank/src/bank_manager.cpp:562-566). So a bank only reaches slot maxBanks-1 when every lower slot is occupied. No existing test puts a bank with OPRF rows there. The off-by-one mutant that skips the last slot is not equivalent, yet it passes every existing test that reads bank profile rows through core:
- core_output_profile_bank_test
- indep_core_output_profile_bank_test
- integration_indep_output_profile_pipeline_test
- livelink_v12_output_test
- livelink_v12_record_test

The property it breaks is demanded by the brief: section 3 says "for every registered bank" and FINAL S7 says "reads OPRF of every registered bank".

Correction: the reviewer wrote that the tests "load at most 3-4 banks". In fact the implementer's ManyRowsUnderTheRtHooks holds 5 banks at once (slots 0-4), and the independent SpecificityThenPriorityThenBankThenRow holds 6 (slots 0-5). With max_banks = 8 neither reaches slot 7. The pipeline test (max_banks 4) and the live-link tests load one bank each, in slot 0. The other statements hold, including the harness.hpp:32 line reference and the quoted rc_test.cpp:365 failure.

**Verifier (evidence).** All of this was run under /home/user/sonus-refute/scratch/wp09/verify-core/, built against the prebuilt libraries. I wrote my own harness and did not reuse the reviewer's.

1. Build. build.sh copies core/src/output_profile_bank.cpp twice: unmodified (orig_reader.cpp) and as mutant m14, which changes line 38 to `s + 1 < im.cfg.maxBanks`. It compiles both with the tree's flags (-Werror) and links each object ahead of libsonus_core.a into five binaries: the existing test objects core_output_profile_bank_test, indep_core_output_profile_bank_test, integration_indep_output_profile_pipeline_test and livelink_v12_output_test, plus my vc_test.cpp.

2. Results:
- orig: vc, impl, indep, integ and ll12 all exit 0 with 0 failures.
- m14: impl, indep, integ and ll12 all exit 0 with 0 failures. livelink_v12_record_test linked with m14 gives "9 test(s) run, 0 failed".
- m14 vc: exit 1, 3 of 3 tests fail:
  - `vc_test.cpp:89: FAILED: Profile(h) == HashId("OnlyRow") (lhs: 0 ...)`: max_banks = 1, a single profile bank in slot 0, which is the last slot. The built-in stays selected.
  - `vc_test.cpp:101: FAILED ... "ProfRow" (lhs: 0)`: max_banks = 4, three plain banks in slots 0-2, the profile bank in slot 3.
  - `vc_test.cpp:116` and `:122: FAILED ... "R7" (lhs: 0xb044a39)`: 8 profile banks, R6 wins instead of R7, also after an unload and reload of R7.
- With orig, vc prints the slots: `p0 -> slot 0 ... p7 -> slot 7`, and after the unload and reload `p7 -> slot 7`. This confirms lowest-free allocation.

3. Instrumentation. instr_reader.cpp is the unmodified reader plus a global that records the highest slot whose OPRF row count is above 0, and how many reads happen in slot maxBanks-1. Run with each test:

| test | highest slot read | reads in slot maxBanks-1 |
|---|---|---|
| impl | 4 | 0 |
| indep | 5 | 0 |
| integ | 0 | 0 |
| ll12 | 0 | 0 |
| vc (mine) | 7 | 8 |

Every test that loads OPRF banks is covered. A grep for OPRF, ProfileBank and ForEachOutputProfileRow under */test finds only these tests and the livelink record test. The bank and contract tests do not go through core, and api_output_profile_test has no bank OPRF rows.

4. Reviewer's binaries reproduced:
- `review-core/rmut/m14_last_slot_skipped.rc --filter EveryBankSlot` fails with `rc_test.cpp:365: FAILED ... (lhs 0xa7bb6fe5, rhs 0xa6bb6e52)`.
- `review-core/rc_test --filter EveryBankSlot` passes.
- The `m14 ... rc` line in mutants_reader.log (23:54:40) comes from an older rc binary without that test; m14.rc was rebuilt at 23:55:03. This does not change the result.

5. Harness side note, not related to this finding: the reviewer's ReviewCore.NegativeTransitionIsNotAuthored fails on the unmodified build as well (`rc_test.cpp:143 ... -denorm_min: transition_seconds 0.005, expected 0.1`). So the "failed=1 NegativeTransition..." kills in their log carry no signal for any mutant.

6. Smallest fix, demonstrated: impl_fix_test.cpp is the implementer's test with one change in ManyRowsUnderTheRtHooks, `cfg.max_banks = 5` (Main + Many0..3, so the winning Many3 bank takes the last slot). Result: orig passes, m14 fails with `impl_fix_test.cpp:415: FAILED: State(h).profile == HashId("Many3_163")`.

**Verifier (severity).** minor

**Verifier (fixAdvice).** The reader needs no code change. Close the test gap with one of these:

- **Smallest:** in core/test/core_output_profile_bank_test.cpp ManyRowsUnderTheRtHooks, give the Harness a config with `max_banks = 5`. Main plus Many0..3 then fill every slot, and Many3, the bank whose row wins, lands in slot 4, which is maxBanks-1. Shown above to kill the off-by-one mutant while the unmodified build passes.
- **More explicit:** a dedicated test with `max_banks = 1` and one profile bank, so the only slot is the last one. Or the reviewer's every-slot test (rc_test.cpp:352-366, which can be used as is), extended with "unload the slot-7 bank, then the slot-6 row wins; reload it, it takes slot 7 again and wins".

Either test should note that BankManager hands out the lowest free slot, so the winning bank must be loaded last into a full table.

### 指摘 core-8: The 64-row limit is three separate constants, and nothing ties them together

- 場所: `core/include/snd/core/output_profile.hpp:39`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed

**Claim.** The checker, the reader and the build tool each define their own 64. The reader's clamp is unreachable today because the checker rejects more than 64 rows, which is why mutant m05 (removing the clamp) is equivalent. If someone raised the checker or build-tool limit without the reader's, the reader would silently drop rows 64 and above, with no error and no test failure. That breaks the 'every row of every registered bank is a candidate' rule (bank-format.md, D-227).

**Evidence.** grep shows contract/internal/include/snd/format/bank_check.hpp:299 `kMaxOutputProfileRows = 64`, core/include/snd/core/output_profile.hpp:39 `kMaxRowsPerBank = 64` and buildtool/src/output_profile_emit.hpp:18 `kMaxOutputProfilesPerBank = 64`. No static_assert relates them: a grep of static_assert in the tree finds only the name-table asserts in buildtool/include/snd/buildtool/output_profile_names.hpp:101-107. core/src/output_profile_bank.cpp:55 `if (rows > profile::kMaxRowsPerBank) rows = profile::kMaxRowsPerBank;`. Mutant m05 (clamp removed) passes impl, indep and integ (mutants_reader.log). It is equivalent only because of the checker limit; I derived this, not run with a raised limit.

**Reproduction.** none (by reading plus the m05 survivor in /home/user/sonus-refute/scratch/wp09/review-core/mutants_reader.log)

**Suggested fix.** Define the limit once (for example in the format header next to the OPRF columns) and use it in all three places, or add `static_assert(profile::kMaxRowsPerBank == bf::kMaxOutputProfileRows)` in output_profile_bank.cpp and the matching assert in output_profile_emit.hpp.

**Verifier (corrected claim).** Narrower claim that holds: the limit is written as three separate 64s, at bank_check.hpp:299 (namespace snd::bank_format::check::detail), core/include/snd/core/output_profile.hpp:39 and buildtool/src/output_profile_emit.hpp:18. No static_assert ties them together. The reader's clamp at core/src/output_profile_bank.cpp:55 cannot be reached today, so mutant m05 really is equivalent.

What does not hold is the claimed consequence:
(1) Raising only the build-tool limit does not drop rows silently. The build fails loudly, because build.cpp:289-293 runs the runtime checker (SelfCheckBank, then CheckBank) on every bank it writes.
(2) Raising only the checker limit is caught by two existing tests: BankValidate.SharedCorruptionCases (case "OPRF 65 rows", corruption_cases.hpp:145) and IndepOprf.RowCounts0And64PassAnd65IsCorrupt (indep_oprf_test.cpp:400-412).

The reader would drop rows 64 and above without any test failing only if someone changed the format on purpose, rewrote those checker tests, and forgot output_profile.hpp. Even then it would not break the current specification. bank-format.md:572-574 puts "64 行まで" (at most 64 rows) right next to the all-rows rule, D-233 says core reads "1 バンク 64 行まで" (at most 64 rows per bank), and the brief prescribes "at most 64 rows" for the checker (line 65) and `profile::kMaxRowsPerBank` for the reader (line 77). This is a maintenance risk for a future format change, not a defect in this package.

**Verifier (evidence).** Statements that check out:
- grep shows the three constants: bank_check.hpp:299 `kMaxOutputProfileRows = 64` (inside `namespace detail`, opened at :115), output_profile.hpp:39 `kMaxRowsPerBank = 64`, and output_profile_emit.hpp:18 `kMaxOutputProfilesPerBank = 64`.
- None of the files involved has a static_assert relating them.
- The clamp cannot be reached:
  - ParseBank (bank/src/validate.cpp:46) is the only producer of a BankView and always runs CheckBank, which calls CheckOutputProfiles (bank_check.hpp:999). That function rejects more than 64 rows (:911).
  - The dev overlay adds reserve rows only for BUSS, EFFX and EVNT (bank/src/prepared.cpp:12-17), so the OPRF capacity equals its row count.
  - Live link writes cells only.
- m05 survives impl, indep and integ (review-core/mutants_reader.log lines 17-19).

Statements that do not hold:
1. Build-tool half. I ran this. I compiled /home/user/sonus-refute/scratch/wp09/verify-core/mut-bt/output_profile_emit.cpp with the limit set to 128 and linked it ahead of libsonus_buildtool.a. I then built a minimal project with 65 profiles in bank Common (/home/user/sonus-refute/scratch/wp09/verify-core/proj65):
   - Original tool: "error: bank 'Common' has more than 64 output profiles", exit 1.
   - Mutated tool: "Common.sndb: error: internal error: the runtime would reject this bank (OPRF: 65 output profiles (limit 64))", nothing written, exit 1.
   - Control (mutated tool, 64 profiles): exit 0, Common.sndb written.
2. Checker half. The reviewer's own mutant c02_rows_65 (`rows > kMaxOutputProfileRows + 1`) was killed by BankValidate.SharedCorruptionCases and IndepOprf.RowCounts0And64PassAnd65IsCorrupt (review-core/mutants_checker.log:13-14). I re-ran both tests on the built tree: they pass. CoreOutputProfileBank.ManyRowsUnderTheRtHooks, IndepOutputProfileBank.SixtyFourRowsTimesFourBanksAgainstTheOrder and IndepOutputProfileBuild.AtMost64ProfilesPerBank also pass.
3. That the reader would then drop rows 64 and above follows from line 55 plus the loop `r < rows`. I derived this; I did not run it with a raised checker limit.

On the reviewer's suggested fix: `bf::kMaxOutputProfileRows` does not exist. I compiled the assert in /home/user/sonus-refute/scratch/wp09/verify-core/assert_tie.cpp:
- Written against `check::kMaxOutputProfileRows`, it fails: "not a member of 'snd::bank_format::check'; did you mean ...check::detail::kMaxOutputProfileRows".
- `static_assert(snd::core::profile::kMaxRowsPerBank == snd::bank_format::check::detail::kMaxOutputProfileRows)` compiles (-fsyntax-only, with core's include paths, which already contain contract/internal/include).

**Verifier (severity).** none

**Verifier (fixAdvice).** Nothing in the current code is wrong. If you want the hardening, the smallest change is in core/src/output_profile_bank.cpp: add `#include "snd/format/bank_check.hpp"` and `static_assert(profile::kMaxRowsPerBank == ::snd::bank_format::check::detail::kMaxOutputProfileRows);`. The constant lives in `check::detail`, so the reviewer's `bf::kMaxOutputProfileRows` would not compile.

The build tool needs no assert, because its self-check already rejects any bank the checker would reject. Optionally, output_profile_emit.hpp could use the checker's constant instead of its own. Do not move the constant into the frozen bank_format.hpp just for this.

If the limit is ever raised, that is a format and contract change (bank-format.md §6, D-233), and the same change must update core's kMaxRowsPerBank.

## 観点: buildtool（ビルドツール、プロジェクトの形式、文書、記録）

### 確かめて問題が無かったこと

Everything below was run against the prebuilt /home/user/sonus-refute/wt/wp09/build unless marked otherwise. Harnesses are in /home/user/sonus-refute/scratch/wp09/review-buildtool/: h.py and t1..t10.py write projects on disk and run the real sonus-build; dump.cpp reads OPRF / NAME / GUID / ALIS back with the runtime's ParseBank.

(1) Members, errors and warnings.
- Every member and its default comes out as documented: kindMask only; transport and layout masks 0; snapshot 0; enums 0; offset 0; amount 1; transitionMs -1 (bits bf800000); priority 0; flags 0. With every member set non-default the bits and values are as documented: virtual / unknown mask bits, -1000, 0, 10000, 4294967295.
- These inputs all exit 1, print 'nothing written', write no files, and carry file:line:col plus the member name in the message:
  - deviceKinds: missing, null, [], a string, an unknown name, the wrong case, non-string or nested items.
  - transports / speakerLayouts: an unknown name, a non-array.
  - spatial / latency / stage: unknown, a number, an array.
  - Numbers: a string, a bool or an array for a number; 1e400; NaN and Infinity (JSON error); latencyOffsetMs 1000.00001 and -1000.0001; stageAmount 1.0000001 and -0.0001; transitionMs -1, -0.0001 and 10000.001.
  - priority: -1, 1.5, 1e3, 1.0, 4294967296, 2^64, a string.
  - Snapshot: unknown; in no bank ('maps snapshot … which is in no bank'); unreachable (unrelated bank, a bank that depends back, a language bank seen from Main); a dependency cycle (rejected earlier by OrderBanks).
  - Bank: unknown, "", a number.
  - 65 profiles in one bank, also when the 65th itself has an error.
- Accepted spellings: 1e3 / 1e2 / 5e-1, 40.0, -0 (stored as -0.0f, which is an authored 0 at run time), a subnormal offset, priority 4294967295, 64 rows.
- Warnings: 'without bank' (exit 0, no row; with --werror exit 1 and nothing written). Ambiguity: warns for shared kind with the same specificity and priority, naming the earlier name as the winner. No warning for a different specificity, disjoint transports, or different banks.
- Duplicate names in deviceKinds give one bit; that is not a documented error.
- I found no accepted input whose row differs from the documents: ranges are checked as double before narrowing to float, and mask bits come only from the names tables.

(2) Names header against types.h:404-563: every value has exactly one name, the values agree, and lookups are case-sensitive. Only the static_assert gap was found (finding 3).

(3) Determinism and identity.
- Determinism: two projects with shuffled file-creation order under different directory names give byte-identical output (`diff -r` rc 0). Rows are in byte name order, non-ASCII included.
- ids.json and sonus_ids.h (namespace outputProfile) contain the profile. NAME / GUID rows have kind 8.
- Alias: NAME 'Old' has the current id and kind 6, ALIS old -> current has kind 8, ids.json aliasOf has the old id, and the sonus_ids.h alias points to the current id.
- On (ii): this is the same shared path as every other kind (build.cpp:2276), and BankView::Name prefers the non-alias row (bank_view.cpp:78). The runtime resolves aliases only for events (core_util.cpp:57-60), as it already does for snapshots. Nothing is missing.
- Id collisions with an event, a snapshot, another profile, or a profile without a bank are all caught ('id collision … both hash to 0x5E4DAA9D'). The same string as a snapshot builds, with both NAME rows present. Alias rules apply to profiles: an alias equal to a current name and an alias shared with a snapshot are both errors.
- Language banks: a profile in Voice comes out once per language (Voice.ja and Voice.en, same id and snapshot), ids.json lists both files, and diagnostics appear once.

(4) A base buildtool built from a 979a121 worktree (since removed), on the sample without profiles, in dev / --release / --strip-strings × LNX_ / ANY_: cmp -l shows only byte 6 and bytes 52-55 differing in all four banks. ids.json, sonus_ids.h and the streams are identical. Common.sndb is 4160 bytes without the profile and 4992 with it, as reported.

(5) tool-core configuration (scratch tool-x, -DSND_BUILD_TOOL_CORE=ON): tool_decisions_test 15/15 (D178b green), tool_document_test 16/16, tool_file_open_test 1/1. toolrt.cpp: Load + SaveTo of the sample with the profile gives a byte-identical round trip (`diff -r` empty). A tool Rename of snapshot 'Pause' leaves the profile's "snapshot": "Pause", and Remove(Pause) succeeds without force; both break the build ('unknown snapshot'). The cause is that kRefRules (document.cpp:250) has no outputProfile.snapshot. This is not counted as a finding: the WP-11 brief already lists that table entry and its test (WP-11 brief lines 43-44, 161). The implementer's hand-over item 7 does not mention it, though.

(6) Documents and bookkeeping.
- project-format.md matches the code member by member, including the transport-only caveat and 'cannot insert an effect'.
- bank-format.md: OPRF table, §6.1, §7 and §8 match bank_format.hpp.
- CONTRACTS.md: the head line 2.2, the §7 row (verbatim from FINAL §1.8) and D-233 changed in 25c596f together with kFormatMinor; D-234 is in 4e3a6b8.
- .anatomia glob present.
- praesidium.json has one unit per new or modified .cpp (all 17 checked, no duplicates), each with contract/internal/include.
- Edited pre-existing tests: no line was removed (all additions).
- The Checker::C() change alters no earlier check: the SYNP float reads guard with col.p.

Tests: `ctest -R '^(bank_|buildtool_|contract|core_output_profile)'` ran 52 tests, all passed (1 disabled), no LastTestsFailed.log. integration_build_pipeline_test 6/6.

Open points:
- (iii) The `row = 0` survivor is truly equivalent. Row is used only as the last key of Precedes (output_profile_select.cpp:73); Offer replaces only on strict precedence (:111); rows of one bank are visited in ascending r (output_profile_bank.cpp:56); registerSerial is unique per registration (output_profile.cpp:421); Resolved carries no row.
- (iv) No window, by reading (not run). UnregisterBank sets BankAudioState::AwaitEpoch, which OffersRows excludes, and marks the profile dirty (bank_registry.cpp:596-597). ProcessBanks runs before UpdateOutputProfile in the same ApplyCommands (sys_apply.cpp:1312-1313). Memory is released only after the epoch's Release event (sys_apply.cpp:1133-1138). The reader checks the core-private state, not the public UNLOADING.
- (v) See finding 1.


### 確かめていないこと

- clang-18, ASan/UBSan and TSan builds: not configured by me (I relied on the implementer's and tester's reports).
- Praesidium / Revisor: not run.
- The full tool-core suite: only the decisions, document and file_open tests were built and run.
- Finding 1: not driven end to end through a System; derived from code plus the standalone DAZ program.
- Open point (iv): settled by reading only.
- The in-memory ProjectSource path: not run separately by me; it shares Builder::Run with the executable, and the independent tests use it.
- MSVC / Windows / macOS: not checked.
- The pre-existing AsDouble behaviour for underflow such as 1e-400 (from_chars out_of_range -> 'must be a finite number'): not checked; it is house code, not this package's.
- No findings dropped. The base worktree was removed after use; the wp09 tree has no changes (`git status` empty).

### 指摘 buildtool-9: A negative subnormal OPRF.transitionMs reads as 'authored 0 ms' on the audio thread (DAZ), not as 'not authored'

- 場所: `core/src/output_profile_bank.cpp:31`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed

**Claim.** bank-format.md §6 says transitionMs below 0 means 'not authored', and the checker accepts every finite value <= 10000 down to -FLT_MAX, negative subnormals included (bank_check.hpp:930-931, lower bound std::numeric_limits<float>::lowest()). The reader `TransitionSeconds(float ms) { return ms >= 0.0f ? ms / 1000.0f : -1.0f; }` runs inside System::RenderBlock after `platform::SetFlushDenormals(true)` (FTZ+DAZ, core/src/frame.cpp:42 -> ApplyCommands -> UpdateOutputProfile at sys_apply.cpp:1313). Under DAZ a negative subnormal compares as -0, so the reader returns -0.0 s. output_profile.cpp:115 `if (f.transitionSeconds >= 0.0f)` then takes it as an authored 0 s switch instead of the create-time transition, and the public state reports transition_seconds = -0.0. On open point (v): every negative normal value and NaN reads as -1 (not authored), and no value reaches the runtime as a negative time (ResolveFields clamps t < 0 to -1). Negative subnormals are the one exception. The buildtool cannot write one (it rejects every authored negative; '-0' gives -0.0f, which is an authored 0 under either rule). A hand-written bank can, and so can a live OPRF cell write (D-235: 'finite f32 can be written').

**Evidence.** Ran /home/user/sonus-refute/scratch/wp09/review-buildtool/daz.cpp, which holds the reader's exact expression applied to bits 0x80000001: `no DAZ: -1` / `DAZ+FTZ: -0` at both -O0 and -O2. frame.cpp:41-45 sets DAZ before ApplyCommands. sys_apply.cpp:1313 calls UpdateOutputProfile. output_profile.cpp:115 tests `>= 0.0f`. The checker accepts subnormals: validate_test 'subnormal' case and indep_oprf_test 'subnormals' both pass. No test checks this case.

**Reproduction.** g++ -O2 -std=c++20 /home/user/sonus-refute/scratch/wp09/review-buildtool/daz.cpp -o daz && ./daz. Not run end to end through a System (derivation from frame.cpp:42 -> sys_apply.cpp:1313 -> output_profile_bank.cpp:31 -> output_profile.cpp:115).

**Suggested fix.** Decide 'not authored' by the sign bit, not by a float comparison: `const auto b = std::bit_cast<std::uint32_t>(ms); if ((b & 0x80000000u) != 0u && (b & 0x7FFFFFFFu) != 0u) return -1.0f;` (or `std::signbit(ms) && ms != 0` evaluated on the bits). Add a core test with transitionMs bits 0x80000001 that expects the create-time transition.

**Verifier (corrected claim).** The defect is real and I reproduced it end to end. A bank whose OPRF.transitionMs is a negative subnormal (bits 0x80000001 through 0x807FFFFF) passes ParseBank. bank_check.hpp:929-931 sets the lower bound to std::numeric_limits<float>::lowest(). On the audio thread, though, the row reads as an authored 0 ms and not as 'not authored'. core/src/output_profile_bank.cpp:31 `ms >= 0.0f ? ms / 1000.0f : -1.0f` runs with MXCSR DAZ=1 and FTZ=1, set by frame.cpp:42 before ApplyCommands. From there sys_apply.cpp:1313 calls UpdateOutputProfile, then the selection, then this reader. Under DAZ the subnormal compares as -0, so the reader returns -0.0. ResolveFields keeps it (-0 < 0 is false). TransitionFrames (output_profile.cpp:115) takes it as an authored 0 and clamps it to the shortest fade. The switch therefore uses the minimum short fade (5 ms with the test config) and not the create-time output_profile_transition_ms (100 ms). bank-format.md:568 and brief :53 say '< 0 = not authored', so that is wrong.

One sub-claim is wrong. The public state does NOT report transition_seconds = -0.0. It reports the length actually used, here 0.005 s: TransitionFrames clamps t to the minimum, and Switch publishes that (output_profile.cpp:174 -> :74). The event's arg1 carries the same value.

The reviewer's answer to open point (v) holds otherwise. Negative normal values, -FLT_MIN and -FLT_MAX included, read as not authored. NaN reads as -1, and DAZ does not affect NaN. No value reaches the runtime as a negative time. Negative subnormals are the only exception. -0.0 is an authored 0 under either rule.

The brief's own formula (brief :79, `transitionMs < 0 ? -1 : transitionMs / 1000`) has the same DAZ flaw, so the implementer followed it. It still makes the code wrong against the documented meaning.

On test coverage: none of the tests checks this at run time. indep_oprf_test.cpp:552 comments '(a negative one = not authored)' but asserts only that the checker accepts the value.

**Verifier (evidence).** 1) The reviewer's harness, rebuilt in /home/user/sonus-refute/scratch/wp09/verify-buildtool/ (daz.cpp). Built at -O0 and at -O2, both print `no DAZ: -1` / `DAZ+FTZ: -0`. Reproduced.

2) End to end through the real System with the prebuilt libraries: /home/user/sonus-refute/scratch/wp09/verify-buildtool/e2e.cpp. It is the independent test's Rig/ProfileOnlyBank fixture plus a new test VerifyNegSubnormal.TransitionMsBitsEndToEnd, compiled with the indep_core_output_profile_bank_test flags and linked to the same libraries. The config is output_profile_transition_ms = 100. Each row has its own device kind, and the test reads snd_output_profile_state after each switch. Command: `./e2e --filter VerifyNegSubnormal`. Output, bits -> state.transition_seconds:
- 0xbf800000 (-1) -> 0.1
- 0x80000001 -> 0.005
- 0x807FFFFF -> 0.005
- 0x80800000 (-FLT_MIN) -> 0.1
- 0xFF7FFFFF (-FLT_MAX) -> 0.1
- 0x80000000 (-0) -> 0.005
- +0 -> 0.005
- 0x00000001 -> 0.005
The bank loaded, so the checker accepted both negative subnormals.

3) gdb trace of the reader: /home/user/sonus-refute/scratch/wp09/verify-buildtool/trace.py, a FinishBreakpoint on `snd::core::(anonymous namespace)::TransitionSeconds`. Every call shows mxcsr=0x9fe2, i.e. DAZ=1 and FTZ=1. 0x80000001 and 0x807fffff return -0.0. 0x80800000, 0xbf800000 and 0xff7fffff return -1.0.

4) Control: /home/user/sonus-refute/scratch/wp09/verify-buildtool/control.py clears DAZ/FTZ only around the reader call. With that, 0x80000001 and 0x807fffff return -1.0 and the state reports 0.1. So DAZ is the cause.

5) Code read:
- frame.cpp:42 SetFlushDenormals(true), then ApplyCommands at :47.
- platform/src/cpu.cpp:106-112 sets FTZ|DAZ on x86. On ARM64 it sets FPCR.FZ, which also flushes denormal inputs (not run).
- sys_apply.cpp:1313 calls UpdateOutputProfile.
- output_profile_select.cpp:92-93 is ResolveFields.
- output_profile.cpp:115-121 is TransitionFrames, which clamps to the minimum; :174 and :74 publish the length used, not -0.0.
- Live-link writes accept any finite f32 (live_link.cpp:415, D-235 in CONTRACTS.md:624), so a live cell write can also produce the value (not run).

6) Existing tests: `ctest -R 'core_output_profile_bank|indep_core_output_profile_bank|indep_oprf'` passes 3 of 3. None writes a negative subnormal transitionMs and checks it at run time. The only negative values tested at run time are -1 (the default) and the checker-level -3e38 in validate_test.cpp:521.

7) Severity: minor. Only a hand-written bank or a live OPRF cell write can produce the value; the buildtool rejects authored negatives. The effect is bounded: the switch uses the 5 ms minimum fade where 'not authored' should give the 100 ms create-time default. No unchecked value reaches the render.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Smallest fix: in core/src/output_profile_bank.cpp:31, decide 'not authored' on the bits so that DAZ cannot flush the decision.

```
float TransitionSeconds(float ms) noexcept {
  const std::uint32_t b = std::bit_cast<std::uint32_t>(ms);
  return (b > 0x80000000u || !(ms >= 0.0f)) ? -1.0f : ms / 1000.0f;
}
```

It needs <bit> and <cstdint>.
- `b > 0x80000000u` is true exactly for a set sign bit with a nonzero magnitude: negative normals, negative subnormals, -inf and negative NaN.
- `!(ms >= 0.0f)` keeps positive NaN mapping straight to -1, as the code does now.
- -0.0 and +0 stay authored 0 ms.

I checked this under DAZ+FTZ in /home/user/sonus-refute/scratch/wp09/verify-buildtool/fix.cpp: 0x80000001 and 0x807FFFFF give -1; ±0, 10000, -1 and -FLT_MAX are unchanged.

The reviewer's alternative, `std::signbit(ms) && ms != 0` on floats, is not enough: under DAZ `ms != 0` is false for a subnormal. It works only when evaluated on the bits.

Add a core test (the pattern is in e2e.cpp above). Load a bank with a row whose transitionMs bits are 0x80000001, using the low-level writer because the buildtool cannot emit it. Expect the create-time transition: |transition_seconds - output_profile_transition_ms/1000| < 1e-6. Do not expect the minimum fade. Optionally do the same for 0x807FFFFF.

No change is needed in the checker or the documents. A one-line note in bank-format.md §6 that a negative subnormal is 'below 0' would be optional.

Separately, correct the finding's text: the public state reports the minimum fade length actually used (0.005 s here), not -0.0.

### 指摘 buildtool-10: project-format.md never says that null means 'omitted'; its outputProfile error list makes null an error, but the house rule accepts it

- 場所: `spec/interface/project-format.md:129`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed

**Claim.** Open point (i): the code is right and the document is incomplete. project-format.md lists '数値が範囲の外、数でない、有限でない' as an outputProfile error, and §1 says nothing about null. The emitter reads null as omitted (output_profile_emit.cpp:35, :69, :87, :110, :124), and this is the existing rule of every other kind: Project::Num / U64 / Bool / Str / Enum all return the default for null (project.cpp:512, :524, :535, :546, :557). The rule even makes the documented-required ducking `amountDb: null` build with amountDb 0. How far it goes for outputProfile: null for latencyOffsetMs, stageAmount, transitionMs, priority, spatial, latency, stage, snapshot and bank gives the default (bank null -> the 'without bank' warning); null for transports / speakerLayouts gives 0 (any). Null is an error in three places: `deviceKinds: null` ('outputProfile needs "deviceKinds"'), a null array item (`[null]` -> 'unknown … name (non-string)'), and an explicit null next to a duplicate key (JSON 'duplicate member'). outputProfile has no booleans and no nested members. The withheld test NullIsNotANumber therefore asserts something neither the house nor any other kind does.

**Evidence.** Runs through the real sonus-build. Case null_off (all four numbers null): exit 0, row off=0 amt=1 tr_ms=-1 prio=0. Case null_names: exit 0, all INHERIT / masks 0 / snapshot 0. Case dk_null: exit 1. Cases null_items and dk_nullitem: exit 1. Cases dupkey and dupkey2: exit 1 'duplicate member'. Case bank_null: exit 0 with the warning. Case null_preexisting (bus volumeDb null, ducking amountDb null and attackMs null, snapshot value null): exit 0.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp09/review-buildtool && python3 t3.py null_off null_names null_items dupkey dupkey2 && python3 t2.py dk_null dk_nullitem && python3 t9.py

**Suggested fix.** Documents only. In project-format.md §1, add: 'A member whose value is null is the same as an omitted member (the default; for a required member such as deviceKinds, an error).' In the outputProfile error list, change '数でない' to '数でない（null は書かないのと同じ）'. Do not commit the withheld NullIsNotANumber test.

**Verifier (corrected claim).** The main claim holds: the code is right and the document is incomplete. Three corrections narrow it.

What holds:
- project-format.md never mentions null.
- The outputProfile error bullet is at :127, not :129. It reads '数値が範囲の外、数でない、有限でない'. It was added by this package's commit 4e3a6b8, and it says more than the brief (:124, 'number out of range or not finite') and D-234 ('範囲外の数値').
- The emitter reads null as omitted for every optional outputProfile member (output_profile_emit.cpp:35, :69, :87, :110, :124). Pre-existing optional members already work this way: the Project::Num / U64 / Bool / Str / Enum helpers (project.cpp:512, :524, :535, :546, :557, the same code at 979a121:508-553) and optional references such as bank, parent, category and limitGroup (build.cpp:1256, :1420, :1488; project.cpp:455).
- The withheld test NullIsNotANumber asserts something that neither the brief, nor D-234, nor the house rule asks for.

Correction 1 (overbroad): 'This is the existing rule of every other kind' does not hold for required members. The pre-existing required checks only test `Find(key) == nullptr`, so a null counts as present.
- ducking `amountDb: null` builds with amountDb 0, while omitting it is an error (build.cpp:2113 and :2124).
- voiceLimitGroup `maxVoices: null` builds with maxVoices 0, while omitting it is an error (build.cpp:1507 and :1508).
- outputProfile is different: `deviceKinds: null` counts as missing and is an error.

Correction 2 (suggested fix): The general §1 sentence the reviewer proposes, '...for a required member such as deviceKinds, an error', would therefore be false for those two pre-existing members. The doc fix has to cover only optional members, or only the outputProfile section.

Correction 3 (tests): No test checks the null behaviour either way. Neither output_profile_build_test.cpp nor indep_output_profile_test.cpp contains a JSON null.

**Verifier (evidence).** I ran everything from my own copies. I copied the reviewer's h.py, t2.py, t3.py and t9.py, unchanged, into /home/user/sonus-refute/scratch/wp09/verify-buildtool/. I rebuilt the dumper there from the reviewer's dump.cpp, which I read: it uses the runtime's ParseBank. I also wrote my own dump2.cpp / dump2v.cpp, which print the DUCK, BUSS, SNPV and VLGR rows. All runs use the real /home/user/sonus-refute/wt/wp09/build/buildtool/sonus-build.

1. `python3 t3.py null_off null_names null_items dupkey dupkey2`
   - null_off: exit 0, row `off=0 amt=1 tr_ms=-1(bits bf800000) prio=0`.
   - null_names: exit 0, `tr=0 lay=0 snap=0 sp=0 lat=0 stage=0`.
   - null_items: exit 1, `unknown transports name (non-string)`.
   - dupkey and dupkey2: exit 1, `duplicate member "latencyOffsetMs"` and `duplicate member "priority"`.
   - Run again without --quiet, null_off and null_preexisting both end with `0 warning(s)`.

2. `python3 t2.py dk_null dk_nullitem`
   - dk_null: exit 1, `outputProfile needs "deviceKinds"`.
   - dk_nullitem: exit 1, `unknown deviceKinds name (non-string)`.

3. `python3 t9.py`, then `./dump2 cases/null_preexisting/out/Main.sndb`: exit 0 with `BUSS volumeDb=0`, `DUCK amountDb=0 attackMs=10` and `SNPV value=0`.

4. My own cases in v1.py and v2.py:
   - duck_amount_omitted: exit 1, `ducking needs "source", "target" and "amountDb"`.
   - duck_amount_null: exit 0, `DUCK 0 amountDb=0`.
   - duck_source_null: exit 1, `expected a reference to a bus`.
   - vlg_omit_ev: exit 1, `a voice limit group needs "maxVoices"`.
   - vlg_null_ev: exit 0, `VLGR 0 maxVoices=0`.
   - prof_bank_null: exit 0, warning `outputProfile without "bank" is not built into any bank`, 0 OPRF rows.
   - speakerLayouts [null]: exit 1.

5. Document checks:
   - `grep -n -i null spec/interface/project-format.md` finds nothing, at HEAD and at 979a121.
   - `git log -L127,127:spec/interface/project-format.md` puts the bullet in 4e3a6b8.
   - The brief (:124) says 'number out of range or not finite', and D-234 (CONTRACTS.md:623) says '範囲外の数値'. Neither says 'not a number'.
   - outputProfile has no boolean and no nested-object members: project.cpp kOutputProfileF holds only string arrays, names and numbers.

Not run: the base worktree (979a121). That the required-member null acceptance existed before this package rests on reading the code: 979a121 build.cpp:2111 and project.cpp:508.

**Verifier (severity).** minor

**Verifier (fixAdvice).** The fix is documents plus one test; the code stays as it is.

1. In project-format.md, outputProfile section (the member table, or the error list at :127), say: `null` は書かないのと同じ（既定値）。`deviceKinds` の `null` は「無い」と同じでエラー。配列の要素の `null` は知らない名前としてエラー. Optionally change '数でない' to '数でない（null を除く）'.

2. If a general sentence is put in §1, limit it to optional members (任意のメンバの値が null なら書かないのと同じ). Do not claim that null is an error for required members: ducking.amountDb and voiceLimitGroup.maxVoices accept null and build with 0. That is a separate, pre-existing buildtool inconsistency outside WP-09; report it on its own rather than fold it into this package.

3. Add a buildtool test that pins the documented behaviour:
   - null for latencyOffsetMs, stageAmount, transitionMs and priority gives the defaults 0, 1, -1 and 0;
   - null for spatial, latency and stage gives INHERIT;
   - null for transports and speakerLayouts gives mask 0;
   - `deviceKinds: null` is an error.

4. Do not commit the withheld NullIsNotANumber test.

### 指摘 buildtool-11: The names-table static_asserts do not catch an appended contract enum value, and no test does either

- 場所: `buildtool/include/snd/buildtool/output_profile_names.hpp:101`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed

**Claim.** The brief says to static_assert the table sizes 'against the SND_* maxima', but types.h has no count or maximum macro. The asserts compare each table size to the current last value (SND_DEVICE_KIND_VIRTUAL + 1, SND_DEVICE_TRANSPORT_VIRTUAL + 1, …). If a new value is appended (for example SND_DEVICE_KIND_SOUNDBAR 18u), the header still compiles. The new kind then has no authoring name: the buildtool reports 'unknown deviceKinds name' (a clear error, not a wrong bank), and NameOf returns "" for WP-11's display. Neither TablesMatchTheContract (fixed names) nor the independent EveryDocumentedNameMapsToItsContractValue (the document's list) would notice. The dense / value-order asserts and the per-value correspondence are correct today: all 18 / 14 / 7 / 3 / 4 / 4 values were checked against types.h:404-563, each value has exactly one name, and names are case-sensitive ('Headphones' is rejected).

**Evidence.** /home/user/sonus-refute/scratch/wp09/review-buildtool/grow.cpp copies types.h with `#define SND_DEVICE_KIND_SOUNDBAR 18u` and `#define SND_DEVICE_TRANSPORT_WIFI 14u` added, includes output_profile_names.hpp, and static_asserts that DeviceKindName(18) and TransportName(14) are empty. It compiles with -Wall -Werror and prints 'compiled: grown enums not caught'. platform/include/snd/platform/device_info.hpp:22-24 uses the same pattern.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp09/review-buildtool && g++ -std=c++20 -Wall -Werror -Igrow -I/home/user/sonus-refute/wt/wp09/contract/public/include -I/home/user/sonus-refute/wt/wp09/buildtool/include grow.cpp -o grow.bin

**Suggested fix.** Add a test, like build_pipeline_test reading bank-format.md, that counts the `#define SND_DEVICE_KIND_` / `_TRANSPORT_` / `SND_SPEAKER_LAYOUT_` / `SND_SPATIAL_MODE_` / `SND_LATENCY_POLICY_` / `SND_OUTPUT_STAGE_` lines in contract/public/include/snd/types.h and compares each count with the table size. Alternatively, put a comment at each enum list in types.h naming output_profile_names.hpp as a table to extend.

**Verifier (corrected claim).** Narrower claim that holds: nothing in this package ties the sizes of the six name tables in buildtool/include/snd/buildtool/output_profile_names.hpp to the set of SND_* defines in types.h. The prescribed static_asserts (names.hpp:101-106) compare against the last value (e.g. SND_DEVICE_KIND_VIRTUAL + 1). Values can only be appended, so these work out to fixed numbers (18/14/7/3/4/4) and can never notice growth. A later contract change could append a value and update the contract tests' expected list, and names.hpp would still be out of date with no compile error and no failing buildtool test. The effect would be limited: the new name could not be authored, which is a clear error, and NameOf would return "". It would never produce a wrong bank.

Two parts of the finding are wrong:
(1) "No test catches an appended contract enum value" is false. The existing contract test contract_indep13_test, TypesHeaderDefinesAreExactlyFinals (contract/test/indep_contract13_test.cpp:625-659), scans types.h at run time. It fails on any SND_DEVICE_ / SND_SPEAKER_ / SND_OUTPUT_ / SND_SPATIAL_ / SND_LATENCY_ define it does not list. So the append itself cannot slip in unnoticed. What is missing is a pointer from that change to the names table.
(2) This is not a deviation from the brief. The brief (WP-09 brief:114) asks for static_asserts "against the SND_* maxima". types.h has no count macros: its only *_COUNT is SND_MEM_TAG_COUNT, which belongs to an unrelated enum. The implementation uses the only maxima that exist. platform/include/snd/platform/device_info.hpp:22-25 uses the same pattern.

**Verifier (evidence).** Reproduced the compile:
- `g++ -std=c++20 -Wall -Werror -Igrow -I.../contract/public/include -I.../buildtool/include grow.cpp` (the reviewer's grown copy of types.h adds `SND_DEVICE_KIND_SOUNDBAR 18u` and `SND_DEVICE_TRANSPORT_WIFI 14u`) printed COMPILED, rc=0. Output: /home/user/sonus-refute/scratch/wp09/verify-buildtool/grow.bin.
- Small inaccuracy in the evidence: grow.cpp's main() prints nothing. The text "compiled: grown enums not caught" must have come from the reviewer's shell.

Refuted the "no test" part by running it:
- I rebuilt contract_indep13_test with its runtime scan path INDEP13_TYPES_H pointed at the grown header (script /home/user/sonus-refute/scratch/wp09/verify-buildtool/build_i13.sh).
- `./i13grown --filter TypesHeaderDefinesAreExactlyFinals` FAILED with these messages:
  - indep_contract13_test.cpp:656: "types.h defines SND_DEVICE_KIND_SOUNDBAR = 18, which FINAL §1.1 does not list"
  - the same message for SND_DEVICE_TRANSPORT_WIFI = 14
  - :658: found.size() 102 vs 100
- With the real types.h (`./i13real`) the test passes. `ctest -R contract_indep13` passes 3/3 in the shipped build.

Other checks, by reading:
- types.h:403-563 has no count or maximum macros for these enums. The only one is SND_MEM_TAG_COUNT at :196.
- FINAL.md:271-273 lists "appended enum values" as a minor (allowed) change, so growth is a real possibility in principle.
- Neither TablesMatchTheContract (buildtool/test/output_profile_build_test.cpp:106-125) nor IndepOutputProfileBuild.EveryDocumentedNameMapsToItsContractValue (buildtool/test/indep_output_profile_test.cpp:226-258, 370-413) would notice an appended value. Both use fixed lists. This is confirmed.

Consequences, by derivation (not run end to end with a grown header):
- ReadMask (buildtool/src/output_profile_emit.cpp:29-62) reports "unknown deviceKinds name '...'; expected one of: ..." for a name it does not know.
- When transports or layouts are omitted, the mask is 0, which matches every value (emit.cpp:140-143). So a new transport or layout value is still matched, and no wrong bank can result.
- NameOf returns "" (names.hpp:123-130), and the header comment there documents this case as "a newer value".

The prefix counts in types.h today match the table sizes (SND_DEVICE_KIND_ 18, SND_DEVICE_TRANSPORT_ 14, SND_SPEAKER_LAYOUT_ 7, SND_SPATIAL_MODE_ 3, SND_LATENCY_POLICY_ 4, SND_OUTPUT_STAGE_ 4), and each prefix is unique, so the suggested count test is feasible.

**Verifier (severity).** minor

**Verifier (fixAdvice).** The smallest correct fix is test-only. Pass the path of types.h into buildtool_output_profile_test, the same way contract/test/CMakeLists.txt:45 passes INDEP13_TYPES_H. Then add one test to buildtool/test/output_profile_build_test.cpp that counts the `#define <prefix>` lines in types.h for each of the six prefixes and compares each count with the size of its table. All six counts match today.

Do not add count macros to types.h. That would be a contract change outside this package (FINAL/CONTRACTS), and it would itself fail contract_indep13 P3.

A comment-only alternative is a line at each of the six enum blocks in types.h saying "extend buildtool/include/snd/buildtool/output_profile_names.hpp and project-format.md". The names.hpp static_asserts can stay as they are.

Priority is low. The code follows the brief, the tables are correct for the current contract, and an append already fails contract_indep13_test. If the tables were left stale, the only effect would be a clear authoring error, never a wrong bank.
