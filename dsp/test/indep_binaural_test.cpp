// Independent tests of the parametric binaural kernel (binaural.hpp, FINAL F8 /
// seam S10, brief WP-04), written from the specification and not from the
// implementation. Every expected value is recomputed here, in double, from the
// formulas of the brief (Woodworth ITD on the lateral angle, the normalised
// head-shadow shelf, the rear shelf, the pinna delays, the near-field ILD, the
// 3rd-order Lagrange taps, the D-26 ramps); nothing is pasted from a run of the
// kernel except the cross-build checksum of BitExactChecksumAcrossBuilds, which
// only proves that every build produces the same bits.
//
// Reference numbers quoted from the brief were re-derived with an independent
// python/numpy script before this file was written (same formulas):
//   head shadow at 90 deg, 48 kHz: near +0.60 / far -0.09 dB at 200 Hz (ILD 0.70),
//   near +8.30 / far -7.68 dB at 6 kHz (ILD 15.98); 44.1 kHz 16.00, 96 kHz 15.90.
//   rear shelf (alpha 0.5, 5 kHz pole), 48 kHz: -0.01 / -2.04 / -4.29 / -5.56 dB
//   at 300 Hz / 5 / 10 / 16 kHz. Lagrange D = 1.5: |H(fs/4)| = 0.88388.
//   near-field ILD at d = 0.2 m, 90 deg: 6 (1/0.2 - 1) / (1/0.175 - 1) = 5.0909 dB.
//   ring frames: 8 kHz 16, 48 kHz 64, 192 kHz 256.
// Header-only additions over the brief that are used here: the bilinear pole
// guard kMaxPoleFraction (0.9 pi), "distance NaN = 1 m, negative = 0",
// BinauralRingFrames, BinauralCurrentParams, "bytes too small -> adds nothing".
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "dsp_test_util.hpp"
#include "snd/dsp/binaural.hpp"
#include "snd/dsp/kernels.hpp"
#include "snd/dsp/pan.hpp"
#include "snd/internal/rt_check.hpp"
#include "snd/test/test.hpp"

using namespace snd::dsp;

namespace {

constexpr double kPi = dsptest::kPi;
constexpr double kDeg = kPi / 180.0;
constexpr std::uint32_t kPre = 64;
constexpr std::uint32_t kPost = 256;
constexpr std::uint8_t kGuardByte = 0xA5;
constexpr float kSentinel = -4321.5f;
constexpr std::uint32_t kOutGuard = 16;  // floats after every output buffer
const std::uint32_t kAllRates[] = {8000u, 11025u, 16000u, 22050u, 32000u, 44100u,
                                   48000u, 88200u, 96000u, 176400u, 192000u};

// ---------------------------------------------------------------- reference model (brief, in double)

struct Dir {
  double x, y, z, d;
};

Dir FromAngles(double azDeg, double elDeg, double dist = 1.0) {
  const double az = azDeg * kDeg, el = elDeg * kDeg;
  return {std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az), dist};
}

// Digital half-angle tangent of a prewarped bilinear pole (pole guard 0.9 pi, header).
double ShelfT(double poleRadPerSec, double rate) {
  double wd = poleRadPerSec / rate;
  if (wd > kMaxPoleFraction * kPi) wd = kMaxPoleFraction * kPi;
  return std::tan(wd / 2.0);
}
// b0 = (alpha K + beta) / (K + beta) etc. with K = beta / t  ->  divided through by K.
struct Shelf {
  double b0, b1, a1;
};
Shelf ShelfCoeffs(double alpha, double t) { return {(alpha + t) / (1.0 + t), (t - alpha) / (1.0 + t), (t - 1.0) / (1.0 + t)}; }

double AlphaRaw(double te) { return 1.05 + 0.95 * std::cos(1.2 * te); }
double AlphaN(double te) { return std::clamp(AlphaRaw(te) / AlphaRaw(kPi / 2.0), 0.05, 3.0); }

struct Ref {
  double delay[2], b0[2], b1[2], gain[2];
  double rearB0, rearB1;
  double pinna[kBinauralPinnaTaps];
  double shadowA1, rearA1;
  double xl;
};

constexpr double kA = 0.0875, kC = 343.0;

Ref Expected(std::uint32_t rate, std::uint32_t quality, Dir dir) {
  Ref r{};
  // the kernel receives floats
  double x = static_cast<float>(dir.x), y = static_cast<float>(dir.y), z = static_cast<float>(dir.z),
         d = static_cast<float>(dir.d);
  const double n = std::sqrt(x * x + y * y + z * z);
  if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(n) || n == 0.0) {
    x = 0.0, y = 0.0, z = 1.0;
  } else {
    x /= n, y /= n, z /= n;
  }
  if (std::isnan(d)) d = 1.0;
  if (d < 0.0) d = 0.0;
  const double k = std::min(1.0, d / kA);
  const double xl = x * k;
  r.xl = xl;
  // ITD
  const double thl = std::asin(std::clamp(std::fabs(xl), 0.0, 1.0));
  const double itd = kA / kC * (thl + std::sin(thl)) * rate;
  r.delay[0] = r.delay[1] = 1.0;
  if (xl > 0.0) r.delay[0] += itd;
  if (xl < 0.0) r.delay[1] += itd;
  // head shadow
  const double ts = ShelfT(2.0 * kC / kA, rate);
  for (int e = 0; e < 2; ++e) {
    const double s = e == 1 ? xl : -xl;
    const Shelf sh = ShelfCoeffs(AlphaN(std::acos(std::clamp(s, -1.0, 1.0))), ts);
    r.b0[e] = sh.b0, r.b1[e] = sh.b1;
    r.shadowA1 = sh.a1;
  }
  // rear shelf
  const double ar = 1.0 - (1.0 - 0.5) * std::max(0.0, -z);
  const Shelf rs = ShelfCoeffs(ar, ShelfT(2.0 * kPi * 5000.0, rate));
  r.rearB0 = rs.b0, r.rearB1 = rs.b1, r.rearA1 = rs.a1;
  // pinna
  static const double A[5] = {1, 5, 5, 5, 5}, B[5] = {2, 4, 7, 11, 13}, D[5] = {0.85, 0.35, 0.35, 0.35, 0.35};
  const double thp = std::atan2(xl, std::fabs(z));
  const double phi = std::asin(std::clamp(y, -1.0, 1.0));
  for (unsigned i = 0; i < kBinauralPinnaTaps; ++i) {
    const double tau = std::min(4.5e-4, (A[i] * std::cos(thp / 2.0) * std::sin(D[i] * (kPi / 2.0 - phi)) + B[i]) / 44100.0);
    r.pinna[i] = quality == 0 ? 0.0 : tau * rate;
  }
  // near-field ILD and output gain
  const double nf = std::clamp((1.0 / d - 1.0) / (1.0 / 0.175 - 1.0), 0.0, 1.0);
  const double ild = std::fabs(xl) == 0.0 ? 0.0 : 6.0 * std::fabs(xl) * nf;
  const int nearEar = xl > 0.0 ? 1 : 0;
  r.gain[0] = r.gain[1] = static_cast<double>(kEarGain);
  if (xl != 0.0) {
    r.gain[nearEar] *= std::pow(10.0, ild / 40.0);
    r.gain[1 - nearEar] *= std::pow(10.0, -ild / 40.0);
  }
  return r;
}

// 3rd-order Lagrange taps of the brief for u in [1, 2): taps at delays base .. base + 3.
void LagrangeTaps(double u, double h[4]) {
  h[0] = -(u - 1.0) * (u - 2.0) * (u - 3.0) / 6.0;
  h[1] = u * (u - 2.0) * (u - 3.0) / 2.0;
  h[2] = -u * (u - 1.0) * (u - 3.0) / 2.0;
  h[3] = u * (u - 1.0) * (u - 2.0) / 6.0;
}
double LagrangeMag(double delay, double w) {
  const double base = std::floor(delay) - 1.0;
  double h[4];
  LagrangeTaps(delay - base, h);
  std::complex<double> s = 0.0;
  for (int k = 0; k < 4; ++k) s += h[k] * std::polar(1.0, -w * k);
  return std::abs(s);
}
double ShelfMag(double b0, double b1, double a1, double w) {
  const std::complex<double> z1 = std::polar(1.0, -w);
  return std::abs((b0 + b1 * z1) / (1.0 + a1 * z1));
}
// Analytic magnitude of one ear at quality 0 (static parameters).
double EarMag(const Ref& r, int e, double f, double rate) {
  const double w = 2.0 * kPi * f / rate;
  return r.gain[e] * LagrangeMag(r.delay[e], w) * ShelfMag(r.b0[e], r.b1[e], r.shadowA1, w) *
         ShelfMag(r.rearB0, r.rearB1, r.rearA1, w);
}

// ---------------------------------------------------------------- kernel harness

struct Kern {
  BinauralDesign d{};
  std::size_t bytes = 0;
  dsptest::AlignedMem mem;
  Kern(std::uint32_t rate, std::uint32_t quality, int fill = dsptest::kDirty) {
    BinauralDesignInit(&d, rate, quality);
    bytes = BinauralStateBytes(rate);
    mem.Reset(kPre + bytes + kPost, fill);
    auto* p = static_cast<std::uint8_t*>(mem.get());
    std::memset(p, kGuardByte, kPre);
    std::memset(p + kPre + bytes, kGuardByte, kPost);
  }
  void* st() const { return static_cast<std::uint8_t*>(mem.get()) + kPre; }
  bool GuardsOk() const {
    const auto* p = static_cast<const std::uint8_t*>(mem.get());
    for (std::uint32_t i = 0; i < kPre; ++i)
      if (p[i] != kGuardByte) return false;
    for (std::uint32_t i = 0; i < kPost; ++i)
      if (p[kPre + bytes + i] != kGuardByte) return false;
    return true;
  }
  void Reset(const BinauralParams& p) const {
    SND_RT_SCOPE();
    BinauralReset(st(), bytes, d, p);
  }
  BinauralParams Current() const {
    BinauralParams p{};
    const bool ok = BinauralCurrentParams(st(), &p);
    if (!ok) p.ear[0].delay = std::numeric_limits<float>::quiet_NaN();
    return p;
  }
};

BinauralParams Params(const BinauralDesign& d, double x, double y, double z, double dist) {
  BinauralParams p;
  std::memset(&p, 0x7F, sizeof(p));
  const BinauralDirection dir{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), static_cast<float>(dist)};
  SND_RT_SCOPE();
  ComputeBinauralParams(d, dir, &p);
  return p;
}
BinauralParams Params(const BinauralDesign& d, const Dir& v) { return Params(d, v.x, v.y, v.z, v.d); }

void Process(const Kern& k, const float* mono, float* l, float* r, std::uint32_t frames, const BinauralParams& t,
             float g0 = 1.0f, float g1 = 1.0f, float* last = nullptr) {
  const float* in[1] = {mono};
  float* out[2] = {l, r};
  SND_RT_SCOPE();
  BinauralProcess(k.st(), k.d, in, nullptr, 1, out, frames, t, g0, g1, last);
}

bool SameBits(const void* a, const void* b, std::size_t n) { return std::memcmp(a, b, n) == 0; }
bool SameEar(const BinauralEar& a, const BinauralEar& b) { return SameBits(&a, &b, sizeof(a)); }

std::vector<float> NoiseVec(std::uint32_t n, std::uint32_t seed, float amp = 1.0f) {
  dsptest::Noise nz(seed);
  std::vector<float> v(n);
  for (float& s : v) s = nz.Next(amp);
  return v;
}
std::vector<float> Sine(std::uint32_t n, double f, double rate, float amp) {
  std::vector<float> v(n);
  for (std::uint32_t i = 0; i < n; ++i) v[i] = amp * static_cast<float>(std::sin(2.0 * kPi * f * i / rate));
  return v;
}
bool AllFinite(const float* x, std::size_t n) {
  for (std::size_t i = 0; i < n; ++i)
    if (!std::isfinite(x[i])) return false;
  return true;
}
// Uniform in [lo, hi) from the deterministic noise source.
double Uni(dsptest::Noise& nz, double lo, double hi) { return lo + (hi - lo) * (0.5 + 0.5 * static_cast<double>(nz.Next())); }
Dir RandomDir(dsptest::Noise& nz) {
  return {Uni(nz, -1, 1), Uni(nz, -1, 1), Uni(nz, -1, 1), Uni(nz, 0.0, 3.0)};
}

