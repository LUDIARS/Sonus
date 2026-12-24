// Independent tests of the binaural hosting in core (device-adaptive audio WP-06; FINAL F7-F11, F18,
// seams S8-S10). Written from FINAL.md and the brief (wp/WP-06-core-binaural-hosting.md, "Attack
// surface"), the declarations of core.hpp / binaural_host.hpp and the documented behaviour of the dsp
// kernel (snd/dsp/binaural.hpp) only; not from the implementation.
//
// Expected values come from the design:
//   capacity = min(max_binaural_voices, max_real + fade_reserve); kernelCap = min(realTotal, N + max(1, N / 2));
//   LOD 0..3 -> N, N*3/4, N/2, N/4; members get a 15 % distance bonus; swap ramp over
//   swapFrames = max(shortFadeFrames, round(0.020 rate)); the mode weight G moves by frames / max(shortFade,
//   fade) per block; g_b = W * w * blend * (1 - spread) (spread 1 or blend 0 -> nothing binaural).
// and from the kernel: the near ear leads (Woodworth ITD (a / c)(theta + sin theta), 0.656 ms at 90 deg)
// and is louder at high frequencies; a source with x == 0 gives L == R bit-exactly (x -> -x swaps the
// ears bit-exactly); the LFE of the virtualiser goes to both ears at 0.70710678.
// No value that went through libm is compared with a literal bit pattern; bit comparisons are between
// two renders of this binary.
//
// The tests with RT workers (serial == parallel, late chunks) are in indep_core_binaural_mt_test.cpp.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "harness.hpp"

using namespace coretest;
using snd::HashId;
using Info = snd::core::System::BinauralInfo;

namespace {

constexpr snd_vec3 kFwd{0, 0, 1};
constexpr snd_vec3 kUp{0, 1, 0};
constexpr std::uint32_t kKeep = 0xFFFFFFFFu;

// Deterministic white noise (LCG, no libm), interleaved for `channels`; only channel `only` if < channels.
std::vector<float> Noise(std::size_t frames, std::uint32_t channels, std::uint32_t seed, float amp,
                         std::uint32_t only = 0xFFFFFFFFu) {
  std::vector<float> d(frames * channels, 0.0f);
  std::uint32_t s = seed;
  for (std::size_t f = 0; f < frames; ++f) {
    for (std::uint32_t c = 0; c < channels; ++c) {
      s = s * 1664525u + 1013904223u;
      const float v = amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
      if (only == 0xFFFFFFFFu || only == c) d[f * channels + c] = v;
    }
  }
  return d;
}

snd_config Cfg(std::uint32_t binauralVoices = 16, std::uint32_t outCh = 2) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;  // LOD off unless a test sets it
  c.max_binaural_voices = binauralVoices;
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  c.output_channels = outCh;
  c.max_real_voices = 16;
  c.fade_reserve_voices = 4;
  c.max_virtual_voices = 128;
  c.max_playbacks = 128;
  c.max_emitters = 96;
  c.max_voice_channels = 8;
  c.memory.frame_arena_bytes = 1u << 20;
  return c;
}

TCurve Flat(bf::CurveTarget t, bf::CurveCompose cmp, float v) {
  return TCurve{bf::kInputDistance, static_cast<std::uint32_t>(t), static_cast<std::uint32_t>(cmp), {{0, v}, {1000, v}}};
}

// Buses: 0 Sfx, 1 MonoBus (1 ch), 2 Wet (send -> 3), 3 Rev, 4 Master. Channels 0 = the output's.
TestBank BinBank(std::uint32_t outCh = 2) {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 4u, 0, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("MonoBus"), 4u, 1, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Wet"), 4u, 0, 0, 0.0f, {}, {TBus::Send{3u, -6.0f, 0u}}});
  b.buses.push_back(TBus{HashId("Rev"), 4u, 0, 0, -3.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  constexpr std::size_t kLong = 48000;
  b.assets.push_back(TAsset{HashId("noise"), 1, 48000, Noise(kLong, 1, 7u, 0.3f), 0, kLong});        // 0
  b.assets.push_back(TAsset{HashId("st"), 2, 48000, Noise(kLong, 2, 11u, 0.3f), 0, kLong});          // 1
  b.assets.push_back(TAsset{HashId("eight"), 8, 48000, Noise(kLong, 8, 13u, 0.2f), 0, kLong});       // 2
  b.assets.push_back(TAsset{HashId("lfe8"), 8, 48000, Noise(kLong, 8, 17u, 0.3f, 3u), 0, kLong});    // 3
  b.assets.push_back(TAsset{HashId("short"), 1, 48000, Noise(3000, 1, 19u, 0.3f), 0, 0});           // 4
  b.assets.push_back(TAsset{HashId("zero"), 1, 48000, std::vector<float>(kLong, 0.0f), 0, kLong});  // 5
  b.assets.push_back(TAsset{HashId("sine"), 1, 48000, Sine(kLong, 200.0, 48000.0, 0.3f), 0, kLong});  // 6
  auto ev = [&](const char* name, std::uint32_t asset, bool threeD, std::uint32_t bus, bool loop) -> TEvent& {
    TEvent e = SimpleEvent(name, asset, bus);
    if (threeD) e.flags = bf::kEvent3D;
    e.tracks[0].clips[0].loopCount = loop ? 0u : 1u;
    b.events.push_back(e);
    return b.events.back();
  };
  ev("n3d", 0, true, 0, true);
  ev("n2d", 0, false, 0, true);
  ev("nMono", 0, true, 1, true);
  ev("st3d", 1, true, 0, true);
  ev("e8", 2, true, 0, true);
  ev("lfe8", 3, true, 0, true);
  ev("short", 4, true, 0, false);
  ev("zero3d", 5, true, 0, true);
  ev("sine3d", 6, true, 0, true);
  ev("wet3d", 0, true, 2, true);
  ev("hi3d", 0, true, 0, true).priority = 250;
  // Curves are contiguous per event.
  b.curves.push_back(Flat(bf::CurveTarget::Spread, bf::CurveCompose::Max, 1.0f));     // 0
  b.curves.push_back(Flat(bf::CurveTarget::Blend3D, bf::CurveCompose::Min, 0.0f));    // 1
  b.curves.push_back(Flat(bf::CurveTarget::Spread, bf::CurveCompose::Max, 0.5f));     // 2
  b.curves.push_back(Flat(bf::CurveTarget::Blend3D, bf::CurveCompose::Min, 0.5f));    // 3
  ev("spread1", 0, true, 0, true).curves = {0u};
  ev("st3dSpread1", 1, true, 0, true).curves = {0u};
  ev("blend0", 0, true, 0, true).curves = {1u};
  ev("half", 0, true, 0, true).curves = {2u, 3u};
  // 2D sources with signal on one channel only (virtualiser tests).
  if (outCh > 2) {
    for (std::uint32_t k = 0; k < outCh; ++k) {
      const std::string a = "solo" + std::to_string(k);
      b.assets.push_back(TAsset{HashId(a.c_str()), outCh, 48000, Noise(kLong, outCh, 23u + k, 0.3f, k), 0, kLong});
      ev(a.c_str(), static_cast<std::uint32_t>(b.assets.size() - 1u), false, 0, true);
    }
  }
  return b;
}

snd_listener_desc Listener(snd_vec3 pos = {}, snd_vec3 fwd = kFwd, snd_vec3 up = kUp, float weight = 1.0f) {
  return snd_listener_desc{pos, fwd, up, {}, weight, 1};
}

// The built bytes of BinBank(outCh), built once per binary instead of once per Rig (the bytes are a pure function of
// outCh; serialising the 8-channel bank for every Rig made this binary run into its timeout under the thread
// sanitizer). Only the serialisation is shared: every Rig still loads and validates the bank through Harness::Load.
// CachedBankBytesEqualAFreshBuild proves the cached bytes equal a fresh build.
const std::vector<std::uint8_t>& BinBankBytes(std::uint32_t outCh = 2) {
  static std::vector<std::uint8_t> built[9];
  std::vector<std::uint8_t>& b = built[outCh < 9u ? outCh : 0u];
  if (b.empty()) b = BinBank(outCh).Build(HashId("Bin"));
  return b;
}

struct Rig {
  explicit Rig(const snd_config& c = Cfg(), const std::vector<std::uint8_t>& bankBytes = BinBankBytes())
      : cfg(c), h(cfg) {
    SND_REQUIRE_EQ(h.created, SND_OK);
    const snd_bank_handle bank = h.Load("bin", bankBytes);
    SND_REQUIRE_EQ(h.sys->GetBankState(bank), SND_BANK_STATE_LOADED);
    const snd_listener_desc l = Listener();
    SND_CHECK_EQ(h.sys->SetListener(0, &l), SND_OK);
    h.Step();
    h.Clear();
  }
  snd_emitter_handle Emitter(snd_vec3 p) {
    const snd_emitter_handle e = h.sys->CreateEmitter();
    SND_CHECK(e.value != 0);
    Move(e, p);
    return e;
  }
  void Move(snd_emitter_handle e, snd_vec3 p) {
    const snd_vec3 f = kFwd, v{};
    SND_CHECK_EQ(h.sys->SetTransform(e, &p, &f, &v), SND_OK);
  }
  snd_playback_handle Play(const char* ev, snd_emitter_handle e) {
    const snd_playback_handle p = h.sys->Play(HashId(ev), e, nullptr);
    SND_CHECK(p.value != 0);
    return p;
  }
  void Mode(bool on, std::uint32_t limit = kKeep, float fade = 0.0f) { h.sys->SetSpatialModeForTesting(on, limit, fade); }
  Info I() const { return h.sys->GetBinauralInfo(); }
  float W(snd_playback_handle p) const { return h.sys->BinauralWeightForTesting(p); }
  std::uint32_t Ch() const { return h.Ch(); }
  std::uint32_t F() const { return h.Frames(); }
  std::size_t T() const { return h.TotalFrames(); }
  float At(std::size_t f, std::uint32_t c) const { return h.At(f, c); }

  snd_config cfg;
  Harness h;
};

bool SameBits(const std::vector<float>& a, const std::vector<float>& b, std::size_t from = 0, std::size_t* firstDiff = nullptr) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = from; i < a.size(); ++i) {
    std::uint32_t x = 0, y = 0;
    std::memcpy(&x, &a[i], 4);
    std::memcpy(&y, &b[i], 4);
    if (x != y) {
      if (firstDiff != nullptr) *firstDiff = i;
      return false;
    }
  }
  return true;
}
bool AllFinite(const std::vector<float>& a, std::size_t from = 0) {
  for (std::size_t i = from; i < a.size(); ++i) {
    if (!std::isfinite(a[i])) return false;
  }
  return true;
}
double Rms(const Rig& r, std::uint32_t c, std::size_t from, std::size_t n) {
  double s = 0;
  for (std::size_t i = from; i < from + n; ++i) s += double(r.At(i, c)) * r.At(i, c);
  return std::sqrt(s / double(n));
}
// RMS of the first difference (weights high frequencies).
double DiffRms(const Rig& r, std::uint32_t c, std::size_t from, std::size_t n) {
  double s = 0;
  for (std::size_t i = from + 1; i < from + n; ++i) {
    const double d = double(r.At(i, c)) - r.At(i - 1, c);
    s += d * d;
  }
  return std::sqrt(s / double(n - 1));
}
// Lag (frames) by which R leads L: argmax_k sum L[i] R[i - k]. Positive = right ear first.
int RightLead(const Rig& r, std::size_t from, std::size_t n, int maxLag) {
  double best = -1e300;
  int arg = 0;
  const std::size_t m = static_cast<std::size_t>(maxLag);
  for (int k = -maxLag; k <= maxLag; ++k) {
    double s = 0;
    for (std::size_t i = from + m; i + m < from + n; ++i) {
      const std::ptrdiff_t j = static_cast<std::ptrdiff_t>(i) - k;
      s += double(r.At(i, 0)) * r.At(static_cast<std::size_t>(j), 1);
    }
    if (s > best) {
      best = s;
      arg = k;
    }
  }
  return arg;
}
snd_vec3 Add(snd_vec3 a, snd_vec3 b, float k) { return snd_vec3{a.x + k * b.x, a.y + k * b.y, a.z + k * b.z}; }
// Listener-local right (x right, y up, z forward, left-handed): up x forward.
snd_vec3 RightOf(snd_vec3 fwd, snd_vec3 up) {
  return snd_vec3{up.y * fwd.z - up.z * fwd.y, up.z * fwd.x - up.x * fwd.z, up.x * fwd.y - up.y * fwd.x};
}
std::uint32_t Lod(std::uint32_t n, std::uint32_t level) {
  return level == 0u ? n : level == 1u ? n * 3u / 4u : level == 2u ? n / 2u : n / 4u;
}
std::uint32_t CapOf(std::uint32_t n, std::uint32_t realTotal) {
  const std::uint32_t half = n / 2u > 1u ? n / 2u : 1u;
  return std::min(realTotal, n + half);
}

// Simple deterministic RNG for scene scripts.
struct Rng {
  std::uint32_t s;
  std::uint32_t Next() {
    s = s * 1664525u + 1013904223u;
    return s >> 8;
  }
  float Unit() { return static_cast<float>(Next()) / 16777216.0f; }
  std::uint32_t Below(std::uint32_t n) { return Next() % n; }
};

}  // namespace

