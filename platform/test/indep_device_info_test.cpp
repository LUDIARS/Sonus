// Independent tests of the built-in device-info accessor (seam S2, CONTRACTS.md D-226, WP-02 design 5
// and 6), written from FINAL.md and the brief, not from the implementation:
//  - CurrentDeviceInfo: any thread; copies the latest published info; returns its generation, 0 =
//    never published (and then *out is all zero);
//  - PublishDeviceInfo: non-RT; true and generation + 1 only when the info differs (SameDeviceInfo);
//  - backends without OS facts (silent timer, manual) never publish;
//  - ALSA: publish only after a successful open / re-open, before the CHANGED that announces it; a
//    failed open publishes nothing and a failed re-open keeps the last info; no extra CHANGED.
// The ALSA part uses private configurations (null and file plugins, no sound card) and, for the
// system "null" PCM and a missing hw card, /usr/share/alsa; it reports a skip in the log when
// libasound cannot open them.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "snd/base/allocator.hpp"
#include "snd/internal/rt_check.hpp"
#include "snd/platform/clock.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/platform/manual_output_device.hpp"
#include "snd/platform/output_device.hpp"
#include "snd/platform/platform_output_device.hpp"
#include "snd/test/rt_guard.hpp"
#include "snd/test/test.hpp"

#if defined(SND_PLATFORM_HAVE_ALSA) && defined(__linux__)
#include <signal.h>
#include <stdlib.h>
#endif

using namespace snd::platform;

namespace {

// A backend stand-in that exposes the protected publisher.
class PubDevice final : public PlatformOutputDevice {
 public:
  OutputBackend Backend() const noexcept override { return OutputBackend::Manual; }
  bool Open(const snd::DeviceDesc&, snd::DeviceCallback, void*) override { return true; }
  bool Start() override { return true; }
  void Stop() override {}
  void Close() override {}
  std::uint32_t PeriodFrames() const override { return 256; }
  std::uint32_t SampleRate() const override { return 48000; }
  std::uint32_t Channels() const override { return 2; }
  double OutputLatencySeconds() const override { return 0.0; }
  bool Publish(const DeviceInfo& d) noexcept { return PublishDeviceInfo(d); }
};

DeviceInfo Info(std::uint32_t kind, std::uint32_t transport, std::uint32_t mask, std::uint32_t flags, const char* name) {
  DeviceInfo d;
  d.kind = kind;
  d.transport = transport;
  d.speakerMask = mask;
  d.flags = flags;
  std::memcpy(d.name, name, std::strlen(name));
  return d;
}

bool AllZero(const DeviceInfo& d) {
  const auto* p = reinterpret_cast<const unsigned char*>(&d);
  for (std::size_t i = 0; i < sizeof d; ++i) {
    if (p[i] != 0u) return false;
  }
  return true;
}

bool Equal(const DeviceInfo& a, const DeviceInfo& b) {
  return a.kind == b.kind && a.transport == b.transport && a.speakerMask == b.speakerMask && a.flags == b.flags &&
         std::memcmp(a.name, b.name, sizeof a.name) == 0;
}

DeviceInfo Garbage() {
  DeviceInfo d;
  std::memset(static_cast<void*>(&d), 0xA5, sizeof d);
  return d;
}

}  // namespace

SND_TEST(IndepDeviceInfo, NeverPublishedIsGenerationZeroAndZeros) {
  PubDevice dev;
  DeviceInfo out = Garbage();
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 0u);
  SND_CHECK(AllZero(out));
  // Repeated reads do not change anything.
  out = Garbage();
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 0u);
  SND_CHECK(AllZero(out));
}

