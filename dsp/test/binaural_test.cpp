// Parametric binaural kernel (FINAL F8, seam S10; WP-04).
//
// Expected values come from the model as written in the work package (Woodworth ITD, first-order
// shelves after the bilinear transform with a prewarped pole, 3rd-order Lagrange interpolation,
// near-field ILD), recomputed here in double precision by helpers of this file. Nothing here calls
// into binaural.cpp to obtain an expectation. Goldens only guard against regressions.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <vector>

#include "dsp_test_util.hpp"
#include "snd/dsp/binaural.hpp"
#include "snd/dsp/kernels.hpp"
#include "snd/dsp/pan.hpp"
#include "snd/internal/rt_check.hpp"
#include "snd/platform/cpu.hpp"
#include "snd/platform/simd.hpp"
#include "snd/test/golden.hpp"
#include "snd/test/test.hpp"

using namespace snd::dsp;
using dsptest::kPi;

namespace {

constexpr std::uint32_t kBlock = 256;
using Vec = std::vector<float>;
using Cplx = std::complex<double>;

// ---- the model, recomputed (values of the work package, not of the header) ----
constexpr double kA = 0.0875;   // head radius (m)
constexpr double kC = 343.0;    // speed of sound (m/s)
constexpr double kBeta = 2.0 * kC / kA;
constexpr double kRearPole = 2.0 * kPi * 5000.0;
constexpr double kEar = 0.70710678;

double WoodworthSeconds(double theta) { return kA / kC * (theta + std::sin(theta)); }

double AlphaN(double thetaE) {
  const auto al = [](double t) { return 1.05 + 0.95 * std::cos(1.2 * t); };
  return std::clamp(al(thetaE) / al(kPi / 2.0), 0.05, 3.0);
}

// First-order shelf (alpha s + p) / (s + p), bilinear with the pole prewarped (pole kept below 0.45 fs).
Cplx ShelfH(double alpha, double pole, double fs, double f) {
  const double p = std::min(pole, 0.9 * kPi * fs);
  const double k = p / std::tan(p / (2.0 * fs));
  const double b0 = (alpha * k + p) / (k + p), b1 = (p - alpha * k) / (k + p), a1 = (p - k) / (k + p);
  const Cplx z1 = std::polar(1.0, -2.0 * kPi * f / fs);
  return (b0 + b1 * z1) / (1.0 + a1 * z1);
}

// 3rd-order Lagrange fractional delay D (frames): taps at base .. base + 3, base = max(0, floor(D) - 1).
Cplx LagrangeH(double d, double fs, double f) {
  const double base = std::max(0.0, std::floor(d) - 1.0);
  const double u = d - base;
  const double h[4] = {-(u - 1) * (u - 2) * (u - 3) / 6, u * (u - 2) * (u - 3) / 2, -u * (u - 1) * (u - 3) / 2,
                       u * (u - 1) * (u - 2) / 6};
  Cplx s = 0.0;
  for (int k = 0; k < 4; ++k) s += h[k] * std::polar(1.0, -2.0 * kPi * f / fs * (base + k));
  return s;
}

double DbAbs(Cplx h) { return 20.0 * std::log10(std::abs(h)); }

// ---- harness ----

BinauralDirection Dir(double azDeg, double elDeg = 0.0, double dist = 2.0) {
  const double az = azDeg * kPi / 180.0, el = elDeg * kPi / 180.0;
  return BinauralDirection{static_cast<float>(std::cos(el) * std::sin(az)), static_cast<float>(std::sin(el)),
                           static_cast<float>(std::cos(el) * std::cos(az)), static_cast<float>(dist)};
}

BinauralParams Params(const BinauralDesign& d, const BinauralDirection& dir) {
  BinauralParams p;
  ComputeBinauralParams(d, dir, &p);
  return p;
}

bool SameParams(const BinauralParams& a, const BinauralParams& b) { return std::memcmp(&a, &b, sizeof(a)) == 0; }

struct Kernel {
  BinauralDesign d{};
  dsptest::AlignedMem mem;
  Kernel(std::uint32_t rate, std::uint32_t quality, const BinauralDirection& dir, int fill = dsptest::kDirty) {
    BinauralDesignInit(&d, rate, quality);
    Init(Params(d, dir), fill);
  }
  Kernel(std::uint32_t rate, std::uint32_t quality, const BinauralParams& p, int fill = dsptest::kDirty) {
    BinauralDesignInit(&d, rate, quality);
    Init(p, fill);
  }
  void Init(const BinauralParams& p, int fill) {
    mem.Reset(BinauralStateBytes(d.sampleRate), fill);
    SND_RT_SCOPE();
    BinauralReset(mem.get(), mem.size(), d, p);
  }
  void Run(const float* in, float* l, float* r, std::uint32_t frames, const BinauralParams& t, float g0 = 1.0f,
           float g1 = 1.0f, float* last = nullptr) {
    const float* ins[1] = {in};
    const float w[1] = {1.0f};
    float* outs[2] = {l, r};
    SND_RT_SCOPE();
    BinauralProcess(mem.get(), d, ins, w, 1, outs, frames, t, g0, g1, last);
  }
  BinauralParams Current() const {
    BinauralParams p{};
    SND_CHECK(BinauralCurrentParams(mem.get(), &p));
    return p;
  }
};

struct Stereo {
  Vec l, r;
  explicit Stereo(std::size_t n = 0) : l(n, 0.0f), r(n, 0.0f) {}
};

// Static source, blocks of kBlock.
Stereo RenderStatic(Kernel& k, const Vec& in, const BinauralParams& p) {
  Stereo o(in.size());
  for (std::size_t i = 0; i < in.size(); i += kBlock) {
    const auto n = static_cast<std::uint32_t>(std::min<std::size_t>(kBlock, in.size() - i));
    k.Run(in.data() + i, o.l.data() + i, o.r.data() + i, n, p);
  }
  return o;
}

Vec Sine(double freq, double rate, std::size_t n, double amp = 0.5) {
  Vec v(n);
  for (std::size_t i = 0; i < n; ++i) v[i] = static_cast<float>(amp * std::sin(2.0 * kPi * freq * static_cast<double>(i) / rate));
  return v;
}

Vec NoiseVec(std::size_t n, std::uint32_t seed, float amp = 0.5f) {
  dsptest::Noise nz(seed);
  Vec v(n);
  for (auto& x : v) x = nz.Next(amp);
  return v;
}

// Steady-state amplitude of `x` at `freq`, skipping the first `skip` frames.
double Amp(const Vec& x, std::size_t skip, double freq, double rate) {
  return dsptest::ToneAmplitude(x.data() + skip, static_cast<std::uint32_t>(x.size() - skip), freq, rate);
}

// Per-ear magnitude in dB of a static source (sine through a fresh kernel).
void MeasureEars(std::uint32_t rate, std::uint32_t quality, const BinauralDirection& dir, double freq, double* dbL,
                 double* dbR) {
  Kernel k(rate, quality, dir);
  const std::size_t n = rate / 2u, skip = 4096;
  const Vec in = Sine(freq, rate, n, 0.5);
  const Stereo o = RenderStatic(k, in, Params(k.d, dir));
  *dbL = dsptest::Db(Amp(o.l, skip, freq, rate) / 0.5);
  *dbR = dsptest::Db(Amp(o.r, skip, freq, rate) / 0.5);
}

// Windowed-sinc band-pass impulse (f1 .. f2 Hz), length 2m + 1, Blackman window.
Vec BandClick(double f1, double f2, double rate, int m) {
  Vec h(static_cast<std::size_t>(2 * m + 1));
  for (int n = -m; n <= m; ++n) {
    const double w1 = 2.0 * kPi * f1 / rate, w2 = 2.0 * kPi * f2 / rate;
    const double ideal = n == 0 ? (w2 - w1) / kPi : (std::sin(w2 * n) - std::sin(w1 * n)) / (kPi * n);
    const double t = static_cast<double>(n + m) / (2.0 * m);
    const double win = 0.42 - 0.5 * std::cos(2.0 * kPi * t) + 0.08 * std::cos(4.0 * kPi * t);
    h[static_cast<std::size_t>(n + m)] = static_cast<float>(ideal * win);
  }
  return h;
}

// Lag (frames, parabolic) at which sum_i l[i] r[i - lag] peaks: > 0 when the left ear lags.
double XcorrLag(const Vec& l, const Vec& r, int maxLag) {
  std::vector<double> c(static_cast<std::size_t>(2 * maxLag + 1));
  for (int k = -maxLag; k <= maxLag; ++k) {
    double s = 0.0;
    for (int i = 0; i < static_cast<int>(l.size()); ++i) {
      const int j = i - k;
      if (j >= 0 && j < static_cast<int>(r.size())) s += static_cast<double>(l[static_cast<std::size_t>(i)]) * r[static_cast<std::size_t>(j)];
    }
    c[static_cast<std::size_t>(k + maxLag)] = s;
  }
  std::size_t best = 1;
  for (std::size_t i = 1; i + 1 < c.size(); ++i) best = c[i] > c[best] ? i : best;
  const double ym = c[best - 1], y0 = c[best], yp = c[best + 1];
  const double den = ym - 2.0 * y0 + yp;
  const double frac = den != 0.0 ? 0.5 * (ym - yp) / den : 0.0;
  return static_cast<double>(best) - maxLag + frac;
}

double MaxStep(const Vec& x, std::size_t from) {
  double m = 0.0;
  for (std::size_t i = from + 1; i < x.size(); ++i) m = std::max(m, static_cast<double>(std::fabs(x[i] - x[i - 1])));
  return m;
}

// Mean square above ~18 kHz at 48 kHz: windowed-sinc high-pass (127 taps, Blackman).
double HfPower(const Vec& x, std::size_t from) {
  constexpr int m = 63;
  static const Vec h = [] {
    Vec v(2 * m + 1);
    const double wc = 2.0 * kPi * 18000.0 / 48000.0;
    for (int n = -m; n <= m; ++n) {
      const double lp = n == 0 ? wc / kPi : std::sin(wc * n) / (kPi * n);
      const double t = static_cast<double>(n + m) / (2.0 * m);
      const double win = 0.42 - 0.5 * std::cos(2.0 * kPi * t) + 0.08 * std::cos(4.0 * kPi * t);
      v[static_cast<std::size_t>(n + m)] = static_cast<float>(((n == 0 ? 1.0 : 0.0) - lp) * win);
    }
    return v;
  }();
  double s = 0.0;
  std::size_t cnt = 0;
  for (std::size_t i = from + 2 * m; i < x.size(); ++i) {
    double y = 0.0;
    for (std::size_t k = 0; k < h.size(); ++k) y += static_cast<double>(h[k]) * x[i - k];
    s += y * y;
    ++cnt;
  }
  return s / static_cast<double>(cnt == 0 ? 1 : cnt);
}

// Linear interpolation of every field (test-side ramp of targets).
BinauralParams LerpParams(const BinauralParams& a, const BinauralParams& b, float t) {
  BinauralParams r;
  const auto* pa = reinterpret_cast<const float*>(&a);
  const auto* pb = reinterpret_cast<const float*>(&b);
  auto* pr = reinterpret_cast<float*>(&r);
  for (std::size_t i = 0; i < sizeof(BinauralParams) / sizeof(float); ++i) pr[i] = pa[i] + (pb[i] - pa[i]) * t;
  return r;
}

}  // namespace

