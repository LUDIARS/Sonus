// Core Audio output device (macOS and iOS, CONTRACTS.md D-63).
//
// The AudioUnit's render callback (on the OS IO thread) calls the
// DeviceCallback directly in pieces of at most PeriodFrames(), with FTZ/DAZ
// and inside SND_RT_SCOPE. The client format is interleaved float32 at the
// requested rate and channel count (0 = the device's / session's); the unit
// converts to the hardware (rate and channel mapping are Core Audio's).
//
//   macOS, device_index 0 and no deviceName: kAudioUnitSubType_DefaultOutput,
//          which follows the system default output by itself;
//   macOS, a chosen device (UID or index): kAudioUnitSubType_HALOutput +
//          kAudioOutputUnitProperty_CurrentDevice;
//   iOS:   kAudioUnitSubType_RemoteIO with the AVAudioSession activated
//          (category from OutputDeviceOptions, preferred rate and IO buffer).
//          The route cannot be chosen: deviceName other than "default" or
//          device_index >= 1 fails at Open.
// A channel switch (channels 0 follows the device) is: stop, re-initialise,
// post CHANGED, restart (D-62); a failed switch posts LOST.
//
// Device changes are handled on a private serial dispatch queue (the
// listeners and notifications only post a bit), under the control lock that
// Open/Start/Stop/Close also take:
//   macOS default changed -> refresh period / latency / workgroup, re-set the
//         client format if the channel count follows the device, CHANGED;
//   macOS chosen device died -> LOST; it comes back when a device with the
//         same UID appears again (reopenOnLoss) -> CHANGED;
//   macOS nominal rate / buffer size changed -> CHANGED (client format kept);
//   macOS data source / preferred channel layout changed (device info, WP-03)
//         -> CHANGED when the published info (or the latency) changed;
//   iOS interruption began -> SUSPENDED (the system stopped the unit);
//       ended with ShouldResume -> setActive:YES (with a session Sonus manages, a failed reactivation
//         posts nothing and the device stays SUSPENDED), then (endpoint_logic.hpp IosResumePlan):
//         lost: no restart, RESUMED (the lost-state path starts the unit when the device is back);
//         otherwise restart if started, RESUMED only when no restart was needed or it succeeded
//         (a failed restart posts nothing and the device stays SUSPENDED);
//       ended without it -> stays SUSPENDED until the app calls Start() again (AudioDriver::Resume),
//       which follows the same rule (with a session Sonus manages, a failed reactivation: false, nothing
//       posted, still SUSPENDED; lost: true and RESUMED without a start; a failed start: false,
//       still SUSPENDED); began / ended coalesced: the last one wins;
//       an ended without a preceding began does nothing;
//   iOS route change -> CHANGED / LOST by reason (RouteChangeEvent; a port
//       change with the same format counts as "differs", WP-03);
//   iOS media services reset -> LOST, rebuild the session and the unit -> CHANGED.
// The workgroup (D-65) is the unit's kAudioOutputUnitProperty_OSWorkgroup,
// re-read after every change. Replaced workgroups stay retained until Close
// so threads that joined them never see a freed object.
// Device info (WP-03, D-226): RefreshRoute publishes it on every success path
// (open, re-build, before every CHANGED), always under control_; never for a
// device that did not open and never in front of a LOST.
// Lost state (WP-03 review fix, endpoint_logic.hpp AppleLostState): while lost no CHANGED is posted
// and nothing is published. A gone device / lost media services (cause i) end only with the
// rebuild; a failed Reconfigure (cause ii) ends with the next successful re-initialisation, which
// the next default-output change (macOS) or route change other than reason 7 (iOS) attempts also
// with the same channel count. Success: publish, CHANGED, restart (D-62).
#ifndef SND_PLATFORM_SRC_APPLE_COREAUDIO_OUTPUT_DEVICE_HPP
#define SND_PLATFORM_SRC_APPLE_COREAUDIO_OUTPUT_DEVICE_HPP

// Apple only (whole file): the header is never compiled elsewhere, and a header check on
// another OS sees an empty file.
#if defined(__APPLE__)

#include <dispatch/dispatch.h>

#include <atomic>
#include <cstdint>

#include "apple/coreaudio_unit.hpp"
#include "apple/endpoint_logic.hpp"
#include "common/owned_string.hpp"
#include "snd/base/mutex.hpp"
#include "snd/platform/platform_output_device.hpp"

#if TARGET_OS_IPHONE
#include "apple/ios_audio_session.hpp"
#else
#include "apple/macos_device_watch.hpp"
#endif