// Steady-state amplitude of each ear for a sine of frequency f (static params, quality d.quality).
void MeasureEars(std::uint32_t rate, std::uint32_t quality, const BinauralParams& p, double f, double amp[2]) {
  Kern k(rate, quality);
  k.Reset(p);
  const std::uint32_t settle = 4096, n = 16384;
  const std::vector<float> s = Sine(settle + n, f, rate, 0.5f);
  std::vector<float> l(settle + n, 0.0f), r(settle + n, 0.0f);
  Process(k, s.data(), l.data(), r.data(), settle + n, p);
  amp[0] = dsptest::ToneAmplitude(l.data() + settle, n, f, rate) / 0.5;
  amp[1] = dsptest::ToneAmplitude(r.data() + settle, n, f, rate) / 0.5;
}

// Impulse response of each ear (static params).
void ImpulseResponse(const Kern& k, const BinauralParams& p, std::uint32_t n, std::vector<float>* l, std::vector<float>* r) {
  k.Reset(p);
  std::vector<float> x(n, 0.0f);
  x[0] = 1.0f;
  l->assign(n, 0.0f);
  r->assign(n, 0.0f);
  Process(k, x.data(), l->data(), r->data(), n, p);
}

// Params of an "identity" path: integer delays, flat shelves (b1 = a1, b0 = 1), unit gain.
BinauralParams FlatParams(const BinauralDesign& d, float delayL, float delayR) {
  BinauralParams p{};
  p.ear[0] = {delayL, 1.0f, d.shadowA1, 1.0f};
  p.ear[1] = {delayR, 1.0f, d.shadowA1, 1.0f};
  p.rearB0 = 1.0f;
  p.rearB1 = d.rearA1;
  return p;
}

std::uint64_t Fnv(const float* x, std::size_t n, std::uint64_t h) {
  for (std::size_t i = 0; i < n; ++i) {
    std::uint32_t b;
    std::memcpy(&b, &x[i], 4);
    for (int k = 0; k < 4; ++k) {
      h ^= (b >> (8 * k)) & 0xFFu;
      h *= 1099511628211ull;
    }
  }
  return h;
}

}  // namespace

// ================================================================ parameters

// Every field of ComputeBinauralParams against the brief's model, recomputed in
// double: Woodworth ITD on the lateral angle, normalised head-shadow b0/b1 per
// ear, rear shelf, pinna delays (quality 1) or 0 (quality 0), near-field ILD and
// kEarGain; design a1 of both shelves. Grid: 11 rates, azimuth 15 deg steps,
// elevation 30 deg steps, distances from 0 (centre) through the head radius,
// 2a, 1 m to 1e9 m.
SND_TEST(IndepBinaural, ParamsMatchBriefModel) {
  const double dists[] = {0.0, 0.03, 0.0875, 0.1, 0.175, 0.2, 0.5, 0.99, 1.0, 2.0, 1e9};
  int bad = 0;
  double worstDelay = 0.0, worstCoef = 0.0, worstGain = 0.0;
  for (std::uint32_t rate : kAllRates) {
    for (std::uint32_t q : {0u, 1u}) {
      BinauralDesign d{};
      BinauralDesignInit(&d, rate, q);
      const Ref r0 = Expected(rate, q, {0, 0, 1, 1});
      if (d.sampleRate != rate || std::fabs(d.shadowA1 - r0.shadowA1) > 2e-7 || std::fabs(d.rearA1 - r0.rearA1) > 2e-7) {
        if (bad++ < 5) snd::test::Note("design %u q%u: a1 %.9f/%.9f rear %.9f/%.9f", rate, q, d.shadowA1, r0.shadowA1, d.rearA1, r0.rearA1);
      }
      for (int az = -180; az < 180; az += 15) {
        for (int el = -90; el <= 90; el += 30) {
          for (double dist : dists) {
            const Dir v = FromAngles(az, el, dist);
            const Ref e = Expected(rate, q, v);
            const BinauralParams p = Params(d, v);
            double ed = 0, ec = 0, eg = 0;
            for (int ear = 0; ear < 2; ++ear) {
              ed = std::max(ed, std::fabs(p.ear[ear].delay - e.delay[ear]));
              ec = std::max({ec, std::fabs(p.ear[ear].b0 - e.b0[ear]), std::fabs(p.ear[ear].b1 - e.b1[ear])});
              eg = std::max(eg, std::fabs(p.ear[ear].gain / e.gain[ear] - 1.0));
            }
            ec = std::max({ec, std::fabs(p.rearB0 - e.rearB0), std::fabs(p.rearB1 - e.rearB1)});
            for (unsigned i = 0; i < kBinauralPinnaTaps; ++i) ed = std::max(ed, std::fabs(p.pinnaDelay[i] - e.pinna[i]));
            worstDelay = std::max(worstDelay, ed), worstCoef = std::max(worstCoef, ec), worstGain = std::max(worstGain, eg);
            if (!(ed <= 1e-4) || !(ec <= 2e-6) || !(eg <= 2e-6)) {
              if (bad++ < 12)
                snd::test::Note("rate %u q%u az %d el %d d %g: delay err %.3g coef err %.3g gain err %.3g "
                                "(L %.5f/%.5f R %.5f/%.5f)",
                                rate, q, az, el, dist, ed, ec, eg, p.ear[0].delay, e.delay[0], p.ear[1].delay, e.delay[1]);
            }
          }
        }
      }
    }
  }
  snd::test::Note("worst: delay %.3g frames, coefficient %.3g, relative gain %.3g", worstDelay, worstCoef, worstGain);
  SND_CHECK_EQ(bad, 0);
}

// The brief's ITD table: lateral angle 0..90 deg in 15 deg steps at five rates,
// far ear - near ear = (a/c)(theta + sin theta) rate within 1e-4 frames; near
// ear exactly kBaseDelayFrames; the right ear leads for x > 0. Elevated and rear
// sources with the same lateral component give the same ITD (cone of confusion),
// and a non-unit vector is normalised.
SND_TEST(IndepBinaural, ItdIsWoodworthOnLateralAngle) {
  for (std::uint32_t rate : {22050u, 44100u, 48000u, 96000u, 192000u}) {
    BinauralDesign d{};
    BinauralDesignInit(&d, rate, 0);
    for (int deg = 0; deg <= 90; deg += 15) {
      const double th = deg * kDeg;
      const double expect = kA / kC * (th + std::sin(th)) * rate;
      const double s = std::sin(th), c = std::cos(th);
      const BinauralParams front = Params(d, s, 0, c, 1);
      const BinauralParams rear = Params(d, s, 0, -c, 1);
      const BinauralParams up = Params(d, s, c * 0.6, c * 0.8, 1);
      const BinauralParams big = Params(d, 7 * s, 0, 7 * c, 1);
      SND_CHECK_NEAR(front.ear[0].delay - front.ear[1].delay, expect, 1e-4);
      SND_CHECK_EQ(front.ear[1].delay, kBaseDelayFrames);
      SND_CHECK_NEAR(rear.ear[0].delay - rear.ear[1].delay, expect, 1e-4);
      SND_CHECK_NEAR(up.ear[0].delay - up.ear[1].delay, expect, 1e-4);
      SND_CHECK_NEAR(big.ear[0].delay - big.ear[1].delay, expect, 1e-4);
      if (rate == 48000 && (deg == 30 || deg == 45 || deg == 90))
        snd::test::Note("ITD %2d deg @48k: %.4f frames (%.4f ms), expected %.4f", deg, front.ear[0].delay - front.ear[1].delay,
                        (front.ear[0].delay - front.ear[1].delay) / 48.0, expect);
    }
  }
  // kMaxItdSeconds = (a/c)(pi/2 + 1).
  SND_CHECK_NEAR(kMaxItdSeconds, kA / kC * (kPi / 2.0 + 1.0), 1e-12);
  SND_CHECK_NEAR(kMaxItdSeconds * 48000.0, 31.48, 0.01);
}

// Degenerate directions: zero vector, NaN / inf in any component -> front;
// distance NaN -> 1 m, negative -> 0, +inf and 1e9 -> same as 1 m; d = 0 equals
// the median plane exactly; inside the head (d < a) lateral cues scale by d / a.
SND_TEST(IndepBinaural, DegenerateDirectionsAndDistances) {
  const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
  for (std::uint32_t q : {0u, 1u}) {
    BinauralDesign d{};
    BinauralDesignInit(&d, 48000, q);
    const BinauralParams front = Params(d, 0, 0, 1, 1);
    const double bad[][3] = {{0, 0, 0}, {nan, 0, 1}, {1, nan, 0}, {0, 0, nan}, {nan, nan, nan},
                             {inf, 0, 0}, {-inf, 0, 0}, {0, inf, 0}, {0, 0, -inf}, {inf, inf, inf}};
    for (const auto& b : bad) {
      const BinauralParams p = Params(d, b[0], b[1], b[2], 1);
      SND_CHECK_MSG(SameBits(&p, &front, sizeof(p)), "q%u direction (%g, %g, %g) is not treated as front", q, b[0], b[1], b[2]);
    }
    // non-unit vectors are normalised
    const BinauralParams n1 = Params(d, 0.6, 0, 0.8, 1), n5 = Params(d, 3, 0, 4, 1);
    for (int e = 0; e < 2; ++e) {
      SND_CHECK_NEAR(n1.ear[e].delay, n5.ear[e].delay, 1e-4);
      SND_CHECK_NEAR(n1.ear[e].b0, n5.ear[e].b0, 1e-6);
      SND_CHECK_NEAR(n1.ear[e].gain, n5.ear[e].gain, 1e-6);
    }
    // distances
    const BinauralParams d1 = Params(d, 1, 0, 0, 1);
    for (double far : {2.0, 1e9, static_cast<double>(inf), static_cast<double>(nan)}) {
      const BinauralParams p = Params(d, 1, 0, 0, far);
      SND_CHECK_MSG(SameBits(&p, &d1, sizeof(p)), "q%u distance %g differs from 1 m", q, far);
    }
    const BinauralParams d0 = Params(d, 1, 0, 0, 0), dneg = Params(d, 1, 0, 0, -3), med0 = Params(d, 0, 0, 1, 0),
                         lat0 = Params(d, 0.6, 0, 0.8, 0);
    SND_CHECK(SameBits(&d0, &dneg, sizeof(d0)));
    SND_CHECK(SameBits(&d0, &med0, sizeof(d0)));
    SND_CHECK(SameBits(&lat0, &med0, sizeof(d0)));
    SND_CHECK(SameEar(d0.ear[0], d0.ear[1]));
    // inside the head: k = d / a scales the lateral component
    const double dist = kA / 2.0;
    const BinauralParams half = Params(d, 1, 0, 0, dist);
    const double th = std::asin(0.5);
    SND_CHECK_NEAR(half.ear[0].delay - half.ear[1].delay, kA / kC * (th + std::sin(th)) * 48000.0, 1e-4);
    // near field fully on below 2a: ILD = 6 |xl| dB -> near gain 10^(3 / 40) kEarGain
    SND_CHECK_NEAR(half.ear[1].gain / kEarGain, std::pow(10.0, 6.0 * 0.5 / 40.0), 1e-5);
    SND_CHECK_NEAR(half.ear[0].gain / kEarGain, std::pow(10.0, -6.0 * 0.5 / 40.0), 1e-5);
    for (const BinauralParams* p : {&front, &d0, &half, &d1})
      SND_CHECK(AllFinite(reinterpret_cast<const float*>(p), sizeof(*p) / sizeof(float)));
  }
}