SND_TEST(IndepDeviceInfo, GenerationRules) {
  PubDevice dev;
  // The first publish counts even when the info is all zero (unknown is a fact too).
  SND_CHECK(dev.Publish(DeviceInfo{}));
  DeviceInfo out = Garbage();
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 1u);
  SND_CHECK(AllZero(out));
  SND_CHECK(!dev.Publish(DeviceInfo{}));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 1u);

  const DeviceInfo a = Info(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, 0u, "TV");
  SND_CHECK(dev.Publish(a));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 2u);
  SND_CHECK(Equal(out, a));
  for (int i = 0; i < 5; ++i) SND_CHECK(!dev.Publish(a));  // identical: no change
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), 2u);

  // Each field, and each name byte (also after the NUL), is a change on its own.
  std::uint32_t gen = 2;
  DeviceInfo b = a;
  b.kind = SND_DEVICE_KIND_SPEAKERS;
  SND_CHECK(dev.Publish(b));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), ++gen);
  b.transport = SND_DEVICE_TRANSPORT_USB;
  SND_CHECK(dev.Publish(b));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), ++gen);
  b.speakerMask = 0x3u;
  SND_CHECK(dev.Publish(b));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), ++gen);
  b.flags = kDeviceInfoMaskUndefined;
  SND_CHECK(dev.Publish(b));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), ++gen);
  for (std::uint32_t i = 0; i < SND_DEVICE_NAME_BYTES; ++i) {
    b.name[i] = static_cast<char>(b.name[i] + 1);
    SND_CHECK(dev.Publish(b));
    SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), ++gen);
    SND_CHECK(Equal(out, b));
  }
  // Going back to an earlier info is a change too (no history, only "the last one").
  SND_CHECK(dev.Publish(a));
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), ++gen);
  SND_CHECK(Equal(out, a));
}

SND_TEST(IndepDeviceInfo, BuiltinSilentDevicesNeverPublish) {
  auto& al = snd::base::DefaultAllocator();
  {
    ManualOutputDevice m(al);
    struct Cb {
      static void Fn(void*, float*, std::uint32_t, std::uint32_t) {}
    };
    SND_REQUIRE(m.Open(snd::DeviceDesc{48000, 2, 256, 0}, &Cb::Fn, nullptr));
    DeviceInfo out = Garbage();
    SND_CHECK_EQ(m.CurrentDeviceInfo(&out), 0u);
    SND_CHECK(AllZero(out));
    m.Close();
  }
  for (OutputBackend b : {OutputBackend::SilentTimer, OutputBackend::Manual}) {
    OutputDeviceOptions o;
    o.realtimeThread = false;
    PlatformOutputDevice* d = CreateOutputDevice(b, al, &o);
    SND_REQUIRE(d != nullptr);
    struct Cb {
      static void Fn(void*, float* out, std::uint32_t n, std::uint32_t ch) { std::memset(out, 0, sizeof(float) * n * ch); }
    };
    SND_CHECK(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Cb::Fn, nullptr));
    if (b == OutputBackend::SilentTimer) {
      SND_CHECK(d->Start());
      SleepFor(20000000ull);
      d->Stop();
    }
    DeviceInfo out = Garbage();
    SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 0u);
    SND_CHECK(AllZero(out));
    d->Close();
    DestroyOutputDevice(d, al);
  }
}

SND_TEST(IndepDeviceInfo, PublishAndReadInsideRtScopeAreReported) {
  if (!snd::rt::kEnabled) {
    snd::test::Note("RT checks compiled out: nothing to observe");
    return;
  }
  PubDevice dev;
  snd::test::rt::Reset();
  {
    snd::test::rt::ExpectViolations expect;
    SND_RT_SCOPE();
    dev.Publish(Info(1, 1, 0, 0, "x"));
  }
  SND_CHECK(snd::test::rt::Count(snd::rt::Violation::Lock) >= 1u);
  snd::test::rt::Reset();
  {
    snd::test::rt::ExpectViolations expect;
    SND_RT_SCOPE();
    DeviceInfo out;
    dev.CurrentDeviceInfo(&out);
  }
  SND_CHECK(snd::test::rt::Count(snd::rt::Violation::Lock) >= 1u);
  snd::test::rt::Reset();
  // Outside an RT scope nothing is recorded.
  dev.Publish(Info(2, 1, 0, 0, "y"));
  DeviceInfo out;
  dev.CurrentDeviceInfo(&out);
  SND_CHECK_EQ(snd::test::rt::UnexpectedTotal(), 0u);
}

