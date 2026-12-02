// Pure tables "raw OS value -> Sonus kind / transport / speaker mask" (CONTRACTS.md D-221, D-222,
// D-226). See device_kind.hpp. Constants that could not be checked against a header or document
// available where this was written are marked UNVERIFIED(...): the acceptance report lists them.
#include "common/device_kind.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "snd/platform/device_info.hpp"
#include "snd/types.h"

namespace snd::platform {

namespace {

struct KindTransport {
  std::uint32_t kind;
  std::uint32_t transport;
};

constexpr KindTransport kUnknownRow = {SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN};

// One row of an integer-keyed table.
struct IntRow {
  std::int32_t value;
  std::uint32_t kind;
  std::uint32_t transport;
};

template <std::size_t N>
KindTransport Lookup(const IntRow (&rows)[N], std::int32_t value) noexcept {
  for (const IntRow& r : rows) {
    if (r.value == value) return {r.kind, r.transport};
  }
  return kUnknownRow;  // not in the table: never guessed
}

// ---- Android (AudioDeviceInfo.TYPE_*) ----
// Source: https://developer.android.com/reference/android/media/AudioDeviceInfo (constant values).
// UNVERIFIED(Android AudioDeviceInfo.TYPE_* integers): no Android SDK in the build container.
// Not listed (UNKNOWN): 0 UNKNOWN, 13 DOCK (form unknown), 14 FM, 15 BUILTIN_MIC, 16 FM_TUNER,
// 17 TV_TUNER, 18 TELEPHONY, 21 BUS, 28 ECHO_REFERENCE, 31 DOCK_ANALOG, 32 MULTICHANNEL_GROUP,
// 34 / 35 (BLE_CENTRAL*: not outputs Sonus can name), anything else.
// UNVERIFIED(Android TYPE_* 32..35 names and TYPE_BLE_HEARING_AID = 33): from the reference as
// recalled; not checkable here.
constexpr IntRow kAndroidRows[] = {
    {1, SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN},     // BUILTIN_EARPIECE
    {2, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},      // BUILTIN_SPEAKER
    {24, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},     // BUILTIN_SPEAKER_SAFE
    {3, SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_ANALOG},               // WIRED_HEADSET
    {4, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG},            // WIRED_HEADPHONES
    {5, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG},              // LINE_ANALOG
    {19, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN},            // AUX_LINE (3)
    {6, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN},             // LINE_DIGITAL (1)
    {7, SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH},  // BLUETOOTH_SCO
    {8, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH},          // BLUETOOTH_A2DP (2)
    {9, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},                    // HDMI
    {10, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},                   // HDMI_ARC
    {29, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},                   // HDMI_EARC
    {11, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},            // USB_DEVICE (2)
    {12, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},            // USB_ACCESSORY (2)
    {20, SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},             // IP
    {22, SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_USB},                 // USB_HEADSET
    {23, SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_UNKNOWN},         // HEARING_AID (3)
    {33, SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},    // BLE_HEARING_AID (5)
    {25, SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},             // REMOTE_SUBMIX
    {26, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},  // BLE_HEADSET (4)
    {27, SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},  // BLE_SPEAKER
    {30, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},          // BLE_BROADCAST (2)
};
// (1) "a digital line connection": S/PDIF or HDMI, Android does not say which -> transport UNKNOWN.
// (2) a connection class: the form behind it is not reported.
// (3) the reference names no transport (AUX_LINE: "an auxiliary line-level audio output";
//     HEARING_AID: "a hearing aid") -> transport UNKNOWN (a transport only where the OS names it).
// (4) the reference: "a Bluetooth Low Energy (BLE) audio headset or headphones. Headphones are
//     grouped with headsets when the device is a sink: the features of headsets and headphones with
//     regard to playback are the same". LE Audio is not the hands-free profile that
//     BLUETOOTH_HEADSET means, so the playback form is headphones.
// (5) "a Bluetooth Low Energy (BLE) audio hearing aid": names both kind and transport.

}  // namespace

// ---- Common (seam S1) ----

bool SameDeviceInfo(const DeviceInfo& a, const DeviceInfo& b) noexcept {
  return a.kind == b.kind && a.transport == b.transport && a.speakerMask == b.speakerMask &&
         a.flags == b.flags && std::memcmp(a.name, b.name, sizeof(a.name)) == 0;
}

std::uint32_t SpeakerCount(std::uint32_t mask) noexcept {
  return static_cast<std::uint32_t>(std::popcount(mask & SND_SPEAKER_MASK_DEFINED));
}

std::uint32_t SpeakerLayoutFromMask(std::uint32_t mask, std::uint32_t flags) noexcept {
  // Classification by the exact bed (D-222): a channel count never makes a layout.
  if ((flags & kDeviceInfoMaskUndefined) != 0u) return SND_SPEAKER_LAYOUT_OTHER;
  if (mask == 0u) return SND_SPEAKER_LAYOUT_UNKNOWN;
  const std::uint32_t bed =
      mask & SND_SPEAKER_MASK_DEFINED & ~SND_SPEAKER_LOW_FREQUENCY & ~SND_SPEAKER_MASK_TOP;
  switch (bed) {
    case 0x004u: return SND_SPEAKER_LAYOUT_MONO;
    case 0x003u: return SND_SPEAKER_LAYOUT_STEREO;
    case 0x033u: return SND_SPEAKER_LAYOUT_QUAD;        // FL FR BL BR
    case 0x603u: return SND_SPEAKER_LAYOUT_QUAD;        // FL FR SL SR
    case 0x037u: return SND_SPEAKER_LAYOUT_SURROUND_5;  // 5.x with back speakers
    case 0x607u: return SND_SPEAKER_LAYOUT_SURROUND_5;  // 5.x with side speakers
    case 0x637u: return SND_SPEAKER_LAYOUT_SURROUND_7;
    default: return SND_SPEAKER_LAYOUT_OTHER;  // 3.0, 6.1, wide 7.1, LFE / height only, ...
  }
}

std::uint32_t KindFromAndroidDeviceType(std::int32_t type) noexcept {
  return Lookup(kAndroidRows, type).kind;
}

std::uint32_t TransportFromAndroidDeviceType(std::int32_t type) noexcept {
  return Lookup(kAndroidRows, type).transport;
}

std::uint32_t SpeakerMaskFromAndroidChannelMask(std::uint32_t mask, std::uint32_t* flags) noexcept {
  // AudioFormat.CHANNEL_OUT_FRONT_LEFT is 0x4: the positional bits are the WAVE bits shifted left by
  // 2; 0x1 / 0x2 are the old CHANNEL_OUT_DEFAULT / CHANNEL_CONFIGURATION_* values (no position).
  // UNVERIFIED(Android CHANNEL_OUT_* bits): from the AudioFormat reference, no SDK here.
  if (mask == 0u || (mask & 0x3u) != 0u) return 0;
  // CHANNEL_OUT_MONO is defined as CHANNEL_OUT_FRONT_LEFT (0x4): a mask of exactly that bit is
  // Android's mono mask, one speaker in front -> FRONT_CENTER (layout MONO).
  if (mask == 0x4u) return SND_SPEAKER_FRONT_CENTER;
  if ((mask & ~0xFFFFFu) != 0u && flags != nullptr) *flags |= kDeviceInfoMaskUndefined;
  return (mask >> 2) & SND_SPEAKER_MASK_DEFINED;
}

}  // namespace snd::platform

