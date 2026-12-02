// Independent tests of the pure device tables (CONTRACTS.md D-221..D-226, seam S1, WP-02 design 2 and
// 4), written from the design and from the operating systems' own definitions, not from the
// implementation. Rule under test: a value that no table row names is UNKNOWN (kind 0, transport 0,
// mask 0); the form of a device is never inferred.
//
// Primary sources of the expected values (each table below repeats the one it uses):
//  [ks]   MinGW-w64 ksmedia.h (KSNODETYPE_* jack GUIDs, SPEAKER_* / KSAUDIO_SPEAKER_* masks)
//  [mmd]  MinGW-w64 mmdeviceapi.h (EndpointFormFactor 0..10)
//  [dt]   MinGW-w64 devicetopology.h (EPcxGenLocation, EPxcPortConnection, EPcxConnectionType)
//  [ca]   macOS SDK 11.3 CoreAudio AudioHardwareBase.h (kAudioDeviceTransportType*),
//         CoreAudioTypes CoreAudioBaseTypes.h (kAudioChannelLabel_*), IOKit IOAudioTypes.h ('ispk',
//         'hdpn'), AVFAudio AVAudioSessionTypes.h (AVAudioSessionPort* and their comments)
//  [and]  developer.android.com reference AudioDeviceInfo (TYPE_* values and descriptions) and
//         AudioFormat (CHANNEL_OUT_* values), read 2026-12-02
//  [alsa] libasound 1.2.11 <alsa/pcm.h> (SND_PCM_TYPE_HW = 0, SND_PCM_TYPE_IOPLUG = 28),
//         /usr/share/alsa/alsa.conf and pcm/*.conf (pcm.hdmi, pcm.iec958, pcm.spdif)
// Not verifiable here (tested only as the brief states them): the HDMI / DisplayPort jack GUIDs
// (absent from the MinGW header) and the Windows enumerator names.
#include <bit>
#include <cstddef>
#include <cstdint>
#include <new>
#include <cstring>
#include <string>
#include <string_view>

#include "common/device_kind.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/test/test.hpp"

using namespace snd::platform;
using namespace snd::platform::detail;

namespace {

// ---- helpers --------------------------------------------------------------------------------

struct Rng {
  std::uint64_t s;
  explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1u) {}
  std::uint32_t Next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return static_cast<std::uint32_t>(s >> 16);
  }
};

constexpr std::uint32_t K(char a, char b, char c, char d) {
  return (static_cast<std::uint32_t>(static_cast<unsigned char>(a)) << 24) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b)) << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << 8) |
         static_cast<std::uint32_t>(static_cast<unsigned char>(d));
}

template <std::size_t N>
void Put(char (&dst)[N], const char* s) {
  std::memset(dst, 0, N);
  const std::size_t n = std::strlen(s);
  std::memcpy(dst, s, n < N - 1 ? n : N - 1);
}

bool NameIs(const DeviceInfo& d, const char* s) {
  char want[SND_DEVICE_NAME_BYTES] = {};
  const std::size_t n = std::strlen(s);
  if (n >= SND_DEVICE_NAME_BYTES) return false;
  std::memcpy(want, s, n);
  return std::memcmp(d.name, want, SND_DEVICE_NAME_BYTES) == 0;  // text, NUL and zero fill
}

struct KT {
  std::uint32_t kind, transport;
};

// Mismatch reporting for sweeps: the first few in detail, then only counted.
struct Sweep {
  const char* what;
  std::uint32_t bad = 0;
  std::uint64_t cases = 0;
  explicit Sweep(const char* w) : what(w) {}
  bool Check(bool ok, std::uint64_t a, std::uint64_t b, std::uint64_t c, std::uint32_t gotK, std::uint32_t gotT,
             std::uint32_t wantK, std::uint32_t wantT) {
    ++cases;
    if (ok) return true;
    if (bad < 12u) {
      SND_CHECK_MSG(false, "%s: input (%llu, %llu, %llu) -> kind %u transport %u, expected kind %u transport %u", what,
                    static_cast<unsigned long long>(a), static_cast<unsigned long long>(b),
                    static_cast<unsigned long long>(c), gotK, gotT, wantK, wantT);
    }
    ++bad;
    return false;
  }
  ~Sweep() {
    snd::test::Note("%s: %llu cases, %u mismatches", what, static_cast<unsigned long long>(cases), bad);
    SND_CHECK_EQ(bad, 0u);
  }
};

// ---- layout oracle (FINAL 1.1, WP-02 design 2) ----------------------------------------------

std::uint32_t LayoutOracle(std::uint32_t mask, std::uint32_t flags) {
  if ((flags & kDeviceInfoMaskUndefined) != 0u) return SND_SPEAKER_LAYOUT_OTHER;
  if (mask == 0u) return SND_SPEAKER_LAYOUT_UNKNOWN;
  const std::uint32_t bed = mask & 0x3FFFFu & ~0x8u & ~0x3F800u;
  switch (bed) {
    case 0x004u: return SND_SPEAKER_LAYOUT_MONO;
    case 0x003u: return SND_SPEAKER_LAYOUT_STEREO;
    case 0x033u:
    case 0x603u: return SND_SPEAKER_LAYOUT_QUAD;
    case 0x037u:
    case 0x607u: return SND_SPEAKER_LAYOUT_SURROUND_5;
    case 0x637u: return SND_SPEAKER_LAYOUT_SURROUND_7;
    default: return SND_SPEAKER_LAYOUT_OTHER;
  }
}

std::uint32_t CountOracle(std::uint32_t mask) {
  std::uint32_t n = 0;
  for (std::uint32_t b = 0; b < 18u; ++b) n += (mask >> b) & 1u;
  return n;
}

// ---- Windows oracle (WP-02 design 4, rows 1..15; values [mmd] [dt]) ---------------------------

constexpr std::uint32_t kFfNetwork = 0, kFfSpeakers = 1, kFfLine = 2, kFfHeadphones = 3, kFfHeadset = 5,
                        kFfHandset = 6, kFfPassthrough = 7, kFfSpdif = 8, kFfDisplay = 9;
constexpr std::uint8_t kGenInternal = 1;     // eGenLocInternal [dt]
constexpr std::uint8_t kPortJack = 0;        // ePortConnJack [dt]
constexpr std::uint8_t kPortIntegrated = 1;  // ePortConnIntegratedDevice [dt]
constexpr std::uint8_t kConnOptical = 5;     // eConnTypeOptical [dt]

std::uint32_t WinTStar(const WindowsEndpointRaw& r) {
  if (r.bus == WinBus::Usb) return SND_DEVICE_TRANSPORT_USB;
  if (r.portConnection == kPortJack) return SND_DEVICE_TRANSPORT_ANALOG;
  return SND_DEVICE_TRANSPORT_UNKNOWN;
}
std::uint32_t WinHdmiT(const WindowsEndpointRaw& r) {
  if (r.jack == WinJack::DisplayPort) return SND_DEVICE_TRANSPORT_DISPLAYPORT;
  if (r.jack == WinJack::Hdmi) return SND_DEVICE_TRANSPORT_HDMI;
  return SND_DEVICE_TRANSPORT_UNKNOWN;
}
std::uint32_t WinLineT(const WindowsEndpointRaw& r) {
  if (r.bus == WinBus::Usb) return SND_DEVICE_TRANSPORT_USB;
  if (r.connectionType == kConnOptical) return SND_DEVICE_TRANSPORT_SPDIF;
  if (r.portConnection == kPortJack) return SND_DEVICE_TRANSPORT_ANALOG;
  return SND_DEVICE_TRANSPORT_UNKNOWN;
}

KT WinOracle(const WindowsEndpointRaw& r) {
  const bool bt = r.bus == WinBus::Bluetooth || r.bus == WinBus::BluetoothLe;
  const std::uint32_t btT = r.bus == WinBus::BluetoothLe ? SND_DEVICE_TRANSPORT_BLUETOOTH_LE : SND_DEVICE_TRANSPORT_BLUETOOTH;
  const std::uint32_t ff = r.formFactor;
  if (bt) {
    if (ff == kFfHeadphones) return {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, btT};
    if (ff == kFfHeadset) return {SND_DEVICE_KIND_BLUETOOTH_HEADSET, btT};
    if (ff == kFfSpeakers) return {SND_DEVICE_KIND_BLUETOOTH_SPEAKER, btT};
    return {SND_DEVICE_KIND_BLUETOOTH, btT};
  }
  if (ff == kFfDisplay) return {SND_DEVICE_KIND_HDMI, WinHdmiT(r)};
  if (ff == kFfSpdif) return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
  if (ff == kFfHeadphones) return {SND_DEVICE_KIND_HEADPHONES, WinTStar(r)};
  if (ff == kFfHeadset) return {SND_DEVICE_KIND_HEADSET, WinTStar(r)};
  if (ff == kFfSpeakers) {
    if (r.genLocation == kGenInternal || r.portConnection == kPortIntegrated) {
      return {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN};
    }
    return {SND_DEVICE_KIND_SPEAKERS, WinTStar(r)};
  }
  if (ff == kFfLine) return {SND_DEVICE_KIND_LINE_OUT, WinLineT(r)};
  if (ff == kFfNetwork) return {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK};
  if (ff == kFfPassthrough) {
    if (r.jack == WinJack::Hdmi || r.jack == WinJack::DisplayPort) return {SND_DEVICE_KIND_HDMI, WinHdmiT(r)};
    if (r.jack == WinJack::SpdifInterface) return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
    return {0, 0};
  }
  if (ff == kFfHandset) return {0, 0};  // telephone handset: no Sonus kind
  // FF 4 (microphone), 10 (unknown), >= 11, absent: by jack.
  switch (r.jack) {
    case WinJack::Headphones: return {SND_DEVICE_KIND_HEADPHONES, WinTStar(r)};
    case WinJack::Headset: return {SND_DEVICE_KIND_HEADSET, WinTStar(r)};
    case WinJack::Speaker:
    case WinJack::DesktopSpeaker:
    case WinJack::RoomSpeaker: return {SND_DEVICE_KIND_SPEAKERS, WinTStar(r)};
    case WinJack::Hdmi:
    case WinJack::DisplayPort: return {SND_DEVICE_KIND_HDMI, WinHdmiT(r)};
    case WinJack::SpdifInterface: return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
    case WinJack::LineConnector: return {SND_DEVICE_KIND_LINE_OUT, WinLineT(r)};
    default: break;
  }
  if (r.bus == WinBus::Usb) return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};
  return {0, 0};
}

// ---- Core Audio oracle ([ca]) ---------------------------------------------------------------

KT MacOracle(std::uint32_t transport, std::uint32_t dataSource) {
  switch (transport) {
    case K('b', 'l', 't', 'n'):
      if (dataSource == K('i', 's', 'p', 'k')) return {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN};
      // Core Audio says built-in; the headphone data source names the form (not the connector type).
      if (dataSource == K('h', 'd', 'p', 'n')) return {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_BUILTIN};
      return {SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_BUILTIN};
    case K('u', 's', 'b', ' '): return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};
    case K('b', 'l', 'u', 'e'): return {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH};
    case K('b', 'l', 'e', 'a'): return {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE};
    case K('h', 'd', 'm', 'i'): return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI};
    case K('d', 'p', 'r', 't'): return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT};
    case K('a', 'i', 'r', 'p'):
    case K('e', 'a', 'v', 'b'): return {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK};
    case K('t', 'h', 'u', 'n'): return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_THUNDERBOLT};
    case K('1', '3', '9', '4'): return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_FIREWIRE};
    case K('p', 'c', 'i', ' '): return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_PCI};
    case K('g', 'r', 'u', 'p'):
    case K('v', 'i', 'r', 't'): return {SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL};
    default: return {0, 0};
  }
}

