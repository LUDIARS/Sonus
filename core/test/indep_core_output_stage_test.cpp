// Independent tests of the runtime-owned output stage (device-adaptive audio WP-07 §5; D-230) as a black box,
// and of "bit-identical when off" against the committed render goldens (core/test/golden/baseline_*.sndg,
// read only, never updated from here). Written from FINAL.md, the brief (presets table, "Attack surface")
// and the comments of core/src/output_stage.hpp; not from the implementation.
//
// Expected values come from the brief's preset table (initial values):
//   COMPACT_SPEAKER: high-pass 150 Hz Q 0.707, low shelf 300 Hz -3 dB; compressor -24 dB, 3:1, knee 6 dB, +4 dB.
//   TELEVISION:      high-pass  60 Hz Q 0.707, low shelf 200 Hz -2 dB; compressor -20 dB, 2:1, knee 6 dB, +2 dB.
// Below the threshold the stage is EQ + makeup: |H| = makeup * Butterworth HP(f) * shelf (full gain well below
// its corner, 0 dB well above). Above it the static curve has slope 1 / ratio. All gains are measured as the
// ratio to a twin system with the stage off (same build, same script), so the pan law cancels.
// out = dry + a (wet - dry): with a = 0 the output is the dry signal bit for bit (header comment).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "harness.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/test/golden.hpp"

using namespace coretest;
using snd::HashId;
namespace P = snd::core::profile;

namespace {

snd_config Cfg(std::uint32_t outCh = 2, std::uint32_t rate = 48000) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_channels = outCh;
  c.sample_rate = rate;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  c.max_voice_channels = 8;
  c.memory.frame_arena_bytes = 1u << 20;
  return c;
}

double Db(double x) { return 20.0 * std::log10(std::max(x, 1e-30)); }

std::vector<float> ToneN(std::size_t frames, std::uint32_t ch, double hz, double rate, float amp) {
  const std::vector<float> m = Sine(frames, hz, rate, amp);
  std::vector<float> d(frames * ch);
  for (std::size_t f = 0; f < frames; ++f) {
    for (std::uint32_t c = 0; c < ch; ++c) d[f * ch + c] = m[f];
  }
  return d;
}

// One looping 2D event "t" on Sfx playing `data` (`ch` channels at `rate`).
TestBank ToneBank(std::uint32_t ch, std::uint32_t rate, std::vector<float> data, bool loop = true) {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 1u, 0, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  const std::size_t frames = data.size() / ch;
  b.assets.push_back(TAsset{HashId("a"), ch, rate, std::move(data), 0, loop ? frames : 0});
  TEvent e = SimpleEvent("t", 0);
  e.tracks[0].clips[0].loopCount = loop ? 0u : 1u;
  b.events.push_back(e);
  return b;
}

// A system playing the bank, with the device set to `kind` (0 = unknown: stage off) at creation.
struct Twin {
  Twin(const snd_config& c, const TestBank& b, std::uint32_t kind, std::uint32_t layout = SND_SPEAKER_LAYOUT_STEREO,
       snd::IAllocator* alloc = nullptr)
      : cfg(c), h(cfg, {}, nullptr, 0, alloc) {
    ok = h.created == SND_OK;
    if (!ok) return;
    SND_CHECK_EQ(h.sys->SetOutputDevice(P::DeviceInput{kind, 0, layout, cfg.output_channels == 0 ? 2u : cfg.output_channels}), SND_OK);
    const snd_bank_handle bank = h.Load("b", b.Build(HashId("B")));
    SND_CHECK_EQ(h.sys->GetBankState(bank), SND_BANK_STATE_LOADED);
    SND_CHECK(h.sys->Play(HashId("t"), snd_emitter_handle{0}, nullptr).value != 0u);
  }
  snd_config cfg;
  Harness h;
  bool ok = false;
};

// Settles both (seconds), clears, renders `seconds` more; returns per-channel stage / control amplitude of `hz`.
std::vector<double> GainDb(Twin& on, Twin& off, double hz, double settle = 1.0, double seconds = 0.5) {
  const double rate = on.h.sys->SampleRate();
  const std::uint32_t bf = on.h.Frames();
  const std::uint32_t settleBlocks = static_cast<std::uint32_t>(settle * rate / bf) + 1u;
  on.h.Steps(settleBlocks);
  off.h.Steps(settleBlocks);
  on.h.Clear();
  off.h.Clear();
  const std::uint32_t blocks = static_cast<std::uint32_t>(seconds * rate / bf) + 1u;
  on.h.Steps(blocks);
  off.h.Steps(blocks);
  std::vector<double> g;
  const std::size_t n = std::size_t{blocks} * bf;
  for (std::uint32_t c = 0; c < on.h.Ch(); ++c) {
    const double a = ToneAmplitude(on.h.all, on.h.Ch(), c, 0, n, hz, rate);
    const double b = ToneAmplitude(off.h.all, off.h.Ch(), c, 0, n, hz, rate);
    g.push_back(b > 1e-9 ? Db(a / b) : 0.0);
  }
  return g;
}

double HpDb(double f, double fc) { return Db(1.0 / std::sqrt(1.0 + std::pow(fc / f, 4.0))); }

struct Preset {
  std::uint32_t kind, layout;
  double hpHz, shelfHz, shelfDb, makeupDb, thresholdDb, ratio;
};
const Preset kCompact{SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 150, 300, -3, 0, -24, 3};
const Preset kTv{SND_DEVICE_KIND_HDMI, SND_SPEAKER_LAYOUT_STEREO, 60, 200, -2, 0, -20, 2};

