// Contract 1.3 (CONTRACTS.md D-220 .. D-239): output device facts, output profiles,
// binaural rendering. The additions are present, the C and C++ views agree, the
// frozen structs are unchanged and the internal command variants round-trip.
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

#include "snd/internal/commands.hpp"
#include "snd/internal/notify.hpp"
#include "snd/sonus.hpp"
#include "snd/test/test.hpp"

namespace {

template <class E>
constexpr std::uint32_t U(E e) noexcept {
  return static_cast<std::uint32_t>(e);
}

}  // namespace

// 1.4 (D-245 .. D-248) is additive: 1.3 or later (contract14_test.cpp checks the exact version).
SND_TEST(Contract13, VersionIsAtLeastOnePointThree) {
  static_assert(SND_CONTRACT_VERSION_MAJOR == 1 && SND_CONTRACT_VERSION_MINOR >= 3);
  SND_CHECK(snd::kContractVersion >= ((1u << 16) | 3u));
}

// D-221: every C++ enumerator carries its C value; the "unknown / inherit / auto" values are 0.
SND_TEST(Contract13, EnumMirrorsCarryTheCValues) {
  using namespace snd;
  static_assert(U(DeviceKind::Unknown) == SND_DEVICE_KIND_UNKNOWN && SND_DEVICE_KIND_UNKNOWN == 0u);
  static_assert(U(DeviceKind::BuiltinSpeaker) == SND_DEVICE_KIND_BUILTIN_SPEAKER && SND_DEVICE_KIND_BUILTIN_SPEAKER == 1u);
  static_assert(U(DeviceKind::BuiltinEarpiece) == SND_DEVICE_KIND_BUILTIN_EARPIECE && SND_DEVICE_KIND_BUILTIN_EARPIECE == 2u);
  static_assert(U(DeviceKind::Speakers) == SND_DEVICE_KIND_SPEAKERS && SND_DEVICE_KIND_SPEAKERS == 3u);
  static_assert(U(DeviceKind::Headphones) == SND_DEVICE_KIND_HEADPHONES && SND_DEVICE_KIND_HEADPHONES == 4u);
  static_assert(U(DeviceKind::Headset) == SND_DEVICE_KIND_HEADSET && SND_DEVICE_KIND_HEADSET == 5u);
  static_assert(U(DeviceKind::LineOut) == SND_DEVICE_KIND_LINE_OUT && SND_DEVICE_KIND_LINE_OUT == 6u);
  static_assert(U(DeviceKind::Hdmi) == SND_DEVICE_KIND_HDMI && SND_DEVICE_KIND_HDMI == 7u);
  static_assert(U(DeviceKind::Spdif) == SND_DEVICE_KIND_SPDIF && SND_DEVICE_KIND_SPDIF == 8u);
  static_assert(U(DeviceKind::Bluetooth) == SND_DEVICE_KIND_BLUETOOTH && SND_DEVICE_KIND_BLUETOOTH == 9u);
  static_assert(U(DeviceKind::BluetoothHeadphones) == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES &&
                SND_DEVICE_KIND_BLUETOOTH_HEADPHONES == 10u);
  static_assert(U(DeviceKind::BluetoothHeadset) == SND_DEVICE_KIND_BLUETOOTH_HEADSET &&
                SND_DEVICE_KIND_BLUETOOTH_HEADSET == 11u);
  static_assert(U(DeviceKind::BluetoothSpeaker) == SND_DEVICE_KIND_BLUETOOTH_SPEAKER &&
                SND_DEVICE_KIND_BLUETOOTH_SPEAKER == 12u);
  static_assert(U(DeviceKind::ExternalDac) == SND_DEVICE_KIND_EXTERNAL_DAC && SND_DEVICE_KIND_EXTERNAL_DAC == 13u);
  static_assert(U(DeviceKind::Network) == SND_DEVICE_KIND_NETWORK && SND_DEVICE_KIND_NETWORK == 14u);
  static_assert(U(DeviceKind::CarAudio) == SND_DEVICE_KIND_CAR_AUDIO && SND_DEVICE_KIND_CAR_AUDIO == 15u);
  static_assert(U(DeviceKind::HearingAid) == SND_DEVICE_KIND_HEARING_AID && SND_DEVICE_KIND_HEARING_AID == 16u);
  static_assert(U(DeviceKind::Virtual) == SND_DEVICE_KIND_VIRTUAL && SND_DEVICE_KIND_VIRTUAL == 17u);

  static_assert(U(DeviceTransport::Unknown) == SND_DEVICE_TRANSPORT_UNKNOWN && SND_DEVICE_TRANSPORT_UNKNOWN == 0u);
  static_assert(U(DeviceTransport::Builtin) == SND_DEVICE_TRANSPORT_BUILTIN && SND_DEVICE_TRANSPORT_BUILTIN == 1u);
  static_assert(U(DeviceTransport::Analog) == SND_DEVICE_TRANSPORT_ANALOG && SND_DEVICE_TRANSPORT_ANALOG == 2u);
  static_assert(U(DeviceTransport::Usb) == SND_DEVICE_TRANSPORT_USB && SND_DEVICE_TRANSPORT_USB == 3u);
  static_assert(U(DeviceTransport::Bluetooth) == SND_DEVICE_TRANSPORT_BLUETOOTH && SND_DEVICE_TRANSPORT_BLUETOOTH == 4u);
  static_assert(U(DeviceTransport::BluetoothLe) == SND_DEVICE_TRANSPORT_BLUETOOTH_LE &&
                SND_DEVICE_TRANSPORT_BLUETOOTH_LE == 5u);
  static_assert(U(DeviceTransport::Hdmi) == SND_DEVICE_TRANSPORT_HDMI && SND_DEVICE_TRANSPORT_HDMI == 6u);
  static_assert(U(DeviceTransport::Displayport) == SND_DEVICE_TRANSPORT_DISPLAYPORT &&
                SND_DEVICE_TRANSPORT_DISPLAYPORT == 7u);
  static_assert(U(DeviceTransport::Spdif) == SND_DEVICE_TRANSPORT_SPDIF && SND_DEVICE_TRANSPORT_SPDIF == 8u);
  static_assert(U(DeviceTransport::Thunderbolt) == SND_DEVICE_TRANSPORT_THUNDERBOLT &&
                SND_DEVICE_TRANSPORT_THUNDERBOLT == 9u);
  static_assert(U(DeviceTransport::Firewire) == SND_DEVICE_TRANSPORT_FIREWIRE && SND_DEVICE_TRANSPORT_FIREWIRE == 10u);
  static_assert(U(DeviceTransport::Pci) == SND_DEVICE_TRANSPORT_PCI && SND_DEVICE_TRANSPORT_PCI == 11u);
  static_assert(U(DeviceTransport::Network) == SND_DEVICE_TRANSPORT_NETWORK && SND_DEVICE_TRANSPORT_NETWORK == 12u);
  static_assert(U(DeviceTransport::Virtual) == SND_DEVICE_TRANSPORT_VIRTUAL && SND_DEVICE_TRANSPORT_VIRTUAL == 13u);

  static_assert(U(SpeakerLayout::Unknown) == SND_SPEAKER_LAYOUT_UNKNOWN && SND_SPEAKER_LAYOUT_UNKNOWN == 0u);
  static_assert(U(SpeakerLayout::Mono) == SND_SPEAKER_LAYOUT_MONO && SND_SPEAKER_LAYOUT_MONO == 1u);
  static_assert(U(SpeakerLayout::Stereo) == SND_SPEAKER_LAYOUT_STEREO && SND_SPEAKER_LAYOUT_STEREO == 2u);
  static_assert(U(SpeakerLayout::Quad) == SND_SPEAKER_LAYOUT_QUAD && SND_SPEAKER_LAYOUT_QUAD == 3u);
  static_assert(U(SpeakerLayout::Surround5) == SND_SPEAKER_LAYOUT_SURROUND_5 && SND_SPEAKER_LAYOUT_SURROUND_5 == 4u);
  static_assert(U(SpeakerLayout::Surround7) == SND_SPEAKER_LAYOUT_SURROUND_7 && SND_SPEAKER_LAYOUT_SURROUND_7 == 5u);
  static_assert(U(SpeakerLayout::Other) == SND_SPEAKER_LAYOUT_OTHER && SND_SPEAKER_LAYOUT_OTHER == 6u);

  static_assert(U(DeviceInfoSource::None) == SND_DEVICE_INFO_SOURCE_NONE && SND_DEVICE_INFO_SOURCE_NONE == 0u);
  static_assert(U(DeviceInfoSource::Platform) == SND_DEVICE_INFO_SOURCE_PLATFORM &&
                SND_DEVICE_INFO_SOURCE_PLATFORM == 1u);
  static_assert(U(DeviceInfoSource::Host) == SND_DEVICE_INFO_SOURCE_HOST && SND_DEVICE_INFO_SOURCE_HOST == 2u);

  static_assert(U(DeviceRawSource::None) == SND_DEVICE_RAW_NONE && SND_DEVICE_RAW_NONE == 0u);
  static_assert(U(DeviceRawSource::Android) == SND_DEVICE_RAW_ANDROID && SND_DEVICE_RAW_ANDROID == 1u);

  static_assert(U(OutputProfileMode::Auto) == SND_OUTPUT_PROFILE_AUTO && SND_OUTPUT_PROFILE_AUTO == 0u);
  static_assert(U(OutputProfileMode::Manual) == SND_OUTPUT_PROFILE_MANUAL && SND_OUTPUT_PROFILE_MANUAL == 1u);
  static_assert(U(OutputProfileMode::Off) == SND_OUTPUT_PROFILE_OFF && SND_OUTPUT_PROFILE_OFF == 2u);

  static_assert(U(SpatialMode::Inherit) == SND_SPATIAL_MODE_INHERIT && SND_SPATIAL_MODE_INHERIT == 0u);
  static_assert(U(SpatialMode::Pan) == SND_SPATIAL_MODE_PAN && SND_SPATIAL_MODE_PAN == 1u);
  static_assert(U(SpatialMode::Binaural) == SND_SPATIAL_MODE_BINAURAL && SND_SPATIAL_MODE_BINAURAL == 2u);

  static_assert(U(LatencyPolicy::Inherit) == SND_LATENCY_POLICY_INHERIT && SND_LATENCY_POLICY_INHERIT == 0u);
  static_assert(U(LatencyPolicy::Device) == SND_LATENCY_POLICY_DEVICE && SND_LATENCY_POLICY_DEVICE == 1u);
  static_assert(U(LatencyPolicy::DevicePlusOffset) == SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET &&
                SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET == 2u);
  static_assert(U(LatencyPolicy::OffsetOnly) == SND_LATENCY_POLICY_OFFSET_ONLY && SND_LATENCY_POLICY_OFFSET_ONLY == 3u);

  static_assert(U(OutputStage::Inherit) == SND_OUTPUT_STAGE_INHERIT && SND_OUTPUT_STAGE_INHERIT == 0u);
  static_assert(U(OutputStage::Off) == SND_OUTPUT_STAGE_OFF && SND_OUTPUT_STAGE_OFF == 1u);
  static_assert(U(OutputStage::CompactSpeaker) == SND_OUTPUT_STAGE_COMPACT_SPEAKER &&
                SND_OUTPUT_STAGE_COMPACT_SPEAKER == 2u);
  static_assert(U(OutputStage::Television) == SND_OUTPUT_STAGE_TELEVISION && SND_OUTPUT_STAGE_TELEVISION == 3u);

  static_assert(U(OutputProfileSource::None) == SND_OUTPUT_PROFILE_SOURCE_NONE && SND_OUTPUT_PROFILE_SOURCE_NONE == 0u);
  static_assert(U(OutputProfileSource::Builtin) == SND_OUTPUT_PROFILE_SOURCE_BUILTIN &&
                SND_OUTPUT_PROFILE_SOURCE_BUILTIN == 1u);
  static_assert(U(OutputProfileSource::Bank) == SND_OUTPUT_PROFILE_SOURCE_BANK && SND_OUTPUT_PROFILE_SOURCE_BANK == 2u);

  static_assert(U(BinauralQuality::Basic) == SND_BINAURAL_QUALITY_BASIC && SND_BINAURAL_QUALITY_BASIC == 0u);
  static_assert(U(BinauralQuality::Pinna) == SND_BINAURAL_QUALITY_PINNA && SND_BINAURAL_QUALITY_PINNA == 1u);

  static_assert(U(BinauralPath::None) == SND_BINAURAL_PATH_NONE && SND_BINAURAL_PATH_NONE == 0u);
  static_assert(U(BinauralPath::Voice) == SND_BINAURAL_PATH_VOICE && SND_BINAURAL_PATH_VOICE == 1u);
  static_assert(U(BinauralPath::Virtualiser) == SND_BINAURAL_PATH_VIRTUALISER && SND_BINAURAL_PATH_VIRTUALISER == 2u);
  SND_CHECK(true);
}

