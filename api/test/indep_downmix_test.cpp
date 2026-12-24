// Independent tests of the output bridge downmix (contract 1.3, WP-08; FINAL.md F13, F17, §1.2, §1.6;
// CONTRACTS.md D-95 with its 1.3 note, D-232). Written from those texts and the WP-08 brief ("Attack surface
// for the independent tester") before reading the implementation or the implementer's tests.
//
// The rule under test (re-implemented in ExpectedFrame below):
//  - equal channel counts: copied;
//  - output_downmix == 1 (1.3 layout default) and render wider than the device with a render of at least 4
//    channels, both counts known layouts (1 / 2 / 4 / 6 / 8): dst[o] = sum_i src[i] * m.gain[i][o], m from
//    dsp::ComputeDownmixMatrix(render layout, device layout) (ITU-R BS.775 style, LFE dropped);
//  - otherwise D-95: a mono device gets the mean of L and R, a mono render feeds device channels 1 and 2,
//    extra device channels are silent, extra render channels are dropped.
//  - every accepted shorter snd_config layout gets output_downmix = 0 (F13), so the D-95 rule holds bit for bit.
//
// Determinism: the synth writes a value that is a pure function of the common-clock frame it renders
// (snd_render_context.clock_sample) and of the channel, and the rig captures frame i = common-clock sample i.
// So every captured sample has a known expected value whatever block the voice happened to start in: nothing
// depends on thread timing (no comparison of two separate systems). Two exceptions, both handled: a LOW_LATENCY
// callback that misses its real-time deadline is muted and demoted (every audio check runs inside
// indep::WithoutDemotion, indep_demotion.hpp), and after a channel-count CHANGED the rig waits for the ring to be
// refilled in the device's new format (BridgeRig::WaitRefillInDeviceFormat).
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#include "config_check.hpp"
#include "indep_demotion.hpp"
#include "indep_rig.hpp"
#include "snd/dsp/pan.hpp"

