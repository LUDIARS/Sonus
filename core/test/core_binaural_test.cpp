// Binaural hosting in core (device-adaptive audio WP-06): per-voice binaural on stereo renders,
// thinning with hysteresis and the kernel cap (F18), the mode crossfade, the output virtualiser
// for 4 / 6 / 8 channel renders, and "bit-identical when off".
//
// Expected values come from the design (FINAL F18, WP-06 §2-§6) and the kernel's documented
// constants (snd/dsp/binaural.hpp), never from the implementation's output:
//   swapFrames = max(shortFadeFrames, round(0.020 rate)) = 960 at 48 kHz; member bonus 15 %;
//   kernelCap = min(realTotal, capacity + max(1, capacity / 2)); LOD: N, 3N/4, N/2, N/4;
//   mode step = 1 / max(shortFadeFrames, fadeFrames) per frame; ITD at 90 deg = kMaxItdSeconds.
// LOD is off unless a test says otherwise; the mode is driven by System::SetSpatialModeForTesting.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "../src/binaural_host.hpp"
#include "../src/core_impl.hpp"
#include "harness.hpp"
#include "snd/dsp/binaural.hpp"

using namespace coretest;
using snd::HashId;

namespace {

constexpr snd::Id kObstruction = HashId("snd.obstruction");
constexpr std::uint32_t kKeepLimit = 0xFFFFFFFFu;
constexpr std::uint32_t kSwapFrames = 960;  // max(240, round(0.020 * 48000))

std::vector<float> Noise(std::size_t frames, std::uint32_t channels, std::uint32_t seed, float amp) {
  std::vector<float> d(frames * channels);
  std::uint32_t s = seed;
  for (float& v : d) {
    s = s * 1664525u + 1013904223u;
    v = amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return d;
}

snd_config Config(std::uint32_t realVoices = 16, std::uint32_t binaural = 16) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  c.max_binaural_voices = binaural;
  c.max_real_voices = realVoices;
  c.max_virtual_voices = std::max(64u, realVoices * 2u);
  c.max_playbacks = std::max(64u, realVoices * 2u);
  c.max_emitters = std::max(16u, realVoices + 8u);
  c.max_voice_channels = 8;
  c.memory.frame_arena_bytes = 512u << 10;
  c.memory.thread_arena_bytes = 1u << 20;
  return c;
}

// Buses: Sfx (row 0, send -> Reverb), Mono (row 1, 1 channel), Reverb (row 2), Zone (row 3, fed
// only by reverb-zone sends of voices), Master (row 4).
TestBank Bank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 4u, 0, 0, 0.0f, {}, {TBus::Send{2u, -9.0f, 0u}}});
  b.buses.push_back(TBus{HashId("Mono"), 4u, 1, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Reverb"), 4u, 0, 0, -6.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Zone"), 4u, 0, 0, -3.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("noise"), 1, 48000, Noise(48000, 1, 7u, 0.5f), 0, 48000});
  b.assets.push_back(TAsset{HashId("stereo"), 2, 48000, Noise(24000, 2, 11u, 0.4f), 0, 24000});
  b.assets.push_back(TAsset{HashId("tone"), 1, 48000, Sine(48000, 200.0, 48000, 0.3f), 0, 48000});
  std::vector<float> c6(24000 * 6, 0.0f), sl6(24000 * 6, 0.0f), bl4(24000 * 4, 0.0f), c8(24000 * 8, 0.0f);
  const std::vector<float> n = Noise(24000, 1, 23u, 0.4f);
  for (std::size_t i = 0; i < 24000; ++i) {
    c6[i * 6 + 2] = n[i];   // 5.1: C
    sl6[i * 6 + 4] = n[i];  // 5.1: SL
    bl4[i * 4 + 2] = n[i];  // quad: BL
    c8[i * 8 + 2] = n[i];   // 7.1: C
  }
  b.assets.push_back(TAsset{HashId("c6"), 6, 48000, c6, 0, 24000});
  b.assets.push_back(TAsset{HashId("sl6"), 6, 48000, sl6, 0, 24000});
  b.assets.push_back(TAsset{HashId("bl4"), 4, 48000, bl4, 0, 24000});
  b.assets.push_back(TAsset{HashId("c8"), 8, 48000, c8, 0, 24000});
  b.assets.push_back(TAsset{HashId("tone6"), 6, 48000, std::vector<float>(48000 * 6, 0.0f), 0, 48000});
  {
    const std::vector<float> s = Sine(48000, 200.0, 48000, 0.3f);
    for (std::size_t i = 0; i < 48000; ++i) b.assets.back().data[i * 6 + 2] = s[i];
  }
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::ReverbSend),
                            static_cast<unsigned>(bf::CurveCompose::Max), {{0, 0.5f}, {20, 0.5f}}});
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::Spread),
                            static_cast<unsigned>(bf::CurveCompose::Max), {{0, 1.0f}, {50, 1.0f}}});
  auto loop3d = [&](const char* name, std::uint32_t asset, std::uint32_t bus) {
    TEvent e = SimpleEvent(name, asset, bus);
    e.flags = bf::kEvent3D;
    e.tracks[0].clips[0].loopCount = 0;
    b.events.push_back(e);
  };
  loop3d("noise3d", 0, 0);
  loop3d("stereo3d", 1, 0);
  loop3d("tone3d", 2, 0);
  loop3d("mono3d", 0, 1);
  TEvent send = SimpleEvent("send3d", 0, 0);
  send.flags = bf::kEvent3D;
  send.tracks[0].clips[0].loopCount = 0;
  send.curves = {0u};
  b.events.push_back(send);
  auto loop2d = [&](const char* name, std::uint32_t asset) {
    TEvent e = SimpleEvent(name, asset, 0);
    e.tracks[0].clips[0].loopCount = 0;
    b.events.push_back(e);
  };
  TEvent diffuse = SimpleEvent("diffuse3d", 0, 0);  // spread 1 at every distance: no point share
  diffuse.flags = bf::kEvent3D;
  diffuse.tracks[0].clips[0].loopCount = 0;
  diffuse.curves = {1u};
  b.events.push_back(diffuse);
  loop2d("noise2d", 0);
  loop2d("c6", 3);
  loop2d("sl6", 4);
  loop2d("bl4", 5);
  loop2d("c8", 6);
  loop2d("tone6", 7);
  return b;
}

struct Rig {
  explicit Rig(const snd_config& cfg, std::uint32_t claimDelayUs = 0, const TestBank* bank = nullptr)
      : h(cfg, {}, nullptr, claimDelayUs) {
    SND_REQUIRE_EQ(h.created, SND_OK);
    const TestBank chosen = bank != nullptr ? *bank : Bank();
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("bank", chosen.Build(HashId("bank")))), SND_BANK_STATE_LOADED);
    Seat(0, {0, 0, 0}, {0, 0, 1}, 1.0f);
    h.Clear();
  }
  void Seat(std::uint32_t index, snd_vec3 pos, snd_vec3 fwd, float weight, std::uint32_t enabled = 1) {
    const snd_listener_desc l{pos, fwd, {0, 1, 0}, {0, 0, 0}, weight, enabled};
    SND_REQUIRE_EQ(h.sys->SetListener(index, &l), SND_OK);
  }
  snd_emitter_handle Emitter(float x, float y, float z) {
    const snd_emitter_handle e = h.sys->CreateEmitter();
    SND_CHECK(e.value != 0);
    Move(e, x, y, z);
    return e;
  }
  void Move(snd_emitter_handle e, float x, float y, float z) {
    const snd_vec3 p{x, y, z}, f{0, 0, 1}, v{0, 0, 0};
    SND_REQUIRE_EQ(h.sys->SetTransform(e, &p, &f, &v), SND_OK);
  }
  snd_playback_handle Play(const char* event, snd_emitter_handle e = snd_emitter_handle{0}) {
    const snd_playback_handle p = h.sys->Play(HashId(event), e, nullptr);
    SND_CHECK(p.value != 0);
    return p;
  }
  snd::core::System::BinauralInfo Info() const { return h.sys->GetBinauralInfo(); }
  float W(snd_playback_handle p) const { return h.sys->BinauralWeightForTesting(p); }
  Harness h;
};

// Largest |x[n] - x[n-1]| of channel c over frames [from, to) of interleaved audio.
float MaxStep(const std::vector<float>& x, std::uint32_t channels, std::uint32_t c, std::size_t from, std::size_t to) {
  float m = 0.0f;
  for (std::size_t n = std::max<std::size_t>(from, 1); n < to; ++n) {
    m = std::max(m, std::fabs(x[n * channels + c] - x[(n - 1) * channels + c]));
  }
  return m;
}

// Lag (frames) maximising sum_n L[n] R[n - lag]: positive = the left ear is late.
int LeftLag(const std::vector<float>& x, std::size_t from, std::size_t to, int maxLag) {
  int best = 0;
  double bestV = -1e300;
  for (int lag = -maxLag; lag <= maxLag; ++lag) {
    double s = 0;
    for (std::size_t n = from + static_cast<std::size_t>(maxLag); n + static_cast<std::size_t>(maxLag) < to; ++n) {
      const std::size_t m = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(n) - lag);
      s += static_cast<double>(x[n * 2]) * x[m * 2 + 1];
    }
    if (s > bestV) {
      bestV = s;
      best = lag;
    }
  }
  return best;
}

// Energy of the 4th difference (high-frequency weighted) of channel c.
double HfEnergy(const std::vector<float>& x, std::uint32_t channels, std::uint32_t c, std::size_t from, std::size_t to) {
  double e = 0;
  for (std::size_t n = from + 4; n < to; ++n) {
    const auto at = [&](std::size_t k) { return static_cast<double>(x[k * channels + c]); };
    const double d = at(n) - 4 * at(n - 1) + 6 * at(n - 2) - 4 * at(n - 3) + at(n - 4);
    e += d * d;
  }
  return e;
}

double Energy(const std::vector<float>& x, std::uint32_t channels, std::uint32_t c, std::size_t from, std::size_t to) {
  double e = 0;
  for (std::size_t n = from; n < to; ++n) e += static_cast<double>(x[n * channels + c]) * x[n * channels + c];
  return e;
}

bool AllFinite(const std::vector<float>& x) {
  return std::all_of(x.begin(), x.end(), [](float v) { return std::isfinite(v); });
}

// The scene of the A/B tests: two weighted seats, moving 3D voices, a curve send, a bus send,
// obstruction, a stereo voice. `mode(block)` runs before each block (test setter calls).
template <class Mode>
std::vector<float> Scene(std::uint32_t capacity, std::uint32_t blocks, Mode&& mode, std::vector<float>* weights = nullptr) {
  snd_config cfg = Config(16, capacity);
  cfg.listener_mode = SND_LISTENER_WEIGHTED;
  cfg.max_listeners = 2;
  Rig rig(cfg);
  rig.Seat(0, {0, 0, 0}, {0, 0, 1}, 0.7f);
  rig.Seat(1, {1, 0, -1}, {1, 0, 0}, 0.3f);
  const snd_emitter_handle a = rig.Emitter(-2, 0, 3), b = rig.Emitter(3, 1, -1), c = rig.Emitter(0.5f, 0, 6),
                           d = rig.Emitter(-4, 0, -2);
  SND_CHECK_EQ(rig.h.sys->SetParamEmitter(c, kObstruction, 0.5f), SND_OK);
  rig.Play("noise3d", a);
  rig.Play("stereo3d", b);
  const snd_playback_handle pc = rig.Play("send3d", c);
  rig.Play("tone3d", d);
  for (std::uint32_t k = 0; k < blocks; ++k) {
    const float s = static_cast<float>(k);
    rig.Move(a, -2 + 0.02f * s, 0, 3 - 0.01f * s);
    rig.Move(b, 3 - 0.02f * s, 1, -1 + 0.01f * s);
    mode(rig, k);
    rig.h.Step();
    if (weights != nullptr) weights->push_back(rig.Info().modeWeight);
  }
  (void)pc;
  return rig.h.all;
}

}  // namespace

