#include "apple/macos_devices.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>

#include <cstddef>
#include <cstring>

#include "apple/endpoint_logic.hpp"
#include "backends.hpp"
#include "common/owned_string.hpp"

namespace snd::platform::detail::coreaudio {

namespace {
AudioObjectPropertyAddress Address(AudioObjectPropertySelector sel, AudioObjectPropertyScope scope) noexcept {
  AudioObjectPropertyAddress a;
  a.mSelector = sel;
  a.mScope = scope;
  a.mElement = kElementMain;
  return a;
}

template <class T>
bool GetValue(AudioObjectID obj, AudioObjectPropertySelector sel, AudioObjectPropertyScope scope, T* out) noexcept {
  const AudioObjectPropertyAddress a = Address(sel, scope);
  UInt32 size = sizeof(T);
  return AudioObjectGetPropertyData(obj, &a, 0, nullptr, &size, out) == noErr && size == sizeof(T);
}

bool CopyCfString(AudioObjectID obj, AudioObjectPropertySelector sel, char* out, std::uint32_t bytes) noexcept {
  if (bytes == 0u) return false;
  out[0] = '\0';
  CFStringRef s = nullptr;
  if (!GetValue(obj, sel, kAudioObjectPropertyScopeGlobal, &s) || s == nullptr) return false;
  char tmp[1024];
  const bool ok = CFStringGetCString(s, tmp, sizeof(tmp), kCFStringEncodingUTF8) != 0;
  CFRelease(s);
  if (ok) CopyTruncatedUtf8(out, bytes, tmp);
  return ok;
}

std::uint32_t OutputChannels(AudioObjectID dev) noexcept {
  const AudioObjectPropertyAddress a = Address(kAudioDevicePropertyStreamConfiguration, kAudioObjectPropertyScopeOutput);
  UInt32 size = 0;
  if (AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) != noErr || size == 0u) return 0;
  alignas(16) unsigned char storage[4096];
  if (size > sizeof(storage)) return 0;
  auto* list = reinterpret_cast<AudioBufferList*>(storage);
  if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, list) != noErr) return 0;
  std::uint32_t channels = 0;
  for (UInt32 i = 0; i < list->mNumberBuffers; ++i) channels += list->mBuffers[i].mNumberChannels;
  return channels;
}
// ---- preferred channel layout (WP-03) ----

// AudioChannelBitmap bit i -> the AudioChannelLabel of the same position, in bit order. Written with
// the SDK's names; the static_asserts check the bit positions against the SDK when this file is
// compiled. UNVERIFIED(kAudioChannelBit_* / kAudioChannelLabel_* names and positions): no macOS SDK
// in the build container; not compiled here.
constexpr std::uint32_t kLabelOfBitmapBit[kChannelBitmapBits] = {
    kAudioChannelLabel_Left,                   // bit 0
    kAudioChannelLabel_Right,                  // bit 1
    kAudioChannelLabel_Center,                 // bit 2
    kAudioChannelLabel_LFEScreen,              // bit 3
    kAudioChannelLabel_LeftSurround,           // bit 4
    kAudioChannelLabel_RightSurround,          // bit 5
    kAudioChannelLabel_LeftCenter,             // bit 6
    kAudioChannelLabel_RightCenter,            // bit 7
    kAudioChannelLabel_CenterSurround,         // bit 8
    kAudioChannelLabel_LeftSurroundDirect,     // bit 9
    kAudioChannelLabel_RightSurroundDirect,    // bit 10
    kAudioChannelLabel_TopCenterSurround,      // bit 11
    kAudioChannelLabel_VerticalHeightLeft,     // bit 12
    kAudioChannelLabel_VerticalHeightCenter,   // bit 13
    kAudioChannelLabel_VerticalHeightRight,    // bit 14
    kAudioChannelLabel_TopBackLeft,            // bit 15
    kAudioChannelLabel_TopBackCenter,          // bit 16
    kAudioChannelLabel_TopBackRight,           // bit 17
};
static_assert(kAudioChannelBit_Left == (1u << 0), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_Right == (1u << 1), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_Center == (1u << 2), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_LFEScreen == (1u << 3), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_LeftSurround == (1u << 4), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_RightSurround == (1u << 5), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_LeftCenter == (1u << 6), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_RightCenter == (1u << 7), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_CenterSurround == (1u << 8), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_LeftSurroundDirect == (1u << 9), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_RightSurroundDirect == (1u << 10), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_TopCenterSurround == (1u << 11), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_VerticalHeightLeft == (1u << 12), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_VerticalHeightCenter == (1u << 13), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_VerticalHeightRight == (1u << 14), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_TopBackLeft == (1u << 15), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_TopBackCenter == (1u << 16), "AudioChannelBitmap bit order");
static_assert(kAudioChannelBit_TopBackRight == (1u << 17), "AudioChannelBitmap bit order");