namespace {

constexpr std::uint32_t kBlock = 256u;
constexpr std::uint32_t kCounts[5] = {1u, 2u, 4u, 6u, 8u};

// Value of render channel c at common-clock frame n: integer arithmetic and one exact power-of-two division,
// so it is the same float on every platform. Distinct per channel, never all zero for two channels at once.
float Signal(std::uint64_t n, std::uint32_t c) {
  const std::uint64_t k = (n * 7u + static_cast<std::uint64_t>(c) * 13u + 5u) % 61u;
  const float base = static_cast<float>(static_cast<std::int32_t>(k) - 30) / 128.0f;
  // Channel-dependent scale (exact): keeps the channels apart in a sum.
  return base * (1.0f + static_cast<float>(c) * 0.125f);
}

void SND_CALL ClockSynth(void*, float* const* out, std::uint32_t channels, std::uint32_t frames,
                         const snd_render_context* ctx) {
  const std::uint64_t at = ctx != nullptr ? ctx->clock_sample : 0u;
  for (std::uint32_t c = 0; c < channels; ++c) {
    for (std::uint32_t f = 0; f < frames; ++f) out[c][f] = Signal(at + f, c);
  }
}

// A rig stepped so that the audio thread is idle (ring full) whenever the test publishes, and the capture is
// frame-aligned with the common clock.
struct BridgeRig : indep::Rig {
  BridgeRig(const snd_config& cfg, const snd::mock::NullDeviceConfig& dc) : indep::Rig(cfg, dc, false) {}
  ~BridgeRig() { indep::gDemotions.fetch_add(indep::DemotionsOf(sys)); }  // for indep::WithoutDemotion
  BridgeRig(const BridgeRig&) = delete;
  BridgeRig& operator=(const BridgeRig&) = delete;
  void Tick(std::uint32_t periods) {
    for (std::uint32_t i = 0; i < periods; ++i) {
      if (!WaitRefill()) ++refillTimeouts;
      snd_update(sys);
      device.Pump(1);
      if (!WaitRefillInDeviceFormat()) ++refillTimeouts;
    }
  }
  // After a pumped period: the ring is full again AND in the device's current channel count. After a
  // channel-count CHANGED the device plays silence without reading the ring until the audio thread has
  // answered the format request its callback posted; until then the driver's stats still describe the old,
  // full ring, so "queued >= target" alone holds with no block rendered. With a non-real-time audio thread on
  // a busy CPU (the CI runners) the 400 periods of ChannelCountChangeAtRunTimeSwitchesTheRule could then go
  // by without the audio thread running once (the same cause as the CI failure of the profile test's
  // ManualByKindIgnoresLaterDeviceChanges). The pump just made ran the device's callback on its current count.
  bool WaitRefillInDeviceFormat() {
    snd::platform::AudioDriver* d = Driver();
    if (d == nullptr) return false;
    // A bound for a named failure (refillTimeouts), never a pacing: the condition is what is waited for.
    for (std::uint32_t i = 0; i < 400000u; ++i) {  // 400000 x 50 us = 20 s, as WaitRefill
      const snd::platform::DriverStats s = d->Stats().core;
      if (s.channels == device.Channels() && s.targetFrames != 0u && s.queuedFrames >= s.targetFrames) return true;
      std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    return false;
  }
};

snd_config BridgeConfig(std::uint32_t renderChannels) {
  snd_config c = apitest::SmallConfig();
  c.output_channels = renderChannels;
  c.max_voice_channels = 8;
  return c;
}

snd::mock::NullDeviceConfig DeviceOf(std::uint32_t channels) {
  snd::mock::NullDeviceConfig dc;
  dc.channels = channels;
  dc.honorRequest = false;  // the device keeps its own channel count whatever compose asks for
  return dc;
}

snd_playback_handle PlayClockSynth(snd_system* sys, std::uint32_t channels) {
  snd_synth_desc d{};
  d.callback = &ClockSynth;
  d.channels = channels;
  d.mode = SND_SYNTH_LOW_LATENCY;
  d.volume = 1.0f;
  return snd_play_synth(sys, &d, snd_emitter_handle{0}, nullptr);
}

snd::dsp::SpeakerLayout LayoutOf(std::uint32_t channels) {
  snd::dsp::SpeakerLayout l = snd::dsp::SpeakerLayout::Stereo;
  const bool ok = snd::dsp::LayoutForChannels(channels, &l);
  SND_CHECK(ok);
  return l;
}

enum class Rule { Copy, Matrix, D95 };

Rule RuleFor(std::uint32_t in, std::uint32_t out, bool downmix) {
  if (in == out) return Rule::Copy;
  if (downmix && in > out && in >= 4u) return Rule::Matrix;  // every count used here is a known layout
  return Rule::D95;
}

// The device frame expected for render frame `src` (in channels) on an `out`-channel device.
void ExpectedFrame(const float* src, std::uint32_t in, std::uint32_t out, bool downmix, float* dst) {
  switch (RuleFor(in, out, downmix)) {
    case Rule::Copy:
      for (std::uint32_t o = 0; o < out; ++o) dst[o] = src[o];
      return;
    case Rule::Matrix: {
      snd::PanMatrix m{};
      snd::dsp::ComputeDownmixMatrix(LayoutOf(in), LayoutOf(out), &m);
      for (std::uint32_t o = 0; o < out; ++o) {
        float s = 0.0f;
        for (std::uint32_t i = 0; i < in; ++i) s += src[i] * m.gain[i][o];
        dst[o] = s;
      }
      return;
    }
    case Rule::D95:
      if (out == 1u) {  // mono device: the mean of L and R (in >= 2 here)
        dst[0] = (src[0] + src[1]) * 0.5f;
        return;
      }
      if (in == 1u) {  // mono render: device channels 1 and 2, the rest silent
        for (std::uint32_t o = 0; o < out; ++o) dst[o] = o < 2u ? src[0] : 0.0f;
        return;
      }
      for (std::uint32_t o = 0; o < out; ++o) dst[o] = o < in ? src[o] : 0.0f;  // common copied, extra silent
      return;
  }
}

struct Compare {
  std::uint64_t voiceStart = 0;    // first frame of the block the voice started in
  std::uint64_t checked = 0;       // frames compared
  std::uint64_t mismatches = 0;    // frames outside the tolerance
  std::uint64_t notBitExact = 0;   // frames not bit-identical (Matrix rule only: summation order is free)
  std::uint64_t silentBefore = 0;  // non-zero samples before the voice start (must be 0)
  std::uint64_t firstBad = ~0ull;
  float worst = 0.0f;
  bool started = false;
};

// Compares the captured frames [from, to) of `cap` (interleaved, `out` channels; frame index = common clock)
// with the rule. The voice start is the block of the first non-zero sample; nothing may be heard before it.
Compare CompareCapture(const std::vector<float>& cap, std::uint64_t capFirstFrame, std::uint32_t in, std::uint32_t out,
                       bool downmix, std::uint64_t from, std::uint64_t to, float tol) {
  Compare r;
  const std::uint64_t frames = cap.size() / out;
  std::uint64_t first = ~0ull;
  for (std::uint64_t f = 0; f < frames && first == ~0ull; ++f) {
    for (std::uint32_t o = 0; o < out; ++o) {
      if (cap[f * out + o] != 0.0f) {
        first = f + capFirstFrame;
        break;
      }
    }
  }
  if (first == ~0ull) return r;
  r.started = true;
  r.voiceStart = first / kBlock * kBlock;
  float src[8] = {};
  float exp[8] = {};
  for (std::uint64_t f = 0; f < frames; ++f) {
    const std::uint64_t clock = f + capFirstFrame;
    if (clock < r.voiceStart) {
      for (std::uint32_t o = 0; o < out; ++o) r.silentBefore += cap[f * out + o] != 0.0f ? 1u : 0u;
      continue;
    }
    if (clock < from || clock >= to) continue;
    for (std::uint32_t i = 0; i < in; ++i) src[i] = Signal(clock, i);
    ExpectedFrame(src, in, out, downmix, exp);
    bool bad = false;
    bool inexact = false;
    for (std::uint32_t o = 0; o < out; ++o) {
      const float got = cap[f * out + o];
      const float d = std::fabs(got - exp[o]);
      if (d > r.worst) r.worst = d;
      if (d > tol) bad = true;
      if (std::memcmp(&got, &exp[o], sizeof(float)) != 0) inexact = true;
    }
    ++r.checked;
    if (bad) {
      ++r.mismatches;
      if (r.firstBad == ~0ull) r.firstBad = clock;
    }
    if (inexact) ++r.notBitExact;
  }
  return r;
}

// Creates a system (render `in`, device `out`, `structSize`, `downmix` for the 1.3 size), plays the clock
// synth and checks every captured frame after the voice start against the rule.
void RunPair(std::uint32_t in, std::uint32_t out, std::uint32_t structSize, std::uint32_t downmixField,
             bool expectDownmix, const char* label) {
  indep::WithoutDemotion(label, [&] {
    snd_config cfg = BridgeConfig(in);
    cfg.output_downmix = downmixField;
    cfg.struct_size = structSize;
    BridgeRig r(cfg, DeviceOf(out));
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.device.Channels(), out);
    snd_output_device_info info{};
    info.struct_size = static_cast<std::uint32_t>(sizeof(info));
    SND_REQUIRE_EQ(snd_get_output_device_info(r.sys, &info), SND_OK);
    SND_CHECK_EQ(info.render_channels, in);
    SND_CHECK_EQ(info.channels, out);
    SND_REQUIRE(PlayClockSynth(r.sys, in).value != 0u);
    r.Tick(24);
    SND_CHECK_EQ(r.refillTimeouts, 0u);
    const bool matrix = RuleFor(in, out, expectDownmix) == Rule::Matrix;
    const Compare c = CompareCapture(r.device.Captured(), 0u, in, out, expectDownmix, 0u, ~0ull, matrix ? 2e-6f : 0.0f);
    SND_CHECK_MSG(c.started, "%s: render %u on device %u: nothing heard", label, in, out);
    SND_CHECK_MSG(c.checked >= 16u * kBlock, "%s: render %u on device %u: only %llu frames checked", label, in, out,
                  static_cast<unsigned long long>(c.checked));
    SND_CHECK_MSG(c.mismatches == 0u,
                  "%s: render %u on device %u (%s): %llu of %llu frames differ, first at frame %llu, worst %g", label,
                  in, out, matrix ? "matrix" : "D-95 / copy", static_cast<unsigned long long>(c.mismatches),
                  static_cast<unsigned long long>(c.checked), static_cast<unsigned long long>(c.firstBad),
                  static_cast<double>(c.worst));
    SND_CHECK_MSG(c.silentBefore == 0u, "%s: render %u on device %u: sound before the voice", label, in, out);
  });
}

}  // namespace

