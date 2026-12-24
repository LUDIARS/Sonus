# WP-07 — core: output profiles (selection, recorded inputs, switching, latency policy, output stage)

Read `FINAL.md` first (F4-F7, F9-F12, F19, §1.1 profile types, §1.5 command variants / event, §2 seams S5-S9, S12, S13, §3 checklist).
Entry: WP-06 merged (`BinauralRequest`, `BinauralPathOf`, `core/src/output_chain.cpp`). Core only. Line numbers were read at
979a121: re-check.

## Goal

Spec 3.3 inside core: an **output profile** = (snapshot or none) + spatial mode + latency policy (+ offset) + output-stage preset
(+ amount) + transition time. Core selects the profile on the audio thread from recorded inputs only (device, mode / manual choice,
player latency offset, live override, registered banks), switches without a click, applies the latency policy to reported
timings, and runs a runtime-owned output stage (low cut + dynamics) for built-in speakers / TVs. Built-in profiles need no bank.
Bank-authored rows arrive through seam S7 (empty in this package; WP-09 fills it).

## Owned files

New: `core/include/snd/core/output_profile.hpp`, `core/src/output_profile_select.cpp` (pure), `core/src/output_profile.hpp`,
`core/src/output_profile.cpp` (runtime), `core/src/output_profile_bank.cpp` (**handed over to WP-09**),
`core/src/output_stage.hpp`, `core/src/output_stage.cpp`, `core/test/core_output_profile_select_test.cpp`,
`core/test/core_output_profile_test.cpp`, `core/test/core_output_stage_test.cpp`, `core/test/core_output_stage_load_test.cpp`.
Taken over from WP-06: `core/src/output_chain.cpp` (append one call).
Modified: `core/include/snd/core/core.hpp`, `core/src/core_impl.hpp`, `core/src/create.cpp`, `core/src/recorder.cpp` (four
recorders), `core/src/sys_apply.cpp` (two hooks + live override match), `core/src/sys_dsp.cpp` (one expression),
`core/src/update.cpp` (latency expression), `core/src/bank_registry.cpp` (three one-line hooks), `core/CMakeLists.txt`,
`core/test/CMakeLists.txt`, `praesidium.json`.
Must NOT touch: `core/src/binaural_host.*`, `sys_render.cpp`, `live_link.cpp` (WP-10), `api/`, `livelink/`, frozen headers,
`core/test/core_render_baseline_test.cpp` and its goldens (WP-06's; they must stay green through this package).

## Design

### 1. Pure model — `core/include/snd/core/output_profile.hpp` + `output_profile_select.cpp` (also used by the tool, WP-11)

```cpp
namespace snd::core::profile {
inline constexpr std::uint32_t kMaxRowsPerBank = 64;
struct DeviceInput { std::uint32_t kind = 0, transport = 0, layout = 0, channels = 0; };  // snd_device_kind / _transport / snd_speaker_layout / stream channels
struct Fields {                      // INHERIT (0) allowed in bank rows; resolved everywhere else
  Id snapshot = 0;
  std::uint32_t spatial = 0, latency = 0, stage = 0;   // SND_SPATIAL_MODE_* / SND_LATENCY_POLICY_* / SND_OUTPUT_STAGE_*
  float latencyOffsetSeconds = 0.0f, stageAmount = 1.0f, transitionSeconds = -1.0f;  // < 0: not authored
};
struct Candidate { Id id = 0; std::uint32_t kindMask = 0, transportMask = 0, layoutMask = 0, priority = 0;
                   std::uint64_t bankSerial = 0; std::uint32_t row = 0; Fields fields; };
struct Request { std::uint32_t mode = SND_OUTPUT_PROFILE_OFF; std::uint32_t manualKind = 0; Id manualProfile = 0;
                 bool live = false; DeviceInput liveDevice; Id liveProfile = 0; };
struct Caps { std::uint32_t renderChannels = 2, binauralPath = 0; };     // binauralPath: SND_BINAURAL_PATH_*
struct Resolved { std::uint32_t source = 0; Id profile = 0; DeviceInput used; Fields fields;
                  std::uint32_t spatialEffective = SND_SPATIAL_MODE_PAN, flags = 0; };
Fields BuiltinFor(const DeviceInput& d) noexcept;
bool Matches(const Candidate& c, const DeviceInput& d) noexcept;
bool Precedes(const Candidate& a, const Candidate& b) noexcept;
class Selector {                      // allocation-free; Offer in any order
 public:
  Selector(const Request& r, const DeviceInput& actual) noexcept;
  void Offer(const Candidate& c) noexcept;
  Resolved Finish(const Caps& caps) const noexcept;
};
Resolved Resolve(const Request&, const DeviceInput& actual, const Candidate* c, std::uint32_t n, const Caps&) noexcept;
}
```
**Built-in table** (`BuiltinFor`; no snapshot, latency DEVICE, offset 0, amount 1 in every row):

| Device | spatial | stage |
| --- | --- | --- |
| kind HEADPHONES, HEADSET, BLUETOOTH_HEADPHONES | BINAURAL | OFF |
| kind BUILTIN_SPEAKER | PAN | COMPACT_SPEAKER |
| kind HDMI and layout UNKNOWN / MONO / STEREO | PAN | TELEVISION |
| everything else (UNKNOWN, HDMI with a surround / other layout, SPEAKERS, SPDIF, LINE_OUT, BLUETOOTH, BLUETOOTH_HEADSET, BLUETOOTH_SPEAKER, EXTERNAL_DAC, …) | PAN | OFF |

Bluetooth gets no guessed offset: its built-in effect is the device latency, refreshed on every device change (WP-05).

**Selection rule** (the only place a profile is decided):
1. Device used `d`: live override active -> `liveDevice`; else mode MANUAL with `manualKind != 0` ->
   `{manualKind, 0, actual.layout, actual.channels}`; else `actual`.
2. Mode OFF and no live override: `source NONE`, fields = neutral (PAN, DEVICE, OFF, amount 1, no snapshot).
3. Wanted id = `liveProfile` (live) or `manualProfile` (MANUAL): if non-zero, the best candidate with that id in `Precedes` order
   (without `Matches`); none -> flag `MANUAL_NOT_FOUND` and continue with 4.
4. Among candidates with `Matches(c, d)`: `(kindMask >> d.kind) & 1` and (`transportMask == 0` or bit `d.transport`) and
   (`layoutMask == 0` or bit `d.layout`), the first in `Precedes` order.
5. `Precedes`: higher specificity `(transportMask != 0 ? 2 : 0) + (layoutMask != 0 ? 1 : 0)`; then higher `priority`; then larger
   `bankSerial` (the bank registered last wins, so a level / DLC bank can override a base bank); then smaller `row`. Total order.
6. Winner: `source BANK`, `profile = id`; every INHERIT field (and every enum value this runtime does not know) replaced by
   `BuiltinFor(d)`; `snapshot` never inherits; floats sanitised: non-finite -> default, `latencyOffsetSeconds` to [-1, 1],
   `stageAmount` to [0, 1], `transitionSeconds` < 0 = not authored, else <= 10. No winner: `source BUILTIN`, `BuiltinFor(d)`.
7. Effective spatial: BINAURAL requested and `caps.binauralPath != NONE` and `d.channels != 1` and `d.layout != MONO` -> BINAURAL;
   BINAURAL requested otherwise -> PAN + `BINAURAL_FALLBACK`.
8. Flags: `d.layout` ∈ {QUAD, SURROUND_5, SURROUND_7} -> `renderChannels` ∈ {4, 6, 8} ? `SURROUND_ACTIVE` : `SURROUND_FALLBACK`;
   live -> `LIVE_OVERRIDE`. Surround is never a mode: rear placement comes from the existing pan by bus layout.

### 2. Recorded inputs (public core interface, `core.hpp`; recorders in `recorder.cpp`, pattern `SetReverbZone` :973-995, `RecordVariant` :857)

```cpp
snd_result SetOutputDevice(const profile::DeviceInput& d) noexcept;      // kind / transport < 32, layout <= 6, channels clamped to 255
snd_result SetOutputProfileMode(std::uint32_t mode) noexcept;            // mode > OFF: INVALID_ARGUMENT
snd_result SelectOutputProfile(std::uint32_t kind, Id profile) noexcept;  // kind >= 32: INVALID_ARGUMENT; both 0 = freeze
snd_result SetOutputLatencyOffset(double seconds) noexcept;              // non-finite or |s| > 1: INVALID_ARGUMENT
snd_result GetOutputProfileState(snd_output_profile_state* out) const noexcept;  // any thread; writes a complete struct, struct_size = sizeof
// Seam S13 (audio thread, live tap, like LiveStats): what a recording needs to restore the profile at its start.
struct LiveOutputInputs { std::uint32_t configMode, maxBinauralVoices, binauralQuality; float transitionMs;   // create-time config
                          std::uint32_t modeWord; Id manualProfile; std::uint32_t device; double playerOffsetSeconds; };
void LiveOutputInputs(LiveOutputInputs* out) const noexcept;
```
`LiveOutputInputs`: the four `im.config` values as given at create; `modeWord = cmd::OutputModeReserved(request.mode,
request.manualKind, request.mode == MANUAL ? kOutputModeFlagSelect : 0)` (a freeze is already resolved into kind / profile),
`manualProfile`, `device = cmd::PackOutputDevice(prof.device…)`, the player offset. Live overrides are not part of it (the
recording has its own `Override` records).
Each recorder builds a `cmd::ApplySnapshot` variant (FINAL §1.5): device `{kind, 0, 0, OutputDeviceReserved(transport, layout,
channels)}`; mode `{0, 0, 0, OutputModeReserved(mode, 0, 0)}`; select `{profile, 0, 0, OutputModeReserved(MANUAL, kind,
kOutputModeFlagSelect | (kind == 0 && profile == 0 ? kOutputModeFlagFreeze : 0))}`; offset `cmd::LatencyOffsetCommand(seconds)`
— the **full double** in two words, because `ApplySnapshot.weight` is a `float` (commands.hpp:209-214) while the public function
and the state are `double`: 0.1 must come back as 0.1, not 0.100000001490116. Errors as the other recorders.

Applier, `core/src/sys_apply.cpp` ApplySnapshot case (:878-880), replacing `if (c.reserved > 1u) break;`:
```cpp
if (c.reserved > 1u) {                      // 1 = action transition (the whole field); anything else is a variant or unknown
  ApplyOutputProfileVariant(im, c);         // output_profile.cpp: variants 2..4, re-validates every field, drops the rest
  break;
}
```
`ApplyOutputProfileVariant` writes `prof.device` / `prof.request` / `prof.playerOffsetSeconds` and sets `prof.dirty`; out-of-range
fields drop the command with `PostWarning(im, SND_ERR_INVALID_ARGUMENT, 0u, c.snapshot)`. Variant 4: `x = cmd::LatencyOffsetOf(c)`;
`!std::isfinite(x) || x < -1.0 || x > 1.0` -> dropped. Variant 3 flags above 7 -> dropped; `kOutputModeFlagSnap` sets
`prof.snapOnce` (consumed by the next switch, §4; only a replay's start state writes it). Freeze: `manualProfile =
active.profile` when the active source is BANK, else `manualKind = active.used.kind`.
At the very end of `ApplyCommands` (function starts at sys_apply.cpp:1268): `UpdateOutputProfile(im);` (it also runs while
suspended; it renders nothing).
Live override (seam S12), `LiveOverride` case (sys_apply.cpp:1012-1038): for `kind == LiveOverrideKind::OutputDevice` match the
entry by kind only (one device override; ignore `id` in the search). Nothing else is hooked there: `UpdateOutputProfile` scans
`ap.overrides` (at most `maxLiveOverrides` entries) every block for the used OutputDevice entry, compares `(used, id, value)` with a
cached signature and sets `dirty` when it changed — this also covers `LiveClearOverrides` and `System::LiveRemoveOverride`.
`value` unpacks as `PackOutputDevice` (kind, transport << 8, layout << 16, channels << 24); `id` = profile id.

**Determinism.** Every input that changes audio is a recorded command, a registered bank or one of four create-time config
values (`output_profile_mode`, `max_binaural_voices`, `binaural_quality`, `output_profile_transition_ms`); selection is a pure
function run in command order on the audio thread; ties are total. A recording holds no config and may start mid-run, so
those values and the inputs at its start travel in the live link record `Output`, written from `LiveOutputInputs` and replayed
by WP-10 (FINAL F5, S13); your part is the accessor and `kOutputModeFlagSnap`. The device latency (an unrecorded atomic) only
changes reported timings, as today.

### 3. Runtime state (`struct OutputProfilePriv prof;` in `Impl`; core_impl.hpp) and `UpdateOutputProfile`

`request`, `device`, `playerOffsetSeconds`, `dirty` (set at create, by the variants, by bank register / unregister, by WP-10's live
refresh), `active` (`Resolved`), `changeCount`, `snapWeight` (`TimedRamp[cfg.snapCap]`, allocated at create), `transitionEnd`
(clock), `liveSignature`, `snapOnce`, `status` (seqlock `{std::atomic<std::uint32_t> seq; snd_output_profile_state s;}` written
by the audio thread with `base::AtomicCopyIn`, read with retry) — the ONE place the latency policy and offset are published
(§6; no separate atomics, a pair of them could be read torn) —, the owner-only cache `ownerPolicy` / `ownerOffset` (§6),
`bankSerialNext`. `BankRecord` (core_impl.hpp:195) gains `std::uint64_t registerSerial`.
`request.mode` starts as `im.config.output_profile_mode` (`core::System::Create` returns INVALID_ARGUMENT for a mode > OFF or a
transition outside [0, 10000] / non-finite). The status is published once at create (device unknown), so the query works before
the first block.

`UpdateOutputProfile`: refresh the live signature; if `dirty`: build the `Request` (+ live), run a `Selector` over
`ForEachOutputProfileRow(im, …)` (seam S7; `output_profile_bank.cpp` in this package: a function that visits nothing, with the
comment "WP-09 reads OPRF here"), `Finish({cfg.outChannels, BinauralPathOf(im)})`, clear `dirty`, and if the result differs from
`active` field-wise -> switch (4); if only the player offset changed (variant 4, same selection) -> republish the status with
the new `latency_offset_seconds` (no switch, no event, `changeCount` unchanged). Independently: when `clock >= transitionEnd`
and `TRANSITIONING` is set, clear it and republish. Cost when idle: the override scan only.

`bank_registry.cpp` hooks: at registration set `rec.registerSerial = im.prof.bankSerialNext++` and `im.prof.dirty = 1`; at
unregistration `dirty = 1`; where a snapshot slot is freed (bank_registry.cpp:644-651) reset `im.prof.snapWeight[slot] = TimedRamp{}`.

### 4. Switching (no click)

1. `T` seconds: `fields.transitionSeconds` if >= 0; else the new snapshot's `snapDefs[slot].actionFadeFrames / rate` if it is
   registered and > 0 (set by `snd_set_snapshot_action_transition`, sys_apply.cpp:887-889); else
   `config.output_profile_transition_ms / 1000`. Clamp to `[cfg.shortFadeFrames / rate, 10]`. `F = round(T · rate)`.
   If `prof.snapOnce` is set: `T = cfg.shortFadeFrames / rate` regardless, and clear it (a replay restoring a start state).
2. Snapshot layer (private to profiles, so the game's own `snd_apply_snapshot` on the same snapshot is not overwritten): old slot
   `snapWeight[old] = TimedRamp{RampValue(now), 0, clock, F}`; new slot `TimedRamp{RampValue(now), 1, clock, F}`; same snapshot: no
   ramp. New snapshot not registered: flag `SNAPSHOT_MISSING`, one `PostWarning(im, SND_ERR_NOT_FOUND, 0u, snapshot)` per selection
   change (a later bank registration sets `dirty` and ramps it in).
   Evaluation, sys_dsp.cpp:526 (`const float w = RampValue(request, endClock);`) becomes
   `const float pw = RampValue(im.prof.snapWeight[s], endClock); const float w = pw == 0.0f ? RampValue(request, endClock) :
   std::min(1.0f, RampValue(request, endClock) + pw);` — bit-identical when no profile snapshot is active. Bus gains and effect
   parameters then move through the existing per-block ramps.
3. Output stage: `OutputStageSetTarget(im, stage, amount, F)` (5).
4. Spatial: `BinauralRequest(im, spatialEffective == SND_SPATIAL_MODE_BINAURAL, F)`.
5. Latency (6): the new policy and offset go into the status written in step 6 (one seqlock write).
6. `++changeCount`, flags | `TRANSITIONING`, `transitionEnd = clock + F`, publish the status, post
   `notify::EventType::OutputProfile` (fields per FINAL §1.5) through the event ring like the other core events.
A switch during a transition starts every ramp from its current value. Known limit (document it): unloading the only bank that
defines an active profile snapshot removes the snapshot row at once, exactly as for a game-applied snapshot today.

### 5. Output stage — `output_stage.{hpp,cpp}` (runtime-owned; D-230)

- Where: append `OutputStageProcess(im);` after `BinauralOutputStage(im);` in `RunOutputChain` (`output_chain.cpp`), i.e. on
  `rd.outBuf` after all buses and before `AnalysisMixOutput`. Not reached while suspended.
- State allocated in `System::Create` (`MemTag::DspPool`, 64-aligned, bookkeeping as create.cpp:155-159): one standard `ParamEq` and
  one `Compressor` instance through `dsp::EffectStateBytes` / `dsp::EffectInit` (dsp/include/snd/dsp/effects.hpp:206-211) with
  `desc.channels = cfg.outChannels`, `desc.max_frames = cfg.blockFrames`, rate `cfg.sampleRate`; a wet buffer of
  `outChannels × blockFrames` floats; a parameter block per effect. Allocation failure fails `Create`.
  This memory (and `snapWeight`) is allocated for **every** system, also mode OFF and a game built against an older header: a
  mode change at run time or the tool's device preview can switch the stage on anywhere. It is a (small) change for existing
  games that the compatibility text states openly (FINAL §1.6): `Note` the bytes and the allocator calls your additions make at
  48 kHz / 256 frames for 2 and 8 channels (counting allocator) and report them for D-230. Do not hide it behind a condition.
- Presets (initial values, to be tuned by listening on real devices; parameter indices from effects.hpp:79-97):

  | Preset | ParamEq (band b uses params 4b..4b+3: Type, FreqHz, Q, GainDb; bands 2-3 Type 0 = off) | Compressor (0 ThresholdDb, 1 Ratio, 2 AttackMs, 3 ReleaseMs, 4 KneeDb, 5 MakeupDb; 7 UseSidechain = 0) |
  | --- | --- | --- |
  | COMPACT_SPEAKER | band 0: Type 5 (high-pass) 150 Hz Q 0.707; band 1: Type 2 (low shelf) 300 Hz Q 0.707 −3 dB | −24, 3, 5, 150, 6, +4 |
  | TELEVISION | band 0: Type 5 60 Hz Q 0.707; band 1: Type 2 200 Hz Q 0.707 −2 dB | −20, 2, 10, 200, 6, +2 |

  No limiter (the standard limiter's look-ahead adds latency). Zero added latency.
- Ramping: `amount` is a `TimedRamp` 0..1; per sample `out = dry + a·(wet − dry)` with `a` linear over the block. Preset change
  while `a > 0`: ramp to 0 over F/2, switch parameters + `dsp::EffectReset`, ramp to the new amount over F/2. Activation from 0:
  `EffectReset`, then ramp up.
- Off: `a == 0` with target 0 -> return before touching any buffer: bit-identical output and zero cost. Never bypassed by LOD.

### 6. Latency policy (reported values only; D-231)

Effective offset: DEVICE -> player; DEVICE_PLUS_OFFSET and OFFSET_ONLY -> profile + player (double arithmetic). Mode OFF and
all built-ins: DEVICE. Policy and offset are published only inside the status seqlock (`latency_policy`,
`latency_offset_seconds`), never as two separate atomics: read separately they can be torn across a switch.
- `core/src/update.cpp` (:190-199): once per `Update`, before `DrainEvents`, the owner reads the pair from the status with at
  most 16 retries (the writer is the audio thread and never blocks); on failure it keeps `ownerPolicy` / `ownerOffset` of the
  previous update. `snd_timing` then uses `(ownerPolicy != OFFSET_ONLY ? dev : 0.0) + ownerOffset`, `dev =
  im.outputLatency.load(relaxed)` read once at the same place: every event of one drain gets the same, consistent pair.
- Known limit (D-231, and a comment): an event rendered before a switch but drained after it gets the pair read at drain time.
  The device latency already behaves so today (update.cpp:198 reads the atomic while draining).
- `GetOutputProfileState`: `latency_policy` and `latency_offset_seconds` from one status copy, `device_latency_seconds` sampled
  from `im.outputLatency` at read time, `timing_latency_seconds` computed from exactly these three: consistent by construction.
No scheduling is shifted; `snd_stats.output_latency_s` keeps its meaning (device + render ahead). No accuracy is claimed for
what a Bluetooth device reports.

## Steps

0. Praesidium first (FINAL §3, F19): register the pre-existing files you will edit that have no unit yet — `core/src/recorder.cpp`
(1014 lines), `sys_apply.cpp` (1309), `update.cpp`, `bank_registry.cpp` (808) — and make them pass before any feature edit
(split long functions on a timeout, e.g. the big command `switch` of `sys_apply.cpp` into per-group helpers; smallest fix on a
finding), in separate behaviour-preserving commits with the suite and `core_render_baseline_test` unchanged.
1. Pure model + `core_output_profile_select_test` (no core state needed). 2. `OutputProfilePriv`, create-time init, status seqlock,
`GetOutputProfileState`. 3. Recorders + applier hook + `UpdateOutputProfile` + the empty S7 file. 4. Switching: snapshot layer
(sys_dsp.cpp expression), `BinauralRequest`, latency in the status + update.cpp, event. 5. Output stage + `output_chain.cpp`.
6. `bank_registry.cpp` hooks, live override matching. 7. Tests; full suite; Praesidium units. Commit after each step.

## Implementer tests

`core_output_profile_select_test` (pure): the built-in row for all 18 kinds × layouts; INHERIT resolution; unknown enum values ->
INHERIT; float sanitising; specificity / priority / bankSerial / row ordering (each tie level); manual kind (transport becomes 0),
manual id found / not found; OFF; live override precedence over OFF and MANUAL; binaural effective / fallback for path NONE,
channels 1, layout MONO; surround flags for render 2 / 4 / 6 / 8; `Resolve` (array) equals `Selector` with shuffled offers.

`core_output_profile_test` (harness; `TestBank` with a snapshot for the snapshot-layer tests, injected candidates via a test-only
setter or by taking seam S7 over in the test build — say which you chose):
`HeadphonesRequestBinaural` (after `SetOutputDevice({HEADPHONES, ANALOG, STEREO, 2})` the state says BINAURAL and
`GetBinauralInfo().requested == 1`), `MonoDeviceFallsBack`, `BuiltinSpeakerEnablesStage`, `ModeOffIsNeutral`,
`ManualKindAndFreeze`, `StateBeforeFirstBlock`, `GameAndProfileWeightsAdd`, `SnapshotMissingWarnsOnce`, `TransitionTimeOrder`
(authored, action transition, config, clamp; with `kOutputModeFlagSnap` the next switch takes `shortFadeFrames` and the one
after it the normal time), `SwitchDuringTransitionIsContinuous`, `LatencyPolicyAffectsTiming` (a beat's
`audible_delay_seconds` moves by the offset; `output_latency_s` does not), `LatencyOffsetIsExact` (`SetOutputLatencyOffset(0.1)`
-> state `latency_offset_seconds == 0.1` exactly, also -0.1, 1e-9, 1.0; an offset-only change republishes the state without a
switch, an event or a `change_count` step), `StateLatencyFieldsAreConsistent` (4 reader threads while the policy switches
every block between DEVICE and OFFSET_ONLY with different offsets: in every struct read `timing_latency_seconds ==
(policy != OFFSET_ONLY ? device_latency_seconds : 0) + latency_offset_seconds` exactly, and every beat's delay equals one of the
two legal values, never a mixture), `LiveOutputInputsReflectsRequests` (config values; mode / manual kind / manual id / freeze
resolved; device; offset), `LiveOverrideWinsAndClears` (via
`System::RecordLive(cmd::CommandType::LiveOverride, …)`, core.hpp:307; `LiveClearOverrides` restores), `OutputProfileEventPosted`,
`InvalidVariantIsDropped`, `UnregisteredThreadIsRefused`, `DeterministicAcrossRuns` (same command sequence twice: identical output
and states), `ConfigValidation`.

`core_output_stage_test`: `OffIsBitIdentical` (the pre-change render is WP-06's `core_render_baseline_test`: its goldens,
captured before any core edit, must still pass after this package — the proof for the `sys_dsp.cpp` expression and the stage
hook. In addition, same build: AUTO with an unknown device vs OFF, and COMPACT_SPEAKER ramped in and out again, give identical
floats once the amount is 0), `CompactSpeakerCutsLowsAndCompresses` (50 Hz sine attenuated >= 12 dB; crest factor of a burst
reduced), `TelevisionIsMilder`, `RampHasNoStep`, `PresetSwitchGoesThroughZero`, `SurroundChannels` (6-channel render processes
all channels), `MetersSeeTheStage`, `AllocationNote` (bytes and allocator calls added at create, 2 and 8 channels), `CostNote`
(`renderNs` with / without the stage; no assertion). All under the RT hooks.

`core/test/core_output_stage_load_test.cpp` (`CoreOutputStageLoad.Real128VoicesWithStageWithinBudget`; registration, guards and
`TIMEOUT 300` of `core/test/core_load_test.cpp:84-131`): 128 real voices, stereo render, device BUILTIN_SPEAKER so the
COMPACT_SPEAKER stage runs at amount 1 (never bypassed by LOD): `cpuAvgUs < 0.30 · blockUs` under NDEBUG without sanitizers;
`Note` average / p99 / max and the incremental µs of the stage for D-230.

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 --output-on-failure
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread && cmake --build build-tsan && ctest --test-dir build-tsan -j4 -R '^core_' --output-on-failure
cmake -S . -B build-tool -G Ninja -DSND_BUILD_TOOL_CORE=ON && cmake --build build-tool && ctest --test-dir build-tool -j4 --output-on-failure
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-rel && ctest --test-dir build-rel -R 'core_output_stage_load_test|core_binaural_load_test|core_load_test' -V
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- Whole suite green, including WP-06's `core_binaural_test` (its test pin keeps profile requests away) and every livelink / tool-core
  test (the ApplySnapshot applier and the override matching changed); the Release load tests pass.
- No existing golden or expectation changed (mode AUTO with an unknown device is neutral; the stage is off);
  `core_render_baseline_test` green with WP-06's tolerances, unedited.
- Praesidium `passed`: the five new sources, four tests, and the four pre-existing files of step 0 (`core/include` is visible
  through them). A first-time failure is fixed in step 0, not listed.

## Report back

The final built-in table, the measured stage cost (average / p99 / max, µs of the stage), the bytes and allocator calls added
at create, the transition bounds, which hook lines were added where, what Praesidium found in the first-time files and the
commits that fixed it, and what is unverified (preset sound quality; Bluetooth latency accuracy).

## Attack surface for the independent tester

- Device flapping: 1000 `SetOutputDevice` commands between two blocks -> one selection on the last input, one event.
- Switch storms during transitions; reversal at every block; continuity of bus gains and of the stage amount.
- Game applying / releasing the same snapshot as the profile; weights never exceed 1; bank unload during a transition.
- Manual select then AUTO; freeze with nothing active; manual id that appears later (bank load).
- Recorded variants with hostile fields (kind 255, layout 200, mode 7, flags 8) through `RecordLive` / raw arenas: dropped with a
  warning, no state change. Variant 4 with hostile words: a NaN / Inf / 1.5 / -2 double assembled from `snapshot` + `weight`
  bits, a `weight` whose float value is NaN — dropped; every double in [-1, 1] round-trips exactly.
- Latency: no reader ever sees a policy with the other profile's offset (TSan + the consistency equation above).
- Stage: never louder than input + makeup at low level; no allocation; NaN input does not latch; `OffIsBitIdentical` over long scenes.
- Seqlock: state query from 4 threads under TSan while switching every block.
- MSVC-readiness of the bit packing (explicit casts).
