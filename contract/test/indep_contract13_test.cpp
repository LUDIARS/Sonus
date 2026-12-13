// Independent tests of contract 1.3 (WP-01; spec/handoff/device-adaptive-audio/FINAL.md §1.1-§1.6,
// CONTRACTS.md D-220..D-239). Written from FINAL.md and the WP-01 brief before reading the
// implementation's own tests; every expected value below is typed in from FINAL, never copied
// from the header.
//
// This one file is compiled in four ways (contract/test/CMakeLists.txt):
//  - as the C++20 test contract_indep13_test (everything below);
//  - a second time into the same executable through a generated wrapper that defines
//    INDEP13_SECOND_TU (sonus.hpp and commands.hpp in two translation units: ODR, one inline
//    definition);
//  - as C11 and as C++17 (INDEP13_HEADER_ONLY) with -Wconversion -Wsign-conversion -Wpedantic
//    -Werror, syntax only: snd/sonus.h must stay clean for C and C++17 games (FINAL §1.1).
// Properties:
//  P1 layouts of the four new structs (sizes and every offset, FINAL §1.1 / WP-01 brief).
//  P2 every 1.3 define value as listed in FINAL §1.1 (and every typedef is 32 bits).
//  P3 the 1.3 part of types.h has no define that FINAL does not list (runtime scan of the header).
//  P4 the C++ enum classes mirror the C values, PascalCase names, and have no enumerator FINAL does
//     not list and lack none (static checks + runtime scan of sonus.hpp).
//  P5 the frozen structs (snd_callbacks, snd_device_event, snd_output_device, snd_device_desc) keep
//     the 979a121 sizes and offsets (F1).
//  P6 function types of the eight declarations and of the C++ wrappers (FINAL §1.3, §1.4).
//  P7 snd_output_device_report_init / the Make* helpers (FINAL §1.1, §1.4).
//  P8 commands.hpp: variant constants, packing helpers (every bit field, masking), LiveOverrideKind,
//     notify::EventType::OutputProfile, ApplySnapshot unchanged (FINAL §1.5).
//  P9 LatencyOffsetCommand / LatencyOffsetOf: exact round trip of every probed double in [-1, 1]
//     (signed zeros, +-1, subnormals, a sweep of every exponent), the weight word always finite,
//     timeSeconds 0, reserved 4 (FINAL §1.5: "finite for every |x| <= 1").
//  P10 snd_config 1.3: field order / types / defaults in C and C++, ToC conversion, and on 64-bit
//      targets the last field ends at sizeof (FINAL §1.2: 404 + 5 x 4 = 424).

#include <stddef.h>
#include <stdint.h>

#include "snd/config.h"
#include "snd/sonus.h"
#include "snd/types.h"
#include "snd/version.h"

/* ---- P1 / P2 / P5: checks valid in C11 and C++ (SND_STATIC_ASSERT, version.h) ---- */

/* P1: snd_output_device_info, 184 bytes; offsets 0..36 u32, 40 double, 48, 52, name 56. */
SND_STATIC_ASSERT(sizeof(snd_output_device_info) == 184u, "info size");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, struct_size) == 0u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, kind) == 4u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, transport) == 8u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, speaker_layout) == 12u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, speaker_mask) == 16u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, speaker_count) == 20u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, channels) == 24u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, render_channels) == 28u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, sample_rate) == 32u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, flags) == 36u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, output_latency_seconds) == 40u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, change_count) == 48u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, source) == 52u, "info");
SND_STATIC_ASSERT(offsetof(snd_output_device_info, name) == 56u, "info");
SND_STATIC_ASSERT(sizeof(((snd_output_device_info*)0)->name) == 128u, "info name");

/* snd_output_device_report, 168 bytes; double at 32, name at 40. */
SND_STATIC_ASSERT(sizeof(snd_output_device_report) == 168u, "report size");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, struct_size) == 0u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, kind) == 4u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, transport) == 8u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, speaker_mask) == 12u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, raw_source) == 16u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, raw_type) == 20u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, raw_channel_mask) == 24u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, reserved) == 28u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, output_latency_seconds) == 32u, "report");
SND_STATIC_ASSERT(offsetof(snd_output_device_report, name) == 40u, "report");
SND_STATIC_ASSERT(sizeof(((snd_output_device_report*)0)->name) == 128u, "report name");

/* snd_output_profile_state, 96 bytes; u32 / float at 0..68, doubles at 72, 80, 88. */
SND_STATIC_ASSERT(sizeof(snd_output_profile_state) == 96u, "state size");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, struct_size) == 0u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, mode) == 4u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, source) == 8u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, profile) == 12u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, device_kind) == 16u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, device_transport) == 20u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, device_layout) == 24u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, device_channels) == 28u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, render_channels) == 32u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, snapshot) == 36u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, spatial_requested) == 40u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, spatial_effective) == 44u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, latency_policy) == 48u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, stage) == 52u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, stage_amount) == 56u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, transition_seconds) == 60u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, flags) == 64u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, change_count) == 68u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, device_latency_seconds) == 72u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, latency_offset_seconds) == 80u, "state");
SND_STATIC_ASSERT(offsetof(snd_output_profile_state, timing_latency_seconds) == 88u, "state");

/* snd_binaural_info, 40 bytes, ten 4-byte fields in the listed order. */
SND_STATIC_ASSERT(sizeof(snd_binaural_info) == 40u, "binaural size");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, struct_size) == 0u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, capacity) == 4u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, render_channels) == 8u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, path) == 12u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, requested) == 16u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, mode_weight) == 20u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, voice_limit) == 24u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, voices_binaural) == 28u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, voices_full) == 32u, "binaural");
SND_STATIC_ASSERT(offsetof(snd_binaural_info, quality) == 36u, "binaural");

/* P2: every typedef is 32 bits (D-221: fixed-width fields, no implicit padding). */
SND_STATIC_ASSERT(sizeof(snd_device_kind) == 4u && sizeof(snd_device_transport) == 4u &&
                      sizeof(snd_speaker_layout) == 4u && sizeof(snd_device_info_source) == 4u &&
                      sizeof(snd_device_raw_source) == 4u && sizeof(snd_output_profile_mode) == 4u &&
                      sizeof(snd_spatial_mode) == 4u && sizeof(snd_latency_policy) == 4u &&
                      sizeof(snd_output_stage) == 4u && sizeof(snd_output_profile_source) == 4u &&
                      sizeof(snd_binaural_quality) == 4u,
                  "1.3 typedefs are 32-bit");

/* P2: the define values, typed in from FINAL §1.1. */
SND_STATIC_ASSERT(SND_DEVICE_KIND_UNKNOWN == 0u && SND_DEVICE_KIND_BUILTIN_SPEAKER == 1u &&
                      SND_DEVICE_KIND_BUILTIN_EARPIECE == 2u && SND_DEVICE_KIND_SPEAKERS == 3u &&
                      SND_DEVICE_KIND_HEADPHONES == 4u && SND_DEVICE_KIND_HEADSET == 5u &&
                      SND_DEVICE_KIND_LINE_OUT == 6u && SND_DEVICE_KIND_HDMI == 7u && SND_DEVICE_KIND_SPDIF == 8u &&
                      SND_DEVICE_KIND_BLUETOOTH == 9u && SND_DEVICE_KIND_BLUETOOTH_HEADPHONES == 10u &&
                      SND_DEVICE_KIND_BLUETOOTH_HEADSET == 11u && SND_DEVICE_KIND_BLUETOOTH_SPEAKER == 12u &&
                      SND_DEVICE_KIND_EXTERNAL_DAC == 13u && SND_DEVICE_KIND_NETWORK == 14u &&
                      SND_DEVICE_KIND_CAR_AUDIO == 15u && SND_DEVICE_KIND_HEARING_AID == 16u &&
                      SND_DEVICE_KIND_VIRTUAL == 17u,
                  "device kinds");