bool SameBits(const std::vector<float>& a, const std::vector<float>& b, std::size_t from, std::size_t* diff) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = from; i < a.size(); ++i) {
    if (std::memcmp(&a[i], &b[i], sizeof(float)) != 0) {
      *diff = i;
      return false;
    }
  }
  return true;
}

}  // namespace

// Below the threshold: measured response = makeup + high-pass + shelf at points away from the corners;
// the brief's claim "50 Hz attenuated >= 12 dB" for COMPACT_SPEAKER; TELEVISION is milder.
SND_TEST(IndepOutputStage, FrequencyResponseAtLowLevel) {
  struct Point {
    double hz, shelfPart, tol;
  };
  // shelfPart: 1 = full shelf gain (2 octaves or more below the corner), 0 = none (>= 2 octaves above).
  for (const Preset& p : {kCompact, kTv}) {
    const Point pts[] = {{40, 1, 2.0}, {50, 1, 2.0}, {1500, 0, 1.0}, {5000, 0, 0.5}, {10000, 0, 0.5}};
    double at50 = 0;
    for (const Point& pt : pts) {
      const TestBank b = ToneBank(1, 48000, Sine(48000, pt.hz, 48000.0, 0.01f));
      Twin on(Cfg(), b, p.kind), off(Cfg(), b, 0);
      SND_REQUIRE(on.ok && off.ok);
      SND_CHECK_EQ(on.h.Ch(), 2u);
      const std::vector<double> g = GainDb(on, off, pt.hz);
      const double want = p.makeupDb + HpDb(pt.hz, p.hpHz) + pt.shelfPart * p.shelfDb;
      for (std::size_t c = 0; c < g.size(); ++c) {
        SND_CHECK_MSG(std::fabs(g[c] - want) <= pt.tol, "kind %u %g Hz ch %zu: %.2f dB, want %.2f +- %.1f", p.kind, pt.hz, c,
                      g[c], want, pt.tol);
      }
      if (pt.hz == 50) at50 = g[0];
    }
    if (p.kind == kCompact.kind) {
      SND_CHECK_MSG(at50 <= -12.0, "COMPACT_SPEAKER 50 Hz: %.2f dB", at50);
    } else {
      SND_CHECK_MSG(at50 > -12.0, "TELEVISION 50 Hz: %.2f dB (milder than COMPACT)", at50);
    }
  }
}

// Static compression curve at 1 kHz: slope 1 well below the threshold, ~1 / ratio well above; never louder than
// input + makeup; TELEVISION is milder than COMPACT_SPEAKER.
SND_TEST(IndepOutputStage, StaticCompressionCurve) {
  const float amps[] = {0.005f, 0.0158f, 0.25f, 0.5f, 1.0f};
  double slopeHigh[2] = {0, 0};
  int pi = 0;
  for (const Preset& p : {kCompact, kTv}) {
    double outDb[5], inDb[5];
    for (int i = 0; i < 5; ++i) {
      const TestBank b = ToneBank(1, 48000, Sine(48000, 1000.0, 48000.0, amps[i]));
      Twin on(Cfg(), b, p.kind), off(Cfg(), b, 0);
      SND_REQUIRE(on.ok && off.ok);
      const std::vector<double> g = GainDb(on, off, 1000.0, 1.5, 0.5);
      const std::size_t n = off.h.all.size() / off.h.Ch();
      inDb[i] = Db(ToneAmplitude(off.h.all, off.h.Ch(), 0, 0, n, 1000.0, 48000.0));
      outDb[i] = inDb[i] + g[0];
      SND_CHECK_MSG(g[0] <= p.makeupDb + 0.5, "kind %u amp %g: gain %.2f dB above makeup", p.kind, double(amps[i]), g[0]);
      for (double x : on.h.all) SND_REQUIRE(std::isfinite(x));
    }
    const double low = (outDb[1] - outDb[0]) / (inDb[1] - inDb[0]);
    const double high = (outDb[4] - outDb[2]) / (inDb[4] - inDb[2]);
    snd::test::Note("kind %u: in %.1f..%.1f dB, low slope %.3f, high slope %.3f (1/ratio %.3f)", p.kind, inDb[0], inDb[4],
                    low, high, 1.0 / p.ratio);
    SND_CHECK_MSG(std::fabs(low - 1.0) <= 0.05, "low-level slope %.3f", low);
    SND_CHECK_MSG(std::fabs(high - 1.0 / p.ratio) <= 0.15, "high-level slope %.3f, 1/ratio %.3f", high, 1.0 / p.ratio);
    // Below the threshold the gain is the makeup (1 kHz: EQ ~ 0 dB).
    SND_CHECK_MSG(std::fabs((outDb[0] - inDb[0]) - p.makeupDb) <= 1.0, "low-level gain %.2f", outDb[0] - inDb[0]);
    slopeHigh[pi++] = high;
  }
  SND_CHECK(slopeHigh[0] < slopeHigh[1]);
}