// D-222: speaker bits = WAVEFORMATEXTENSIBLE; the two masks are the unions they claim.
SND_TEST(Contract13, SpeakerBitsAndMasks) {
  static_assert(SND_SPEAKER_FRONT_LEFT == 0x1u && SND_SPEAKER_FRONT_RIGHT == 0x2u && SND_SPEAKER_FRONT_CENTER == 0x4u);
  static_assert(SND_SPEAKER_LOW_FREQUENCY == 0x8u && SND_SPEAKER_BACK_LEFT == 0x10u && SND_SPEAKER_BACK_RIGHT == 0x20u);
  static_assert(SND_SPEAKER_FRONT_LEFT_OF_CENTER == 0x40u && SND_SPEAKER_FRONT_RIGHT_OF_CENTER == 0x80u);
  static_assert(SND_SPEAKER_BACK_CENTER == 0x100u && SND_SPEAKER_SIDE_LEFT == 0x200u && SND_SPEAKER_SIDE_RIGHT == 0x400u);
  static_assert(SND_SPEAKER_TOP_CENTER == 0x800u && SND_SPEAKER_TOP_FRONT_LEFT == 0x1000u);
  static_assert(SND_SPEAKER_TOP_FRONT_CENTER == 0x2000u && SND_SPEAKER_TOP_FRONT_RIGHT == 0x4000u);
  static_assert(SND_SPEAKER_TOP_BACK_LEFT == 0x8000u && SND_SPEAKER_TOP_BACK_CENTER == 0x10000u);
  static_assert(SND_SPEAKER_TOP_BACK_RIGHT == 0x20000u);
  static_assert(SND_SPEAKER_MASK_DEFINED == 0x3FFFFu && SND_SPEAKER_MASK_TOP == 0x3F800u);
  static_assert((SND_SPEAKER_TOP_CENTER | SND_SPEAKER_TOP_FRONT_LEFT | SND_SPEAKER_TOP_FRONT_CENTER |
                 SND_SPEAKER_TOP_FRONT_RIGHT | SND_SPEAKER_TOP_BACK_LEFT | SND_SPEAKER_TOP_BACK_CENTER |
                 SND_SPEAKER_TOP_BACK_RIGHT) == SND_SPEAKER_MASK_TOP);
  static_assert(SND_DEVICE_NAME_BYTES == 128u);
  static_assert(SND_DEVICE_INFO_LOST == 0x1u && SND_DEVICE_INFO_NAME_TRUNCATED == 0x2u &&
                SND_DEVICE_INFO_NAME_REPLACED == 0x4u && SND_DEVICE_INFO_HEIGHT_SPEAKERS == 0x8u &&
                SND_DEVICE_INFO_MULTIPLE_OUTPUTS == 0x10u && SND_DEVICE_INFO_LATENCY_REPORTED == 0x20u);
  static_assert(SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING == 0x1u && SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE == 0x2u &&
                SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK == 0x4u &&
                SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK == 0x8u && SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE == 0x10u &&
                SND_OUTPUT_PROFILE_FLAG_TRANSITIONING == 0x20u && SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND == 0x40u);
  SND_CHECK(true);
}

