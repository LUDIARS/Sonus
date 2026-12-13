#include "modal_analysis.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>

namespace snd::buildtool {
namespace {
constexpr double kTau = 6.2831853071795864769;

struct Peak {
  double hz = 0, level = 0;  // level: linear magnitude of the first frame at hz
};

// The windowed DFT of mono[start, start + n) at `hz` (samples past the end count as 0).
std::complex<double> Dft(const std::vector<double>& mono, std::size_t start, const std::vector<double>& window,
                         double hz, double rate) {
  const double w = kTau * hz / rate;
  const std::complex<double> step(std::cos(w), -std::sin(w));
  std::complex<double> phasor(1, 0), sum(0, 0);
  for (std::size_t i = 0; i < window.size() && start + i < mono.size(); ++i) {
    sum += mono[start + i] * window[i] * phasor;
    phasor *= step;
    if ((i & 1023u) == 1023u) phasor /= std::abs(phasor);  // keep the rotation on the unit circle
  }
  return sum;
}

// Magnitudes of a frame at every bin 0..n/2 (radix-2, n a power of two; build time only).
std::vector<double> Spectrum(const std::vector<double>& frame) {
  const std::size_t n = frame.size();
  std::vector<std::complex<double>> a(frame.begin(), frame.end());
  for (std::size_t i = 1, j = 0; i < n; ++i) {  // bit reversal
    std::size_t bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) std::swap(a[i], a[j]);
  }
  for (std::size_t len = 2; len <= n; len <<= 1) {
    const double angle = -kTau / static_cast<double>(len);
    for (std::size_t i = 0; i < n; i += len) {
      for (std::size_t k = 0; k < len / 2; ++k) {
        const std::complex<double> t = std::polar(1.0, angle * static_cast<double>(k)) * a[i + k + len / 2];
        const std::complex<double> u = a[i + k];
        a[i + k] = u + t;
        a[i + k + len / 2] = u - t;
      }
    }
  }
  std::vector<double> mag(n / 2 + 1);
  for (std::size_t b = 0; b < mag.size(); ++b) mag[b] = std::abs(a[b]);
  return mag;
}
}  // namespace

bool AnalyzeModes(const PcmData& pcm, const ModalAnalysisOptions& options,
                  std::vector<bank_format::modal::Mode>* out, std::string* why) {
  out->clear();
  if (pcm.sampleRate == 0 || pcm.channels == 0 || pcm.frames == 0) {
    *why = "the sound has no frames";
    return false;
  }
  const double rate = pcm.sampleRate;
  std::vector<double> mono(static_cast<std::size_t>(pcm.frames));
  double peak = 0;
  for (std::size_t f = 0; f < mono.size(); ++f) {
    double sum = 0;
    for (std::uint32_t c = 0; c < pcm.channels; ++c) sum += pcm.samples[f * pcm.channels + c];
    mono[f] = sum / pcm.channels;
    peak = std::max(peak, std::abs(mono[f]));
  }
  if (!(peak > 0)) {
    *why = "the sound is silent";
    return false;
  }
  std::size_t onset = 0;
  while (onset < mono.size() && std::abs(mono[onset]) < peak * 1e-3) ++onset;
  const std::size_t n = pcm.sampleRate <= 48000 ? 8192 : 16384, hop = n / 8;
  std::vector<double> window(n);
  for (std::size_t i = 0; i < n; ++i) window[i] = 0.5 - 0.5 * std::cos(kTau * static_cast<double>(i) / static_cast<double>(n));

  // Peaks of the first frame.
  std::vector<double> frame(n, 0.0);
  for (std::size_t i = 0; i < n && onset + i < mono.size(); ++i) frame[i] = mono[onset + i] * window[i];
  const auto mag = Spectrum(frame);
  const double strongest = *std::max_element(mag.begin(), mag.end());
  const double floor = strongest * std::pow(10.0, std::clamp(options.floorDb, -120.0, -6.0) / 20);
  std::vector<std::size_t> bins;
  for (std::size_t b = 2; b + 2 < mag.size(); ++b)
    if (mag[b] > floor && mag[b] >= mag[b - 1] && mag[b] > mag[b + 1]) bins.push_back(b);
  std::sort(bins.begin(), bins.end(), [&](std::size_t x, std::size_t y) { return mag[x] > mag[y]; });
  const unsigned limit = std::clamp(options.maxModes, 1u, bank_format::modal::kModalMaxModes);
  std::vector<std::size_t> chosen;
  for (const auto b : bins) {
    if (chosen.size() >= limit) break;
    bool apart = true;
    for (const auto c : chosen) apart = apart && (b > c ? b - c : c - b) >= 3;
    if (apart) chosen.push_back(b);
  }
  if (chosen.empty()) {
    *why = "no spectral peak above the floor";
    return false;
  }

  const double windowSum = static_cast<double>(n) / 2;
  for (const auto b : chosen) {
    // Frequency: a parabola through the log magnitudes of b - 1, b, b + 1.
    const double l = std::log(mag[b - 1] + 1e-300), c = std::log(mag[b] + 1e-300), r = std::log(mag[b + 1] + 1e-300);
    const double den = l - 2 * c + r;
    const double p = den != 0 ? std::clamp(0.5 * (l - r) / den, -0.5, 0.5) : 0.0;
    const double hz = (static_cast<double>(b) + p) * rate / static_cast<double>(n);
    if (!(hz >= 1 && hz < rate / 2)) continue;
    // Its level through the frames.
    const double first = std::abs(Dft(mono, onset, window, hz, rate));
    if (!(first > 0)) continue;
    double st = 0, sl = 0, stt = 0, stl = 0;
    unsigned points = 0;
    for (std::size_t start = onset; start < mono.size(); start += hop) {
      const double level = std::abs(Dft(mono, start, window, hz, rate));
      if (!(level >= first * std::pow(10.0, -50.0 / 20)) || level < floor) break;
      const double t = static_cast<double>(start - onset) / rate, db = 20 * std::log10(level);
      st += t;
      sl += db;
      stt += t * t;
      stl += t * db;
      ++points;
    }
    double decay = 60;  // seconds to -60 dB; no measurable decay = the longest
    if (points >= 2) {
      const double slope = (points * stl - st * sl) / (points * stt - st * st);  // dB per second
      if (slope < 0) decay = std::clamp(-60.0 / slope, 0.001, 60.0);
    } else {
      decay = std::clamp(static_cast<double>(hop) / rate, 0.001, 60.0);  // gone within one hop
    }
    // Amplitude: the first frame holds A/2 x sum(window r^i) at this frequency.
    const double radius = std::exp(-6.9077552789821370521 / (decay * rate));
    double gain = 0, power = 1;
    for (std::size_t i = 0; i < n; ++i, power *= radius) gain += window[i] * power;
    const double amplitude = gain > 0 ? 2 * first / gain : 2 * first / windowSum;
    out->push_back({static_cast<float>(hz), static_cast<float>(decay),
                    static_cast<float>(std::clamp(amplitude, 0.0, 16.0))});
  }
  if (out->empty()) {
    *why = "no spectral peak below the Nyquist frequency";
    return false;
  }
  return true;
}
}  // namespace snd::buildtool