namespace snd::platform::detail {

namespace {

char AsciiUpper(char c) noexcept { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 32) : c; }

bool EqualsNoCase(std::string_view a, std::string_view b) noexcept {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (AsciiUpper(a[i]) != AsciiUpper(b[i])) return false;
  }
  return true;
}

bool IsHex(char c) noexcept {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

// Bounded view of a fixed char array (up to the first NUL or the end of the array).
template <std::size_t N>
std::string_view View(const char (&s)[N]) noexcept {
  std::size_t n = 0;
  while (n < N && s[n] != '\0') ++n;
  return std::string_view(s, n);
}

bool StartsWith(std::string_view s, std::string_view prefix) noexcept {
  return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
}

DeviceInfo Make(KindTransport kt, std::uint32_t mask, std::uint32_t flags,
                std::string_view name) noexcept {
  DeviceInfo d;
  d.kind = kt.kind;
  d.transport = kt.transport;
  d.speakerMask = mask;
  d.flags = flags | SanitizeDeviceName(name.data(), name.size(), d.name);
  return d;
}

// ---- Windows ----

struct JackRow {
  const char* guid;
  WinJack jack;
};

// KSNODETYPE_* GUIDs, checked against /usr/share/mingw-w64/include/ksmedia.h:184-281 (mingw-w64).
constexpr JackRow kJackRows[] = {
    {"{DFF21CE1-F70F-11D0-B917-00A0C9223196}", WinJack::Speaker},             // SPEAKER
    {"{DFF21CE2-F70F-11D0-B917-00A0C9223196}", WinJack::Headphones},          // HEADPHONES
    {"{DFF21CE3-F70F-11D0-B917-00A0C9223196}", WinJack::HeadMountedDisplay},  // HEAD_MOUNTED_...
    {"{DFF21CE4-F70F-11D0-B917-00A0C9223196}", WinJack::DesktopSpeaker},      // DESKTOP_SPEAKER
    {"{DFF21CE5-F70F-11D0-B917-00A0C9223196}", WinJack::RoomSpeaker},         // ROOM_SPEAKER
    {"{DFF21CE6-F70F-11D0-B917-00A0C9223196}", WinJack::CommunicationSpeaker},  // COMMUNICATION_...
    {"{DFF21DE1-F70F-11D0-B917-00A0C9223196}", WinJack::Handset},               // HANDSET
    {"{DFF21DE2-F70F-11D0-B917-00A0C9223196}", WinJack::Headset},               // HEADSET
    {"{DFF21FE3-F70F-11D0-B917-00A0C9223196}", WinJack::LineConnector},         // LINE_CONNECTOR
    {"{DFF21FE5-F70F-11D0-B917-00A0C9223196}", WinJack::SpdifInterface},        // SPDIF_INTERFACE
    // UNVERIFIED(KSNODETYPE_HDMI_INTERFACE GUID): not in the mingw-w64 ksmedia.h; value of the
    // Windows SDK ksmedia.h as recalled, not checked here.
    {"{D1B9CC2A-F519-417F-91C9-55FA65481001}", WinJack::Hdmi},
    // UNVERIFIED(KSNODETYPE_DISPLAYPORT_INTERFACE GUID): same.
    {"{E47E4031-3EA6-418D-8F9B-B73843CCBA97}", WinJack::DisplayPort},
};

bool WellFormedGuid(std::string_view s) noexcept {
  if (s.size() != 38u || s[0] != '{' || s[37] != '}') return false;
  for (std::size_t i = 1; i < 37u; ++i) {
    const bool dash = i == 9u || i == 14u || i == 19u || i == 24u;
    if (dash ? s[i] != '-' : !IsHex(s[i])) return false;
  }
  return true;
}

// KSJACK_DESCRIPTION values, checked against /usr/share/mingw-w64/include/devicetopology.h:316-356.
constexpr std::uint8_t kGenLocInternal = 1;            // eGenLocInternal
constexpr std::uint8_t kPortConnJack = 0;              // ePortConnJack
constexpr std::uint8_t kPortConnIntegratedDevice = 1;  // ePortConnIntegratedDevice
constexpr std::uint8_t kConnTypeOptical = 5;           // eConnTypeOptical

// T*: a transport only where the OS names it.
std::uint32_t WinWiredTransport(const WindowsEndpointRaw& r) noexcept {
  if (r.bus == WinBus::Usb) return SND_DEVICE_TRANSPORT_USB;
  if (r.portConnection == kPortConnJack) return SND_DEVICE_TRANSPORT_ANALOG;
  return SND_DEVICE_TRANSPORT_UNKNOWN;
}

std::uint32_t WinLineTransport(const WindowsEndpointRaw& r) noexcept {
  if (r.bus == WinBus::Usb) return SND_DEVICE_TRANSPORT_USB;
  if (r.connectionType == kConnTypeOptical) return SND_DEVICE_TRANSPORT_SPDIF;
  if (r.portConnection == kPortConnJack) return SND_DEVICE_TRANSPORT_ANALOG;
  return SND_DEVICE_TRANSPORT_UNKNOWN;
}

KindTransport WinDisplay(WinJack j) noexcept {
  if (j == WinJack::Hdmi) return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI};
  if (j == WinJack::DisplayPort) return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT};
  return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_UNKNOWN};  // HDMI or DisplayPort: not said
}