// --- bit identity ------------------------------------------------------------------------------

SND_TEST(CoreBinaural, ModeOffIsBitIdentical) {
  constexpr std::uint32_t kBlocks = 200;
  auto pan = [](Rig& rig, std::uint32_t k) {
    if (k == 0) rig.h.sys->SetSpatialModeForTesting(false, kKeepLimit, 0.0f);
  };
  const std::vector<float> off = Scene(0, kBlocks, pan);
  const std::vector<float> panned = Scene(16, kBlocks, pan);
  SND_REQUIRE_EQ(off.size(), panned.size());
  SND_CHECK(std::any_of(off.begin(), off.end(), [](float v) { return std::fabs(v) > 0.01f; }));
  SND_CHECK_EQ(std::memcmp(off.data(), panned.data(), off.size() * sizeof(float)), 0);
  // pan -> binaural -> pan: identical again from the first block that starts with G = 0.
  std::vector<float> weights;
  const std::vector<float> switched = Scene(16, kBlocks, [](Rig& rig, std::uint32_t k) {
    if (k == 0) rig.h.sys->SetSpatialModeForTesting(false, kKeepLimit, 0.0f);
    if (k == 40) rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.05f);
    if (k == 100) rig.h.sys->SetSpatialModeForTesting(false, kKeepLimit, 0.05f);
  }, &weights);
  std::uint32_t first = 0;
  for (std::uint32_t k = 101; k < kBlocks; ++k) {
    if (weights[k - 1] == 0.0f) {
      first = k;
      break;
    }
  }
  SND_REQUIRE(first != 0u);
  SND_CHECK(first <= 101u + 10u);  // 0.05 s = 2400 frames < 10 blocks
  const std::size_t blockFloats = 256u * 2u;
  SND_CHECK(std::memcmp(off.data() + 60 * blockFloats, switched.data() + 60 * blockFloats, 20 * blockFloats * sizeof(float)) != 0);
  SND_CHECK_EQ(std::memcmp(off.data() + first * blockFloats, switched.data() + first * blockFloats,
                           (kBlocks - first) * blockFloats * sizeof(float)), 0);
  SND_CHECK_EQ(std::memcmp(off.data(), switched.data(), 40 * blockFloats * sizeof(float)), 0);
}

SND_TEST(CoreBinaural, SelectionStopsInPanMode) {
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, 3, 0.0f);
  snd_playback_handle p[6];
  for (int i = 0; i < 6; ++i) p[i] = rig.Play("noise3d", rig.Emitter(1.0f + static_cast<float>(i), 0, 1));
  rig.h.Steps(10);
  SND_CHECK_EQ(rig.Info().voicesFull, 3u);
  rig.h.sys->SetSpatialModeForTesting(false, kKeepLimit, 0.0f);
  // Fade 0 = shortFadeFrames (240) < one block: G is 0 after the next block.
  rig.h.Step();
  SND_CHECK_EQ(rig.Info().modeWeight, 0.0f);
  for (int k = 0; k < 100; ++k) {
    rig.h.Step();
    for (int i = 0; i < 6; ++i) SND_CHECK_EQ(rig.W(p[i]), 0.0f);
    SND_CHECK_EQ(rig.Info().voicesBinaural, 0u);
    SND_CHECK_EQ(rig.Info().voicesFull, 0u);
  }
  // Re-enable with 0.5 s: the nearest three are members at weight 1 in the first block (G0 = 0
  // jumps); only the mode weight ramps.
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.5f);
  rig.h.Step();
  for (int i = 0; i < 6; ++i) SND_CHECK_EQ(rig.W(p[i]), i < 3 ? 1.0f : 0.0f);
  SND_CHECK_NEAR(rig.Info().modeWeight, 256.0f / 24000.0f, 1e-6f);
  SND_CHECK_EQ(rig.Info().voicesFull, 3u);
}

// --- kernel cap (F18) ----------------------------------------------------------------------

namespace {
void Churn(std::uint32_t capacity, std::uint32_t limit, std::uint32_t expectCap, std::uint32_t expectPeak = 0) {
  snd_config cfg = Config(64, capacity);
  Rig rig(cfg);
  std::vector<snd_emitter_handle> em(64);
  std::vector<snd_playback_handle> pb(64);
  for (std::uint32_t i = 0; i < 64; ++i) {
    em[i] = rig.Emitter(0, 0, 60.0f + static_cast<float>(i));
    pb[i] = rig.Play("noise3d", em[i]);
  }
  rig.h.sys->SetSpatialModeForTesting(false, limit, 0.0f);
  rig.h.Steps(2);
  const auto info0 = rig.Info();
  SND_CHECK_EQ(info0.kernelCap, expectCap);
  // Group g of 16 voices nearest (1..2.5 m), the others 40+ m away.
  auto place = [&](std::uint32_t group) {
    for (std::uint32_t i = 0; i < 64; ++i) {
      const float a = 0.4f * static_cast<float>(i);
      const float r = i / 16u == group ? 1.0f + 0.1f * static_cast<float>(i % 16u) : 40.0f + static_cast<float>(i);
      rig.Move(em[i], r * std::sin(a), 0, r * std::cos(a));
    }
  };
  // F18 per block: N = min(limit, capacity), at most min(kernelCap, N + max(1, N / 2)) kernels.
  const std::uint32_t n = std::min(limit, std::min(capacity, 68u));
  const std::uint32_t bound = std::min(expectCap, n + std::max(1u, n / 2u));
  std::uint32_t over = 0, overBound = 0, peak = 0;
  for (std::uint32_t k = 0; k < 300; ++k) {
    if (k % 40 == 0) rig.h.sys->SetSpatialModeForTesting((k / 40) % 2 == 1, kKeepLimit, 0.0f);
    place(k % 4u);
    rig.h.Step();
    const auto info = rig.Info();
    if (info.voicesBinaural > expectCap) ++over;
    if (info.voicesBinaural > bound) ++overBound;
    peak = std::max(peak, info.voicesBinaural);
  }
  SND_CHECK_EQ(over, 0u);
  SND_CHECK_EQ(overBound, 0u);
  if (expectPeak != 0u) SND_CHECK_EQ(peak, expectPeak);  // the churn reaches the bound
  SND_CHECK(rig.Info().kernelPeak <= expectCap);
  SND_CHECK(rig.Info().kernelPeak > 0u);
  // The churn stops (mode on since block 280): the nearest set (a new group) becomes full within
  // swapFrames + 4 blocks.
  SND_CHECK_EQ(rig.Info().requested, 1u);
  const std::uint32_t group = (299u + 1u) % 4u;
  const std::uint32_t wanted = std::min(limit, 16u);
  std::uint32_t blocks = 0;
  for (; blocks < 40; ++blocks) {
    place(group);
    rig.h.Step();
    SND_CHECK(rig.Info().voicesBinaural <= expectCap);
    std::uint32_t full = 0;
    for (std::uint32_t i = group * 16u; i < group * 16u + 16u; ++i) full += rig.W(pb[i]) == 1.0f ? 1u : 0u;
    if (full == wanted) break;
  }
  SND_CHECK_MSG(blocks + 1u <= (kSwapFrames + 255u) / 256u + 4u, "full after %u blocks", blocks + 1u);
}
}  // namespace

SND_TEST(CoreBinaural, KernelCountIsCapped) {
  Churn(16, 16, 24);   // 16 + 8
  Churn(16, 8, 24, 12); // limit 8 below the capacity: the per-block bound is 8 + 4 = 12
  Churn(1, 1, 2);      // capacity 1: cap 2
  Churn(1000, 68, 68); // capacity = realTotal (64 + 4): cap = realTotal
}

SND_TEST(CoreBinaural, NewVoiceStartsAtItsTarget) {
  {  // inside the nearest N: weight 1 in its first block
    Rig rig(Config());
    rig.h.sys->SetSpatialModeForTesting(true, 2, 0.0f);
    rig.Play("noise3d", rig.Emitter(0, 0, 5));
    rig.h.Steps(8);
    const snd_playback_handle p = rig.Play("noise3d", rig.Emitter(1, 0, 1));
    rig.h.Step();
    SND_CHECK_EQ(rig.W(p), 1.0f);
  }
  {  // reuses the real slot of a far, demoted voice (2 real slots, no reserve)
    snd_config cfg = Config(2);
    cfg.fade_reserve_voices = 0;
    Rig rig(cfg);
    rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
    const snd_playback_handle a = rig.Play("noise3d", rig.Emitter(0, 0, 2));
    const snd_playback_handle b = rig.Play("noise3d", rig.Emitter(0, 0, 9));
    rig.h.Steps(8);
    SND_CHECK_EQ(rig.W(a), 1.0f);
    SND_CHECK_EQ(rig.W(b), 0.0f);
    rig.h.sys->SetSpatialModeForTesting(true, 2, 0.0f);
    rig.h.sys->Stop(b, 0.0f, nullptr);
    rig.h.Steps(3);
    const snd_playback_handle c = rig.Play("noise3d", rig.Emitter(1, 0, 2));
    rig.h.Step();
    SND_CHECK_EQ(rig.W(c), 1.0f);
  }
  {  // reuses the slot of a near member: no 15 % bonus (just outside the limit it stays at 0)
    snd_config cfg = Config(2);
    cfg.fade_reserve_voices = 0;
    Rig rig(cfg);
    rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
    const snd_playback_handle a = rig.Play("noise3d", rig.Emitter(0, 0, 2));
    const snd_playback_handle b = rig.Play("noise3d", rig.Emitter(3, 0, 0));
    rig.h.Steps(8);
    SND_CHECK_EQ(rig.W(a), 1.0f);
    // a stops (it renders one more, silent block as a member), then c takes its real slot at
    // 3.2 m in the block a is gone. With a's bonus c would win (3.2 x 0.85 < 3); without it b
    // (3 m) is the nearest.
    const snd_emitter_handle ec = rig.Emitter(0, 0, 3.2f);
    rig.h.sys->Stop(a, 0.0f, nullptr);
    rig.h.Step();
    SND_CHECK_EQ(rig.W(b), 0.0f);
    const snd_playback_handle c = rig.Play("noise3d", ec);
    rig.h.Step();
    rig.h.sys->Update();
    snd_stats st{};
    SND_REQUIRE_EQ(rig.h.sys->GetStats(&st), SND_OK);
    SND_CHECK_EQ(st.real_voices, 2u);  // c is real (in a's slot)
    SND_CHECK_EQ(rig.W(c), 0.0f);
    SND_CHECK_NEAR(rig.W(b), 256.0f / kSwapFrames, 1e-6f);  // b is promoted and ramps
  }
  {  // with the cap reached a new voice starts panned and ramps later
    Rig rig(Config(16, 2));  // capacity 2: kernelCap min(20, 2 + 1) = 3
    rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
    snd_emitter_handle e[4];
    snd_playback_handle p[4];
    for (int i = 0; i < 4; ++i) {
      e[i] = rig.Emitter(0, 0, 2.0f + 3.0f * static_cast<float>(i));
      p[i] = rig.Play("noise3d", e[i]);
    }
    rig.h.Steps(8);
    SND_CHECK_EQ(rig.Info().kernelCap, 3u);
    SND_CHECK_EQ(rig.W(p[0]), 1.0f);
    SND_CHECK_EQ(rig.W(p[1]), 1.0f);
    // 0 and 1 go far, 2 and 3 come near: 0 and 1 fade (2 kernels), one promotion fits.
    rig.Move(e[0], 0, 0, 30);
    rig.Move(e[1], 0, 0, 31);
    rig.Move(e[2], 0, 0, 2);
    rig.Move(e[3], 0, 0, 2.5f);
    rig.h.Step();
    SND_CHECK_EQ(rig.Info().voicesBinaural, 3u);
    SND_CHECK(rig.W(p[2]) > 0.0f);
    SND_CHECK_EQ(rig.W(p[3]), 0.0f);
    const snd_playback_handle n = rig.Play("noise3d", rig.Emitter(0, 0, 1));
    rig.h.Step();
    SND_CHECK_EQ(rig.W(n), 0.0f);  // nearest, but the cap is reached
    SND_CHECK(rig.Info().voicesBinaural <= 3u);
    bool reached = false;
    for (int k = 0; k < 12 && !reached; ++k) {
      rig.h.Step();
      SND_CHECK(rig.Info().voicesBinaural <= 3u);
      reached = rig.W(n) == 1.0f;
    }
    SND_CHECK(reached);
  }
}

