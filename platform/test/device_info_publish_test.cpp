// Built-in device-info accessor (seam S2, CONTRACTS.md D-226): PlatformOutputDevice::PublishDeviceInfo
// and CurrentDeviceInfo. A test subclass exposes the protected publisher (pattern of
// indep_audio_driver_test.cpp). The race test is meant for the [tsan] build: a writer alternates two
// infos while readers check that every read is one whole info, never a mix.
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "snd/base/allocator.hpp"
#include "snd/platform/clock.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/platform/output_device.hpp"
#include "snd/platform/platform_output_device.hpp"
#include "snd/test/rt_guard.hpp"
#include "snd/test/test.hpp"

using namespace snd::platform;

namespace {

class InfoDevice final : public PlatformOutputDevice {
 public:
  OutputBackend Backend() const noexcept override { return OutputBackend::SilentTimer; }
  bool Open(const snd::DeviceDesc&, snd::DeviceCallback, void*) override { return true; }
  bool Start() override { return true; }
  void Stop() override {}
  void Close() override {}
  std::uint32_t PeriodFrames() const override { return 256u; }
  std::uint32_t SampleRate() const override { return 48000u; }
  std::uint32_t Channels() const override { return 2u; }
  double OutputLatencySeconds() const override { return 0.0; }

  bool Publish(const DeviceInfo& info) { return PublishDeviceInfo(info); }
  void Emit(snd::DeviceEventKind k) { PostEvent(k, 2u, 48000u, 256u); }
  void SetRefreshMax(std::uint64_t ns) { statInfoRefreshMaxNs_.store(ns, std::memory_order_relaxed); }
};

DeviceInfo MakeInfo(std::uint32_t kind, const char* name) {
  DeviceInfo d;
  d.kind = kind;
  d.transport = kind + 1u;
  d.speakerMask = 0x3u;
  std::uint32_t flags = SanitizeDeviceName(name, std::strlen(name), d.name);
  d.flags = flags;
  return d;
}

bool IsZero(const DeviceInfo& d) {
  if (d.kind != 0u || d.transport != 0u || d.speakerMask != 0u || d.flags != 0u) return false;
  for (char c : d.name) {
    if (c != '\0') return false;
  }
  return true;
}

}  // namespace

SND_TEST(DeviceInfoPublish, NeverPublishedIsGenerationZeroAndZeros) {
  InfoDevice dev;
  DeviceInfo out = MakeInfo(SND_DEVICE_KIND_VIRTUAL, "junk");  // must be overwritten
  out.flags = 0xFFFFFFFFu;
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 0u);
  SND_CHECK(IsZero(out));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), 0u);
  SND_CHECK_EQ(dev.Stats().infoRefreshMaxNs, 0u);
  dev.SetRefreshMax(1234u);
  SND_CHECK_EQ(dev.Stats().infoRefreshMaxNs, 1234u);
}

SND_TEST(DeviceInfoPublish, IdenticalInfoIsNotRepublished) {
  InfoDevice dev;
  // Even an all-zero info is a first publish (generation 0 -> 1).
  SND_CHECK(dev.Publish(DeviceInfo{}));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), 1u);
  SND_CHECK(!dev.Publish(DeviceInfo{}));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), 1u);

  const DeviceInfo a = MakeInfo(SND_DEVICE_KIND_HEADPHONES, "Headphones");
  SND_CHECK(dev.Publish(a));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), 2u);
  SND_CHECK(!dev.Publish(a));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), 2u);
  DeviceInfo out;
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 2u);
  SND_CHECK(SameDeviceInfo(out, a));
  SND_CHECK_EQ(std::string(out.name), std::string("Headphones"));

  // One name byte differs (also a byte after the NUL): a change.
  DeviceInfo b = a;
  b.name[100] = 'x';
  SND_CHECK(dev.Publish(b));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 3u);
  SND_CHECK_EQ(out.name[100], 'x');
  b = a;
  b.name[0] = 'h';
  SND_CHECK(dev.Publish(b));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), 4u);
  // Each field on its own is a change.
  b = a;
  b.flags = SND_DEVICE_INFO_MULTIPLE_OUTPUTS;
  SND_CHECK(dev.Publish(b));
  b.speakerMask = 0x3Fu;
  SND_CHECK(dev.Publish(b));
  b.transport = SND_DEVICE_TRANSPORT_USB;
  SND_CHECK(dev.Publish(b));
  b.kind = SND_DEVICE_KIND_EXTERNAL_DAC;
  SND_CHECK(dev.Publish(b));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 8u);
  SND_CHECK(SameDeviceInfo(out, b));
  // Back to an earlier info is a change too (compared with the last one only).
  SND_CHECK(dev.Publish(a));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), 9u);
}