// Every render channel is processed: 1 (if a mono render can be created), 2, 6 and 8 channels.
SND_TEST(IndepOutputStage, EveryChannelIsProcessed) {
  for (std::uint32_t ch : {1u, 2u, 4u, 6u, 8u}) {
    for (double hz : {50.0, 5000.0}) {
      const TestBank b = ToneBank(ch, 48000, ToneN(48000, ch, hz, 48000.0, 0.01f));
      Twin on(Cfg(ch), b, SND_DEVICE_KIND_BUILTIN_SPEAKER), off(Cfg(ch), b, 0);
      if (!on.ok || !off.ok) {
        snd::test::Note("%u-channel render not created (%d): skipped", ch, on.h.created);
        SND_CHECK(ch == 1u);
        break;
      }
      SND_CHECK_EQ(on.h.Ch(), ch);
      SND_CHECK_EQ(on.h.sys->GetOutputProfileState(nullptr), SND_ERR_INVALID_ARGUMENT);
      const std::vector<double> g = GainDb(on, off, hz);
      std::uint32_t carrying = 0;
      const std::size_t n = off.h.all.size() / off.h.Ch();
      for (std::uint32_t c = 0; c < ch; ++c) {
        if (ToneAmplitude(off.h.all, ch, c, 0, n, hz, 48000.0) < 1e-4) continue;  // channel without the tone
        ++carrying;
        if (hz == 50.0) {
          SND_CHECK_MSG(g[c] <= -12.0, "%u ch, channel %u: 50 Hz %.2f dB", ch, c, g[c]);
        } else {
          SND_CHECK_MSG(std::fabs(g[c] - kCompact.makeupDb) <= 0.5, "%u ch, channel %u: 5 kHz %.2f dB", ch, c, g[c]);
        }
      }
      SND_CHECK_MSG(carrying == ch, "%u ch: %u channels carry the tone", ch, carrying);
    }
  }
}

// 8 kHz and 192 kHz renders: still a low cut and the makeup, finite output.
SND_TEST(IndepOutputStage, ExtremeSampleRates) {
  for (std::uint32_t rate : {8000u, 192000u}) {
    for (double hz : {50.0, 1500.0}) {
      const TestBank b = ToneBank(1, rate, Sine(rate, hz, double(rate), 0.01f));
      Twin on(Cfg(2, rate), b, SND_DEVICE_KIND_BUILTIN_SPEAKER), off(Cfg(2, rate), b, 0);
      if (!on.ok) {
        snd::test::Note("rate %u not accepted (%d)", rate, on.h.created);
        SND_CHECK(false);
        break;
      }
      SND_CHECK_EQ(on.h.sys->SampleRate(), rate);
      const std::vector<double> g = GainDb(on, off, hz);
      if (hz == 50.0) {
        SND_CHECK_MSG(g[0] <= -12.0, "%u Hz render: 50 Hz %.2f dB", rate, g[0]);
      } else {
        SND_CHECK_MSG(std::fabs(g[0] - kCompact.makeupDb) <= 1.0, "%u Hz render: 1.5 kHz %.2f dB", rate, g[0]);
      }
      for (float x : on.h.all) SND_REQUIRE(std::isfinite(x));
    }
  }
}

// Attack surface: NaN / infinite input does not latch the stage (once the bad samples are gone the output is
// finite again whenever the stage-off twin is); denormal input stays finite.
SND_TEST(IndepOutputStage, NonFiniteInputDoesNotLatch) {
  const float bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                       -std::numeric_limits<float>::infinity()};
  for (float v : bad) {
    std::vector<float> d = Sine(48000, 1000.0, 48000.0, 0.1f);
    for (std::size_t i = 12000; i < 12010; ++i) d[i] = v;
    const TestBank b = ToneBank(1, 48000, d, false);
    TestBank b2 = b;
    // Afterwards a clean tone keeps playing (second event, started later).
    b2.assets.push_back(TAsset{HashId("clean"), 1, 48000, Sine(48000, 500.0, 48000.0, 0.1f), 0, 48000});
    TEvent e = SimpleEvent("clean", 1);
    e.tracks[0].clips[0].loopCount = 0;
    b2.events.push_back(e);
    Twin on(Cfg(), b2, SND_DEVICE_KIND_BUILTIN_SPEAKER), off(Cfg(), b2, 0);
    SND_REQUIRE(on.ok && off.ok);
    SND_CHECK(on.h.sys->Play(HashId("clean"), snd_emitter_handle{0}, nullptr).value != 0u);
    SND_CHECK(off.h.sys->Play(HashId("clean"), snd_emitter_handle{0}, nullptr).value != 0u);
    on.h.Clear();
    off.h.Clear();
    const std::uint32_t blocks = 3u * 48000u / on.h.Frames();
    on.h.Steps(blocks);
    off.h.Steps(blocks);
    // The last second of the control must be finite and non-silent for the check to mean anything.
    const std::size_t from = on.h.all.size() - 48000u * 2u;
    bool controlFinite = true;
    for (std::size_t i = from; i < off.h.all.size(); ++i) controlFinite = controlFinite && std::isfinite(off.h.all[i]);
    if (!controlFinite) {
      snd::test::Note("value %g: the stage-off render itself stays non-finite; nothing to compare", double(v));
      continue;
    }
    std::size_t badAt = 0;
    bool stageFinite = true;
    for (std::size_t i = from; i < on.h.all.size() && stageFinite; ++i) {
      if (!std::isfinite(on.h.all[i])) {
        stageFinite = false;
        badAt = i;
      }
    }
    SND_CHECK_MSG(stageFinite, "value %g latched in the stage (sample %zu of the last second)", double(v), badAt - from);
    double rms = 0;
    for (std::size_t i = from; i < on.h.all.size(); ++i) rms += double(on.h.all[i]) * on.h.all[i];
    SND_CHECK(rms > 0.0);
  }
  // Denormal input.
  std::vector<float> den(48000);
  for (std::size_t i = 0; i < den.size(); ++i) den[i] = (i % 2 == 0 ? 1.0f : -1.0f) * 1e-40f;
  Twin on(Cfg(), ToneBank(1, 48000, den), SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_REQUIRE(on.ok);
  on.h.Steps(400);
  for (float x : on.h.all) SND_REQUIRE(std::isfinite(x));
}