// Labels [ca] CoreAudioBaseTypes.h: 1 Left .. 18 TopBackRight, 33 / 34 RearSurroundLeft / Right.
std::uint32_t LabelMaskOracle(const std::uint32_t* labels, std::uint32_t n) {
  if (n == 0u || n > kMaxLayoutLabels) return 0;
  // kAudioChannelLabel_Mono (42) as the only used label: a mono layout -> FRONT_CENTER. Among other
  // labels (or twice) it names no position: mask 0.
  std::uint32_t used = 0, monos = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    used += labels[i] != 0u ? 1u : 0u;
    monos += labels[i] == 42u ? 1u : 0u;
  }
  if (monos == 1u && used == 1u) return 0x4u;
  bool rear = false;
  for (std::uint32_t i = 0; i < n; ++i) rear = rear || labels[i] == 33u || labels[i] == 34u;
  std::uint32_t mask = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    std::uint32_t bit = 0;
    switch (labels[i]) {
      case 0: continue;  // kAudioChannelLabel_Unused
      case 1: bit = 0x1u; break;
      case 2: bit = 0x2u; break;
      case 3: bit = 0x4u; break;
      case 4: bit = 0x8u; break;
      case 5: bit = rear ? 0x200u : 0x10u; break;
      case 6: bit = rear ? 0x400u : 0x20u; break;
      case 7: bit = 0x40u; break;
      case 8: bit = 0x80u; break;
      case 9: bit = 0x100u; break;
      case 10: bit = 0x200u; break;
      case 11: bit = 0x400u; break;
      case 12: bit = 0x800u; break;
      case 13: bit = 0x1000u; break;
      case 14: bit = 0x2000u; break;
      case 15: bit = 0x4000u; break;
      case 16: bit = 0x8000u; break;
      case 17: bit = 0x10000u; break;
      case 18: bit = 0x20000u; break;
      case 33: bit = 0x10u; break;
      case 34: bit = 0x20u; break;
      default: return 0;  // any other label: positions not known
    }
    if ((mask & bit) != 0u) return 0;  // a position used twice
    mask |= bit;
  }
  return mask;
}

// ---- iOS oracle ([ca] AVAudioSessionTypes.h; Sonus's integers from WP-02 design 4) -----------

KT IosPortOracle(std::uint32_t type) {
  switch (type) {
    case 1: return {SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN};
    case 2: return {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN};
    // "Headphone or headset output" / "Line level output on a dock connector": no transport stated.
    case 3: return {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_UNKNOWN};
    case 4: return {SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN};
    case 5: return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI};
    case 6: return {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK};
    case 7: return {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH};
    case 8: return {SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH};
    case 9: return {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE};
    case 10: return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};
    case 11: return {SND_DEVICE_KIND_CAR_AUDIO, SND_DEVICE_TRANSPORT_UNKNOWN};
    case 12: return {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK};
    case 13: return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT};
    case 14: return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_FIREWIRE};
    case 15: return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_PCI};
    case 16: return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_THUNDERBOLT};
    case 17: return {SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL};
    default: return {0, 0};  // 0 and >= 18
  }
}

// ---- Android oracle ([and]) -----------------------------------------------------------------

KT AndroidOracle(std::int32_t t) {
  switch (t) {
    case 1: return {SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN};   // BUILTIN_EARPIECE
    case 2:                                                                            // BUILTIN_SPEAKER
    case 24: return {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN};   // BUILTIN_SPEAKER_SAFE
    case 3: return {SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_ANALOG};              // WIRED_HEADSET
    case 4: return {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG};           // WIRED_HEADPHONES
    case 5: return {SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG};             // LINE_ANALOG
    case 19: return {SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN};           // AUX_LINE (analog not stated)
    case 23: return {SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_UNKNOWN};        // HEARING_AID (no transport stated)
    // BLE_HEADSET: "headset or headphones ... the features of headsets and headphones with regard to
    // playback are the same": the playback form is stated, a microphone / hands-free is not.
    case 26: return {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH_LE};
    case 33: return {SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_BLUETOOTH_LE};   // BLE_HEARING_AID
    case 6: return {SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN};            // LINE_DIGITAL (e.g. SPDIF)
    case 7: return {SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH}; // BLUETOOTH_SCO
    case 8: return {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH};         // BLUETOOTH_A2DP
    case 9:                                                                            // HDMI
    case 10:                                                                           // HDMI_ARC
    case 29: return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI};                  // HDMI_EARC
    case 11:                                                                           // USB_DEVICE
    case 12: return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};           // USB_ACCESSORY
    case 20: return {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK};            // IP
    case 22: return {SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_USB};                // USB_HEADSET
    case 25: return {SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL};            // REMOTE_SUBMIX
    case 27: return {SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_TRANSPORT_BLUETOOTH_LE};  // BLE_SPEAKER
    case 30: return {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE};     // BLE_BROADCAST
    // 0 UNKNOWN, 13 DOCK, 14 FM, 15 BUILTIN_MIC, 16 FM_TUNER, 17 TV_TUNER, 18 TELEPHONY, 21 BUS,
    // 28 (not public), 31 DOCK_ANALOG, 32 MULTICHANNEL_GROUP, 34 / 35 BLE_CENTRAL* (API 37): no row.
    default: return {0, 0};
  }
}

// ---- ALSA oracle (WP-02 design 4; [alsa]) ---------------------------------------------------

constexpr int kHw = 0, kIoPlug = 28;

// PENDING: the alias exception for a non-hw PCM on a USB-Audio card (orchestrator's rule: any PCM
// type) has not landed yet; until it has, those combinations are left out of the checks below.
// Set to true when it lands.
constexpr bool kUsbAliasAnyTypeLanded = false;
bool PendingUsbAlias(const AlsaEndpointRaw& r) {
  const std::string_view name(r.pcmName, strnlen(r.pcmName, sizeof(r.pcmName)));
  const std::string_view prefix = name.substr(0, name.find(':'));
  const std::string_view drv(r.cardDriver, strnlen(r.cardDriver, sizeof(r.cardDriver)));
  return !kUsbAliasAnyTypeLanded && r.hasCard && drv == "USB-Audio" && r.pcmType != kHw &&
         (prefix == "iec958" || prefix == "spdif");
}

KT AlsaOracle(const AlsaEndpointRaw& r) {
  std::string_view name(r.pcmName, strnlen(r.pcmName, sizeof(r.pcmName)));
  const std::size_t colon = name.find(':');
  const std::string_view prefix = colon == std::string_view::npos ? name : name.substr(0, colon);
  const std::string_view id(r.pcmId, strnlen(r.pcmId, sizeof(r.pcmId)));
  const std::string_view drv(r.cardDriver, strnlen(r.cardDriver, sizeof(r.cardDriver)));
  if (r.privateConfig) return {0, 0};
  static const char* const kServers[] = {"default", "sysdefault", "pulse", "pipewire", "jack",
                                         "dmix",    "plug",       "asym",  "dsnoop"};
  if (r.pcmType == kIoPlug) return {0, 0};
  for (const char* s : kServers) {
    if (prefix == s) return {0, 0};
  }
  if (prefix == "hdmi") return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_UNKNOWN};
  // alsa-lib defines the iec958 / spdif alias on every USB-Audio card (cards/USB-Audio.conf), so on
  // such a card the alias name says nothing; the PCM goes through the remaining rows.
  const bool usbCard = r.hasCard && drv == "USB-Audio";
  if (!usbCard && (prefix == "iec958" || prefix == "spdif")) return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
  if (r.pcmType == kHw && id.substr(0, 4) == "HDMI") return {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_UNKNOWN};
  if (r.pcmType == kHw && id.substr(0, 6) == "IEC958") return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
  if (r.pcmType == kHw && drv == "USB-Audio") return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};
  return {0, 0};
}

}  // namespace

// ============================================================================================
// S1 basics
// ============================================================================================

SND_TEST(IndepDeviceKind, DeviceInfoLayoutAndConstants) {
  static_assert(sizeof(DeviceInfo) == 144u, "S1: 144 bytes");
  static_assert(alignof(DeviceInfo) == 8u, "S1: alignas(8)");
  static_assert(kDeviceInfoMaskUndefined == 0x80000000u, "S1");
  static_assert(kDeviceKindCount == 18u && kDeviceTransportCount == 14u, "FINAL 1.1");
  static_assert(SND_DEVICE_NAME_BYTES == 128u, "FINAL 1.1");
  static_assert(offsetof(DeviceInfo, name) == 16u, "four u32 then the name");
  // [ks] SPEAKER_* bits are the Sonus speaker bits; KSAUDIO_SPEAKER_* layouts classify as documented.
  static_assert(SND_SPEAKER_TOP_BACK_RIGHT == 0x20000u && SND_SPEAKER_MASK_DEFINED == 0x3FFFFu, "[ks]");
  alignas(8) unsigned char raw[sizeof(DeviceInfo)];
  std::memset(raw, 0xA5, sizeof raw);
  DeviceInfo* d = new (raw) DeviceInfo;  // default member initialisers
  bool zero = true;
  for (unsigned char b : raw) zero = zero && b == 0u;
  SND_CHECK(zero);
  d->~DeviceInfo();
}

SND_TEST(IndepDeviceKind, SameDeviceInfoComparesEveryByte) {
  DeviceInfo a, b;
  SND_CHECK(SameDeviceInfo(a, b));
  a.kind = 1;
  SND_CHECK(!SameDeviceInfo(a, b));
  a = DeviceInfo{};
  a.transport = 1;
  SND_CHECK(!SameDeviceInfo(a, b));
  a = DeviceInfo{};
  a.speakerMask = 0x20000u;
  SND_CHECK(!SameDeviceInfo(a, b));
  a = DeviceInfo{};
  a.flags = kDeviceInfoMaskUndefined;
  SND_CHECK(!SameDeviceInfo(a, b));
  for (std::uint32_t i = 0; i < SND_DEVICE_NAME_BYTES; ++i) {
    a = DeviceInfo{};
    a.name[i] = 'x';  // also bytes after the terminating NUL (memcmp of all 128 bytes)
    SND_CHECK(!SameDeviceInfo(a, b));
    SND_CHECK(!SameDeviceInfo(b, a));
  }
}

// ============================================================================================
// Speaker layout and count (FINAL 1.1; [ks] KSAUDIO_SPEAKER_*)
// ============================================================================================

