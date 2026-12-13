// Contract 1.4 stage 2 (D-249): the Patch nodes Bandpass, Highpass, PhaseMod, Ramp, Shaper,
// Delay and Comb, and the delay memory they share.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "indep_src2_util.hpp"
#include "snd/test/test.hpp"

using namespace indep2;
namespace {
constexpr double tau = 6.2831853071795864769;
constexpr double rate = 48000;

PatchNode Op(PatchOp op, std::uint8_t a = src::kPatchNoInput, std::uint8_t b = src::kPatchNoInput, float a0 = 0,
             float a1 = 0, float a2 = 0) {
  PatchNode n{op, a, b};
  n.arg[0] = a0;
  n.arg[1] = a1;
  n.arg[2] = a2;
  return n;
}
bool Valid(const std::vector<PatchNode>& graph) { return !Program(graph).empty(); }

std::vector<float> Run(const std::vector<PatchNode>& graph, unsigned frames, unsigned seed = 3) {
  auto bytes = Program(graph);
  const auto p = Patch(bytes);
  Driver d(snd::SourceKind::Patch, {});
  Driver::Voice v;
  if (bytes.empty() || !d.Start(v, &p, 1, seed)) return {};
  d.Render(v, frames, {}, 64);
  return v.out[0];
}
double Rms(const std::vector<float>& y, std::size_t from) {
  double sum = 0;
  for (std::size_t i = from; i < y.size(); ++i) sum += static_cast<double>(y[i]) * y[i];
  return std::sqrt(sum / static_cast<double>(y.size() - from));
}
}  // namespace

SND_TEST(PatchStage2, ValidationOfTheNewNodes) {
  const auto c = Op(PatchOp::Constant, 255, 255, 0.5f);
  SND_CHECK(Valid({c, Op(PatchOp::Bandpass, 0, 255, 1000, 0.1f), {PatchOp::Output, 1}}));
  SND_CHECK(Valid({c, Op(PatchOp::Bandpass, 0, 255, 1000, 64), {PatchOp::Output, 1}}));
  SND_CHECK(!Valid({c, Op(PatchOp::Bandpass, 0, 255, 1000, 0.05f), {PatchOp::Output, 1}}));  // Q below 0.1
  SND_CHECK(!Valid({c, Op(PatchOp::Bandpass, 255, 255, 1000, 1), {PatchOp::Output, 1}}));    // needs a
  SND_CHECK(Valid({c, Op(PatchOp::Highpass, 0, 255, 200), {PatchOp::Output, 1}}));
  SND_CHECK(Valid({c, Op(PatchOp::PhaseMod, 0, 255, 440, 16), {PatchOp::Output, 1}}));
  SND_CHECK(!Valid({c, Op(PatchOp::PhaseMod, 0, 255, 440, 17), {PatchOp::Output, 1}}));
  SND_CHECK(Valid({Op(PatchOp::Ramp, 255, 255, -16, 16, 60), {PatchOp::Output, 0}}));
  SND_CHECK(!Valid({Op(PatchOp::Ramp, 255, 255, 0, 1, 61), {PatchOp::Output, 0}}));
  SND_CHECK(!Valid({c, Op(PatchOp::Ramp, 0, 255, 0, 1, 1), {PatchOp::Output, 1}}));  // no inputs
  SND_CHECK(Valid({c, Op(PatchOp::Shaper, 0, 255, 64), {PatchOp::Output, 1}}));
  SND_CHECK(!Valid({c, Op(PatchOp::Shaper, 0, 255, 65), {PatchOp::Output, 1}}));
  SND_CHECK(Valid({c, Op(PatchOp::Delay, 0, 255, 1, -0.99f, 1), {PatchOp::Output, 1}}));
  SND_CHECK(!Valid({c, Op(PatchOp::Delay, 0, 255, 1, 1, 1), {PatchOp::Output, 1}}));  // feedback 1
  SND_CHECK(Valid({c, Op(PatchOp::Comb, 0, 255, 1, 0.999f, 1), {PatchOp::Output, 1}}));
  SND_CHECK(!Valid({c, Op(PatchOp::Comb, 0, 255, 0.5f, 0.5f), {PatchOp::Output, 1}}));  // below 1 Hz
  SND_CHECK(!Valid({c, Op(PatchOp::Comb, 0, 255, 100, std::numeric_limits<float>::infinity()), {PatchOp::Output, 1}}));
  // The modulation input b: the pitched nodes take it, the others do not.
  for (auto op : {PatchOp::Bandpass, PatchOp::Highpass, PatchOp::PhaseMod, PatchOp::Comb})
    SND_CHECK(Valid({c, Op(op, 0, 0, 100, op == PatchOp::Bandpass ? 1.0f : 0.0f), {PatchOp::Output, 1}}));
  for (auto op : {PatchOp::Shaper, PatchOp::Delay})
    SND_CHECK(!Valid({c, Op(op, 0, 0), {PatchOp::Output, 1}}));
  SND_CHECK(!Valid({c, Op(PatchOp::Ramp, 255, 0), {PatchOp::Output, 1}}));
  // An op past Comb (19) is not one.
  SND_CHECK(!Valid({Op(static_cast<PatchOp>(20)), {PatchOp::Output, 0}}));
}