SND_TEST(Binaural, ConstantsAreTheModel) {
  SND_CHECK(kHeadRadiusM == kA);
  SND_CHECK(kBinauralSoundSpeed == kC);
  SND_CHECK_NEAR(kMaxItdSeconds, 6.558e-4, 1e-7);
  SND_CHECK_NEAR(kShadowPoleRad, 7840.0, 1e-9);
  SND_CHECK(kRearPoleHz == 5000.0 && kRearShelfMin == 0.5 && kPinnaDepth == 0.5);
  SND_CHECK(kEarGain == 0.70710678f && kMaxDelaySlew == 0.02f && kBaseDelayFrames == 1.0f);
  SND_CHECK(kNearFieldRefM == 1.0 && kNearFieldMinM == 0.175 && kNearFieldMaxDb == 6.0);
  SND_CHECK_NEAR(AlphaN(0.0), 2.644, 1e-3);           // near ear, fully lateral
  SND_CHECK_NEAR(AlphaN(kPi), 0.372, 1e-3);           // far ear
  SND_CHECK_NEAR(AlphaN(150.0 * kPi / 180.0), 0.132, 1e-3);
}

SND_TEST(Binaural, ParamsItdIsWoodworth) {
  for (std::uint32_t rate : {22050u, 44100u, 48000u, 96000u, 192000u}) {
    BinauralDesign d;
    BinauralDesignInit(&d, rate, 1);
    for (int deg = 0; deg <= 90; deg += 15) {
      const double th = deg * kPi / 180.0;
      const BinauralParams p = Params(d, BinauralDirection{static_cast<float>(std::sin(th)), 0.0f,
                                                           static_cast<float>(std::cos(th)), 2.0f});
      const double diff = static_cast<double>(p.ear[0].delay) - p.ear[1].delay;  // x > 0: left is far
      SND_CHECK_MSG(std::fabs(diff - WoodworthSeconds(th) * rate) < 1e-4, "rate %u, %d deg: %.6f vs %.6f", rate, deg,
                    diff, WoodworthSeconds(th) * rate);
      SND_CHECK(p.ear[1].delay == 1.0f);
    }
  }
}

SND_TEST(Binaural, MeasuredItd) {
  constexpr std::uint32_t rate = 48000;
  const Vec click = BandClick(6000.0, 16000.0, rate, 48);
  for (double az : {90.0, 45.0, 30.0}) {
    for (double sign : {1.0, -1.0}) {
      const BinauralDirection dir = Dir(sign * az);
      Kernel k(rate, 0, dir);
      Vec in(1024, 0.0f);
      std::copy(click.begin(), click.end(), in.begin() + 100);
      const Stereo o = RenderStatic(k, in, Params(k.d, dir));
      const double lagMs = XcorrLag(o.l, o.r, 60) / rate * 1e3;
      const double expMs = sign * WoodworthSeconds(az * kPi / 180.0) * 1e3;
      snd::test::Note("ITD at %+.0f deg: measured %.4f ms, Woodworth %.4f ms", sign * az, lagMs, expMs);
      SND_CHECK_MSG(std::fabs(lagMs - expMs) < 0.02, "az %g: %.4f vs %.4f ms", sign * az, lagMs, expMs);
    }
  }
}

