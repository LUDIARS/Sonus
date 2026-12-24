# WP-02 — Platform: pure device-kind mapping, name sanitiser, built-in accessor, ALSA

Read `FINAL.md` first (§1.1 constants, §2 seams S1 / S2, §3 checklist). Entry: WP-01 merged (the `SND_DEVICE_*` / `SND_SPEAKER_*`
constants exist in `snd/types.h`). Line numbers were read at 979a121: re-check.

## Goal

Everything of spec 3.1 that can be built and tested on Linux: (1) the exhaustive, OS-independent mapping tables "raw OS value ->
Sonus kind / transport / speaker mask" for Windows, Core Audio, AVAudioSession, Android and ALSA; (2) the device-name sanitiser;
(3) the accessor through which built-in backends publish what they found; (4) the ALSA backend using it. Rule above all:
**a value that is not in a table is UNKNOWN (kind 0, transport 0, mask 0). Never infer.** Two kinds are connection classes and
say nothing about the form behind them (FINAL §1.1, D-221): `BLUETOOTH` and `EXTERNAL_DAC` ("external interface on USB /
Thunderbolt / FireWire / PCI; what is plugged into it is not reported"). A USB headset on macOS is therefore EXTERNAL_DAC, not
HEADSET; the built-in profile for both kinds is neutral. A transport is set only when the OS names it (HDMI vs DisplayPort).

## Owned files

New: `platform/include/snd/platform/device_info.hpp`, `platform/src/common/device_kind.hpp`, `platform/src/common/device_kind.cpp`,
`platform/src/common/device_name.cpp`, `platform/src/linux/alsa_endpoint_info.hpp`, `platform/src/linux/alsa_endpoint_info.cpp`,
`platform/test/device_kind_test.cpp`, `platform/test/device_info_publish_test.cpp`.
Modified: `platform/include/snd/platform/platform_output_device.hpp`, `platform/src/platform_output_device.cpp`,
`platform/src/linux/alsa_output_device.{hpp,cpp}`, `platform/CMakeLists.txt` (common list :13-28 and the Linux list :63-66 only),
`platform/test/CMakeLists.txt`, `platform/test/alsa_device_test.cpp`, `praesidium.json` (your units).
Must NOT touch: `platform/src/windows/*`, `platform/src/apple/*` (WP-03), `platform/src/common/stream_policy.*`, anything outside
`platform/`, frozen headers, the WIN32 / APPLE branches of `platform/CMakeLists.txt`.

## Design

### 1. Module header `snd/platform/device_info.hpp` (seam S1; add to `platform_header_check`, platform/test/CMakeLists.txt:9-16)

Declarations exactly as FINAL §2 S1, in `namespace snd::platform`, plus
`inline constexpr std::uint32_t kDeviceKindCount = 18; inline constexpr std::uint32_t kDeviceTransportCount = 14;`.
`DeviceInfo` default-initialises to all zero; `static_assert(sizeof(DeviceInfo) == 144 && sizeof(DeviceInfo) % 8 == 0)`.
`DeviceInfo::flags` carries only `SND_DEVICE_INFO_NAME_TRUNCATED | NAME_REPLACED | MULTIPLE_OUTPUTS` and the internal
`kDeviceInfoMaskUndefined` (never public; WP-05 strips it). `SameDeviceInfo`: four fields equal and `memcmp` of all 128 name bytes.

### 2. Speaker mask -> layout (all sources)

```
bed = mask & SND_SPEAKER_MASK_DEFINED & ~SND_SPEAKER_LOW_FREQUENCY & ~SND_SPEAKER_MASK_TOP
flags & kDeviceInfoMaskUndefined             -> OTHER
mask == 0                                    -> UNKNOWN
bed == 0x004 -> MONO      bed == 0x003 -> STEREO      bed == 0x033 || 0x603 -> QUAD
bed == 0x037 || 0x607 -> SURROUND_5          bed == 0x637 -> SURROUND_7
otherwise (also bed == 0 with only LFE / top bits, 3.0 = 0x007, 6.1, wide 7.1 = 0x0F7) -> OTHER
SpeakerCount(mask) = std::popcount(mask & SND_SPEAKER_MASK_DEFINED)
```
The stream masks Sonus writes (`SpeakerMaskForChannels`, stream_policy.cpp:118-130) classify consistently (0x3F -> SURROUND_5,
0x63F -> SURROUND_7, 0x33 -> QUAD) but that function is never used as an inverse: a channel count says nothing about the speakers.

### 3. Name sanitiser (`device_name.cpp`)

`SanitizeDeviceName(in, inBytes, out)` reads `in` up to the first NUL or `inBytes`, writes all 128 bytes of `out` (text, NUL,
zero fill) and returns `SND_DEVICE_INFO_NAME_*` flags. Rules, in order, per decoded code point:
1. Strict UTF-8 decoding (reject overlong forms, surrogates U+D800..DFFF, values above U+10FFFF, truncated sequences, stray
   continuation bytes). Each ill-formed lead byte yields one U+FFFD and decoding resumes at the next byte; flag REPLACED.
2. C0 controls (U+0000..001F incl. TAB / LF), DEL U+007F, C1 controls U+0080..009F, U+2028, U+2029 -> one space; flag REPLACED.
3. Removed entirely (flag REPLACED): bidi controls U+061C, U+200E, U+200F, U+202A..202E, U+2066..2069, and BOM U+FEFF.
4. Runs of spaces collapse to one; leading and trailing spaces are dropped (no flag).
5. Output at most 127 bytes; never cut inside a code point; flag TRUNCATED when anything was cut.
`in == nullptr` or nothing printable left -> `out` all zero. No allocation, no locale, no `strcpy` family.

### 4. Pure mapping functions — `platform/src/common/device_kind.hpp` (private; `namespace snd::platform::detail`; no OS headers)

```cpp
enum class WinJack : std::uint8_t { None, Speaker, Headphones, HeadMountedDisplay, DesktopSpeaker, RoomSpeaker,
  CommunicationSpeaker, Handset, Headset, LineConnector, SpdifInterface, Hdmi, DisplayPort, Other };
enum class WinBus : std::uint8_t { Unknown, Bluetooth, BluetoothLe, Usb, HdAudio, Other };
struct WindowsEndpointRaw {
  std::uint32_t formFactor = 0xFFFFFFFFu;  // EndpointFormFactor; 0xFFFFFFFF = absent
  std::uint32_t physicalSpeakers = 0;      // KSAUDIO_SPEAKER mask; 0 = absent
  WinJack jack = WinJack::None;
  WinBus bus = WinBus::Unknown;
  std::uint8_t genLocation = 0xFF, portConnection = 0xFF, connectionType = 0xFF;  // KSJACK enums; 0xFF = absent
  char name[256] = {};                     // UTF-8, unsanitised
};
WinJack JackFromGuidString(std::string_view ascii) noexcept;  // "{DFF21CE2-F70F-11D0-B917-00A0C9223196}", case-insensitive, braces required
WinBus BusFromEnumerator(std::string_view ascii) noexcept;    // case-insensitive
DeviceInfo MapWindowsEndpoint(const WindowsEndpointRaw&) noexcept;

inline constexpr std::uint32_t kMaxLayoutLabels = 16;
struct MacEndpointRaw { std::uint32_t transport = 0, dataSource = 0; std::uint32_t labels[kMaxLayoutLabels] = {};
                        std::uint32_t labelCount = 0; char name[256] = {}; };
struct IosPortRaw { std::uint8_t type = 0, labelCount = 0; std::uint32_t labels[kMaxLayoutLabels] = {}; };
struct IosRouteRaw { std::uint32_t portCount = 0; IosPortRaw ports[4]; char name[256] = {}; };
std::uint32_t SpeakerMaskFromCoreAudioLabels(const std::uint32_t* labels, std::uint32_t n) noexcept;  // 0 = not mappable
DeviceInfo MapMacEndpoint(const MacEndpointRaw&) noexcept;
DeviceInfo MapIosRoute(const IosRouteRaw&) noexcept;

struct AlsaEndpointRaw { char pcmName[128] = {}; int pcmType = -1; bool privateConfig = false; bool hasCard = false;
                         char cardDriver[64] = {}; char cardName[128] = {};
                         char pcmId[64] = {}; };   // snd_pcm_info_get_id: the driver's label of the PCM ("HDMI 0", "ALC295 Analog")
DeviceInfo MapAlsaEndpoint(const AlsaEndpointRaw&) noexcept;
```
Every `Map*` sanitises the name through `SanitizeDeviceName` and ORs its flags. Implement tables as `switch` with a `default`
(or constexpr arrays searched linearly); cite the OS documentation page in a comment next to each table.

**Windows.** JackSubType GUID -> `WinJack` (first 8 hex digits differ; the tail is `-F70F-11D0-B917-00A0C9223196` for the DFF2… ids):
DFF21CE1 Speaker, DFF21CE2 Headphones, DFF21CE3 HeadMountedDisplay, DFF21CE4 DesktopSpeaker, DFF21CE5 RoomSpeaker,
DFF21CE6 CommunicationSpeaker, DFF21DE1 Handset, DFF21DE2 Headset, DFF21FE3 LineConnector, DFF21FE5 SpdifInterface
(values: `/usr/share/mingw-w64/include/ksmedia.h:184-281`); `{D1B9CC2A-F519-417F-91C9-55FA65481001}` Hdmi and
`{E47E4031-3EA6-418D-8F9B-B73843CCBA97}` DisplayPort (**unverified**: absent from the MinGW header; mark them so in the comment and in
your report); any other well-formed GUID -> Other; malformed / empty -> None.
Enumerator -> `WinBus` (exact, case-insensitive; if the string contains `\` or `#`, compare its first segment after an optional
`{...}.` prefix and `\\?\`): `BTHENUM`, `BTHHFENUM` -> Bluetooth; `BTHLEDEVICE`, `BTHLE` -> BluetoothLe; `USB` -> Usb; `HDAUDIO` ->
HdAudio; other non-empty -> Other; empty -> Unknown. (`BTHHFENUM`, the LE names: unverified.)

Kind, first matching row wins (FF = `formFactor`, EndpointFormFactor values `/usr/share/mingw-w64/include/mmdeviceapi.h:155-168`:
0 RemoteNetworkDevice, 1 Speakers, 2 LineLevel, 3 Headphones, 4 Microphone, 5 Headset, 6 Handset, 7 UnknownDigitalPassthrough,
8 SPDIF, 9 DigitalAudioDisplayDevice, 10 UnknownFormFactor; BT = bus Bluetooth or BluetoothLe):

| # | Condition | kind | transport |
| --- | --- | --- | --- |
| 1 | BT and FF 3 | BLUETOOTH_HEADPHONES | BLUETOOTH / BLUETOOTH_LE (by bus) |
| 2 | BT and FF 5 | BLUETOOTH_HEADSET | same |
| 3 | BT and FF 1 | BLUETOOTH_SPEAKER | same |
| 4 | BT, any other FF | BLUETOOTH | same |
| 5 | FF 9 | HDMI | jack DisplayPort -> DISPLAYPORT; jack Hdmi -> HDMI; else UNKNOWN (not said) |
| 6 | FF 8 | SPDIF | SPDIF |
| 7 | FF 3 | HEADPHONES | T* |
| 8 | FF 5 | HEADSET | T* |
| 9 | FF 1 and (genLocation == 1 Internal or portConnection == 1 IntegratedDevice) | BUILTIN_SPEAKER | BUILTIN |
| 10 | FF 1 | SPEAKERS | T* |
| 11 | FF 2 | LINE_OUT | bus Usb -> USB; connectionType == 5 (optical) -> SPDIF; portConnection == 0 -> ANALOG; else UNKNOWN |
| 12 | FF 0 | NETWORK | NETWORK |
| 13 | FF 7 | jack Hdmi / DisplayPort -> HDMI; jack SpdifInterface -> SPDIF; else UNKNOWN | matching, else UNKNOWN |
| 14 | FF 6 | UNKNOWN (telephone handset: no Sonus kind) | UNKNOWN |
| 15 | FF 4, 10, >= 11 or absent | by jack: Headphones -> HEADPHONES; Headset -> HEADSET; Speaker / DesktopSpeaker / RoomSpeaker -> SPEAKERS; Hdmi / DisplayPort -> HDMI; SpdifInterface -> SPDIF; LineConnector -> LINE_OUT; else bus Usb -> EXTERNAL_DAC (a USB interface whose form Windows does not report: the definition of that kind, with transport USB); else UNKNOWN | as the rows above for that kind |

T* = bus Usb -> USB; portConnection == 0 (jack) -> ANALOG; else UNKNOWN. KSJACK values: `eGenLocInternal = 1`,
`ePortConnJack = 0`, `ePortConnIntegratedDevice = 1`, `eConnTypeOptical = 5` (`/usr/share/mingw-w64/include/devicetopology.h:316-356`).
`speakerMask = physicalSpeakers & SND_SPEAKER_MASK_DEFINED`; if `physicalSpeakers` has any bit outside it, also set
`kDeviceInfoMaskUndefined`. The stream / mix format mask is never a fallback.

**Core Audio (macOS).** `transport` is the FourCC of `kAudioDevicePropertyTransportType` (write constants with a
`constexpr FourCC('b','l','u','e')` helper; values **unverified** against the SDK):

| FourCC | transport | kind |
| --- | --- | --- |
| 'bltn' | BUILTIN | dataSource 'ispk' -> BUILTIN_SPEAKER; 'hdpn' -> HEADPHONES with transport ANALOG; anything else -> UNKNOWN |
| 'usb ' | USB | EXTERNAL_DAC (form not reported: also a USB headset or USB headphones) |
| 'blue' / 'blea' | BLUETOOTH / BLUETOOTH_LE | BLUETOOTH (form unknown: IOBluetooth would raise a privacy prompt) |
| 'hdmi' / 'dprt' | HDMI / DISPLAYPORT | HDMI |
| 'airp', 'eavb' | NETWORK | NETWORK |
| 'thun' / '1394' / 'pci ' | THUNDERBOLT / FIREWIRE / PCI | EXTERNAL_DAC (form not reported) |
| 'grup', 'virt' | VIRTUAL | VIRTUAL |
| 0, anything else | UNKNOWN | UNKNOWN |

Channel labels -> mask (`AudioChannelLabel` values, **unverified** against `CoreAudioBaseTypes.h`): 1 Left FL, 2 Right FR, 3 Center
FC, 4 LFEScreen LFE, 5 / 6 LeftSurround / RightSurround -> SIDE_L/R if 33 / 34 are also present, else BACK_L/R; 33 / 34
RearSurroundLeft / Right -> BACK_L/R; 7 / 8 -> FRONT_LEFT/RIGHT_OF_CENTER; 9 -> BACK_CENTER; 10 / 11 (surround direct) -> SIDE_L/R;
12 -> TOP_CENTER; 13 / 14 / 15 -> TOP_FRONT_L/C/R; 16 / 17 / 18 -> TOP_BACK_L/C/R; 0 (unused) skipped. Any other label or a position
used twice -> the whole mask is 0 (positions not known; nothing is claimed). `labelCount == 0` -> mask 0.

**iOS.** `IosPortRaw::type` is Sonus's own integer for `AVAudioSessionPort*` (the glue converts the string):

| type | port | kind | transport |
| --- | --- | --- | --- |
| 0 | none / unknown string | UNKNOWN | UNKNOWN |
| 1 | BuiltInReceiver | BUILTIN_EARPIECE | BUILTIN |
| 2 | BuiltInSpeaker | BUILTIN_SPEAKER | BUILTIN |
| 3 | Headphones | HEADPHONES | ANALOG |
| 4 | LineOut | LINE_OUT | ANALOG |
| 5 | HDMI | HDMI | HDMI |
| 6 | AirPlay | NETWORK | NETWORK |
| 7 | BluetoothA2DP | BLUETOOTH | BLUETOOTH |
| 8 | BluetoothHFP | BLUETOOTH_HEADSET | BLUETOOTH |
| 9 | BluetoothLE | BLUETOOTH | BLUETOOTH_LE |
| 10 | USBAudio | EXTERNAL_DAC (form not reported) | USB |
| 11 | CarAudio | CAR_AUDIO | UNKNOWN |
| 12 | AVB | NETWORK | NETWORK |
| 13 | DisplayPort | HDMI | DISPLAYPORT |
| 14 / 15 / 16 | FireWire / PCI / Thunderbolt | EXTERNAL_DAC | FIREWIRE / PCI / THUNDERBOLT |
| 17 | Virtual | VIRTUAL | VIRTUAL |
| >= 18 | — | UNKNOWN | UNKNOWN |

`portCount == 0` -> all unknown. `portCount == 1` -> that port. `portCount > 1` -> flag MULTIPLE_OUTPUTS; kind / transport of port 0
only if every port maps to the same kind, else UNKNOWN. Mask from port 0's labels (same label table).

**Android** (public functions of S1; integers of `AudioDeviceInfo.TYPE_*`, **unverified** here — cite the Android reference):
1 BUILTIN_EARPIECE/BUILTIN; 2 and 24 BUILTIN_SPEAKER/BUILTIN; 3 HEADSET/ANALOG; 4 HEADPHONES/ANALOG; 5 and 19 LINE_OUT/ANALOG;
6 (TYPE_LINE_DIGITAL: "a digital line connection", S/PDIF or HDMI — Android does not say which) LINE_OUT/UNKNOWN;
7 BLUETOOTH_HEADSET/BLUETOOTH; 8 (A2DP: form unknown) BLUETOOTH/BLUETOOTH; 9, 10, 29 HDMI/HDMI; 11, 12 EXTERNAL_DAC/USB; 20 NETWORK/NETWORK;
22 HEADSET/USB; 23 HEARING_AID/BLUETOOTH_LE; 25 VIRTUAL/VIRTUAL; 26 BLUETOOTH_HEADSET/BLUETOOTH_LE; 27 BLUETOOTH_SPEAKER/BLUETOOTH_LE;
30 BLUETOOTH/BLUETOOTH_LE; 0, 13 (DOCK), 14, 15, 16, 17, 18, 21, 28, 31, negative, >= 32 -> UNKNOWN/UNKNOWN.
`SpeakerMaskFromAndroidChannelMask(m, flags)`: `m == 0` or `(m & 0x3) != 0` -> 0; else `(m >> 2) & SND_SPEAKER_MASK_DEFINED`
(`CHANNEL_OUT_FRONT_LEFT` is 0x4: the Android bits are the WAVE bits shifted left by 2), and if `m` has bits above 0xFFFFF set
`*flags |= kDeviceInfoMaskUndefined`.

**ALSA.** First matching row wins; name prefix = text before the first ':':

| Condition | kind | transport | name |
| --- | --- | --- | --- |
| `privateConfig` | UNKNOWN | UNKNOWN | PCM name |
| `pcmType == SND_PCM_TYPE_IOPLUG`, or prefix (case-sensitive) in {default, sysdefault, pulse, pipewire, jack, dmix, plug, asym, dsnoop} | UNKNOWN | UNKNOWN | PCM name |
| prefix == "hdmi" | HDMI | UNKNOWN (ALSA's `hdmi` class also covers DisplayPort) | card name if any, else PCM name |
| prefix == "iec958" or "spdif" | SPDIF | SPDIF | same |
| `pcmType == SND_PCM_TYPE_HW` and `pcmId` starts with "HDMI" (case-sensitive; e.g. `hw:0,3` of an HDA card) | HDMI | UNKNOWN | card name |
| `pcmType == SND_PCM_TYPE_HW` and `pcmId` starts with "IEC958" | SPDIF | SPDIF | card name |
| `pcmType == SND_PCM_TYPE_HW` and `cardDriver == "USB-Audio"` | EXTERNAL_DAC | USB | card name |
| anything else | UNKNOWN | UNKNOWN | card name if any, else PCM name |

Mask always 0. Pass `pcmType` as an int so the pure code needs no ALSA header (`SND_PCM_TYPE_HW` is 0; take the IOPLUG value from
`<alsa/pcm.h>` in the glue and translate it to two local constants `kAlsaTypeHw` / `kAlsaTypeIoPlug`). The two `pcmId` rows use
what ALSA itself reports for the PCM (spec 3.1 "取れる範囲"); that HDA names its HDMI / DP PCMs "HDMI n" and which drivers use
"IEC958" is **unverified** here (no kernel source, no hardware): mark both rows `UNVERIFIED(driver PCM id)`. Not read, and to be
stated as a limit in a comment and in your report (FINAL O15): the card's "Headphone Jack" control. With auto-mute off both
outputs play, so "jack plugged -> HEADPHONES" would be a guess, and following it needs control-event monitoring that cannot be
tested without a card. An HDA analog output therefore stays UNKNOWN.

### 5. Accessor on `PlatformOutputDevice` (seam S2)

Add `mutable base::Mutex infoLock_; DeviceInfo info_{}; std::uint32_t infoGeneration_ = 0;` to the private part
(platform_output_device.hpp:150ff). `PublishDeviceInfo`: lock, `if (infoGeneration_ != 0 && SameDeviceInfo(info_, info)) return false;`
copy, `++infoGeneration_`, return true. `CurrentDeviceInfo`: lock, copy out (`*out = DeviceInfo{}` when generation 0), return the
generation. `infoLock_` is never held together with `eventLock_` (`PostEvent` holds `eventLock_` while it calls the listener,
platform_output_device.cpp:27-34): publish, release, then post. Callers are non-RT only (Open, re-open, OS notification queues);
`base::Mutex` notes `SND_RT_NOTE(Lock)`, so a call from an RT scope fails the tests. `TimerOutputDevice` / `ManualOutputDevice`
never publish (generation 0). **Rule for every backend: publish only after the open / re-open succeeded** (the stream exists),
and before the `PostEvent(Changed)` that announces it; a failed open posts LOST and must leave the last published info alone,
so a LOST never carries the facts of a device that is not playing.
Also add `std::uint64_t infoRefreshMaxNs = 0;` at the end of `DeviceStats` (platform_output_device.hpp:88-96; comment "longest
endpoint re-read on a running stream, ns (WASAPI property change; 0 elsewhere)"), the protected counter
`std::atomic<std::uint64_t> statInfoRefreshMaxNs_{0};` next to `statReopens_` (:147) and its line in `Stats()`. WP-03 stores it.

### 6. ALSA backend

`alsa_endpoint_info.{hpp,cpp}` (whole file under `#if defined(__linux__)`): `void ReadAlsaEndpointRaw(snd_pcm_t* pcm,
const char* pcmName, bool privateConfig, AlsaEndpointRaw* out) noexcept;` — `snd_pcm_type(pcm)`; `snd_pcm_info` into a fixed
`alignas(std::max_align_t) unsigned char buf[512]` (skip when `snd_pcm_info_sizeof() > sizeof buf`; zero it first; **no
`snd_pcm_info_alloca`**, Praesidium forbids alloca); `snd_pcm_info_get_id` into `pcmId` (bounded copy; a null or failing call
leaves it empty); `snd_pcm_info_get_card`; for a card >= 0: `snd_ctl_open("hw:<card>")`,
`snd_ctl_card_info` into a second fixed buffer (`snd_ctl_card_info_sizeof()`), copy driver / name with bounded copies,
`snd_ctl_close` on every path. Any failure leaves the field absent. Add the .cpp to the Linux list in `platform/CMakeLists.txt`.
In `AlsaOutputDevice::OpenAndConfigure()` (alsa_output_device.cpp:57-76), on the success path only — after the stream atomics
are stored, right before `return true` (the two failure exits above it must not publish):
`AlsaEndpointRaw raw; ReadAlsaEndpointRaw(pcm_, resolvedName_.Get(), config_.Get() != nullptr && config_.Get()[0] != '\0', &raw);
PublishDeviceInfo(detail::MapAlsaEndpoint(raw));` — this runs on the owner thread at Open (:109) and on the device thread in
`WaitForReopen` (:268) before its `PostEvent(Changed)` (:271), both outside RT scopes. Do not post an extra CHANGED.
Honest limits to state in comments: the default device on a PulseAudio / PipeWire desktop is UNKNOWN; a sink switch inside the sound
server produces no event; the speaker layout is never known.

## Implementer tests

`platform_device_kind_test` (`snd_add_test(platform_device_kind_test SOURCES device_kind_test.cpp LINK sonus_platform)` +
`target_include_directories(... PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)`, pattern platform/test/CMakeLists.txt:21-22). The
expected values are a golden table typed from this brief, not computed by calling shared helpers:
- Windows: every FF in {0..11, 0xFFFFFFFF} x bus {6 values} x jack {None, Headphones, Hdmi, DisplayPort, SpdifInterface, LineConnector}
  x portConnection {0xFF, 0, 1} x genLocation {0xFF, 1} (FF 9: transport HDMI only with jack Hdmi, DISPLAYPORT only with jack
  DisplayPort, else UNKNOWN); every listed GUID in upper and lower case; GUID without braces, 35 / 37
  characters, non-hex, embedded NUL -> None; enumerators "BTHENUM", "bthenum", "USB", "", "BTHENUMX" (Other), a path
  `{2}.\\?\bthenum#dev...`; `physicalSpeakers` 0x3F -> SURROUND_5, 0x80000003 -> flag + OTHER.
- Core Audio: each FourCC row, 0, 'xxxx'; 'bltn' with 'ispk' / 'hdpn' / 0 / other; labels {1,2,3,4,5,6} -> 0x03F -> SURROUND_5;
  {1,2,3,4,5,6,33,34} -> 0x63F -> SURROUND_7; {1,2} STEREO; with 13,15,16,18 added -> SURROUND_7 class and TOP bits; duplicate label,
  label 0xFFFFFFFF -> mask 0; unused 0 skipped.
- iOS: types 0..18 and 255; two ports of the same kind; two of different kinds; four ports.
- Android: types -1, 0..32, 1000, INT32_MIN, INT32_MAX (6 -> LINE_OUT with transport UNKNOWN; 8 -> BLUETOOTH); masks 0, 0x1,
  0xC -> STEREO, 0xFC -> SURROUND_5, 0x18FC -> SURROUND_7, 0x10000C -> flag + OTHER.
- ALSA: "default", "pulse", "pipewire", "sysdefault:CARD=x", "hdmi", "hdmi:CARD=PCH,DEV=0" (HDMI, transport UNKNOWN), "hdmix"
  (UNKNOWN), "iec958:0", "hw:1,0" with driver "USB-Audio" / "HDA-Intel", "hw:0,3" with `pcmId` "HDMI 0" (HDMI) / "hdmi 0"
  (UNKNOWN: case) / "IEC958" (SPDIF) / "ALC295 Analog" (UNKNOWN), an HW type with id "HDMI 0" on a "USB-Audio" card (HDMI:
  the id row comes first), IOPLUG type with id "HDMI 0" (UNKNOWN), privateConfig.
- No-guess sweep: for every table, each input value outside the listed rows (all 256 one-byte types, random FourCCs) gives
  kind UNKNOWN; EXTERNAL_DAC is produced only by the rows that name a USB / Thunderbolt / FireWire / PCI connection.
- Layout: every bed above, 0, 0x8 (OTHER), 0xB (STEREO), 0x0F7 (OTHER), 0x3FFFF (OTHER), 0x63F | top bits (SURROUND_7), the flag.
- Name: ASCII; exactly 127 bytes; 128 and 200 bytes (NUL at 127, TRUNCATED); a 3-byte character straddling byte 127; `C0 80`,
  `E0 80 80`, `ED A0 80`, `F4 90 80 80`, truncated `E3 81`, lone `80` (U+FFFD, REPLACED); TAB, LF, DEL, `C2 85` (space); `E2 80 AE`,
  `EF BB BF` (removed); leading / trailing / repeated spaces; all-space -> ""; input without NUL within `inBytes`; bytes after the NUL
  are all zero; idempotence (`Sanitize(Sanitize(x)) == Sanitize(x)`, flags 0 the second time).

`platform_device_info_publish_test` (subclass of `PlatformOutputDevice` with public wrappers, pattern
platform/test/indep_audio_driver_test.cpp:130-175): never published -> generation 0, zeros; same info twice -> false, generation
unchanged; one name byte differs -> true, +1; a writer thread alternating two infos 100000 times while a reader checks that
`kind` and `name` always belong to the same info (meaningful under TSan).

`platform_alsa_test` (existing private null PCM through `OutputDeviceOptions::alsaConfig`): after Open
`CurrentDeviceInfo` -> generation 1, kind / transport UNKNOWN, mask 0, name = the PCM name; after the existing induced loss and
re-open: generation still 1 (identical info is not republished) and the existing `changedWithoutLost == 0` expectations of
`indep_alsa_test.cpp` still hold.

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 -R '^platform' --output-on-failure
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread && cmake --build build-tsan && ctest --test-dir build-tsan -j4 -R '^platform' --output-on-failure
# Windows compile check of the portable part (FINAL §4 [mingw]); only target sonus_platform is needed
cmake --build build-mingw --target sonus_platform
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
All pass; ALSA tests pass or SKIP (exit 77) where no ALSA configuration exists — say which. Praesidium `passed` (FINAL §3,
F19): as step 0, before editing them, register the pre-existing `platform/src/platform_output_device.cpp`,
`platform/src/linux/alsa_output_device.cpp` and `platform/test/alsa_device_test.cpp` (`"platforms": ["linux"]` for the two ALSA
files), run Praesidium and fix what it finds in its own commit. Then the units of your new files: the three common `.cpp` (no
`platforms`), `platform/src/linux/alsa_endpoint_info.cpp` (`["linux"]`), the two new tests. Includes as the
`platform/src/cpu.cpp` unit (+ `tests/framework/include`, `tests/mocks/include` for tests).

## Report back

Tables implemented and every value still marked unverified (GUIDs, FourCCs, labels, Android integers, enumerator names) with the
source you could or could not check; test counts; ALSA run or skip; MinGW warnings (with `SND_WERROR=OFF`); Praesidium line and
`nativeNotAnalyzed`.

## Attack surface for the independent tester

- Re-derive every table from OS documentation / SDK headers, not from the implementation; hunt for a value that maps to a kind
  without an explicit row (must be UNKNOWN).
- Sanitiser fuzzing: random bytes, lengths 0..2048, `inBytes` shorter than the string: output is always valid UTF-8, <= 127 bytes,
  NUL-terminated, zero-filled, free of C0 / C1 / bidi / BOM; never reads past `inBytes`.
- GUID / enumerator parsers with hostile strings (very long, only braces, embedded NULs, non-ASCII).
- `PublishDeviceInfo` / `CurrentDeviceInfo` under TSan with several readers; a publish from inside `SND_RT_SCOPE` must be reported.
- ALSA: null PCM with a private config, `hw:` of a missing card, device loss and re-open — no spurious CHANGED, no leak of the ctl handle
  (ASan / LSan), no crash when `snd_ctl_open` fails; a re-open that fails keeps the generation and the info of the last open.
- Every `Map*` row that yields a transport or a kind: is it stated by the OS value, or inferred? (EXTERNAL_DAC = connection class,
  FF 9 without a jack type, ALSA `hdmi`.)