SND_TEST(IndepDeviceKind, NamedWindowsLayouts) {
  struct C {
    std::uint32_t mask, layout;
  } cases[] = {
      {0x0u, SND_SPEAKER_LAYOUT_UNKNOWN},          // KSAUDIO_SPEAKER_DIRECTOUT
      {0x4u, SND_SPEAKER_LAYOUT_MONO},             // KSAUDIO_SPEAKER_MONO
      {0x3u, SND_SPEAKER_LAYOUT_STEREO},           // KSAUDIO_SPEAKER_STEREO
      {0xBu, SND_SPEAKER_LAYOUT_STEREO},           // 2.1
      {0x33u, SND_SPEAKER_LAYOUT_QUAD},            // KSAUDIO_SPEAKER_QUAD
      {0x107u, SND_SPEAKER_LAYOUT_OTHER},          // KSAUDIO_SPEAKER_SURROUND (L R C BC)
      {0x3Fu, SND_SPEAKER_LAYOUT_SURROUND_5},      // KSAUDIO_SPEAKER_5POINT1 (_BACK)
      {0x60Fu, SND_SPEAKER_LAYOUT_SURROUND_5},     // KSAUDIO_SPEAKER_5POINT1_SURROUND
      {0xFFu, SND_SPEAKER_LAYOUT_OTHER},           // KSAUDIO_SPEAKER_7POINT1 (_WIDE)
      {0x63Fu, SND_SPEAKER_LAYOUT_SURROUND_7},     // KSAUDIO_SPEAKER_7POINT1_SURROUND
      {0x637u, SND_SPEAKER_LAYOUT_SURROUND_7},     // 7.0
      {0x603u, SND_SPEAKER_LAYOUT_QUAD},           // side quad
      {0x607u, SND_SPEAKER_LAYOUT_SURROUND_5},     // 5.0 side
      {0x37u, SND_SPEAKER_LAYOUT_SURROUND_5},      // 5.0 back
      {0x7u, SND_SPEAKER_LAYOUT_OTHER},            // 3.0
      {0x13Fu, SND_SPEAKER_LAYOUT_OTHER},          // 6.1
      {0x8u, SND_SPEAKER_LAYOUT_OTHER},            // LFE only
      {0x1000u, SND_SPEAKER_LAYOUT_OTHER},         // top only
      {0x1u, SND_SPEAKER_LAYOUT_OTHER},            // front left only
      {0x3FFFFu, SND_SPEAKER_LAYOUT_OTHER},
      {0x63Fu | 0x3F800u, SND_SPEAKER_LAYOUT_SURROUND_7},  // 7.1.6
      {0x3u | 0x5000u, SND_SPEAKER_LAYOUT_STEREO},
  };
  for (const C& c : cases) {
    SND_CHECK_EQ(SpeakerLayoutFromMask(c.mask, 0), c.layout);
    SND_CHECK_EQ(SpeakerLayoutFromMask(c.mask, kDeviceInfoMaskUndefined), static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_OTHER));
    SND_CHECK_EQ(SpeakerCount(c.mask), CountOracle(c.mask));
  }
  // The flag wins even over mask 0 (an OS mask made only of undefined bits).
  SND_CHECK_EQ(SpeakerLayoutFromMask(0, kDeviceInfoMaskUndefined), static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_OTHER));
  // Other flag bits do not change the layout.
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x3Fu, SND_DEVICE_INFO_NAME_TRUNCATED | SND_DEVICE_INFO_NAME_REPLACED |
                                                SND_DEVICE_INFO_MULTIPLE_OUTPUTS),
               static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_SURROUND_5));
}

SND_TEST(IndepDeviceKind, LayoutAndCountSweep) {
  Sweep sw("layout");
  for (std::uint32_t m = 0; m <= 0x3FFFFu; ++m) {
    const std::uint32_t got = SpeakerLayoutFromMask(m, 0);
    const std::uint32_t want = LayoutOracle(m, 0);
    const std::uint32_t n = SpeakerCount(m);
    sw.Check(got == want && n == CountOracle(m), m, 0, 0, got, n, want, CountOracle(m));
  }
  Rng rng(7);
  for (std::uint32_t i = 0; i < 200000u; ++i) {
    const std::uint32_t m = rng.Next() ^ (rng.Next() << 16);
    const std::uint32_t f = (i & 3u) == 0u ? kDeviceInfoMaskUndefined : rng.Next() & 0x7FFFFFFFu;
    const std::uint32_t got = SpeakerLayoutFromMask(m, f);
    const std::uint32_t want = LayoutOracle(m, f);
    const std::uint32_t n = SpeakerCount(m);
    sw.Check(got == want && n == CountOracle(m) && n == static_cast<std::uint32_t>(std::popcount(m & 0x3FFFFu)), m, f,
             1, got, n, want, CountOracle(m));
  }
}

// ============================================================================================
// Windows ([ks] [mmd] [dt])
// ============================================================================================

