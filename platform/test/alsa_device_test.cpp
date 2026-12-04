// ALSA backend (CONTRACTS.md D-62..D-64) without a sound card: the PCMs are
// defined in a private configuration (OutputDeviceOptions::alsaConfig ->
// snd_pcm_open_lconf), so neither /usr/share/alsa nor ~/.asoundrc is used.
//   null     discards, never blocks (the device thread runs as fast as it can)
//   file     writes what it receives to a file, then passes it to null:
//            the test reads the file back and checks every sample.
//   linear   accepts integer formats only: forces the S32 conversion path.
// main() (alsa_test_main.cpp) exits with 77 (CTest SKIP) when the null PCM
// cannot be opened (libasound without the null / file plugins).
#include <unistd.h>

#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "snd/base/allocator.hpp"
#include "snd/platform/audio_driver.hpp"
#include "snd/platform/clock.hpp"
#include "snd/platform/cpu.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/platform/output_device.hpp"
#include "linux/alsa_endpoint_info.hpp"
#include "snd/test/rt_guard.hpp"
#include "snd/test/test.hpp"

using namespace snd::platform;

namespace {

constexpr const char* kNullConfig = "pcm.sndnull { type null }";

struct TempFile {
  char path[64];
  TempFile() noexcept {
    std::snprintf(path, sizeof(path), "/tmp/snd-alsa-test-%d-XXXXXX", static_cast<int>(getpid()));
    const int fd = mkstemp(path);
    if (fd >= 0) close(fd);
  }
  ~TempFile() { std::remove(path); }
  std::vector<unsigned char> Read() const {
    std::vector<unsigned char> data;
    FILE* f = std::fopen(path, "rb");
    if (f == nullptr) return data;
    unsigned char buf[4096];
    std::size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) data.insert(data.end(), buf, buf + n);
    std::fclose(f);
    return data;
  }
};

struct Ramp {
  std::atomic<std::uint64_t> frames{0};
  std::atomic<std::uint64_t> calls{0};
  std::atomic<std::uint32_t> lastFrames{0};
  std::atomic<std::uint32_t> lastChannels{0};
  std::atomic<bool> ftz{true};
  std::atomic<bool> rt{true};
  std::atomic<int> misuse{0};  // > 0: call Stop()/Close() from the callback
  snd::IOutputDevice* device = nullptr;
  // Frame n, channel c -> (n + 1) / 2^20 * (c + 1): exact in float, < 1 for 2^19 frames.
  static float Value(std::uint64_t frame, std::uint32_t c) {
    return static_cast<float>((frame + 1u) % (1u << 19)) / 1048576.0f * static_cast<float>(c + 1u);
  }
  static void Callback(void* user, float* out, std::uint32_t frames, std::uint32_t channels) {
    auto* self = static_cast<Ramp*>(user);
    if (GetCpuFeatures().denormalControl && !FlushDenormalsEnabled()) self->ftz.store(false);
    if (snd::rt::kEnabled && !snd::rt::InRtScope()) self->rt.store(false);
    if (self->misuse.load() > 0) {
      self->misuse.fetch_sub(1);
      self->device->Stop();
      self->device->Close();
    }
    const std::uint64_t base = self->frames.load(std::memory_order_relaxed);
    for (std::uint32_t f = 0; f < frames; ++f) {
      for (std::uint32_t c = 0; c < channels; ++c) out[f * channels + c] = Value(base + f, c);
    }
    self->frames.store(base + frames, std::memory_order_relaxed);
    self->lastFrames.store(frames);
    self->lastChannels.store(channels);
    self->calls.fetch_add(1);
  }
};

bool WaitCalls(const Ramp& r, std::uint64_t n) {
  const std::uint64_t deadline = MonotonicNanoseconds() + 5000000000ull;
  while (r.calls.load() < n && MonotonicNanoseconds() < deadline) SleepFor(1000000);
  return r.calls.load() >= n;
}

