// Contract 1.4 stage 3 (D-251): MODL programs (snd/format/modal_program.hpp) played by the
// Patch kind as decaying sinusoids.
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "indep_src2_util.hpp"
#include "snd/format/modal_program.hpp"
#include "snd/test/test.hpp"

using namespace indep2;
namespace md = snd::bank_format::modal;
namespace {
constexpr double tau = 6.2831853071795864769, rate = 48000;

md::Program One(float hz, float decay, float amplitude) {
  md::Program p;
  p.count = 1;
  p.modes[0] = {hz, decay, amplitude};
  return p;
}
std::vector<std::uint8_t> Bytes(const md::Program& p) {
  std::vector<std::uint8_t> b(md::ModalProgramBytes(p.count));
  if (md::Encode(p, b.data(), b.size()) == 0) b.clear();
  return b;
}
// Renders a program; `ended` receives the voice's last status.
std::vector<float> Run(const md::Program& p, unsigned frames, unsigned seed = 1, float pitch = 1, bool* ended = nullptr) {
  const auto bytes = Bytes(p);
  const auto params = Patch(bytes);
  Driver d(snd::SourceKind::Patch, {});
  Driver::Voice v;
  if (bytes.empty() || !d.Start(v, &params, 1, seed)) return {};
  synthtest::BlockMod m;
  m.pitch = {pitch, pitch};
  d.Render(v, frames, m, 256);
  if (ended) *ended = v.last.ended != 0;
  return v.out[0];
}
double Radius(double decay, double pitch = 1) { return std::exp(-std::log(1000.0) * pitch / (decay * rate)); }
}  // namespace

SND_TEST(Modal, ProgramRoundTripAndValidation) {
  md::Program p = One(440, 0.5f, 0.25f);
  p.count = 2;
  p.modes[1] = {1320, 0.2f, -0.5f};
  p.excitation = md::Excitation::Noise;
  p.burstSeconds = 0.01f;
  p.brightnessHz = 2000;
  p.jitterCents = 5;
  p.decayScale = 2;
  const auto b = Bytes(p);
  SND_REQUIRE_EQ(b.size(), 32u + 24u);
  md::Program q;
  SND_REQUIRE(md::Decode(b, &q));
  SND_CHECK_EQ(q.count, 2u);
  SND_CHECK_EQ(q.modes[1].amplitude, -0.5f);
  SND_CHECK(q.excitation == md::Excitation::Noise);
  SND_CHECK_EQ(q.decayScale, 2.0f);
  // Every byte the format fixes is checked.
  auto bad = [&](std::size_t at, std::uint8_t value) {
    auto c = b;
    c[at] = value;
    return !md::Decode(c, nullptr);
  };
  SND_CHECK(bad(0, 'X'));   // magic
  SND_CHECK(bad(4, 2));     // version
  SND_CHECK(bad(6, 3));     // count against the size
  SND_CHECK(bad(8, 2));     // excitation
  SND_CHECK(bad(9, 1));     // reserved
  SND_CHECK(bad(28, 1));    // reserved
  SND_CHECK(!md::Decode(std::span(b).first(b.size() - 1), nullptr));
  // Ranges, as binary32.
  auto rejects = [](md::Program x) { return Bytes(x).empty(); };
  SND_CHECK(rejects(One(0.5f, 1, 1)));
  SND_CHECK(rejects(One(440, 0.0005f, 1)));
  SND_CHECK(rejects(One(440, 61, 1)));
  SND_CHECK(rejects(One(440, 1, 17)));
  SND_CHECK(rejects(One(std::numeric_limits<float>::quiet_NaN(), 1, 1)));
  md::Program many = One(440, 1, 1);
  many.count = md::kModalMaxModes + 1;
  SND_CHECK(rejects(many));
  many.count = 0;
  SND_CHECK(rejects(many));
  md::Program scale = One(440, 1, 1);
  scale.decayScale = 0.001f;
  SND_CHECK(rejects(scale));
  SND_CHECK(!rejects(One(1, 0.001f, -16)));
  SND_CHECK(!rejects(One(192000, 60, 16)));
}