// The test signal itself: on a device with the render's channel count the bridge copies (fast path), so the
// captured frames are exactly the synth's (gain 1 for a 2D voice of the render's layout on the master). This
// pins the premise every other test uses.
SND_TEST(IndepDownmix, EqualCountsCopyTheRenderBitForBit) {
  for (const std::uint32_t n : kCounts) RunPair(n, n, static_cast<std::uint32_t>(sizeof(snd_config)), 1u, true, "1.3");
}

// Every (render, device) pair with the 1.3 layout and output_downmix = 1 (the default).
SND_TEST(IndepDownmix, EveryPairWithDownmixOn) {
  snd_config probe;
  snd_config_init(&probe);
  SND_CHECK_EQ(probe.output_downmix, 1u);  // the 1.3 default (FINAL §1.2)
  for (const std::uint32_t in : kCounts) {
    for (const std::uint32_t out : kCounts) {
      RunPair(in, out, static_cast<std::uint32_t>(sizeof(snd_config)), 1u, true, "downmix 1");
    }
  }
}

// Every pair with output_downmix = 0 on the 1.3 layout: the D-95 rule bit for bit.
SND_TEST(IndepDownmix, EveryPairWithDownmixOff) {
  for (const std::uint32_t in : kCounts) {
    for (const std::uint32_t out : kCounts) {
      RunPair(in, out, static_cast<std::uint32_t>(sizeof(snd_config)), 0u, false, "downmix 0");
    }
  }
}