SND_TEST(Binaural, IldIsFrequencyDependent) {
  const double freqs[] = {100, 200, 500, 1000, 2000, 4000, 6000, 8000, 12000, 16000};
  for (std::uint32_t rate : {44100u, 48000u, 96000u}) {
    const BinauralDirection dir{1.0f, 0.0f, 0.0f, 2.0f};  // 90 deg right
    // Expected per ear: kEarGain x head shadow x rear shelf (flat at z = 0) x the 3rd-order Lagrange
    // interpolator at that ear's delay. The work package lists only the first three factors; the
    // interpolator is part of the prescribed model too, and on the far ear (fractional delay) it costs up
    // to 3.2 dB at 16 kHz at 48 kHz (binaural.hpp), far more than the 0.2 dB tolerance.
    const double farDelay = 1.0 + WoodworthSeconds(kPi / 2.0) * rate;
    for (double f : freqs) {
      double l = 0.0, r = 0.0;
      MeasureEars(rate, 0, dir, f, &l, &r);
      const double expL = dsptest::Db(kEar) + DbAbs(ShelfH(AlphaN(kPi), kBeta, rate, f)) + DbAbs(LagrangeH(farDelay, rate, f));
      const double expR = dsptest::Db(kEar) + DbAbs(ShelfH(AlphaN(0.0), kBeta, rate, f)) + DbAbs(LagrangeH(1.0, rate, f));
      SND_CHECK_MSG(std::fabs(l - expL) < 0.2 && std::fabs(r - expR) < 0.2, "%u Hz rate %u: L %.3f (%.3f) R %.3f (%.3f)",
                    static_cast<unsigned>(f), rate, l, expL, r, expR);
      if (rate == 48000)
        snd::test::Note("ILD 90 deg, %5u Hz: near %+.2f dB, far %+.2f dB (re kEarGain), ILD %.2f dB",
                        static_cast<unsigned>(f), r - dsptest::Db(kEar), l - dsptest::Db(kEar), r - l);
      if (rate == 48000 && f == 200.0) SND_CHECK_MSG(std::fabs((r - l) - 0.70) < 0.2 && r - l < 1.0, "ILD %.3f", r - l);
      if (rate == 48000 && f == 6000.0) {
        SND_CHECK_MSG(std::fabs((r - l) - 15.98) < 0.3, "ILD %.3f", r - l);
        SND_CHECK_MSG(std::fabs((r - dsptest::Db(kEar)) - 8.30) < 0.3, "near %.3f", r - dsptest::Db(kEar));
      }
    }
  }
}

SND_TEST(Binaural, SymmetryBitExact) {
  dsptest::Noise rnd(77);
  for (std::uint32_t q : {0u, 1u}) {
    BinauralDesign d;
    BinauralDesignInit(&d, 48000, q);
    for (int i = 0; i < 500; ++i) {
      const BinauralDirection a{rnd.Next(1.0f), rnd.Next(1.0f), rnd.Next(1.0f), 0.02f + 2.0f * std::fabs(rnd.Next(1.0f))};
      const BinauralDirection b{-a.x, a.y, a.z, a.distance};
      const BinauralParams pa = Params(d, a), pb = Params(d, b);
      SND_CHECK(std::memcmp(&pa.ear[0], &pb.ear[1], sizeof(BinauralEar)) == 0);
      SND_CHECK(std::memcmp(&pa.ear[1], &pb.ear[0], sizeof(BinauralEar)) == 0);
      SND_CHECK(pa.rearB0 == pb.rearB0 && pa.rearB1 == pb.rearB1);
      SND_CHECK(std::memcmp(pa.pinnaDelay, pb.pinnaDelay, sizeof(pa.pinnaDelay)) == 0);
    }
    // Processed: moving random directions, mirrored source.
    BinauralDirection start{0.3f, 0.1f, 0.9f, 1.0f};
    BinauralDirection mstart{-start.x, start.y, start.z, start.distance};
    Kernel ka(48000, q, start), kb(48000, q, mstart);
    const Vec in = NoiseVec(16 * kBlock, 5);
    Stereo oa(in.size()), ob(in.size());
    for (std::size_t b = 0; b < 16; ++b) {
      const BinauralDirection t{rnd.Next(1.0f), rnd.Next(1.0f), rnd.Next(1.0f), 0.05f + std::fabs(rnd.Next(1.5f))};
      const BinauralDirection mt{-t.x, t.y, t.z, t.distance};
      const std::size_t o = b * kBlock;
      ka.Run(in.data() + o, oa.l.data() + o, oa.r.data() + o, kBlock, Params(ka.d, t), 0.5f, 1.0f);
      kb.Run(in.data() + o, ob.l.data() + o, ob.r.data() + o, kBlock, Params(kb.d, mt), 0.5f, 1.0f);
    }
    SND_CHECK(oa.l == ob.r && oa.r == ob.l);
  }
}

SND_TEST(Binaural, MedianPlaneIsMonoExact) {
  const BinauralDirection dirs[] = {{0, 0, 1, 2}, {0, 0, -1, 2}, {0, 1, 0, 2}, {0, -1, 0, 2}, {0, 0.6f, -0.8f, 0.3f},
                                    {-0.0f, -0.5f, 0.5f, 0.05f}};
  const Vec in = NoiseVec(8 * kBlock, 9);
  for (std::uint32_t q : {0u, 1u}) {
    for (const BinauralDirection& dir : dirs) {
      Kernel k(48000, q, dir);
      const Stereo o = RenderStatic(k, in, Params(k.d, dir));
      SND_CHECK(o.l == o.r);
    }
    // Moving inside the median plane.
    Kernel k(48000, q, dirs[0]);
    Stereo o(in.size());
    for (std::size_t b = 0; b < 8; ++b) {
      const double el = static_cast<double>(b) * 40.0;
      const BinauralDirection t{0.0f, static_cast<float>(std::sin(el * kPi / 180)), static_cast<float>(std::cos(el * kPi / 180)), 1.0f};
      k.Run(in.data() + b * kBlock, o.l.data() + b * kBlock, o.r.data() + b * kBlock, kBlock, Params(k.d, t));
    }
    SND_CHECK(o.l == o.r);
  }
}

SND_TEST(Binaural, PowerMatchesPanAtLowFrequency) {
  constexpr std::uint32_t rate = 48000;
  const Vec in = Sine(150.0, rate, rate / 2, 0.5);
  double worst = 0.0;
  for (int az = -180; az <= 180; az += 15) {
    const BinauralDirection dir = Dir(az);
    Kernel k(rate, 1, dir);
    const Stereo o = RenderStatic(k, in, Params(k.d, dir));
    const double al = Amp(o.l, 4096, 150.0, rate) / 0.5, ar = Amp(o.r, 4096, 150.0, rate) / 0.5;
    float gl = 0.0f, gr = 0.0f;
    StereoPanGains(std::sin(static_cast<float>(az * kPi / 180.0)), PanLaw::ConstantPower, &gl, &gr);
    const double db = 10.0 * std::log10((al * al + ar * ar) / (static_cast<double>(gl) * gl + static_cast<double>(gr) * gr));
    worst = std::max(worst, std::fabs(db));
    SND_CHECK_MSG(std::fabs(db) < 0.5, "az %d: %.3f dB", az, db);
  }
  snd::test::Note("150 Hz power vs constant-power pan: worst %.3f dB", worst);
}