// One writer alternates two infos that differ in every field and in all 128 name bytes; several
// readers check that every copy is one of the two whole (never a mix) and that generations never go
// back. Meaningful under the thread sanitizer.
SND_TEST(IndepDeviceInfo, ConcurrentReadersSeeWholeInfos) {
  PubDevice dev;
  DeviceInfo a = Info(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, 0x3u, SND_DEVICE_INFO_NAME_REPLACED, "");
  DeviceInfo b = Info(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x63Fu, SND_DEVICE_INFO_NAME_TRUNCATED, "");
  std::memset(a.name, 'a', 127);
  std::memset(b.name, 'b', 127);
  constexpr std::uint32_t kWrites = 100000;
  std::atomic<bool> done{false};
  std::atomic<std::uint32_t> torn{0}, backwards{0}, reads{0};
  auto reader = [&]() {
    std::uint32_t last = 0;
    while (!done.load(std::memory_order_acquire)) {
      DeviceInfo out;
      const std::uint32_t g = dev.CurrentDeviceInfo(&out);
      if (g < last) backwards.fetch_add(1);
      last = g;
      if (g == 0u ? !AllZero(out) : !(Equal(out, a) || Equal(out, b))) torn.fetch_add(1);
      // Generation parity matches the writer's order: odd = a, even = b.
      if (g != 0u && ((g & 1u) == 1u) != Equal(out, a)) torn.fetch_add(1);
      reads.fetch_add(1, std::memory_order_relaxed);
    }
  };
  std::vector<std::thread> readers;
  for (int i = 0; i < 3; ++i) readers.emplace_back(reader);
  std::uint32_t changed = 0;
  for (std::uint32_t i = 0; i < kWrites; ++i) changed += dev.Publish((i & 1u) == 0u ? a : b) ? 1u : 0u;
  done.store(true, std::memory_order_release);
  for (std::thread& t : readers) t.join();
  DeviceInfo out;
  SND_CHECK_EQ(changed, kWrites);
  SND_CHECK_EQ(dev.CurrentDeviceInfo(&out), kWrites);
  SND_CHECK(Equal(out, b));
  SND_CHECK_EQ(torn.load(), 0u);
  SND_CHECK_EQ(backwards.load(), 0u);
  snd::test::Note("%u reads", reads.load());
}

// Several writers: the generation counts exactly the publishes that reported a change, and the final
// info is the one of the last change.
SND_TEST(IndepDeviceInfo, ConcurrentWritersCountChanges) {
  PubDevice dev;
  constexpr int kThreads = 4;
  constexpr std::uint32_t kEach = 20000;
  std::atomic<std::uint32_t> changes{0};
  std::vector<std::thread> ts;
  for (int t = 0; t < kThreads; ++t) {
    ts.emplace_back([&, t]() {
      std::uint32_t mine = 0;
      for (std::uint32_t i = 0; i < kEach; ++i) {
        // Values shared between threads, so that many publishes are repeats.
        const DeviceInfo d = Info((i + static_cast<std::uint32_t>(t)) % 3u, 0, 0, 0, (i % 2u) != 0u ? "x" : "y");
        mine += dev.Publish(d) ? 1u : 0u;
        DeviceInfo out;
        dev.CurrentDeviceInfo(&out);
      }
      changes.fetch_add(mine);
    });
  }
  for (std::thread& th : ts) th.join();
  DeviceInfo out;
  const std::uint32_t g = dev.CurrentDeviceInfo(&out);
  SND_CHECK_EQ(g, changes.load());
  SND_CHECK(g >= 1u && g <= kThreads * kEach);
  SND_CHECK(out.kind < 3u);
}

// ============================================================================================
// ALSA backend (Linux, libasound)
// ============================================================================================

#if defined(SND_PLATFORM_HAVE_ALSA) && defined(__linux__)

namespace {

struct Source {
  std::atomic<std::uint64_t> calls{0};
  static void Cb(void* u, float* out, std::uint32_t n, std::uint32_t ch) {
    std::memset(out, 0, sizeof(float) * n * ch);
    static_cast<Source*>(u)->calls.fetch_add(1);
  }
};

OutputDeviceOptions Opts(const char* name, const char* config) {
  OutputDeviceOptions o;
  o.deviceName = name;
  o.alsaConfig = config;
  o.realtimeThread = false;
  o.reopenIntervalMs = 30;
  return o;
}

bool WaitCalls(const Source& s, std::uint64_t n) {
  const std::uint64_t deadline = MonotonicNanoseconds() + 5000000000ull;
  while (s.calls.load() < n && MonotonicNanoseconds() < deadline) SleepFor(500000);
  return s.calls.load() >= n;
}

// Counts events; at every CHANGED also checks that the info was already published (S2: before the
// CHANGED that announces it).
struct EvLog {
  PlatformOutputDevice* dev = nullptr;
  std::atomic<std::uint32_t> lost{0}, changed{0}, changedWithoutLost{0}, changedUnpublished{0};
  static void Fn(void* u, const snd::DeviceEvent* e) {
    auto* s = static_cast<EvLog*>(u);
    if (e->kind == SND_DEVICE_EVENT_LOST) {
      s->lost.fetch_add(1);
    } else if (e->kind == SND_DEVICE_EVENT_CHANGED) {
      if (s->changed.load() >= s->lost.load()) s->changedWithoutLost.fetch_add(1);
      s->changed.fetch_add(1);
      DeviceInfo out;
      if (s->dev->CurrentDeviceInfo(&out) == 0u) s->changedUnpublished.fetch_add(1);
    }
  }
};

bool AlsaNullUsable() {
  OutputDeviceOptions o = Opts("dinull", "pcm.dinull { type null }");
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  if (d == nullptr) return false;
  Source s;
  const bool ok = d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s);
  d->Close();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
  return ok;
}

}  // namespace

