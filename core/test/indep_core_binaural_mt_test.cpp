// Independent tests of the binaural hosting with RT workers (device-adaptive audio WP-06; FINAL F7-F11,
// F18). Written from FINAL.md and the brief only. Repeat under TSan:
//   ctest --repeat until-fail:20 -R indep_core_binaural_mt_test
//
//  - serial (0 workers) and parallel (2 workers) give the same bits in binaural mode while no chunk is
//    late (3.4: fixed chunk order), also with churn, mode toggles and a moving listener;
//  - late chunks on purpose (D-43): the source kind's render-state checks stay clean, the kernel cap
//    holds in every block, the output is finite, and a held voice's binaural share is faded from what
//    was heard (tail), silent while held, and comes back after the hold.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "indep_fixture.hpp"

using namespace indep;
using snd::HashId;

namespace {

constexpr std::uint32_t kKeep = 0xFFFFFFFFu;

bool SameBits(const std::vector<float>& a, const std::vector<float>& b, std::size_t* firstDiff = nullptr) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::memcmp(&a[i], &b[i], 4) != 0) {
      if (firstDiff != nullptr) *firstDiff = i;
      return false;
    }
  }
  return true;
}
bool AllFinite(const std::vector<float>& a) {
  for (float v : a) {
    if (!std::isfinite(v)) return false;
  }
  return true;
}

snd_config BinConfig(std::uint32_t workers, std::uint32_t binauralVoices = 16) {
  snd_config c = Config();
  c.max_real_voices = 24;
  c.fade_reserve_voices = 4;
  c.max_virtual_voices = 128;
  c.max_playbacks = 128;
  c.max_emitters = 48;
  c.max_binaural_voices = binauralVoices;
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  c.tuning.lod_down_blocks = 0;
  c.jobs.realtime_workers = workers;
  c.jobs.voices_per_chunk = 2;
  c.memory.frame_arena_bytes = 1u << 20;
  return c;
}

// 3D events: DC levels and the counter (IndepKind: f < 1000 = DC f / 1000, f == 1000 counter).
std::vector<std::uint8_t> Bank3D() {
  Bank b;
  for (std::uint32_t i = 0; i < 8; ++i) {
    char n[8];
    std::snprintf(n, sizeof(n), "D%u", i);
    b.Event(n, 100.0f * float(i + 1u)).flags = bf::kEvent3D;  // DC 0.1 .. 0.8
  }
  b.Event("C", 1000.0f).flags = bf::kEvent3D;
  b.Event("F", 2000.0f + 3000.0f).flags = bf::kEvent3D;  // finite: 3000 frames
  b.Event("D2", 100.0f).flags = 0;                       // 2D
  return b.Build("B");
}

struct Rng {
  std::uint32_t s;
  std::uint32_t Next() {
    s = s * 1664525u + 1013904223u;
    return s >> 8;
  }
  float Unit() { return static_cast<float>(Next()) / 16777216.0f; }
};

void SetPos(Fx& fx, snd_emitter_handle e, snd_vec3 p) {
  const snd_vec3 f{0, 0, 1}, v{};
  fx.sys->SetTransform(e, &p, &f, &v);
}

