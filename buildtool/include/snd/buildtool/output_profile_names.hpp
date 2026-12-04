// Authoring names of the output-profile values (seam S11; bank format 2.2 OPRF, D-233 / D-234).
//
// Lower-camel names used by the project format (spec/interface/project-format.md "outputProfile")
// and by the authoring tool, each mapped to its contract value (snd/types.h). Plain constexpr
// tables: no allocation, no global state, usable at compile time.
#ifndef SND_BUILDTOOL_OUTPUT_PROFILE_NAMES_HPP
#define SND_BUILDTOOL_OUTPUT_PROFILE_NAMES_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "snd/types.h"

namespace snd::buildtool::output_profile {

struct NameValue {
  std::string_view name;
  std::uint32_t value;
};

// snd_device_kind (values 0..17).
inline constexpr NameValue kDeviceKinds[] = {
    {"unknown", SND_DEVICE_KIND_UNKNOWN},
    {"builtinSpeaker", SND_DEVICE_KIND_BUILTIN_SPEAKER},
    {"builtinEarpiece", SND_DEVICE_KIND_BUILTIN_EARPIECE},
    {"speakers", SND_DEVICE_KIND_SPEAKERS},
    {"headphones", SND_DEVICE_KIND_HEADPHONES},
    {"headset", SND_DEVICE_KIND_HEADSET},
    {"lineOut", SND_DEVICE_KIND_LINE_OUT},
    {"hdmi", SND_DEVICE_KIND_HDMI},
    {"spdif", SND_DEVICE_KIND_SPDIF},
    {"bluetooth", SND_DEVICE_KIND_BLUETOOTH},
    {"bluetoothHeadphones", SND_DEVICE_KIND_BLUETOOTH_HEADPHONES},
    {"bluetoothHeadset", SND_DEVICE_KIND_BLUETOOTH_HEADSET},
    {"bluetoothSpeaker", SND_DEVICE_KIND_BLUETOOTH_SPEAKER},
    {"externalDac", SND_DEVICE_KIND_EXTERNAL_DAC},
    {"network", SND_DEVICE_KIND_NETWORK},
    {"carAudio", SND_DEVICE_KIND_CAR_AUDIO},
    {"hearingAid", SND_DEVICE_KIND_HEARING_AID},
    {"virtual", SND_DEVICE_KIND_VIRTUAL},
};

// snd_device_transport (values 0..13).
inline constexpr NameValue kTransports[] = {
    {"unknown", SND_DEVICE_TRANSPORT_UNKNOWN},
    {"builtin", SND_DEVICE_TRANSPORT_BUILTIN},
    {"analog", SND_DEVICE_TRANSPORT_ANALOG},
    {"usb", SND_DEVICE_TRANSPORT_USB},
    {"bluetooth", SND_DEVICE_TRANSPORT_BLUETOOTH},
    {"bluetoothLe", SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
    {"hdmi", SND_DEVICE_TRANSPORT_HDMI},
    {"displayPort", SND_DEVICE_TRANSPORT_DISPLAYPORT},
    {"spdif", SND_DEVICE_TRANSPORT_SPDIF},
    {"thunderbolt", SND_DEVICE_TRANSPORT_THUNDERBOLT},
    {"firewire", SND_DEVICE_TRANSPORT_FIREWIRE},
    {"pci", SND_DEVICE_TRANSPORT_PCI},
    {"network", SND_DEVICE_TRANSPORT_NETWORK},
    {"virtual", SND_DEVICE_TRANSPORT_VIRTUAL},
};

// snd_speaker_layout (values 0..6).
inline constexpr NameValue kSpeakerLayouts[] = {
    {"unknown", SND_SPEAKER_LAYOUT_UNKNOWN},       {"mono", SND_SPEAKER_LAYOUT_MONO},
    {"stereo", SND_SPEAKER_LAYOUT_STEREO},         {"quad", SND_SPEAKER_LAYOUT_QUAD},
    {"surround5", SND_SPEAKER_LAYOUT_SURROUND_5},  {"surround7", SND_SPEAKER_LAYOUT_SURROUND_7},
    {"other", SND_SPEAKER_LAYOUT_OTHER},
};

// SND_SPATIAL_MODE_* (bank rows may say inherit).
inline constexpr NameValue kSpatialModes[] = {
    {"inherit", SND_SPATIAL_MODE_INHERIT},
    {"pan", SND_SPATIAL_MODE_PAN},
    {"binaural", SND_SPATIAL_MODE_BINAURAL},
};

// SND_LATENCY_POLICY_*.
inline constexpr NameValue kLatencyPolicies[] = {
    {"inherit", SND_LATENCY_POLICY_INHERIT},
    {"device", SND_LATENCY_POLICY_DEVICE},
    {"devicePlusOffset", SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET},
    {"offsetOnly", SND_LATENCY_POLICY_OFFSET_ONLY},
};

// SND_OUTPUT_STAGE_*.
inline constexpr NameValue kOutputStages[] = {
    {"inherit", SND_OUTPUT_STAGE_INHERIT},
    {"off", SND_OUTPUT_STAGE_OFF},
    {"compactSpeaker", SND_OUTPUT_STAGE_COMPACT_SPEAKER},
    {"television", SND_OUTPUT_STAGE_TELEVISION},
};

// Every table lists each value of its contract enumeration once, in value order (index == value).
template <std::size_t N>
constexpr bool DenseInValueOrder(const NameValue (&t)[N]) noexcept {
  for (std::size_t i = 0; i < N; ++i) {
    if (t[i].value != i) return false;
  }
  return true;
}
static_assert(sizeof(kDeviceKinds) / sizeof(kDeviceKinds[0]) == SND_DEVICE_KIND_VIRTUAL + 1u);
static_assert(sizeof(kTransports) / sizeof(kTransports[0]) == SND_DEVICE_TRANSPORT_VIRTUAL + 1u);
static_assert(sizeof(kSpeakerLayouts) / sizeof(kSpeakerLayouts[0]) == SND_SPEAKER_LAYOUT_OTHER + 1u);
static_assert(sizeof(kSpatialModes) / sizeof(kSpatialModes[0]) == SND_SPATIAL_MODE_BINAURAL + 1u);
static_assert(sizeof(kLatencyPolicies) / sizeof(kLatencyPolicies[0]) == SND_LATENCY_POLICY_OFFSET_ONLY + 1u);
static_assert(sizeof(kOutputStages) / sizeof(kOutputStages[0]) == SND_OUTPUT_STAGE_TELEVISION + 1u);
static_assert(DenseInValueOrder(kDeviceKinds) && DenseInValueOrder(kTransports) && DenseInValueOrder(kSpeakerLayouts) &&
              DenseInValueOrder(kSpatialModes) && DenseInValueOrder(kLatencyPolicies) && DenseInValueOrder(kOutputStages));
// Mask columns hold one bit per value (OPRF.kindMask / transportMask / layoutMask, D-221: values < 32).
static_assert(SND_DEVICE_KIND_VIRTUAL < 32u && SND_DEVICE_TRANSPORT_VIRTUAL < 32u && SND_SPEAKER_LAYOUT_OTHER < 32u);

// Value of `name` in table `t` (exact, case-sensitive match); false if the name is not in the table.
template <std::size_t N>
constexpr bool FindValue(const NameValue (&t)[N], std::string_view name, std::uint32_t* value) noexcept {
  for (const NameValue& e : t) {
    if (e.name == name) {
      if (value != nullptr) *value = e.value;
      return true;
    }
  }
  return false;
}
// Name of `value` in table `t`; empty if the value is not in the table (a newer value).
template <std::size_t N>
constexpr std::string_view NameOf(const NameValue (&t)[N], std::uint32_t value) noexcept {
  for (const NameValue& e : t) {
    if (e.value == value) return e.name;
  }
  return {};
}

constexpr bool FindDeviceKind(std::string_view n, std::uint32_t* v) noexcept { return FindValue(kDeviceKinds, n, v); }
constexpr bool FindTransport(std::string_view n, std::uint32_t* v) noexcept { return FindValue(kTransports, n, v); }
constexpr bool FindSpeakerLayout(std::string_view n, std::uint32_t* v) noexcept { return FindValue(kSpeakerLayouts, n, v); }
constexpr bool FindSpatialMode(std::string_view n, std::uint32_t* v) noexcept { return FindValue(kSpatialModes, n, v); }
constexpr bool FindLatencyPolicy(std::string_view n, std::uint32_t* v) noexcept { return FindValue(kLatencyPolicies, n, v); }
constexpr bool FindOutputStage(std::string_view n, std::uint32_t* v) noexcept { return FindValue(kOutputStages, n, v); }

constexpr std::string_view DeviceKindName(std::uint32_t v) noexcept { return NameOf(kDeviceKinds, v); }
constexpr std::string_view TransportName(std::uint32_t v) noexcept { return NameOf(kTransports, v); }
constexpr std::string_view SpeakerLayoutName(std::uint32_t v) noexcept { return NameOf(kSpeakerLayouts, v); }
constexpr std::string_view SpatialModeName(std::uint32_t v) noexcept { return NameOf(kSpatialModes, v); }
constexpr std::string_view LatencyPolicyName(std::uint32_t v) noexcept { return NameOf(kLatencyPolicies, v); }
constexpr std::string_view OutputStageName(std::uint32_t v) noexcept { return NameOf(kOutputStages, v); }

}  // namespace snd::buildtool::output_profile

#endif  // SND_BUILDTOOL_OUTPUT_PROFILE_NAMES_HPP