// ---------------------------------------------------------------------------------------------------
// Info, configuration
// ---------------------------------------------------------------------------------------------------

// FINAL 1.2 / brief 2: capacity = min(max_binaural_voices, realTotal); path by render channels;
// kernelCap = min(realTotal, N + max(1, N/2)) on the VOICE path.
SND_TEST(IndepBinaural, InfoFollowsTheConfig) {
  struct Case {
    std::uint32_t voices, outCh, real, reserve, quality;
    std::uint32_t path;
  };
  const Case cases[] = {
      {16, 2, 16, 4, SND_BINAURAL_QUALITY_PINNA, SND_BINAURAL_PATH_VOICE},
      {0, 2, 16, 4, SND_BINAURAL_QUALITY_PINNA, SND_BINAURAL_PATH_NONE},
      {16, 1, 16, 4, SND_BINAURAL_QUALITY_PINNA, SND_BINAURAL_PATH_NONE},
      {65535, 2, 16, 4, SND_BINAURAL_QUALITY_BASIC, SND_BINAURAL_PATH_VOICE},
      {1, 2, 16, 4, SND_BINAURAL_QUALITY_BASIC, SND_BINAURAL_PATH_VOICE},
      {3, 2, 16, 4, SND_BINAURAL_QUALITY_BASIC, SND_BINAURAL_PATH_VOICE},
      {5, 2, 16, 4, SND_BINAURAL_QUALITY_BASIC, SND_BINAURAL_PATH_VOICE},
      {16, 2, 1, 0, SND_BINAURAL_QUALITY_PINNA, SND_BINAURAL_PATH_VOICE},
      {16, 4, 16, 4, SND_BINAURAL_QUALITY_PINNA, SND_BINAURAL_PATH_VIRTUALISER},
      {16, 6, 16, 4, SND_BINAURAL_QUALITY_PINNA, SND_BINAURAL_PATH_VIRTUALISER},
      {16, 8, 16, 4, SND_BINAURAL_QUALITY_BASIC, SND_BINAURAL_PATH_VIRTUALISER},
      {0, 6, 16, 4, SND_BINAURAL_QUALITY_BASIC, SND_BINAURAL_PATH_NONE},
  };
  for (const Case& k : cases) {
    snd_config c = Cfg(k.voices, k.outCh);
    c.max_real_voices = k.real;
    c.fade_reserve_voices = k.reserve;
    c.binaural_quality = k.quality;
    Harness h(c);
    SND_REQUIRE_EQ(h.created, SND_OK);
    const Info i = h.sys->GetBinauralInfo();
    const std::uint32_t realTotal = k.real + k.reserve;
    const std::uint32_t cap = k.path == SND_BINAURAL_PATH_NONE ? i.capacity : std::min(k.voices, realTotal);
    SND_CHECK_MSG(i.path == k.path, "voices %u ch %u: path %u, expected %u", k.voices, k.outCh, i.path, k.path);
    SND_CHECK_EQ(i.renderChannels, k.outCh);
    SND_CHECK_EQ(i.quality, k.quality);
    if (k.voices == 0u) SND_CHECK_EQ(i.capacity, 0u);
    SND_CHECK_EQ(i.capacity, cap);
    if (k.path == SND_BINAURAL_PATH_VOICE) {
      SND_CHECK_MSG(i.kernelCap == CapOf(cap, realTotal), "capacity %u: kernelCap %u, expected %u", cap, i.kernelCap,
                    CapOf(cap, realTotal));
    }
    SND_CHECK_EQ(i.requested, 0u);
    SND_CHECK_EQ(i.modeWeight, 0.0f);
    SND_CHECK_EQ(i.voicesBinaural, 0u);
    SND_CHECK_EQ(i.kernelPeak, 0u);
  }
}

SND_TEST(IndepBinaural, InvalidConfigIsRefused) {
  snd_config c = Cfg();
  c.max_binaural_voices = 65536u;
  {
    Harness h(c);
    SND_CHECK_EQ(h.created, SND_ERR_INVALID_ARGUMENT);
    SND_CHECK(h.sys == nullptr);
  }
  c = Cfg();
  c.max_binaural_voices = 0xFFFFFFFFu;
  {
    Harness h(c);
    SND_CHECK_EQ(h.created, SND_ERR_INVALID_ARGUMENT);
  }
  c = Cfg();
  c.binaural_quality = 2u;
  {
    Harness h(c);
    SND_CHECK_EQ(h.created, SND_ERR_INVALID_ARGUMENT);
  }
  c = Cfg();
  c.binaural_quality = 0xFFFFFFFFu;
  {
    Harness h(c);
    SND_CHECK_EQ(h.created, SND_ERR_INVALID_ARGUMENT);
  }
}

// ---------------------------------------------------------------------------------------------------
// Bit identity of pan mode
// ---------------------------------------------------------------------------------------------------
namespace {
// A long random scene: 3D / 2D / stereo / 8-channel / send / mono-bus voices start and stop, emitters and
// the listener move and rotate, a second weighted seat comes and goes. `perBlock(rig, block)` is called
// before each block (mode changes).
template <typename F>
std::vector<float> RandomScene(snd_config c, std::uint32_t seed, std::uint32_t blocks, F perBlock) {
  c.listener_mode = SND_LISTENER_WEIGHTED;
  Rig r(c);
  Rng rng{seed};
  const char* events[] = {"n3d", "n2d", "nMono", "st3d", "e8", "short", "wet3d", "half", "spread1", "blend0", "sine3d"};
  std::vector<snd_emitter_handle> em;
  for (std::uint32_t i = 0; i < 24; ++i) {
    em.push_back(r.Emitter(snd_vec3{rng.Unit() * 20 - 10, rng.Unit() * 4 - 2, rng.Unit() * 20 - 10}));
  }
  std::vector<snd_playback_handle> pb;
  for (std::uint32_t b = 0; b < blocks; ++b) {
    const std::uint32_t op = rng.Below(16);
    if (op < 4 && pb.size() < 40) {
      pb.push_back(r.Play(events[rng.Below(11)], em[rng.Below(24)]));
    } else if (op < 6 && !pb.empty()) {
      const std::uint32_t k = rng.Below(static_cast<std::uint32_t>(pb.size()));
      r.h.sys->Stop(pb[k], rng.Below(2) == 0u ? 0.0f : 0.02f, nullptr);
      pb.erase(pb.begin() + k);
    }
    for (std::uint32_t m = 0; m < 4; ++m) {
      r.Move(em[rng.Below(24)], snd_vec3{rng.Unit() * 20 - 10, rng.Unit() * 4 - 2, rng.Unit() * 20 - 10});
    }
    if ((b % 7u) == 0u) {
      const float a = rng.Unit() * 6.2831853f;
      const snd_listener_desc l = Listener(snd_vec3{rng.Unit() * 2, 0, rng.Unit() * 2}, snd_vec3{std::sin(a), 0, std::cos(a)});
      r.h.sys->SetListener(0, &l);
    }
    if ((b % 50u) == 25u) {
      snd_listener_desc l2 = Listener(snd_vec3{5, 0, 5}, snd_vec3{-1, 0, 0}, kUp, 0.3f + rng.Unit());
      l2.enabled = (b % 100u) == 25u ? 1u : 0u;
      r.h.sys->SetListener(1, &l2);
    }
    perBlock(r, b);
    r.h.Step();
  }
  return r.h.all;
}
}  // namespace

// Attack surface: pan mode vs capacity 0 over long random scenes. The capacity-16 system is told
// "pan" every block with changing limits and fades (must be a no-op on the output).
SND_TEST(IndepBinaural, PanModeEqualsNoCapacityOverRandomScenes) {
  for (std::uint32_t seed = 1; seed <= 3; ++seed) {
    const std::vector<float> ref = RandomScene(Cfg(0), seed, 600, [](Rig&, std::uint32_t) {});
    const std::vector<float> pan = RandomScene(Cfg(16), seed, 600, [](Rig& r, std::uint32_t b) {
      r.Mode(false, b % 17u, static_cast<float>(b % 5u) * 0.1f);
    });
    const std::vector<float> untouched = RandomScene(Cfg(16), seed, 600, [](Rig&, std::uint32_t) {});
    std::size_t d = 0;
    SND_CHECK_MSG(SameBits(ref, pan, 0, &d), "seed %u: pan mode differs from capacity 0 at sample %zu", seed, d);
    SND_CHECK_MSG(SameBits(ref, untouched, 0, &d), "seed %u: default (never requested) differs at sample %zu", seed, d);
    SND_CHECK(AllFinite(ref));
  }
}

// After binaural -> pan, from the first block that starts with G == 0 the output equals capacity 0
// (the selection state is cleared, in.pan is untouched again).
SND_TEST(IndepBinaural, BinauralThenPanReturnsToBitIdentity) {
  std::vector<float> weights;
  const std::uint32_t kOn = 100, kOff = 300;
  const std::vector<float> ref = RandomScene(Cfg(0), 9, 600, [](Rig&, std::uint32_t) {});
  const std::vector<float> bin = RandomScene(Cfg(16), 9, 600, [&](Rig& r, std::uint32_t b) {
    if (b == kOn) r.Mode(true, kKeep, 0.05f);
    if (b == kOff) r.Mode(false, kKeep, 0.1f);
    weights.push_back(r.I().modeWeight);  // G at the end of block b - 1
  });
  const std::size_t perBlock = std::size_t{256} * 2u;
  // The binaural blocks differ from pan (the mode did something).
  SND_CHECK(!SameBits(std::vector<float>(ref.begin() + perBlock * (kOn + 5), ref.begin() + perBlock * kOff),
                      std::vector<float>(bin.begin() + perBlock * (kOn + 5), bin.begin() + perBlock * kOff)));
  std::uint32_t first = 0;
  for (std::uint32_t b = kOff + 1; b < weights.size(); ++b) {
    if (weights[b] == 0.0f) {
      first = b;
      break;
    }
  }
  SND_REQUIRE(first != 0u);
  // 0.1 s fade at 48 kHz / 256 frames: 19 blocks (+1 for the one-block delay of the read-back).
  SND_CHECK_MSG(first <= kOff + 21u, "G back at 0 only at block %u", first);
  std::size_t d = 0;
  SND_CHECK_MSG(SameBits(ref, bin, perBlock * first, &d), "differs after the fade at sample %zu (block %zu)", d,
                d / perBlock);
  // Before the switch-on, identical as well.
  SND_CHECK(SameBits(std::vector<float>(ref.begin(), ref.begin() + perBlock * kOn),
                     std::vector<float>(bin.begin(), bin.begin() + perBlock * kOn)));
}

// limit 0 with the mode on: G goes to 1 but no voice is binaural -> output bit-identical to pan.
// A path-NONE system (mono render, capacity 0) ignores the request.
SND_TEST(IndepBinaural, LimitZeroAndPathNoneAreBitIdenticalToPan) {
  const std::vector<float> ref = RandomScene(Cfg(0), 4, 200, [](Rig&, std::uint32_t) {});
  bool sawG = false;
  const std::vector<float> lim0 = RandomScene(Cfg(16), 4, 200, [&](Rig& r, std::uint32_t b) {
    if (b == 0u) r.Mode(true, 0u, 0.0f);
    if (b > 2u) {
      const Info i = r.I();
      sawG = sawG || i.modeWeight == 1.0f;
      SND_CHECK_EQ(i.voiceLimit, 0u);
      SND_CHECK_EQ(i.voicesBinaural, 0u);
      SND_CHECK_EQ(i.voicesFull, 0u);
    }
  });
  SND_CHECK(sawG);
  SND_CHECK(SameBits(ref, lim0));
  for (std::uint32_t outCh : {1u, 2u}) {
    const std::vector<float> a = RandomScene(Cfg(0, outCh), 5, 100, [](Rig&, std::uint32_t) {});
    const std::vector<float> b = RandomScene(Cfg(outCh == 1u ? 16u : 0u, outCh), 5, 100, [](Rig& r, std::uint32_t k) {
      r.Mode(true, kKeep, 0.0f);
      if (k > 1u) {
        SND_CHECK_EQ(r.I().modeWeight, 0.0f);
        SND_CHECK_EQ(r.I().voicesBinaural, 0u);
      }
    });
    SND_CHECK_MSG(SameBits(a, b), "path NONE (%u ch) not bit-identical", outCh);
  }
}

