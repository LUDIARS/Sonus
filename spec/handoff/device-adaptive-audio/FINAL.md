# FINAL design: device-adaptive audio for Sonus (task spec 3.1-3.4)

**Decision numbers renumbered (2026-12-24).** When main (dd91f2f) was merged into the work branch, this task's decisions D-220..D-224 in `spec/interface/CONTRACTS.md` collided with main's D-220 (Web Audio output) and D-221..D-224 (impact sounds), so they became D-240..D-244 (D-220 -> D-240 contract version 1.3, D-221 -> D-241 device kinds, D-222 -> D-242 speaker layout, D-223 -> D-243 device info, D-224 -> D-244 device callback; D-225..D-239 unchanged). The renumbering was done outside `spec/handoff/device-adaptive-audio/` (code, tests, design documents, the contract document). The documents in this directory are records of when they were written: every D-220..D-224 written before the merge (head 22890e4, 2026-12-24 06:21 UTC) keeps the old number. Read them with the mapping above.

Repo `/home/user/ludiars/sonus`, base 979a121 (= origin/main). Every implementer reads this file plus one `wp/WP-nn-*.md` brief.
Paths are repo-relative. `path:line` was read at 979a121; **re-check line numbers before editing**. "unverified" = not checked here.
Rules of the house: README.md, `spec/architecture/design.md` (Japanese), `spec/interface/CONTRACTS.md` (frozen contract, decisions D-xx).

## 0. Decisions at a glance

| # | Decision | Why (evidence) |
| --- | --- | --- |
| F1 | Frozen `snd_callbacks`, `snd_device_event`, `snd_output_device`, `snd_device_desc` stay byte-identical. The public surface is new types + new functions; every new struct crossing the API starts with `uint32_t struct_size`. | no size field (types.h:378-396, ext.h:242-247) |
| F2 | Built-in backends publish `platform::DeviceInfo` via `PlatformOutputDevice::PublishDeviceInfo / CurrentDeviceInfo`; hosts (game device, SILENT, MANUAL, Android) call `snd_report_output_device`. Unknown stays UNKNOWN. | `PostEvent` is protected (platform_output_device.hpp:130-134); no Android backend |
| F3 | Bluetooth is a kind family AND a transport. The profiles area's "connection" is renamed **transport**; its kind "TV" is `SND_DEVICE_KIND_HDMI`. | one vocabulary |
| F4 | Selection gets the classified `snd_speaker_layout` + device stream channels; bank rows match by `layoutMask`. | 5.0 has 5 speakers |
| F5 | Selection runs **in core on the audio thread** at the end of `ApplyCommands`, a pure function of the command stream, the registered banks and four create-time config values (mode, binaural capacity, quality, transition); compose only feeds the device. A recording carries those four values and the inputs at its start in the live link 1.2 record `Output` (S13), so a replay does not depend on the replaying host's defaults. | replay; the preview engine has no compose (tool/preview/src/runtime_host.cpp:55-94); the replay host builds its config from `snd_config_init` (tool/src/recording_report.cpp:296-310) |
| F6 | No new command type: `cmd::ApplySnapshot.reserved` variants 2 / 3 / 4. | sys_apply.cpp:880 drops `reserved > 1`; contract11_internal_test.cpp:22 |
| F7 | Spatial mode is derived state: selection calls core-internal `BinauralRequest`. The binaural area's recorded `SetSwitch` variant 3 is **dropped** (two writers of one state). Tests use `System::SetSpatialModeForTesting`. | seam conflict resolved |
| F8 | Binaural = parametric data-free dsp kernel hosted in core (direct-pan step for stereo renders; output virtualiser for 4/6/8-channel renders). No `IDspEffect`, no new `EffectKind`, no third-party code or data, no Lorica (owner decision O12). | effect IF: one channel count, no direction (ext.h:194-214) |
| F9 | Binaural is effective only if the path != NONE and the device is not mono (`channels != 1`, layout != MONO); else PAN + `BINAURAL_FALLBACK`. | ITD combs in a mono sum |
| F10 | Surround is a flag, not a mode: layout QUAD / SURROUND_5 / SURROUND_7 with render channels 4/6/8 -> `SURROUND_ACTIVE`, else `SURROUND_FALLBACK`. Extends orchestrator D4 ("6/8") to 4: `dsp::SpeakerLayout::Quad` exists (pan.hpp:27-31). | `cfg.outChannels` is fixed at create |
| F11 | Output chain in `MixBuses`: buses -> binaural virtualiser -> output stage -> `AnalysisMixOutput` -> interleave; one hook `RunOutputChain(im)` before bus_graph.cpp:226. | order conflict resolved; meters show what is heard |
| F12 | Built-ins have no snapshot: headphones-class kinds -> binaural; BUILTIN_SPEAKER -> COMPACT_SPEAKER stage; HDMI with layout UNKNOWN/MONO/STEREO -> TELEVISION stage; else neutral (also BLUETOOTH_HEADSET: hands-free is typically mono). | snapshots are bank rows |
| F13 | `snd_config` 1.3 list = 5 fields. Two more earlier layouts are accepted by their `sizeof`, copying only up to their last field: pre-1.3 (408 → 404 on LP64) and 1.2-host (384 → 380; closes the `struct_size` half of request B-3). Any accepted shorter layout gets mode OFF, `max_binaural_voices = 0` and `output_downmix = 0`, so its sound is bit-for-bit today's. | the first new field lands in the old tail padding (config_check.cpp:15-19); spec/handoff/parallel/HQ-integration.md:65 asks the 1.3 bump to add the pre-integration size |
| F14 | Caller-sized structs: `struct_size` below the 1.3 size -> `SND_ERR_INVALID_ARGUMENT`; the runtime writes `min(struct_size, sizeof)` bytes; `struct_size` stays as set. | physics/src/physics.cpp:2067-2077 |
| F15 | Contract 1.3 (WP-01), bank format 2.2 `OPRF` (WP-09), live link 1.2 (WP-10); decisions D-220..D-239. | CONTRACTS.md §2 |
| F16 | New C functions live in new files `api/compose/c_api_{device,profile,binaural}.cpp` (WP-01 stubs return `SND_ERR_NOT_IMPLEMENTED`); `c_api.cpp` is untouched. | Praesidium first registration |
| F17 | The compose bridge downmixes with `dsp::ComputeDownmixMatrix` when core is wider than the device (`inCh > outCh`, `inCh >= 4`) **and `snd_config.output_downmix != 0`** (default 1 for a 1.3 layout, 0 for every shorter one). With 0 the D-95 rule (extra core channels dropped) stays bit-for-bit. | compose.cpp:112-130 drops C / surrounds; D-95 is a frozen decision (CONTRACTS.md:248), so the change is opt-out and off for 1.2-built games |
| F18 | Thinning bounds **kernel calls**, not only members: slots with a thinning weight > 0 never exceed `kernelCap = min(realTotal, capacity + max(1, capacity/2))`; a promotion waits while the count is at the cap (as the fade reserve does for demotions). | sys_voices.cpp:141 |
| F19 | A pre-existing file that fails Praesidium when first registered is **fixed in the owning package** (split long functions, minimal fix of a diagnostic) in its own commit before the feature edit; "reported" is not done (§3). | task spec §5; native-limits.mjs:4 |
| F20 | The branch is submitted as **one** Revisor local PR (commits per package). Each version number is bumped, and gets its §7 row, in the package that changes its header (contract 1.3: WP-01, bank 2.2: WP-09, live link 1.2: WP-10). | CONTRACTS.md §2 step 3 |

## 1. Contract change 1.2 -> 1.3

Frozen files changed in **WP-01**: `contract/public/include/snd/{version.h,types.h,config.h,sonus.h,sonus.hpp}`,
`contract/internal/include/snd/internal/{commands.hpp,notify.hpp}`, `tests/mocks` (additive). In **WP-09**:
`contract/internal/include/snd/format/{bank_format.hpp,bank_check.hpp}`, `spec/interface/bank-format.md`. In **WP-10**:
`contract/internal/include/snd/format/livelink_protocol.hpp`, `spec/interface/livelink-protocol.md`.
Not frozen but in WP-01's commit: one `case` line in `tool/src/names.cpp` (§1.5).

### 1.1 `types.h` (append after `snd_callbacks`, types.h:396)