// D-230: amount 0 is the bypass bit for bit: a stage ramped in and out again gives the stage-off twin's floats
// once its amount is back at 0 (long scene, 3D + 2D voices); mode OFF and AUTO with an unknown device are
// identical from the start.
SND_TEST(IndepOutputStage, AmountZeroIsBitIdenticalToBypass) {
  TestBank b = ToneBank(1, 48000, Sine(48000, 333.0, 48000.0, 0.2f));
  b.assets.push_back(TAsset{HashId("n"), 1, 48000, std::vector<float>(48000), 0, 48000});
  std::uint32_t s = 5;
  for (float& x : b.assets.back().data) {
    s = s * 1664525u + 1013904223u;
    x = 0.3f * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  TEvent n = SimpleEvent("n3d", 1);
  n.flags = bf::kEvent3D;
  n.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(n);
  snd_config off = Cfg();
  off.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  Twin a(Cfg(), b, 0), c(off, b, 0), d(Cfg(), b, 0);
  SND_REQUIRE(a.ok && c.ok && d.ok);
  for (Twin* t : {&a, &c, &d}) {
    const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
    SND_CHECK_EQ(t->h.sys->SetListener(0, &l), SND_OK);
    const snd_emitter_handle e = t->h.sys->CreateEmitter();
    const snd_vec3 p{1.0f, 0, 2.0f}, f{0, 0, 1}, v{};
    SND_CHECK_EQ(t->h.sys->SetTransform(e, &p, &f, &v), SND_OK);
    SND_CHECK(t->h.sys->Play(HashId("n3d"), e, nullptr).value != 0u);
    t->h.Clear();
  }
  for (std::uint32_t k = 0; k < 400; ++k) {
    if (k == 10) SND_CHECK_EQ(d.h.sys->SetOutputDevice(P::DeviceInput{SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2}), SND_OK);
    if (k == 60) SND_CHECK_EQ(d.h.sys->SetOutputDevice(P::DeviceInput{SND_DEVICE_KIND_HDMI, 6, 2, 2}), SND_OK);
    if (k == 70) SND_CHECK_EQ(d.h.sys->SetOutputDevice(P::DeviceInput{SND_DEVICE_KIND_SPEAKERS, 3, 2, 2}), SND_OK);
    a.h.Step();
    c.h.Step();
    d.h.Step();
  }
  std::size_t diff = 0;
  SND_CHECK_MSG(SameBits(a.h.all, c.h.all, 0, &diff), "mode OFF vs AUTO unknown differ at %zu", diff);
  // The stage was really on in between.
  SND_CHECK(!SameBits(a.h.all, d.h.all, 0, &diff));
  // 0.25 s after the last switch (block 70) the amount is 0: identical from block 70 + 47 + 2 on.
  const std::size_t from = std::size_t{70 + 49} * a.h.Frames() * a.h.Ch();
  SND_CHECK_MSG(SameBits(a.h.all, d.h.all, from, &diff), "stage ramped out differs at sample %zu (from %zu)", diff, from);
}

// The amount ramps without a step; a preset change goes through 0 halfway (D-230 / header comment).
SND_TEST(IndepOutputStage, RampAndPresetChangeAreContinuous) {
  const TestBank b = ToneBank(1, 48000, Sine(48000, 50.0, 48000.0, 0.02f));
  Twin on(Cfg(), b, 0), off(Cfg(), b, 0);
  SND_REQUIRE(on.ok && off.ok);
  on.h.Steps(20);
  off.h.Steps(20);
  on.h.Clear();
  off.h.Clear();
  auto maxStep = [](const std::vector<float>& x, std::uint32_t ch, std::size_t from, std::size_t to) {
    float m = 0;
    for (std::size_t i = from + 1; i < to; ++i) m = std::max(m, std::fabs(x[i * ch] - x[(i - 1) * ch]));
    return m;
  };
  const std::uint32_t F = on.h.Frames();
  const std::uint32_t tBlocks = (12000u + F - 1u) / F;  // 0.25 s
  SND_CHECK_EQ(on.h.sys->SetOutputDevice(P::DeviceInput{SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2}), SND_OK);
  on.h.Steps(tBlocks + 60u);
  off.h.Steps(tBlocks + 60u);
  // Switch to TELEVISION; record the per-block distance to the dry twin.
  const std::size_t sw = on.h.TotalFrames();
  SND_CHECK_EQ(on.h.sys->SetOutputDevice(P::DeviceInput{SND_DEVICE_KIND_HDMI, 6, 2, 2}), SND_OK);
  on.h.Steps(tBlocks + 60u);
  off.h.Steps(tBlocks + 60u);
  const std::uint32_t ch = on.h.Ch();
  std::vector<double> dist;
  for (std::size_t k = 0; k < tBlocks + 60u; ++k) {
    double e = 0;
    for (std::uint32_t i = 0; i < F; ++i) {
      const std::size_t f = sw + k * F + i;
      const double dd = double(on.h.all[f * ch]) - off.h.all[f * ch];
      e += dd * dd;
    }
    dist.push_back(std::sqrt(e / F));
  }
  double mid = 1e9;
  for (std::size_t k = tBlocks / 2 - 3; k <= tBlocks / 2 + 3; ++k) mid = std::min(mid, dist[k]);
  snd::test::Note("distance to dry: start %.3g, around T/2 %.3g, end %.3g", dist[0], mid, dist.back());
  SND_CHECK(mid < 0.1 * dist[0]);
  SND_CHECK(dist.back() > 2.0 * mid);  // TELEVISION is on afterwards
  // No step anywhere: the steady 50 Hz tone moves by at most ~2 pi 50 / 48000 * amplitude per sample.
  const float steady = maxStep(off.h.all, ch, 0, off.h.TotalFrames());
  const float during = maxStep(on.h.all, ch, 0, on.h.TotalFrames());
  SND_CHECK_MSG(during <= 1.5f * steady, "max step %g, dry %g", double(during), double(steady));
}

// Principle 1: after create the stage allocates nothing (presets switching, steady, mode changes).
SND_TEST(IndepOutputStage, NoAllocationAfterCreate) {
  CountingAllocator alloc;
  const TestBank b = ToneBank(1, 48000, Sine(48000, 440.0, 48000.0, 0.3f));
  Twin t(Cfg(8), b, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, &alloc);
  SND_REQUIRE(t.ok);
  t.h.Steps(10);
  t.h.all.reserve(t.h.all.size() + 600u * t.h.out.size());
  const std::uint64_t before = alloc.allocations.load();
  const std::uint32_t kinds[] = {SND_DEVICE_KIND_HDMI, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0, SND_DEVICE_KIND_HDMI};
  for (std::uint32_t k = 0; k < 500; ++k) {
    if (k % 9u == 0u) SND_CHECK_EQ(t.h.sys->SetOutputDevice(P::DeviceInput{kinds[(k / 9u) % 4u], 0, 2, 8}), SND_OK);
    if (k == 250) SND_CHECK_EQ(t.h.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
    if (k == 300) SND_CHECK_EQ(t.h.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
    t.h.Step();
  }
  SND_CHECK_EQ(alloc.allocations.load(), before);
}

// ============================================================================================
// "Bit-identical when off" against the committed goldens (scenes copied from core_render_baseline_test.cpp, which
// says they must not change; the comparison is read-only: GoldenMode::Compare never writes the files).
// ============================================================================================

namespace {

constexpr std::uint32_t kBlocks = 32;
constexpr snd::Id kObstruction = HashId("snd.obstruction");

std::vector<float> BNoise(std::size_t frames, std::uint32_t channels, std::uint32_t seed, float amp) {
  std::vector<float> d(frames * channels);
  std::uint32_t s = seed;
  for (float& v : d) {
    s = s * 1664525u + 1013904223u;
    v = amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return d;
}

TestBank SceneBank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 2u, 0, 0, 0.0f, {}, {TBus::Send{1u, -9.0f, 0u}}});
  b.buses.push_back(TBus{HashId("Reverb"), 2u, 0, 0, -6.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("mono"), 1, 48000, BNoise(12000, 1, 17u, 0.4f), 0, 12000});
  b.assets.push_back(TAsset{HashId("stereo"), 2, 48000, BNoise(9000, 2, 91u, 0.3f), 0, 9000});
  b.assets.push_back(TAsset{HashId("tone"), 1, 48000, Sine(48000, 523.25, 48000, 0.25f), 0, 48000});
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::Spread),
                            static_cast<unsigned>(bf::CurveCompose::Max), {{0, 0.6f}, {8, 0.0f}}});
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::ReverbSend),
                            static_cast<unsigned>(bf::CurveCompose::Max), {{0, 0.1f}, {10, 0.7f}}});
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::Blend3D),
                            static_cast<unsigned>(bf::CurveCompose::Min), {{0, 0.3f}, {2, 1.0f}}});
  TEvent mono = SimpleEvent("mono3d", 0);
  mono.flags = bf::kEvent3D;
  mono.tracks[0].clips[0].loopCount = 0;
  mono.curves = {0u, 1u, 2u};
  b.events.push_back(mono);
  TEvent stereo = SimpleEvent("stereo3d", 1);
  stereo.flags = bf::kEvent3D;
  stereo.tracks[0].clips[0].loopCount = 0;
  stereo.curves = {0u, 1u};
  b.events.push_back(stereo);
  TEvent tone = SimpleEvent("tone3d", 2, 0, -3.0f);
  tone.flags = bf::kEvent3D;
  b.events.push_back(tone);
  TEvent flat = SimpleEvent("tone2d", 2, 0, -6.0f);
  flat.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(flat);
  TEvent flatStereo = SimpleEvent("stereo2d", 1, 0, -6.0f);
  flatStereo.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(flatStereo);
  b.snapshots.push_back(TSnapshot{HashId("Quiet"), {{0u, 0u, 0u, -12.0f}, {0u, 1u, 0u, 4.0f}}});
  return b;
}