SND_STATIC_ASSERT(SND_DEVICE_TRANSPORT_UNKNOWN == 0u && SND_DEVICE_TRANSPORT_BUILTIN == 1u &&
                      SND_DEVICE_TRANSPORT_ANALOG == 2u && SND_DEVICE_TRANSPORT_USB == 3u &&
                      SND_DEVICE_TRANSPORT_BLUETOOTH == 4u && SND_DEVICE_TRANSPORT_BLUETOOTH_LE == 5u &&
                      SND_DEVICE_TRANSPORT_HDMI == 6u && SND_DEVICE_TRANSPORT_DISPLAYPORT == 7u &&
                      SND_DEVICE_TRANSPORT_SPDIF == 8u && SND_DEVICE_TRANSPORT_THUNDERBOLT == 9u &&
                      SND_DEVICE_TRANSPORT_FIREWIRE == 10u && SND_DEVICE_TRANSPORT_PCI == 11u &&
                      SND_DEVICE_TRANSPORT_NETWORK == 12u && SND_DEVICE_TRANSPORT_VIRTUAL == 13u,
                  "transports");
SND_STATIC_ASSERT(SND_SPEAKER_FRONT_LEFT == 0x1u && SND_SPEAKER_FRONT_RIGHT == 0x2u && SND_SPEAKER_FRONT_CENTER == 0x4u &&
                      SND_SPEAKER_LOW_FREQUENCY == 0x8u && SND_SPEAKER_BACK_LEFT == 0x10u &&
                      SND_SPEAKER_BACK_RIGHT == 0x20u && SND_SPEAKER_FRONT_LEFT_OF_CENTER == 0x40u &&
                      SND_SPEAKER_FRONT_RIGHT_OF_CENTER == 0x80u && SND_SPEAKER_BACK_CENTER == 0x100u &&
                      SND_SPEAKER_SIDE_LEFT == 0x200u && SND_SPEAKER_SIDE_RIGHT == 0x400u &&
                      SND_SPEAKER_TOP_CENTER == 0x800u && SND_SPEAKER_TOP_FRONT_LEFT == 0x1000u &&
                      SND_SPEAKER_TOP_FRONT_CENTER == 0x2000u && SND_SPEAKER_TOP_FRONT_RIGHT == 0x4000u &&
                      SND_SPEAKER_TOP_BACK_LEFT == 0x8000u && SND_SPEAKER_TOP_BACK_CENTER == 0x10000u &&
                      SND_SPEAKER_TOP_BACK_RIGHT == 0x20000u && SND_SPEAKER_MASK_DEFINED == 0x3FFFFu &&
                      SND_SPEAKER_MASK_TOP == 0x3F800u,
                  "speaker bits");
/* The two masks are what their names say: DEFINED = OR of the 18 positions, TOP = OR of the six TOP_*. */
SND_STATIC_ASSERT((SND_SPEAKER_FRONT_LEFT | SND_SPEAKER_FRONT_RIGHT | SND_SPEAKER_FRONT_CENTER | SND_SPEAKER_LOW_FREQUENCY |
                   SND_SPEAKER_BACK_LEFT | SND_SPEAKER_BACK_RIGHT | SND_SPEAKER_FRONT_LEFT_OF_CENTER |
                   SND_SPEAKER_FRONT_RIGHT_OF_CENTER | SND_SPEAKER_BACK_CENTER | SND_SPEAKER_SIDE_LEFT |
                   SND_SPEAKER_SIDE_RIGHT | SND_SPEAKER_TOP_CENTER | SND_SPEAKER_TOP_FRONT_LEFT |
                   SND_SPEAKER_TOP_FRONT_CENTER | SND_SPEAKER_TOP_FRONT_RIGHT | SND_SPEAKER_TOP_BACK_LEFT |
                   SND_SPEAKER_TOP_BACK_CENTER | SND_SPEAKER_TOP_BACK_RIGHT) == SND_SPEAKER_MASK_DEFINED,
                  "MASK_DEFINED");
SND_STATIC_ASSERT((SND_SPEAKER_TOP_CENTER | SND_SPEAKER_TOP_FRONT_LEFT | SND_SPEAKER_TOP_FRONT_CENTER |
                   SND_SPEAKER_TOP_FRONT_RIGHT | SND_SPEAKER_TOP_BACK_LEFT | SND_SPEAKER_TOP_BACK_CENTER |
                   SND_SPEAKER_TOP_BACK_RIGHT) == SND_SPEAKER_MASK_TOP,
                  "MASK_TOP");
SND_STATIC_ASSERT(SND_SPEAKER_LAYOUT_UNKNOWN == 0u && SND_SPEAKER_LAYOUT_MONO == 1u && SND_SPEAKER_LAYOUT_STEREO == 2u &&
                      SND_SPEAKER_LAYOUT_QUAD == 3u && SND_SPEAKER_LAYOUT_SURROUND_5 == 4u &&
                      SND_SPEAKER_LAYOUT_SURROUND_7 == 5u && SND_SPEAKER_LAYOUT_OTHER == 6u,
                  "layouts");
SND_STATIC_ASSERT(SND_DEVICE_INFO_SOURCE_NONE == 0u && SND_DEVICE_INFO_SOURCE_PLATFORM == 1u &&
                      SND_DEVICE_INFO_SOURCE_HOST == 2u,
                  "info sources");
SND_STATIC_ASSERT(SND_DEVICE_INFO_LOST == 0x1u && SND_DEVICE_INFO_NAME_TRUNCATED == 0x2u &&
                      SND_DEVICE_INFO_NAME_REPLACED == 0x4u && SND_DEVICE_INFO_HEIGHT_SPEAKERS == 0x8u &&
                      SND_DEVICE_INFO_MULTIPLE_OUTPUTS == 0x10u && SND_DEVICE_INFO_LATENCY_REPORTED == 0x20u,
                  "info flags");
SND_STATIC_ASSERT(SND_DEVICE_NAME_BYTES == 128u, "name bytes");
SND_STATIC_ASSERT(SND_DEVICE_RAW_NONE == 0u && SND_DEVICE_RAW_ANDROID == 1u, "raw sources");
SND_STATIC_ASSERT(SND_OUTPUT_PROFILE_AUTO == 0u && SND_OUTPUT_PROFILE_MANUAL == 1u && SND_OUTPUT_PROFILE_OFF == 2u,
                  "profile modes");
SND_STATIC_ASSERT(SND_SPATIAL_MODE_INHERIT == 0u && SND_SPATIAL_MODE_PAN == 1u && SND_SPATIAL_MODE_BINAURAL == 2u,
                  "spatial modes");
SND_STATIC_ASSERT(SND_LATENCY_POLICY_INHERIT == 0u && SND_LATENCY_POLICY_DEVICE == 1u &&
                      SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET == 2u && SND_LATENCY_POLICY_OFFSET_ONLY == 3u,
                  "latency policies");
SND_STATIC_ASSERT(SND_OUTPUT_STAGE_INHERIT == 0u && SND_OUTPUT_STAGE_OFF == 1u && SND_OUTPUT_STAGE_COMPACT_SPEAKER == 2u &&
                      SND_OUTPUT_STAGE_TELEVISION == 3u,
                  "stages");
SND_STATIC_ASSERT(SND_OUTPUT_PROFILE_SOURCE_NONE == 0u && SND_OUTPUT_PROFILE_SOURCE_BUILTIN == 1u &&
                      SND_OUTPUT_PROFILE_SOURCE_BANK == 2u,
                  "profile sources");
SND_STATIC_ASSERT(SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING == 0x1u && SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE == 0x2u &&
                      SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK == 0x4u &&
                      SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK == 0x8u && SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE == 0x10u &&
                      SND_OUTPUT_PROFILE_FLAG_TRANSITIONING == 0x20u && SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND == 0x40u,
                  "profile flags");
SND_STATIC_ASSERT(SND_BINAURAL_QUALITY_BASIC == 0u && SND_BINAURAL_QUALITY_PINNA == 1u, "binaural qualities");
SND_STATIC_ASSERT(SND_BINAURAL_PATH_NONE == 0u && SND_BINAURAL_PATH_VOICE == 1u && SND_BINAURAL_PATH_VIRTUALISER == 2u,
                  "binaural paths");
/* D-221: kinds, transports and layouts stay below 32 (they are used as mask bits). */
SND_STATIC_ASSERT(SND_DEVICE_KIND_VIRTUAL < 32u && SND_DEVICE_TRANSPORT_VIRTUAL < 32u && SND_SPEAKER_LAYOUT_OTHER < 32u,
                  "D-221");
/* 1.4 is additive (D-245 .. D-248): 1.3 or later. */
SND_STATIC_ASSERT(SND_CONTRACT_VERSION_MAJOR == 1 && SND_CONTRACT_VERSION_MINOR >= 3, "contract 1.3");