SND_TEST(Modal, AnImpulseRingsAsADecayingSine) {
  const auto y = Run(One(375, 0.5f, 0.8f), 4000);
  SND_REQUIRE(y.size() == 4000u);
  const double r = Radius(0.5), w = tau * 375 / rate;
  for (unsigned n = 0; n < y.size(); ++n) SND_CHECK_NEAR(y[n], 0.8 * std::pow(r, n) * std::sin(w * n), 2e-6);
}

SND_TEST(Modal, ModesAddAndPitchScalesFrequencyAndDecay) {
  md::Program p = One(300, 0.4f, 0.3f);
  p.count = 2;
  p.modes[1] = {1100, 0.1f, 0.2f};
  const auto y = Run(p, 2000, 1, 2.0f);
  SND_REQUIRE(y.size() == 2000u);
  for (unsigned n = 0; n < y.size(); ++n) {
    const double expected = 0.3 * std::pow(Radius(0.4, 2), n) * std::sin(tau * 600 * n / rate) +
                            0.2 * std::pow(Radius(0.1, 2), n) * std::sin(tau * 2200 * n / rate);
    SND_CHECK_NEAR(y[n], expected, 3e-6);
  }
  // A mode at or above half the rate is silent.
  const auto high = Run(One(30000, 1, 1), 256);
  for (float v : high) SND_CHECK_EQ(v, 0.0f);
}

SND_TEST(Modal, ThePlaybackEndsBelowMinus100Db) {
  // 0.05 s to -60 dB: -100 dB after about 0.083 s = 4000 frames.
  bool ended = true;
  Run(One(440, 0.05f, 1), 3584, 1, 1, &ended);
  SND_CHECK(!ended);
  Run(One(440, 0.05f, 1), 4608, 1, 1, &ended);
  SND_CHECK(ended);
}

SND_TEST(Modal, AVirtualStretchAndASeekAreExact) {
  md::Program p = One(500, 0.6f, 0.5f);
  p.count = 2;
  p.modes[1] = {1700, 0.3f, 0.25f};
  const auto bytes = Bytes(p);
  const auto params = Patch(bytes);
  Driver d(snd::SourceKind::Patch, {});
  Driver::Voice whole, cut, seek;
  SND_REQUIRE(d.Start(whole, &params, 1));
  SND_REQUIRE(d.Start(cut, &params, 1));
  SND_REQUIRE(d.Start(seek, &params, 1));
  d.Render(whole, 1280, {}, 256);
  d.Render(cut, 256, {}, 256);
  d.Advance(cut, 768);
  d.Render(cut, 256, {}, 256);
  d.Control(seek, src::ControlOp::Seek, 1024);
  d.Render(seek, 256, {}, 256);
  for (unsigned i = 0; i < 256; ++i) {
    SND_CHECK_NEAR(cut.out[0][256 + i], whole.out[0][1024 + i], 1e-6);
    SND_CHECK_NEAR(seek.out[0][i], whole.out[0][1024 + i], 1e-6);
  }
}

SND_TEST(Modal, JitterFollowsTheSeed) {
  md::Program p = One(800, 1, 0.5f);
  p.jitterCents = 50;
  const auto a = Run(p, 2048, 7), b = Run(p, 2048, 7), c = Run(p, 2048, 8);
  SND_CHECK(a == b);
  SND_CHECK(a != c);
  p.jitterCents = 0;
  SND_CHECK(Run(p, 2048, 7) == Run(p, 2048, 8));
}

SND_TEST(Modal, NoiseBurstAndBrightness) {
  // A small amplitude: a burst at resonance adds up far above 1, and the output is limited to [-1, 1].
  md::Program p = One(8000, 0.3f, 0.01f);
  p.excitation = md::Excitation::Noise;
  p.burstSeconds = 0.005f;
  auto rms = [](const std::vector<float>& y) {
    double s = 0;
    for (float v : y) s += static_cast<double>(v) * v;
    return std::sqrt(s / static_cast<double>(y.size()));
  };
  const auto open = Run(p, 4096, 3);
  SND_REQUIRE(open.size() == 4096u);
  SND_CHECK(rms(open) > 0);
  SND_CHECK(Run(p, 4096, 3) == open);   // the same seed, the same burst
  SND_CHECK(Run(p, 4096, 4) != open);   // another seed, another burst
  p.brightnessHz = 300;                  // a soft mallet: the 8 kHz mode is barely excited
  SND_CHECK(rms(Run(p, 4096, 3)) < 0.1 * rms(open));
}