SND_TEST(Binaural, RearShelf) {
  const double freqs[] = {300, 1000, 2000, 5000, 10000, 16000, 20000};
  for (std::uint32_t rate : {44100u, 48000u, 96000u}) {
    double prev = 1.0;
    for (double f : freqs) {
      double fl = 0, fr = 0, bl = 0, br = 0;
      MeasureEars(rate, 0, BinauralDirection{0, 0, 1, 2}, f, &fl, &fr);
      MeasureEars(rate, 0, BinauralDirection{0, 0, -1, 2}, f, &bl, &br);
      const double exp = DbAbs(ShelfH(0.5, kRearPole, rate, f));
      const double dl = bl - fl, dr = br - fr;
      const bool asserted = f == 300 || f == 5000 || f == 10000 || f == 16000;
      if (asserted) SND_CHECK_MSG(std::fabs(dl - exp) < 0.2 && std::fabs(dr - exp) < 0.2, "%g Hz rate %u: %.3f / %.3f vs %.3f", f, rate, dl, dr, exp);
      SND_CHECK_MSG(dl < prev + 0.01 && dl > -6.03, "%g Hz rate %u: %.3f not monotonic", f, rate, dl);
      prev = dl;
      if (rate == 48000) {
        snd::test::Note("rear shelf %5u Hz: measured %.2f dB, model %.2f dB", static_cast<unsigned>(f), dl, exp);
        if (f == 10000) SND_CHECK_MSG(std::fabs(dl + 4.29) < 0.3, "%.3f", dl);
        if (f == 300) SND_CHECK_MSG(std::fabs(dl) < 0.1, "%.3f", dl);
      }
    }
  }
}

SND_TEST(Binaural, PinnaMovesWithElevation) {
  constexpr std::uint32_t rate = 48000;
  Vec imp(512, 0.0f);
  imp[0] = 1.0f;
  double prev = 0.0;
  Stereo ref;
  for (int el = -30; el <= 60; el += 15) {
    const BinauralDirection dir = Dir(0.0, el);
    Kernel k(rate, 1, dir);
    const Stereo o = RenderStatic(k, imp, Params(k.d, dir));
    SND_CHECK(o.l == o.r);
    double best = 1e9, notch = 0.0;
    for (int bin = 400; bin <= 1600; ++bin) {  // 4 .. 16 kHz in 10 Hz steps
      const double f = 10.0 * bin;
      Cplx s = 0.0;
      for (std::size_t i = 0; i < o.l.size(); ++i) s += static_cast<double>(o.l[i]) * std::polar(1.0, -2.0 * kPi * f / rate * static_cast<double>(i));
      if (std::abs(s) < best) {
        best = std::abs(s);
        notch = f;
      }
    }
    snd::test::Note("pinna, elevation %+3d deg: deepest notch %.0f Hz (%.1f dB)", el, notch, dsptest::Db(best / kEar));
    if (el > -30) SND_CHECK_MSG(notch > prev, "elevation %d: notch %.0f <= %.0f", el, notch, prev);
    prev = notch;
    // Quality 0: no elevation dependence (front hemisphere: the rear shelf is flat for z >= 0).
    Kernel k0(rate, 0, dir);
    const Stereo o0 = RenderStatic(k0, imp, Params(k0.d, dir));
    if (el == -30) ref = o0;
    SND_CHECK(o0.l == ref.l && o0.r == ref.r);
  }
}

SND_TEST(Binaural, NearField) {
  constexpr std::uint32_t rate = 48000;
  const double expect = 6.0 * (1.0 / 0.2 - 1.0) / (1.0 / 0.175 - 1.0);
  for (double f : {200.0, 6000.0}) {
    double l2 = 0, r2 = 0, l02 = 0, r02 = 0;
    MeasureEars(rate, 0, BinauralDirection{1, 0, 0, 2.0f}, f, &l2, &r2);
    MeasureEars(rate, 0, BinauralDirection{1, 0, 0, 0.2f}, f, &l02, &r02);
    const double diff = (r02 - l02) - (r2 - l2);
    snd::test::Note("near field %4.0f Hz: ILD(0.2 m) - ILD(2 m) = %.3f dB (model %.3f)", f, diff, expect);
    SND_CHECK_MSG(std::fabs(diff - expect) < 0.1, "%g Hz: %.3f vs %.3f", f, diff, expect);
  }
  BinauralDesign d;
  BinauralDesignInit(&d, rate, 1);
  // d >= 1 m: no difference.
  const BinauralParams far = Params(d, BinauralDirection{0.6f, 0.0f, 0.8f, 2.0f});
  for (float dist : {1.0f, 1.5f, 10.0f, 1e9f}) SND_CHECK(SameParams(far, Params(d, BinauralDirection{0.6f, 0.0f, 0.8f, dist})));
  // d < a: lateral cues scale by d / a (x = 1 at d = a / 2 acts as xl = 0.5).
  BinauralDesign d0;
  BinauralDesignInit(&d0, rate, 0);
  const BinauralParams in = Params(d0, BinauralDirection{1.0f, 0.0f, 0.0f, static_cast<float>(kA / 2)});
  const double th = std::asin(0.5);
  const BinauralParams lat = Params(d0, BinauralDirection{0.5f, 0.0f, static_cast<float>(std::cos(th)), 2.0f});
  SND_CHECK_NEAR(in.ear[0].delay - in.ear[1].delay, WoodworthSeconds(th) * rate, 1e-4);
  for (int e = 0; e < 2; ++e) {
    SND_CHECK_NEAR(in.ear[e].b0, lat.ear[e].b0, 1e-6);
    SND_CHECK_NEAR(in.ear[e].b1, lat.ear[e].b1, 1e-6);
  }
  SND_CHECK_NEAR(dsptest::Db(static_cast<double>(in.ear[1].gain) / in.ear[0].gain), 6.0 * 0.5, 1e-4);  // full near field
  // d = 0 equals x = 0 exactly.
  for (std::uint32_t q : {0u, 1u}) {
    BinauralDesign dq;
    BinauralDesignInit(&dq, rate, q);
    const BinauralParams front = Params(dq, BinauralDirection{0, 0, 1, 0});
    SND_CHECK(SameParams(Params(dq, BinauralDirection{1, 0, 0, 0}), front));
    SND_CHECK(SameParams(Params(dq, BinauralDirection{-0.6f, 0, 0.8f, 0}), front));
    SND_CHECK(SameParams(Params(dq, BinauralDirection{0, 0, 1, -3.0f}), front));  // negative distance = 0
  }
}