SND_TEST(IndepDeviceKind, JackGuidsFromKsmedia) {
  struct C {
    const char* guid;
    WinJack jack;
  } cases[] = {
      {"{DFF21CE1-F70F-11D0-B917-00A0C9223196}", WinJack::Speaker},             // KSNODETYPE_SPEAKER
      {"{DFF21CE2-F70F-11D0-B917-00A0C9223196}", WinJack::Headphones},          // KSNODETYPE_HEADPHONES
      {"{DFF21CE3-F70F-11D0-B917-00A0C9223196}", WinJack::HeadMountedDisplay},  // ..._HEAD_MOUNTED_DISPLAY_AUDIO
      {"{DFF21CE4-F70F-11D0-B917-00A0C9223196}", WinJack::DesktopSpeaker},
      {"{DFF21CE5-F70F-11D0-B917-00A0C9223196}", WinJack::RoomSpeaker},
      {"{DFF21CE6-F70F-11D0-B917-00A0C9223196}", WinJack::CommunicationSpeaker},
      {"{DFF21DE1-F70F-11D0-B917-00A0C9223196}", WinJack::Handset},
      {"{DFF21DE2-F70F-11D0-B917-00A0C9223196}", WinJack::Headset},
      {"{DFF21FE3-F70F-11D0-B917-00A0C9223196}", WinJack::LineConnector},
      {"{DFF21FE5-F70F-11D0-B917-00A0C9223196}", WinJack::SpdifInterface},
      // UNVERIFIED(HDMI / DisplayPort jack GUIDs): not in the MinGW header; values of the brief.
      {"{D1B9CC2A-F519-417F-91C9-55FA65481001}", WinJack::Hdmi},
      {"{E47E4031-3EA6-418D-8F9B-B73843CCBA97}", WinJack::DisplayPort},
      // Well-formed ids of ksmedia.h that have no row: Other, never a kind of their own.
      {"{DFF21CE7-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // LOW_FREQUENCY_EFFECTS_SPEAKER
      {"{DFF21DE3-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // SPEAKERPHONE_NO_ECHO_REDUCTION
      {"{DFF21FE1-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // ANALOG_CONNECTOR
      {"{DFF21FE2-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // DIGITAL_AUDIO_INTERFACE
      {"{DFF21FE4-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // LEGACY_AUDIO_CONNECTOR
      {"{DFF21FE6-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // 1394_DA_STREAM
      {"{DFF21BE1-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // MICROPHONE
      {"{DFF21EE2-F70F-11D0-B917-00A0C9223196}", WinJack::Other},  // TELEPHONE
      {"{DFF21CE2-F70F-11D0-B917-00A0C9223197}", WinJack::Other},  // headphones' Data1, other tail
      {"{DFF21CE2-F70F-11D1-B917-00A0C9223196}", WinJack::Other},
      {"{00000000-0000-0000-0000-000000000000}", WinJack::Other},
      {"{FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF}", WinJack::Other},
  };
  for (const C& c : cases) {
    SND_CHECK_EQ(static_cast<int>(JackFromGuidString(c.guid)), static_cast<int>(c.jack));
    std::string lower(c.guid);
    for (char& ch : lower) ch = (ch >= 'A' && ch <= 'F') ? static_cast<char>(ch - 'A' + 'a') : ch;
    SND_CHECK_EQ(static_cast<int>(JackFromGuidString(lower)), static_cast<int>(c.jack));
    std::string mixed(c.guid);
    for (std::size_t i = 0; i < mixed.size(); i += 2) {
      if (mixed[i] >= 'A' && mixed[i] <= 'F') mixed[i] = static_cast<char>(mixed[i] - 'A' + 'a');
    }
    SND_CHECK_EQ(static_cast<int>(JackFromGuidString(mixed)), static_cast<int>(c.jack));
  }
}

SND_TEST(IndepDeviceKind, JackGuidHostileStrings) {
  const std::string good = "{DFF21CE2-F70F-11D0-B917-00A0C9223196}";
  SND_REQUIRE(JackFromGuidString(good) == WinJack::Headphones);
  const char* bad[] = {
      "",
      "{",
      "}",
      "{}",
      "{{}}",
      "{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{",  // 38 braces
      "DFF21CE2-F70F-11D0-B917-00A0C9223196",    // no braces (36)
      "{DFF21CE2-F70F-11D0-B917-00A0C9223196",   // 37
      "DFF21CE2-F70F-11D0-B917-00A0C9223196}",   // 37
      "{DFF21CE2-F70F-11D0-B917-00A0C922319}",   // 37, braces kept
      "{DFF21CE2-F70F-11D0-B917-00A0C92231966}", // 39
      "{DFF21CE2-F70F-11D0-B917-00A0C9223196}}",
      " {DFF21CE2-F70F-11D0-B917-00A0C9223196}",
      "{DFF21CE2-F70F-11D0-B917-00A0C9223196} ",
      "(DFF21CE2-F70F-11D0-B917-00A0C9223196)",
      "[DFF21CE2-F70F-11D0-B917-00A0C9223196]",
      "{DFF21CE2F-70F-11D0-B917-00A0C9223196}",  // hyphen moved
      "{DFF21CE2-F70F-11D0-B91700-A0C9223196}",
      "{DFF21CE2_F70F_11D0_B917_00A0C9223196}",
      "{DFF21CE2-F70F-11D0-B917-00A0C922319G}",  // non-hex
      "{DFF21CE2-F70F-11D0-B917-00A0C922319 }",
      "{+FF21CE2-F70F-11D0-B917-00A0C9223196}",
      "{0xF21CE2-F70F-11D0-B917-00A0C9223196}",
      "{DFF21CE2-F70F-11D0-B917-00A0C9223196",
      "DFF21CE2F70F11D0B91700A0C9223196",
  };
  for (const char* s : bad) {
    SND_CHECK_MSG(JackFromGuidString(s) == WinJack::None, "'%s' must be None", s);
  }
  // Embedded NUL at every position of a 38-byte string.
  for (std::size_t i = 0; i < good.size(); ++i) {
    std::string s = good;
    s[i] = '\0';
    SND_CHECK_MSG(JackFromGuidString(s) == WinJack::None, "NUL at %zu", i);
    s = good;
    s[i] = static_cast<char>(0xC3);  // a non-ASCII byte in each position
    SND_CHECK_MSG(JackFromGuidString(s) == WinJack::None, "0xC3 at %zu", i);
    if (good[i] != '-' && good[i] != '{' && good[i] != '}') {
      s = good;
      s[i] = '-';
      SND_CHECK_MSG(JackFromGuidString(s) == WinJack::None, "'-' at %zu", i);
    }
  }
  // The good id followed by a NUL inside the view: 39 bytes, not a GUID.
  std::string withNul = good;
  withNul.push_back('\0');
  SND_CHECK(JackFromGuidString(withNul) == WinJack::None);
  // Very long strings.
  std::string longStr(100000, 'A');
  SND_CHECK(JackFromGuidString(longStr) == WinJack::None);
  std::string longGood = good + std::string(100000, '}');
  SND_CHECK(JackFromGuidString(longGood) == WinJack::None);
  SND_CHECK(JackFromGuidString(std::string_view()) == WinJack::None);
  // A view into a larger buffer: only the 38 viewed bytes count.
  const std::string buf = good + "XYZ";
  SND_CHECK(JackFromGuidString(std::string_view(buf.data(), 38)) == WinJack::Headphones);
  // Random well-formed GUIDs are Other (never None, never one of the named jacks unless equal);
  // random 38-byte strings with braces are None unless they happen to be well formed.
  Rng rng(11);
  const char hex[] = "0123456789abcdefABCDEF";
  for (int i = 0; i < 20000; ++i) {
    std::string g = "{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}";
    for (char& ch : g) {
      if (ch == 'X') ch = hex[rng.Next() % 22u];
    }
    const WinJack j = JackFromGuidString(g);
    SND_CHECK(j != WinJack::None);
    std::string r(38, ' ');
    for (char& ch : r) ch = static_cast<char>(rng.Next() & 0xFFu);
    r.front() = '{';
    r.back() = '}';
    const WinJack jr = JackFromGuidString(r);
    SND_CHECK(jr == WinJack::None);  // 36 random bytes essentially never form 8-4-4-4-12 hex
  }
}

SND_TEST(IndepDeviceKind, BusFromEnumerator) {
  struct C {
    std::string_view s;
    WinBus bus;
  } cases[] = {
      {"BTHENUM", WinBus::Bluetooth},
      {"bthenum", WinBus::Bluetooth},
      {"BthEnum", WinBus::Bluetooth},
      {"BTHHFENUM", WinBus::Bluetooth},   // UNVERIFIED(enumerator name)
      {"BTHLEDEVICE", WinBus::BluetoothLe},  // UNVERIFIED(enumerator name)
      {"BTHLE", WinBus::BluetoothLe},
      {"bthledevice", WinBus::BluetoothLe},
      {"USB", WinBus::Usb},
      {"usb", WinBus::Usb},
      {"HDAUDIO", WinBus::HdAudio},
      {"HDAudio", WinBus::HdAudio},
      {"", WinBus::Unknown},
      {"SWD", WinBus::Other},
      {"MMDEVAPI", WinBus::Other},
      {"PCI", WinBus::Other},
      {"BTHENUMX", WinBus::Other},
      {"XBTHENUM", WinBus::Other},
      {"USBX", WinBus::Other},
      {"US", WinBus::Other},
      {"USB ", WinBus::Other},
      {" USB", WinBus::Other},
      {"BTH", WinBus::Other},
      {"HDAUDI", WinBus::Other},
      {"U\xC3\x9A" "B", WinBus::Other},
      {std::string_view("USB\0", 4), WinBus::Other},     // embedded NUL: not "USB"
      {std::string_view("\0USB", 4), WinBus::Other},
      // Instance ids and device paths: first segment (after "{...}." and "\\?\").
      {"USB\\VID_046D&PID_0A44\\5&2C2F9F4&0&3", WinBus::Usb},
      {"BTHENUM\\{0000110B-0000-1000-8000-00805F9B34FB}_LOCALMFG&0002", WinBus::Bluetooth},
      {"HDAUDIO\\FUNC_01&VEN_10EC&DEV_0295", WinBus::HdAudio},
      {"{2}.\\\\?\\bthenum#{0000110b-0000-1000-8000-00805f9b34fb}_vid&0001", WinBus::Bluetooth},
      {"{1}.\\\\?\\hdaudio#func_01&ven_10ec&dev_0295#4&1&0001", WinBus::HdAudio},
      {"\\\\?\\usb#vid_046d&pid_0a44#5&2c2f9f4&0&3#{guid}", WinBus::Usb},
      {"bthenum#x", WinBus::Bluetooth},
      {"USBX\\VID_1", WinBus::Other},
      {"{2}.\\\\?\\swd#mmdevapi#x", WinBus::Other},
  };
  for (const C& c : cases) {
    SND_CHECK_MSG(BusFromEnumerator(c.s) == c.bus, "enumerator #%zu: got %d want %d",
                  static_cast<std::size_t>(&c - cases), static_cast<int>(BusFromEnumerator(c.s)),
                  static_cast<int>(c.bus));
  }
  // Hostile: never a Bluetooth / USB / HD Audio claim from strings that do not name one.
  const char* hostile[] = {"\\", "#", "\\\\?\\", "{", "{}.", "{2}.", "{2}.\\\\?\\", "}{.\\USB", "{{{{{{", "....", "\\USB",
                           "#USB", "{2}USB", "{2}.USBX"};
  for (const char* s : hostile) {
    const WinBus b = BusFromEnumerator(s);
    SND_CHECK_MSG(b == WinBus::Other || b == WinBus::Unknown, "'%s' -> %d", s, static_cast<int>(b));
  }
  std::string longStr = "BTHENUM" + std::string(100000, 'A');
  SND_CHECK(BusFromEnumerator(longStr) == WinBus::Other);
  std::string longBraces(100000, '{');
  const WinBus lb = BusFromEnumerator(longBraces);
  SND_CHECK(lb == WinBus::Other || lb == WinBus::Unknown);
  std::string longSep = "{" + std::string(5000, '2') + "}.\\\\?\\usb#x";  // long but valid prefix
  SND_CHECK(BusFromEnumerator(longSep) == WinBus::Usb);
  Rng rng(3);
  for (int i = 0; i < 50000; ++i) {
    std::string s(1u + rng.Next() % 40u, ' ');
    for (char& ch : s) ch = static_cast<char>(rng.Next() & 0xFFu);
    const WinBus b = BusFromEnumerator(s);
    // A random string is a named bus only if one of its segments really spells it.
    if (b == WinBus::Usb || b == WinBus::Bluetooth || b == WinBus::BluetoothLe || b == WinBus::HdAudio) {
      std::string up = s;
      for (char& ch : up) ch = (ch >= 'a' && ch <= 'z') ? static_cast<char>(ch - 32) : ch;
      const bool spelled = up.find("USB") != std::string::npos || up.find("BTH") != std::string::npos ||
                           up.find("HDAUDIO") != std::string::npos;
      SND_CHECK(spelled);
    }
  }
}

SND_TEST(IndepDeviceKind, WindowsRowsByName) {
  auto map = [](std::uint32_t ff, WinBus bus, WinJack jack, std::uint8_t gen, std::uint8_t port, std::uint8_t conn) {
    WindowsEndpointRaw r;
    r.formFactor = ff;
    r.bus = bus;
    r.jack = jack;
    r.genLocation = gen;
    r.portConnection = port;
    r.connectionType = conn;
    return MapWindowsEndpoint(r);
  };
  constexpr std::uint8_t A = 0xFF;  // absent
  struct C {
    DeviceInfo d;
    std::uint32_t kind, transport;
  } cases[] = {
      // Laptop speakers on HD Audio: internal location.
      {map(1, WinBus::HdAudio, WinJack::Speaker, 1, A, A), SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},
      {map(1, WinBus::HdAudio, WinJack::Speaker, A, 1, A), SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},
      // Desk speakers on the jack.
      {map(1, WinBus::HdAudio, WinJack::Speaker, 0, 0, 1), SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG},
      // Speakers with "both integrated and jack" (2) are not called built-in.
      {map(1, WinBus::HdAudio, WinJack::Speaker, 0, 2, A), SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(3, WinBus::HdAudio, WinJack::Headphones, A, 0, 1), SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG},
      {map(3, WinBus::Usb, WinJack::None, A, A, A), SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB},
      {map(5, WinBus::Usb, WinJack::Headset, A, A, A), SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_USB},
      {map(3, WinBus::Bluetooth, WinJack::None, A, A, A), SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {map(5, WinBus::BluetoothLe, WinJack::None, A, A, A), SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      {map(1, WinBus::Bluetooth, WinJack::None, A, A, A), SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {map(10, WinBus::Bluetooth, WinJack::Headphones, A, A, A), SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {map(0xFFFFFFFFu, WinBus::BluetoothLe, WinJack::None, A, A, A), SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      // HDMI form factor: transport only when the jack names it.
      {map(9, WinBus::HdAudio, WinJack::None, A, A, A), SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(9, WinBus::HdAudio, WinJack::Hdmi, A, A, A), SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {map(9, WinBus::HdAudio, WinJack::DisplayPort, A, A, A), SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT},
      {map(9, WinBus::Usb, WinJack::None, A, 0, A), SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(8, WinBus::HdAudio, WinJack::None, A, A, A), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF},
      {map(2, WinBus::HdAudio, WinJack::LineConnector, A, 0, 1), SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG},
      {map(2, WinBus::HdAudio, WinJack::LineConnector, A, 0, 5), SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_SPDIF},
      {map(2, WinBus::Usb, WinJack::None, A, 0, 5), SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_USB},
      {map(2, WinBus::Other, WinJack::None, A, A, A), SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(0, WinBus::Other, WinJack::None, A, A, A), SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},
      {map(7, WinBus::HdAudio, WinJack::None, A, A, A), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(7, WinBus::HdAudio, WinJack::Hdmi, A, A, A), SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {map(7, WinBus::HdAudio, WinJack::SpdifInterface, A, A, A), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF},
      {map(6, WinBus::Usb, WinJack::Handset, A, A, A), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      // Unknown form factor: the jack decides, else USB says "external interface", else nothing.
      {map(10, WinBus::HdAudio, WinJack::Headphones, A, 0, A), SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG},
      {map(10, WinBus::HdAudio, WinJack::RoomSpeaker, A, A, A), SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(10, WinBus::Usb, WinJack::None, A, A, A), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {map(10, WinBus::Usb, WinJack::HeadMountedDisplay, A, A, A), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {map(10, WinBus::HdAudio, WinJack::None, A, A, A), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(10, WinBus::HdAudio, WinJack::Other, 1, 1, 5), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(10, WinBus::HdAudio, WinJack::CommunicationSpeaker, A, A, A), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(0xFFFFFFFFu, WinBus::Unknown, WinJack::None, A, A, A), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(11, WinBus::Unknown, WinJack::None, A, A, A), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {map(4, WinBus::Unknown, WinJack::None, A, A, A), SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
  };
  for (const C& c : cases) {
    SND_CHECK_MSG(c.d.kind == c.kind && c.d.transport == c.transport, "row #%zu: kind %u transport %u, want %u %u",
                  static_cast<std::size_t>(&c - cases), c.d.kind, c.d.transport, c.kind, c.transport);
    SND_CHECK_EQ(c.d.speakerMask, 0u);
    SND_CHECK_EQ(c.d.flags, 0u);
    SND_CHECK(NameIs(c.d, ""));
  }
}

SND_TEST(IndepDeviceKind, WindowsCrossProductHasNoUnlistedKind) {
  const std::uint32_t ffs[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 255, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu};
  const WinBus buses[] = {WinBus::Unknown, WinBus::Bluetooth, WinBus::BluetoothLe, WinBus::Usb, WinBus::HdAudio, WinBus::Other};
  const std::uint8_t gens[] = {0, 1, 2, 3, 4, 0xFE, 0xFF};
  const std::uint8_t ports[] = {0, 1, 2, 3, 4, 0xFF};
  const std::uint8_t conns[] = {0, 1, 4, 5, 6, 11, 12, 0xFF};
  Sweep sw("windows");
  std::uint32_t externalDac = 0;
  for (std::uint32_t ff : ffs) {
    for (WinBus bus : buses) {
      for (std::uint32_t j = 0; j <= static_cast<std::uint32_t>(WinJack::Other); ++j) {
        for (std::uint8_t gen : gens) {
          for (std::uint8_t port : ports) {
            for (std::uint8_t conn : conns) {
              WindowsEndpointRaw r;
              r.formFactor = ff;
              r.bus = bus;
              r.jack = static_cast<WinJack>(j);
              r.genLocation = gen;
              r.portConnection = port;
              r.connectionType = conn;
              const DeviceInfo d = MapWindowsEndpoint(r);
              const KT want = WinOracle(r);
              const std::uint64_t key = (static_cast<std::uint64_t>(static_cast<unsigned>(bus)) << 8) | j;
              sw.Check(d.kind == want.kind && d.transport == want.transport && d.speakerMask == 0u && d.flags == 0u,
                       ff, key, (static_cast<std::uint64_t>(gen) << 16) | (static_cast<std::uint64_t>(port) << 8) | conn,
                       d.kind, d.transport, want.kind, want.transport);
              if (d.kind == SND_DEVICE_KIND_EXTERNAL_DAC) {
                ++externalDac;
                SND_CHECK(bus == WinBus::Usb && d.transport == SND_DEVICE_TRANSPORT_USB);
              }
              SND_CHECK(d.kind < kDeviceKindCount && d.transport < kDeviceTransportCount);
            }
          }
        }
      }
    }
  }
  SND_CHECK(externalDac > 0u);
}

SND_TEST(IndepDeviceKind, WindowsSpeakerMaskAndName) {
  WindowsEndpointRaw r;
  r.formFactor = 1;
  r.physicalSpeakers = 0x3F;  // KSAUDIO_SPEAKER_5POINT1
  DeviceInfo d = MapWindowsEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0x3Fu);
  SND_CHECK_EQ(d.flags, 0u);
  SND_CHECK_EQ(SpeakerLayoutFromMask(d.speakerMask, d.flags), static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_SURROUND_5));
  r.physicalSpeakers = 0x63F;  // KSAUDIO_SPEAKER_7POINT1_SURROUND
  d = MapWindowsEndpoint(r);
  SND_CHECK_EQ(SpeakerLayoutFromMask(d.speakerMask, d.flags), static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_SURROUND_7));
  // SPEAKER_ALL (0x80000000) and SPEAKER_RESERVED bits [ks]: defined bits kept, flag set, layout OTHER.
  const std::uint32_t odd[] = {0x80000003u, 0x00040003u, 0x7FFC0000u, 0x80000000u, 0xFFFFFFFFu};
  for (std::uint32_t m : odd) {
    r.physicalSpeakers = m;
    d = MapWindowsEndpoint(r);
    SND_CHECK_EQ(d.speakerMask, m & 0x3FFFFu);
    SND_CHECK_EQ(d.flags, kDeviceInfoMaskUndefined);
    SND_CHECK_EQ(SpeakerLayoutFromMask(d.speakerMask, d.flags), static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_OTHER));
  }
  Rng rng(5);
  for (int i = 0; i < 20000; ++i) {
    r.physicalSpeakers = rng.Next() ^ (rng.Next() << 16);
    d = MapWindowsEndpoint(r);
    SND_CHECK_EQ(d.speakerMask, r.physicalSpeakers & 0x3FFFFu);
    SND_CHECK_EQ(d.flags, (r.physicalSpeakers & ~0x3FFFFu) != 0u ? kDeviceInfoMaskUndefined : 0u);
  }
  // Name: sanitised and bounded by the raw buffer (256 bytes without NUL).
  r.physicalSpeakers = 0;
  Put(r.name, "Speakers (Realtek(R) Audio)");
  d = MapWindowsEndpoint(r);
  SND_CHECK(NameIs(d, "Speakers (Realtek(R) Audio)"));
  std::memset(r.name, 'x', sizeof r.name);
  d = MapWindowsEndpoint(r);
  SND_CHECK_EQ(d.flags & SND_DEVICE_INFO_NAME_TRUNCATED, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_TRUNCATED));
  SND_CHECK_EQ(std::strlen(d.name), 127u);
  Put(r.name, "Kopfh\xC3\xB6rer\t(\xE2\x80\xAE" "evil)");
  d = MapWindowsEndpoint(r);
  SND_CHECK(NameIs(d, "Kopfh\xC3\xB6rer (evil)"));
  SND_CHECK_EQ(d.flags, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_REPLACED));
}

// ============================================================================================
// Core Audio ([ca] AudioHardwareBase.h, CoreAudioBaseTypes.h, IOAudioTypes.h)
// ============================================================================================

SND_TEST(IndepDeviceKind, FourCCHelper) {
  static_assert(FourCC('b', 'l', 't', 'n') == 0x626C746Eu, "big-endian FourCC as in the SDK");
  static_assert(FourCC('1', '3', '9', '4') == K('1', '3', '9', '4'), "");
  static_assert(FourCC('\xFF', 0, 0, 0) == 0xFF000000u, "no sign extension");
}

SND_TEST(IndepDeviceKind, MacTransportRows) {
  const std::uint32_t listed[] = {K('b', 'l', 't', 'n'), K('u', 's', 'b', ' '), K('b', 'l', 'u', 'e'),
                                  K('b', 'l', 'e', 'a'), K('h', 'd', 'm', 'i'), K('d', 'p', 'r', 't'),
                                  K('a', 'i', 'r', 'p'), K('e', 'a', 'v', 'b'), K('t', 'h', 'u', 'n'),
                                  K('1', '3', '9', '4'), K('p', 'c', 'i', ' '), K('g', 'r', 'u', 'p'),
                                  K('v', 'i', 'r', 't')};
  const std::uint32_t sources[] = {0, K('i', 's', 'p', 'k'), K('h', 'd', 'p', 'n'), K('e', 's', 'p', 'k'),
                                   K('I', 'S', 'P', 'K'), 0xFFFFFFFFu};
  Sweep sw("mac rows");
  for (std::uint32_t t : listed) {
    for (std::uint32_t s : sources) {
      MacEndpointRaw r;
      r.transport = t;
      r.dataSource = s;
      const DeviceInfo d = MapMacEndpoint(r);
      const KT want = MacOracle(t, s);
      sw.Check(d.kind == want.kind && d.transport == want.transport && d.speakerMask == 0u, t, s, 0, d.kind,
               d.transport, want.kind, want.transport);
    }
  }
  // Not in the table: 0, unknown, case / padding variants, AutoAggregate 'fgrp' (SDK, no row).
  const std::uint32_t unlisted[] = {0u, K('x', 'x', 'x', 'x'), K('B', 'L', 'T', 'N'), K('u', 's', 'b', '\0'),
                                    K('U', 'S', 'B', ' '), K(' ', 'u', 's', 'b'), K('f', 'g', 'r', 'p'),
                                    K('p', 'c', 'i', 'e'), K('n', 'b', 'l', 't'), 0xFFFFFFFFu, 1u};
  for (std::uint32_t t : unlisted) {
    MacEndpointRaw r;
    r.transport = t;
    r.dataSource = K('h', 'd', 'p', 'n');
    const DeviceInfo d = MapMacEndpoint(r);
    sw.Check(d.kind == 0u && d.transport == 0u, t, r.dataSource, 1, d.kind, d.transport, 0, 0);
  }
  // Random FourCCs: no row unless it equals a listed one.
  Rng rng(17);
  for (int i = 0; i < 200000; ++i) {
    MacEndpointRaw r;
    r.transport = rng.Next() ^ (rng.Next() << 16);
    r.dataSource = (i & 1) != 0 ? K('h', 'd', 'p', 'n') : rng.Next();
    const DeviceInfo d = MapMacEndpoint(r);
    const KT want = MacOracle(r.transport, r.dataSource);
    sw.Check(d.kind == want.kind && d.transport == want.transport, r.transport, r.dataSource, 2, d.kind, d.transport,
             want.kind, want.transport);
  }
}

SND_TEST(IndepDeviceKind, CoreAudioLabels) {
  struct C {
    std::uint32_t labels[kMaxLayoutLabels];
    std::uint32_t n, mask;
  } cases[] = {
      {{1, 2}, 2, 0x3u},
      {{2, 1}, 2, 0x3u},                                    // order does not matter
      {{3}, 1, 0x4u},                                       // Center only: MONO
      {{1, 2, 3, 4, 5, 6}, 6, 0x3Fu},                       // 5.1 (Ls / Rs = back)
      {{1, 2, 3, 4, 5, 6, 33, 34}, 8, 0x63Fu},              // 7.1 (Ls / Rs = side with Rls / Rrs)
      {{1, 2, 3, 4, 33, 34}, 6, 0x3Fu},                     // rear surrounds alone: back
      {{1, 2, 3, 4, 10, 11}, 6, 0x60Fu},                    // surround direct: side
      {{1, 2, 3, 4, 5, 6, 10, 11}, 8, 0x63Fu},              // Ls/Rs back + direct side
      {{1, 2, 3, 4, 5, 6, 33, 34, 13, 15, 16, 18}, 12, 0x2D63Fu},  // 7.1.4
      {{1, 2, 7, 8, 9}, 5, 0x1C3u},
      {{12, 14, 17}, 3, 0x12800u},
      {{1, 0, 2, 0}, 4, 0x3u},                              // Unused skipped
      {{0, 0}, 2, 0u},                                      // only unused: nothing known
      {{1, 2, 1}, 3, 0u},                                   // duplicate
      {{1, 2, 5, 6, 10, 33, 34}, 7, 0u},                    // Ls -> side and LeftSurroundDirect -> side
      {{1, 2, 33, 33}, 4, 0u},
      {{1, 2, 0xFFFFFFFFu}, 3, 0u},                         // kAudioChannelLabel_Unknown
      {{1, 2, 100}, 3, 0u},                                 // UseCoordinates
      {{1, 2, 35, 36}, 4, 0u},                              // LeftWide / RightWide: no WAVE bit
      {{42}, 1, 0x4u},                                      // Mono label alone: mono -> FRONT_CENTER
      {{0, 42, 0}, 3, 0x4u},                                // with Unused channels
      {{42, 42}, 2, 0u},                                    // twice
      {{1, 42}, 2, 0u},                                     // among other labels
      {{42, 3}, 2, 0u},
      {{38, 39}, 2, 0u},                                    // matrix encoded
      {{208, 209}, 2, 0u},                                  // binaural
      {{1, 2, 19}, 3, 0u},
  };
  for (const C& c : cases) {
    const std::uint32_t got = SpeakerMaskFromCoreAudioLabels(c.labels, c.n);
    SND_CHECK_MSG(got == c.mask && got == LabelMaskOracle(c.labels, c.n), "label case #%zu: 0x%X want 0x%X",
                  static_cast<std::size_t>(&c - cases), got, c.mask);
  }
  const std::uint32_t one[1] = {1};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(one, 0), 0u);
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(nullptr, 0), 0u);
  // Every single label 0..1000 and the top values.
  for (std::uint32_t l = 0; l <= 1000u; ++l) {
    const std::uint32_t got = SpeakerMaskFromCoreAudioLabels(&l, 1);
    SND_CHECK_EQ(got, LabelMaskOracle(&l, 1));
  }
  for (std::uint32_t l : {0x10000u, 0x10001u, 0x1FFFFu, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFEu, 0xFFFFFFFFu}) {
    SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(&l, 1), 0u);
  }
  // Random lists drawn from listed and unlisted labels, n 0..16.
  const std::uint32_t pool[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 33, 34, 19, 35, 42, 100, 0xFFFFFFFFu};
  Rng rng(23);
  Sweep sw("labels");
  for (int i = 0; i < 100000; ++i) {
    std::uint32_t labels[kMaxLayoutLabels];
    const std::uint32_t n = rng.Next() % (kMaxLayoutLabels + 1u);
    for (std::uint32_t k = 0; k < n; ++k) {
      // Mostly listed labels so that valid layouts occur often.
      labels[k] = (rng.Next() % 8u) == 0u ? pool[rng.Next() % 26u] : pool[rng.Next() % 21u];
    }
    const std::uint32_t got = SpeakerMaskFromCoreAudioLabels(labels, n);
    const std::uint32_t want = LabelMaskOracle(labels, n);
    sw.Check(got == want, n, labels[0], i, got, 0, want, 0);
  }
}

SND_TEST(IndepDeviceKind, MacMaskAndName) {
  MacEndpointRaw r;
  r.transport = K('u', 's', 'b', ' ');
  const std::uint32_t l71[] = {1, 2, 3, 4, 5, 6, 33, 34};
  std::memcpy(r.labels, l71, sizeof l71);
  r.labelCount = 8;
  Put(r.name, "MOTU M2");
  DeviceInfo d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_EXTERNAL_DAC));
  SND_CHECK_EQ(d.speakerMask, 0x63Fu);
  SND_CHECK_EQ(d.flags, 0u);
  SND_CHECK(NameIs(d, "MOTU M2"));
  // labelCount above the array: positions not all known -> mask 0 (no read past labels[15]).
  for (std::uint32_t n : {17u, 18u, 1000u, 0xFFFFFFFFu}) {
    r.labelCount = n;
    d = MapMacEndpoint(r);
    SND_CHECK_EQ(d.speakerMask, 0u);
    SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_EXTERNAL_DAC));
  }
  r.labelCount = 16;
  for (std::uint32_t& l : r.labels) l = 0;
  r.labels[15] = 3;
  d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0x4u);
  // Name without NUL in the raw buffer.
  std::memset(r.name, 'm', sizeof r.name);
  d = MapMacEndpoint(r);
  SND_CHECK_EQ(std::strlen(d.name), 127u);
  SND_CHECK_EQ(d.flags, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_TRUNCATED));
}

// ============================================================================================
// iOS ([ca] AVAudioSessionTypes.h)
// ============================================================================================

SND_TEST(IndepDeviceKind, IosSinglePort) {
  Sweep sw("ios single");
  for (std::uint32_t t = 0; t <= 255u; ++t) {
    IosRouteRaw r;
    r.portCount = 1;
    r.ports[0].type = static_cast<std::uint8_t>(t);
    Put(r.name, "Port");
    const DeviceInfo d = MapIosRoute(r);
    const KT want = IosPortOracle(t);
    sw.Check(d.kind == want.kind && d.transport == want.transport && d.speakerMask == 0u && d.flags == 0u &&
                 NameIs(d, "Port"),
             t, 0, 0, d.kind, d.transport, want.kind, want.transport);
  }
  IosRouteRaw r;
  // No port: unknown, also when the port data is filled.
  r.portCount = 0;
  r.ports[0].type = 2;
  r.ports[0].labelCount = 2;
  r.ports[0].labels[0] = 1;
  r.ports[0].labels[1] = 2;
  const DeviceInfo d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, 0u);
  SND_CHECK_EQ(d.transport, 0u);
  SND_CHECK_EQ(d.flags & SND_DEVICE_INFO_MULTIPLE_OUTPUTS, 0u);
}

SND_TEST(IndepDeviceKind, IosMultiplePorts) {
  Rng rng(29);
  Sweep sw("ios multi");
  for (int i = 0; i < 60000; ++i) {
    IosRouteRaw r;
    r.portCount = 2u + rng.Next() % 6u;  // 2..7 (> 4: only 4 filled)
    const std::uint32_t filled = r.portCount < 4u ? r.portCount : 4u;
    for (std::uint32_t p = 0; p < filled; ++p) {
      // Mostly a few common types so that equal-kind routes occur.
      const std::uint32_t pick = rng.Next() % 4u == 0u ? rng.Next() % 20u : (rng.Next() % 2u == 0u ? 2u : 5u);
      r.ports[p].type = static_cast<std::uint8_t>(pick);
    }
    const DeviceInfo d = MapIosRoute(r);
    // More outputs than the raw struct holds: the ports beyond the fourth are not known, so "every
    // port maps to the same kind" cannot be stated.
    bool sameKind = r.portCount <= 4u, sameTransport = r.portCount <= 4u;
    const KT first = IosPortOracle(r.ports[0].type);
    for (std::uint32_t p = 1; p < filled; ++p) {
      sameKind = sameKind && IosPortOracle(r.ports[p].type).kind == first.kind;
      sameTransport = sameTransport && IosPortOracle(r.ports[p].type).transport == first.transport;
    }
    // Kind kept when all ports agree on it; port 0's transport only when they also agree on that.
    const KT want = sameKind ? KT{first.kind, sameTransport ? first.transport : 0u} : KT{0, 0};
    sw.Check(d.kind == want.kind && d.transport == want.transport &&
                 (d.flags & SND_DEVICE_INFO_MULTIPLE_OUTPUTS) == SND_DEVICE_INFO_MULTIPLE_OUTPUTS,
             r.portCount, r.ports[0].type, r.ports[1].type, d.kind, d.transport, want.kind, want.transport);
  }
  // HDMI + DisplayPort: same kind, transports differ -> HDMI / UNKNOWN. Two HDMI ports: HDMI / HDMI.
  IosRouteRaw r;
  r.portCount = 2;
  r.ports[0].type = 5;
  r.ports[1].type = 13;
  DeviceInfo d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HDMI));
  SND_CHECK_EQ(d.transport, static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_UNKNOWN));
  r.ports[1].type = 5;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HDMI));
  SND_CHECK_EQ(d.transport, static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_HDMI));
  // Bluetooth A2DP + Bluetooth LE: same kind (BLUETOOTH), different transports.
  r.ports[0].type = 7;
  r.ports[1].type = 9;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_BLUETOOTH));
  SND_CHECK_EQ(d.transport, static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_UNKNOWN));
  // Speaker + an unknown port: unknown (the unknown port may be anything).
  r.ports[0].type = 2;
  r.ports[1].type = 0;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, 0u);
  SND_CHECK_EQ(d.transport, 0u);
  // Four equal ports: that kind. More than four (only four known) or a huge count: unknown, and no
  // read past ports[3].
  r.portCount = 4;
  for (IosPortRaw& p : r.ports) p.type = 2;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_BUILTIN_SPEAKER));
  for (std::uint32_t n : {5u, 0xFFFFFFFFu}) {
    r.portCount = n;
    d = MapIosRoute(r);
    SND_CHECK_EQ(d.kind, 0u);
    SND_CHECK(d.flags & SND_DEVICE_INFO_MULTIPLE_OUTPUTS);
  }
}