// Every pair with each accepted shorter layout: output_downmix is forced to 0 (F13), whatever the caller's
// memory holds past its struct_size (here 1, the 1.3 default) -> D-95 bit for bit.
SND_TEST(IndepDownmix, EveryPairWithEachShorterLayoutKeepsD95) {
  const std::size_t sizes[] = {snd::compose::kConfigSize10, snd::compose::kConfigSize11, snd::compose::kConfigSize12,
                               snd::compose::kConfigSize12Host, snd::compose::kConfigSizePre13};
  for (const std::size_t s : sizes) {
    char label[32];
    std::snprintf(label, sizeof(label), "struct_size %u", static_cast<unsigned>(s));
    for (const std::uint32_t in : kCounts) {
      for (const std::uint32_t out : kCounts) RunPair(in, out, static_cast<std::uint32_t>(s), 1u, false, label);
    }
  }
}

// output_downmix outside {0, 1} is refused by snd_create (FINAL §1.2).
SND_TEST(IndepDownmix, DownmixAboveOneIsRefused) {
  for (const std::uint32_t v : {2u, 3u, 0x80000000u, 0xFFFFFFFFu}) {
    snd_config cfg = BridgeConfig(6);
    cfg.output_downmix = v;
    BridgeRig r(cfg, DeviceOf(2));
    SND_CHECK_EQ(r.created, SND_ERR_INVALID_ARGUMENT);
    SND_CHECK(r.sys == nullptr);
  }
}