// ---------------------------------------------------------------------------------------------------
// Direction end to end
// ---------------------------------------------------------------------------------------------------
namespace {
struct Ear {
  int lead;                // frames R leads L
  double hfDb, broadDb;    // R over L
  bool symmetric;          // L == R bit-exact over the window
  double maxAbsDiff;
};
Ear Measure(const snd_config& c, snd_listener_desc l, snd_vec3 emitterPos, bool binaural, const char* ev = "n3d") {
  Rig r(c);
  r.h.sys->SetListener(0, &l);
  const snd_emitter_handle e = r.Emitter(emitterPos);
  r.Mode(binaural, kKeep, 0.0f);
  r.Play(ev, e);
  r.h.Steps(12);
  const std::size_t n = std::size_t{r.F()} * 6u;
  const std::size_t from = r.T() - n;
  Ear out{};
  const int maxLag = static_cast<int>(0.0012 * r.h.sys->SampleRate()) + 2;
  out.lead = RightLead(r, from, n, maxLag);
  out.hfDb = 20.0 * std::log10(DiffRms(r, 1, from, n) / std::max(1e-30, DiffRms(r, 0, from, n)));
  out.broadDb = 20.0 * std::log10(Rms(r, 1, from, n) / std::max(1e-30, Rms(r, 0, from, n)));
  out.symmetric = true;
  out.maxAbsDiff = 0;
  for (std::size_t i = from; i < from + n; ++i) {
    if (std::memcmp(&r.h.all[i * 2], &r.h.all[i * 2 + 1], 4) != 0) out.symmetric = false;
    out.maxAbsDiff = std::max(out.maxAbsDiff, std::fabs(double(r.At(i, 0)) - r.At(i, 1)));
  }
  if (binaural) {
    SND_CHECK_EQ(r.I().modeWeight, 1.0f);
    SND_CHECK_EQ(r.I().voicesFull, 1u);
  }
  return out;
}
// Woodworth ITD on the lateral angle theta (rad), frames.
double ItdFrames(double theta, double rate) { return 0.0875 / 343.0 * (theta + std::sin(theta)) * rate; }
}  // namespace

// Brief: emitter at (+3, 0, 0): R leads by about 0.656 ms, louder at high frequencies; 45 deg; the
// left side mirrors. Then the same after rotating / moving / rolling the listener: the side is the
// listener-local one. Pan mode of the same scene has no lead (lag 0).
SND_TEST(IndepBinaural, LeftRightEndToEndAfterRotatingTheListener) {
  const snd_config c = Cfg();
  const double rate = 48000.0;
  const double itd90 = ItdFrames(3.14159265358979 / 2, rate);  // 31.5
  const double itd45 = ItdFrames(3.14159265358979 / 4, rate);  // 18.3
  struct Pose {
    snd_vec3 pos, fwd, up;
  };
  const Pose poses[] = {
      {{0, 0, 0}, {0, 0, 1}, {0, 1, 0}},
      {{0, 0, 0}, {0, 0, -1}, {0, 1, 0}},
      {{10, 2, -5}, {1, 0, 0}, {0, 1, 0}},
      {{-3, 0, 7}, {0.6f, 0, -0.8f}, {0, 1, 0}},
      {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}},   // rolled 90 deg: "right" is world -y
      {{1, 1, 1}, {0, 1, 0}, {0, 0, -1}},  // looking up
  };
  for (const Pose& p : poses) {
    const snd_vec3 right = RightOf(p.fwd, p.up);
    const snd_listener_desc l = Listener(p.pos, p.fwd, p.up);
    const Ear rb = Measure(c, l, Add(p.pos, right, 3.0f), true);
    SND_CHECK_MSG(std::fabs(rb.lead - itd90) <= 1.5, "right: lead %d frames, expected %.1f", rb.lead, itd90);
    SND_CHECK_MSG(rb.hfDb > 10.0, "right: HF ILD %.1f dB", rb.hfDb);
    SND_CHECK_MSG(rb.broadDb > 0.0, "right: broadband %.1f dB", rb.broadDb);
    const Ear lb = Measure(c, l, Add(p.pos, right, -3.0f), true);
    SND_CHECK_MSG(std::fabs(lb.lead + itd90) <= 1.5, "left: lead %d frames, expected %.1f", lb.lead, -itd90);
    SND_CHECK_MSG(lb.hfDb < -10.0, "left: HF ILD %.1f dB", lb.hfDb);
    const snd_vec3 diag = Add(Add(p.pos, right, 2.1213203f), p.fwd, 2.1213203f);
    const Ear d = Measure(c, l, diag, true);
    SND_CHECK_MSG(std::fabs(d.lead - itd45) <= 1.5, "45 deg: lead %d frames, expected %.1f", d.lead, itd45);
    // Pan mode: no inter-aural delay at 45 deg, louder on the right.
    const Ear dp = Measure(c, l, diag, false);
    SND_CHECK_EQ(dp.lead, 0);
    SND_CHECK(dp.broadDb > 0.0);
  }
}

// x == 0 (median plane): the kernel gives L == R bit-exactly; the 3D pan share is gone at blend 1,
// spread 0, W 1. Front, above, below and behind, also with a rotated / moved listener.
SND_TEST(IndepBinaural, MedianPlaneGivesIdenticalEars) {
  for (std::uint32_t q : {SND_BINAURAL_QUALITY_BASIC, SND_BINAURAL_QUALITY_PINNA}) {
    snd_config c = Cfg();
    c.binaural_quality = q;
    const snd_listener_desc l0 = Listener();
    const snd_vec3 ps[] = {{0, 0, 3}, {0, 3, 0}, {0, -3, 0}, {0, 2, 2}, {0, 0, -3}};
    for (const snd_vec3& p : ps) {
      const Ear e = Measure(c, l0, p, true);
      // Behind: the pan azimuth is atan2(0, -z) = pi; the residual pan share must be exactly 0 anyway.
      SND_CHECK_MSG(e.symmetric, "q %u (%g %g %g): L != R, max |L - R| %g", q, double(p.x), double(p.y), double(p.z),
                    e.maxAbsDiff);
    }
    // Moved and turned listener, emitter on its forward axis.
    const snd_listener_desc l1 = Listener(snd_vec3{4, 0, -2}, snd_vec3{1, 0, 0});
    const Ear e1 = Measure(c, l1, snd_vec3{9, 0, -2}, true);
    SND_CHECK_MSG(e1.maxAbsDiff < 1e-6, "turned listener: max |L - R| %g", e1.maxAbsDiff);
  }
  // Elevation reaches the voice: above and front differ (quality PINNA).
  Rig a, b;
  const snd_emitter_handle ea = a.Emitter({0, 0, 3}), eb = b.Emitter({0, 3, 0});
  a.Mode(true, kKeep, 0.0f);
  b.Mode(true, kKeep, 0.0f);
  a.Play("n3d", ea);
  b.Play("n3d", eb);
  a.h.Steps(8);
  b.h.Steps(8);
  SND_CHECK(!SameBits(a.h.all, b.h.all));
}

// Degenerate geometry: emitter at the listener, exactly behind, listener up parallel to forward, zero
// forward; the output stays finite in both modes.
SND_TEST(IndepBinaural, DegenerateGeometryStaysFinite) {
  struct G {
    snd_listener_desc l;
    snd_vec3 e;
  };
  const G gs[] = {
      {Listener(), {0, 0, 0}},
      {Listener({1, 2, 3}), {1, 2, 3}},
      {Listener(), {0, 0, -1e-30f}},
      {Listener({0, 0, 0}, {0, 1, 0}, {0, 1, 0}), {3, 0, 0}},    // up parallel to forward
      {Listener({0, 0, 0}, {0, 0, 0}, {0, 1, 0}), {3, 0, 0}},    // zero forward
      {Listener({0, 0, 0}, {0, 0, 1}, {0, 0, 0}), {3, 0, 0}},    // zero up
      {Listener({0, 0, 0}, {0, 0, 1e-30f}, {0, 1, 0}), {0, 0, 2}},
      {Listener(), {1e-20f, 0, 1e-20f}},
  };
  for (const G& g : gs) {
    for (bool bin : {false, true}) {
      Rig r;
      r.h.sys->SetListener(0, &g.l);
      const snd_emitter_handle e = r.Emitter(g.e);
      r.Mode(bin, kKeep, 0.0f);
      r.Play("n3d", e);
      r.Play("st3d", e);
      r.Play("e8", e);
      r.h.Steps(10);
      SND_CHECK_MSG(AllFinite(r.h.all), "non-finite output (binaural %d, emitter %g %g %g)", bin ? 1 : 0,
                    double(g.e.x), double(g.e.y), double(g.e.z));
    }
  }
}

namespace {
float Nan() { return std::numeric_limits<float>::quiet_NaN(); }
float Inf() { return std::numeric_limits<float>::infinity(); }
}  // namespace

// NaN / +-Inf / 1e30 emitter and listener positions (run under ASan + UBSan): the selection never orders
// a non-finite key (std::nth_element with NaN = UB); the affected voice is not binaural (output as in
// pan mode); the membership of the other voices is unchanged.
SND_TEST(IndepBinaural, NonFinitePositionsAreNeverSelected) {
  const snd_vec3 bad[] = {{Nan(), 0, 0}, {0, Nan(), 0}, {0, 0, Nan()}, {Inf(), 0, 0}, {-Inf(), 0, 0},
                          {0, 0, Inf()}, {Inf(), -Inf(), Inf()}, {1e30f, 0, 0}, {-1e30f, 1e30f, 1e30f},
                          {3.4e38f, 3.4e38f, 3.4e38f}};
  for (const snd_vec3& p : bad) {
    // One bad voice alone: binaural mode output == pan mode output (bitwise, NaN included).
    std::vector<float> outs[2];
    float wBad[2] = {0, 0};
    for (int bin = 0; bin < 2; ++bin) {
      Rig r(Cfg(2));
      const snd_emitter_handle e = r.Emitter(p);
      r.Mode(bin == 1, kKeep, 0.0f);
      const snd_playback_handle pb = r.Play("n3d", e);
      r.h.Steps(6);
      wBad[bin] = r.W(pb);
      outs[bin] = r.h.all;
    }
    const bool finiteDistance = std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    if (!finiteDistance || wBad[1] == 0.0f) {
      SND_CHECK_MSG(wBad[1] == 0.0f, "(%g %g %g): weight %g", double(p.x), double(p.y), double(p.z), double(wBad[1]));
      SND_CHECK_MSG(SameBits(outs[0], outs[1]), "(%g %g %g): not panned as today", double(p.x), double(p.y), double(p.z));
    } else {
      // A huge finite position may be selected; then the output must be finite whenever pan is.
      SND_CHECK(!AllFinite(outs[0]) || AllFinite(outs[1]));
    }
    // With good voices around: limit 2, near voices at 1 and 2 m keep weight 1; a bad emitter that
    // comes and goes every block never disturbs them, and no voice outside them gets weight.
    Rig r(Cfg(2));
    r.Mode(true, kKeep, 0.0f);
    const snd_emitter_handle e1 = r.Emitter({1, 0, 1}), e2 = r.Emitter({-2, 0, 0}), e3 = r.Emitter({0, 0, 5});
    const snd_emitter_handle eb = r.Emitter(p);
    const snd_playback_handle p1 = r.Play("n3d", e1), p2 = r.Play("n3d", e2), p3 = r.Play("n3d", e3);
    const snd_playback_handle pbad = r.Play("n3d", eb);
    r.h.Steps(3);
    for (std::uint32_t b = 0; b < 40; ++b) {
      r.Move(eb, (b & 1u) != 0u ? p : snd_vec3{0, 0, 50});
      r.h.Step();
      SND_CHECK_EQ(r.W(p1), 1.0f);
      SND_CHECK_EQ(r.W(p2), 1.0f);
      SND_CHECK_EQ(r.W(p3), 0.0f);
      if (!finiteDistance) SND_CHECK_EQ(r.W(pbad), 0.0f);
      SND_CHECK(r.I().voicesBinaural <= r.I().kernelCap);
    }
    // Listener at NaN / Inf: every voice ineligible (no ordering of NaN keys), nothing crashes.
    snd_listener_desc l = Listener(p);
    r.h.sys->SetListener(0, &l);
    r.h.Steps(8);
    if (!finiteDistance) {
      SND_CHECK_EQ(r.W(p1), 0.0f);
      SND_CHECK_EQ(r.W(p2), 0.0f);
      SND_CHECK_EQ(r.I().voicesFull, 0u);
    }
    l = Listener();
    r.h.sys->SetListener(0, &l);
    r.Move(eb, snd_vec3{0, 0, 50});
    r.h.Steps(12);
    SND_CHECK_EQ(r.W(p1), 1.0f);
    SND_CHECK_EQ(r.W(p2), 1.0f);
    std::vector<float> tail(r.h.all.end() - static_cast<std::ptrdiff_t>(r.F() * 2u * 4u), r.h.all.end());
    SND_CHECK_MSG(AllFinite(tail), "(%g %g %g): output not finite after the position recovered", double(p.x),
                  double(p.y), double(p.z));
  }
}

// ---------------------------------------------------------------------------------------------------
// Thinning, LOD, hysteresis, kernel cap
// ---------------------------------------------------------------------------------------------------