SND_TEST(DeviceInfoPublish, PublishThenPostKeepsTheOrderAndNeverDeadlocks) {
  // The listener runs under the event lock; publishing first and posting after it means a reader
  // woken by CHANGED (on another thread) already sees the new info.
  struct Seen {
    InfoDevice* dev = nullptr;
    std::atomic<std::uint32_t> genAtChanged{0};
  };
  InfoDevice dev;
  Seen seen;
  seen.dev = &dev;
  dev.SetEventListener(
      [](void* user, const snd::DeviceEvent* e) {
        auto* s = static_cast<Seen*>(user);
        if (e->kind == static_cast<std::uint32_t>(snd::DeviceEventKind::Changed)) {
          // Test only: the info lock is never held while the event lock is, so this nests safely.
          s->genAtChanged.store(s->dev->CurrentDeviceInfo(nullptr));
        }
      },
      &seen);
  SND_CHECK(dev.Publish(MakeInfo(SND_DEVICE_KIND_HDMI, "TV")));
  dev.Emit(snd::DeviceEventKind::Changed);
  SND_CHECK_EQ(seen.genAtChanged.load(), 1u);
  dev.SetEventListener(nullptr, nullptr);
}

SND_TEST(DeviceInfoPublish, PublishInsideAnRtScopeIsReported) {
  InfoDevice dev;
  snd::test::rt::Reset();
  {
    snd::test::rt::ExpectViolations expect;
    SND_RT_SCOPE();
    dev.Publish(MakeInfo(SND_DEVICE_KIND_SPEAKERS, "S"));
    DeviceInfo out;
    dev.CurrentDeviceInfo(&out);
  }
  SND_CHECK(snd::test::rt::Count(snd::rt::Violation::Lock) >= 2u);
}

SND_TEST(DeviceInfoPublish, ReadersNeverSeeAMixOfTwoInfos) {
  InfoDevice dev;
  const DeviceInfo a = MakeInfo(SND_DEVICE_KIND_HEADPHONES, "Alpha wired headphones");
  const DeviceInfo b = MakeInfo(SND_DEVICE_KIND_HDMI, "Beta television over HDMI");
  constexpr std::uint32_t kWrites = 100000u;
  std::atomic<bool> done{false};
  std::atomic<std::uint32_t> torn{0};
  std::atomic<std::uint32_t> backwards{0};
  std::atomic<std::uint64_t> reads{0};
  auto reader = [&]() {
    std::uint32_t lastGen = 0;
    DeviceInfo out;
    while (!done.load(std::memory_order_acquire)) {
      const std::uint32_t gen = dev.CurrentDeviceInfo(&out);
      if (gen < lastGen) backwards.fetch_add(1);
      lastGen = gen;
      const bool whole = gen == 0u ? IsZero(out)
                                   : (SameDeviceInfo(out, a) || SameDeviceInfo(out, b));
      // The generation also tells which one it is: odd = a, even = b.
      const bool matches = gen == 0u || SameDeviceInfo(out, (gen % 2u) == 1u ? a : b);
      if (!whole || !matches) torn.fetch_add(1);
      reads.fetch_add(1, std::memory_order_relaxed);
    }
  };
  std::vector<std::thread> readers;
  for (int i = 0; i < 3; ++i) readers.emplace_back(reader);
  std::uint32_t changed = 0;
  for (std::uint32_t i = 0; i < kWrites; ++i) changed += dev.Publish((i % 2u) == 0u ? a : b) ? 1u : 0u;
  done.store(true, std::memory_order_release);
  for (std::thread& t : readers) t.join();
  snd::test::Note("%llu reads during %u publishes", static_cast<unsigned long long>(reads.load()),
                  kWrites);
  SND_CHECK_EQ(changed, kWrites);
  SND_CHECK_EQ(dev.CurrentDeviceInfo(nullptr), kWrites);
  SND_CHECK_EQ(torn.load(), 0u);
  SND_CHECK_EQ(backwards.load(), 0u);
}

SND_TEST(DeviceInfoPublish, SilentAndManualDevicesNeverPublish) {
  for (OutputBackend backend : {OutputBackend::SilentTimer, OutputBackend::Manual}) {
    PlatformOutputDevice* d = CreateOutputDevice(backend, snd::base::DefaultAllocator());
    SND_REQUIRE(d != nullptr);
    struct Feed {
      static void Cb(void*, float* out, std::uint32_t frames, std::uint32_t channels) {
        std::memset(out, 0, sizeof(float) * frames * channels);
      }
    };
    SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Feed::Cb, nullptr));
    SND_REQUIRE(d->Start());
    SleepFor(20000000ull);
    DeviceInfo out;
    SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 0u);
    SND_CHECK(IsZero(out));
    d->Close();
    SND_CHECK_EQ(d->CurrentDeviceInfo(nullptr), 0u);
    DestroyOutputDevice(d, snd::base::DefaultAllocator());
  }
}
