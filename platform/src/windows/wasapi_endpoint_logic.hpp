// Pure decisions of the WASAPI endpoint glue (WP-03). No Windows header: this file compiles on
// every platform and is tested on Linux (platform/test/os_glue_logic_test.cpp). The glue
// (wasapi_guids.hpp, wasapi_notification_client.cpp, wasapi_endpoint_info.cpp,
// wasapi_output_device.cpp) calls these functions; nothing here is a copy of glue code. The call
// sites themselves (which arguments the glue passes, for example the stream state given to
// NextInfoRefreshMaxNs) are only compiled (MinGW), never run: no test here covers them
// (FINAL.md section 6).
//
// What is here: the property keys as plain values and the decision "does this key concern the
// endpoint info"; the bounded FNV-1a-64 hash of an endpoint id (notification thread: no
// allocation, no lock); the rate limit of the property re-read on the device / render thread;
// which fields a property-only re-read resets.
#ifndef SND_PLATFORM_SRC_WINDOWS_WASAPI_ENDPOINT_LOGIC_HPP
#define SND_PLATFORM_SRC_WINDOWS_WASAPI_ENDPOINT_LOGIC_HPP

#include <cstddef>
#include <cstdint>

#include "common/device_kind.hpp"

namespace snd::platform::detail::wasapi {

// A GUID as plain integers (the layout of the Windows GUID: Data1, Data2, Data3, Data4[8]).
struct PlainGuid {
  std::uint32_t data1;
  std::uint16_t data2;
  std::uint16_t data3;
  std::uint8_t data4[8];
};

constexpr bool SameGuid(const PlainGuid& a, const PlainGuid& b) noexcept {
  if (a.data1 != b.data1 || a.data2 != b.data2 || a.data3 != b.data3) return false;
  for (std::size_t i = 0; i < 8u; ++i) {
    if (a.data4[i] != b.data4[i]) return false;
  }
  return true;
}

// Property keys (fmtid, pid). Values checked against the mingw-w64 headers in the build container:
// PKEY_AudioEndpoint_FormFactor / _PhysicalSpeakers / _JackSubType: mmdeviceapi.h:124, :127, :134
// (fmtid {1DA5D803-D492-4EDD-8C23-E0C0FFEE7F0E}, pid 0, 3, 8).
inline constexpr PlainGuid kFmtidAudioEndpoint = {
    0x1DA5D803u, 0xD492u, 0x4EDDu, {0x8Cu, 0x23u, 0xE0u, 0xC0u, 0xFFu, 0xEEu, 0x7Fu, 0x0Eu}};
inline constexpr std::uint32_t kPidEndpointFormFactor = 0;
inline constexpr std::uint32_t kPidEndpointPhysicalSpeakers = 3;
inline constexpr std::uint32_t kPidEndpointJackSubType = 8;
// PKEY_Device_FriendlyName: functiondiscoverykeys_devpkey.h:11 (fmtid {A45C254E-DF1C-4EFD-8020-
// 67D146A850E0}, pid 14). PKEY_Device_EnumeratorName: mingw-w64 has no PROPERTYKEY of that name;
// devpkey.h:42 defines DEVPKEY_Device_EnumeratorName with the same fmtid and pid 24.
inline constexpr PlainGuid kFmtidDevice = {
    0xA45C254Eu, 0xDF1Cu, 0x4EFDu, {0x80u, 0x20u, 0x67u, 0xD1u, 0x46u, 0xA8u, 0x50u, 0xE0u}};
inline constexpr std::uint32_t kPidDeviceFriendlyName = 14;
inline constexpr std::uint32_t kPidDeviceEnumeratorName = 24;

// IMMNotificationClient::OnPropertyValueChanged: true when the key is one the endpoint info is
// built from and that can change while the endpoint stays open (form factor, physical speakers,
// jack sub type, friendly name). The enumerator name (the bus) cannot change without a re-open.
constexpr bool PropertyKeyConcernsEndpointInfo(const PlainGuid& fmtid, std::uint32_t pid) noexcept {
  if (SameGuid(fmtid, kFmtidAudioEndpoint)) {
    return pid == kPidEndpointFormFactor || pid == kPidEndpointPhysicalSpeakers || pid == kPidEndpointJackSubType;
  }
  return SameGuid(fmtid, kFmtidDevice) && pid == kPidDeviceFriendlyName;
}

// FNV-1a-64 over the UTF-16 code units of an endpoint id, each unit as two bytes, low byte first.
// Bounded: at most kMaxEndpointIdUnits units (the capacity of the device's id buffer) are read, so
// the notification thread never walks an unterminated string without end. 0 is reserved for "no
// endpoint" (nullptr, or no id was read): a hash that comes out as 0 is returned as 1.
inline constexpr std::size_t kMaxEndpointIdUnits = 512;
inline constexpr std::uint64_t kFnv64Offset = 0xCBF29CE484222325ull;
inline constexpr std::uint64_t kFnv64Prime = 0x00000100000001B3ull;

template <class Unit>
constexpr std::uint64_t HashEndpointId(const Unit* id) noexcept {
  if (id == nullptr) return 0u;
  std::uint64_t h = kFnv64Offset;
  for (std::size_t i = 0; i < kMaxEndpointIdUnits && id[i] != Unit(0); ++i) {
    const auto unit = static_cast<std::uint16_t>(id[i]);
    h ^= static_cast<std::uint64_t>(unit & 0xFFu);
    h *= kFnv64Prime;
    h ^= static_cast<std::uint64_t>(unit >> 8u);
    h *= kFnv64Prime;
  }
  return h != 0u ? h : 1u;
}

// The notification thread forwards a property change only for the endpoint the device has open.
constexpr bool PropertyChangeIsForEndpoint(std::uint64_t idHash, std::uint64_t openHash) noexcept {
  return openHash != 0u && idHash == openHash;
}

// Rate limit of the property re-read (MaybeRefreshEndpoint, device / render thread): at most one
// re-read per kEndpointRefreshIntervalNs. A pending change is never dropped: it stays pending while
// the device is lost or absent (a re-open reads everything anyway) and while the interval has not
// passed.
inline constexpr std::uint64_t kEndpointRefreshIntervalNs = 250000000ull;

struct EndpointRefreshStep {
  bool read;          // re-read the property store now
  bool pendingAfter;  // the new value of the pending flag
};

constexpr EndpointRefreshStep DecideEndpointRefresh(bool pending, bool haveDevice, bool lost, std::uint64_t nowNs,
                                                    std::uint64_t lastNs) noexcept {
  if (!pending || !haveDevice || lost) return EndpointRefreshStep{false, pending};
  // nowNs < lastNs cannot happen on a monotonic clock; it is treated as "the interval passed" so a
  // pending change can never be held back for good.
  if (nowNs >= lastNs && nowNs - lastNs < kEndpointRefreshIntervalNs) return EndpointRefreshStep{false, true};
  return EndpointRefreshStep{true, false};
}

// With no stream running no buffer refill wakes the device thread, so a change held back by the
// rate limit needs a timed wake-up: the milliseconds until DecideEndpointRefresh would read
// (rounded up), or kNoEndpointWait when no wake-up is needed (nothing pending, device absent or
// lost, or a running stream whose next refill retries).
inline constexpr std::uint32_t kNoEndpointWait = 0xFFFFFFFFu;  // = INFINITE

constexpr std::uint32_t EndpointRefreshWaitMs(bool pending, bool haveDevice, bool lost, bool streamRunning,
                                              std::uint64_t nowNs, std::uint64_t lastNs) noexcept {
  if (!pending || !haveDevice || lost || streamRunning) return kNoEndpointWait;
  if (nowNs < lastNs || nowNs - lastNs >= kEndpointRefreshIntervalNs) return 0u;
  const std::uint64_t remaining = kEndpointRefreshIntervalNs - (nowNs - lastNs);
  return static_cast<std::uint32_t>((remaining + 999999u) / 1000000u);
}

// DeviceStats::infoRefreshMaxNs is "the longest endpoint re-read on a running stream"
// (platform_output_device.hpp, FINAL.md S2): a re-read with no stream running (notify branch, timed
// retry) costs no buffer refill and is not counted (WP-03 fix R-2). Returns the new maximum.
constexpr std::uint64_t NextInfoRefreshMaxNs(std::uint64_t currentMaxNs, std::uint64_t readNs,
                                             bool streamRunning) noexcept {
  return streamRunning && readNs > currentMaxNs ? readNs : currentMaxNs;
}

// A property-only re-read (no topology) first resets the fields it reads. The KSJACK description
// (topology) is kept: it describes hardware that cannot change without a re-open. The bus is kept
// too and only replaced when the enumerator property is read (ChooseBus): at open it may have come
// from the topology.
inline void ResetPropertyStoreFields(WindowsEndpointRaw* raw) noexcept {
  const WindowsEndpointRaw fresh{};
  raw->formFactor = fresh.formFactor;
  raw->physicalSpeakers = fresh.physicalSpeakers;
  raw->jack = fresh.jack;
  for (char& c : raw->name) c = '\0';
}

constexpr WinBus ChooseBus(bool enumeratorRead, WinBus fromEnumerator, WinBus previous) noexcept {
  return enumeratorRead ? fromEnumerator : previous;
}

// A KSJACK_DESCRIPTION enum value (EPcxGenLocation, EPxcPortConnection, EPcxConnectionType) as the
// uint8 field of WindowsEndpointRaw. 0xFF means "absent" there, so a value outside 0..254 is
// stored as absent instead of being cut to a different value.
constexpr std::uint8_t KsJackEnumToByte(long long value) noexcept {
  return value >= 0 && value < 0xFF ? static_cast<std::uint8_t>(value) : std::uint8_t{0xFFu};
}

}  // namespace snd::platform::detail::wasapi

#endif  // SND_PLATFORM_SRC_WINDOWS_WASAPI_ENDPOINT_LOGIC_HPP