// Straight behind with float noise in x: no ear flip (the ear on the side of x
// stays the near ear: shorter or equal delay, larger or equal gain and b0), the
// swap symmetry holds, the cue is tiny. Exactly overhead / below: L == R.
SND_TEST(IndepBinaural, BehindAndOverhead) {
  for (std::uint32_t q : {0u, 1u}) {
    BinauralDesign d{};
    BinauralDesignInit(&d, 48000, q);
    for (double x : {1e-7, 3e-8, 1e-20, 1e-30, 1.0e-40, 1.2e-38}) {
      const BinauralParams p = Params(d, x, 0, -1, 1);
      const BinauralParams m = Params(d, -x, 0, -1, 1);
      SND_CHECK(SameEar(p.ear[0], m.ear[1]));
      SND_CHECK(SameEar(p.ear[1], m.ear[0]));
      SND_CHECK(p.ear[1].delay <= p.ear[0].delay);
      SND_CHECK(p.ear[1].gain >= p.ear[0].gain);
      SND_CHECK(p.ear[1].b0 >= p.ear[0].b0);
      SND_CHECK_EQ(p.ear[1].delay, kBaseDelayFrames);
      SND_CHECK(p.ear[0].delay - p.ear[1].delay < 1e-3f);
      SND_CHECK_NEAR(p.rearB0, Expected(48000, q, {0, 0, -1, 1}).rearB0, 1e-6);
    }
    const BinauralParams pz = Params(d, 0.0, 0, -1, 1), nz = Params(d, -0.0, 0, -1, 1);
    SND_CHECK(SameBits(&pz, &nz, sizeof(pz)));
    SND_CHECK(SameEar(pz.ear[0], pz.ear[1]));
    for (double y : {1.0, -1.0}) {
      const BinauralParams p = Params(d, 0, y, 0, 1);
      SND_CHECK(SameEar(p.ear[0], p.ear[1]));
      SND_CHECK_EQ(p.ear[0].delay, kBaseDelayFrames);
      const Ref e = Expected(48000, q, {0, y, 0, 1});
      SND_CHECK_NEAR(p.rearB0, e.rearB0, 1e-6);  // z = 0: no rear shelf
      for (unsigned i = 0; i < kBinauralPinnaTaps; ++i) SND_CHECK_NEAR(p.pinnaDelay[i], e.pinna[i], 1e-4);
    }
  }
  // Processed: x = +-1e-7 behind, noise input: L and R differ by almost nothing.
  Kern k(48000, 1);
  const BinauralParams p = Params(k.d, 1e-7, 0, -1, 1);
  k.Reset(p);
  const std::vector<float> x = NoiseVec(4096, 7);
  std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
  Process(k, x.data(), l.data(), r.data(), 4096, p);
  SND_CHECK(dsptest::MaxAbsDiff(l.data(), r.data(), 4096) < 1e-4f);
}

// (x -> -x) swaps ear[0] and ear[1] bit-exactly and leaves the shared fields
// bit-identical; the processed outputs swap bit-exactly under jumping targets,
// gain ramps and random block sizes.
SND_TEST(IndepBinaural, EarSwapIsBitExact) {
  dsptest::Noise nz(99);
  int bad = 0;
  for (std::uint32_t rate : kAllRates) {
    for (std::uint32_t q : {0u, 1u}) {
      BinauralDesign d{};
      BinauralDesignInit(&d, rate, q);
      for (int i = 0; i < 300; ++i) {
        Dir v = RandomDir(nz);
        if (i % 7 == 0) v.x *= 1e-6;
        if (i % 11 == 0) v.d *= 0.05;
        const BinauralParams a = Params(d, v.x, v.y, v.z, v.d), b = Params(d, -v.x, v.y, v.z, v.d);
        const bool ok = SameEar(a.ear[0], b.ear[1]) && SameEar(a.ear[1], b.ear[0]) && a.rearB0 == b.rearB0 &&
                        a.rearB1 == b.rearB1 && SameBits(a.pinnaDelay, b.pinnaDelay, sizeof(a.pinnaDelay));
        if (!ok && bad++ < 5) snd::test::Note("swap broken: rate %u q%u (%g %g %g d %g)", rate, q, v.x, v.y, v.z, v.d);
      }
    }
  }
  SND_CHECK_EQ(bad, 0);
  for (std::uint32_t rate : {8000u, 48000u, 192000u}) {
    for (std::uint32_t q : {0u, 1u}) {
      Kern ka(rate, q), kb(rate, q);
      Dir v = RandomDir(nz);
      ka.Reset(Params(ka.d, v.x, v.y, v.z, v.d));
      kb.Reset(Params(kb.d, -v.x, v.y, v.z, v.d));
      const std::uint32_t total = 20000;
      const std::vector<float> x = NoiseVec(total, rate + q);
      std::vector<float> al(total, 0.0f), ar(total, 0.0f), bl(total, 0.0f), br(total, 0.0f);
      std::uint32_t pos = 0;
      while (pos < total) {
        const std::uint32_t n = std::min<std::uint32_t>(total - pos, 1u + static_cast<std::uint32_t>(Uni(nz, 0, 700)));
        v = RandomDir(nz);
        const float g0 = static_cast<float>(Uni(nz, 0, 1)), g1 = static_cast<float>(Uni(nz, 0, 1));
        Process(ka, x.data() + pos, al.data() + pos, ar.data() + pos, n, Params(ka.d, v.x, v.y, v.z, v.d), g0, g1);
        Process(kb, x.data() + pos, bl.data() + pos, br.data() + pos, n, Params(kb.d, -v.x, v.y, v.z, v.d), g0, g1);
        pos += n;
      }
      SND_CHECK_MSG(SameBits(al.data(), br.data(), total * 4) && SameBits(ar.data(), bl.data(), total * 4),
                    "processed swap not bit-exact at %u q%u", rate, q);
    }
  }
}

// Median plane (x = 0 or -0, any y / z / distance, both qualities, moving within
// the plane with jumps): L == R bit-exactly.
SND_TEST(IndepBinaural, MedianPlaneIsMonoExact) {
  dsptest::Noise nz(5);
  for (std::uint32_t rate : {16000u, 44100u, 96000u}) {
    for (std::uint32_t q : {0u, 1u}) {
      Kern k(rate, q);
      k.Reset(Params(k.d, 0, 0, 1, 1));
      const std::uint32_t total = 12000;
      const std::vector<float> x = NoiseVec(total, 3 + rate);
      std::vector<float> l(total, 0.0f), r(total, 0.0f);
      std::uint32_t pos = 0;
      int i = 0;
      while (pos < total) {
        const std::uint32_t n = std::min<std::uint32_t>(total - pos, 1u + static_cast<std::uint32_t>(Uni(nz, 0, 900)));
        const double xs = (i++ % 2) ? 0.0 : -0.0;
        Process(k, x.data() + pos, l.data() + pos, r.data() + pos, n,
                Params(k.d, xs, Uni(nz, -1, 1), Uni(nz, -1, 1), Uni(nz, 0, 2)), 0.3f, 0.9f);
        pos += n;
      }
      SND_CHECK_MSG(SameBits(l.data(), r.data(), total * 4), "median plane L != R at %u q%u", rate, q);
    }
  }
}

// ================================================================ state, canaries

// Ring and state size against the brief's formula
// R = NextPow2(ceil(rate (kMaxItd + kMaxPinna)) + kBaseDelayFrames + 4), bytes a
// multiple of 64 and >= 2 R floats. Every rate 8..192 kHz x block sizes 1..4096 x
// both qualities, extreme lateral / near / pinna directions and teleports: no
// byte written outside [state, state + bytes) and no output written past `frames`.
SND_TEST(IndepBinaural, StateBytesAndCanaries) {
  const std::uint32_t blocks[] = {1u, 2u, 3u, 31u, 63u, 64u, 65u, 127u, 255u, 256u, 257u, 1000u, 2048u, 4095u, 4096u};
  int bad = 0;
  dsptest::Noise nz(17);
  for (std::uint32_t rate : kAllRates) {
    const double need = std::ceil(rate * (kA / kC * (kPi / 2.0 + 1.0) + 4.5e-4)) + 1.0 + 4.0;
    std::uint32_t r = 1;
    while (r < need) r <<= 1;
    const std::size_t bytes = BinauralStateBytes(rate);
    SND_CHECK_EQ(BinauralRingFrames(rate), r);
    SND_CHECK_EQ(bytes % 64u, 0u);
    SND_CHECK(bytes >= 2u * r * sizeof(float));
    if (rate == 8000 || rate == 44100 || rate == 48000 || rate == 96000 || rate == 192000)
      snd::test::Note("rate %6u: ring %u frames, state %zu bytes", rate, r, bytes);
    for (std::uint32_t q : {0u, 1u}) {
      Kern k(rate, q);
      SND_CHECK_EQ(k.d.ringFrames, r);
      const Dir dirs[] = {{1, 0, 0, 0.1}, {-1, 0, 0, 0.1}, {0, 1, 0, 1}, {0, -1, 0, 1}, {0.7, -0.7, 0.1, 0.01}, {-1, 0, 0, 1e9}};
      k.Reset(Params(k.d, dirs[0]));
      for (std::uint32_t frames : blocks) {
        std::vector<float> x = NoiseVec(frames, frames + rate, 1.0f);
        std::vector<float> l(frames + kOutGuard, kSentinel), rr(frames + kOutGuard, kSentinel);
        std::fill(l.begin(), l.begin() + frames, 0.0f);
        std::fill(rr.begin(), rr.begin() + frames, 0.0f);
        const Dir& v = dirs[static_cast<std::uint32_t>(Uni(nz, 0, 6)) % 6];
        Process(k, x.data(), l.data(), rr.data(), frames, Params(k.d, v), static_cast<float>(Uni(nz, 0, 1)), 1.0f);
        bool guardOk = true;
        for (std::uint32_t i = frames; i < frames + kOutGuard; ++i) guardOk = guardOk && l[i] == kSentinel && rr[i] == kSentinel;
        if ((!guardOk || !k.GuardsOk() || !AllFinite(l.data(), frames) || !AllFinite(rr.data(), frames)) && bad++ < 8)
          snd::test::Note("rate %u q%u block %u: out guard %d state guard %d", rate, q, frames, guardOk, k.GuardsOk());
      }
      // Long steady run at the largest delays (teleport target held), one frame at a time.
      k.Reset(Params(k.d, dirs[0]));
      std::vector<float> x = NoiseVec(3 * r + 5, 1), l(3 * r + 5, 0.0f), rr(3 * r + 5, 0.0f);
      for (std::uint32_t i = 0; i < x.size(); ++i) Process(k, &x[i], &l[i], &rr[i], 1, Params(k.d, dirs[i / r % 2]));
      if (!k.GuardsOk() && bad++ < 8) snd::test::Note("rate %u q%u: single-frame run broke the state guard", rate, q);
    }
  }
  SND_CHECK_EQ(bad, 0);
}

