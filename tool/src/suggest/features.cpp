// Measuring a sound for the suggester (features.hpp).
#include "snd/tool/suggest/features.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "snd/dsp/fft.hpp"

namespace snd::tool::suggest {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::uint32_t kFft = 1024;
constexpr double kFloorDb = -50.0;

// 10 ms RMS frames.
std::vector<double> RmsFrames(const std::vector<float>& x, std::uint32_t hop) {
  std::vector<double> out;
  for (std::size_t at = 0; at < x.size(); at += hop) {
    const std::size_t end = std::min(x.size(), at + hop);
    double s = 0.0;
    for (std::size_t i = at; i < end; ++i) s += double(x[i]) * x[i];
    out.push_back(std::sqrt(s / double(end - at)));
  }
  return out;
}

// A real FFT plan in aligned caller memory.
class Fft {
 public:
  Fft() : storage_(dsp::FftPlanBytes(kFft) + 64), re_(kFft / 2), im_(kFft / 2), work_(dsp::FftWorkFloats(kFft)) {
    auto p = reinterpret_cast<std::uintptr_t>(storage_.data());
    plan_ = reinterpret_cast<void*>((p + 63) & ~std::uintptr_t{63});
    ok_ = dsp::FftPlanInit(plan_, dsp::FftPlanBytes(kFft), kFft);
  }
  // Power of bins 0 .. kFft/2 - 1 (Nyquist dropped).
  bool Power(const float* in, std::vector<double>* power) {
    if (!ok_) return false;
    dsp::FftRealForward(plan_, in, re_.data(), im_.data(), work_.data());
    power->resize(kFft / 2);
    (*power)[0] = double(re_[0]) * re_[0];
    for (std::uint32_t k = 1; k < kFft / 2; ++k) (*power)[k] = double(re_[k]) * re_[k] + double(im_[k]) * im_[k];
    return true;
  }

 private:
  std::vector<std::uint8_t> storage_;
  std::vector<float> re_, im_, work_;
  void* plan_ = nullptr;
  bool ok_ = false;
};

struct Spectrum {
  double centroid = 0.0, flatness = 0.0, weight = 0.0;
};

// Energy-weighted centroid and flatness of the frames starting in [from, to).
Spectrum SpectrumOf(const std::vector<float>& x, std::uint32_t rate, std::size_t from, std::size_t to) {
  static thread_local Fft fft;
  std::vector<float> frame(kFft);
  std::vector<double> power;
  Spectrum s;
  double cSum = 0.0, fSum = 0.0;
  for (std::size_t at = from; at < to && at < x.size(); at += kFft / 2) {
    double energy = 0.0;
    for (std::uint32_t i = 0; i < kFft; ++i) {
      const float v = at + i < x.size() ? x[at + i] : 0.0f;
      const double w = 0.5 - 0.5 * std::cos(2.0 * kPi * i / kFft);
      frame[i] = static_cast<float>(v * w);
      energy += double(frame[i]) * frame[i];
    }
    if (energy <= 1e-12 || !fft.Power(frame.data(), &power)) continue;
    double total = 0.0, weighted = 0.0, logSum = 0.0;
    for (std::uint32_t k = 1; k < kFft / 2; ++k) {
      const double p = power[k] + 1e-20;
      total += p;
      weighted += p * (double(k) * rate / kFft);
      logSum += std::log(p);
    }
    const double bins = kFft / 2 - 1;
    cSum += energy * (weighted / total);
    fSum += energy * (std::exp(logSum / bins) / (total / bins));
    s.weight += energy;
  }
  if (s.weight > 0.0) {
    s.centroid = cSum / s.weight;
    s.flatness = fSum / s.weight;
  }
  return s;
}

void Pitch(const std::vector<float>& x, std::uint32_t rate, std::size_t center, Features* f) {
  constexpr std::size_t kN = 2048;
  if (x.size() < kN) return;
  const std::size_t at = std::min(x.size() - kN, center > kN / 2 ? center - kN / 2 : 0);
  const auto minLag = std::max<std::size_t>(2, rate / 4000);
  const auto maxLag = std::min<std::size_t>(kN / 2, rate / 40);
  double best = 0.0;
  std::size_t bestLag = 0;
  for (std::size_t lag = minLag; lag <= maxLag; ++lag) {
    double xy = 0.0, xx = 0.0, yy = 0.0;
    for (std::size_t i = 0; i + lag < kN; ++i) {
      const double a = x[at + i], b = x[at + i + lag];
      xy += a * b;
      xx += a * a;
      yy += b * b;
    }
    const double r = xx > 0.0 && yy > 0.0 ? xy / std::sqrt(xx * yy) : 0.0;
    if (r > best) {
      best = r;
      bestLag = lag;
    }
  }
  f->clarity = std::max(0.0, best);
  f->pitchHz = bestLag && best > 0.5 ? double(rate) / double(bestLag) : 0.0;
}

}  // namespace

