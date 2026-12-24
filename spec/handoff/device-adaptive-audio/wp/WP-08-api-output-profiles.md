# WP-08 — api: output-profile API, device -> core hook, binaural info, bridge downmix

Read `FINAL.md` first (§1.1 / §1.3 declarations and semantics, F14, F17, §2 seams S4 / S5 / S8, §3 checklist). Entry: WP-05
(device info, `api/compose/device_profile_hook.cpp`, `ServiceDevice`) and WP-07 (`core::System::SetOutputDevice`,
`SetOutputProfileMode`, `SelectOutputProfile`, `SetOutputLatencyOffset`, `GetOutputProfileState`; WP-06's `GetBinauralInfo`).
May run in parallel with WP-09 (no shared file except the `praesidium.json` ledger). Line numbers were read at 979a121: re-check.

## Goal

Make the automatic adjustment reachable from the game (spec 3.3 "上書き": stop automatic, choose by hand; spec 4: "機器を差し替えると、
対応するプロファイルに音切れなく切り替わる"): the four profile functions, `snd_get_binaural_info`, the hook that feeds the detected
device into core's recorded command stream, and the downmix of the device bridge so that a surround render never silently loses
its centre / surround channels on a narrower device. End-to-end proof with the mock device: device changes -> notification ->
profile switch.

## Owned files

Replaced (WP-01 stubs -> real code): `api/compose/c_api_profile.cpp`, `api/compose/c_api_binaural.cpp`.
Taken over from WP-05: `api/compose/device_profile_hook.cpp` (fill the body).
Modified (after WP-05): `api/compose/compose.cpp` (`MapChannels` :112-130 and its call :151; one retry call in `ServiceDevice`),
`api/compose/system.hpp` (downmix cache, pending device input), `api/test/CMakeLists.txt` (`_snd_api_tests`),
`api/test/api_create_test.cpp` (remove the remaining stub test), `praesidium.json` (your units).
New: `api/test/api_output_profile_test.cpp`, `api/test/api_downmix_test.cpp`.
Must NOT touch: `api/compose/c_api.cpp`, `c_api_device.cpp`, `device_info.{hpp,cpp}` (WP-05's), `config_check.*`, `core/`, `dsp/`,
`livelink/`, frozen headers, `api/test/api_device_test.cpp` (its pins must hold unchanged).

## Design

### 1. Profile functions (`c_api_profile.cpp`)

File-local copy of the three-line entry check of c_api.cpp:30-36 (`RuleOf(type)->api(payload, s.limits)` when the rule is
replayable); the ApplySnapshot rule today only requires a finite weight, WP-10 tightens it per variant.
- `snd_set_output_profile_mode(sys, mode)`: `sys == NULL || mode > SND_OUTPUT_PROFILE_OFF` -> INVALID_ARGUMENT; entry check with
  `cmd::ApplySnapshot{0, 0.0f, 0.0f, cmd::OutputModeReserved(mode, 0u, 0u)}`; `return sys->core->SetOutputProfileMode(mode);`
- `snd_select_output_profile(sys, kind, profile)`: NULL or `kind > SND_DEVICE_KIND_VIRTUAL` -> INVALID_ARGUMENT; entry check with
  the select payload (flags `kOutputModeFlagSelect`, plus `kOutputModeFlagFreeze` when both arguments are 0);
  `core->SelectOutputProfile(kind, profile)`.
- `snd_set_output_latency_offset(sys, seconds)`: NULL, non-finite or `fabs(seconds) > 1.0` -> INVALID_ARGUMENT; entry check
  with `cmd::LatencyOffsetCommand(seconds)` (the double travels in two words; its `weight` word is always finite for a value in
  range, so the existing "finite weight" rule passes); `core->SetOutputLatencyOffset(seconds)`. The state returns exactly the
  double that was set.
- `snd_get_output_profile_state(sys, out)`: NULL or `out->struct_size < 96` -> INVALID_ARGUMENT; `snd_output_profile_state full{};
  core->GetOutputProfileState(&full);` copy `min(out->struct_size, sizeof)` bytes; restore the caller's `struct_size` (F14).
Thread rules are core's: the three setters record a command (`SND_ERR_THREAD_NOT_REGISTERED` from an unregistered thread,
`SND_ERR_COMMAND_BUFFER_FULL` when the arena is full); the getter is any-thread.

### 2. `snd_get_binaural_info` (`c_api_binaural.cpp`)

NULL or `out->struct_size < 40` -> INVALID_ARGUMENT; build a full `snd_binaural_info` from `core->GetBinauralInfo()`
(`capacity`, `render_channels`, `path`, `requested`, `mode_weight`, `voice_limit`, `voices_binaural`, `voices_full`, `quality`);
caller-size copy as above.

### 3. Device -> core hook (`device_profile_hook.cpp`, seam S4)

```cpp
void OnDeviceInfoChanged(snd_system& sys, const snd_output_device_info& info, bool /*initial*/) noexcept {
  sys.deviceInput = core::profile::DeviceInput{info.kind, info.transport, info.speaker_layout, info.channels};
  sys.deviceInputPending = sys.core->SetOutputDevice(sys.deviceInput) != SND_OK;
}
void RetryDeviceInput(snd_system& sys) noexcept {   // called at the top of ServiceDevice's refresh step
  if (sys.deviceInputPending) sys.deviceInputPending = sys.core->SetOutputDevice(sys.deviceInput) != SND_OK;
}
```
Owner thread only (the owner is core's producer 0, core/src/create.cpp:667-668). The `initial` call happens inside `snd_create`
after the driver started: the command is recorded then and published by the first `snd_update`. A full arena
(`SND_ERR_COMMAND_BUFFER_FULL`) is retried at the next update instead of being lost. The hook is called before the game's device
callback of the same update (WP-05's order), so a game that calls `snd_select_output_profile` from its callback records after it.
Add `core::profile::DeviceInput deviceInput{}; bool deviceInputPending = false;` to `snd_system` and the `RetryDeviceInput(sys);`
line in `ServiceDevice` right before the `infoDirty` check. A LOST device changes only the info flags; `info.kind` stays the last
known kind, so the profile does not move on a loss.

### 4. Bridge downmix (`compose.cpp` `MapChannels`; an opt-out addition to D-95, FINAL F17)

Today (compose.cpp:108-130): common channels are copied, a mono device gets the mean of L and R, a mono core feeds device channels
1 and 2, extra device channels are silent, extra core channels are **dropped** (D-95, a frozen decision). New rule, only when
**`sys.config.output_downmix != 0`** (WP-01's config field: 1 by default for a 1.3 `snd_config`, forced to 0 for every shorter
layout, so a game built against an older header keeps the drop bit for bit) and `inCh > outCh && inCh >= 4`
when both counts are known layouts (`dsp::LayoutForChannels`, dsp/include/snd/dsp/pan.hpp:36): apply
`dsp::ComputeDownmixMatrix(from, to, &m)` (ITU-R BS.775 style; pan.hpp:70-82; the same call core uses between buses,
core/src/bus_graph.cpp:36-39). Everything else stays bit-for-bit: equal counts (fast path, compose.cpp:143-144), stereo -> mono
mean, mono core, wider device (extra channels silent; pinned by api_device_test.cpp:56-63), unknown counts (3, 5, 7: copy / drop).
The matrix is computed once per `(inCh, outCh)` pair into `snd_system` (`dsp::PanMatrix bridgeMatrix; std::uint32_t bridgeIn = 0,
bridgeOut = 0;` — touched by the audio thread only, pure arithmetic, no allocation) and applied per frame
(`dst[o] = Σ_i src[i]·m.gain[i][o]`). With the binaural virtualiser active (WP-06) channels 2.. of the render are silent and L/R
carry the fold, so the downmix passes it through unchanged.
With Sonus's own OS backends the bridge rarely runs (compose requests `coreChannels` and the OS converts, compose.cpp:356); it
matters for game-supplied devices and ALSA negotiation.

## Steps

1. Hook + `system.hpp` fields + `ServiceDevice` line. 2. `c_api_profile.cpp`, `c_api_binaural.cpp`. 3. `MapChannels`.
4. Tests. 5. Remove WP-01's stub test remnants. 6. Praesidium units.

## Implementer tests

`api/test/api_output_profile_test.cpp` (`apitest::Rig` with the mock `NullOutputDevice`; config from `snd_config_init`, so mode AUTO;
LOD off):
1. **Device change -> notification -> profile switch** (the spec's acceptance test, built-in profiles): report headphones
   (`snd_report_output_device`, kind HEADPHONES, mask 0x3) -> after the next `Step`: device callback fired; within the following
   blocks `snd_get_output_profile_state` shows `device_kind == HEADPHONES`, source BUILTIN, `spatial_effective == BINAURAL`,
   `change_count` +1, flag TRANSITIONING then cleared; `snd_get_binaural_info`: `requested == 1`, `mode_weight` rises to 1; a 3D
   voice on the right now has R leading L. Report BUILTIN_SPEAKER -> stage COMPACT_SPEAKER, spatial PAN; captured output across
   both switches has no sample step above the static-scene bound (no click).
2. No callbacks installed at all -> the profile still switches (the hook does not depend on `snd_callbacks`).
3. `snd_set_output_profile_mode(OFF)` -> neutral state, source NONE; back to AUTO -> the device's profile again.
4. `snd_select_output_profile(HEADPHONES, 0)` while the device is UNKNOWN -> mode MANUAL, binaural; `(0, 0)` freezes the active
   profile across a later device report; `(0, <unknown id>)` -> flag MANUAL_NOT_FOUND and the automatic choice.
5. `snd_set_output_latency_offset(0.1)` -> `latency_offset_seconds == 0.1` (exact `==`: the command carries the double, not a
   float), `timing_latency_seconds == device_latency_seconds + latency_offset_seconds` (exact, same struct), and a beat /
   marker callback's `audible_delay_seconds` moved by 0.1 within 1e-12; `snd_get_stats().output_latency_s` unchanged.
6. Mono device (`EmitEvent(CHANGED, channels 1)` + headphones report) -> PAN + `BINAURAL_FALLBACK`.
7. Errors: NULL sys; mode 3; kind 18; offset NaN / 1.5; state `struct_size` 0 / 92 -> INVALID_ARGUMENT; 104 with guard bytes ->
   OK, guard intact, `struct_size` unchanged; the same for `snd_get_binaural_info` (36 / 40 / 48); setters from an unregistered
   thread -> `SND_ERR_THREAD_NOT_REGISTERED`.
8. A config with an accepted shorter `struct_size` (`snd::compose::kConfigSizePre13`, and `kConfigSize12Host`) -> state mode
   OFF, `capacity == 0`, and a headphones report changes neither sound nor state except `device_kind`: the captured output is
   bit-identical to a run without any report. Same with `output_channels = 6` on the 2-channel mock: channels beyond the
   device's are dropped as before (centre-only signal -> silence), identical to the run without reports.
9. `max_binaural_voices = 0` with AUTO and headphones -> PAN + `BINAURAL_FALLBACK`, `path == NONE`.
10. **Surround is conditional — the recipe a game follows** (FINAL O14; the default render is 2 channels and the layout is only
    known after `snd_create`): default create, report mask 0x3F -> `snd_get_output_device_info`: `speaker_layout ==
    SURROUND_5`, `render_channels == 2`; profile state flag `SURROUND_FALLBACK`; a 3D voice behind the listener puts nothing
    beyond L / R. `snd_destroy`, then `snd_create` with `output_channels = 6` (6-channel mock), the same report -> flag
    `SURROUND_ACTIVE`, and the same voice now has more energy in channels 4 / 5 than in 0 / 1 (the test bank's buses keep
    `channels = 0` = the render layout, bank_format.hpp:271; a bus authored as stereo would stay stereo). Also: 6-channel create +
    headphones report: `path == VIRTUALISER`, binaural effective; `output_channels = 8` + mask 0x63F -> ACTIVE.
11. Arena-full retry: fill the owner's command arena (small `commands` config), report a device, verify the profile follows after
    later updates (`deviceInputPending` cleared).
12. **Built-in (PLATFORM) path to the profile**, with WP-05's `SetOutputDeviceFactoryForTesting` + `FakePlatformDevice`
    (`api/test/fake_platform_device.hpp`): the fake publishes HEADPHONES in `Open` -> after create and the first blocks the
    state is BUILTIN / BINAURAL without any report; `Publish(BUILTIN_SPEAKER)` + `Emit(Changed)` -> stage COMPACT_SPEAKER;
    `Emit(Lost)` -> the profile does not move; a new info published without CHANGED -> no switch until the event.

`api/test/api_downmix_test.cpp`: 6-channel core on a 2-channel mock device (default 1.3 config, `output_downmix == 1`): a
centre-only signal appears in L and R at 0.7071, a surround-left signal in L at 0.7071; 8 -> 2 and 8 -> 6 follow the matrix;
6 -> 1 follows the mono row; 2 -> 4 device unchanged (extra channels silent); 2 -> 1 still the mean; a channel-count change at
run time (`EmitEvent(CHANGED, channels …)`) switches the matrix without a discontinuity larger than the signal's own.
`output_downmix = 0` (1.3 config) and a pre-1.3 `struct_size`: the centre-only signal gives silence on the 2-channel device
and L / R pass unchanged — the D-95 pin (compare sample for sample with the old rule written out in the test).

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 -R '^(api_|indep_)' --output-on-failure
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread && cmake --build build-tsan && ctest --test-dir build-tsan -j4 -R '^api_' --output-on-failure
SND_RT_ABORT=1 ./build/api/test/api_output_profile_test
cmake --build build-mingw --target sonus        # FINAL §4 [mingw] configure line first
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- Whole suite green; `api_device_test` and `indep_device_test` unmodified.
- No public function returns `SND_ERR_NOT_IMPLEMENTED` any more (grep the three `c_api_*.cpp` files).
- Praesidium units: `c_api_profile.cpp`, `c_api_binaural.cpp`, `device_profile_hook.cpp` (entry exists from WP-05: the file
  changed, keep one entry), the two new tests; `compose.cpp` was registered by WP-05.

## Report back

Results per configuration; the captured "no click" measurement of test 1 (max step vs bound); the downmix gains observed; whether
any existing api test needed a change (expected: none besides the stub test); unverified: real devices, OS channel conversion.

## Attack surface for the independent tester

- The acceptance chain with rapid device flapping (20 reports per update for 200 updates): final state = last report; no click;
  no leak of pending inputs.
- The game changing the mode / selecting a profile inside the device callback; from a second registered thread while the owner updates.
- `struct_size` both directions for the two queries; queries from non-owner threads during switches (TSan).
- Shorter-layout config (every accepted size): prove nothing about the sound changes — captured output with and without device
  reports, for renders of 2, 6 and 8 channels on a 2-channel device (the wide cases pin the D-95 drop).
- Downmix: every (in, out) pair in {1, 2, 4, 6, 8}² with `output_downmix` 1 and 0; energy sanity (no gain above the ITU matrix);
  with 0, and for the untouched pairs with 1, sample equality with the D-95 rule re-implemented in the test.
- The surround recipe on a device that changes mid-game (stereo -> 5.1 report while running): flag FALLBACK, no crash, and the
  documented way out is re-create.
- Suspend / resume and device LOST while a transition runs.