SND_TEST(CoreBinaural, NonFinitePositionIsNotSelected) {
  const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
  {
    Rig rig(Config());
    rig.h.sys->SetSpatialModeForTesting(true, 3, 0.0f);
    const snd_playback_handle near1 = rig.Play("noise3d", rig.Emitter(1, 0, 1));
    const snd_playback_handle near2 = rig.Play("noise3d", rig.Emitter(-1, 0, 2));
    const snd_playback_handle bad1 = rig.Play("noise3d", rig.Emitter(nan, 0, 1));
    const snd_playback_handle bad2 = rig.Play("noise3d", rig.Emitter(inf, 0, 0));
    const snd_playback_handle bad3 = rig.Play("noise3d", rig.Emitter(0, -inf, 0));
    const snd_playback_handle bad4 = rig.Play("noise3d", rig.Emitter(1e30f, 1e30f, 0));
    for (int k = 0; k < 10; ++k) {
      rig.h.Step();
      SND_CHECK_EQ(rig.W(near1), 1.0f);
      SND_CHECK_EQ(rig.W(near2), 1.0f);
      SND_CHECK_EQ(rig.W(bad1), 0.0f);
      SND_CHECK_EQ(rig.W(bad2), 0.0f);
      SND_CHECK_EQ(rig.W(bad3), 0.0f);
      SND_CHECK_EQ(rig.W(bad4), 0.0f);
    }
    SND_CHECK_EQ(rig.Info().voicesFull, 2u);
  }
  {  // listener at NaN: no voice is selected
    Rig rig(Config());
    rig.h.sys->SetSpatialModeForTesting(true, 3, 0.0f);
    const snd_playback_handle a = rig.Play("noise3d", rig.Emitter(1, 0, 1));
    rig.h.Steps(5);
    SND_CHECK_EQ(rig.W(a), 1.0f);
    rig.Seat(0, {nan, 0, 0}, {0, 0, 1}, 1.0f);
    rig.h.Steps(8);
    SND_CHECK_EQ(rig.W(a), 0.0f);
    SND_CHECK_EQ(rig.Info().voicesBinaural, 0u);
  }
}

// --- the per-voice image -------------------------------------------------------------------------

SND_TEST(CoreBinaural, RightEmitterLeadsAndIsLouderRight) {
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  rig.Play("noise3d", rig.Emitter(3, 0, 0));
  rig.h.Steps(40);
  const std::size_t from = 8 * 256, to = 40 * 256;
  const int lag = LeftLag(rig.h.all, from, to, 60);
  // Woodworth ITD at 90 deg (kMaxItdSeconds = 0.656 ms = 31.5 frames); the head-shadow shelves add
  // at most (alphaMax) / beta = 2.644 / 7840 s = 0.34 ms of group delay (binaural.hpp constants).
  const double itd = static_cast<double>(lag) / 48000.0;
  snd::test::Note("left lag %d frames (%.3f ms)", lag, itd * 1e3);
  SND_CHECK(lag > 0);
  SND_CHECK(std::fabs(itd - snd::dsp::kMaxItdSeconds) <= 0.34e-3);
  const double ild = 10.0 * std::log10(HfEnergy(rig.h.all, 2, 1, from, to) / HfEnergy(rig.h.all, 2, 0, from, to));
  snd::test::Note("HF ILD %.1f dB", ild);
  SND_CHECK(ild > 10.0);
}

SND_TEST(CoreBinaural, ElevationReachesTheVoice) {
  auto run = [](float x, float y, float z) {
    snd_config cfg = Config();
    cfg.binaural_quality = SND_BINAURAL_QUALITY_PINNA;
    Rig rig(cfg);
    rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
    rig.Play("noise3d", rig.Emitter(x, y, z));
    rig.h.Steps(20);
    return rig.h.all;
  };
  const std::vector<float> above = run(0, 3, 0), front = run(0, 0, 3);
  bool same = true;
  for (std::size_t n = 0; n < above.size() / 2; ++n) same = same && above[2 * n] == above[2 * n + 1];
  SND_CHECK(same);  // median plane: L == R bit-exactly
  double diff = 0, ref = 0;
  for (std::size_t n = 4 * 512; n < above.size(); ++n) {
    diff += (above[n] - front[n]) * (above[n] - front[n]);
    ref += front[n] * front[n];
  }
  SND_CHECK(ref > 0.0);
  SND_CHECK(diff / ref > 0.01);  // the elevation changes the image
}

SND_TEST(CoreBinaural, FrozenEmitterKeepsDirection) {
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  const snd_emitter_handle e = rig.Emitter(3, 0, 0);
  const snd_playback_handle p = rig.Play("noise3d", e);
  rig.h.Steps(20);
  SND_REQUIRE_EQ(rig.h.sys->DestroyEmitter(e), SND_OK);
  rig.h.Steps(20);
  SND_CHECK_EQ(rig.W(p), 1.0f);
  const std::size_t b = 256;
  const double before = 10 * std::log10(Energy(rig.h.all, 2, 1, 10 * b, 20 * b) / Energy(rig.h.all, 2, 0, 10 * b, 20 * b));
  const double after = 10 * std::log10(Energy(rig.h.all, 2, 1, 22 * b, 40 * b) / Energy(rig.h.all, 2, 0, 22 * b, 40 * b));
  SND_CHECK(before > 3.0);
  SND_CHECK_NEAR(after, before, 1.0);
  SND_CHECK_EQ(LeftLag(rig.h.all, 22 * b, 40 * b, 60), LeftLag(rig.h.all, 4 * b, 20 * b, 60));
  // No step at the destroy: the level per block stays within 1 dB.
  for (std::size_t k = 15; k < 30; ++k) {
    const double e0 = Energy(rig.h.all, 2, 0, k * b, (k + 1) * b) + Energy(rig.h.all, 2, 1, k * b, (k + 1) * b);
    const double e1 = Energy(rig.h.all, 2, 0, (k + 1) * b, (k + 2) * b) + Energy(rig.h.all, 2, 1, (k + 1) * b, (k + 2) * b);
    SND_CHECK(std::fabs(10 * std::log10(e1 / e0)) < 1.5);
  }
}

// --- the mode crossfade -----------------------------------------------------------------------

SND_TEST(CoreBinaural, ModeCrossfadeIsLinearAndClickFree) {
  auto run = [](bool from, bool switchIt, std::vector<float>* weights) {
    Rig rig(Config());
    rig.h.sys->SetSpatialModeForTesting(from, kKeepLimit, 0.0f);
    rig.Play("tone3d", rig.Emitter(2, 0, 1));
    rig.Play("tone3d", rig.Emitter(-1, 0, -2));
    rig.h.Steps(10);
    if (switchIt) rig.h.sys->SetSpatialModeForTesting(!from, kKeepLimit, 0.5f);
    for (int k = 0; k < 120; ++k) {
      rig.h.Step();
      if (weights != nullptr) weights->push_back(rig.Info().modeWeight);
    }
    return rig.h.all;
  };
  const std::vector<float> panRef = run(false, false, nullptr), binRef = run(true, false, nullptr);
  float limit = 0.0f;
  for (std::uint32_t c = 0; c < 2; ++c) {
    limit = std::max(limit, MaxStep(panRef, 2, c, 10 * 256, 130 * 256));
    limit = std::max(limit, MaxStep(binRef, 2, c, 10 * 256, 130 * 256));
  }
  for (bool from : {false, true}) {
    std::vector<float> w;
    const std::vector<float> x = run(from, true, &w);
    const float step = 256.0f / (0.5f * 48000.0f);
    float prev = from ? 1.0f : 0.0f;
    for (std::size_t k = 0; k < w.size(); ++k) {
      const float expect = from ? std::max(0.0f, prev - step) : std::min(1.0f, prev + step);
      SND_CHECK_NEAR(w[k], expect, 1e-5f);
      prev = w[k];
    }
    SND_CHECK_EQ(w.back(), from ? 0.0f : 1.0f);
    for (std::uint32_t c = 0; c < 2; ++c) SND_CHECK(MaxStep(x, 2, c, 10 * 256, 130 * 256) <= 1.1f * limit);
  }
}

// --- thinning ---------------------------------------------------------------------------------

SND_TEST(CoreBinaural, ThinningKeepsNearestN) {
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, 3, 0.0f);
  snd_playback_handle p[8];
  const int order[8] = {5, 2, 7, 0, 4, 1, 6, 3};  // started out of distance order
  for (int i : order) {
    const float r = 1.0f + static_cast<float>(i), a = 0.7f * static_cast<float>(i);
    p[i] = rig.Play("noise3d", rig.Emitter(r * std::sin(a), 0, r * std::cos(a)));
  }
  rig.h.Steps(1 + (kSwapFrames + 255) / 256);
  for (int i = 0; i < 8; ++i) SND_CHECK_EQ(rig.W(p[i]), i < 3 ? 1.0f : 0.0f);
  SND_CHECK_EQ(rig.Info().voicesFull, 3u);
  SND_CHECK_EQ(rig.Info().voicesBinaural, 3u);
  SND_CHECK_EQ(rig.Info().voiceLimit, 3u);
}

SND_TEST(CoreBinaural, ThinningTieBreakIsRealSlot) {
  auto run = [](std::vector<float>* audio) {
    Rig rig(Config());
    rig.h.sys->SetSpatialModeForTesting(false, 3, 0.0f);
    // Six voices at exactly 3 m, started one per block (real slots 0..5 in start order).
    const float pos[6][3] = {{0, 0, -3}, {3, 0, 0}, {0, 3, 0}, {-3, 0, 0}, {0, -3, 0}, {0, 0, 3}};
    std::vector<snd_playback_handle> p;
    for (const auto& q : pos) {
      p.push_back(rig.Play("noise3d", rig.Emitter(q[0], q[1], q[2])));
      rig.h.Step();
    }
    rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
    rig.h.Steps(6);
    std::vector<float> w;
    for (auto h : p) w.push_back(rig.W(h));
    *audio = rig.h.all;
    return w;
  };
  std::vector<float> a1, a2;
  const std::vector<float> w1 = run(&a1), w2 = run(&a2);
  for (std::size_t i = 0; i < 6; ++i) SND_CHECK_EQ(w1[i], i < 3 ? 1.0f : 0.0f);
  SND_CHECK(w1 == w2);
  SND_REQUIRE_EQ(a1.size(), a2.size());
  SND_CHECK_EQ(std::memcmp(a1.data(), a2.data(), a1.size() * sizeof(float)), 0);
}