SND_TEST(PatchStage2, RampGoesStraightThenHolds) {
  const float seconds = 100 / 48000.0f;
  const auto y = Run({Op(PatchOp::Ramp, 255, 255, -1, 3, seconds), {PatchOp::Output, 0}}, 160);
  SND_REQUIRE(y.size() == 160u);
  for (unsigned i = 0; i < 100; ++i) SND_CHECK_NEAR(y[i], std::clamp(-1.0 + 4.0 * i / 100, -1.0, 1.0), 1e-6);
  for (unsigned i = 100; i < 160; ++i) SND_CHECK_EQ(y[i], 1.0f);  // 3, limited to [-1, 1] by Output
  // Zero seconds: the end value at once.
  SND_CHECK(Run({Op(PatchOp::Ramp, 255, 255, 0.1f, 0.4f, 0), {PatchOp::Output, 0}}, 8) == std::vector<float>(8, 0.4f));
}

SND_TEST(PatchStage2, ShaperIsNormalisedTanhAndDriveZeroPasses) {
  for (float x : {-0.9f, -0.3f, 0.2f, 0.7f}) {
    const auto y = Run({Op(PatchOp::Constant, 255, 255, x), Op(PatchOp::Shaper, 0, 255, 4), {PatchOp::Output, 1}}, 4);
    SND_REQUIRE(y.size() == 4u);
    SND_CHECK_NEAR(y[0], std::tanh(4.0 * x) / std::tanh(4.0), 1e-6);
    SND_CHECK(Run({Op(PatchOp::Constant, 255, 255, x), Op(PatchOp::Shaper, 0, 255, 0), {PatchOp::Output, 1}}, 4) ==
              std::vector<float>(4, x));
  }
  // 1 maps to 1 at every drive.
  const auto one = Run({Op(PatchOp::Constant, 255, 255, 1), Op(PatchOp::Shaper, 0, 255, 32), {PatchOp::Output, 1}}, 2);
  SND_CHECK_NEAR(one[0], 1.0, 1e-6);
}

SND_TEST(PatchStage2, HighpassRemovesAStep) {
  const double hz = 300, c = -std::expm1(-tau * hz / rate);
  const auto y = Run({Op(PatchOp::Constant, 255, 255, 0.8f), Op(PatchOp::Highpass, 0, 255, 300), {PatchOp::Output, 1}}, 256);
  SND_REQUIRE(y.size() == 256u);
  for (unsigned i = 0; i < y.size(); ++i) SND_CHECK_NEAR(y[i], 0.8 * std::pow(1 - c, i + 1), 2e-6);
}

