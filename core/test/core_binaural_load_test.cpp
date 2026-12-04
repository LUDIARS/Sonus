// core: binaural load (device-adaptive audio WP-06, FINAL §4 "CPU budget"): 128 real 3D voices,
// one block must take < 30 % of the block duration (5.33 ms at 256 / 48 kHz) on average in each
// case. The timing check is enforced in optimised builds only (NDEBUG, no sanitizers); other
// builds report the numbers. The kernel cap (F18) is asserted after every block in every build.
// Structure and guards of core_load_test.cpp.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#include <unistd.h>

#include "harness.hpp"
#include "snd/platform/clock.hpp"

using namespace coretest;
using snd::HashId;

namespace {
constexpr std::uint32_t kVoices = 128;
constexpr std::uint32_t kKeep = 0xFFFFFFFFu;
const double kBlockUs = 256.0 * 1e6 / 48000.0;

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
};

std::vector<float> Noise(std::size_t frames, std::uint32_t seed) {
  std::vector<float> d(frames);
  std::uint32_t s = seed;
  for (float& v : d) {
    s = s * 1664525u + 1013904223u;
    v = 0.05f * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return d;
}

struct LoadRig {
  // workers: kDefaultWorkers keeps snd_config_init's RT workers (the timed runs); 0 renders every
  // chunk on the audio thread, so no chunk is ever late and no voice is held (the functional checks,
  // independent of the machine's speed).
  static constexpr std::uint32_t kDefaultWorkers = 0xFFFFFFFFu;
  LoadRig(std::uint32_t outChannels, std::uint32_t capacity, std::uint32_t workers = kDefaultWorkers)
      : h(MakeConfig(outChannels, capacity, workers)) {
    SND_REQUIRE_EQ(h.created, SND_OK);
    TestBank b;
    b.buses.push_back(TBus{HashId("Sfx"), 1u, 0, 0, -3.0f, {}, {}});
    b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
    b.assets.push_back(TAsset{HashId("n"), 1, 48000, Noise(48000, 5u), 0, 48000});
    TEvent e = SimpleEvent("E", 0);
    e.flags = bf::kEvent3D;
    e.tracks[0].clips[0].loopCount = 0;
    b.events.push_back(e);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("b", b.Build(HashId("Load")))), SND_BANK_STATE_LOADED);
    const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 0}, 1.0f, 1};
    h.sys->SetListener(0, &l);
    for (std::uint32_t i = 0; i < kVoices; ++i) {
      em.push_back(h.sys->CreateEmitter());
      Place(i, 0.5f + 19.5f * static_cast<float>(i) / static_cast<float>(kVoices - 1));
      h.sys->Play(HashId("E"), em.back(), nullptr);
      if (i % 32 == 31) h.Steps(1);
    }
    h.Steps(20);
  }
  static snd_config MakeConfig(std::uint32_t outChannels, std::uint32_t capacity, std::uint32_t workers) {
    snd_config cfg;
    snd_config_init(&cfg);
    cfg.max_real_voices = kVoices;
    cfg.max_virtual_voices = 512;
    cfg.max_playbacks = 512;
    cfg.max_emitters = kVoices + 8;
    cfg.max_voice_channels = 2;
    cfg.output_channels = outChannels;
    cfg.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
    cfg.max_binaural_voices = capacity;
    cfg.binaural_quality = SND_BINAURAL_QUALITY_PINNA;
    cfg.tuning.lod_down_blocks = 0;  // measure without the load LOD (2.4)
    if (workers != kDefaultWorkers) cfg.jobs.realtime_workers = workers;
    return cfg;
  }
  void Place(std::uint32_t i, float r) {
    const float a = 2.399963f * static_cast<float>(i);  // golden angle
    const snd_vec3 p{r * std::sin(a), 0.3f * std::sin(0.7f * static_cast<float>(i)), r * std::cos(a)};
    h.sys->SetTransform(em[i], &p, nullptr, nullptr);
  }
  // 300 measured blocks; `before(k)` runs before block k (moves, mode), `after()` after it.
  template <class Before, class After>
  Timing Measure(Before&& before, After&& after) {
    std::vector<double> us;
    std::uint64_t cpuSum = 0;
    bool cpuOk = true;
    for (std::uint32_t k = 0; k < 300; ++k) {
      before(k);
      h.sys->Update();
      std::uint64_t c0 = 0, c1 = 0;
      cpuOk = ProcessCpuNs(&c0) && cpuOk;
      h.sys->RenderBlock(h.out.data());
      cpuOk = ProcessCpuNs(&c1) && cpuOk;
      cpuSum += c1 - c0;
      us.push_back(static_cast<double>(h.sys->LastBlock().totalNs) / 1000.0);
      after();
    }
    h.sys->Update();
    snd_stats s{};
    h.sys->GetStats(&s);
    real = s.real_voices;
    std::sort(us.begin(), us.end());
    double sum = 0;
    for (double v : us) sum += v;
    return Timing{sum / double(us.size()), us[us.size() * 99 / 100], us.back(),
                  cpuOk ? static_cast<double>(cpuSum) / 1000.0 / double(us.size()) : -1.0};
  }
  Harness h;
  std::vector<snd_emitter_handle> em;
  std::uint32_t real = 0;
};