```c
typedef uint32_t snd_device_kind;  /* 0 = unknown: never guessed. One #define SND_DEVICE_KIND_<X> <n>u each: */
/* UNKNOWN 0, BUILTIN_SPEAKER 1, BUILTIN_EARPIECE 2, SPEAKERS 3 (external), HEADPHONES 4, HEADSET 5 (wired, with mic),
 * LINE_OUT 6, HDMI 7 (TV / monitor / receiver over HDMI or DisplayPort), SPDIF 8, BLUETOOTH 9 (form unknown),
 * BLUETOOTH_HEADPHONES 10, BLUETOOTH_HEADSET 11 (hands-free profile), BLUETOOTH_SPEAKER 12,
 * EXTERNAL_DAC 13 (external audio interface on USB / Thunderbolt / FireWire / PCI; like BLUETOOTH a connection class:
 * what is plugged into it - speakers, headphones, a headset - is NOT reported), NETWORK 14 (AirPlay, AVB, IP, remote
 * session), CAR_AUDIO 15, HEARING_AID 16, VIRTUAL 17 (aggregate / software). Kinds, transports, layouts stay < 32 (D-221). */

typedef uint32_t snd_device_transport;
/* one #define SND_DEVICE_TRANSPORT_<X> <n>u each: UNKNOWN 0, BUILTIN 1, ANALOG 2, USB 3, BLUETOOTH 4, BLUETOOTH_LE 5,
 * HDMI 6, DISPLAYPORT 7, SPDIF 8, THUNDERBOLT 9, FIREWIRE 10, PCI 11, NETWORK 12, VIRTUAL 13 */

/* Speaker positions = WAVEFORMATEXTENSIBLE dwChannelMask bits. */
/* one #define SND_SPEAKER_<X> <bit>u each: FRONT_LEFT 0x1, FRONT_RIGHT 0x2, FRONT_CENTER 0x4, LOW_FREQUENCY 0x8,
 * BACK_LEFT 0x10, BACK_RIGHT 0x20, FRONT_LEFT_OF_CENTER 0x40, FRONT_RIGHT_OF_CENTER 0x80, BACK_CENTER 0x100,
 * SIDE_LEFT 0x200, SIDE_RIGHT 0x400, TOP_CENTER 0x800, TOP_FRONT_LEFT 0x1000, TOP_FRONT_CENTER 0x2000,
 * TOP_FRONT_RIGHT 0x4000, TOP_BACK_LEFT 0x8000, TOP_BACK_CENTER 0x10000, TOP_BACK_RIGHT 0x20000;
 * SND_SPEAKER_MASK_DEFINED 0x3FFFFu, SND_SPEAKER_MASK_TOP 0x3F800u */

typedef uint32_t snd_speaker_layout;  /* bed of speaker_mask (without LFE / TOP bits), exact match */
/* SND_SPEAKER_LAYOUT_<X>: UNKNOWN 0u (mask 0), MONO 1u (0x004), STEREO 2u (0x003), QUAD 3u (0x033 | 0x603),
 * SURROUND_5 4u (0x037 | 0x607), SURROUND_7 5u (0x637), OTHER 6u (any other non-zero mask) */

typedef uint32_t snd_device_info_source;
/* SND_DEVICE_INFO_SOURCE_<X>: NONE 0u (nobody said: unknown, name ""), PLATFORM 1u (Sonus's OS backend), HOST 2u (report) */
/* flags SND_DEVICE_INFO_<X>: LOST 0x1u (other values = last known), NAME_TRUNCATED 0x2u, NAME_REPLACED 0x4u (invalid UTF-8 /
 * control / bidi replaced or removed), HEIGHT_SPEAKERS 0x8u (TOP_* bits, not rendered), MULTIPLE_OUTPUTS 0x10u,
 * LATENCY_REPORTED 0x20u (latency came from the host's report) */
#define SND_DEVICE_NAME_BYTES 128u

typedef struct snd_output_device_info {   /* 184 bytes; offsets 0..36 u32, 40 double, 48, 52, name 56 */
  uint32_t struct_size;
  snd_device_kind kind;
  snd_device_transport transport;
  snd_speaker_layout speaker_layout;
  uint32_t speaker_mask;          /* SND_SPEAKER_*; 0 = unknown */
  uint32_t speaker_count;         /* bits set in speaker_mask */
  uint32_t channels;              /* stream channels Sonus delivers (IOutputDevice::Channels) */
  uint32_t render_channels;       /* Config.output_channels as rendered (0 -> 2); fixed at create */
  uint32_t sample_rate;           /* IOutputDevice::SampleRate */
  uint32_t flags;                 /* SND_DEVICE_INFO_* */
  double output_latency_seconds;  /* estimate fed to core (8.1); >= 0 */
  uint32_t change_count;          /* changes since snd_create (0 = state at create) */
  snd_device_info_source source;
  char name[SND_DEVICE_NAME_BYTES]; /* UTF-8, NUL-terminated, zero-filled, "" = none */
} snd_output_device_info;
typedef void (SND_CALL *snd_device_changed_fn)(void* user, const snd_output_device_info* info);

typedef uint32_t snd_device_raw_source;
#define SND_DEVICE_RAW_NONE 0u
#define SND_DEVICE_RAW_ANDROID 1u /* raw_type = AudioDeviceInfo.getType(); raw_channel_mask = CHANNEL_OUT_* mask or 0 */

typedef struct snd_output_device_report { /* 168 bytes; double at 32, name at 40 */
  uint32_t struct_size;
  snd_device_kind kind;            /* 0 = not reported (raw may fill it) */
  snd_device_transport transport;  /* 0 = not reported */
  uint32_t speaker_mask;           /* SND_SPEAKER_* only; 0 = not reported */
  snd_device_raw_source raw_source;
  int32_t raw_type;
  uint32_t raw_channel_mask;
  uint32_t reserved;               /* 0 */
  double output_latency_seconds;   /* < 0 = not reported; else [0, 60) */
  char name[SND_DEVICE_NAME_BYTES];
} snd_output_device_report;
static inline void snd_output_device_report_init(snd_output_device_report* r); /* size, zeros, latency -1.0, name all 0 */

typedef uint32_t snd_output_profile_mode;
/* SND_OUTPUT_PROFILE_<X>: AUTO 0u (follow the device: bank profile, else built-in), MANUAL 1u (snd_select_output_profile),
 * OFF 2u (neutral: no snapshot, pan, no output stage, device latency) */
typedef uint32_t snd_spatial_mode;
/* SND_SPATIAL_MODE_<X>: INHERIT 0u (bank rows only: the built-in value), PAN 1u, BINAURAL 2u */
typedef uint32_t snd_latency_policy;
/* SND_LATENCY_POLICY_<X>: INHERIT 0u, DEVICE 1u (what the device reports), DEVICE_PLUS_OFFSET 2u, OFFSET_ONLY 3u */
typedef uint32_t snd_output_stage;
/* SND_OUTPUT_STAGE_<X>: INHERIT 0u, OFF 1u, COMPACT_SPEAKER 2u (low cut + stronger dynamics), TELEVISION 3u (mild) */
typedef uint32_t snd_output_profile_source;
/* SND_OUTPUT_PROFILE_SOURCE_<X>: NONE 0u (mode OFF), BUILTIN 1u, BANK 2u */
/* SND_OUTPUT_PROFILE_FLAG_<X>: SNAPSHOT_MISSING 0x1u, SURROUND_ACTIVE 0x2u, SURROUND_FALLBACK 0x4u, BINAURAL_FALLBACK 0x8u,
 * LIVE_OVERRIDE 0x10u, TRANSITIONING 0x20u, MANUAL_NOT_FOUND 0x40u */

typedef struct snd_output_profile_state { /* 96 bytes; u32/float at 0..68, doubles at 72, 80, 88 */
  uint32_t struct_size;
  snd_output_profile_mode mode;
  snd_output_profile_source source;
  snd_id profile;                     /* OPRF id when source == BANK, else 0 */
  snd_device_kind device_kind;        /* device the selection used (manual kind / live override included) */
  snd_device_transport device_transport;
  snd_speaker_layout device_layout;
  uint32_t device_channels;
  uint32_t render_channels;
  snd_id snapshot;                    /* 0 = none */
  snd_spatial_mode spatial_requested;
  snd_spatial_mode spatial_effective; /* PAN or BINAURAL */
  snd_latency_policy latency_policy;
  snd_output_stage stage;
  float stage_amount;                 /* 0..1 */
  float transition_seconds;           /* of the last switch */
  uint32_t flags;                     /* SND_OUTPUT_PROFILE_FLAG_* */
  uint32_t change_count;              /* selection changes since create */
  double device_latency_seconds;      /* sampled when the query runs (the device value is not part of the status write) */
  double latency_offset_seconds;      /* profile offset + player offset; same status write as latency_policy */
  double timing_latency_seconds;      /* (policy != OFFSET_ONLY ? device_latency_seconds : 0) + latency_offset_seconds */
} snd_output_profile_state;

typedef uint32_t snd_binaural_quality;
/* SND_BINAURAL_QUALITY_<X>: BASIC 0u (ITD + head shadow + rear shelf + near field), PINNA 1u (+ pinna reflections) */
/* SND_BINAURAL_PATH_<X>: NONE 0u (capacity 0 or mono render), VOICE 1u (stereo render: per voice),
 * VIRTUALISER 2u (4 / 6 / 8 channel render: speaker bed folded to L/R) */
typedef struct snd_binaural_info {   /* 40 bytes */
  uint32_t struct_size;
  uint32_t capacity;        /* max_binaural_voices after clamping; 0 = unavailable */
  uint32_t render_channels;
  uint32_t path;            /* SND_BINAURAL_PATH_* */
  uint32_t requested;       /* 1 = the active profile's effective spatial mode is binaural */
  float mode_weight;        /* 0..1 crossfade position at the last block */
  uint32_t voice_limit;     /* effective limit at the last block (capacity, LOD) */
  uint32_t voices_binaural; /* real voices with binaural weight > 0 (= kernels run); may exceed voice_limit while
                               voices cross-fade, never above capacity + max(1, capacity / 2) */
  uint32_t voices_full;     /* real voices with binaural weight 1 */
  snd_binaural_quality quality;
} snd_binaural_info;
```
`snd_output_device_report_init` must compile clean as C11 and C++17 under `-Wconversion -Wsign-conversion` and MSVC `/W4 /permissive-`
(loop counter `uint32_t`, `(uint32_t)sizeof`), like `snd_config_init` (config.h:286).

### 1.2 `config.h` (new list after `SND_CONFIG_TOP_S3_SPATIAL`, config.h:141-143; expand it at config.h:279 and :302, sonus.hpp:287 and :315)

```c
#define SND_CONFIG_TOP_1_3(X)                                                                             \
  X(output_profile_mode, outputProfileMode, snd_output_profile_mode, ::snd::OutputProfileMode, SND_OUTPUT_PROFILE_AUTO) \
  X(output_profile_transition_ms, outputProfileTransitionMs, float, float, 250.0f)                        \
  X(max_binaural_voices, maxBinauralVoices, uint32_t, uint32_t, 16u)                                      \
  X(binaural_quality, binauralQuality, snd_binaural_quality, ::snd::BinauralQuality, SND_BINAURAL_QUALITY_PINNA) \
  X(output_downmix, outputDownmix, uint32_t, uint32_t, 1u)
```
- `output_profile_mode` > OFF, `output_profile_transition_ms` non-finite or outside [0, 10000], `max_binaural_voices` > 65535,
  `binaural_quality` > PINNA: `SND_ERR_INVALID_ARGUMENT` (compose `ValidateConfig` and `core::System::Create`);
  `output_downmix` > 1: `SND_ERR_INVALID_ARGUMENT` (compose `ValidateConfig` only: core does not read it).
- `output_downmix` (F17, D-232): 1 = a render wider than the device (4 / 6 / 8 channels on fewer) is folded with the ITU matrix;
  0 = the extra render channels are dropped (D-95, the behaviour before 1.3). As the fifth 4-byte field it also makes the last
  field end at `sizeof(snd_config)` on LP64 / LLP64 (404 + 5×4 = 424), so no 1.3 field sits in tail padding.
- `max_binaural_voices` is clamped to `max_real_voices + fade_reserve_voices`; 0 = no binaural memory.
- A `snd_config` whose `struct_size` is an accepted shorter layout gets OFF, 0 and 0 (mode, binaural voices, downmix) instead of
  the defaults (F13); `output_profile_transition_ms` and `binaural_quality` keep the defaults (they have no effect then).

### 1.3 `sonus.h` (new section after `snd_set_callbacks`, sonus.h:135-136)