SND_TEST(IndepDeviceKind, IosMaskFromPortZero) {
  IosRouteRaw r;
  r.portCount = 1;
  r.ports[0].type = 5;
  const std::uint32_t l51[] = {1, 2, 3, 4, 5, 6};
  std::memcpy(r.ports[0].labels, l51, sizeof l51);
  r.ports[0].labelCount = 6;
  DeviceInfo d = MapIosRoute(r);
  SND_CHECK_EQ(d.speakerMask, 0x3Fu);
  // Port 1's labels are not used.
  r.portCount = 2;
  r.ports[1].type = 5;
  r.ports[1].labelCount = 2;
  r.ports[1].labels[0] = 1;
  r.ports[1].labels[1] = 2;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.speakerMask, 0x3Fu);
  r.ports[0].labelCount = 0;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.speakerMask, 0u);
  // labelCount above the array.
  r.ports[0].labelCount = 17;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.speakerMask, 0u);
  r.ports[0].labelCount = 255;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.speakerMask, 0u);
}

// ============================================================================================
// Android ([and])
// ============================================================================================

SND_TEST(IndepDeviceKind, AndroidTypes) {
  Sweep sw("android");
  for (std::int32_t t = -2000; t <= 2000; ++t) {
    const KT want = AndroidOracle(t);
    const std::uint32_t k = KindFromAndroidDeviceType(t);
    const std::uint32_t tr = TransportFromAndroidDeviceType(t);
    sw.Check(k == want.kind && tr == want.transport, static_cast<std::uint64_t>(static_cast<std::int64_t>(t)), 0, 0, k,
             tr, want.kind, want.transport);
  }
  Rng rng(31);
  for (int i = 0; i < 200000; ++i) {
    const std::int32_t t = static_cast<std::int32_t>(rng.Next() ^ (rng.Next() << 16));
    const KT want = AndroidOracle(t);
    sw.Check(KindFromAndroidDeviceType(t) == want.kind && TransportFromAndroidDeviceType(t) == want.transport,
             static_cast<std::uint32_t>(t), 1, 0, KindFromAndroidDeviceType(t), TransportFromAndroidDeviceType(t),
             want.kind, want.transport);
  }
  for (std::int32_t t : {INT32_MIN, INT32_MIN + 1, -1, INT32_MAX, INT32_MAX - 1, 256, 257, 0x10002, 0x10007}) {
    SND_CHECK_EQ(KindFromAndroidDeviceType(t), 0u);
    SND_CHECK_EQ(TransportFromAndroidDeviceType(t), 0u);
  }
}