OutputDeviceOptions Options(const char* name, const char* config) {
  OutputDeviceOptions o;
  o.deviceName = name;
  o.alsaConfig = config;
  o.realtimeThread = false;
  return o;
}

}  // namespace

// Used by main() to decide SKIP.
bool AlsaNullPcmUsable() {
  OutputDeviceOptions o = Options("sndnull", kNullConfig);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  if (d == nullptr) return false;
  Ramp r;
  const bool ok = d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r);
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
  return ok;
}

SND_TEST(Alsa, BackendIsCompiledAndDefault) {
  SND_CHECK(OutputBackendAvailable(OutputBackend::Alsa));
  SND_CHECK_EQ(ResolveOutputBackend(OutputBackend::Default), OutputBackend::Alsa);
  SND_CHECK(!OutputBackendAvailable(OutputBackend::Wasapi));
  SND_CHECK(!OutputBackendAvailable(OutputBackend::CoreAudio));
  SND_CHECK(CreateOutputDevice(OutputBackend::Wasapi, snd::base::DefaultAllocator()) == nullptr);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Default, snd::base::DefaultAllocator());
  SND_REQUIRE(d != nullptr);
  SND_CHECK_EQ(d->Backend(), OutputBackend::Alsa);
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

SND_TEST(Alsa, NegotiatesRequestedAndDefaultFormat) {
  snd::base::AccountingAllocator acc(snd::base::DefaultAllocator());
  OutputDeviceOptions o = Options("sndnull", kNullConfig);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, acc, &o);
  SND_REQUIRE(d != nullptr);
  Ramp r;
  SND_REQUIRE(d->Open(snd::DeviceDesc{0, 0, 0, 0}, &Ramp::Callback, &r));
  SND_CHECK_EQ(d->SampleRate(), 48000u);
  SND_CHECK_EQ(d->Channels(), 2u);
  SND_CHECK(d->PeriodFrames() > 0u && d->PeriodFrames() <= 1024u);
  SND_CHECK(d->OutputLatencySeconds() > 0.0 && d->OutputLatencySeconds() < 0.5);
  SND_CHECK(!d->Open(snd::DeviceDesc{}, &Ramp::Callback, &r));  // already open
  d->Close();
  SND_REQUIRE(d->Open(snd::DeviceDesc{44100, 6, 512, 0}, &Ramp::Callback, &r));
  SND_CHECK_EQ(d->SampleRate(), 44100u);
  SND_CHECK_EQ(d->Channels(), 6u);
  snd::test::Note("44100/6/512 -> period %u, latency %.2f ms", d->PeriodFrames(), d->OutputLatencySeconds() * 1e3);
  d->Close();
  SND_CHECK(!d->Open(snd::DeviceDesc{48000, SND_MAX_CHANNELS + 1u, 256, 0}, &Ramp::Callback, &r));
  SND_CHECK(!d->Open(snd::DeviceDesc{}, nullptr, &r));
  DestroyOutputDevice(d, acc);
  SND_CHECK_EQ(acc.TotalUsed(), 0u);
}

SND_TEST(Alsa, UnknownPcmFailsCleanly) {
  snd::base::AccountingAllocator acc(snd::base::DefaultAllocator());
  {
    OutputDeviceOptions o = Options("does-not-exist", kNullConfig);
    PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, acc, &o);
    SND_REQUIRE(d != nullptr);
    Ramp r;
    SND_CHECK(!d->Open(snd::DeviceDesc{}, &Ramp::Callback, &r));
    SND_CHECK(!d->Start());
    d->Stop();
    d->Close();
    DestroyOutputDevice(d, acc);
  }
  {
    OutputDeviceOptions o = Options("sndnull", "this is { not valid");
    PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, acc, &o);
    SND_REQUIRE(d != nullptr);
    Ramp r;
    SND_CHECK(!d->Open(snd::DeviceDesc{}, &Ramp::Callback, &r));
    DestroyOutputDevice(d, acc);
  }
  SND_CHECK_EQ(acc.TotalUsed(), 0u);
}

