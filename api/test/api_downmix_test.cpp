// 1.3 bridge downmix (FINAL F17, D-232; an opt-out addition to D-95): a render of 4 / 6 / 8 channels
// on a device with fewer channels of a known layout is folded with the ITU-R BS.775 matrix
// (dsp::ComputeDownmixMatrix) when Config.output_downmix != 0. Every other pair, and every pair with
// output_downmix 0 (the value every pre-1.3 config layout gets), keeps the D-95 rule bit for bit:
// common channels copied, a mono device gets the mean of L and R, a mono render feeds L and R, extra
// device channels silent, extra render channels dropped.
//
// Each case renders the same scene twice: once on a device as wide as the render (the bridge copies
// the core block: the reference), once on the device under test; the second capture is compared sample
// for sample with the rule applied to the first, written out here.
//
// Determinism: the signal is in-memory PCM of a bank (no synthesis callback: a LOW_LATENCY synth is
// muted and demoted when one call exceeds its wall-clock deadline, spec 5.2, which made an earlier
// version of these tests depend on the machine's load). Every period waits for the driver's
// render-ahead (no underrun), and the two captures are aligned on the scene, not on the capture start:
// the PCM starts with a non-zero frame, so the first non-zero captured frame is the scene's frame 0.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "api_rig.hpp"
#include "config_check.hpp"
#include "snd/dsp/pan.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/platform/audio_driver.hpp"
#include "snd/platform/driver_core.hpp"
#include "test_bank.hpp"