// D-223, D-236: the new PODs, their C++ aliases, sizes and offsets.
SND_TEST(Contract13, NewStructLayouts) {
  static_assert(std::is_same_v<snd::OutputDeviceInfo, snd_output_device_info>);
  static_assert(std::is_same_v<snd::OutputDeviceReport, snd_output_device_report>);
  static_assert(std::is_same_v<snd::DeviceChangedFn, snd_device_changed_fn>);
  static_assert(std::is_same_v<snd::OutputProfileState, snd_output_profile_state>);
  static_assert(std::is_same_v<snd::BinauralInfo, snd_binaural_info>);
  static_assert(std::is_trivially_copyable_v<snd_output_device_info> && std::is_standard_layout_v<snd_output_device_info>);
  static_assert(std::is_trivially_copyable_v<snd_output_device_report> &&
                std::is_standard_layout_v<snd_output_device_report>);
  static_assert(std::is_trivially_copyable_v<snd_output_profile_state> &&
                std::is_standard_layout_v<snd_output_profile_state>);
  static_assert(std::is_trivially_copyable_v<snd_binaural_info> && std::is_standard_layout_v<snd_binaural_info>);

  static_assert(sizeof(snd_output_device_info) == 184);
  static_assert(offsetof(snd_output_device_info, struct_size) == 0);
  static_assert(offsetof(snd_output_device_info, flags) == 36);
  static_assert(offsetof(snd_output_device_info, output_latency_seconds) == 40);
  static_assert(offsetof(snd_output_device_info, change_count) == 48);
  static_assert(offsetof(snd_output_device_info, source) == 52);
  static_assert(offsetof(snd_output_device_info, name) == 56);

  static_assert(sizeof(snd_output_device_report) == 168);
  static_assert(offsetof(snd_output_device_report, reserved) == 28);
  static_assert(offsetof(snd_output_device_report, output_latency_seconds) == 32);
  static_assert(offsetof(snd_output_device_report, name) == 40);

  static_assert(sizeof(snd_output_profile_state) == 96);
  static_assert(offsetof(snd_output_profile_state, change_count) == 68);
  static_assert(offsetof(snd_output_profile_state, device_latency_seconds) == 72);
  static_assert(offsetof(snd_output_profile_state, latency_offset_seconds) == 80);
  static_assert(offsetof(snd_output_profile_state, timing_latency_seconds) == 88);

  static_assert(sizeof(snd_binaural_info) == 40);
  static_assert(offsetof(snd_binaural_info, quality) == 36);

  const snd::OutputDeviceInfo i = snd::MakeOutputDeviceInfo();
  SND_CHECK_EQ(i.struct_size, 184u);
  SND_CHECK_EQ(i.kind, 0u);
  SND_CHECK_EQ(i.name[0], '\0');
  const snd::OutputProfileState s = snd::MakeOutputProfileState();
  SND_CHECK_EQ(s.struct_size, 96u);
  SND_CHECK_EQ(s.mode, 0u);
  const snd::BinauralInfo b = snd::MakeBinauralInfo();
  SND_CHECK_EQ(b.struct_size, 40u);
  SND_CHECK_EQ(b.capacity, 0u);
  const snd::OutputDeviceReport r = snd::MakeOutputDeviceReport();
  SND_CHECK_EQ(r.struct_size, 168u);
  SND_CHECK_EQ(r.output_latency_seconds, -1.0);
}