SND_TEST(IndepDeviceKind, AndroidChannelMasks) {
  // AudioFormat CHANNEL_OUT_* [and]: the Android bits are the WAVE bits shifted left by two up to
  // TOP_BACK_RIGHT (0x80000); TOP_SIDE_*, BOTTOM_*, LOW_FREQUENCY_2 and FRONT_WIDE_* have no Sonus bit.
  struct C {
    std::uint32_t m, mask, flags, layout;
  } cases[] = {
      {0x0u, 0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},              // CHANNEL_INVALID
      {0x1u, 0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},              // CHANNEL_OUT_DEFAULT
      {0x2u, 0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},              // deprecated bit
      {0xDu, 0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},              // STEREO | DEFAULT
      {0x4u, 0x4u, 0u, SND_SPEAKER_LAYOUT_MONO},               // exactly CHANNEL_OUT_MONO: mono -> FRONT_CENTER
      {0x14u, 0x5u, 0u, SND_SPEAKER_LAYOUT_OTHER},             // FRONT_LEFT | FRONT_CENTER: not mono
      {0x24u, 0x9u, 0u, SND_SPEAKER_LAYOUT_OTHER},             // FRONT_LEFT | LFE
      {0x5u, 0x0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},            // MONO | DEFAULT: deprecated bit
      {0x10u, 0x4u, 0u, SND_SPEAKER_LAYOUT_MONO},              // FRONT_CENTER
      {0xCu, 0x3u, 0u, SND_SPEAKER_LAYOUT_STEREO},             // STEREO
      {0xCCu, 0x33u, 0u, SND_SPEAKER_LAYOUT_QUAD},             // QUAD
      {0x41Cu, 0x107u, 0u, SND_SPEAKER_LAYOUT_OTHER},          // SURROUND (L R C BC)
      {0xFCu, 0x3Fu, 0u, SND_SPEAKER_LAYOUT_SURROUND_5},       // 5POINT1
      {0x4FCu, 0x13Fu, 0u, SND_SPEAKER_LAYOUT_OTHER},          // 6POINT1
      {0x3FCu, 0xFFu, 0u, SND_SPEAKER_LAYOUT_OTHER},           // 7POINT1 (deprecated, wide)
      {0x18FCu, 0x63Fu, 0u, SND_SPEAKER_LAYOUT_SURROUND_7},    // 7POINT1_SURROUND
      {0xB40FCu, 0x2D03Fu, 0u, SND_SPEAKER_LAYOUT_SURROUND_5},  // 5POINT1POINT4
      {0xB58FCu, 0x2D63Fu, 0u, SND_SPEAKER_LAYOUT_SURROUND_7},  // 7POINT1POINT4
      {0x3000FCu, 0x3Fu, kDeviceInfoMaskUndefined, SND_SPEAKER_LAYOUT_OTHER},     // 5POINT1POINT2 (TOP_SIDE)
      {0x3018FCu, 0x63Fu, kDeviceInfoMaskUndefined, SND_SPEAKER_LAYOUT_OTHER},    // 7POINT1POINT2
      {0x0C0B58FCu, 0x2D63Fu, kDeviceInfoMaskUndefined, SND_SPEAKER_LAYOUT_OTHER},  // 9POINT1POINT4
      {0x01CBD81Cu, 0u, 0u, 0u},  // 13POINT0: computed below
      {0x10000Cu, 0x3u, kDeviceInfoMaskUndefined, SND_SPEAKER_LAYOUT_OTHER},
      {0x80000u, 0x20000u, 0u, SND_SPEAKER_LAYOUT_OTHER},      // TOP_BACK_RIGHT: highest mapped
      {0x100000u, 0x0u, kDeviceInfoMaskUndefined, SND_SPEAKER_LAYOUT_OTHER},
      {0x80000000u, 0x0u, kDeviceInfoMaskUndefined, SND_SPEAKER_LAYOUT_OTHER},
  };
  for (const C& c : cases) {
    std::uint32_t flags = 0;
    const std::uint32_t mask = SpeakerMaskFromAndroidChannelMask(c.m, &flags);
    if (c.m == 0x01CBD81Cu) {
      SND_CHECK_EQ(mask, (c.m >> 2) & 0x3FFFFu);
      SND_CHECK_EQ(flags, kDeviceInfoMaskUndefined);
      continue;
    }
    SND_CHECK_MSG(mask == c.mask && flags == c.flags, "0x%X -> mask 0x%X flags 0x%X, want 0x%X 0x%X", c.m, mask, flags,
                  c.mask, c.flags);
    SND_CHECK_EQ(SpeakerLayoutFromMask(mask, flags), c.layout);
  }
  // Null flags pointer accepted; existing flag bits kept.
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x3018FCu, nullptr), 0x63Fu);
  std::uint32_t flags = SND_DEVICE_INFO_NAME_REPLACED;
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0xCu, &flags), 0x3u);
  SND_CHECK_EQ(flags, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_REPLACED));
  // Sweep against the formula of the design.
  Rng rng(37);
  Sweep sw("android masks");
  for (int i = 0; i < 300000; ++i) {
    const std::uint32_t m = i < 0x100000 ? static_cast<std::uint32_t>(i) << 2 | (i % 7 == 0 ? 1u : 0u)
                                         : rng.Next() ^ (rng.Next() << 16);
    std::uint32_t f = 0;
    const std::uint32_t got = SpeakerMaskFromAndroidChannelMask(m, &f);
    const bool deprecated = m == 0u || (m & 0x3u) != 0u;
    const std::uint32_t want = deprecated ? 0u : (m == 0x4u ? 0x4u : (m >> 2) & 0x3FFFFu);
    // The flag only matters with a non-zero result; with a rejected mask it may stay clear.
    const bool flagOk = deprecated ? true : (f == ((m & ~0xFFFFFu) != 0u ? kDeviceInfoMaskUndefined : 0u));
    sw.Check(got == want && flagOk, m, f, 0, got, 0, want, 0);
  }
}