std::vector<float> MonoMix(const std::vector<float>& interleaved, std::uint32_t channels) {
  if (channels <= 1) return interleaved;
  std::vector<float> out(interleaved.size() / channels);
  for (std::size_t i = 0; i < out.size(); ++i) {
    float s = 0.0f;
    for (std::uint32_t c = 0; c < channels; ++c) s += interleaved[i * channels + c];
    out[i] = s / static_cast<float>(channels);
  }
  return out;
}

Features Analyze(const std::vector<float>& monoIn, std::uint32_t sampleRate) {
  Features f;
  if (sampleRate == 0) return f;
  const auto limit = static_cast<std::size_t>(kMaxAnalysisSeconds * sampleRate);
  std::vector<float> x(monoIn.begin(), monoIn.begin() + static_cast<std::ptrdiff_t>(std::min(limit, monoIn.size())));
  for (auto& v : x) {
    if (!std::isfinite(v)) v = 0.0f;
  }
  const std::uint32_t hop = std::max(1u, sampleRate / 100);
  const auto rms = RmsFrames(x, hop);
  if (rms.empty()) return f;
  const auto peakAt = static_cast<std::size_t>(std::max_element(rms.begin(), rms.end()) - rms.begin());
  const double peak = rms[peakAt];
  if (peak < 1e-5) return f;
  f.silent = false;
  const double floor = peak * std::pow(10.0, kFloorDb / 20.0);
  std::size_t last = peakAt;
  for (std::size_t i = rms.size(); i-- > peakAt;) {
    if (rms[i] > floor) {
      last = i;
      break;
    }
  }
  const std::size_t frames = last + 1;
  f.lengthSeconds = double(frames) * hop / sampleRate;
  f.attackSeconds = double(peakAt) * hop / sampleRate;
  for (std::uint32_t p = 0; p < kEnvelopePoints; ++p) {
    const std::size_t a = p * frames / kEnvelopePoints;
    const std::size_t b = std::max(a + 1, (p + 1) * frames / kEnvelopePoints);
    double m = 0.0;
    for (std::size_t i = a; i < b && i < rms.size(); ++i) m = std::max(m, rms[i]);
    const double db = 20.0 * std::log10(std::max(m, 1e-12) / peak);
    f.envelope[p] = static_cast<float>(std::clamp(-db / 60.0, 0.0, 1.0));
  }
  const std::size_t end = std::min(x.size(), frames * hop);
  const auto whole = SpectrumOf(x, sampleRate, 0, end);
  f.centroidHz = whole.centroid;
  f.flatness = whole.flatness;
  const auto first = SpectrumOf(x, sampleRate, 0, end / 3);
  const auto lastThird = SpectrumOf(x, sampleRate, end - end / 3, end);
  if (first.centroid > 0.0 && lastThird.centroid > 0.0) f.sweep = std::log2(lastThird.centroid / first.centroid);
  Pitch(x, sampleRate, peakAt * hop + hop / 2, &f);
  return f;
}

double Distance(const Features& t, const Features& c) {
  if (t.silent || c.silent) return t.silent == c.silent ? 0.0 : 10.0;
  auto logRatio = [](double a, double b, double floor) {
    return std::abs(std::log2(std::max(a, floor) / std::max(b, floor)));
  };
  double env = 0.0;
  for (std::uint32_t i = 0; i < kEnvelopePoints; ++i) env += std::abs(double(t.envelope[i]) - c.envelope[i]);
  env /= kEnvelopePoints;
  double d = 1.0 * logRatio(t.lengthSeconds, c.lengthSeconds, 0.01) + 2.0 * env +
             0.8 * logRatio(t.centroidHz, c.centroidHz, 20.0) + 1.5 * std::abs(t.flatness - c.flatness) +
             0.7 * std::abs(t.sweep - c.sweep);
  const bool tp = t.pitchHz > 0.0, cp = c.pitchHz > 0.0;
  if (tp && cp) {
    d += 0.5 * std::min(1.0, logRatio(t.pitchHz, c.pitchHz, 20.0));
  } else if (tp != cp) {
    d += 0.5;
  }
  return d;
}

double Similarity(const Features& t, const Features& c) { return std::exp(-Distance(t, c)); }

}  // namespace snd::tool::suggest