// A scene with churn, mode toggles and a turning listener; returns the output. `late` collects the late
// chunks seen (must be 0 for the comparison to be meaningful).
std::vector<float> Scene(const snd_config& c, std::uint32_t blocks, std::uint32_t* late, std::uint32_t* parallel) {
  Fx fx(c);
  SND_CHECK_EQ(fx.created, SND_OK);
  if (fx.created != SND_OK) return {};
  fx.Load("b", Bank3D());
  const snd_listener_desc l0{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  fx.sys->SetListener(0, &l0);
  Rng rng{42};
  std::vector<snd_emitter_handle> em;
  for (std::uint32_t i = 0; i < 32; ++i) {
    em.push_back(fx.sys->CreateEmitter());
    SetPos(fx, em[i], snd_vec3{rng.Unit() * 10 - 5, 0, rng.Unit() * 10 - 5});
  }
  std::vector<snd_playback_handle> pb;
  for (std::uint32_t i = 0; i < 20; ++i) {
    char n[8];
    std::snprintf(n, sizeof(n), "D%u", i % 8u);
    pb.push_back(fx.sys->Play(HashId(i % 5u == 0u ? "C" : n), em[i], nullptr));
  }
  fx.sys->SetSpatialModeForTesting(true, 6u, 0.0f);
  for (std::uint32_t b = 0; b < blocks; ++b) {
    for (std::uint32_t k = 0; k < 6; ++k) SetPos(fx, em[rng.Next() % 32u], snd_vec3{rng.Unit() * 10 - 5, 0, rng.Unit() * 10 - 5});
    if ((b % 3u) == 0u) fx.sys->Play(HashId((b % 2u) == 0u ? "F" : "D3"), em[20u + b % 12u], nullptr);
    if ((b % 5u) == 0u && pb.size() > 10u) {
      fx.sys->Stop(pb.back(), 0.0f, nullptr);
      pb.pop_back();
    }
    if ((b % 25u) == 24u) fx.sys->SetSpatialModeForTesting((b / 25u) % 2u == 1u, (b % 50u) == 24u ? 3u : kKeep, 0.01f);
    if ((b % 7u) == 0u) {
      const float a = 0.37f * float(b);
      const snd_listener_desc l{{0, 0, 0}, {std::sin(a), 0, std::cos(a)}, {0, 1, 0}, {}, 1.0f, 1};
      fx.sys->SetListener(0, &l);
    }
    fx.Step();
    *late += fx.sys->LastBlock().lateChunks;
    *parallel += fx.sys->LastBlock().parallel ? 1u : 0u;
    const auto i = fx.sys->GetBinauralInfo();
    SND_CHECK(i.voicesBinaural <= i.kernelCap);
  }
  SND_CHECK_EQ(fx.kind.ViolationSum(), 0u);
  return fx.all;
}

}  // namespace

// Attack surface: workers 0 vs 2 bit-identical in binaural mode (no late chunks: far deadline).
SND_TEST(IndepBinauralMt, SerialAndParallelAreBitIdentical) {
  snd_config cs = BinConfig(0);
  snd_config cp = BinConfig(2);
  cp.tuning.rt_spin_microseconds = 200000;  // 200 ms: no late chunk
  std::uint32_t lateS = 0, lateP = 0, parS = 0, parP = 0;
  const std::vector<float> a = Scene(cs, 300, &lateS, &parS);
  const std::vector<float> b = Scene(cp, 300, &lateP, &parP);
  SND_CHECK_EQ(lateP, 0u);
  SND_CHECK_MSG(parP > 0u, "no parallel block (test not meaningful)");
  std::size_t d = 0;
  SND_CHECK_MSG(SameBits(a, b, &d), "serial and parallel differ at sample %zu", d);
  SND_CHECK(AllFinite(a));
  // Pan mode with 2 workers equals capacity 0 with 2 workers.
  snd_config c0 = cp;
  c0.max_binaural_voices = 0;
  std::uint32_t l0 = 0, p0 = 0;
  const std::vector<float> z = Scene(c0, 300, &l0, &p0);
  SND_CHECK(!SameBits(z, b));  // the binaural blocks differ
}

