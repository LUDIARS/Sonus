# WP-12: 反証の結果の原文

対象のコミット: 69964bd（基準 979a121。12 の分は 99e1bf1・5b3ee33・6eff46f・5315442・69964bd）。観点ごとに 1 人が差分と木を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語）。2026-12-05 に終わった。3 つの観点とも返り、落ちたものと確かめられなかった指摘は 0。指摘 18 件（重い 2 件: test-1 と docs-1）。反証で全部退けられたものは docs-5 の 1 件。

整理したものと統括の判断は `../STATUS.md` 5 節「12（設計書・README・受け入れのテストと報告）の反証の結果」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/wp12/`）にあって、ブランチには入れていない。

## 観点: report（受け入れの報告を木と照らす: 判定の言葉、結果の行、測った値、実機の確認表、依頼との違いの一覧、指示書の帳簿の点検）

### 確かめて問題が無かったこと

All runs were on 69964bd (code = 99e1bf1), on the worktree's Opus-off builds; see notChecked for what that excludes.

- **MinGW build:** I configured and built FINAL section 4 [mingw] in /home/user/sonus-refute/scratch/wp12/review-report/build-mingw (-j2). It finished with exit 0 at '[164/164] … api/libsonus.a'. There were exactly 2 warnings, both wasapi_notification_client.hpp:26 -Wnon-virtual-dtor, a class that already exists at 979a121. All 7 Windows sources compiled, among them wasapi_endpoint_info.cpp, wasapi_output_device.cpp and wasapi_notification_client.cpp. This matches section 3.
- **OS builds:** platform/CMakeLists.txt:35-55 builds the Apple sources only under APPLE and has no Android backend. The コンパイルのみ / 未確認 marks for Windows, Apple and Android are right.
- **Test names:** all 37 test names the report cites are registered in the Opus-on tool list, and every SND_TEST case it cites exists (SwitchesAreClickFree, SurroundRecipe, ShorterConfigLayoutsSoundAsBefore, the livelink v12 cases, the tool replay cases, physics_playback_test:391 w.ok).
- **Acceptance test:** 9/9 cases pass in gcc Debug, in Release, and under the CI condition (one core, no realtime priority). I read every assertion against brief section 1: the device callback once, the bank state, ramp timing and slope, maximum step, no silent blocks, query equals callback, OFF/AUTO, manual choice, the binaural lag plus path VOICE plus voices_binaural, the Bluetooth latency of exactly 0.18 + 0.04, unload falling back to the built-in profile with binaural kept, the old config being bit-identical, and SURROUND_FALLBACK then SURROUND_ACTIVE with the back channels louder.
- **UNVERIFIED( marks:** the brief's grep finds 33 marks. Every mark has a row in section 5 with the right file:line. The known missing mark at coreaudio_output_device.cpp around lines 289-292 has its row (line 242). The constants marked unverified are indeed absent from the local MinGW headers.
- **praesidium.json:** 192 units, no duplicates, none missing. Every changed translation unit has a unit except ios_audio_session.mm, which is expected.
- **Domains:** all 170 files added since 979a121 match a spec/domains pattern, and .anatomia/layers.json:113 has the outputProfiles glob.
- **Other bookkeeping:** the NOT_IMPLEMENTED grep is empty. In CONTRACTS.md the head lines read 1.3 / 2.2 / 1.2, the 契約 1.3 section is the last level-2 section, section 7 has the 1.3 rows, and no 「§7 へ移す」 marker is left.
- **Praesidium:** I ran Revisor 89ebdab with --base 979a121. Its result line matches section 4 verbatim apart from durationMs.
- **Struct sizes:** 184 / 168 / 96 / 40 / 16 / 16 / 7 and 10 pointers, checked with my harness and against contract13_test.cpp:162-215.
- **Load measurements:** I ran the brief's command 3 times. The load average was 5.95-7.46 throughout, because other agents were working, so the timings sit 0-20 % above the report's and the wall-clock maxima are higher. Every deterministic number matches exactly: the SIMD path sse2, BinauralStateBytes 640/1152/2176, kernelPeak 24 against cap 24, allocations of +4352 / +10496 / +2840 bytes with 463 / 456 calls, overshoot +0.02826 / +0.01828, the 50 Hz figures -22.14 / -6.86 dB, 1 kHz -0.04 dB, and the bursts 24.00 → 13.61 / 18.56. The budget assertions pass. The numbers in D-230 and D-236 are copied correctly from report section 7.
- **README program:** sonus_device_info compiles with -Wall -Wextra -Wconversion -Wsign-conversion. With an ALSA null PCM it prints exactly the line quoted in section 3.
- **Deviation lists:** section 2.1 covers all 11 points of the proposal's section 2, and section 2.2 covers all 12 rows of HANDOFF section 7.
- **Section 6:** 6.1 covers the gaps in FINAL section 6, 6.2 has O1-O15 with the right defaults, and 6.3 has the three FINAL 1.6 items.
- **Section 8:** the commits listed for code changed for Praesidium (c731ee4, 540e993, c64daae, 5b5edbf, 49567ba, 57b622e, 213b8b8) exist and do what the report says.

### 確かめていないこと

- **Other configurations:** I did not build clang-18, ASan/UBSan or TSan, so the result lines for those (including the clang physics_playback_test failure and the TSan 1250 s) and the 100 / 120 repetition counts were not rerun.
- **Opus:** no Opus-on build was possible because the third_party/opus submodule is not checked out. I relied on the orchestrator's saved lists for the counts. The acceptance tone is PCM, so Opus should not affect the measured path.
- **Idle-machine timings:** I could not get the machine idle (load average 5-7.5), so I cannot confirm or refute the absolute timing values in section 7 / D-230 / D-236 beyond 'consistent under load'.
- **Mutation table:** I did not rebuild a mutated core to check the mutation numbers (report lines 406-410). My model of the committed fit gives a 1.31-1.40 dB residual for the gain-linear mutation, which agrees with the report's 1.3634.
- **Reference Praesidium run:** not rerun (about 18 minutes, and it needs a modified copy), so the 203 / passed figures come from the report.
- **Apple and real devices:** no Apple sources and no real hardware here.
- **Out of my lens:** README and design.md content was not checked, except the device-info program.
- **Dropped findings (2, minor):**
  - Section 8's list of commits that only registered units omits 191e89d (01), ee7c17f (06) and a29e669 (11).
  - The file counts on line 165 do not add up: it says 169 added files plus the report and the test, but 979a121..69964bd has 170 added in total.
- **Memory:** nothing new to save; no memory notes bear on this task.

### 指摘 report-1: The acceptance report's ramp slope and residual numbers do not come from the committed acceptance test

- 重さ（指摘した側）: major
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:393
- 反証の側の判定: confirmed、重さ minor

**Claim.** Row 39 and the table in section 7.5 (lines 393-394) say: down ramp slope -0.3197 dB/block, largest distance from the line 0.0673 dB; up ramp distance 0.0178 dB. Row 39 says '直線からのずれは最大 0.067 / 0.018 dB'. The test at 99e1bf1 (tests/integration/device_profile_acceptance_test.cpp has not changed since then, up to 69964bd) prints slope -0.3200 and a distance of 0.0069-0.0072 dB going down, and 0.0055-0.0057 dB going up. That is about 10 times smaller than the report and the same in every run. reports/WP-12.md:36 and :38 give the same wrong numbers. So the report contains measured values that the tree does not produce.

**Evidence.** I ran build/tests/integration/integration_device_profile_acceptance_test 10 times (gcc Debug), 15 times with --filter DeviceChange under `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`, and 10 times on the build-rel binary. Every run printed `acceptance: down ramp 38 blocks (202.67 ms) slope -0.3200 dB/block residual 0.0069|0.0072 dB; settled -12.0000 dB` and `up ramp 47 blocks (250.67 ms) slope 0.2560 dB/block residual 0.0055|0.0056|0.0057 dB`. The value 0.0673 never appeared, and -0.3197 never appeared. Derivation: FindRamp (test :306-342) fits only the inner blocks, which for a ramp that is straight in dB gives slope -12/37.5 = -0.3200 exactly (model in /home/user/sonus-refute/scratch/wp12/review-report: inner fit slope -0.3200 with a distance of about 0). A fit over all blocks, end blocks included, gives slope about -0.3198 and a distance of 0.009-0.037 dB in the same model. That method matches the report's numbers, but the report's own row 122 says it was not used. The tone is PCM (test :106 `loadForm: pcm`), so the Opus-off builds here do not change this path. The other printed values match the report: lag 32 frames (0.667 ms), delay 0.209999999 s, largest step 0.020370 with ratio 1.0005. Two values vary from run to run and the report does not say so: the unload block-to-block change was 7.6876 dB in 8 of 10 runs and 7.9324 / 8.0326 in the others; the surround back-channel energy was 93.0510 in 6 runs and 93.1883 in 4.

**Reproduction.** for i in $(seq 10); do /home/user/sonus-refute/wt/wp12/build/tests/integration/integration_device_profile_acceptance_test | grep ^acceptance; done | sort | uniq -c

**Suggested fix.** Rerun the committed test and copy its printouts into row 39, section 7.5 and reports/WP-12.md: slope -0.3200 / 0.2560, distance about 0.007 / 0.006 dB. Give the unload step (7.69-8.03 dB) and the surround energy (93.05-93.19) as ranges over several runs. Check again whether the mutation numbers in the table at lines 406-410 came from the committed test.

**Verifier (correctedClaim).** Confirmed. I also found where the wrong numbers come from. The committed acceptance test (tests/integration/device_profile_acceptance_test.cpp; unchanged since 99e1bf1, and 99e1bf1..69964bd touches only documents) always prints these values:
- down ramp: slope -0.3200 dB/block, residual 0.0069 or 0.0072 dB
- up ramp: slope 0.2560 dB/block, residual 0.0055 to 0.0057 dB

The report says something else in three places:
- spec/interface/acceptance/device-adaptive-audio.md:39 ('直線からのずれは最大 0.067 / 0.018 dB')
- the same file :393-394 (-0.3197 dB/block, 0.0673 dB, 0.0178 dB)
- spec/handoff/device-adaptive-audio/reports/WP-12.md:36 and :38

Those are the numbers you get by fitting the line over ALL ramp blocks, end blocks included. The committed code does not do that (test :320, 'fitted through the inner blocks'), and the report's own row :122 says it was not done ('直線は両端のブロックを除いて当てはめた'). So the report contradicts itself, and three measured values in it cannot be produced from the tree.

The conclusion is not affected. The real residuals are about 10 times smaller and the checks stay well inside their limits, so the judgement '確認済み（モックの機器）' in row 39 still holds.

A narrower side point, also reproduced: two other single values in 7.5 change from run to run, and the report does not say so.
- unload block-to-block change (:398): 7.6876 or 8.0326 dB here; the reviewer also saw 7.9324
- surround back-channel energy (:399): 93.0510 or 93.1883; the report gives 93.19

**Verifier (evidence).** 1. Commands I ran, outputs counted with sort | uniq -c:

1a. Debug build, 6 runs of build/tests/integration/integration_device_profile_acceptance_test:
- down: 'slope -0.3200 dB/block residual 0.0069 dB' ×4, '0.0072' ×2
- up: 'slope 0.2560 dB/block residual 0.0055' ×1, '0.0056' ×1, '0.0057' ×4
- unload block-to-block change 7.6876 ×3, 8.0326 ×3
- surround energy BL/BR 93.0510 ×4, 93.1883 ×2
- lag 32 frames, delay 0.209999999 s and step ratio 1.0005 were the same in every run, as the report says.

1b. CI condition (setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0 ... --filter DeviceChange), 8 runs: down -0.3200 with residual 0.0069/0.0072, up 0.2560 with residual 0.0055/0.0057.

1c. build-rel, 8 runs: same values.

1d. -0.3197, 0.0673 and 0.0178 never appeared in any of these runs.

2. Opus off does not matter here. The tone is `loadForm: pcm` (test :103), and SND_CODEC_OPUS_ENABLED appears only in codec/src (grep).

3. Code is the same as at 99e1bf1: `git diff 99e1bf1 69964bd --name-only` lists only README.md, spec/architecture/design.md, spec/interface/CONTRACTS.md, the acceptance report and handoff files.

4. Where the report's numbers come from. I compiled a copy of the committed test, /home/user/sonus-refute/scratch/wp12/verify-report/variant.cpp, linked against the prebuilt build/ libraries; the binary is variant in the same directory. It runs FindRamp twice on the same captured audio: once with the committed inner-block fit, once with a fit over all blocks [first, last]. Output over 6 runs:
- 'variant inner: down slope -0.3200 residual 0.0069|0.0072 | up slope 0.2560 residual 0.0055-0.0057'
- 'variant ALL-blocks: down slope -0.3197 residual 0.0673|0.0724 | up slope 0.2560 residual 0.0103|0.0173|0.0178'

The all-block fit gives exactly the report's -0.3197, 0.0673 and 0.0178. That method contradicts test :320 and report row :122.

5. Mutation table (:406-410), not run, checked with a Python model only. A ramp that is linear in gain, fitted over the inner blocks, gives slope -0.3015 / 0.2385 and residual 1.37 / 1.37 dB. That is consistent with the report's -0.3015 / 0.2385 / 1.3634 / 1.3682. An all-block fit would give -0.3042 / 0.2404 and about 1.53-1.55 dB. So those mutation numbers look like the committed method; I see no evidence against them.

6. The worktree was not modified: `git status --short` is empty. I only wrote into my scratch directory.

Severity: minor, not major as the reviewer said. It is a real defect under the owner's rule, because the measured values do not match the tree and the document contradicts itself. But no judgement word or acceptance conclusion changes: the real values are smaller and pass the same < 0.1 dB and ±2 % slope checks. The fix is to change the text only.

**Verifier (fixAdvice).** Change the text in two documents:

1. spec/interface/acceptance/device-adaptive-audio.md
- Line 39: replace '最大 0.067 / 0.018 dB' with '最大 0.007 / 0.006 dB' (0.0069〜0.0072 / 0.0055〜0.0057).
- Line 393: write 傾き −0.3200 dB/ブロック and ずれ最大 0.0069〜0.0072 dB.
- Line 394: write ずれ最大 0.0055〜0.0057 dB. Optionally write 落ち着いたあと −0.0000 the way the test prints it.

2. spec/handoff/device-adaptive-audio/reports/WP-12.md
- Lines 36 and 38: the same values.

Optionally, at lines 398-399 (and the matching lines of WP-12.md):
- give the unload block-to-block change as a range over several runs (about 7.69〜8.03 dB)
- give the surround energy as about 93.05〜93.19
- note that both depend on when the render-ahead runs; the test checks neither tightly.

Do not change the test. Its inner-block fit is the method the report describes in row 122. The mutation table needs no change: a model consistent with the committed fit matches it (not re-run).

### 指摘 report-2: Items that STATUS.md section 5 and HANDOFF.md section 6 assign to the acceptance report are missing from it

- 重さ（指摘した側）: major
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:99
- 反証の側の判定: confirmed、重さ minor

**Claim.** The deviation list (section 2) and the gap and owner-decision lists (section 6) leave out several items that the handoff documents tell this report to carry. (a) STATUS.md:160 says the 3rd-order Lagrange interpolation loses high frequencies depending on direction (16 kHz: up to 4.6 / 3.2 / 0.2 dB at 44.1 / 48 / 96 kHz, a 3 dB wobble for a slowly moving source sideways) and ends with 'D-236 と受け入れの報告（12）に書く'. The point is in neither the report nor D-236 (CONTRACTS.md:625). (b) STATUS.md:286-291, headed 'D-237 と受け入れの報告に書く', lists the far-ear mid-band dip during a PAN/binaural switch (about 18 dB at 1 kHz, 45 degrees), the step when a held-back late chunk is released being about 1.4 times larger with binaural, and voice_limit / voices_binaural / voices_full being 0 on the virtual-speaker path. None of the three is in the report; only the virtual-speaker level is. (c) STATUS.md:472, R-4: `OpenStream()` returns on a `CheckedMul` overflow without `ReleaseStream()` (wasapi_output_device.cpp:300), marked '最後の報告に書く'. It is absent. (d) STATUS.md:360-363 lists problems that predate this task, marked '最後の報告に書く'. `null` for a required number of other kinds passes as 0; `effects: null` is an error while `sends: null` passes; `sends: "string"` is silently ignored; bank-format.md 8.4 does not say that overlapping column arrays are refused. All are absent, although rows 112 and 114 do carry other pre-existing items from the same kind of note. (e) STATUS.md:172 records an owner decision about main. Taking main 608b615 into the branch deletes `.github/workflows/ci.yml` and makes `praesidium.json` conflict, and the owner decides whether to take it and whether to check it by Revisor's review instead of CI. Row 120 mentions only the Praesidium base and writes '—' under what the owner can change. Section 6.2 does not list the decision. (f) HANDOFF.md:158 lists '32 ビットのビルドと実行' as never checked. The report has no 未確認 entry for it, and its sizes are stated for LP64 only.

**Evidence.** grep in the report for the following found nothing: 'Lagrange|16 kHz', 'へこ', '1.4 倍', 'voice_limit', 'R-4|CheckedMul', 'amountDb|sends', 'ci.yml.*消|ぶつか', '32 ビット'. The only 'ci.yml' match (line 127) concerns CI jobs. Sources: STATUS.md:160 ('D-236 と受け入れの報告（12）に書く'), STATUS.md:286 ('D-237 と受け入れの報告に書く'), STATUS.md:360 and :472 ('最後の報告に書く'), STATUS.md:172 ('取り込むかどうか…はオーナーが決める'), HANDOFF.md:158.

**Reproduction.** cd /home/user/sonus-refute/wt/wp12 && grep -n 'Lagrange\|へこ\|1.4 倍\|R-4\|amountDb\|32 ビット' spec/interface/acceptance/device-adaptive-audio.md  (no output)

**Suggested fix.** In 2.3 or 6.1, add rows that quote STATUS.md:160 (and put the same in D-236), STATUS.md:288 / :290 / :291, STATUS.md:472 (R-4, wasapi_output_device.cpp:300), and the STATUS.md:361-362 list. In 2.3 and 6.2, add 'main（608b615）の取り込み: 取り込むと ci.yml が消え praesidium.json がぶつかる。取り込むか、取り込んだあとの検証を Revisor の審査で行うかはオーナーが決める'. Add '32 ビットのビルドと実行: 未確認' to 6.1 and 1.

**Verifier (correctedClaim).** All six omissions are real at 69964bd. The acceptance report (spec/interface/acceptance/device-adaptive-audio.md) is missing:
(a) the direction-dependent 16 kHz loss from 3rd-order Lagrange interpolation. D-236 does not have it either; only the code comment in dsp/include/snd/dsp/binaural.hpp:56-61 does.
(b) three D-237 caveats: the far-ear mid-band dip during a PAN/binaural switch, the step about 1.4 times larger when a held-back late chunk is released, and voice_limit / voices_binaural / voices_full being 0 on the virtual-speaker path. D-237 (CONTRACTS.md:626) has the dip and the zeros but not the 1.4 times step. The report has none of the three.
(c) R-4 (wasapi_output_device.cpp:300).
(d) the problems from before WP-09 in STATUS.md:361-362.
(e) the main 608b615 merge decision. Row 120 writes '—' under what the owner can change, and 6.2 does not list it.
(f) '32 ビットのビルドと実行' as 未確認. The basis for (f) is stronger than the reviewer said. NEXT-SESSION.md section 5 ('この作業で足した条件') makes it an acceptance condition that every HANDOFF.md section 6 item be written as 未確認 in WP-12's report, and 32-bit is the only section 6 item left out.
No judgement word in the report is wrong because of these omissions. They are gaps in what the report records, not claims of more than was checked.

**Verifier (evidence).** Everything was checked on the worktree at 69964bd. Output is saved in /home/user/sonus-refute/scratch/wp12/verify-report/grep-results.txt.

1. Absence in the report. grep counts in the report: Lagrange 0, '16 kHz' 0, へこ 0, '1.4 倍' 0, voice_limit 0, R-4 0, CheckedMul 0, amountDb 0, sends 0, ぶつか 0, '32 ビット' 0.
   - The one ci.yml hit, line 127, is about the CI jobs.
   - LP64 appears at :340 and :383, so 32-bit is never claimed.
   - In the D-236 row (CONTRACTS.md:625), grep for Lagrange gives 0.
   - The D-237 row (:626) contains へこむ and voice_limit, but not '1.4 倍'.

2. The handoff documents assign these items to the report. All of the text below was already in 5e01061, before WP-12 started. `git log -S` gives commits 83a5abc, 6ed5afb, f900ffa, 0c24223 and e5d65a8, and `git show 5e01061:...STATUS.md` matches 6 lines.
   - STATUS.md:160 ends 'D-236 と受け入れの報告（12）に書く'.
   - STATUS.md:286 is headed '誤りではないが知っておくこと（設計どおり。D-237 と受け入れの報告に書く）', followed by the items at :288-291.
   - STATUS.md:360 is headed '09 の前からあること（09 では直さない。最後の報告に書く）'.
   - STATUS.md:472 is 'R-4 … 03 では直さない。最後の報告に書く'.
   - STATUS.md:172, under 'オーナーに決めてもらうこと', says '…最後の報告でこの点を知らせる。取り込むかどうか…は、オーナーが決める'. STATUS.md:106 has the facts (ci.yml deleted, praesidium.json regenerated by sync_ledger.mjs).
   - HANDOFF.md:158 is 'MSVC / clang-cl でのビルド、32 ビットのビルドと実行…'.
   - NEXT-SESSION.md section 5 says 'この環境で確かめられないもの（HANDOFF.md 6 節）は、12 の報告に「未確認」と書く'.
   - prompts/b-implementer-WP-12.md says the deviations list must include 'the decisions recorded in STATUS.md section 5 after 2026-12-03'.

3. Is the acceptance report the right home? STATUS.md:83 separates '12 と最後の報告', so for (c) and (d) the words '最後の報告に書く' could also mean the orchestrator's final report. The implementer read them as this report, though. Other items carrying the same phrase are in it: R-5 (STATUS:473) in row 105, QueryBanks (STATUS:427) in row 114, and the old DAZ dependencies (STATUS:428/459) in row 112. So R-4 and the WP-09 list are left out inconsistently. For (a) and (b) the text says 受け入れの報告 explicitly. reports/WP-12.md also mentions none of the six items (grep: 0 hits).

4. The items still hold in the tree. I worked this out by reading the code; nothing was run.
   - R-4: wasapi_output_device.cpp:300 reads `if (!base::CheckedMul(bufferFrames, channels, &samples)) return false;` with no ReleaseStream(). It is the same line at 979a121:298.
   - WP-09 items: build.cpp:2113 only checks that `Find("amountDb")` is not nullptr, and Project::Num (project.cpp:510-512) returns the default for null, so `amountDb: null` becomes 0. build.cpp:1330 skips `sends` silently when it is not an array. build.cpp:1348-1349 reports an error when `effects` is not an array.
   - bank-format.md section 8, item 4 (around line 808) still says nothing about refusing overlapping column arrays.
   - 32-bit is genuinely unchecked: contract13_test.cpp:259 guards the size static_assert with `#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFu`.