SND_TEST(Binaural, MovingSourceHasNoClicks) {
  constexpr std::uint32_t rate = 48000;
  const std::size_t n = 2 * rate;
  const float slewLimit = kMaxDelaySlew * static_cast<float>(kBlock) + 1e-4f;
  const Vec noise = NoiseVec(n, 21, 0.5f);
  // Noise: HF energy of the 360 deg sweep vs the mean of 24 static positions (a sanity bound).
  double refHf = 0.0;
  for (int az = 0; az < 360; az += 15) {
    const BinauralDirection dir = Dir(az);
    Kernel kn(rate, 1, dir);
    const Vec z(noise.begin(), noise.begin() + rate / 4);
    const Stereo on = RenderStatic(kn, z, Params(kn.d, dir));
    refHf += (HfPower(on.l, 2400) + HfPower(on.r, 2400)) / 48.0;
  }
  // 360 deg sweep in 2 s, 256-frame blocks; the delay never moves faster than kMaxDelaySlew.
  const auto sweep = [&](const Vec& in, Stereo* o) {
    Kernel k(rate, 1, Dir(0));
    BinauralParams before = k.Current();
    for (std::size_t b = 0; b * kBlock < n; ++b) {
      const double az = 360.0 * static_cast<double>((b + 1) * kBlock) / static_cast<double>(n);
      const std::size_t at = b * kBlock;
      k.Run(in.data() + at, o->l.data() + at, o->r.data() + at, kBlock, Params(k.d, Dir(az)));
      const BinauralParams now = k.Current();
      for (int e = 0; e < 2; ++e) SND_CHECK(std::fabs(now.ear[e].delay - before.ear[e].delay) <= slewLimit);
      for (unsigned t = 0; t < kBinauralPinnaTaps; ++t) SND_CHECK(std::fabs(now.pinnaDelay[t] - before.pinnaDelay[t]) <= slewLimit);
      before = now;
    }
  };
  Stereo mn(n);
  sweep(noise, &mn);
  const double hf = (HfPower(mn.l, 2400) + HfPower(mn.r, 2400)) / 2.0;
  snd::test::Note("sweep, noise: HF > 18 kHz %.2f dB re static", 10.0 * std::log10(hf / refHf));
  SND_CHECK_MSG(hf <= refHf * std::pow(10.0, 0.3), "HF %.3g vs %.3g", hf, refHf);
  // Tones: the largest per-sample step of the moving source against the largest step of the
  // static source at 24 positions. A 1 kHz tone shows level steps; a 10 kHz tone also shows
  // delay jumps (half a period is 2.4 frames), which is what the slew limit prevents.
  for (double freq : {1000.0, 10000.0}) {
    const Vec sine = Sine(freq, rate, n, 0.5);
    double refStep = 0.0;
    for (int az = 0; az < 360; az += 15) {
      const BinauralDirection dir = Dir(az);
      Kernel ks(rate, 1, dir);
      const Vec s(sine.begin(), sine.begin() + rate / 4);
      const Stereo os = RenderStatic(ks, s, Params(ks.d, dir));
      refStep = std::max({refStep, MaxStep(os.l, 2400), MaxStep(os.r, 2400)});
    }
    Stereo ms(n);
    sweep(sine, &ms);
    const double step = std::max(MaxStep(ms.l, 2400), MaxStep(ms.r, 2400));
    // Teleport front -> +90 -> -90 (held about 0.5 s each): the delay glides.
    Kernel k(rate, 1, Dir(0));
    Stereo ot(282 * kBlock);  // about 1.5 s, whole blocks
    BinauralParams before = k.Current();
    std::uint32_t glide = 0;
    for (std::size_t b = 0; b * kBlock < ot.l.size(); ++b) {
      const double az = b * kBlock < rate / 2 ? 0.0 : (b * kBlock < rate ? 90.0 : -90.0);
      const std::size_t at = b * kBlock;
      k.Run(sine.data() + at, ot.l.data() + at, ot.r.data() + at, kBlock, Params(k.d, Dir(az)));
      const BinauralParams now = k.Current();
      for (int e = 0; e < 2; ++e) {
        SND_CHECK(std::fabs(now.ear[e].delay - before.ear[e].delay) <= slewLimit);
        if (now.ear[e].delay != before.ear[e].delay) ++glide;
      }
      before = now;
    }
    const double tstep = std::max(MaxStep(ot.l, 2400), MaxStep(ot.r, 2400));
    snd::test::Note("%5.0f Hz: static max step %.5f; sweep %.3fx, teleport %.3fx (%u ear-blocks of glide)", freq, refStep,
                    step / refStep, tstep / refStep, glide);
    SND_CHECK_MSG(step <= 1.1 * refStep, "%g Hz sweep step %.5f vs %.5f", freq, step, refStep);
    SND_CHECK_MSG(tstep <= 1.1 * refStep, "%g Hz teleport step %.5f vs %.5f", freq, tstep, refStep);
  }
}

// Pinna delays are slew-limited too: straight down -> straight up moves them by about 4.9 frames at
// 48 kHz, more than one 64-frame block may move (1.28 frames).
SND_TEST(Binaural, PinnaDelaySlew) {
  constexpr std::uint32_t rate = 48000, block = 64;
  const float limit = kMaxDelaySlew * static_cast<float>(block);
  Kernel k(rate, 1, BinauralDirection{0, -1, 0, 2});
  const BinauralParams up = Params(k.d, BinauralDirection{0, 1, 0, 2});
  const Vec in = NoiseVec(32 * block, 23);
  Stereo o(in.size());
  BinauralParams before = k.Current();
  std::uint32_t limited = 0;
  for (std::size_t b = 0; b < 32; ++b) {
    k.Run(in.data() + b * block, o.l.data() + b * block, o.r.data() + b * block, block, up);
    const BinauralParams now = k.Current();
    for (unsigned t = 0; t < kBinauralPinnaTaps; ++t) {
      const float moved = std::fabs(now.pinnaDelay[t] - before.pinnaDelay[t]);
      SND_CHECK_MSG(moved <= limit + 1e-4f, "block %zu tap %u moved %.4f", b, t, static_cast<double>(moved));
      if (moved >= limit - 1e-4f) ++limited;
    }
    before = now;
  }
  SND_CHECK_MSG(limited > 0, "no block reached the slew limit");
  SND_CHECK(SameParams(k.Current(), up));  // reached after the glide
}

// The kernel adds into `out`: a prefilled buffer ends as prefill + (result into zeros), bit-exact.
SND_TEST(Binaural, AccumulatesIntoOut) {
  const BinauralDirection dir = Dir(50.0, 10.0, 0.5);
  Kernel ka(48000, 1, dir), kb(48000, 1, dir);
  const Vec in = NoiseVec(4 * kBlock, 25), pre = NoiseVec(4 * kBlock, 26, 0.3f), pre2 = NoiseVec(4 * kBlock, 27, 0.3f);
  Stereo zero(in.size()), filled(in.size());
  filled.l = pre;
  filled.r = pre2;
  for (std::size_t b = 0; b < 4; ++b) {
    const std::size_t at = b * kBlock;
    const BinauralParams p = Params(ka.d, Dir(50.0 + 10.0 * static_cast<double>(b), 10.0, 0.5));
    ka.Run(in.data() + at, zero.l.data() + at, zero.r.data() + at, kBlock, p, 0.8f, 0.6f);
    kb.Run(in.data() + at, filled.l.data() + at, filled.r.data() + at, kBlock, p, 0.8f, 0.6f);
  }
  bool exact = true;
  for (std::size_t i = 0; i < in.size(); ++i) exact = exact && filled.l[i] == pre[i] + zero.l[i] && filled.r[i] == pre2[i] + zero.r[i];
  SND_CHECK(exact);
}

// The weighted multi-channel input equals one channel holding the premix (same float operations
// and order: 0 + w0 x0 + w1 x1 + ...), bit-exact; weights == nullptr means 1 each.
SND_TEST(Binaural, WeightedMixEqualsPremix) {
  constexpr std::uint32_t kN = 4 * kBlock;
  const Vec x0 = NoiseVec(kN, 33), x1 = Sine(700.0, 48000, kN, 0.6), x2 = NoiseVec(kN, 34, 0.2f);
  const float* ins[3] = {x0.data(), x1.data(), x2.data()};
  const float wsets[2][3] = {{0.7f, 0.0f, -0.4f}, {1.0f, 1.0f, 1.0f}};
  for (int set = 0; set < 2; ++set) {
    const float* w = wsets[set];
    Vec premix(kN);
    for (std::uint32_t i = 0; i < kN; ++i) {
      float m = 0.0f;
      m = m + w[0] * x0[i];
      m = m + w[1] * x1[i];
      m = m + w[2] * x2[i];
      premix[i] = m;
    }
    const BinauralDirection dir = Dir(-35.0, 5.0, 0.8);
    Kernel ka(48000, 1, dir), kb(48000, 1, dir);
    Stereo oa(kN), ob(kN);
    for (std::uint32_t b = 0; b < 4; ++b) {
      const std::uint32_t at = b * kBlock;
      const BinauralParams p = Params(ka.d, Dir(-35.0 + 20.0 * b, 5.0, 0.8));
      const float* bi[3] = {ins[0] + at, ins[1] + at, ins[2] + at};
      float* bo[2] = {oa.l.data() + at, oa.r.data() + at};
      {
        SND_RT_SCOPE();
        BinauralProcess(ka.mem.get(), ka.d, bi, set == 0 ? w : nullptr, 3, bo, kBlock, p, 1.0f, 1.0f, nullptr);
      }
      kb.Run(premix.data() + at, ob.l.data() + at, ob.r.data() + at, kBlock, p);
    }
    SND_CHECK_MSG(oa.l == ob.l && oa.r == ob.r, "weight set %d", set);
  }
}