void SetSeat(Harness& h, std::uint32_t index, snd_vec3 pos, snd_vec3 fwd, float weight) {
  const snd_listener_desc l{pos, fwd, {0, 1, 0}, {0, 0, 0}, weight, 1};
  SND_CHECK_EQ(h.sys->SetListener(index, &l), SND_OK);
}
void Place(Harness& h, snd_emitter_handle e, float x, float y, float z) {
  const snd_vec3 p{x, y, z}, f{0, 0, 1}, v{0, 0, 0};
  SND_CHECK_EQ(h.sys->SetTransform(e, &p, &f, &v), SND_OK);
}

// Neutral profile setups: none of them may change a single sample of the baseline scenes.
struct Variant {
  const char* name;
  std::uint32_t mode, binaural;
  bool setDevice;
  P::DeviceInput device;
  std::uint32_t manualKind;  // != 0: SelectOutputProfile(kind, 0)
};

void ApplyVariant(Harness& h, const Variant& v) {
  if (v.setDevice) SND_CHECK_EQ(h.sys->SetOutputDevice(v.device), SND_OK);
  if (v.manualKind != 0u) SND_CHECK_EQ(h.sys->SelectOutputProfile(v.manualKind, 0), SND_OK);
}

snd_config VariantConfig(const Variant& v) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.max_binaural_voices = v.binaural;
  c.output_profile_mode = v.mode;
  return c;
}