void Report(const char* what, const Timing& t) {
  snd::test::Note("%s: CPU %.1f us (%.2f %%); wall avg %.1f us, p99 %.1f us, max %.1f us", what, t.cpuAvgUs,
                  100.0 * t.cpuAvgUs / kBlockUs, t.avgUs, t.p99Us, t.maxUs);
}

void CheckBudget(const Timing& t) {
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
  if (t.cpuAvgUs >= 0.0) {
    SND_CHECK(t.cpuAvgUs < 0.30 * kBlockUs);
  } else if (MachineCalm()) {
    SND_CHECK(t.avgUs < 0.30 * kBlockUs);
  } else {
    snd::test::Note("no CPU clock and the machine is overloaded: the time is recorded, not compared");
  }
#else
  (void)t;
#endif
}
}  // namespace

SND_TEST(CoreBinauralLoad, Real128VoicesWithBinauralWithinBudget) {
  const std::uint32_t limits[4] = {16, 32, 64, 128};
  {  // Functional, any build and machine (0 RT workers: no late chunk, no held voice): in steady
     // state exactly `limit` voices are full members and exactly `limit` kernels run.
    LoadRig rig(2, kVoices, 0);
    for (std::uint32_t limit : limits) {
      rig.h.sys->SetSpatialModeForTesting(true, limit, 0.0f);
      rig.h.Steps(8);  // a promotion ramps over 960 frames (4 blocks)
      for (int k = 0; k < 8; ++k) {
        rig.h.Step();
        const auto info = rig.h.sys->GetBinauralInfo();
        SND_CHECK_EQ(rig.h.sys->LastBlock().heldVoices, 0u);
        SND_CHECK_EQ(info.voicesFull, limit);
        SND_CHECK_EQ(info.voicesBinaural, limit);
      }
    }
  }
  // Timed (default RT workers): late chunks may hold voices on a slow machine, so only bounds that
  // hold in every block are asserted here; the budget is asserted in Release only (CheckBudget).
  LoadRig rig(2, kVoices);
  double totals[5] = {};
  rig.h.sys->SetSpatialModeForTesting(false, kKeep, 0.0f);
  rig.h.Steps(4);
  const Timing pan = rig.Measure([](std::uint32_t) {}, [] {});
  Report("128 voices, pan", pan);
  totals[0] = pan.cpuAvgUs;
  for (int i = 0; i < 4; ++i) {
    rig.h.sys->SetSpatialModeForTesting(true, limits[i], 0.0f);
    rig.h.Steps(8);
    std::uint32_t worst = 0;
    const Timing t = rig.Measure([](std::uint32_t) {}, [&] {
      worst = std::max(worst, rig.h.sys->GetBinauralInfo().voicesBinaural);
    });
    char what[64];
    std::snprintf(what, sizeof(what), "128 voices, %u binaural", limits[i]);
    Report(what, t);
    SND_CHECK(worst <= limits[i]);  // steady state: never more kernels than the limit, held or not
    totals[i + 1] = t.cpuAvgUs;
    if (i == 0) CheckBudget(t);
  }
  SND_CHECK_EQ(rig.real, kVoices);
  snd::test::Note("totals (CPU us): pan %.1f, 16: %.1f, 32: %.1f, 64: %.1f, 128: %.1f; per binaural voice %.2f us (16) / %.2f us (128)",
                  totals[0], totals[1], totals[2], totals[3], totals[4], (totals[1] - totals[0]) / 16.0,
                  (totals[4] - totals[0]) / 128.0);
}