// Row 15: form factor absent / unknown / microphone: the jack decides, else a USB bus.
KindTransport WinByJack(const WindowsEndpointRaw& r) noexcept {
  switch (r.jack) {
    case WinJack::Headphones: return {SND_DEVICE_KIND_HEADPHONES, WinWiredTransport(r)};
    case WinJack::Headset: return {SND_DEVICE_KIND_HEADSET, WinWiredTransport(r)};
    case WinJack::Speaker:
    case WinJack::DesktopSpeaker:
    case WinJack::RoomSpeaker: return {SND_DEVICE_KIND_SPEAKERS, WinWiredTransport(r)};
    case WinJack::Hdmi:
    case WinJack::DisplayPort: return WinDisplay(r.jack);
    case WinJack::SpdifInterface: return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
    case WinJack::LineConnector: return {SND_DEVICE_KIND_LINE_OUT, WinLineTransport(r)};
    default: break;
  }
  // A USB audio interface whose form Windows does not report: the definition of EXTERNAL_DAC.
  if (r.bus == WinBus::Usb) return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};
  return kUnknownRow;
}

// Row 13: UnknownDigitalPassthrough.
KindTransport WinPassthrough(WinJack j) noexcept {
  if (j == WinJack::Hdmi || j == WinJack::DisplayPort) return WinDisplay(j);
  if (j == WinJack::SpdifInterface) return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
  return kUnknownRow;
}

