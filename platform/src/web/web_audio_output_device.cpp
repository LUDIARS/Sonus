#include "web/web_audio_output_device.hpp"

#include <emscripten/webaudio.h>

#include <cstring>
#include <type_traits>

#include "snd/base/atomic.hpp"
#include "snd/platform/web_audio.hpp"
#include "snd/types.h"

#include "backends.hpp"
#include "common/device_callback.hpp"

namespace snd::platform {

static_assert(std::is_same_v<WebAudioHandle, EMSCRIPTEN_WEBAUDIO_T>, "WebAudioHandle must be EMSCRIPTEN_WEBAUDIO_T");

struct WebAudioOutputDevice::Callbacks {
  static void OnWorkletThread(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* self) noexcept;
  static void OnProcessorCreated(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* self) noexcept;
  static bool Process(int numInputs, const AudioSampleFrame* inputs, int numOutputs, AudioSampleFrame* outputs,
                      int numParams, const AudioParamFrame* params, void* self) noexcept;
};

namespace {
constexpr const char* kProcessorName = "sonus-output";
constexpr int kAudioContextRunning = 1;  // emscripten_audio_context_state: suspended 0, running 1
constexpr std::uint32_t kMaxContexts = 4;
std::atomic<EMSCRIPTEN_WEBAUDIO_T> gContexts[kMaxContexts] = {};
}  // namespace

namespace detail {
void RegisterWebAudioContext(EMSCRIPTEN_WEBAUDIO_T context) noexcept {
  for (auto& slot : gContexts) {
    EMSCRIPTEN_WEBAUDIO_T empty = 0;
    if (slot.compare_exchange_strong(empty, context, std::memory_order_acq_rel)) return;
  }
}

void UnregisterWebAudioContext(EMSCRIPTEN_WEBAUDIO_T context) noexcept {
  for (auto& slot : gContexts) {
    EMSCRIPTEN_WEBAUDIO_T expected = context;
    if (slot.compare_exchange_strong(expected, 0, std::memory_order_acq_rel)) return;
  }
}

PlatformOutputDevice* CreateWebAudioOutputDevice(IAllocator& allocator, const OutputDeviceOptions& options) noexcept {
  (void)options;  // the browser picks the output; there is nothing to select
  return NewDevice<WebAudioOutputDevice>(allocator, allocator, WebAudioDeviceConfig{});
}
}  // namespace detail

bool ResumeWebAudio() noexcept {
  bool any = false;
  for (auto& slot : gContexts) {
    const EMSCRIPTEN_WEBAUDIO_T context = slot.load(std::memory_order_acquire);
    if (context == 0) continue;
    if (emscripten_audio_context_state(context) != kAudioContextRunning) emscripten_resume_audio_context_sync(context);
    any = true;
  }
  return any;
}

bool WebAudioRunning() noexcept {
  for (auto& slot : gContexts) {
    const EMSCRIPTEN_WEBAUDIO_T context = slot.load(std::memory_order_acquire);
    if (context != 0 && emscripten_audio_context_state(context) == kAudioContextRunning) return true;
  }
  return false;
}

WebAudioOutputDevice::WebAudioOutputDevice(IAllocator& allocator, const WebAudioDeviceConfig& config) noexcept
    : allocator_(allocator), config_(config) {}

WebAudioOutputDevice::~WebAudioOutputDevice() { Close(); }

bool WebAudioOutputDevice::Open(const DeviceDesc& desc, DeviceCallback cb, void* user) {
  if (open_ || cb == nullptr) return false;
  const std::uint32_t wantRate = desc.sample_rate != 0u ? desc.sample_rate : config_.sampleRate;
  const std::uint32_t ch = desc.channels != 0u ? desc.channels : config_.channels;
  if (ch == 0u || ch > SND_MAX_CHANNELS) return false;
  // The context opens suspended until the page sees a user gesture (ResumeWebAudio).
  EmscriptenWebAudioCreateAttributes attributes{"interactive", wantRate, AUDIO_CONTEXT_RENDER_SIZE_DEFAULT};
  const EMSCRIPTEN_WEBAUDIO_T context = emscripten_create_audio_context(&attributes);
  if (context == 0) return false;
  const int rate = emscripten_audio_context_sample_rate(context);
  const int quantum = emscripten_audio_context_quantum_size(context);
  std::size_t samples = 0, bytes = 0;
  if (rate <= 0 || quantum <= 0 || !base::CheckedMul(static_cast<std::size_t>(quantum), ch, &samples) ||
      !base::CheckedMul(samples, sizeof(float), &bytes)) {
    emscripten_destroy_audio_context(context);
    return false;
  }
  buffer_ = static_cast<float*>(allocator_.Allocate(bytes, 64, MemTag::Misc));
  workletStack_ = allocator_.Allocate(config_.workletStackBytes, 16, MemTag::Misc);
  if (buffer_ == nullptr || workletStack_ == nullptr) {
    if (buffer_ != nullptr) allocator_.Free(buffer_, MemTag::Misc);
    if (workletStack_ != nullptr) allocator_.Free(workletStack_, MemTag::Misc);
    buffer_ = nullptr;
    workletStack_ = nullptr;
    emscripten_destroy_audio_context(context);
    return false;
  }
  std::memset(buffer_, 0, bytes);
  context_ = context;
  sampleRate_ = static_cast<std::uint32_t>(rate);
  channels_ = ch;
  periodFrames_ = static_cast<std::uint32_t>(quantum);
  callback_ = cb;
  callbackUser_ = user;
  written_ = 0;
  ResetClock();
  detail::RegisterWebAudioContext(context_);
  open_ = true;
  return true;
}

bool WebAudioOutputDevice::Start() {
  if (!open_) return false;
  running_.store(true, std::memory_order_release);
  if (!workletRequested_) {
    // Asynchronous: the worklet thread, then the processor, then the node, each
    // on the main thread's event loop (OnWorkletThread -> OnProcessorCreated).
    workletRequested_ = true;
    emscripten_start_wasm_audio_worklet_thread_async(context_, workletStack_, config_.workletStackBytes,
                                                     &Callbacks::OnWorkletThread, this);
  }
  return true;
}

void WebAudioOutputDevice::Stop() {
  if (detail::CalledFromCallback(this)) {
    statMisuse_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  running_.store(false, std::memory_order_release);
  // Returns after the last callback has finished: a quantum is under 3 ms.
  while (inCallback_.load(std::memory_order_acquire) != 0u) {
  }
}

void WebAudioOutputDevice::Close() {
  if (detail::CalledFromCallback(this)) {
    statMisuse_.fetch_add(1, std::memory_order_relaxed);
    return;
  }
  if (!open_) return;
  Stop();
  detail::UnregisterWebAudioContext(context_);
  if (node_ != 0) emscripten_destroy_web_audio_node(node_);
  emscripten_destroy_audio_context(context_);
  node_ = 0;
  context_ = 0;
  allocator_.Free(buffer_, MemTag::Misc);
  allocator_.Free(workletStack_, MemTag::Misc);
  buffer_ = nullptr;
  workletStack_ = nullptr;
  callback_ = nullptr;
  workletRequested_ = false;
  open_ = false;
}

std::uint32_t WebAudioOutputDevice::PeriodFrames() const { return periodFrames_; }
std::uint32_t WebAudioOutputDevice::SampleRate() const { return sampleRate_; }
std::uint32_t WebAudioOutputDevice::Channels() const { return channels_; }
double WebAudioOutputDevice::OutputLatencySeconds() const {
  // The browser adds its own output latency, which the API does not expose to
  // wasm; one quantum is the part this device knows.
  return sampleRate_ != 0u ? static_cast<double>(periodFrames_) / static_cast<double>(sampleRate_) : 0.0;
}

void WebAudioOutputDevice::Callbacks::OnWorkletThread(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* self) noexcept {
  if (!success) return;  // no worklet support: the device stays silent (no callbacks)
  WebAudioWorkletProcessorCreateOptions options{kProcessorName, 0, nullptr};
  emscripten_create_wasm_audio_worklet_processor_async(context, &options, &Callbacks::OnProcessorCreated,
                                                       self);
}

void WebAudioOutputDevice::Callbacks::OnProcessorCreated(EMSCRIPTEN_WEBAUDIO_T context, bool success, void* self) noexcept {
  auto* device = static_cast<WebAudioOutputDevice*>(self);
  if (!success || !device->open_ || device->context_ != context) return;
  device->CreateNode();
}

void WebAudioOutputDevice::CreateNode() noexcept {
  int outputChannels[1] = {static_cast<int>(channels_)};
  EmscriptenAudioWorkletNodeCreateOptions options{};
  options.numberOfInputs = 0;
  options.numberOfOutputs = 1;
  options.outputChannelCounts = outputChannels;
  node_ = emscripten_create_wasm_audio_worklet_node(context_, kProcessorName, &options, &Callbacks::Process,
                                                    this);
  if (node_ != 0) emscripten_audio_node_connect(node_, context_, 0, 0);
}

bool WebAudioOutputDevice::Callbacks::Process(int numInputs, const AudioSampleFrame* inputs, int numOutputs,
                                              AudioSampleFrame* outputs, int numParams,
                                              const AudioParamFrame* params, void* self) noexcept {
  (void)numInputs;
  (void)inputs;
  (void)numParams;
  (void)params;
  if (numOutputs < 1) return true;
  AudioSampleFrame& output = outputs[0];
  static_cast<WebAudioOutputDevice*>(self)->Render(output.data, static_cast<std::uint32_t>(output.numberOfChannels),
                                                   static_cast<std::uint32_t>(output.samplesPerChannel));
  return true;  // keep the node alive
}

void WebAudioOutputDevice::Render(float* planar, std::uint32_t outChannels, std::uint32_t frames) noexcept {
  inCallback_.fetch_add(1, std::memory_order_acq_rel);
  if (!running_.load(std::memory_order_acquire) || frames > periodFrames_) {
    std::memset(planar, 0, sizeof(float) * outChannels * frames);
    inCallback_.fetch_sub(1, std::memory_order_acq_rel);
    return;
  }
  {
    detail::CallbackMarker mark(this);
    detail::DeliverFrames(callback_, callbackUser_, buffer_, frames, channels_, periodFrames_, statCallbacks_,
                          statFrames_);
  }
  // Interleaved -> planar. Extra output channels are silent, extra device channels dropped.
  for (std::uint32_t c = 0; c < outChannels; ++c) {
    float* dst = planar + static_cast<std::size_t>(c) * frames;
    if (c >= channels_) {
      std::memset(dst, 0, sizeof(float) * frames);
      continue;
    }
    for (std::uint32_t f = 0; f < frames; ++f) dst[f] = buffer_[static_cast<std::size_t>(f) * channels_ + c];
  }
  written_ += frames;
  PublishClock(written_, frames, sampleRate_);
  inCallback_.fetch_sub(1, std::memory_order_acq_rel);
}

}  // namespace snd::platform