// The file plugin records exactly what the device thread wrote: the silent
// prefill (one buffer) followed by every frame the callback produced, in order.
SND_TEST(Alsa, FilePluginReceivesExactlyTheCallbackFrames) {
  TempFile tmp;
  char config[512];
  std::snprintf(config, sizeof(config),
                "pcm.sndnull { type null } "
                "pcm.sndfile { type file slave.pcm \"sndnull\" file \"%s\" format \"raw\" }",
                tmp.path);
  OutputDeviceOptions o = Options("sndfile", config);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  Ramp r;
  r.device = d;
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
  const std::uint32_t period = d->PeriodFrames();
  SND_REQUIRE(d->Start());
  SND_REQUIRE(WaitCalls(r, 40));
  d->Stop();
  const std::uint64_t calls = r.calls.load();
  SND_CHECK(r.ftz.load());
  SND_CHECK(r.rt.load());
  SND_CHECK_EQ(r.lastFrames.load(), period);
  SND_CHECK_EQ(r.lastChannels.load(), 2u);
  const DeviceStats st = d->Stats();
  SND_CHECK_EQ(st.callbacks, calls);
  SND_CHECK_EQ(st.framesDelivered, calls * period);
  SND_CHECK_EQ(st.xruns, 0u);
  OutputClockSample clock;
  SND_CHECK(d->OutputClock(&clock));
  SND_CHECK_EQ(clock.sampleRate, 48000u);
  SND_CHECK(clock.framesPlayed <= clock.framesWritten);
  d->Close();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());

  const std::vector<unsigned char> bytes = tmp.Read();
  SND_REQUIRE(bytes.size() % 8u == 0u);
  const std::size_t frames = bytes.size() / 8u;
  std::vector<float> data(frames * 2u);
  std::memcpy(data.data(), bytes.data(), bytes.size());
  // Leading silence (prefill), then the ramp from frame 0.
  std::size_t lead = 0;
  while (lead < frames && data[lead * 2] == 0.0f) ++lead;
  snd::test::Note("file: %zu frames, %zu silent prefill, %llu callbacks of %u", frames, lead,
                  static_cast<unsigned long long>(calls), period);
  SND_CHECK(lead > 0u && lead % period == 0u);
  SND_CHECK_EQ(frames - lead, static_cast<std::size_t>(calls) * period);
  bool exact = true;
  for (std::size_t f = lead; f < frames; ++f) {
    exact = exact && data[f * 2] == Ramp::Value(f - lead, 0) && data[f * 2 + 1] == Ramp::Value(f - lead, 1);
  }
  SND_CHECK(exact);
}

// A PCM that only takes integer formats: the device negotiates S32 and
// converts on the device thread; the slave stores S16 (ALSA keeps the top 16 bits).
SND_TEST(Alsa, IntegerOnlyDeviceGetsConvertedSamples) {
  TempFile tmp;
  char config[640];
  std::snprintf(config, sizeof(config),
                "pcm.sndnull { type null } "
                "pcm.sndfile { type file slave.pcm \"sndnull\" file \"%s\" format \"raw\" } "
                "pcm.sndint { type linear slave { pcm \"sndfile\" format S16_LE } }",
                tmp.path);
  OutputDeviceOptions o = Options("sndint", config);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  Ramp r;
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 1, 128, 0}, &Ramp::Callback, &r));
  SND_REQUIRE(d->Start());
  SND_REQUIRE(WaitCalls(r, 20));
  d->Stop();
  const std::uint64_t calls = r.calls.load();
  const std::uint32_t period = d->PeriodFrames();
  d->Close();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
  const std::vector<unsigned char> bytes = tmp.Read();
  const std::size_t frames = bytes.size() / 2u;
  std::vector<std::int16_t> s16(frames);
  std::memcpy(s16.data(), bytes.data(), frames * 2u);
  std::size_t lead = 0;
  while (lead < frames && s16[lead] == 0) ++lead;
  // The ramp starts at 1/2^20, which is 0 in 16 bits: find the start by count instead.
  const std::size_t start = frames - static_cast<std::size_t>(calls) * period;
  SND_REQUIRE(start <= lead);
  int worst = 0;
  for (std::size_t f = start; f < frames; ++f) {
    const double ideal = static_cast<double>(Ramp::Value(f - start, 0)) * 32767.0;
    const int diff = static_cast<int>(std::lround(std::fabs(static_cast<double>(s16[f]) - ideal)));
    if (diff > worst) worst = diff;
  }
  snd::test::Note("int16 via S32: worst error %d LSB over %zu frames", worst, frames - start);
  SND_CHECK(worst <= 1);
}