// Reset writes every byte of [state, state + bytes) (dirty and clean memory give
// identical bytes and identical output), writes nothing outside, and the state is
// position independent (a memcpy to another buffer continues identically).
// bytes smaller than BinauralStateBytes: Process adds nothing, CurrentParams is
// false, no byte past the given size is written.
SND_TEST(IndepBinaural, ResetOnDirtyMemoryAndRelocation) {
  for (std::uint32_t rate : {8000u, 48000u, 192000u}) {
    Kern dirty(rate, 1, dsptest::kDirty), clean(rate, 1, 0);
    const BinauralParams p = Params(dirty.d, 0.8, 0.3, -0.5, 0.5);
    dirty.Reset(p);
    clean.Reset(p);
    SND_CHECK_MSG(SameBits(dirty.st(), clean.st(), dirty.bytes), "reset at %u leaves memory-dependent bytes", rate);
    SND_CHECK(dirty.GuardsOk());
    const BinauralParams cur = dirty.Current();
    SND_CHECK(SameBits(&cur, &p, sizeof(p)));

    // Larger region than needed: every byte written (identical for dirty and clean).
    {
      const std::size_t big = dirty.bytes + 192;
      dsptest::AlignedMem a(big, 0xFF), b(big, 0x00);
      {
        SND_RT_SCOPE();
        BinauralReset(a.get(), big, dirty.d, p);
        BinauralReset(b.get(), big, dirty.d, p);
      }
      SND_CHECK_MSG(SameBits(a.get(), b.get(), big), "reset with %zu bytes does not write the whole region", big);
    }

    // Output identical; relocation halfway.
    const std::uint32_t total = 6000;
    const std::vector<float> x = NoiseVec(total, 11);
    std::vector<float> l1(total, 0.0f), r1(total, 0.0f), l2(total, 0.0f), r2(total, 0.0f);
    Kern moved(rate, 1, dsptest::kDirty);
    dsptest::Noise nz(rate);
    for (std::uint32_t pos = 0; pos < total; pos += 500) {
      const Dir v = RandomDir(nz);
      Process(dirty, x.data() + pos, l1.data() + pos, r1.data() + pos, 500, Params(dirty.d, v));
      if (pos == 2500) std::memcpy(moved.st(), clean.st(), clean.bytes);
      const Kern& k2 = pos >= 2500 ? moved : clean;
      Process(k2, x.data() + pos, l2.data() + pos, r2.data() + pos, 500, Params(dirty.d, v));
    }
    SND_CHECK(SameBits(l1.data(), l2.data(), total * 4) && SameBits(r1.data(), r2.data(), total * 4));
    SND_CHECK(moved.GuardsOk() && dirty.GuardsOk());

    // Too small.
    Kern small(rate, 0, dsptest::kDirty);
    const std::size_t smallBytes = small.bytes - 64;
    auto* base = static_cast<std::uint8_t*>(small.st());
    std::memset(base + smallBytes, kGuardByte, 64);
    {
      SND_RT_SCOPE();
      BinauralReset(small.st(), smallBytes, small.d, p);
    }
    bool tailOk = true;
    for (std::size_t i = smallBytes; i < small.bytes; ++i) tailOk = tailOk && base[i] == kGuardByte;
    SND_CHECK_MSG(tailOk, "reset with %zu bytes wrote past them", smallBytes);
    BinauralParams junk{};
    SND_CHECK(!BinauralCurrentParams(small.st(), &junk));
    std::vector<float> l(256, 0.125f), r(256, 0.125f);
    Process(small, x.data(), l.data(), r.data(), 256, p);
    bool untouched = true;
    for (std::uint32_t i = 0; i < 256; ++i) untouched = untouched && l[i] == 0.125f && r[i] == 0.125f;
    SND_CHECK_MSG(untouched, "unusable state at %u still added output", rate);
    SND_CHECK(small.GuardsOk());
  }
}

// ================================================================ motion

// Parameter targets that jump every block (random directions, distances, block
// sizes 1..4096, gains, both qualities, several rates): output finite and below
// an analytic bound, each ear delay moves by at most kMaxDelaySlew * frames per
// block (and lands exactly on the target when that is in reach), every other
// field ends the block exactly at its target (D-26: `end` is reached).
SND_TEST(IndepBinaural, JumpingTargetsBoundedAndSlewLimited) {
  dsptest::Noise nz(4242);
  int bad = 0;
  double maxOut = 0.0;
  for (std::uint32_t rate : {8000u, 44100u, 48000u, 192000u}) {
    for (std::uint32_t q : {0u, 1u}) {
      Kern k(rate, q);
      // Bound: |m| <= 1; pinna FIR L1 = 1 + 0.5 (0.5 + 1 + 0.5 + 0.25 + 0.25);
      // a first-order section y = b0 s + b1 s1 - a1 y1 with |b0|, |b1| at their
      // extremes over the parameter range stays below (max|b0| + max|b1|) / (1 - |a1|);
      // Lagrange sum |h| over u in [1, 2); near gain <= kEarGain 10^(6/40).
      const double ts = ShelfT(2.0 * kC / kA, rate), tr = ShelfT(2.0 * kPi * 5000.0, rate);
      const Shelf sMin = ShelfCoeffs(0.132, ts), sMax = ShelfCoeffs(2.644, ts), rMin = ShelfCoeffs(0.5, tr), rMax = ShelfCoeffs(1.0, tr);
      const double shadowB = (std::max(std::fabs(sMin.b0), std::fabs(sMax.b0)) + std::max(std::fabs(sMin.b1), std::fabs(sMax.b1))) /
                             (1.0 - std::fabs(sMin.a1));
      const double rearB = (std::max(std::fabs(rMin.b0), std::fabs(rMax.b0)) + std::max(std::fabs(rMin.b1), std::fabs(rMax.b1))) /
                           (1.0 - std::fabs(rMin.a1));
      double lagB = 0.0;
      for (int ui = 0; ui < 1000; ++ui) {
        const double u = 1.0 + ui * 0.001;
        double h[4];
        LagrangeTaps(u, h);
        lagB = std::max(lagB, std::fabs(h[0]) + std::fabs(h[1]) + std::fabs(h[2]) + std::fabs(h[3]));
      }
      const double bound = 2.25 * rearB * lagB * shadowB * kEarGain * std::pow(10.0, 6.0 / 40.0);
      k.Reset(Params(k.d, 0, 0, 1, 1));
      for (int b = 0; b < 160; ++b) {
        const std::uint32_t frames = b % 9 == 0 ? 4096u : 1u + static_cast<std::uint32_t>(Uni(nz, 0, 1500));
        Dir v = RandomDir(nz);
        if (b % 5 == 0) v = {b % 10 == 0 ? 1.0 : -1.0, 0, 0, 0.18};  // teleport across the head
        const BinauralParams t = Params(k.d, v);
        const BinauralParams before = k.Current();
        const std::vector<float> x = NoiseVec(frames, static_cast<std::uint32_t>(b) + rate, 1.0f);
        std::vector<float> l(frames, 0.0f), r(frames, 0.0f);
        Process(k, x.data(), l.data(), r.data(), frames, t, static_cast<float>(Uni(nz, 0, 1)), static_cast<float>(Uni(nz, 0, 1)));
        const BinauralParams after = k.Current();
        float peak = 0.0f;
        bool finite = true;
        for (std::uint32_t i = 0; i < frames; ++i) {
          finite = finite && std::isfinite(l[i]) && std::isfinite(r[i]);
          peak = std::max({peak, std::fabs(l[i]), std::fabs(r[i])});
        }
        maxOut = std::max(maxOut, static_cast<double>(peak));
        bool ok = finite && peak <= bound;
        for (int e = 0; e < 2; ++e) {
          const double step = kMaxDelaySlew * frames;
          const double moved = std::fabs(static_cast<double>(after.ear[e].delay) - before.ear[e].delay);
          ok = ok && moved <= step * (1.0 + 1e-5) + 1e-4;
          if (std::fabs(static_cast<double>(t.ear[e].delay) - before.ear[e].delay) <= step * (1.0 - 1e-5))
            ok = ok && after.ear[e].delay == t.ear[e].delay;
          else  // moved the full step toward the target
            ok = ok && std::fabs(moved - step) <= 1e-3 &&
                 (after.ear[e].delay - before.ear[e].delay) * (t.ear[e].delay - before.ear[e].delay) > 0.0f;
          ok = ok && after.ear[e].b0 == t.ear[e].b0 && after.ear[e].b1 == t.ear[e].b1 && after.ear[e].gain == t.ear[e].gain;
        }
        ok = ok && after.rearB0 == t.rearB0 && after.rearB1 == t.rearB1;
        if (!ok && bad++ < 8)
          snd::test::Note("rate %u q%u block %d (%u frames): finite %d peak %.3f bound %.3f delays %.4f,%.4f -> %.4f,%.4f target %.4f,%.4f",
                          rate, q, b, frames, finite, peak, bound, before.ear[0].delay, before.ear[1].delay, after.ear[0].delay,
                          after.ear[1].delay, t.ear[0].delay, t.ear[1].delay);
        if (!k.GuardsOk() && bad++ < 8) snd::test::Note("rate %u q%u block %d: state guard broken", rate, q, b);
      }
    }
  }
  snd::test::Note("largest |out| for unit-noise input: %.3f", maxOut);
  SND_CHECK_EQ(bad, 0);
}

// Teleport front -> +90 -> -90 at 48 kHz, 256-frame blocks: the far-ear delay
// glides at exactly kMaxDelaySlew frames per frame and arrives after
// ceil(31.48 / 0.02) frames; the near ear never moves away from kBaseDelayFrames
// on the way out. Reports the glide time.
SND_TEST(IndepBinaural, TeleportGlidesAtSlewLimit) {
  Kern k(48000, 0);
  const BinauralParams front = Params(k.d, 0, 0, 1, 1), right = Params(k.d, 1, 0, 0, 1), left = Params(k.d, -1, 0, 0, 1);
  k.Reset(front);
  const double itd = kA / kC * (kPi / 2.0 + 1.0) * 48000.0;
  std::vector<float> x(256, 0.0f), l(256), r(256);
  std::uint32_t frames = 0;
  while (k.Current().ear[0].delay != right.ear[0].delay && frames < 48000) {
    const float prev = k.Current().ear[0].delay;
    Process(k, x.data(), l.data(), r.data(), 256, right);
    frames += 256;
    const float now = k.Current().ear[0].delay;
    if (now != right.ear[0].delay) SND_CHECK_NEAR(now - prev, kMaxDelaySlew * 256.0, 1e-3);
    SND_CHECK_EQ(k.Current().ear[1].delay, kBaseDelayFrames);
  }
  SND_CHECK_EQ(frames, ((static_cast<std::uint32_t>(std::ceil(itd / kMaxDelaySlew)) + 255u) / 256u) * 256u);
  snd::test::Note("front -> 90 deg glide: %u frames (%.1f ms; ITD %.2f frames / %.2f per frame)", frames, frames / 48.0, itd,
                  static_cast<double>(kMaxDelaySlew));
  frames = 0;
  while (!(k.Current().ear[0].delay == left.ear[0].delay && k.Current().ear[1].delay == left.ear[1].delay) && frames < 48000) {
    Process(k, x.data(), l.data(), r.data(), 256, left);
    frames += 256;
  }
  snd::test::Note("+90 -> -90 deg glide: %u frames (%.1f ms); both ears move at once", frames, frames / 48.0);
  SND_CHECK(frames <= 1792u);  // each ear moves 31.48 frames at 0.02 / frame -> 1574 frames -> 7 blocks
}

// No click from motion: a 1 kHz sine swept 360 deg in 2 s and teleported
// front -> +90 -> -90 (256-frame blocks): no sample-to-sample step above
// 1.5 x the largest step of the static renders.
SND_TEST(IndepBinaural, MovingSineHasNoClicks) {
  const std::uint32_t rate = 48000, total = 2 * rate, blk = 256;
  for (std::uint32_t q : {0u, 1u}) {
    const std::vector<float> s = Sine(total, 1000.0, rate, 0.5f);
    double staticStep = 0.0;
    for (int az = 0; az < 360; az += 30) {
      Kern k(rate, q);
      const BinauralParams p = Params(k.d, FromAngles(az, 0));
      k.Reset(p);
      std::vector<float> l(4096, 0.0f), r(4096, 0.0f);
      Process(k, s.data(), l.data(), r.data(), 4096, p);
      for (std::uint32_t i = 1025; i < 4096; ++i)
        staticStep = std::max({staticStep, static_cast<double>(std::fabs(l[i] - l[i - 1])), static_cast<double>(std::fabs(r[i] - r[i - 1]))});
    }
    Kern k(rate, q);
    k.Reset(Params(k.d, 0, 0, 1, 1));
    std::vector<float> l(total, 0.0f), r(total, 0.0f);
    for (std::uint32_t pos = 0; pos < total; pos += blk) {
      double az = 360.0 * (pos + blk) / rate;  // first second: a full turn
      if (pos >= rate) az = pos < rate + rate / 2 ? 90.0 : -90.0;  // second half: teleports
      Process(k, s.data() + pos, l.data() + pos, r.data() + pos, blk, Params(k.d, FromAngles(az, 0)));
    }
    double step = 0.0;
    for (std::uint32_t i = 1; i < total; ++i)
      step = std::max({step, static_cast<double>(std::fabs(l[i] - l[i - 1])), static_cast<double>(std::fabs(r[i] - r[i - 1]))});
    snd::test::Note("q%u: max step moving %.5f, static %.5f", q, step, staticStep);
    SND_CHECK(step <= 1.5 * staticStep);
  }
}