namespace snd::platform::detail::coreaudio {

class CoreAudioOutputDevice final : public PlatformOutputDevice {
 public:
  CoreAudioOutputDevice(IAllocator& allocator, const OutputDeviceOptions& options) noexcept;
  ~CoreAudioOutputDevice() override;
  CoreAudioOutputDevice(const CoreAudioOutputDevice&) = delete;
  CoreAudioOutputDevice& operator=(const CoreAudioOutputDevice&) = delete;

  bool Init(const OutputDeviceOptions& options) noexcept;

  bool Open(const DeviceDesc& desc, DeviceCallback cb, void* user) override;
  bool Start() override;
  void Stop() override;
  void Close() override;
  std::uint32_t PeriodFrames() const override { return period_.load(std::memory_order_relaxed); }
  std::uint32_t SampleRate() const override { return rate_.load(std::memory_order_relaxed); }
  std::uint32_t Channels() const override { return channels_.load(std::memory_order_relaxed); }
  double OutputLatencySeconds() const override { return latency_.load(std::memory_order_relaxed); }
  OutputBackend Backend() const noexcept override { return OutputBackend::CoreAudio; }

 private:
  static OSStatus RenderThunk(void* ref, AudioUnitRenderActionFlags* flags, const AudioTimeStamp* ts, UInt32 bus,
                              UInt32 frames, AudioBufferList* io);
  OSStatus Render(AudioUnitRenderActionFlags* flags, UInt32 frames, AudioBufferList* io) noexcept;

  static void OnOsEvent(void* self, std::uint32_t bits);  // listener / notification thread
  static void ProcessEventsThunk(void* self);              // control queue
  void ProcessEvents() noexcept;

  // Under control_.
  bool BuildUnit() noexcept;        // create, configure, initialize (not started)
  // Period, latency, workgroup from the current device / session; with publishInfo also the device
  // info (WP-03: MacQueryEndpoint / IosSessionInfo::route -> PublishDeviceInfo, before the CHANGED
  // the caller posts). true = the published info or the latency changed.
  bool RefreshRoute(bool publishInfo = true) noexcept;
  bool Reconfigure(std::uint32_t channels) noexcept;  // new client channel count (stop, re-init; not restarted)
  // Re-initialise the unit with `channels` (Reconfigure). Success: the lost state ends, RefreshRoute
  // publishes, CHANGED, then the restart (D-62). Failure: lost with cause (ii), LOST
  // (endpoint_logic.hpp, AppleLostState).
  void ReinitAndAnnounce(std::uint32_t channels) noexcept;
  void StopUnit() noexcept;         // AudioOutputUnitStop + wait for the last render to finish
  bool StartUnit() noexcept;
  void RefreshWorkgroup() noexcept;
  void ReleaseWorkgroups() noexcept;

  IAllocator& allocator_;
  OwnedString optionName_;
  bool reopenOnLoss_ = true;
#if TARGET_OS_IPHONE
  SessionCategory category_ = SessionCategory::Playback;
  bool manageSession_ = true;
#endif

  base::Mutex control_;
  dispatch_queue_t queue_ = nullptr;
  std::atomic<std::uint32_t> pendingBits_{0};

  OutputUnit unit_;
  DeviceDesc request_{};
  DeviceCallback callback_ = nullptr;
  void* callbackUser_ = nullptr;
  std::uint32_t clientChannels_ = 0;
  bool followDefault_ = true;
  bool open_ = false;
  bool wantRunning_ = false;
  AppleLostState lost_{false, false};  // endpoint_logic.hpp: the two causes of "lost"
#if TARGET_OS_IPHONE
  IosAudioSession session_;
  bool sessionActive_ = false;
  bool interrupted_ = false;  // SUSPENDED by an interruption, not resumed yet
#else
  MacDeviceWatch watch_;
  AudioObjectID device_ = 0;  // chosen device (followDefault_ == false) / current default
  char deviceUid_[256] = {};  // UID of the chosen device (to find it again after a loss)
#endif

  // Render thread <-> control.
  std::atomic<bool> running_{false};
  std::atomic<std::uint32_t> active_{0};
  std::atomic<std::uint64_t> written_{0};
  std::atomic<std::uint32_t> latencyFrames_{0};

  // Workgroups: current + replaced ones (released at Close).
  static constexpr std::uint32_t kMaxRetiredWorkgroups = 16;
  void* workgroups_[kMaxRetiredWorkgroups] = {};
  std::uint32_t workgroupCount_ = 0;

  std::atomic<std::uint32_t> rate_{0};
  std::atomic<std::uint32_t> channels_{0};
  std::atomic<std::uint32_t> period_{0};
  std::atomic<double> latency_{0.0};
};

}  // namespace snd::platform::detail::coreaudio

#endif  // defined(__APPLE__)

#endif  // SND_PLATFORM_SRC_APPLE_COREAUDIO_OUTPUT_DEVICE_HPP