/* P5: frozen structs, sizes and offsets as at 979a121 (F1, FINAL §1.6). */
SND_STATIC_ASSERT(sizeof(snd_device_event) == 16u && offsetof(snd_device_event, channels) == 4u &&
                      offsetof(snd_device_event, sample_rate) == 8u && offsetof(snd_device_event, period_frames) == 12u,
                  "snd_device_event frozen");
SND_STATIC_ASSERT(sizeof(snd_device_desc) == 16u && offsetof(snd_device_desc, channels) == 4u &&
                      offsetof(snd_device_desc, period_frames) == 8u && offsetof(snd_device_desc, device_index) == 12u,
                  "snd_device_desc frozen");
SND_STATIC_ASSERT(sizeof(snd_callbacks) == 7u * sizeof(void*) && offsetof(snd_callbacks, on_end) == sizeof(void*) &&
                      offsetof(snd_callbacks, on_marker) == 2u * sizeof(void*) &&
                      offsetof(snd_callbacks, on_beat) == 3u * sizeof(void*) &&
                      offsetof(snd_callbacks, on_error) == 4u * sizeof(void*) &&
                      offsetof(snd_callbacks, on_bank_loaded) == 5u * sizeof(void*) &&
                      offsetof(snd_callbacks, on_log) == 6u * sizeof(void*),
                  "snd_callbacks frozen");
SND_STATIC_ASSERT(sizeof(snd_output_device) == 10u * sizeof(void*) && offsetof(snd_output_device, open) == sizeof(void*) &&
                      offsetof(snd_output_device, start) == 2u * sizeof(void*) &&
                      offsetof(snd_output_device, stop) == 3u * sizeof(void*) &&
                      offsetof(snd_output_device, close) == 4u * sizeof(void*) &&
                      offsetof(snd_output_device, period_frames) == 5u * sizeof(void*) &&
                      offsetof(snd_output_device, sample_rate) == 6u * sizeof(void*) &&
                      offsetof(snd_output_device, channels) == 7u * sizeof(void*) &&
                      offsetof(snd_output_device, output_latency_seconds) == 8u * sizeof(void*) &&
                      offsetof(snd_output_device, set_event_listener) == 9u * sizeof(void*),
                  "snd_output_device frozen");

/* The 1.3 config fields: five consecutive 4-byte fields at the end (FINAL §1.2). */
SND_STATIC_ASSERT(offsetof(snd_config, output_profile_transition_ms) == offsetof(snd_config, output_profile_mode) + 4u &&
                      offsetof(snd_config, max_binaural_voices) == offsetof(snd_config, output_profile_mode) + 8u &&
                      offsetof(snd_config, binaural_quality) == offsetof(snd_config, output_profile_mode) + 12u &&
                      offsetof(snd_config, output_downmix) == offsetof(snd_config, output_profile_mode) + 16u &&
                      offsetof(snd_config, output_profile_mode) == offsetof(snd_config, speed_of_sound) + 4u,
                  "1.3 config fields follow speed_of_sound in FINAL's order");
#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFu
/* LP64 / LLP64: pre-1.3 fields end at 404, 1.3 adds 5 x 4 = 424 = sizeof, no 1.3 field in tail padding. */
SND_STATIC_ASSERT(offsetof(snd_config, output_profile_mode) == 404u, "pre-1.3 end 404");
SND_STATIC_ASSERT(sizeof(snd_config) == 424u, "1.3 sizeof 424");
SND_STATIC_ASSERT(offsetof(snd_config, output_downmix) + 4u == sizeof(snd_config), "no tail padding");
SND_STATIC_ASSERT(offsetof(snd_config, max_voice_effects) == 380u, "1.2-host end 380");
#endif

#if !defined(__cplusplus) || defined(INDEP13_HEADER_ONLY)
/* ---- C11 / C++17 syntax check: use the inline functions so their bodies are diagnosed in this mode. ---- */
int indep13_header_only_use(void);
int indep13_header_only_use(void) {
  snd_output_device_report r;
  snd_config c;
  snd_output_device_report_init(&r);
  snd_output_device_report_init(NULL);
  snd_config_init(&c);
  return (int)(r.struct_size + c.output_downmix);
}
#elif defined(INDEP13_SECOND_TU)
/* ---- second translation unit of contract_indep13_test (ODR of sonus.hpp / commands.hpp) ---- */
#include "snd/internal/commands.hpp"
#include "snd/internal/notify.hpp"
#include "snd/sonus.hpp"

namespace indep13 {
using MakeInfoFn = snd::OutputDeviceInfo (*)() noexcept;
using MakeReportFn = snd::OutputDeviceReport (*)() noexcept;
using OffsetCmdFn = snd::cmd::ApplySnapshot (*)(double) noexcept;
using OffsetOfFn = double (*)(const snd::cmd::ApplySnapshot&) noexcept;
using MakeBinFn = snd::BinauralInfo (*)() noexcept;
struct SecondTu {
  MakeInfoFn makeInfo;
  MakeReportFn makeReport;
  OffsetCmdFn offsetCmd;
  OffsetOfFn offsetOf;
  MakeBinFn makeBinaural;
  std::uint32_t reportSize;
  double roundTrip;
};
SecondTu FromSecondTu() noexcept {
  return SecondTu{&snd::MakeOutputDeviceInfo, &snd::MakeOutputDeviceReport, &snd::cmd::LatencyOffsetCommand,
                  &snd::cmd::LatencyOffsetOf,  &snd::MakeBinauralInfo,         snd::MakeOutputDeviceReport().struct_size,
                  snd::cmd::LatencyOffsetOf(snd::cmd::LatencyOffsetCommand(-0.25))};
}
}  // namespace indep13
#else
/* ---- the C++20 test ---- */
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

#include "snd/internal/commands.hpp"
#include "snd/internal/notify.hpp"
#include "snd/sonus.hpp"
#include "snd/test/test.hpp"

namespace cmd = snd::cmd;

// Paths of the headers the scans read; CMake passes them (a build without them skips the scans).
#if !defined(INDEP13_TYPES_H)
#define INDEP13_TYPES_H nullptr
#endif
#if !defined(INDEP13_SONUS_HPP)
#define INDEP13_SONUS_HPP nullptr
#endif

namespace indep13 {
using MakeInfoFn = snd::OutputDeviceInfo (*)() noexcept;
using MakeReportFn = snd::OutputDeviceReport (*)() noexcept;
using OffsetCmdFn = snd::cmd::ApplySnapshot (*)(double) noexcept;
using OffsetOfFn = double (*)(const snd::cmd::ApplySnapshot&) noexcept;
using MakeBinFn = snd::BinauralInfo (*)() noexcept;
struct SecondTu {
  MakeInfoFn makeInfo;
  MakeReportFn makeReport;
  OffsetCmdFn offsetCmd;
  OffsetOfFn offsetOf;
  MakeBinFn makeBinaural;
  std::uint32_t reportSize;
  double roundTrip;
};
SecondTu FromSecondTu() noexcept;
}  // namespace indep13

