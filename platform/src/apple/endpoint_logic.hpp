// Pure decisions of the Core Audio (macOS) and AVAudioSession (iOS) endpoint glue (WP-03). No
// Apple header: this file compiles on every platform and is tested on Linux
// (platform/test/os_glue_logic_test.cpp). The glue (macos_devices.cpp, ios_audio_session.mm,
// coreaudio_output_device.cpp) uses it, so the tested code is the code that runs on Apple systems.
//
// No SDK constant is typed here: the glue passes the SDK's symbolic values in (for example the
// bitmap table of LabelsFromChannelBitmap is written with kAudioChannelBit_* / kAudioChannelLabel_*).
#ifndef SND_PLATFORM_SRC_APPLE_ENDPOINT_LOGIC_HPP
#define SND_PLATFORM_SRC_APPLE_ENDPOINT_LOGIC_HPP

#include <cstddef>
#include <cstdint>

#include "common/device_kind.hpp"
#include "common/stream_policy.hpp"
#include "snd/ext.h"

namespace snd::platform::detail::coreaudio {

// ---- macOS: kAudioDevicePropertyPreferredChannelLayout ----

// The defined bits of an AudioChannelBitmap (kAudioChannelBit_Left ... kAudioChannelBit_TopBackRight).
inline constexpr std::uint32_t kChannelBitmapBits = 18;

// A layout with kAudioChannelLayoutTag_UseChannelBitmap: bit i (0..17) names the channel
// labelOfBit[i]; the labels are written in bit order. Returns the label count, or 0 when a bit
// above 17 is set (a position the table cannot name) or more than kMaxLayoutLabels bits are set
// (not every position can be kept) - the speaker mask is then 0: nothing is claimed.
inline std::uint32_t LabelsFromChannelBitmap(std::uint32_t bitmap,
                                             const std::uint32_t (&labelOfBit)[kChannelBitmapBits],
                                             std::uint32_t (&out)[kMaxLayoutLabels]) noexcept {
  if ((bitmap >> kChannelBitmapBits) != 0u) return 0u;
  std::uint32_t n = 0;
  for (std::uint32_t bit = 0; bit < kChannelBitmapBits; ++bit) {
    if ((bitmap & (1u << bit)) == 0u) continue;
    if (n == kMaxLayoutLabels) return 0u;
    out[n++] = labelOfBit[bit];
  }
  return n;
}

// How many AudioChannelDescription entries of a layout can be read: `count` (the layout's
// mNumberChannelDescriptions) when that many fit in the `dataBytes` the OS returned after the
// header (`headerBytes` = offset of mChannelDescriptions, `entryBytes` = size of one entry) and
// count <= kMaxLayoutLabels; otherwise 0 (a short or over-long layout names no positions).
constexpr std::uint32_t LayoutLabelCount(std::size_t dataBytes, std::size_t headerBytes, std::size_t entryBytes,
                                         std::uint32_t count) noexcept {
  if (count == 0u || count > kMaxLayoutLabels || entryBytes == 0u || dataBytes < headerBytes) return 0u;
  return (dataBytes - headerBytes) / entryBytes >= count ? count : 0u;
}

// ---- iOS: AVAudioSession.currentRoute.outputs ----

inline constexpr std::uint32_t kIosFilledPorts =
    static_cast<std::uint32_t>(sizeof(IosRouteRaw::ports) / sizeof(IosRouteRaw::ports[0]));

// IosRouteRaw::portCount is the real number of outputs (MapIosRoute gives UNKNOWN for more than
// the four it can check); only the first four ports are filled.
constexpr std::uint32_t IosPortCount(std::uint64_t outputs) noexcept {
  return outputs < 0xFFFFFFFFull ? static_cast<std::uint32_t>(outputs) : 0xFFFFFFFFu;
}
constexpr std::uint32_t IosPortsToFill(std::uint64_t outputs) noexcept {
  return outputs < kIosFilledPorts ? static_cast<std::uint32_t>(outputs) : kIosFilledPorts;
}
// Channel labels of one port: more than kMaxLayoutLabels -> 0 (mask 0).
constexpr std::uint8_t IosLabelCount(std::uint64_t channels) noexcept {
  return channels <= kMaxLayoutLabels ? static_cast<std::uint8_t>(channels) : std::uint8_t{0};
}

// Route change (AVAudioSessionRouteChangeNotification) without a channel switch. A reason that
// ends in LOST (no suitable route) does not publish the route it found: the LOST keeps the last
// published device (FINAL.md S2).
inline bool IosRouteChangeIsLost(std::uint32_t reason) noexcept {
  return RouteChangeEvent(reason, false) == SND_DEVICE_EVENT_LOST;
}
// The event to post: RouteChangeEvent (unchanged) with "differs" = the published info or the
// latency changed (RefreshRoute's result) or the format changed. A port change with the same
// format thus gives CHANGED for every reason RouteChangeEvent decides by "differs".
inline std::uint32_t IosRouteChangeEvent(std::uint32_t reason, bool routeRefreshChanged, bool formatDiffers) noexcept {
  return RouteChangeEvent(reason, routeRefreshChanged || formatDiffers);
}

// What ProcessEvents does for AVAudioSessionRouteChangeNotification (WP-03 fix R-1). The brief's
// rule "a reason that ends in LOST (7, no suitable route) gives LOST and publishes nothing; nothing
// is published while the media services are lost" holds in both branches, also when the output
// channel count changed:
//   LostOnly        reason 7: no channel switch, RefreshRoute(false), LOST;
//   SwitchChannels  the channel count follows the route: ApplyChannelsAndAnnounce (CHANGED, or LOST
//                   when the switch fails);
//   Refresh         RefreshRoute, then IosRouteChangeEvent (CHANGED, LOST or nothing).
// publishInfo is false for LostOnly and while the media services are lost (mediaLost).
enum class IosRouteAction : std::uint8_t { LostOnly, SwitchChannels, Refresh };
struct IosRoutePlan {
  IosRouteAction action;
  bool publishInfo;
};
inline IosRoutePlan PlanIosRouteChange(std::uint32_t reason, bool mediaLost, bool channelsDiffer) noexcept {
  if (IosRouteChangeIsLost(reason)) return IosRoutePlan{IosRouteAction::LostOnly, false};
  return IosRoutePlan{channelsDiffer ? IosRouteAction::SwitchChannels : IosRouteAction::Refresh, !mediaLost};
}

// ---- both: RefreshRoute's result ----

// true when RefreshRoute published a different device info or the latency it stores changed.
constexpr bool RouteRefreshChanged(bool infoPublished, std::uint32_t oldLatencyFrames, std::uint32_t newLatencyFrames,
                                   double oldLatency, double newLatency) noexcept {
  return infoPublished || oldLatencyFrames != newLatencyFrames || oldLatency < newLatency || oldLatency > newLatency;
}

}  // namespace snd::platform::detail::coreaudio

#endif  // SND_PLATFORM_SRC_APPLE_ENDPOINT_LOGIC_HPP