void Compare(const Harness& h, const char* golden, const char* variant) {
  const snd::test::AudioBuffer buf =
      snd::test::AudioBuffer::FromInterleaved(h.all.data(), h.Ch(), h.TotalFrames(), h.sys->SampleRate());
  snd::test::GoldenTolerance t;
  t.maxAbs = 0.0f;
  t.maxMismatches = 0;
  const snd::test::GoldenResult r =
      snd::test::CompareGolden(SND_GOLDEN_DIR, golden, buf, t, snd::test::GoldenMode::Compare);
  SND_CHECK_MSG(r.passed && !r.missing && !r.updated, "%s / %s: %s", golden, variant, r.summary.c_str());
}

const Variant kStereoVariants[] = {
    {"AUTO, unknown device, binaural 16", SND_OUTPUT_PROFILE_AUTO, 16, false, {}, 0},
    {"AUTO, external speakers", SND_OUTPUT_PROFILE_AUTO, 16, true, {SND_DEVICE_KIND_SPEAKERS, 3, 2, 2}, 0},
    {"AUTO, headphones without binaural memory", SND_OUTPUT_PROFILE_AUTO, 0, true, {SND_DEVICE_KIND_HEADPHONES, 2, 2, 2}, 0},
    {"AUTO, headset on a mono device", SND_OUTPUT_PROFILE_AUTO, 16, true, {SND_DEVICE_KIND_HEADSET, 3, 1, 1}, 0},
    {"AUTO, HDMI 5.1 on a stereo render", SND_OUTPUT_PROFILE_AUTO, 16, true, {SND_DEVICE_KIND_HDMI, 6, 4, 6}, 0},
    {"MANUAL line out", SND_OUTPUT_PROFILE_AUTO, 16, true, {SND_DEVICE_KIND_HEADPHONES, 2, 2, 2}, SND_DEVICE_KIND_LINE_OUT},
    {"OFF with headphones", SND_OUTPUT_PROFILE_OFF, 16, true, {SND_DEVICE_KIND_HEADPHONES, 2, 2, 2}, 0},
    {"OFF with a built-in speaker", SND_OUTPUT_PROFILE_OFF, 16, true, {SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2}, 0},
};

}  // namespace

SND_TEST(IndepOutputStage, GoldenStereo3dUnchangedInNeutralProfiles) {
  for (const Variant& v : kStereoVariants) {
    snd_config cfg = VariantConfig(v);
    cfg.listener_mode = SND_LISTENER_WEIGHTED;
    cfg.max_listeners = 2;
    Harness h(cfg);
    SND_REQUIRE_EQ(h.created, SND_OK);
    ApplyVariant(h, v);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("scene", SceneBank().Build(HashId("scene")))), SND_BANK_STATE_LOADED);
    SetSeat(h, 0, {0, 0, 0}, {0, 0, 1}, 0.7f);
    SetSeat(h, 1, {1.5f, 0, -1}, {1, 0, 0}, 0.3f);
    const snd_emitter_handle a = h.sys->CreateEmitter(), b = h.sys->CreateEmitter(), c = h.sys->CreateEmitter(),
                             d = h.sys->CreateEmitter();
    Place(h, a, -2, 0, 3);
    Place(h, b, 3, 1, -1);
    Place(h, c, 0.5f, 0, 6);
    Place(h, d, -4, 0, -2);
    SND_REQUIRE_EQ(h.sys->SetParamEmitter(c, kObstruction, 0.6f), SND_OK);
    SND_REQUIRE(h.sys->Play(HashId("mono3d"), a, nullptr).value != 0);
    SND_REQUIRE(h.sys->Play(HashId("stereo3d"), b, nullptr).value != 0);
    SND_REQUIRE(h.sys->Play(HashId("mono3d"), c, nullptr).value != 0);
    const snd_playback_handle stopping = h.sys->Play(HashId("stereo3d"), d, nullptr);
    SND_REQUIRE(stopping.value != 0);
    h.Clear();
    for (std::uint32_t k = 0; k < kBlocks; ++k) {
      const float s = static_cast<float>(k);
      Place(h, a, -2 + 0.2f * s, 0, 3 - 0.1f * s);
      Place(h, b, 3 - 0.25f * s, 1 - 0.05f * s, -1 + 0.15f * s);
      if (k == 9) SND_REQUIRE(h.sys->Play(HashId("tone3d"), d, nullptr).value != 0);
      if (k == 12) SND_REQUIRE_EQ(h.sys->Stop(stopping, 0.02f, nullptr), SND_OK);
      if (k == 18) SND_REQUIRE_EQ(h.sys->SetParamEmitter(c, kObstruction, 0.1f), SND_OK);
      if (k == 20) SetSeat(h, 1, {1.5f, 0, -1}, {0, 0, -1}, 0.5f);
      h.Step();
    }
    snd_output_profile_state st{};
    SND_CHECK_EQ(h.sys->GetOutputProfileState(&st), SND_OK);
    SND_CHECK_EQ(st.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_EQ(st.spatial_effective, SND_SPATIAL_MODE_PAN);
    Compare(h, "baseline_stereo3d", v.name);
  }
}