SND_TEST(IndepDeviceInfoAlsa, PrivateNullPcmPublishesUnknownWithPcmName) {
  if (!AlsaNullUsable()) {
    snd::test::Note("SKIP: libasound cannot open a private null PCM");
    return;
  }
  OutputDeviceOptions o = Opts("dinull", "pcm.dinull { type null }");
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  DeviceInfo out = Garbage();
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 0u);  // before Open
  SND_CHECK(AllZero(out));
  Source s;
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s));
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  SND_CHECK(Equal(out, Info(0, 0, 0, 0, "dinull")));
  SND_REQUIRE(d->Start());
  SND_CHECK(WaitCalls(s, 10));
  d->Stop();
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  // Close and open again: the same facts, so no new generation.
  d->Close();
  SND_REQUIRE(d->Open(snd::DeviceDesc{44100, 1, 128, 0}, &Source::Cb, &s));
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  SND_CHECK(Equal(out, Info(0, 0, 0, 0, "dinull")));
  d->Close();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

SND_TEST(IndepDeviceInfoAlsa, FailedOpenPublishesNothing) {
  if (!AlsaNullUsable()) {
    snd::test::Note("SKIP: libasound cannot open a private null PCM");
    return;
  }
  struct Case {
    const char* name;
    const char* config;
  } cases[] = {
      {"nosuchpcm", "pcm.dinull { type null }"},           // name not in the private config
      {"dibroken", "pcm.dibroken { type nosuchplugin }"},  // unknown plugin
      {"hw:63,0", nullptr},                                // a card that does not exist (system config)
      {"hw:CARD=NoSuchCard,DEV=0", nullptr},
      {"hdmi:CARD=NoSuchCard,DEV=0", nullptr},
  };
  for (const Case& c : cases) {
    OutputDeviceOptions o = Opts(c.name, c.config);
    PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
    SND_REQUIRE(d != nullptr);
    EvLog ev;
    ev.dev = d;
    d->SetEventListener(&EvLog::Fn, &ev);
    Source s;
    for (int attempt = 0; attempt < 3; ++attempt) {
      SND_CHECK_MSG(!d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s), "'%s' opened", c.name);
      DeviceInfo out = Garbage();
      SND_CHECK_MSG(d->CurrentDeviceInfo(&out) == 0u, "'%s' published after a failed open", c.name);
      SND_CHECK(AllZero(out));
    }
    SND_CHECK_EQ(ev.changed.load(), 0u);
    d->SetEventListener(nullptr, nullptr);
    DestroyOutputDevice(d, snd::base::DefaultAllocator());
  }
}

SND_TEST(IndepDeviceInfoAlsa, SystemNullPcmIsUnknownWithItsName) {
  // The system configuration's "null" PCM: not private, no card, no row -> UNKNOWN, name "null".
  OutputDeviceOptions o = Opts("null", nullptr);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  Source s;
  if (!d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s)) {
    snd::test::Note("SKIP: the system configuration has no 'null' PCM");
    DestroyOutputDevice(d, snd::base::DefaultAllocator());
    return;
  }
  DeviceInfo out;
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  SND_CHECK(Equal(out, Info(0, 0, 0, 0, "null")));
  d->Close();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