My severity is minor, not major. The facts are all recorded elsewhere on the branch (STATUS.md, D-237, binaural.hpp). No 確認済み or verdict is affected. The report already qualifies the sizes as LP64 and says x86-64. The most material gaps are (f), where one item required by an acceptance bullet is missing, and (e), where an owner decision is unlisted and row 120 writes '—'.

**Verifier (fixAdvice).** Documents only; no code changes. All of these go in spec/interface/acceptance/device-adaptive-audio.md unless stated otherwise.

(e) In 2.3, add a row 'main（608b615）の取り込み'.
- Content: taking main into the branch deletes `.github/workflows/ci.yml` and makes `praesidium.json` conflict (it is regenerated by tools/augur/sync_ledger.mjs). The default is not to take main.
- What the owner can change: whether to take main, and whether to check the result by Revisor's review instead of CI.
- Replace the '—' in row 120 with a pointer to the new row, and add the item to the 'ほかに' list at the end of 6.2.

(f) Add '32 ビットのビルドと実行: 未確認' to 6.1, and to the 未確認 examples in the header table. Optionally, add a row to the section 1 table for the NEXT-SESSION.md section 5 condition that every HANDOFF.md section 6 item is written as 未確認.

(c) and (d) Add rows to 2.3, like rows 112 and 114, for problems from 979a121 that were left unfixed:
- R-4: OpenStream() returns on a CheckedMul overflow without ReleaseStream() (wasapi_output_device.cpp:300; it happens before anything is published, so S2 holds).
- The STATUS.md:361-362 list: a null required number of other kinds passes as 0; `effects: null` is an error while `sends: null` passes; a `sends` string and `values: null` are ignored silently; bank-format.md section 8, item 4 does not say that overlapping column arrays are refused.

(a) and (b) In 6.1, or in a short '知っておくこと' list, add:
- the Lagrange loss at 16 kHz: up to 4.6 / 3.2 / 0.2 dB at 44.1 / 48 / 96 kHz, and about a 3 dB wobble for a source moving slowly sideways;
- the far-ear dip during a PAN/binaural switch (about 18 dB at 1 kHz, 45 degrees, roughly 500-1500 Hz, no click);
- the release step of a held-back late chunk being about 1.4 times larger with binaural;
- voice_limit / voices_binaural / voices_full being 0 on the virtual-speaker path.

Also add the Lagrange sentence to the D-236 row of CONTRACTS.md, and optionally the 1.4 times step to D-237.

### 指摘 report-3: Section 3 counts are wrong: registered is 354 / 439, and the 'run' figure includes the skipped test

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:132
- 反証の側の判定: confirmed、重さ minor

**Claim.** The report says gcc '登録 355、実行 353。スキップ 1、無効 1' (and '同上' for clang, the two sanitizers and Release) and tool-core '登録 440、実行 435。スキップ 1、無効 4'. The Opus-on test lists of this code have 354 and 439 tests, with the disabled tests included in those totals. ctest's 'out of N' excludes disabled tests but includes skipped ones. So 353 = 352 run + 1 skipped, and 435 = 434 + 1 skipped. The registered counts are therefore 1 too high, and the run counts include the skipped test. The reason given for the disabled tests (line 148, '直す前の欠陥を残したもの') is not the reason in CMake. The CMake comment is 'run per defect below': the umbrella binary is disabled because each of its cases is registered as its own test, and those tests run and pass in the 353 / 435.

**Evidence.** /home/user/sonus-refute/scratch/wp12/orchestrator/ctest-N-opus-on-gcc.txt ends with 'Total Tests: 354' and lists '#301: buildtool_indep_s7_defects_test (Disabled)'. ctest-N-opus-on-tool.txt ends with 'Total Tests: 439' and lists 4 '(Disabled)'. A ctest run here with -R 'platform_device_play_test|buildtool_indep_s7_defects_test|contract_test$' printed '100% tests passed, 0 tests failed out of 2' for 3 selected tests (1 passed, 1 Skipped, 1 Disabled): skipped tests are counted in N, disabled tests are not. buildtool/test/CMakeLists.txt:58 and tool/test/CMakeLists.txt:61/:97/:122 say '# run per defect below' / '# per test below'.

**Reproduction.** ctest --test-dir /home/user/sonus-refute/wt/wp12/build -R 'platform_device_play_test|buildtool_indep_s7_defects_test|contract_test$'

**Suggested fix.** Write '登録 354、うち無効 1。ctest の母数 353 = 実行 352 + スキップ 1' (tool: '登録 439、無効 4、母数 435 = 実行 434 + スキップ 1'). Give the disabled reason as in CMake: the umbrella binary is disabled and each defect runs as its own CTest test.

**Verifier (correctedClaim).** The finding holds on both points. spec/interface/acceptance/device-adaptive-audio.md:132 and :137 give the registered counts as 355 and 440. The tree registers 354 tests (gcc Debug, Release, clang and the sanitizer builds) and 439 tests (tool core). ctest's 'out of N' leaves out disabled tests but counts skipped ones. So 353 = 352 tests that ran + 1 skipped, and 435 = 434 + 1 skipped. The '実行 353 / 435' figures therefore include the skipped test, and '登録' is 1 too high in both rows; the report seems to have added the skipped test twice. The result lines quoted as 'out of 353' / 'out of 435' are correct. The reason given for the disabled tests is also wrong. The report (:148, and '同じ理由' at :149) says they are disabled because they keep the defects from before the fix. CMake says otherwise: each umbrella binary is disabled because its cases run as separate CTest tests ('# run per defect below' / '# per test below'). Those cases are among the 353 / 435 and they pass. tool_indep_s7_live_hang_test is not a defects file at all.

**Verifier (evidence).** All of this was run against the fixed worktree at 69964bd unless marked.
(1) Registered counts. `ctest --test-dir build-rel -N` prints 'Total Tests: 354', and `ctest --test-dir build -N` (tool core) prints 'Total Tests: 439'. Both test-name lists match the orchestrator's Opus-on lists exactly (`diff` printed no differences for gcc/rel and for tool). No test is registered only when Opus is on: codec/test/CMakeLists.txt:10-13 and tests/integration/CMakeLists.txt:47-49 register the Opus tests in every configuration. No test CMake file depends on SND_SANITIZE, the compiler or the build type, so 354 also holds for the clang, sanitizer and Release rows marked '同上'.
(2) How ctest counts. `ctest --test-dir build-rel -R 'platform_device_play_test|buildtool_indep_s7_defects_test|contract_test$'` selected 3 tests (1 Passed, 1 '***Skipped', 1 '***Not Run (Disabled)') and printed '100% tests passed, 0 tests failed out of 2'. So N includes the skipped test and leaves out the disabled one.
(3) Full suite. `ctest --test-dir build-rel -j2` (Opus off; output in /home/user/sonus-refute/scratch/wp12/verify-report/rel-full-run.txt) showed progress up to '354/354', then '100% tests passed, 0 tests failed out of 353'. 'did not run' listed exactly '34 - platform_device_play_test (Skipped)' and '301 - buildtool_indep_s7_defects_test (Disabled)'. So 354 = 352 passed + 1 skipped + 1 disabled, with N = 353. Only three tests can skip on Linux (SKIP_RETURN_CODE 77 at platform/test/CMakeLists.txt:41, :51 and :98). The two ALSA tests passed here, so 'スキップ 1' is right. The tool-core numbers are derived, not run: 439 − 4 disabled = 435 = 434 + 1 skipped. That matches the report's own 'out of 435' and STATUS.md:1002.
(4) Disabled reason. buildtool/test/CMakeLists.txt:58, tool/test/CMakeLists.txt:61, :97 and :122 carry the comments '# run per defect below' / '# per test below', and the same comments were already there at 979a121. The case runs as its own test #302 (buildtool_indep_s7_Defect_ReadPatchChunkAcceptsOutOfRangeIndices), which passed. Running the disabled umbrella binary directly also passes ('1 test(s) run, 0 failed', rc=0). tool/test/indep_s7_live_hang_test.cpp:1-4 is a replay-hang test, and its cases are registered as tool_indep_s7_live_hang_small and tool_indep_s7_live_Defect_ReplayOfAHugeBlockNumberDoesNotEnd (tool/test/CMakeLists.txt:98-100). So '同じ理由' is wrong for it.
(5) Severity. The brief (WP-12-docs-acceptance.md:112-113) asks for 'counts of tests run / passed / skipped per configuration', and the prompt (b-implementer-WP-12.md:32) says every skipped or disabled test is listed with its reason. The report's arithmetic is off by one and the disabled reason is not the real one. It hides no failure, and every pasted result line is correct. Minor.

**Verifier (fixAdvice).** Change only the last column of spec/interface/acceptance/device-adaptive-audio.md:132 and :137.
- :132: '登録 354（うち無効 1）。ctest の母数 353 = 実行 352 + スキップ 1'
- :137: '登録 439（うち無効 4）。母数 435 = 実行 434 + スキップ 1'
The rows marked '同上' can stay as they are.
At :148-149, replace the reason with the one in CMake. Each of the four umbrella binaries (buildtool_indep_s7_defects_test, tool_indep_s7_live_defects_test, tool_indep_s7_live_hang_test, tool_indep_s7_defects_test) is disabled because each of its cases is registered and run as its own CTest test (`--filter`). Those tests are among the 353 / 435 and pass. Keep the note that this has been so since 979a121.
No code or test change is needed.

### 指摘 report-4: Required measurements are missing: binaural kernel cost, snd_config sizes, and the analysed-file count for the branch itself

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:363
- 反証の側の判定: confirmed、重さ minor

**Claim.** Brief section 4.7 asks for the binaural kernel cost, the state bytes, and the struct and config sizes. (1) The report and D-236 give per-voice cost only from core_binaural_load_test. The kernel cost that dsp_test prints, and that was in the cited command ('binaural quality 0/1 … us per voice-block'), appears nowhere. (2) Section 7.4 gives no snd_config size. It says only that output_downmix ends at sizeof. The sizes are 1.3 = 424, pre-1.3 = 408, 1.2-host = 384, 1.2 = 368, 1.1 = 344, 1.0 = 336. (3) The 'files analysed by one inspection' number (203, line 188) was measured on the reference copy, in which the 7 Tela-related files are reverted and 6 units removed. The brief asks for the branch's own count, which by its formula (changed units + changed headers) is 149 + 65 = 214. Both are under 240, so the conclusion stands, but the report does not give the branch's number.

**Evidence.** dsp_test notes from my build-rel runs (load 6-7): 'binaural quality 0, 1-ch input … 8.74 us per voice-block … state 640 bytes', 'quality 1, 1-ch … 19.70 us', and in the second run 8.58 / 19.68 us. grep for 'voice-block|quality' in the report finds only the listening rows. Harness /home/user/sonus-refute/scratch/wp12/review-report/harness/sizes.cpp printed 'sizeof snd_config 424 pre13 408 cfg12host 384 cfg12 368 cfg11 344 cfg10 336' and 'info 184 report 168 state 96 binaural 40 event 16 desc 16 callbacks 56 outdev 80'; the struct sizes the report gives are correct. A python count over `git diff --name-status 979a121 69964bd` found 150 changed .cpp/.mm files, 149 with a unit (the .mm has none), and 65 changed headers.

**Reproduction.** grep 'binaural quality' /home/user/sonus-refute/scratch/wp12/review-report/load-run1.txt; /home/user/sonus-refute/scratch/wp12/review-report/harness/sizes

**Suggested fix.** Add the dsp_test kernel cost (BASIC / PINNA, mono / stereo input, average and worst) to 7.1 and D-236. Add the snd_config sizes to 7.4. Give the branch's count (about 214 by the brief's formula) next to the reference run's 203.

**Verifier (correctedClaim).** The finding holds. The brief (WP-12-docs-acceptance.md §4 item 7 and §5) asks for numbers that the acceptance report leaves out, and the documents do not say anywhere that they were left out. Two small corrections.

(1) Binaural kernel cost. The brief asks for "binaural CPU per voice … kernel cost and state bytes". dsp_test's `Binaural.Cost` prints that cost, and it is in the brief's own ctest command. It appears nowhere: not in report §7.1, not in D-236 (which cites "`dsp_test` の記録" but takes only the state bytes from it), not in reports/WP-12.md. The report has no cost for BASIC quality at all. The 17.02 µs per voice is the per-voice increase measured inside the render by core_binaural_load_test, which the brief lists as a separate item.

(2) Config sizes. §7.4 gives the struct sizes correctly but no `snd_config` size, only the rule "output_downmix ends at sizeof". The missing numbers are 424 (1.3) and 408/404 (the layout just before 1.3). The 1.2-host layout, 384, does appear in the report, in §6.3 and O11. Correction: the 1.0/1.1/1.2 sizes (336/344/368) were not changed by this task and are not strictly required.

(3) Files one inspection analyses. The report gives only the reference copy's nativeUnits, 203, and that copy has the Tela changes reverted. The branch's own count is not given. Correction: Praesidium's own count for the branch is 216, not the reviewer's 214 from the brief's formula. It is 150 selected units (149 changed .cpp/.c files plus buildtool/test/buildtool_test.cpp, which is in scope because its praesidium.json entry changed) plus 66 header jobs (65 headers; snd/version.h is compiled with two units) plus 0 fragments. Of those 216, 6 Windows/Apple units would be skipped on Linux, so 210 would be analysed if the Tela headers were present. 210 − 6 Tela units − 1 tool/ui header = 203, which matches the reference run. Both numbers are below 240, so the report's conclusion stands.

**Verifier (evidence).** (1) Sources: dsp/test/binaural_test.cpp:943-975 (`SND_TEST(Binaural, Cost)`) prints "binaural quality %u, %u-ch input … us per voice-block (worst …) … state %zu bytes". I ran /home/user/sonus-refute/wt/wp12/build-rel/dsp/test/dsp_test --filter Binaural.Cost (load average about 2.2). Output: quality 0 mono 8.74 µs (worst 36.00), quality 0 stereo 8.97 µs (26.76), quality 1 mono 20.84 µs (351.79), quality 1 stereo 24.39 µs (994.22), path sse2, state 640 bytes. These match the reviewer's load-run1/2/3.txt lines 669-672 (8.58-8.91 / 19.68-23.33 µs). In the report, `grep -n カーネル` finds only lines 360 and 364, about the virtualiser kernels and kernelPeak, and `grep "dsp_test"` finds only lines 345-346, the SIMD path and the command. D-236 (CONTRACTS.md:625) gives no kernel cost. reports/WP-12.md:84-90 gives none either.

(2) Sources: contract/test/contract13_test.cpp:162-181 pins 184/168/96/40, but for snd_config only `offsetof(output_downmix)+4 == sizeof` (:260). The number 424 is pinned only in indep_contract13_test.cpp:235 and indep_config13_test.cpp:175. I compiled the reviewer's sizes.cpp against contract/public/include and api/compose and ran it (scratch/wp12/verify-report/sizes): "sizeof snd_config 424 pre13 408 cfg12host 384 cfg12 368 cfg11 344 cfg10 336 / info 184 report 168 state 96 binaural 40 event 16 desc 16 callbacks 56 outdev 80". Report §7.4 (lines 383-387) has no snd_config number. 384 appears at lines 324 and 340. 424 and 408 appear nowhere in the report (grep).

(3) Sources: Revisor native.mjs:25-27 says UNIT_LIMIT counts "units, header jobs and the units compiled for changed fragments", checked at :1456 (selected + jobs + fragments); scan.mjs:60 sets nativeUnits = checks that were run. I copied Revisor 89ebdab to scratch/wp12/verify-report/revisor-copy, added only a JSON dump just before the limit check, and ran `node revisor-copy/src/praesidium/cli.mjs --repo /home/user/sonus-refute/wt/wp12 --base 979a121`. It gave the same error line as the real run (durationMs 2430). count.json: selected 150 (149 cpp + 1 c; buildtool_test.cpp comes in through reviewedPaths → reconfiguredNativeUnits, files.mjs:257-270; ios_audio_session.mm has no unit), jobs 66 (65 unique headers, version.h twice), fragments 0, total 216. That includes 6 platform/windows|apple units and 6 Tela units, and one header job is tool/ui/include/snd/tool/ui/views.hpp. `git diff --name-status 979a121 69964bd` gives 150 changed units (including the .mm) and 65 changed headers. The report gives 203 only under "Tela の単位を除いた参考の実行" (line 188).