namespace {

// ---- P4: enum mirrors (compile time). Names: PascalCase of the C suffix (FINAL §1.4). ----
template <class E>
constexpr std::uint32_t U(E e) {
  return static_cast<std::uint32_t>(e);
}
template <class E>
constexpr bool IsU32Enum = std::is_enum_v<E> && std::is_same_v<std::underlying_type_t<E>, std::uint32_t> &&
                           !std::is_convertible_v<E, std::uint32_t>;
static_assert(IsU32Enum<snd::DeviceKind> && IsU32Enum<snd::DeviceTransport> && IsU32Enum<snd::SpeakerLayout> &&
              IsU32Enum<snd::DeviceInfoSource> && IsU32Enum<snd::DeviceRawSource> &&
              IsU32Enum<snd::OutputProfileMode> && IsU32Enum<snd::SpatialMode> && IsU32Enum<snd::LatencyPolicy> &&
              IsU32Enum<snd::OutputStage> && IsU32Enum<snd::OutputProfileSource> &&
              IsU32Enum<snd::BinauralQuality> && IsU32Enum<snd::BinauralPath>);

using K = snd::DeviceKind;
static_assert(U(K::Unknown) == 0 && U(K::BuiltinSpeaker) == 1 && U(K::BuiltinEarpiece) == 2 && U(K::Speakers) == 3 &&
              U(K::Headphones) == 4 && U(K::Headset) == 5 && U(K::LineOut) == 6 && U(K::Hdmi) == 7 &&
              U(K::Spdif) == 8 && U(K::Bluetooth) == 9 && U(K::BluetoothHeadphones) == 10 &&
              U(K::BluetoothHeadset) == 11 && U(K::BluetoothSpeaker) == 12 && U(K::ExternalDac) == 13 &&
              U(K::Network) == 14 && U(K::CarAudio) == 15 && U(K::HearingAid) == 16 && U(K::Virtual) == 17);
using T = snd::DeviceTransport;
static_assert(U(T::Unknown) == 0 && U(T::Builtin) == 1 && U(T::Analog) == 2 && U(T::Usb) == 3 && U(T::Bluetooth) == 4 &&
              U(T::BluetoothLe) == 5 && U(T::Hdmi) == 6 && U(T::Displayport) == 7 && U(T::Spdif) == 8 &&
              U(T::Thunderbolt) == 9 && U(T::Firewire) == 10 && U(T::Pci) == 11 && U(T::Network) == 12 &&
              U(T::Virtual) == 13);
using L = snd::SpeakerLayout;
static_assert(U(L::Unknown) == 0 && U(L::Mono) == 1 && U(L::Stereo) == 2 && U(L::Quad) == 3 && U(L::Surround5) == 4 &&
              U(L::Surround7) == 5 && U(L::Other) == 6);
static_assert(U(snd::DeviceInfoSource::None) == 0 && U(snd::DeviceInfoSource::Platform) == 1 &&
              U(snd::DeviceInfoSource::Host) == 2);
static_assert(U(snd::DeviceRawSource::None) == 0 && U(snd::DeviceRawSource::Android) == 1);
static_assert(U(snd::OutputProfileMode::Auto) == 0 && U(snd::OutputProfileMode::Manual) == 1 &&
              U(snd::OutputProfileMode::Off) == 2);
static_assert(U(snd::SpatialMode::Inherit) == 0 && U(snd::SpatialMode::Pan) == 1 && U(snd::SpatialMode::Binaural) == 2);
static_assert(U(snd::LatencyPolicy::Inherit) == 0 && U(snd::LatencyPolicy::Device) == 1 &&
              U(snd::LatencyPolicy::DevicePlusOffset) == 2 && U(snd::LatencyPolicy::OffsetOnly) == 3);
static_assert(U(snd::OutputStage::Inherit) == 0 && U(snd::OutputStage::Off) == 1 &&
              U(snd::OutputStage::CompactSpeaker) == 2 && U(snd::OutputStage::Television) == 3);
static_assert(U(snd::OutputProfileSource::None) == 0 && U(snd::OutputProfileSource::Builtin) == 1 &&
              U(snd::OutputProfileSource::Bank) == 2);
static_assert(U(snd::BinauralQuality::Basic) == 0 && U(snd::BinauralQuality::Pinna) == 1);
static_assert(U(snd::BinauralPath::None) == 0 && U(snd::BinauralPath::Voice) == 1 &&
              U(snd::BinauralPath::Virtualiser) == 2);

// ---- aliases (FINAL §1.4) ----
static_assert(std::is_same_v<snd::OutputDeviceInfo, snd_output_device_info>);
static_assert(std::is_same_v<snd::OutputDeviceReport, snd_output_device_report>);
static_assert(std::is_same_v<snd::DeviceChangedFn, snd_device_changed_fn>);
static_assert(std::is_same_v<snd::OutputProfileState, snd_output_profile_state>);
static_assert(std::is_same_v<snd::BinauralInfo, snd_binaural_info>);
template <class S>
constexpr bool IsPod = std::is_trivially_copyable_v<S> && std::is_standard_layout_v<S> && std::is_trivially_default_constructible_v<S>;
static_assert(IsPod<snd_output_device_info> && IsPod<snd_output_device_report> && IsPod<snd_output_profile_state> &&
              IsPod<snd_binaural_info>);

// ---- P6: function types of the eight C declarations (FINAL §1.3) ----
static_assert(std::is_same_v<decltype(&snd_get_output_device_info),
                             snd_result(SND_CALL*)(const snd_system*, snd_output_device_info*)>);
static_assert(std::is_same_v<decltype(&snd_set_device_callback),
                             snd_result(SND_CALL*)(snd_system*, snd_device_changed_fn, void*)>);
static_assert(std::is_same_v<decltype(&snd_report_output_device),
                             snd_result(SND_CALL*)(snd_system*, const snd_output_device_report*)>);
static_assert(std::is_same_v<decltype(&snd_set_output_profile_mode),
                             snd_result(SND_CALL*)(snd_system*, snd_output_profile_mode)>);
static_assert(std::is_same_v<decltype(&snd_select_output_profile),
                             snd_result(SND_CALL*)(snd_system*, snd_device_kind, snd_id)>);
static_assert(std::is_same_v<decltype(&snd_set_output_latency_offset), snd_result(SND_CALL*)(snd_system*, double)>);
static_assert(std::is_same_v<decltype(&snd_get_output_profile_state),
                             snd_result(SND_CALL*)(const snd_system*, snd_output_profile_state*)>);
static_assert(std::is_same_v<decltype(&snd_get_binaural_info),
                             snd_result(SND_CALL*)(const snd_system*, snd_binaural_info*)>);
static_assert(std::is_same_v<snd_device_changed_fn, void(SND_CALL*)(void*, const snd_output_device_info*)>);

// C++ wrappers (FINAL §1.4): Result, the C++ enums as parameters, profile defaulted to 0.
static_assert(std::is_same_v<decltype(&snd::GetOutputDeviceInfo),
                             snd::Result (*)(const snd::System*, snd::OutputDeviceInfo*) noexcept>);
static_assert(std::is_same_v<decltype(&snd::SetDeviceCallback),
                             snd::Result (*)(snd::System*, snd::DeviceChangedFn, void*) noexcept>);
static_assert(std::is_same_v<decltype(&snd::ReportOutputDevice),
                             snd::Result (*)(snd::System*, const snd::OutputDeviceReport*) noexcept>);
static_assert(std::is_same_v<decltype(&snd::SetOutputProfileMode),
                             snd::Result (*)(snd::System*, snd::OutputProfileMode) noexcept>);
static_assert(std::is_same_v<decltype(&snd::SelectOutputProfile),
                             snd::Result (*)(snd::System*, snd::DeviceKind, snd::Id) noexcept>);
static_assert(std::is_same_v<decltype(&snd::SetOutputLatencyOffset), snd::Result (*)(snd::System*, double) noexcept>);
static_assert(std::is_same_v<decltype(&snd::GetOutputProfileState),
                             snd::Result (*)(const snd::System*, snd::OutputProfileState*) noexcept>);
static_assert(std::is_same_v<decltype(&snd::GetBinauralInfo),
                             snd::Result (*)(const snd::System*, snd::BinauralInfo*) noexcept>);
// SelectOutputProfile's profile has a default argument.
static_assert(std::is_same_v<decltype(snd::SelectOutputProfile(nullptr, snd::DeviceKind::Unknown)), snd::Result>);

// ---- P10: config fields (FINAL §1.2) ----
static_assert(std::is_same_v<decltype(snd_config::output_profile_mode), snd_output_profile_mode>);
static_assert(std::is_same_v<decltype(snd_config::output_profile_transition_ms), float>);
static_assert(std::is_same_v<decltype(snd_config::max_binaural_voices), std::uint32_t>);
static_assert(std::is_same_v<decltype(snd_config::binaural_quality), snd_binaural_quality>);
static_assert(std::is_same_v<decltype(snd_config::output_downmix), std::uint32_t>);
static_assert(std::is_same_v<decltype(snd::Config::outputProfileMode), snd::OutputProfileMode>);
static_assert(std::is_same_v<decltype(snd::Config::outputProfileTransitionMs), float>);
static_assert(std::is_same_v<decltype(snd::Config::maxBinauralVoices), std::uint32_t>);
static_assert(std::is_same_v<decltype(snd::Config::binauralQuality), snd::BinauralQuality>);
static_assert(std::is_same_v<decltype(snd::Config::outputDownmix), std::uint32_t>);

// ---- P8: commands.hpp / notify.hpp (FINAL §1.5) ----
static_assert(cmd::kSnapshotVariantMask == 0xFFu);
static_assert(cmd::kSnapshotVariantOutputDevice == 2u && cmd::kSnapshotVariantOutputMode == 3u &&
              cmd::kSnapshotVariantLatencyOffset == 4u);
static_assert(cmd::kOutputModeFlagSelect == 1u && cmd::kOutputModeFlagFreeze == 2u && cmd::kOutputModeFlagSnap == 4u);
static_assert(std::is_same_v<std::underlying_type_t<cmd::LiveOverrideKind>, std::uint32_t>);
static_assert(U(cmd::LiveOverrideKind::Param) == 0 && U(cmd::LiveOverrideKind::MusicState) == 1 &&
              U(cmd::LiveOverrideKind::Switch) == 2 && U(cmd::LiveOverrideKind::OutputDevice) == 3);
static_assert(static_cast<unsigned>(snd::notify::EventType::OutputProfile) == 10u);
static_assert(static_cast<unsigned>(snd::notify::EventType::ReservationLate) == 9u);  // the one before stays
static_assert(sizeof(cmd::ApplySnapshot) == 16u && offsetof(cmd::ApplySnapshot, snapshot) == 0u &&
              offsetof(cmd::ApplySnapshot, weight) == 4u && offsetof(cmd::ApplySnapshot, timeSeconds) == 8u &&
              offsetof(cmd::ApplySnapshot, reserved) == 12u);
static_assert(noexcept(cmd::LatencyOffsetCommand(0.0)) && noexcept(cmd::LatencyOffsetOf(cmd::ApplySnapshot{})));
static_assert(std::is_same_v<decltype(&cmd::LatencyOffsetCommand), cmd::ApplySnapshot (*)(double) noexcept>);
static_assert(std::is_same_v<decltype(&cmd::LatencyOffsetOf), double (*)(const cmd::ApplySnapshot&) noexcept>);
// The three packers are constexpr (usable in constant expressions); FINAL §1.5 / WP-01 brief bit positions.
static_assert(cmd::OutputDeviceReserved(5, 4, 6) == 0x06040502u);
static_assert(cmd::OutputModeReserved(1, 7, 1) == 0x01070103u);
static_assert(cmd::PackOutputDevice(10, 4, 2, 2) == 0x0202040Au);

// ---- helpers ----
std::uint64_t Bits(double d) { return std::bit_cast<std::uint64_t>(d); }

// Round trip one value through a command copied byte by byte (the arena copies commands with memcpy).
void CheckOffsetRoundTrip(double x) {
  const cmd::ApplySnapshot c = cmd::LatencyOffsetCommand(x);
  unsigned char raw[sizeof(c)];
  std::memcpy(raw, &c, sizeof(c));
  cmd::ApplySnapshot copy;
  std::memcpy(&copy, raw, sizeof(copy));
  const double back = cmd::LatencyOffsetOf(copy);
  SND_CHECK_MSG(Bits(back) == Bits(x), "x %.17g (0x%016llx) -> 0x%016llx", x, static_cast<unsigned long long>(Bits(x)),
                static_cast<unsigned long long>(Bits(back)));
  SND_CHECK_MSG(std::isfinite(c.weight), "weight of %.17g is not finite", x);
  SND_CHECK_MSG(std::bit_cast<std::uint32_t>(c.timeSeconds) == 0u, "timeSeconds of %.17g", x);  // +0.0f exactly
  SND_CHECK_EQ(c.reserved, cmd::kSnapshotVariantLatencyOffset);
  SND_CHECK_EQ(c.reserved & cmd::kSnapshotVariantMask, 4u);
  // The words are the documented halves: snapshot = low 32 bits, weight = high 32 bits.
  SND_CHECK_EQ(static_cast<std::uint64_t>(c.snapshot), Bits(x) & 0xFFFFFFFFull);
  SND_CHECK_EQ(static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(c.weight)), Bits(x) >> 32);
  // The same result via the copy assignment / a float that went through a register.
  volatile float w = c.weight;
  cmd::ApplySnapshot viaReg{c.snapshot, w, 0.0f, c.reserved};
  SND_CHECK(Bits(cmd::LatencyOffsetOf(viaReg)) == Bits(x));
}

