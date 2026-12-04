# WP-05 — api: output device info, change callback, host report, latency refresh

Read `FINAL.md` first (§1.1 / §1.3 declarations and semantics, F14, §2 seams S1-S4, §3 checklist). Entry: WP-01 (headers, stub
file `api/compose/c_api_device.cpp`, mock `SetLatencySeconds`) and WP-02 (`snd/platform/device_info.hpp`,
`PlatformOutputDevice::CurrentDeviceInfo`). Line numbers were read at 979a121: re-check.

## Goal

Spec 3.2 behaviour: the game can ask what the current output device is (`snd_get_output_device_info`), is told when it changes
(`snd_set_device_callback`), and a host that drives the output itself can say what the device is (`snd_report_output_device`).
The same owner-thread step refreshes the output latency in core and calls the hook through which WP-08 will feed the profile
selection. `snd_callbacks`, `snd_device_event` and the frozen mock stay untouched.

## Owned files

New: `api/compose/device_info.hpp`, `api/compose/device_info.cpp`, `api/compose/device_profile_hook.cpp` (**handed over to WP-08**,
which fills its body), `api/test/api_output_device_test.cpp`, `api/test/fake_platform_device.hpp` (test double; WP-08's tests
include it).
Replaced: `api/compose/c_api_device.cpp` (WP-01's stubs become the real functions).
Modified: `api/compose/system.hpp` (new fields), `api/compose/compose.cpp` (`DeviceEvent` :181-193, `ServiceDevice` :534-549, one call
in `Compose` after :363, the device factory at :293), `api/include/snd/api/compose.hpp` (the test seam, in its "tests" part
:93-97), `api/CMakeLists.txt` (two new sources), `api/test/CMakeLists.txt` (`_snd_api_tests` :7-8),
`api/test/api_create_test.cpp` (remove the device part of WP-01's stub test), `praesidium.json` (your units).
(`compose.cpp`, `system.hpp` and the two CMake files are edited again by WP-08, after you.)
Must NOT touch: `api/compose/c_api.cpp`, `c_api_profile.cpp`, `c_api_binaural.cpp`, `config_check.*`, `core/`, `platform/`,
`tests/mocks/`, frozen headers.

## Design

### State

`api/compose/device_info.hpp` (`namespace snd::compose`):
```cpp
struct HostDeviceReportSlot {                 // writers: any thread; reader: owner
  std::atomic<std::uint32_t> writer{0};       // 0 free, 1 taken (writer-writer exclusion only)
  std::atomic<std::uint32_t> seq{0};          // seqlock count; odd = being written; 0 = never reported
  struct alignas(8) Data {
    platform::DeviceInfo info;                // validated + sanitised
    double latency = -1.0;                    // < 0 = not reported
    std::uint64_t pad = 0;
  } data;                                      // 160 bytes; copied with base::AtomicCopyIn / AtomicCopyOut (base/include/snd/base/atomic.hpp:58-83)
};
void InitDeviceInfo(snd_system& sys) noexcept;                    // owner, in Compose
void RefreshDeviceInfo(snd_system& sys, bool initial) noexcept;   // owner
void DeliverDeviceChanged(snd_system& sys) noexcept;              // owner, inside snd_update
bool ReportAllowed(std::uint32_t source) noexcept;                // source != SND_DEVICE_INFO_SOURCE_PLATFORM
snd_result ValidateDeviceReport(const snd_output_device_report& r) noexcept;   // pure; the §1.3 error list
struct DeviceInfoInputs {                     // everything the merge reads; no snd_system, no device
  platform::DeviceInfo facts;                 // from the backend (PLATFORM) or the host report; all zero = nothing known
  std::uint32_t source = SND_DEVICE_INFO_SOURCE_NONE;
  std::uint32_t channels = 0, sampleRate = 0, renderChannels = 0;
  double latency = 0.0;                       // already chosen (host value or device value) and range-checked
  bool latencyReported = false, lost = false;
};
// Pure: the complete public struct except change_count (0). Unit-tested without a system.
snd_output_device_info BuildDeviceInfo(const DeviceInfoInputs& in) noexcept;
bool SameDeviceState(const snd_output_device_info& a, const snd_output_device_info& b) noexcept;  // all fields but change_count
void OnDeviceInfoChanged(snd_system& sys, const snd_output_device_info& info, bool initial) noexcept;  // device_profile_hook.cpp
```
Test seam, declared in `api/include/snd/api/compose.hpp` next to `SetLifecycleObserver` (same style: process-global atomics in
compose.cpp, `nullptr` restores) — without it the branch every real OS uses (facts from `ownDevice->CurrentDeviceInfo`) could not
be run by any test, because compose creates the built-in device itself (compose.cpp:293):
```cpp
namespace snd::platform { class PlatformOutputDevice; }
// Tests only. While set, a system created with output.device == NULL and output_kind == SND_OUTPUT_PLATFORM gets its device
// from `factory` instead of platform::CreateOutputDevice. The object must be constructed in `allocator` memory (MemTag::Misc):
// compose destroys it with platform::DestroyOutputDevice (virtual destructor + Free, output_device_factory.cpp:85-92).
using OutputDeviceFactory = platform::PlatformOutputDevice* (*)(void* user, IAllocator& allocator) noexcept;
void SetOutputDeviceFactoryForTesting(OutputDeviceFactory factory, void* user) noexcept;
```
`api/test/fake_platform_device.hpp`: `class FakePlatformDevice final : public platform::PlatformOutputDevice` — `Backend()`
returns `OutputBackend::Alsa` (any id that is not SilentTimer / Manual, so the source is PLATFORM), Open / Start / Stop / Close /
`Pump(periods)` / capture as `snd::mock::NullOutputDevice` does (the test drives it; no thread), plus public wrappers
`bool Publish(const platform::DeviceInfo&)` and `void Emit(DeviceEventKind, channels, rate, period)` over the protected members
(pattern platform/test/indep_audio_driver_test.cpp:130-152), a `publishAtOpen` info applied in `Open`, and a static
`Create(void* user, IAllocator&)` usable as the factory (placement-new in allocator memory; stores `this` for the test).
New members of `snd_system` (system.hpp:104-171; owner thread unless noted):
```cpp
snd::compose::HostDeviceReportSlot hostReport;
std::uint32_t deviceInfoSource = SND_DEVICE_INFO_SOURCE_NONE;  // PLATFORM iff ownDevice != nullptr && Backend() is not SilentTimer / Manual; fixed at create
snd_output_device_info deviceInfo{};       // current state
std::uint32_t deliveredChangeCount = 0;    // change_count last given to the callback
snd_device_changed_fn deviceCallback = nullptr;
void* deviceCallbackUser = nullptr;
snd::base::Mutex deviceInfoLock;           // guards publishedInfo (owner writes, any thread reads)
snd_output_device_info publishedInfo{};
```
`DeviceEventFlags` (system.hpp:93-100) gains `std::atomic<std::uint32_t> infoDirty{0};` and `std::atomic<std::uint32_t> lostNow{0};`.

### Event listener (`compose.cpp` `DeviceEvent`; device / OS threads; still "only posts", ext.h:249)

`CHANGED` (today the `default:` case): `lostNow.store(0)`, `infoDirty.fetch_add(1)`. `LOST`: the existing `lost.fetch_add(1)` plus
`lostNow.store(1)`, `infoDirty.fetch_add(1)`. Nothing else changes.

### Host report (`snd_report_output_device`, any thread)

1. `sys == NULL || report == NULL` -> INVALID_ARGUMENT. `report->struct_size < 168` -> INVALID_ARGUMENT.
2. Copy `min(struct_size, sizeof)` bytes of the caller's struct over a `snd_output_device_report_init` default (a longer, newer
   struct is read up to our size).
3. `ValidateDeviceReport`: `kind > SND_DEVICE_KIND_VIRTUAL`, `transport > SND_DEVICE_TRANSPORT_VIRTUAL`,
   `raw_source > SND_DEVICE_RAW_ANDROID`, `speaker_mask & ~SND_SPEAKER_MASK_DEFINED`, `reserved != 0`, latency NaN / infinite /
   `>= 60.0` -> INVALID_ARGUMENT (negative = not reported).
4. `!ReportAllowed(sys->deviceInfoSource)` -> `SND_ERR_UNSUPPORTED` (Sonus's OS backend decides; nothing stored).
5. Build `Data` on the stack: host `kind` / `transport` / `speaker_mask` win when non-zero; a field the host left 0 is filled from the
   raw values when `raw_source == SND_DEVICE_RAW_ANDROID` (`platform::KindFromAndroidDeviceType(raw_type)`,
   `TransportFromAndroidDeviceType`, `SpeakerMaskFromAndroidChannelMask(raw_channel_mask, &flags)`); name through
   `platform::SanitizeDeviceName(report.name, SND_DEVICE_NAME_BYTES, ...)` (the caller's array need not be NUL-terminated);
   `latency` = the reported value or -1.
6. Publish: `while (writer.exchange(1, acquire) != 0) base::CpuRelax();` -> `s = seq.load(relaxed) | 1; seq.store(s, release)`
   (odd) -> `AtomicCopyIn(&data, &tmp, sizeof(Data))` -> `seq.store(s + 1, release)` (even, non-zero) -> `writer.store(0, release)`
   -> `deviceEvents.infoDirty.fetch_add(1, acq_rel)` -> SND_OK. No allocation, no OS call, no OS lock. This is NOT lock-free
   between reporters (they spin against each other for one 160-byte copy — the header says so, FINAL §1.3), but the owner must
   never wait for a reporter: a low-priority reporter preempted between the odd and the even store would otherwise stall
   `snd_update`. Reader (owner), **bounded**: `bool ReadHostReport(const HostDeviceReportSlot&, Data* out, bool* any) noexcept` —
   at most 8 attempts of `a = seq.load(acquire); if (a == 0) { *any = false; return true; } if ((a & 1) == 0) {
   AtomicCopyOut(out, &data, ...); if (seq.load(acquire) == a) { *any = true; return true; } } base::CpuRelax();`, then
   `return false`. On `false` the refresh keeps the previous state untouched and re-arms itself
   (`deviceEvents.infoDirty.fetch_add(1)`), so the next `snd_update` retries; nothing is delivered for that update.

### Refresh (`RefreshDeviceInfo`, owner thread)

1. Facts: source PLATFORM -> `gen = sys.ownDevice->CurrentDeviceInfo(&facts)` (generation 0 = nothing known). Otherwise
   `ReadHostReport` (never reported -> all unknown, `source = NONE`; else `source = HOST`; `false` -> re-arm and return, above).
   Steps 2-4 fill a `DeviceInfoInputs` and call the pure `BuildDeviceInfo`; only the reads of the device and of `sys` stay here.
2. `next.struct_size = sizeof(next)`; `kind`, `transport`, `speaker_mask` from the facts;
   `speaker_layout = platform::SpeakerLayoutFromMask(mask, facts.flags)`; `speaker_count = platform::SpeakerCount(mask)`;
   `flags` = the facts' `NAME_*` / `MULTIPLE_OUTPUTS` bits (strip `platform::kDeviceInfoMaskUndefined`) | `HEIGHT_SPEAKERS` when
   `mask & SND_SPEAKER_MASK_TOP` | `LOST` when `lostNow != 0` | `LATENCY_REPORTED` when the host reported a latency; name copied.
3. `channels = sys.device->Channels()`, `sample_rate = sys.device->SampleRate()` (built-in backends store them before posting
   CHANGED, e.g. alsa_output_device.cpp:71-74), `render_channels = sys.coreChannels` (system.hpp:151).
4. Latency: the host's value if reported, else `sys.device->OutputLatencySeconds()`; accept only finite `[0, 60)`, else keep the
   previous value. If it differs from `deviceInfo.output_latency_seconds`: `sys.core->SetOutputLatency(v)` (any-thread atomic setter,
   core/include/snd/core/core.hpp:329-331). This is the fix for "latency is read once at create" (compose.cpp:313, :363).
5. `initial`: `change_count = 0`; store; publish under `deviceInfoLock`; `OnDeviceInfoChanged(sys, next, true)`.
   Otherwise: if every field except `change_count` equals `deviceInfo` (compare field-wise, name by `memcmp` of 128 bytes) -> return;
   else `next.change_count = deviceInfo.change_count + 1`; store; publish; `OnDeviceInfoChanged(sys, next, false)`.

`InitDeviceInfo` (called in `Compose` right after `sys.core->SetOutputLatency(...)`, compose.cpp:363): set `deviceInfoSource`, clear
`infoDirty` (events posted during Open are covered by this read), `RefreshDeviceInfo(sys, true)`. The initial state is not delivered
to the game's callback; the query answers it immediately after `snd_create`.

`device_profile_hook.cpp`: `OnDeviceInfoChanged` with an empty body and the comment "WP-08 feeds core::System::SetOutputDevice here".

Factory (compose.cpp:293): `const OutputDeviceFactory f = gDeviceFactory.load(acquire);` and, only for
`cfg.output_kind == SND_OUTPUT_PLATFORM`, `sys.ownDevice = f != nullptr ? f(gDeviceFactoryUser.load(relaxed), sys.outputAlloc) :
platform::CreateOutputDevice(...)`. Everything after it (Manual check, driver start, destroy) is unchanged.

### `ServiceDevice` (compose.cpp:534-549) — the order is part of the contract (D-224)

```cpp
void ServiceDevice(snd_system& sys) noexcept {
  if (sys.resumeRequested.exchange(0u, std::memory_order_acq_rel) != 0u) ResumeDevice(sys);
  if (sys.deviceEvents.infoDirty.exchange(0u, std::memory_order_acq_rel) != 0u) RefreshDeviceInfo(sys, false);
  DeliverDeviceErrors(sys);    // the existing body from the on_error gate on, moved into a function; semantics unchanged (D-95)
  DeliverDeviceChanged(sys);   // if (fn != nullptr && deviceInfo.change_count != deliveredChangeCount) { copy; delivered = count; fn(user, &copy); }
}
```
The refresh sits above the `on_error` gate (`if (!sys.hasCallbacks || ...) return;` today): it must run for games that installed
no `snd_callbacks`. `DeliverDeviceChanged` passes a local copy (`struct_size = sizeof`), so the callback may call any API function
except re-entering `snd_update`; set the delivered count before calling.

### Public functions (`c_api_device.cpp`)

- `snd_get_output_device_info`: NULL checks; `out->struct_size < 184` -> INVALID_ARGUMENT; lock `deviceInfoLock`; copy
  `min(out->struct_size, sizeof)` bytes of `publishedInfo`; restore the caller's `struct_size`. Never touches the device.
- `snd_set_device_callback`: NULL sys -> INVALID_ARGUMENT; `std::this_thread::get_id() != sys->owner` -> WRONG_THREAD (pattern
  c_api.cpp:131-133); store fn / user. A change made while no callback was installed is delivered once at the next update
  (`change_count != deliveredChangeCount`); if nothing changed since create (`change_count == 0`) nothing is delivered.
- `snd_report_output_device`: above.

### RT-safety and threads

Nothing new runs in a device callback or render path. The listener adds atomic operations only. The steady-state cost of
`snd_update` is one atomic exchange. `deviceInfoLock` is taken by the owner once per change and by query callers; no API function
may be called from RT threads (sonus.h:15-16). The device name is never logged.

## Steps

0. Register `compose.cpp` with Praesidium and make it pass (Definition of done), before any feature edit.
1. `system.hpp` fields, `device_info.{hpp,cpp}` (pure `BuildDeviceInfo` first, with its test), hook file, CMake.
2. `DeviceEvent` / `ServiceDevice` / `Compose` edits and the factory seam (keep the existing `api_device_test`,
`indep_device_test`, `api_lifetime_test` green without editing them: D-95 behaviour must not move).
3. `c_api_device.cpp`. 4. `fake_platform_device.hpp` and the tests. 5. Praesidium units of the new files.

## Implementer tests — `api/test/api_output_device_test.cpp` (`apitest::Rig`, api/test/api_rig.hpp:94-205; the mock goes in through `cfg.output.device`)

1. After create, before any update: kind UNKNOWN, source NONE, `channels` / `sample_rate` = the mock's, `render_channels` 2, latency
   0.010 (mock default), `change_count` 0, name "".
2. Query errors: NULL sys / out; `struct_size` 0, 8, 180 -> INVALID_ARGUMENT; 192 with bytes 184..191 preset to 0xAB -> OK, those
   bytes untouched, `struct_size` still 192.
3. Report headphones (kind 4, mask 0x3, name "Test HP", latency 0.02): the query is unchanged before the update; after one `Step`
   the callback fired once with kind 4, layout STEREO, `speaker_count` 2, `LATENCY_REPORTED`, source HOST, `change_count` 1; the
   query equals it; `snd_get_stats` `output_latency_s` moved by +0.01.
4. Android raw: (type 8, mask 0) -> BLUETOOTH / transport BLUETOOTH; (26, 0xC) -> BLUETOOTH_HEADSET, STEREO; (9999, 0) -> UNKNOWN;
   host kind 4 with raw type 8 -> the host's kind wins.
5. Invalid reports (size 0 / 164, kind 18, transport 14, raw_source 2, mask 0x40000, reserved 1, latency NaN / +inf / 60.0) ->
   INVALID_ARGUMENT, no callback, state unchanged. A 176-byte struct (newer, longer) is accepted.
6. Three different reports between two updates -> one callback with the third; the identical report again -> no callback.
7. `EmitEvent(CHANGED)` with the same format and no report -> no callback. `EmitEvent(CHANGED, channels 6)` -> callback with
   `channels` 6, everything else equal.
8. `EmitEvent(LOST)`: in the same update `on_error(SND_ERR_NO_DEVICE, SND_DEVICE_EVENT_LOST, 0)` exactly once and then the device
   callback with flag LOST (order asserted with a shared sequence counter); a following CHANGED -> callback without LOST.
9. Changes before `snd_set_device_callback` -> nothing delivered; after installing: exactly one delivery at the next update; later
   updates: none.
10. No `snd_callbacks` at all, and a variant with `on_error == NULL`: the device callback is still delivered.
11. `snd_set_device_callback` from a second thread -> WRONG_THREAD.
12. Mock latency: `device.SetLatencySeconds(0.05)` + `EmitEvent(CHANGED)` -> callback, `output_latency_seconds == 0.05`, no
    `LATENCY_REPORTED`; a beat / marker `audible_delay_seconds` after it reflects the new value (or assert through `snd_get_stats`).
13. Two threads x 10000 reports with distinct (kind, name) pairs while the owner steps: final info is one of the reported pairs,
    never a mixture (run under TSan). A query loop on a third thread during the steps.
14. `output_kind = SND_OUTPUT_SILENT` and `SND_OUTPUT_MANUAL` without a game device: source NONE; a report is accepted -> HOST.
15. Invalid UTF-8 / control characters in the report name -> sanitised name, `NAME_REPLACED`; 128 non-NUL bytes -> truncated to 127.
16. A callback that calls `snd_set_device_callback(sys, nullptr, nullptr)` and `snd_get_output_device_info` -> no crash, no further
    delivery.
17. Pure: `ReportAllowed(PLATFORM) == false`, others true; `ValidateDeviceReport` boundaries; `BuildDeviceInfo` table —
    facts {HDMI, DISPLAYPORT, 0x63F | top bits, NAME_TRUNCATED | kDeviceInfoMaskUndefined, name} with source PLATFORM, channels
    8, rate 48000, render 2, latency 0.03, lost -> every public field as specified (layout OTHER because of the undefined-mask
    flag, the internal flag stripped, HEIGHT_SPEAKERS, LOST, no LATENCY_REPORTED, `speaker_count`, name copied, `struct_size`);
    all-zero facts with source NONE; `latencyReported`; `SameDeviceState` ignores only `change_count`.
18. **Built-in (PLATFORM) path end to end** with `SetOutputDeviceFactoryForTesting` + `FakePlatformDevice` (config without
    `output.device`, `output_kind = SND_OUTPUT_PLATFORM`; restore the factory with a scope guard): the fake publishes
    {HEADPHONES, ANALOG, 0x3, "Fake HP"} in `Open` -> right after `snd_create`: source PLATFORM, kind HEADPHONES, STEREO, name,
    `change_count` 0, no callback; `snd_report_output_device` -> `SND_ERR_UNSUPPORTED`, state unchanged. Then
    `Publish({HDMI, HDMI, 0x3F, …})` + `Emit(Changed, same format)` -> next update: one callback with HDMI / SURROUND_5,
    `change_count` 1, hook called once before it. `Publish` of the identical info + `Emit(Changed)` -> no callback. `Publish`
    of a new info WITHOUT an event -> nothing until the next CHANGED (the refresh is event-driven, not polled).
    `Emit(Lost)` -> `on_error` then the callback with flag LOST and the kind unchanged. `SetLatencySeconds`-style change on
    the fake + `Emit(Changed)` -> latency follows. A fake that never publishes -> source PLATFORM, kind UNKNOWN, name "".
19. Bounded owner read: hold the slot's `seq` odd from the test (a writer "preempted" mid-report; a test-only hook or direct
    access to `sys->hostReport`) across three updates -> `snd_update` returns each time, state unchanged, no callback; make it
    even again -> the next update delivers the report once.

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 -R '^(api_|indep_)' --output-on-failure
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread && cmake --build build-tsan && ctest --test-dir build-tsan -j4 -R '^api_' --output-on-failure
SND_RT_ABORT=1 ./build/api/test/api_output_device_test
cmake --build build-mingw --target sonus        # FINAL §4 [mingw] configure line first
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
All green; `api_device_test`, `indep_device_test`, `api_lifetime_test` unmodified and green. Praesidium `passed` (FINAL §3,
F19). Step 0, before any edit: register the pre-existing `api/compose/compose.cpp` (566 lines, never analysed) and make it
pass — a timeout means splitting `Compose` / `Decompose` into file-local steps, a finding means the smallest fix — in its own
behaviour-preserving commit with the whole api suite green. Then the units of `api/compose/device_info.cpp`,
`device_profile_hook.cpp`, `c_api_device.cpp`, `api/test/api_output_device_test.cpp`, `api/test/api_create_test.cpp` (if not
registered yet). `fake_platform_device.hpp` and `compose.hpp` are headers: they are analysed through a unit that sees them.

## Report back

Test list with results per configuration; the measured order of `on_error` vs device callback; what Praesidium found in
`compose.cpp` and how it was fixed; what could not be exercised (the real OS backends behind the factory; real device threads).

## Attack surface for the independent tester

- `struct_size` boundaries for the query (both directions) and the report (shorter / longer / odd sizes).
- LOST + CHANGED + report inside one update; CHANGED storms; a report racing `snd_update` and `snd_destroy` (destroy must not call
  the callback).
- A game built without any of the new calls: `snd_set_callbacks` and the D-95 notices behave byte-for-byte as before (existing tests).
- Coalescing never loses the last state; `change_count` strictly increases by one per delivered change.
- Hook contract for WP-08: `OnDeviceInfoChanged` is called exactly once with `initial = true` during `snd_create` and once per
  change, always before the device callback of the same update (test with a counting replacement of the hook body).
- Run everything with `SND_RT_ABORT=1`; TSan with 4 reporter threads.
- The PLATFORM path with the fake device under TSan: publish + CHANGED from a second thread while the owner updates and a third
  thread queries; the factory hook reset while a system created through it is still alive (destroy must still work).
- The owner never spins: a reporter frozen mid-write (seq odd) for a whole test must not stall `snd_update`.