```c
/* Any thread. State as of the latest snd_update(). INVALID_ARGUMENT: NULL, out->struct_size < 184. */
SND_API snd_result SND_CALL snd_get_output_device_info(const snd_system* sys, snd_output_device_info* out);
/* Owner thread (else WRONG_THREAD). fn runs on the owner thread inside snd_update() when any field but
 * change_count changed; several changes between two updates = one call with the latest state; the state at
 * snd_create() is not delivered; a change made while no fn was installed is delivered once at the first
 * update after installation; independent of snd_callbacks; runs after the automatic profile input of that
 * update was recorded and after that update's on_error device notices. NULL clears. */
SND_API snd_result SND_CALL snd_set_device_callback(snd_system* sys, snd_device_changed_fn fn, void* user);
/* Any thread except the audio thread and an output device's render callback (reporters may spin, see below); calling it from inside snd_device_changed_fn is allowed. Takes no OS lock, allocates nothing and never waits for the
 * owner thread (nor the owner for a reporter); two threads reporting at the same instant spin against each other
 * for one 160-byte copy, so report from one thread where possible. Replaces the previous report; applies at the
 * next snd_update(). UNSUPPORTED: Sonus's own OS backend is the device. INVALID_ARGUMENT: NULL, struct_size <
 * 168, kind > VIRTUAL, transport > VIRTUAL, raw_source > ANDROID, speaker_mask outside MASK_DEFINED,
 * reserved != 0, latency NaN / infinite / >= 60. Nothing changes on error. */
SND_API snd_result SND_CALL snd_report_output_device(snd_system* sys, const snd_output_device_report* report);
/* Any registered thread; recorded, applied at the next block. INVALID_ARGUMENT: NULL, mode > OFF.
 * Also THREAD_NOT_REGISTERED, COMMAND_BUFFER_FULL. */
SND_API snd_result SND_CALL snd_set_output_profile_mode(snd_system* sys, snd_output_profile_mode mode);
/* Sets the mode to MANUAL. profile != 0: the bank profile with that id (not loaded: the automatic choice,
 * flag MANUAL_NOT_FOUND). profile == 0, kind != UNKNOWN: what automatic selection would choose for that
 * kind. Both 0: keep the profile active now. INVALID_ARGUMENT: NULL, kind > VIRTUAL. */
SND_API snd_result SND_CALL snd_select_output_profile(snd_system* sys, snd_device_kind kind, snd_id profile);
/* Player calibration added to every profile's latency; [-1, 1] s, else INVALID_ARGUMENT. Recorded with the full
 * double (the state query returns exactly the value set). */
SND_API snd_result SND_CALL snd_set_output_latency_offset(snd_system* sys, double seconds);
/* Any thread. State of the latest rendered block. INVALID_ARGUMENT: NULL, out->struct_size < 96. */
SND_API snd_result SND_CALL snd_get_output_profile_state(const snd_system* sys, snd_output_profile_state* out);
/* Any thread. INVALID_ARGUMENT: NULL, out->struct_size < 40. */
SND_API snd_result SND_CALL snd_get_binaural_info(const snd_system* sys, snd_binaural_info* out);
```

### 1.4 `sonus.hpp` (D-06; patterns sonus.hpp:117-121, :178, :303, :390-392)

`enum class` with the C values (PascalCase of the C suffix): `DeviceKind`, `DeviceTransport`, `SpeakerLayout`, `DeviceInfoSource`,
`DeviceRawSource`, `OutputProfileMode`, `SpatialMode`, `LatencyPolicy`, `OutputStage`, `OutputProfileSource`, `BinauralQuality`,
`BinauralPath` (all `: std::uint32_t`; the two config enums before `struct Config`). Aliases: `OutputDeviceInfo`, `OutputDeviceReport`,
`DeviceChangedFn`, `OutputProfileState`, `BinauralInfo`. Inline helpers `MakeOutputDeviceInfo()`, `MakeOutputDeviceReport()`,
`MakeOutputProfileState()`, `MakeBinauralInfo()` (zero + `struct_size`), and one-line wrappers returning `Result` via `detail::R`:
`GetOutputDeviceInfo`, `SetDeviceCallback`, `ReportOutputDevice`, `SetOutputProfileMode(System*, OutputProfileMode)`,
`SelectOutputProfile(System*, DeviceKind, Id profile = 0)`, `SetOutputLatencyOffset`, `GetOutputProfileState`, `GetBinauralInfo`.

### 1.5 Internal frozen headers

`commands.hpp` (after the stage-3 variant block, commands.hpp:527-563; no layout change):
```cpp
// 1.3 (D-229): ApplySnapshot.reserved bits 0-7 = variant. 0 apply, 1 action transition (D-165: whole field == 1),
//  2 output device : snapshot = device kind; bits 8-15 transport, 16-23 speaker layout, 24-31 device stream channels
//  3 output mode   : bits 8-15 mode, 16-23 manual kind, 24-31 kOutputModeFlag*; snapshot = manual profile id
//  4 latency offset: the player offset as a full double (finite, [-1, 1] s) split in two words: snapshot = its low 32
//                    bits, weight = its high 32 bits as a float bit pattern (finite for every |x| <= 1, so the existing
//                    "finite weight" rule of command_check.cpp:162-165 holds; timeSeconds stays 0, so its ">= 0" rule too)
// weight / timeSeconds are 0 unless stated. 1.2 appliers drop reserved > 1. Never coalesced.
inline constexpr std::uint32_t kSnapshotVariantMask = 0xFFu;
inline constexpr std::uint32_t kSnapshotVariantOutputDevice = 2u;
inline constexpr std::uint32_t kSnapshotVariantOutputMode = 3u;
inline constexpr std::uint32_t kSnapshotVariantLatencyOffset = 4u;
inline constexpr std::uint32_t kOutputModeFlagSelect = 1u;  // carries a manual choice
inline constexpr std::uint32_t kOutputModeFlagFreeze = 2u;  // manual = the profile active when applied
inline constexpr std::uint32_t kOutputModeFlagSnap = 4u;    // the switch decided in this block uses the minimum transition
                                                            // (shortFadeFrames); written only by a replay's start state (S13)
inline ApplySnapshot LatencyOffsetCommand(double seconds) noexcept;   // std::bit_cast, #include <bit>
inline double LatencyOffsetOf(const ApplySnapshot& c) noexcept;       // the exact double back
constexpr std::uint32_t OutputDeviceReserved(std::uint32_t transport, std::uint32_t layout, std::uint32_t channels) noexcept;
constexpr std::uint32_t OutputModeReserved(std::uint32_t mode, std::uint32_t kind, std::uint32_t flags) noexcept;
constexpr std::uint32_t PackOutputDevice(std::uint32_t kind, std::uint32_t transport, std::uint32_t layout, std::uint32_t channels) noexcept; // LiveOverride.value
enum class LiveOverrideKind : std::uint32_t { Param = 0, MusicState = 1, Switch = 2, OutputDevice = 3 };  // id = profile id (0 = by device)
```
`notify.hpp`: `OutputProfile = 10` — `detail` = source, `a` = flags, `object` = profile | (uint64)snapshot << 32,
`b` = PackOutputDevice(used device), `c` = spatialEffective | stage << 8 | latencyPolicy << 16 | mode << 24, `arg0` = latency offset
(double bits), `arg1` = transition seconds (float bits). The game dispatch ignores it (core/src/update.cpp `default: break`).
The only exhaustive `switch` over `EventType` without a `default` is tool/src/names.cpp:77-87 (`-Wswitch -Werror` in the tool-core
build): WP-01 adds `case notify::EventType::OutputProfile: return "output profile";` there in the same commit.

Bank 2.2 (WP-09): `kFormatMinor = 2`, Table chunk `OPRF` appended after `ALIS` (13 columns: id, kindMask, transportMask, layoutMask,
snapshot, spatialMode, latencyPolicy, latencyOffsetMs, stagePreset, stageAmount, transitionMs, priority, flags), `NameKind::OutputProfile = 8`.
Live link 1.2 (WP-10): `kProtocolMinor = 2`; `OverrideOutput = 0x001D` (tool -> game, 24 bytes), `QueryOutput = 0x001E` (tool -> game, 0 bytes),
`OutputState = 0x010D` (game -> tool, 96 bytes = `snd_output_profile_state`); record kind `kRecordOutput = 9` (`RecordOutput`, 40 bytes,
once right after `Begin`: the four create-time config values of F5 and the profile inputs at the start, S13). Details are in those briefs.

### 1.6 Why minor; behaviour for 1.2-built games and host devices

- Only additions of the kinds CONTRACTS.md:54-55 lists as minor: new typedefs / defines / PODs / functions, config fields at the
  end under `struct_size`, reserved-field variants, appended enum values, a new bank chunk, new live link messages. No existing size
  or offset changes (pinned in `contract13_test.cpp`: `sizeof(snd_device_event) == 16`, `sizeof(snd_callbacks) == 7 * sizeof(void*)`,
  `sizeof(snd_output_device) == 10 * sizeof(void*)`).
- Game built against an earlier header (1.0, 1.1, first 1.2, 1.2-host, or main before this change) and relinked: its config
  normalises to mode OFF / binaural capacity 0 / `output_downmix` 0, so **the sound is bit-for-bit today's**, also for a 4 / 6 /
  8-channel render on a narrower device (D-95 drop kept). What does change for such a game, stated openly:
  (1) the latency reported in `snd_timing` / `output_latency_s` now follows a device change (the documented meaning);
  (2) `snd_create` allocates more: two new allocations, the output stage (one ParamEq + one Compressor for the render channels,
  one wet block) and `max_snapshots` ramps (4352 bytes at 2 channels / 64 snapshots, `MemTag::DspPool` / `Tables`; WP-07), so
  the allocation count a host allocator sees rises by 2. **Corrected 2026-12-05 (final review, api-1):** existing allocations
  grow too, because the always-allocated per-voice arrays carry the binaural fields of WP-06 even with binaural capacity 0:
  +64 bytes per virtual voice (`VoiceSpatialMix`), +224 bytes per (real + fade-reserve) voice (`ItemInput`, two render sets),
  +2496 bytes fixed (core and API system objects). At the defaults (1024 virtual / 136 real + fade) that is +102,848 bytes in
  all, measured on LP64 / gcc 13 (D-230 has the numbers). It is not "a few KiB" and it grows with the voice counts. It is allocated for every game because the tool's device preview (live link 1.2) can
  switch a profile on in any running game. Precedent: the stage-3 voice-effect pool also went to shorter layouts with its
  default (config.h:119-135);
  (3) a struct built against the 1.2-host header (384 bytes) is now accepted instead of `SND_ERR_VERSION_MISMATCH`;
  (4) (added 2026-12-05, final review api-3) a latency returned by the game's own output device that is negative, NaN,
  infinite or 60 s or more is not used (4d484d6): at `snd_create` it is taken as 0, at a later re-read (CHANGED) the
  previous value stays (corrected 2026-12-23, review of the fixes docs-rules-3: the first wording said "taken as 0 from
  `snd_create` on"). Either way `output_latency_s` and `audible_delay_seconds` no longer carry the raw value (before: the
  raw value, NaN and infinities included).