// 8 voices at 1..8 m, limit 3: the 3 nearest have weight 1 after the swap time, the rest 0. The
// swap ramp is linear: frames / swapFrames per block (swapFrames = max(shortFade, 20 ms)).
SND_TEST(IndepBinaural, ThinningKeepsNearestAndRampsLinearly) {
  Rig r;
  std::vector<snd_emitter_handle> em;
  std::vector<snd_playback_handle> pb;
  for (std::uint32_t i = 0; i < 8; ++i) {
    // Shuffled start order so the real slots do not follow the distance.
    const std::uint32_t k = (i * 5u + 3u) % 8u;
    em.push_back(r.Emitter(snd_vec3{0, 0, 1.0f + float(k)}));
  }
  for (std::uint32_t i = 0; i < 8; ++i) pb.push_back(r.Play("n3d", em[i]));
  r.h.Steps(2);
  r.Mode(true, 3u, 0.0f);
  r.h.Steps(1);
  // First block after enabling (G0 == 0): every slot jumps to its target.
  for (std::uint32_t i = 0; i < 8; ++i) {
    const std::uint32_t k = (i * 5u + 3u) % 8u;
    SND_CHECK_MSG(r.W(pb[i]) == (k < 3u ? 1.0f : 0.0f), "voice at %u m: weight %g", k + 1u, double(r.W(pb[i])));
  }
  SND_CHECK_EQ(r.I().voicesFull, 3u);
  SND_CHECK_EQ(r.I().voicesBinaural, 3u);
  SND_CHECK_EQ(r.I().voiceLimit, 3u);
  SND_CHECK_EQ(r.I().requested, 1u);
  // Move the nearest voice (1 m) to 20 m: the 4 m voice replaces it, both linearly.
  std::uint32_t at1 = 0, at4 = 0;
  for (std::uint32_t i = 0; i < 8; ++i) {
    const std::uint32_t k = (i * 5u + 3u) % 8u;
    if (k == 0u) at1 = i;
    if (k == 3u) at4 = i;
  }
  r.Move(em[at1], snd_vec3{0, 0, 20});
  const float step = 256.0f / 960.0f;  // 48 kHz: swapFrames = max(240, 960)
  for (std::uint32_t b = 1; b <= 5; ++b) {
    r.h.Step();
    const float up = std::min(1.0f, step * float(b));
    SND_CHECK_MSG(std::fabs(r.W(pb[at4]) - up) < 1e-5f, "block %u: promoted weight %g, expected %g", b,
                  double(r.W(pb[at4])), double(up));
    SND_CHECK_MSG(std::fabs(r.W(pb[at1]) - (1.0f - up)) < 1e-5f, "block %u: demoted weight %g, expected %g", b,
                  double(r.W(pb[at1])), double(1.0f - up));
    SND_CHECK(r.I().voicesBinaural <= 4u);
  }
  SND_CHECK_EQ(r.I().voicesFull, 3u);
  SND_CHECK_EQ(r.I().voicesBinaural, 3u);
}

// Other rates / short fades: the ramp is frames / max(shortFadeFrames, round(0.02 rate)).
SND_TEST(IndepBinaural, SwapRampFollowsRateAndShortFade) {
  struct C {
    std::uint32_t rate, block;
    float shortMs;
  };
  const C cs[] = {{48000, 256, 5.0f}, {44100, 256, 5.0f}, {96000, 1024, 5.0f}, {48000, 64, 50.0f}, {8000, 64, 5.0f},
                  {192000, 512, 30.0f}};
  for (const C& k : cs) {
    snd_config c = Cfg();
    c.sample_rate = k.rate;
    c.block_size = k.block;
    c.tuning.short_fade_ms = k.shortMs;
    Rig r(c);
    const snd_emitter_handle a = r.Emitter({0, 0, 1}), b = r.Emitter({0, 0, 3});
    const snd_playback_handle pa = r.Play("n3d", a), pbb = r.Play("n3d", b);
    r.Mode(true, 1u, 0.0f);
    r.h.Steps(2);
    SND_REQUIRE_EQ(r.W(pa), 1.0f);
    r.Move(a, snd_vec3{0, 0, 10});
    r.h.Step();
    const double shortFrames = std::round(double(k.shortMs) * 0.001 * k.rate);
    const double swap = std::max(shortFrames, std::round(0.02 * k.rate));
    const double expected = std::min(1.0, double(k.block) / swap);
    SND_CHECK_MSG(std::fabs(r.W(pbb) - expected) < 1e-5, "rate %u block %u short %g: step %g, expected %g", k.rate,
                  k.block, double(k.shortMs), double(r.W(pbb)), expected);
  }
}

// Hysteresis: two voices at 4.0 / 4.2 m swapping by 0.1 m every block: membership constant. A swap
// beyond 15 % happens (over the swap ramp).
SND_TEST(IndepBinaural, HysteresisPreventsFlapping) {
  Rig r;
  const snd_emitter_handle a = r.Emitter({0, 0, 4.0f}), b = r.Emitter({0, 0, 4.2f});
  const snd_playback_handle pa = r.Play("n3d", a), pbb = r.Play("n3d", b);
  r.Mode(true, 1u, 0.0f);
  r.h.Steps(2);
  SND_REQUIRE_EQ(r.W(pa), 1.0f);
  for (std::uint32_t k = 0; k < 60; ++k) {
    const bool odd = (k & 1u) != 0u;
    r.Move(a, snd_vec3{0, 0, odd ? 4.0f : 4.1f + 0.05f});
    r.Move(b, snd_vec3{0, 0, odd ? 4.2f : 4.0f});
    r.h.Step();
    SND_CHECK_EQ(r.W(pa), 1.0f);
    SND_CHECK_EQ(r.W(pbb), 0.0f);
  }
  // b at 4.0, a at 4.0 / 0.85 * 1.01 (just beyond the bonus): a is demoted.
  r.Move(b, snd_vec3{0, 0, 4.0f});
  r.Move(a, snd_vec3{0, 0, 4.0f / 0.85f * 1.01f});
  r.h.Steps(6);
  SND_CHECK_EQ(r.W(pbb), 1.0f);
  SND_CHECK_EQ(r.W(pa), 0.0f);
  // Just inside the bonus (b is the member now): nothing changes.
  r.Move(a, snd_vec3{0, 0, 4.0f * 0.85f * 1.01f});
  r.h.Steps(6);
  SND_CHECK_EQ(r.W(pbb), 1.0f);
  SND_CHECK_EQ(r.W(pa), 0.0f);
}

// Equal distances: exactly N full members, chosen deterministically (two runs give the same weights).
SND_TEST(IndepBinaural, TieBreakIsDeterministic) {
  std::vector<float> w[2];
  for (int run = 0; run < 2; ++run) {
    Rig r;
    std::vector<snd_playback_handle> pb;
    for (std::uint32_t i = 0; i < 10; ++i) {
      const float a = 0.6283185f * float(i);
      pb.push_back(r.Play("n3d", r.Emitter(snd_vec3{3 * std::sin(a), 0, 3 * std::cos(a)})));
    }
    r.Mode(true, 4u, 0.0f);
    r.h.Steps(4);
    std::uint32_t full = 0;
    for (const snd_playback_handle& p : pb) {
      w[run].push_back(r.W(p));
      full += r.W(p) == 1.0f ? 1u : 0u;
    }
    SND_CHECK_EQ(full, 4u);
    SND_CHECK_EQ(r.I().voicesBinaural, 4u);
  }
  SND_CHECK(w[0] == w[1]);
}

// LOD scales the limit: 0 -> N, 1 -> N*3/4, 2 -> N/2, 3 -> N/4 (integer floor); N = min(limit, capacity).
SND_TEST(IndepBinaural, LodScalesTheLimit) {
  for (std::uint32_t n : {16u, 5u, 3u, 1u, 20u}) {
    Rig r;
    for (std::uint32_t i = 0; i < 20; ++i) r.Play("n3d", r.Emitter(snd_vec3{0, 0, 1.0f + float(i)}));
    r.Mode(true, n, 0.0f);
    const std::uint32_t nEff = std::min(n, r.I().capacity);
    for (std::uint32_t level : {0u, 1u, 2u, 3u, 1u, 0u}) {
      r.h.sys->SetLodLevelForTesting(level);
      r.h.Steps(8);
      SND_CHECK_MSG(r.I().voiceLimit == Lod(nEff, level), "N %u LOD %u: voiceLimit %u, expected %u", nEff, level,
                    r.I().voiceLimit, Lod(nEff, level));
      SND_CHECK_MSG(r.I().voicesFull == Lod(nEff, level), "N %u LOD %u: voicesFull %u", nEff, level, r.I().voicesFull);
      SND_CHECK(r.I().voicesBinaural <= r.I().kernelCap);
    }
  }
}

// limit larger than the real voice count / capacity: clamped to the capacity; 0xFFFFFFFF keeps it.
SND_TEST(IndepBinaural, LimitIsClampedAndKept) {
  snd_config c = Cfg(1000);
  Rig r(c);
  SND_CHECK_EQ(r.I().capacity, 20u);  // 16 real + 4 fade reserve
  SND_CHECK_EQ(r.I().kernelCap, 20u);
  for (std::uint32_t i = 0; i < 6; ++i) r.Play("n3d", r.Emitter(snd_vec3{0, 0, 1.0f + float(i)}));
  r.Mode(true, 5000u, 0.0f);
  r.h.Steps(3);
  SND_CHECK_EQ(r.I().voiceLimit, 20u);
  SND_CHECK_EQ(r.I().voicesFull, 6u);
  r.Mode(true, 2u, 0.0f);
  r.h.Steps(8);
  SND_CHECK_EQ(r.I().voiceLimit, 2u);
  r.Mode(true, kKeep, 0.0f);
  r.h.Steps(8);
  SND_CHECK_EQ(r.I().voiceLimit, 2u);
  SND_CHECK_EQ(r.I().voicesFull, 2u);
  r.Mode(false, kKeep, 0.0f);
  r.h.Steps(3);
  r.Mode(true, kKeep, 0.0f);
  r.h.Steps(3);
  SND_CHECK_EQ(r.I().voiceLimit, 2u);
}

// F18: voicesBinaural <= kernelCap after every block while the nearest set rotates every block, LOD
// changes, voices start and stop every block and the mode toggles; when the churn stops the nearest N
// are full members within swapFrames + 4 blocks. Capacities 16 (cap 24), 1 (cap 2), 5 (cap 7) and
// realTotal (cap = realTotal).
SND_TEST(IndepBinaural, KernelCapHoldsUnderChurn) {
  for (std::uint32_t capacity : {16u, 1u, 5u, 72u}) {
    snd_config c = Cfg(capacity);
    c.max_real_voices = 64;
    c.fade_reserve_voices = 8;
    Rig r(c);
    const std::uint32_t realTotal = 72;
    const std::uint32_t n = std::min(capacity, realTotal);
    SND_REQUIRE_EQ(r.I().capacity, n);
    SND_CHECK_EQ(r.I().kernelCap, CapOf(n, realTotal));
    const std::uint32_t cap = r.I().kernelCap;
    std::vector<snd_emitter_handle> em;
    std::vector<snd_playback_handle> pb;
    for (std::uint32_t i = 0; i < 56; ++i) {
      em.push_back(r.Emitter(snd_vec3{0, 0, 1.0f + float(i)}));
      pb.push_back(r.Play("n3d", em[i]));
    }
    std::vector<snd_emitter_handle> extra;
    for (std::uint32_t i = 0; i < 8; ++i) extra.push_back(r.Emitter(snd_vec3{0, 0, 0.5f}));
    std::vector<snd_playback_handle> transient;
    r.Mode(true, kKeep, 0.0f);
    r.h.Step();
    std::uint32_t peak = 0, violations = 0, sinceChange = 0, lastLimit = 0xFFFFFFFFu;
    Rng rng{capacity};
    for (std::uint32_t b = 0; b < 400; ++b) {
      // Rotate: a completely different set is nearest every block.
      const std::uint32_t base = (b * 16u) % 56u;
      for (std::uint32_t i = 0; i < 56; ++i) {
        const std::uint32_t rank = (i + 56u - base) % 56u;
        r.Move(em[i], snd_vec3{0.3f * float(rank % 3u), 0, 1.0f + float(rank)});
      }
      // Start / stop every block, sometimes into slots that were just freed.
      if (!transient.empty() && (b % 2u) == 0u) {
        r.h.sys->Stop(transient.front(), 0.0f, nullptr);
        transient.erase(transient.begin());
      }
      transient.push_back(r.Play((b % 3u) == 0u ? "short" : "n3d", extra[b % 8u]));
      if (transient.size() > 6u) {
        r.h.sys->Stop(transient.front(), 0.0f, nullptr);
        transient.erase(transient.begin());
      }
      if ((b % 37u) == 0u) r.h.sys->SetLodLevelForTesting(rng.Below(4));
      if ((b % 40u) == 39u) r.Mode((b / 40u) % 2u == 1u, kKeep, (b % 80u) == 39u ? 0.0f : 0.02f);
      r.h.Step();
      const Info i = r.I();
      // Per-block bound while N is steady (orchestrator note): N = LOD-scaled limit, unchanged for
      // more than the swap time (4 blocks at 48 kHz / 256) -> voicesBinaural <= min(cap, N + max(1, N/2)).
      sinceChange = i.voiceLimit == lastLimit ? sinceChange + 1u : 0u;
      lastLimit = i.voiceLimit;
      if (sinceChange > 5u) {
        SND_CHECK_MSG(i.voicesBinaural <= std::min(cap, CapOf(i.voiceLimit, realTotal)),
                      "capacity %u block %u: %u kernels with N %u steady", capacity, b, i.voicesBinaural, i.voiceLimit);
      }
      peak = std::max(peak, i.voicesBinaural);
      if (i.voicesBinaural > cap) ++violations;
      SND_CHECK(i.voicesFull <= i.voicesBinaural);
      SND_CHECK(i.voicesFull <= i.voiceLimit);
      SND_CHECK(i.modeWeight >= 0.0f && i.modeWeight <= 1.0f);
    }
    SND_CHECK_MSG(violations == 0u, "capacity %u: %u blocks above the kernel cap %u (peak %u)", capacity, violations,
                  cap, peak);
    SND_CHECK_MSG(r.I().kernelPeak <= cap, "capacity %u: kernelPeak %u > cap %u", capacity, r.I().kernelPeak, cap);
    SND_CHECK(r.I().kernelPeak >= peak);
    SND_CHECK(AllFinite(r.h.all));
    // Churn stops: nearest N are full members within swapFrames + 4 blocks (4 + 4 at 48 kHz / 256).
    for (const snd_playback_handle& p : transient) r.h.sys->Stop(p, 0.0f, nullptr);
    r.h.sys->SetLodLevelForTesting(0);
    r.Mode(true, kKeep, 0.0f);
    r.h.Steps(8);
    SND_CHECK_MSG(r.I().voicesFull == std::min(n, 56u), "capacity %u: %u full members after the churn", capacity,
                  r.I().voicesFull);
    SND_CHECK_EQ(r.I().voicesBinaural, std::min(n, 56u));
  }
}