// F1: the frozen structs without a size field are byte-identical.
SND_TEST(Contract13, FrozenStructsUnchanged) {
  static_assert(sizeof(snd_device_event) == 16);
  static_assert(sizeof(snd_device_desc) == 16);
  static_assert(sizeof(snd_callbacks) == 7 * sizeof(void*));
  static_assert(offsetof(snd_callbacks, on_log) == 6 * sizeof(void*));
  static_assert(sizeof(snd_output_device) == 10 * sizeof(void*));
  SND_CHECK(true);
}

// The eight functions of 1.3 have exactly the declared types (unevaluated: no link).
SND_TEST(Contract13, FunctionTypes) {
  static_assert(std::is_same_v<decltype(&snd_get_output_device_info),
                               snd_result (*)(const snd_system*, snd_output_device_info*)>);
  static_assert(
      std::is_same_v<decltype(&snd_set_device_callback), snd_result (*)(snd_system*, snd_device_changed_fn, void*)>);
  static_assert(std::is_same_v<decltype(&snd_report_output_device),
                               snd_result (*)(snd_system*, const snd_output_device_report*)>);
  static_assert(
      std::is_same_v<decltype(&snd_set_output_profile_mode), snd_result (*)(snd_system*, snd_output_profile_mode)>);
  static_assert(
      std::is_same_v<decltype(&snd_select_output_profile), snd_result (*)(snd_system*, snd_device_kind, snd_id)>);
  static_assert(std::is_same_v<decltype(&snd_set_output_latency_offset), snd_result (*)(snd_system*, double)>);
  static_assert(std::is_same_v<decltype(&snd_get_output_profile_state),
                               snd_result (*)(const snd_system*, snd_output_profile_state*)>);
  static_assert(
      std::is_same_v<decltype(&snd_get_binaural_info), snd_result (*)(const snd_system*, snd_binaural_info*)>);
  static_assert(std::is_same_v<snd_device_changed_fn, void (*)(void*, const snd_output_device_info*)>);
  SND_CHECK(true);
}

