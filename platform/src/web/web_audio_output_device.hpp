// Web Audio output device (CONTRACTS.md D-220). Emscripten builds only.
//
// The device is an AudioWorkletNode whose process callback runs on the
// browser's audio rendering thread (an Emscripten Wasm Audio Worklet): each
// render quantum (128 frames) it calls the DeviceCallback with an interleaved
// buffer and copies the result into the node's planar output. The node is
// built asynchronously (worklet thread -> processor -> node) on the main
// thread's event loop after Start(); until then, and while the browser keeps
// the AudioContext suspended, there are no callbacks.
//
// Device facts (D-226): the browser does not say which device plays the
// context, so this backend never calls PublishDeviceInfo: kind, transport,
// speaker mask and name stay unknown (CurrentDeviceInfo returns generation 0).
// UNVERIFIED(not built with this interface: the distribution's Emscripten 3.1.6
// has no <emscripten/webaudio.h> and no std::atomic_ref): only reviewed.
//
// Host requirements (the game's link flags): -pthread, -sAUDIO_WORKLET=1 and
// -sWASM_WORKERS=1 (the platform target passes the last two through its
// INTERFACE link options), and a page served cross-origin isolated
// (COOP same-origin + COEP require-corp) so SharedArrayBuffer exists.
#ifndef SND_PLATFORM_SRC_WEB_WEB_AUDIO_OUTPUT_DEVICE_HPP
#define SND_PLATFORM_SRC_WEB_WEB_AUDIO_OUTPUT_DEVICE_HPP

#include <atomic>
#include <cstdint>

#include "snd/ext/allocator.hpp"
#include "snd/platform/platform_output_device.hpp"

namespace snd::platform {

// An Emscripten Web Audio handle (WebAudioHandle, an int; the .cpp checks
// they match). The header stays free of <emscripten/webaudio.h> so it reads the
// same on every host; only the .cpp talks to the Emscripten API.
using WebAudioHandle = int;

struct WebAudioDeviceConfig {
  std::uint32_t sampleRate = 48000;  // asked of the AudioContext when the DeviceDesc asks for 0
  std::uint32_t channels = 2;
  std::uint32_t workletStackBytes = 64u * 1024u;
};

class WebAudioOutputDevice final : public PlatformOutputDevice {
 public:
  explicit WebAudioOutputDevice(IAllocator& allocator, const WebAudioDeviceConfig& config = WebAudioDeviceConfig{}) noexcept;
  ~WebAudioOutputDevice() override;
  WebAudioOutputDevice(const WebAudioOutputDevice&) = delete;
  WebAudioOutputDevice& operator=(const WebAudioOutputDevice&) = delete;

  bool Open(const DeviceDesc& desc, DeviceCallback cb, void* user) override;
  bool Start() override;
  void Stop() override;
  void Close() override;
  std::uint32_t PeriodFrames() const override;
  std::uint32_t SampleRate() const override;
  std::uint32_t Channels() const override;
  double OutputLatencySeconds() const override;
  OutputBackend Backend() const noexcept override { return OutputBackend::WebAudio; }

  WebAudioHandle Context() const noexcept { return context_; }

 private:
  // The Emscripten callbacks (worklet thread, processor, render quantum); defined
  // in the .cpp, where the Emscripten types are.
  struct Callbacks;

  void CreateNode() noexcept;
  // Fills one render quantum: `planar` holds outChannels blocks of `frames` floats.
  void Render(float* planar, std::uint32_t outChannels, std::uint32_t frames) noexcept;

  IAllocator& allocator_;
  WebAudioDeviceConfig config_;
  DeviceCallback callback_ = nullptr;
  void* callbackUser_ = nullptr;
  float* buffer_ = nullptr;  // interleaved, periodFrames_ * channels_
  void* workletStack_ = nullptr;
  WebAudioHandle context_ = 0;
  WebAudioHandle node_ = 0;
  std::uint32_t sampleRate_ = 0;
  std::uint32_t channels_ = 0;
  std::uint32_t periodFrames_ = 0;
  std::uint64_t written_ = 0;  // audio thread only
  bool open_ = false;
  bool workletRequested_ = false;
  std::atomic<bool> running_{false};
  std::atomic<std::uint32_t> inCallback_{0};
};

namespace detail {
// The registry ResumeWebAudio() walks (web_audio_output_device.cpp).
void RegisterWebAudioContext(WebAudioHandle context) noexcept;
void UnregisterWebAudioContext(WebAudioHandle context) noexcept;
}  // namespace detail

}  // namespace snd::platform

#endif  // SND_PLATFORM_SRC_WEB_WEB_AUDIO_OUTPUT_DEVICE_HPP