// Loss and successful re-open (the pipe of indep_alsa_test): the info stays at generation 1, every
// CHANGED follows a LOST and comes after the publish; readers on other threads see whole infos.
SND_TEST(IndepDeviceInfoAlsa, ReopenKeepsGenerationAndPostsNoSpuriousChanged) {
  if (!AlsaNullUsable()) {
    snd::test::Note("SKIP: libasound cannot open a private null PCM");
    return;
  }
  signal(SIGPIPE, SIG_IGN);
  const char* cfg =
      "pcm.dinull { type null } "
      "pcm.dipipe { type file slave.pcm \"dinull\" file \"|head -c 60000 >/dev/null\" format \"raw\" }";
  OutputDeviceOptions o = Opts("dipipe", cfg);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  EvLog ev;
  ev.dev = d;
  d->SetEventListener(&EvLog::Fn, &ev);
  Source s;
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s));
  const DeviceInfo want = Info(0, 0, 0, 0, "dipipe");
  std::atomic<bool> done{false};
  std::atomic<std::uint32_t> bad{0};
  std::thread reader([&]() {
    while (!done.load()) {
      DeviceInfo out;
      if (d->CurrentDeviceInfo(&out) != 1u || !Equal(out, want)) bad.fetch_add(1);
      SleepFor(100000);
    }
  });
  SND_REQUIRE(d->Start());
  const std::uint64_t deadline = MonotonicNanoseconds() + 5000000000ull;
  while (ev.changed.load() < 3u && MonotonicNanoseconds() < deadline) SleepFor(1000000);
  d->Stop();
  done.store(true);
  reader.join();
  const DeviceStats st = d->Stats();
  snd::test::Note("lost %u changed %u reopens %llu", ev.lost.load(), ev.changed.load(),
                  static_cast<unsigned long long>(st.reopens));
  SND_CHECK(ev.changed.load() >= 3u);
  SND_CHECK_EQ(ev.changedWithoutLost.load(), 0u);
  SND_CHECK_EQ(ev.changedUnpublished.load(), 0u);
  SND_CHECK_EQ(st.reopens, static_cast<std::uint64_t>(ev.changed.load()));
  SND_CHECK_EQ(bad.load(), 0u);
  DeviceInfo out;
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  SND_CHECK(Equal(out, want));
  d->Close();
  d->SetEventListener(nullptr, nullptr);
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

// Loss and FAILING re-opens. The pipe of the test above makes the write fail (LOST); the slave of the
// file plugin comes from an environment variable that libasound reads at every open (@func getenv in
// the PCM's argument default), and the test points it at a PCM that does not exist once the first
// open has succeeded: every re-open then fails. The info of the last successful open stays at
// generation 1, and no CHANGED is posted.
SND_TEST(IndepDeviceInfoAlsa, FailedReopenKeepsLastInfo) {
  if (!AlsaNullUsable()) {
    snd::test::Note("SKIP: libasound cannot open a private null PCM");
    return;
  }
  signal(SIGPIPE, SIG_IGN);
  const char* cfg =
      "pcm.dinull { type null } "
      "pcm.difail { @args [ S ] @args.S { type string default { @func getenv vars [ SND_INDEP_DEVINFO_SLAVE ] "
      "default \"dinull\" } } type file slave.pcm $S file \"|head -c 60000 >/dev/null\" format \"raw\" }";
  setenv("SND_INDEP_DEVINFO_SLAVE", "dinull", 1);
  OutputDeviceOptions o = Opts("difail", cfg);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  EvLog ev;
  ev.dev = d;
  d->SetEventListener(&EvLog::Fn, &ev);
  Source s;
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s));
  const DeviceInfo want = Info(0, 0, 0, 0, "difail");
  DeviceInfo out;
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  SND_CHECK(Equal(out, want));
  // From now on the PCM cannot be opened (set before Start: no device thread reads the environment).
  setenv("SND_INDEP_DEVINFO_SLAVE", "dimissing", 1);
  SND_REQUIRE(d->Start());
  const std::uint64_t deadline = MonotonicNanoseconds() + 5000000000ull;
  while (ev.lost.load() < 1u && MonotonicNanoseconds() < deadline) SleepFor(1000000);
  SleepFor(300000000ull);  // about ten re-open attempts at 30 ms
  d->Stop();
  const DeviceStats st = d->Stats();
  snd::test::Note("lost %u changed %u reopens %llu", ev.lost.load(), ev.changed.load(),
                  static_cast<unsigned long long>(st.reopens));
  SND_CHECK(ev.lost.load() >= 1u);
  SND_CHECK_EQ(ev.changed.load(), 0u);
  SND_CHECK_EQ(st.reopens, 0u);
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  SND_CHECK(Equal(out, want));
  d->Close();
  // A fresh Open on the same object also fails and publishes nothing new.
  SND_CHECK(!d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s));
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  SND_CHECK(Equal(out, want));
  // And once the PCM exists again, the same facts: still generation 1.
  setenv("SND_INDEP_DEVINFO_SLAVE", "dinull", 1);
  SND_CHECK(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Source::Cb, &s));
  SND_CHECK_EQ(d->CurrentDeviceInfo(&out), 1u);
  d->Close();
  unsetenv("SND_INDEP_DEVINFO_SLAVE");
  d->SetEventListener(nullptr, nullptr);
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

#endif  // SND_PLATFORM_HAVE_ALSA && __linux__