// Gains: g(i) = gainStart + (gainEnd - gainStart) i / n (D-26), continuing
// seamlessly across blocks; the output is accumulated (+=); lastOut is the value
// added at the last frame. Around resets: 0 -> 1 -> 0, a silent 0 -> 0 block
// adds exactly nothing, and after a reset to another direction a block with
// gainStart == 0 starts exactly at 0 and has no step above the static maximum.
SND_TEST(IndepBinaural, GainRampsAroundResets) {
  const std::uint32_t rate = 48000, n = 300;
  for (std::uint32_t q : {0u, 1u}) {
    const BinauralParams p = [&] { BinauralDesign d{}; BinauralDesignInit(&d, rate, q); return Params(d, 0.5, 0.2, 0.8, 0.7); }();
    const std::vector<float> s = Sine(4 * n, 700.0, rate, 0.5f);
    Kern ref(rate, q), ramp(rate, q);
    ref.Reset(p);
    ramp.Reset(p);
    std::vector<float> rl(2 * n, 0.0f), rr(2 * n, 0.0f), gl(2 * n, 0.25f), gr(2 * n, 0.25f);
    float last[2] = {kSentinel, kSentinel};
    Process(ref, s.data(), rl.data(), rr.data(), 2 * n, p);
    Process(ramp, s.data(), gl.data(), gr.data(), n, p, 0.2f, 0.9f, last);
    SND_CHECK_NEAR(last[0], gl[n - 1] - 0.25f, 1e-7);  // 0.25 + v rounds; exact check below on zeroed output
    SND_CHECK_NEAR(last[1], gr[n - 1] - 0.25f, 1e-7);
    Process(ramp, s.data() + n, gl.data() + n, gr.data() + n, n, p, 0.9f, 0.4f);
    double err = 0.0;
    for (std::uint32_t i = 0; i < 2 * n; ++i) {
      const double g = i < n ? 0.2 + 0.7 * i / n : 0.9 - 0.5 * (i - n) / n;
      err = std::max({err, std::fabs(gl[i] - 0.25 - g * rl[i]), std::fabs(gr[i] - 0.25 - g * rr[i])});
    }
    SND_CHECK_MSG(err < 2e-6, "q%u: gain ramp deviates from D-26 by %.3g", q, err);

    // 0 -> 1 -> 0, silence, reset, 0 -> 1.
    Kern k(rate, q);
    k.Reset(p);
    std::vector<float> l(4 * n, 0.0f), r(4 * n, 0.0f);
    Process(k, s.data(), l.data(), r.data(), n, p, 0.0f, 1.0f, last);
    SND_CHECK(l[0] == 0.0f && r[0] == 0.0f);
    SND_CHECK(last[0] == l[n - 1] && last[1] == r[n - 1]);
    Process(k, s.data() + n, l.data() + n, r.data() + n, n, p, 1.0f, 0.0f, last);
    std::vector<float> silentL(n, 0.5f), silentR(n, 0.5f);
    Process(k, s.data() + 2 * n, silentL.data(), silentR.data(), n, p, 0.0f, 0.0f, last);
    bool unchanged = true;
    for (std::uint32_t i = 0; i < n; ++i) unchanged = unchanged && silentL[i] == 0.5f && silentR[i] == 0.5f;
    SND_CHECK_MSG(unchanged, "q%u: a 0 -> 0 gain block changed the output", q);
    SND_CHECK(last[0] == 0.0f && last[1] == 0.0f);
    const BinauralParams p2 = Params(k.d, -0.9, -0.1, -0.4, 0.3);
    k.Reset(p2);
    Process(k, s.data() + 2 * n, l.data() + 2 * n, r.data() + 2 * n, 2 * n, p2, 0.0f, 1.0f);
    SND_CHECK(l[2 * n] == 0.0f && r[2 * n] == 0.0f);
    // Static references for the two directions: largest sample step at gain 1.
    double staticStep = 0.0;
    for (const BinauralParams* pp : {&p, &p2}) {
      Kern sk(rate, q);
      sk.Reset(*pp);
      std::vector<float> a(4 * n, 0.0f), b(4 * n, 0.0f);
      Process(sk, s.data(), a.data(), b.data(), 4 * n, *pp);
      for (std::uint32_t i = 1; i < 4 * n; ++i)
        staticStep = std::max({staticStep, static_cast<double>(std::fabs(a[i] - a[i - 1])), static_cast<double>(std::fabs(b[i] - b[i - 1]))});
    }
    double step = 0.0;
    for (std::uint32_t i = 1; i < 4 * n; ++i)
      step = std::max({step, static_cast<double>(std::fabs(l[i] - l[i - 1])), static_cast<double>(std::fabs(r[i] - r[i - 1]))});
    SND_CHECK_MSG(step <= 1.25 * staticStep, "q%u: step %.5f around the reset, static %.5f", q, step, staticStep);
  }
}

// Every parameter ramps per sample from the current value to the target with
// start + (end - start) i / n (D-26), the delay through the brief's Lagrange taps
// at the interpolated delay: the whole quality-0 chain simulated in double with
// hand-built params (delays inside the slew limit) matches the kernel over two
// consecutive ramped blocks within 2e-6.
SND_TEST(IndepBinaural, RampsArePerSampleLinear) {
  const std::uint32_t rate = 48000, n = 200;
  Kern k(rate, 0);
  BinauralParams p0{}, p1{}, p2{};
  p0.ear[0] = {3.0f, 1.2f, -0.3f, 0.7f};
  p0.ear[1] = {10.25f, 0.4f, 0.1f, 0.9f};
  p0.rearB0 = 0.9f, p0.rearB1 = -0.6f;
  p1.ear[0] = {5.5f, 0.6f, 0.2f, 1.1f};
  p1.ear[1] = {8.0f, 2.0f, -0.9f, 0.5f};
  p1.rearB0 = 0.7f, p1.rearB1 = -0.4f;
  p2 = p1;
  p2.ear[0] = {4.75f, 1.0f, k.d.shadowA1, 0.8f};
  p2.ear[1] = {9.4f, 1.5f, -0.5f, 0.6f};
  p2.rearB0 = 1.0f, p2.rearB1 = k.d.rearA1;
  const float g[3] = {0.1f, 1.0f, 0.3f};
  const std::vector<float> x = NoiseVec(2 * n, 31, 0.5f);
  std::vector<float> l(2 * n, 0.0f), r(2 * n, 0.0f);
  k.Reset(p0);
  Process(k, x.data(), l.data(), r.data(), n, p1, g[0], g[1]);
  Process(k, x.data() + n, l.data() + n, r.data() + n, n, p2, g[1], g[2]);
  // double simulation
  const double a1 = k.d.shadowA1, ra1 = k.d.rearA1;
  std::vector<double> ring(2 * n, 0.0);
  double ry = 0.0, xp = 0.0, s1[2] = {0, 0}, y1[2] = {0, 0}, worst = 0.0;
  for (std::uint32_t j = 0; j < 2 * n; ++j) {
    const BinauralParams& a = j < n ? p0 : p1;
    const BinauralParams& b = j < n ? p1 : p2;
    const double t = static_cast<double>(j % n) / n;
    auto lin = [t](float u, float v) { return u + (static_cast<double>(v) - u) * t; };
    ry = lin(a.rearB0, b.rearB0) * x[j] + lin(a.rearB1, b.rearB1) * xp - ra1 * ry;
    xp = x[j];
    ring[j] = ry;
    const double gg = j < n ? g[0] + (g[1] - g[0]) * t : g[1] + (static_cast<double>(g[2]) - g[1]) * t;
    for (int e = 0; e < 2; ++e) {
      const double dl = lin(a.ear[e].delay, b.ear[e].delay);
      const double base = std::floor(dl) - 1.0;
      double h[4];
      LagrangeTaps(dl - base, h);
      double s = 0.0;
      for (int q = 0; q < 4; ++q) {
        const long idx = static_cast<long>(j) - static_cast<long>(base) - q;
        if (idx >= 0) s += h[q] * ring[static_cast<std::size_t>(idx)];
      }
      const double y = lin(a.ear[e].b0, b.ear[e].b0) * s + lin(a.ear[e].b1, b.ear[e].b1) * s1[e] - a1 * y1[e];
      s1[e] = s, y1[e] = y;
      const double out = gg * lin(a.ear[e].gain, b.ear[e].gain) * y;
      worst = std::max(worst, std::fabs((e == 0 ? l[j] : r[j]) - out));
    }
  }
  snd::test::Note("ramped chain vs double simulation: max error %.3g", worst);
  SND_CHECK(worst < 2e-6);
}

// Hand-built targets outside the model's range (delays 0, negative, beyond the
// ring, 1e30; pinna delays beyond kMaxPinnaSeconds; huge gains): beyond the
// brief, but core's caller must not be able to make the kernel touch memory
// outside its state. Asserted: no write outside the state (guards, and ASan in
// that build), no write past `frames`; reported: whether the output stays finite.
SND_TEST(IndepBinaural, OutOfModelTargetsStayInsideState) {
  const float bigs[] = {0.0f, -5.0f, 0.5f, 63.0f, 64.0f, 1000.0f, 1e6f, 1e30f, -1e30f};
  int nonFinite = 0;
  for (std::uint32_t q : {0u, 1u}) {
    for (float dl : bigs) {
      Kern k(48000, q);
      BinauralParams p = FlatParams(k.d, dl, 1.0f);
      for (unsigned i = 0; i < kBinauralPinnaTaps; ++i) p.pinnaDelay[i] = dl;
      k.Reset(p);
      const std::uint32_t frames = 700;
      const std::vector<float> x = NoiseVec(frames, 2);
      std::vector<float> l(frames + kOutGuard, kSentinel), r(frames + kOutGuard, kSentinel);
      std::fill(l.begin(), l.begin() + frames, 0.0f);
      std::fill(r.begin(), r.begin() + frames, 0.0f);
      Process(k, x.data(), l.data(), r.data(), frames, p);
      BinauralParams t = p;
      t.ear[1].delay = -dl;
      Process(k, x.data(), l.data(), r.data(), frames, t);  // and a ramp toward the mirrored value
      bool guardOk = true;
      for (std::uint32_t i = frames; i < frames + kOutGuard; ++i) guardOk = guardOk && l[i] == kSentinel && r[i] == kSentinel;
      SND_CHECK_MSG(guardOk && k.GuardsOk(), "q%u delay %g: write outside the buffers", q, static_cast<double>(dl));
      if (!AllFinite(l.data(), frames) || !AllFinite(r.data(), frames)) {
        ++nonFinite;
        snd::test::Note("q%u delay %g: non-finite output", q, static_cast<double>(dl));
      }
    }
  }
  snd::test::Note("out-of-model delays with non-finite output: %d of %zu", nonFinite, 2 * sizeof(bigs) / sizeof(bigs[0]));
}

