// Output stage load (device-adaptive audio WP-07, D-230): the scene of core_load_test.cpp (128 real
// voices, stereo 44.1 kHz sources with a pitch, lowpass, 3D, two buses with effects) with the device
// BUILTIN_SPEAKER, so the COMPACT_SPEAKER output stage runs at amount 1 in every measured block (it is
// never bypassed by LOD). One block must take < 30 % of the block duration (5.33 ms at 256 / 48 kHz),
// asserted in optimised builds only (NDEBUG, no sanitizers); other builds report the numbers.
// The same scene with an unknown device (stage off) gives the stage's increment.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

#include <unistd.h>

#include "harness.hpp"
#include "snd/dsp/effects.hpp"

using namespace coretest;
using snd::HashId;

namespace {
// CPU time of the rendering (the audio thread and the RT workers): process CPU time, which this test
// spends only in RenderBlock. Returns false when the clock is not available.
[[maybe_unused]] inline bool ProcessCpuNs(std::uint64_t* ns) {
  timespec ts{};
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return false;
  *ns = static_cast<std::uint64_t>(ts.tv_sec) * 1000000000ull + static_cast<std::uint64_t>(ts.tv_nsec);
  return true;
}
[[maybe_unused]] inline bool MachineCalm() {
  double load[1] = {0.0};
  const long cores = sysconf(_SC_NPROCESSORS_ONLN);
  return getloadavg(load, 1) == 1 && cores > 0 && load[0] < static_cast<double>(cores);
}
struct Timing {
  double avgUs, p99Us, maxUs;
  double cpuAvgUs;  // < 0: no CPU clock
  std::uint32_t stage;
  float amount;
};
Timing RunLoad(std::uint32_t device) {
  snd_config cfg;
  snd_config_init(&cfg);
  cfg.max_real_voices = 128;
  cfg.max_virtual_voices = 1024;
  cfg.max_playbacks = 1024;
  cfg.jobs.realtime_workers = 0;
  cfg.max_voice_channels = 2;
  cfg.tuning.lod_down_blocks = 0;  // measure without the load LOD (2.4)
  Harness h(cfg);
  TestBank b;
  b.effects.push_back(TEffect{snd::dsp::kEffectLowpass, {6000.0f, 0.707f}});
  b.effects.push_back(TEffect{snd::dsp::kEffectCompressor, {}});
  b.buses.push_back(TBus{HashId("A"), 2u, 2, 0, -3.0f, {0}, {}});
  b.buses.push_back(TBus{HashId("B"), 2u, 2, 0, -3.0f, {1}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 2, bf::kBusMaster, 0.0f, {}, {}});
  std::vector<float> st(2 * 88200);
  for (std::size_t i = 0; i < 88200; ++i) {
    st[2 * i] = 0.05f * static_cast<float>(std::sin(0.031 * double(i)));
    st[2 * i + 1] = 0.05f * static_cast<float>(std::sin(0.047 * double(i)));
  }
  b.assets.push_back(TAsset{HashId("st"), 2, 44100, st, 0, 88200});
  b.curves.push_back(TCurve{HashId("Cut"), static_cast<std::uint32_t>(bf::CurveTarget::Lowpass),
                            static_cast<std::uint32_t>(bf::CurveCompose::Min), {{0.0f, 2000.0f}, {1.0f, 8000.0f}}});
  for (int k = 0; k < 4; ++k) {
    TEvent e = SimpleEvent(("L" + std::to_string(k)).c_str(), 0, static_cast<std::uint32_t>(k & 1));
    e.tracks[0].clips[0].pitchCents = 50.0f * k;
    e.tracks[0].clips[0].loopCount = 0;
    if ((k & 1) != 0) e.curves.assign(1, 0u);
    if (k == 3) e.flags = bf::kEvent3D;
    b.events.push_back(e);
  }
  h.Load("b", b.Build(HashId("Load")));
  snd_listener_desc l{};
  l.forward = snd_vec3{0, 0, 1};
  l.up = snd_vec3{0, 1, 0};
  l.enabled = 1;
  h.sys->SetListener(0, &l);
  const snd_emitter_handle em = h.sys->CreateEmitter();
  const snd_vec3 pos{3, 0, 2};
  h.sys->SetTransform(em, &pos, nullptr, nullptr);
  h.sys->SetParamGlobal(HashId("Cut"), 0.5f);
  h.sys->SetOutputDevice(snd::core::profile::DeviceInput{device, 0u, SND_SPEAKER_LAYOUT_STEREO, 2u});
  for (std::uint32_t i = 0; i < 128; ++i) {
    h.sys->Play(HashId(("L" + std::to_string(i % 4)).c_str()), (i % 4) == 3 ? em : snd_emitter_handle{0}, nullptr);
    if (i % 64 == 63) h.Steps(1);
  }
  h.Steps(80);  // past the 250 ms transition: the stage runs at amount 1
  std::vector<double> us;
  std::uint64_t cpuSum = 0;
  bool cpuOk = true;
  for (int i = 0; i < 300; ++i) {
    h.sys->Update();
    std::uint64_t c0 = 0, c1 = 0;
    cpuOk = ProcessCpuNs(&c0) && cpuOk;
    h.sys->RenderBlock(h.out.data());
    cpuOk = ProcessCpuNs(&c1) && cpuOk;
    cpuSum += c1 - c0;
    us.push_back(static_cast<double>(h.sys->LastBlock().totalNs) / 1000.0);
  }
  h.sys->Update();
  snd_stats s{};
  h.sys->GetStats(&s);
  SND_CHECK_EQ(s.real_voices, 128u);
  snd_output_profile_state ps{};
  h.sys->GetOutputProfileState(&ps);
  std::sort(us.begin(), us.end());
  double sum = 0;
  for (double v : us) sum += v;
  return Timing{sum / double(us.size()), us[us.size() * 99 / 100], us.back(),
                cpuOk ? static_cast<double>(cpuSum) / 1000.0 / double(us.size()) : -1.0, ps.stage,
                ps.stage_amount};
}
}  // namespace

SND_TEST(CoreOutputStageLoad, Real128VoicesWithStageWithinBudget) {
  const double blockUs = 256.0 * 1e6 / 48000.0;
  const Timing off = RunLoad(SND_DEVICE_KIND_UNKNOWN);
  const Timing on = RunLoad(SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(off.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(on.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(on.amount, 1.0f);
  snd::test::Note("128 voices, stage off: CPU %.1f us (%.1f %%); wall avg %.1f us, p99 %.1f us, max %.1f us",
                  off.cpuAvgUs, 100.0 * off.cpuAvgUs / blockUs, off.avgUs, off.p99Us, off.maxUs);
  snd::test::Note("128 voices, COMPACT_SPEAKER stage: CPU %.1f us (%.1f %%); wall avg %.1f us, p99 %.1f us, max %.1f us",
                  on.cpuAvgUs, 100.0 * on.cpuAvgUs / blockUs, on.avgUs, on.p99Us, on.maxUs);
  snd::test::Note("stage increment: CPU %+.1f us, wall avg %+.1f us", on.cpuAvgUs - off.cpuAvgUs, on.avgUs - off.avgUs);
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
  if (on.cpuAvgUs >= 0.0) {
    SND_CHECK(on.cpuAvgUs < 0.30 * blockUs);
  } else if (MachineCalm()) {
    SND_CHECK(on.avgUs < 0.30 * blockUs);
  } else {
    snd::test::Note("no CPU clock and the machine is overloaded: the time is recorded, not compared");
  }
#endif
}