namespace {

using apitest::Rig;
using apitest::SmallConfig;
namespace bf = snd::bank_format;

constexpr std::uint32_t kBlock = 256;
constexpr int kPeriods = 40;
constexpr std::size_t kCompareFrames = 30 * kBlock;  // compared from the scene's first frame

// PCM of `channels` channels: channel c is a sine of its own frequency starting at phase 0.3 (so frame 0 is
// not zero), or only channel `only` carries it (only >= 0); `hz` > 0: every carried channel at hz.
std::vector<float> Pcm(std::uint32_t channels, int only, double hz) {
  const std::size_t frames = 48000;
  std::vector<float> d(frames * channels, 0.0f);
  for (std::uint32_t c = 0; c < channels; ++c) {
    if (only >= 0 && static_cast<std::uint32_t>(only) != c) continue;
    const double f = hz > 0.0 ? hz : 110.0 + 97.0 * c;
    for (std::size_t i = 0; i < frames; ++i) {
      d[i * channels + c] = static_cast<float>(0.2 * std::sin(0.3 + 6.283185307179586 * f * static_cast<double>(i) / 48000.0));
    }
  }
  return d;
}

std::string Name(std::uint32_t channels, int only, double hz) {
  return "pcm" + std::to_string(channels) + "_" + std::to_string(only) + "_" + std::to_string(static_cast<int>(hz));
}

// One bank: master (channels 0 = the render layout) and a looping 2D event per scene.
struct Scene {
  std::uint32_t channels;
  int only;
  double hz;
};
std::vector<std::uint8_t> Bank(const std::vector<Scene>& scenes) {
  coretest::TestBank b;
  b.buses.push_back(coretest::TBus{snd::HashId("Master"), coretest::kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  for (const Scene& s : scenes) {
    const auto asset = static_cast<std::uint32_t>(b.assets.size());
    b.assets.push_back(coretest::TAsset{snd::HashId(Name(s.channels, s.only, s.hz).c_str()), s.channels, 48000,
                                        Pcm(s.channels, s.only, s.hz), 0, 48000});
    coretest::TEvent e;
    e.id = snd::HashId(Name(s.channels, s.only, s.hz).c_str());
    e.bus = 0;
    coretest::TTrack t;
    coretest::TClip c;
    c.target = asset;
    c.loopCount = 0;
    t.clips.push_back(c);
    e.tracks.push_back(t);
    b.events.push_back(e);
  }
  return b.Build(snd::HashId("downmix"));
}

struct Capture {
  std::vector<float> samples;  // from the scene's first frame, kCompareFrames frames
  std::uint32_t channels = 0;
  bool ok = false;
};

// The first frame with a non-zero sample (the scene's frame 0); samples.size() / channels if none.
std::size_t FirstSound(const std::vector<float>& x, std::uint32_t channels) {
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (x[i] != 0.0f) return i / channels;
  }
  return x.size() / channels;
}

// The scene (render channels, `only`, `hz`) rendered and captured on a device with `deviceChannels`.
// structSize 0 = the 1.3 size. `start` (optional): where the scene starts in a capture that cannot
// show it (all channels dropped): the frame found in a run whose scene is visible.
Capture Run(std::uint32_t renderChannels, std::uint32_t deviceChannels, std::uint32_t downmix, std::size_t structSize = 0,
            int only = -1, double hz = 0.0, std::size_t* start = nullptr) {
  Capture out;
  snd_config c = SmallConfig();
  c.max_voice_channels = 8;
  c.output_channels = renderChannels;
  c.output_downmix = downmix;
  if (structSize != 0u) c.struct_size = static_cast<std::uint32_t>(structSize);
  snd::mock::NullDeviceConfig dc;
  dc.channels = deviceChannels;
  dc.honorRequest = false;
  Rig r(c, dc);
  if (r.created != SND_OK) return out;
  if (!r.LoadBank("d.sndb", Bank({Scene{renderChannels, only, hz}}))) return out;
  r.WaitRefill();
  r.device.ClearCapture();
  if (snd_play(r.sys, snd::HashId(Name(renderChannels, only, hz).c_str()), snd_emitter_handle{0}, nullptr).value == 0u) {
    return out;
  }
  r.Step(kPeriods);
  const std::vector<float>& x = r.device.Captured();
  const std::uint32_t ch = r.device.Channels();
  std::size_t first = FirstSound(x, ch);
  if (start != nullptr) {
    if (first * ch < x.size()) {
      *start = first;
    } else {
      first = *start;
    }
  }
  if ((first + kCompareFrames) * ch > x.size() || r.refillTimeouts != 0u) return out;
  out.samples.assign(x.begin() + static_cast<std::ptrdiff_t>(first * ch),
                     x.begin() + static_cast<std::ptrdiff_t>((first + kCompareFrames) * ch));
  out.channels = ch;
  out.ok = true;
  return out;
}

// The D-95 rule as it was before 1.3 (compose.cpp MapChannels).
std::vector<float> OldRule(const Capture& in, std::uint32_t outCh) {
  const std::uint32_t inCh = in.channels;
  const std::size_t frames = in.samples.size() / inCh;
  std::vector<float> out(frames * outCh);
  for (std::size_t f = 0; f < frames; ++f) {
    const float* src = in.samples.data() + f * inCh;
    float* dst = out.data() + f * outCh;
    if (outCh == 1u && inCh >= 2u) {
      dst[0] = 0.5f * (src[0] + src[1]);
      continue;
    }
    for (std::uint32_t c = 0; c < outCh; ++c) dst[c] = c < inCh ? src[c] : (inCh == 1u && c == 1u ? src[0] : 0.0f);
  }
  return out;
}

snd::dsp::SpeakerLayout Layout(std::uint32_t ch) {
  snd::dsp::SpeakerLayout l = snd::dsp::SpeakerLayout::Stereo;
  SND_CHECK(snd::dsp::LayoutForChannels(ch, &l));
  return l;
}

// The 1.3 rule: dst[o] = sum_i src[i] * m[i][o], summed in input order.
std::vector<float> Matrix(const Capture& in, std::uint32_t outCh) {
  const std::uint32_t inCh = in.channels;
  snd::PanMatrix m{};
  snd::dsp::ComputeDownmixMatrix(Layout(inCh), Layout(outCh), &m);
  const std::size_t frames = in.samples.size() / inCh;
  std::vector<float> out(frames * outCh);
  for (std::size_t f = 0; f < frames; ++f) {
    for (std::uint32_t o = 0; o < outCh; ++o) {
      float acc = 0.0f;
      for (std::uint32_t i = 0; i < inCh; ++i) acc += in.samples[f * inCh + i] * m.gain[i][o];
      out[f * outCh + o] = acc;
    }
  }
  return out;
}

// The documented gains of every folded pair (in > out, in >= 4), written out here and not taken from dsp, so
// a change of dsp::ComputeDownmixMatrix (which both the bridge and Matrix() above use) cannot pass unseen.
// Source: pan.hpp, "Downmix / upmix matrix between layouts (ITU-R BS.775 style)"; h = 1 / sqrt(2).
// Channel order (pan.hpp): quad L R BL BR; 5.1 L R C LFE SL SR; 7.1 L R C LFE BL BR SL SR. LFE: passed through
// when the target has one (7.1 -> 5.1), otherwise dropped.
//   5.1 -> 2.0: L' = L + h C + h SL, R' = R + h C + h SR.
//   quad -> 2.0: L' = L + h BL, R' = R + h BR.
//   any -> mono: h L + h R + C; surrounds 0.5 each for quad and 5.1, h / 2 each for the 7.1 sides and rears.
//   7.1 -> 5.1: L R C LFE as they are, SL' = h (SL + BL), SR' = h (SR + BR).
//   7.1 -> 2.0 and 7.1 -> quad go through 5.1 (pan.hpp: "7.1 goes through 5.1"):
//     7.1 -> 2.0: L' = L + h C + h h BL + h h SL, R' likewise (h h = 0.5).
//   5.1 -> quad: pan.hpp names no row; derived from the same rules: the channels the target has stay as they
//     are (L, R; the 5.1 surrounds are the quad's rear pair, the only speakers behind), C folds into L and R at
//     h as in 5.1 -> 2.0. So BL' = SL, BR' = SR.
//   7.1 -> quad = (7.1 -> 5.1) then (5.1 -> quad): BL' = h (BL + SL), BR' = h (BR + SR).
struct Gain {
  std::uint32_t in, out, i, o;
  double g;
};
constexpr double kH = 0.70710678118654752;
constexpr Gain kDocumented[] = {
    // 4 -> 1, 4 -> 2
    {4, 1, 0, 0, kH}, {4, 1, 1, 0, kH}, {4, 1, 2, 0, 0.5}, {4, 1, 3, 0, 0.5},
    {4, 2, 0, 0, 1.0}, {4, 2, 1, 1, 1.0}, {4, 2, 2, 0, kH}, {4, 2, 3, 1, kH},
    // 6 -> 1, 6 -> 2, 6 -> 4
    {6, 1, 0, 0, kH}, {6, 1, 1, 0, kH}, {6, 1, 2, 0, 1.0}, {6, 1, 4, 0, 0.5}, {6, 1, 5, 0, 0.5},
    {6, 2, 0, 0, 1.0}, {6, 2, 1, 1, 1.0}, {6, 2, 2, 0, kH}, {6, 2, 2, 1, kH}, {6, 2, 4, 0, kH}, {6, 2, 5, 1, kH},
    {6, 4, 0, 0, 1.0}, {6, 4, 1, 1, 1.0}, {6, 4, 2, 0, kH}, {6, 4, 2, 1, kH}, {6, 4, 4, 2, 1.0}, {6, 4, 5, 3, 1.0},
    // 8 -> 1, 8 -> 2, 8 -> 4, 8 -> 6
    {8, 1, 0, 0, kH}, {8, 1, 1, 0, kH}, {8, 1, 2, 0, 1.0},
    {8, 1, 4, 0, kH / 2}, {8, 1, 5, 0, kH / 2}, {8, 1, 6, 0, kH / 2}, {8, 1, 7, 0, kH / 2},
    {8, 2, 0, 0, 1.0}, {8, 2, 1, 1, 1.0}, {8, 2, 2, 0, kH}, {8, 2, 2, 1, kH},
    {8, 2, 4, 0, 0.5}, {8, 2, 6, 0, 0.5}, {8, 2, 5, 1, 0.5}, {8, 2, 7, 1, 0.5},
    {8, 4, 0, 0, 1.0}, {8, 4, 1, 1, 1.0}, {8, 4, 2, 0, kH}, {8, 4, 2, 1, kH},
    {8, 4, 4, 2, kH}, {8, 4, 6, 2, kH}, {8, 4, 5, 3, kH}, {8, 4, 7, 3, kH},
    {8, 6, 0, 0, 1.0}, {8, 6, 1, 1, 1.0}, {8, 6, 2, 2, 1.0}, {8, 6, 3, 3, 1.0}, {8, 6, 4, 4, kH}, {8, 6, 6, 4, kH}, {8, 6, 5, 5, kH},
    {8, 6, 7, 5, kH},
};

double Documented(std::uint32_t in, std::uint32_t out, std::uint32_t i, std::uint32_t o) {
  for (const Gain& g : kDocumented) {
    if (g.in == in && g.out == out && g.i == i && g.o == o) return g.g;
  }
  return 0.0;
}

double Energy(const std::vector<float>& x) {
  double e = 0;
  for (const float v : x) e += static_cast<double>(v) * v;
  return e;
}

}  // namespace

// The matrix the bridge uses, checked against the ITU-R BS.775 numbers of the brief.
SND_TEST(ApiDownmix, MatrixNumbers) {
  snd::PanMatrix m{};
  snd::dsp::ComputeDownmixMatrix(snd::dsp::SpeakerLayout::Surround51, snd::dsp::SpeakerLayout::Stereo, &m);
  SND_CHECK_NEAR(m.gain[0][0], 1.0f, 1e-6f);
  SND_CHECK_EQ(m.gain[0][1], 0.0f);
  SND_CHECK_NEAR(m.gain[2][0], 0.70710678f, 1e-6f);  // C -> L and R
  SND_CHECK_NEAR(m.gain[2][1], 0.70710678f, 1e-6f);
  SND_CHECK_EQ(m.gain[3][0], 0.0f);                   // LFE dropped
  SND_CHECK_NEAR(m.gain[4][0], 0.70710678f, 1e-6f);  // SL -> L only
  SND_CHECK_EQ(m.gain[4][1], 0.0f);
  snd::dsp::ComputeDownmixMatrix(snd::dsp::SpeakerLayout::Surround51, snd::dsp::SpeakerLayout::Mono, &m);
  SND_CHECK_NEAR(m.gain[0][0], 0.70710678f, 1e-6f);
  SND_CHECK_NEAR(m.gain[2][0], 1.0f, 1e-6f);
  SND_CHECK_NEAR(m.gain[4][0], 0.5f, 1e-6f);
  // Every entry of every folded pair against the written-out table (zeros included), 5.1 -> quad and
  // 7.1 -> quad among them.
  const std::uint32_t folds[][2] = {{4, 1}, {4, 2}, {6, 1}, {6, 2}, {6, 4}, {8, 1}, {8, 2}, {8, 4}, {8, 6}};
  for (const auto& f : folds) {
    snd::PanMatrix d{};
    snd::dsp::ComputeDownmixMatrix(Layout(f[0]), Layout(f[1]), &d);
    for (std::uint32_t i = 0; i < 8; ++i) {
      for (std::uint32_t o = 0; o < 8; ++o) {
        const double want = i < f[0] && o < f[1] ? Documented(f[0], f[1], i, o) : 0.0;
        SND_CHECK_MSG(std::fabs(static_cast<double>(d.gain[i][o]) - want) <= 1e-6, "%u -> %u: gain[%u][%u] %.9f, documented %.9f",
                      f[0], f[1], i, o, static_cast<double>(d.gain[i][o]), want);
      }
    }
  }
}

// 6 -> 2 with the default 1.3 config: a centre-only signal lands in L and R at 0.7071, a surround-left
// one in L at 0.7071 (and nothing in R).
SND_TEST(ApiDownmix, CentreAndSurroundFoldIntoStereo) {
  for (const int ch : {2, 4}) {
    const Capture wide = Run(6, 6, 1, 0, ch);
    const Capture got = Run(6, 2, 1, 0, ch);
    SND_REQUIRE(wide.ok && got.ok);
    SND_REQUIRE_EQ(wide.channels, 6u);
    SND_REQUIRE_EQ(got.channels, 2u);
    // Both compared parts span the same frames (the scene's first kCompareFrames).
    SND_REQUIRE_EQ(wide.samples.size(), kCompareFrames * 6u);
    SND_REQUIRE_EQ(got.samples.size(), kCompareFrames * 2u);
    double maxL = 0, maxR = 0, maxIn = 0;
    for (std::size_t f = 0; f < got.samples.size() / 2; ++f) {
      maxL = std::max(maxL, std::fabs(static_cast<double>(got.samples[f * 2])));
      maxR = std::max(maxR, std::fabs(static_cast<double>(got.samples[f * 2 + 1])));
      maxIn = std::max(maxIn, std::fabs(static_cast<double>(wide.samples[f * 6 + static_cast<std::size_t>(ch)])));
    }
    SND_REQUIRE(maxIn > 0.1);
    std::printf("downmix 5.1 -> 2.0, channel %d alone: L %.6f R %.6f of the input\n", ch, maxL / maxIn, maxR / maxIn);
    SND_CHECK_NEAR(maxL / maxIn, 0.70710678, 1e-5);
    if (ch == 2) {
      SND_CHECK_NEAR(maxR / maxIn, 0.70710678, 1e-5);
    } else {
      SND_CHECK_EQ(maxR, 0.0);
    }
    SND_CHECK(got.samples == Matrix(wide, 2));
  }
}

// Every (render, device) pair in {1, 2, 4, 6, 8}^2 with output_downmix 1 and 0: the matrix exactly when
// the render is wider (>= 4 channels) and output_downmix is 1, the D-95 rule bit for bit otherwise.
SND_TEST(ApiDownmix, EveryPairFollowsItsRule) {
  const std::uint32_t counts[] = {1u, 2u, 4u, 6u, 8u};
  for (const std::uint32_t in : counts) {
    const Capture ref = Run(in, in, 1);
    SND_REQUIRE(ref.ok);
    SND_REQUIRE_EQ(ref.channels, in);
    SND_REQUIRE(Energy(ref.samples) > 1.0);
    for (const std::uint32_t out : counts) {
      for (const std::uint32_t downmix : {1u, 0u}) {
        const Capture got = Run(in, out, downmix);
        SND_CHECK_MSG(got.ok, "render %u on device %u, output_downmix %u: no capture", in, out, downmix);
        if (!got.ok) continue;
        SND_REQUIRE_EQ(got.channels, out);
        const bool folded = downmix != 0u && in > out && in >= 4u;
        const std::vector<float> want = folded ? Matrix(ref, out) : OldRule(ref, out);
        SND_CHECK_MSG(got.samples == want, "render %u on device %u, output_downmix %u", in, out, downmix);
        if (folded) {
          // Against the documented table (not dsp's matrix): every sample within float rounding, and no
          // output channel louder than the documented gains allow (sum over i of |g_io| * peak of input i).
          const std::size_t frames = ref.samples.size() / in;
          std::vector<double> peakIn(in, 0.0);
          for (std::size_t f = 0; f < frames; ++f) {
            for (std::uint32_t i = 0; i < in; ++i) {
              peakIn[i] = std::max(peakIn[i], std::fabs(static_cast<double>(ref.samples[f * in + i])));
            }
          }
          for (std::uint32_t o = 0; o < out; ++o) {
            double bound = 0.0, peakOut = 0.0, worst = 0.0;
            for (std::uint32_t i = 0; i < in; ++i) bound += Documented(in, out, i, o) * peakIn[i];
            for (std::size_t f = 0; f < frames; ++f) {
              double expect = 0.0;
              for (std::uint32_t i = 0; i < in; ++i) expect += ref.samples[f * in + i] * Documented(in, out, i, o);
              const double v = got.samples[f * out + o];
              peakOut = std::max(peakOut, std::fabs(v));
              worst = std::max(worst, std::fabs(v - expect));
            }
            SND_CHECK_MSG(worst <= 1e-5, "render %u on device %u, channel %u: %.9f off the documented gains", in, out, o,
                          worst);
            SND_CHECK_MSG(peakOut <= bound + 1e-6, "render %u on device %u, channel %u: peak %.6f above the bound %.6f",
                          in, out, o, peakOut, bound);
          }
        }
      }
    }
  }
}

// A config with a pre-1.3 struct_size gets output_downmix 0: the centre-only signal of a 6-channel
// render is silence on a 2-channel device and L / R pass unchanged (D-95), as with output_downmix 0.
SND_TEST(ApiDownmix, OlderLayoutsKeepTheDrop) {
  for (const std::size_t size : {snd::compose::kConfigSizePre13, snd::compose::kConfigSize12Host}) {
    std::size_t start = 0;
    const Capture visible = Run(6, 6, 1, size, 2, 0.0, &start);  // where the scene starts
    SND_REQUIRE(visible.ok);
    const Capture centre = Run(6, 2, 1, size, 2, 0.0, &start);
    SND_REQUIRE(centre.ok);
    SND_REQUIRE_EQ(centre.channels, 2u);
    SND_CHECK_EQ(Energy(centre.samples), 0.0);
    const Capture ref = Run(6, 6, 1, size);
    const Capture got = Run(6, 2, 1, size);
    SND_REQUIRE(ref.ok && got.ok);
    SND_REQUIRE_EQ(ref.channels, 6u);
    SND_REQUIRE_EQ(got.channels, 2u);
    SND_CHECK(got.samples == OldRule(ref, 2));
    const Capture ref8 = Run(8, 8, 1, size);
    const Capture got8 = Run(8, 2, 1, size);
    SND_REQUIRE(ref8.ok && got8.ok);
    SND_REQUIRE_EQ(ref8.channels, 8u);
    SND_REQUIRE_EQ(got8.channels, 2u);
    SND_CHECK(got8.samples == OldRule(ref8, 2));
  }
  // And the 1.3 layout with output_downmix 0.
  std::size_t start = 0;
  SND_REQUIRE(Run(6, 6, 0, 0, 2, 0.0, &start).ok);
  const Capture centre = Run(6, 2, 0, 0, 2, 0.0, &start);
  SND_REQUIRE(centre.ok);
  SND_CHECK_EQ(Energy(centre.samples), 0.0);
}

// The device's channel count changes while running (6-channel render, 2 -> 1 -> 2 device channels):
// the bridge switches to the mono row and back. The periods are paced on the driver's own fill measure
// (PacedStep): the rig's measure (rendered minus consumed frames) still counts the old-format frames the
// driver drops at a switch, so a period could be pumped from a short ring; the underrun's silence and the
// common clock's catch-up (D-95) would then put a jump into the new format that is not the bridge's.
//
// What the listener must hear, derived from the driver (platform/src/driver_core.cpp): the device's first
// callback on the new channel count finds its ring in the old format, plays silence and asks the writer
// for the new format; the old format is cut hard at the first frame on the new count (no fade-out: the
// cut is never above the old part's peak). Once the writer has switched, the reader drops the old-format
// frames and fades the new format in: frame k of the ramp is scaled by (k + 1) / (fadeFrames + 1). So:
//  - exactly two silences, starting exactly at the two switch frames, each at least one period long;
//  - after each silence the ramp's envelope: |frame k| <= (k + 1) / (fadeFrames + 1) * the new part's peak;
//  - between two sounding samples no step above the sine's own largest step (at the mono gain, the larger)
//    plus one step of the ramp at that peak. A matrix switch without the driver's silence and ramp (a gain
//    jump of 0.2 * (1 - 0.7071) at the peak) or a jump of the signal's phase breaks this.
// The levels: centre 0.7071 in L and R, 1.0 in mono (pan.hpp), checked on the last 10 blocks of each part.
namespace {

// Until the writer holds a full render-ahead (the driver's queuedFrames counts only frames of the latest
// format) in `channels` (0: any): the same wait as the rig's, on the driver's measure. false: 20 s passed.
bool WaitFull(Rig& r, std::uint32_t channels) {
  snd::platform::AudioDriver* d = r.Driver();
  if (d == nullptr) return false;
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  for (;;) {
    const snd::platform::DriverStats s = d->Stats().core;
    if (s.targetFrames != 0u && s.queuedFrames >= s.targetFrames && (channels == 0u || s.channels == channels)) {
      return true;
    }
    if (std::chrono::steady_clock::now() > until) return false;
    std::this_thread::sleep_for(std::chrono::microseconds(50));
  }
}

// Rig::Step with WaitFull. The first period after a device event pumps the device's first callback on the
// new count (it asks for the new format), so it waits for any format; later ones for `channels`.
void PacedStep(Rig& r, int periods, std::uint32_t channels, bool afterEvent) {
  for (int i = 0; i < periods; ++i) {
    snd_update(r.sys);
    if (!WaitFull(r, afterEvent && i == 0 ? 0u : channels)) ++r.refillTimeouts;
    r.Settle();
    r.device.Pump(1);
  }
}

}  // namespace

SND_TEST(ApiDownmix, ChannelChangeAtRunTimeSwitchesTheMatrix) {
  snd_config c = SmallConfig();
  c.max_voice_channels = 8;
  c.output_channels = 6;
  snd::mock::NullDeviceConfig dc;
  dc.channels = 2;
  dc.honorRequest = false;
  Rig r(c, dc);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadBank("d.sndb", Bank({Scene{6u, 2, 200.0}})));  // centre: 0.7071 in L and R, 1.0 in mono
  SND_REQUIRE(snd_play(r.sys, snd::HashId(Name(6u, 2, 200.0).c_str()), snd_emitter_handle{0}, nullptr).value != 0u);
  PacedStep(r, 30, 2u, false);
  const std::size_t stereoEnd = r.device.Captured().size();
  snd_device_event e{};
  e.kind = SND_DEVICE_EVENT_CHANGED;
  e.channels = 1;
  r.device.EmitEvent(e);
  PacedStep(r, 30, 1u, true);
  const std::size_t monoEnd = r.device.Captured().size();
  e.channels = 2;
  r.device.EmitEvent(e);
  PacedStep(r, 30, 2u, true);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
  const snd::platform::DriverStats st = r.Driver()->Stats().core;
  SND_CHECK_EQ(st.underruns, 0u);  // the pacing held: every silence below is a format switch
  SND_CHECK_EQ(st.formatChanges, 2u);
  const std::vector<float>& x = r.device.Captured();
  // One sequence of what the listener hears: L of the stereo parts, the mono part as is.
  std::vector<float> heard;
  for (std::size_t i = 0; i < stereoEnd; i += 2) heard.push_back(x[i]);
  for (std::size_t i = stereoEnd; i < monoEnd; ++i) heard.push_back(x[i]);
  for (std::size_t i = monoEnd; i + 1 < x.size(); i += 2) heard.push_back(x[i]);
  const std::size_t s1 = stereoEnd / 2, s2 = s1 + (monoEnd - stereoEnd);
  double peakStereo = 0, peakMono = 0, peakBack = 0;
  for (std::size_t i = s1 - 10 * kBlock; i < s1; ++i) peakStereo = std::max(peakStereo, std::fabs(double(heard[i])));
  for (std::size_t i = s2 - 10 * kBlock; i < s2; ++i) peakMono = std::max(peakMono, std::fabs(double(heard[i])));
  for (std::size_t i = heard.size() - 10 * kBlock; i < heard.size(); ++i) {
    peakBack = std::max(peakBack, std::fabs(double(heard[i])));
  }
  SND_CHECK_NEAR(peakStereo, 0.2 * 0.70710678, 1e-3);
  SND_CHECK_NEAR(peakMono, 0.2, 1e-3);  // the mono row: C at 1.0
  SND_CHECK_NEAR(peakBack, 0.2 * 0.70710678, 1e-3);