- Sonus's own OS backends (iOS / macOS) changed some behaviour since 979a121 for every game, whatever its header: the lost
  state and reason 7 (WP-03), which changes how many `on_error(SND_ERR_NO_DEVICE)` a game sees and whether the sound comes
  back after a failed re-initialisation (added 2026-12-05, final review rules-1; the acceptance report §2.3 lists them).
- 1.3-built game: default AUTO, binaural capacity 16, downmix on. `output_downmix = 0` restores the D-95 drop.
- Host devices and their `snd_device_event` are untouched; a host that never reports stays `source NONE`, kind UNKNOWN.
- Recordings: a recording written by a 1.3 runtime starts with the live link 1.2 record `Output`, so a reader up to live link 1.1
  stops at it (unknown kind — the same rule under which 1.0 readers stop at 1.1 kinds, livelink-protocol.md "並び"); a start-state
  `Override` with kind `OutputDevice` is refused by such a reader as well (replayer.cpp:171). Recordings made before 1.3 replay
  unchanged (no `Output` record: profiles OFF, no binaural). A core older than 1.3 drops `ApplySnapshot.reserved > 1`
  (sys_apply.cpp:880), which matters only for hand-carried arenas.
- 2.1 runtimes skip `OPRF`; a 1.2 tool sends no new message to a 1.1 game.

### 1.7 Proposal md — commit as `spec/interface/proposals/2026-12-01-device-adaptive-audio.md` (complete text)

```markdown
# 契約の変更提案: 出力機器の種類の検知と音の自動調整（契約 1.3、バンク形式 2.2、ライブリンク 1.2）

- 日付: 2026-12-01 / 依頼: neco「利用者の音響設備を自動検知してゲーム内の設定を自動調整したい」
- 種別: **minor（追加のみ）**。既存の構造体・関数・列挙値・コマンド種別・チャンクは変えない。前の版のヘッダで作ったゲームの音も変えない（3 節）
- 決定: D-220〜D-239（CONTRACTS.md「契約 1.3」の節）
- 出し方: 1 つの local PR。契約 1.3 はこの提案と同じコミット、バンク形式 2.2 とライブリンク 1.2 は同じブランチの後のコミットで、それぞれのヘッダを変えるコミットで版を上げて変更履歴に 1 行足す

## 1. 変える凍結ファイル

| ファイル | 追加するもの |
| --- | --- |
| `snd/version.h` | MINOR 2 → 3 |
| `snd/types.h` | 機器の種類・接続・スピーカー配置の型と定数、`snd_output_device_info`、`snd_output_device_report`、`snd_device_changed_fn`、出力プロファイルの列挙と `snd_output_profile_state`、`snd_binaural_quality`、`snd_binaural_info` |
| `snd/config.h` | `snd_config` の末尾に `SND_CONFIG_TOP_1_3`（`output_profile_mode`、`output_profile_transition_ms`、`max_binaural_voices`、`binaural_quality`、`output_downmix`） |
| `snd/sonus.h`、`sonus.hpp` | `snd_get_output_device_info`、`snd_set_device_callback`、`snd_report_output_device`、`snd_set_output_profile_mode`、`snd_select_output_profile`、`snd_set_output_latency_offset`、`snd_get_output_profile_state`、`snd_get_binaural_info` と C++ 版（D-06） |
| `snd/internal/commands.hpp` | `cmd::ApplySnapshot.reserved` の variant 2（出力機器）・3（モードと手動の選択、フラグ Select / Freeze / Snap）・4（遅延の補正値、double を 2 語で）、`LiveOverrideKind::OutputDevice = 3` |
| `snd/internal/notify.hpp` | `EventType::OutputProfile = 10` |
| `snd/format/bank_format.hpp`、`bank_check.hpp`、`bank-format.md` | バンク形式 2.2: チャンク `OPRF`、`NameKind::OutputProfile = 8`、検証規則（後のコミット） |
| `snd/format/livelink_protocol.hpp`、`livelink-protocol.md` | ライブリンク 1.2: `OverrideOutput` 0x001D、`QueryOutput` 0x001E、`OutputState` 0x010D、記録の種別 `Output`（9）（後のコミット） |
| `tests/mocks/` | `NullOutputDevice::SetLatencySeconds(double)`（追加のみ） |

変えないもの: `snd_callbacks`、`snd_device_event`、`snd_output_device`、`snd_device_desc`、コマンド種別の数、スキーマ、依存表、`cmake/`。
凍結の外で同じコミットに入るもの: `tool/src/names.cpp` のイベント名の `switch` に 1 行（列挙値を足すと `-Wswitch` でツールがビルドできなくなるため）。

## 2. 指示書と違うところと理由

1. **`snd_device_event` に種類と配置を足さない。** `struct_size` が無く（`ext.h:242-247`）、ゲームの出力機器もこの構造体を作るので、足すと古い側のイベントを読み越す。内蔵のバックエンドは platform 内部の口（`PlatformOutputDevice::CurrentDeviceInfo`）で運び、ゲームの出力機器・SILENT・MANUAL・Android は新しい関数 `snd_report_output_device` で知らせる。
2. **`snd_callbacks` の末尾に足さない。** こちらも `struct_size` が無く（`types.h:378-396`）、`snd_set_callbacks` は実行側の `sizeof` で写す（`api/compose/compose.cpp:509`）。新しい関数 `snd_set_device_callback` にする。呼ぶスレッドは既存と同じ（所有スレッド、`snd_update` の中）。
3. **Android のバックエンドは作らない**（リポジトリに無い）。`AudioDeviceInfo.getType()` と `CHANNEL_OUT_*` の写像を用意し、ホストが `raw_source = SND_DEVICE_RAW_ANDROID` で渡す。
4. **組み込みの既定プロファイルはスナップショットを持たない。** スナップショットはバンクの行で、プロジェクトごとのバスを指す。組み込みは空間化の方式・遅延の方針・実行側が持つ出力段（低音を控える + 音量差を縮める）だけを決める。バンクのプロファイルは既存のスナップショットも指せる。
5. **サラウンドへの配置は条件つき。** 描画のチャンネル数は `snd_create` で決まる。4 / 6 / 8ch で作られたときだけ後方へ配置され、そうでなければ照会のフラグ `SURROUND_FALLBACK` で知らせる。既定の設定（2ch）で作ったシステムは 5.1 / 7.1 の機器でも後方へ配置しない。機器の情報は `snd_create` の後にしか分からないので、ゲームは作った直後に照会し、配置がサラウンドなら `output_channels` を 6 / 8 にして作り直す（README の手順。作る前の照会や自動の作り直しは足していない）。
6. **バイノーラルは `IDspEffect` ではなく core の描画段。** エフェクトの IF は入出力のチャンネル数が同じで、方向を受け取れない（`ext.h:194-214`）。ステレオの描画ではボイス単位（パンの段）、4 / 6 / 8ch では出力の仮想スピーカー。標準エフェクトの種類は足さない。
7. **HRTF のデータを使わない。** データ不要のモデル（Woodworth の ITD、頭の影の 1 次フィルタ、後方のシェルフ、耳介の反射、近距離の ILD）を自前で書く。外部のコードは無い。**12-05 の訂正（最後の反証の rules-4、O18）**: 耳介の反射の係数（rho・A・B・D、44.1 kHz のサンプル数）は、Brown & Duda（1998）の耳介のモデルの表の公表された値と同じらしい（二次資料で 5 行のうち 2 行を確かめた。原著は確かめていない）。04 の指示書から入った値で、「外部のデータが無い」は係数については言えない。値を使い続けるか置き換えるかは、オーナーが 12-23 に「今のまま」と決めた（STATUS.md の O18。値は変えず、出どころを正直に書く。Structor の審査の記録は無い）。D-236 は、耳介の係数の出どころをこのとおりに書き、ほかの定数を Sonus の値として書く。ただし頭の影の式の 3 つの数（1.05 / 0.95 / 1.2）は、公開された構造モデルの式の数（`binaural.hpp` の頭の注釈。原著は確かめていない）で、O18 の答えが名指ししていないので、オーナーへの質問 O22 にした。オーナーが 12-24 に「O18 と同じ扱い」と決めた（STATUS.md の O22。値は変えず、出どころを書く。D-236 の文は直しの項目 37 で直す）。
8. **Lorica を足さない。** 依存表は凍結で、サードパーティは libopus だけ（D-56）。OS・ホスト・バンクから来る値は境界の小さな純関数（名前の検査、写像表、`bank_check.hpp` の `CheckOutputProfiles`）で検査する。指示書 5 節（Lorica で検査）と違うので、4 節の確認事項に入れた。
9. **コマンド種別を足さない。** 予約欄の variant にする（D-88 / D-130 / D-165 と同じ）。1.2 の core は知らない variant を捨てる。
10. **機器の形を推測しない。** Bluetooth（A2DP / LE）と USB などの外付けインターフェースは、OS が形（ヘッドホンかスピーカーか）を言わないかぎり `BLUETOOTH` / `EXTERNAL_DAC`（どちらも接続の種類で、先に何がつながっているかは不明）のままにする。組み込みの既定はこの 2 つでは何も変えない（バイノーラルにしない）。iOS・Android の A2DP、macOS の Bluetooth、macOS / iOS / Linux の USB ヘッドセットがこれに当たる。バンクの行か手動の選択で指定できる。
11. **広い描画の畳み込みは設定で入る。** core が機器より広いとき（6ch の描画を 2ch の機器へ）中央と後方を捨てる今の規則（D-95）は、1.3 の配置の `output_downmix`（既定 1）で ITU の行列による畳み込みに変わる。前の配置のゲームは 0 で、今のまま捨てる。

## 3. 互換性

- 前の版（1.0、1.1、1.2、この変更より前の main）のヘッダで作ったゲーム: 新しい関数を呼ばない。`snd_config` は短い配置として受け取り、`output_profile_mode = OFF`、`max_binaural_voices = 0`、`output_downmix = 0` にするので、**音は今とビットまで同じ**（広い描画を狭い機器へ出すときも今のまま）。それでも変わること:
  1. 機器が変わったあと `audible_delay_seconds` と `output_latency_s` が新しい機器の遅延になる（文書どおりの意味）。
  2. `snd_create` が確保するメモリが増える（新しい確保が 2 回: 出力段（ParamEq と Compressor の状態、1 ブロック分のバッファ）と、スナップショット数ぶんのランプ。2 チャンネル・64 スナップショットで 4352 バイト）。**12-05 の訂正（最後の反証の api-1）**: 毎ボイスの配列も、06 のバイノーラルの項目のぶん大きくなる（仮想ボイス 1 つにつき 64 バイト、実ボイスとフェードの予備 1 つにつき 224 バイト、固定で 2496 バイト）。既定の設定で合わせて +102,848 バイト（LP64、gcc 13。数は D-230）。「数 KiB」ではなく、ボイス数とともに増える。ツールの「機器のふり」がどのゲームでもプロファイルを動かせるように、短い配置でも確保する。段階 3 のボイスエフェクトのプールも短い配置に既定値で入っている（前例）。
  3. 1.2 のホスト用の項目まで入ったヘッダ（2026-11-19、LP64 で `sizeof` 384）の `snd_config` を受け取るようになる（今は `SND_ERR_VERSION_MISMATCH`）。
  4. （12-05 に足した。最後の反証の api-3）ゲームの出力機器が返す遅延が負・NaN・無限・60 秒以上なら、その値を使わない。`snd_create` では 0 として扱い、そのあとの読み直し（CHANGED）では直前の値のままにする（12-23 の訂正。直しの差分への反証の docs-rules-3。前は「`snd_create` の時点から 0 として扱う」と書いていた）。どちらでも `output_latency_s` と `audible_delay_seconds` に生の値を出さない（前は生の値で、NaN・無限もそのまま出ていた）。
- 1.3 のヘッダで作ったゲーム: 既定は自動（ヘッドホン類でバイノーラル、内蔵スピーカーと HDMI のステレオで出力段）、広い描画は畳む。止めるには `output_profile_mode = SND_OUTPUT_PROFILE_OFF`、`output_downmix = 0`。
- `snd_config` の受け取れる大きさに 2 つ足す: 直前の配置（LP64 で 408、最後の項目の終わりは 404）と 1.2 のホスト用の配置（384、終わりは 380）。どちらも次の項目が末尾の詰め物の位置から始まるので、`sizeof` で見分けて最後の項目の終わりまでだけ写す（依頼 B-3 の `struct_size` の部分。範囲の検査とテストの依頼は残る）。段階 3 の途中の配置（ボイスエフェクトだけ、400）は公開されていないので受け取らない。
- 記録: 1.3 の実行側が書く記録は先頭にライブリンク 1.2 の種別 `Output` を持つ。ライブリンク 1.1 までの読み手は未知の種別として止まる（1.0 の読み手と 1.1 の種別と同じ扱い）。開始時の状態に `OutputDevice` のオーバーライドがある記録も 1.1 までの再生は拒否する（`SND_ERR_CORRUPT`）。1.3 より前の記録は今までどおり再生できる（プロファイルは OFF、バイノーラルなしとして）。
- バンク 2.1 の実行側は `OPRF` を読み飛ばす。ライブリンク 1.1 のゲームへ 1.2 のツールは新しいメッセージを送らない。

## 4. 版について（確認してほしいこと）

1. 契約 1.3 は、main に入っていて版を上げていない段階 7 の追加（`config.h:119`、D-130〜D-135、D-150 ほか）のために取ってあった番号である。ここで上げると 1.3 は「段階 7 の追加 + この変更」を表す。先に統合の版上げをするなら、この変更は 1.4 にする。D-220 以降も統合の決定用に取ってあった（`spec/handoff/parallel/HQ-integration.md:64`）。付け替えが要るなら指示してほしい。
2. 1.3 に上げるのに合わせて、版に関わる帳簿だけを直した: 各段階の節にあった「統合のときに §7 へ移す」行を §7 に移す（ライブリンク 1.1 は独立の行）、冒頭のライブリンクの版（1.0 と書いてあった）、`config.h:119` の「まだ上げていない」という注記、1.2 のホスト用の配置の受け取り（3 節）。統合の残り（`spec/handoff/` の削除、受け入れ記録、依頼の片付け）はしていない。
3. Lorica を使わない（2 節の 8）。使うなら依存表（凍結）と D-56 の変更が要る。

## 5. 影響するモジュール

contract、platform、dsp、core、api、bank、buildtool、livelink、tool、tests（モック）、spec。依存表は変えない。

## 6. 確かめたこと、確かめられないこと

Linux（gcc 13 / clang 18、サニタイザ）で全テスト。Windows のソースは MinGW-w64 でコンパイルだけ。MSVC / clang-cl のビルド、macOS / iOS、Windows の実機、Android、Tela の UI、聴感、Bluetooth の遅延の正しさは確かめられないので、報告に「未確認」と書く。
```