const char* HeaderPath(const char* p) { return p; }

std::string ReadFile(const char* path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return std::string();
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

struct Expected {
  const char* name;
  std::uint32_t value;
  const char* cppEnum;   // enum class that mirrors it, nullptr = flag / constant only
  const char* cppName;   // its enumerator
};

// Every 1.3 define of types.h, typed in from FINAL §1.1 (with the C++ names of §1.4).
const Expected kExpected[] = {
    {"SND_DEVICE_KIND_UNKNOWN", 0, "DeviceKind", "Unknown"},
    {"SND_DEVICE_KIND_BUILTIN_SPEAKER", 1, "DeviceKind", "BuiltinSpeaker"},
    {"SND_DEVICE_KIND_BUILTIN_EARPIECE", 2, "DeviceKind", "BuiltinEarpiece"},
    {"SND_DEVICE_KIND_SPEAKERS", 3, "DeviceKind", "Speakers"},
    {"SND_DEVICE_KIND_HEADPHONES", 4, "DeviceKind", "Headphones"},
    {"SND_DEVICE_KIND_HEADSET", 5, "DeviceKind", "Headset"},
    {"SND_DEVICE_KIND_LINE_OUT", 6, "DeviceKind", "LineOut"},
    {"SND_DEVICE_KIND_HDMI", 7, "DeviceKind", "Hdmi"},
    {"SND_DEVICE_KIND_SPDIF", 8, "DeviceKind", "Spdif"},
    {"SND_DEVICE_KIND_BLUETOOTH", 9, "DeviceKind", "Bluetooth"},
    {"SND_DEVICE_KIND_BLUETOOTH_HEADPHONES", 10, "DeviceKind", "BluetoothHeadphones"},
    {"SND_DEVICE_KIND_BLUETOOTH_HEADSET", 11, "DeviceKind", "BluetoothHeadset"},
    {"SND_DEVICE_KIND_BLUETOOTH_SPEAKER", 12, "DeviceKind", "BluetoothSpeaker"},
    {"SND_DEVICE_KIND_EXTERNAL_DAC", 13, "DeviceKind", "ExternalDac"},
    {"SND_DEVICE_KIND_NETWORK", 14, "DeviceKind", "Network"},
    {"SND_DEVICE_KIND_CAR_AUDIO", 15, "DeviceKind", "CarAudio"},
    {"SND_DEVICE_KIND_HEARING_AID", 16, "DeviceKind", "HearingAid"},
    {"SND_DEVICE_KIND_VIRTUAL", 17, "DeviceKind", "Virtual"},
    {"SND_DEVICE_TRANSPORT_UNKNOWN", 0, "DeviceTransport", "Unknown"},
    {"SND_DEVICE_TRANSPORT_BUILTIN", 1, "DeviceTransport", "Builtin"},
    {"SND_DEVICE_TRANSPORT_ANALOG", 2, "DeviceTransport", "Analog"},
    {"SND_DEVICE_TRANSPORT_USB", 3, "DeviceTransport", "Usb"},
    {"SND_DEVICE_TRANSPORT_BLUETOOTH", 4, "DeviceTransport", "Bluetooth"},
    {"SND_DEVICE_TRANSPORT_BLUETOOTH_LE", 5, "DeviceTransport", "BluetoothLe"},
    {"SND_DEVICE_TRANSPORT_HDMI", 6, "DeviceTransport", "Hdmi"},
    {"SND_DEVICE_TRANSPORT_DISPLAYPORT", 7, "DeviceTransport", "Displayport"},
    {"SND_DEVICE_TRANSPORT_SPDIF", 8, "DeviceTransport", "Spdif"},
    {"SND_DEVICE_TRANSPORT_THUNDERBOLT", 9, "DeviceTransport", "Thunderbolt"},
    {"SND_DEVICE_TRANSPORT_FIREWIRE", 10, "DeviceTransport", "Firewire"},
    {"SND_DEVICE_TRANSPORT_PCI", 11, "DeviceTransport", "Pci"},
    {"SND_DEVICE_TRANSPORT_NETWORK", 12, "DeviceTransport", "Network"},
    {"SND_DEVICE_TRANSPORT_VIRTUAL", 13, "DeviceTransport", "Virtual"},
    {"SND_SPEAKER_FRONT_LEFT", 0x1, nullptr, nullptr},
    {"SND_SPEAKER_FRONT_RIGHT", 0x2, nullptr, nullptr},
    {"SND_SPEAKER_FRONT_CENTER", 0x4, nullptr, nullptr},
    {"SND_SPEAKER_LOW_FREQUENCY", 0x8, nullptr, nullptr},
    {"SND_SPEAKER_BACK_LEFT", 0x10, nullptr, nullptr},
    {"SND_SPEAKER_BACK_RIGHT", 0x20, nullptr, nullptr},
    {"SND_SPEAKER_FRONT_LEFT_OF_CENTER", 0x40, nullptr, nullptr},
    {"SND_SPEAKER_FRONT_RIGHT_OF_CENTER", 0x80, nullptr, nullptr},
    {"SND_SPEAKER_BACK_CENTER", 0x100, nullptr, nullptr},
    {"SND_SPEAKER_SIDE_LEFT", 0x200, nullptr, nullptr},
    {"SND_SPEAKER_SIDE_RIGHT", 0x400, nullptr, nullptr},
    {"SND_SPEAKER_TOP_CENTER", 0x800, nullptr, nullptr},
    {"SND_SPEAKER_TOP_FRONT_LEFT", 0x1000, nullptr, nullptr},
    {"SND_SPEAKER_TOP_FRONT_CENTER", 0x2000, nullptr, nullptr},
    {"SND_SPEAKER_TOP_FRONT_RIGHT", 0x4000, nullptr, nullptr},
    {"SND_SPEAKER_TOP_BACK_LEFT", 0x8000, nullptr, nullptr},
    {"SND_SPEAKER_TOP_BACK_CENTER", 0x10000, nullptr, nullptr},
    {"SND_SPEAKER_TOP_BACK_RIGHT", 0x20000, nullptr, nullptr},
    {"SND_SPEAKER_MASK_DEFINED", 0x3FFFF, nullptr, nullptr},
    {"SND_SPEAKER_MASK_TOP", 0x3F800, nullptr, nullptr},
    {"SND_SPEAKER_LAYOUT_UNKNOWN", 0, "SpeakerLayout", "Unknown"},
    {"SND_SPEAKER_LAYOUT_MONO", 1, "SpeakerLayout", "Mono"},
    {"SND_SPEAKER_LAYOUT_STEREO", 2, "SpeakerLayout", "Stereo"},
    {"SND_SPEAKER_LAYOUT_QUAD", 3, "SpeakerLayout", "Quad"},
    {"SND_SPEAKER_LAYOUT_SURROUND_5", 4, "SpeakerLayout", "Surround5"},
    {"SND_SPEAKER_LAYOUT_SURROUND_7", 5, "SpeakerLayout", "Surround7"},
    {"SND_SPEAKER_LAYOUT_OTHER", 6, "SpeakerLayout", "Other"},
    {"SND_DEVICE_INFO_SOURCE_NONE", 0, "DeviceInfoSource", "None"},
    {"SND_DEVICE_INFO_SOURCE_PLATFORM", 1, "DeviceInfoSource", "Platform"},
    {"SND_DEVICE_INFO_SOURCE_HOST", 2, "DeviceInfoSource", "Host"},
    {"SND_DEVICE_INFO_LOST", 0x1, nullptr, nullptr},
    {"SND_DEVICE_INFO_NAME_TRUNCATED", 0x2, nullptr, nullptr},
    {"SND_DEVICE_INFO_NAME_REPLACED", 0x4, nullptr, nullptr},
    {"SND_DEVICE_INFO_HEIGHT_SPEAKERS", 0x8, nullptr, nullptr},
    {"SND_DEVICE_INFO_MULTIPLE_OUTPUTS", 0x10, nullptr, nullptr},
    {"SND_DEVICE_INFO_LATENCY_REPORTED", 0x20, nullptr, nullptr},
    {"SND_DEVICE_NAME_BYTES", 128, nullptr, nullptr},
    {"SND_DEVICE_RAW_NONE", 0, "DeviceRawSource", "None"},
    {"SND_DEVICE_RAW_ANDROID", 1, "DeviceRawSource", "Android"},
    {"SND_OUTPUT_PROFILE_AUTO", 0, "OutputProfileMode", "Auto"},
    {"SND_OUTPUT_PROFILE_MANUAL", 1, "OutputProfileMode", "Manual"},
    {"SND_OUTPUT_PROFILE_OFF", 2, "OutputProfileMode", "Off"},
    {"SND_SPATIAL_MODE_INHERIT", 0, "SpatialMode", "Inherit"},
    {"SND_SPATIAL_MODE_PAN", 1, "SpatialMode", "Pan"},
    {"SND_SPATIAL_MODE_BINAURAL", 2, "SpatialMode", "Binaural"},
    {"SND_LATENCY_POLICY_INHERIT", 0, "LatencyPolicy", "Inherit"},
    {"SND_LATENCY_POLICY_DEVICE", 1, "LatencyPolicy", "Device"},
    {"SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET", 2, "LatencyPolicy", "DevicePlusOffset"},
    {"SND_LATENCY_POLICY_OFFSET_ONLY", 3, "LatencyPolicy", "OffsetOnly"},
    {"SND_OUTPUT_STAGE_INHERIT", 0, "OutputStage", "Inherit"},
    {"SND_OUTPUT_STAGE_OFF", 1, "OutputStage", "Off"},
    {"SND_OUTPUT_STAGE_COMPACT_SPEAKER", 2, "OutputStage", "CompactSpeaker"},
    {"SND_OUTPUT_STAGE_TELEVISION", 3, "OutputStage", "Television"},
    {"SND_OUTPUT_PROFILE_SOURCE_NONE", 0, "OutputProfileSource", "None"},
    {"SND_OUTPUT_PROFILE_SOURCE_BUILTIN", 1, "OutputProfileSource", "Builtin"},
    {"SND_OUTPUT_PROFILE_SOURCE_BANK", 2, "OutputProfileSource", "Bank"},
    {"SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING", 0x1, nullptr, nullptr},
    {"SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE", 0x2, nullptr, nullptr},
    {"SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK", 0x4, nullptr, nullptr},
    {"SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK", 0x8, nullptr, nullptr},
    {"SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE", 0x10, nullptr, nullptr},
    {"SND_OUTPUT_PROFILE_FLAG_TRANSITIONING", 0x20, nullptr, nullptr},
    {"SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND", 0x40, nullptr, nullptr},
    {"SND_BINAURAL_QUALITY_BASIC", 0, "BinauralQuality", "Basic"},
    {"SND_BINAURAL_QUALITY_PINNA", 1, "BinauralQuality", "Pinna"},
    {"SND_BINAURAL_PATH_NONE", 0, "BinauralPath", "None"},
    {"SND_BINAURAL_PATH_VOICE", 1, "BinauralPath", "Voice"},
    {"SND_BINAURAL_PATH_VIRTUALISER", 2, "BinauralPath", "Virtualiser"},
};

const char* const kEnumNames[] = {"DeviceKind",  "DeviceTransport",     "SpeakerLayout",   "DeviceInfoSource",
                                  "DeviceRawSource", "OutputProfileMode", "SpatialMode",     "LatencyPolicy",
                                  "OutputStage", "OutputProfileSource", "BinauralQuality", "BinauralPath"};

bool StartsWithAny(const std::string& s) {
  for (const char* p : {"SND_DEVICE_", "SND_SPEAKER_", "SND_OUTPUT_", "SND_SPATIAL_", "SND_LATENCY_", "SND_BINAURAL_"}) {
    if (s.rfind(p, 0) == 0) return true;
  }
  return false;
}

}  // namespace