// Constant parameters: any block split (including 1 and 4096) is bit-identical;
// a zero-frame call is a no-op.
SND_TEST(IndepBinaural, BlockSplitInvarianceStatic) {
  for (std::uint32_t q : {0u, 1u}) {
    const std::uint32_t total = 9000;
    const std::vector<float> x = NoiseVec(total, 77);
    std::vector<float> l1(total, 0.0f), r1(total, 0.0f), l2(total, 0.0f), r2(total, 0.0f);
    Kern a(44100, q), b(44100, q);
    const BinauralParams p = Params(a.d, -0.3, 0.4, -0.86, 0.4);
    a.Reset(p);
    b.Reset(p);
    Process(a, x.data(), l1.data(), r1.data(), total, p);
    const std::uint32_t splits[] = {1, 4096, 0, 7, 255, 1, 1, 333, 0, 2048, 64};
    std::uint32_t pos = 0, i = 0;
    while (pos < total) {
      const std::uint32_t n = std::min(total - pos, splits[i++ % 11]);
      Process(b, x.data() + pos, l2.data() + pos, r2.data() + pos, n, p);
      pos += n;
    }
    SND_CHECK(SameBits(l1.data(), l2.data(), total * 4) && SameBits(r1.data(), r2.data(), total * 4));
  }
}

// ================================================================ structure (impulse responses)

// With hand-built params: an integer delay D gives a copy delayed by D frames;
// a fractional delay gives the brief's Lagrange taps h0..h3 at D-2 .. D+1
// (base = floor(D) - 1); |H(fs/4)| at D = 1.5 = 0.88388; the head shadow and the
// rear shelf follow y = b0 s + b1 s1 - a1 y1 with the design's a1; the pinna FIR
// is p = x + kPinnaDepth sum rho_n x(t - tau_n); gains multiply.
SND_TEST(IndepBinaural, StructureFromImpulseResponses) {
  const std::uint32_t rate = 48000, n = 128;
  Kern k(rate, 0);
  std::vector<float> l, r;
  // integer delays
  for (float dl : {1.0f, 2.0f, 17.0f, 33.0f}) {
    ImpulseResponse(k, FlatParams(k.d, dl, 1.0f), n, &l, &r);
    for (std::uint32_t i = 0; i < n; ++i) {
      SND_CHECK_NEAR(l[i], i == static_cast<std::uint32_t>(dl) ? 1.0 : 0.0, 1e-6);
      SND_CHECK_NEAR(r[i], i == 1u ? 1.0 : 0.0, 1e-6);
    }
  }
  // fractional delays
  for (double dl : {1.25, 1.5, 4.75, 10.3, 20.999, 32.48}) {
    ImpulseResponse(k, FlatParams(k.d, 1.0f, static_cast<float>(dl)), n, &l, &r);
    const double base = std::floor(dl) - 1.0;
    double h[4];
    LagrangeTaps(dl - base, h);
    for (std::uint32_t i = 0; i < n; ++i) {
      const double di = i - base;
      const double expect = (di >= 0.0 && di <= 3.0) ? h[static_cast<int>(di)] : 0.0;
      SND_CHECK_MSG(std::fabs(r[i] - expect) <= 1e-6, "delay %.3f tap %u: %.7f expected %.7f", dl, i, r[i], expect);
    }
  }
  {
    const BinauralParams p = FlatParams(k.d, 1.5f, 1.0f);
    double amp[2];
    MeasureEars(rate, 0, p, rate / 4.0, amp);
    SND_CHECK_NEAR(amp[0], 0.8838834764831844, 1e-3);
    SND_CHECK_NEAR(amp[1], 1.0, 1e-3);
  }
  // head shadow, rear shelf and gain against a double recursion.
  {
    BinauralParams p = FlatParams(k.d, 3.0f, 1.0f);
    p.ear[0] = {3.0f, 1.7f, -0.4f, 0.6f};
    p.ear[1] = {1.0f, 0.35f, 0.21f, 1.3f};
    p.rearB0 = 0.8f;
    p.rearB1 = -0.55f;
    ImpulseResponse(k, p, n, &l, &r);
    // rear shelf output of an impulse, then per ear delay + shadow + gain
    std::vector<double> rear(n, 0.0);
    double ry = 0.0;
    for (std::uint32_t i = 0; i < n; ++i) {
      const double xi = i == 0 ? 1.0 : 0.0, xp = i == 1 ? 1.0 : 0.0;
      ry = p.rearB0 * xi + p.rearB1 * xp - static_cast<double>(k.d.rearA1) * ry;
      rear[i] = ry;
    }
    for (int e = 0; e < 2; ++e) {
      const std::uint32_t dl = static_cast<std::uint32_t>(p.ear[e].delay);
      double y = 0.0, s1 = 0.0, worst = 0.0;
      for (std::uint32_t i = 0; i < n; ++i) {
        const double s = i >= dl ? rear[i - dl] : 0.0;
        y = p.ear[e].b0 * s + p.ear[e].b1 * s1 - static_cast<double>(k.d.shadowA1) * y;
        s1 = s;
        worst = std::max(worst, std::fabs((e == 0 ? l[i] : r[i]) - p.ear[e].gain * y));
      }
      SND_CHECK_MSG(worst < 2e-6, "ear %d filter chain deviates by %.3g", e, worst);
    }
  }
  // pinna FIR (quality 1) with integer taps.
  {
    Kern kp(rate, 1);
    BinauralParams p = FlatParams(kp.d, 1.0f, 1.0f);
    const float taps[kBinauralPinnaTaps] = {2.0f, 4.0f, 7.0f, 11.0f, 13.0f};
    std::memcpy(p.pinnaDelay, taps, sizeof(taps));
    ImpulseResponse(kp, p, 64, &l, &r);
    std::vector<double> expect(64, 0.0);
    expect[1] = 1.0;
    for (unsigned i = 0; i < kBinauralPinnaTaps; ++i) expect[1 + static_cast<std::uint32_t>(taps[i])] += kPinnaDepth * kPinnaRho[i];
    for (std::uint32_t i = 0; i < 64; ++i) {
      SND_CHECK_MSG(std::fabs(l[i] - expect[i]) <= 1e-6, "pinna tap %u: %.7f expected %.7f", i, l[i], expect[i]);
      SND_CHECK_EQ(l[i], r[i]);
    }
    // the header table equals the brief's
    const double rho[5] = {0.5, -1.0, 0.5, -0.25, 0.25};
    for (unsigned i = 0; i < kBinauralPinnaTaps; ++i) SND_CHECK_EQ(kPinnaRho[i], rho[i]);
    // quality 0 ignores the pinna delays entirely.
    Kern k0(rate, 0);
    std::vector<float> l0, r0;
    ImpulseResponse(k0, p, 64, &l0, &r0);
    for (std::uint32_t i = 0; i < 64; ++i) SND_CHECK_NEAR(l0[i], i == 1u ? 1.0 : 0.0, 1e-6);
  }
}

// Multi-channel input: m = sum weights[c] in[c]; nullptr weights = 1 each.
SND_TEST(IndepBinaural, WeightedInputMix) {
  Kern a(48000, 1), b(48000, 1), c(48000, 1);
  const BinauralParams p = Params(a.d, 0.4, -0.2, 0.9, 1.5);
  a.Reset(p), b.Reset(p), c.Reset(p);
  const std::uint32_t n = 2000;
  std::vector<std::vector<float>> ch;
  for (std::uint32_t i = 0; i < 8; ++i) ch.push_back(NoiseVec(n, 100 + i, 0.3f));
  const float w[8] = {0.5f, -0.25f, 1.0f, 0.0f, 0.125f, 2.0f, -1.0f, 0.75f};
  std::vector<float> mono(n, 0.0f), plain(n, 0.0f);
  for (std::uint32_t i = 0; i < n; ++i) {
    double m = 0.0, s = 0.0;
    for (std::uint32_t k = 0; k < 8; ++k) m += static_cast<double>(w[k]) * ch[k][i], s += ch[k][i];
    mono[i] = static_cast<float>(m);
    plain[i] = static_cast<float>(s);
  }
  const float* in[8];
  for (std::uint32_t i = 0; i < 8; ++i) in[i] = ch[i].data();
  std::vector<float> l1(n, 0.0f), r1(n, 0.0f), l2(n, 0.0f), r2(n, 0.0f), l3(n, 0.0f), r3(n, 0.0f), l4(n, 0.0f), r4(n, 0.0f);
  {
    float* out[2] = {l1.data(), r1.data()};
    SND_RT_SCOPE();
    BinauralProcess(a.st(), a.d, in, w, 8, out, n, p, 1.0f, 1.0f, nullptr);
  }
  Process(b, mono.data(), l2.data(), r2.data(), n, p);
  {
    float* out[2] = {l3.data(), r3.data()};
    SND_RT_SCOPE();
    BinauralProcess(c.st(), c.d, in, nullptr, 8, out, n, p, 1.0f, 1.0f, nullptr);
  }
  Kern d(48000, 1);
  d.Reset(p);
  Process(d, plain.data(), l4.data(), r4.data(), n, p);
  SND_CHECK(dsptest::MaxAbsDiff(l1.data(), l2.data(), n) < 2e-6f);
  SND_CHECK(dsptest::MaxAbsDiff(r1.data(), r2.data(), n) < 2e-6f);
  SND_CHECK(dsptest::MaxAbsDiff(l3.data(), l4.data(), n) < 2e-6f);
  SND_CHECK(dsptest::MaxAbsDiff(r3.data(), r4.data(), n) < 2e-6f);
}

// Design quality: values other than 0 / 1 behave as 1.
SND_TEST(IndepBinaural, QualityOutOfRangeIsPinna) {
  for (std::uint32_t q : {2u, 7u, 0xFFFFFFFFu}) {
    Kern a(48000, 1), b(48000, q);
    const BinauralParams pa = Params(a.d, 0.2, 0.5, 0.84, 1), pb = Params(b.d, 0.2, 0.5, 0.84, 1);
    SND_CHECK(SameBits(&pa, &pb, sizeof(pa)));
    a.Reset(pa), b.Reset(pb);
    const std::vector<float> x = NoiseVec(1024, 9);
    std::vector<float> l1(1024, 0.0f), r1(1024, 0.0f), l2(1024, 0.0f), r2(1024, 0.0f);
    Process(a, x.data(), l1.data(), r1.data(), 1024, pa);
    Process(b, x.data(), l2.data(), r2.data(), 1024, pb);
    SND_CHECK(SameBits(l1.data(), l2.data(), 4096) && SameBits(r1.data(), r2.data(), 4096));
  }
}

// ================================================================ measured responses vs the analytic model