SND_TEST(CoreBinaural, HysteresisPreventsFlapping) {
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
  const snd_emitter_handle ea = rig.Emitter(0, 0, 4.0f), eb = rig.Emitter(0, 0, 4.2f);
  const snd_playback_handle a = rig.Play("noise3d", ea), b = rig.Play("noise3d", eb);
  rig.h.Steps(6);
  SND_CHECK_EQ(rig.W(a), 1.0f);
  for (int k = 0; k < 60; ++k) {  // 4.05 / 4.15 m, the nearer one changes every block
    const bool odd = (k & 1) != 0;
    rig.Move(ea, 0, 0, odd ? 4.15f : 4.05f);
    rig.Move(eb, 0, 0, odd ? 4.05f : 4.15f);
    rig.h.Step();
    SND_CHECK_EQ(rig.W(a), 1.0f);
    SND_CHECK_EQ(rig.W(b), 0.0f);
  }
  // Beyond 15 %: b at 3.4 m < 0.85 x 4.15 = 3.53 m. The swap takes 960 frames, linear.
  rig.Move(ea, 0, 0, 4.15f);
  rig.Move(eb, 0, 0, 3.4f);
  for (int k = 1; k <= 4; ++k) {
    rig.h.Step();
    const float t = std::min(1.0f, 256.0f * static_cast<float>(k) / kSwapFrames);
    SND_CHECK_NEAR(rig.W(b), t, 1e-5f);
    SND_CHECK_NEAR(rig.W(a), 1.0f - t, 1e-5f);
  }
}

SND_TEST(CoreBinaural, PromotionIsClickFree) {
  // b moves in slowly and crosses 0.85 x a's distance (limit 1). References: the same motion with
  // both voices panned, and with both binaural (limit 16): the crossing must add no larger step.
  auto run = [](bool binaural, std::uint32_t limit, std::vector<float>* weights) {
    Rig rig(Config());
    rig.h.sys->SetSpatialModeForTesting(binaural, limit, 0.0f);
    rig.Play("tone3d", rig.Emitter(-1, 0, 3));
    const snd_emitter_handle eb = rig.Emitter(4, 0, 4);
    const snd_playback_handle b = rig.Play("tone3d", eb);
    rig.h.Steps(10);
    for (int k = 0; k < 160; ++k) {
      const float r = 5.6f - 0.025f * static_cast<float>(k);
      rig.Move(eb, r * 0.70710678f, 0, r * 0.70710678f);
      rig.h.Step();
      if (weights != nullptr) weights->push_back(rig.W(b));
    }
    return rig.h.all;
  };
  std::vector<float> w;
  const std::vector<float> x = run(true, 1, &w), pan = run(false, 16, nullptr), all = run(true, 16, nullptr);
  std::size_t first = 0;
  while (first < w.size() && w[first] == 0.0f) ++first;
  SND_REQUIRE(first > 0u && first + 4 < w.size());
  for (std::size_t k = 0; k < 4; ++k) {
    SND_CHECK_NEAR(w[first + k], std::min(1.0f, 256.0f * static_cast<float>(k + 1) / kSwapFrames), 1e-5f);
  }
  for (std::uint32_t c = 0; c < 2; ++c) {
    const std::size_t from = 10 * 256, to = 170 * 256;
    const float limit = std::max(MaxStep(pan, 2, c, from, to), MaxStep(all, 2, c, from, to));
    SND_CHECK(MaxStep(x, 2, c, from, to) <= 1.1f * limit);
  }
}

SND_TEST(CoreBinaural, VoiceWithoutPointShareIsNotSelected) {
  // The dominant seat's point share w b (1 - s) is 0 at spread 1: such a voice runs no kernel, so
  // it must not take a place; the farther point voice is the member (N = 1).
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
  const snd_playback_handle diffuse = rig.Play("diffuse3d", rig.Emitter(0.5f, 0, 1));
  const snd_playback_handle point = rig.Play("noise3d", rig.Emitter(2, 0, 3));
  rig.h.Steps(6);
  SND_CHECK_EQ(rig.W(diffuse), 0.0f);
  SND_CHECK_EQ(rig.W(point), 1.0f);
  SND_CHECK_EQ(rig.Info().voicesBinaural, 1u);  // the counters agree with the kernels run
  SND_CHECK_EQ(rig.Info().voicesFull, 1u);
}

SND_TEST(CoreBinaural, LodLowersTheLimit) {
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  const std::uint32_t expect[4] = {16, 12, 8, 4};
  for (std::uint32_t lod = 0; lod < 4; ++lod) {
    rig.h.sys->SetLodLevelForTesting(lod);
    rig.h.Step();
    SND_CHECK_EQ(rig.Info().voiceLimit, expect[lod]);
  }
}

SND_TEST(CoreBinaural, OnlyStereoBusAnd3D) {
  auto run = [](bool binaural, std::vector<float>* w) {
    Rig rig(Config());
    rig.h.sys->SetSpatialModeForTesting(binaural, kKeepLimit, 0.0f);
    const snd_playback_handle flat = rig.Play("noise2d");
    const snd_playback_handle mono = rig.Play("mono3d", rig.Emitter(2, 0, 1));
    rig.h.Steps(30);
    w->push_back(rig.W(flat));
    w->push_back(rig.W(mono));
    return rig.h.all;
  };
  std::vector<float> wb, wp;
  const std::vector<float> b = run(true, &wb), p = run(false, &wp);
  SND_CHECK_EQ(wb[0], 0.0f);
  SND_CHECK_EQ(wb[1], 0.0f);
  SND_REQUIRE_EQ(b.size(), p.size());
  SND_CHECK_EQ(std::memcmp(b.data(), p.data(), b.size() * sizeof(float)), 0);
}

SND_TEST(CoreBinaural, WeightedListenersUseDominantSeat) {
  // Two seats at the same place: seat 0 faces +z (the emitter is on its right), seat 1 faces -z
  // (on its left). Expected: (dominant weight) x binaural of the dominant seat alone + (other
  // weight) x pan of the other seat alone (same distance, so the weights are the seat weights).
  auto run = [](float w0, float w1, bool enable0, bool enable1, bool binaural) {
    snd_config cfg = Config();
    cfg.listener_mode = SND_LISTENER_WEIGHTED;
    cfg.max_listeners = 2;
    Rig rig(cfg);
    rig.Seat(0, {0, 0, 0}, {0, 0, 1}, w0, enable0 ? 1u : 0u);
    rig.Seat(1, {0, 0, 0}, {0, 0, -1}, w1, enable1 ? 1u : 0u);
    rig.h.sys->SetSpatialModeForTesting(binaural, kKeepLimit, 0.0f);
    rig.Play("noise3d", rig.Emitter(3, 0, 0.5f));
    rig.h.Steps(20);
    return rig.h.all;
  };
  const std::vector<float> both = run(0.8f, 0.2f, true, true, true);
  const std::vector<float> bin0 = run(1, 1, true, false, true), pan1 = run(1, 1, false, true, false);
  const std::vector<float> bothSwapped = run(0.2f, 0.8f, true, true, true);
  const std::vector<float> bin1 = run(1, 1, false, true, true), pan0 = run(1, 1, true, false, false);
  double err = 0, errSwapped = 0, peak = 0;
  for (std::size_t n = 4 * 512; n < both.size(); ++n) {
    err = std::max(err, std::fabs(both[n] - (0.8 * bin0[n] + 0.2 * pan1[n])));
    errSwapped = std::max(errSwapped, std::fabs(bothSwapped[n] - (0.8 * bin1[n] + 0.2 * pan0[n])));
    peak = std::max(peak, std::fabs(static_cast<double>(both[n])));
  }
  snd::test::Note("max error %.3g / %.3g (peak %.3f)", err, errSwapped, peak);
  SND_CHECK(peak > 0.05);
  SND_CHECK(err < 1e-5 * std::max(1.0, peak) * 10);
  SND_CHECK(errSwapped < 1e-5 * std::max(1.0, peak) * 10);
}

SND_TEST(CoreBinaural, SendsStayPanned) {
  // The listener stands in a reverb zone: the Zone bus gets only the voices' aux sends (seat
  // matrices), so it must not change; the direct path (Sfx) does.
  auto run = [](bool binaural, snd_meter* zone, snd_meter* sfx) {
    Rig rig(Config());
    const snd_emitter_handle room = rig.h.sys->CreateEmitter();
    const snd_vec3 half{20, 20, 20};
    SND_REQUIRE_EQ(rig.h.sys->SetEmitterShape(room, SND_EMITTER_SHAPE_BOX, &half), SND_OK);
    SND_REQUIRE_EQ(rig.h.sys->SetReverbZone(room, HashId("Zone"), 0.6f, 4.0f), SND_OK);
    rig.h.sys->SetSpatialModeForTesting(binaural, kKeepLimit, 0.0f);
    rig.Play("noise3d", rig.Emitter(2, 0, 1));
    rig.Play("stereo3d", rig.Emitter(-1, 0, 3));
    rig.h.Steps(30);
    SND_REQUIRE_EQ(rig.h.sys->GetMeter(HashId("Zone"), zone), SND_OK);
    SND_REQUIRE_EQ(rig.h.sys->GetMeter(HashId("Sfx"), sfx), SND_OK);
  };
  snd_meter zb{}, zp{}, sb{}, sp{};
  run(true, &zb, &sb);
  run(false, &zp, &sp);
  SND_CHECK(zp.rms[0] > 0.0f);
  for (int c = 0; c < 2; ++c) {
    SND_CHECK_EQ(zb.peak[c], zp.peak[c]);
    SND_CHECK_EQ(zb.rms[c], zp.rms[c]);
  }
  SND_CHECK(sb.rms[0] != sp.rms[0] || sb.rms[1] != sp.rms[1]);  // the direct path did change
}

SND_TEST(CoreBinaural, NoCapacityMeansNoBinaural) {
  auto run = [](std::uint32_t capacity, bool binaural, snd::core::System::BinauralInfo* info) {
    Rig rig(Config(16, capacity));
    rig.h.sys->SetSpatialModeForTesting(binaural, kKeepLimit, 0.0f);
    rig.Play("noise3d", rig.Emitter(2, 0, 1));
    rig.Play("stereo3d", rig.Emitter(-2, 0, 1));
    rig.h.Steps(20);
    *info = rig.Info();
    return rig.h.all;
  };
  snd::core::System::BinauralInfo i0{}, i1{};
  const std::vector<float> none = run(0, true, &i0), pan = run(16, false, &i1);
  SND_CHECK_EQ(i0.path, static_cast<std::uint32_t>(SND_BINAURAL_PATH_NONE));
  SND_CHECK_EQ(i0.capacity, 0u);
  SND_CHECK_EQ(i0.requested, 0u);
  SND_CHECK_EQ(i0.modeWeight, 0.0f);
  SND_CHECK_EQ(i1.path, static_cast<std::uint32_t>(SND_BINAURAL_PATH_VOICE));
  SND_REQUIRE_EQ(none.size(), pan.size());
  SND_CHECK_EQ(std::memcmp(none.data(), pan.data(), none.size() * sizeof(float)), 0);
}

// --- output virtualiser ---------------------------------------------------------------------