**Verifier (fixAdvice).** Change only the documents, in three places:
(a) Add one line to §7.1 of the acceptance report and to the D-236 row of CONTRACTS.md: the dsp_test `Binaural.Cost` kernel cost per voice-block at 48 kHz / 256 frames, SSE2, Release. Give BASIC mono and stereo and PINNA mono and stereo, each with mean and worst. Copy the values from the implementer's own run of the brief's ctest command; on this machine they are about 8.6-8.9 / 8.8-9.0 µs and 19.7-20.8 / 20.1-24.4 µs.
(b) In §7.4 add `sizeof(snd_config)` = 424 on LP64 (output_downmix ends at 424; pinned by indep_contract13_test.cpp:235). Also add the two accepted earlier layouts: pre-1.3 408/404 and 1.2-host 384/380.
(c) Next to the reference run's 203 in §4, give the branch's own count: 216 files at the limit check (150 units, including 1 whose praesidium.json entry was changed, plus 66 header jobs, plus 0 fragments). Note that 6 of these are Windows/Apple units that Linux would skip, so 210 would be analysed. Say that this is below 240, so no "contract first" split is needed.
No code or test change.

### 指摘 report-5: The WASAPI code relies on unchecked Windows behaviour with no UNVERIFIED( mark and no checklist row

- 重さ（指摘した側）: minor
- 場所: `platform/src/windows/wasapi_endpoint_info.cpp`:142
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Several Windows behaviours are taken on trust without a mark. (1) ReadTopology reads only connector 0 (:123) and only jack 0 (`GetJackDescription(0, …)`, :142), assuming the first jack of a multi-jack endpoint describes the endpoint. (2) A re-read after a property change keeps the KSJACK description and the bus. The reason given is that the hardware 'cannot change without a re-open' (wasapi_endpoint_logic.hpp:57 and :135). Yet the same glue says a kind can change through 'a re-tasked jack' without a re-open (wasapi_notification_client.cpp:62, wasapi_output_device.hpp:42). After a re-task, GenLocation, PortConnection and ConnectionType, which MapWindowsEndpoint uses for BUILTIN_SPEAKER and the transport, would be stale. (3) It assumes that 'Configure speakers' or a re-task fires OnPropertyValueChanged with one of the 4 keys of PropertyKeyConcernsEndpointInfo. Checklist row 217 asks which key arrives, but the code has no mark, and no row covers (1) or the stale KSJACK of (2). FINAL.md:438 requires such unchecked facts to be marked so that WP-12 can collect them with grep.

**Evidence.** wasapi_endpoint_info.cpp:123 `topology->GetConnector(0, …)`, :139-142 `GetJackCount` then `GetJackDescription(0, &desc)`. wasapi_endpoint_logic.hpp:135 says 'The KSJACK description (topology) is kept: it describes hardware that cannot change without a re-open'. wasapi_notification_client.cpp:61-62 says '(a kind can change without a format change: "Configure speakers", a re-tasked jack)'. The grep for 'UNVERIFIED(' finds 33 marks (list in /home/user/sonus-refute/scratch/wp12/review-report/unverified.txt) and none at these lines. I did not run this code: there is no Windows machine.

**Reproduction.** none (by reading)