SND_TEST(IndepOutputStage, GoldenSurround6UnchangedInNeutralProfiles) {
  const Variant variants[] = {
      {"AUTO, unknown device", SND_OUTPUT_PROFILE_AUTO, 16, false, {}, 0},
      {"AUTO, HDMI 5.1 receiver", SND_OUTPUT_PROFILE_AUTO, 16, true, {SND_DEVICE_KIND_HDMI, 6, 4, 6}, 0},
      {"AUTO, 7.1 speakers", SND_OUTPUT_PROFILE_AUTO, 16, true, {SND_DEVICE_KIND_SPEAKERS, 3, 5, 8}, 0},
      {"AUTO, quad external DAC", SND_OUTPUT_PROFILE_AUTO, 0, true, {SND_DEVICE_KIND_EXTERNAL_DAC, 3, 3, 4}, 0},
      {"OFF with headphones", SND_OUTPUT_PROFILE_OFF, 16, true, {SND_DEVICE_KIND_HEADPHONES, 2, 2, 2}, 0},
  };
  for (const Variant& v : variants) {
    snd_config cfg = VariantConfig(v);
    cfg.output_channels = 6;
    Harness h(cfg);
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.Ch(), 6u);
    ApplyVariant(h, v);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("scene", SceneBank().Build(HashId("scene")))), SND_BANK_STATE_LOADED);
    SetSeat(h, 0, {0, 0, 0}, {0, 0, 1}, 1.0f);
    const float pos[5][3] = {{0, 0, 3}, {-3, 0, 0.5f}, {2.5f, 0, -2.5f}, {0, 3, 0.2f}, {-1, 0, -4}};
    snd_emitter_handle e[5];
    for (int i = 0; i < 5; ++i) {
      e[i] = h.sys->CreateEmitter();
      Place(h, e[i], pos[i][0], pos[i][1], pos[i][2]);
      SND_REQUIRE(h.sys->Play(HashId(i % 2 == 0 ? "mono3d" : "stereo3d"), e[i], nullptr).value != 0);
    }
    h.Clear();
    for (std::uint32_t k = 0; k < kBlocks; ++k) {
      const float s = 0.05f * static_cast<float>(k);
      Place(h, e[0], 3 * std::sin(s), 0, 3 * std::cos(s));
      h.Step();
    }
    snd_output_profile_state st{};
    SND_CHECK_EQ(h.sys->GetOutputProfileState(&st), SND_OK);
    if (v.setDevice && v.mode == SND_OUTPUT_PROFILE_AUTO && v.device.layout >= SND_SPEAKER_LAYOUT_QUAD) {
      SND_CHECK((st.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE) != 0u);
    }
    Compare(h, "baseline_surround6", v.name);
  }
}

SND_TEST(IndepOutputStage, GoldenSnapshotUnchangedInNeutralProfiles) {
  for (const Variant& v : kStereoVariants) {
    Harness h(VariantConfig(v));
    SND_REQUIRE_EQ(h.created, SND_OK);
    ApplyVariant(h, v);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("scene", SceneBank().Build(HashId("scene")))), SND_BANK_STATE_LOADED);
    SND_REQUIRE(h.sys->Play(HashId("tone2d"), snd_emitter_handle{0}, nullptr).value != 0);
    SND_REQUIRE(h.sys->Play(HashId("stereo2d"), snd_emitter_handle{0}, nullptr).value != 0);
    h.Clear();
    for (std::uint32_t k = 0; k < kBlocks; ++k) {
      if (k == 4) SND_REQUIRE_EQ(h.sys->ApplySnapshot(HashId("Quiet"), 0.5f, 0.05f), SND_OK);
      if (k == 20) SND_REQUIRE_EQ(h.sys->ApplySnapshot(HashId("Quiet"), 0.0f, 0.03f), SND_OK);
      h.Step();
    }
    Compare(h, "baseline_snapshot", v.name);
  }
}

// ============================================================================================
// Decisions of the WP-07 review: presets never raise the level (makeup 0 dB); a preset change ends exactly with
// the transition.
// ============================================================================================