SND_TEST(CoreBinaural, VirtualiserFoldsSurround) {
  auto run = [](std::uint32_t channels, const char* event, std::uint32_t capacity, bool binaural, float fade,
                int switchAt, snd::core::System::BinauralInfo* info) {
    snd_config cfg = Config(16, capacity);
    cfg.output_channels = channels;
    Rig rig(cfg);
    rig.h.sys->SetSpatialModeForTesting(switchAt < 0 ? binaural : !binaural, kKeepLimit, 0.0f);
    rig.Play(event);
    for (int k = 0; k < 40; ++k) {
      if (k == switchAt) rig.h.sys->SetSpatialModeForTesting(binaural, kKeepLimit, fade);
      rig.h.Step();
    }
    if (info != nullptr) *info = rig.Info();
    return rig.h.all;
  };
  struct Case {
    std::uint32_t channels;
    const char* centre;  // signal on C (or nullptr)
    const char* left;    // signal on a left surround / rear
  };
  for (const Case& cs : {Case{6, "c6", "sl6"}, Case{8, "c8", nullptr}, Case{4, nullptr, "bl4"}}) {
    const std::uint32_t ch = cs.channels;
    snd::core::System::BinauralInfo info{};
    if (cs.centre != nullptr) {
      const std::vector<float> x = run(ch, cs.centre, 16, true, 0, -1, &info);
      SND_CHECK_EQ(info.path, static_cast<std::uint32_t>(SND_BINAURAL_PATH_VIRTUALISER));
      SND_CHECK_EQ(info.modeWeight, 1.0f);
      bool zero = true, symmetric = true;
      double energy = 0;
      for (std::size_t n = 256; n < x.size() / ch; ++n) {  // G = 1 from the second block
        for (std::uint32_t c = 2; c < ch; ++c) zero = zero && x[n * ch + c] == 0.0f;
        symmetric = symmetric && x[n * ch] == x[n * ch + 1];
        energy += x[n * ch] * x[n * ch];
      }
      SND_CHECK(zero);
      SND_CHECK(symmetric);
      SND_CHECK(energy > 1.0);
      // G = 0 is bit-identical to capacity 0 (pan).
      const std::vector<float> pan = run(ch, cs.centre, 16, false, 0, -1, nullptr);
      const std::vector<float> none = run(ch, cs.centre, 0, true, 0, -1, nullptr);
      SND_REQUIRE_EQ(pan.size(), none.size());
      SND_CHECK_EQ(std::memcmp(pan.data(), none.data(), pan.size() * sizeof(float)), 0);
    }
    if (cs.left != nullptr) {
      const std::vector<float> x = run(ch, cs.left, 16, true, 0, -1, nullptr);
      std::vector<float> lr;
      for (std::size_t n = 0; n < x.size() / ch; ++n) {
        lr.push_back(x[n * ch]);
        lr.push_back(x[n * ch + 1]);
      }
      const int lag = LeftLag(lr, 4 * 256, 40 * 256, 60);
      SND_CHECK_MSG(lag < 0, "%u channels: left lag %d (the right ear must be late)", ch, lag);
    }
  }
  // The ramp has no step: a 200 Hz tone on C of 5.1, crossfade 0.1 s both ways.
  const std::vector<float> panRef = run(6, "tone6", 16, false, 0, -1, nullptr);
  const std::vector<float> binRef = run(6, "tone6", 16, true, 0, -1, nullptr);
  float limit = 0.0f;
  for (std::uint32_t c = 0; c < 6; ++c) {
    limit = std::max(limit, MaxStep(panRef, 6, c, 256, 40 * 256));
    limit = std::max(limit, MaxStep(binRef, 6, c, 256, 40 * 256));
  }
  for (bool to : {true, false}) {
    const std::vector<float> x = run(6, "tone6", 16, to, 0.1f, 10, nullptr);
    for (std::uint32_t c = 0; c < 6; ++c) SND_CHECK(MaxStep(x, 6, c, 256, 40 * 256) <= 1.1f * limit);
  }
}

// --- threads, late chunks, determinism ---------------------------------------------------------

namespace {
std::vector<float> ParallelScene(std::uint32_t workers, std::uint32_t* lateBlocks) {
  snd_config cfg = Config(16);
  cfg.jobs.realtime_workers = workers;
  cfg.jobs.voices_per_chunk = 2;
  cfg.tuning.rt_spin_microseconds = 5000000;
  Rig rig(cfg);
  rig.h.sys->SetSpatialModeForTesting(true, 6, 0.0f);
  std::vector<snd_emitter_handle> e;
  for (int i = 0; i < 12; ++i) {
    const float a = 0.5f * static_cast<float>(i);
    e.push_back(rig.Emitter(2.0f * std::sin(a), 0, 2.0f * std::cos(a)));
    rig.Play(i % 3 == 0 ? "stereo3d" : "noise3d", e.back());
  }
  for (std::uint32_t k = 0; k < 120; ++k) {
    for (int i = 0; i < 12; ++i) {
      const float a = 0.5f * static_cast<float>(i) + 0.02f * static_cast<float>(k);
      const float r = 1.0f + static_cast<float>((i + static_cast<int>(k) / 10) % 12);
      rig.Move(e[static_cast<std::size_t>(i)], r * std::sin(a), 0, r * std::cos(a));
    }
    if (k == 60) rig.h.sys->SetSpatialModeForTesting(false, kKeepLimit, 0.05f);
    if (k == 90) rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.05f);
    rig.h.Step();
    if (rig.h.sys->LastBlock().lateChunks != 0u) ++*lateBlocks;
  }
  return rig.h.all;
}
}  // namespace

SND_TEST(CoreBinaural, ParallelEqualsSerial) {
  std::uint32_t lateSerial = 0, lateParallel = 0;
  const std::vector<float> serial = ParallelScene(0, &lateSerial);
  const std::vector<float> parallel = ParallelScene(2, &lateParallel);
  SND_REQUIRE_EQ(lateParallel, 0u);
  SND_REQUIRE_EQ(serial.size(), parallel.size());
  SND_CHECK_EQ(std::memcmp(serial.data(), parallel.data(), serial.size() * sizeof(float)), 0);
}

SND_TEST(CoreBinaural, LateChunkHoldFadesBinauralTail) {
  snd_config cfg = Config(16);
  cfg.jobs.realtime_workers = 2;
  cfg.jobs.voices_per_chunk = 1;
  cfg.tuning.rt_spin_microseconds = 20000;
  Rig rig(cfg);
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  // Two 200 Hz tones fully binaural (blend 1, spread 0: the pan matrix is empty), so a tail that
  // missed the binaural share would start the D-15 fade from about 0 instead of the last value.
  rig.Play("tone3d", rig.Emitter(2, 0, 1));
  rig.Play("tone3d", rig.Emitter(-1, 0, 2));
  rig.h.Steps(20);
  const float staticStep = std::max(MaxStep(rig.h.all, 2, 0, 10 * 256, 20 * 256), MaxStep(rig.h.all, 2, 1, 10 * 256, 20 * 256));
  SND_REQUIRE(staticStep > 0.0f);
  std::uint32_t held = 0, cycles = 0;
  for (int cycle = 0; cycle < 3; ++cycle) {
    rig.h.sample.CloseGate();
    bool late = false;
    for (int i = 0; i < 20000 && !late; ++i) {
      rig.h.Step();
      late = rig.h.sys->LastBlock().lateChunks != 0u;
      if (!late) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    SND_CHECK(late);
    const std::size_t lateBlock = rig.h.TotalFrames() / 256u - 1u;
    for (int k = 0; k < 3; ++k) {
      rig.h.Step();
      held += rig.h.sys->LastBlock().heldVoices != 0u ? 1u : 0u;
    }
    rig.h.sample.OpenGate();
    // The hold starts in the late block: its tail fade (D-15) must start from the last frame that
    // was heard, binaural share included: no step from the block before through the fade.
    if (late) {
      ++cycles;
      for (std::uint32_t c = 0; c < 2; ++c) {
        const float steps = MaxStep(rig.h.all, 2, c, lateBlock * 256u - 2u, (lateBlock + 3u) * 256u);
        SND_CHECK_MSG(steps <= 1.5f * staticStep, "cycle %d channel %u: step %.4f, static %.4f", cycle, c, steps, staticStep);
      }
    }
    for (int k = 0; k < 2000; ++k) {
      rig.h.Step();
      if (rig.h.sys->LastBlock().heldVoices == 0u && rig.h.sys->LastBlock().lateChunks == 0u) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    rig.h.Steps(10);
    // After the release the voice plays binaurally again (its state was reset, no NaN); counted
    // only when no chunk was late again in this block (a slow machine may hold a voice anew).
    if (rig.h.sys->LastBlock().heldVoices == 0u) SND_CHECK_EQ(rig.Info().voicesFull, 2u);
  }
  SND_CHECK(cycles > 0u);
  SND_CHECK(held > 0u);
  SND_CHECK(AllFinite(rig.h.all));
  // Not checked here: the release itself (D-43 catch-up, fade in) has a source-side
  // discontinuity about 16 frames into the fade in pan mode too (the resampler keeps its history
  // while the playhead jumps); its size depends on the timing of the hold.
}

namespace {
// One voice per chunk; the member is in real slot 0 or 1, so whichever chunk the gated worker
// takes, one of the two runs holds the member.
void HeldVoiceRun(bool memberFirst) {
  snd_config cfg = Config(16);
  cfg.jobs.realtime_workers = 2;
  cfg.jobs.voices_per_chunk = 1;
  cfg.tuning.rt_spin_microseconds = 20000;
  Rig rig(cfg);
  rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
  const snd_emitter_handle near = rig.Emitter(1, 0, 1), far = rig.Emitter(-2, 0, 2);
  const snd_playback_handle first = rig.Play("tone3d", memberFirst ? near : far);
  rig.h.Step();  // started in different blocks: real slots 0 and 1 in start order
  const snd_playback_handle second = rig.Play("tone3d", memberFirst ? far : near);
  const snd_playback_handle a = memberFirst ? first : second, b = memberFirst ? second : first;
  rig.h.Steps(10);
  SND_REQUIRE_EQ(rig.W(a), 1.0f);
  SND_REQUIRE_EQ(rig.W(b), 0.0f);
  std::uint32_t held = 0;
  for (int cycle = 0; cycle < 3; ++cycle) {
    rig.h.sample.CloseGate();
    bool late = false;
    for (int i = 0; i < 20000 && !late; ++i) {
      rig.h.Step();
      late = rig.h.sys->LastBlock().lateChunks != 0u;
      if (!late) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (int k = 0; k < 4; ++k) {
      rig.h.Step();
      held += rig.h.sys->LastBlock().heldVoices != 0u ? 1u : 0u;
      SND_CHECK_EQ(rig.W(a), 1.0f);
      SND_CHECK_EQ(rig.W(b), 0.0f);
      SND_CHECK(rig.Info().voicesBinaural <= 1u);
    }
    rig.h.sample.OpenGate();
    for (int k = 0; k < 2000; ++k) {
      rig.h.Step();
      SND_CHECK_EQ(rig.W(a), 1.0f);
      SND_CHECK_EQ(rig.W(b), 0.0f);
      if (rig.h.sys->LastBlock().heldVoices == 0u && rig.h.sys->LastBlock().lateChunks == 0u) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    for (int k = 0; k < 4; ++k) {
      rig.h.Step();
      SND_CHECK_EQ(rig.W(a), 1.0f);
      SND_CHECK_EQ(rig.W(b), 0.0f);
    }
  }
  SND_CHECK(held > 0u);
  SND_CHECK(AllFinite(rig.h.all));
}
}  // namespace

SND_TEST(CoreBinaural, HeldVoiceKeepsItsPlace) {
  // D-43: a voice held by a late chunk is not advanced; a member keeps its place (the next
  // nearest is not promoted for the hold) and nothing ramps across the hold and the release.
  HeldVoiceRun(true);
  HeldVoiceRun(false);
}

// --- live rerouting (a binaural voice moved onto a bus that is not stereo) ----------------------

namespace {
// Buses: A2 (row 0, stereo, parent Mono), B2 (row 1, stereo, parent Six), Mono (row 2, 1 channel),
// Six (row 3, 6 channels), Master (row 4). Removing A2 / B2 live (dev override layer) routes their
// voices to Mono / Six; undoing the removal routes them back.
std::vector<std::uint8_t> RerouteBank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("A2"), 2u, 2, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("B2"), 3u, 2, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Mono"), 4u, 1, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Six"), 4u, 6, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("tone"), 1, 48000, Sine(48000, 200.0, 48000, 0.3f), 0, 48000});
  for (std::uint32_t bus : {0u, 1u}) {
    TEvent e = SimpleEvent(bus == 0u ? "onA" : "onB", 0, bus);
    e.flags = bf::kEvent3D;
    e.tracks[0].clips[0].loopCount = 0;
    b.events.push_back(e);
  }
  std::vector<std::uint8_t> bytes = b.Build(HashId("reroute"));
  // A dev build (kFileDevBuild): the bank gets the writable override layer live edits need.
  bf::FileHeader h{};
  std::memcpy(&h, bytes.data(), sizeof(h));
  h.flags |= bf::kFileDevBuild;
  std::memcpy(bytes.data(), &h, sizeof(h));
  h.headerChecksum = bf::HeaderChecksum(bytes.data());
  std::memcpy(bytes.data(), &h, sizeof(h));
  return bytes;
}

struct RerouteRig {
  RerouteRig() : h(MakeConfig()) {
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("reroute", RerouteBank())), SND_BANK_STATE_LOADED);
    const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 0}, 1.0f, 1};
    SND_REQUIRE_EQ(h.sys->SetListener(0, &l), SND_OK);
    h.Clear();
  }
  static snd_config MakeConfig() {
    snd_config c = Config();
    c.livelink.enabled = 1;  // dev override layer (no link is started by core)
    return c;
  }
  snd_playback_handle Play(const char* event, float x, float z) {
    const snd_emitter_handle e = h.sys->CreateEmitter();
    const snd_vec3 p{x, 0, z};
    h.sys->SetTransform(e, &p, nullptr, nullptr);
    return h.sys->Play(HashId(event), e, nullptr);
  }
  Harness h;
};
}  // namespace