**Suggested fix.** In the final fix, add UNVERIFIED( marks at wasapi_endpoint_info.cpp:142 (jack 0 describes the endpoint) and wasapi_endpoint_logic.hpp:135 (KSJACK and the bus do not change while the endpoint is open, including a re-task). Add matching rows to section 5.1: a multi-jack endpoint, and a re-tasked jack on a running stream (expected: the new kind and transport after CHANGED).

**Verifier (correctedClaim).** Narrower claim that holds. The WASAPI glue (WP-03 code; WP-12 changed no code) relies on two Windows behaviours that cannot be checked here, and neither carries an `UNVERIFIED(` mark.

(a) Only jack 0 of the connected part's IKsJackDescription is read, and it is taken to describe the whole endpoint (wasapi_endpoint_info.cpp:138-145). Its GenLocation, PortConnection and ConnectionType decide two things in MapWindowsEndpoint (device_kind.cpp:221, :227-228, :286):
- BUILTIN_SPEAKER versus SPEAKERS when the form factor is Speakers;
- whether the transport is ANALOG or SPDIF.

(b) A "Configure speakers" change, or a jack re-task, is assumed to arrive as OnPropertyValueChanged on the same endpoint id, with one of the four keys that PropertyKeyConcernsEndpointInfo accepts (wasapi_endpoint_logic.hpp:55-63, wasapi_notification_client.cpp:58-67).

What the real-device checklist covers:
- (b) is checked by behaviour for "Configure speakers" (acceptance report rows 215 and 216) and for a rename (row 217).
- No row in the report's 5.1 table, and none in the README table (README.md:239), covers a multi-jack endpoint or a re-tasked jack.

The precedent in this project (STATUS.md:501 and :535) treats exactly this as a minor defect: an OS-behaviour premise in glue that was never run, with no mark. The fix agreed there was to add the mark and a checklist row.

What does not hold:
- The stale-KSJACK consequence of part (2) is not shown, and the claimed contradiction between wasapi_endpoint_logic.hpp:135 and wasapi_notification_client.cpp:62 is not one. GenLocation, PortConnection and ConnectionType describe the physical jack: where it is, its connector type, and whether it is a jack or an integrated device. A re-task changes what the jack is used for, which Windows reports in FormFactor and JackSubType. The property-only re-read resets and re-reads those fields (ResetPropertyStoreFields, wasapi_endpoint_logic.hpp:138-144).
- Keeping the bus is not an unchecked fact worth a mark. The enumerator of an endpoint id cannot change.
- Reading connector 0 (:123) is the documented single connector of an endpoint's topology, so that part of (1) is not a defect.
- The acceptance report claims nothing beyond the evidence:
  - The Windows KSJACK reading and the notifications are judged "コンパイルのみ" (line 34).
  - Every row of section 5 is "未確認".
  - "上の表の行が全部を覆っている" (line 294) refers to the 33 grep marks, and that statement is true.

**Verifier (evidence).** Re-checked in /home/user/sonus-refute/wt/wp12 at 69964bd.

1. Mark count. `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h . | wc -l` printed 33. In platform/src/windows there are only three marks: wasapi_endpoint_info.cpp:98, wasapi_endpoint_info.cpp:117 and wasapi_output_device.cpp:447. None is at info.cpp:123/:142, logic.hpp:57/:135 or notification_client.cpp:62. This confirms the missing marks.

2. The code. wasapi_endpoint_info.cpp:123 calls `GetConnector(0, …)`. Lines :139-145 call `GetJackCount`, then `GetJackDescription(0, &desc)`, then store the three fields. device_kind.cpp uses those fields as follows:
- :286: `genLocation == kGenLocInternal || portConnection == kPortConnIntegratedDevice` gives BUILTIN_SPEAKER, otherwise SPEAKERS.
- :221 and :227-228: the transport is ANALOG or SPDIF from portConnection and connectionType.

So jack 0 decides real outputs. An endpoint with several jacks can mix integrated parts and jacks; mingw-w64 devicetopology.h:351-356 has `ePortConnBothIntegratedAndJack`. The WP-03 brief (wp/WP-03-platform-os-glue.md:44-47) specified GetConnector(0) and GetJackDescription(0), but it marked only two facts as unverified: the enumerator name at :40 and the read duration at :109.

3. The fields read in (2) describe physical hardware. In devicetopology.h:316-366:
- EPcxConnectionType is 3.5mm, quarter-inch, RCA, Optical and so on;
- EPcxGenLocation is PrimaryBox, Internal, Separate or Other;
- EPxcPortConnection is Jack, IntegratedDevice or BothIntegratedAndJack.

What a jack is used for appears as FormFactor and JackSubType. ResetPropertyStoreFields (wasapi_endpoint_logic.hpp:138-144) resets formFactor, physicalSpeakers, jack and name, and MaybeRefreshEndpoint then re-reads them. No derivation shows that a re-task changes any of the three KSJACK fields of the same endpoint. The reviewer's "would be stale" is an assertion only.

4. Checklist coverage.
- spec/interface/acceptance/device-adaptive-audio.md:215 ("再生中に「スピーカーの構成」を変える | CHANGED が 1 つ、情報が新しくなる") and :216 (the same change while stopped) only pass if a PhysicalSpeakers or FormFactor key arrives. :217 asks which PROPERTYKEY a rename delivers. So (b) is covered for those cases.
- No row mentions a multi-jack endpoint or a re-task. I searched README.md, the acceptance report and design.md for re-task, retask and multi-jack, and found nothing.
- Row 214 (the 5.1 endpoint) checks only the layout.
- WP-03's own hardware checklist (reports/WP-03.md:258-276) and the WP-12 brief's Windows list (wp/WP-12-docs-acceptance.md:116-118) do not ask for these rows either. The report transcribed both completely.

5. The report does not overclaim. Acceptance report line 34 reads "Windows の取得（WASAPI のプロパティと KSJACK の読み取り、通知）| コンパイルのみ". Lines 196-198 say every cell stays 未確認 until a person checks it on a real device.

6. Precedent. STATUS.md:501 says "(apple-3、一部認められた、軽い) Apple のファイルに UNVERIFIED( の印が足りない (HAL が … 通知を … 呼ぶこと …) → 印を足す". The same entry exempts only premises that the brief decides and the code checks. Jack 0 is decided by the brief, but the code cannot check it. STATUS.md:535 handled the same kind of gap at coreaudio_output_device.cpp:289-292 as "細かい点", fixed by a mark in the final fix plus a checklist row.

7. Not run:
- Microsoft's documentation, which says an endpoint's topology has exactly one connector (connector 0) and shows a sample that reads jack 0, could not be fetched: learn.microsoft.com does not resolve from this session. That statement is from recollection.
- Nothing was run on Windows; there is no Windows machine here.
- The reviewer's harness has no file about this finding. Only unverified.txt was cited, and the grep in item 1 reproduces it.

**Verifier (fixAdvice).** Smallest correct fix, in the final fix after the whole-diff review, alongside the already planned coreaudio mark. It is comment-only and changes no behaviour.

1. In wasapi_endpoint_info.cpp at about :139-142, add `// UNVERIFIED(jack 0 of the connected part describes the endpoint's GenLocation / PortConnection / ConnectionType): an endpoint with several jacks may list an integrated part and a jack; only jack 0 is read.`

2. In wasapi_endpoint_logic.hpp at about :55-57 (or in wasapi_notification_client.cpp at about :61), add `// UNVERIFIED(Configure speakers and a jack re-task arrive as OnPropertyValueChanged on the open endpoint id with FormFactor / PhysicalSpeakers / JackSubType / FriendlyName; a re-task may instead appear as endpoint state changes, which re-open).`

3. Optionally soften the comment at wasapi_endpoint_logic.hpp:135 to say "physical location / connector type of the jack". Do not reset the KSJACK fields or the bus on a re-read. WP-03-refutation.md:190 already rejected that, and nothing shows the fields go stale.

4. In the acceptance report (section 5.1) and the README checklist, add two rows, each 未確認:
   - "Several jacks on one endpoint (for example a laptop's Speakers endpoint with an integrated speaker and a jack, or a 5.1 analog endpoint)": the expected kind and transport, plus the jack count and which entry is jack 0.
   - "A jack re-tasked while the stream runs": the expected result is a CHANGED with the new kind (or LOST and then a re-open), and the note should record which notification arrived.

5. Update the mark count in the report's line 293 (33 becomes 35, or 36 with the coreaudio mark).

No new row is needed for "Configure speakers" (rows 215 and 216 already exist), for a rename (row 217) or for connector 0.

### 指摘 report-6: Rows of the acceptance table use the judgement words against the report's own definitions, and one number has no source

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:49
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** (1) Row 49 is '確認済み（読んで確かめた）', but line 18 defines 確認済み as 'a named test passed here'. Reading a document is not that. Tests do pin these versions: contract13_test.cpp:26 static_asserts 1.3, and contract_bank_format_doc_test exists. (2) Row 47 ('形が分からない機器') uses none of the three words ('自動では鳴らない（決めたとおり）') and cites Acceptance.ManualChoice, which does not test this: ManualChoice uses an UNKNOWN device and a manual choice. The test that does pin BLUETOOTH and EXTERNAL_DAC to PAN with no stage is core_output_profile_select_test (core/test/core_output_profile_select_test.cpp:37 and :41), so the row is marked lower than the evidence and cites the wrong test. (3) Row 91 says '実測 3.7 %' for the stage overshoot and does not say it is another session's measurement. The report's own measurement (line 375) is +2.826 % and +1.828 %.

**Evidence.** Report lines 18, 47, 49, 91 and 375. core_output_profile_select_test.cpp:37 is `case 9: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF}; // BLUETOOTH (form unknown)` and :41 is `case 13: … // EXTERNAL_DAC`. My build-rel runs of core_output_stage_test printed 'stage 2, amount 1.0: … worst onset region out/in - 1 = +0.02826' and 'stage 3 … +0.01828'.

**Reproduction.** ctest --test-dir /home/user/sonus-refute/wt/wp12/build-rel -R core_output_stage_test -V | grep 'worst onset'

**Suggested fix.** Row 49: 確認済み with the test names (contract_test / contract13_test, contract_bank_format_doc_test, the CONTRACTS head lines). Row 47: 確認済み for the built-in table (core_output_profile_select_test) plus the OS mapping tests, with real devices 未確認. Row 91: attribute the 3.7 % to the session that measured it, or replace it with the report's own +2.83 %.

**Verifier (correctedClaim).** All three points are bookkeeping slips in the report, not false claims. Two of them are narrower than the reviewer wrote.

(1) Confirmed. Row 49 says 確認済み（読んで確かめた）, which goes against the report's own definition at line 18 and the brief's three-word rule: reading a document is not a named test. The version constants are pinned by named tests that pass, and the row does not cite them:
- contract_test `Contract13.VersionIsOnePointThree` (contract13_test.cpp:25-28) and `BankFormat.Format22OutputProfiles` (format_test.cpp:153-155)
- livelink_v12_output_test `LivelinkV12.Constants` (kProtocolMinor == 2, livelink_v12_output_test.cpp:127-129)

No test covers the document part (the changelog section, the CONTRACTS.md head lines, the proposal md). contract_bank_format_doc_test compares only the chunk and column tables, not versions or the changelog. So the reviewer's fix, which cites "the CONTRACTS head lines" as test evidence, is itself wrong.

(2) Partly confirmed. Row 47 uses none of the three words, against line 15 ("この報告のすべての表で使う") and the brief ("one judgement per condition, split where parts differ"). The behaviour it states is pinned by passing tests the row does not cite:
- BLUETOOTH and EXTERNAL_DAC give PAN with the stage OFF in AUTO: core_output_profile_select_test (`BuiltinTableAllKindsAndLayouts`, `AutoWithoutRowsIsBuiltin`; table rows :37 and :41) and indep_core_output_profile_test.cpp:336-338.
- The OS value → kind mapping: platform_device_kind_test (for example the A2DP / LE → BLUETOOTH case at device_kind_test.cpp:1170, and the USB → EXTERNAL_DAC rows).

So the row is marked lower than the evidence. "Cites the wrong test" is overstated: `Acceptance.ManualChoice` is cited only for the clause 「手動の選択かバンクの行で指定する」, and it does exercise a manual choice (on an UNKNOWN device). It just does not cover the "not binaural automatically" claim.

(3) Partly confirmed. "No source" is wrong. The 3.7 % is correct for this tree and has a source in it: core/src/output_stage.hpp:17 and core/test/indep_core_output_stage_test.cpp:627. It is the WP-07 independent tester's measurement (reports/WP-07.md:191), and I reproduced it (+3.688 %). What holds: report row 91 does not say whose measurement it is. The neighbouring virtual-speaker row in the same table does ("06 の反証の側の測定。この報告では測り直していない"). The report's own numbers at line 375 (+2.826 % / +1.828 %) come from a different test with different inputs (core_output_stage_test), so they do not contradict the 3.7 %. Row 91 carries no judgement word, so the 確認済み rule is not broken.

**Verifier (evidence).** Worktree at 69964bd, clean (`git status --porcelain` printed nothing). Line numbers checked in spec/interface/acceptance/device-adaptive-audio.md:
- Line 15: the three words are used in every table.
- Line 18: 確認済み = a named test passed here.
- Line 47: 「**自動では鳴らない**（決めたとおり）」 … `Acceptance.ManualChoice`.
- Line 49: 確認済み（読んで確かめた）.
- Line 91: 実測 3.7 %, with no attribution.
- Line 375: +0.02826 / +0.01828.

The brief's rule is in prompts/b-implementer-WP-12.md:23.

(1) What I ran:
- `build/contract/test/contract_test --filter VersionIsOnePointThree` → `[ OK ] Contract13.VersionIsOnePointThree`
- `--filter Format22` → `[ OK ] BankFormat.Format22OutputProfiles` (checks kFormatMajor 2 and kFormatMinor 2)
- `ctest --test-dir build -R '^livelink_v12_output_test$'` → `100% tests passed … out of 1`. That test checks `kProtocolMinor == 2`.
- `contract_bank_format_doc_test` → `233 columns in the header, 233 in 33 document tables, 0 mismatches`. Its header comment (bank_format_doc_test.cpp:1-10) says it compares only the chunk and column tables. No test reads CONTRACTS.md or the proposal md (grep of the *.cpp / CMake files).

(2) Read and ran:
- core/test/core_output_profile_select_test.cpp:37 is `case 9 … // BLUETOOTH (form unknown)` → PAN, OFF; :41 is `case 13 … // EXTERNAL_DAC` → PAN, OFF. Both are checked for every kind and layout in `BuiltinTableAllKindsAndLayouts` (:86) and in AUTO in `AutoWithoutRowsIsBuiltin` (:120).
- tests/integration/device_profile_acceptance_test.cpp:563-599 (`ManualChoice`): the device is UNKNOWN, then `snd_select_output_profile(UNKNOWN, "Headphones")`, then manual BUILTIN_SPEAKER, then AUTO, which is neutral for UNKNOWN. It never uses BLUETOOTH or EXTERNAL_DAC.
- `ctest --test-dir build -R '^(core_output_profile_select_test|indep_core_output_profile_test|platform_device_kind_test|integration_device_profile_acceptance_test)$'` → `100% tests passed, 0 tests failed out of 4`.

(3) What I ran:
- `ctest --test-dir build-rel -R 'core_output_stage_test$' -V` → `stage 2, amount 1.0: … worst onset region out/in - 1 = +0.02826` and `stage 3, amount 1.0: … +0.01828`. Stage 2 is COMPACT_SPEAKER and stage 3 is TELEVISION (types.h:562). This is the reviewer's number and it reproduces.
- IndepOutputStage.PresetsNeverRaiseTheLevel prints its value only when it fails. So I compiled a copy that also prints on success, against the build-rel libraries: /home/user/sonus-refute/scratch/wp12/verify-report/stage/indep_stage_print.cpp, output in run.txt in the same folder. It printed `PRINT kind 1, 60 Hz 0.1 from peak, ch 0: max out 0.076761, max in 0.0740308 (+3.688 %)` and `kind 1, 150 Hz 0.03 from peak … (+2.679 %)`, and the test passed.

So 3.7 % is the worst onset case of the independent test (COMPACT_SPEAKER through the BUILTIN_SPEAKER profile, 60 Hz at 0.1 starting from its peak). output_stage.hpp:17 says exactly that: "measured 3.7 % (COMPACT_SPEAKER, 60 Hz at 0.1 from its peak; indep_core_output_stage_test)". It was first reported in reports/WP-07.md:191.

None of the report's statements says more than the tree shows: the versions are 1.3 / 2.2 / 1.2 and the 3.7 % reproduces. The defects are wrong use of the report's own words, one judgement that is missing, and one number without attribution.

**Verifier (fixAdvice).** Edit only the acceptance report; no code changes. Write a suggested row as text only when its configurations and commit have been checked.

Row 49 (版と書類): split it into two parts.
- 版: 確認済み, naming `contract_test` (`Contract13.VersionIsOnePointThree`, `BankFormat.Format22OutputProfiles`) and `livelink_v12_output_test` (`LivelinkV12.Constants`), with configurations and commit as for row 50.
- 変更履歴と提案 md: state that the documents were read (section 3, line 167). Do not label this part 確認済み: no test covers it, so do not cite "the CONTRACTS head lines" as test evidence.

Row 47 (形が分からない機器):
- Add 確認済み for the built-in selection. Cite `core_output_profile_select_test` (`BuiltinTableAllKindsAndLayouts`, `AutoWithoutRowsIsBuiltin`: BLUETOOTH and EXTERNAL_DAC give PAN with the stage OFF) and `platform_device_kind_test` for the mapping from OS values to BLUETOOTH / EXTERNAL_DAC.
- Mark real devices 未確認.
- Keep `Acceptance.ManualChoice` for the manual-choice clause only.

Row 91: attribute the number, for example 「実測 3.7 %（07 の独立テストの側の測定。`indep_core_output_stage_test` の 60 Hz・0.1 をピークから始めた入力。`output_stage.hpp` のコメント）。この報告の測定は 7.2 節の +2.83 %（別の入力）」. Replacing it with +2.83 % would be wrong: 3.7 % is the larger, correct worst case for this tree (I reproduced +3.688 %).

## 観点: test（受け入れのテスト: 指示書の表のどの行を確かめているか、壊したコードで落ちるか、待ちの上限、決定性）

### 確かめて問題が無かったこと

Brief §1 table against the test: the 9 written cases contain every assertion of their rows. The profiles come from a bank the build tool builds in memory (Project()/BuiltBanks), and the test checks source BANK and profile == snd_hash_id("Headphones") / ("BtLate"). Devices are reported through snd_report_output_device. State is read through snd_get_output_profile_state, snd_get_output_device_info and snd_get_binaural_info. Expected values come from documents or public constants, not from printed output: −12/37.5 and 12/46.875 dB per block, transition 0.2 / 0.25 s, 0.18 + 0.04, kConfigSizePre13, 0x3F → SURROUND_5, constant-power centre pan, a lag of more than 0.3 ms.

Mutations (25 runs in a scratch worktree of 69964bd, gcc Debug, Opus off; worktree removed afterwards). Caught, with the failing lines:
- M01 blend linear in amplitude: :478, :479, :481, :482
- M03 ms read as s: :428, :476, :478
- M04 transition frames halved: :476–:479
- M05 default used instead of the row: :428, :476, :478
- M19 default 250 ms doubled: :448, :477, :479
- M06 offset not added: :694, :696
- M07 offset added twice in the timing: :714
- M20 offset added twice in the state: :695, :696, :714
- M09b unloaded rows stay offered: :736, with the named StepUntil message
- M10 headphones built-in loses binaural: :746
- M12 old-config gate on the wrong size: :786, :787, :805
- M13 ACTIVE with a 2-channel render: :855, :856
- M14 query loses the name, M14b callback loses flags: :513
- M15 two callbacks, M15b redelivered next update: :410, :510
- M16 5.1 mask decoded as 7.1: :212, :852
- M16b stereo mask decoded as OTHER: :412
- M18 snapshot weight jumps to 1: :476, :478 (so the duration and slope checks do catch a too-fast ramp, as the implementer says)
Survived:
- M02 weight not clamped: caught by core_output_profile_test GameAndProfileWeightsAdd
- M09 unregister hook made a no-op: equivalent in this scenario, because freeing the snapshot also marks the selection dirty
- M08, M11, M17, M21: see findings

Determinism, gcc Debug, with the 4-core machine loaded by my own builds (load average 6–7):
- 200 runs alone: 0 failed
- 50 runs under `setpriv … taskset -c 0`: 0 failed
- 30 × 4 in parallel: 0 failed
Determinism under sanitizers and other builds:
- Own TSan build (gcc, Opus off): 30 runs alone and 10 under the CI condition, 0 failed, no ThreadSanitizer warning, about 5.4 s per run
- Own ASan + UBSan build: 5 runs, 0 failed, no reports
- Release: 10 runs passed
How the waits behave:
- Every wait except the two in finding 6 is StepUntil (2000 periods, named message).
- The one-update callback check runs on the owner thread, so it is deterministic.
- OldConfigIsUntouched steps block by block (ExactStep) and aligns both runs on the first non-zero frame, so the bank-load time does not matter.
- The measurements are stable between runs: slope −0.3200, residual 0.0069–0.0072 dB.

Click criterion: derived and injected with the harness /home/user/sonus-refute/scratch/wp12/review-test/click/click.cpp (numbers in finding 2). The 7.7 dB unload figure is measured where the test says: the largest |dB(BlockRms(b) / BlockRms(b−1))| over blocks [unloadBlock+1, end).

Registration:
- The snd_add_test LINK list, the three include directories and TIMEOUT 600 match the brief.
- The praesidium.json unit equals the compile include path in compile_commands.json, with the same defines as the other units. 192 units, no duplicate, no missing file.
- clang-18 build in scratch with the project flags (-Wall -Wextra -Wpedantic -Wshadow … -Werror): 0 warnings, 9/9 pass.

The cited replay tests exist and pass here (counts in finding 4).

### 確かめていないこと

- The Opus-on configuration: the third_party/opus submodule is not checked out, so the report's test counts (353 / 435) could not be reproduced. By derivation the Opus codec does not touch this all-PCM project, so finding 3 does not depend on it.
- I wrote and ran only the recording half of Acceptance.Replay. The replay half (Replayer on a core host) was compile-checked only.
- TSan with 4 instances in parallel was not run; TSan ran alone and under the CI condition.
- Praesidium, MinGW, the Apple sources and the Tela UI were not run (outside this lens).
- Not checked whether a bank-level test, through the build tool's 'transports' field, covers the transport filter end to end.
- No documented bound was found for how many blocks may pass between a report and the start of the switch. The test does not bound it either: StepUntil allows up to 2000 periods. I did not report this.
- No findings were dropped; there are 6.
- Nothing from memory was used, and there is nothing new worth remembering.
- Scratch files: /home/user/sonus-refute/scratch/wp12/review-test (det/, tsan/, asan/, clang/, click/, replay/, mutlogs/, mutate.py, mutate_other.py).

### 指摘 test-1: Acceptance.Replay was left out because the recording was called unreachable, but an integration test with the brief's link line can reach it

- 重さ（指摘した側）: major
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:56
- 反証の側の判定: confirmed、重さ major

**Claim.** The brief says to write Acceptance.Replay "if the recording API is reachable from an integration test". The report (:56-57) says the acceptance test cannot reach the recording because recording goes through the live-link server and client. WP-12.md:31 says it is "not reachable from the C API". Both statements are wrong. An integration test built with exactly the acceptance test's include path and libraries started a recording of a C-API system, ran the bank-profile switch triggered by snd_report_output_device, and got the recorded bytes back, including the Output record that ApplyRecordedOutputConfig reads. So the brief's last row was skipped on a false premise, and the report presents the premise as fact.

**Evidence.** The rig already calls snd::compose::PartsOf (api/test/api_rig.hpp:123). The Parts it returns also carry `live` and `server` (api/include/snd/api/compose.hpp:111-119). api/test/api_create_test.cpp:286-295 already starts a listening server from snd_create with livelink.enabled=1 and port=0. Client, tcp and replayer are compiled into sonus_livelink (livelink/CMakeLists.txt:10-18), which is on the brief's LINK line. Harness: /home/user/sonus-refute/scratch/wp12/review-test/replay/replay_reach_test.cpp. It was compiled with the 18 include dirs of the acceptance test (from compile_commands.json) and linked with the acceptance test's exact library list from build/. Output: `client state 3 after 2 periods` / `StartRecording ack 0 after 7 periods` / `runtime recording 1; client recording bytes 288` / `recording: 288 bytes, truncated 0, 7 items, 1 Output records` / `[ OK ]`; the profile after the report was snd_hash_id("Headphones") (checked in the harness). Replay side: ll::Replayer and ApplyRecordedOutputConfig are in sonus_livelink. The ready-made lltest::Fixture would also need core/test on the include path (compile check: `livelink_fixture.hpp:39: fatal error: test_sources.hpp`), or the test needs a small core::System host.

**Reproduction.** Build and run /home/user/sonus-refute/scratch/wp12/review-test/replay/replay_reach_test.cpp against /home/user/sonus-refute/wt/wp12/build. The compile and link commands are the ones in the session: g++ -std=c++20 with the acceptance include path, linked with the same library list as integration_device_profile_acceptance_test.

**Suggested fix.** Write Acceptance.Replay: record the DeviceChange scenario through a loopback ll::Client on PartsOf(sys).server->Port(), replay it with ll::Replayer + ApplyRecordedOutputConfig, and memcmp the recorded blocks. Add core/test to the include path or write a small core host. If the owner keeps it out, correct the reason at :56-57 and in WP-12.md:31: the recording is reachable, the replay needs a core-level host.

**Verifier (correctedClaim).** Confirmed, with two corrections to the details. The brief (WP-12-docs-acceptance.md:52) asks for Acceptance.Replay "if the recording API is reachable from an integration test". Both documents give a false reason for skipping it: the acceptance report (spec/interface/acceptance/device-adaptive-audio.md:56-57, "受け入れのテストからは記録の口に届かない") and the implementer's report (spec/handoff/device-adaptive-audio/reports/WP-12.md:31, "recording needs the live-link server and client, not reachable from the C API"). A test with exactly the acceptance test's compile flags, include path and library list can record a snd_create system. It can also replay that recording with ll::Replayer + ApplyRecordedOutputConfig, bit-identically to the captured recorded run, through the whole 200 ms switch to the "Headphones" bank profile. The skip is also missing from the report's deviations list (section 2).

First correction: the replay does not need core/test or any CMake change. A host about 90 lines long, mirroring compose.cpp and built only from headers already on the include path, is enough.

Second correction: the reviewer's byte counts (288 bytes, 7 items) do not reproduce. Their harness plays the tone without waiting for LiveRuntime::Recording(). In my run of their unmodified file, the recording had 168 bytes and 6 items, and only one arena (the Play was missed). A deterministic test has to wait for Recording() first.

Further, no test in the tree records from a snd_create system. I checked every file that calls StartRecording; none calls snd_create. So the cited tests do not cover this exact chain: snd_report_output_device -> compose device hook -> recorded ApplySnapshot variant 2 -> replay.

**Verifier (evidence).** Everything below was run on the fixed worktree's build (/home/user/sonus-refute/wt/wp12/build, 69964bd).

Cited code checked:
- api/test/api_rig.hpp:123 calls PartsOf.
- api/include/snd/api/compose.hpp:111-119: Parts has live and server.
- api/test/api_create_test.cpp:286-295: livelink.enabled=1 with port 0 gives a listening server.
- livelink/CMakeLists.txt:10-18: client.cpp, tcp.cpp and replayer.cpp are in sonus_livelink.
- build/compile_commands.json: livelink/include, core/include, io/include, jobs/include, music/include and codec/include are all on the acceptance test's include path.

(1) The reviewer's harness, unmodified (sha256 f9ffe62c…), compiled with the acceptance test's exact command line (-Werror ... -fno-exceptions -fno-rtti) and linked with its LINK_LIBRARIES from build.ninja:22308. Output: "client state 3 after 1 periods / StartRecording ack 0 after 7 periods; runtime recording 0 / recording: 168 bytes, truncated 0, 6 items, 1 Output records / [ OK ]". There is only one arena record, so the snd_play went in before the recording started. The reviewer's run had 288 bytes and 7 items, so the result depends on timing.

(2) My harness: /home/user/sonus-refute/scratch/wp12/verify-test/verify_replay_test.cpp. Same flags, same libraries, no extra include path. It does the following:
- apitest::Rig with livelink on and port 0, both banks built in memory;
- loopback ll::Client on PartsOf(sys).server->Port(), StartRecording, then waits for parts.live->Recording();
- snd_play "Tone", then snd_report_output_device(HEADPHONES, 0x3), 100 periods, then StopRecording;
- ll::Replayer::Create, ApplyRecordedOutputConfig(&info.output) and Create again;
- a replay host (WorkerPool, CodecRegistry, StreamPool, IoScheduler, compose::SourceKinds, MusicSystem, core::System with the replayer installed) loads the same banks, aligns block numbers, Start();
- memcmp of every replayed block against the rig's captured block at the same block number, Blocks() plus 150 blocks past the last arena.

Decoded recording: Begin origin MidRun, lost 0; Output record; arena "type6" (Play); arena "type20 (ApplySnapshot variant 2)" (the device report).

Replay info: "arenas 2 commands 5 skipped 0 invalid 0 ... conditions 0x4 bitExactExpected 1 reproduces 1". At the end of the replay the profile is 0x89a2ef46 = Headphones, with snapshot HeadphoneMix and spatial BINAURAL. "replay: finished 1, compared 172/173 blocks, differing 0, max |diff| 0, nonzero captured samples 87552", 3 of 3 runs. Under the CI condition (setpriv … taskset -c 0) it was the same in 2 of 2 runs.

Negative control (same harness with the replay not started, verify_replay_neg.cpp, NO_START=1): "differing 171 (first 29), max |diff| 0.3536", FAILED. So the comparison is sensitive.

(3) No test covers this path. For every .cpp that calls StartRecording (livelink/test/*, tests/integration/livelink_*/indep_livelink_*, tool/test/*, tests/embed/host/tool_host.cpp), `grep -c snd_create` is 0. The report's section 2 (deviations) has no line for Acceptance.Replay (awk over section 2: no match).

**Verifier (fixAdvice).** Smallest correct fix: write Acceptance.Replay in tests/integration/device_profile_acceptance_test.cpp. No CMake change is needed.
- Record the DeviceChangeNotifiesAndSwitchesBankProfile scenario through a loopback ll::Client on snd::compose::PartsOf(sys).server->Port(), with livelink.enabled=1 and port=0.
- Wait for parts.live->Recording() before playing. This is required for determinism.
- Stop the recording, build the replay config with ApplyRecordedOutputConfig, and replay in a small core host. Mirror api/compose/compose.cpp:300-370 or tool/preview/src/runtime_host.cpp, using only headers already on the include path.
- Load the same banks, align block numbers (firstBlock - leadBlocks), Start(), and memcmp every block against the rig's capture at the same block number. Go past Blocks() so the 200 ms ramp is covered.
- Assert ReproducesRecordedRun().
- Then rewrite device-adaptive-audio.md:56-58 and WP-12.md:31 to name the new test, keeping the citations to the WP-10/11 tests.

If the owner keeps the test out, correct both sentences instead: the recording is reachable, and a bit-identical replay was shown to work. Add a line to section 2 (deviations) saying the brief row was not written, and say in section 1 that no test records from a snd_create system.

### 指摘 test-2: With the bus fader smoothing switched off, all 9 cases still pass; the unload click and the '2 blocks' that design.md quotes from this test are only printed, never checked

- 重さ（指摘した側）: minor
- 場所: `tests/integration/device_profile_acceptance_test.cpp`:763
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** Two mutations in core/src/bus_graph.cpp:205 break the per-block gain interpolation. M17 makes the gain jump to its target at the start of each block. M21 applies half of each block's change at once. The whole acceptance test passes under both. In BankUnloadFallsBack the printed sample step goes from 0.020370 to 0.060068 (in another run 0.246187), i.e. 2.95x to 12x the tone's own largest step, above the test's own 1.5x click limit. The block-to-block change becomes 12.0000 dB in one block. design.md:273 says the unload contribution disappears in about 2 blocks, citing this test's measurement, and the brief asks for no click apart from that documented removal, which is a fast level change, not a sample step. The case only prints both values. In DeviceChange the 1.5x step check cannot see M17 at all (ratio 1.046). The duration and slope checks do not catch it either: 197.33 ms is within one block of 200 ms and the slope is −0.3200. The brief's 'record the measured step' left this open, so it is a test gap rather than a code defect. core_output_profile_test still catches M17, so the report's 'no dropout or click' row is not overclaimed.

**Evidence.** Mutations ran in a scratch worktree of 69964bd (gcc Debug, Opus off). M17 `CopyGainRamp(..., g1 + 0.0f*g0, g1)` gave `9 test(s) run, 0 failed`, `down ramp 37 blocks (197.33 ms) slope -0.3200 ... residual 0.0000`, `largest sample step 0.021298 ... (ratio 1.0460)`, `unload: ... largest block-to-block change 12.0000 dB, largest sample step 0.060068`. M21 gave 0 failed and an unload step of 0.124153. Under M17, api_output_profile_test gave 0 failed; core_output_profile_test failed SwitchDuringTransitionIsContinuous and GameAndProfileWeightsAdd. Derivation harness /home/user/sonus-refute/scratch/wp12/review-test/click/click.cpp, using the test's MaxStep and ToneMaxStep (limit 0.030541, tone peak 0.3536): an instant gain step of 0.5 dB or less is never detected (0/2000 positions); 1 dB is detected at 1126/2000 and 3 dB at 1733/2000; a 200 ms ramp stepped per block gives a ratio of 1.05–1.10; a DC step must be above about 0.051 (14% of the peak) to be caught at every phase. Suggested assertions tried: real code passes (step 0.020370, block change 7.93 dB); M17 fails at :765 and :766; M21 fails at :765.

**Reproduction.** Logs are under /home/user/sonus-refute/scratch/wp12/review-test/mutlogs (M17_bus_gain_no_smoothing.log, M21_zipper_halfblock.log, T2_*.log, other.jsonl). The runner is /home/user/sonus-refute/scratch/wp12/review-test/mutate.py (the worktree has been removed; re-add it with `git worktree add --detach .../mut 69964bd` to rerun).

**Suggested fix.** In BankUnloadFallsBack, after :764 add `SND_CHECK(maxStep <= 1.5 * ToneMaxStep());` and `SND_CHECK(worstBlockDb < 11.0);` (the level change spreads over more than one block, as design.md:273 says). Both hold on the real code and catch M17 and M21. In the report's section 7.5 note (:401-402), say that a missing in-block fader ramp is caught only by core_output_profile_test, not by this test.

**Verifier (correctedClaim).** The facts hold, but this is not a defect. If the per-block fader ramp at core/src/bus_graph.cpp:205 is removed (M17) or halved (M21), all 9 Acceptance cases still pass. BankUnloadFallsBack prints the unload's sample step and block-to-block change at :757-762 but does not assert them; it asserts only the state, the +12 dB level and that no block is silent. That is exactly what the brief orders for this row (WP-12-docs-acceptance.md:49 says "assert the state; record the measured step in the report"). The report labels it honestly at device-adaptive-audio.md:42 ("確認済み（状態）。音は段差あり（記録）") and :398 ("状態だけを検査（指示書どおり）").

DeviceChange implements the brief's own click test (step <= 1.5 x the tone's own largest step, brief :43). M17's 0.32 dB-per-block staircase stays within that limit, so M17 does not break that row as the brief defines it.

The fader ramp is older than the task: git blame gives 414099f, before the base 979a121, and the branch did not change lines 203-206. Two other tests still catch both mutations: core_output_profile_test (GameAndProfileWeightsAdd, SwitchDuringTransitionIsContinuous) and the older indep_g3_mix_test (IndepG3Snapshot.RetargetedWeightContinuesFromCurrentLevel).

design.md:273 ("受け入れのテストの測定では 2 ブロックほどで") is a measured value, and it is true of the tree: on the real code the 12 dB change spreads over two measured blocks. Neither design.md nor the report claims more than the tree shows.

One correction to the suggested fix: `worstBlockDb < 11.0` catches M17 at every phase. M21 is caught only by the step check, and only when the unload lands at a favourable tone phase (about 85% of phases), not deterministically.

**Verifier (evidence).** All runs were on my own copy of 69964bd (`git archive 69964bd`), gcc Debug with Opus off, built in /home/user/sonus-refute/scratch/wp12/verify-test/build-mut.

Real code:
- The prebuilt Debug acceptance binary, 3 runs: 9 run, 0 failed each time. Unload: "largest block-to-block change 8.0326 dB / 7.6876 dB / 8.0326 dB, largest sample step 0.020370 (tone's own 0.020360)".
- I added a print of the per-block level changes in my copy. Run 1: "block 2 change 7.6876 dB level -4.3121; block 3 change 4.3124 dB level 0.0003". Another run: "block 3 change 8.0326; block 4 change 3.9674". So the change spans 2 measured blocks, as design.md:273 says. The landing block varies from run to run, so the tone phase at the unload is not fixed.

M17 (`CopyGainRamp(..., g1 + 0.0f * g0, g1)`; plain `g1, g1` does not compile under -Werror because g0 is unused):
- Acceptance test, 6 runs: all "9 test(s) run, 0 failed".
- "down ramp 37 blocks (197.33 ms) slope -0.3200 dB/block residual 0.0000 dB".
- DeviceChange step ratio between 1.0172 and 1.0773.
- Unload: "largest block-to-block change 12.0000 dB, largest sample step 0.246187" (12.1x the tone's step) in all 6 runs. The reviewer's other value, 0.060068, fits the varying unload phase; I did not see it myself.
- Other tests: core_output_profile_test 33 run, 2 failed (GameAndProfileWeightsAdd, SwitchDuringTransitionIsContinuous). indep_g3_mix_test 18 run, 1 failed (RetargetedWeightContinuesFromCurrentLevel). api_output_profile_test 20 run, 0 failed. core_test 45 run, 0 failed.

M21 (`g0 + 0.5f * (g1 - g0)`):
- Acceptance test, 4 runs: 0 failed; unload change 10.1087 dB, step 0.124153.
- core_output_profile_test: the same 2 cases fail. indep_g3_mix_test: 1 fails.

The suggested asserts added after :764:
- Real code: 3 runs, 0 failed.
- M17: fails at :765 and :766 (3 of 3 runs).
- M21: fails at :765 only (3 of 3 runs).

Phase scan /home/user/sonus-refute/scratch/wp12/verify-test/sim/unload_phase.py: a synthetic model that reuses the test's BlockRms, MaxStep and ToneMaxStep, run over 188 unload phases.
- Real code: worst block change 7.72-8.16 dB; the step check fails at 0 of 188 phases.
- M17: 12.0000 dB at 188 of 188 phases; the step check fails at 173 of 188.
- M21: 10.12-10.29 dB, never at or above 11; caught only by the step check, at 160 of 188.

Where the brief and documents already cover this:
- Brief WP-12-docs-acceptance.md:49 says "(assert the state; record the measured step in the report)".
- Brief :43 defines "no click" for DeviceChange as the 1.5x step.
- The report's note at :401-402 already says the step check relies on the fader's in-block linear ramp.
- `git diff 979a121 69964bd -- core/src/bus_graph.cpp` does not touch lines 203-206 (blame: 414099f).

**Verifier (fixAdvice).** Nothing is required: the test, the report and design.md:273 all match the brief and the tree.

Optional hardening for the owner:
- In BankUnloadFallsBack, after :764, add `SND_CHECK(worstBlockDb < 11.0);`. It does not depend on the tone phase: the real code peaks at about 8.2 dB and M17 is always 12.0 dB. `SND_CHECK(maxStep <= 1.5 * ToneMaxStep());` can go with it, but it catches M21-like faults only at about 85% of unload phases, so it should not be presented as a guarantee.
- If these checks are added, update the report's unload rows to match: :42 "音は段差あり（記録）" and :398 "状態だけを検査（指示書どおり）". The audio would then be checked, not only recorded, which departs from the brief's "assert the state; record the measured step"; list it in the report's 依頼との違い (deviations) section.
- The cheaper option leaves the test alone and adds one sentence to the note at :401-402: the fader's in-block ramp itself is guarded by core_output_profile_test and indep_g3_mix_test, not by this acceptance test.

### 指摘 test-3: The ramp slope and residuals in the report come from an earlier version of FindRamp, not from the committed test

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:393
- 反証の側の判定: confirmed、重さ minor

**Claim.** The report gives the measured ramp at 99e1bf1 as: slope −0.3197 dB/block, residual 0.0673 dB down and 0.0178 dB up (row :39, section 7.5 :393-394; the same in WP-12.md:36-38). The committed test fits the line through the inner blocks only (:320-322). Its output is never those values. They are reproduced exactly when FindRamp is changed to fit through all ramp blocks, which means they were measured with a pre-commit version of the test. The report thus states 10x larger residuals than the reported commit measures.

**Evidence.** Committed test, 69964bd (same code as 99e1bf1): 30 runs gcc Debug alone + 20 under `setpriv ... taskset -c 0` + 10 Release all printed `slope -0.3200 dB/block residual 0.0069|0.0072 dB` (down) and `slope 0.2560 ... residual 0.0055|0.0056|0.0057 dB` (up). Mutation T1 (fit from r.first, n = last − first + 1) printed `down ramp 38 blocks (202.67 ms) slope -0.3197 dB/block residual 0.0673 dB` / `up ramp ... slope 0.2560 ... residual 0.0178 dB`, exactly the report's numbers. Note also: the unload block-to-block change that the report gives as 7.6876 dB varies between runs (15 runs: 7.6876 ×6, 8.0326 ×9; 7.9324 in another run).

**Reproduction.** `for i in $(seq 30); do /home/user/sonus-refute/wt/wp12/build/tests/integration/integration_device_profile_acceptance_test --filter DeviceChange | grep ^acceptance; done | sort | uniq -c`; T1 log: /home/user/sonus-refute/scratch/wp12/review-test/mutlogs/T1_fit_all_blocks.log

**Suggested fix.** Re-measure with the committed test and replace the values in :39, :393, :394 and WP-12.md:36-38 (−0.3200 dB/block, residual about 0.007 / 0.006 dB). Give the unload block change as a range (7.7–8.0 dB) or say it depends on where in the block the unload lands.

**Verifier (correctedClaim).** Confirmed as stated, with two refinements. (1) The ramp values in the acceptance report and in WP-12.md cannot come from the committed test. These are spec/interface/acceptance/device-adaptive-audio.md:39 ("0.067 / 0.018 dB"), :393 (slope −0.3197 dB/block, residual 0.0673 dB) and :394 (residual 0.0178 dB), plus WP-12.md:36-38. The test file has a single commit, 99e1bf1, and is identical at 69964bd. It fits only the inner blocks (device_profile_acceptance_test.cpp:320-325) and always prints slope −0.3200 dB/block with residual 0.0069 or 0.0072 dB for the down ramp, and slope 0.2560 with residual 0.0055, 0.0056 or 0.0057 dB for the up ramp. When the same test fits the line through all ramp blocks (first..last), it prints exactly the report's numbers. So the report gives residuals about 10 times larger than the reported commit measures. "Measured with a pre-commit version" is an inference: it fits the evidence but I cannot prove it, because no earlier version exists in git. The report's mutation-1 numbers (−0.3015 / 0.2385, 1.3634 / 1.3682) do match the committed fit, according to the reviewer's M01 log (I did not run it). (2) The unload "largest block-to-block change" changes from run to run: I saw 7.6876, 7.9324 and 8.0326 dB. So "最大 7.69 dB" at :42, and 7.6876 at :398 and WP-12.md:42, record one run, not a bound. The surround energy (93.19) also varies (93.05 / 93.19), but the committed test does produce 93.19, so that value is not stale.

**Verifier (evidence).** Source: `git log --all -- tests/integration/device_profile_acceptance_test.cpp` shows only 99e1bf1, and `git diff 99e1bf1 69964bd -- tests/integration/device_profile_acceptance_test.cpp` is empty. FindRamp at :320-325 sets n = last − first − 1 and reads block first + 1 + k, so it fits the inner blocks only.

Committed test, run by me:
- Prebuilt gcc Debug binary, 20 runs with --filter DeviceChange: down "slope -0.3200 dB/block residual 0.0069 dB" ×13 and "0.0072" ×7; up "slope 0.2560 ... residual 0.0055" ×9, "0.0056" ×2, "0.0057" ×9.
- build-rel binary, 10 runs: down −0.3200 / 0.0069 ×10; up 0.2560 / 0.0055 ×9 and 0.0057 ×1.
- Debug under `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`, 10 runs: down −0.3200 / 0.0069 or 0.0072; up 0.2560 / 0.0055 or 0.0057.
- None of these 40 runs printed −0.3197, 0.0673 or 0.0178.

Independent mutation in my scratch: I copied the test source to /home/user/sonus-refute/scratch/wp12/verify-test/orig.cpp and made t1.cpp with n = last − first + 1 and y = block first + k, so the line is fitted through all ramp blocks. I compiled both with the exact compile and link commands from build/compile_commands.json and build.ninja, against the prebuilt Debug libraries (orig.bin and t1.bin in the same directory). Results over 10 runs each:
- orig.bin: −0.3200 / 0.0069|0.0072 and 0.2560 / 0.0055|0.0057, the same as the prebuilt binary.
- t1.bin: "down ramp 38 blocks (202.67 ms) slope -0.3197 dB/block residual 0.0673 dB" ×2 and "0.0724" ×8; "up ... slope 0.2560 ... residual 0.0178 dB" ×2, and 0.0103 ×5, 0.0150 ×1, 0.0173 ×2.
So t1 reproduces exactly the report's values (−0.3197, 0.0673, 0.0178). This matches the reviewer's T1 log.

Why this is not a configuration effect: the tone is float WAV with loadForm "pcm" (test :103-108), so Opus ON/OFF does not reach this path. The inner-block fit of a dB-linear ramp gives −12/37.5 = −0.3200 by construction. Its only residual comes from the 440 Hz phase drift between blocks, about 0.007 dB, so no build can make it print −0.3197 or 0.067.

Unload (--filter BankUnload): Debug ×20 gave 7.6876 ×14, 7.9324 ×1, 8.0326 ×5. Release ×10 gave 7.6876 ×9, 8.0326 ×1. CI condition ×10 gave 7.6876 ×6, 7.9324 ×4.

Severity: minor. The status labels (確認済み) and the test's assertions (:478-482, residual < 0.1) are not affected, and the "dB で直線" (linear in dB) claim holds with an even larger margin. Still, it is a measured-values table that does not match the commit it names. The owner's rule (no claims beyond what the tree shows, none below it) makes it a documentation defect.

**Verifier (fixAdvice).** Documents only, no code change.
- spec/interface/acceptance/device-adaptive-audio.md:393: change 傾き −0.3197 to −0.3200, and 0.0673 dB to 0.0069–0.0072 dB.
- :394: change 0.0178 dB to 0.0055–0.0057 dB.
- :39: change "直線からのずれは最大 0.067 / 0.018 dB" to "最大 0.007 / 0.006 dB".
- WP-12.md:36-38: the same three values.
- device-adaptive-audio.md:42 and :398, and WP-12.md:42: give the unload block-to-block change as a range across runs, 7.69–8.03 dB, depending on where in the block the unload lands, instead of a single 7.6876 / "最大 7.69".
- Optionally, add one line under 7.5 saying the values vary slightly from run to run (block phase and timing) and how many runs the ranges come from. If you keep the surround figure, it can likewise be given as 93.05–93.19.

### 指摘 test-4: The report cites a profiler test as evidence that output-profile sessions replay

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:59
- 反証の側の判定: confirmed、重さ minor

**Claim.** In place of Acceptance.Replay, the report lists `integration_indep_livelink_profile_record_test` among the tests that confirm recording through replay of the device and profile chain. That file is unchanged since the base 979a121. Its 'profile' is the profiler. It has no output-device or output-profile content.

**Evidence.** `git diff --stat 979a121 69964bd -- tests/integration/indep_livelink_profile_record_test.cpp` prints nothing (the file exists at 979a121). `grep -n 'OutputProfile\|SetOutputDevice\|OPRF'` in it finds nothing. Its tests are HooksDoNotChangeTheOutput, MetersAndVoicesMatchTheOutput, ByteBudgetIsRespected, BankRegisteredWhileRecordingAndBitIdenticalReplay, SkippedCommandsAreCountedExactly and TimingRateAndEventLogOfAPlayback (6/6 pass). The other cited tests exist and pass here: livelink_v12_record_test 16/16, livelink_indep_v12_record_test 11/11, livelink_indep_v12_start_test 4/4, tool_replay_test's two named cases. They drive the device through core's System::SetOutputDevice (e.g. livelink_v12_record_test.cpp:92), not through snd_report_output_device.

**Reproduction.** none (read the file; ran the test binary in /home/user/sonus-refute/wt/wp12/build)

**Suggested fix.** Remove integration_indep_livelink_profile_record_test from the list at :59, or label it as a generic recording / replay test that has nothing to do with output profiles.

**Verifier (correctedClaim).** The claim holds, with one small addition. spec/interface/acceptance/device-adaptive-audio.md:59 (repeated in the implementer's report, spec/handoff/device-adaptive-audio/reports/WP-12.md:33) lists `integration_indep_livelink_profile_record_test` among the tests that stand in for the brief's `Acceptance.Replay`. The brief defines that row as "the recorded session of the first test replays to bit-identical audio with the config built by `ApplyRecordedOutputConfig`", and it says to cite WP-10's and WP-11's tests. The cited test is neither. It is a test from before this task, its "profile" is the profiler, and it never reports an output device, never selects or switches an output profile and never calls `ApplyRecordedOutputConfig`. The addition: every 1.2 runtime now writes a `RecordOutput` record into every recording (livelink/src/runtime.cpp:961-967), and the reader validates it (livelink/src/record_format.cpp:218-222). So this test does carry a default-state Output record from recording, through the client, to a bit-identical replay. That makes it a regression check that the new record does not break ordinary recordings. It is still no evidence that a session with a device change and a profile switch replays.

**Verifier (evidence).** Everything below was run or read in the worktree at /home/user/sonus-refute/wt/wp12 (HEAD 69964bd).

1. The citation. `grep -n integration_indep_livelink_profile_record_test` finds it at spec/interface/acceptance/device-adaptive-audio.md:59, inside the paragraph headed 記録と再生（受け入れ条件の外。指示書の `Acceptance.Replay`）. That paragraph says 代わりに、次のテストが記録から再生までを確かめている. The same test is cited at reports/WP-12.md:33.

2. What the brief asks for. The brief at spec/handoff/device-adaptive-audio/wp/WP-12-docs-acceptance.md:52 says: `Acceptance.Replay` (if the recording API is reachable from an integration test; otherwise cite WP-10's and WP-11's tests in the report) | the recorded session of the first test replays to bit-identical audio with the config built by `ApplyRecordedOutputConfig`.

3. The test file is unchanged since the base. `git diff --stat 979a121 69964bd -- tests/integration/indep_livelink_profile_record_test.cpp` prints nothing. `git cat-file -e 979a121:<file>` succeeds, so the file exists at the base, and `git log 979a121..69964bd -- <file>` is empty. The only earlier mention outside this package is spec/handoff/parallel/C-notes/livelink.md:149, an older task. The file's header (lines 1-2) reads "core hooks, profiler stream and recording / replay".

4. No output-device or profile content. `grep -n -i 'OutputProfile|SetOutputDevice|OPRF|output_device|device|binaural|profile'` matches only profiler lines (kAllProfiler, SetProfiler, SetProfilerMask, profilerSent and similar). Its replay helper (lines 241-276) builds the config with `lltest::Config()` and never calls `ApplyRecordedOutputConfig`. It checks two replays against each other and the first replay against the recorded run bit for bit. It does not check `conditions` or `ReproducesRecordedRun()`. Neither the shared fixture (tests/integration/livelink_fixture.hpp) nor indep_livelink_common.hpp changed on the branch.

5. Runs (gcc Debug build, /home/user/sonus-refute/wt/wp12/build):
- `tests/integration/integration_indep_livelink_profile_record_test --list` prints the six tests HooksDoNotChangeTheOutput, MetersAndVoicesMatchTheOutput, ByteBudgetIsRespected, BankRegisteredWhileRecordingAndBitIdenticalReplay, SkippedCommandsAreCountedExactly and TimingRateAndEventLogOfAPlayback. A full run ends with "6 test(s) run, 0 failed".
- livelink_v12_record_test: 16 run, 0 failed.
- livelink_indep_v12_record_test: 11 run, 0 failed.
- livelink_indep_v12_start_test: 4 run, 0 failed.
- `tool_replay_test --filter ReplayConfigCarriesTheRecordedOutputProfileConfig` passes, and so does `--filter MidRunReplaySettlesTheProfileAfterLoadingTheBanks`.
- livelink_v12_record_test.cpp:92 calls `f.sys->SetOutputDevice(device)`, which is core's System, as the reviewer said.

6. The addition, derived from the code and not run: runtime.cpp:961-967 pushes `RecordOutput` unconditionally after Begin, for both origins. The reader validates it at record_format.cpp:218-222. So this test's recording contains a default Output record (no device, mode and offset at their defaults), and the bit-identical replay passes through it. The test therefore covers the generic recording-to-replay path, not the device or profile chain.

Severity: minor. The other cited tests do back the paragraph's claim, and no status word in the table is wrong. The only defect is one misleading extra citation, made more misleading by the word "profile" in the test's name. Under the owner's rule (未実装・未確認を完了と書かない), a document that cites evidence it does not have for a claim is still a defect.

**Verifier (fixAdvice).** Smallest correct fix: in spec/interface/acceptance/device-adaptive-audio.md:59, remove `integration_indep_livelink_profile_record_test` from the list of tests that replace `Acceptance.Replay`, and make the same change in reports/WP-12.md:33. If the citation should stay, move it out of that list and give it its true role, for example: an ordinary recording with no output device that shows the 1.2 Output record, at its defaults, does not break bit-identical replay. Do not present it as evidence that the output device or profile replays. No code or test change is needed.

### 指摘 test-5: The Bluetooth transport filter and the HEADSET kind are never exercised; the report row for headsets cites tests that never report one

- 重さ（指摘した側）: minor
- 場所: `tests/integration/device_profile_acceptance_test.cpp`:685
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The bank authors BtLate with transports [bluetooth] and Headphones with deviceKinds [headphones, headset]. No case reports BLUETOOTH_HEADPHONES over another transport, and no case reports HEADSET. Two mutations pass all 9 cases: ignoring the transport mask in selection (M08: BtLate's +40 ms would then apply to any transport) and dropping HEADSET from the built-in binaural kinds (M11). Report row :45 marks headphones, headset and Bluetooth headphones as 確認済み (mock), citing Acceptance.BinauralOnHeadphones, api_output_profile_test, core_binaural_test and dsp_test. None of those reports SND_DEVICE_KIND_HEADSET. The test that does cover it, core_output_profile_select_test, is not cited.

**Evidence.** M08 (`output_profile_select.cpp:90` transport term → `true`): 9 run, 0 failed. M11 (`case SND_DEVICE_KIND_HEADSET:` removed at :70): 9 run, 0 failed. Both fail core_output_profile_select_test: M11 fails AutoWithoutRowsIsBuiltin and BuiltinTableAllKindsAndLayouts; M08 fails ManualKindUsesUnknownTransport and MatchesMasks. `grep -n SND_DEVICE_KIND_HEADSET api/test/api_output_profile_test.cpp core/test/core_binaural_test.cpp` finds nothing. The selection test uses test rows, not a built bank.

**Reproduction.** /home/user/sonus-refute/scratch/wp12/review-test/mutlogs/results.jsonl and other.jsonl (M08_any_transport, M11_headset_left_out)

**Suggested fix.** In BluetoothLatencyPolicy (or QueryMatchesCallback), report BLUETOOTH_HEADPHONES over USB or UNKNOWN transport and expect the built-in row with no +40 ms. Report HEADSET once and expect the bank profile Headphones (binaural). Cite core_output_profile_select_test in row :45.

**Verifier (correctedClaim).** The finding only holds for the one test file and for one row's citations.

(1) Inside tests/integration/device_profile_acceptance_test.cpp, no case reports SND_DEVICE_KIND_HEADSET, and no case reports BLUETOOTH_HEADPHONES over a transport other than Bluetooth. M08 (ignore the transport mask) and M11 (drop HEADSET from the built-in binaural kinds) both pass all 9 acceptance cases.

This is not a defect against the brief. The brief's §1 table fixes the 9 cases and their assertions, and none of them asks for HEADSET or another transport. The tree as a whole does exercise both behaviours, including end to end through the public API:
- M08 fails 5 suites, among them integration_indep_output_profile_pipeline_test, which uses a built bank and the public API.
- M11 fails 5 suites, among them api_indep_output_profile_test (BinauralFallbackConditions, case "headset", public API on the mock device).
So "never exercised" is wrong for the tree.

(2) Report row spec/interface/acceptance/device-adaptive-audio.md:45 marks "ヘッドホン・ヘッドセット・Bluetooth ヘッドホン" as 確認済み（モック）. None of its four cited items exercises HEADSET (Acceptance.BinauralOnHeadphones, api_output_profile_test, core_binaural_test, dsp Binaural.*). The status is supported by the tree, so this is not an over-claim. The row simply fails to name the test that proves the headset part. Bluetooth headphones are covered by a cited test: api_output_profile_test SwitchesWithoutAnyCallback, api/test/api_output_profile_test.cpp:318.

(3) The reviewer's suggested HEADSET fix would not catch M11. Reporting HEADSET with the profile bank loaded and expecting the bank profile Headphones (binaural) still passes under M11.

**Verifier (evidence).** All runs were in my own copy of 69964bd: source /home/user/sonus-refute/scratch/wp12/verify-test/hsbt, build hsbt-build (gcc Debug, Opus off). I restored the original file after each mutation, and diff against the worktree confirms the restore.

Baseline:
- Acceptance test: 9 run, 0 failed.
- core_output_profile_select_test: 15 run, 0 failed.
- The 9 other output-profile suites: all 0 failed.

M08 (output_profile_select.cpp:90, transport term replaced by `true`), via runmut.sh:
- Acceptance test: 9 run, 0 failed.
- core_output_profile_select_test fails MatchesMasks and ManualKindUsesUnknownTransport.
- core_output_profile_bank_test fails SpecificityPriorityAndRowOrder.
- indep_core_output_profile_test fails 2 tests.
- indep_core_output_profile_bank_test fails 3 tests.
- integration_indep_output_profile_pipeline_test fails ProjectProfileReachesTheStateThroughThePublicApi. Its project row has transports ["usb"]; tests/integration/indep_output_profile_pipeline_test.cpp:216-221 reports Bluetooth and expects the built-in.

M11 (`case SND_DEVICE_KIND_HEADSET:` removed at :70):
- Acceptance test: 9 run, 0 failed.
- api_output_profile_test and core_binaural_test: 0 failed. These are row 45's cited suites.
- core_output_profile_select_test fails BuiltinTableAllKindsAndLayouts and AutoWithoutRowsIsBuiltin.
- api_indep_output_profile_test fails BinauralFallbackConditions, BuiltinProfileOfEveryKindAndHdmiLayout and ManualByKindIgnoresLaterDeviceChanges.
- core_output_profile_test fails MonoDeviceFallsBack.
- indep_core_output_profile_test fails 5 tests.
- indep_core_output_profile_bank_test fails 1 test.
Logs: /home/user/sonus-refute/scratch/wp12/verify-test/M08.*.txt and /home/user/sonus-refute/scratch/wp12/verify-test/M11.*.txt.

These tests are registered in the default list: /home/user/sonus-refute/scratch/wp12/orchestrator/ctest-N-opus-on-gcc.txt has #168, #171, #172, #245 and #353. In the worktree build, api_indep_output_profile_test --filter BinauralFallbackConditions passes, and so do core_output_profile_select_test (15/15) and the pipeline test (2/2).

grep finds no HEADSET in api/test/api_output_profile_test.cpp or core/test/core_binaural_test.cpp. dsp Binaural.* has no device kind at all.

Probe cases appended to my copy of the acceptance test (runprobe.sh; logs probe-base.txt, probe-M08.txt, probe-M11.txt):
- Base: 12 run, 0 failed.
- P1, Bluetooth headphones over USB, expect the built-in and timing 0.18: fails under M08 (source 2, profile BtLate, latency policy 2, timing 0.219999999).
- P2a, HEADSET with the profile bank loaded, expect Headphones and binaural: PASSES under M11. The Headphones row says spatial "binaural" explicitly, and ResolveFields (output_profile_select.cpp:113) takes the built-in spatial only for INHERIT.
- P2b, HEADSET with only Main loaded (Load(false)), expect the built-in binaural: fails under M11 (spatial_effective 1).

Brief: wp/WP-12-docs-acceptance.md §1 lists exactly the 9 cases; none of them names HEADSET or another transport.

Housekeeping: at about 07:09 UTC my first tar copy went into /home/user/sonus-refute/scratch/wp12/verify-test/src. Another verifier with the same label had files there (bus_graph.orig.cpp, build-mut), and the extraction may have reverted a mutation they had in place. My later work used only hsbt/ and hsbt-build/.

**Verifier (fixAdvice).** Smallest correct fix, documents only: in spec/interface/acceptance/device-adaptive-audio.md:45, add the tests that actually prove the headset part to the evidence column: `api_indep_output_profile_test` (`BinauralFallbackConditions`, case headset) and `core_output_profile_select_test` (`BuiltinTableAllKindsAndLayouts`). Optionally also cite integration_indep_output_profile_pipeline_test for the transport filter.

No change to the acceptance test is required by the brief.

If cases are added anyway:
- Transport: report BLUETOOTH_HEADPHONES over USB with both banks loaded, and expect BUILTIN, profile 0, latency policy DEVICE and timing 0.18.
- HEADSET: test it against the BUILT-IN, i.e. load only Main (Load(false)) and expect binaural. Do not use the bank row as the reviewer suggested: the bank profile Headphones sets binaural explicitly, so that case passes with HEADSET removed from the built-in table.

### 指摘 test-6: Two waits do not end in a named, bounded failure, contrary to the test's own header comment

- 重さ（指摘した側）: minor
- 場所: `tests/integration/device_profile_acceptance_test.cpp`:669
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The header (:12-14) says every wait is bounded in device periods and ends in a named failure. Two places do not. (1) In BluetoothLatencyPolicy, `SND_REQUIRE(r.WaitRefill())` sits inside the `run` lambda (:669). SND_REQUIRE expands to `return;` (tests/framework/include/snd/test/test.hpp:172-178), so it leaves only the lambda. The wait loop at :686 has no failure of its own and keeps calling run(1,1) up to 2000 times; each call can block up to 20 s of wall clock in WaitRefill (api_rig.hpp:129). A stalled audio thread would end in ctest's TIMEOUT 600, not in a named failure. (2) The rig's Step() only counts refill timeouts (api_rig.hpp:163). Only DeviceChange checks refillTimeouts == 0 (:450); the other 8 cases do not. This only matters when the audio thread stalls; in my runs nothing timed out.

**Evidence.** Derivation from the code lines above. In 200 + 50 + 120 gcc Debug runs, 30 + 10 TSan runs and 5 ASan runs no wait timed out.

**Reproduction.** none (by reading)

**Suggested fix.** Make `run` return bool and SND_REQUIRE its result at the call sites. Give the :686 loop a named failure the way StepUntil does. Check `r.refillTimeouts == 0` at the end of every case.

**Verifier (correctedClaim).** Two narrower claims hold.

(1) In Acceptance.BluetoothLatencyPolicy, `SND_REQUIRE(r.WaitRefill())` at device_profile_acceptance_test.cpp:669 exits only the `run` lambda. It also skips `snd_update` and `r.device.Pump(1)` for that period. If the audio thread stops rendering, the device never consumes another frame. Every later `run()` call then waits the full 20 s in `WaitRefill` (api_rig.hpp:129). The :686 loop can repeat this up to kMaxPeriods = 2000 times (about 40,000 s), so ctest kills the binary at TIMEOUT 600. The three cases after it in the binary (BankUnloadFallsBack, OldConfigIsUntouched, SurroundNeedsAWideRender) then never run.

Part of the reviewer's claim is wrong. The stall does produce a named failure: ":669: FAILED: r.WaitRefill() (required)" is printed and flushed every 20 s. The defect is that the case never ends, not that the failure is unnamed. The claim that ":686 has no failure of its own" is literally true but harmless. When the audio thread runs and BtLate never arrives, the loop stops after 2000 periods and :690 `SND_CHECK_EQ(s.profile, snd_hash_id("BtLate"))` names the failure.

This is the only wait in the file that does not end under a stall. Waits built on `Rig::Step` (StepUntil) still finish with their own named failure within about a minute. `Step` always pumps the device, and once the device has consumed more frames than were rendered, the rig's unsigned `ahead = blocksRendered*256 - framesConsumed` (api_rig.hpp:132) wraps around and `WaitRefill` returns true at once.

(2) `Rig::Step` only counts refill timeouts (api_rig.hpp:163). Only DeviceChangeNotifiesAndSwitchesBankProfile checks `refillTimeouts == 0` (:450). In the other 8 cases a stall is reported under a different name, or its cause is hidden. This is a diagnostic gap only: no false pass was found, and every stall still turns the test red.

**Verifier (evidence).** Code: test.hpp:172-178 shows that SND_REQUIRE is `ReportFailure(...,"(required)"); return;`. Inside the void lambda at :667-682, that return skips :672 snd_update and :680 Pump. runner.cpp:62-76 shows that ReportFailure prints to stderr and flushes immediately. driver_core.hpp:99 says framesConsumed counts "frames handed to the device (incl. silence)", and driver_core.cpp:245 bumps consumed_ by the requested frames. cmake/SonusModule.cmake:170 registers one ctest entry per binary, and tests/integration/CMakeLists.txt sets TIMEOUT 600. `grep refillTimeouts` matches the test file only at :450.

All runs used the prebuilt gcc Debug binary, with the audio thread stalled by a gdb non-stop breakpoint on DriverCore::Service. The scripts are in /home/user/sonus-refute/scratch/wp12/verify-test/.
- Baseline: the unmodified binary passes all 9 cases in 1.46 s (run1.txt).
- BluetoothLatencyPolicy, stalled at Service hit 81 (stall-bt-long.txt): from 07:16:52 to 07:27:32 (640 s) it printed 32 lines of ".../device_profile_acceptance_test.cpp:669: FAILED: r.WaitRefill()  (required)", one every 20 s, and nothing else. The case never ended, so it outlasted TIMEOUT 600.
- ManualChoice, stalled right after snd_select_output_profile (arm-count.gdb, stall-manual-count.txt): StepUntil ran its 2000 periods in 61 s (07:27:44 to 07:28:45) and ended with ":212: FAILED: false  manual Headphones: not observed within 2000 periods". gdb read `refillTimeouts=3` at that moment, but the test never reports that value.
- AutoCanBeStopped, stalled at hit 81 (stall-auto.txt): 104 lines of ":547: FAILED: ... mode OFF: block N moved the mix", then "AUTO picks the bank profile: not observed within 2000 periods", all within 65 s. The stall is blamed on mode OFF, and no refill timeout is named.

Not run: an actual ctest TIMEOUT. That result is derived from the 640 s observation and the 2000 × 20 s bound.

**Verifier (fixAdvice).** (1) Change `run` to `[&](int periods, int ph) -> bool`. Use `if (!r.WaitRefill()) return false;` in place of the SND_REQUIRE, and `return true;` at the end. Call it as `SND_REQUIRE(run(150, 0));`, `for (...) SND_REQUIRE(run(1, 1));` and `SND_REQUIRE(run(150, 2));`. The case then ends at the first refill timeout with the named failure. No extra message is needed for the :686 loop, because :690 already names a missing BtLate.

(2) This is a nit. Make refill timeouts visible with one line in `Acc`: either `~Acc() { SND_CHECK_EQ(refillTimeouts, 0u); }`, or add `refillTimeouts` to the StepUntil failure message at :212. Alternatively, reword the header at :12-14 to say that the per-period refill wait is bounded at 20 s of wall clock and counted. No acceptance-report change is needed, because the report makes no claim about this.

## 観点: docs（README・設計書・CONTRACTS.md の D 番号を木と照らす: 書いてあることがコードと合うか、人が手順どおりに進められるか）

### 確かめて問題が無かったこと

The output-chain order matches the code. core/src/bus_graph.cpp:225-227 calls RunOutputChain(im) and then AnalysisMixOutput(im). core/src/output_chain.cpp:11-14 runs BinauralOutputStage then OutputStageProcess. core/src/frame.cpp:71-76 interleaves after core::Render. So design.md 4.6's 'バス → 仮想スピーカー → 出力段 → メーター → インターリーブ' is right.

The built-in table and the selection rule in design.md 4.7 and README match core/src/output_profile_select.cpp: BuiltinFor; Specificity = transport 2 + layout 1; Precedes is specificity > priority > bankSerial > row; the bank serial is registerSerial. core_output_profile_select_test passes (gcc Debug), and its BuiltinTableAllKindsAndLayouts expectations agree with the text.

The binaural sentence matches the code. Paths come from InitBinaural (VOICE for 2-channel, VIRTUALISER for 4/6/8). kMemberBonus 0.85 gives the 15 % hysteresis and kSwapSeconds 0.020 the 20 ms crossfade. LOD lowers the limit (EffectiveLimit), the mono fallback is F9, and there is no HRTF data.

The notification path in design.md 2.6 matches api/compose/c_api_device.cpp, device_info.cpp RefreshDeviceInfo / DeliverDeviceChanged and the latency re-read. The downmix sentence matches compose.cpp BridgeDownmix (output_downmix != 0 && inCh > outCh && inCh >= 4).

Every D-number cited exists and says what the text claims: D-95, D-221 to D-239. Every item of the brief's §2 list is present. There are no model names or session jargon in the three diffs.

README commands:
- The default configure without the submodule stops with exactly the message the README and opus.md describe. I ran it in scratch.
- The device-info program compiles against snd/sonus.h only. It is warning-free with -Wall -Wextra -Wconversion -Wsign-conversion -Werror under gcc 13, and also compiles with clang 18.
- I linked it as written in a symlinked copy of build/. Without a card it prints 'snd_create failed: -3'. With the README's ALSA null-PCM config it printed 'at start: kind 0 ... source 1 ... name "default"', as the README says.
- The surround recipe compiles. Acceptance.SurroundNeedsAWideRender passed (FL 0, FR 0, BL 93.05, BR 93.05), and ApiOutputProfile.SurroundRecipe passed.
- The whole acceptance test passes in the Debug build (9/9).
- The MSVC wording matches cmake/SonusOptions.cmake:7-20. The libopus wording matches .gitmodules and third_party/opus.md. No '同梱' remains for libopus.

The decoded-number table in the README matches types.h. The expected values in the Windows, macOS, iOS and Linux rows match the mapping tables in device_kind.cpp.

design.md:273 ('2 ブロックほどで') I checked by instrumenting a scratch copy of BankUnloadFallsBack. Per-block levels were −12.0 dB up to block +1 after the unload, −4.31 dB at block +2, and +0.0003 dB from block +3, so the text is roughly right.

CONTRACTS.md: only D-230 and D-236 changed, and only by replacing the 'measured later' sentence with values. There is no contract change.

### 確かめていないこと

I did not run anything on Windows, macOS or iOS, or on a real Linux sound card; none exists here. So I could not test whether Apple ld rejects --start-group, the clang-on-Windows .lib naming, or the real CHANGED behaviour. The Linux claims rest on the code plus the passing mapping test. I did not configure clang-18, ASan/UBSan or TSan builds, because my lens is the documents and the commands. I did not run Praesidium (not my lens). Beyond what touches design.md, README and D-230/D-236, I did not review the acceptance report or its §3 matrix.

Note: in the Opus-off Debug build the acceptance test's residuals (0.0069 / 0.0055 dB) and surround energy (93.05) differ from report §7.5 (0.0673 / 0.0178 dB, 93.19). The code is unchanged since 99e1bf1. The likeliest cause is the Opus-on configuration the report used, but I did not verify that.

I found 2 more minor items and dropped them: the README feature line says 'HDMI のステレオ' where the code also covers UNKNOWN / MONO HDMI, and the README recipe does not say that a game supplying its own device must call snd_report_output_device before the query.

No memory notes were used, and I have nothing new to save.

### 指摘 docs-1: Surround: on Linux (ALSA) the speaker layout is never reported, so the README and design.md surround promises never apply there, and no document says so

- 重さ（指摘した側）: major
- 場所: `README.md`:266
- 反証の側の判定: confirmed、重さ major

**Claim.** README.md:266-268 says that with the default 2-channel render, a 5.1 / 7.1 device sets SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK in the queried state, and that querying right after snd_create tells the game to re-create. design.md:274 says the same. On Linux the ALSA backend always publishes speaker mask 0, so the layout is always UNKNOWN. The flag is therefore never set and the recipe never re-creates, even on a real 5.1 card. This limit is missing from the README limits (README.md:26-32), the surround section, design.md 4.7 and the acceptance report's gap list.

**Evidence.** platform/src/common/device_kind.cpp:541: "The speaker layout is never known on ALSA (mask 0)." Every return of MapAlsaEndpoint (:560-573) passes mask 0u to Make(). The WP-02 brief, line 203, says "Mask always 0". core/src/output_profile_select.cpp Finish() sets SURROUND_ACTIVE / SURROUND_FALLBACK only when IsSurroundLayout(used_.layout). I ran the README recipe verbatim (scratch review-docs/readme-run/recipe_main.cpp, linked as README:201-203 shows) against the ALSA backend (ALSA_CONFIG_PATH null PCM): `wanted 0: layout 0 mask 0x0 channels 2 render 2 kind 0 source 1; state flags 0x0`, so no FALLBACK flag and no re-create. The null PCM only illustrates this; the derivation from device_kind.cpp holds for every ALSA PCM. design.md 2.6 also says unknown values come only from what 'OS が言わない', but ALSA has a channel-map API that Sonus does not read.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp12/review-docs/readme-run && ALSA_CONFIG_PATH=$PWD/null.conf ./recipe_main

**Suggested fix.** Add to the README limits, the README surround section, design.md 4.7 and the acceptance report's gaps: 'Linux（ALSA）ではスピーカー配置を読まないので常に不明。SURROUND_FALLBACK は立たず、この手順では作り直さない。5.1 / 7.1 の Linux ではゲームが自分で output_channels を決める'. Alternatively, mark it as an owner decision.

**Verifier (correctedClaim).** The finding holds. On Linux the ALSA backend always publishes speaker mask 0. As a result snd_output_device_info.speaker_layout is always UNKNOWN there, and SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK and SURROUND_ACTIVE are never set. This stays true when the game creates with output_channels 6 or 8. The README surround recipe therefore never re-creates on Linux, and the game cannot supply the layout itself: snd_report_output_device returns SND_ERR_UNSUPPORTED while Sonus's own OS backend is active (FINAL O3). None of the four places the reviewer names mentions this limit: README limits (README.md:26-32), the README surround section (README.md:264-296), design.md 4.7 (:274) and the acceptance report (gaps 6.1 :295-307, Linux checklist 5.4 :266-273). README.md:267 states unconditionally that a 5.1 / 7.1 device sets SURROUND_FALLBACK, and acceptance report :281 expects SURROUND_FALLBACK on any 5.1 / 7.1 machine. Both are false for Linux.

Two corrections to the reviewer's write-up:
- The aside about design.md 2.6 (:124) and README.md:20 overreads them. Those lines say that what the OS does not report stays unknown; they do not say that unknown comes only from OS silence. It is still true that ALSA has a channel-map API (/usr/include/alsa/pcm.h:651 snd_pcm_query_chmaps) and that Sonus does not read it (no 'chmap' anywhere in platform/).
- Rear placement itself does not depend on the reported layout. core/src/sys_render.cpp:65-80 picks the pan layout only from the render channel count (dsp::LayoutForChannels(outChannels)). So on Linux a game that creates with output_channels 6 / 8 on its own still places sounds behind; only the flags stay 0. This was derived from the code, not run. It also means design.md:274 ('配置が QUAD / 5.1 / 7.1 で、描画が4 / 6 / 8チャンネルのときだけ後方へ配置し') is stricter than the code: the reported layout drives only the flag.

**Verifier (evidence).** Code, worktree 69964bd:
- platform/src/common/device_kind.cpp:541 has the comment "The speaker layout is never known on ALSA (mask 0)". Every return of MapAlsaEndpoint (:560-573) calls Make(..., 0u, ...), and Make (:167-175) stores its second argument as speakerMask.
- device_kind.cpp:97-100 SpeakerLayoutFromMask returns SND_SPEAKER_LAYOUT_UNKNOWN for mask 0 ("a channel count never makes a layout", D-222). api/compose/device_info.cpp:155 is the only place speaker_layout is derived.
- core/src/output_profile_select.cpp:147-150 sets SURROUND_ACTIVE / SURROUND_FALLBACK only when IsSurroundLayout(used_.layout).
- platform/src/linux/alsa_output_device.hpp:25 says "the speaker layout is never known". The WP-02 brief :203 and :241 say "Mask always 0".
- No document states the limit. grep of README.md, spec/architecture/design.md, spec/interface/acceptance/device-adaptive-audio.md, spec/interface/CONTRACTS.md and the proposal for ALSA/Linux together with 配置/layout/mask/サラウンド finds nothing. FINAL.md §6 gaps (:541-548) and the WP-12 brief limits list (:82-85) do not list it either, so the omission is inherited and not decided.

Run (my own harness, built against the prebuilt Debug libraries of /home/user/sonus-refute/wt/wp12/build with the README link line): /home/user/sonus-refute/scratch/wp12/verify-docs/run/probe.cpp, run with ALSA_CONFIG_PATH pointing to a file containing 'pcm.!default { type null }'. Output:
- `output_channels=0: kind 0 transport 0 layout 0 mask 0x0 channels 2 render 2 source 1 name "default"; state flags 0x0; recipe wanted 0 -> no re-create`
- `output_channels=6: ... layout 0 mask 0x0 channels 6 render 6 source 1 ...; state flags 0x0; recipe wanted 0 -> no re-create`
- `output_channels=8: ... layout 0 mask 0x0 channels 8 render 8 ...; state flags 0x0; recipe wanted 0 -> no re-create`

/home/user/sonus-refute/scratch/wp12/verify-docs/run/probe2.cpp, same null PCM: `snd_report_output_device with the ALSA backend active -> -15 (SND_ERR_UNSUPPORTED = -15)`. So a game cannot inject the layout on Linux.

This reproduces the reviewer's result, but the null PCM only illustrates it. The general claim follows from the code above, which applies to every ALSA PCM (hw:, hdmi:, surround51, plug). Not run: a real multichannel ALSA card, and an audio capture showing rear placement with a 6-channel render on ALSA (that point is derived from sys_render.cpp:65-80).

Severity: major. No code is wrong and Linux falls back to the documented stereo default. But README.md:267 makes an unconditional claim that is false on Linux, the default backend of the only platform verified here. The acceptance report's gap list, the formal list of what cannot be done, leaves out a whole-platform limit of an acceptance-condition feature, and checklist row :281 predicts a flag Linux never produces. Under the owner's rule (未実装・未確認を完了と書かない; over-claiming is a defect like a failing test), this has to be fixed before the report can stand.

**Verifier (fixAdvice).** Documents only, no code change:
(1) README.md limits (:26-32), one bullet: 'Linux（ALSA）ではスピーカー配置を読まない（チャンネルマップを読まず、マスクは 0）ので配置は常に不明。SURROUND_FALLBACK / SURROUND_ACTIVE は立たず、ゲームの報告も OS のバックエンドが動いている間は受け付けない（O3）。'
(2) README surround section (:264-296), one sentence after the recipe: 'Linux（ALSA）では配置が常に不明なので、この手順では作り直さない。5.1 / 7.1 で後方へ配置するには、ゲームが自分で（設定などから）output_channels を 6 / 8 にして作る（後方への配置は描画のチャンネル数で決まる。フラグは立たない）。'
(3) design.md 4.7 (:274): add the same Linux sentence. Optionally reword 'のときだけ後方へ配置し' to say that rear placement follows the render channel count and only the flags need the reported layout.
(4) Acceptance report:
- add the limit as a bullet in 6.1;
- add a row to the 5.4 Linux table: 配置 → UNKNOWN（マスク 0）;
- qualify row 5.5 :281 'Windows / macOS / iOS（Linux は配置が不明でフラグは立たない）'.
Optionally record the choice as an owner decision (e.g. O16: read the ALSA channel map with snd_pcm_get_chmap) rather than leaving it implicit. Implementing chmap reading is out of scope for WP-12.

### 指摘 docs-2: README limits and the design.md §7 row understate what was never checked (Linux real devices, Apple never compiled, Windows never run)

- 重さ（指摘した側）: major
- 場所: `README.md`:32
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** README.md:32 says 'Windows・macOS・iOS・Android の実機では、まだ 1 台も確かめていない'. Leaving Linux out implies that Linux was checked on real hardware, but it was not. The bullet also presents real devices as the only gap. In fact the 562 added lines of Apple platform code were never compiled, and the Windows code was only compiled (MinGW), never run. The README macOS / iOS build sections (README.md:121-143) still give build and test commands with no warning that they were never run on this branch. design.md:379 ('同等（実機での種類の取得は未確認）') has the same understatement. The acceptance report states all of this correctly, so the README contradicts it.

**Evidence.** README.md:146 itself: 'この環境（Linux のコンテナ、サウンドカード無し）では確かめていない'. The README Linux table rows (:253-256) are all '未確認'. Acceptance report :10-11: 'Windows のコードはコンパイルのみ、Apple のコードはビルドしていない、実機は 1 台も確かめていない'. `git diff --stat 979a121 69964bd -- platform/src/apple` gives 9 files, 562 insertions. I ran `SND_DEVICE_TEST=1 build/platform/test/platform_device_play_test` here: '5 test(s) run, 2 failed' (DefaultDeviceOneSecondSine, AudioDriverOneSecond: no sound card). So no real-device run is possible in this container.

**Reproduction.** none (by reading), plus the play-test run above

**Suggested fix.** README.md:32: 'Linux・Windows・macOS・iOS・Android のどの実機でも、まだ 1 台も確かめていない。Windows のコードはコンパイルだけ（MinGW）、macOS / iOS のコードはこの変更のあとビルドしていない'. Add the same note to the macOS / iOS build sections. Change design.md:379 to '（Windows はコンパイルのみ、Apple は未ビルド、実機は未確認）'.

**Verifier (correctedClaim).** Only a narrow part of the finding holds. README.md:32 is the one-line summary of what was never checked. It names "Windows・macOS・iOS・Android" and leaves out Linux real sound cards. HANDOFF.md:157 ("…Android の実機、実物のサウンドカード") and the acceptance report (:10-11, :32, :37) both include them. So the summary line is incomplete. But the README does not claim that Linux was checked. The section that :32 points to says Linux was not checked (README.md:147), and all four Linux rows (README.md:253-256) say 未確認. This is an incomplete summary line, not an overclaim.

The other parts are refuted:
(a) The README does say that Windows was only compiled (README.md:109).
(b) Nothing in the README or design.md says that the Apple code compiles.
(c) The macOS / iOS build sections (README.md:121-143) are unchanged since the base 979a121, and the brief limited README stale-text fixes to two named items.
(d) design.md:379 is a true caveat in a capability column (同等 / 近似 / 対象外). That column is not a record of what was tested.

**Verifier (evidence).** All of this was done by reading the worktree at 69964bd, plus one run.

1. README.md:32 says: "Windows・macOS・iOS・Android の実機では、まだ 1 台も確かめていない（下の「出力機器の種類の確認（実機）」の表を埋める）". Linux is not named.
   - The section it points to opens with README.md:147: "Sonus が機器をどう報告するかは、この環境（Linux のコンテナ、サウンドカード無し）では確かめていない".
   - README.md:225 says every cell stays 未確認 until a person checks it on a real device.
   - README.md:253-256 (the Linux HDA analog, HDMI, USB DAC and PulseAudio/PipeWire rows) are all 未確認.
   - README.md:100 says the ALSA test runs without a sound card.
   - So no line in the README says Linux real hardware was checked.
   - The only gap is against HANDOFF.md:157, which lists "実物のサウンドカード", and acceptance report :37 ("1 台も確かめていない").

2. I ran `SND_DEVICE_TEST=1 /home/user/sonus-refute/wt/wp12/build/platform/test/platform_device_play_test`. Output: "ALSA lib ... Unknown PCM default", "device_play_test.cpp:205: FAILED: driver.Start(...)", "5 test(s) run, 2 failed". There is no sound card here, so no Linux real-device result could exist. This matches the reviewer's run.

3. Windows: README.md:109 (added by WP-12) already says "`cl` / `clang-cl` での実際のビルドはまだ確かめていない（このリポジトリで確かめたのは MinGW-w64 でのコンパイルだけ）". The README states that Windows was only compiled.

4. Apple:
   - `git diff --numstat 979a121 69964bd -- platform/src/apple` gives 562 insertions in 9 files. The reviewer's count is right.
   - `grep -n "Apple|ビルドしていない|コンパイル|確かめ" README.md` finds no claim that the Apple code was built or compiled.
   - `git diff 979a121 5e01061 -- README.md` is empty.
   - In the WP-12 hunk `@@ -122,6 +142,159 @@`, the macOS / iOS sections are only context lines: none of README.md:121-143 is added or changed. The same text is at lines 101-123 of `git show 979a121:README.md`.
   - The brief (WP-12-docs-acceptance.md §3) says "Stale text (fix only these…)" and names only the MSVC sentence and the libopus wording.
   - Build instructions that were never run are not a claim that a check was done.

5. design.md:379: "同等（実機での種類の取得は未確認）". This is the 判定 column of §7. Its header (design.md:356) defines that column as 同等 / 近似 / 対象外, a capability judgement. The caveat is true.
   - The brief asked only for "a row" in §7.
   - design.md has no line saying the Apple code compiled.
   - design.md:600 does give a build status for the Tela tab. That asymmetry is at most a nit.

6. The acceptance report and the README do not contradict each other. The README says the details are in the acceptance report (README.md:25). That report carries the precise statuses: Windows コンパイルのみ (:34), Apple 未確認 / ビルドしていない (:35), Linux real cards 未確認 (:32).

Severity: minor, not major. No reader of the full README is told that Linux was verified. The gap is that the summary line is less complete than HANDOFF §6 and the acceptance report.

**Verifier (fixAdvice).** Smallest correct fix, one line in README.md:32. Make it: "Linux（実物のサウンドカード）・Windows・macOS・iOS・Android の実機では、まだ 1 台も確かめていない（下の「出力機器の種類の確認（実機）」の表を埋める）。"

Optional, to match acceptance report :10-11 and help the person doing the real-device check: append "Windows のコードは MinGW でのコンパイルだけ、macOS / iOS のコードはこの環境ではビルドしていない。" The macOS / iOS build sections and design.md:379 need no change for correctness. If design.md:379 is touched for consistency with design.md:600, "同等（Apple のビルドと実機での種類の取得は未確認）" is enough.

### 指摘 docs-3: README procedure says a CHANGED line appears on every plug / default switch / Bluetooth connect, which is false on Linux; it also says Linux USB devices always report EXTERNAL_DAC

- 重さ（指摘した側）: minor
- 場所: `README.md`:151
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** README.md:150-151 tells the person to plug and unplug headphones, switch the default output and connect Bluetooth, and says 'そのたびに `CHANGED:` の行が 1 つ出るはず'. On Linux none of these three actions produces a CHANGED. README.md:30 says 'macOS / iOS / Linux の USB の機器は、何がつながっていても `EXTERNAL_DAC`'. On Linux that holds only when the PCM is exactly an `hw:` PCM of a USB-Audio card. Through default, dmix or plughw the kind is UNKNOWN.

**Evidence.** platform/src/linux/alsa_output_device.cpp:268-278: the ALSA backend posts CHANGED only after LOST and a successful re-open (WaitForReopen). Nothing watches jacks or sound-server sinks (device_kind.cpp:537-541: 'a sink switch inside the sound server produces no event here', jack not read, O15). Acceptance report §5.4: 'PulseAudio / PipeWire の既定 | UNKNOWN。シンクの切り替えでイベントは出ない'. device_kind.cpp:560-562: routed prefixes (default, dmix, plug, pulse, ...) and non-hw PCMs map to the UNKNOWN row. platform/test/device_kind_test.cpp:929 pins `{"dmix:CARD=0", other, "", "USB-Audio", ..., 0, 0}` (a USB card through dmix gives kind 0). I ran `build/platform/test/platform_device_kind_test --filter DeviceKindAlsa`: 2 tests OK.

**Reproduction.** none for the real-device behaviour (no sound card); mapping test run as above

**Suggested fix.** In step 2, add: 'Linux では、抜き差し・既定の切り替え・Bluetooth の接続で CHANGED は出ない（出るのは、開いていた機器を失って開き直したときだけ）'. Narrow README.md:30 for Linux to 'USB の機器を `hw:` で開いたときは EXTERNAL_DAC（既定の機器経由なら不明）'.

**Verifier (correctedClaim).** Part 1 holds in a narrower form. README.md:150-151 tells the reader that each of three actions should print one `CHANGED:` line: plugging or unplugging headphones, switching the default output, and connecting Bluetooth. On Linux that is wrong for the jack, the default switch and the Bluetooth connect on any device. On the default device (device_index 0, the README program's default, routed through PulseAudio / PipeWire) none of the three actions prints a line. The reviewer's absolute form is false: "on Linux none of these three actions produces a CHANGED". If Sonus opened a USB headset or DAC directly (by index: `hw:` or `front:`), unplugging it loses the PCM and prints a `CHANGED:` line with flags 0x1 (LOST). Plugging it back in prints another line, flags 0x0, once the re-open succeeds. The README program prints the label "CHANGED" for every device callback (README.md:171), and a LOST alone already fires the callback. So the reviewer's fix wording ("only when the device is lost and re-opened") is also inaccurate.

Part 2 (README.md:30) is not a separate defect. The sentence is the brief's own decided wording (WP-12-docs-acceptance.md:83-84; FINAL.md:529 O5). README.md:27 already says the Linux default device is 不明. Both UNKNOWN and EXTERNAL_DAC map to the neutral profile (output_profile_select.cpp:83), so the stated consequence (no automatic binaural) is true. The reviewer's narrowing ("only when the PCM is exactly hw:") is itself wrong: `front:CARD=X` on a USB-Audio card is a type-hw PCM and also maps to EXTERNAL_DAC. The exact rule: EXTERNAL_DAC when the opened PCM is of hw type on a USB-Audio card and the name is not routed. default, sysdefault, dmix, plug, pulse and pipewire give UNKNOWN.

**Verifier (evidence).** Code (worktree 69964bd):
- The only Linux event sources are stream errors: alsa_output_device.cpp:247/255 (Suspended / Resumed), :267 (Lost, after ClosePcm), :278 (Changed, only in WaitForReopen after a successful re-open). Running grep for PostEvent, snd_ctl_subscribe, snd_hctl and udev in platform/src finds nothing else. No jack control and no sound-server sink is watched; device_kind.cpp:538-542 says so (O15, "a sink switch inside the sound server produces no event here").
- A LOST alone fires the public callback: compose.cpp:232-236 (LOST sets lostNow and infoDirty) -> device_info.cpp:201 and :162 (flags |= SND_DEVICE_INFO_LOST) -> :210 (state differs) -> :214 (change_count+1) -> :220-226 DeliverDeviceChanged. This matches the contract in sonus.h:141 ("fn runs ... when any field but change_count changed"). The README program prints "CHANGED" for every call (README.md:171).
- stream_policy.cpp:67-77: ENODEV, EIO, ENXIO, EBADFD, ESHUTDOWN and ENOTTY count as Lost. That a real USB unplug returns one of these was not run (no hardware).
- device_kind.cpp:518-526 (routed prefixes), :560-562 (routed, ioplug or private config -> UNKNOWN), :572 (hw && USB-Audio -> EXTERNAL_DAC). /usr/share/alsa/cards/USB-Audio.conf:179-197 defines front.0 as `type hw`.

Ran:
1. The README program, extracted verbatim from README.md:153-197 and built with the README's own link line against /home/user/sonus-refute/wt/wp12/build. A second copy adds one line, signal(SIGPIPE, SIG_IGN), for the loss simulation. Files: /home/user/sonus-refute/scratch/wp12/verify-docs/readme-changed/.
   - `ALSA_CONFIG_PATH=null.conf ./sonus_device_info 2` printed only the `at start:` line (kind 0, flags 0x0).
   - `ALSA_CONFIG_PATH=lose.conf ./sonus_device_info_sig 4` (default PCM = file plugin piping into `head -c 400000`) printed `CHANGED: ... flags 0x1 ... changes 1`, then `CHANGED: ... flags 0x0 ... changes 4` after the re-open, and so on. So on Linux a lost device and a re-opened device each print a `CHANGED:` line.
2. `build/platform/test/platform_alsa_test --filter ReopenAfterLoss`: OK, note "lost 2 changed 2 reopens 2".
3. `build/api/test/api_output_device_test --filter LostOrderAndFlag`: OK (the callback is delivered with LOST set).
4. `build/platform/test/platform_device_kind_test --filter DeviceKindAlsa`: 2 tests OK. I also built a harness (readme-changed/map_front.cpp) that calls MapAlsaEndpoint for a USB-Audio card. Results: hw:CARD=Headset,DEV=0 (type hw) -> kind 13 / transport 3. front:CARD=Headset,DEV=0 (type hw) -> 13 / 3. plughw:CARD=Headset,DEV=0 (type plug) -> 0 / 0. dmix:CARD=Headset,DEV=0 -> 0 / 0. sysdefault:CARD=Headset (hw) -> 0 / 0. default -> 0 / 0.

Not run: real hardware (a jack plug, a PipeWire sink switch, Bluetooth, a USB unplug). The no-line result for these comes from the code above.

Context: the acceptance report already states the Linux limit (device-adaptive-audio.md:275 and :301, "シンクの切り替えでイベントは出ない"). README.md:27 does not mention events, and README.md:223 asks the tester to record whether `CHANGED` appeared on plug / unplug. A Linux tester following README.md:150-151 would therefore expect lines that the tree never produces.

**Verifier (fixAdvice).** Smallest correct fix: one sentence after README.md:151. Suggested wording: 「Linux では、ヘッドホン端子の抜き差し・既定の出力の切り替え・Bluetooth の接続では行は出ない（既定の機器で動かしているときは、どれをしても出ない）。出るのは、Sonus が直接開いた機器（2 つめの引数で選んだ USB の機器など）を抜いたとき（flags 0x1 = 失った）と、挿し直して開き直せたとき（flags 0x0）だけ。」 Do not use the reviewer's wording "only when the device is lost and re-opened": losing the device already prints a line. README.md:30 needs no change. It is the brief's decided wording, line 27 covers the default device, and the consequence it states is true. If the owner wants it more precise anyway, write 「Linux は USB の機器を直接（`hw:` や `front:`）開いたとき」, not "only `hw:`".

### 指摘 docs-4: Real-device checklist: some rows cannot be filled by a person following the docs (iOS, internal statistics, non-Linux link line)

- 重さ（指摘した側）: minor
- 場所: `README.md`:208
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The README tables are presented as fill-in sheets. Three gaps stop a person who follows only the docs. (1) The 6 iOS rows (README.md:247-252) have no procedure: the device-info program is a command-line program, the README gives iOS steps only for platform_device_play_test, and that test does not print the device kind. (2) The full checklist the README points to (acceptance report :216, :217, :219) asks for `Stats().infoRefreshMaxNs`, the hash of the notified endpoint id and which PROPERTYKEY arrives. None of these is exposed by the public API, the tool or any test that runs on hardware. (3) README.md:208 says Windows / macOS link 'the same libraries', but the given command uses `-Wl,--start-group` / `--end-group`, `-lasound` and the `libsonus*.a` naming.

**Evidence.** platform/test/device_play_test.cpp:80 prints only `event kind/channels/rate/period`; nothing calls CurrentDeviceInfo. `grep -rn infoRefresh api/ livelink/ tool/ core/ contract/ platform/test/device_play_test.cpp` finds nothing; the field is read only in platform/test/{os_glue_logic,device_info_publish,indep_*}_test.cpp. The Linux command works as written: I built it in a symlinked copy of build/ (warning-free with -Wall -Wextra -Wconversion -Wsign-conversion under gcc). Not run: Apple ld rejecting --start-group, and a clang-on-Windows (MSVC target) build producing `*.lib` instead of `libsonus*.a`.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp12/review-docs/readme-run && g++ -std=c++20 -I contract/public/include sonus_device_info.cpp -Wl,--start-group $(find build -name 'libsonus*.a' -not -path '*/tool/*') $(find build/third_party -name '*.a') -Wl,--end-group -lasound -lpthread -o sonus_device_info && ALSA_CONFIG_PATH=$PWD/null.conf ./sonus_device_info 2

**Suggested fix.** Either give an iOS procedure (embed the program in an app target, or let the play test print snd_output_device_info), or mark the iOS rows as needing an app. Say how the infoRefreshMaxNs / hash / PROPERTYKEY rows are measured (a debug build with a print, or a developer-only row). Give the macOS link line explicitly (no group flags, frameworks) and note the clang/MSVC `.lib` naming.

**Verifier (correctedClaim).** The narrower claim holds. A person following only the docs cannot fill some real-device rows, and the Windows link advice at README.md:208 fails when tried.
(1) iOS: confirmed. README.md:247-252 has 6 iOS rows. The only way to read the device kind is a command-line program built with a Linux g++ line. The iOS steps (README.md:130-143) cover only platform_device_play_test, the only target made into an app bundle on iOS (platform/test/CMakeLists.txt:52-54). That test prints only the event kind, channels, rate and period (device_play_test.cpp:80), never the device kind or transport.
(2) Acceptance report: partly confirmed. Row :219 asks for `Stats().infoRefreshMaxNs`. That field exists only on the internal `PlatformOutputDevice::Stats()` (platform/include/snd/platform/platform_output_device.hpp:98). It is not in the public `snd_stats` (contract/public/include/snd/types.h:280-306), and the play test does not print it. Row :217 asks which PROPERTYKEY arrives; nothing logs it. The reviewer is wrong about the hash in row :216. The property-change path only continues when the hash matches (wasapi_notification_client.cpp:65-67, then the device thread at wasapi_output_device.cpp:532). So a CHANGED after a change with no format change already shows the hash matched; the hash does not need to be exposed. Row :216's 'open but stopped' case is also not covered by the README program, which never calls `snd_suspend`.
(3) README.md:208: confirmed, but the main defect is a different one than the reviewer named. With MinGW-w64, one of the two Windows toolchains the README names, `-Wl,--start-group` and the `libsonus*.a` names both work. What breaks is the library list. The program pulls in libsonus_livelink's socket.cpp.o, so it needs `ws2_32` as well as `ole32` and `avrt`. CMake adds it on its own (livelink/CMakeLists.txt:23-24); a person typing the command does not know to. On macOS, the group flags are rejected by LLVM's Mach-O linker (ld64.lld). Apple's own linker was not run, but it is widely reported to reject them as well. With clang targeting the MSVC ABI (the README's first Windows compiler), CMake names the archives `sonus*.lib`, so the `find ... 'libsonus*.a'` finds nothing. This is derived from the CMake module; not run on Windows.

**Verifier (evidence).** RAN, Linux: I took the program from README.md:144-197; it is byte-identical to the reviewer's copy. I built it in /home/user/sonus-refute/scratch/wp12/verify-docs/readme-run with the README line (cp -rs of wt/wp12/build). rc=0. Run with ALSA_CONFIG_PATH=null.conf it printed `at start: kind 0 transport 0 layout 0 ... source 1 changes 0 name "default"`. A link map of the same link (-Wl,-Map) shows libsonus_livelink.a(socket.cpp.o), (tcp.cpp.o) and (server.cpp.o) are pulled in.

RAN, MinGW: cross build of target `sonus` using the FINAL.md:457 [mingw] configure, in /home/user/sonus-refute/scratch/wp12/verify-docs/mingw/build-x. Result `[164/164] Linking CXX static library api/libsonus.a`, so the archives are named libsonus*.a. Then link.sh in that directory: the README line with `-lole32 -lavrt -lpthread` in place of `-lasound` gives rcA=1, with undefined references to WSAStartup, WSAPoll, socket, bind, recv, send, closesocket and others. Adding `-lws2_32` gives rcB=0. So `--start-group` and the naming are fine on MinGW, and ws2_32 is the missing library. The source of the need is livelink/CMakeLists.txt:23-24 (`if(WIN32) target_link_libraries(sonus_livelink PUBLIC ws2_32)`) and livelink/src/socket.cpp:14 (winsock2).

RAN, linker probes: `ld64.lld-18 ... --start-group --end-group` gives `error: unknown argument '--start-group'`. `lld-link-18 --start-group` only warns and ignores the flag. Apple's own linker was not run.

DERIVED: /usr/share/cmake-3.28/Modules/Platform/Windows-Clang.cmake:22,28 (__windows_compiler_clang_gnu) sets the static-library prefix to "" and the suffix to ".lib". Not run on Windows.

READ: README.md:247-252 (the iOS rows), :130-143 (the iOS steps are for the play test only) and :261-262 (points to the acceptance report for the full list). Acceptance report :216, :217 and :219. platform/test/device_play_test.cpp:80 and :130-135 (Stats is printed without infoRefreshMaxNs). grep finds infoRefresh only in platform/src and platform/test, never in contract/public, api, tool or livelink. Brief WP-12-docs-acceptance.md:78-81 ('so a person can fill them in') and :194 ('README checklist usable by a person without reading the code (dry run the commands)').

Not a false claim: every affected cell stays 未確認, and the acceptance report :168 says the program ran only on Linux. So this is a usability gap against the brief, not an over-claim.

**Verifier (fixAdvice).** These are the smallest changes, all in documents.
1. README.md:208: write out the link per OS instead of 'the same libraries'.
   - MinGW (MSYS2 bash): the same command with `-lole32 -lavrt -lws2_32` in place of `-lasound -lpthread`.
   - macOS: drop `-Wl,--start-group` / `--end-group` and add the three `-framework` flags.
   - clang targeting the MSVC ABI: the archives are `sonus*.lib`.
   A simpler alternative: tell people to build the program as a CMake target linking `sonus`. CMake carries the system libraries (ole32, avrt, ws2_32, the frameworks), and on iOS `MACOSX_BUNDLE` plus Xcode signing gives an app, as the play test already does.
2. Next to the iOS rows (README.md:247-252), say how to run the program on iOS: as an app target signed in Xcode. Otherwise mark those rows as needing an app.
3. In acceptance report rows :217 and :219, say how to measure: `infoRefreshMaxNs` is on the internal `PlatformOutputDevice::Stats()`, so add a Note to platform_device_play_test or use a debugger; the PROPERTYKEY needs a breakpoint or print at wasapi_notification_client.cpp:58. Or mark both as developer-only rows.
4. Row :216 needs no hash exposure: a CHANGED appearing answers it. Only mention calling `snd_suspend` for the 'stopped' case (not checked whether suspend stops the WASAPI stream).

### 指摘 docs-5: design.md says the output stage 'does not raise the level' but omits the measured onset overshoot and the missing limiter

- 重さ（指摘した側）: minor
- 場所: `spec/architecture/design.md`:261
- 反証の側の判定: refuted、重さ none

**Claim.** design.md:261 ends the output-stage description with '音量は持ち上げない（D-230）'. That is true of the makeup gain (0 dB). But the stage's low-cut filter transient makes the output exceed its input by up to about 4.3 % at onsets, with no clip or limiter. The tree shows this, the acceptance report lists it as a deviation (:91), and STATUS.md:225 records it. The design document, which the house treats as the authoritative description, presents the stage as never louder than its input.

**Evidence.** I ran `ctest --test-dir build-rel -R core_output_stage_test -V`: 'stage 2, amount 1.0: max |out| 0.958937, max |in| 1.327767; worst onset region out/in - 1 = +0.02826' and 'stage 3, amount 1.0: ... +0.01828'. STATUS.md:225: '低音を控えるフィルタの過渡応答で入力を最大で約 4.3 %（0.37 dB）超えることがある。上限のクリップもリミッタも入れていない'. Acceptance report :91 gives the same.

**Reproduction.** ctest --test-dir /home/user/sonus-refute/wt/wp12/build-rel -R core_output_stage_test -V | grep onset

**Suggested fix.** Append to design.md:261: '（メイクアップ 0 dB。低音を控えるフィルタの過渡で、立ち上がりに入力を最大約 4.3 % 超えることがある。リミッタは無い）'.

**Verifier (correctedClaim).** design.md:261 '音量は持ち上げない（D-230）' is true of the tree in the sense the tree itself uses. D-230 defines the phrase as 'メイクアップ 0 dB'. The code comment says the same in English: output_stage.hpp:8 'they do not raise the level (compressor makeup 0 dB)', and output_stage.cpp:15 'the stage never raises the level'. The test that pins it is named CoreOutputStage.PresetsNeverRaiseTheLevel. Each of these keeps the residual high-pass onset transient (up to about 4.3 % of peak, no ceiling) as a separate fact: output_stage.hpp:13-19, the deviation row at acceptance report :91, HANDOFF.md:176, STATUS.md §5. The overshoot exists, but design.md does not deny it. Leaving a recorded deviation out of a summary line that only points to D-230 is not a claim beyond the tree, and the brief does not ask design.md to carry it.

**Verifier (evidence).** The reviewer's numbers reproduce. Run: `ctest --test-dir /home/user/sonus-refute/wt/wp12/build-rel -R core_output_stage_test -V`. Output (my run is saved in /home/user/sonus-refute/scratch/wp12/verify-docs/ctest-output-stage-rel.txt):
- 'stage 2, amount 1.0: max |out| 0.958937, max |in| 1.327767; worst onset region out/in - 1 = +0.02826'
- 'stage 3, amount 1.0: max |out| 1.142028, ... +0.01828'
- both tests passed.
`indep_core_output_stage_test --filter PresetsNeverRaiseTheLevel` gives OK; its comment (:627) records +3.7 % at 60 Hz. So a per-onset peak overshoot exists and no limiter is applied (output_stage.hpp:5-6, :19 'No ceiling is applied (owner decision)').

That is not 'raising the level':
(1) The compressor makeup is 0 in both presets. kCompactComp and kTelevisionComp have element [5] = 0.0f (output_stage.cpp:21, :24), and element [5] is 'MakeupDb' (dsp/src/effects.cpp:84).
(2) The EQ only cuts: a Butterworth high-pass (Q 0.707) and a low shelf at -3 / -2 dB (output_stage.cpp:19-23).
(3) I derived the steady-state magnitude of the dry/wet mix |(1-a) + a·H_hp·H_shelf| over 1 Hz–24 kHz for amounts 0.25 to 1.0 (script /home/user/sonus-refute/scratch/wp12/verify-docs/gain_bound.py). Its maximum is 1.000000 (0.000 dB) for both presets, so the stage applies no gain anywhere. The only excess is the high-pass step transient, exp(-π) = 0.0432, which is a peak/phase effect, not a level increase. In the reviewer's own run the whole-run peak of the output stays below the input (0.959 / 1.142 vs 1.328).
(4) The tree uses exactly this meaning:
- output_stage.hpp:8-9 'do not raise the level (compressor makeup 0 dB)', then :13-18 'What remains is the EQ's own transient … up to about 4.3 %'.
- core_output_stage_test.cpp:818 is named PresetsNeverRaiseTheLevel. It checks the whole run strictly and accepts the per-onset excess up to 0.05.
- D-230 (CONTRACTS.md:619) '音量を持ち上げない（メイクアップ 0 dB）'.
design.md:261 ends with '（D-230）'.
(5) The required documentation is present. Prompt b-implementer-WP-12.md:24 requires 'the stage overshoot' in the deviations list, and it is at acceptance report :91. The brief's design.md 4.6 item (WP-12 brief §2) asks only for the chain order and for a stage that the runtime owns and that is not a bank effect. FINAL.md has no output-stage overshoot wording.

A side note outside this finding (not part of WP-12's change): the rationale sentence in D-230, '持ち上げると立ち上がりで入力より大きくなり、フルスケールを超えるため', is where a reader could infer 'no overs at 0 dB'. `git log -S` shows it comes from the earlier commit 7b373cd; WP-12 changed only the measured values in that row (`git diff 5e01061 69964bd -- spec/interface/CONTRACTS.md`).

**Verifier (fixAdvice).** No change is needed. design.md:261 is accurate and consistent with D-230, the code comments and the test name. If the owner wants the summary to point at the residual transient anyway, the smallest edit is a cross-reference rather than new numbers in design.md: append '（立ち上がりの過渡で入力のピークをわずかに超えることがある。受け入れの報告「依頼との違い」）'. A better place for that sentence, if anywhere, is the existing D-230 row, whose pre-existing rationale is the text that could be read as 'no overs at 0 dB'.

### 指摘 docs-6: D-230 / D-236 timings are single runs stated to 3-4 digits; reruns here do not reproduce the output-stage figures

- 重さ（指摘した側）: minor
- 場所: `spec/interface/CONTRACTS.md`:624
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The machine, compiler, build type and SIMD path are given, and every byte and count figure reproduces exactly. The timing figures are one run each, with no repeat count or spread. My reruns of the 2-channel output stage were never near the stated average. The binaural totals varied by up to 60 % between runs, so the D-rows present a point value as 'the' cost.

**Evidence.** Exact matches: +2 allocator calls / 4352 B (1536 Tables + 2816 DspPool), 10496 B for 8 channels, 2840 B for max_snapshots 1; binaural state 640 / 1152 / 2176 B; kernelPeak 24 (cap 24); SIMD sse2; build-rel CMAKE_CXX_FLAGS_RELEASE '-O3 -DNDEBUG'; gcc 13.3. Timings (build-rel, `taskset -c N`, load average 0.2-1.0, 14 runs): 'output stage alone, 2 channels' avg 25.2-32.0 µs and p99 44-66 µs, against D-230's 19.9 / 36.8. 8 channels: avg 56-70 µs, against D-230's 45.3. core_binaural_load_test, 5 runs: 128 binaural 2820-4357 µs, against D-236's 2641; per voice 18.5-28 µs, against '約 17.0'. The `ctest -R 'core_binaural_load_test|core_output_stage_load_test' -V` rerun also passed, with stage off 770.2 / on 810.0 µs.

**Reproduction.** cd /home/user/sonus-refute/wt/wp12/build-rel/core/test && for c in 0 1 2 3; do taskset -c $c ./core_output_stage_test | grep alone; done

**Suggested fix.** State the run count and the range (or the median over N runs) in D-230 / D-236 and in acceptance report §7. Alternatively, mark the timings '1 回の測定、この共有の機械では ±数十 % ぶれる'.

**Verifier (correctedClaim).** This narrower claim holds. Each timing figure in D-230 (spec/interface/CONTRACTS.md:619, not :624, which is D-235) and in D-236 (:625) is copied from the Note lines of a single run. So are the figures in acceptance report §7.1/§7.2 (spec/interface/acceptance/device-adaptive-audio.md:342-372). D-230 and D-236 do not say they come from one run. They also leave out the condition that §7 states, "ほかに何も動かしていないとき". Neither gives a spread between runs. The only reruns quoted are the two for the churn maximum.

The output-stage-alone figures do not reproduce on this host. In 50 reruns the averages were 24.79–31.60 µs for 2 channels (doc: 19.92) and 55.19–73.55 µs for 8 channels (doc: 45.32). The binaural figures run 12–20 % above the doc.

These parts of the finding do NOT hold:
- I could not reproduce "binaural totals varied by up to 60 % between runs". My spread over 5 runs was 8 %, and the reviewer's saved log has only one binaural run, at 2820.4 µs.
- "The D-rows present a point value as 'the' cost" is overstated. The rows carry the date, machine, compiler, -O3, SSE2 and block size. D-230 itself says the 128-voice stage difference was smaller than the measurement noise. D-236 quotes the churn reruns.
- The method, copying one ctest run's Note lines with the machine, compiler, build type and SIMD path, is exactly what brief WP-12 §4 item 7 prescribed.
- No conclusion depends on the exact values. The budget of an average under 30 % per scene still holds in every rerun.

**Verifier (evidence).** All runs used the prebuilt /home/user/sonus-refute/wt/wp12/build-rel: gcc 13.3.0, CMAKE_CXX_FLAGS_RELEASE '-O3 -DNDEBUG', Opus off. Logs are in /home/user/sonus-refute/scratch/wp12/verify-docs/.

(1) Single run. Acceptance report :345-346 gives the one ctest command and says "（ほかに何も動かしていないとき）。数字は各テストの note の行の写し". D-230 (CONTRACTS.md:619) lists the conditions without the single-run or quiet-machine note, and D-236 says "条件は D-230 と同じ". Brief WP-12-docs-acceptance.md §4 item 7 asks for exactly this: "measured by you ... ctest ... -V and copy the Note lines", with machine, compiler, build type and SIMD path. It does not ask for a run count.

(2) Output stage alone, `core/test/core_output_stage_test --filter CostNote`, from 8 runs plus 6 full-binary runs:
- 24 runs pinned with `taskset -c 0..3` at load average about 4 (two cc1plus processes running): stage-alone-runA.txt.
- 12 runs pinned at load 1.9 with no compiler in the container: stage-alone-runB-quiet.txt.
- 6 runs of the whole binary without taskset, as ctest runs it: stage-alone-runC-fullbinary.txt.
- 8 runs at load 0.8: stage-alone-runD-lowload.txt.

Across all 50 runs the 2-channel average was 24.79–31.60 µs, against 19.92 in the doc (p99 38.8–98.5 against 36.83). The 8-channel average was 55.19–73.55 µs, against 45.32. No run came within 24 % of the recorded value. The test takes the time of each call with steady_clock over 2000 calls (core_output_stage_test.cpp:716-742).

(3) core_binaural_load_test, 5 runs at load about 3 (binaural-runA.txt):
- 128 voices: CPU 2946.8–3177.6 µs, against 2640.8. Spread 8 %.
- Per voice: 19.23–20.14 µs (128 voices), against 17.06.
- 16 voices: 832.8–887.8 µs, about 15.6–16.6 % of the block, against 729.7. Still under the 30 % budget.
- Churn: 675–846 µs. Virtualiser: 563–735 µs.
- kernelPeak 24 (cap 24) in every run.

The reviewer's own saved log (review-docs/loadtests-run1.txt) has a single run at 2820.4 µs. Their 14 stage runs and their 4357 µs binaural run are not saved anywhere, so I could not check them.

(4) core_output_stage_load_test, 4 runs at load 0.84 (stage-load-runs.txt): stage off 790–1023 µs, on 1015–1197 µs, increment from −8.6 to +379.9 µs. Timing on this shared host is very noisy even when the load average is low. D-230 already says the 128-voice difference is below the measurement noise.

(5) The byte and count figures reproduce exactly. AllocationNote gives +2 allocator calls and +4352 B (1536 Tables + 2816 DspPool), 10496 B for 8 channels, 2840 B for max_snapshots 1, and 463/456 create calls. dsp_test reports 'SIMD path in dsp tests: sse2'.

(6) The machine is probably not the same one the implementer used. This container booted at about 04:39 UTC (uptime 2:56 at 07:35). 99e1bf1 is dated 04:25, the measurement was made on that code, and the implementer works in another session. A systematic offset of +20–25 % against one recorded run is therefore not evidence that the recorded run was false. It is evidence that the 3–4-digit point values do not carry over between runs.

**Verifier (fixAdvice).** The fix is wording only. Do not re-measure, change code or touch any test.

1. In D-230 (CONTRACTS.md:619), add to the condition list: "各 1 回の測定（ほかに何も動かしていないとき）。同じ種類の機械で回し直すと平均で 2〜3 割ぶれる（例: 出力段だけ 2 チャンネルの平均が 24.8〜31.6 µs）". D-236 inherits this through "条件は D-230 と同じ".
2. In acceptance report §7 (device-adaptive-audio.md:345-346), add "各テストを 1 回" to the conditions. Optionally add the same rerun range.

The figures may stay as recorded. Rounding them, for example to 約 20 µs, is optional. Also correct the finding's line reference: D-230 is at :619 and D-236 at :625, not :624.