// A new voice inside the nearest N has weight 1 in its first block (no slide from pan); a new voice
// beyond the limit has 0; with the kernel cap reached a new nearest voice starts panned and ramps later.
SND_TEST(IndepBinaural, NewVoiceStartsAtItsTarget) {
  Rig r;
  r.Mode(true, 2u, 0.0f);
  const snd_playback_handle far1 = r.Play("n3d", r.Emitter({0, 0, 8}));
  const snd_playback_handle far2 = r.Play("n3d", r.Emitter({0, 0, 9}));
  r.h.Steps(3);
  SND_CHECK_EQ(r.W(far1), 1.0f);
  const snd_playback_handle near = r.Play("n3d", r.Emitter({0, 0, 1}));
  const snd_playback_handle out = r.Play("n3d", r.Emitter({0, 0, 20}));
  r.h.Step();
  SND_CHECK_EQ(r.W(near), 1.0f);
  SND_CHECK_EQ(r.W(out), 0.0f);
  // far2 is being demoted (cap 3 with N = 2): one fading, two full = 3 = cap.
  SND_CHECK(r.W(far2) < 1.0f && r.W(far2) > 0.0f);
  SND_CHECK_EQ(r.I().voicesBinaural, 3u);
  // Cap reached: another nearest voice must wait (panned), then ramp.
  const snd_playback_handle nearer = r.Play("n3d", r.Emitter({0, 0, 0.5f}));
  r.h.Step();
  SND_CHECK_MSG(r.I().voicesBinaural <= 3u, "voicesBinaural %u above the cap 3", r.I().voicesBinaural);
  SND_CHECK_MSG(r.W(nearer) < 1.0f, "a promotion beyond the cap jumped to 1");
  r.h.Steps(10);
  SND_CHECK_EQ(r.W(nearer), 1.0f);
  SND_CHECK_EQ(r.W(near), 1.0f);
  SND_CHECK_EQ(r.W(far1), 0.0f);
  SND_CHECK_EQ(r.I().voicesBinaural, 2u);
}

// Slot reuse: the voice that takes over the real slot of a near member that just ended inherits
// neither its weight nor its hysteresis bonus, and starts with a clean kernel state (no delayed
// samples of the old voice). max_real 2, no fade reserve, the other slot busy: the ended voice's slot
// is the only free one. A ("short", 3000 frames) ends in its 12th block; the new voice is played
// right after that block, so it is placed in the block right after A's last one.
SND_TEST(IndepBinaural, SlotOfAnEndedMemberStartsClean) {
  snd_config c = Cfg();
  c.max_real_voices = 2;
  c.fade_reserve_voices = 0;
  // (a) Clean state: A (noise, near member) ends; Z (silence) takes its slot, near. The other slot holds
  // a silent far voice. Every sample after A's end must be exactly 0.
  {
    Rig r(c);
    r.Mode(true, 1u, 0.0f);
    const snd_emitter_handle ea = r.Emitter({3, 0, 1});
    const snd_playback_handle pa = r.Play("short", ea);
    const snd_playback_handle pf = r.Play("zero3d", r.Emitter({0, 0, 30}));
    r.h.Steps(12);
    SND_REQUIRE_EQ(r.W(pa), 1.0f);
    SND_CHECK_EQ(r.W(pf), 0.0f);
    const snd_playback_handle pz = r.Play("zero3d", ea);
    const std::size_t from = r.T();
    r.h.Step();
    SND_CHECK_EQ(r.W(pz), 1.0f);
    r.h.Steps(2);
    double leak = 0;
    for (std::size_t f = from; f < r.T(); ++f) leak = std::max(leak, std::fabs(double(r.At(f, 0))) + std::fabs(double(r.At(f, 1))));
    SND_CHECK_MSG(leak == 0.0, "after the old voice ended the output carries %g (old kernel state?)", leak);
  }
  // (b) No inherited bonus: A near member ends; B at 4.0 m is not a member; C at 4.2 m in A's slot
  // (4.2 * 0.85 < 4.0: with A's bonus C would win). A run without C shows that C is real (audible) in
  // its first block, i.e. it took A's slot.
  std::vector<float> outs[2];
  for (int withC = 1; withC >= 0; --withC) {
    Rig r(c);
    r.Mode(true, 1u, 0.0f);
    const snd_emitter_handle ea = r.Emitter({0, 0, 1});
    const snd_playback_handle pa = r.Play("short", ea);
    const snd_playback_handle pb = r.Play("n3d", r.Emitter({0, 0, 4.0f}));
    r.h.Steps(12);
    SND_REQUIRE_EQ(r.W(pa), 1.0f);  // A was still selected in its last block
    SND_REQUIRE_EQ(r.W(pb), 0.0f);
    r.Move(ea, snd_vec3{0, 0, 4.2f});
    const snd_playback_handle pc = withC != 0 ? r.Play("n3d", ea) : snd_playback_handle{0};
    r.h.Step();
    outs[withC] = std::vector<float>(r.h.all.end() - 512, r.h.all.end());
    if (withC == 0) break;
    SND_CHECK_MSG(r.W(pc) == 0.0f, "C (4.2 m, new in A's slot) got weight %g: inherited A's membership", double(r.W(pc)));
    SND_CHECK(r.W(pb) > 0.0f);
    r.h.Steps(8);
    SND_CHECK_EQ(r.h.ends.CountOf(pa), 1u);
    SND_CHECK_MSG(r.W(pc) == 0.0f && r.W(pb) == 1.0f, "C (4.2 m, new) %g, B (4.0 m) %g", double(r.W(pc)),
                  double(r.W(pb)));
  }
  SND_CHECK_MSG(!SameBits(outs[0], outs[1]), "C was not real in its first block (case not discriminating)");
}

// ---------------------------------------------------------------------------------------------------
// Mode weight: fade 0 / 10 s, toggled every block
// ---------------------------------------------------------------------------------------------------
SND_TEST(IndepBinaural, ModeFadeIsLinearAndClamped) {
  struct F {
    float seconds;
    double effective;  // clamped to [0, 10]; non-finite = 0
  };
  const F fs[] = {{0.5f, 0.5}, {10.0f, 10.0}, {100.0f, 10.0}, {0.0f, 0.0}, {-1.0f, 0.0}, {Nan(), 0.0}, {Inf(), 0.0}};
  for (const F& f : fs) {
    Rig r;
    r.Play("n3d", r.Emitter({1, 0, 2}));
    r.h.Step();
    r.Mode(true, kKeep, f.seconds);
    // modeStep = 1 / max(shortFadeFrames, fadeFrames); shortFade = 240 at 48 kHz.
    const double fadeFrames = std::max(240.0, f.effective * 48000.0);
    for (std::uint32_t b = 1; b <= 40; ++b) {
      r.h.Step();
      const double expected = std::min(1.0, 256.0 * b / fadeFrames);
      SND_CHECK_MSG(std::fabs(r.I().modeWeight - expected) < 1e-4, "fade %g, block %u: G %g, expected %g",
                    double(f.seconds), b, double(r.I().modeWeight), expected);
      SND_CHECK_EQ(r.I().requested, 1u);
    }
    // Reverse from wherever it is.
    const double g0 = r.I().modeWeight;
    r.Mode(false, kKeep, f.seconds);
    r.h.Step();
    SND_CHECK_MSG(std::fabs(r.I().modeWeight - std::max(0.0, g0 - 256.0 / fadeFrames)) < 1e-4, "fade %g reverse: G %g",
                  double(f.seconds), double(r.I().modeWeight));
    SND_CHECK_EQ(r.I().requested, 0u);
  }
}

// Mode toggled every block (fade 0 and short): G stays in [0, 1], fade 0 reaches each target in one
// block, the cap holds, the output is finite and the same in two runs.
SND_TEST(IndepBinaural, ModeToggledEveryBlock) {
  const float fades[] = {0.0f, 0.004f, 0.05f};
  for (std::uint32_t fi = 0; fi < 3u; ++fi) {
    const float fade = fades[fi];
    std::vector<float> outs[2];
    for (int run = 0; run < 2; ++run) {
      Rig r;
      std::vector<snd_emitter_handle> em;
      for (std::uint32_t i = 0; i < 18; ++i) {
        em.push_back(r.Emitter(snd_vec3{float(i % 5u) - 2.0f, 0, 1.0f + float(i)}));
        r.Play(i % 3u == 0u ? "st3d" : "n3d", em[i]);
      }
      for (std::uint32_t b = 0; b < 200; ++b) {
        const bool on = (b & 1u) == 0u;
        r.Mode(on, (b % 9u) == 0u ? b % 20u : kKeep, fade);
        r.Move(em[b % 18u], snd_vec3{0, 0, 0.5f + float((b * 7u) % 19u)});
        r.h.Step();
        const Info i = r.I();
        SND_CHECK(i.modeWeight >= 0.0f && i.modeWeight <= 1.0f);
        SND_CHECK(i.voicesBinaural <= i.kernelCap);
        if (fade == 0.0f) SND_CHECK_EQ(i.modeWeight, on ? 1.0f : 0.0f);
      }
      SND_CHECK(AllFinite(r.h.all));
      outs[run] = r.h.all;
    }
    SND_CHECK(SameBits(outs[0], outs[1]));
  }
}

// ---------------------------------------------------------------------------------------------------
// Level continuity
// ---------------------------------------------------------------------------------------------------
namespace {
// Largest |x[n] - x[n-1]| on either channel in [from, to).
double MaxStep(const Rig& r, std::size_t from, std::size_t to) {
  double m = 0;
  for (std::size_t f = std::max<std::size_t>(from, 1); f < to; ++f) {
    for (std::uint32_t c = 0; c < 2; ++c) m = std::max(m, std::fabs(double(r.At(f, c)) - r.At(f - 1, c)));
  }
  return m;
}
// Windowed RMS (64 frames) of L + R power.
std::vector<double> Envelope(const Rig& r, std::size_t from, std::size_t to) {
  std::vector<double> e;
  for (std::size_t f = from; f + 64 <= to; f += 64) e.push_back(std::sqrt(Rms(r, 0, f, 64) * Rms(r, 0, f, 64) + Rms(r, 1, f, 64) * Rms(r, 1, f, 64)));
  return e;
}
}  // namespace

// A 200 Hz tone at 30 deg right: the mode crossfade (0.2 s) and a promotion / demotion of a playing
// voice change the level smoothly: no sample step above the steady-state steps (x 1.25) and the
// 64-frame envelope stays within the two end levels +- 3 dB.
SND_TEST(IndepBinaural, LevelIsContinuousDuringModeFadeAndPromotion) {
  Rig r;
  const snd_emitter_handle e = r.Emitter({1.0f, 0, 1.7320508f});
  r.Play("sine3d", e);
  r.h.Steps(20);
  const std::size_t panFrom = r.T() - 4 * 256, panTo = r.T();
  r.Mode(true, kKeep, 0.2f);
  const std::size_t fadeFrom = r.T();
  r.h.Steps(40);  // 0.2 s = 37.5 blocks
  const std::size_t fadeTo = r.T();
  SND_CHECK_EQ(r.I().modeWeight, 1.0f);
  r.h.Steps(4);
  const std::size_t binFrom = r.T() - 4 * 256, binTo = r.T();
  const double steady = std::max(MaxStep(r, panFrom, panTo), MaxStep(r, binFrom, binTo));
  SND_CHECK_MSG(MaxStep(r, fadeFrom, fadeTo) <= steady * 1.25, "mode fade: step %g, steady %g",
                MaxStep(r, fadeFrom, fadeTo), steady);
  const std::vector<double> a = Envelope(r, panFrom, panTo), b = Envelope(r, binFrom, binTo);
  const double lo = std::min(*std::min_element(a.begin(), a.end()), *std::min_element(b.begin(), b.end())) * 0.7071;
  const double hi = std::max(*std::max_element(a.begin(), a.end()), *std::max_element(b.begin(), b.end())) * 1.4142;
  for (double v : Envelope(r, fadeFrom, fadeTo)) SND_CHECK_MSG(v >= lo && v <= hi, "mode fade envelope %g outside [%g, %g]", v, lo, hi);
  // Promotion / demotion of the playing voice: a nearer voice (silent) takes the only seat, then leaves.
  r.Mode(true, 1u, 0.0f);
  r.h.Steps(2);
  const snd_emitter_handle ez = r.Emitter({0, 0, 0.5f});
  const snd_playback_handle pz = r.Play("zero3d", ez);
  const std::size_t demFrom = r.T();
  r.h.Steps(8);
  SND_CHECK_EQ(r.W(pz), 1.0f);
  r.Move(ez, snd_vec3{0, 0, 50});
  r.h.Steps(8);
  const std::size_t demTo = r.T();
  SND_CHECK_MSG(MaxStep(r, demFrom, demTo) <= steady * 1.25, "promotion / demotion: step %g, steady %g",
                MaxStep(r, demFrom, demTo), steady);
  for (double v : Envelope(r, demFrom, demTo)) SND_CHECK_MSG(v >= lo && v <= hi, "swap envelope %g outside [%g, %g]", v, lo, hi);
}