SND_TEST(CoreBinaural, ReroutedToMonoBusLeavesBinauralCleanly) {
  for (bool midFade : {false, true}) {
    RerouteRig rig;
    rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
    const snd_playback_handle a = rig.Play("onA", 1, 1);
    SND_REQUIRE(a.value != 0);
    rig.h.Steps(8);
    SND_REQUIRE_EQ(rig.h.sys->BinauralWeightForTesting(a), 1.0f);
    if (midFade) {  // a nearer voice takes the only place: a is demoted and fading
      SND_REQUIRE(rig.Play("onA", 0, 0.5f).value != 0);
      rig.h.Step();
      const float w = rig.h.sys->BinauralWeightForTesting(a);
      SND_REQUIRE(w > 0.0f && w < 1.0f);
    }
    SND_REQUIRE_EQ(rig.h.sys->LiveRemoveBus(HashId("A2"), 1u), SND_OK);  // a now renders into Mono (1 ch)
    rig.h.Steps(6);
    SND_CHECK(AllFinite(rig.h.all));
    SND_CHECK_EQ(rig.h.sys->BinauralWeightForTesting(a), 0.0f);  // not eligible on a mono bus
    SND_REQUIRE_EQ(rig.h.sys->LiveUndoEdit(1u), SND_OK);  // back on the stereo bus
    rig.h.Steps(10);
    SND_CHECK(AllFinite(rig.h.all));
    if (!midFade) SND_CHECK_EQ(rig.h.sys->BinauralWeightForTesting(a), 1.0f);
  }
}

SND_TEST(CoreBinaural, ReroutedToSixChannelBusLeavesBinauralCleanly) {
  RerouteRig rig;
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  const snd_playback_handle b = rig.Play("onB", -1, 2);
  SND_REQUIRE(b.value != 0);
  rig.h.Steps(8);
  SND_REQUIRE_EQ(rig.h.sys->BinauralWeightForTesting(b), 1.0f);
  SND_REQUIRE_EQ(rig.h.sys->LiveRemoveBus(HashId("B2"), 7u), SND_OK);  // b now renders into Six (6 ch)
  rig.h.Steps(6);
  SND_CHECK(AllFinite(rig.h.all));
  SND_CHECK_EQ(rig.h.sys->BinauralWeightForTesting(b), 0.0f);
  SND_REQUIRE_EQ(rig.h.sys->LiveUndoEdit(7u), SND_OK);
  rig.h.Steps(10);
  SND_CHECK(AllFinite(rig.h.all));
  SND_CHECK_EQ(rig.h.sys->BinauralWeightForTesting(b), 1.0f);
}

SND_TEST(CoreBinaural, DeterministicAcrossRuns) {
  auto mode = [](Rig& rig, std::uint32_t k) {
    if (k == 0) rig.h.sys->SetSpatialModeForTesting(true, 2, 0.02f);
    if (k == 50) rig.h.sys->SetSpatialModeForTesting(false, 3, 0.1f);
    if (k == 70) rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
  };
  const std::vector<float> a = Scene(16, 120, mode), b = Scene(16, 120, mode);
  SND_REQUIRE_EQ(a.size(), b.size());
  SND_CHECK_EQ(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)), 0);
}

// --- configuration and control -----------------------------------------------------------------

SND_TEST(CoreBinaural, InvalidConfigIsRefused) {
  {
    snd_config cfg = Config();
    cfg.max_binaural_voices = 65536;
    Harness h(cfg);
    SND_CHECK_EQ(h.created, SND_ERR_INVALID_ARGUMENT);
    SND_CHECK(h.sys == nullptr);
  }
  {
    snd_config cfg = Config();
    cfg.binaural_quality = 2;
    Harness h(cfg);
    SND_CHECK_EQ(h.created, SND_ERR_INVALID_ARGUMENT);
  }
  {
    snd_config cfg = Config();
    cfg.max_binaural_voices = 65535;  // accepted, clamped to realTotal (16 + 4)
    Harness h(cfg);
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_CHECK_EQ(h.sys->GetBinauralInfo().capacity, 20u);
    SND_CHECK_EQ(h.sys->GetBinauralInfo().kernelCap, 20u);
  }
  {  // mono render: no path
    snd_config cfg = Config();
    cfg.output_channels = 1;
    Harness h(cfg);
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_CHECK_EQ(h.sys->GetBinauralInfo().path, static_cast<std::uint32_t>(SND_BINAURAL_PATH_NONE));
  }
}

SND_TEST(CoreBinaural, RequestIsIgnoredWhilePinned) {
  Rig rig(Config());
  snd::core::Impl& im = *rig.h.sys->impl();
  SND_CHECK_EQ(snd::core::BinauralPathOf(im), static_cast<std::uint32_t>(SND_BINAURAL_PATH_VOICE));
  snd::core::BinauralRequest(im, true, 0);  // not pinned yet: taken
  rig.h.Step();
  SND_CHECK_EQ(rig.Info().requested, 1u);
  snd::core::BinauralRequest(im, true, 0);  // idempotent
  rig.h.Step();
  SND_CHECK_EQ(rig.Info().requested, 1u);
  SND_CHECK_EQ(rig.Info().modeWeight, 1.0f);
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  snd::core::BinauralRequest(im, false, 0);  // pinned: ignored
  rig.h.Steps(3);
  SND_CHECK_EQ(rig.Info().requested, 1u);
  SND_CHECK_EQ(rig.Info().modeWeight, 1.0f);
}

// --- the binaural share against the kernel run alone (review of 1bad6e2, item 4) ---------------

namespace {
constexpr float kInvSqrt2 = 0.70710678f;

// Buses: Out (row 0, the output's channels, no sends) -> Master (row 1). Every asset loops.
//   noise (mono), stereo (noise L / R), c6 (5.1, noise on C), lfe6 (5.1, noise on LFE),
//   lfe8 (7.1, noise on LFE), ch8_k (7.1, noise on channel k only), tone1k (mono 1 kHz).
// Events: <asset>3d (3D, spread 0), <asset>2d (2D), half3d (noise, 3D, spread 0.5).
TestBank PlainBank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("Out"), 1u, 0, 0, 0.0f, {}, {}});  // channels of the output
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  const std::vector<float> n = Noise(24000, 1, 31u, 0.4f);
  auto spread = [&](std::uint32_t channels, std::uint32_t at) {
    std::vector<float> d(std::size_t{24000} * channels, 0.0f);
    for (std::size_t i = 0; i < 24000; ++i) d[i * channels + at] = n[i];
    return d;
  };
  std::vector<std::pair<std::string, std::uint32_t>> assets;  // name, channels
  auto asset = [&](const std::string& name, std::uint32_t channels, std::vector<float> data, std::size_t frames) {
    b.assets.push_back(TAsset{HashId(name.c_str()), channels, 48000, std::move(data), 0, frames});
    assets.emplace_back(name, channels);
  };
  asset("noise", 1, n, 24000);
  asset("stereo", 2, Noise(24000, 2, 37u, 0.4f), 24000);
  asset("c6", 6, spread(6, 2), 24000);
  asset("lfe6", 6, spread(6, 3), 24000);
  asset("lfe8", 8, spread(8, 3), 24000);
  for (std::uint32_t k = 0; k < 8; ++k) asset("ch8_" + std::to_string(k), 8, spread(8, k), 24000);
  asset("tone1k", 1, Sine(48000, 1000.0, 48000, 0.3f), 48000);
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::Spread),
                            static_cast<unsigned>(bf::CurveCompose::Max), {{0, 0.5f}, {50, 0.5f}}});
  for (std::uint32_t i = 0; i < assets.size(); ++i) {
    for (bool is3d : {true, false}) {
      TEvent e = SimpleEvent((assets[i].first + (is3d ? "3d" : "2d")).c_str(), i, 0);
      if (is3d) e.flags = bf::kEvent3D;
      e.tracks[0].clips[0].loopCount = 0;
      b.events.push_back(e);
    }
  }
  TEvent half = SimpleEvent("half3d", 0, 0);
  half.flags = bf::kEvent3D;
  half.tracks[0].clips[0].loopCount = 0;
  half.curves = {0u};
  b.events.push_back(half);
  return b;
}

struct PlainRun {
  std::vector<float> out;  // interleaved, outChannels
  std::uint32_t channels;
};
// One voice of `event` (at (x, y, z) when 3D) for `blocks` blocks; mode pinned before the first.
PlainRun RunPlain(const char* event, bool binaural, float x, float y, float z, std::uint32_t blocks,
                  std::uint32_t outChannels = 2, float fadeSeconds = 0.0f, int switchAt = -1) {
  snd_config cfg = Config();
  cfg.output_channels = outChannels;
  const TestBank bank = PlainBank();
  Rig rig(cfg, 0, &bank);
  rig.h.sys->SetSpatialModeForTesting(switchAt < 0 ? binaural : !binaural, kKeepLimit, 0.0f);
  rig.Play(event, rig.Emitter(x, y, z));
  for (std::uint32_t k = 0; k < blocks; ++k) {
    if (static_cast<int>(k) == switchAt) rig.h.sys->SetSpatialModeForTesting(binaural, kKeepLimit, fadeSeconds);
    rig.h.Step();
  }
  return PlainRun{rig.h.all, rig.h.Ch()};
}