### 1.8 CONTRACTS.md edits (WP-01 writes the decision rows; WP-09 / WP-10 bump their version lines and add their §7 row; WP-12 fills measured values)

Head (CONTRACTS.md:5-9): 契約の版 **1.3**（D-220〜D-239）; WP-01 also corrects the stale live link line (it says 1.0, the header is
1.1) to **1.1**. The バンク形式 / ライブリンク lines move to 2.2 / 1.2 in WP-09 / WP-10, in the commits that change those headers
(CONTRACTS.md §2 step 3: bump in the same change).
New **level-2** section appended at the END of the file (after `## 段階 7-D`, like the other stage sections; NOT "before `## 4.`":
`## 段階 7-C` at :300 sits between §3 and §4, so a `###` there would become part of 7-C):
`## 契約 1.3（出力機器の検知と自動調整）での決定` with the table `| # | 決定 | 理由 |`. The head line refers to it by that name.
Version bookkeeping WP-01 does with the bump (and nothing else of the integration): move every pending change-log line marked
「§7 へ移す」/「§7 に移す」 (:327 段階 7-C, :446-450 段階 7-A, :476 段階 7-B 組②, :548-551 and :589-592 段階 7-D; find them with
grep) into §7 as rows, text unchanged, in stage order, live link 1.1 (D-170〜D-175) as its own row, leaving 「（§7 へ移した）」 at the
old place; rewrite `config.h:119` "version not bumped yet" and CONTRACTS.md:454 「統合のときに 1.3」 to say 1.3 (D-220); under the
D-91 notes (:287) add 「D-91 に足す（1.3、D-220）」 for the two new accepted sizes; under D-95 add 「D-95 に足す（1.3、D-232）:
`output_downmix` が 1 のとき余る core のチャンネルは捨てずに畳む。短い配置は 0 で従来どおり」.

| # | 決定 (write in Japanese; content below) |
| --- | --- |
| D-220 | 版 1.3 = 段階 7 の未採番の追加 + この変更。`snd_config` は直前の配置（408 / 404）と 1.2 のホスト用の配置（384 / 380）も受け取り、短い配置は OFF / 0 / 0。段階 3 の途中の配置（400）は受け取らない |
| D-221 | `snd_device_kind`（18 値）・`snd_device_transport`（14 値）。0 = 不明で推測しない。値は 32 未満。`BLUETOOTH` と `EXTERNAL_DAC` は接続の種類で、先に何がつながっているか（形）は不明という意味。HDMI か DisplayPort かを OS が言わないときの接続は不明 |
| D-222 | スピーカー配置 = WAVE のビット + 分類（LFE と高さを除くベッドの完全一致）。チャンネル数から配置を作らない |
| D-223 | `snd_output_device_info`（184 バイト）と照会。`struct_size` の規則（F14）。`channels` は Sonus が渡すストリーム |
| D-224 | `snd_set_device_callback` の届け方（所有スレッド、まとめて 1 回、設置前の変化は設置後に 1 回、`on_error` と独立、順序） |
| D-225 | `snd_report_output_device`（任意スレッド、OS のロックなし、所有スレッドを待たせない・所有スレッドは 8 回で諦めて次の更新で読み直す、同時の報告どうしは 1 回の写しのあいだ回って待つ、OS バックエンドでは `UNSUPPORTED`）、Android の写像、名前の検査（127 バイト、ログに出さない） |
| D-226 | 各 OS の取得と変化の検知、同じ形式の CHANGED、遅延の読み直し。機器の情報は開けた（開け直せた）あとにだけ公開する。WASAPI のプロパティの読み直しは描画スレッドで、バッファを満たした直後に 250 ms に 1 回まで、所要時間を `DeviceStats::infoRefreshMaxNs` に残す（実機の値は未確認） |
| D-227 | プロファイルのモデル、組み込みの表、選択の規則（特定度 → priority → 後から登録したバンク → 行）。core の中の純関数 |
| D-228 | 公開 API（モード、手動の選択、遅延の補正値、照会）と `snd_config` の 2 項目。プロファイル用のコールバックは無い |
| D-229 | `cmd::ApplySnapshot` の variant 2〜4（4 は double を 2 語で運ぶ。フラグ Select / Freeze / Snap）、`LiveOverrideKind::OutputDevice`、`EventType::OutputProfile` |
| D-230 | 出力段（実行側の ParamEq + Compressor、どの設定でも create で確保、量のランプ、先読みなし、LOD で切らない）と初期値、確保するバイト数と処理時間（測定値） |
| D-231 | 遅延の方針は報告する値（`snd_timing`）だけを変える。方針と補正値は 1 回の `snd_update` で 1 組として読む（切り替えの前に描いたイベントにも読んだ時点の組が掛かる。機器の遅延と同じ）。Bluetooth の正しさは主張しない |
| D-232 | サラウンドはフラグ（既定の 2ch の描画では配置しない。照会して作り直す手順）。出力ブリッジは `output_downmix` が 1 で core が広いとき `ComputeDownmixMatrix`（D-95 に注記。短い配置は 0） |
| D-233 | バンク形式 2.2 `OPRF`（13 列、64 行まで、`CheckOutputProfiles`） |
| D-234 | プロジェクト形式 `outputProfile`。どのバンクにも無いスナップショットはビルドエラー |
| D-235 | ライブリンク 1.2（機器のふり、状態の照会）。`OPRF` のセルのライブ編集 |
| D-236 | バイノーラルのモデルと定数（耳介の反射の係数は Brown & Duda（1998）の値と同じらしい: O18。頭の影の式の 1.05 / 0.95 / 1.2 は公開されたモデルの式の数: O22。ほかは Sonus の値）、config 2 項目、`snd_get_binaural_info`、メモリ、測った CPU（定常・入れ替わり続ける場面・仮想スピーカー。平均と p99 と最大） |
| D-237 | バイノーラルの置き場所、間引き（近い N、15 %、20 ms、重みが 0 でないボイスは capacity + max(1, capacity/2) まで）、LOD、モノラル機器では使わない |
| D-238 | モックの `SetLatencySeconds`、公開関数の置き場所 `c_api_*.cpp` |
| D-239 | 記録の開始時の状態: 種別 `Output`（作成時の設定 4 項目とその時点の入力）、再生はそれで設定と開始時の状態を合わせる。バグ報告の設定に 1.3 の項目 |