SND_TEST(Alsa, StopAndCloseFromCallbackAreIgnored) {
  OutputDeviceOptions o = Options("sndnull", kNullConfig);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  Ramp r;
  r.device = d;
  r.misuse.store(3);
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
  SND_REQUIRE(d->Start());
  SND_REQUIRE(WaitCalls(r, 10));
  SND_CHECK_EQ(d->Stats().misuseFromCallback, 6u);  // 3 x (Stop + Close)
  d->Stop();
  d->Close();
  // Restart after Stop works (prepare again).
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
  SND_REQUIRE(d->Start());
  const std::uint64_t before = r.calls.load();
  SND_REQUIRE(WaitCalls(r, before + 5));
  d->Stop();
  SND_REQUIRE(d->Start());
  SND_REQUIRE(WaitCalls(r, r.calls.load() + 5));
  DestroyOutputDevice(d, snd::base::DefaultAllocator());  // closes
}

SND_TEST(Alsa, EnumerationIsConsistent) {
  const std::uint32_t n = EnumerateOutputDevices(OutputBackend::Alsa, nullptr, 0);
  std::vector<OutputDeviceInfo> list(n + 1u);
  const std::uint32_t m = EnumerateOutputDevices(OutputBackend::Alsa, list.data(), n + 1u);
  SND_CHECK_EQ(m, n);
  for (std::uint32_t i = 0; i < m; ++i) {
    SND_CHECK(list[i].id[0] != '\0');
    SND_CHECK(std::strchr(list[i].name, '\n') == nullptr);
    snd::test::Note("ALSA device %u: %s (%s)%s", i + 1u, list[i].id, list[i].name, list[i].isDefault ? " [default]" : "");
  }
  // device_index beyond the list fails at Open (D-64).
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator());
  SND_REQUIRE(d != nullptr);
  Ramp r;
  SND_CHECK(!d->Open(snd::DeviceDesc{48000, 2, 256, n + 1u}, &Ramp::Callback, &r));
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