// Decision 3: with the stage on, max|out| <= max|in| up to the low cut's own transient, for onsets after silence
// at full scale and low level, starting at a zero crossing and at a peak, low and high tones, and noise bursts.
// Bound: a step through a 2nd-order Butterworth high-pass (zeta = 1/sqrt 2) undershoots by
// exp(-pi zeta / sqrt(1 - zeta^2)) = exp(-pi) = 4.32 %; a tone starting at its peak below the cut-off is such a
// step (measured here: +3.7 % with COMPACT_SPEAKER at 60 Hz, within the about 4.3 % output_stage.hpp states).
// Asserted at 5 %; a makeup gain of even +1 dB (+12 %) fails.
SND_TEST(IndepOutputStage, PresetsNeverRaiseTheLevel) {
  struct Sig {
    const char* what;
    double hz;
    float amp;
    bool peakStart;
  };
  const Sig sigs[] = {{"1 kHz 0.99 from 0", 1000, 0.99f, false},   {"1 kHz 0.99 from peak", 1000, 0.99f, true},
                      {"60 Hz 0.1 from peak", 60, 0.1f, true},      {"60 Hz 0.99 from peak", 60, 0.99f, true},
                      {"200 Hz 0.5 from 0", 200, 0.5f, false},      {"5 kHz 0.99 from peak", 5000, 0.99f, true},
                      {"150 Hz 0.03 from peak", 150, 0.03f, true},  {"noise 0.9", 0, 0.9f, false}};
  for (const Preset& p : {kCompact, kTv}) {
    for (const Sig& sg : sigs) {
      // 0.1 s silence, 0.15 s signal, looping: an onset after quiet every 0.25 s.
      std::vector<float> d(12000, 0.0f);
      std::uint32_t s = 99;
      for (std::size_t i = 4800; i < d.size(); ++i) {
        const double t = double(i - 4800) / 48000.0;
        if (sg.hz == 0) {
          s = s * 1664525u + 1013904223u;
          d[i] = sg.amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
        } else {
          const double w = 6.283185307179586 * sg.hz * t;
          d[i] = sg.amp * static_cast<float>(sg.peakStart ? std::cos(w) : std::sin(w));
        }
      }
      const TestBank b = ToneBank(1, 48000, d);
      Twin on(Cfg(), b, p.kind), off(Cfg(), b, 0);
      SND_REQUIRE(on.ok && off.ok);
      on.h.Steps(200);
      off.h.Steps(200);
      for (std::uint32_t c = 0; c < on.h.Ch(); ++c) {
        float in = 0, out = 0;
        for (std::size_t f = 36000; f < on.h.TotalFrames(); ++f) {  // well after the stage's own ramp-in
          in = std::max(in, std::fabs(off.h.At(f, c)));
          out = std::max(out, std::fabs(on.h.At(f, c)));
        }
        SND_CHECK_MSG(out <= 1.05f * in, "kind %u, %s, ch %u: max out %g > max in %g (+%.2f %%)", p.kind, sg.what, c,
                      double(out), double(in), 100.0 * (double(out) / double(in) - 1.0));
      }
    }
  }
}

// Decision 4: a preset change (COMPACT_SPEAKER -> TELEVISION, through 0) reaches its target exactly at the end of
// the transition: from that frame on the output equals a system that has had TELEVISION all along (a low-level tone,
// below both thresholds, so only the linear EQ acts), just before it it does not; TRANSITIONING clears with it.
SND_TEST(IndepOutputStage, PresetChangeEndsExactlyWithTheTransition) {
  snd_config c = Cfg();
  c.output_profile_transition_ms = 500.0f;  // F = 24000 frames: ends 3/4 into a block of 256
  const TestBank b = ToneBank(1, 48000, Sine(48000, 50.0, 48000.0, 0.01f));
  Twin sw(c, b, SND_DEVICE_KIND_BUILTIN_SPEAKER), ref(c, b, SND_DEVICE_KIND_HDMI);
  SND_REQUIRE(sw.ok && ref.ok);
  sw.h.Steps(150);
  ref.h.Steps(150);
  sw.h.Clear();
  ref.h.Clear();
  const std::uint32_t F = sw.h.Frames();
  SND_REQUIRE_EQ(F, 256u);
  SND_CHECK_EQ(sw.h.sys->SetOutputDevice(P::DeviceInput{SND_DEVICE_KIND_HDMI, 6, 2, 2}), SND_OK);
  const std::size_t end = 24000;  // frames after the start of the switch block
  std::vector<std::uint32_t> transitioning;
  for (std::uint32_t k = 0; k < 120; ++k) {
    sw.h.Step();
    ref.h.Step();
    snd_output_profile_state st{};
    SND_CHECK_EQ(sw.h.sys->GetOutputProfileState(&st), SND_OK);
    transitioning.push_back(st.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }
  float after = 0, before = 0;
  for (std::uint32_t ch = 0; ch < sw.h.Ch(); ++ch) {
    for (std::size_t f = end; f < sw.h.TotalFrames(); ++f) after = std::max(after, std::fabs(sw.h.At(f, ch) - ref.h.At(f, ch)));
    for (std::size_t f = end - 64; f < end; ++f) before = std::max(before, std::fabs(sw.h.At(f, ch) - ref.h.At(f, ch)));
  }
  snd::test::Note("max |diff| to TELEVISION all along: %g in the last 64 frames of the transition, %g from its end", double(before),
                  double(after));
  SND_CHECK(after <= 1e-7f);
  SND_CHECK(before > 1e-7f);  // still ramping right up to the end
  // TRANSITIONING: set through the block holding the end (block 93), clear one block later at the latest.
  const std::size_t endBlock = end / F;
  for (std::size_t k = 0; k < endBlock; ++k) SND_CHECK_MSG(transitioning[k] != 0u, "TRANSITIONING clear after block %zu", k);
  SND_CHECK_MSG(transitioning[endBlock + 1] == 0u, "TRANSITIONING still set after block %zu", endBlock + 1);
}