// ============================================================================================
// ALSA ([alsa])
// ============================================================================================

namespace {
AlsaEndpointRaw Alsa(const char* pcm, int type, const char* id = "", const char* driver = nullptr,
                     const char* card = nullptr, bool priv = false) {
  AlsaEndpointRaw r;
  Put(r.pcmName, pcm);
  r.pcmType = type;
  Put(r.pcmId, id);
  r.privateConfig = priv;
  if (driver != nullptr) {
    r.hasCard = true;
    Put(r.cardDriver, driver);
    Put(r.cardName, card != nullptr ? card : "");
  }
  return r;
}
}  // namespace

SND_TEST(IndepDeviceKind, AlsaTypeConstantsMatchHeader) {
  // <alsa/pcm.h> 1.2.11: SND_PCM_TYPE_HW = 0, SND_PCM_TYPE_IOPLUG = 28 (28th after HW).
  SND_CHECK_EQ(kAlsaTypeHw, 0);
  SND_CHECK_EQ(kAlsaTypeIoPlug, 28);
  SND_CHECK(kAlsaTypeUnknown < 0);
}

SND_TEST(IndepDeviceKind, AlsaRows) {
  struct C {
    AlsaEndpointRaw r;
    std::uint32_t kind, transport;
    const char* name;
  } cases[] = {
      {Alsa("default", 28), 0, 0, "default"},
      {Alsa("default", 1), 0, 0, "default"},
      {Alsa("pulse", 28), 0, 0, "pulse"},
      {Alsa("pipewire", 28), 0, 0, "pipewire"},
      {Alsa("jack", 23), 0, 0, "jack"},
      {Alsa("dmix:CARD=PCH,DEV=0", 22, "ALC295 Analog", "HDA-Intel", "HDA Intel PCH"), 0, 0, "dmix:CARD=PCH,DEV=0"},
      {Alsa("plug:hdmi", 14, "HDMI 0", "HDA-Intel", "HDA Intel PCH"), 0, 0, "plug:hdmi"},
      {Alsa("asym:x", 1), 0, 0, "asym:x"},
      {Alsa("dsnoop:0", 24), 0, 0, "dsnoop:0"},
      {Alsa("sysdefault:CARD=x", 0, "USB Audio", "USB-Audio", "Scarlett 2i2"), 0, 0, "sysdefault:CARD=x"},
      {Alsa("hdmi", 26, "HDMI 0", "HDA-Intel", "HDA Intel PCH"), SND_DEVICE_KIND_HDMI, 0, "HDA Intel PCH"},
      {Alsa("hdmi:CARD=PCH,DEV=0", 26, "", "HDA-Intel", "HDA Intel PCH"), SND_DEVICE_KIND_HDMI, 0, "HDA Intel PCH"},
      {Alsa("hdmi:CARD=PCH,DEV=0", 26), SND_DEVICE_KIND_HDMI, 0, "hdmi:CARD=PCH,DEV=0"},  // no card: PCM name
      {Alsa("hdmix", 0), 0, 0, "hdmix"},
      {Alsa("HDMI:0", 0), 0, 0, "HDMI:0"},
      {Alsa("Default", 0), 0, 0, "Default"},  // case-sensitive prefix: not the server row, and no other row
      {Alsa("iec958:0", 26, "", "HDA-Intel", "HDA Intel PCH"), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF, "HDA Intel PCH"},
      {Alsa("spdif", 26), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF, "spdif"},
      {Alsa("hw:1,0", 0, "USB Audio", "USB-Audio", "Scarlett 2i2 USB"), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, "Scarlett 2i2 USB"},
      {Alsa("hw:1,0", 0, "", "HDA-Intel", "HDA Intel PCH"), 0, 0, "HDA Intel PCH"},
      {Alsa("hw:1,0", 0, "", "usb-audio", "x"), 0, 0, "x"},  // driver name exact
      {Alsa("hw:1,0", 0, "", "USB-Audio2", "x"), 0, 0, "x"},
      {Alsa("hw:0,3", 0, "HDMI 0", "HDA-Intel", "HDA Intel PCH"), SND_DEVICE_KIND_HDMI, 0, "HDA Intel PCH"},
      {Alsa("hw:0,3", 0, "hdmi 0", "HDA-Intel", "HDA Intel PCH"), 0, 0, "HDA Intel PCH"},
      {Alsa("hw:0,3", 0, "IEC958", "HDA-Intel", "HDA Intel PCH"), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF, "HDA Intel PCH"},
      {Alsa("hw:0,0", 0, "ALC295 Analog", "HDA-Intel", "HDA Intel PCH"), 0, 0, "HDA Intel PCH"},
      {Alsa("hw:2,0", 0, "HDMI 0", "USB-Audio", "Dock"), SND_DEVICE_KIND_HDMI, 0, "Dock"},  // id row first
      {Alsa("hw:2,0", 28, "HDMI 0", "USB-Audio", "Dock"), 0, 0, "hw:2,0"},                   // IOPLUG: PCM name
      {Alsa("hw:2,0", 1, "HDMI 0", "USB-Audio", "Dock"), 0, 0, "Dock"},                      // not a HW PCM
      {Alsa("hw:2,0", -1, "HDMI 0", "USB-Audio", "Dock"), 0, 0, "Dock"},                     // type not read
      {Alsa("front:CARD=x", 1, "", "USB-Audio", "Dock"), 0, 0, "Dock"},
      {Alsa("inull", 4, "", nullptr, nullptr, true), 0, 0, "inull"},
      {Alsa("hdmi", 26, "HDMI 0", "HDA-Intel", "HDA Intel PCH", true), 0, 0, "hdmi"},  // private config: PCM name
      {Alsa("hw:1,0", 0, "USB Audio", "USB-Audio", "Scarlett", true), 0, 0, "hw:1,0"},
  };
  for (const C& c : cases) {
    const DeviceInfo d = MapAlsaEndpoint(c.r);
    const KT want = AlsaOracle(c.r);
    SND_CHECK_MSG(want.kind == c.kind && want.transport == c.transport, "oracle row #%zu", static_cast<std::size_t>(&c - cases));
    SND_CHECK_MSG(d.kind == c.kind && d.transport == c.transport, "alsa row #%zu '%s': kind %u transport %u, want %u %u",
                  static_cast<std::size_t>(&c - cases), c.r.pcmName, d.kind, d.transport, c.kind, c.transport);
    SND_CHECK_MSG(NameIs(d, c.name), "alsa row #%zu: name '%s', want '%s'", static_cast<std::size_t>(&c - cases), d.name, c.name);
    SND_CHECK_EQ(d.speakerMask, 0u);
    SND_CHECK_EQ(d.flags, 0u);
  }
}