// Quality 0, static: each ear's measured magnitude equals gain x |Lagrange(u)| x
// |head shadow| x |rear shelf| (all recomputed here from the brief, not from the
// kernel's params) within 0.05 dB, at 44.1 / 48 / 96 kHz, several directions,
// 100 Hz .. 16 kHz. Sanity pins at 48 kHz from the brief: ILD of the shadow
// shelves 0.70 dB at 200 Hz, 15.98 dB at 6 kHz; near ear +8.30 dB at 6 kHz.
SND_TEST(IndepBinaural, MeasuredResponseMatchesAnalyticModel) {
  const double freqs[] = {100, 200, 500, 1000, 3000, 6000, 10000, 16000};
  const Dir dirs[] = {FromAngles(0, 0), FromAngles(90, 0), FromAngles(-30, 0), FromAngles(135, 0),
                      FromAngles(180, 0), FromAngles(60, 40), FromAngles(-110, -20)};
  double worst = 0.0;
  int bad = 0;
  for (std::uint32_t rate : {44100u, 48000u, 96000u}) {
    BinauralDesign d{};
    BinauralDesignInit(&d, rate, 0);
    for (const Dir& v : dirs) {
      const Ref e = Expected(rate, 0, v);
      const BinauralParams p = Params(d, v);
      for (double f : freqs) {
        double amp[2];
        MeasureEars(rate, 0, p, f, amp);
        for (int ear = 0; ear < 2; ++ear) {
          const double err = std::fabs(dsptest::Db(amp[ear]) - dsptest::Db(EarMag(e, ear, f, rate)));
          worst = std::max(worst, err);
          if (!(err <= 0.05) && bad++ < 10)
            snd::test::Note("rate %u dir (%.2f %.2f %.2f) %g Hz ear %d: %.3f dB, expected %.3f dB", rate, v.x, v.y, v.z, f, ear,
                            dsptest::Db(amp[ear]), dsptest::Db(EarMag(e, ear, f, rate)));
        }
      }
    }
  }
  snd::test::Note("worst deviation from the analytic model: %.4f dB", worst);
  SND_CHECK_EQ(bad, 0);
  // Brief's pins (shadow shelves only) recomputed by this file's model.
  const Ref e = Expected(48000, 0, {1, 0, 0, 1});
  auto sh = [&](int ear, double f) { return ShelfMag(e.b0[ear], e.b1[ear], e.shadowA1, 2 * kPi * f / 48000.0); };
  SND_CHECK_NEAR(dsptest::Db(sh(1, 200) / sh(0, 200)), 0.70, 0.005);
  SND_CHECK_NEAR(dsptest::Db(sh(1, 6000) / sh(0, 6000)), 15.98, 0.005);
  SND_CHECK_NEAR(dsptest::Db(sh(1, 6000)), 8.30, 0.005);
  double amp[2];
  BinauralDesign d{};
  BinauralDesignInit(&d, 48000, 0);
  MeasureEars(48000, 0, Params(d, 1, 0, 0, 1), 6000, amp);
  snd::test::Note("90 deg @48k measured: near %.2f dB far %.2f dB re kEarGain at 6 kHz (ILD %.2f dB incl. Lagrange loss)",
                  dsptest::Db(amp[1] / kEarGain), dsptest::Db(amp[0] / kEarGain), dsptest::Db(amp[1] / amp[0]));
  SND_CHECK_NEAR(dsptest::Db(amp[1] / kEarGain), 8.30, 0.06);
  MeasureEars(48000, 0, Params(d, 1, 0, 0, 1), 200, amp);
  SND_CHECK_NEAR(dsptest::Db(amp[1] / amp[0]), 0.70, 0.06);
}

// Rear shelf: z = -1 vs z = +1 (x = 0, delays integer): level difference on both
// ears equals the analytic shelf at 300 Hz / 5 / 10 / 16 kHz within 0.05 dB;
// pins at 48 kHz -0.01 / -2.04 / -4.29 / -5.56 dB (+-0.01, brief).
SND_TEST(IndepBinaural, RearShelfMeasured) {
  const double freqs[] = {300, 5000, 10000, 16000};
  const double pins48[] = {-0.01, -2.04, -4.29, -5.56};
  for (std::uint32_t rate : {44100u, 48000u, 96000u}) {
    BinauralDesign d{};
    BinauralDesignInit(&d, rate, 0);
    const Ref e = Expected(rate, 0, {0, 0, -1, 1});
    for (int i = 0; i < 4; ++i) {
      double back[2], front[2];
      MeasureEars(rate, 0, Params(d, 0, 0, -1, 1), freqs[i], back);
      MeasureEars(rate, 0, Params(d, 0, 0, 1, 1), freqs[i], front);
      const double expect = dsptest::Db(ShelfMag(e.rearB0, e.rearB1, e.rearA1, 2 * kPi * freqs[i] / rate));
      for (int ear = 0; ear < 2; ++ear) SND_CHECK_NEAR(dsptest::Db(back[ear] / front[ear]), expect, 0.05);
      if (rate == 48000) {
        SND_CHECK_NEAR(expect, pins48[i], 0.006);
        snd::test::Note("rear shelf @48k %5.0f Hz: measured %.3f dB, analytic %.3f dB", freqs[i], dsptest::Db(back[0] / front[0]), expect);
      }
    }
  }
}

// Near field at 90 deg: (ILD at 0.2 m) - (ILD at 2 m) = 5.0909 dB at 200 Hz and
// at 6 kHz (broadband), +-0.05 dB; d >= 1 m adds nothing.
SND_TEST(IndepBinaural, NearFieldIldMeasured) {
  BinauralDesign d{};
  BinauralDesignInit(&d, 48000, 0);
  for (double f : {200.0, 6000.0}) {
    double n02[2], n2[2], n1[2];
    MeasureEars(48000, 0, Params(d, 1, 0, 0, 0.2), f, n02);
    MeasureEars(48000, 0, Params(d, 1, 0, 0, 2.0), f, n2);
    MeasureEars(48000, 0, Params(d, 1, 0, 0, 1.0), f, n1);
    const double extra = dsptest::Db(n02[1] / n02[0]) - dsptest::Db(n2[1] / n2[0]);
    snd::test::Note("near-field extra ILD at %g Hz: %.3f dB (expected %.3f)", f, extra, 6.0 * 4.0 / (1.0 / 0.175 - 1.0));
    SND_CHECK_NEAR(extra, 6.0 * 4.0 / (1.0 / 0.175 - 1.0), 0.05);
    SND_CHECK_NEAR(dsptest::Db(n1[1] / n1[0]), dsptest::Db(n2[1] / n2[0]), 1e-4);
  }
}

// Low-frequency power: 150 Hz tone, azimuth in 15 deg steps: L^2 + R^2 within
// +-0.5 dB of the constant-power pan (sum of squared gains 1), and equal to the
// analytic model within 0.05 dB.
SND_TEST(IndepBinaural, PowerMatchesPanAtLowFrequency) {
  BinauralDesign d{};
  BinauralDesignInit(&d, 48000, 0);
  double lo = 1e9, hi = -1e9;
  for (int az = -180; az < 180; az += 15) {
    const Dir v = FromAngles(az, 0);
    double amp[2];
    MeasureEars(48000, 0, Params(d, v), 150.0, amp);
    const double pdb = 10.0 * std::log10(amp[0] * amp[0] + amp[1] * amp[1]);
    const Ref e = Expected(48000, 0, v);
    const double m0 = EarMag(e, 0, 150, 48000), m1 = EarMag(e, 1, 150, 48000);
    SND_CHECK_NEAR(pdb, 10.0 * std::log10(m0 * m0 + m1 * m1), 0.05);
    SND_CHECK_NEAR(pdb, 0.0, 0.5);
    lo = std::min(lo, pdb), hi = std::max(hi, pdb);
  }
  snd::test::Note("150 Hz power re the constant-power pan: %.3f .. %.3f dB", lo, hi);
}

// Pinna (quality 1): the deepest notch of the frontal response in 4..16 kHz
// rises monotonically with elevation from -30 to +60 deg (structure only; the
// expected notch is that of the brief's FIR evaluated in double at the expected
// delays, reported side by side). Quality 0: response independent of y.
SND_TEST(IndepBinaural, PinnaNotchMovesWithElevation) {
  const std::uint32_t rate = 48000, n = 256;
  Kern k(rate, 1);
  double prev = 0.0;
  bool mono = true;
  for (int el = -30; el <= 60; el += 15) {
    const Dir v = FromAngles(0, el);
    std::vector<float> l, r;
    ImpulseResponse(k, Params(k.d, v), n, &l, &r);
    double bestF = 0.0, bestM = 1e9;
    for (int fi = 0; fi <= 1200; ++fi) {
      const double f = 4000.0 + 10.0 * fi;
      std::complex<double> s = 0.0;
      for (std::uint32_t i = 0; i < n; ++i) s += static_cast<double>(l[i]) * std::polar(1.0, -2 * kPi * f * i / rate);
      if (std::abs(s) < bestM) bestM = std::abs(s), bestF = f;
    }
    // the brief's FIR at the expected delays
    const Ref e = Expected(rate, 1, v);
    double refF = 0.0, refM = 1e9;
    for (int fi = 0; fi <= 1200; ++fi) {
      const double f = 4000.0 + 10.0 * fi;
      std::complex<double> s = 1.0;
      for (unsigned i = 0; i < kBinauralPinnaTaps; ++i) s += kPinnaDepth * kPinnaRho[i] * std::polar(1.0, -2 * kPi * f * e.pinna[i] / rate);
      if (std::abs(s) < refM) refM = std::abs(s), refF = f;
    }
    snd::test::Note("elevation %+3d: kernel notch %.0f Hz, model FIR notch %.0f Hz", el, bestF, refF);
    if (el > -30) SND_CHECK(bestF > prev);
    SND_CHECK_MSG(std::fabs(bestF - refF) <= 0.03 * refF, "elevation %d: notch %.0f Hz vs model %.0f Hz", el, bestF, refF);
    prev = bestF;
    mono = mono && SameBits(l.data(), r.data(), n * 4);
  }
  SND_CHECK(mono);
  Kern k0(rate, 0);
  std::vector<float> a, b, c, dd;
  ImpulseResponse(k0, Params(k0.d, 0, 0.0, 1, 1), n, &a, &b);
  ImpulseResponse(k0, Params(k0.d, 0, 0.5, std::sqrt(0.75), 1), n, &c, &dd);
  SND_CHECK(SameBits(a.data(), c.data(), n * 4));
}

// Mono compatibility (F9): a lateral source combs in the mono sum L + R. The
// notch is measured and reported (expected near 1 / (2 ITD) = 762 Hz at 90 deg,
// shallower than a pure comb because the shadow makes the ears unequal); only
// its existence is asserted. Median plane: L + R = 2 L, no notch.
SND_TEST(IndepBinaural, MonoSumCombNotch) {
  const std::uint32_t rate = 48000, n = 1024;
  Kern k(rate, 0);
  for (int az : {90, 45, 30, 0}) {
    std::vector<float> l, r;
    ImpulseResponse(k, Params(k.d, FromAngles(az, 0)), n, &l, &r);
    double worstRel = 1e9, worstF = 0.0;
    for (int fi = 0; fi <= 780; ++fi) {
      const double f = 100.0 + 5.0 * fi;
      std::complex<double> hl = 0.0, hr = 0.0;
      for (std::uint32_t i = 0; i < n; ++i) {
        const std::complex<double> w = std::polar(1.0, -2 * kPi * f * i / rate);
        hl += static_cast<double>(l[i]) * w, hr += static_cast<double>(r[i]) * w;
      }
      const double rel = std::abs(hl + hr) / (std::abs(hl) + std::abs(hr));
      if (rel < worstRel) worstRel = rel, worstF = f;
    }
    const double th = std::asin(std::sin(az * kDeg));
    const double itdS = kA / kC * (th + std::sin(th));
    snd::test::Note("mono sum az %2d: deepest notch %.0f Hz, %.1f dB re |L|+|R| (1/(2 ITD) = %.0f Hz)", az, worstF,
                    dsptest::Db(worstRel), itdS > 0 ? 0.5 / itdS : 0.0);
    if (az == 90) SND_CHECK(dsptest::Db(worstRel) < -6.0);
    if (az == 0) SND_CHECK(dsptest::Db(worstRel) > -1e-3);
  }
}

// ================================================================ robustness

// After the input stops the output becomes exactly 0 (well within one second)
// and never contains a denormal; also after a loud input.
SND_TEST(IndepBinaural, SilenceDecaysToExactZero) {
  for (std::uint32_t rate : {8000u, 48000u, 192000u}) {
    for (std::uint32_t q : {0u, 1u}) {
      Kern k(rate, q);
      const BinauralParams p = Params(k.d, 0.7, 0.1, -0.7, 0.3);
      k.Reset(p);
      std::vector<float> x = NoiseVec(rate / 4, 5, 1.0f), l(rate / 4, 0.0f), r(rate / 4, 0.0f);
      Process(k, x.data(), l.data(), r.data(), rate / 4, p);
      std::fill(x.begin(), x.end(), 0.0f);
      bool denormal = false;
      std::uint32_t lastNonZero = 0;
      for (std::uint32_t pos = 0; pos < rate; pos += 256) {
        std::fill(l.begin(), l.end(), 0.0f), std::fill(r.begin(), r.end(), 0.0f);
        Process(k, x.data(), l.data(), r.data(), 256, p);
        denormal = denormal || HasDenormal(l.data(), 256) || HasDenormal(r.data(), 256);
        for (std::uint32_t i = 0; i < 256; ++i)
          if (l[i] != 0.0f || r[i] != 0.0f) lastNonZero = pos + i;
      }
      SND_CHECK(!denormal);
      SND_CHECK_MSG(lastNonZero + 1024 < rate, "rate %u q%u: last non-zero output at frame %u", rate, q, lastNonZero);
      if (rate == 48000) snd::test::Note("q%u: exact silence %u frames after the input stopped (ring %u)", q, lastNonZero + 1, k.d.ringFrames);
    }
  }
}