// ---------------------------------------------------------------------------------------------------
// What is (not) binaural
// ---------------------------------------------------------------------------------------------------

// 2D voice, voice on a 1-channel bus, blend 0, spread 1 (mono and stereo): output bit-identical to pan
// mode (blend 0 / 2D / 1-ch bus are not eligible; spread 1 leaves no point share). Half blend / half
// spread: binaural differs from pan. 8-channel source with the signal on the LFE only: nothing on the
// binaural share (LFE weight 0), so not louder than pan.
SND_TEST(IndepBinaural, OnlyThePointShareOfEligibleVoicesIsBinaural) {
  auto render = [](const char* ev, bool bin) {
    Rig r;
    const snd_emitter_handle e = r.Emitter({2, 0.5f, 1});
    r.Mode(bin, kKeep, 0.0f);
    const snd_playback_handle p = r.Play(ev, e);
    r.h.Steps(8);
    return std::make_pair(r.h.all, r.W(p));
  };
  for (const char* ev : {"n2d", "nMono", "blend0", "spread1", "st3dSpread1"}) {
    const auto pan = render(ev, false), bin = render(ev, true);
    SND_CHECK_MSG(SameBits(pan.first, bin.first), "%s: binaural mode changed the output", ev);
  }
  for (const char* ev : {"blend0", "n2d", "nMono"}) SND_CHECK_MSG(render(ev, true).second == 0.0f, "%s: weight > 0", ev);
  for (const char* ev : {"half", "n3d", "st3d", "e8"}) {
    const auto pan = render(ev, false), bin = render(ev, true);
    SND_CHECK_MSG(!SameBits(pan.first, bin.first), "%s: binaural mode did nothing", ev);
    SND_CHECK(AllFinite(bin.first));
  }
  const auto lp = render("lfe8", false), lb = render("lfe8", true);
  double mp = 0, mb = 0;
  for (float v : lp.first) mp = std::max(mp, std::fabs(double(v)));
  for (float v : lb.first) mb = std::max(mb, std::fabs(double(v)));
  SND_CHECK_MSG(mb <= mp + 1e-6, "LFE-only 8-ch source: binaural peak %g, pan peak %g", mb, mp);
}

// Aux routes stay panned (brief 5: reverb / zone sends use the seat matrices): with the listener in a
// reverb zone that feeds Rev, the Rev bus receives the same in both modes (observed by its meter).
SND_TEST(IndepBinaural, ZoneSendsStayPanned) {
  float peaks[2][2] = {};
  for (int bin = 0; bin < 2; ++bin) {
    Rig r;
    const snd_emitter_handle zone = r.Emitter({0, 0, 0});
    const snd_vec3 size{4, 4, 4};
    SND_CHECK_EQ(r.h.sys->SetEmitterShape(zone, SND_EMITTER_SHAPE_BOX, &size), SND_OK);
    SND_CHECK_EQ(r.h.sys->SetReverbZone(zone, HashId("Rev"), 1.0f, 4.0f), SND_OK);
    const snd_emitter_handle e = r.Emitter({3, 0, 1});
    r.Mode(bin == 1, kKeep, 0.0f);
    r.Play("n3d", e);
    r.h.Steps(10);
    snd_meter m{};
    SND_REQUIRE_EQ(r.h.sys->GetMeter(HashId("Rev"), &m), SND_OK);
    peaks[bin][0] = m.peak[0];
    peaks[bin][1] = m.peak[1];
    if (bin == 1) SND_CHECK_EQ(r.I().voicesFull, 1u);
  }
  SND_CHECK(peaks[0][0] > 0.0f || peaks[0][1] > 0.0f);
  SND_CHECK_EQ(peaks[0][0], peaks[1][0]);
  SND_CHECK_EQ(peaks[0][1], peaks[1][1]);
}

// Obstruction 1 applies to both shares: binaural / pan level ratio stays within 3 dB, finite.
SND_TEST(IndepBinaural, ObstructionAppliesToTheBinauralShare) {
  double rms[2][2] = {};
  for (int bin = 0; bin < 2; ++bin) {
    for (int ob = 0; ob < 2; ++ob) {
      Rig r;
      const snd_emitter_handle e = r.Emitter({0, 0, 2});
      r.h.sys->SetParamEmitter(e, HashId("snd.obstruction"), ob == 1 ? 1.0f : 0.0f);
      r.Mode(bin == 1, kKeep, 0.0f);
      r.Play("n3d", e);
      r.h.Steps(12);
      rms[bin][ob] = Rms(r, 0, r.T() - 1024, 1024) + Rms(r, 1, r.T() - 1024, 1024);
      SND_CHECK(AllFinite(r.h.all));
    }
  }
  SND_CHECK_MSG(rms[0][1] < rms[0][0], "obstruction has no effect in pan mode (%g vs %g)", rms[0][1], rms[0][0]);
  const double panRatio = rms[0][1] / rms[0][0], binRatio = rms[1][1] / rms[1][0];
  SND_CHECK_MSG(std::fabs(20 * std::log10(binRatio / panRatio)) < 3.0, "obstruction ratio pan %g, binaural %g", panRatio,
                binRatio);
}

// Two weighted seats: the binaural direction follows the dominant seat; switching dominance every
// block is finite and deterministic.
SND_TEST(IndepBinaural, DominantSeatGivesTheDirection) {
  snd_config c = Cfg();
  c.listener_mode = SND_LISTENER_WEIGHTED;
  for (int dominantB = 0; dominantB < 2; ++dominantB) {
    Rig r(c);
    // Seat A at the origin facing +z (emitter on its right); seat B at (6, 0, 0) facing +z (emitter on its left).
    const snd_listener_desc a = Listener({0, 0, 0}, kFwd, kUp, dominantB != 0 ? 0.2f : 0.8f);
    const snd_listener_desc b = Listener({6, 0, 0}, kFwd, kUp, dominantB != 0 ? 0.8f : 0.2f);
    r.h.sys->SetListener(0, &a);
    r.h.sys->SetListener(1, &b);
    r.Mode(true, kKeep, 0.0f);
    r.Play("n3d", r.Emitter({3, 0, 0}));
    r.h.Steps(12);
    const std::size_t n = 6 * 256;
    const int lead = RightLead(r, r.T() - n, n, 60);
    if (dominantB == 0) {
      SND_CHECK_MSG(lead > 25, "seat A dominant: lead %d (expected right ear first)", lead);
    } else {
      SND_CHECK_MSG(lead < -25, "seat B dominant: lead %d (expected left ear first)", lead);
    }
  }
  std::vector<float> outs[2];
  for (int run = 0; run < 2; ++run) {
    Rig r(c);
    r.Mode(true, kKeep, 0.0f);
    r.Play("n3d", r.Emitter({3, 0, 0}));
    r.Play("st3d", r.Emitter({-1, 0, 2}));
    for (std::uint32_t k = 0; k < 120; ++k) {
      const snd_listener_desc a = Listener({0, 0, 0}, kFwd, kUp, (k & 1u) != 0u ? 0.9f : 0.1f);
      const snd_listener_desc b = Listener({6, 0, 0}, snd_vec3{0, 0, -1}, kUp, (k & 1u) != 0u ? 0.1f : 0.9f);
      r.h.sys->SetListener(0, &a);
      r.h.sys->SetListener(1, &b);
      r.h.Step();
    }
    SND_CHECK(AllFinite(r.h.all));
    outs[run] = r.h.all;
  }
  SND_CHECK(SameBits(outs[0], outs[1]));
}

// ---------------------------------------------------------------------------------------------------
// Voice life cycle during promotion / demotion
// ---------------------------------------------------------------------------------------------------

// Pause: a paused member's weight runs down and the next voice is promoted; resume brings it back.
// Stop with a fade, sample-accurate stop, natural end, steal (priority), devirtualise: finite output,
// cap respected, the remaining nearest voice ends up full.
SND_TEST(IndepBinaural, LifeCycleDuringPromotionAndDemotion) {
  snd_config c = Cfg();
  c.max_real_voices = 3;
  c.fade_reserve_voices = 2;
  Rig r(c);
  r.Mode(true, 1u, 0.0f);
  const snd_emitter_handle e1 = r.Emitter({0, 0, 1}), e2 = r.Emitter({1, 0, 2}), e3 = r.Emitter({-1, 0, 3});
  const snd_playback_handle p1 = r.Play("n3d", e1), p2 = r.Play("n3d", e2), p3 = r.Play("n3d", e3);
  r.h.Steps(3);
  SND_CHECK_EQ(r.W(p1), 1.0f);
  SND_CHECK_EQ(r.W(p2), 0.0f);
  // Pause p1.
  SND_CHECK_EQ(r.h.sys->Pause(p1, 0.0f), SND_OK);
  r.h.Steps(8);
  SND_CHECK_MSG(r.W(p1) == 0.0f, "paused voice keeps weight %g", double(r.W(p1)));
  SND_CHECK_MSG(r.W(p2) == 1.0f, "next voice not promoted while the nearest is paused: %g", double(r.W(p2)));
  SND_CHECK(r.I().voicesBinaural <= r.I().kernelCap);
  SND_CHECK_EQ(r.h.sys->ResumePlayback(p1, 0.0f), SND_OK);
  r.h.Steps(8);
  SND_CHECK_EQ(r.W(p1), 1.0f);
  SND_CHECK_EQ(r.W(p2), 0.0f);
  // Steal: higher priority voices push the real voices out (3 real); devirtualise when they stop.
  std::vector<snd_playback_handle> hi;
  for (std::uint32_t i = 0; i < 3; ++i) hi.push_back(r.Play("hi3d", r.Emitter(snd_vec3{0, 0, 5.0f + float(i)})));
  for (std::uint32_t b = 0; b < 10; ++b) {
    r.h.Step();
    SND_CHECK(r.I().voicesBinaural <= r.I().kernelCap);
  }
  SND_CHECK_MSG(r.W(p1) == 0.0f, "virtual voice has weight %g", double(r.W(p1)));
  float best = 0;
  for (const snd_playback_handle& h : hi) best = std::max(best, r.W(h));
  SND_CHECK_EQ(best, 1.0f);
  for (const snd_playback_handle& h : hi) r.h.sys->Stop(h, 0.0f, nullptr);
  r.h.Steps(12);
  SND_CHECK_MSG(r.W(p1) == 1.0f, "devirtualised nearest voice weight %g", double(r.W(p1)));
  // Sample-accurate stop of the member at a clock in the middle of a block; then its neighbour takes over.
  snd_when w{};
  w.kind = SND_WHEN_CLOCK_SAMPLE;
  w.value = r.T() + 512 + 100;
  r.h.sys->Stop(p1, 0.0f, &w);
  r.h.Steps(10);
  SND_CHECK_EQ(r.W(p1), 0.0f);
  SND_CHECK_EQ(r.W(p2), 1.0f);
  // Natural end of a near one-shot.
  const snd_playback_handle ps = r.Play("short", r.Emitter({0, 0, 0.5f}));
  r.h.Step();
  SND_CHECK(r.W(ps) > 0.0f);
  r.h.Steps(20);
  SND_CHECK_EQ(r.W(ps), 0.0f);
  SND_CHECK_EQ(r.W(p2), 1.0f);
  // Stop with a fade while being promoted.
  r.Move(e3, snd_vec3{0, 0, 0.2f});
  r.h.Step();
  r.h.sys->Stop(p3, 0.05f, nullptr);
  r.h.Steps(20);
  SND_CHECK_EQ(r.W(p3), 0.0f);
  SND_CHECK_EQ(r.W(p2), 1.0f);
  SND_CHECK(AllFinite(r.h.all));
  SND_CHECK(r.I().kernelPeak <= r.I().kernelCap);
  // Unknown / stale handles.
  SND_CHECK_EQ(r.W(snd_playback_handle{0}), 0.0f);
  SND_CHECK_EQ(r.W(p1), 0.0f);
  SND_CHECK_EQ(r.W(snd_playback_handle{0xFFFFFFFFFFFFull}), 0.0f);
}

// ---------------------------------------------------------------------------------------------------
// Output virtualiser (4 / 6 / 8-channel renders)
// ---------------------------------------------------------------------------------------------------

