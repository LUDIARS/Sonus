# WP-03 — Platform: WASAPI, macOS and iOS glue (acquire raw facts, publish, detect changes)

Read `FINAL.md` first (§2 seams S1 / S2, §3 checklist, §6 gaps). Entry: WP-02 merged — it provides
`platform/src/common/device_kind.hpp` (`WindowsEndpointRaw`, `MacEndpointRaw`, `IosRouteRaw`, `JackFromGuidString`,
`BusFromEnumerator`, `MapWindowsEndpoint`, `MapMacEndpoint`, `MapIosRoute`) and `PlatformOutputDevice::PublishDeviceInfo`.
Line numbers were read at 979a121: re-check.

## Goal

The thin OS glue of spec 3.1 for Windows, macOS and iOS: read the raw endpoint properties where the backend already holds the
device, hand them to the pure mapping of WP-02, publish the result **before** the `PostEvent(Changed)` that announces it, and add the
listeners that make a kind change visible when the stream format did not change. No mapping decision lives in this package:
if the glue cannot read a property, the raw field stays "absent" and WP-02's tables produce UNKNOWN.

**Verification reality.** Windows code can only be compile-checked with MinGW-w64 (no MSVC, no hardware). Apple code cannot be
compiled here at all. Write it as carefully as reviewed code must be, and report it as "not built" / "not run". Never write
"done" for behaviour you could not observe.

## Owned files

New: `platform/src/windows/wasapi_endpoint_info.hpp`, `platform/src/windows/wasapi_endpoint_info.cpp`.
Modified: `platform/src/windows/{wasapi_guids.hpp,wasapi_notification_client.hpp,wasapi_notification_client.cpp,wasapi_output_device.hpp,wasapi_output_device.cpp}`,
`platform/CMakeLists.txt` (WIN32 source list :33-40 only: add the new .cpp),
`platform/src/apple/{macos_devices.hpp,macos_devices.cpp,macos_device_watch.hpp,macos_device_watch.cpp,coreaudio_output_device.hpp,coreaudio_output_device.cpp,ios_audio_session.hpp,ios_audio_session.mm}`,
`praesidium.json` (your units).
Must NOT touch: `platform/src/common/*`, `platform/include/*`, `platform/src/linux/*`, `platform/test/*` (the pure tests are WP-02's;
`stream_policy_test.cpp` must stay valid unchanged), anything outside `platform/`.

## Design — Windows (WASAPI)

### Glue `wasapi_endpoint_info.{hpp,cpp}` (whole file under `#if defined(_WIN32)`, namespace `snd::platform::detail::wasapi`)

`void ReadEndpointRaw(IMMDevice* dev, bool withTopology, WindowsEndpointRaw* out) noexcept;`
- Property store: `dev->OpenPropertyStore(STGM_READ, &store)`, `IPropertyStore::GetValue`, `PropVariantClear` after every read.
  Keys defined BY VALUE in `wasapi_guids.hpp` (pattern of `kPkeyDeviceFriendlyName`, wasapi_guids.hpp:33-35):
  - `PKEY_AudioEndpoint_FormFactor` = {1DA5D803-D492-4EDD-8C23-E0C0FFEE7F0E}, pid 0 — `VT_UI4` -> `formFactor`.
  - `PKEY_AudioEndpoint_PhysicalSpeakers` = same fmtid, pid 3 — `VT_UI4` -> `physicalSpeakers`.
  - `PKEY_AudioEndpoint_JackSubType` = same fmtid, pid 8 — `VT_LPWSTR` GUID string -> `JackFromGuidString`.
  - `PKEY_Device_EnumeratorName` = {A45C254E-DF1C-4EFD-8020-67D146A850E0}, pid 24 — `VT_LPWSTR` -> `BusFromEnumerator`
    (whether the endpoint store exposes it is **unverified**; the topology path below is the fallback).
  - friendly name (existing key) -> `wasapi::WideToUtf8` (wide_string.hpp:13; yields "" above its 1024-byte buffer) -> `raw.name`.
  Any `HRESULT` failure or unexpected `vt` leaves that field absent. Wide strings are converted to UTF-8 and handed to the pure
  parsers, which accept ASCII only.
