// What a built-in output backend found out about its device (design.md 2.2, CONTRACTS.md
// D-225, D-226, D-241..D-244).
//
// The backend maps the OS values with the pure tables of src/common/device_kind.cpp and publishes
// the result through PlatformOutputDevice::PublishDeviceInfo; compose (api) reads it with
// CurrentDeviceInfo and turns it into the public snd_output_device_info.
//
// Rule of every table: a value that is not in a table is UNKNOWN (kind 0, transport 0, mask 0); the
// form of a device is never inferred. BLUETOOTH and EXTERNAL_DAC are connection classes: what is
// behind them (headphones, speakers, a headset) is not known.
#ifndef SND_PLATFORM_DEVICE_INFO_HPP
#define SND_PLATFORM_DEVICE_INFO_HPP

#include <cstddef>
#include <cstdint>

#include "snd/types.h"

namespace snd::platform {

// Number of SND_DEVICE_KIND_* values (UNKNOWN .. VIRTUAL) and SND_DEVICE_TRANSPORT_* values.
inline constexpr std::uint32_t kDeviceKindCount = 18;
inline constexpr std::uint32_t kDeviceTransportCount = 14;
static_assert(kDeviceKindCount == SND_DEVICE_KIND_VIRTUAL + 1u, "kinds");
static_assert(kDeviceTransportCount == SND_DEVICE_TRANSPORT_VIRTUAL + 1u, "transports");

// Internal flag (never public): the OS mask had bits outside SND_SPEAKER_MASK_DEFINED, so the
// layout is OTHER whatever the defined bits say. Compose strips it before the info leaves the
// runtime.
inline constexpr std::uint32_t kDeviceInfoMaskUndefined = 0x80000000u;

// Default-initialised to all zero (= unknown, name "").
struct alignas(8) DeviceInfo {
  std::uint32_t kind = 0;         // SND_DEVICE_KIND_*
  std::uint32_t transport = 0;    // SND_DEVICE_TRANSPORT_*
  std::uint32_t speakerMask = 0;  // SND_SPEAKER_* bits only; 0 = unknown
  // SND_DEVICE_INFO_NAME_TRUNCATED | NAME_REPLACED | MULTIPLE_OUTPUTS and kDeviceInfoMaskUndefined
  // only.
  std::uint32_t flags = 0;
  char name[SND_DEVICE_NAME_BYTES] = {};  // sanitised UTF-8, NUL-terminated, zero-filled
};
static_assert(sizeof(DeviceInfo) == 144 && sizeof(DeviceInfo) % 8 == 0,
              "DeviceInfo layout (seam S1)");

// The four fields equal and all 128 name bytes equal.
bool SameDeviceInfo(const DeviceInfo& a, const DeviceInfo& b) noexcept;

// SND_SPEAKER_LAYOUT_* of a mask: the bed (without LFE and TOP_*) must match exactly; a set
// kDeviceInfoMaskUndefined in `flags` gives OTHER, mask 0 gives UNKNOWN.
std::uint32_t SpeakerLayoutFromMask(std::uint32_t mask, std::uint32_t flags) noexcept;
// Defined speaker bits set in `mask`.
std::uint32_t SpeakerCount(std::uint32_t mask) noexcept;

// Android (no Sonus backend: the host passes the raw values, snd_report_output_device with
// SND_DEVICE_RAW_ANDROID). `type` = AudioDeviceInfo.getType(); `mask` = an AudioFormat
// CHANNEL_OUT_* mask.
std::uint32_t KindFromAndroidDeviceType(std::int32_t type) noexcept;
std::uint32_t TransportFromAndroidDeviceType(std::int32_t type) noexcept;
// 0 when `mask` is 0 or uses the deprecated bits 0x1 / 0x2; ORs kDeviceInfoMaskUndefined into
// *flags (when not null) when `mask` has bits Sonus has no speaker for.
std::uint32_t SpeakerMaskFromAndroidChannelMask(std::uint32_t mask, std::uint32_t* flags) noexcept;

// Copies an untrusted OS / host device name: reads `in` up to the first NUL or `inBytes` bytes,
// writes all SND_DEVICE_NAME_BYTES bytes of `out` (strictly valid UTF-8 without controls, bidi
// controls or BOM, at most 127 bytes, NUL, zero fill) and returns SND_DEVICE_INFO_NAME_TRUNCATED /
// NAME_REPLACED flags. No allocation, no locale.
std::uint32_t SanitizeDeviceName(const char* in, std::size_t inBytes,
                                 char (&out)[SND_DEVICE_NAME_BYTES]) noexcept;

}  // namespace snd::platform

#endif  // SND_PLATFORM_DEVICE_INFO_HPP