// G = 1: channels 2.. are 0; a centre signal gives L == R; the LFE goes to both ears at 0.70710678 (no
// kernel); a left-surround signal leads on the left; G = 0 is bit-identical to capacity 0; the mode ramp
// has no step; LOD does not bypass it.
SND_TEST(IndepBinaural, VirtualiserFoldsTheBed) {
  for (std::uint32_t ch : {4u, 6u, 8u}) {
    const std::vector<std::uint8_t>& bank = BinBankBytes(ch);
    auto run = [&](std::uint32_t cap, const char* ev, bool bin, std::uint32_t lod) {
      Rig r(Cfg(cap, ch), bank);
      if (lod != 0u) r.h.sys->SetLodLevelForTesting(lod);
      r.Mode(bin, kKeep, 0.0f);
      r.Play(ev, snd_emitter_handle{0});
      r.h.Steps(10);
      return r.h.all;
    };
    auto at = [&](const std::vector<float>& v, std::size_t f, std::uint32_t c) { return v[f * ch + c]; };
    const std::size_t frames = 10 * 256;
    for (std::uint32_t k = 0; k < ch; ++k) {
      const std::string ev = "solo" + std::to_string(k);
      for (std::uint32_t lod : {0u, 3u}) {
        const std::vector<float> ref = run(0, ev.c_str(), false, lod);
        SND_CHECK_MSG(SameBits(ref, run(16, ev.c_str(), false, lod)), "%u ch, %s, LOD %u: G = 0 not bit-identical", ch,
                      ev.c_str(), lod);
        const std::vector<float> v = run(16, ev.c_str(), true, lod);
        SND_CHECK(AllFinite(v));
        double rest = 0, l = 0, rr = 0;
        for (std::size_t f = 512; f < frames; ++f) {
          for (std::uint32_t c = 2; c < ch; ++c) rest = std::max(rest, std::fabs(double(at(v, f, c))));
          l += double(at(v, f, 0)) * at(v, f, 0);
          rr += double(at(v, f, 1)) * at(v, f, 1);
        }
        SND_CHECK_MSG(rest == 0.0, "%u ch, %s, LOD %u: channels >= 2 not silent at G = 1 (%g)", ch, ev.c_str(), lod, rest);
        SND_CHECK_MSG(l + rr > 0.0, "%u ch, %s: nothing on L / R", ch, ev.c_str());
        if (ch >= 6u && k == 3u) {
          // LFE: both ears 0.70710678 * the LFE signal of the pan render, exactly.
          bool exact = true;
          for (std::size_t f = 512; f < frames && exact; ++f) {
            const float e = 0.70710678f * at(ref, f, 3);
            exact = at(v, f, 0) == e && at(v, f, 1) == e;
          }
          SND_CHECK_MSG(exact, "%u ch: LFE not folded at 0.70710678 to both ears", ch);
        }
        if (ch >= 6u && k == 2u) {
          bool same = true;
          for (std::size_t f = 512; f < frames; ++f) same = same && at(v, f, 0) == at(v, f, 1);
          SND_CHECK_MSG(same, "%u ch: centre not L == R", ch);
        }
      }
    }
    // Left surround leads on the left (index 4 in 6 / 8 ch, 2 in quad = back left).
    const std::uint32_t sl = ch == 4u ? 2u : 4u;
    {
      Rig r(Cfg(16, ch), bank);
      r.Mode(true, kKeep, 0.0f);
      r.Play(("solo" + std::to_string(sl)).c_str(), snd_emitter_handle{0});
      r.h.Steps(12);
      // RightLead reads channels 0 / 1 through Rig::At, which uses the output stride.
      const int lead = RightLead(r, r.T() - 1536, 1536, 60);
      SND_CHECK_MSG(lead < -5, "%u ch: left surround lead %d (expected left ear first)", ch, lead);
    }
    // Mode ramp (0.1 s) without a step: centre-left signal, compare steps during the fade with steady state.
    {
      Rig r(Cfg(16, ch), bank);
      r.Play("solo0", snd_emitter_handle{0});
      r.h.Steps(8);
      const std::size_t a0 = r.T() - 1024;
      r.Mode(true, kKeep, 0.1f);
      const std::size_t f0 = r.T();
      r.h.Steps(24);
      const std::size_t f1 = r.T();
      r.h.Steps(4);
      const double steady = std::max(MaxStep(r, a0, f0), MaxStep(r, r.T() - 1024, r.T()));
      SND_CHECK_MSG(MaxStep(r, f0, f1) <= steady * 1.25, "%u ch: virtualiser fade step %g, steady %g", ch,
                    MaxStep(r, f0, f1), steady);
      // Info on the virtualiser path: G reported, path, the per-voice fields are not used.
      SND_CHECK_EQ(r.I().modeWeight, 1.0f);
      SND_CHECK_EQ(r.I().path, SND_BINAURAL_PATH_VIRTUALISER);
      SND_CHECK_EQ(r.I().voicesBinaural, 0u);
    }
  }
}

// ---------------------------------------------------------------------------------------------------
// Memory: guard patterns, rates, block sizes, no allocation after create
// ---------------------------------------------------------------------------------------------------
namespace {
// Puts 64-byte guard patterns before and after every allocation and checks all live ones on demand.
class GuardAllocator final : public snd::IAllocator {
 public:
  static constexpr std::size_t kGuard = 64;
  void* Allocate(std::size_t bytes, std::size_t align, snd::MemTag tag) override {
    allocations.fetch_add(1);
    const std::size_t a = align > kGuard ? align : kGuard;
    const std::size_t pre = ((kGuard + sizeof(Head) + a - 1) / a) * a;
    std::uint8_t* raw = static_cast<std::uint8_t*>(snd::base::DefaultAllocator().Allocate(pre + bytes + kGuard, a, tag));
    if (raw == nullptr) return nullptr;
    std::uint8_t* user = raw + pre;
    std::memset(user - kGuard, 0xA5, kGuard);
    std::memset(user + bytes, 0x5A, kGuard);
    Head h{raw, bytes};
    std::memcpy(user - kGuard - sizeof(Head), &h, sizeof(Head));
    if (count < kMax) live[count++] = user;
    return user;
  }
  void Free(void* p, snd::MemTag tag) override {
    if (p == nullptr) return;
    auto* user = static_cast<std::uint8_t*>(p);
    if (!Intact(user)) ++broken;
    for (std::size_t i = 0; i < count; ++i) {
      if (live[i] == user) {
        live[i] = live[--count];
        break;
      }
    }
    Head h{};
    std::memcpy(&h, user - kGuard - sizeof(Head), sizeof(Head));
    snd::base::DefaultAllocator().Free(h.raw, tag);
  }
  std::uint32_t CheckAll() const {
    std::uint32_t bad = 0;
    for (std::size_t i = 0; i < count; ++i) bad += Intact(live[i]) ? 0u : 1u;
    return bad;
  }
  std::atomic<std::uint64_t> allocations{0};
  std::uint32_t broken = 0;

 private:
  struct Head {
    std::uint8_t* raw;
    std::size_t bytes;
  };
  static bool Intact(const std::uint8_t* user) {
    Head h{};
    std::memcpy(&h, user - kGuard - sizeof(Head), sizeof(Head));
    for (std::size_t i = 0; i < kGuard; ++i) {
      if (user[-static_cast<std::ptrdiff_t>(kGuard) + static_cast<std::ptrdiff_t>(i)] != 0xA5 || user[h.bytes + i] != 0x5A) return false;
    }
    return true;
  }
  static constexpr std::size_t kMax = 8192;
  std::uint8_t* live[kMax] = {};
  std::size_t count = 0;
};
}  // namespace

// Rates 8..192 kHz, block sizes 64..1024, output 1 / 2 / 6 / 8 channels, max_real_voices = 1: every guard
// intact after every block with binaural on and churn (kernel states are sized for the rate), no
// allocation after create, the right ear leads by the Woodworth ITD at each rate.
SND_TEST(IndepBinaural, GuardsRatesBlockSizesAndNoAllocation) {
  struct C {
    std::uint32_t rate, block, outCh, real;
  };
  const C cs[] = {{8000, 64, 2, 16},    {11025, 128, 2, 16}, {16000, 256, 2, 16}, {22050, 1024, 2, 16},
                  {44100, 256, 2, 16},  {48000, 64, 2, 1},   {88200, 512, 2, 16}, {96000, 1024, 2, 16},
                  {176400, 256, 2, 16}, {192000, 1024, 2, 16}, {192000, 64, 2, 1}, {8000, 1024, 6, 16},
                  {192000, 256, 8, 16}, {48000, 256, 1, 16},  {44100, 64, 4, 1}};
  for (const C& k : cs) {
    GuardAllocator alloc;
    snd_config c = Cfg(16, k.outCh);
    c.sample_rate = k.rate;
    c.block_size = k.block;
    c.max_real_voices = k.real;
    if (k.real == 1u) c.fade_reserve_voices = 0;
    Harness h(c, {}, nullptr, 0, &alloc);
    SND_REQUIRE_EQ(h.created, SND_OK);
    const TestBank bank = BinBank(k.outCh);
    const snd_bank_handle bh = h.Load("bin", bank.Build(HashId("Bin")));
    SND_REQUIRE_EQ(h.sys->GetBankState(bh), SND_BANK_STATE_LOADED);
    const snd_listener_desc l = Listener();
    h.sys->SetListener(0, &l);
    std::vector<snd_emitter_handle> em;
    for (std::uint32_t i = 0; i < 12; ++i) {
      em.push_back(h.sys->CreateEmitter());
      const snd_vec3 p{float(i % 3u) - 1.0f, 0, 0.5f + float(i)}, f = kFwd, v{};
      h.sys->SetTransform(em[i], &p, &f, &v);
    }
    const snd_vec3 rp{3, 0, 0}, f0 = kFwd, v0{};
    h.sys->SetTransform(em[0], &rp, &f0, &v0);
    h.sys->Play(HashId("n3d"), em[0], nullptr);
    for (std::uint32_t i = 1; i < 12; ++i) h.sys->Play(HashId(i % 2u == 0u ? "st3d" : "e8"), em[i], nullptr);
    if (k.outCh > 2u) h.sys->Play(HashId("solo0"), snd_emitter_handle{0}, nullptr);
    h.sys->SetSpatialModeForTesting(true, kKeep, 0.0f);
    h.Steps(3);
    const std::uint64_t before = alloc.allocations.load();
    std::uint32_t bad = 0;
    for (std::uint32_t b = 0; b < 60; ++b) {
      if (b >= 30u) {
        const snd_vec3 p{float((b * 3u) % 7u) - 3.0f, 0, 0.5f + float((b * 5u) % 11u)}, f = kFwd, v{};
        h.sys->SetTransform(em[1u + b % 11u], &p, &f, &v);
        if ((b % 10u) == 5u) h.sys->SetSpatialModeForTesting((b % 20u) == 5u, kKeep, 0.001f * float(b));
      }
      h.Step();
      bad += alloc.CheckAll();
      if (k.outCh == 2u) SND_CHECK(h.sys->GetBinauralInfo().voicesBinaural <= h.sys->GetBinauralInfo().kernelCap);
    }
    SND_CHECK_MSG(bad == 0u, "rate %u block %u ch %u: %u broken guards", k.rate, k.block, k.outCh, bad);
    SND_CHECK_MSG(alloc.allocations.load() == before, "rate %u: %llu allocations after create", k.rate,
                  static_cast<unsigned long long>(alloc.allocations.load() - before));
    SND_CHECK(AllFinite(h.all));
    if (k.outCh == 2u && k.real > 1u) {
      // ITD at this rate from the first 30 blocks (mode on, emitter 0 at the right, others in front / near).
      // Measured on a separate single-voice system for a clean correlation.
      snd_config c1 = Cfg(16, 2);
      c1.sample_rate = k.rate;
      c1.block_size = k.block;
      const Ear e = Measure(c1, Listener(), snd_vec3{3, 0, 0}, true);
      const double itd = ItdFrames(3.14159265358979 / 2, k.rate);
      SND_CHECK_MSG(std::fabs(e.lead - itd) <= 1.5 + 0.03 * itd, "rate %u: lead %d, expected %.1f", k.rate, e.lead, itd);
      SND_CHECK(e.hfDb > 3.0);
    }
  }
}

// Render(interleaved, frames) with chunk sizes 1, 7, 100 and 255 gives the same stream as RenderBlock.
SND_TEST(IndepBinaural, ArbitraryChunkSizesMatchBlocks) {
  auto run = [](std::uint32_t chunk) {
    Rig r;
    r.Mode(true, 2u, 0.0f);
    std::vector<snd_emitter_handle> em;
    for (std::uint32_t i = 0; i < 5; ++i) {
      em.push_back(r.Emitter(snd_vec3{float(i) - 2.0f, 0, 1.0f + float(i)}));
      r.Play("n3d", em[i]);
    }
    std::vector<float> out;
    std::vector<float> buf(std::size_t{1024} * 2u);
    const std::size_t total = 40u * 256u;
    std::size_t done = 0;
    std::uint32_t moves = 0;
    std::size_t started = 0;  // blocks the core has rendered (Render renders whole blocks internally)
    while (done < total) {
      const std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(chunk, total - done));
      // Commands right before the call that makes the core render a new block, so every run applies
      // them to the same block (n <= 256: at most one new block per call).
      if (done + n > started * 256u) {
        if ((started % 5u) == 0u) {
          const std::uint32_t m = moves++;
          r.Move(em[m % 5u], snd_vec3{0, 0, 0.5f + float(m % 7u)});
        }
        r.h.sys->Update();
        ++started;
      }
      if (chunk == 256u) {
        r.h.sys->RenderBlock(buf.data());
      } else {
        r.h.sys->Render(buf.data(), n);
      }
      out.insert(out.end(), buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(n * 2u));
      done += n;
    }
    return out;
  };
  const std::vector<float> ref = run(256);
  for (std::uint32_t chunk : {1u, 7u, 100u, 255u}) {
    std::size_t d = 0;
    SND_CHECK_MSG(SameBits(ref, run(chunk), 0, &d), "chunk %u differs at sample %zu", chunk, d);
  }
}