SND_TEST(Binaural, BlockSplitInvariance) {
  constexpr std::uint32_t kN = 1024;
  const Vec a = NoiseVec(kN, 31), s = Sine(440.0, 48000, kN, 0.4);
  const float* ins[2] = {a.data(), s.data()};
  const float w[2] = {0.6f, 0.8f};
  for (int ramped = 0; ramped < 2; ++ramped) {
    const BinauralDirection d0 = Dir(90.0, 10.0, 0.5), d1 = ramped != 0 ? Dir(45.0, 30.0, 0.7) : d0;
    Kernel ka(48000, 1, d0), kb(48000, 1, d0);
    const BinauralParams p0 = Params(ka.d, d0), p1 = Params(ka.d, d1);
    const float g0 = 0.3f, g1 = ramped != 0 ? 0.9f : 0.3f;
    Stereo oa(kN), ob(kN);
    {
      float* outs[2] = {oa.l.data(), oa.r.data()};
      SND_RT_SCOPE();
      BinauralProcess(ka.mem.get(), ka.d, ins, w, 2, outs, kN, p1, g0, g1, nullptr);
    }
    std::uint32_t done = 0;
    for (std::uint32_t n : {256u, 100u, 1u, 155u, 512u}) {
      const float t = static_cast<float>(done + n) / static_cast<float>(kN);
      const BinauralParams pt = LerpParams(p0, p1, t);
      const float gs = g0 + (g1 - g0) * (static_cast<float>(done) / static_cast<float>(kN)), ge = g0 + (g1 - g0) * t;
      const float* bi[2] = {a.data() + done, s.data() + done};
      float* bo[2] = {ob.l.data() + done, ob.r.data() + done};
      SND_RT_SCOPE();
      BinauralProcess(kb.mem.get(), kb.d, bi, w, 2, bo, n, pt, gs, ge, nullptr);
      done += n;
    }
    const float diff = std::max(dsptest::MaxAbsDiff(oa.l.data(), ob.l.data(), kN), dsptest::MaxAbsDiff(oa.r.data(), ob.r.data(), kN));
    if (ramped == 0) SND_CHECK_MSG(diff == 0.0f, "constant: %g", static_cast<double>(diff));
    else SND_CHECK_MSG(diff < 2e-4f, "ramped: %g", static_cast<double>(diff));
  }
}

SND_TEST(Binaural, GainRampMatchesMixGainRamp) {
  const BinauralDirection dir = Dir(60.0, 20.0, 0.4);
  Kernel ka(48000, 1, dir), kb(48000, 1, dir);
  const BinauralParams p = Params(ka.d, dir);
  const Vec in = NoiseVec(4 * kBlock, 41);
  Stereo oa(in.size()), ob(in.size()), ref(in.size());
  for (std::size_t b = 0; b < 4; ++b) {
    const std::size_t at = b * kBlock;
    const float gs = 0.2f + 0.2f * static_cast<float>(b), ge = gs + 0.15f;
    ka.Run(in.data() + at, oa.l.data() + at, oa.r.data() + at, kBlock, p, gs, ge);
    kb.Run(in.data() + at, ob.l.data() + at, ob.r.data() + at, kBlock, p, 1.0f, 1.0f);
    MixGainRamp(ref.l.data() + at, ob.l.data() + at, kBlock, gs, ge);
    MixGainRamp(ref.r.data() + at, ob.r.data() + at, kBlock, gs, ge);
  }
  SND_CHECK(dsptest::MaxAbsDiff(oa.l.data(), ref.l.data(), static_cast<std::uint32_t>(in.size())) < 1e-6f);
  SND_CHECK(dsptest::MaxAbsDiff(oa.r.data(), ref.r.data(), static_cast<std::uint32_t>(in.size())) < 1e-6f);
}

SND_TEST(Binaural, SilenceClearsState) {
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(false);
  for (std::uint32_t rate : {48000u, 192000u}) {
    const BinauralDirection dir = Dir(100.0, 20.0, 0.3);
    Kernel k(rate, 1, dir);
    const BinauralParams p = Params(k.d, dir);
    const Vec in = NoiseVec(4096, 51, 0.5f);
    Stereo o(in.size());
    for (std::size_t i = 0; i < in.size(); i += kBlock) k.Run(in.data() + i, o.l.data() + i, o.r.data() + i, kBlock, p);
    // Exact zero once the rings have drained and both recursive states fell below the flush
    // floor (1e-15) from an amplitude of at most 4: the slowest pole sets the bound.
    const auto decay = [](float a1) { return static_cast<std::uint32_t>(std::ceil(std::log(1e-15 / 4.0) / std::log(std::fabs(static_cast<double>(a1))))); };
    const std::uint32_t bound = k.d.ringFrames + 64u + decay(k.d.shadowA1) + decay(k.d.rearA1);
    const std::uint32_t total = bound + 4096u;
    Vec zero(64, 0.0f);
    Stereo s(total + 64);
    std::uint32_t lastNonZero = 0;
    for (std::uint32_t i = 0; i < total; i += 64) {
      k.Run(zero.data(), s.l.data() + i, s.r.data() + i, 64, p);
      SND_CHECK(!HasDenormal(s.l.data() + i, 64) && !HasDenormal(s.r.data() + i, 64));
      for (std::uint32_t j = 0; j < 64; ++j)
        if (s.l[i + j] != 0.0f || s.r[i + j] != 0.0f) lastNonZero = i + j;
    }
    snd::test::Note("silence at %u Hz: last non-zero output %u frames after the input stopped (bound %u)", rate, lastNonZero, bound);
    SND_CHECK_MSG(lastNonZero < bound, "rate %u: %u >= %u", rate, lastNonZero, bound);
  }
  snd::platform::RestoreFpControl(saved);
}

SND_TEST(Binaural, NonFiniteInputRecovers) {
  const BinauralDirection dir = Dir(60.0, 0.0, 1.0);
  for (std::uint32_t q : {0u, 1u}) {
    Kernel k(48000, q, dir);
    const BinauralParams p = Params(k.d, dir);
    Vec in = NoiseVec(8 * kBlock, 61);
    in[kBlock + 10] = std::nanf("");
    in[kBlock + 50] = INFINITY;
    in[kBlock + 51] = -INFINITY;
    Stereo o(in.size());
    k.Run(in.data(), o.l.data(), o.r.data(), kBlock, p);
    k.Run(in.data() + kBlock, o.l.data() + kBlock, o.r.data() + kBlock, kBlock, p);
    Kernel fresh(48000, q, k.Current());
    Stereo of(in.size());
    for (std::size_t b = 2; b < 8; ++b) {
      const std::size_t at = b * kBlock;
      k.Run(in.data() + at, o.l.data() + at, o.r.data() + at, kBlock, p);
      fresh.Run(in.data() + at, of.l.data() + at, of.r.data() + at, kBlock, p);
    }
    SND_CHECK(!HasNonFinite(o.l.data() + 2 * kBlock, 6 * kBlock) && !HasNonFinite(o.r.data() + 2 * kBlock, 6 * kBlock));
    const std::size_t from = 2 * kBlock;
    SND_CHECK(std::equal(o.l.begin() + from, o.l.end(), of.l.begin() + from) &&
              std::equal(o.r.begin() + from, o.r.end(), of.r.begin() + from));
    // Non-finite targets keep the current values.
    BinauralParams bad = p;
    bad.ear[0].delay = std::nanf("");
    bad.ear[1].b0 = INFINITY;
    bad.pinnaDelay[2] = -INFINITY;
    Stereo ob(kBlock);
    k.Run(in.data(), ob.l.data(), ob.r.data(), kBlock, bad);
    SND_CHECK(!HasNonFinite(ob.l.data(), kBlock) && !HasNonFinite(ob.r.data(), kBlock));
    SND_CHECK(SameParams(k.Current(), p));
  }
}