§7 change-log rows (three, each written by the package that bumps the number; the stage-7 pending lines are moved first, above them):
- WP-01: `| 1.3 | 2026-12-01 | D-220〜D-232、D-236〜D-238: 出力機器の種類・配置の検知と照会・通知・ホストの報告、出力プロファイル（自動調整、上書き、出力段、遅延の方針）、バイノーラル（データ不要のモデル）。`snd_config` 末尾 5 項目と受け取る大きさ 2 つ、`cmd::ApplySnapshot` の variant 2〜4。段階 7 の未採番の追加もこの版に含む（提案 `proposals/2026-12-01-device-adaptive-audio.md`） |` (no bank / live link version in this row)
- WP-09: `| 1.3（バンク形式 2.2） | <date> | D-233〜D-234: チャンク `OPRF`、`NameKind::OutputProfile`、プロジェクトの `outputProfile` |`
- WP-10: `| 1.3（ライブリンク 1.2） | <date> | D-235、D-239: `OverrideOutput` / `QueryOutput` / `OutputState`、記録の種別 `Output`、`OPRF` のセルのライブ編集 |`

## 2. Cross-area seams (exact; owner = the WP that creates the file)

| Seam | Declaration | Owner / caller |
| --- | --- | --- |
| S1 platform facts | `platform/include/snd/platform/device_info.hpp`: `struct alignas(8) DeviceInfo { std::uint32_t kind, transport, speakerMask, flags; char name[SND_DEVICE_NAME_BYTES]; };` (144 bytes); `inline constexpr std::uint32_t kDeviceInfoMaskUndefined = 0x80000000u;` (internal flag: mask had undefined bits -> layout OTHER); `bool SameDeviceInfo(const DeviceInfo&, const DeviceInfo&) noexcept;` `std::uint32_t SpeakerLayoutFromMask(std::uint32_t mask, std::uint32_t flags) noexcept;` `std::uint32_t SpeakerCount(std::uint32_t mask) noexcept;` `std::uint32_t KindFromAndroidDeviceType(std::int32_t) noexcept;` `std::uint32_t TransportFromAndroidDeviceType(std::int32_t) noexcept;` `std::uint32_t SpeakerMaskFromAndroidChannelMask(std::uint32_t mask, std::uint32_t* flags) noexcept;` `std::uint32_t SanitizeDeviceName(const char* in, std::size_t inBytes, char (&out)[SND_DEVICE_NAME_BYTES]) noexcept;` | WP-02; used by WP-03, WP-05 |
| S2 built-in accessor | `PlatformOutputDevice`: `std::uint32_t CurrentDeviceInfo(DeviceInfo* out) const noexcept;` (any thread; returns generation, 0 = never published) and `protected: bool PublishDeviceInfo(const DeviceInfo&) noexcept;` (non-RT; call BEFORE the `PostEvent(Changed)` that announces it and only AFTER the open / re-open succeeded — never for a device that did not open; true = differs, generation + 1). `DeviceStats` gains `std::uint64_t infoRefreshMaxNs` (longest endpoint re-read on a running stream; protected `std::atomic<std::uint64_t> statInfoRefreshMaxNs_`) | WP-02; backends WP-02 (ALSA) / WP-03; reader WP-05 |
| S3 compose device state | `api/compose/device_info.hpp`: `void InitDeviceInfo(snd_system&) noexcept; void RefreshDeviceInfo(snd_system&, bool initial) noexcept; void DeliverDeviceChanged(snd_system&) noexcept;` + `HostDeviceReportSlot` + the pure merge `BuildDeviceInfo(...)`. New `DeviceEventFlags` members `infoDirty`, `lostNow`. `ServiceDevice` order: resume -> refresh (info, latency, S4 hook) -> existing on_error notices -> device callback. Test seam in `api/include/snd/api/compose.hpp`: `void SetOutputDeviceFactoryForTesting(OutputDeviceFactory, void* user) noexcept;` (process-global like `SetLifecycleObserver`) and the test double `api/test/fake_platform_device.hpp` — the built-in (PLATFORM) path is tested end to end with them | WP-05; fake also used by WP-08 |
| S4 compose -> core hook | `api/compose/device_profile_hook.cpp`: `void OnDeviceInfoChanged(snd_system& sys, const snd_output_device_info& info, bool initial) noexcept;` WP-05 creates it empty; **WP-08 takes the file over** and makes it call S5. Owner thread (producer 0, core/src/create.cpp:667-668); recorded commands are published by the `core->Update()` of the same `snd_update` | WP-05 -> WP-08 |
| S5 device input to core | `core/include/snd/core/output_profile.hpp`: `namespace snd::core::profile { struct DeviceInput { std::uint32_t kind = 0, transport = 0, layout = 0, channels = 0; }; }`; `core.hpp`: `snd_result System::SetOutputDevice(const profile::DeviceInput&) noexcept; snd_result SetOutputProfileMode(std::uint32_t mode) noexcept; snd_result SelectOutputProfile(std::uint32_t kind, Id profile) noexcept; snd_result SetOutputLatencyOffset(double seconds) noexcept; snd_result GetOutputProfileState(snd_output_profile_state* out) const noexcept;` (recorders: any registered thread; getter: any thread, seqlock) | WP-07; callers WP-08, WP-11 (preview engine) |
| S6 pure selection | same header: `Fields`, `Candidate { Id id; std::uint32_t kindMask, transportMask, layoutMask, priority; std::uint64_t bankSerial; std::uint32_t row; Fields fields; }`, `Request`, `Caps { std::uint32_t renderChannels, binauralPath; }`, `Resolved`, `Fields BuiltinFor(const DeviceInput&) noexcept; class Selector { Selector(const Request&, const DeviceInput& actual) noexcept; void Offer(const Candidate&) noexcept; Resolved Finish(const Caps&) const noexcept; }; Resolved Resolve(const Request&, const DeviceInput&, const Candidate*, std::uint32_t n, const Caps&) noexcept;` | WP-07; reused by WP-11 |
| S7 bank rows for selection | `core/src/output_profile_bank.cpp`: `void ForEachOutputProfileRow(const Impl& im, void (*visit)(void* user, const profile::Candidate&), void* user) noexcept;` WP-07 creates it visiting nothing; **WP-09 takes the file over** (reads `OPRF` of every registered bank) | WP-07 -> WP-09 |
| S8 binaural control (audio thread only) | `core/src/binaural_host.hpp`: `std::uint32_t BinauralPathOf(const Impl&) noexcept;` (`SND_BINAURAL_PATH_*`, fixed at create); `void BinauralRequest(Impl&, bool on, std::uint32_t fadeFrames) noexcept;` (idempotent; ignored while a test pin is set). `core.hpp`: `void System::SetSpatialModeForTesting(bool binaural, std::uint32_t voiceLimit, float fadeSeconds) noexcept;` (tests only, no audio thread running; sets the pin), `System::BinauralInfo GetBinauralInfo() const noexcept;` (also `kernelCap`, `kernelPeak`: F18) `float BinauralWeightForTesting(snd_playback_handle) const noexcept;` | WP-06; caller WP-07 |
| S9 output chain | `core/src/output_chain.cpp`: `void RunOutputChain(Impl&) noexcept;` called once in `MixBuses` right before `AnalysisMixOutput(im)` (bus_graph.cpp:226). WP-06 creates it calling `BinauralOutputStage(im)`; **WP-07 takes the file over** and appends `OutputStageProcess(im)` | WP-06 -> WP-07 |
| S10 dsp kernel | `dsp/include/snd/dsp/binaural.hpp` (`BinauralDesign`, `BinauralDirection`, `BinauralParams`, `BinauralDesignInit`, `ComputeBinauralParams`, `BinauralStateBytes`, `BinauralReset`, `BinauralProcess`) and `bool SpeakerAzimuth(SpeakerLayout, std::uint32_t channel, float* radians) noexcept;` in pan.hpp | WP-04; user WP-06 |
| S11 names for authoring | `buildtool/include/snd/buildtool/output_profile_names.hpp`: name <-> value tables for kinds, transports, layouts, spatial, latency, stage (lower camel: `builtinSpeaker`, `bluetoothHeadphones`, `displayPort`, `surround5`, `devicePlusOffset`, `compactSpeaker`, ...) | WP-09; user WP-11 |
| S12 live override | core applies `LiveOverride{OutputDevice}` (entry matched by kind only) and marks the profile dirty: WP-07. Protocol, server, client, `command_check.cpp` / `replayer.cpp` bounds: WP-10 | WP-07 / WP-10 |
| S13 recording start state | `core.hpp`: `struct LiveOutputInputs { std::uint32_t configMode, maxBinauralVoices, binauralQuality; float transitionMs; std::uint32_t modeWord; Id manualProfile; std::uint32_t device; double playerOffsetSeconds; }; void System::LiveOutputInputs(LiveOutputInputs* out) const noexcept;` (audio thread, live tap, like `LiveStats`; `modeWord` = `cmd::OutputModeReserved(mode, manualKind, Select or 0)`, `device` = `cmd::PackOutputDevice(...)`): WP-07. Record `RecordOutput` (kind 9) written in `RecordStartState` and read by the replayer (start-state commands with `kOutputModeFlagSnap`, condition `kReplayOutputConfig`), helper `livelink::ApplyRecordedOutputConfig(const RecordOutput*, snd_config*)`: WP-10. `ReplayConfigFor` and the bug-report config text use them: WP-11 | WP-07 / WP-10 / WP-11 |

Threads: OS / device threads only publish (S2) or set atomics; the owner thread refreshes, records and calls back; the audio thread selects
and renders; queries are any-thread (mutex for device info — no API call runs on RT threads, sonus.h:15-16; seqlock / atomics for the others).
One stated exception: on WASAPI the device thread is also the render thread, and it re-reads the endpoint property store when a
property changed — only right after a buffer refill and at most once per 250 ms, timed into `DeviceStats::infoRefreshMaxNs` (WP-03, D-226).

## 3. Repo bookkeeping checklist (every WP, for its own files)