  const double fade = static_cast<double>(snd::platform::DriverCoreDesc{}.fadeFrames);
  SND_REQUIRE(fade > 0.0);
  const double peakS = 0.2 * 0.70710678, peakM = 0.2;  // the sine's peak in each part (pan.hpp gains)
  const double ownStep = 0.2 * 2.0 * std::sin(3.141592653589793 * 200.0 / 48000.0);
  const double within = ownStep + peakM / (fade + 1.0) + 1e-6;
  const auto peakOf = [&](std::size_t i) { return i >= s1 && i < s2 ? peakM : peakS; };
  double worst = 0;
  std::vector<std::size_t> silenceStart, silenceLength;
  std::size_t rampFrom = 0;  // first frame of the ramp after the latest silence; 0 = none
  const std::size_t from = FirstSound(heard, 1);
  SND_REQUIRE(from < s1);
  for (std::size_t i = from + 1; i < heard.size(); ++i) {
    const double step = std::fabs(double(heard[i]) - double(heard[i - 1]));
    if (heard[i] == 0.0f) {
      if (heard[i - 1] != 0.0f) {  // a cut into silence
        SND_CHECK_MSG(i == s1 || i == s2, "silence at %zu: not a switch frame (%zu, %zu)", i, s1, s2);
        SND_CHECK_MSG(step <= peakOf(i - 1) + 1e-6, "cut %.6f at %zu above the old part's peak", step, i);
        silenceStart.push_back(i);
        silenceLength.push_back(0u);
      }
      if (!silenceLength.empty()) ++silenceLength.back();
      continue;
    }
    if (heard[i - 1] == 0.0f) rampFrom = i;  // the new format starts: its ramp
    if (rampFrom != 0u && i - rampFrom < static_cast<std::size_t>(fade)) {
      const double bound = static_cast<double>(i - rampFrom + 1u) / (fade + 1.0) * peakOf(i) + 1e-6;
      SND_CHECK_MSG(std::fabs(double(heard[i])) <= bound, "frame %zu of the ramp at %zu: %.6f above %.6f",
                    i - rampFrom, i, std::fabs(double(heard[i])), bound);
    }
    if (heard[i - 1] != 0.0f) {
      worst = std::max(worst, step);
      SND_CHECK_MSG(step <= within, "step %.6f at %zu between two sounding samples (bound %.6f)", step, i, within);
    }
  }
  SND_CHECK_EQ(silenceStart.size(), 2u);
  for (std::size_t k = 0; k < silenceLength.size(); ++k) {
    SND_CHECK_MSG(silenceLength[k] >= kBlock && silenceLength[k] <= 16u * kBlock, "silence %zu: %zu frames", k,
                  silenceLength[k]);
  }
  std::printf("channel change: largest step between sounding samples %.6f (bound %.6f); silences %zu frames at "
              "%zu and %zu frames at %zu (switches %zu, %zu)\n",
              worst, within, silenceLength.empty() ? 0u : silenceLength[0], silenceStart.empty() ? 0u : silenceStart[0],
              silenceLength.size() < 2 ? 0u : silenceLength[1], silenceStart.size() < 2 ? 0u : silenceStart[1], s1, s2);
}
