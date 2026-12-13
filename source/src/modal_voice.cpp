#include "modal_voice.hpp"

#include <algorithm>
#include <cmath>

#include "noise_kind.hpp"

namespace snd::source::detail {
namespace {
namespace md = bank_format::modal;
constexpr double kTau = 6.2831853071795864769, kPi = kTau / 2;
constexpr double kLn1000 = 6.9077552789821370521;  // -60 dB
constexpr double kSilence = 1e-10;                  // energy: -100 dB of full scale

void Rotation(ModalState& s, double pitch, unsigned rate) noexcept {
  if (s.pitch == pitch) return;
  s.pitch = pitch;
  for (unsigned i = 0; i < s.count; ++i) {
    const double w = kTau * s.hz[i] * pitch / rate;
    if (!(pitch > 0) || !(w < kPi)) {  // above Nyquist (or no pitch): the mode is silent
      s.cr[i] = s.ci[i] = 0;
      continue;
    }
    const double r = std::exp(-kLn1000 * pitch / (s.decay[i] * rate));
    s.cr[i] = r * std::cos(w);
    s.ci[i] = r * std::sin(w);
  }
}

double Excitation(ModalState& s, std::uint64_t frame) noexcept {
  if (frame >= s.excitationEnd) return 0;
  double raw = 0;
  if (s.noise)
    raw = frame < s.burstFrames ? NoiseKind::White(s.key, frame) : 0.0;
  else
    raw = frame == 0 ? 1.0 : 0.0;
  if (s.brightness >= 1) return raw;
  s.filter += s.brightness * (raw - s.filter);
  return s.filter;
}
}  // namespace

bool ModalPrepare(ModalState& s, const std::uint8_t* program, std::size_t bytes, std::uint64_t key,
                  unsigned rate) noexcept {
  md::Program p;
  if (!md::Decode({program, bytes}, &p) || rate == 0) return false;
  s = ModalState{};
  s.count = p.count;
  s.key = key;
  s.noise = p.excitation == md::Excitation::Noise;
  s.burstFrames = s.noise ? std::max<std::uint64_t>(1, static_cast<std::uint64_t>(std::llround(p.burstSeconds * rate))) : 1;
  s.excitationEnd = s.burstFrames;
  if (p.brightnessHz > 0) {
    s.brightness = -std::expm1(-kTau * std::min(static_cast<double>(p.brightnessHz) / rate, 0.5));
    // The filter's tail, until it is below 1e-6 (at most 0.1 s).
    const double tail = s.brightness < 1 ? std::ceil(std::log(1e-6) / std::log1p(-s.brightness)) : 0.0;
    s.excitationEnd += static_cast<std::uint64_t>(std::min(tail, 0.1 * rate));
  }
  for (unsigned i = 0; i < p.count; ++i) {
    const auto& m = p.modes[i];
    const double u = NoiseKind::White(NoiseKind::ChannelKey(key, i + 1), 0);  // [-1, 1]
    s.hz[i] = m.hz * std::exp2(static_cast<double>(p.jitterCents) * u / 1200.0);
    s.decay[i] = static_cast<double>(m.decaySeconds) * p.decayScale;
    s.amplitude[i] = m.amplitude;
  }
  return true;
}

float ModalStep(ModalState& s, std::uint64_t frame, double pitch, unsigned rate) noexcept {
  Rotation(s, pitch, rate);
  const double e = Excitation(s, frame);
  double y = 0;
  for (unsigned i = 0; i < s.count; ++i) {
    const double re = s.cr[i] * s.re[i] - s.ci[i] * s.im[i] + e;
    const double im = s.ci[i] * s.re[i] + s.cr[i] * s.im[i];
    s.re[i] = re;
    s.im[i] = im;
    y += s.amplitude[i] * im;
  }
  return static_cast<float>(std::clamp(y, -1.0, 1.0));
}

void ModalAdvance(ModalState& s, std::uint64_t frames, double pitch, unsigned rate, bool seek) noexcept {
  Rotation(s, pitch, rate);
  if (seek) {
    s.filter = 0;
    if (frames == 0) {
      std::fill_n(s.re, s.count, 0.0);
      std::fill_n(s.im, s.count, 0.0);
      s.done = false;
      return;
    }
  }
  // A seek to frame F leaves the state of frame F - 1: the impulse's z = 1 rotated F - 1 times.
  const double n = static_cast<double>(seek ? frames - 1 : frames);
  for (unsigned i = 0; i < s.count; ++i) {
    // (cr + i ci)^n = r^n e^{i n w}.
    const double r = std::hypot(s.cr[i], s.ci[i]);
    const double w = std::atan2(s.ci[i], s.cr[i]);
    const double rn = r > 0 ? std::exp(n * std::log(r)) : 0.0;
    const double a = std::fmod(n * w, kTau);
    const double pr = rn * std::cos(a), pi = rn * std::sin(a);
    const double re0 = seek ? 1.0 : s.re[i], im0 = seek ? 0.0 : s.im[i];
    s.re[i] = pr * re0 - pi * im0;
    s.im[i] = pi * re0 + pr * im0;
  }
}

void ModalCheckDone(ModalState& s, std::uint64_t frame) noexcept {
  if (frame < s.excitationEnd) return;
  double energy = 0;
  for (unsigned i = 0; i < s.count; ++i)
    energy += static_cast<double>(s.amplitude[i]) * s.amplitude[i] * (s.re[i] * s.re[i] + s.im[i] * s.im[i]);
  s.done = energy < kSilence;
}
}  // namespace snd::source::detail