- [ ] **praesidium.json**: append one `native` unit per new or modified `.c/.cpp` (tests too) at the END of the array: `{"file", "standard": "c++20", "includes": [...], "defines": ["NOMINMAX","SND_LIVELINK=1","SND_RT_CHECKS=1","WIN32_LEAN_AND_MEAN","_CRT_SECURE_NO_WARNINGS"]}`; copy `includes` from an existing unit of the same directory kind (e.g. `platform/src/cpu.cpp`, `dsp/src/fx_reverb.cpp`). OS-specific files add `"platforms": ["windows"]` / `["macos"]` / `["macos","ios"]` / `["linux"]`. `.mm` files get no unit (Objective-C++ is listed as not analysed). Every modified header must be visible through a unit's `includes`. This file is a shared ledger: touch only your own units; parallel packages resolve the trivial append conflict by keeping both.
- [ ] Praesidium policy (all sources): no `strcpy/strcat/sprintf/vsprintf/gets`, no `alloca` (so no `snd_*_alloca` ALSA macros: use a fixed stack buffer checked against `snd_*_sizeof()`), no `system/popen`, no analyzer-suppression attributes. Diagnostics run with clang `-Wall -Wextra -Wformat=2 -Wvla -Wnull-dereference -Werror` plus the static analyzer; 120 s per compiler process: keep new logic in new, small files and functions.
- [ ] **Pre-existing files are registered FIRST** (F19; task spec §5: "passed になってから提出", "長い関数は分ける"). None of the large files this task edits has a unit today (compose.cpp, sys_apply.cpp, sys_render.cpp, build.cpp, …), so each meets the analyzer for the first time. Step 0 of every package: add the units of the pre-existing files you will modify, run Praesidium BEFORE any feature edit, and make it pass: (a) analyzer timeout -> split the long function(s) into file-local helpers or move them to a new file; (b) a diagnostic / analyzer finding in old code -> the smallest fix of the reported lines (never a suppression attribute); (c) a policy finding -> replace the call. Such a fix is behaviour-preserving, goes in its own commit (`refactor(<module>): … for Praesidium`) with the whole suite (and, from WP-06 on, the render baseline goldens) unchanged, before the feature commit. If a fix would change behaviour or needs more than about 60 changed lines in one file, stop and ask the orchestrator (owner decision O13) — do not hand the package in with "reported". WP-01 runs this pre-flight for ALL listed files once, so the cost is known on day one. Units that cannot be analysed on this Linux host (`platforms` without linux, `packages: ["tela"]`) are the only accepted gaps.
- [ ] Run `node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main` (origin/main = 979a121); the package is done only with `"status":"passed"`; report the `coverage.nativeNotAnalyzed` list (Windows / Apple units are skipped on Linux: say so). One inspection analyses at most 256 files (units + changed headers, Revisor `native.mjs:27`); the whole branch is expected to stay near 180 — WP-12 counts them, and above 240 the PR is split (contract first).
- [ ] OS-specific new files: whole-file `#if defined(_WIN32)` / `__APPLE__` / `__linux__` guard.
- [ ] **spec/domains**: existing `^api/`, `^core/`, `^dsp/`, `^platform/`, `^contract/`, `^bank/`, `^buildtool/`, `^livelink/`, `^tool/`, `^tests/`, `^spec/` cover every path of this task; add nothing unless you create a new top-level directory (none planned).
- [ ] **.anatomia/layers.json**: one glob per new tracked code directory. Planned: `buildtool/test/data/sample/outputProfiles/*` (layer `application`, WP-09). `spec/` has no globs.
- [ ] **MSVC / clang-cl `/W4 /WX`-ready code**: explicit `static_cast` on every narrowing and sign change, no unused parameters, no shadowing, no GNU-only constructs (`__builtin_*`, `__attribute__`, VLAs, statement expressions) — use `std::popcount`, `std::bit_cast`; `NOMINMAX` / `WIN32_LEAN_AND_MEAN` only under `#ifndef`; Windows APIs through the `W` variants; no `virtual ~X()` in a `final` COM class; no exceptions, no RTTI; no FMA contraction assumptions.
- [ ] **Unverified facts** (OS constants not checkable here, unbuilt code paths) are marked in a code comment starting `UNVERIFIED(<what>):`; WP-12 collects them with grep for the acceptance report. Never write "done" for something not observed.
- [ ] **Language**: `spec/**/*.md` in Japanese; code comments, test names and commit messages follow the existing files (comments English).
- [ ] **RT rule**: nothing new allocates, locks, logs or does IO on the audio thread, RT workers or inside a device callback (the one exception is the rate-limited WASAPI property re-read of §2); device names never go to the log (`%s` arguments must be static, base/include/snd/base/log.hpp:13-17).
- [ ] **Exhaustive switches**: an enumerator appended to an enum breaks every `switch` without `default` under `-Wswitch -Werror` (also in the `[tool]` build). Grep for them before appending and fix them in the same commit, whoever owns the file (known: tool/src/names.cpp:77 for `EventType`; livelink `MessageType` switches, WP-10).
- [ ] **"Bit-identical when off"** is proven against `core/test/golden/baseline_*.sndg`, captured by WP-06 before any core edit, never only by comparing two runs of the new code.
- [ ] New test executables: `snd_add_test(<name> SOURCES ... LINK ...)`; core / api tests switch LOD off (`tuning.lod_down_blocks = 0`) unless they test LOD.
- [ ] Commit per finished step on the task branch; never edit a file another package owns (hand-overs are listed in §2 and in both briefs).

## 4. Test strategy and verification matrix

