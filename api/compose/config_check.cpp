// snd_create's configuration check (config_check.hpp).
#include "config_check.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace snd::compose {

namespace {

// Bytes of the caller's struct to copy for a struct_size, 0 = not an accepted layout.
// 1.0, 1.1 and the first 1.2 end on their last field; the 1.2-host and pre-1.3 layouts
// are recognised by their sizeof, whose tail padding holds the start of the next field.
std::size_t ConfigBytesToCopy(std::size_t size) noexcept {
  if (size >= sizeof(snd_config)) return sizeof(snd_config);  // this version or a newer minor
  if (size == kConfigSize10 || size == kConfigSize11 || size == kConfigSize12) return size;
  if (size == kConfigSize12Host) return kConfigEnd12Host;
  if (size == kConfigSizePre13) return kConfigEndPre13;
  return 0u;
}

}  // namespace

snd_result NormalizeConfig(const snd_config* in, snd_config* out) noexcept {
  if (in == nullptr || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  if ((in->contract_version >> 16) != SND_CONTRACT_VERSION_MAJOR) return SND_ERR_VERSION_MISMATCH;
  const std::size_t size = in->struct_size;
  const std::size_t copy = ConfigBytesToCopy(size);
  if (copy == 0u) return SND_ERR_VERSION_MISMATCH;
  snd_config_init(out);  // defaults for the fields a shorter struct does not have
  std::memcpy(static_cast<void*>(out), in, copy);
  if (size < sizeof(snd_config)) {
    // 1.3 (F13, D-220): a game built against an earlier header keeps the sound it had.
    out->output_profile_mode = SND_OUTPUT_PROFILE_OFF;
    out->max_binaural_voices = 0u;
    out->output_downmix = 0u;
  }
  out->struct_size = static_cast<std::uint32_t>(sizeof(snd_config));
  out->contract_version = SND_CONTRACT_VERSION;
#if !SND_LIVELINK
  out->livelink.enabled = 0u;  // ignored when built with SND_LIVELINK=0 (config.h)
#endif
  return SND_OK;
}

bool LiveLinkWanted(const snd_config& c) noexcept {
#if SND_LIVELINK
  return c.livelink.enabled != 0u;
#else
  (void)c;
  return false;
#endif
}

snd_result ValidateConfig(const snd_config& c, bool liveLink) noexcept {
  if (c.max_voice_channels == 0u || c.max_voice_channels > SND_MAX_CHANNELS) return SND_ERR_INVALID_ARGUMENT;
  if (!std::isfinite(c.max_pitch_ratio) || c.max_pitch_ratio < 1.0f || c.max_pitch_ratio > SND_MAX_PITCH_RATIO) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const std::uint32_t caps[] = {c.max_buses,        c.max_categories, c.max_snapshots,
                                c.max_limit_groups, c.max_param_defs, c.max_duck_rules};
  for (const std::uint32_t v : caps) {
    if (v == 0u || v > 0xFFFFu) return SND_ERR_INVALID_ARGUMENT;
  }
  if ((c.plugins.codec_count != 0u && c.plugins.codecs == nullptr) || c.plugins.codec_count > 32u) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  if ((c.plugins.effect_count != 0u && c.plugins.effects == nullptr) || c.plugins.effect_count > 32u) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  // 1.2 (D-102): a built-in device kind, and only without a game device.
  if (c.output_kind > SND_OUTPUT_MANUAL) return SND_ERR_INVALID_ARGUMENT;
  if (c.output.device != nullptr && c.output_kind != SND_OUTPUT_PLATFORM) return SND_ERR_INVALID_ARGUMENT;
  // 1.2 (D-103): the root fits the built-in file system (at most 2046 bytes + NUL).
  if (c.file_system_root != nullptr) {
    std::size_t n = 0;
    while (n < kMaxFileSystemRootBytes && c.file_system_root[n] != '\0') ++n;
    if (n + 1u >= kMaxFileSystemRootBytes) return SND_ERR_INVALID_ARGUMENT;  // as DefaultFileSystem::Init
  }
  // 1.3 (D-228, D-232, D-236).
  if (c.output_profile_mode > SND_OUTPUT_PROFILE_OFF) return SND_ERR_INVALID_ARGUMENT;
  // Below 0 on the bits (sign set, not -0), as core's create check: a negative subnormal compares equal
  // to 0 on a thread with DAZ on, and the verdict must not depend on the calling thread.
  if (!std::isfinite(c.output_profile_transition_ms) ||
      std::bit_cast<std::uint32_t>(c.output_profile_transition_ms) > 0x80000000u ||
      c.output_profile_transition_ms > 10000.0f) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  if (c.max_binaural_voices > 0xFFFFu) return SND_ERR_INVALID_ARGUMENT;
  if (c.binaural_quality > SND_BINAURAL_QUALITY_PINNA) return SND_ERR_INVALID_ARGUMENT;
  if (c.output_downmix > 1u) return SND_ERR_INVALID_ARGUMENT;
  if (c.max_registered_threads == 0u) return SND_ERR_INVALID_ARGUMENT;
  if (liveLink && c.max_registered_threads >= 64u) return SND_ERR_INVALID_ARGUMENT;  // core takes at most 64
  return SND_OK;
}

}  // namespace snd::compose