- Topology (only when `withTopology`; it describes hardware that cannot change without a re-open):
  `dev->Activate(IID_IDeviceTopology, CLSCTX_ALL, nullptr, &topo)` -> `GetConnector(0)` -> `IConnector::GetConnectedTo` ->
  `QueryInterface(IID_IPart)` -> (a) `IPart::Activate(CLSCTX_INPROC_SERVER, IID_IKsJackDescription)` -> `GetJackCount` > 0 ->
  `GetJackDescription(0)` -> `GenLocation`, `PortConnection`, `ConnectionType` into the three `uint8` fields; (b) when the
  enumerator property was absent: `IPart::GetTopologyObject` -> `IDeviceTopology::GetDeviceId` -> `BusFromEnumerator(path)`.
  IIDs by value in `wasapi_guids.hpp`: `IDeviceTopology` {2A07407E-6497-4A18-9787-32F79BD0D98F}, `IConnector`
  {9C2C4058-23F5-41DE-877A-DF3AF236A09E}, `IPart` {AE2DE0E4-5BCA-4F2D-AA46-5D13F8FDB3A9}, `IKsJackDescription`
  {4509F757-2D46-4637-8E62-CE7DB944F57B} (check each against `/usr/share/mingw-w64/include/devicetopology.h`). Release every interface
  on every path (use the repo's existing COM smart pointer, the type of `device_` in wasapi_output_device.hpp). No new link library:
  everything comes from `IMMDevice::Activate` / `IPart::Activate`; `PropVariantClear` and `CoTaskMemFree` are in ole32, already
  linked (platform/CMakeLists.txt:41).
- Rules: `W` APIs only, no `UNICODE` assumption, explicit casts on every narrowing, `#ifndef` around `NOMINMAX` /
  `WIN32_LEAN_AND_MEAN`, no exceptions. Never log the name.

### Open / re-open

In `WasapiOutputDevice::OpenStream()` (wasapi_output_device.cpp:250-310), **on the success path only, immediately before the
final `return true;`** (:309): `ReadEndpointRaw(device_.Get(), true, &endpointRaw_)` (new member, cached), store the FNV-1a-64
hash of the endpoint id (`IMMDevice::GetId`, freed with `CoTaskMemFree`) into the notification client (below), then
`PublishDeviceInfo(MapWindowsEndpoint(endpointRaw_))`. Not earlier: after `device_` is obtained the function still has several
failure exits (`Activate`, `Initialize*`, `GetBufferSize`, `SetEventHandle`, `GetService`, the scratch allocation), and a failed
`Reopen()` posts LOST (:411-415) — publishing before them would attach the facts of a device that never opened to that LOST
(FINAL S2). First open: this runs on the device thread before `Run` answers the Open command (:473-476). Re-open: `Reopen()`
calls `OpenStream()` before its `PostEvent(Changed)` (:420), so "publish, then CHANGED" holds without further edits. The stream
is not running at either point.

### Property-change listener (a kind can change without a format change: e.g. "Configure speakers", a jack re-task)

`NotificationClient::OnPropertyValueChanged(LPCWSTR deviceId, const PROPERTYKEY key)` (wasapi_notification_client.cpp:57-61) sets a
new `std::atomic<bool> propertyChanged_` and calls `Signal()` only when (a) `key.fmtid` equals the AudioEndpoint fmtid and `key.pid`
is 0, 3 or 8, or `key` equals the friendly-name key, and (b) the FNV-1a-64 hash of `deviceId` (computed over the UTF-16 code units,
bounded loop, no allocation) equals `endpointIdHash_` (`std::atomic<std::uint64_t>`, written by the device thread through a new
`void SetEndpointIdHash(std::uint64_t) noexcept`). Nothing else may happen on the notification thread: no lock, no COM call, no
allocation (rule at wasapi_notification_client.hpp:1-5). New `bool TakePropertyChanged() noexcept` (pattern :24-25).
Device thread `Run` (:481-498). This thread is also the render thread: it runs at MMCSS "Pro Audio" (:456-461) and the same loop
calls `RenderAvailable()` (:492). A property-store read here is IO in front of the next buffer refill, so it is taken off the
critical path and bounded:
```cpp
// notify branch (:489-491), after the two existing checks — only remember it:
if (notify_.TakePropertyChanged()) propertyPending_ = true;            // device-thread bool
if (!streamRunning_) MaybeRefreshEndpoint();                            // nothing to refill: do it now
// audio branch (:492):
RenderAvailable();
MaybeRefreshEndpoint();                                                 // right after a refill = the most headroom

void WasapiOutputDevice::MaybeRefreshEndpoint() noexcept {             // device thread, outside any RT scope
  if (!propertyPending_ || !device_ || lost_) return;                   // stays pending while lost; a re-open re-reads anyway
  const std::uint64_t t0 = MonotonicNanoseconds();
  if (t0 - lastRefreshNs_ < 250000000ull) return;                       // at most one re-read per 250 ms; the flag stays set
  propertyPending_ = false;
  lastRefreshNs_ = t0;
  WindowsEndpointRaw raw = endpointRaw_;                                // keep the topology facts of the last open
  ReadEndpointRaw(device_.Get(), false, &raw);                          // re-read the property-store fields only
  endpointRaw_ = raw;
  const bool changed = PublishDeviceInfo(MapWindowsEndpoint(raw));
  const std::uint64_t dt = MonotonicNanoseconds() - t0;
  if (dt > statInfoRefreshMaxNs_.load(std::memory_order_relaxed)) statInfoRefreshMaxNs_.store(dt, std::memory_order_relaxed);
  if (changed) PostEvent(DeviceEventKind::Changed, channels_.load(std::memory_order_relaxed), rate_.load(std::memory_order_relaxed), period_...);
}
```
(`ReadEndpointRaw(..., false, ...)` must reset only the property-store fields before reading them. `Reopen()` clears
`propertyPending_`: it has just read everything. `statInfoRefreshMaxNs_` is WP-02's counter, read through
`Stats().infoRefreshMaxNs`; no logging.) Flapping properties therefore cost at most four reads per second, each right after a
refill. A CHANGED with an unchanged format is harmless to the driver (the format handshake compares,
platform/src/audio_driver.cpp:35-42). What remains: the read still runs on the render thread, and `PublishDeviceInfo` takes a
mutex there for a 144-byte copy. The duration of the read (registry-backed store) is **unverified** — the stat exists so the
hardware check can fill it in; if it is not far below one period, the follow-up is a helper thread (state this in the report).

## Design — macOS (Core Audio)

- `macos_devices.{hpp,cpp}`: `bool MacQueryEndpoint(AudioObjectID dev, MacEndpointRaw* out) noexcept;` next to the file-local helpers
  `GetValue` / `CopyCfString` (macos_devices.cpp:22-35):
  - `kAudioDevicePropertyTransportType` (global scope) -> `transport`.
  - `kAudioDevicePropertyDataSource` (output scope, main element) -> `dataSource` (absent on many devices: leave 0).
  - `kAudioDevicePropertyPreferredChannelLayout` (output scope): `AudioObjectGetPropertyDataSize`, then read into a fixed
    `alignas(8) unsigned char buf[512]` (larger -> `labelCount = 0`; no heap). `mChannelLayoutTag ==
    kAudioChannelLayoutTag_UseChannelDescriptions`: copy `mChannelDescriptions[i].mChannelLabel` (at most `kMaxLayoutLabels`, more ->
    0). `..._UseChannelBitmap`: convert each set bit 0..17 of `mChannelBitmap` to the label of the same position (bit i -> the WAVE
    position i; write the 18-entry table explicitly; **unverified** against `CoreAudioBaseTypes.h`). Any other tag: expand with
    `AudioFormatGetProperty(kAudioFormatProperty_ChannelLayoutForTag, ...)` into a second fixed buffer, then as descriptions; failure
    -> 0. AudioToolbox is already linked (platform/CMakeLists.txt:47).
  - `kAudioObjectPropertyName` through `CopyCfString` -> `name`.
- `CoreAudioOutputDevice::RefreshRoute()` (coreaudio_output_device.cpp:137-166) becomes `bool RefreshRoute() noexcept`: next to the
  existing `MacQueryDevice` call it runs `MacQueryEndpoint` + `PublishDeviceInfo(MapMacEndpoint(raw))` and returns
  `published || latencyChanged` (compare the latency before / after the existing store). It is called at Open (`BuildUnit`, :199) and
  before every existing CHANGED (:230, :235, :426, :474), always under `control_` (owner thread or the serial queue). All of
  these are success paths (the unit is initialised); the failure exit of `ApplyChannelsAndAnnounce` (:225-228) posts LOST
  without calling it — keep it so (FINAL S2: never publish for a device that did not open). Give it a parameter
  `bool RefreshRoute(bool publishInfo = true) noexcept` for the one path that ends in LOST after it (iOS, below).
- Listeners: add to `kDeviceProps` (macos_device_watch.cpp:12-16)
  `{kAudioDevicePropertyDataSource, kAudioObjectPropertyScopeOutput, kElementMain}` and
  `{kAudioDevicePropertyPreferredChannelLayout, kAudioObjectPropertyScopeOutput, kElementMain}`; new bit
  `kMacDeviceEndpoint = 1u << 4` in `MacWatchBits` (macos_device_watch.hpp:18-23); `Listener` maps both selectors to it (:24-31).
  Add / remove stay symmetric because both loops iterate `kDeviceProps`. In `ProcessEvents` (macOS part, after :478):
  ```cpp
  if ((bits & kMacDeviceEndpoint) != 0u && (bits & (kMacDefaultChanged | kMacDeviceFormat)) == 0u) {
    if (RefreshRoute()) PostEvent(DeviceEventKind::Changed, Channels(), SampleRate(), PeriodFrames());
  }
  ```
- Known gaps (state them in a comment and the report): Bluetooth form (headphones vs speaker) is not obtained — IOBluetooth would
  raise a Bluetooth privacy prompt — so Bluetooth devices report `SND_DEVICE_KIND_BLUETOOTH`; USB / Thunderbolt devices report
  `EXTERNAL_DAC` whatever is plugged in (a USB headset too). Neither gets automatic binaural (FINAL O5). Whether Apple-silicon
  built-in devices expose a data source is unverified; without it a built-in device is UNKNOWN with transport BUILTIN.

## Design — iOS (AVAudioSession)

- `ios_audio_session.hpp`: `IosSessionInfo` (:32-37) gains `IosRouteRaw route;`. `IosAudioSession::Query()` (ios_audio_session.mm:82-93,
  inside the existing `@autoreleasepool`) fills it from `AVAudioSession.sharedInstance.currentRoute.outputs`: `portCount` (capped at
  4), per port the type integer of WP-02's table chosen with `[port.portType isEqualToString:AVAudioSessionPort...]` (1
  BuiltInReceiver, 2 BuiltInSpeaker, 3 Headphones, 4 LineOut, 5 HDMI, 6 AirPlay, 7 BluetoothA2DP, 8 BluetoothHFP, 9 BluetoothLE,
  10 USBAudio, 11 CarAudio, 12 AVB, 13 DisplayPort, 14 FireWire, 15 PCI, 16 Thunderbolt, 17 Virtual; constants newer than the
  deployment target under `if (@available(iOS 17.0, *))`; unknown string -> 0), `port.channels[i].channelLabel` into `labels`
  (at most `kMaxLayoutLabels`), and `outputs.firstObject.portName.UTF8String` into `name` (bounded copy). ARC, no exceptions
  (platform/CMakeLists.txt:88-96). Availability versions are **unverified** (no SDK here).
