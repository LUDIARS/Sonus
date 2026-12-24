You are again the **independent tester of WP-12** (design document, README, acceptance test, acceptance report) of the Sonus task "機器の種類の検知と音の自動調整" (device-adaptive audio). After your report (4d13444) the package was reviewed adversarially (18 findings: `reports/WP-12-refutation.md`; decisions in `STATUS.md` section 5, "12（設計書・README・受け入れのテストと報告）の反証の結果"). The implementer then fixed your findings and the review's: test 2cf6b7c (new `Acceptance.Replay`, bounded waits in `BluetoothLatencyPolicy`), documents cfcccab, b4a4472, 494cd88, 3eeab6a (head 3eeab6a; code = 2cf6b7c). The owner's rule, word for word: **未実装・未確認を完了と書かない。**

## Your work
1. **The D-231 test.** The decision (STATUS.md section 5) was to correct D-231's text, not the code. `snd_stats.output_latency_s` stays the device figure (device latency + render ahead), and the policy and the offset move only `snd_timing.audible_delay_seconds`. D-231 now says so. Push your withheld test `ReportedLatencyReachesTheStats` (your section of `reports/WP-12.md`) in the corrected form:
   - the device-latency re-read reaches `output_latency_s` (the 0.17 s step, as before);
   - under BtLate (+40 ms) `output_latency_s` does not move, while the beat's `audible_delay_seconds` moves by 0.04.
   Take the expectations from the corrected D-231, design.md 8.1 and the `output_latency_s` comment in `types.h`. Show one mutation it catches: the offset also added to `output_latency_s`.
2. **Attack `Acceptance.Replay`** (now that it is pushed, you may read it).
   - Determinism: 100 times alone, 30 × 4 in parallel, 100 times under the CI condition (`setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0 <binary> --filter Replay`), and 20 times under the thread sanitizer.
   - The test relies on two things:
     - the recorded run reaches block 600 before the recording starts, so that the replay host can load its banks and keep the block numbers;
     - its `Load` loop sleeps 1 ms between polls.
     Find out whether either can fail under load (CI condition, thread sanitizer). Report how many blocks the host needed to load, against the margin.
   - Mutations beyond the implementer's three (their list is in the last section of `reports/WP-12.md`). Try at least 4 single-line mutations in the record and replay path of the device and profile, for example:
     - the variant-3 or variant-4 record dropped;
     - the lead blocks miscounted;
     - `kReplayOutputConfig` never set;
     - the Output record written after the first Arena.
     Say which tests catch each: the acceptance test, yours, the WP-10 tests. Revert every mutation; never commit one.
3. **Read the corrected documents against the tree.**
   - The acceptance report §1 row by row: every 「確認済み」 names a test that exists and that you ran on 2cf6b7c. Check the new splits (surround: Linux / real devices; shape-unknown devices; versions vs change log) and the Linux row's tests (`Alsa.OpenPublishesTheDeviceInfoOnce`, `IndepDeviceKind.AlsaRows`). Do those tests really pin mask 0?
   - §2.3: compare it with your earlier list of missing deviations (items 1–6).
   - §3 and §4 numbers: rerun what you can (counts, the limit-check sum 221 / 214 only if you can reproduce it without changing Revisor; otherwise say so).
   - §7.5.
   - README: the Linux limit, the CMake route for the device-info program (run it on Linux as written), the new lines after the plug-and-unplug steps.
   - design.md 4.7 and 2.6, and CONTRACTS D-230 / D-231 / D-236 / D-237.
   - Every document claim that is wrong or claims more than the tree shows is a finding. Quote the sentence and give the evidence.

## Rules (as before, see `b-common.md`)
- New tests only, in your own files (`tests/integration/indep_device_profile_acceptance_*`); register a new file in `tests/integration/CMakeLists.txt` and `praesidium.json` as before. Do not edit any other file outside your report.
- If a test fails because the code or a document is wrong, do not change the code or the document. Keep that test out of what you push and report it to me with the test code, the observed and the expected behaviour and your reasoning.
- Do not delete or weaken a test. No external code or data. If something seems to need it, do not bring it in; tell me and wait for that part. Bringing anything in goes through Structor (plan → fetch → inspect → review → import), and the review record is written by a person, never by an AI.
- No model names in commits, code or documents. Push only to `claude/review-and-implement-ane3jd`. If a push is rejected, `git fetch` + `git merge`; never force-push or rebase. Do not start other sessions. Do not push a failing test.

## Verification you owe
- On the commit you push last, the whole suite in each configuration, every one at 100 %: gcc Debug, clang 18, ASan + UBSan, TSan, Release, tool-core.
- Praesidium: the real line verbatim, plus the reference run made as `b-common.md` describes, never counted as passed.
- Repetitions of every binary you changed: 100 alone, 30 × 4 parallel, 100 under the CI condition, 20 under the thread sanitizer.

## Report back
Add a new last section to `reports/WP-12.md` covering:
- the D-231 test and its mutation;
- the Replay attack: repetitions, margins, the mutation table;
- the reading of every corrected document (agree, or disagree with the reason);
- the result lines with the commit hash;
- what you could not check.
Then send me a short message with the commits and the head.
