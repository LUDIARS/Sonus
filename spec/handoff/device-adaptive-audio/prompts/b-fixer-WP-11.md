You are the **fixer of work package WP-11, live-link / core / replay part** (authoring tool for output profiles) of the Sonus task "機器の種類の検知と音の自動調整" (device-adaptive audio). WP-11 was implemented (a29e669 … bf53967) and independently tested (f702642, 27cf536). An adversarial review of bf53967 then found 18 points, and the independent tester found 5 (W1–W5). The WP-11 implementer fixes the tool's editor and live items. You fix the rest: one live-link / core defect (W3), one core comment, and three replay items. The owner asked for the whole task to be finished carefully, with tests and attempts at refutation at each step.

## Read first, in this order
1. `spec/handoff/device-adaptive-audio/prompts/b-common.md` — the rules for every child session (branch, pushes, configurations, Praesidium and its Tela units, reporting). Your orchestrator session id is the one that started you.
2. `spec/handoff/device-adaptive-audio/STATUS.md` — section 1 (with "2026-12-03 からの決まり"), section 3, and in section 5: **"11（オーサリングツール）の反証の結果"** (the orchestrator's decisions; your items are 15–17 and the list "直しの子セッションへ渡すもの"), "11（オーサリングツール）の独立テストで分かったこと（途中）" (W3), "09（バンク形式 2.2）の反証の結果" (the DAZ rule), "負荷がかかると落ちることがあるテスト".
3. `spec/handoff/device-adaptive-audio/reports/WP-11-refutation.md` — the review's full text. For replay-2, replay-3 and replay-4: the claim, the evidence, the suggested fix and the verifier's corrected claim. **Where the verifier corrected the claim, the corrected claim is what holds.** The reproductions refer to files in the reviewers' scratch directory, which you do not have: rebuild what you need from the description.
4. `spec/handoff/device-adaptive-audio/wp/WP-11-tool-output-profiles.md` — the brief; `reports/WP-11.md` — the implementation report and the independent tester's report.
5. The specification: `spec/interface/livelink-protocol.md` §5 (the table of what `SetValue` refuses), §9.4, §9.5, §9.6; `spec/interface/CONTRACTS.md` D-235, D-239.

## Your work items (all of them)
1. **Code — W3: a write of a different value to the `id` column of `OPRF` is acknowledged but not applied.** `SetValue` on `OPRF` column `id` (column 0) with a value different from the cell's answers an Ack with `SND_OK`, and the cell does not change. §9.6 says "`id` は書けない（SND_ERR_UNSUPPORTED）". Find where the write is decided (`core/src/live_link.cpp` and/or `livelink/src/value_applier.cpp`) and answer `SND_ERR_UNSUPPORTED` for a different value, with no cell written and no entry kept for revert. For a write of the **same** value, apply the rule the other tables apply to their structural columns (§5: "同じ値なら可"). If the code's general path for other tables' identity columns does something else, follow that existing general rule, tell me, and write the chosen behaviour into §9.6 in one sentence. Test (implementer side, e.g. in `livelink/test/livelink_v12_output_test.cpp`): a different value gets `SND_ERR_UNSUPPORTED`, `ReadCell` returns the bank's id, the selection does not change, and `RevertValue` has nothing to revert; the same value follows the rule you documented. Show the line it fails on without the fix.
2. **Comment — FTZ in core's row reader.** `ForEachOutputProfileRow` divides milliseconds by 1000 (latency offset, transition). Under FTZ a subnormal quotient becomes 0, so the result depends on the thread's floating-point mode. The comment at `core/src/output_profile_select.cpp` lines 21–24 is about comparisons, not this division. Check whether the selection runs only on the audio thread inside `ScopedFlushDenormals` (follow every caller). If it does, say so in that comment: the seconds are computed in the audio thread's mode, so a subnormal quotient is flushed exactly where the CPU flushes. Change no behaviour. If a path runs the selection outside the audio thread, do not change it: tell me the path and wait for that part. This file belongs to WP-07, which is complete: list it in your report as "changed after 07 was complete".
3. **Documents — replay-2: the settle step of the replay host.**
   - `tool/preview/include/snd/tool/preview/replay_host.hpp` (the sequence at the top): add the step. For a mid-run recording, after the banks load, blocks are rendered until the published output-profile state is not TRANSITIONING, at most 11 s of blocks plus one; beyond that the replay fails with `SND_ERR_NOT_READY`. These blocks count against keeping the recorded block numbers.
   - The comment of `ReplayRun::result` (`tool/include/snd/tool/recording_report.hpp`): list the settle step next to "Replayer::Create, bank loading".
   - The reason text in `tool/src/recording_report.cpp` (the "bank loading took longer" reason): make it true for all three causes, for example "the replay could not keep the recorded block numbers (loading the banks and settling the output profile took more blocks than the recording's start allows, or the start is beyond maxAlignBlocks)". Update any test that pins the old text. That is a text change your item names: report the line before and after.
4. **Test and comment — replay-3.** Add one test (e.g. to `ReplayConfigCarriesTheRecordedOutputProfileConfig` or next to it in `tool/test/replay_test.cpp`): record with `output_profile_transition_ms = 0.1f` and check that the description's `Text()` contains `transition 0.100000001 ms`. This pins `%.9g`; show it fails with `%g`. Add a one-line comment next to the mid-run condition in `tool/preview/src/replay_host.cpp`: from-creation recordings are not settled, because their banks load inside the recording (outside §2.5 of the brief). Do not add a test that compares against a replay without the settle step.
5. **Code — replay-4.** In `DescribeRecording` (`tool/src/recording_report.cpp`), take the **first** `Output` record and count any further ones. `Text()` then adds a line like "N extra Output records (a replay refuses this recording, §9.4)". Do not copy the replayer's position checks into the tool. Test: a recording with two `Output` records describes the first one and shows the count, and `ReplayConfigFor` / the bug-report config use the first. Show it fails without the fix.

## Files
- Yours:
  - item 1: the place in `core/src/live_link.cpp` and/or `livelink/src/value_applier.cpp` that decides the `OPRF` write;
  - item 2: the comment in `core/src/output_profile_select.cpp`;
  - items 3–5: `tool/preview/include/snd/tool/preview/replay_host.hpp`, `tool/preview/src/replay_host.cpp` (comment only), the `ReplayRun::result` comment in `tool/include/snd/tool/recording_report.hpp`, `DescribeRecording` / the description text / the reason text in `tool/src/recording_report.cpp`;
  - tests: the implementer tests `livelink/test/livelink_v12_*` and `tool/test/replay_test.cpp`;
  - documents: §9.6 of `spec/interface/livelink-protocol.md` (one sentence for item 1);
  - your report: a new file `reports/WP-11-fixer.md`. Do not write into `reports/WP-11.md`, because the implementer and the tester append to it.
- Not yours:
  - the independent tests (`*/test/indep_*`, `tests/integration/indep_*`): the tester adds tests from your documents afterwards;
  - lines of `contract/` that existed at 979a121 (if a fix needs one, do not make it: tell me);
  - the rest of `tool/`: `output_profile_editor*`, `preview.*`, `session.*`, `live_sync.*`, `profiler_streams.*`, `tool/ui`, `tool/app` belong to the WP-11 implementer;
  - `buildtool/`, `api/`, `platform/`, `bank/`.
- Sessions working in parallel on the same branch:
  - The **WP-11 implementer** works on the tool's editor, router, session, live sync, event log, UI and `ConfigText` (W5). `ConfigText` is in `tool/src/recording_report.cpp`, the same file as your items 3 and 5. Keep your changes to your functions; if a merge conflicts there, keep both changes and tell me. The implementer may also export `ToFloat` from `buildtool/`.
  - The **WP-11 independent tester** adds tests in `tool/test/indep_output_profile_*`.

## Rules (as before, see `b-common.md`)
- Each fix needs a test that fails without it: revert the fix (or apply the mutation), run, and report the failing line.
- Do not delete or weaken a test. The only test text you may change is a pin of the reason text in item 3: report the line before and after and the reason. A test that fails in CI now and then is not loosened until its cause is known.
- No external code or data (HRTF data, libraries, code copied from other repositories or samples). If something seems to need it, do not bring it in: tell me and wait for that part. Bringing anything in goes through Structor (plan → fetch → inspect → review → import), and the review record is written by a person, never by an AI.
- Do not write model names in commits, code or documents. The trailer lines of your commits are the ones your first instructions set.
- Push only to `claude/review-and-implement-ane3jd`. If a push is rejected: `git fetch` + `git merge`, never force-push or rebase. Do not start other sessions.
- Do not push a test that fails.

## Verification you owe
- On the commit you push last, run the whole suite in each configuration, every one at 100 %:
  - gcc Debug;
  - clang 18;
  - address+undefined sanitizer;
  - thread sanitizer;
  - Release;
  - tool-core (`-DSND_BUILD_TOOL_CORE=ON`).
- Praesidium: report the `error` line verbatim, and next to it the reference run as `b-common.md` describes. Your new test files need units.
- Repetitions of your changed test binaries:
  - 50 times alone and 20 × 4 in parallel in Debug;
  - 10 times under the thread sanitizer;
  - the livelink output tests 50 times under the CI condition (`setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0 <binary>`).

## Report back
Write `reports/WP-11-fixer.md` with:
- for each item, what changed (file and line);
- the test that proves it, and the line it fails on without the fix (as run);
- every document sentence you added or changed, quoted;
- the callers you followed for item 2 and your conclusion;
- "changed after 07 was complete" for `output_profile_select.cpp`;
- the result line of every configuration and of Praesidium, with the commit hash;
- the repetition counts;
- anything in the review you think is wrong, with your evidence. Do not skip an item silently.

Then send me a short message with the commits and the head.