// The matrix itself against the coefficients the dsp header documents (ITU-R BS.775 style), and an energy
// sanity bound: no coefficient above unity, LFE dropped (includeLfe false), so the bridge never adds gain
// above the ITU fold.
SND_TEST(IndepDownmix, MatrixMatchesTheDocumentedItuCoefficients) {
  using snd::dsp::SpeakerLayout;
  const float h = 0.70710678f;
  snd::PanMatrix m{};
  snd::dsp::ComputeDownmixMatrix(SpeakerLayout::Surround51, SpeakerLayout::Stereo, &m);
  // L R C LFE SL SR -> L R
  SND_CHECK_NEAR(m.gain[0][0], 1.0f, 1e-6f);
  SND_CHECK_NEAR(m.gain[0][1], 0.0f, 1e-6f);
  SND_CHECK_NEAR(m.gain[1][1], 1.0f, 1e-6f);
  SND_CHECK_NEAR(m.gain[2][0], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[2][1], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[3][0], 0.0f, 1e-6f);
  SND_CHECK_NEAR(m.gain[3][1], 0.0f, 1e-6f);
  SND_CHECK_NEAR(m.gain[4][0], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[4][1], 0.0f, 1e-6f);
  SND_CHECK_NEAR(m.gain[5][1], h, 1e-4f);
  snd::dsp::ComputeDownmixMatrix(SpeakerLayout::Surround71, SpeakerLayout::Surround51, &m);
  // L R C LFE BL BR SL SR -> L R C LFE SL SR: SL' = 0.7071 (SL + BL)
  SND_CHECK_NEAR(m.gain[4][4], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[6][4], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[5][5], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[7][5], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[3][3], 1.0f, 1e-6f);  // LFE passed through between layouts that have one
  snd::dsp::ComputeDownmixMatrix(SpeakerLayout::Quad, SpeakerLayout::Stereo, &m);
  SND_CHECK_NEAR(m.gain[2][0], h, 1e-4f);
  SND_CHECK_NEAR(m.gain[3][1], h, 1e-4f);
  for (const std::uint32_t in : kCounts) {
    for (const std::uint32_t out : kCounts) {
      if (!(in > out && in >= 4u)) continue;
      snd::dsp::ComputeDownmixMatrix(LayoutOf(in), LayoutOf(out), &m);
      for (std::uint32_t i = 0; i < in; ++i) {
        float rowEnergy = 0.0f;
        for (std::uint32_t o = 0; o < out; ++o) {
          SND_CHECK(m.gain[i][o] >= 0.0f && m.gain[i][o] <= 1.0f + 1e-6f);
          rowEnergy += m.gain[i][o] * m.gain[i][o];
        }
        // One input channel never comes out with more power than it went in.
        SND_CHECK_MSG(rowEnergy <= 1.0f + 1e-5f, "%u -> %u row %u energy %g", in, out, i,
                      static_cast<double>(rowEnergy));
        const int lfe = snd::dsp::LayoutLfeChannel(LayoutOf(in));
        if (lfe >= 0 && static_cast<std::uint32_t>(lfe) == i && snd::dsp::LayoutLfeChannel(LayoutOf(out)) < 0) {
          SND_CHECK_EQ(rowEnergy, 0.0f);  // dropped when the device has no LFE
        }
      }
    }
  }
}

// A centre-only render (5.1, channel 2) on a stereo device: 0.7071 in L and R with downmix on; silence with
// downmix off and with a pre-1.3 layout (the D-95 pin the brief names).
void SND_CALL CentreOnly(void*, float* const* out, std::uint32_t channels, std::uint32_t frames,
                         const snd_render_context*) {
  for (std::uint32_t c = 0; c < channels; ++c) {
    for (std::uint32_t f = 0; f < frames; ++f) out[c][f] = c == 2u ? 0.5f : 0.0f;
  }
}