// The AudioDriver over ALSA. The null PCM consumes as fast as the device
// thread writes, far faster than real time, so the audio thread cannot keep
// up: this is an overload / underrun stress test. Every frame that reached
// the file is either the next rendered frame or counted silence.
SND_TEST(Alsa, AudioDriverOverFilePluginUnderStress) {
  TempFile tmp;
  char config[512];
  std::snprintf(config, sizeof(config),
                "pcm.sndnull { type null } "
                "pcm.sndfile { type file slave.pcm \"sndnull\" file \"%s\" format \"raw\" }",
                tmp.path);
  OutputDeviceOptions o = Options("sndfile", config);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  struct Counter {
    // Frame n -> (n + 1) / 2^23 (exact, no wrap for 8 M frames).
    static float Value(std::uint64_t frame, std::uint32_t c) {
      return static_cast<float>(frame + 1u) / 8388608.0f * static_cast<float>(c + 1u);
    }
    std::uint64_t next = 0;
    static void Render(void* u, float* out, std::uint32_t frames, std::uint32_t channels, const RenderInfo*) {
      auto* c = static_cast<Counter*>(u);
      for (std::uint32_t f = 0; f < frames; ++f) {
        for (std::uint32_t ch = 0; ch < channels; ++ch) out[f * channels + ch] = Value(c->next + f, ch);
      }
      c->next += frames;
    }
  } counter;
  AudioDriver driver;
  AudioDriverDesc ad;
  ad.core.blockFrames = 256;
  ad.core.fadeFrames = 0;
  ad.core.render = &Counter::Render;
  ad.core.user = &counter;
  ad.realtimeThread = false;
  ad.workgroupSource = d;
  SND_REQUIRE(driver.Start(*d, snd::DeviceDesc{48000, 2, 256, 0}, ad, snd::base::DefaultAllocator()));
  const std::uint64_t deadline = MonotonicNanoseconds() + 5000000000ull;
  while (driver.Stats().core.callbacks < 1000u && MonotonicNanoseconds() < deadline) SleepFor(200000);
  driver.Stop();
  const AudioDriverStats s = driver.Stats();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
  const std::vector<unsigned char> bytes = tmp.Read();
  const std::size_t frames = bytes.size() / 8u;
  std::vector<float> data(frames * 2u);
  std::memcpy(data.data(), bytes.data(), frames * 8u);
  std::uint64_t expect = 0, silent = 0, valid = 0;
  bool ok = true;
  for (std::size_t f = 0; f < frames; ++f) {
    if (data[f * 2] == 0.0f && data[f * 2 + 1] == 0.0f) {
      ++silent;
      continue;
    }
    ok = ok && data[f * 2] == Counter::Value(expect, 0) && data[f * 2 + 1] == Counter::Value(expect, 1);
    ++expect;
    ++valid;
  }
  snd::test::Note("frames %zu valid %llu silent %llu underruns %llu callbacks %llu", frames,
                  static_cast<unsigned long long>(valid), static_cast<unsigned long long>(silent),
                  static_cast<unsigned long long>(s.core.underruns), static_cast<unsigned long long>(s.core.callbacks));
  SND_CHECK(ok);
  SND_CHECK(valid > 0u);
  SND_CHECK(valid < (1u << 23));
  // Silence in the file = device prefill + every lost frame the driver counted.
  SND_CHECK_EQ(valid + s.core.lostFrames, s.core.framesConsumed);
  SND_CHECK(silent >= s.core.lostFrames);
  SND_CHECK_EQ(s.workgroup, WorkgroupJoinResult::NoWorkgroup);
}

// ---- Device info (D-226, WP-02): what a successful open publishes ----

namespace {

struct InfoEvents {
  std::atomic<std::uint32_t> lost{0}, changed{0};
  std::atomic<std::uint32_t> changedWithoutLost{0};
  // Generation seen by the listener when CHANGED arrives: the info was published before it.
  std::atomic<std::uint32_t> genAtChanged{0};
  PlatformOutputDevice* device = nullptr;
  static void Fn(void* u, const snd::DeviceEvent* e) {
    auto* s = static_cast<InfoEvents*>(u);
    if (e->kind == SND_DEVICE_EVENT_LOST) {
      s->lost.fetch_add(1);
    } else if (e->kind == SND_DEVICE_EVENT_CHANGED) {
      if (s->changed.load() >= s->lost.load()) s->changedWithoutLost.fetch_add(1);
      s->changed.fetch_add(1);
      // Test only: the info lock is never held together with the event lock.
      s->genAtChanged.store(s->device->CurrentDeviceInfo(nullptr));
    }
  }
};

bool ZeroInfo(const DeviceInfo& d) {
  if (d.kind != 0u || d.transport != 0u || d.speakerMask != 0u || d.flags != 0u) return false;
  for (char c : d.name) {
    if (c != '\0') return false;
  }
  return true;
}

}  // namespace

