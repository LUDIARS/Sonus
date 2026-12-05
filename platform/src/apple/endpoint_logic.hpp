// Pure decisions of the Core Audio (macOS) and AVAudioSession (iOS) endpoint glue (WP-03). No
// Apple header: this file compiles on every platform and is tested on Linux
// (platform/test/os_glue_logic_test.cpp). The glue (macos_devices.cpp, ios_audio_session.mm,
// coreaudio_output_device.cpp) calls these functions; nothing here is a copy of glue code. The call
// sites themselves (which arguments the glue passes, in which order it calls the plans) are only
// reviewed, never compiled or run: there is no Apple SDK here (FINAL.md section 6).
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

// ---- both: the lost state (WP-03 fix of the review, apple-1 / logic-2) ----
//
// While the device is lost the glue posts no CHANGED and publishes nothing. Only a successful
// (re-)open or re-initialisation of the unit ends the lost state; the glue then publishes the
// info, posts CHANGED and restarts the unit, in that order (FINAL.md S2, D-62). Two causes:
//   (i)  gone: the chosen macOS device died, or the iOS media services were lost. Only the
//        rebuild ends it (macOS: the same UID is back; iOS: the media services reset).
//   (ii) unitFailed: Reconfigure (new client format, Initialize) failed. The next default-output
//        change (macOS, following the default) or route change other than reason 7 (iOS)
//        re-initialises the unit, also when the channel count did not change.
struct AppleLostState {
  bool lost;        // LOST was posted and not ended
  bool unitFailed;  // cause (ii); lost && !unitFailed is cause (i)
};
constexpr bool LostStateIsGone(AppleLostState s) noexcept { return s.lost && !s.unitFailed; }
// The device or the media services are gone (cause i): it replaces cause (ii).
constexpr AppleLostState LostStateAfterGone() noexcept { return AppleLostState{true, false}; }
// After a re-initialisation of the unit (Reconfigure): success ends the lost state, failure is
// cause (ii). The plans below never re-initialise while gone.
constexpr AppleLostState LostStateAfterReinit(AppleLostState before, bool succeeded) noexcept {
  (void)before;
  return succeeded ? AppleLostState{false, false} : AppleLostState{true, true};
}
// After a rebuild (macOS: the chosen device is back; iOS: media services reset): success ends
// the lost state, failure keeps it as it was.
constexpr AppleLostState LostStateAfterRebuild(AppleLostState before, bool succeeded) noexcept {
  return succeeded ? AppleLostState{false, false} : before;
}

// The client channel count a re-initialisation asks for: the wanted count, or the current one
// when nothing is wanted (0: the app fixed the count, or the OS gave none).
constexpr std::uint32_t ReinitChannels(std::uint32_t want, std::uint32_t current) noexcept {
  return want != 0u ? want : current;
}
constexpr bool ChannelsDiffer(std::uint32_t want, std::uint32_t current) noexcept {
  return want != 0u && want != current;
}

// ---- iOS: AVAudioSessionRouteChangeNotification ----
//
// What ProcessEvents does for a route change (WP-03 fixes R-1 and apple-1):
//   Ignore   the media services are lost (gone): no event, nothing published; RefreshRoute(false)
//            keeps period and latency;
//   LostOnly reason 7 (no suitable route): no channel switch, RefreshRoute(false), LOST;
//   Reinit   the channel count follows the route, or the unit failed to re-initialise before:
//            Reconfigure; success -> lost state ends, publish, CHANGED, restart; failure -> LOST;
//   Refresh  RefreshRoute (publishes), then IosRouteChangeEvent (CHANGED, LOST or nothing).
enum class IosRouteAction : std::uint8_t { Ignore, LostOnly, Reinit, Refresh };
inline IosRouteAction PlanIosRouteChange(std::uint32_t reason, bool mediaLost, bool unitFailed,
                                         bool channelsDiffer) noexcept {
  if (mediaLost) return IosRouteAction::Ignore;
  if (IosRouteChangeIsLost(reason)) return IosRouteAction::LostOnly;
  if (channelsDiffer || unitFailed) return IosRouteAction::Reinit;
  return IosRouteAction::Refresh;
}