SND_TEST(IndepDownmix, CentreOnlySignalOnAStereoDevice) {
  struct Case {
    std::uint32_t structSize;
    std::uint32_t downmix;
    float expect;
  };
  const Case cases[] = {{static_cast<std::uint32_t>(sizeof(snd_config)), 1u, 0.5f * 0.70710678f},
                        {static_cast<std::uint32_t>(sizeof(snd_config)), 0u, 0.0f},
                        {static_cast<std::uint32_t>(snd::compose::kConfigSizePre13), 1u, 0.0f},
                        {static_cast<std::uint32_t>(snd::compose::kConfigSize12Host), 1u, 0.0f}};
  for (const Case& k : cases) {
    indep::WithoutDemotion("CentreOnlySignalOnAStereoDevice", [&] {
      snd_config cfg = BridgeConfig(6);
      cfg.output_downmix = k.downmix;
      cfg.struct_size = k.structSize;
      BridgeRig r(cfg, DeviceOf(2));
      SND_REQUIRE_EQ(r.created, SND_OK);
      snd_synth_desc d{};
      d.callback = &CentreOnly;
      d.channels = 6;
      d.mode = SND_SYNTH_LOW_LATENCY;
      d.volume = 1.0f;
      SND_REQUIRE(snd_play_synth(r.sys, &d, snd_emitter_handle{0}, nullptr).value != 0u);
      r.Tick(16);
      const std::uint64_t f = r.Frames() - 10u;
      SND_CHECK_NEAR(r.Raw(f, 0), k.expect, 1e-6f);
      SND_CHECK_NEAR(r.Raw(f, 1), k.expect, 1e-6f);
      if (k.expect == 0.0f) {
        for (std::uint64_t x = 0; x < r.Frames(); ++x) {
          if (r.Raw(x, 0) != 0.0f || r.Raw(x, 1) != 0.0f) {
            SND_CHECK_MSG(false, "struct_size %u downmix %u: sound at frame %llu", k.structSize, k.downmix,
                          static_cast<unsigned long long>(x));
            break;
          }
        }
      }
    });
  }
}

// Checks a capture made around a format change, whose clock alignment the driver may break: it drops what its
// ring held in the old format, fades the next block in and catches the clock up after the silence it played
// (platform DriverCore, D-95), so the capture is a series of segments, each at its own whole-block clock shift.
// Silent frames are skipped; at the start of every heard segment the shift is found from 64 frames (directly or
// one block later, after a fade-in block); then every frame of the segment must follow the rule at that shift.
struct Segments {
  std::uint64_t verified = 0;    // frames that followed the rule
  std::uint64_t fadeSkipped = 0; // frames of fade-in blocks (not checked)
  std::uint64_t unmatched = 0;   // heard frames no shift explains
  std::uint32_t segments = 0;
};
bool FrameMatches(const std::vector<float>& cap, std::uint64_t f, std::uint64_t clock, std::uint32_t in,
                  std::uint32_t out, bool downmix, float tol) {
  float src[8] = {};
  float exp[8] = {};
  for (std::uint32_t i = 0; i < in; ++i) src[i] = Signal(clock, i);
  ExpectedFrame(src, in, out, downmix, exp);
  for (std::uint32_t o = 0; o < out; ++o) {
    if (std::fabs(cap[f * out + o] - exp[o]) > tol) return false;
  }
  return true;
}
Segments CheckSegments(const std::vector<float>& cap, std::uint64_t base, std::uint32_t in, std::uint32_t out,
                       bool downmix, float tol) {
  Segments r;
  const std::uint64_t frames = cap.size() / out;
  std::uint64_t f = 0;
  while (f < frames) {
    bool heard = false;
    for (std::uint32_t o = 0; o < out; ++o) heard = heard || cap[f * out + o] != 0.0f;
    if (!heard) {
      ++f;
      continue;
    }
    bool found = false;
    std::int64_t shift = 0;
    std::uint64_t skip = 0;
    for (const std::uint64_t sk : {std::uint64_t{0}, std::uint64_t{kBlock}}) {
      if (f + sk + 64u > frames) break;
      for (std::int64_t k = -64; k <= 1024 && !found; ++k) {
        const std::int64_t s0 = static_cast<std::int64_t>(base + f + sk) + k * static_cast<std::int64_t>(kBlock);
        if (s0 < 0) continue;
        bool all = true;
        for (std::uint64_t x = 0; x < 64u && all; ++x) {
          all = FrameMatches(cap, f + sk + x, static_cast<std::uint64_t>(s0) + x, in, out, downmix, tol);
        }
        if (all) {
          found = true;
          shift = k * static_cast<std::int64_t>(kBlock);
          skip = sk;
        }
      }
      if (found) break;
    }
    if (!found) {
      ++r.unmatched;
      ++f;
      continue;
    }
    ++r.segments;
    r.fadeSkipped += skip;
    f += skip;
    while (f < frames &&
           FrameMatches(cap, f, static_cast<std::uint64_t>(static_cast<std::int64_t>(base + f) + shift), in, out,
                        downmix, tol)) {
      ++r.verified;
      ++f;
    }
  }
  return r;
}