SND_TEST(Alsa, OpenPublishesTheDeviceInfoOnce) {
  snd::base::AccountingAllocator acc(snd::base::DefaultAllocator());
  OutputDeviceOptions o = Options("sndnull", kNullConfig);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, acc, &o);
  SND_REQUIRE(d != nullptr);
  DeviceInfo info;
  SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 0u);
  Ramp r;
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
  SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 1u);
  // A private configuration says nothing about the hardware: unknown, with the PCM name.
  SND_CHECK_EQ(info.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(info.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(info.speakerMask, 0u);
  SND_CHECK_EQ(info.flags, 0u);
  SND_CHECK_EQ(std::string(info.name), std::string("sndnull"));
  SND_REQUIRE(d->Start());
  SND_CHECK(WaitCalls(r, 3));
  d->Stop();
  d->Close();
  // Same device again: identical info, not republished; the info of the last open stays after Close.
  SND_REQUIRE(d->Open(snd::DeviceDesc{44100, 1, 128, 0}, &Ramp::Callback, &r));
  SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 1u);
  d->Close();
  SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 1u);
  SND_CHECK_EQ(std::string(info.name), std::string("sndnull"));
  DestroyOutputDevice(d, acc);
  SND_CHECK_EQ(acc.TotalUsed(), 0u);
}

SND_TEST(Alsa, FailedOpenPublishesNothing) {
  snd::base::AccountingAllocator acc(snd::base::DefaultAllocator());
  const char* names[] = {"does-not-exist", "hw:99,0"};
  for (const char* name : names) {
    // Private configuration (no such PCM) and the system configuration (no such card).
    for (int priv = 1; priv >= 0; --priv) {
      OutputDeviceOptions o = Options(name, priv != 0 ? kNullConfig : nullptr);
      PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, acc, &o);
      SND_REQUIRE(d != nullptr);
      Ramp r;
      SND_CHECK(!d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
      DeviceInfo info;
      SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 0u);
      SND_CHECK(ZeroInfo(info));
      DestroyOutputDevice(d, acc);
    }
  }
  SND_CHECK_EQ(acc.TotalUsed(), 0u);
}