constexpr std::size_t kLayoutBytes = 512;  // fixed buffers, no heap; a larger layout names no labels
constexpr std::size_t kLayoutHeaderBytes = offsetof(AudioChannelLayout, mChannelDescriptions);

// UNVERIFIED(not built: no Apple SDK here): LayoutLabels / PreferredLayoutLabels are only reviewed.
// Labels of a layout of `bytes` bytes at `data` (aligned buffer). Tags other than
// UseChannelDescriptions / UseChannelBitmap are expanded once through
// kAudioFormatProperty_ChannelLayoutForTag (`expand`). 0 = no labels known.
std::uint32_t LayoutLabels(const unsigned char* data, std::size_t bytes, bool expand,
                           std::uint32_t (&labels)[kMaxLayoutLabels]) noexcept {
  if (bytes < kLayoutHeaderBytes) return 0;
  AudioChannelLayout head = {};
  std::memcpy(&head, data, kLayoutHeaderBytes);
  const AudioChannelLayoutTag tag = head.mChannelLayoutTag;
  if (tag == kAudioChannelLayoutTag_UseChannelDescriptions) {
    const std::uint32_t n = LayoutLabelCount(bytes, kLayoutHeaderBytes, sizeof(AudioChannelDescription),
                                             head.mNumberChannelDescriptions);
    for (std::uint32_t i = 0; i < n; ++i) {
      AudioChannelDescription d;
      std::memcpy(&d, data + kLayoutHeaderBytes + static_cast<std::size_t>(i) * sizeof(AudioChannelDescription),
                  sizeof(d));
      labels[i] = d.mChannelLabel;
    }
    return n;
  }
  if (tag == kAudioChannelLayoutTag_UseChannelBitmap) {
    return LabelsFromChannelBitmap(static_cast<std::uint32_t>(head.mChannelBitmap), kLabelOfBitmapBit, labels);
  }
  if (!expand) return 0;
  const UInt32 tagBytes = static_cast<UInt32>(sizeof(tag));
  UInt32 size = 0;
  if (AudioFormatGetPropertyInfo(kAudioFormatProperty_ChannelLayoutForTag, tagBytes, &tag, &size) != noErr ||
      size == 0u || size > kLayoutBytes) {
    return 0;
  }
  alignas(8) unsigned char expanded[kLayoutBytes];
  if (AudioFormatGetProperty(kAudioFormatProperty_ChannelLayoutForTag, tagBytes, &tag, &size, expanded) != noErr ||
      size > kLayoutBytes) {
    return 0;
  }
  return LayoutLabels(expanded, size, false, labels);
}

std::uint32_t PreferredLayoutLabels(AudioObjectID dev, std::uint32_t (&labels)[kMaxLayoutLabels]) noexcept {
  const AudioObjectPropertyAddress a =
      Address(kAudioDevicePropertyPreferredChannelLayout, kAudioObjectPropertyScopeOutput);
  UInt32 size = 0;
  if (AudioObjectGetPropertyDataSize(dev, &a, 0, nullptr, &size) != noErr || size == 0u || size > kLayoutBytes) {
    return 0;
  }
  alignas(8) unsigned char layout[kLayoutBytes];
  if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, layout) != noErr || size > kLayoutBytes) return 0;
  return LayoutLabels(layout, size, true, labels);
}
}  // namespace

AudioObjectID MacDefaultOutputDevice() noexcept {
  AudioObjectID id = 0;
  if (!GetValue(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
                &id)) {
    return 0;
  }
  return id;
}

std::uint32_t MacOutputDevices(AudioObjectID* out, std::uint32_t capacity) noexcept {
  const AudioObjectPropertyAddress a = Address(kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal);
  UInt32 size = 0;
  if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, nullptr, &size) != noErr) return 0;
  AudioObjectID all[256];
  if (size > sizeof(all)) size = sizeof(all);
  if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, nullptr, &size, all) != noErr) return 0;
  const std::uint32_t n = size / sizeof(AudioObjectID);
  std::uint32_t count = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    if (OutputChannels(all[i]) == 0u) continue;  // input-only device
    if (count < capacity && out != nullptr) out[count] = all[i];
    ++count;
  }
  return count;
}