// Rows 1-4: Bluetooth (classic or LE) by form factor.
KindTransport WinBluetooth(const WindowsEndpointRaw& r) noexcept {
  const std::uint32_t t = r.bus == WinBus::BluetoothLe ? SND_DEVICE_TRANSPORT_BLUETOOTH_LE
                                                       : SND_DEVICE_TRANSPORT_BLUETOOTH;
  if (r.formFactor == 3u) return {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, t};
  if (r.formFactor == 5u) return {SND_DEVICE_KIND_BLUETOOTH_HEADSET, t};
  if (r.formFactor == 1u) return {SND_DEVICE_KIND_BLUETOOTH_SPEAKER, t};
  return {SND_DEVICE_KIND_BLUETOOTH, t};  // form not said
}

// EndpointFormFactor, checked against /usr/share/mingw-w64/include/mmdeviceapi.h:155-168:
// 0 RemoteNetworkDevice, 1 Speakers, 2 LineLevel, 3 Headphones, 4 Microphone, 5 Headset,
// 6 Handset, 7 UnknownDigitalPassthrough, 8 SPDIF, 9 DigitalAudioDisplayDevice, 10 Unknown.
// First matching row wins (WP-02 design 4, rows 1-15).
KindTransport WinRow(const WindowsEndpointRaw& r) noexcept {
  if (r.bus == WinBus::Bluetooth || r.bus == WinBus::BluetoothLe) return WinBluetooth(r);
  switch (r.formFactor) {
    case 9u: return WinDisplay(r.jack);
    case 8u: return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
    case 3u: return {SND_DEVICE_KIND_HEADPHONES, WinWiredTransport(r)};
    case 5u: return {SND_DEVICE_KIND_HEADSET, WinWiredTransport(r)};
    case 1u:
      if (r.genLocation == kGenLocInternal || r.portConnection == kPortConnIntegratedDevice) {
        return {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN};
      }
      return {SND_DEVICE_KIND_SPEAKERS, WinWiredTransport(r)};
    case 2u: return {SND_DEVICE_KIND_LINE_OUT, WinLineTransport(r)};
    case 0u: return {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK};
    case 7u: return WinPassthrough(r.jack);
    case 6u: return kUnknownRow;   // telephone handset: no Sonus kind
    default: return WinByJack(r);  // 4, 10, >= 11, absent
  }
}

}  // namespace

WinJack JackFromGuidString(std::string_view ascii) noexcept {
  if (!WellFormedGuid(ascii)) return WinJack::None;
  for (const JackRow& row : kJackRows) {
    if (EqualsNoCase(ascii, row.guid)) return row.jack;
  }
  return WinJack::Other;
}