// The device's channel count changes at run time (CHANGED with a new count): the bridge switches from the copy
// to the matrix (6 -> 2) and back (2 -> 6). Around the change the driver drops, fades and catches up (timing-
// dependent, pre-existing platform behaviour, the same with downmix off, not checked here); every heard frame
// outside a fade-in block follows the rule of the channel count it was delivered with.
SND_TEST(IndepDownmix, ChannelCountChangeAtRunTimeSwitchesTheRule) {
  for (const std::uint32_t downmix : {1u, 0u}) {
    indep::WithoutDemotion("ChannelCountChangeAtRunTimeSwitchesTheRule", [&] {
      snd_config cfg = BridgeConfig(6);
      cfg.output_downmix = downmix;
      BridgeRig r(cfg, DeviceOf(6));
      SND_REQUIRE_EQ(r.created, SND_OK);
      SND_REQUIRE(PlayClockSynth(r.sys, 6).value != 0u);
      r.Tick(12);
      const std::uint64_t phase1Frames = r.Frames();
      const std::vector<float> phase1 = r.device.Captured();
      r.device.ClearCapture();
      snd_device_event e{};
      e.kind = SND_DEVICE_EVENT_CHANGED;
      e.channels = 2;
      r.device.EmitEvent(e);
      SND_REQUIRE_EQ(r.device.Channels(), 2u);
      // Step (not wall-clock) until 8 blocks of the new format have been verified, at most 400 periods: a slow
      // machine needs more steps around the format change, never a different rule.
      const float tol2 = downmix != 0u ? 2e-6f : 0.0f;
      // Stops early when a heard frame follows no rule: the checks below then fail with their lines instead of
      // searching ever longer captures.
      std::uint32_t steps = 0;
      Segments probe = CheckSegments(r.device.Captured(), phase1Frames, 6, 2, downmix != 0u, tol2);
      while (steps < 400u && probe.verified < 8u * kBlock && probe.unmatched == 0u) {
        r.Tick(4);
        steps += 4u;
        probe = CheckSegments(r.device.Captured(), phase1Frames, 6, 2, downmix != 0u, tol2);
      }
      SND_CHECK_MSG(steps < 400u, "downmix %u: 8 blocks of the 2-channel format not heard within 400 periods", downmix);
      const std::uint64_t phase2Frames = r.device.CapturedFrames();
      const std::vector<float> phase2 = r.device.Captured();
      r.device.ClearCapture();
      e.channels = 6;
      r.device.EmitEvent(e);
      steps = 0;
      probe = CheckSegments(r.device.Captured(), phase1Frames + phase2Frames, 6, 6, downmix != 0u, 0.0f);
      while (steps < 400u && probe.verified < 8u * kBlock && probe.unmatched == 0u) {
        r.Tick(4);
        steps += 4u;
        probe = CheckSegments(r.device.Captured(), phase1Frames + phase2Frames, 6, 6, downmix != 0u, 0.0f);
      }
      SND_CHECK_MSG(steps < 400u, "downmix %u: 8 blocks of the 6-channel format not heard within 400 periods", downmix);
      const std::vector<float> phase3 = r.device.Captured();
      SND_CHECK_EQ(r.refillTimeouts, 0u);
      const bool on = downmix != 0u;
      const Compare a = CompareCapture(phase1, 0u, 6, 6, on, 0u, ~0ull, 0.0f);
      SND_CHECK(a.started);
      SND_CHECK_EQ(a.mismatches, 0u);
      const Segments b = CheckSegments(phase2, phase1Frames, 6, 2, on, on ? 2e-6f : 0.0f);
      SND_CHECK_EQ(b.unmatched, 0u);
      SND_CHECK(b.verified >= 8u * kBlock);
      SND_CHECK(b.segments >= 1u);
      const Segments c = CheckSegments(phase3, phase1Frames + phase2Frames, 6, 6, on, 0.0f);
      SND_CHECK_EQ(c.unmatched, 0u);
      SND_CHECK(c.verified >= 8u * kBlock);
      SND_CHECK(c.segments >= 1u);
      if (std::getenv("SND_INDEP_VERBOSE") != nullptr) {
        std::printf("downmix %u: 6->2 %u segments, %llu frames verified, %llu fade frames; 2->6 %u segments\n",
                    downmix, b.segments, static_cast<unsigned long long>(b.verified),
                    static_cast<unsigned long long>(b.fadeSkipped), c.segments);
      }
    });
  }
}

