// Parametric binaural renderer (snd/dsp/binaural.hpp): parameter model, state
// layout and the per-block kernel.
#include "snd/dsp/binaural.hpp"

#include <cmath>
#include <cstring>

#include "detail.hpp"

namespace snd::dsp {

namespace {

using detail::At;

constexpr double kPi = detail::kPi;

// ---- parameter model (double precision, pure) ----

struct UnitDir {
  double x, y, z, d;
};

// Normalised direction; a zero-length or non-finite vector is the front. Scaling by the largest
// component first keeps huge finite vectors finite. Negation of x commutes with every step.
UnitDir Normalise(const BinauralDirection& in) noexcept {
  UnitDir u{0.0, 0.0, 1.0, 1.0};
  const double x = static_cast<double>(in.x), y = static_cast<double>(in.y), z = static_cast<double>(in.z);
  const double m = detail::Max(std::fabs(x), detail::Max(std::fabs(y), std::fabs(z)));
  const bool finite = std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
  if (finite && m > 0.0) {
    const double sx = x / m, sy = y / m, sz = z / m;
    const double len = std::sqrt(sx * sx + sy * sy + sz * sz);
    u.x = sx / len;
    u.y = sy / len;
    u.z = sz / len;
  }
  const double d = static_cast<double>(in.distance);
  u.d = std::isnan(d) ? kNearFieldRefM : (d < 0.0 ? 0.0 : d);
  return u;
}

struct Shelf {
  double k, pole;  // bilinear K = pole / tan(pole / 2 rate), pole after the Nyquist guard
};

Shelf ShelfFor(double pole, std::uint32_t rate) noexcept {
  const double fs = static_cast<double>(rate == 0 ? 1u : rate);
  const double maxPole = kMaxPoleFraction * kPi * fs;
  const double p = pole < maxPole ? pole : maxPole;
  return Shelf{p / std::tan(p / (2.0 * fs)), p};
}

// First-order shelf H(s) = (alpha s + p) / (s + p) after the bilinear transform: DC gain 1, Nyquist gain alpha.
void ShelfCoefs(const Shelf& s, double alpha, float* b0, float* b1) noexcept {
  const double den = s.k + s.pole;
  *b0 = static_cast<float>((alpha * s.k + s.pole) / den);
  *b1 = static_cast<float>((s.pole - alpha * s.k) / den);
}

float ShelfA1(const Shelf& s) noexcept { return static_cast<float>((s.pole - s.k) / (s.k + s.pole)); }

double ShadowAlpha(double thetaE) noexcept {
  return kShadowAlphaBase + kShadowAlphaDepth * std::cos(kShadowAlphaFreq * thetaE);
}

// Normalised head-shadow alpha of an ear whose incidence cosine is c (= +xl right, -xl left).
double ShadowAlphaN(double c) noexcept {
  const double ref = ShadowAlpha(std::acos(0.0));
  const double a = ShadowAlpha(std::acos(detail::Clamp(c, -1.0, 1.0))) / ref;
  return detail::Clamp(a, kShadowAlphaMin, kShadowAlphaMax);
}

// Broadband near-field ILD in dB for lateral amount ax = |xl| at distance d.
double NearFieldDb(double ax, double d) noexcept {
  if (!(d < kNearFieldRefM)) return 0.0;
  double f = 1.0;
  if (d > 0.0) {
    f = (1.0 / d - 1.0 / kNearFieldRefM) / (1.0 / kNearFieldMinM - 1.0 / kNearFieldRefM);
    f = detail::Clamp(f, 0.0, 1.0);
  }
  return kNearFieldMaxDb * ax * f;
}

void EarParams(const BinauralDesign& d, double xl, BinauralParams* out) noexcept {
  const double fs = static_cast<double>(d.sampleRate);
  const double ax = detail::Min(1.0, std::fabs(xl));
  const double thetaL = std::asin(ax);
  const double itdFrames = kHeadRadiusM / kBinauralSoundSpeed * (thetaL + std::sin(thetaL)) * fs;
  const float far = static_cast<float>(static_cast<double>(kBaseDelayFrames) + itdFrames);
  out->ear[0].delay = xl > 0.0 ? far : kBaseDelayFrames;  // left is the far ear for a source on the right
  out->ear[1].delay = xl < 0.0 ? far : kBaseDelayFrames;
  const Shelf sh = ShelfFor(kShadowPoleRad, d.sampleRate);
  ShelfCoefs(sh, ShadowAlphaN(-xl), &out->ear[0].b0, &out->ear[0].b1);
  ShelfCoefs(sh, ShadowAlphaN(xl), &out->ear[1].b0, &out->ear[1].b1);
}

void NearFieldGains(double xl, double dist, BinauralParams* out) noexcept {
  const double ild = NearFieldDb(detail::Min(1.0, std::fabs(xl)), dist);
  const double ear = static_cast<double>(kEarGain);
  const float nearG = static_cast<float>(ear * std::pow(10.0, ild / 40.0));
  const float farG = static_cast<float>(ear * std::pow(10.0, -ild / 40.0));
  out->ear[0].gain = xl < 0.0 ? nearG : (xl > 0.0 ? farG : kEarGain);
  out->ear[1].gain = xl > 0.0 ? nearG : (xl < 0.0 ? farG : kEarGain);
}

void PinnaParams(const BinauralDesign& d, double xl, const UnitDir& u, BinauralParams* out) noexcept {
  for (unsigned n = 0; n < kBinauralPinnaTaps; ++n) out->pinnaDelay[n] = 0.0f;
  if (d.quality == kBinauralQualityBasic) return;
  // cos(theta' / 2) is even in theta', so |xl| keeps the delays identical for x and -x.
  const double thetaP = std::atan2(std::fabs(xl), std::fabs(u.z));
  const double phi = std::asin(detail::Clamp(u.y, -1.0, 1.0));
  const double c = std::cos(thetaP * 0.5);
  const double fs = static_cast<double>(d.sampleRate);
  for (unsigned n = 0; n < kBinauralPinnaTaps; ++n) {
    const double tau = (kPinnaA[n] * c * std::sin(kPinnaD[n] * (kPi * 0.5 - phi)) + kPinnaB[n]) / kPinnaTimeBase;
    out->pinnaDelay[n] = static_cast<float>(detail::Min(kMaxPinnaSeconds, tau) * fs);
  }
}

// ---- state ----

struct Header {
  std::uint32_t ringFrames;  // 0 = unusable state
  std::uint32_t write;       // ring index of the sample written last (shared by both rings)
  std::uint32_t ringP;       // offset of ring P (mixed input, read by the pinna FIR)
  std::uint32_t ringI;       // offset of ring I (after pinna and rear shelf, read by the ear delays)
  float rearS1, rearY1;
  float shS1[2], shY1[2];
  BinauralParams cur;
};

struct Layout {
  std::uint32_t ringP, ringI;
  std::size_t bytes;
};

Layout LayoutFor(std::uint32_t ringFrames) noexcept {
  detail::Carver c(nullptr, 0);
  c.Take<Header>(1);
  Layout l{};
  l.ringP = c.Take<float>(ringFrames);
  l.ringI = c.Take<float>(ringFrames);
  l.bytes = c.Size();
  return l;
}

float Finite(float v, float fallback) noexcept { return std::isfinite(v) ? v : fallback; }

float MaxDelay(std::uint32_t ringFrames) noexcept { return static_cast<float>(ringFrames - 4u); }

// Non-finite fields -> fallback's field; delays clamped to the ring.
BinauralParams SanitizeParams(const BinauralParams& p, const BinauralParams& fallback, float maxDelay) noexcept {
  BinauralParams s = p;
  for (unsigned e = 0; e < 2; ++e) {
    s.ear[e].delay = detail::Clamp(Finite(p.ear[e].delay, fallback.ear[e].delay), 0.0f, maxDelay);
    s.ear[e].b0 = Finite(p.ear[e].b0, fallback.ear[e].b0);
    s.ear[e].b1 = Finite(p.ear[e].b1, fallback.ear[e].b1);
    s.ear[e].gain = Finite(p.ear[e].gain, fallback.ear[e].gain);
  }
  s.rearB0 = Finite(p.rearB0, fallback.rearB0);
  s.rearB1 = Finite(p.rearB1, fallback.rearB1);
  for (unsigned n = 0; n < kBinauralPinnaTaps; ++n)
    s.pinnaDelay[n] = detail::Clamp(Finite(p.pinnaDelay[n], fallback.pinnaDelay[n]), 0.0f, maxDelay);
  return s;
}

float Slew(float target, float current, float limit) noexcept {
  return detail::Clamp(target, current - limit, current + limit);
}

// ---- kernel ----

// Linear ramp over a block (D-26): value at frame i = start + step * i.
struct Ramp {
  float start, step;
  float At(std::uint32_t i) const noexcept { return start + step * static_cast<float>(i); }
};

Ramp MakeRamp(float from, float to, std::uint32_t frames) noexcept {
  return Ramp{from, from == to ? 0.0f : (to - from) / static_cast<float>(frames)};
}

struct EarRamps {
  Ramp delay, b0, b1, gain;
};

struct Ramps {
  EarRamps ear[2];
  Ramp rearB0, rearB1, gain;
  Ramp pinna[kBinauralPinnaTaps];
};

// 3rd-order Lagrange read. `at` = ring index of delay 0; delay in [0, ringFrames - 4].
// base = max(0, floor(D) - 1), u = D - base, taps at delays base .. base + 3.
float ReadLagrange(const float* ring, std::uint32_t mask, std::uint32_t at, float delay) noexcept {
  float baseF = std::floor(delay) - 1.0f;
  baseF = baseF < 0.0f ? 0.0f : baseF;
  const float u = delay - baseF;
  const float u1 = u - 1.0f, u2 = u - 2.0f, u3 = u - 3.0f;
  constexpr float kSixth = 1.0f / 6.0f;
  const float h0 = -(u1 * u2 * u3) * kSixth;
  const float h1 = (u * u2 * u3) * 0.5f;
  const float h2 = -(u * u1 * u3) * 0.5f;
  const float h3 = (u * u1 * u2) * kSixth;
  const std::uint32_t i0 = (at - static_cast<std::uint32_t>(baseF)) & mask;
  return h0 * ring[i0] + h1 * ring[(i0 - 1u) & mask] + h2 * ring[(i0 - 2u) & mask] + h3 * ring[(i0 - 3u) & mask];
}

// Ring P[w0 + 1 + j] = sum_c weights[c] in[c][i0 + j], j < n.
void MixStage(float* ringP, std::uint32_t mask, std::uint32_t w0, const float* const* in, const float* weights,
              std::uint32_t inChannels, std::uint32_t i0, std::uint32_t n) noexcept {
  for (std::uint32_t j = 0; j < n; ++j) ringP[(w0 + 1u + j) & mask] = 0.0f;
  if (in == nullptr) return;
  for (std::uint32_t c = 0; c < inChannels; ++c) {
    const float* x = in[c];
    if (x == nullptr) continue;
    const float w = weights != nullptr ? weights[c] : 1.0f;
    for (std::uint32_t j = 0; j < n; ++j) {
      float& dst = ringP[(w0 + 1u + j) & mask];
      dst = dst + w * x[i0 + j];
    }
  }
}

// p = m + kPinnaDepth sum rho_n m(t - tau_n) (quality 1), then the rear shelf; result into ring I.
void PinnaRearStage(Header* h, const BinauralDesign& d, const float* ringP, float* ringI, std::uint32_t mask,
                    std::uint32_t w0, std::uint32_t i0, std::uint32_t n, const Ramps& r) noexcept {
  const bool pinna = d.quality != kBinauralQualityBasic;
  float coef[kBinauralPinnaTaps];
  for (unsigned t = 0; t < kBinauralPinnaTaps; ++t) coef[t] = static_cast<float>(kPinnaDepth * kPinnaRho[t]);
  const float a1 = d.rearA1;
  float s1 = h->rearS1, y1 = h->rearY1;
  for (std::uint32_t j = 0; j < n; ++j) {
    const std::uint32_t at = (w0 + 1u + j) & mask;
    const std::uint32_t i = i0 + j;
    float p = ringP[at];
    if (pinna) {
      float echo = 0.0f;
      for (unsigned t = 0; t < kBinauralPinnaTaps; ++t) echo += coef[t] * ReadLagrange(ringP, mask, at, r.pinna[t].At(i));
      p = p + echo;
    }
    const float y = r.rearB0.At(i) * p + (r.rearB1.At(i) * s1 - a1 * y1);
    s1 = detail::FlushState(p);
    y1 = detail::FlushState(y);
    ringI[at] = y;
  }
  h->rearS1 = s1;
  h->rearY1 = y1;
}

// One ear: fractional delay -> head shadow -> x gain x g(i), accumulated into out[0 .. n).
float EarStage(const float* ringI, std::uint32_t mask, std::uint32_t w0, std::uint32_t i0, std::uint32_t n,
               const EarRamps& r, const Ramp& g, float a1, float* s1io, float* y1io, float* out) noexcept {
  float s1 = *s1io, y1 = *y1io, v = 0.0f;
  for (std::uint32_t j = 0; j < n; ++j) {
    const std::uint32_t i = i0 + j;
    const float x = ReadLagrange(ringI, mask, (w0 + 1u + j) & mask, r.delay.At(i));
    const float y = r.b0.At(i) * x + (r.b1.At(i) * s1 - a1 * y1);
    s1 = detail::FlushState(x);
    y1 = detail::FlushState(y);
    v = (y * r.gain.At(i)) * g.At(i);
    out[j] += v;
  }
  *s1io = s1;
  *y1io = y1;
  return v;
}

Ramps MakeRamps(const BinauralParams& c, const BinauralParams& t, std::uint32_t frames, float gainStart,
                float gainEnd) noexcept {
  Ramps r{};
  for (unsigned e = 0; e < 2; ++e) {
    r.ear[e].delay = MakeRamp(c.ear[e].delay, t.ear[e].delay, frames);
    r.ear[e].b0 = MakeRamp(c.ear[e].b0, t.ear[e].b0, frames);
    r.ear[e].b1 = MakeRamp(c.ear[e].b1, t.ear[e].b1, frames);
    r.ear[e].gain = MakeRamp(c.ear[e].gain, t.ear[e].gain, frames);
  }
  r.rearB0 = MakeRamp(c.rearB0, t.rearB0, frames);
  r.rearB1 = MakeRamp(c.rearB1, t.rearB1, frames);
  r.gain = MakeRamp(gainStart, gainEnd, frames);
  for (unsigned n = 0; n < kBinauralPinnaTaps; ++n) r.pinna[n] = MakeRamp(c.pinnaDelay[n], t.pinnaDelay[n], frames);
  return r;
}

// Target for this block: finite, inside the ring, delays slew-limited.
BinauralParams BlockTarget(const BinauralParams& cur, const BinauralParams& target, std::uint32_t frames,
                           std::uint32_t ringFrames) noexcept {
  BinauralParams t = SanitizeParams(target, cur, MaxDelay(ringFrames));
  const float limit = kMaxDelaySlew * static_cast<float>(frames);
  for (unsigned e = 0; e < 2; ++e) t.ear[e].delay = Slew(t.ear[e].delay, cur.ear[e].delay, limit);
  for (unsigned n = 0; n < kBinauralPinnaTaps; ++n) t.pinnaDelay[n] = Slew(t.pinnaDelay[n], cur.pinnaDelay[n], limit);
  return t;
}

// Frames per chunk: every frame of a chunk is written to the rings before it is read, so the
// oldest tap of the chunk's first frame (floor(D) + 2 back) must survive the chunk's writes.
std::uint32_t ChunkFrames(const BinauralParams& c, const BinauralParams& t, std::uint32_t ringFrames) noexcept {
  float dmax = 1.0f;
  for (unsigned e = 0; e < 2; ++e) dmax = detail::Max(dmax, detail::Max(c.ear[e].delay, t.ear[e].delay));
  for (unsigned n = 0; n < kBinauralPinnaTaps; ++n)
    dmax = detail::Max(dmax, detail::Max(c.pinnaDelay[n], t.pinnaDelay[n]));
  const std::uint32_t reach = static_cast<std::uint32_t>(std::floor(dmax)) + 3u;  // + 1 for rounding of the ramp
  return reach < ringFrames ? ringFrames - reach : 1u;
}

// A non-finite recursive state (NaN / Inf input) clears the filters and both rings.
void RecoverNonFinite(void* state, Header* h) noexcept {
  const float s[6] = {h->rearS1, h->rearY1, h->shS1[0], h->shY1[0], h->shS1[1], h->shY1[1]};
  bool finite = true;
  for (float v : s) finite = finite && std::isfinite(v);
  if (finite) return;
  h->rearS1 = h->rearY1 = 0.0f;
  h->shS1[0] = h->shY1[0] = h->shS1[1] = h->shY1[1] = 0.0f;
  std::memset(At<float>(state, h->ringP), 0, sizeof(float) * h->ringFrames);
  std::memset(At<float>(state, h->ringI), 0, sizeof(float) * h->ringFrames);
}

}  // namespace

std::uint32_t BinauralRingFrames(std::uint32_t sampleRate) noexcept {
  const double fs = static_cast<double>(sampleRate == 0 ? 1u : sampleRate);
  const double need = std::ceil(fs * (kMaxItdSeconds + kMaxPinnaSeconds)) + static_cast<double>(kBaseDelayFrames) + 4.0;
  std::uint32_t r = 8u;
  while (static_cast<double>(r) < need) r <<= 1u;
  return r;
}

void BinauralDesignInit(BinauralDesign* d, std::uint32_t sampleRate, std::uint32_t quality) noexcept {
  const std::uint32_t rate = sampleRate == 0 ? 1u : sampleRate;
  d->sampleRate = rate;
  d->quality = quality == kBinauralQualityBasic ? kBinauralQualityBasic : kBinauralQualityPinna;
  d->ringFrames = BinauralRingFrames(rate);
  d->reserved = 0;
  const Shelf sh = ShelfFor(kShadowPoleRad, rate);
  const Shelf rear = ShelfFor(2.0 * kPi * kRearPoleHz, rate);
  d->shadowK = static_cast<float>(sh.k);
  d->shadowA1 = ShelfA1(sh);
  d->rearK = static_cast<float>(rear.k);
  d->rearA1 = ShelfA1(rear);
}

void ComputeBinauralParams(const BinauralDesign& d, const BinauralDirection& dir, BinauralParams* out) noexcept {
  const UnitDir u = Normalise(dir);
  // Inside the head the lateral cues fade to the median plane.
  const double k = detail::Min(1.0, u.d / kHeadRadiusM);
  const double xl = u.x * k;
  EarParams(d, xl, out);
  NearFieldGains(xl, u.d, out);
  const double alphaR = 1.0 - (1.0 - kRearShelfMin) * detail::Max(0.0, -u.z);
  ShelfCoefs(ShelfFor(2.0 * kPi * kRearPoleHz, d.sampleRate), alphaR, &out->rearB0, &out->rearB1);
  PinnaParams(d, xl, u, out);
}

std::size_t BinauralStateBytes(std::uint32_t sampleRate) noexcept {
  return LayoutFor(BinauralRingFrames(sampleRate)).bytes;
}

void BinauralReset(void* state, std::size_t bytes, const BinauralDesign& d, const BinauralParams& p) noexcept {
  if (state == nullptr) return;
  std::memset(state, 0, bytes);
  const Layout l = LayoutFor(d.ringFrames);
  if (bytes < l.bytes || d.ringFrames < 8u) return;  // ringFrames stays 0: unusable
  auto* h = static_cast<Header*>(state);
  h->ringFrames = d.ringFrames;
  h->ringP = l.ringP;
  h->ringI = l.ringI;
  BinauralParams zero;
  std::memset(&zero, 0, sizeof(zero));
  h->cur = SanitizeParams(p, zero, MaxDelay(d.ringFrames));
}

void BinauralProcess(void* state, const BinauralDesign& d, const float* const* in, const float* weights,
                     std::uint32_t inChannels, float* const* out, std::uint32_t frames,
                     const BinauralParams& target, float gainStart, float gainEnd, float lastOut[2]) noexcept {
  if (lastOut != nullptr) lastOut[0] = lastOut[1] = 0.0f;
  if (state == nullptr || out == nullptr || frames == 0) return;
  auto* h = static_cast<Header*>(state);
  if (h->ringFrames == 0 || h->ringFrames != d.ringFrames) return;
  const BinauralParams t = BlockTarget(h->cur, target, frames, h->ringFrames);
  const Ramps r = MakeRamps(h->cur, t, frames, gainStart, gainEnd);
  const std::uint32_t mask = h->ringFrames - 1u;
  const std::uint32_t chunk = ChunkFrames(h->cur, t, h->ringFrames);
  float* ringP = At<float>(state, h->ringP);
  float* ringI = At<float>(state, h->ringI);
  float last[2] = {0.0f, 0.0f};
  for (std::uint32_t i0 = 0; i0 < frames; i0 += chunk) {
    const std::uint32_t n = detail::Min(chunk, frames - i0);
    const std::uint32_t w0 = h->write;
    MixStage(ringP, mask, w0, in, weights, inChannels, i0, n);
    PinnaRearStage(h, d, ringP, ringI, mask, w0, i0, n, r);
    for (unsigned e = 0; e < 2; ++e)
      last[e] = EarStage(ringI, mask, w0, i0, n, r.ear[e], r.gain, d.shadowA1, &h->shS1[e], &h->shY1[e], out[e] + i0);
    h->write = (w0 + n) & mask;
  }
  h->cur = t;
  RecoverNonFinite(state, h);
  if (lastOut != nullptr) {
    lastOut[0] = last[0];
    lastOut[1] = last[1];
  }
}

bool BinauralCurrentParams(const void* state, BinauralParams* out) noexcept {
  if (state == nullptr || out == nullptr) return false;
  const auto* h = static_cast<const Header*>(state);
  if (h->ringFrames == 0) return false;
  *out = h->cur;
  return true;
}

}  // namespace snd::dsp