WinBus BusFromEnumerator(std::string_view ascii) noexcept {
  if (ascii.empty()) return WinBus::Unknown;
  std::string_view s = ascii;
  // Optional "{fmtid}." prefix, then an optional "\\?\" device-path prefix, then the first segment.
  if (s[0] == '{') {
    const std::size_t close = s.find('}');
    if (close != std::string_view::npos && close + 1u < s.size() && s[close + 1u] == '.') {
      s = s.substr(close + 2u);
    }
  }
  if (StartsWith(s, "\\\\?\\")) s = s.substr(4);
  const std::size_t end = s.find_first_of("\\#");
  if (end != std::string_view::npos) s = s.substr(0, end);
  // PKEY_Device_EnumeratorName values (the bus enumerator of the device instance id).
  // UNVERIFIED(Windows enumerator names): no Windows header or document in the build container
  // names them; BTHENUM (Bluetooth classic), USB and HDAUDIO as recalled from the device instance
  // ids, BTHHFENUM (hands-free), BTHLEDEVICE and BTHLE (Bluetooth LE) less certain.
  if (EqualsNoCase(s, "BTHENUM") || EqualsNoCase(s, "BTHHFENUM")) return WinBus::Bluetooth;
  if (EqualsNoCase(s, "BTHLEDEVICE") || EqualsNoCase(s, "BTHLE")) return WinBus::BluetoothLe;
  if (EqualsNoCase(s, "USB")) return WinBus::Usb;
  if (EqualsNoCase(s, "HDAUDIO")) return WinBus::HdAudio;
  return WinBus::Other;
}

DeviceInfo MapWindowsEndpoint(const WindowsEndpointRaw& raw) noexcept {
  // PKEY_AudioEndpoint_PhysicalSpeakers: KSAUDIO_SPEAKER_* = SPEAKER_* bits, checked against
  // /usr/share/mingw-w64/include/ksmedia.h:1066-1089 (SPEAKER_RESERVED 0x7FFC0000, SPEAKER_ALL
  // 0x80000000 are not positions). The stream / mix format mask is never a fallback.
  std::uint32_t flags = 0;
  if ((raw.physicalSpeakers & ~static_cast<std::uint32_t>(SND_SPEAKER_MASK_DEFINED)) != 0u) {
    flags |= kDeviceInfoMaskUndefined;
  }
  return Make(WinRow(raw), raw.physicalSpeakers & SND_SPEAKER_MASK_DEFINED, flags, View(raw.name));
}

// ---- Core Audio (macOS) / AVAudioSession (iOS) ----