// A run-time change between two device counts that are BOTH narrower than the render (F17, D-232: the bridge
// folds whenever core is wider than the device, with the matrix of the CURRENT pair): 6 -> 2 -> 1 -> 4, downmix
// on. Every heard frame of each phase must follow the matrix of its own pair. (A bridge that kept the first
// matrix it computed for the render would fold the mono and quad phases with the 6 -> 2 matrix: mutation M10 of
// the WP-08 follow-up report.)
SND_TEST(IndepDownmix, ChannelCountChangesBetweenNarrowerCountsSwitchTheMatrix) {
  indep::WithoutDemotion("ChannelCountChangesBetweenNarrowerCountsSwitchTheMatrix", [&] {
    snd_config cfg = BridgeConfig(6);
    cfg.output_downmix = 1u;
    BridgeRig r(cfg, DeviceOf(2));
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE(PlayClockSynth(r.sys, 6).value != 0u);
    // Phase 1 (device 2): every frame from the voice start on.
    r.Tick(12);
    std::uint64_t base = r.Frames();
    {
      const Compare a = CompareCapture(r.device.Captured(), 0u, 6, 2, true, 0u, ~0ull, 2e-6f);
      SND_CHECK(a.started);
      SND_CHECK_EQ(a.mismatches, 0u);
    }
    for (const std::uint32_t next : {1u, 4u}) {
      r.device.ClearCapture();
      snd_device_event e{};
      e.kind = SND_DEVICE_EVENT_CHANGED;
      e.channels = next;
      r.device.EmitEvent(e);
      SND_REQUIRE_EQ(r.device.Channels(), next);
      // Step until 8 blocks of the new pair are verified, or a heard frame follows no rule (stop at once: a
      // broken rule then fails with its lines instead of searching ever longer captures).
      std::uint32_t steps = 0;
      Segments probe = CheckSegments(r.device.Captured(), base, 6, next, true, 2e-6f);
      while (steps < 400u && probe.verified < 8u * kBlock && probe.unmatched == 0u) {
        r.Tick(4);
        steps += 4u;
        probe = CheckSegments(r.device.Captured(), base, 6, next, true, 2e-6f);
      }
      SND_CHECK_MSG(steps < 400u, "6 -> %u: 8 blocks of the new pair not heard within 400 periods", next);
      const Segments s = CheckSegments(r.device.Captured(), base, 6, next, true, 2e-6f);
      SND_CHECK_MSG(s.unmatched == 0u, "6 -> %u: %llu heard frames follow no rule of this pair", next,
                    static_cast<unsigned long long>(s.unmatched));
      SND_CHECK(s.verified >= 8u * kBlock);
      SND_CHECK(s.segments >= 1u);
      base += r.device.CapturedFrames();
    }
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  });
}