SND_TEST(Binaural, ResetOnDirtyMemory) {
  const BinauralDirection dir = Dir(-70.0, 30.0, 0.6);
  Kernel dirty(48000, 1, dir, 0xFF), clean(48000, 1, dir, 0);
  const Vec in = NoiseVec(8 * kBlock, 71);
  const Stereo a = RenderStatic(dirty, in, Params(dirty.d, Dir(20.0)));
  const Stereo b = RenderStatic(clean, in, Params(clean.d, Dir(20.0)));
  SND_CHECK(a.l == b.l && a.r == b.r);
  SND_CHECK(!HasNonFinite(a.l.data(), static_cast<std::uint32_t>(a.l.size())));
}

SND_TEST(Binaural, StateBytes) {
  SND_CHECK_EQ(BinauralStateBytes(48000), std::size_t{640});
  for (std::uint32_t rate : {8000u, 11025u, 16000u, 22050u, 32000u, 44100u, 48000u, 88200u, 96000u, 176400u, 192000u}) {
    const std::size_t bytes = BinauralStateBytes(rate);
    SND_CHECK(bytes % 64 == 0);
    if (rate == 44100 || rate == 48000 || rate == 96000 || rate == 192000)
      snd::test::Note("BinauralStateBytes(%u) = %zu (ring %u frames)", rate, bytes, BinauralRingFrames(rate));
    constexpr std::size_t kGuard = 256;
    dsptest::AlignedMem mem(bytes + 2 * kGuard, 0xA5);
    auto* base = static_cast<unsigned char*>(mem.get());
    void* state = base + kGuard;
    std::memset(state, 0xFF, bytes);
    BinauralDesign d;
    BinauralDesignInit(&d, rate, 1);
    dsptest::Noise rnd(rate);
    BinauralReset(state, bytes, d, Params(d, Dir(0)));
    Vec in(4096), l(4096), r(4096);
    for (auto& x : in) x = rnd.Next(1.0f);
    for (std::uint32_t frames : {1u, 7u, 64u, 256u, 4096u}) {
      for (int k = 0; k < 6; ++k) {
        const BinauralDirection t{rnd.Next(1.0f), rnd.Next(1.0f), rnd.Next(1.0f), std::fabs(rnd.Next(3.0f))};
        const float* ins[1] = {in.data()};
        float* outs[2] = {l.data(), r.data()};
        BinauralProcess(state, d, ins, nullptr, 1, outs, frames, Params(d, t), 1.0f, 1.0f, nullptr);
        // Extreme (but finite) delays straight from the caller are clamped to the ring.
        BinauralParams wild = Params(d, t);
        wild.ear[0].delay = 1e9f;
        wild.pinnaDelay[0] = 1e9f;
        BinauralProcess(state, d, ins, nullptr, 1, outs, frames, wild, 1.0f, 1.0f, nullptr);
      }
    }
    bool intact = true;
    for (std::size_t i = 0; i < kGuard; ++i) intact = intact && base[i] == 0xA5 && base[kGuard + bytes + i] == 0xA5;
    SND_CHECK_MSG(intact, "rate %u wrote outside its state", rate);
    SND_CHECK(!HasNonFinite(l.data(), 4096) && !HasNonFinite(r.data(), 4096));
    // A too small state is unusable: Process adds nothing.
    BinauralReset(state, bytes - 64, d, Params(d, Dir(0)));
    std::fill(l.begin(), l.end(), 0.0f);
    const float* ins[1] = {in.data()};
    float* outs[2] = {l.data(), r.data()};
    BinauralProcess(state, d, ins, nullptr, 1, outs, 256, Params(d, Dir(0)), 1.0f, 1.0f, nullptr);
    SND_CHECK(dsptest::Rms(l.data(), 256) == 0.0);
  }
}

SND_TEST(Binaural, LagrangeResponse) {
  constexpr std::uint32_t rate = 48000;
  BinauralDesign d;
  BinauralDesignInit(&d, rate, 0);
  const auto manual = [&d](float delay) {
    BinauralParams p{};
    for (int e = 0; e < 2; ++e) p.ear[e] = BinauralEar{delay, 1.0f, d.shadowA1, 1.0f};  // b1 == a1: identity shelf
    p.rearB0 = 1.0f;
    p.rearB1 = d.rearA1;
    return p;
  };
  SND_CHECK_NEAR(std::abs(LagrangeH(1.5, rate, rate / 4.0)), 0.884, 0.001);
  {
    Kernel k(rate, 0, manual(1.5f));
    const Vec in = Sine(rate / 4.0, rate, 8192, 0.5);
    const Stereo o = RenderStatic(k, in, manual(1.5f));
    const double h = Amp(o.l, 1024, rate / 4.0, rate) / 0.5;
    snd::test::Note("Lagrange, delay 1.5: |H(fs/4)| = %.4f", h);
    SND_CHECK_NEAR(h, 0.884, 0.001);
  }
  for (float dl : {1.0f, 2.0f, 3.0f, 7.0f, 20.0f}) {
    Kernel k(rate, 0, manual(dl));
    const Vec in = NoiseVec(1024, 81);
    const Stereo o = RenderStatic(k, in, manual(dl));
    const auto n = static_cast<std::size_t>(dl);
    bool exact = true;
    for (std::size_t i = n; i < in.size(); ++i) exact = exact && o.l[i] == in[i - n] && o.r[i] == in[i - n];
    SND_CHECK_MSG(exact, "delay %g is not an exact copy", static_cast<double>(dl));
  }
}

SND_TEST(Binaural, DegenerateDirection) {
  BinauralDesign d;
  BinauralDesignInit(&d, 48000, 1);
  const BinauralParams front = Params(d, BinauralDirection{0, 0, 1, 2});
  const float nan = std::nanf("");
  SND_CHECK(SameParams(Params(d, BinauralDirection{0, 0, 0, 2}), front));
  SND_CHECK(SameParams(Params(d, BinauralDirection{nan, 0, 1, 2}), front));
  SND_CHECK(SameParams(Params(d, BinauralDirection{1, nan, 0, 2}), front));
  SND_CHECK(SameParams(Params(d, BinauralDirection{INFINITY, 0, 0, 2}), front));
  SND_CHECK(SameParams(Params(d, BinauralDirection{2, 0, 0, 2}), Params(d, BinauralDirection{1, 0, 0, 2})));
  SND_CHECK(SameParams(Params(d, BinauralDirection{1e30f, 0, 0, 2}), Params(d, BinauralDirection{1, 0, 0, 2})));
  const BinauralParams a = Params(d, BinauralDirection{0.5f, 0, 0.5f, 2}), b = Params(d, BinauralDirection{0.70710678f, 0, 0.70710678f, 2});
  const auto* pa = reinterpret_cast<const float*>(&a);
  const auto* pb = reinterpret_cast<const float*>(&b);
  for (std::size_t i = 0; i < sizeof(BinauralParams) / sizeof(float); ++i) SND_CHECK_NEAR(pa[i], pb[i], 1e-5);
  const BinauralDirection odd[] = {{1, 0, 0, nan}, {1, 0, 0, INFINITY}, {1, 0, 0, -INFINITY}, {1e-30f, 1e-30f, -1e-30f, 1e-30f},
                                   {1e-7f, 0, -1, 2}, {0, 1, 0, 1e9f}, {-1e-38f, 0, 0, 0.5f}};
  for (const BinauralDirection& dir : odd) {
    const BinauralParams p = Params(d, dir);
    const auto* f = reinterpret_cast<const float*>(&p);
    bool finite = true;
    for (std::size_t i = 0; i < sizeof(BinauralParams) / sizeof(float); ++i) finite = finite && std::isfinite(f[i]);
    SND_CHECK(finite);
  }
  // NaN distance = 1 m; exactly behind with float noise in x: no ear flip beyond the noise.
  SND_CHECK(SameParams(Params(d, BinauralDirection{1, 0, 0, nan}), Params(d, BinauralDirection{1, 0, 0, 1})));
  const BinauralParams back = Params(d, BinauralDirection{1e-7f, 0, -1, 2});
  SND_CHECK(std::fabs(back.ear[0].delay - back.ear[1].delay) < 1e-4f);
}