namespace {
// Every block a new group of 16 is the nearest (0.5..2 m), the rest 10+ m away; the mode is
// toggled every 64 blocks (fade 0 = the short fade).
void PlaceChurn(LoadRig& rig, std::uint32_t k) {
  if (k % 64 == 63) rig.h.sys->SetSpatialModeForTesting((k / 64) % 2 == 1, kKeep, 0.0f);
  const std::uint32_t group = k % (kVoices / 16u);
  for (std::uint32_t i = 0; i < kVoices; ++i) {
    rig.Place(i, i / 16u == group ? 0.5f + 0.1f * static_cast<float>(i % 16u) : 10.0f + 0.05f * static_cast<float>(i));
  }
}
}  // namespace

SND_TEST(CoreBinauralLoad, ChurnStaysWithinTheKernelCap) {
  {  // Functional, any build and machine (0 RT workers): the churn reaches the cap and never passes it.
    LoadRig rig(2, 16, 0);
    rig.h.sys->SetSpatialModeForTesting(true, 16, 0.0f);
    rig.h.Steps(4);
    std::uint32_t peak = 0;
    for (std::uint32_t k = 0; k < 128; ++k) {
      PlaceChurn(rig, k);
      rig.h.Step();
      const auto info = rig.h.sys->GetBinauralInfo();
      SND_CHECK(info.voicesBinaural <= 24u);
      peak = std::max(peak, info.voicesBinaural);
    }
    SND_CHECK_EQ(peak, 24u);  // fading + promoted: the churn really fills the cap
  }
  LoadRig rig(2, 16);
  SND_CHECK_EQ(rig.h.sys->GetBinauralInfo().kernelCap, 24u);  // 16 + max(1, 16 / 2)
  rig.h.sys->SetSpatialModeForTesting(true, 16, 0.0f);
  rig.h.Steps(4);
  std::uint32_t over = 0, peak = 0;
  const Timing t = rig.Measure(
      [&](std::uint32_t k) { PlaceChurn(rig, k); },
      [&] {
        const auto info = rig.h.sys->GetBinauralInfo();
        if (info.voicesBinaural > info.kernelCap) ++over;
        peak = std::max(peak, info.voicesBinaural);
      });
  Report("128 voices, churn (nearest 16 change every block, mode toggled every 64 blocks)", t);
  const auto info = rig.h.sys->GetBinauralInfo();
  snd::test::Note("kernelPeak %u (cap %u), max voicesBinaural seen %u", info.kernelPeak, info.kernelCap, peak);
  SND_CHECK_EQ(over, 0u);  // the cap holds in every block on any machine
  SND_CHECK(info.kernelPeak <= 24u);
  SND_CHECK_EQ(rig.real, kVoices);
  CheckBudget(t);
}

SND_TEST(CoreBinauralLoad, Real128VoicesWithVirtualiserWithinBudget) {
  LoadRig rig(8, 16);
  SND_CHECK_EQ(rig.h.sys->GetBinauralInfo().path, static_cast<std::uint32_t>(SND_BINAURAL_PATH_VIRTUALISER));
  rig.h.sys->SetSpatialModeForTesting(true, kKeep, 0.0f);
  rig.h.sys->SetLodLevelForTesting(3);  // the virtualiser is never bypassed by LOD
  rig.h.Steps(4);
  const Timing t = rig.Measure([](std::uint32_t) {}, [&] { SND_CHECK_EQ(rig.h.sys->GetBinauralInfo().modeWeight, 1.0f); });
  Report("128 voices, 8-channel render, virtualiser (7 kernels, PINNA, LOD 3)", t);
  rig.h.sys->SetLodLevelForTesting(0);
  const Timing t0 = rig.Measure([](std::uint32_t) {}, [] {});
  Report("128 voices, 8-channel render, virtualiser (LOD 0)", t0);
  SND_CHECK_EQ(rig.real, kVoices);
  CheckBudget(t0);
  CheckBudget(t);
}