Build configurations (use a scratch build dir per configuration; never reuse another package's):
```
[gcc]     cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
          cmake --build build && ctest --test-dir build -j4 --output-on-failure
[clang]   ... -B build-clang -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18
[asan]    ... -B build-asan -DSND_SANITIZE=address,undefined
[tsan]    ... -B build-tsan -DSND_SANITIZE=thread
[release] ... -B build-rel -DCMAKE_BUILD_TYPE=Release
[tool]    ... -B build-tool -DSND_BUILD_TOOL_CORE=ON
[mingw]   cmake -S . -B build-mingw -G Ninja -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix \
            -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DCMAKE_FIND_ROOT_PATH=/usr/x86_64-w64-mingw32 \
            -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
            -DSND_BUILD_TESTS=OFF -DSND_WERROR=OFF -DSND_CODEC_OPUS=OFF && cmake --build build-mingw --target sonus_platform sonus
```
(`git submodule update --init third_party/opus` first, or add `-DSND_CODEC_OPUS=OFF`.)

| Claim | Proven where | Only on real devices / by people |
| --- | --- | --- |
| OS value -> kind / transport / layout tables | `platform_device_kind_test` (pure, Linux, golden tables written from the OS documentation) | that each OS really reports those values; HDMI / DisplayPort JackSubType GUIDs, Core Audio FourCCs and labels, Android integers against the SDKs |
| Name sanitising | same test + fuzz by the tester | — |
| Built-in publish / read race | `platform_device_info_publish_test` under [tsan] | — |
| ALSA facts | `platform_alsa_test` with the private null PCM | real HDA / HDMI / USB / PipeWire machines |
| WASAPI glue | [mingw] compiles | MSVC / clang-cl build; every endpoint type; property-change notification; render-thread cost of the re-read |
| Core Audio / AVAudioSession glue | review only (cannot compile) | everything |
| Query, callback, host report, coalescing, ordering | `api_output_device_test` ([gcc] [clang] [asan] [tsan]) | — |
| Built-in (PLATFORM) path: backend publish -> CHANGED -> compose refresh -> callback / query -> profile | pure `BuildDeviceInfo` tests + `api_output_device_test` / `api_output_profile_test` with the fake `PlatformOutputDevice` through `SetOutputDeviceFactoryForTesting` | each real backend on its OS |
| Binaural kernel: ITD, ILD, symmetry, median-plane mono, clicks | `dsp_test` / `dsp_test_scalar` `Binaural.*` + goldens; magnitudes checked against the analytic H(z) of the model | perceived localisation, tuning constants |
| Hosting, thinning, kernel cap, crossfade | `core_binaural_test` (+ [tsan] parallel) | — |
| Bit-identity when off (pan path, snapshot expression, stage off) | `core_render_baseline_test`: goldens captured before any core edit (WP-06 step 0) + the same-build A/B tests | — |
| CPU budget | `core_binaural_load_test` in [release] (NDEBUG, no sanitizer), 128 real voices, average < 30 % of the block in each of: 16 binaural static; churn (nearest set changes every block, mode toggled; kernels <= `kernelCap` asserted in every block in every build); 8-channel render with the virtualiser. `core_output_stage_load_test`: COMPACT_SPEAKER stage at amount 1. Average, p99 and max recorded in D-236 / D-230 | target CPUs, MSVC Release |
| Selection rule, built-ins, precedence | `core_output_profile_select_test` (pure) | — |
| Switch without a step, snapshot layer | `core_output_profile_test`, `core_output_stage_test` | audible quality of the two presets |
| Replay: recording from creation (also mode OFF / capacity 0 with a headphones report) bit-identical; mid-run recording restores the profile inputs | `livelink_v12_output_test`, tool `replay_test` additions | — |
| "device changes -> notification -> profile switch" with the mock device | `api_output_profile_test` (built-ins), `device_profile_acceptance_test` in tests/integration (bank profile + snapshot, WP-12) | real plug / unplug |
| Bank 2.2 validation, build errors | `bank_*`, `buildtool_*`, `contract_test` | — |
| Live link 1.2, live edits | `livelink_*`, `tool_*` in [tool] | Tela UI tab (cannot build: no Tela) |
| Latency refresh | `api_output_device_test` (mock `SetLatencySeconds`, host report) | whether OS-reported Bluetooth latency is the acoustic delay |

Independent testers write `indep_*` files only, from FINAL.md and the brief's "attack surface", not from the implementation.

## 5. Work packages

| WP | Title | Depends on | May run in parallel with |
| --- | --- | --- | --- |
| 01 | Praesidium pre-flight; contract 1.3 surface, config normalisation, stubs, proposal, CONTRACTS.md, mock | — | — |
| 02 | Platform: pure mapping, name sanitiser, accessor, ALSA | 01 | 04 |
| 03 | Platform: WASAPI, macOS, iOS glue | 02 | 04, 05, 06 |
| 04 | dsp: binaural kernel | 01 | 02, 03 |
| 05 | api: device info, callback, host report, latency refresh | 01, 02 | 03, 06 |
| 06 | core: binaural hosting, thinning, virtualiser, load test | 01, 04 | 03, 05 |
| 07 | core: output profiles (selection, commands, latency, output stage) | 06 | 03 |
| 08 | api: profile API, device -> core hook, bridge downmix, binaural info | 05, 07 | 09 |
| 09 | bank 2.2 `OPRF`, core bank rows, buildtool, project format | 07 | 08 |
| 10 | live link 1.2, live cells, recording start state (`Output` record) and replay | 07, 09 | — |
| 11 | tool core: editor, device preview, replay config / bug-report config (+ Tela tab, unbuilt) | 09, 10 | — |
| 12 | docs (design.md, README), acceptance test and report, final Praesidium | all | — |

Submission (F20): one Revisor local PR from the task branch, commits per package in the order above. Because every version number
is bumped in the commit that changes its header, the owner can still cut the branch after WP-01 and take the contract change first
(task spec §5) without a document that announces something the commit does not contain.

Splits against the suggested order, with reasons: platform is two packages (02 pure + Linux, testable here; 03 OS glue that can only be
compile-checked or reviewed); "core/api output profiles" is two (07 core, 08 api: disjoint files, and the brief would exceed its size);
"tool + live link" is two (10 frozen protocol + livelink + core cells; 11 tool). Shared files with explicit hand-over: `praesidium.json`
(ledger), `api/compose/c_api_device.cpp` (01 -> 05), `c_api_profile.cpp` and `c_api_binaural.cpp` (01 -> 08),
`api/compose/device_profile_hook.cpp` (05 -> 08), `api/compose/compose.cpp` + `system.hpp` + `api/CMakeLists.txt` + `api/test/CMakeLists.txt` (05 -> 08),
`core/src/output_chain.cpp` (06 -> 07), `core/src/output_profile_bank.cpp` (07 -> 09), core shared sources `core_impl.hpp`, `core.hpp`, `create.cpp`,
`recorder.cpp`, `core/CMakeLists.txt`, `core/test/CMakeLists.txt` (06 -> 07 -> 09, sequential),
`spec/interface/CONTRACTS.md` (01 -> 09 -> 10 -> 12), `contract/test/*` (01 -> 09 -> 10), `api/test/api_create_test.cpp` (01 -> 05 -> 08),
`tool/src/doc_build.cpp` (09 -> 11), `tool/src/names.cpp` (01: one `case` line -> 11), `api/test/fake_platform_device.hpp` (05; included
by 08's tests, not edited), `core/test/core_render_baseline_test.cpp` + `core/test/golden/baseline_*.sndg` (06; nobody edits them later:
07, 09 and 10 must keep them green).

## 6. Owner decisions (default assumed) and honest gaps

| # | Decision | Default in this design |
| --- | --- | --- |
| O1 | Contract number: 1.3 was earmarked for the un-bumped stage-7 additions; D-220+ for integration decisions | bump to 1.3 now, use D-220..D-239, say so in the proposal |
| O2 | Default mode for 1.3-built games | AUTO (the request is "automatic"); 1.2-built games OFF |
| O3 | Host report while Sonus's OS backend is active (would help Linux desktops, where the kind is mostly UNKNOWN) | refused (`SND_ERR_UNSUPPORTED`) |
| O4 | Expose the device name (may contain a person's name) | exposed to the game only; never logged or sent on the live link |
| O5 | Built-in table: HDMI stereo/unknown -> TELEVISION stage; SPDIF, BLUETOOTH, BLUETOOTH_SPEAKER, BLUETOOTH_HEADSET, EXTERNAL_DAC -> neutral. Consequence: A2DP / LE headphones on iOS, Android and macOS (kind BLUETOOTH, form unknown) and USB headsets on macOS / iOS / Linux (EXTERNAL_DAC) get **no automatic binaural** | as stated (F12): no guess. The owner may map BLUETOOTH to binaural (one table row) |
| O6 | Bridge downmix instead of the "drop" of D-95 for a wide core on a narrow device | on by `output_downmix = 1` for 1.3 layouts, off for shorter ones (F17) |
| O7 | Live link 1.2 device emulation | included (WP-10 / WP-11) |
| O8 | Snapshot layer: profile weight adds to the game's weight (`min(1, game + profile)`) | adopted |
| O9 | No profile-changed callback (device callback + query cover it) | none added |
| O10 | Binaural constants (pinna table, head-shadow form) are Sonus-defined, tuned later by listening; optional bus effect `snd.fx.binaural` | Sonus-defined; no bus effect. **Corrected 2026-12-05:** the pinna table values appear to be the published Brown & Duda (1998) pinna-model coefficients (2 of 5 rows confirmed in a secondary source), not Sonus-defined; the owner decided on 2026-12-23 to keep them with the source stated (STATUS.md O18). **Added 2026-12-24:** the three numbers of the head-shadow form (1.05 / 0.95 / 1.2) are those of the published form (as the header comment says; the paper was not checked); owner question O22; the owner decided on 2026-12-24 to treat them like O18 (kept, source stated) |
| O11 | Accept the 1.2-host config layout (384 bytes, R-15, request B-3) | **accepted** (384 -> copy 380), as the integration note asks of the 1.3 bump (HQ-integration.md:65); the B-3 range checks stay open. Say no and WP-01 drops two constants |
| O12 | Lorica (task spec §5 asks for it) | **not added** (D-56 and the frozen dependency table); external values are checked by small pure functions at the OS / host / bank boundary |
| O13 | Praesidium: pre-existing files that fail on first registration | fixed in the owning package by behaviour-preserving splits / minimal fixes in separate commits (the spec asks for the split); anything larger is brought to the owner before it is done |
| O14 | Surround placement with the default 2-channel render | not automatic: the game queries after `snd_create` and re-creates with `output_channels` 6 / 8 (documented, tested recipe). No pre-create device query and no automatic re-create were added |
| O15 | Linux: read the HDA "Headphone Jack" control to tell headphones from speakers | not read (with auto-mute off both play, so it would be a guess; needs control-event monitoring that cannot be verified here) |

Gaps that stay open after this task (must be written as "未確認" or "できない" in the WP-12 report): no Android backend (mapping + host
route only); Linux default device on PulseAudio / PipeWire is UNKNOWN and sink switches give no event; Linux analog outputs are UNKNOWN
(O15); Bluetooth form is unknown for iOS A2DP / LE, Android A2DP and macOS Bluetooth, and USB / Thunderbolt devices on macOS / iOS / Linux
are EXTERNAL_DAC whatever is plugged in — so no automatic binaural there (manual selection or a bank row works); surround placement
needs a 4 / 6 / 8-channel render (O14), also when a surround device appears mid-game; a mid-run recording restores the profile inputs
but, like all core state (C-04), not what sounded before it; every Windows / macOS / iOS behaviour on hardware, including the cost of
the WASAPI property re-read on the render thread; MSVC / clang-cl builds; Tela UI; listening quality; Bluetooth latency accuracy; OS
channel conversion of a 2-channel stream on a surround endpoint; Praesidium analysis of Windows / Apple units on a Linux host.

## 7. Revision log (after the adversarial review of 2026-12-01)

| # | Objection | Result |
| --- | --- | --- |
| 1 | `EventType::OutputProfile` breaks tool/src/names.cpp (`-Wswitch -Werror`) | holds. WP-01 owns the one `case` line (§1.5); §3 gets a switch rule; WP-10 lists the `MessageType` switches |
| 2 | "1.2 game sounds and uses memory as today" is false | holds. Downmix gated by the new field `output_downmix` (replaces `reserved_1_3`; 0 for shorter layouts) so the sound claim is true; the memory delta is stated (§1.6, proposal §3, D-230; corrected 2026-12-05: the whole delta includes the per-voice arrays, see §1.6); D-95 gets a note |
| 3 | Selection depends on create-time config that recordings do not carry | holds. Record `Output` (live link 1.2), `LiveOutputInputs`, replay config from the record (F5, S13, WP-07 / 10 / 11) |
| 4 | Latency offset: double API, float command field | holds. Variant 4 carries the full double in two words (§1.5) |
| 5 | Old replayers do not "drop" `OutputDevice`, they refuse the recording | holds. Compatibility text corrected (§1.6, proposal §3) |
| 6 | 1.2-host layout (384) still refused, not stated | holds. Now accepted (F13, O11) and stated |
| 7 | CONTRACTS.md placement, pending stage-7 lines, versions announced early | holds. Own `##` section at the end, pending lines moved, one §7 row per version in the package that bumps it (§1.8, F20) |
| 8 | Thinning bounds members, not kernel calls | holds. Kernel cap (F18), counters, churn load case |
| 9 | WASAPI property re-read on the MMCSS render thread | holds. After a refill, at most once per 250 ms, timed stat (§2, WP-03) |
| 10 | In pan mode the selection never stops | holds. Selection state is cleared when the mode weight reaches 0 (WP-06 §4) |
| 11 | Thinning state survives slot reassignment | holds. Binaural-owned `lastAssign`; a new voice starts at its target (WP-06 §4) |
| 12 | NaN distance in the thinning comparator | holds. Non-finite distance is ineligible (WP-06 §4) |
| 13 | WASAPI publishes before `OpenStream` can fail | holds. Publish only on the success path (S2, WP-02 / WP-03) |
| 14 | Host report slot is not lock-free | holds. Owner read bounded (8 tries, retry next update); contract text changed (§1.3) |
| 15 | Latency policy read as two atomics | holds for the torn pair: one consistent read per `snd_update`, state fields from one status write. Events rendered before a switch still get the pair read at drain time — documented (D-231), same as the device latency today (update.cpp:198) |
| 16 | No CPU assertion for the virtualiser and the output stage | holds. Two more load cases (§4) |
| 17 | WP-04 ILD / rear-shelf numbers unreachable | holds (recomputed: 13.57 dB with the clamp, 15.98 without; shelf −4.29 dB at 10 kHz). Clamp raised to 3.0; tests assert the analytic response |
| 18 | Acceptance test expects a fade linear in gain | holds (sys_dsp.cpp:539, :554: linear in dB). Assertion changed |
| 19 | Surround unreachable with the default config | holds. Recipe documented and tested, gap and O14 added |
| 20 | "Reported, not refactored" waives the Praesidium rule | holds. F19, §3, pre-flight in WP-01, step 0 in every package, O13 |
| 21 | No test of the built-in (PLATFORM) path | holds. `BuildDeviceInfo` + factory seam + fake device (S3) |
| 22 | Lorica dropped without an owner row | holds. O12, proposal §4 |
| 23 | Mapping rows that guess | holds in part. EXTERNAL_DAC is now defined as a connection class with form unknown (kept: the task asks for an 外部 DAC kind and Windows / macOS report nothing finer); Android 6 -> LINE_OUT / UNKNOWN; HDMI vs DisplayPort transport UNKNOWN when the OS does not say |
| 24 | Bluetooth headphones get no automatic binaural on iOS / Android / macOS | holds. Gaps, O5, README and acceptance row |
| 25 | ALSA mapping ignores the PCM id / name | holds. Two rows on `snd_pcm_info` id; the jack control stays a named gap (O15) |
| 26 | WP-12 link template lacks the C API | holds. Template = the api tests' link line |
| 27 | New live-link ids collide with "unknown id" sentinels of independent tests | holds. WP-10 names the two files and the replacement ids |
| 28 | Bug-report config omits the 1.3 fields | holds. WP-11 owns tool/src/recording_report.cpp |
| 29 | Mid-run recordings lose the profile inputs | holds. Same record `Output`; start-state commands with a snap transition and lead blocks |
| 30 | "Bit-identical when off" tests compare two new runs | holds. Baseline goldens captured before any core edit (WP-06 step 0) |

Seam names kept. Changed: config field `reserved_1_3` -> `output_downmix`; new seam S13; `BinauralInfo` gains `kernelCap` / `kernelPeak`;
`DeviceStats` gains `infoRefreshMaxNs`; variant 3 gains flag `Snap`; O11 default flipped.