SND_TEST(Binaural, RtSafe) {
  BinauralDesign d;
  BinauralDesignInit(&d, 48000, 1);
  dsptest::AlignedMem mem(BinauralStateBytes(48000), dsptest::kDirty);
  Vec in(kBlock, 0.25f), l(kBlock), r(kBlock);
  const float* ins[1] = {in.data()};
  const float w[1] = {1.0f};
  float* outs[2] = {l.data(), r.data()};
  float last[2];
  SND_RT_SCOPE();
  BinauralParams p;
  ComputeBinauralParams(d, BinauralDirection{0.3f, 0.2f, -0.9f, 0.4f}, &p);
  BinauralReset(mem.get(), mem.size(), d, p);
  ComputeBinauralParams(d, BinauralDirection{-0.9f, 0.1f, 0.2f, 3.0f}, &p);
  BinauralProcess(mem.get(), d, ins, w, 1, outs, kBlock, p, 0.0f, 1.0f, last);
  SND_CHECK(last[0] == l[kBlock - 1] && last[1] == r[kBlock - 1]);
}

SND_TEST(Binaural, Golden) {
  constexpr std::uint32_t rate = 48000;
  struct Case {
    const char* name;
    double az0, el0, az1;
    std::uint32_t frames;
  };
  const Case cases[] = {{"binaural_front", 0, 0, 0, 2048},
                        {"binaural_right90", 90, 0, 90, 2048},
                        {"binaural_rear", 180, 0, 180, 2048},
                        {"binaural_up45", 0, 45, 0, 2048},
                        {"binaural_sweep", 0, 0, 360, 8192}};
  for (const Case& c : cases) {
    Kernel k(rate, 1, Dir(c.az0, c.el0, 1.5));
    dsptest::Audio in(1, c.frames), out(2, c.frames);
    out.Zero();
    dsptest::Noise nz(3);
    for (std::uint32_t i = 0; i < c.frames; ++i) {
      const double t = static_cast<double>(i) / rate;
      float v = 0.3f * static_cast<float>(std::sin(2 * kPi * 330.0 * t)) + 0.2f * static_cast<float>(std::sin(2 * kPi * 5100.0 * t));
      if (i < 1500) v += nz.Next(0.4f);
      in.ch(0)[i] = v;
    }
    for (std::uint32_t b = 0; b * kBlock < c.frames; ++b) {
      const double az = c.az0 + (c.az1 - c.az0) * static_cast<double>((b + 1) * kBlock) / c.frames;
      k.Run(in.ch(0) + b * kBlock, out.ch(0) + b * kBlock, out.ch(1) + b * kBlock, kBlock, Params(k.d, Dir(az, c.el0, 1.5)));
    }
    snd::test::GoldenTolerance tol;
    tol.maxAbs = 2e-4f;
    tol.maxRms = 2e-5f;
    SND_CHECK_GOLDEN(c.name, dsptest::ToBuffer(out, c.frames, rate), tol);
  }
}

SND_TEST(Binaural, SpeakerAzimuth) {
  struct Row {
    SpeakerLayout layout;
    std::uint32_t channels;
    float deg[8];  // 1000 = LFE
  };
  const Row rows[] = {{SpeakerLayout::Mono, 1, {0}},
                      {SpeakerLayout::Stereo, 2, {-30, 30}},
                      {SpeakerLayout::Quad, 4, {-45, 45, -135, 135}},
                      {SpeakerLayout::Surround51, 6, {-30, 30, 0, 1000, -110, 110}},
                      {SpeakerLayout::Surround71, 8, {-30, 30, 0, 1000, -150, 150, -90, 90}}};
  for (const Row& row : rows) {
    for (std::uint32_t c = 0; c < 9; ++c) {
      float rad = 123.0f;
      const bool ok = SpeakerAzimuth(row.layout, c, &rad);
      if (c >= row.channels || row.deg[c] == 1000.0f) {
        SND_CHECK(!ok && rad == 123.0f);
        continue;
      }
      SND_REQUIRE(ok);
      SND_CHECK_NEAR(rad, row.deg[c] * kPi / 180.0, 1e-6);
      // Same table as the panner: a point source at that azimuth lands on that channel only.
      float g[8] = {};
      ComputePanGains(row.layout, rad, 0.0f, g);
      if (row.layout != SpeakerLayout::Stereo) SND_CHECK_NEAR(g[c], 1.0f, 1e-5);
    }
  }
  float rad = 0.0f;
  SND_CHECK(!SpeakerAzimuth(static_cast<SpeakerLayout>(5), 0, &rad));
  SND_CHECK(!SpeakerAzimuth(SpeakerLayout::Stereo, 0, nullptr));
}

// CPU per voice-block (Release numbers are the meaningful ones). No assertion.
SND_TEST(Binaural, Cost) {
  constexpr std::uint32_t rate = 48000;
#ifdef NDEBUG
  const int blocks = 400;
#else
  const int blocks = 40;
#endif
  const Vec a = NoiseVec(kBlock, 91), b = NoiseVec(kBlock, 92);
  Vec l(kBlock), r(kBlock);
  const float* ins[2] = {a.data(), b.data()};
  const float w[2] = {0.7f, 0.7f};
  float* outs[2] = {l.data(), r.data()};
  for (std::uint32_t q : {0u, 1u}) {
    for (std::uint32_t ch : {1u, 2u}) {
      Kernel k(rate, q, Dir(30.0));
      double worst = 0.0, total = 0.0;
      for (int i = 0; i < blocks; ++i) {
        const BinauralParams p = Params(k.d, Dir(30.0 + 0.5 * i, 10.0, 1.0));  // moving: every ramp active
        const auto t0 = std::chrono::steady_clock::now();
        BinauralProcess(k.mem.get(), k.d, ins, w, ch, outs, kBlock, p, 1.0f, 1.0f, nullptr);
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
        total += us;
        worst = std::max(worst, us);
      }
      const double mean = total / blocks;
      snd::test::Note("binaural quality %u, %u-ch input, %u frames at %u Hz: %.2f us per voice-block (worst %.2f), "
                      "%.3f %% of the block (%.0f us), path %s, state %zu bytes",
                      q, ch, kBlock, rate, mean, worst, 100.0 * mean / (1e6 * kBlock / rate), 1e6 * kBlock / rate,
                      snd::simd::kPathName, BinauralStateBytes(rate));
    }
  }
}