bool MacFindDeviceByUid(const char* uid, AudioObjectID* out) noexcept {
  AudioObjectID list[256];
  const std::uint32_t n = MacOutputDevices(list, 256);
  char buf[256];
  for (std::uint32_t i = 0; i < n && i < 256u; ++i) {
    if (MacDeviceUid(list[i], buf, sizeof(buf)) && std::strcmp(buf, uid) == 0) {
      *out = list[i];
      return true;
    }
  }
  return false;
}

bool MacQueryDevice(AudioObjectID dev, MacDeviceInfo* out) noexcept {
  MacDeviceInfo info;
  Float64 rate = 0.0;
  if (!GetValue(dev, kAudioDevicePropertyNominalSampleRate, kAudioObjectPropertyScopeGlobal, &rate) || rate <= 0.0) {
    return false;
  }
  info.nominalRate = static_cast<std::uint32_t>(rate + 0.5);
  info.outputChannels = OutputChannels(dev);
  UInt32 v = 0;
  if (GetValue(dev, kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, &v)) info.bufferFrames = v;
  std::uint32_t latency = info.bufferFrames;
  if (GetValue(dev, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput, &v)) latency += v;
  if (GetValue(dev, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput, &v)) latency += v;
  {
    const AudioObjectPropertyAddress a = Address(kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput);
    AudioStreamID streams[16];
    UInt32 size = sizeof(streams);
    if (AudioObjectGetPropertyData(dev, &a, 0, nullptr, &size, streams) == noErr && size >= sizeof(AudioStreamID)) {
      if (GetValue(streams[0], kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal, &v)) latency += v;
    }
  }
  info.latencyFrames = latency;
  UInt32 alive = 0;
  info.alive = GetValue(dev, kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal, &alive) && alive != 0u;
  *out = info;
  return true;
}

bool MacDeviceUid(AudioObjectID dev, char* out, std::uint32_t bytes) noexcept {
  return CopyCfString(dev, kAudioDevicePropertyDeviceUID, out, bytes);
}

bool MacDeviceName(AudioObjectID dev, char* out, std::uint32_t bytes) noexcept {
  return CopyCfString(dev, kAudioObjectPropertyName, out, bytes);
}

// UNVERIFIED(not built: no Apple SDK here): MacQueryEndpoint is only reviewed.
bool MacQueryEndpoint(AudioObjectID dev, MacEndpointRaw* out) noexcept {
  MacEndpointRaw raw;
  if (dev == 0) {
    *out = raw;
    return false;
  }
  UInt32 v = 0;
  if (GetValue(dev, kAudioDevicePropertyTransportType, kAudioObjectPropertyScopeGlobal, &v)) raw.transport = v;
  v = 0;
  // Absent on many devices: stays 0.
  if (GetValue(dev, kAudioDevicePropertyDataSource, kAudioObjectPropertyScopeOutput, &v)) raw.dataSource = v;
  raw.labelCount = PreferredLayoutLabels(dev, raw.labels);
  CopyCfString(dev, kAudioObjectPropertyName, raw.name, static_cast<std::uint32_t>(sizeof(raw.name)));
  *out = raw;
  return true;
}

}  // namespace snd::platform::detail::coreaudio

namespace snd::platform::detail {

std::uint32_t EnumerateCoreAudioDevices(OutputDeviceInfo* out, std::uint32_t capacity) noexcept {
  AudioObjectID list[256];
  const std::uint32_t n = coreaudio::MacOutputDevices(list, 256);
  const AudioObjectID def = coreaudio::MacDefaultOutputDevice();
  for (std::uint32_t i = 0; i < n && i < capacity && i < 256u; ++i) {
    OutputDeviceInfo& info = out[i];
    info = OutputDeviceInfo{};
    coreaudio::MacDeviceUid(list[i], info.id, sizeof(info.id));
    if (!coreaudio::MacDeviceName(list[i], info.name, sizeof(info.name))) {
      CopyTruncatedUtf8(info.name, sizeof(info.name), info.id);
    }
    info.isDefault = list[i] == def;
  }
  return n;
}

}  // namespace snd::platform::detail
