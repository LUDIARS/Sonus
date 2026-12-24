You are the **independent tester of work package WP-03** (platform: the OS glue for WASAPI, macOS and iOS — read the raw endpoint facts, publish them, detect changes) of the Sonus task "機器の種類の検知と音の自動調整" (device-adaptive audio), for the follow-up after the review fixes. The first independent tester wrote `platform/test/indep_os_glue_logic_test.cpp` (0fc656f, report 47212d4). That session is not used any more; you continue its work. After it, the implementer fixed R-1 and R-2 (24418cd). An adversarial review at b8d8025 then found 9 points, and a fixer applied the orchestrator's decisions (code ffb5c14, report fixes 8c26b44, report section 9495e19 in `reports/WP-03.md`). Your job:
- test the fixed behaviour from the documents and the recorded decisions, not from the implementation;
- add what the review found missing in the independent tests;
- review the glue lines the fixer changed, which no test here can run;
- try to break the fixes.

The owner asked for the whole task to be finished carefully. **What you could not run is reported as "未確認" (not checked), never as fine.**

## Read first, in this order
1. `spec/handoff/device-adaptive-audio/STATUS.md`:
   - section 1, including its part "2026-12-03 からの決まり";
   - section 3;
   - section 5: "03（WASAPI・macOS・iOS）の独立テストで分かったこと", **"03（WASAPI・macOS・iOS）の反証の結果"** with the orchestrator's decisions 1 to 6, the paragraph "独立テスト側に足してもらうもの（logic-3 …）" and "直しの経過", and "設計書の訂正".
   - Decisions 1 to 6 are the specification of the new behaviour where the older documents are silent.
2. `spec/handoff/device-adaptive-audio/reports/WP-03-refutation.md`: the review, how each claim was reproduced, and the verifier's corrections (where the verifier corrected a claim, the corrected claim holds). It tells you where the earlier tests were blind.
3. The documents:
   - `FINAL.md` §2 (seams S1, S2), §4 (`[mingw]`), §6;
   - `wp/WP-03-platform-os-glue.md`;
   - `spec/interface/CONTRACTS.md` D-221, D-223, D-226 (its row was extended in ffb5c14; `git show ffb5c14 -- spec/` shows the sentence);
   - WP-02's `platform/src/common/device_kind.hpp`.
4. The **declarations and comments** (not the bodies) of `platform/src/apple/endpoint_logic.hpp` and `platform/src/windows/wasapi_endpoint_logic.hpp` as they are now: `AppleLostState` and its transition functions, `ReinitChannels`, `ChannelsDiffer`, `IosRouteAction` / `PlanIosRouteChange`, `MacEventPlan` and its steps, `NextInfoRefreshMaxNs`, `RouteRefreshChanged`, and what else they declare.
5. `reports/WP-03.md`, the last section ("Fixer: the 9 review findings"), but **only**:
   - its headings;
   - "979a121 から変えた動き";
   - "Choices where the documents were silent".

   Judge each of the six choices from the documents and the decisions, not from the code.

**Do not read any of these before the new tests of items 1 to 7 below are written and pushed:**
- the bodies of the logic functions;
- `platform/test/os_glue_logic_test.cpp` (the implementer's and fixer's test);
- the fixer's "Full decision tables" and the table "Each old behaviour put back" in `reports/WP-03.md`;
- the glue diff of ffb5c14 (`git show ffb5c14 -- platform/src`).

After that you may read everything; you need to for items 8 and 9.