SND_TEST(Contract13, ReportInit) {
  snd_output_device_report r;
  std::memset(&r, 0xA5, sizeof(r));
  snd_output_device_report_init(&r);
  SND_CHECK_EQ(r.struct_size, 168u);
  SND_CHECK_EQ(r.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(r.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(r.speaker_mask, 0u);
  SND_CHECK_EQ(r.raw_source, SND_DEVICE_RAW_NONE);
  SND_CHECK_EQ(r.raw_type, 0);
  SND_CHECK_EQ(r.raw_channel_mask, 0u);
  SND_CHECK_EQ(r.reserved, 0u);
  SND_CHECK_EQ(r.output_latency_seconds, -1.0);
  std::uint32_t nonZero = 0;
  for (const char c : r.name) nonZero += c != '\0' ? 1u : 0u;
  SND_CHECK_EQ(nonZero, 0u);
  snd_output_device_report_init(nullptr);  // no-op
}

// D-220: the config's 1.3 fields, C defaults and C++ conversion.
SND_TEST(Contract13, ConfigFields) {
  snd_config c;
  snd_config_init(&c);
  SND_CHECK_EQ(c.output_profile_mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(c.output_profile_transition_ms, 250.0f);
  SND_CHECK_EQ(c.max_binaural_voices, 16u);
  SND_CHECK_EQ(c.binaural_quality, SND_BINAURAL_QUALITY_PINNA);
  SND_CHECK_EQ(c.output_downmix, 1u);
  static_assert(offsetof(snd_config, output_profile_mode) >= offsetof(snd_config, speed_of_sound) + sizeof(float));
#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFu
  static_assert(offsetof(snd_config, output_downmix) + 4 == sizeof(snd_config));
#endif
  snd::Config cpp;
  SND_CHECK(cpp.outputProfileMode == snd::OutputProfileMode::Auto);
  SND_CHECK(cpp.binauralQuality == snd::BinauralQuality::Pinna);
  cpp.outputProfileMode = snd::OutputProfileMode::Manual;
  cpp.outputProfileTransitionMs = 40.0f;
  cpp.maxBinauralVoices = 3u;
  cpp.binauralQuality = snd::BinauralQuality::Basic;
  cpp.outputDownmix = 0u;
  snd_config out;
  snd::detail::ToC(cpp, &out);
  SND_CHECK_EQ(out.output_profile_mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(out.output_profile_transition_ms, 40.0f);
  SND_CHECK_EQ(out.max_binaural_voices, 3u);
  SND_CHECK_EQ(out.binaural_quality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(out.output_downmix, 0u);
}

// D-229: internal command variants, live override kind, event type.
SND_TEST(Contract13, InternalVariants) {
  namespace cmd = snd::cmd;
  namespace notify = snd::notify;
  static_assert(cmd::kSnapshotVariantMask == 0xFFu);
  static_assert(cmd::kSnapshotVariantOutputDevice == 2u && cmd::kSnapshotVariantOutputMode == 3u &&
                cmd::kSnapshotVariantLatencyOffset == 4u);
  static_assert(cmd::kOutputModeFlagSelect == 1u && cmd::kOutputModeFlagFreeze == 2u && cmd::kOutputModeFlagSnap == 4u);
  static_assert(cmd::kOutputModeFlagNeutral == 8u);
  static_assert(std::has_single_bit(cmd::kOutputModeFlagSelect) && std::has_single_bit(cmd::kOutputModeFlagFreeze) &&
                std::has_single_bit(cmd::kOutputModeFlagSnap) && std::has_single_bit(cmd::kOutputModeFlagNeutral));
  static_assert((cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagFreeze | cmd::kOutputModeFlagSnap |
                 cmd::kOutputModeFlagNeutral) == 0xFu);  // distinct: four single bits cover four bits
  static_assert(cmd::OutputModeReserved(1, 0, cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagNeutral) == 0x09000103u);
  static_assert(cmd::OutputDeviceReserved(5, 4, 6) == 0x06040502u);
  static_assert(cmd::OutputModeReserved(1, 4, cmd::kOutputModeFlagSelect) == 0x01040103u);
  static_assert(cmd::PackOutputDevice(10, 4, 2, 2) == 0x0202040Au);
  static_assert(cmd::PackOutputDevice(0x1FF, 0, 0, 0) == 0xFFu);  // each field is 8 bits
  static_assert(static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice) == 3u);
  static_assert(static_cast<std::uint32_t>(notify::EventType::OutputProfile) == 10u);
  static_assert(sizeof(cmd::ApplySnapshot) == 16);
  SND_CHECK(true);
}

SND_TEST(Contract13, LatencyOffsetRoundTripsBitForBit) {
  namespace cmd = snd::cmd;
  const double values[] = {0.0, -0.0, 0.1, -0.1, 1.0, -1.0, 1e-9, 0.04 + 0.1};
  for (const double x : values) {
    const cmd::ApplySnapshot c = cmd::LatencyOffsetCommand(x);
    const double back = cmd::LatencyOffsetOf(c);
    SND_CHECK(std::memcmp(&back, &x, sizeof(double)) == 0);
    SND_CHECK(std::isfinite(c.weight));
    SND_CHECK_EQ(c.timeSeconds, 0.0f);
    SND_CHECK_EQ(c.reserved, 4u);
  }
}