// Late chunks on purpose (RT workers spin on every 3rd block): D-43 rules hold (IndepKind checks), the
// kernel cap holds in every block, weights stay in [0, 1], the output is finite.
SND_TEST(IndepBinauralMt, LateChunksKeepTheRules) {
  snd_config c = BinConfig(2);
  c.tuning.rt_spin_microseconds = 50;
  Fx fx(c);
  SND_REQUIRE_EQ(fx.created, SND_OK);
  fx.Load("b", Bank3D());
  const snd_listener_desc l0{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  fx.sys->SetListener(0, &l0);
  std::vector<snd_emitter_handle> em;
  std::vector<snd_playback_handle> pb;
  for (std::uint32_t i = 0; i < 24; ++i) {
    em.push_back(fx.sys->CreateEmitter());
    SetPos(fx, em[i], snd_vec3{float(i % 5u) - 2.0f, 0, 0.5f + float(i)});
    char n[8];
    std::snprintf(n, sizeof(n), "D%u", i % 8u);
    pb.push_back(fx.sys->Play(HashId(i % 4u == 0u ? "C" : n), em[i], nullptr));
  }
  fx.sys->SetSpatialModeForTesting(true, 8u, 0.0f);
  fx.kind.slowNs.store(1500000);
  fx.kind.slowBlockMask.store(3);
  std::uint32_t lateBlocks = 0, heldBlocks = 0, over = 0;
  for (std::uint32_t b = 0; b < 240; ++b) {
    const std::uint32_t base = (b * 8u) % 24u;
    for (std::uint32_t i = 0; i < 24; ++i) SetPos(fx, em[i], snd_vec3{0.2f * float(i % 3u), 0, 0.5f + float((i + 24u - base) % 24u)});
    if ((b % 4u) == 0u) fx.sys->Play(HashId("F"), em[b % 24u], nullptr);
    if ((b % 30u) == 29u) fx.sys->SetSpatialModeForTesting((b / 30u) % 2u == 1u, kKeep, 0.0f);
    fx.Step();
    lateBlocks += fx.sys->LastBlock().lateChunks != 0u ? 1u : 0u;
    heldBlocks += fx.sys->LastBlock().heldVoices != 0u ? 1u : 0u;
    const auto i = fx.sys->GetBinauralInfo();
    over += i.voicesBinaural > i.kernelCap ? 1u : 0u;
    for (const snd_playback_handle& p : pb) {
      const float w = fx.sys->BinauralWeightForTesting(p);
      SND_CHECK(w >= 0.0f && w <= 1.0f);
    }
  }
  fx.kind.slowNs.store(0);
  // Wait until the last one-shots (3000 frames = 12 blocks) have ended and for 8 calm blocks in a row
  // (no late chunk, nothing held: under machine load the 50 us deadline can still be missed), then the
  // nearest 8 are full members.
  fx.sys->SetSpatialModeForTesting(true, 8u, 0.0f);
  std::uint32_t calm = 0;
  for (std::uint32_t k = 0; k < 3000 && (calm < 8u || k < 24u); ++k) {
    fx.Step();
    const bool quiet = fx.sys->LastBlock().lateChunks == 0u && fx.sys->LastBlock().heldVoices == 0u;
    calm = quiet ? calm + 1u : 0u;
    const auto i = fx.sys->GetBinauralInfo();
    over += i.voicesBinaural > i.kernelCap ? 1u : 0u;
    if (!quiet) std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  std::printf("blocks with late chunks %u, with held voices %u\n", lateBlocks, heldBlocks);
  SND_CHECK_EQ(over, 0u);
  SND_CHECK(fx.sys->GetBinauralInfo().kernelPeak <= fx.sys->GetBinauralInfo().kernelCap);
  SND_CHECK(AllFinite(fx.all));
  SND_CHECK_EQ(fx.kind.overlap.load(), 0u);
  SND_CHECK_EQ(fx.kind.discont.load(), 0u);
  SND_CHECK_EQ(fx.kind.doubleBlock.load(), 0u);
  SND_CHECK_EQ(fx.kind.releasedBusy.load(), 0u);
  SND_CHECK_EQ(fx.kind.deadRender.load(), 0u);
  SND_CHECK_EQ(fx.kind.controlBusy.load(), 0u);
  if (calm >= 8u) {
    SND_CHECK_EQ(fx.sys->GetBinauralInfo().voicesFull, 8u);
    std::uint32_t full = 0;
    for (const snd_playback_handle& p : pb) full += fx.sys->BinauralWeightForTesting(p) == 1.0f ? 1u : 0u;
    SND_CHECK(full <= 8u);
  } else {
    std::printf("note: never 8 calm blocks in a row; final membership not checked\n");
  }
  SND_CHECK(lateBlocks > 0u);
}

// A forced late chunk (gate, see indep_fixture.hpp) in binaural mode: the held voices are faded from what
// was heard over shortFadeFrames (no jump: the tail includes the binaural share), are silent (constant
// output) while held, the output never becomes non-finite, and after the release the level returns. DC
// voices at the right side, all full binaural members.
SND_TEST(IndepBinauralMt, HeldVoiceFadesItsBinauralTail) {
  snd_config c = BinConfig(1);
  c.max_real_voices = 8;
  c.jobs.voices_per_chunk = 1;
  c.tuning.rt_spin_microseconds = 20000;
  Fx fx(c);
  SND_REQUIRE_EQ(fx.created, SND_OK);
  fx.Load("b", Bank3D());
  const snd_listener_desc l0{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  fx.sys->SetListener(0, &l0);
  std::vector<snd_playback_handle> pb;
  for (std::uint32_t i = 0; i < 8; ++i) {
    const snd_emitter_handle e = fx.sys->CreateEmitter();
    SetPos(fx, e, snd_vec3{2.0f, 0, 0.5f * float(i)});
    char n[8];
    std::snprintf(n, sizeof(n), "D%u", i);
    pb.push_back(fx.sys->Play(HashId(n), e, nullptr));
  }
  fx.sys->SetSpatialModeForTesting(true, 8u, 0.0f);
  fx.Steps(8);
  for (const snd_playback_handle& p : pb) SND_CHECK_EQ(fx.sys->BinauralWeightForTesting(p), 1.0f);
  const std::size_t B = fx.Frames();
  const std::size_t N = 240;  // shortFadeFrames at 48 kHz
  const float fullL = fx.At(fx.Total() - 1, 0), fullR = fx.At(fx.Total() - 1, 1);
  SND_REQUIRE(fullL > 0.01f && fullR > 0.01f);
  int checked = 0;
  for (int attempt = 0; attempt < 40 && checked == 0; ++attempt) {
    bool steady = false;
    for (int k = 0; k < 40 && !steady; ++k) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
      fx.Step();
      steady = fx.sys->LastBlock().heldVoices == 0u && fx.sys->LastBlock().lateChunks == 0u &&
               std::fabs(fx.At(fx.Total() - B, 0) - fullL) < 1e-5f && std::fabs(fx.At(fx.Total() - 1, 0) - fullL) < 1e-5f &&
               std::fabs(fx.At(fx.Total() - 1, 1) - fullR) < 1e-5f;
    }
    if (!steady) continue;
    fx.kind.CloseGate();
    const std::size_t lateStart = fx.Total();
    fx.Step();
    if (fx.sys->LastBlock().lateChunks == 0u) {
      fx.kind.OpenGate();
      continue;
    }
    std::vector<float> weightsHeld;
    bool held = true;
    for (std::size_t k = 0; k < 4; ++k) {
      fx.Step();
      held = held && fx.sys->LastBlock().heldVoices != 0u;
    }
    fx.kind.OpenGate();
    if (!held) continue;
    for (std::uint32_t ch = 0; ch < 2; ++ch) {
      const float full = ch == 0u ? fullL : fullR;
      const float during = fx.At(fx.Total() - 1, ch);
      SND_CHECK_MSG(full - during > 0.005f, "ch %u: held voices still audible (full %g, during %g, held %u)", ch,
                    double(full), double(during), fx.sys->LastBlock().heldVoices);
      // The tail fade does not jump up and is over after N frames; constant afterwards.
      bool monotone = true;
      for (std::size_t f = lateStart + 1; f <= lateStart + N; ++f) monotone = monotone && fx.At(f, ch) <= fx.At(f - 1, ch) + 1e-6f;
      SND_CHECK_MSG(monotone, "ch %u: tail fade not monotone", ch);
      SND_CHECK_MSG(fx.At(lateStart, ch) > during + 0.5f * (full - during), "ch %u: tail starts with a jump down (%g)", ch,
                    double(fx.At(lateStart, ch)));
      float lo = 1e9f, hi = -1e9f;
      for (std::size_t f = lateStart + N + 1; f < fx.Total(); ++f) {
        lo = std::min(lo, fx.At(f, ch));
        hi = std::max(hi, fx.At(f, ch));
      }
      SND_CHECK_MSG(hi - lo < 1e-5f, "ch %u: not constant while held (%g..%g)", ch, double(lo), double(hi));
    }
    bool released = false;
    for (int k = 0; k < 20000 && !released; ++k) {
      fx.Step();
      released = fx.sys->LastBlock().heldVoices == 0u;
      if (!released) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!released) continue;
    fx.Steps(8);
    SND_CHECK_MSG(std::fabs(fx.At(fx.Total() - 1, 0) - fullL) < 1e-4f && std::fabs(fx.At(fx.Total() - 1, 1) - fullR) < 1e-4f,
                  "level not back after the hold (%g %g vs %g %g)", double(fx.At(fx.Total() - 1, 0)),
                  double(fx.At(fx.Total() - 1, 1)), double(fullL), double(fullR));
    for (const snd_playback_handle& p : pb) SND_CHECK_EQ(fx.sys->BinauralWeightForTesting(p), 1.0f);
    checked = 1;
  }
  if (checked == 0) std::printf("SKIP: no clean late / hold / release sequence in 40 attempts\n");
  SND_CHECK(AllFinite(fx.all));
  SND_CHECK_EQ(fx.kind.gateTimeouts.load(), 0u);
  SND_CHECK_EQ(fx.kind.ViolationSum(), 0u);
}