// P1 at run time too (some checks above are compile time; this one reports the numbers).
SND_TEST(IndepContract13, NewStructSizes) {
  SND_CHECK_EQ(sizeof(snd_output_device_info), 184u);
  SND_CHECK_EQ(sizeof(snd_output_device_report), 168u);
  SND_CHECK_EQ(sizeof(snd_output_profile_state), 96u);
  SND_CHECK_EQ(sizeof(snd_binaural_info), 40u);
  // FINAL §1.3: "struct_size < 184 / 168 / 96 / 40" thresholds equal the sizes.
  SND_CHECK_EQ(alignof(snd_output_device_info), 8u);
  SND_CHECK_EQ(alignof(snd_binaural_info), 4u);
}

// P3: no define in types.h with a 1.3 prefix that FINAL does not list; each listed one present with its value.
SND_TEST(IndepContract13, TypesHeaderDefinesAreExactlyFinals) {
  const char* const path = HeaderPath(INDEP13_TYPES_H);
  if (path == nullptr) {
    std::puts("INDEP13_TYPES_H not defined: header scan skipped");
    return;
  }
  const std::string text = ReadFile(path);
  SND_REQUIRE(!text.empty());
  std::map<std::string, std::uint32_t> found;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    std::istringstream ls(line);
    std::string hash, name, value;
    ls >> hash;
    if (hash != "#define") continue;
    ls >> name >> value;
    if (!StartsWithAny(name)) continue;
    SND_CHECK_MSG(!value.empty() && value.back() == 'u', "%s: value '%s' without the u suffix", name.c_str(),
                  value.c_str());
    found[name] = static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 0));
  }
  std::set<std::string> expected;
  for (const Expected& e : kExpected) {
    expected.insert(e.name);
    const auto it = found.find(e.name);
    SND_CHECK_MSG(it != found.end(), "%s missing from types.h", e.name);
    if (it != found.end()) SND_CHECK_MSG(it->second == e.value, "%s = %u, FINAL %u", e.name, it->second, e.value);
  }
  for (const auto& [name, v] : found) {
    SND_CHECK_MSG(expected.count(name) == 1u, "types.h defines %s = %u, which FINAL §1.1 does not list", name.c_str(), v);
  }
  SND_CHECK_EQ(found.size(), sizeof(kExpected) / sizeof(kExpected[0]));
}

