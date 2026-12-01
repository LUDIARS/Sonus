// snd_create's configuration check (A15-3, CONTRACTS.md D-91). Pure functions.
//
// NormalizeConfig copies the caller's snd_config into a full current-layout
// config:
//   - contract_version: the major must equal SND_CONTRACT_VERSION_MAJOR, else
//     SND_ERR_VERSION_MISMATCH. A newer minor is accepted (its fields are a
//     longer tail that this runtime ignores).
//   - struct_size (D-91, D-220): the 1.0 layout (ends before max_voice_channels),
//     the 1.1 layout (before max_buses), the first 1.2 layout (before
//     file_system_root, D-102 / D-103), the 1.2-host layout (before
//     max_voice_effects; its sizeof), the layout before 1.3 (1.2-host + stage-3
//     fields, before output_profile_mode; its sizeof) and this one or longer are
//     accepted; the 1.0 layout is the smallest. The 1.2-host and pre-1.3 layouts
//     are recognised by their sizeof (tail padding included) and only the bytes up
//     to their last field are copied, because the next field starts inside that
//     padding. The stage-3 intermediate layout (voice-effect fields only, 400 on
//     LP64) was never published. Any other struct_size (inside a field, smaller
//     than 1.0) is SND_ERR_VERSION_MISMATCH. The fields a shorter struct does not
//     have get the defaults of snd_config_init ("struct_size の補完": a 1.0 caller
//     gets the 1.1 and 1.2 defaults, a 1.1 caller the 1.2 defaults, a first-1.2
//     caller the host defaults: no file_system_root, SND_OUTPUT_PLATFORM), except
//     three 1.3 fields: every shorter layout gets output_profile_mode
//     SND_OUTPUT_PROFILE_OFF, max_binaural_voices 0 and output_downmix 0, so its
//     sound is that of the runtime before 1.3 (F13).
//   - the result has struct_size = sizeof(snd_config) and the current version.
// ValidateConfig then checks what snd_create itself must refuse before anything
// is allocated (SND_ERR_INVALID_ARGUMENT):
//   max_voice_channels 1..SND_MAX_CHANNELS; max_pitch_ratio finite and in
//   [1, SND_MAX_PITCH_RATIO] (NaN / infinities / < 1 / > 32); the 1.2
//   capacities 1..65535; plugin tables (count > 0 needs a pointer, at most 32 each);
//   max_registered_threads 1..63 when the live link runs (it takes one more);
//   1.2 (D-102, D-103): output_kind is SND_OUTPUT_PLATFORM / SILENT / MANUAL, and
//   PLATFORM when a game device is given; file_system_root of at most 2046 bytes.
//   1.3 (D-228, D-232, D-236): output_profile_mode <= SND_OUTPUT_PROFILE_OFF;
//   output_profile_transition_ms finite and in [0, 10000]; max_binaural_voices <=
//   65535; binaural_quality <= SND_BINAURAL_QUALITY_PINNA; output_downmix 0 or 1.
//   (A root together with a game file system is refused by snd_create itself, which
//   sees the file_system argument.)
// Everything else (rates, block size, voice counts, arenas ...) is checked by
// core::System::Create with the same error.
#ifndef SND_API_COMPOSE_CONFIG_CHECK_HPP
#define SND_API_COMPOSE_CONFIG_CHECK_HPP

#include <cstddef>
#include <cstdint>

#include "snd/config.h"

namespace snd::compose {

// Sizes of the earlier layouts (prefixes of snd_config).
inline constexpr std::size_t kConfigSize10 = offsetof(snd_config, max_voice_channels);
inline constexpr std::size_t kConfigSize11 = offsetof(snd_config, max_buses);
// 1.2 as released (8c81f4e), before the host fields of D-102 / D-103.
inline constexpr std::size_t kConfigSize12 = offsetof(snd_config, file_system_root);
// The built-in file system's buffer for the root (io::DefaultFileSystem): length + NUL < this.
inline constexpr std::size_t kMaxFileSystemRootBytes = 2048;
static_assert(kConfigSize10 % 8 == 0 && kConfigSize11 % 8 == 0 && kConfigSize12 % 8 == 0,
              "layout prefixes end on 8-byte boundaries");
// The layout published before 1.3 (1.2 + host fields + stage-3 fields): where its last field ends ...
inline constexpr std::size_t kConfigEndPre13 = offsetof(snd_config, output_profile_mode);
// ... and the sizeof such a caller sends (tail padding up to the struct's alignment).
inline constexpr std::size_t kConfigSizePre13 =
    (kConfigEndPre13 + alignof(snd_config) - 1u) / alignof(snd_config) * alignof(snd_config);
static_assert(sizeof(snd_config) > kConfigSizePre13, "1.3 must be distinguishable from the layout before it");
// The 1.2 layout with the host fields (D-102 / D-103, before the stage-3 fields): same rule (request B-3; LP64: 380 / 384).
inline constexpr std::size_t kConfigEnd12Host = offsetof(snd_config, max_voice_effects);
inline constexpr std::size_t kConfigSize12Host =
    (kConfigEnd12Host + alignof(snd_config) - 1u) / alignof(snd_config) * alignof(snd_config);
static_assert(kConfigSize12 < kConfigSize12Host && kConfigSize12Host < kConfigSizePre13, "accepted layouts are distinct");

snd_result NormalizeConfig(const snd_config* in, snd_config* out) noexcept;
// `liveLink`: the live link will run (it needs one more registered thread).
snd_result ValidateConfig(const snd_config& c, bool liveLink) noexcept;
// True when this build runs the live link for `c` (Config.livelink.enabled and SND_LIVELINK=1).
bool LiveLinkWanted(const snd_config& c) noexcept;

}  // namespace snd::compose

#endif  // SND_API_COMPOSE_CONFIG_CHECK_HPP