// ---- iOS: resuming after an interruption ----
//
// Two places resume a suspended (interrupted) device: an interruption that ended with ShouldResume,
// and the app's Start() after an interruption that did not say it (final review, platform-4).
//   startUnit  whether the unit is started: not while the device is lost (the lost-state path starts
//              it when the device is back: a re-initialisation or the media-services rebuild), and
//              not when the app does not want it running (an ended interruption only);
//   commits    whether the suspension ends (interrupted cleared, RESUMED posted): always without a
//              start; with a start only when it succeeded (a failed start posts nothing and the
//              device stays suspended; Start() then returns false).
struct IosResumePlan {
  bool startUnit;
};
constexpr IosResumePlan IosInterruptionEndAction(bool lost, bool wantRunning) noexcept {
  return IosResumePlan{!lost && wantRunning};
}
constexpr IosResumePlan IosStartWhileInterruptedAction(bool lost) noexcept { return IosResumePlan{!lost}; }
constexpr bool IosResumeCommits(IosResumePlan plan, bool started) noexcept { return !plan.startUnit || started; }

// ---- macOS: the bits of one ProcessEvents pass ----
//
// The glue asks each step at the point where it runs, with the lost state of that moment: the
// died step and the rebuild change it in the middle of a pass, so a plan made on entry would be
// wrong (bits died + endpoint would refresh a dead device). The steps, in the glue's order:
//   1 default output changed (following the default): DefaultRuns; then DefaultReinits says
//     whether Reconfigure runs (else RefreshRoute + CHANGED);
//   2 device died (chosen device): ChecksAlive, then DiedAction;
//   3 devices changed: Rebuilds (the chosen device's UID is back);
//   4 format (rate / buffer size): FormatRuns unless step 1 ran (fix R-5: not the raw bit);
//     RefreshRoute(FormatPublishes), CHANGED when FormatPostsChanged;
//   5 endpoint (data source / layout): EndpointRuns unless step 1 or 4 ran or lost.
enum class MacDiedAction : std::uint8_t { None, MarkGone, MarkGoneAndPostLost };
class MacEventPlan {
 public:
  constexpr MacEventPlan(bool defaultChanged, bool devicesChanged, bool died, bool format, bool endpoint,
                         bool followDefault) noexcept
      : defaultChanged_(defaultChanged),
        devicesChanged_(devicesChanged),
        died_(died),
        format_(format),
        endpoint_(endpoint),
        followDefault_(followDefault) {}

  // Step 1. Not while gone (only the rebuild ends that); with unitFailed it re-initialises.
  constexpr bool DefaultRuns(bool gone) noexcept {
    defaultRan_ = defaultChanged_ && followDefault_ && !gone;
    return defaultRan_;
  }
  static constexpr bool DefaultReinits(bool unitFailed, bool channelsDiffer) noexcept {
    return unitFailed || channelsDiffer;
  }
  // Step 2. Only a chosen device is checked (the default output moves by itself).
  constexpr bool ChecksAlive() const noexcept { return died_ && !followDefault_; }
  static constexpr MacDiedAction DiedAction(bool alive, bool lost) noexcept {
    if (alive) return MacDiedAction::None;
    return lost ? MacDiedAction::MarkGone : MacDiedAction::MarkGoneAndPostLost;
  }
  // Step 3.
  constexpr bool Rebuilds(bool gone, bool reopenOnLoss, bool haveUid) const noexcept {
    return devicesChanged_ && !followDefault_ && gone && reopenOnLoss && haveUid;
  }
  // Step 4. Runs unless step 1 actually ran (call DefaultRuns first).
  constexpr bool FormatRuns() noexcept {
    formatRan_ = format_ && !defaultRan_;
    return formatRan_;
  }
  static constexpr bool FormatPublishes(bool lost) noexcept { return !lost; }
  static constexpr bool FormatPostsChanged(bool lost, bool refreshed, bool periodChanged, bool rateChanged) noexcept {
    return !lost && (refreshed || periodChanged || rateChanged);
  }
  // Step 5. Then CHANGED when RefreshRoute returns true.
  constexpr bool EndpointRuns(bool lost) const noexcept { return endpoint_ && !defaultRan_ && !formatRan_ && !lost; }

 private:
  bool defaultChanged_;
  bool devicesChanged_;
  bool died_;
  bool format_;
  bool endpoint_;
  bool followDefault_;
  bool defaultRan_ = false;
  bool formatRan_ = false;
};

// ---- both: RefreshRoute's result ----

// true when RefreshRoute published a different device info or the latency it stores changed.
constexpr bool RouteRefreshChanged(bool infoPublished, std::uint32_t oldLatencyFrames, std::uint32_t newLatencyFrames,
                                   double oldLatency, double newLatency) noexcept {
  return infoPublished || oldLatencyFrames != newLatencyFrames || oldLatency < newLatency || oldLatency > newLatency;
}

}  // namespace snd::platform::detail::coreaudio

#endif  // SND_PLATFORM_SRC_APPLE_ENDPOINT_LOGIC_HPP