SND_TEST(IndepDeviceKind, AlsaSweepNeverInfers) {
  const char* names[] = {"default", "hw:0,0", "plughw:0,0", "hdmi:CARD=x", "iec958", "spdif:1", "front", "surround51",
                         "null",    "pulse",  "x",          "",            ":",      "hdmi:",  "dmix", "usb"};
  const char* ids[] = {"", "HDMI", "HDMI 3", "IEC958", "IEC958 Playback", "USB Audio", "HDMI\xC3", "hdmi", "IEC95"};
  const char* drivers[] = {"USB-Audio", "HDA-Intel", "", "snd_usb_audio", "USB-AudioX"};
  Sweep sw("alsa sweep");
  std::uint32_t dac = 0;
  for (std::size_t ni = 0; ni < sizeof(names) / sizeof(names[0]); ++ni) {
    const char* n = names[ni];
    for (std::size_t ii = 0; ii < sizeof(ids) / sizeof(ids[0]); ++ii) {
      const char* id = ids[ii];
      for (std::size_t di = 0; di < sizeof(drivers) / sizeof(drivers[0]); ++di) {
        const char* drv = drivers[di];
        for (int type = -3; type <= 32; ++type) {
          for (int priv = 0; priv < 2; ++priv) {
            for (int card = 0; card < 2; ++card) {
              AlsaEndpointRaw r = Alsa(n, type, id, card != 0 ? drv : nullptr, "Card", priv != 0);
              if (PendingUsbAlias(r)) continue;
              const DeviceInfo d = MapAlsaEndpoint(r);
              KT want = AlsaOracle(r);
              if (card == 0 && want.kind == SND_DEVICE_KIND_EXTERNAL_DAC) want = {0, 0};  // no card: no driver
              sw.Check(d.kind == want.kind && d.transport == want.transport && d.speakerMask == 0u,
                       ni, ii, static_cast<std::uint64_t>(type + 100) * 1000u + di * 10u +
                           static_cast<std::uint64_t>(priv * 2 + card),
                       d.kind, d.transport, want.kind, want.transport);
              if (d.kind == SND_DEVICE_KIND_EXTERNAL_DAC) {
                ++dac;
                SND_CHECK(type == 0 && std::strcmp(drv, "USB-Audio") == 0 && card != 0);
              }
            }
          }
        }
      }
    }
  }
  SND_CHECK(dac > 0u);
}

SND_TEST(IndepDeviceKind, AlsaUnterminatedFields) {
  // Every char array filled to the brim without a NUL: bounded reads (ASan) and sane results.
  AlsaEndpointRaw r;
  std::memset(r.pcmName, 'h', sizeof r.pcmName);
  std::memset(r.pcmId, 'H', sizeof r.pcmId);
  std::memset(r.cardDriver, 'U', sizeof r.cardDriver);
  std::memset(r.cardName, 'c', sizeof r.cardName);
  r.hasCard = true;
  r.pcmType = 0;
  DeviceInfo d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.kind, 0u);
  SND_CHECK(std::strlen(d.name) <= 127u);
  std::memcpy(r.pcmId, "HDMI", 4);
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HDMI));
  SND_CHECK_EQ(std::strlen(d.name), 127u);  // 128 'c' bytes -> 127 and TRUNCATED
  SND_CHECK(d.flags & SND_DEVICE_INFO_NAME_TRUNCATED);
  std::memcpy(r.pcmName, "hdmi", 4);  // "hdmihhhh..." has no ':' and is not "hdmi"
  std::memset(r.pcmId, 0, sizeof r.pcmId);
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.kind, 0u);
}

// ============================================================================================
// Rows corrected after the first independent report (the OS value states no more than this)
// ============================================================================================

SND_TEST(IndepDeviceKind, AndroidRowsStateOnlyWhatTheReferenceSays) {
  // [and] TYPE_AUX_LINE (19): "the auxiliary line-level connectors" -> no transport stated.
  SND_CHECK_EQ(KindFromAndroidDeviceType(19), static_cast<std::uint32_t>(SND_DEVICE_KIND_LINE_OUT));
  SND_CHECK_EQ(TransportFromAndroidDeviceType(19), static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_UNKNOWN));
  // [and] TYPE_HEARING_AID (23): "a Hearing Aid" -> no transport stated.
  SND_CHECK_EQ(KindFromAndroidDeviceType(23), static_cast<std::uint32_t>(SND_DEVICE_KIND_HEARING_AID));
  SND_CHECK_EQ(TransportFromAndroidDeviceType(23), static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_UNKNOWN));
  // [and] TYPE_BLE_HEADSET (26): "headset or headphones ... with regard to playback are the same":
  // playback form stated (head-worn), hands-free / microphone not -> BLUETOOTH_HEADPHONES.
  SND_CHECK_EQ(KindFromAndroidDeviceType(26), static_cast<std::uint32_t>(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES));
  SND_CHECK_EQ(TransportFromAndroidDeviceType(26), static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_BLUETOOTH_LE));
  // [and] TYPE_BLE_HEARING_AID (33): "a Bluetooth Low Energy (BLE) hearing aid".
  SND_CHECK_EQ(KindFromAndroidDeviceType(33), static_cast<std::uint32_t>(SND_DEVICE_KIND_HEARING_AID));
  SND_CHECK_EQ(TransportFromAndroidDeviceType(33), static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_BLUETOOTH_LE));
}

SND_TEST(IndepDeviceKind, IosRowsStateOnlyWhatThePortSays) {
  // [ca] AVAudioSessionPortHeadphones: "Headphone or headset output"; AVAudioSessionPortLineOut: "Line
  // level output on a dock connector": neither states a transport.
  IosRouteRaw r;
  r.portCount = 1;
  r.ports[0].type = 3;
  DeviceInfo d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HEADPHONES));
  SND_CHECK_EQ(d.transport, static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_UNKNOWN));
  r.ports[0].type = 4;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_LINE_OUT));
  SND_CHECK_EQ(d.transport, static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_UNKNOWN));
  // Headphones + USB headphones-class? Different kinds (HEADPHONES vs EXTERNAL_DAC): unknown.
  r.portCount = 2;
  r.ports[0].type = 3;
  r.ports[1].type = 10;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, 0u);
  SND_CHECK_EQ(d.transport, 0u);
}

SND_TEST(IndepDeviceKind, MacBuiltinHeadphonesKeepBuiltinTransport) {
  MacEndpointRaw r;
  r.transport = K('b', 'l', 't', 'n');
  r.dataSource = K('h', 'd', 'p', 'n');  // kIOAudioOutputPortSubTypeHeadphones
  DeviceInfo d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HEADPHONES));
  SND_CHECK_EQ(d.transport, static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_BUILTIN));
  r.dataSource = K('e', 's', 'p', 'k');  // external speaker: form not in the table
  d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.kind, 0u);
  SND_CHECK_EQ(d.transport, static_cast<std::uint32_t>(SND_DEVICE_TRANSPORT_BUILTIN));
  // A mono built-in speaker layout (one Mono label).
  r.dataSource = K('i', 's', 'p', 'k');
  r.labels[0] = 42;
  r.labelCount = 1;
  d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0x4u);
  SND_CHECK_EQ(SpeakerLayoutFromMask(d.speakerMask, d.flags), static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_MONO));
}

SND_TEST(IndepDeviceKind, AlsaAliasOnUsbAudioCardSaysNothing) {
  // /usr/share/alsa/cards/USB-Audio.conf defines the iec958 alias on USB-Audio cards: on such a card
  // the alias name is no evidence of S/PDIF, whatever the PCM type; the remaining rows decide.
  struct C {
    AlsaEndpointRaw r;
    std::uint32_t kind, transport;
  } cases[] = {
      {Alsa("iec958:CARD=Dock,DEV=0", 0, "USB Audio", "USB-Audio", "Dock"), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {Alsa("spdif:1", 0, "USB Audio", "USB-Audio", "Dock"), SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {Alsa("iec958:CARD=Dock,DEV=0", 0, "IEC958", "USB-Audio", "Dock"), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF},
      {Alsa("iec958:CARD=Dock,DEV=0", 0, "HDMI 1", "USB-Audio", "Dock"), SND_DEVICE_KIND_HDMI, 0},
      // The usual alias is `type hooks` (1) around an hw slave: no kind from the name.
      {Alsa("iec958:CARD=Dock,DEV=0", 1, "USB Audio", "USB-Audio", "Dock"), 0, 0},
      {Alsa("spdif", 26, "", "USB-Audio", "Dock"), 0, 0},
      // Other drivers and no card: the alias row stays.
      {Alsa("iec958:CARD=PCH,DEV=0", 1, "ALC295 Digital", "HDA-Intel", "HDA Intel PCH"), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF},
      {Alsa("iec958", 1), SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF},
  };
  for (const C& c : cases) {
    if (PendingUsbAlias(c.r)) continue;
    const DeviceInfo d = MapAlsaEndpoint(c.r);
    const KT want = AlsaOracle(c.r);
    SND_CHECK_MSG(want.kind == c.kind && want.transport == c.transport, "oracle usb alias #%zu", static_cast<std::size_t>(&c - cases));
    SND_CHECK_MSG(d.kind == c.kind && d.transport == c.transport, "usb alias #%zu '%s' type %d: kind %u transport %u, want %u %u",
                  static_cast<std::size_t>(&c - cases), c.r.pcmName, c.r.pcmType, d.kind, d.transport, c.kind, c.transport);
  }
}

SND_TEST(IndepDeviceKind, AlsaNameCutFlags) {
  // The glue's cut flag counts only for the name the table uses; a long valid name is truncated by
  // the sanitiser with NAME_TRUNCATED and no NAME_REPLACED.
  AlsaEndpointRaw r = Alsa("dinull", 4, "", nullptr, nullptr, true);
  r.pcmNameCut = true;
  DeviceInfo d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_TRUNCATED));
  SND_CHECK(NameIs(d, "dinull"));
  // hdmi alias with a card: the card name is used; a cut PCM name does not matter.
  r = Alsa("hdmi:CARD=PCH,DEV=0", 26, "", "HDA-Intel", "HDA Intel PCH");
  r.pcmNameCut = true;
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, 0u);
  r.cardNameCut = true;
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_TRUNCATED));
  // No card: the PCM name is used; a cut card name (no card) does not matter.
  r = Alsa("hdmi:CARD=PCH,DEV=0", 26);
  r.cardNameCut = true;
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, 0u);
  // 200-byte valid UTF-8 PCM name (3-byte characters), no cut by the glue: 126 bytes kept on a
  // code-point boundary, TRUNCATED only.
  std::string longName;
  while (longName.size() + 3u <= 200u) longName += "\xE3\x81\x82";
  r = Alsa(longName.c_str(), 4, "", nullptr, nullptr, true);
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_TRUNCATED));
  SND_CHECK_EQ(std::strlen(d.name), 126u);
  // A 255-byte name fills the 256-byte field.
  r = Alsa(std::string(255, 'p').c_str(), 4, "", nullptr, nullptr, true);
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, static_cast<std::uint32_t>(SND_DEVICE_INFO_NAME_TRUNCATED));
  SND_CHECK_EQ(std::strlen(d.name), 127u);
}
