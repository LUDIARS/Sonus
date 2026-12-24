// Test double of a built-in output backend (1.3, D-226): a PlatformOutputDevice whose backend id
// is not SilentTimer / Manual, so a system that gets it through
// snd::compose::SetOutputDeviceFactoryForTesting takes the built-in (PLATFORM) path of the device
// facts. It has no thread: the test pumps periods (as snd::mock::NullOutputDevice), publishes facts
// and posts events from whatever thread it likes (an "OS notification thread").
//
//   FakeDeviceSetup setup;
//   setup.publishAtOpen = true; setup.atOpen.kind = SND_DEVICE_KIND_HEADPHONES; ...
//   ScopedFakeFactory f(&setup);          // installs FakePlatformDevice::Create, removes it at scope end
//   snd_create(&cfg /* output.device NULL, output_kind PLATFORM */, ...);
//   setup.created->Publish(info); setup.created->Emit(snd::DeviceEventKind::Changed, 0, 0, 0);
#ifndef SND_API_TEST_FAKE_PLATFORM_DEVICE_HPP
#define SND_API_TEST_FAKE_PLATFORM_DEVICE_HPP

#include <atomic>
#include <cstdint>
#include <new>
#include <vector>

#include "snd/api/compose.hpp"
#include "snd/ext/allocator.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/platform/platform_output_device.hpp"

namespace apitest {

class FakePlatformDevice;

// What the factory builds the next device with; it stores the device it made in `created`.
struct FakeDeviceSetup {
  bool publishAtOpen = false;
  snd::platform::DeviceInfo atOpen{};
  double latencySeconds = 0.010;
  std::uint32_t periodFrames = 256;
  snd::platform::OutputBackend backend = snd::platform::OutputBackend::Alsa;
  std::atomic<FakePlatformDevice*> created{nullptr};
  std::atomic<std::uint32_t> made{0};
};

class FakePlatformDevice final : public snd::platform::PlatformOutputDevice {
 public:
  explicit FakePlatformDevice(FakeDeviceSetup* setup) noexcept : setup_(setup), backend_(setup->backend) {
    latency_.store(setup->latencySeconds);
    period_ = setup->periodFrames;
  }
  ~FakePlatformDevice() override = default;

  // OutputDeviceFactory (snd/api/compose.hpp): `user` is a FakeDeviceSetup.
  static snd::platform::PlatformOutputDevice* Create(void* user, snd::IAllocator& allocator) noexcept {
    auto* setup = static_cast<FakeDeviceSetup*>(user);
    void* mem = allocator.Allocate(sizeof(FakePlatformDevice), alignof(FakePlatformDevice), snd::MemTag::Misc);
    if (mem == nullptr) return nullptr;
    auto* d = new (mem) FakePlatformDevice(setup);
    setup->created.store(d);
    setup->made.fetch_add(1u);
    return d;
  }

  snd::platform::OutputBackend Backend() const noexcept override { return backend_; }

  bool Open(const snd::DeviceDesc& desc, snd::DeviceCallback cb, void* user) override {
    if (open_ || cb == nullptr) return false;
    rate_.store(desc.sample_rate != 0u ? desc.sample_rate : 48000u);
    channels_.store(desc.channels != 0u ? desc.channels : 2u);
    if (desc.period_frames != 0u) period_ = desc.period_frames;
    cb_ = cb;
    cbUser_ = user;
    open_ = true;
    if (setup_->publishAtOpen) PublishDeviceInfo(setup_->atOpen);  // after the open succeeded (S2)
    return true;
  }
  bool Start() override {
    if (!open_) return false;
    started_ = true;
    return true;
  }
  void Stop() override { started_ = false; }
  void Close() override {
    started_ = false;
    open_ = false;
    cb_ = nullptr;
  }
  std::uint32_t PeriodFrames() const override { return period_; }
  std::uint32_t SampleRate() const override { return rate_.load(); }
  std::uint32_t Channels() const override { return channels_.load(); }
  double OutputLatencySeconds() const override { return latency_.load(); }

  // --- test control ----------------------------------------------------------------------
  // Runs the device callback `periods` times (the calling thread is the "device thread").
  std::uint32_t Pump(std::uint32_t periods = 1) {
    if (!open_ || !started_ || cb_ == nullptr) return 0;
    const std::uint32_t ch = channels_.load();
    buf_.assign(static_cast<std::size_t>(period_) * ch, 0.0f);
    for (std::uint32_t p = 0; p < periods; ++p) {
      cb_(cbUser_, buf_.data(), period_, ch);
      framesPumped_ += period_;
    }
    return periods;
  }
  // PublishDeviceInfo (protected): true = differs from the last published info.
  bool Publish(const snd::platform::DeviceInfo& info) { return PublishDeviceInfo(info); }
  // Posts an event (PostEvent, protected). CHANGED first applies its non-zero channels / rate.
  void Emit(snd::DeviceEventKind kind, std::uint32_t channels = 0, std::uint32_t rate = 0, std::uint32_t period = 0) {
    if (kind == snd::DeviceEventKind::Changed) {
      if (channels != 0u) channels_.store(channels);
      if (rate != 0u) rate_.store(rate);
    }
    PostEvent(kind, channels != 0u ? channels : channels_.load(), rate != 0u ? rate : rate_.load(),
              period != 0u ? period : period_);
  }
  void SetLatencySeconds(double seconds) { latency_.store(seconds); }
  std::uint64_t FramesPumped() const { return framesPumped_; }

 private:
  FakeDeviceSetup* setup_;
  snd::platform::OutputBackend backend_;
  std::atomic<std::uint32_t> rate_{48000};
  std::atomic<std::uint32_t> channels_{2};
  std::atomic<double> latency_{0.010};
  std::uint32_t period_ = 256;
  snd::DeviceCallback cb_ = nullptr;
  void* cbUser_ = nullptr;
  bool open_ = false;
  bool started_ = false;
  std::uint64_t framesPumped_ = 0;
  std::vector<float> buf_;
};

// Installs FakePlatformDevice::Create for the scope; restores the platform factory at its end.
class ScopedFakeFactory {
 public:
  explicit ScopedFakeFactory(FakeDeviceSetup* setup) noexcept {
    snd::compose::SetOutputDeviceFactoryForTesting(&FakePlatformDevice::Create, setup);
  }
  ~ScopedFakeFactory() { snd::compose::SetOutputDeviceFactoryForTesting(nullptr, nullptr); }
  ScopedFakeFactory(const ScopedFakeFactory&) = delete;
  ScopedFakeFactory& operator=(const ScopedFakeFactory&) = delete;
};

}  // namespace apitest

#endif  // SND_API_TEST_FAKE_PLATFORM_DEVICE_HPP
