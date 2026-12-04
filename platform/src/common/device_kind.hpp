// Pure tables "raw OS value -> Sonus kind / transport / speaker mask" (CONTRACTS.md D-221, D-222,
// D-226; WP-02 design 4). Private to the platform module; no OS header is needed: the OS glue
// (WASAPI, Core Audio, AVAudioSession, ALSA) reads the raw values into these structs and calls
// Map*.
//
// Rule of every table: a value that is not in a table is UNKNOWN (kind 0, transport 0, mask 0); the
// form of a device is never inferred. BLUETOOTH and EXTERNAL_DAC are connection classes (form
// unknown). Every Map* sanitises the name (SanitizeDeviceName) and ORs its flags into
// DeviceInfo::flags.
#ifndef SND_PLATFORM_SRC_COMMON_DEVICE_KIND_HPP
#define SND_PLATFORM_SRC_COMMON_DEVICE_KIND_HPP

#include <cstdint>
#include <string_view>

#include "snd/platform/device_info.hpp"

namespace snd::platform::detail {

// ---- Windows (MMDevice property store) ----

// KSJACK sub type of the endpoint's connector (KSNODETYPE_* GUIDs).
enum class WinJack : std::uint8_t {
  None,  // absent or malformed
  Speaker,
  Headphones,
  HeadMountedDisplay,
  DesktopSpeaker,
  RoomSpeaker,
  CommunicationSpeaker,
  Handset,
  Headset,
  LineConnector,
  SpdifInterface,
  Hdmi,
  DisplayPort,
  Other  // any other well-formed GUID
};
// Bus of the device (PKEY_Device_EnumeratorName).
enum class WinBus : std::uint8_t { Unknown, Bluetooth, BluetoothLe, Usb, HdAudio, Other };

struct WindowsEndpointRaw {
  std::uint32_t formFactor = 0xFFFFFFFFu;  // EndpointFormFactor; 0xFFFFFFFF = absent
  std::uint32_t physicalSpeakers =
      0;  // KSAUDIO_SPEAKER mask (PKEY_AudioEndpoint_PhysicalSpeakers); 0 = absent
  WinJack jack = WinJack::None;
  WinBus bus = WinBus::Unknown;
  // KSJACK_DESCRIPTION enums (EPcxGenLocation, EPxcPortConnection, EPcxConnectionType); 0xFF =
  // absent.
  std::uint8_t genLocation = 0xFF, portConnection = 0xFF, connectionType = 0xFF;
  char name[256] = {};  // UTF-8, unsanitised
};

// "{DFF21CE2-F70F-11D0-B917-00A0C9223196}": exactly 38 characters, braces required, hex
// case-insensitive.
WinJack JackFromGuidString(std::string_view ascii) noexcept;
// Case-insensitive. A device path / instance id ("{2}.\\?\bthenum#...", "USB\VID_...") is compared
// by its first segment.
WinBus BusFromEnumerator(std::string_view ascii) noexcept;
DeviceInfo MapWindowsEndpoint(const WindowsEndpointRaw& raw) noexcept;

// ---- Core Audio (macOS) and AVAudioSession (iOS) ----

inline constexpr std::uint32_t kMaxLayoutLabels = 16;

constexpr std::uint32_t FourCC(char a, char b, char c, char d) noexcept {
  return (static_cast<std::uint32_t>(static_cast<unsigned char>(a)) << 24) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(b)) << 16) |
         (static_cast<std::uint32_t>(static_cast<unsigned char>(c)) << 8) |
         static_cast<std::uint32_t>(static_cast<unsigned char>(d));
}

struct MacEndpointRaw {
  std::uint32_t transport = 0;  // kAudioDevicePropertyTransportType (FourCC); 0 = absent
  std::uint32_t dataSource =
      0;  // kAudioDevicePropertyDataSource of the output scope (FourCC); 0 = absent
  std::uint32_t labels[kMaxLayoutLabels] =
      {};                        // AudioChannelLabel of each channel (preferred layout)
  std::uint32_t labelCount = 0;  // > kMaxLayoutLabels = not all known: mask 0
  char name[256] = {};           // UTF-8, unsanitised
};

// Sonus's own integer for the AVAudioSessionPort* string (the glue converts it; 0 = none /
// unknown).
struct IosPortRaw {
  std::uint8_t type = 0, labelCount = 0;
  std::uint32_t labels[kMaxLayoutLabels] = {};
};
struct IosRouteRaw {
  std::uint32_t portCount = 0;  // outputs of the current route (> 4: only the first 4 are filled)
  IosPortRaw ports[4];
  char name[256] = {};  // UTF-8 (portName of port 0), unsanitised
};

// 0 = not mappable (no labels, an unknown label, a position used twice).
std::uint32_t SpeakerMaskFromCoreAudioLabels(const std::uint32_t* labels, std::uint32_t n) noexcept;
DeviceInfo MapMacEndpoint(const MacEndpointRaw& raw) noexcept;
DeviceInfo MapIosRoute(const IosRouteRaw& raw) noexcept;

// ---- ALSA ----

// The snd_pcm_type_t values the table uses (the pure code needs no ALSA header). The glue passes
// snd_pcm_type() through and static_asserts both against <alsa/pcm.h> (libasound 1.2.11: HW = 0,
// IOPLUG = 28).
inline constexpr int kAlsaTypeHw = 0;
inline constexpr int kAlsaTypeIoPlug = 28;
inline constexpr int kAlsaTypeUnknown = -1;  // the type was not read

struct AlsaEndpointRaw {
  char pcmName[256] = {};  // the name Sonus opened ("default", "hw:0,3", "hdmi:CARD=PCH,DEV=0")
  int pcmType = kAlsaTypeUnknown;
  bool privateConfig = false;  // opened from OutputDeviceOptions::alsaConfig
  bool hasCard = false;
  // The glue had to cut the name to fit its field (at a code point boundary): the mapper reports
  // SND_DEVICE_INFO_NAME_TRUNCATED when it uses that name.
  bool pcmNameCut = false;
  bool cardNameCut = false;
  char cardDriver[64] = {};  // snd_ctl_card_info_get_driver ("HDA-Intel", "USB-Audio")
  char cardName[256] = {};   // snd_ctl_card_info_get_name
  // snd_pcm_info_get_id: the driver's label of the PCM ("HDMI 0", "ALC295 Analog").
  char pcmId[64] = {};
};
DeviceInfo MapAlsaEndpoint(const AlsaEndpointRaw& raw) noexcept;

}  // namespace snd::platform::detail

#endif  // SND_PLATFORM_SRC_COMMON_DEVICE_KIND_HPP
