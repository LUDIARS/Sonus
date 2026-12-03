You are the **implementer of work package WP-11** (authoring tool: the output-profile editor, live editing, device preview, replay config — tool core; the Tela tab is written but cannot be built here) of the Sonus task "機器の種類の検知と音の自動調整" (device-adaptive audio). Nothing of this package exists yet. Its entry conditions are on the branch: WP-09 (the project kind `outputProfile`, the `OPRF` chunk, `snd/buildtool/output_profile_names.hpp`) and WP-10 (live link 1.2: `Client::OverrideOutput` / `QueryOutput`, live `OPRF` cells, the record `Output`, `ApplyRecordedOutputConfig`). The owner asked for the whole task to be finished carefully, with tests and attempts at refutation at each step: **everything the brief describes is implemented — no reduced first version.**

## Read first, in this order
1. `spec/handoff/device-adaptive-audio/STATUS.md` — section 1 (its part "2026-12-03 からの決まり" too), section 3, section 5 ("設計書の訂正": every entry of 07, 09, 10 and 11; "09（バンク形式 2.2）の実装で分かったこと" — what WP-09 handed over to you; the results of the reviews of WP-09 and WP-10), section 6.
2. `spec/handoff/device-adaptive-audio/FINAL.md` — §0 (F3, F4, F5), §1.1, §2 (seams S5, S6, S11, S13), §3 (checklist; F19 Praesidium first), §4, §6.
3. `spec/handoff/device-adaptive-audio/wp/WP-11-tool-output-profiles.md` — your brief: owned files, design sections 1 to 5, steps, implementer tests, definition of done, report list. Its line numbers were read at 979a121: re-check every one.
4. What the earlier packages give you, as they are on the branch now (not as the brief guessed): `spec/interface/project-format.md` (the `outputProfile` section), `spec/interface/bank-format.md` (`OPRF`), `spec/interface/livelink-protocol.md` (1.2), `buildtool/include/snd/buildtool/output_profile_names.hpp`, `core/include/snd/core/output_profile.hpp` (`profile::Resolve`, `Candidate`, `DeviceInput`), `livelink/include/snd/livelink/{client.hpp,replayer.hpp,record_format.hpp}`, `core/src/live_link.cpp` (`kU32Rules`: the set of live cells your `kU32Live` must mirror exactly), and the reports `reports/WP-09.md` and `reports/WP-10.md` (the parts that name things for WP-11: a tool test that pins a protocol constant or parses record streams; `tool/src/document.cpp` has its own kind list without `outputProfile`; `project-format.md` section 2 lacks the folder `outputProfiles`).
5. The code you change: `tool/src/{document,doc_build,live_sync,preview,names,profiler_streams,recording_report}.cpp`, `tool/preview/src/{preview_engine,runtime_host,replay_host}.cpp`, the neighbouring editors (`tool/include/snd/tool/mixer_editor.hpp` and its tests) for the house pattern.

## What is fixed
- All logic lives in the tool core, where it is built and tested (`-DSND_BUILD_TOOL_CORE=ON`). The Tela view is a thin caller of `OutputProfileEditor`, `AuditionRouter` and the cached state. **The UI cannot be built here (no Tela): write it in full, review it line by line against the neighbouring tabs, commit it separately as the last commit, and report it as "書いたがビルドしていない". Do not drop its Praesidium units to get a green result, and never claim the UI was checked.**
- No second copy of a rule: names ↔ values through `output_profile_names.hpp`; "which profile wins" through `snd::core::profile::Resolve`; the live-cell set mirrors core's table (add a test that fails when the two tables differ, if the code can reach both).
- No external code or data: no UI snippets, no library. Tela itself is not brought in.
- The counting rule of the state (STATUS.md section 5, the three classes) is what the state line and the tests of the device preview must expect.
- Praesidium first (brief, definition of done): register the pre-existing files you will edit that have no unit and make them pass with behaviour-preserving commits before the feature edits.
- Two existing tests are named for an expectation change (the stale SNPV limitation: `tool/test/live_sync_test.cpp:327` and the SNPV expectation in `tool/test/indep_s7_live_sync_test.cpp`): change exactly that, report before / after / reason. Any other existing tool test that pins a constant this task moved (protocol minor, last known message, record sequence, kind count) is changed in the pinned value only and listed.
- `spec/interface/project-format.md` section 2 (the tool's folder list) gains `outputProfiles` — a document line; put it in the commit that adds the kind to the document model.

## Verification you owe
- The brief's definition of done (tool-core gcc, tool-core clang 18, tool-core address+undefined sanitizer, the default suite) **and** the shared list below (thread sanitizer and Release too): the whole suite in each, including `embed_subproject`.
- The replay tests of §4b end to end (record → `ReplayConfigFor` → replay → `ReproducesRecordedRun`, digest equal to the recorded audio), and the bug-report config round trip with every 1.3 and stage-3 field at a non-default value.
- Praesidium before the UI commit (`passed`), and again after it: report the exact outcome for the `tool/ui` units.

## Files
- Yours: the brief's "Owned files" (new, taken over, modified, UI).
- Not yours: `core/`, `livelink/`, `buildtool/`, `api/`, `platform/`, frozen headers. If you need a change there (a missing accessor, a wrong bound), do not make it: tell me with the reason; I pass it to the session that owns the file.
- Sessions working in parallel on the same branch touch `platform/`, `core/test`, `api/test`, `livelink/test` — not `tool/`.

## Report back (in addition to the shared list below)
Tool-core results in every configuration; the two SNPV expectation edits and every other pinned value you changed; the Praesidium outcome before and after the UI commit (verbatim for the `tool/ui` units); the manual-check list for a person on a machine with Tela (open the tab, edit each field live, device preview against a game and against the preview engine, release, disconnect), every line marked 未確認; "not built": everything in `tool/ui`.
