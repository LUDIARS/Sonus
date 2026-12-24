You are the **fixer of work package WP-03** (platform: the WASAPI, macOS and iOS glue that reads the raw endpoint facts, publishes the device info before CHANGED, and watches for kind changes without a format change) of the Sonus task "機器の種類の検知と音の自動調整" (device-adaptive audio). The package was implemented (ab1a7b1, b6804cb, 540e993, c64daae), independently tested (0fc656f), fixed after the independent test (24418cd: R-1 and R-2), and then adversarially reviewed at b8d8025. The review found 9 points (none was refuted outright; most were narrowed by the verifier). Your job is to apply the orchestrator's decisions on them. The owner asked for the whole task to be finished carefully, with tests and attempts at refutation at each step.

## Read first, in this order
1. `spec/handoff/device-adaptive-audio/STATUS.md` — section 1 (its part "2026-12-03 からの決まり" too), section 3, section 5: **"03（WASAPI・macOS・iOS）の反証の結果"** (your work list in short, with the orchestrator's decisions), "03（WASAPI・macOS・iOS）の独立テストで分かったこと" (R-1..R-6 and the fix of 24418cd), section 6.
2. `spec/handoff/device-adaptive-audio/reports/WP-03-refutation.md` — the review's full text: for every finding the claim, the evidence, the reproduction, the suggested fix, and the verifier's corrected claim. **Where the verifier corrected the claim, the corrected claim is what holds, and the orchestrator's decision in STATUS.md is what you implement** (it is in places stricter than the verifier's advice). The reproductions refer to the reviewers' scratch directory, which you do not have.
3. `spec/handoff/device-adaptive-audio/wp/WP-03-platform-os-glue.md` — the brief; `reports/WP-03.md` — the implementer's report, the independent tester's report and the R-1 / R-2 fix report.
4. The specification: `FINAL.md` §0, §2 (S1, S2), §3, §6; `spec/interface/CONTRACTS.md` rows D-221 to D-226; the comments of `platform/include/snd/platform/{device_info.hpp,platform_output_device.hpp}`; `api/compose/compose.cpp` around the handling of LOST and CHANGED (a CHANGED clears the LOST flag the game sees).

## Your work items (all of them)