// The kernel alone: inputs (one vector per channel), mono-sum weights, a fixed direction and gain.
std::vector<float> KernelAlone(const std::vector<std::vector<float>>& in, const std::vector<float>& weights,
                               snd::dsp::BinauralDirection dir, float gain) {
  snd::dsp::BinauralDesign design{};
  snd::dsp::BinauralDesignInit(&design, 48000, SND_BINAURAL_QUALITY_PINNA);
  snd::dsp::BinauralParams params{};
  snd::dsp::ComputeBinauralParams(design, dir, &params);
  const std::size_t bytes = snd::dsp::BinauralStateBytes(48000);
  std::vector<std::uint8_t> memory(bytes + 64);
  void* state = memory.data() + (64u - reinterpret_cast<std::uintptr_t>(memory.data()) % 64u) % 64u;
  snd::dsp::BinauralReset(state, bytes, design, params);
  const std::size_t frames = in[0].size();
  std::vector<float> left(frames, 0.0f), right(frames, 0.0f), out(frames * 2);
  for (std::size_t at = 0; at < frames; at += 256) {
    const float* ins[snd::kMaxChannels];
    for (std::size_t c = 0; c < in.size(); ++c) ins[c] = in[c].data() + at;
    float* outs[2] = {left.data() + at, right.data() + at};
    snd::dsp::BinauralProcess(state, design, ins, weights.data(), static_cast<std::uint32_t>(in.size()), outs, 256,
                              params, gain, gain, nullptr);
  }
  for (std::size_t i = 0; i < frames; ++i) {
    out[2 * i] = left[i];
    out[2 * i + 1] = right[i];
  }
  return out;
}

std::vector<float> Channel(const PlainRun& r, std::uint32_t c, float scale = 1.0f) {
  std::vector<float> x(r.out.size() / r.channels);
  for (std::size_t i = 0; i < x.size(); ++i) x[i] = r.out[i * r.channels + c] * scale;
  return x;
}

double MaxDiff(const std::vector<float>& a, const std::vector<float>& b, std::size_t from) {
  double m = 0;
  for (std::size_t i = from; i < a.size() && i < b.size(); ++i) m = std::max(m, std::fabs(double(a[i]) - b[i]));
  return m;
}

snd::dsp::BinauralDirection Toward(float x, float y, float z) {
  const float d = std::sqrt(x * x + y * y + z * z);
  return snd::dsp::BinauralDirection{x / d, y / d, z / d, d};
}

// Tolerance of the comparisons with the kernel run alone: the inputs are rebuilt from a 2D run
// (one float division) and the direction from float geometry, so a few ulp of a 0.4 signal.
constexpr double kKernelTolerance = 2e-6;
}  // namespace

SND_TEST(CoreBinaural, PointShareIsTheKernelAlone) {
  // Mono 3D voice, blend 1, spread 0, one seat, full binaural: the pan share is all point share, so
  // the output is the kernel alone on the voice signal (x 1 / distance, the inverse-distance gain).
  constexpr std::uint32_t kBlocks = 16;
  const PlainRun flat = RunPlain("noise2d", false, 0, 0, 0, kBlocks);  // mono -> stereo at pan 0: x / sqrt 2
  const std::vector<float> x = Channel(flat, 0, 1.0f / kInvSqrt2);
  const float d = std::sqrt(5.0f);
  const PlainRun bin = RunPlain("noise3d", true, 2, 0, 1, kBlocks);
  const std::vector<float> ref = KernelAlone({x}, {1.0f}, Toward(2, 0, 1), 1.0f / d);
  const double err = MaxDiff(bin.out, ref, 0);
  snd::test::Note("mono: max |out - kernel alone| = %.3g", err);
  SND_CHECK(err < kKernelTolerance);
  // Spread 0.5: the binaural part scales by (1 - s), the pan part is pan mode's spread share s P3.
  const PlainRun halfPan = RunPlain("half3d", false, 2, 0, 1, kBlocks), halfBin = RunPlain("half3d", true, 2, 0, 1, kBlocks);
  std::vector<float> expect(ref.size());
  for (std::size_t i = 0; i < expect.size(); ++i) expect[i] = 0.5f * ref[i] + 0.5f * halfPan.out[i];
  const double errHalf = MaxDiff(halfBin.out, expect, 0);
  snd::test::Note("spread 0.5: max error %.3g", errHalf);
  SND_CHECK(errHalf < kKernelTolerance);
}

SND_TEST(CoreBinaural, MonoSumWeightsAndLfeExclusion) {
  constexpr std::uint32_t kBlocks = 12;
  const float d = std::sqrt(5.0f);
  {  // stereo source: both channels at 1 / sqrt 2 (2D stereo -> stereo at pan 0 is the identity)
    const PlainRun flat = RunPlain("stereo2d", false, 0, 0, 0, kBlocks);
    const PlainRun bin = RunPlain("stereo3d", true, -2, 0, 1, kBlocks);
    const std::vector<float> ref = KernelAlone({Channel(flat, 0), Channel(flat, 1)}, {kInvSqrt2, kInvSqrt2},
                                               Toward(-2, 0, 1), 1.0f / d);
    const double err = MaxDiff(bin.out, ref, 0);
    snd::test::Note("stereo: max error %.3g", err);
    SND_CHECK(err < kKernelTolerance);
  }
  {  // 5.1 source with signal on C: weight 1 / sqrt 5 (five positioned channels)
    const PlainRun flat = RunPlain("c62d", false, 0, 0, 0, kBlocks);  // 5.1 -> stereo: C x 0.7071 into L and R
    std::vector<std::vector<float>> in(6, std::vector<float>(flat.out.size() / 2, 0.0f));
    in[2] = Channel(flat, 0, 1.0f / kInvSqrt2);
    const float w = 1.0f / std::sqrt(5.0f);
    const PlainRun bin = RunPlain("c63d", true, 2, 0, 1, kBlocks);
    const std::vector<float> ref = KernelAlone(in, {w, w, w, 0.0f, w, w}, Toward(2, 0, 1), 1.0f / d);
    const double err = MaxDiff(bin.out, ref, 0);
    snd::test::Note("5.1 C: max error %.3g", err);
    SND_CHECK(err < kKernelTolerance);
  }
  {  // 5.1 source with signal on the LFE only: excluded from the mono sum (and no LFE out): silence
    const PlainRun bin = RunPlain("lfe63d", true, 2, 0, 1, kBlocks);
    SND_CHECK(std::all_of(bin.out.begin(), bin.out.end(), [](float v) { return v == 0.0f; }));
  }
}

SND_TEST(CoreBinaural, VirtualiserFeedsEachSpeakerAtItsAzimuth) {
  constexpr std::uint32_t kBlocks = 12;
  for (std::uint32_t ch : {6u, 8u}) {  // LFE only: L == R == 0.70710678 LFE, the rest 0 (from block 1, G = 1)
    const PlainRun run = RunPlain(ch == 6u ? "lfe62d" : "lfe82d", true, 0, 0, 0, kBlocks, ch);
    const PlainRun pan = RunPlain(ch == 6u ? "lfe62d" : "lfe82d", false, 0, 0, 0, kBlocks, ch);
    bool ok = true;
    double lfeEnergy = 0;
    for (std::size_t i = 256; i < run.out.size() / ch; ++i) {
      const float lfe = pan.out[i * ch + 3];
      lfeEnergy += double(lfe) * lfe;
      ok = ok && run.out[i * ch] == kInvSqrt2 * lfe && run.out[i * ch + 1] == kInvSqrt2 * lfe;
      for (std::uint32_t c = 2; c < ch; ++c) ok = ok && run.out[i * ch + c] == 0.0f;
    }
    SND_CHECK_MSG(ok, "%u channels: LFE fold", ch);
    SND_CHECK(lfeEnergy > 1.0);  // the bed really has an LFE signal
  }
  // 7.1, each positioned speaker alone: the fold equals the kernel alone at the speaker's azimuth,
  // 2 m, unity feed (pins the angle, front against back, and the level).
  for (std::uint32_t k = 0; k < 8; ++k) {
    float az = 0.0f;
    if (!snd::dsp::SpeakerAzimuth(snd::dsp::SpeakerLayout::Surround71, k, &az)) continue;
    const std::string name = "ch8_" + std::to_string(k) + "2d";
    const PlainRun pan = RunPlain(name.c_str(), false, 0, 0, 0, kBlocks, 8);  // 2D 7.1 -> 7.1: the bed itself
    const PlainRun run = RunPlain(name.c_str(), true, 0, 0, 0, kBlocks, 8);
    const std::vector<float> ref =
        KernelAlone({Channel(pan, k)}, {1.0f}, snd::dsp::BinauralDirection{std::sin(az), 0, std::cos(az), 2.0f}, 1.0f);
    std::vector<float> lr;
    for (std::size_t i = 0; i < run.out.size() / 8; ++i) {
      lr.push_back(run.out[i * 8]);
      lr.push_back(run.out[i * 8 + 1]);
    }
    const double err = MaxDiff(lr, ref, 2 * 256);  // from block 1 (G = 1)
    SND_CHECK_MSG(err < kKernelTolerance, "7.1 channel %u (azimuth %.1f deg): max error %.3g", k, az * 57.29578f, err);
  }
}