SND_TEST(PatchStage2, BandpassPassesTheCentreAndCutsFarAway) {
  auto through = [](float input, float centre, float q) {
    return Rms(Run({Op(PatchOp::Oscillator, 255, 255, input), Op(PatchOp::Bandpass, 0, 255, centre, q),
                    {PatchOp::Output, 1}},
                   48000),
               24000);
  };
  const double sine = std::sqrt(0.5);
  SND_CHECK_NEAR(through(1000, 1000, 4), sine, 0.01 * sine);  // unity at the centre
  SND_CHECK(through(8000, 1000, 4) < 0.05 * sine);
  SND_CHECK(through(125, 1000, 4) < 0.05 * sine);
  // A higher Q is narrower.
  SND_CHECK(through(1200, 1000, 16) < through(1200, 1000, 2));
  // b moves the centre by octaves: 500 Hz x 2^1 = 1000 Hz.
  const auto moved = Rms(Run({Op(PatchOp::Oscillator, 255, 255, 1000), Op(PatchOp::Constant, 255, 255, 1),
                              Op(PatchOp::Bandpass, 0, 1, 500, 4), {PatchOp::Output, 2}},
                             48000),
                         24000);
  SND_CHECK_NEAR(moved, sine, 0.01 * sine);
}

SND_TEST(PatchStage2, PhaseModMovesThePhase) {
  // Index 0: a plain sine at the frequency.
  const auto plain = Run({Op(PatchOp::Constant, 255, 255, 0.3f), Op(PatchOp::PhaseMod, 0, 255, 375, 0), {PatchOp::Output, 1}}, 256);
  SND_REQUIRE(plain.size() == 256u);
  for (unsigned i = 0; i < plain.size(); ++i) SND_CHECK_NEAR(plain[i], std::sin(tau * 375 * i / rate), 2e-6);
  // A constant 0.125 x index 2 = a quarter cycle ahead: the cosine.
  const auto moved = Run({Op(PatchOp::Constant, 255, 255, 0.125f), Op(PatchOp::PhaseMod, 0, 255, 375, 2), {PatchOp::Output, 1}}, 256);
  for (unsigned i = 0; i < moved.size(); ++i) SND_CHECK_NEAR(moved[i], std::cos(tau * 375 * i / rate), 2e-6);
  // An audio-rate modulator (FM) makes sidebands: the output is no longer the carrier alone.
  const auto fm = Run({Op(PatchOp::Oscillator, 255, 255, 375), Op(PatchOp::PhaseMod, 0, 255, 750, 1), {PatchOp::Output, 1}}, 256);
  double differ = 0;
  for (unsigned i = 0; i < fm.size(); ++i) differ = std::max(differ, std::abs(fm[i] - std::sin(tau * 750 * i / rate)));
  SND_CHECK(differ > 0.5);
}

SND_TEST(PatchStage2, DelayEchoesWithFeedback) {
  const float seconds = 10 / 48000.0f;
  const auto y = Run({Op(PatchOp::Constant, 255, 255, 0.25f), Op(PatchOp::Delay, 0, 255, seconds, 0.5f, 1),
                      {PatchOp::Output, 1}},
                     40);
  SND_REQUIRE(y.size() == 40u);
  for (unsigned i = 0; i < 40; ++i) {
    const double expected = i < 10 ? 0 : i < 20 ? 0.25 : i < 30 ? 0.375 : 0.4375;  // x (1 + 0.5 + 0.25 ...)
    SND_CHECK_NEAR(y[i], expected, 1e-6);
  }
  // Half wet: the average of the dry and the delayed signal.
  const auto half = Run({Op(PatchOp::Constant, 255, 255, 0.5f), Op(PatchOp::Delay, 0, 255, seconds, 0, 0.5f),
                         {PatchOp::Output, 1}},
                        20);
  for (unsigned i = 0; i < 20; ++i) SND_CHECK_NEAR(half[i], i < 10 ? 0.25 : 0.5, 1e-6);
}