## Your work items (all of them)
Part A — tests that run on Linux, in your file `platform/test/indep_os_glue_logic_test.cpp`, or a new `platform/test/indep_*` file registered like it. Derive every expectation from a document sentence or a numbered decision, and name it in a comment.
1. **`PlanIosRouteChange`** (R-1 and decision 1): every reason the documents name (AVAudioSession's route-change reasons; include at least one value above the last named one), × media services lost or not, × a unit that failed to re-initialise or not, × the channel count changing or not.
   - Reason 7 (no suitable route) never switches channels and never publishes.
   - While the media services are lost (cause i), a route change produces no event and no re-initialisation.
   - After a failed re-initialisation (cause ii), any route change other than reason 7 re-initialises, even with the same channel count.
   - Otherwise a changed count re-initialises and an unchanged one refreshes.
   - The fixer chose "Ignore" for reason 7 while the media services are lost (choice 1). Say whether the documents support it.
2. **The lost state** (decision 1):
   - which cause each event leads to;
   - that cause (i) replaces cause (ii);
   - that a successful re-initialisation or rebuild ends the lost state, whatever came before;
   - that a failed re-initialisation is cause (ii);
   - that a failed rebuild keeps the state as it was;
   - that "gone" is exactly cause (i).

   Include the case the review found: on iOS, after a failed re-initialisation, a later successful one must end the lost state, so routes are published again.
3. **`MacEventPlan`** (decision 1 and R-5): for every combination of the pass bits (default changed, devices changed, died, format, endpoint) × following the default or a chosen device × the lost state at each step:
   - no step publishes or posts CHANGED while lost;
   - the format step is skipped only when the default step actually ran, not when its bit was merely set (R-5);
   - the endpoint step does not run after the default or the format step ran, nor while lost;
   - a died bit on a device already lost posts no second LOST;
   - a rebuild happens only for a chosen device that is gone;
   - after a failed client format while following the default, the next default change re-initialises also with the same channel count.

   Build the passes as the decisions describe the glue's order. Include the ordering trap the review found (died + endpoint in one pass must not refresh a dead device) and died + format coalesced.
4. **`NextInfoRefreshMaxNs`** (R-2, D-226 as extended): the maximum counts only reads on a running stream; a read while stopped leaves it unchanged, whatever its duration; it never decreases.
5. **A latency decrease** in the route refresh (`RouteRefreshChanged` or what the header declares for it): find the document sentence that says whether a change of the latency alone counts as a change that is announced. Test what it says for an increase and for a decrease. If the documents are silent, say so in the report, test nothing beyond them, and report it as a finding for me.
6. **The properties-only re-read reset** (windows-1, decision 6, D-221: the shape is "not said"): when a properties-only re-read fails on an endpoint whose bus is USB or Bluetooth, the mapped device is the least specific value the kept facts allow — EXTERNAL_DAC or BLUETOOTH with the transport kept — never a shaped kind (headphones, headset, speaker). Test it end to end through WP-02's mapping, as the first tester did for the other situations.
7. `ReinitChannels` and `ChannelsDiffer` as the decisions describe them (the wanted count, or the current one when nothing is wanted; "differs" only when a count is wanted and differs). **Do not pin the 512-byte hash bound**: the documents do not set it (decision in STATUS.md section 5).

Part B — review and refutation:
8. **Review of the glue lines ffb5c14 changed** (they compile only under MinGW, or not at all here, and no test runs them; the fixer's report section "Item 5" says the call-site arguments are review-only). For `platform/src/apple/coreaudio_output_device.{hpp,cpp}`, `macos_device_watch.cpp`, `macos_devices.cpp` and `ios_audio_session.mm`, check line by line against decisions 1 and 2:
   - every plan call passes the lost state of its moment (not one captured on entry);
   - the glue runs the steps in the order the decisions give;
   - `ReinitAndAnnounce` does "re-initialise; on success end the lost state, publish, CHANGED, restart; on failure LOST" and nothing else;
   - no path publishes or posts CHANGED while lost;
   - macOS registers its listeners before it reads the device (`Open` and the rebuild), with `watch_.Stop()` on the failure exit;
   - a notification that arrives while `Open` fails cannot touch freed state;
   - no lock-order problem between `control_` and the watch's lock;
   - the new `UNVERIFIED(` markers cover the Apple behaviour the decisions name.

   Write "checked: fine" with the lines you read, or a finding with file:line, what is wrong, and what would happen on the OS. Also run `[mingw]` (FINAL §4, targets `sonus_platform` and `sonus`) and report the warnings; only the two known `-Wnon-virtual-dtor` ones are expected.
9. **Mutation check**, after items 1 to 7 are pushed. In a scratch copy, apply at least 14 single-line mutations to `endpoint_logic.hpp` and `wasapi_endpoint_logic.hpp` of ffb5c14, for example:
   - Ignore removed while the media services are lost;
   - re-initialisation only on a changed count;
   - the lost state kept after a successful re-initialisation;
   - cause (ii) not replaced by cause (i);
   - a failed rebuild clearing the state;
   - CHANGED in the format step while lost;
   - publishing in the format step while lost;
   - R-5 decided on the raw default bit;
   - the endpoint step while lost or after the format step;
   - a second LOST on died;
   - a rebuild without gone;
   - `DefaultReinits` on a changed count only;
   - `NextInfoRefreshMaxNs` counting a stopped read;
   - `ChannelsDiffer` true when nothing is wanted.

   Report which tests on the branch catch each (yours and `os_glue_logic_test.cpp`). Add tests for the survivors that the documents or the decisions cover. Restore the headers exactly afterwards (`git diff` empty outside your test files).

## When a test fails
Decide whether the test or the code is wrong (once items 1 to 7 are pushed you may read the implementation). If the test is wrong, fix the test. If the code is wrong, or a document, a decision and the code disagree, **do not change the code or the document**: keep that test out of what you push and report it to me with the test code, the observed and the expected behaviour, and your reasoning. I pass it to the fixer; when the fix has landed I tell you and you add the test.

## Files
- Yours: `platform/test/indep_os_glue_logic_test.cpp` and new `platform/test/indep_*` files. Register new files in `platform/test/CMakeLists.txt` like the neighbouring ones and append their units to `praesidium.json`. `platform/test/indep_*.md` may be appended to, if one exists.
- Not yours: everything else, in particular:
  - `platform/src/*`;
  - `platform/test/os_glue_logic_test.cpp`;
  - `spec/interface/*`;
  - `FINAL.md`.
- Sessions working on the same branch in parallel:
  - the WP-10 independent tester (follow-up; `livelink/test`, `praesidium.json`);
  - possibly the WP-11 implementer (`tool/`).

  In `praesidium.json` and CMake lists, keep both sides of a conflict.

## Verification you owe
- The whole suite, every one at 100 %, at the commit you push last:
  - gcc Debug;
  - clang 18;
  - address + undefined sanitizer;
  - thread sanitizer;
  - Release;
  - the tool-core configuration (`-DSND_BUILD_TOOL_CORE=ON`).
- Praesidium `passed` with `--base 979a121` (b-common.md).
- `[mingw]`.
- Repetitions of each binary you touched:
  - 100 times alone and 30 times with 4 instances in parallel in gcc Debug;
  - 10 times under the thread sanitizer;
  - 50 times under the CI condition (`setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0 <binary>`).

## Report back (in addition to the shared list in `b-common.md`)
Add a new section at the end of `reports/WP-03.md` with:
- for every test you added or changed: one line on what it proves, and the document sentence or decision the expectation comes from;
- before / after / reason for every existing check you changed;
- your judgement of each of the fixer's six choices;
- the answer of item 5 (which sentence, or "silent");
- the review table of item 8 and the `[mingw]` summary;
- the repetition counts;
- the mutation table;
- every failure you attribute to the code or to a document, with the withheld test code;
- what nobody has checked (every Apple file "not built", every Windows run-time path, hardware).