// NaN / inf input bursts, NaN weights: the output is finite from the next
// block on and, after the ring length, bit-identical to a fresh state that was
// reset with the reached parameters at the same point. Non-finite target fields
// keep the current value.
SND_TEST(IndepBinaural, NonFiniteInputRecovers) {
  const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
  for (std::uint32_t q : {0u, 1u}) {
    for (int kind = 0; kind < 4 * 3; ++kind) {  // (NaN, +inf, -inf sample, NaN weight) x burst at 0 / 10 / last frame
      const std::uint32_t at = kind / 4 == 0 ? 0u : kind / 4 == 1 ? 10u : 255u;
      Kern k(48000, q);
      const BinauralParams p = Params(k.d, 0.6, 0.0, 0.8, 1);
      k.Reset(p);
      const std::uint32_t blk = 256;
      std::vector<float> x = NoiseVec(blk, 3), l(blk, 0.0f), r(blk, 0.0f);
      Process(k, x.data(), l.data(), r.data(), blk, p);
      std::vector<float> bad = x;
      bad[at] = kind % 4 == 0 ? nan : kind % 4 == 1 ? inf : kind % 4 == 2 ? -inf : x[at];
      if (kind % 4 == 3) {  // NaN weight
        const float* in[1] = {x.data()};
        float* out[2] = {l.data(), r.data()};
        const float w[1] = {nan};
        SND_RT_SCOPE();
        BinauralProcess(k.st(), k.d, in, w, 1, out, blk, p, 1.0f, 1.0f, nullptr);
      } else {
        Process(k, bad.data(), l.data(), r.data(), blk, p);
      }
      const BinauralParams reached = k.Current();
      Kern fresh(48000, q);
      fresh.Reset(reached);
      const std::uint32_t after = 4 * blk;
      const std::vector<float> y = NoiseVec(after, 8);
      std::vector<float> l1(after, 0.0f), r1(after, 0.0f), l2(after, 0.0f), r2(after, 0.0f);
      for (std::uint32_t pos = 0; pos < after; pos += blk) {
        Process(k, y.data() + pos, l1.data() + pos, r1.data() + pos, blk, p);
        Process(fresh, y.data() + pos, l2.data() + pos, r2.data() + pos, blk, p);
      }
      SND_CHECK_MSG(AllFinite(l1.data(), after) && AllFinite(r1.data(), after), "q%u kind %d: output not finite after the burst", q, kind);
      const std::uint32_t from = k.d.ringFrames;
      SND_CHECK_MSG(SameBits(l1.data() + from, l2.data() + from, (after - from) * 4) &&
                        SameBits(r1.data() + from, r2.data() + from, (after - from) * 4),
                    "q%u kind %d: not equal to a fresh state after the ring length", q, kind);
    }
    // Non-finite target fields keep the current value.
    Kern k(48000, q);
    const BinauralParams p = Params(k.d, 0.6, 0.0, 0.8, 1);
    k.Reset(p);
    BinauralParams t = p;
    t.ear[0].delay = nan, t.ear[1].b0 = inf, t.ear[0].gain = nan, t.rearB1 = -inf;
    if (q == 1) t.pinnaDelay[2] = nan;
    std::vector<float> x = NoiseVec(512, 4), l(512, 0.0f), r(512, 0.0f);
    Process(k, x.data(), l.data(), r.data(), 512, t);
    const BinauralParams cur = k.Current();
    SND_CHECK(AllFinite(l.data(), 512) && AllFinite(r.data(), 512));
    SND_CHECK(SameBits(&cur, &p, sizeof(p)));
  }
}

// ================================================================ SpeakerAzimuth

// Every layout and channel against the table in pan.hpp / the brief (positive =
// right): false for LFE, for channels outside the layout and for an unknown layout.
SND_TEST(IndepBinaural, SpeakerAzimuthTable) {
  constexpr double kNo = 1000.0;
  struct L {
    SpeakerLayout layout;
    double deg[8];
  };
  const L table[] = {
      {SpeakerLayout::Mono, {0, kNo, kNo, kNo, kNo, kNo, kNo, kNo}},
      {SpeakerLayout::Stereo, {-30, 30, kNo, kNo, kNo, kNo, kNo, kNo}},
      {SpeakerLayout::Quad, {-45, 45, -135, 135, kNo, kNo, kNo, kNo}},
      {SpeakerLayout::Surround51, {-30, 30, 0, kNo, -110, 110, kNo, kNo}},
      {SpeakerLayout::Surround71, {-30, 30, 0, kNo, -150, 150, -90, 90}},
  };
  for (const L& t : table) {
    for (std::uint32_t ch = 0; ch < 12; ++ch) {
      float rad = 12345.0f;
      const bool ok = SpeakerAzimuth(t.layout, ch, &rad);
      const double expect = ch < 8 ? t.deg[ch] : kNo;
      if (expect == kNo) {
        SND_CHECK_MSG(!ok, "layout %u channel %u should have no azimuth", static_cast<unsigned>(t.layout), ch);
      } else {
        SND_CHECK_MSG(ok, "layout %u channel %u", static_cast<unsigned>(t.layout), ch);
        SND_CHECK_NEAR(rad, expect * kDeg, 1e-6);
      }
    }
    const int lfe = LayoutLfeChannel(t.layout);
    if (lfe >= 0) {
      float rad = 0.0f;
      SND_CHECK(!SpeakerAzimuth(t.layout, static_cast<std::uint32_t>(lfe), &rad));
    }
    float rad = 0.0f;
    SND_CHECK(!SpeakerAzimuth(t.layout, LayoutChannels(t.layout), &rad));
    SND_CHECK(!SpeakerAzimuth(t.layout, 0xFFFFFFFFu, &rad));
  }
  float rad = 0.0f;
  SND_CHECK(!SpeakerAzimuth(static_cast<SpeakerLayout>(5), 0, &rad));
  SND_CHECK(!SpeakerAzimuth(static_cast<SpeakerLayout>(0xFFFFFFFFu), 0, &rad));
}

// ================================================================ cross-build identity

// Scalar vs SIMD build (dsp_test / dsp_test_scalar), gcc / clang, sanitizers:
// the same inputs produce the same bits. The hash depends only on IEEE add /
// multiply / divide, conversions and std::floor (exact), never on a libm function
// that is not correctly rounded (sin, tan, asin, pow ... differ in the last bit
// between glibc, the Microsoft UCRT and Apple's libm):
//  - BinauralDesign is filled by hand (ringFrames 64, a1 of both shelves as float
//    literals; shadowK / rearK / sampleRate are set but BinauralProcess does not
//    read them), not by BinauralDesignInit;
//  - BinauralParams are hand-built literal sets (integer and fractional ear delays,
//    pinna delays, both qualities), with ramps between them (slew-limited delays);
//  - the input is dsptest::Noise (integer xorshift, scaled by a power of two);
//  - hashed: everything BinauralProcess writes (both outputs, accumulated onto a
//    non-zero start, and lastOut) and BinauralCurrentParams after each block.
// Not covered: ComputeBinauralParams and BinauralDesignInit (libm; checked against
// the analytic model with tolerances elsewhere in this file). The constant is NOT a
// correctness reference: it was taken from the gcc build of this commit (pattern
// indep_fft_test.cpp) and must be equal in every configuration; a deliberate change
// of the kernel's arithmetic updates it.
SND_TEST(IndepBinaural, BitExactChecksumAcrossBuilds) {
  std::uint64_t h = 1469598103934665603ull;
  BinauralParams sets[4]{};
  sets[0].ear[0] = {1.0f, 1.0f, -0.85f, 0.70710678f};
  sets[0].ear[1] = {1.0f, 1.0f, -0.85f, 0.70710678f};
  sets[0].rearB0 = 1.0f, sets[0].rearB1 = -0.5f;
  sets[1].ear[0] = {7.25f, 0.375f, -0.25f, 0.5f};
  sets[1].ear[1] = {2.0f, 1.875f, -1.125f, 0.875f};
  sets[1].rearB0 = 0.75f, sets[1].rearB1 = -0.3125f;
  sets[2].ear[0] = {12.0f, 0.3720535f, -0.6f, 0.62f};
  sets[2].ear[1] = {3.6875f, 2.643985f, -1.9f, 0.81f};
  sets[2].rearB0 = 0.6f, sets[2].rearB1 = -0.2f;
  sets[3].ear[0] = {5.5f, 1.25f, -0.5f, 1.0f};
  sets[3].ear[1] = {30.75f, 0.5f, -0.125f, 0.25f};
  sets[3].rearB0 = 0.9375f, sets[3].rearB1 = -0.4375f;
  const float pinna[4][kBinauralPinnaTaps] = {
      {2.0f, 4.0f, 7.0f, 11.0f, 13.0f}, {1.5f, 3.25f, 6.75f, 10.5f, 12.125f}, {0.0f, 4.5f, 8.0f, 14.25f, 20.5f}, {3.0f, 5.0f, 9.5f, 12.0f, 16.75f}};
  for (int i = 0; i < 4; ++i) std::memcpy(sets[i].pinnaDelay, pinna[i], sizeof(pinna[i]));
  for (std::uint32_t q : {0u, 1u}) {
    BinauralDesign d{};
    d.sampleRate = 48000, d.quality = q, d.ringFrames = 64, d.reserved = 0;
    d.shadowK = 96000.0f, d.shadowA1 = -0.84863281f, d.rearK = 96000.0f, d.rearA1 = -0.5f;
    dsptest::AlignedMem mem(BinauralStateBytes(48000) + 64, dsptest::kDirty);
    {
      SND_RT_SCOPE();
      BinauralReset(mem.get(), BinauralStateBytes(48000), d, sets[0]);
    }
    dsptest::Noise nz(2026u + q);
    const std::uint32_t blocks[] = {256, 1, 37, 512, 100, 64, 3, 700, 255, 1024, 128, 9};
    for (std::uint32_t b = 0; b < 24; ++b) {
      const std::uint32_t n = blocks[b % 12];
      std::vector<float> x(n), l(n), r(n);
      for (std::uint32_t i = 0; i < n; ++i) x[i] = nz.Next(0.75f), l[i] = nz.Next(0.125f), r[i] = nz.Next(0.125f);
      const float* in[1] = {x.data()};
      float* out[2] = {l.data(), r.data()};
      float last[2] = {kSentinel, kSentinel};
      const float g0 = static_cast<float>(b % 5) * 0.25f, g1 = static_cast<float>((b + 2) % 5) * 0.25f;
      {
        SND_RT_SCOPE();
        BinauralProcess(mem.get(), d, in, nullptr, 1, out, n, sets[(b * 3 + 1) % 4], g0, g1, last);
      }
      BinauralParams cur{};
      SND_CHECK(BinauralCurrentParams(mem.get(), &cur));
      h = Fnv(l.data(), n, h);
      h = Fnv(r.data(), n, h);
      h = Fnv(last, 2, h);
      h = Fnv(reinterpret_cast<const float*>(&cur), sizeof(cur) / 4, h);
    }
  }
  snd::test::Note("binaural checksum %016llx", static_cast<unsigned long long>(h));
  constexpr std::uint64_t kExpected = 0x4c68c5f303aecb00ull;
  SND_CHECK_EQ(h, kExpected);
}