SND_TEST(PatchStage2, DelayIsHeldAtItsShareOfTheMemory) {
  // One Delay node: the whole memory, so 1 s is held at kPatchDelayFrames - 1 frames.
  const auto one = Run({Op(PatchOp::Constant, 255, 255, 0.5f), Op(PatchOp::Delay, 0, 255, 1, 0, 1), {PatchOp::Output, 1}},
                       src::kPatchDelayFrames + 8);
  SND_REQUIRE(one.size() == src::kPatchDelayFrames + 8u);
  SND_CHECK_EQ(one[src::kPatchDelayFrames - 2], 0.0f);
  SND_CHECK_EQ(one[src::kPatchDelayFrames - 1], 0.5f);
  // Two nodes split it evenly.
  const auto two = Run({Op(PatchOp::Constant, 255, 255, 0.5f), Op(PatchOp::Delay, 0, 255, 1, 0, 1),
                        Op(PatchOp::Delay, 1, 255, 0, 0, 1), {PatchOp::Output, 2}},
                       src::kPatchDelayFrames);
  const unsigned share = src::kPatchDelayFrames / 2;
  SND_CHECK_EQ(two[share - 2], 0.0f);
  SND_CHECK_EQ(two[share - 1], 0.5f);
}

SND_TEST(PatchStage2, CombRingsAtItsFrequency) {
  // A 100-frame burst of noise into a comb tuned to 480 Hz (a 100-frame delay at 48 kHz).
  const float burst = 100 / 48000.0f;
  for (float damping : {0.0f, 1.0f}) {
    const auto y = Run({Op(PatchOp::WhiteNoise), Op(PatchOp::Ramp, 255, 255, 1, 0, burst), {PatchOp::Multiply, 0, 1},
                        Op(PatchOp::Comb, 2, 255, 480, 0.99f, damping), {PatchOp::Output, 3}},
                       2000);
    SND_REQUIRE(y.size() == 2000u);
    for (unsigned n = 300; n < 2000; ++n) {
      const double ring = damping == 0 ? y[n - 100] : 0.5 * (y[n - 100] + y[n - 101]);
      SND_CHECK_NEAR(y[n], 0.99 * ring, 1e-5);
    }
  }
}

SND_TEST(PatchStage2, DelayMemoryIsLimitedAndReturned) {
  Driver::Opt opt;
  opt.maxVoices = src::kPatchDelayVoices + 8;
  Driver d(snd::SourceKind::Patch, opt);
  auto comb = Program({Op(PatchOp::WhiteNoise), Op(PatchOp::Comb, 0, 255, 440, 0.5f), {PatchOp::Output, 1}});
  auto plain = Program({Op(PatchOp::WhiteNoise), {PatchOp::Output, 0}});
  const auto pc = Patch(comb), pp = Patch(plain);
  std::vector<Driver::Voice> voices(src::kPatchDelayVoices);
  for (auto& v : voices) SND_REQUIRE(d.Start(v, &pc, 1));
  Driver::Voice extra, other;
  SND_CHECK(!d.Start(extra, &pc, 1));  // no delay memory left
  SND_CHECK(d.Start(other, &pp, 1));   // a Patch without delay nodes still plays
  d.Release(voices[5]);
  SND_CHECK(d.Start(extra, &pc, 1));   // the released memory is used again
}

SND_TEST(PatchStage2, DelayRestartsSilentAfterAVirtualStretch) {
  auto bytes = Program({Op(PatchOp::Constant, 255, 255, 0.5f), Op(PatchOp::Delay, 0, 255, 10 / 48000.0f, 0, 1),
                        {PatchOp::Output, 1}});
  const auto p = Patch(bytes);
  Driver d(snd::SourceKind::Patch, {});
  Driver::Voice v;
  SND_REQUIRE(d.Start(v, &p, 1));
  src::RenderItem it{};
  it.pitch = {1, 1};
  SND_CHECK_EQ(Item(d, v, 32, it)[31], 0.5f);
  d.Advance(v, 64);
  const auto after = Item(d, v, 32, it);
  for (unsigned i = 0; i < 10; ++i) SND_CHECK_EQ(after[i], 0.0f);
  SND_CHECK_EQ(after[10], 0.5f);
}
