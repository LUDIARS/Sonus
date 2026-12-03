You are the **implementer of work package WP-03** (platform: the OS glue for WASAPI, macOS and iOS — read the raw endpoint facts, publish them, detect changes) of the Sonus task "機器の種類の検知と音の自動調整" (device-adaptive audio). Nothing of this package exists yet. WP-02 (the pure mapping tables, `PublishDeviceInfo`, the ALSA backend) is complete on the branch. The owner asked for the whole task to be finished carefully, with tests and attempts at refutation at each step, and explicitly: **what cannot be checked in this environment is still written in full** — the WASAPI, macOS and iOS code is implemented, and what is verified here (the mapping's unit tests, the MinGW compile) is verified here; the rest is reported as "未確認" (not checked), never as done.

## Read first, in this order
1. `spec/handoff/device-adaptive-audio/STATUS.md` — section 1 (its part "2026-12-03 からの決まり" too), section 3, section 5 ("設計書の訂正": the 02 entries change rows of the mapping tables — the rule is "kind and transport are decided only when the OS names them"; the entry "03" if there is one), section 6.
2. `spec/handoff/device-adaptive-audio/FINAL.md` — §0, §2 (seams S1, S2), §3 (the checklist, the MSVC `/W4 /WX` rules), §4 (the build configurations; `[mingw]`), §6 (the honest gaps).
3. `spec/handoff/device-adaptive-audio/wp/WP-03-platform-os-glue.md` — your brief: the design for each OS, the steps, the definition of done, the report list. Its line numbers were read at 979a121: re-check every one.
4. What WP-02 gives you: `platform/src/common/device_kind.hpp` (`WindowsEndpointRaw`, `MacEndpointRaw`, `IosRouteRaw`, `JackFromGuidString`, `BusFromEnumerator`, `MapWindowsEndpoint`, `MapMacEndpoint`, `MapIosRoute`, the limits), `PlatformOutputDevice::PublishDeviceInfo` and its contract (returns whether the info changed), `Stats().infoRefreshMaxNs`, and how the ALSA backend uses them (`platform/src/linux/alsa_output_device.cpp`) — the same order "publish, then CHANGED" and "never publish for a device that did not open".
5. The code you change: `platform/src/windows/*`, `platform/src/apple/*`, `platform/CMakeLists.txt`, and `platform/src/stream_policy.cpp` (`RouteChangeEvent`, read only).

## What is fixed
- No mapping decision lives in this package. If the glue cannot read a property, the raw field stays "absent" and WP-02's tables give UNKNOWN. **Never guess a device kind.**
- **No external code or data.** Write every line yourself from the brief and from the declarations of the OS headers. Do not copy from Microsoft or Apple sample code, from another repository, or from a forum answer. GUIDs, property ids, selectors and FourCCs are facts: take them from the brief and check each Windows one against the MinGW-w64 headers in the container (`/usr/share/mingw-w64/include/{mmdeviceapi.h,devicetopology.h,functiondiscoverykeys_devpkey.h,propkey.h,ks*.h}`); say in your report which header line confirmed each, and which you could not confirm. Apple constants cannot be checked here (no SDK): use the SDK's symbolic names, never a number typed from memory, and mark what is unverified with the `UNVERIFIED` comment convention that WP-02's sources use.
- Thread rules of the brief are requirements: nothing but two atomics and `Signal()` on the WASAPI notification thread (no lock, no COM call, no allocation, bounded hash loop); the property re-read only in `MaybeRefreshEndpoint`, after `RenderAvailable()` or with no stream running, at most once per 250 ms, and a pending flag is never lost by the rate limit; on Apple every `RefreshRoute` call under `control_`.
- Every COM interface is released on every path (the repo's COM smart pointer), every `PROPVARIANT` cleared, every `CoTaskMemAlloc`ed string freed, every `CFTypeRef` released. Names are never logged.

## One addition to the brief (decision of the orchestrator, recorded in STATUS.md section 5)
The brief has no new test because the OS calls cannot run here. To make more of this package checkable on Linux, **write every decision that needs no OS type as a pure function in a header that compiles on Linux**, and test it:
- candidates: the FNV-1a-64 hash over UTF-16 code units (bounded), the decision "does this property key concern the endpoint info" expressed over plain integers / bytes, the rate-limit decision of `MaybeRefreshEndpoint` (pending, device present, lost, now, last → refresh or not, and what stays pending), the conversion of a channel bitmap to the label list (only if the labels are constants WP-02's header already defines — do not re-type SDK numbers), the iOS decision `lostRoute` / `differs` on top of the existing pure `RouteChangeEvent`;
- put them in new header-only files next to the glue (for example `platform/src/windows/wasapi_endpoint_logic.hpp`, `platform/src/apple/endpoint_logic.hpp`; no OS include, same namespace style as the neighbours), use them from the glue, and add one implementer test file `platform/test/os_glue_logic_test.cpp` (a new file, registered like its neighbours in the platform test CMake list and in `praesidium.json`). The existing files in `platform/test/` and `platform/src/common/` stay untouched, as the brief says;
- this must not change the behaviour the brief specifies. If a piece cannot be separated without guessing an OS constant or bending the design, leave it in the glue and say so.

## Verification you owe
- Linux: the whole suite in every configuration of the shared list below (the shared headers and the new logic headers are compiled there).
- `[mingw]` exactly as in FINAL §4 (`--target sonus_platform sonus`), after each step; then a second configure with `-DSND_WERROR=ON` and every warning in a file you touched fixed or listed. Keep the logs' summaries for the report. The MinGW compile proves syntax, types and that the interfaces and keys exist under those names — say that it proves nothing about run-time behaviour.
- Apple: no compiler here. Review every edit against the surrounding code (types, scopes, `noexcept`, `control_` held, ARC, `@available`), line by line, a second time after you have finished everything else, and report each Apple file as "not built".
- Praesidium: the units of the brief (`"platforms": ["windows"]`, `["macos"]`, `["macos","ios"]`; no unit for the `.mm` file; a unit for the new test file). On Linux the OS units land in `coverage.nativeNotAnalyzed`: report that list verbatim.

## Files
- Yours: the brief's "Owned files", plus the new logic headers and `platform/test/os_glue_logic_test.cpp` with its CMake and `praesidium.json` entries.
- Not yours: `platform/src/common/*`, `platform/include/*`, `platform/src/linux/*`, the existing files of `platform/test/*` (`stream_policy_test.cpp` must stay valid unchanged), anything outside `platform/`.
- Sessions working in parallel on the same branch touch `core/`, `api/`, `bank/`, `buildtool/`, `livelink/` — not `platform/`.

## Report back (in addition to the shared list below)
1. Build results (Linux configurations; the MinGW summary for both configures), the Praesidium line and `nativeNotAnalyzed` verbatim.
2. The table of OS constants: name, value, where it was confirmed (header and line) or "unverified".
3. "Not built": every Apple file. "Not run": every Windows path. What the logic tests cover and what they do not.
4. The hardware checklist of the brief (section "Report back" 3), every line marked 未確認, written so that a person with the machine can fill in the result.
5. MSVC / clang-cl `/W4 /WX`: "not compiled here", and the constructs you avoided for it.
