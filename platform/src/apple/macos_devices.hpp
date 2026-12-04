// macOS audio devices through the AudioObject API (D-63, D-64). Non-RT.
#ifndef SND_PLATFORM_SRC_APPLE_MACOS_DEVICES_HPP
#define SND_PLATFORM_SRC_APPLE_MACOS_DEVICES_HPP

// Apple only (whole file): the header is never compiled elsewhere, and a header check on
// another OS sees an empty file.
#if defined(__APPLE__)

#include <CoreAudio/CoreAudio.h>

#include <cstdint>

#include "common/device_kind.hpp"

namespace snd::platform::detail::coreaudio {

// kAudioObjectPropertyElementMain (macOS 12) == kAudioObjectPropertyElementMaster == 0.
inline constexpr AudioObjectPropertyElement kElementMain = 0;

struct MacDeviceInfo {
  std::uint32_t nominalRate = 0;     // kAudioDevicePropertyNominalSampleRate
  std::uint32_t outputChannels = 0;  // sum of kAudioDevicePropertyStreamConfiguration (output)
  std::uint32_t bufferFrames = 0;    // kAudioDevicePropertyBufferFrameSize
  // device latency + safety offset + buffer + first output stream latency (frames at nominalRate)
  std::uint32_t latencyFrames = 0;
  bool alive = false;                // kAudioDevicePropertyDeviceIsAlive
};

AudioObjectID MacDefaultOutputDevice() noexcept;  // 0 if none
// Output-capable devices in kAudioHardwarePropertyDevices order (the
// enumeration order of D-64). Returns the count; writes up to `capacity`.
std::uint32_t MacOutputDevices(AudioObjectID* out, std::uint32_t capacity) noexcept;
bool MacFindDeviceByUid(const char* uid, AudioObjectID* out) noexcept;
bool MacQueryDevice(AudioObjectID device, MacDeviceInfo* out) noexcept;
// UTF-8 copies of kAudioDevicePropertyDeviceUID / kAudioObjectPropertyName.
bool MacDeviceUid(AudioObjectID device, char* out, std::uint32_t bytes) noexcept;
bool MacDeviceName(AudioObjectID device, char* out, std::uint32_t bytes) noexcept;
// Raw facts of an output device for the device-info table (WP-03, D-226): transport type (global
// scope), data source of the output scope, the labels of the preferred channel layout of the output
// scope, and the name. A property that cannot be read stays absent (0 / no labels / empty); the
// table (MapMacEndpoint) then gives UNKNOWN for it. false only when `device` is 0.
//
// Known gaps (no guess is made, FINAL.md O5): the form of a Bluetooth device (headphones or
// speaker) is not read - IOBluetooth would raise the Bluetooth privacy prompt - so Bluetooth
// devices are SND_DEVICE_KIND_BLUETOOTH; USB / Thunderbolt devices are EXTERNAL_DAC whatever is
// plugged in (a USB headset too). Neither gets automatic binaural.
// UNVERIFIED(Apple-silicon built-in devices expose kAudioDevicePropertyDataSource): without it a
// built-in device is UNKNOWN with transport BUILTIN.
bool MacQueryEndpoint(AudioObjectID device, MacEndpointRaw* out) noexcept;

}  // namespace snd::platform::detail::coreaudio

#endif  // defined(__APPLE__)

#endif  // SND_PLATFORM_SRC_APPLE_MACOS_DEVICES_HPP