- `RefreshRoute()` (shared with macOS, iOS branch): `PublishDeviceInfo(MapIosRoute(info.route))`.
- Route change: in the `kIosRouteChanged` branch (coreaudio_output_device.cpp:416-433) compute
  `const bool lostRoute = RouteChangeEvent(reason, false) == SND_DEVICE_EVENT_LOST;` (reason 7, no suitable route),
  `const bool endpoint = RefreshRoute(!lostRoute); const bool differs = endpoint || <the existing format comparison>;` so that
  `RouteChangeEvent(reason, differs)` (pure, stream_policy.cpp:132-144) is unchanged, a port change with an unchanged format now
  yields CHANGED, and a LOST route keeps the last published device (no publish of an empty route in front of LOST).

## Steps

1. Windows: guids, glue file, CMake line, `OpenStream`, notification client, `RefreshEndpoint`. Build `[mingw]` after each step.
2. macOS: `MacQueryEndpoint`, `RefreshRoute` signature (update the declaration and every call site), watch bits, `ProcessEvents`.
3. iOS: `Query()`, route branch.
4. Self-review every Apple edit against the surrounding code (types, scopes, `noexcept`, lock `control_` held); you have no compiler.
5. `praesidium.json`, Praesidium run.

## Implementer tests

No new test file: the mapping is covered by WP-02's `platform_device_kind_test`. You must show that nothing portable regressed
and that the Windows sources compile:
```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure -R '^platform'
cmake -S . -B build-mingw -G Ninja -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DCMAKE_FIND_ROOT_PATH=/usr/x86_64-w64-mingw32 \
  -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
  -DSND_BUILD_TESTS=OFF -DSND_WERROR=OFF -DSND_CODEC_OPUS=OFF
cmake --build build-mingw --target sonus_platform 2>&1 | tee mingw.log
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
Optional but useful: a second MinGW configure with `-DSND_WERROR=ON` to see GNU warnings in the new files (advisory: MinGW is not a
declared toolchain).

## Definition of done

- Linux build and `^platform` tests green (the Apple / Windows files are not compiled there: no regression possible, but the shared
  headers are).
- `sonus_platform` builds with MinGW-w64; every warning in files you touched is fixed or listed.
- Praesidium: units for `platform/src/windows/wasapi_endpoint_info.cpp`, `wasapi_output_device.cpp`,
  `wasapi_notification_client.cpp` with `"platforms": ["windows"]`; `platform/src/apple/macos_devices.cpp`, `macos_device_watch.cpp`
  with `["macos"]`; `coreaudio_output_device.cpp` with `["macos", "ios"]`; no unit for the `.mm` file. On this Linux host these units
  land in `coverage.nativeNotAnalyzed`: report that list verbatim.
- A hardware checklist is delivered in the report (below), every line marked "未確認".

## Report back

1. Build results (Linux, MinGW log summary), Praesidium line + `nativeNotAnalyzed`.
2. "Not built": every Apple file; "not run": every Windows path.
3. Hardware checklist for the owner, to be filled with machine + result:
   - Windows: laptop speakers (expects BUILTIN_SPEAKER; needs KSJACK internal / integrated), 3.5 mm headphones, USB headset, HDMI TV,
     S/PDIF, Bluetooth A2DP headphones and hands-free headset (is the enumerator name present?), Bluetooth speaker, a 5.1-configured
     endpoint (PhysicalSpeakers), "Configure speakers" while running (property notification -> CHANGED), render-thread time of the
     property re-read (`Stats().infoRefreshMaxNs` against the period) and glitches while a property flaps, the HDMI /
     DisplayPort JackSubType GUIDs, a re-open that fails (LOST must keep the old kind).
   - macOS: Intel Mac with a headphone jack data source, Apple-silicon built-in speakers / headphones, AirPods, HDMI display, USB DAC,
     AirPlay, Audio MIDI Setup speaker configuration; all FourCCs and labels against the SDK.
   - iOS: speaker, receiver, wired headphones, A2DP, HFP, AirPlay, CarPlay, USB, HDMI adapter; route-change reasons with a port
     change and an unchanged format; multiple outputs.
4. MSVC / clang-cl `/W4 /WX` status: "not compiled here".

## Attack surface for the independent tester

- Code review against the Windows SDK / macOS / iOS SDK headers: every property key, IID, selector, scope and `vt`; every COM
  interface released on every path; `PropVariantClear` / `CoTaskMemFree` / `CFRelease` balance.
- Notification thread discipline: `OnPropertyValueChanged` must not lock, allocate or call COM; the hash loop is bounded.
- Ordering: no path posts CHANGED before the matching `PublishDeviceInfo`; no path publishes before the open succeeded (walk every
  failure exit of `OpenStream`); no CHANGED storm when a property flaps (publish returns false for identical info).
- Render-thread discipline: the property re-read happens only in `MaybeRefreshEndpoint`, only after `RenderAvailable()` (or with
  no stream running), never more than once per 250 ms; a pending flag is never lost by the rate limit.
- `RefreshRoute` call sites: all updated, `control_` held, the iOS `differs` logic keeps `stream_policy_test.cpp` semantics.
- Buffer bounds: 512-byte layout buffers, 256-byte names, `kMaxLayoutLabels`, 4 ports.
- With MinGW `-Werror`: sign / narrowing conversions in the new Windows code.