// The system configuration's "null" PCM (alsa.conf) without a private configuration: the
// non-private path reads snd_pcm_info (no card) and reports UNKNOWN with the PCM name.
SND_TEST(Alsa, SystemNullPcmIsUnknown) {
  OutputDeviceOptions o = Options("null", nullptr);
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  Ramp r;
  if (!d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r)) {
    snd::test::Note("system \"null\" PCM not available here: not checked");
    DestroyOutputDevice(d, snd::base::DefaultAllocator());
    return;
  }
  DeviceInfo info;
  SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 1u);
  SND_CHECK_EQ(info.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(info.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(std::string(info.name), std::string("null"));
  d->Close();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

// D-63 loss and re-open (pipe reader exits -> -EIO; pattern of indep_alsa_test.cpp): after several
// losses and successful re-opens of the same PCM the generation is still 1 (no re-open published a
// different info), the info is current when CHANGED arrives, and no CHANGED comes without a LOST.
SND_TEST(Alsa, ReopenAfterLossKeepsTheGeneration) {
  signal(SIGPIPE, SIG_IGN);  // the pipe reader exits on purpose
  const char* cfg =
      "pcm.dnull { type null } "
      "pcm.dpipe { type file slave.pcm \"dnull\" file \"|head -c 60000 >/dev/null\" format \"raw\" }";
  OutputDeviceOptions o = Options("dpipe", cfg);
  o.reopenIntervalMs = 30;
  PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
  SND_REQUIRE(d != nullptr);
  InfoEvents ev;
  ev.device = d;
  d->SetEventListener(&InfoEvents::Fn, &ev);
  Ramp r;
  SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
  SND_CHECK_EQ(d->CurrentDeviceInfo(nullptr), 1u);
  SND_REQUIRE(d->Start());
  const std::uint64_t deadline = MonotonicNanoseconds() + 5000000000ull;
  while (ev.changed.load() < 2u && MonotonicNanoseconds() < deadline) SleepFor(1000000);
  d->Stop();
  const DeviceStats st = d->Stats();
  snd::test::Note("lost %u changed %u reopens %llu", ev.lost.load(), ev.changed.load(),
                  static_cast<unsigned long long>(st.reopens));
  SND_CHECK(ev.lost.load() >= 2u);
  SND_CHECK(ev.changed.load() >= 2u);
  SND_CHECK_EQ(ev.changedWithoutLost.load(), 0u);
  SND_CHECK_EQ(ev.genAtChanged.load(), 1u);
  DeviceInfo info;
  SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 1u);
  SND_CHECK_EQ(std::string(info.name), std::string("dpipe"));
  SND_CHECK_EQ(info.kind, SND_DEVICE_KIND_UNKNOWN);
  d->SetEventListener(nullptr, nullptr);
  d->Close();
  DestroyOutputDevice(d, snd::base::DefaultAllocator());
}

// ---- Review round 1 ----

namespace {

// Counts the allocations made through it; when armed, the allocation with index `failAt` (0-based,
// counted from Arm) returns null.
class FailingAllocator final : public snd::IAllocator {
 public:
  explicit FailingAllocator(snd::IAllocator& up) noexcept : up_(up) {}
  void* Allocate(std::size_t bytes, std::size_t align, snd::MemTag tag) override {
    const std::uint32_t i = count_++;
    if (armed_ && i == failAt_) return nullptr;
    return up_.Allocate(bytes, align, tag);
  }
  void Free(void* p, snd::MemTag tag) override { up_.Free(p, tag); }
  void Arm(bool on, std::uint32_t failAt) {
    armed_ = on;
    failAt_ = failAt;
    count_ = 0;
  }
  std::uint32_t Count() const { return count_; }

 private:
  snd::IAllocator& up_;
  std::uint32_t count_ = 0;
  std::uint32_t failAt_ = 0;
  bool armed_ = false;
};

}  // namespace

// An open that fails after the PCM itself opened (allocation of the period buffers) publishes
// nothing either. The allocation indices are counted from a successful Open, not hard-coded.
SND_TEST(Alsa, OpenFailingAfterThePcmOpenedPublishesNothing) {
  snd::base::AccountingAllocator acc(snd::base::DefaultAllocator());
  FailingAllocator fail(acc);
  std::uint32_t allocsInOpen = 0;
  {
    OutputDeviceOptions o = Options("sndnull", kNullConfig);
    PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, fail, &o);
    SND_REQUIRE(d != nullptr);
    Ramp r;
    fail.Arm(false, 0);
    SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
    allocsInOpen = fail.Count();
    SND_CHECK_EQ(d->CurrentDeviceInfo(nullptr), 1u);
    d->Close();
    DestroyOutputDevice(d, fail);
  }
  snd::test::Note("allocations in a successful Open: %u", allocsInOpen);
  SND_REQUIRE(allocsInOpen >= 2u);  // at least the two period buffers
  for (std::uint32_t k = 0; k < allocsInOpen; ++k) {
    OutputDeviceOptions o = Options("sndnull", kNullConfig);
    PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, fail, &o);
    SND_REQUIRE(d != nullptr);
    Ramp r;
    fail.Arm(true, k);
    SND_CHECK_MSG(!d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r),
                  "allocation %u failed", k);
    fail.Arm(false, 0);
    DeviceInfo info;
    SND_CHECK_MSG(d->CurrentDeviceInfo(&info) == 0u, "allocation %u failed", k);
    SND_CHECK(ZeroInfo(info));
    DestroyOutputDevice(d, fail);
  }
  SND_CHECK_EQ(acc.TotalUsed(), 0u);
}