namespace {

struct FourCCRow {
  std::uint32_t code;
  std::uint32_t kind;
  std::uint32_t transport;
};

// kAudioDevicePropertyTransportType values (CoreAudio/AudioHardwareBase.h,
// kAudioDeviceTransportType*). UNVERIFIED(Core Audio transport FourCCs): no macOS SDK in the build
// container. 'bltn' (BuiltIn) is handled in MacRow (data source).
constexpr FourCCRow kMacTransportRows[] = {
    {FourCC('u', 's', 'b', ' '), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},  // (1)
    {FourCC('b', 'l', 'u', 'e'), SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH},  // (2)
    {FourCC('b', 'l', 'e', 'a'), SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
    {FourCC('h', 'd', 'm', 'i'), SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
    {FourCC('d', 'p', 'r', 't'), SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT},
    {FourCC('a', 'i', 'r', 'p'), SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},  // AirPlay
    {FourCC('e', 'a', 'v', 'b'), SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},  // AVB
    {FourCC('t', 'h', 'u', 'n'), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_THUNDERBOLT},
    {FourCC('1', '3', '9', '4'), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_FIREWIRE},
    {FourCC('p', 'c', 'i', ' '), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_PCI},
    {FourCC('g', 'r', 'u', 'p'), SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},  // aggregate
    {FourCC('v', 'i', 'r', 't'), SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},
};
// (1) also a USB headset or headphones: the form is not reported (EXTERNAL_DAC, D-221); the same for
//     Thunderbolt / FireWire / PCI. (2) form unknown: IOBluetooth would raise a privacy prompt.

constexpr std::uint32_t kMacBuiltIn = FourCC('b', 'l', 't', 'n');
// Data sources of the built-in output (kAudioDevicePropertyDataSource).
// UNVERIFIED(Core Audio data source FourCCs 'ispk' / 'hdpn'): not checkable here.
constexpr std::uint32_t kMacSourceInternalSpeaker = FourCC('i', 's', 'p', 'k');
constexpr std::uint32_t kMacSourceHeadphones = FourCC('h', 'd', 'p', 'n');

KindTransport MacRow(const MacEndpointRaw& r) noexcept {
  if (r.transport == kMacBuiltIn) {
    if (r.dataSource == kMacSourceInternalSpeaker) {
      return {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN};
    }
    // The transport stays what Core Audio reports (built-in): that the jack is analog is not said.
    if (r.dataSource == kMacSourceHeadphones) {
      return {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_BUILTIN};
    }
    return {SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_BUILTIN};
  }
  for (const FourCCRow& row : kMacTransportRows) {
    if (row.code == r.transport) return {row.kind, row.transport};
  }
  return kUnknownRow;
}

// AVAudioSessionPort* as Sonus's integer (WP-02 design 4, iOS table); the glue (WP-03) converts the
// strings. UNVERIFIED(AVAudioSessionPort set): no iOS SDK here. 0 = none / unknown string.
constexpr IntRow kIosRows[] = {
    {1, SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN},     // BuiltInReceiver
    {2, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},      // BuiltInSpeaker
    {3, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_UNKNOWN},           // Headphones (6)
    {4, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN},             // LineOut (6)
    {5, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},                    // HDMI
    {6, SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},              // AirPlay
    {7, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH},          // BluetoothA2DP (2)
    {8, SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH},  // BluetoothHFP
    {9, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},       // BluetoothLE (2)
    {10, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},            // USBAudio (2)
    {11, SND_DEVICE_KIND_CAR_AUDIO, SND_DEVICE_TRANSPORT_UNKNOWN},           // CarAudio
    {12, SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},             // AVB
    {13, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT},            // DisplayPort
    {14, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_FIREWIRE},       // FireWire (2)
    {15, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_PCI},            // PCI (2)
    {16, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_THUNDERBOLT},    // Thunderbolt (2)
    {17, SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},             // Virtual
};
// (2) a connection class: the form behind it is not reported.
// (6) AVAudioSessionTypes.h: Headphones = "Headphone or headset output" (also Lightning / USB-C
//     headphones), LineOut = "Line level output on a dock connector": no transport is named.

KindTransport IosRow(std::uint8_t type) noexcept { return Lookup(kIosRows, type); }

std::uint32_t LabelMask(const std::uint32_t* labels, std::uint32_t n) noexcept {
  if (n > kMaxLayoutLabels) return 0;  // not all positions known
  return SpeakerMaskFromCoreAudioLabels(labels, n);
}

// AudioChannelLabel -> speaker bit; 0 = not a position Sonus knows. 5 / 6 are handled by the caller.
// AudioChannelLabel values (CoreAudioTypes / CoreAudioBaseTypes.h, kAudioChannelLabel_*).
// UNVERIFIED(AudioChannelLabel values): no macOS / iOS SDK in the build container.
std::uint32_t LabelBit(std::uint32_t label) noexcept {
  constexpr std::uint32_t kBits[] = {
      0u,                                 // 0 Unused (skipped by the caller)
      SND_SPEAKER_FRONT_LEFT,             // 1 Left
      SND_SPEAKER_FRONT_RIGHT,            // 2 Right
      SND_SPEAKER_FRONT_CENTER,           // 3 Center
      SND_SPEAKER_LOW_FREQUENCY,          // 4 LFEScreen
      0u,                                 // 5 LeftSurround (caller)
      0u,                                 // 6 RightSurround (caller)
      SND_SPEAKER_FRONT_LEFT_OF_CENTER,   // 7 LeftCenter
      SND_SPEAKER_FRONT_RIGHT_OF_CENTER,  // 8 RightCenter
      SND_SPEAKER_BACK_CENTER,            // 9 CenterSurround
      SND_SPEAKER_SIDE_LEFT,              // 10 LeftSurroundDirect
      SND_SPEAKER_SIDE_RIGHT,             // 11 RightSurroundDirect
      SND_SPEAKER_TOP_CENTER,             // 12 TopCenterSurround
      SND_SPEAKER_TOP_FRONT_LEFT,         // 13 VerticalHeightLeft
      SND_SPEAKER_TOP_FRONT_CENTER,       // 14 VerticalHeightCenter
      SND_SPEAKER_TOP_FRONT_RIGHT,        // 15 VerticalHeightRight
      SND_SPEAKER_TOP_BACK_LEFT,          // 16 TopBackLeft
      SND_SPEAKER_TOP_BACK_CENTER,        // 17 TopBackCenter
      SND_SPEAKER_TOP_BACK_RIGHT,         // 18 TopBackRight
  };
  if (label < sizeof(kBits) / sizeof(kBits[0])) return kBits[label];
  if (label == 33u) return SND_SPEAKER_BACK_LEFT;   // RearSurroundLeft
  if (label == 34u) return SND_SPEAKER_BACK_RIGHT;  // RearSurroundRight
  return 0;
}

}  // namespace

std::uint32_t SpeakerMaskFromCoreAudioLabels(const std::uint32_t* labels,
                                             std::uint32_t n) noexcept {
  if (labels == nullptr || n == 0u) return 0;
  // kAudioChannelLabel_Mono (42) as the only label (Unused ones aside): a mono layout, one speaker
  // in front -> FRONT_CENTER. Among other labels it names no position (mask 0 below).
  // UNVERIFIED(kAudioChannelLabel_Mono = 42): no macOS / iOS SDK in the build container.
  std::uint32_t used = 0;
  bool mono = false;
  for (std::uint32_t i = 0; i < n; ++i) {
    if (labels[i] == 0u) continue;
    ++used;
    mono = labels[i] == 42u;
  }
  if (used == 1u && mono) return SND_SPEAKER_FRONT_CENTER;
  // LeftSurround / RightSurround are the side pair when a rear pair (33 / 34) is also present,
  // else the back pair (the 5.1 convention).
  bool rear = false;
  for (std::uint32_t i = 0; i < n; ++i) rear = rear || labels[i] == 33u || labels[i] == 34u;
  std::uint32_t mask = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    const std::uint32_t label = labels[i];
    if (label == 0u) continue;  // Unused
    std::uint32_t bit = LabelBit(label);
    if (label == 5u) bit = rear ? SND_SPEAKER_SIDE_LEFT : SND_SPEAKER_BACK_LEFT;
    if (label == 6u) bit = rear ? SND_SPEAKER_SIDE_RIGHT : SND_SPEAKER_BACK_RIGHT;
    if (bit == 0u) return 0;           // any other label: positions not known, nothing is claimed
    if ((mask & bit) != 0u) return 0;  // a position used twice
    mask |= bit;
  }
  return mask;
}

DeviceInfo MapMacEndpoint(const MacEndpointRaw& raw) noexcept {
  return Make(MacRow(raw), LabelMask(raw.labels, raw.labelCount), 0u, View(raw.name));
}

DeviceInfo MapIosRoute(const IosRouteRaw& raw) noexcept {
  if (raw.portCount == 0u) return Make(kUnknownRow, 0u, 0u, View(raw.name));
  KindTransport kt = IosRow(raw.ports[0].type);
  std::uint32_t flags = 0;
  if (raw.portCount > 1u) {
    flags |= SND_DEVICE_INFO_MULTIPLE_OUTPUTS;
    // Several outputs: a kind only when every port has the same one. Ports beyond the four filled
    // cannot be checked, so more than four outputs give UNKNOWN.
    // The transport is port 0's only when every port has the same one (else it would depend on
    // the order in which the OS lists the ports).
    bool sameKind = raw.portCount <= 4u;
    bool sameTransport = sameKind;
    for (std::uint32_t i = 1; sameKind && i < raw.portCount; ++i) {
      const KindTransport p = IosRow(raw.ports[i].type);
      sameKind = p.kind == kt.kind;
      sameTransport = sameTransport && p.transport == kt.transport;
    }
    if (!sameKind) kt = kUnknownRow;
    if (!sameTransport) kt.transport = SND_DEVICE_TRANSPORT_UNKNOWN;
  }
  const IosPortRaw& p0 = raw.ports[0];
  return Make(kt, LabelMask(p0.labels, p0.labelCount), flags, View(raw.name));
}

// ---- ALSA ----

namespace {

// PCM names routed by a sound server or a plugin: the hardware behind them is not known.
bool IsRoutedPrefix(std::string_view p) noexcept {
  constexpr std::string_view kRouted[] = {"default", "sysdefault", "pulse", "pipewire", "jack",
                                          "dmix",    "plug",       "asym",  "dsnoop"};
  for (std::string_view r : kRouted) {
    if (p == r) return true;
  }
  return false;
}

}  // namespace

// WP-02 design 4 (ALSA), first match wins; prefix = the PCM name before the first ':'.
// alsa-lib's standard aliases, checked against alsa-lib 1.2.11's /usr/share/alsa/pcm/hdmi.conf
// ("Hardware output from HDMI"; the HDA driver also routes DisplayPort there), pcm/iec958.conf and
// alsa.conf:362 ("pcm.spdif iec958"). Exception: alsa-lib defines the iec958 alias for every
// USB-Audio card and by default points it at hw device 0 (cards/USB-Audio.conf:436-470), so on a
// hw PCM of a USB-Audio card the alias name does not state S/PDIF; such a PCM falls through to the
// PCM id row and otherwise to EXTERNAL_DAC / USB.
// Not read, and therefore never reported (FINAL O15): the card's "Headphone Jack" control. With
// auto-mute off both outputs play, so "jack plugged -> HEADPHONES" would be a guess, and following it
// needs control-event monitoring that cannot be tested without a card. An HDA analog output stays
// UNKNOWN; so does the default device of a PulseAudio / PipeWire desktop, and a sink switch inside
// the sound server produces no event here. The speaker layout is never known on ALSA (mask 0).
DeviceInfo MapAlsaEndpoint(const AlsaEndpointRaw& raw) noexcept {
  constexpr KindTransport kHdmi = {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_UNKNOWN};  // or DP
  constexpr KindTransport kSpdif = {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
  constexpr KindTransport kUsb = {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};
  const std::string_view pcmName = View(raw.pcmName);
  const std::string_view cardName = View(raw.cardName);
  const std::string_view pcmId = View(raw.pcmId);
  const std::string_view prefix = pcmName.substr(0, pcmName.find(':'));
  const bool useCard = raw.hasCard && !cardName.empty();
  const std::string_view hwName = useCard ? cardName : pcmName;
  const std::uint32_t pcmCut = raw.pcmNameCut ? SND_DEVICE_INFO_NAME_TRUNCATED : 0u;
  const std::uint32_t hwCut =
      (useCard ? raw.cardNameCut : raw.pcmNameCut) ? SND_DEVICE_INFO_NAME_TRUNCATED : 0u;
  const bool hw = raw.pcmType == kAlsaTypeHw;
  // snd-usb-audio's card driver id. alsa-lib loads cards/<driver id>.conf for every card
  // (alsa.conf:50 load_for_all_cards) and ships cards/USB-Audio.conf for this driver.
  const bool usbHw = hw && raw.hasCard && View(raw.cardDriver) == "USB-Audio";
  if (raw.privateConfig || raw.pcmType == kAlsaTypeIoPlug || IsRoutedPrefix(prefix)) {
    return Make(kUnknownRow, 0u, pcmCut, pcmName);
  }
  if (prefix == "hdmi") return Make(kHdmi, 0u, hwCut, hwName);
  if ((prefix == "iec958" || prefix == "spdif") && !usbHw) return Make(kSpdif, 0u, hwCut, hwName);
  // UNVERIFIED(driver PCM id): that HDA names its HDMI / DP PCMs "HDMI n" and which drivers label a
  // PCM "IEC958..." was not checked (no kernel source, no hardware here).
  if (hw && StartsWith(pcmId, "HDMI")) return Make(kHdmi, 0u, hwCut, hwName);
  if (hw && StartsWith(pcmId, "IEC958")) return Make(kSpdif, 0u, hwCut, hwName);
  // A USB interface, form not reported (EXTERNAL_DAC, D-221).
  if (usbHw) return Make(kUsb, 0u, hwCut, hwName);
  return Make(kUnknownRow, 0u, hwCut, hwName);
}

}  // namespace snd::platform::detail