// P4: every enumerator of the twelve enum classes is `Name = SND_X` with the expected pair, and every C constant of
// that family has one (no missing, no extra).
SND_TEST(IndepContract13, EnumMirrorsAreComplete) {
  const char* const path = HeaderPath(INDEP13_SONUS_HPP);
  if (path == nullptr) {
    std::puts("INDEP13_SONUS_HPP not defined: header scan skipped");
    return;
  }
  const std::string text = ReadFile(path);
  SND_REQUIRE(!text.empty());
  for (const char* en : kEnumNames) {
    const std::string head = std::string("enum class ") + en + " : std::uint32_t {";
    const std::size_t at = text.find(head);
    SND_CHECK_MSG(at != std::string::npos, "enum class %s : std::uint32_t not found", en);
    if (at == std::string::npos) continue;
    const std::size_t end = text.find("};", at);
    const std::string body = text.substr(at + head.size(), end - at - head.size());
    std::set<std::string> got;  // "CppName=SND_NAME"
    std::istringstream in(body);
    std::string line;
    while (std::getline(in, line)) {
      std::string compact;
      for (char ch : line) {
        if (ch != ' ' && ch != ',' && ch != '\r') compact.push_back(ch);
      }
      if (compact.empty() || compact.rfind("//", 0) == 0) continue;
      got.insert(compact);
    }
    std::set<std::string> want;
    for (const Expected& e : kExpected) {
      if (e.cppEnum != nullptr && std::strcmp(e.cppEnum, en) == 0) want.insert(std::string(e.cppName) + "=" + e.name);
    }
    for (const std::string& w : want) SND_CHECK_MSG(got.count(w) == 1u, "%s lacks %s", en, w.c_str());
    for (const std::string& g : got) SND_CHECK_MSG(want.count(g) == 1u, "%s has unexpected '%s'", en, g.c_str());
  }
}

// P7: snd_output_device_report_init over a dirty struct; NULL is a no-op.
SND_TEST(IndepContract13, ReportInitFillsEveryByte) {
  for (const int fill : {0x00, 0xA5, 0xFF}) {
    snd_output_device_report r;
    std::memset(&r, fill, sizeof(r));
    snd_output_device_report_init(&r);
    SND_CHECK_EQ(r.struct_size, 168u);
    SND_CHECK_EQ(r.kind, 0u);
    SND_CHECK_EQ(r.transport, 0u);
    SND_CHECK_EQ(r.speaker_mask, 0u);
    SND_CHECK_EQ(r.raw_source, 0u);
    SND_CHECK_EQ(r.raw_type, 0);
    SND_CHECK_EQ(r.raw_channel_mask, 0u);
    SND_CHECK_EQ(r.reserved, 0u);
    SND_CHECK(Bits(r.output_latency_seconds) == Bits(-1.0));
    for (std::size_t i = 0; i < sizeof(r.name); ++i) SND_CHECK_EQ(static_cast<int>(r.name[i]), 0);
    // Every byte other than struct_size and the latency is zero (no padding left dirty).
    const auto* b = reinterpret_cast<const unsigned char*>(&r);
    for (std::size_t i = 4; i < 32; ++i) SND_CHECK_EQ(static_cast<int>(b[i]), 0);
    for (std::size_t i = 40; i < sizeof(r); ++i) SND_CHECK_EQ(static_cast<int>(b[i]), 0);
  }
  snd_output_device_report_init(nullptr);  // must not crash
}

// P7: the C++ Make* helpers: struct_size = sizeof, everything else zero; the report equals report_init.
SND_TEST(IndepContract13, MakeHelpers) {
  const auto zeroAfterSize = [](const void* p, std::size_t n) {
    const auto* b = static_cast<const unsigned char*>(p);
    for (std::size_t i = 4; i < n; ++i) {
      if (b[i] != 0) return false;
    }
    return true;
  };
  const snd::OutputDeviceInfo info = snd::MakeOutputDeviceInfo();
  SND_CHECK_EQ(info.struct_size, 184u);
  SND_CHECK(zeroAfterSize(&info, sizeof(info)));
  const snd::OutputProfileState st = snd::MakeOutputProfileState();
  SND_CHECK_EQ(st.struct_size, 96u);
  SND_CHECK(zeroAfterSize(&st, sizeof(st)));
  const snd::BinauralInfo bi = snd::MakeBinauralInfo();
  SND_CHECK_EQ(bi.struct_size, 40u);
  SND_CHECK(zeroAfterSize(&bi, sizeof(bi)));
  const snd::OutputDeviceReport rep = snd::MakeOutputDeviceReport();
  snd_output_device_report ref;
  std::memset(&ref, 0x5A, sizeof(ref));
  snd_output_device_report_init(&ref);
  SND_CHECK(std::memcmp(&rep, &ref, sizeof(ref)) == 0);
  SND_CHECK_EQ(rep.struct_size, 168u);
  SND_CHECK(rep.output_latency_seconds == -1.0);
}

// P8: packing helpers put each argument in its byte, mask the rest away, never touch the variant byte.
SND_TEST(IndepContract13, PackingHelpersBitFields) {
  // Fixed vectors typed from the brief.
  SND_CHECK_EQ(cmd::OutputDeviceReserved(5, 4, 6), 0x06040502u);
  SND_CHECK_EQ(cmd::PackOutputDevice(10, 4, 2, 2), 0x0202040Au);
  SND_CHECK_EQ(cmd::OutputDeviceReserved(0, 0, 0), 2u);
  SND_CHECK_EQ(cmd::OutputModeReserved(0, 0, 0), 3u);
  SND_CHECK_EQ(cmd::PackOutputDevice(0, 0, 0, 0), 0u);
  SND_CHECK_EQ(cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HEADPHONES,
                                       cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagSnap),
               0x05040103u);
  // Values above 8 bits are masked, not carried into the next byte / the variant.
  SND_CHECK_EQ(cmd::OutputDeviceReserved(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu), 0xFFFFFF02u);
  SND_CHECK_EQ(cmd::OutputDeviceReserved(0x100u, 0x100u, 0x100u), 2u);
  SND_CHECK_EQ(cmd::OutputModeReserved(0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu), 0xFFFFFF03u);
  SND_CHECK_EQ(cmd::PackOutputDevice(0x1FFu, 0x2FEu, 0x3FDu, 0x4FCu), 0xFCFDFEFFu);
  std::mt19937 rng(0x13);
  for (int i = 0; i < 20000; ++i) {
    const std::uint32_t a = rng(), b = rng(), c = rng(), d = rng();
    const std::uint32_t dev = cmd::OutputDeviceReserved(a, b, c);
    SND_CHECK_EQ(dev & cmd::kSnapshotVariantMask, cmd::kSnapshotVariantOutputDevice);
    SND_CHECK_EQ((dev >> 8) & 0xFFu, a & 0xFFu);
    SND_CHECK_EQ((dev >> 16) & 0xFFu, b & 0xFFu);
    SND_CHECK_EQ(dev >> 24, c & 0xFFu);
    SND_CHECK(dev != 1u);  // never the D-165 action transition (whole field == 1)
    const std::uint32_t mode = cmd::OutputModeReserved(a, b, c);
    SND_CHECK_EQ(mode & cmd::kSnapshotVariantMask, cmd::kSnapshotVariantOutputMode);
    SND_CHECK_EQ((mode >> 8) & 0xFFu, a & 0xFFu);
    SND_CHECK_EQ((mode >> 16) & 0xFFu, b & 0xFFu);
    SND_CHECK_EQ(mode >> 24, c & 0xFFu);
    const std::uint32_t pk = cmd::PackOutputDevice(a, b, c, d);
    SND_CHECK_EQ(pk & 0xFFu, a & 0xFFu);
    SND_CHECK_EQ((pk >> 8) & 0xFFu, b & 0xFFu);
    SND_CHECK_EQ((pk >> 16) & 0xFFu, c & 0xFFu);
    SND_CHECK_EQ(pk >> 24, d & 0xFFu);
  }
  // Every legal device value fits its byte losslessly (D-221: < 32; channels up to SND_MAX_CHANNELS).
  for (std::uint32_t k = 0; k <= SND_DEVICE_KIND_VIRTUAL; ++k) {
    for (std::uint32_t t = 0; t <= SND_DEVICE_TRANSPORT_VIRTUAL; ++t) {
      for (std::uint32_t l = 0; l <= SND_SPEAKER_LAYOUT_OTHER; ++l) {
        const std::uint32_t pk = cmd::PackOutputDevice(k, t, l, 8u);
        SND_CHECK_EQ(pk, k | (t << 8) | (l << 16) | (8u << 24));
      }
    }
  }
}