// A member that ends (its real slot freed and not reused) must not keep counting against the kernel
// cap: limit 1 (cap 2); near one-shots end one after another while a far looping voice waits. After
// each end the looping voice must become a full member again.
SND_TEST(IndepBinaural, EndedMembersDoNotHoldTheCap) {
  snd_config c = Cfg();
  c.max_real_voices = 16;
  Rig r(c);
  r.Mode(true, 1u, 0.0f);
  const snd_playback_handle pb = r.Play("n3d", r.Emitter({0, 0, 3}));
  r.h.Steps(2);
  SND_REQUIRE_EQ(r.W(pb), 1.0f);
  for (std::uint32_t k = 0; k < 6; ++k) {
    const snd_playback_handle ps = r.Play("short", r.Emitter(snd_vec3{0, 0, 0.5f - 0.05f * float(k)}));
    r.h.Steps(8);
    SND_CHECK_MSG(r.W(ps) == 1.0f, "round %u: the near one-shot is not a member (%g)", k, double(r.W(ps)));
    SND_CHECK_EQ(r.W(pb), 0.0f);
    r.h.Steps(16);  // the one-shot (3000 frames) has ended
    SND_CHECK_EQ(r.W(ps), 0.0f);
    SND_CHECK_MSG(r.W(pb) == 1.0f, "round %u: the waiting voice was not promoted after the end (%g, voicesBinaural %u)", k,
                  double(r.W(pb)), r.I().voicesBinaural);
    SND_CHECK(r.I().voicesBinaural <= r.I().kernelCap);
  }
}

// ---------------------------------------------------------------------------------------------------
// Live rerouting and other ways out of eligibility (orchestrator note after the adversarial review:
// a binaural voice moved onto a bus that is not stereo leaves binaural at once, pan takes over, state
// resets on re-entry). Run under ASan + UBSan.
// ---------------------------------------------------------------------------------------------------
namespace {
// Buses: S0 (row 0, stereo, parent Mono), S1 (row 1, stereo, parent Six), Mono (row 2, 1 ch), Six
// (row 3, 6 ch), Master (row 4). Removing S0 / S1 live routes their voices to Mono / Six. Events on S0 /
// S1 plus one on S0 with a distance blend curve (1 up to 5 m, 0 from 6 m). Dev build (override layer).
std::vector<std::uint8_t> RerouteBank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("S0"), 2u, 2, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("S1"), 3u, 2, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Mono"), 4u, 1, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Six"), 4u, 6, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("noise"), 1, 48000, Noise(48000, 1, 29u, 0.3f), 0, 48000});
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<std::uint32_t>(bf::CurveTarget::Blend3D),
                            static_cast<std::uint32_t>(bf::CurveCompose::Min), {{0, 1}, {5, 1}, {6, 0}, {100, 0}}});
  const char* names[] = {"on0", "on1", "blendOut"};
  for (std::uint32_t i = 0; i < 3; ++i) {
    TEvent e = SimpleEvent(names[i], 0, i == 1u ? 1u : 0u);
    e.flags = bf::kEvent3D;
    e.tracks[0].clips[0].loopCount = 0;
    if (i == 2u) e.curves = {0u};
    b.events.push_back(e);
  }
  std::vector<std::uint8_t> bytes = b.Build(HashId("reroute"));
  bf::FileHeader h{};
  std::memcpy(&h, bytes.data(), sizeof(h));
  h.flags |= bf::kFileDevBuild;
  std::memcpy(bytes.data(), &h, sizeof(h));
  h.headerChecksum = bf::HeaderChecksum(bytes.data());
  std::memcpy(bytes.data(), &h, sizeof(h));
  return bytes;
}
snd_config RerouteCfg() {
  snd_config c = Cfg();
  c.livelink.enabled = 1;
  return c;
}
struct Reroute {
  // removeBus: "S0" / "S1"; midFade: a nearer voice takes the only place first (the voice is fading).
  // binaural: mode on (limit 1) or pan. Returns the output.
  static std::vector<float> Run(const char* ev, const char* removeBus, bool midFade, bool binaural, float* wAfter,
                                float* wBack) {
    Harness h(RerouteCfg());
    SND_CHECK_EQ(h.created, SND_OK);
    if (h.created != SND_OK) return {};
    const snd_bank_handle bh = h.Load("reroute", RerouteBank());
    SND_CHECK_EQ(h.sys->GetBankState(bh), SND_BANK_STATE_LOADED);
    h.Clear();
    const snd_listener_desc l = Listener();
    h.sys->SetListener(0, &l);
    h.sys->SetSpatialModeForTesting(binaural, 1u, 0.0f);
    auto play = [&](const char* e, snd_vec3 p) {
      const snd_emitter_handle em = h.sys->CreateEmitter();
      h.sys->SetTransform(em, &p, nullptr, nullptr);
      return h.sys->Play(HashId(e), em, nullptr);
    };
    const snd_playback_handle a = play(ev, snd_vec3{1, 0, 1});
    h.Steps(8);
    if (binaural) SND_CHECK_EQ(h.sys->BinauralWeightForTesting(a), 1.0f);
    if (midFade) {
      play(ev, snd_vec3{0, 0, 0.5f});
      h.Step();
      if (binaural) {
        const float w = h.sys->BinauralWeightForTesting(a);
        SND_CHECK(w > 0.0f && w < 1.0f);
      }
    }
    SND_CHECK_EQ(h.sys->LiveRemoveBus(HashId(removeBus), 7u), SND_OK);
    h.Steps(6);
    *wAfter = h.sys->BinauralWeightForTesting(a);
    SND_CHECK_EQ(h.sys->LiveUndoEdit(7u), SND_OK);
    h.Steps(10);
    *wBack = h.sys->BinauralWeightForTesting(a);
    return h.all;
  }
};
}  // namespace

// Steady state and mid-fade, onto a mono and a 6-channel bus: finite (no write through an unset output),
// weight 0 while there, the output while rerouted equals pan mode's from the block after the move, and
// back on the stereo bus a steady member is full again.
SND_TEST(IndepBinaural, LiveRerouteToNonStereoBusLeavesBinaural) {
  for (const char* bus : {"S0", "S1"}) {
    const char* ev = bus[1] == '0' ? "on0" : "on1";
    for (int midFade = 0; midFade < 2; ++midFade) {
      float wa = -1, wb = -1, pa = -1, pbk = -1;
      const std::vector<float> bin = Reroute::Run(ev, bus, midFade != 0, true, &wa, &wb);
      const std::vector<float> pan = Reroute::Run(ev, bus, midFade != 0, false, &pa, &pbk);
      SND_CHECK(AllFinite(bin));
      SND_CHECK_MSG(wa == 0.0f, "%s mid-fade %d: weight %g on the non-stereo bus", bus, midFade, double(wa));
      if (midFade == 0) SND_CHECK_MSG(wb == 1.0f, "%s: weight %g back on the stereo bus", bus, double(wb));
      // Blocks: 8 (+1 mid-fade) before the move, 6 while moved. Compare blocks 2..5 of the moved span.
      const std::size_t blk = 256u * 2u, first = static_cast<std::size_t>(8 + midFade + 2) * blk;
      const std::vector<float> x(bin.begin() + static_cast<std::ptrdiff_t>(first), bin.begin() + static_cast<std::ptrdiff_t>(first + 4 * blk));
      const std::vector<float> y(pan.begin() + static_cast<std::ptrdiff_t>(first), pan.begin() + static_cast<std::ptrdiff_t>(first + 4 * blk));
      SND_CHECK_MSG(SameBits(x, y), "%s mid-fade %d: rerouted voice not panned as in pan mode", bus, midFade);
      const std::vector<float> xb(bin.begin() + static_cast<std::ptrdiff_t>(4 * blk), bin.begin() + static_cast<std::ptrdiff_t>(8 * blk));
      const std::vector<float> yb(pan.begin() + static_cast<std::ptrdiff_t>(4 * blk), pan.begin() + static_cast<std::ptrdiff_t>(8 * blk));
      SND_CHECK(!SameBits(xb, yb));  // binaural before the move
    }
  }
}

// Neighbours of the reroute: blend dropping to 0 (distance curve), the distance turning NaN, both in
// steady state and mid-fade: finite, weight goes to 0, the cap holds, and the voice comes back.
SND_TEST(IndepBinaural, LeavingEligibilityWhileBinauralIsClean) {
  for (int mode = 0; mode < 2; ++mode) {  // 0 blend -> 0, 1 NaN position
    for (int midFade = 0; midFade < 2; ++midFade) {
      Harness h(RerouteCfg());
      SND_REQUIRE_EQ(h.created, SND_OK);
      SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("reroute", RerouteBank())), SND_BANK_STATE_LOADED);
      const snd_listener_desc l = Listener();
      h.sys->SetListener(0, &l);
      h.sys->SetSpatialModeForTesting(true, 1u, 0.0f);
      const snd_emitter_handle e = h.sys->CreateEmitter();
      snd_vec3 p{1, 0, 2};
      h.sys->SetTransform(e, &p, nullptr, nullptr);
      const snd_playback_handle a = h.sys->Play(HashId("blendOut"), e, nullptr);
      h.Steps(8);
      SND_CHECK_EQ(h.sys->BinauralWeightForTesting(a), 1.0f);
      if (midFade != 0) {
        const snd_emitter_handle n = h.sys->CreateEmitter();
        const snd_vec3 q{0, 0, 0.5f};
        h.sys->SetTransform(n, &q, nullptr, nullptr);
        h.sys->Play(HashId("on0"), n, nullptr);
        h.Step();
      }
      p = mode == 0 ? snd_vec3{0, 0, 8} : snd_vec3{Nan(), 0, 2};
      h.sys->SetTransform(e, &p, nullptr, nullptr);
      for (std::uint32_t b = 0; b < 8; ++b) {
        h.Step();
        SND_CHECK(h.sys->GetBinauralInfo().voicesBinaural <= h.sys->GetBinauralInfo().kernelCap);
      }
      SND_CHECK_MSG(h.sys->BinauralWeightForTesting(a) == 0.0f, "mode %d mid-fade %d: weight %g", mode, midFade,
                    double(h.sys->BinauralWeightForTesting(a)));
      if (mode == 0) SND_CHECK(AllFinite(h.all));
      p = snd_vec3{1, 0, 2};
      h.sys->SetTransform(e, &p, nullptr, nullptr);
      h.Steps(10);
      std::vector<float> tail(h.all.end() - 4 * 512, h.all.end());
      SND_CHECK(AllFinite(tail));
      if (midFade == 0) SND_CHECK_EQ(h.sys->BinauralWeightForTesting(a), 1.0f);
    }
  }
}

// Eligibility needs a point share (orchestrator note, correction of the brief's step 2): a 3D voice whose
// dominant seat has spread exactly 1 (no point share) takes no slot; a farther point voice gets it.
SND_TEST(IndepBinaural, NoPointShareTakesNoSlot) {
  for (const char* wide : {"spread1", "st3dSpread1"}) {
    Rig r;
    r.Mode(true, 1u, 0.0f);
    const snd_playback_handle pw = r.Play(wide, r.Emitter({0, 0, 1}));
    const snd_playback_handle pp = r.Play("n3d", r.Emitter({0, 0, 3}));
    r.h.Steps(8);
    SND_CHECK_MSG(r.W(pw) == 0.0f, "%s (no point share, nearer) has weight %g", wide, double(r.W(pw)));
    SND_CHECK_MSG(r.W(pp) == 1.0f, "%s: the farther point voice has weight %g", wide, double(r.W(pp)));
    SND_CHECK_EQ(r.I().voicesBinaural, 1u);
  }
}

// Fixture check: the bank bytes the Rigs share are byte-identical to a bank built the old way (BinBank(outCh) built for
// one Rig) for every channel count the cases use, so every case still runs against the bank it ran against before.
SND_TEST(IndepBinaural, CachedBankBytesEqualAFreshBuild) {
  for (std::uint32_t ch : {2u, 4u, 6u, 8u}) {
    const std::vector<std::uint8_t>& cached = BinBankBytes(ch);
    const std::vector<std::uint8_t> fresh = BinBank(ch).Build(HashId("Bin"));
    SND_CHECK(!fresh.empty());
    SND_CHECK_MSG(cached == fresh, "%u channels: cached bank (%zu bytes) differs from a fresh build (%zu bytes)", ch,
                  cached.size(), fresh.size());
    SND_CHECK(&BinBankBytes(ch) == &cached);  // built once
  }
}
