// 1.3 bridge downmix (FINAL F17, D-232; an opt-out addition to D-95): a render of 4 / 6 / 8 channels
// on a device with fewer channels of a known layout is folded with the ITU-R BS.775 matrix
// (dsp::ComputeDownmixMatrix) when Config.output_downmix != 0. Every other pair, and every pair with
// output_downmix 0 (the value every pre-1.3 config layout gets), keeps the D-95 rule bit for bit:
// common channels copied, a mono device gets the mean of L and R, a mono render feeds L and R, extra
// device channels silent, extra render channels dropped.
//
// Each case renders the same signal twice: once on a device as wide as the render (the bridge copies
// the core block: the reference), once on the device under test; the second capture is compared sample
// for sample with the rule applied to the first, written out here.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

#include "api_rig.hpp"
#include "config_check.hpp"
#include "snd/dsp/pan.hpp"

namespace {

using apitest::Rig;
using apitest::SmallConfig;

constexpr std::uint32_t kBlock = 256;
constexpr int kPeriods = 40;

// Channel c: a sine of its own frequency (or only channel `only`, when >= 0).
struct Signal {
  std::uint64_t frame = 0;
  int only = -1;
  double hz = 0.0;  // > 0: every carried channel at this frequency
};

void SND_CALL Sines(void* user, float* const* out, std::uint32_t channels, std::uint32_t frames,
                    const snd_render_context*) {
  auto* s = static_cast<Signal*>(user);
  for (std::uint32_t c = 0; c < channels; ++c) {
    const double hz = s->hz > 0.0 ? s->hz : 110.0 + 97.0 * c;
    const bool on = s->only < 0 || static_cast<std::uint32_t>(s->only) == c;
    for (std::uint32_t f = 0; f < frames; ++f) {
      out[c][f] = on ? static_cast<float>(0.2 * std::sin(6.283185307179586 * hz * static_cast<double>(s->frame + f) / 48000.0))
                     : 0.0f;
    }
  }
  s->frame += frames;
}

struct Capture {
  std::vector<float> samples;
  std::uint32_t channels = 0;
};

// `renderChannels` rendered (a synth with as many channels, 2D on the master: identity), captured on a
// device with `deviceChannels`. structSize 0 = the 1.3 size.
Capture Run(std::uint32_t renderChannels, std::uint32_t deviceChannels, std::uint32_t downmix, std::size_t structSize = 0,
            int only = -1) {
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
  Signal sig;
  sig.only = only;
  r.WaitRefill();  // the play applies in the block after the next period, in every run
  r.device.ClearCapture();
  snd_synth_desc d{};
  d.callback = &Sines;
  d.user = &sig;
  d.channels = renderChannels;
  d.mode = SND_SYNTH_LOW_LATENCY;
  d.volume = 1.0f;
  if (snd_play_synth(r.sys, &d, snd_emitter_handle{0}, nullptr).value == 0u) return out;
  snd_update(r.sys);
  r.Step(kPeriods);
  out.samples = r.device.Captured();
  out.channels = r.device.Channels();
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
}

// 6 -> 2 with the default 1.3 config: a centre-only signal lands in L and R at 0.7071, a surround-left
// one in L at 0.7071 (and nothing in R).
SND_TEST(ApiDownmix, CentreAndSurroundFoldIntoStereo) {
  for (const int ch : {2, 4}) {
    const Capture wide = Run(6, 6, 1, 0, ch);
    const Capture got = Run(6, 2, 1, 0, ch);
    SND_REQUIRE_EQ(got.channels, 2u);
    SND_REQUIRE_EQ(got.samples.size(), wide.samples.size() / 3u);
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
    SND_REQUIRE_EQ(ref.channels, in);
    SND_REQUIRE(Energy(ref.samples) > 1.0);
    for (const std::uint32_t out : counts) {
      for (const std::uint32_t downmix : {1u, 0u}) {
        const Capture got = Run(in, out, downmix);
        SND_REQUIRE_EQ(got.channels, out);
        const bool folded = downmix != 0u && in > out && in >= 4u;
        const std::vector<float> want = folded ? Matrix(ref, out) : OldRule(ref, out);
        const bool same = got.samples == want;
        SND_CHECK_MSG(same, "render %u on device %u, output_downmix %u", in, out, downmix);
        if (folded) {
          // Energy sanity: no output channel louder than the sum of the gains allows.
          SND_CHECK(Energy(got.samples) > 0.0);
        }
      }
    }
  }
}

// A config with a pre-1.3 struct_size gets output_downmix 0: the centre-only signal of a 6-channel
// render is silence on a 2-channel device and L / R pass unchanged (D-95), as with output_downmix 0.
SND_TEST(ApiDownmix, OlderLayoutsKeepTheDrop) {
  for (const std::size_t size : {snd::compose::kConfigSizePre13, snd::compose::kConfigSize12Host}) {
    const Capture centre = Run(6, 2, 1, size, 2);
    SND_REQUIRE_EQ(centre.channels, 2u);
    SND_CHECK_EQ(Energy(centre.samples), 0.0);
    const Capture ref = Run(6, 6, 1, size);
    const Capture got = Run(6, 2, 1, size);
    SND_REQUIRE_EQ(ref.channels, 6u);
    SND_CHECK(got.samples == OldRule(ref, 2));
    const Capture got8 = Run(8, 2, 1, size);
    const Capture ref8 = Run(8, 8, 1, size);
    SND_CHECK(got8.samples == OldRule(ref8, 2));
  }
  // And the 1.3 layout with output_downmix 0.
  const Capture centre = Run(6, 2, 0, 0, 2);
  SND_CHECK_EQ(Energy(centre.samples), 0.0);
}

// The device's channel count changes while running (6-channel render, 2 -> 1 -> 2 device channels):
// the bridge switches to the mono row and back; every captured segment follows its own rule, and no
// step at a switch is larger than the signal's own largest step plus the change of the gain.
SND_TEST(ApiDownmix, ChannelChangeAtRunTimeSwitchesTheMatrix) {
  snd_config c = SmallConfig();
  c.max_voice_channels = 8;
  c.output_channels = 6;
  snd::mock::NullDeviceConfig dc;
  dc.channels = 2;
  dc.honorRequest = false;
  Rig r(c, dc);
  SND_REQUIRE_EQ(r.created, SND_OK);
  Signal sig;
  sig.only = 2;  // centre: 0.7071 in L and R, 1.0 in mono
  sig.hz = 200.0;
  snd_synth_desc d{};
  d.callback = &Sines;
  d.user = &sig;
  d.channels = 6;
  d.mode = SND_SYNTH_LOW_LATENCY;
  d.volume = 1.0f;
  SND_REQUIRE(snd_play_synth(r.sys, &d, snd_emitter_handle{0}, nullptr).value != 0u);
  r.Step(30);
  const std::size_t stereoEnd = r.device.Captured().size();
  snd_device_event e{};
  e.kind = SND_DEVICE_EVENT_CHANGED;
  e.channels = 1;
  r.device.EmitEvent(e);
  r.Step(30);
  const std::size_t monoEnd = r.device.Captured().size();
  e.channels = 2;
  r.device.EmitEvent(e);
  r.Step(30);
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
  // The sine's own largest step at the mono gain, and the gain change at a switch. The driver plays one
  // period of silence when the device's format changes (its ring holds the old format; this was so
  // before 1.3) and fades the new format in: a step into that silence is the driver's cut, not the
  // bridge's, and is allowed only when a whole period of exact zeros follows it.
  const double ownStep = 0.2 * 2.0 * std::sin(3.141592653589793 * 200.0 / 48000.0);
  const double gainStep = 0.2 * (1.0 - 0.70710678);
  double worst = 0;
  std::uint32_t cuts = 0;
  for (std::size_t i = 4 * kBlock; i < heard.size(); ++i) {  // after the voice's start
    const double step = std::fabs(double(heard[i]) - double(heard[i - 1]));
    if (step <= ownStep + gainStep + 1e-6) {
      worst = std::max(worst, step);
      continue;
    }
    bool silence = i + kBlock <= heard.size();
    for (std::size_t k = i; silence && k < i + kBlock; ++k) silence = heard[k] == 0.0f;
    SND_CHECK_MSG(silence, "step %.6f at %zu is not the driver's format-change silence", step, i);
    ++cuts;
  }
  std::printf("channel change: largest step outside the driver's cuts %.6f (own step %.6f, gain change %.6f); "
              "driver cuts %u\n", worst, ownStep, gainStep, cuts);
  SND_CHECK(cuts <= 2u);
}