// P9: the latency offset survives as the exact double; the weight word is a finite float for |x| <= 1.
SND_TEST(IndepContract13, LatencyOffsetRoundTripSpecials) {
  const double specials[] = {0.0,
                             -0.0,
                             1.0,
                             -1.0,
                             0.5,
                             -0.5,
                             0.1,
                             -0.1,
                             1e-9,
                             -1e-9,
                             0.04 + 0.1,
                             std::nextafter(1.0, 0.0),
                             std::nextafter(-1.0, 0.0),
                             std::numeric_limits<double>::min(),           // smallest normal
                             -std::numeric_limits<double>::min(),
                             std::numeric_limits<double>::denorm_min(),    // smallest subnormal: high word 0
                             -std::numeric_limits<double>::denorm_min(),
                             std::nextafter(std::numeric_limits<double>::min(), 0.0),  // largest subnormal
                             -std::nextafter(std::numeric_limits<double>::min(), 0.0),
                             std::bit_cast<double>(0x000FFFFF00000000ull),  // high word = float subnormal pattern
                             std::bit_cast<double>(0x0000000100000000ull),  // high word = float denorm_min pattern
                             std::bit_cast<double>(0x800FFFFFFFFFFFFFull),
                             std::bit_cast<double>(0x3FF0000000000000ull),
                             std::bit_cast<double>(0x00000000FFFFFFFFull),  // low word all ones
                             std::bit_cast<double>(0x3FEFFFFFFFFFFFFFull)};
  for (const double x : specials) CheckOffsetRoundTrip(x);
}

SND_TEST(IndepContract13, LatencyOffsetRoundTripExponentSweep) {
  // Every binary exponent a double in [-1, 1] can have (subnormals: -1074..-1023, normals: -1022..0), both signs,
  // the lowest / highest / a random mantissa each.
  std::mt19937_64 rng(0xD0B1E);
  std::uint64_t checked = 0;
  for (std::uint64_t e = 0; e <= 0x3FFu; ++e) {
    for (const std::uint64_t sign : {0ull, 1ull}) {
      const std::uint64_t mants[] = {0ull, 1ull, 0xFFFFFFFFFFFFFull, rng() & 0xFFFFFFFFFFFFFull,
                                     rng() & 0xFFFFFFFFFFFFFull};
      for (const std::uint64_t m : mants) {
        const std::uint64_t bits = (sign << 63) | (e << 52) | m;
        const double x = std::bit_cast<double>(bits);
        if (!(std::fabs(x) <= 1.0)) continue;  // exponent 0x3FF with a mantissa != 0 is above 1
        CheckOffsetRoundTrip(x);
        ++checked;
      }
    }
  }
  SND_CHECK(checked > 10000u);
  // Uniform randoms in [-1, 1].
  std::uniform_real_distribution<double> u(-1.0, 1.0);
  for (int i = 0; i < 100000; ++i) CheckOffsetRoundTrip(u(rng));
  // Small magnitudes (all decades down to the subnormals).
  for (int e = 0; e >= -1074; --e) {
    const double x = std::ldexp(1.0, e);
    CheckOffsetRoundTrip(x);
    CheckOffsetRoundTrip(-x);
  }
}

// P10: the 1.3 config defaults in C, in C++, and through the C++ -> C conversion (FINAL §1.2).
SND_TEST(IndepContract13, ConfigDefaultsAndParity) {
  snd_config c;
  std::memset(&c, 0xEE, sizeof(c));
  snd_config_init(&c);
  SND_CHECK_EQ(c.struct_size, static_cast<std::uint32_t>(sizeof(snd_config)));
  SND_CHECK_EQ(c.contract_version, static_cast<std::uint32_t>(SND_CONTRACT_VERSION));  // 1.3, 1.4 since D-245
  SND_CHECK_EQ(c.output_profile_mode, 0u);  // AUTO
  SND_CHECK(c.output_profile_transition_ms == 250.0f);
  SND_CHECK_EQ(c.max_binaural_voices, 16u);
  SND_CHECK_EQ(c.binaural_quality, 1u);  // PINNA
  SND_CHECK_EQ(c.output_downmix, 1u);
  const snd::Config cpp{};
  SND_CHECK(cpp.outputProfileMode == snd::OutputProfileMode::Auto);
  SND_CHECK(cpp.outputProfileTransitionMs == 250.0f);
  SND_CHECK_EQ(cpp.maxBinauralVoices, 16u);
  SND_CHECK(cpp.binauralQuality == snd::BinauralQuality::Pinna);
  SND_CHECK_EQ(cpp.outputDownmix, 1u);
  // Non-default values convert field by field.
  snd::Config v{};
  v.outputProfileMode = snd::OutputProfileMode::Manual;
  v.outputProfileTransitionMs = 1234.5f;
  v.maxBinauralVoices = 65535u;
  v.binauralQuality = snd::BinauralQuality::Basic;
  v.outputDownmix = 0u;
  snd_config out;
  snd_config_init(&out);
  snd::detail::ToC(v, &out);
  SND_CHECK_EQ(out.output_profile_mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK(out.output_profile_transition_ms == 1234.5f);
  SND_CHECK_EQ(out.max_binaural_voices, 65535u);
  SND_CHECK_EQ(out.binaural_quality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(out.output_downmix, 0u);
  // The stage-3 neighbours are not disturbed by the conversion of the new fields.
  SND_CHECK(out.speed_of_sound == 343.0f);
  SND_CHECK(out.doppler_factor == 1.0f);
}

// ODR: the inline functions of sonus.hpp / commands.hpp have one address and one behaviour across the two TUs.
SND_TEST(IndepContract13, HeadersInTwoTranslationUnits) {
  const indep13::SecondTu s = indep13::FromSecondTu();
  SND_CHECK(s.makeInfo == static_cast<indep13::MakeInfoFn>(&snd::MakeOutputDeviceInfo));
  SND_CHECK(s.makeReport == static_cast<indep13::MakeReportFn>(&snd::MakeOutputDeviceReport));
  SND_CHECK(s.offsetCmd == static_cast<indep13::OffsetCmdFn>(&cmd::LatencyOffsetCommand));
  SND_CHECK(s.offsetOf == static_cast<indep13::OffsetOfFn>(&cmd::LatencyOffsetOf));
  SND_CHECK(s.makeBinaural == static_cast<indep13::MakeBinFn>(&snd::MakeBinauralInfo));
  SND_CHECK_EQ(s.reportSize, 168u);
  SND_CHECK(s.roundTrip == -0.25);
}

#endif