1. **Code — the lost state on macOS and iOS** (apple-1, logic-2, the verifier's scenario E of apple-1, and one point the orchestrator found by reading; see STATUS.md for the full decision). The rule: **while the device is lost, the Apple glue posts no CHANGED and publishes nothing; only a successful (re-)open or re-initialisation of the unit ends the lost state, and it then publishes the info, posts CHANGED, and restarts the unit, in that order (FINAL.md S2, D-62).** Two causes of "lost" must be told apart:
   - (i) the device or the media services are gone: macOS, the chosen device died (`kMacDeviceDied`); iOS, the media services were lost (`kIosMediaLost`). Only the existing recovery paths end it: macOS, the same UID comes back (`kMacDevicesChanged` rebuild); iOS, the media services reset (`kIosMediaReset` rebuild). Format, endpoint, default-change and route notifications in between post no event and publish nothing. Keeping internal bookkeeping up to date (period, latency, the watch target) is fine.
   - (ii) the unit could not be re-initialised (a failed `Reconfigure`, on macOS when following the default device, and on iOS). The next default-output change (macOS, `followDefault_`) or the next route change other than reason 7 (iOS) re-initialises the unit **also when the channel count does not change**. On success it ends the lost state, publishes, posts CHANGED and restarts the unit; on failure it stays lost and posts LOST as `ApplyChannelsAndAnnounce` does today.
   - Today these hold, and must not afterwards:
     - macOS, the format branch posts CHANGED while lost. Since WP-03 that includes a latency-only change.
     - macOS, after a failed `Reconfigure`, a default change to a device with the same channel count clears `lost_`, publishes and posts CHANGED with the unit uninitialised.
     - iOS, while the media services are lost, the route branch posts CHANGED for reasons 1, 2, 4 and 8 and for the channel switch.
     - iOS, `lost_` is never cleared after a successful `Reconfigure`. Since R-1 gates the publish on `lost_`, no route is ever published again after a recovered failure.
     - iOS, after a failed `Reconfigure`, a route change with the same channel count posts CHANGED with the unit uninitialised.
   - Reason 7 stays "LOST only, no switch, no publish" (R-1).
   - The R-5 drop (macOS, chosen device: a format bit that comes together with a default-change bit is dropped, because the format branch tests the raw bit while the default branch did nothing) is fixed in the same table. The format branch runs unless the default branch actually ran.
   - Put every decision in pure functions in `platform/src/apple/endpoint_logic.hpp`, the same way as `PlanIosRouteChange`. The verifier proposes `PlanMacDeviceEvents(defaultChanged, followDefault, format, endpoint, lost)`; extend `PlanIosRouteChange` or replace it, your choice. They take booleans and plain integers only (the `MacWatchBits` values are Sonus's own and are not needed inside). Mind the ordering trap the verifier found: `lost_` can change inside `ProcessEvents` (the died branch sets it), so a plan computed on entry is wrong. Compute each decision at the point where the code uses it, with the current state.
   - The glue only calls the plans.
   - Test: in `platform/test/os_glue_logic_test.cpp`, an exhaustive table over every input combination of each plan. Show the lines that fail with each old behaviour put back: the format CHANGED while lost; the same-channel-count default or route change after a failed `Reconfigure` without re-initialisation; the CHANGED while the media services are lost; `lost_` kept after a successful re-initialisation; the R-5 drop.
   - Write each behaviour change against 979a121 in your report under "979a121 から変えた動き":
     - no CHANGED from the macOS format branch while lost (979a121 posted one on a period or rate change);
     - no event from an iOS route change while the media services are lost (979a121 posted CHANGED for reasons 1, 2, 4, 8 and the channel switch);
     - re-initialisation after a failed `Reconfigure` even with the same channel count (979a121 posted CHANGED with an uninitialised unit);
     - R-5.
2. **Code — macOS registers its listeners after it reads the device** (apple-2; the verifier's fix holds).
   - In `Open`, call `watch_.Start(...)` before `BuildUnit()`, passing `followDefault_ ? 0 : device_`. Add `watch_.Stop()` on the `BuildUnit` failure exit.
   - In the `kMacDevicesChanged` rebuild, call `watch_.Retarget(device_)` right after `device_ = dev;` and before `BuildUnit()`.
   - A notification that arrives during the read is queued (dispatch_async_f) and handled after `control_` is released.
   - No in-repo test can run this (the Apple glue does not compile here). Say so in the report. The orchestrator will check it with the reviewers' fake HAL out of the repository.
3. **Comments — UNVERIFIED markers in the Apple files** (apple-3, parts a, c and d; not b). Add a `// UNVERIFIED(<what>): ...` comment at each of these places:
   - `macos_device_watch.cpp`, where the DataSource and PreferredChannelLayout listeners are added: that the HAL calls them at output scope, main element.
   - `ios_audio_session.mm`, at `channelLabel`: that it is a Core Audio AudioChannelLabel.
   - One "not built: no Apple SDK here" marker for each new unbuilt Apple path: the publishes in `RefreshRoute`, the iOS route plan, the macOS event plan and endpoint branch, `FillRoute` in `ios_audio_session.mm`, and `MacQueryEndpoint` / the layout labels in `macos_devices.cpp`.

   WP-12 collects these markers with `grep -rn "UNVERIFIED("`.
4. **Documents — D-226** (logic-4; the verifier's correction holds: both parts). In the D-226 row of `spec/interface/CONTRACTS.md`, add both of these:
   - With no stream running (no buffer to fill), the WASAPI property re-read happens on the device thread when the notification arrives, or after waiting out the rest of the 250 ms. The limit of once per 250 ms is the same.
   - Only the re-reads on a running stream count in `DeviceStats::infoRefreshMaxNs`.

   A possible wording is in the review. Do not add only "or with no stream" to the current sentence: that would say those durations are recorded. Do not edit `FINAL.md`; the orchestrator records the same correction for FINAL.md §1.8, §2 S2 and row 9 of §5 in STATUS.md "設計書の訂正".
5. **Documents — what the tests do and do not cover** (logic-1, logic-2).
   - Reword the comments at the top of `platform/src/windows/wasapi_endpoint_logic.hpp` and `platform/src/apple/endpoint_logic.hpp`: the glue calls these functions (no copy); the call sites themselves are only compiled (MinGW) or only reviewed (Apple), as FINAL.md §6 decides.
   - In your report, record that the call-site arguments are review-only. For example, `NextInfoRefreshMaxNs(..., streamRunning_)` at `wasapi_output_device.cpp:452` compiles and fails no test with `true`; the same holds for the iOS and macOS plan calls.
   - Correct reports/WP-03.md lines 101-103, the reason why the macOS `ProcessEvents` decisions stayed in the glue; after item 1 they no longer do.
6. **Report — the hardware checklist** (windows-1, logic-1, logic-5). In the implementer's checklist of `reports/WP-03.md`:
   - Correct the R-3 line (now "makes the kind UNKNOWN"). After a failed re-read, the kind drops to the least specific value the kept facts allow: UNKNOWN, or BLUETOOTH / EXTERNAL_DAC with the transport kept when the kept bus is Bluetooth / USB. CHANGED is posted, and this lasts until the next notification or re-open.
   - Add a line: rename the endpoint in the Sound control panel while it is open, stopped and running. Is there one CHANGED with the new name? Which PROPERTYKEY does `OnPropertyValueChanged` deliver?
   - Append to the "Same while stopped" line: a failure there means the notification's endpoint id does not hash equal to `IMMDevice::GetId`.
   - Add a line for the WASAPI wake dispatch: a re-read only after a refill on a running stream, at once or after the rest of 250 ms with no stream.
   - Add lines for the macOS and iOS lost-state behaviours of item 1, and for the listener order of item 2 (headphones plugged in while the device opens).
   - Every line stays 未確認.
   - Do not edit the independent tester's section; the orchestrator records corrections to it in STATUS.md.

The WASAPI code itself needs no change. windows-1 was narrowed to wording, and the alternative of keeping the previous fields on a failed re-read was not taken: it contradicts brief lines 42 and 93.

## Files
- Yours:
  - `platform/src/apple/*`;
  - the comment at the top of `platform/src/windows/wasapi_endpoint_logic.hpp` (no WASAPI code);
  - your test `platform/test/os_glue_logic_test.cpp`, and new implementer test files if they do not fit there (then CMake and a `praesidium.json` unit);
  - the D-226 row of `spec/interface/CONTRACTS.md`;
  - the implementer's sections of `reports/WP-03.md`, plus a new section at the end.
- Not yours:
  - the independent test `platform/test/indep_os_glue_logic_test.cpp`. Its tester adds tests from your documents and the STATUS decisions afterwards. If one of its tests fails because of an intended change, do not edit it: report the test, the line and your reasoning.
  - `platform/src/common/*` and `platform/include/*` (WP-02's mapping, complete);
  - lines of `contract/` that existed at 979a121;
  - `FINAL.md`, `api/`, `core/`, `livelink/`, `buildtool/`, `bank/`, `tool/`.
- Sessions working in parallel on the same branch:
  - the WP-10 fixer and then the WP-10 independent tester (`livelink/`, `core/`);
  - the WP-09 independent tester (independent test files under `buildtool/test`, `bank/test`, `core/test`, `tests/integration`);
  - the WP-08 independent tester (long repetition runs only).

## Rules (as before)
- Each fix needs a test that fails without it: revert the fix (or put the old behaviour back), run, and report the failing line. Item 2 cannot have one here. Say so instead of claiming one.
- Do not delete or weaken a test. A test that fails in CI now and then is not loosened until its cause is known.
- No external code or data: no libraries, no SDK headers, and no code copied from other repositories, samples or Apple's documentation. If something seems to need it, do not bring it in: tell me and wait for that part.
- Do not guess an OS constant. What you cannot check here gets an UNVERIFIED marker.
- Do not write model names in commits, code or documents. The trailer lines of your commits are the ones your first instructions set.
- Push only to `claude/review-and-implement-ane3jd`. If a push is rejected: `git fetch` + `git merge`, never force-push or rebase. Do not start other sessions.
- Do not push a test that fails.

## Verification you owe
At the commit you push last:
- the whole suite at 100 % in gcc Debug, clang 18, address+undefined sanitizer, thread sanitizer, Release and the tool-core configuration (`-DSND_BUILD_TOOL_CORE=ON`);
- Praesidium `passed`, with the seven Windows / Apple units still in `coverage.nativeNotAnalyzed`;
- the MinGW build of FINAL.md §4 `[mingw]` (`sonus_platform` and `sonus`), with no new warnings;
- `platform_os_glue_logic_test` 50 times alone, 20 × 4 in parallel, and 20 times under the CI condition (`setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0 <binary>`).

Read every changed Apple line once more against the declarations: nothing compiles it here.

## Report back
A new section of `reports/WP-03.md` with:
- for each item, what changed (file and line);
- the test that proves it and the line it fails on without the fix (as run);
- every document sentence you added or changed (quoted);
- the full decision table of each new plan function;
- "979a121 から変えた動き";
- the result line of every configuration, of Praesidium and of MinGW;
- the repetition counts;
- anything in the review or in the orchestrator's decisions you think is wrong, with your evidence. Do not skip an item silently.

Then send me a short message with the commits and the head.