// A private configuration says nothing about the hardware even when its PCMs carry the names of
// alsa-lib's hdmi / iec958 aliases: UNKNOWN, with the PCM name (the backend passes privateConfig).
SND_TEST(Alsa, PrivateConfigAliasNamesAreUnknown) {
  const char* cfg = "pcm.hdmi { type null } pcm.iec958 { type null }";
  for (const char* name : {"hdmi", "iec958"}) {
    OutputDeviceOptions o = Options(name, cfg);
    PlatformOutputDevice* d = CreateOutputDevice(OutputBackend::Alsa, snd::base::DefaultAllocator(), &o);
    SND_REQUIRE(d != nullptr);
    Ramp r;
    SND_REQUIRE(d->Open(snd::DeviceDesc{48000, 2, 256, 0}, &Ramp::Callback, &r));
    DeviceInfo info;
    SND_CHECK_EQ(d->CurrentDeviceInfo(&info), 1u);
    SND_CHECK_EQ(info.kind, SND_DEVICE_KIND_UNKNOWN);
    SND_CHECK_EQ(info.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
    SND_CHECK_EQ(std::string(info.name), std::string(name));
    d->Close();
    DestroyOutputDevice(d, snd::base::DefaultAllocator());
  }
}

// The glue's bounded copy of the PCM name: up to 255 bytes reach the sanitiser (which truncates at
// 127 and says so); a longer name is cut at a code point boundary and flagged, never "replaced".
SND_TEST(Alsa, LongPcmNamesKeepTheTruncatedFlag) {
  using snd::platform::detail::AlsaEndpointRaw;
  using snd::platform::detail::MapAlsaEndpoint;
  using snd::platform::detail::ReadAlsaEndpointRaw;
  struct Case {
    std::string name;
    std::uint32_t flags;
    std::string want;
  };
  const std::string ja = "\xE3\x81\x82";  // 3 bytes
  const Case cases[] = {
      {std::string(127, 'a'), 0u, std::string(127, 'a')},
      {std::string(128, 'a'), SND_DEVICE_INFO_NAME_TRUNCATED, std::string(127, 'a')},
      {std::string(200, 'a'), SND_DEVICE_INFO_NAME_TRUNCATED, std::string(127, 'a')},
      {std::string(300, 'a'), SND_DEVICE_INFO_NAME_TRUNCATED, std::string(127, 'a')},
      {std::string(125, 'a') + ja + "b", SND_DEVICE_INFO_NAME_TRUNCATED, std::string(125, 'a')},
      // A multi-byte character across the glue's 255-byte limit: cut before it, not "replaced".
      {std::string(254, 'a') + ja, SND_DEVICE_INFO_NAME_TRUNCATED, std::string(127, 'a')},
  };
  for (const Case& c : cases) {
    AlsaEndpointRaw raw;
    ReadAlsaEndpointRaw(nullptr, c.name.c_str(), true, &raw);
    const DeviceInfo d = MapAlsaEndpoint(raw);
    SND_CHECK_MSG(d.flags == c.flags, "%zu bytes: flags %u", c.name.size(), d.flags);
    SND_CHECK_EQ(std::string(d.name), c.want);
  }
  AlsaEndpointRaw raw;
  ReadAlsaEndpointRaw(nullptr, (std::string(254, 'a') + ja).c_str(), true, &raw);
  SND_CHECK(raw.pcmNameCut);
  SND_CHECK_EQ(std::strlen(raw.pcmName), 254u);  // cut at the code point boundary
  ReadAlsaEndpointRaw(nullptr, std::string(255, 'a').c_str(), true, &raw);
  SND_CHECK(!raw.pcmNameCut);
  ReadAlsaEndpointRaw(nullptr, std::string(256, 'a').c_str(), true, &raw);
  SND_CHECK(raw.pcmNameCut);
  ReadAlsaEndpointRaw(nullptr, nullptr, false, &raw);
  SND_CHECK(!raw.pcmNameCut);
  SND_CHECK_EQ(raw.pcmName[0], '\0');
}