SND_TEST(CoreBinaural, ReleaseFromHoldResetsTheKernelOnce) {
  snd_config cfg = Config(16);
  cfg.jobs.realtime_workers = 2;
  cfg.jobs.voices_per_chunk = 1;
  cfg.tuning.rt_spin_microseconds = 20000;
  Rig rig(cfg);
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  rig.Play("tone3d", rig.Emitter(2, 0, 1));
  rig.Play("tone3d", rig.Emitter(-1, 0, 2));
  rig.h.Steps(10);
  const snd::core::BinauralPriv& b = rig.h.sys->impl()->bin;
  std::uint32_t cycles = 0;
  for (int cycle = 0; cycle < 3; ++cycle) {
    const std::uint32_t before = b.forcedResets;
    rig.h.sample.CloseGate();
    bool late = false;
    for (int i = 0; i < 20000 && !late; ++i) {
      rig.h.Step();
      late = rig.h.sys->LastBlock().lateChunks != 0u;
      if (!late) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    rig.h.Steps(2);
    SND_CHECK_EQ(b.forcedResets, before);  // nothing while held
    rig.h.sample.OpenGate();
    for (int k = 0; k < 2000; ++k) {
      rig.h.Step();
      if (rig.h.sys->LastBlock().heldVoices == 0u && rig.h.sys->LastBlock().lateChunks == 0u) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    rig.h.Steps(6);
    if (late) {
      ++cycles;
      SND_CHECK_EQ(b.forcedResets, before + 1u);  // exactly one reset per released hold
    }
  }
  SND_CHECK(cycles > 0u);
}

SND_TEST(CoreBinaural, FadingSlotCountsUntilItsLastKernelRun) {
  // limit 1: a's weight runs 1 -> 0 over 960 frames (3.75 blocks); in its 4th block t0 = 0.2 > 0 and
  // t1 = 0, so a still runs its kernel and is counted: voicesBinaural 2, 2, 2, 2, then 1.
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
  rig.Play("noise3d", rig.Emitter(0, 0, 3));
  rig.h.Steps(6);
  rig.Play("noise3d", rig.Emitter(0, 0, 1));
  // b starts nearer: a fresh slot inside the cap (2) jumps to 1; a fades 0.733 (this block),
  // 0.467, 0.2, 0 (t0 = 0.2: still a kernel run), then 0.
  rig.h.Step();
  const std::uint32_t expect[4] = {2, 2, 2, 1};
  for (std::uint32_t k = 0; k < 4; ++k) {
    rig.h.Step();
    SND_CHECK_MSG(rig.Info().voicesBinaural == expect[k], "block %u: %u kernels", k + 2, rig.Info().voicesBinaural);
  }
}

SND_TEST(CoreBinaural, NewVoiceIsBinauralFromItsFirstBlock) {
  // A new voice inside the cap: its binaural gain does not ramp from 0 (first block energy within
  // 1.5 dB of the second; a ramp from 0 would lose 4.8 dB).
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, kKeepLimit, 0.0f);
  rig.h.Steps(4);
  rig.h.Clear();
  rig.Play("noise3d", rig.Emitter(2, 0, 1));
  rig.h.Steps(2);
  const double e0 = Energy(rig.h.all, 2, 0, 0, 256) + Energy(rig.h.all, 2, 1, 0, 256);
  const double e1 = Energy(rig.h.all, 2, 0, 256, 512) + Energy(rig.h.all, 2, 1, 256, 512);
  snd::test::Note("first block %.2f dB against the second", 10 * std::log10(e0 / e1));
  SND_CHECK(std::fabs(10 * std::log10(e0 / e1)) < 1.5);
}

SND_TEST(CoreBinaural, ReentryStartsFromTheNewDirection) {
  // demote -> move to the other side -> promote: the first re-entry block resets the kernel, so its
  // delays are the new side's (left ear later for a source on the right), not the old side's slewed.
  Rig rig(Config());
  rig.h.sys->SetSpatialModeForTesting(true, 1, 0.0f);
  const snd_emitter_handle ea = rig.Emitter(-2, 0, 1);  // a on the left
  const snd_playback_handle a = rig.Play("noise3d", ea);
  rig.h.Steps(6);
  SND_REQUIRE_EQ(rig.W(a), 1.0f);
  const snd_emitter_handle eb = rig.Emitter(0, 0, 0.5f);
  rig.Play("noise3d", eb);  // b nearer: a is demoted and fades out
  rig.h.Steps(8);
  SND_REQUIRE_EQ(rig.W(a), 0.0f);
  rig.Move(ea, 2, 0, 1);    // a moves to the right
  rig.Move(eb, 0, 0, 30);   // b goes far: a is promoted again
  rig.h.Step();
  SND_REQUIRE(rig.W(a) > 0.0f);
  const snd::core::BinauralPriv& b = rig.h.sys->impl()->bin;
  // a's real slot: the lowest one with a's playback (slot 0, started first).
  snd::dsp::BinauralParams p{};
  SND_REQUIRE(snd::dsp::BinauralCurrentParams(b.voiceStates, &p));
  snd::test::Note("re-entry delays: left %.2f, right %.2f frames", p.ear[0].delay, p.ear[1].delay);
  SND_CHECK(p.ear[0].delay > p.ear[1].delay + 20.0f);  // the right side's ITD, in full
}

SND_TEST(CoreBinaural, CrossfadeNotchIsClickFree) {
  // Known limit (binaural_host.hpp): during the pan <-> binaural ramp the far ear sums the undelayed
  // pan share and the delayed binaural share; a 1 kHz tone at 45 deg dips. No click, though.
  const PlainRun pan = RunPlain("tone1k3d", false, 2, 0, 2, 80), bin = RunPlain("tone1k3d", true, 2, 0, 2, 80);
  const PlainRun to = RunPlain("tone1k3d", true, 2, 0, 2, 80, 2, 0.5f, 10);
  float limit = 0.0f;
  for (std::uint32_t c = 0; c < 2; ++c) {
    limit = std::max(limit, MaxStep(pan.out, 2, c, 256, 80 * 256));
    limit = std::max(limit, MaxStep(bin.out, 2, c, 256, 80 * 256));
  }
  for (std::uint32_t c = 0; c < 2; ++c) SND_CHECK(MaxStep(to.out, 2, c, 256, 80 * 256) <= 1.1f * limit);
  auto rms = [](const std::vector<float>& x, std::size_t block) {
    return std::sqrt(Energy(x, 2, 0, block * 256, (block + 1) * 256) / 256.0);  // far ear: left
  };
  const double quiet = std::min(rms(pan.out, 70), rms(bin.out, 70));
  double dip = 1e9;
  for (std::size_t k = 10; k < 10 + 94; ++k) dip = std::min(dip, rms(to.out, std::min<std::size_t>(k, 79)));
  snd::test::Note("far-ear dip during the ramp: %.1f dB below the quieter end point", 20 * std::log10(dip / quiet));
}

// F-2: GetBinauralInfo returns one block's values. A stand-in for the audio thread (the single
// writer, no RenderBlock runs meanwhile) publishes two consistent sets in turn; readers on two other
// threads must only ever see one of the two sets, never a mix (before the seqlock, each field was a
// separate relaxed load and a read could mix two blocks, e.g. voices_full > voices_binaural).
SND_TEST(CoreBinaural, InfoIsOneBlocksValues) {
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  snd::core::Impl& im = *h.sys->impl();
  SND_REQUIRE_EQ(im.bin.path, SND_BINAURAL_PATH_VOICE);
  struct Set {
    std::uint32_t requested;
    float weight;
    std::uint32_t limit, binaural, full;
  };
  static constexpr Set kSets[2] = {{0u, 0.25f, 3u, 3u, 2u}, {1u, 1.0f, 8u, 8u, 7u}};  // every field differs
  im.bin.modeTarget = kSets[0].requested;
  im.bin.modeWeight = kSets[0].weight;
  snd::core::BinauralPublishInfo(im, kSets[0].limit, kSets[0].binaural, kSets[0].full);
  // Round 2, item 49: independent of how the threads are scheduled. The three threads start together. A read
  // counts only when the writer published while it ran or since the reader's previous read (the publish counter
  // moved), so each counted read can see a newer publish than the last one, and a run in which the readers read
  // while the writer did not publish cannot pass. The writer runs until both readers have kReadsWanted such reads
  // (no bound on its publishes that a fast writer could reach first). It publishes in bursts of kBurst and lets
  // each reader complete a read between two bursts, so the readers progress however the threads are scheduled; a
  // wall-clock limit far above what the reads need ends the test with a failure, not a hang, if a reader cannot.
  constexpr std::uint64_t kReadsWanted = 200000;  // per reader, counted only while the writer publishes
  constexpr auto kLimit = std::chrono::seconds(600);  // below CTest's 1500 s
  constexpr std::uint32_t kBurst = 16;       // publishes back to back, then a short wait for the readers
  constexpr std::uint32_t kWaitSpins = 4096;  // then one yield if a reader has not read yet
  std::atomic<std::uint32_t> ready{0}, done{0};
  std::atomic<std::uint64_t> reads[2] = {0, 0}, allReads[2] = {0, 0}, mixed[2] = {0, 0}, fullAboveBinaural{0};
  std::atomic<std::uint64_t> publishes{0};
  std::atomic<bool> timedOut{false};
  auto startTogether = [&] {
    ready.fetch_add(1u, std::memory_order_acq_rel);
    while (ready.load(std::memory_order_acquire) < 3u) std::this_thread::yield();
  };
  std::thread writer([&] {
    startTogether();
    const auto end = std::chrono::steady_clock::now() + kLimit;
    std::uint64_t i = 0;
    while (!timedOut.load(std::memory_order_relaxed) &&
           (reads[0].load(std::memory_order_relaxed) < kReadsWanted || reads[1].load(std::memory_order_relaxed) < kReadsWanted)) {
      // A burst of publishes back to back (the reads that run meanwhile collide with them) ...
      for (std::uint32_t k = 0; k < kBurst; ++k, ++i) {
        const Set& s = kSets[i & 1u];
        im.bin.modeTarget = s.requested;
        im.bin.modeWeight = s.weight;
        snd::core::BinauralPublishInfo(im, s.limit, s.binaural, s.full);
        publishes.store(i + 1u, std::memory_order_release);
      }
      // ... then each reader completes a read before the next burst: a reader that keeps colliding with a writer
      // that never pauses gives its processor away (GetBinauralInfo yields after 64 retries) while the writer runs
      // on; the audio thread publishes once per block, not back to back.
      const std::uint64_t a0 = allReads[0].load(std::memory_order_acquire), a1 = allReads[1].load(std::memory_order_acquire);
      auto waiting = [&] {
        return allReads[0].load(std::memory_order_acquire) == a0 || allReads[1].load(std::memory_order_acquire) == a1;
      };
      for (std::uint32_t spin = 0; spin < kWaitSpins && waiting(); ++spin) {
      }
      if (waiting()) std::this_thread::yield();  // a reader is not running (one processor, or a loaded machine)
      // On one processor a read overlaps a publish only if the writer is preempted inside it: there the test shows
      // consistent reads between publishes but does not catch a missing retry (M13 / M14 pass); with two or more
      // processors it does.
      if ((i & 0xFFFFu) == 0u && std::chrono::steady_clock::now() > end) timedOut.store(true);
    }
    done.store(1u);
  });
  std::thread readers[2];
  for (int t = 0; t < 2; ++t) {
    readers[t] = std::thread([&, t] {
      startTogether();
      std::uint64_t previous = 0;  // the publish counter at the end of this reader's previous read
      while (done.load(std::memory_order_relaxed) == 0u) {
        const snd::core::System::BinauralInfo v = h.sys->GetBinauralInfo();
        const std::uint64_t after = publishes.load(std::memory_order_acquire);
        bool one = false;
        for (const Set& s : kSets) {
          one = one || (v.requested == s.requested && v.modeWeight == s.weight && v.voiceLimit == s.limit &&
                        v.voicesBinaural == s.binaural && v.voicesFull == s.full);
        }
        if (!one && mixed[t].fetch_add(1u, std::memory_order_relaxed) == 0u) {
          snd::test::Note("first mixed read: requested %u weight %g limit %u binaural %u full %u", v.requested,
                          static_cast<double>(v.modeWeight), v.voiceLimit, v.voicesBinaural, v.voicesFull);
        }
        if (v.voicesFull > v.voicesBinaural) fullAboveBinaural.fetch_add(1u, std::memory_order_relaxed);
        allReads[t].fetch_add(1u, std::memory_order_relaxed);
        if (after != previous) {
          reads[t].fetch_add(1u, std::memory_order_relaxed);  // the writer published meanwhile
        } else {
          std::this_thread::yield();  // nothing new to read: leave the processor to the writer
        }
        previous = after;
      }
    });
  }
  writer.join();
  for (std::thread& r : readers) r.join();
  snd::test::Note("%llu publishes; reads during publishes %llu / %llu (all reads %llu / %llu); mixed %llu / %llu; "
                  "voices_full > voices_binaural %llu",
                  static_cast<unsigned long long>(publishes.load()), static_cast<unsigned long long>(reads[0].load()),
                  static_cast<unsigned long long>(reads[1].load()), static_cast<unsigned long long>(allReads[0].load()),
                  static_cast<unsigned long long>(allReads[1].load()), static_cast<unsigned long long>(mixed[0].load()),
                  static_cast<unsigned long long>(mixed[1].load()),
                  static_cast<unsigned long long>(fullAboveBinaural.load()));
  SND_CHECK_MSG(reads[0].load() >= kReadsWanted && reads[1].load() >= kReadsWanted,
                "the readers did not reach %llu reads during the writer's publishes (%s)",
                static_cast<unsigned long long>(kReadsWanted), timedOut.load() ? "time limit reached" : "writer stopped");
  SND_CHECK_EQ(mixed[0].load() + mixed[1].load(), 0u);
  SND_CHECK_EQ(fullAboveBinaural.load(), 0u);
  // The values the queries rely on come back intact (the last set the writer published).
  const snd::core::System::BinauralInfo last = h.sys->GetBinauralInfo();
  SND_CHECK_EQ(last.kernelPeak, 8u);
  SND_CHECK_EQ(last.capacity, 16u);
}
