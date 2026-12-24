// Impact synthesis from base waveforms and difference parameters (design.md 9.6,
// behaviour in snd/physics/impact.h).
#include "snd/physics/impact.h"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::uint32_t kBankMagic = 0x4B4E4249u;    // "IBNK"
constexpr std::uint32_t kPlayerMagic = 0x59504D49u;  // "IMPY"
constexpr std::size_t kAlign = 64;
constexpr std::uint32_t kMaxActive = 4096;
constexpr std::uint32_t kMaxQueue = 65536;
constexpr double kAirDensity = 1.2;
constexpr double kSoundSpeed = 343.0;
constexpr int kPlateMaxIndex = 39;
constexpr double kBeamBetaL[] = {4.7300408, 7.8532046, 10.9956078, 14.1371655,
                                 17.2787596, 20.4203522, 23.5619449};
constexpr std::uint32_t kBeamModeCount = sizeof(kBeamBetaL) / sizeof(kBeamBetaL[0]);

bool Finite(float v) { return std::isfinite(v); }
bool Positive(float v) { return std::isfinite(v) && v > 0.0f; }
bool NonNegative(float v) { return std::isfinite(v) && v >= 0.0f; }
bool Poisson(float v) { return std::isfinite(v) && v >= 0.0f && v < 0.5f; }
bool RateOk(std::uint32_t fs) {
  return fs >= SND_IMPACT_MIN_SAMPLE_RATE && fs <= SND_IMPACT_MAX_SAMPLE_RATE;
}
// Modes kept by every built-in model: 20 Hz < f < 0.45 fs.
bool InBand(double f, std::uint32_t fs) { return f > 20.0 && f < 0.45 * static_cast<double>(fs); }
float Clamp01(float v) {
  if (!(v > 0.0f)) return 0.0f;
  return v < 1.0f ? v : 1.0f;
}

std::uintptr_t AlignUp(std::uintptr_t v, std::size_t a) { return (v + (a - 1)) & ~static_cast<std::uintptr_t>(a - 1); }

// Adds a + b to *acc, false on overflow.
bool AddSize(std::size_t* acc, std::size_t b) {
  if (*acc > std::numeric_limits<std::size_t>::max() - b) return false;
  *acc += b;
  return true;
}
bool MulSize(std::size_t a, std::size_t b, std::size_t* out) {
  if (a != 0 && b > std::numeric_limits<std::size_t>::max() / a) return false;
  *out = a * b;
  return true;
}

// ---------------------------------------------------------------------------
// Built-in models
// ---------------------------------------------------------------------------
bool BeamValid(const snd_impact_beam* b) {
  return b != nullptr && Positive(b->length_m) && Positive(b->thickness_m) && Positive(b->youngs_modulus_pa) &&
         Positive(b->density_kg_m3) && NonNegative(b->loss_factor) && NonNegative(b->base_damping);
}

double BeamFrequency(const snd_impact_beam* b, std::uint32_t k) {
  const double l = b->length_m;
  const double bl = kBeamBetaL[k];
  return bl * bl / (2.0 * kPi * l * l) * static_cast<double>(b->thickness_m) *
         std::sqrt(static_cast<double>(b->youngs_modulus_pa) / (12.0 * static_cast<double>(b->density_kg_m3)));
}

double BeamShape(std::uint32_t k, double u) {
  const double bl = kBeamBetaL[k];
  const double s = (std::cosh(bl) - std::cos(bl)) / (std::sinh(bl) - std::sin(bl));
  const double z = bl * u;
  return 0.5 * (std::cosh(z) + std::cos(z) - s * (std::sinh(z) + std::sin(z)));
}

struct PlateMode {
  double f;
  double decay;
  double rad;
  int m;
  int n;
};
constexpr int kPlateCandidates = kPlateMaxIndex * kPlateMaxIndex;

bool PlateValid(const snd_impact_plate* p) {
  return p != nullptr && Positive(p->width_m) && Positive(p->height_m) && Positive(p->thickness_m) &&
         Positive(p->youngs_modulus_pa) && Positive(p->density_kg_m3) && Poisson(p->poisson_ratio) &&
         NonNegative(p->loss_factor) && NonNegative(p->base_damping) && Positive(p->max_frequency_hz) &&
         p->max_modes > 0;
}

// Fills list with the plate's modes in output order (see impact.h); returns the count.
std::uint32_t PlateList(const snd_impact_plate* p, std::uint32_t fs, PlateMode* list) {
  const double a = p->width_m;
  const double b = p->height_m;
  const double h = p->thickness_m;
  const double e = p->youngs_modulus_pa;
  const double rho = p->density_kg_m3;
  const double nu = p->poisson_ratio;
  const double d = e * h * h * h / (12.0 * (1.0 - nu * nu));
  const double ms = rho * h;
  const double k = kPi / 2.0 * std::sqrt(d / ms);
  const double fc = kSoundSpeed * kSoundSpeed / (2.0 * kPi) * std::sqrt(ms / d);
  std::uint32_t count = 0;
  for (int m = 1; m <= kPlateMaxIndex; ++m) {
    for (int n = 1; n <= kPlateMaxIndex; ++n) {
      const double ma = m / a;
      const double nb = n / b;
      const double f = k * (ma * ma + nb * nb);
      if (!(f <= static_cast<double>(p->max_frequency_hz))) continue;
      double rad = f / fc;
      if (rad < 0.03) rad = 0.03;
      if (rad > 1.0) rad = 1.0;
      const double drad = kAirDensity * kSoundSpeed / (2.0 * ms) * rad;
      PlateMode mode;
      mode.f = f;
      mode.decay = kPi * f * static_cast<double>(p->loss_factor) + drad + static_cast<double>(p->base_damping);
      mode.rad = rad;
      mode.m = m;
      mode.n = n;
      // Stable insertion by frequency (m-major order on ties).
      std::uint32_t at = count;
      while (at > 0 && list[at - 1].f > f) {
        list[at] = list[at - 1];
        --at;
      }
      list[at] = mode;
      ++count;
    }
  }
  if (count > p->max_modes) count = p->max_modes;
  std::uint32_t kept = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    if (InBand(list[i].f, fs)) list[kept++] = list[i];
  }
  return kept;
}

// ---------------------------------------------------------------------------
// binary16
// ---------------------------------------------------------------------------
std::uint16_t ToHalf(float v) {
  std::uint32_t x;
  std::memcpy(&x, &v, sizeof(x));
  const std::uint32_t sign = (x >> 16) & 0x8000u;
  x &= 0x7FFFFFFFu;
  if (x >= 0x7F800000u) return static_cast<std::uint16_t>(sign | (x > 0x7F800000u ? 0x7E00u : 0x7C00u));
  if (x >= 0x477FF000u) return static_cast<std::uint16_t>(sign | 0x7C00u);  // rounds to >= 65520
  if (x < 0x38800000u) {                                                    // subnormal half (< 2^-14)
    if (x < 0x33000000u) return static_cast<std::uint16_t>(sign);           // < 2^-25: rounds to 0
    const std::uint32_t e = x >> 23;
    const std::uint32_t mant = (x & 0x7FFFFFu) | 0x800000u;
    const std::uint32_t shift = 126u - e;  // 14..24
    std::uint32_t h = mant >> shift;
    const std::uint32_t rem = mant & ((1u << shift) - 1u);
    const std::uint32_t half = 1u << (shift - 1u);
    if (rem > half || (rem == half && (h & 1u))) ++h;
    return static_cast<std::uint16_t>(sign | h);
  }
  std::uint32_t h = ((x >> 13) - (112u << 10));
  const std::uint32_t rem = x & 0x1FFFu;
  if (rem > 0x1000u || (rem == 0x1000u && (h & 1u))) ++h;
  return static_cast<std::uint16_t>(sign | h);
}

// Returns false for a negative, infinite or NaN value.
bool FromHalf(std::uint16_t h, float* out) {
  if (h & 0x8000u) return false;
  const std::uint32_t e = (h >> 10) & 0x1Fu;
  const std::uint32_t m = h & 0x3FFu;
  if (e == 31u) return false;
  if (e == 0u) {
    *out = std::ldexp(static_cast<float>(m), -24);
    return true;
  }
  const std::uint32_t x = ((e + 112u) << 23) | (m << 13);
  std::memcpy(out, &x, sizeof(*out));
  return true;
}

bool HitFieldsValid(const snd_impact_hit* hit) {
  return hit->offset_frames <= SND_IMPACT_MAX_OFFSET_FRAMES && hit->base < SND_IMPACT_MAX_BASES &&
         NonNegative(hit->strength) && hit->strength <= SND_IMPACT_MAX_STRENGTH && NonNegative(hit->contact_seconds) &&
         hit->contact_seconds <= SND_IMPACT_MAX_CONTACT_SECONDS;
}

// ---------------------------------------------------------------------------
// Contact kernel
// ---------------------------------------------------------------------------
std::uint32_t MaxTaps(std::uint32_t fs) {
  return static_cast<std::uint32_t>(
             std::ceil(static_cast<double>(SND_IMPACT_MAX_CONTACT_SECONDS) * static_cast<double>(fs))) +
         1u;
}

// Writes the unit-impulse kernel of contact time tau into out (capacity >= MaxTaps(fs)); returns taps.
std::uint32_t MakeKernel(float tau, std::uint32_t fs, float* out) {
  const double span = static_cast<double>(tau) * static_cast<double>(fs);  // contact length in samples
  if (!(span > 1.0)) {
    out[0] = 1.0f;
    return 1;
  }
  const std::uint32_t taps = static_cast<std::uint32_t>(std::ceil(span));
  for (std::uint32_t j = 0; j < taps; ++j) {
    const double a = static_cast<double>(j);
    double b = static_cast<double>(j + 1);
    if (b > span) b = span;
    out[j] = static_cast<float>(0.5 * (std::cos(kPi * a / span) - std::cos(kPi * b / span)));
  }
  return taps;
}

// Sample n (0-based, from the hit's start) of J * (kernel * base).
inline float HitSample(const float* base, std::uint32_t frames, const float* kernel, std::uint32_t taps, float j,
                       std::uint32_t n) {
  // j index range: max(0, n - frames + 1) .. min(taps - 1, n)
  std::uint32_t lo = 0;
  if (n + 1 > frames) lo = n + 1 - frames;
  std::uint32_t hi = n < taps - 1 ? n : taps - 1;
  float acc = 0.0f;
  for (std::uint32_t k = lo; k <= hi; ++k) acc += kernel[k] * base[n - k];
  return j * acc;
}

}  // namespace

// ---------------------------------------------------------------------------
// Bank
// ---------------------------------------------------------------------------
struct snd_impact_bank {
  std::uint32_t magic;
  std::uint32_t sample_rate;
  std::uint32_t base_count;
  std::uint32_t max_taps;
  const std::uint32_t* frames;  // base_count
  const float* const* bases;    // base_count
};

namespace {

bool BankValid(const snd_impact_bank* b) { return b != nullptr && b->magic == kBankMagic; }

bool DescValid(const snd_impact_object_desc* d) {
  if (d == nullptr || !RateOk(d->sample_rate)) return false;
  if (d->mode_count == 0 || d->mode_count > SND_IMPACT_MAX_MODES || d->modes == nullptr) return false;
  if (d->base_count == 0 || d->base_count > SND_IMPACT_MAX_BASES || d->gains == nullptr) return false;
  if (!Positive(d->max_seconds) || d->max_seconds > SND_IMPACT_MAX_BASE_SECONDS) return false;
  if (!Finite(d->trim_db) || d->trim_db > 0.0f) return false;
  const float nyquist = 0.5f * static_cast<float>(d->sample_rate);
  for (std::uint32_t i = 0; i < d->mode_count; ++i) {
    const snd_impact_mode& m = d->modes[i];
    if (!Positive(m.frequency_hz) || !(m.frequency_hz < nyquist) || !NonNegative(m.decay_per_second)) return false;
  }
  const std::size_t gains = static_cast<std::size_t>(d->mode_count) * d->base_count;
  for (std::size_t i = 0; i < gains; ++i) {
    if (!Finite(d->gains[i])) return false;
  }
  return true;
}

std::uint32_t BaseCapacity(const snd_impact_object_desc* d) {
  // Nearest whole frame: 0.1f s is 0.1000000015 s, which must still be 4800 frames at 48 kHz.
  const double frames = std::nearbyint(static_cast<double>(d->max_seconds) * static_cast<double>(d->sample_rate));
  return frames < 1.0 ? 1u : static_cast<std::uint32_t>(frames);
}

struct BankLayout {
  std::size_t header;   // offset of snd_impact_bank
  std::size_t frames;   // uint32 x base_count
  std::size_t bases;    // const float* x base_count
  std::size_t state;    // double x 5 x mode_count (c1, c2, y1, y2, end)
  std::size_t data;     // float x capacity x base_count
  std::size_t total;    // bytes from an aligned start
};

bool Layout(const snd_impact_object_desc* d, BankLayout* l) {
  std::size_t at = 0;
  l->header = at;
  if (!AddSize(&at, sizeof(snd_impact_bank))) return false;
  at = AlignUp(at, alignof(const float*));
  l->frames = at;
  if (!AddSize(&at, sizeof(std::uint32_t) * d->base_count)) return false;
  at = AlignUp(at, alignof(const float*));
  l->bases = at;
  if (!AddSize(&at, sizeof(const float*) * d->base_count)) return false;
  at = AlignUp(at, alignof(double));
  l->state = at;
  if (!AddSize(&at, sizeof(double) * 5u * d->mode_count)) return false;
  at = AlignUp(at, kAlign);
  l->data = at;
  std::size_t samples = 0;
  std::size_t bytes = 0;
  if (!MulSize(BaseCapacity(d), d->base_count, &samples) || !MulSize(samples, sizeof(float), &bytes)) return false;
  if (!AddSize(&at, bytes)) return false;
  l->total = at;
  return true;
}

}  // namespace

extern "C" {

uint32_t SND_CALL snd_impact_beam_modes(const snd_impact_beam* beam, uint32_t sample_rate, snd_impact_mode* out,
                                        uint32_t capacity) {
  if (!BeamValid(beam) || !RateOk(sample_rate) || (out == nullptr && capacity > 0)) return 0;
  std::uint32_t count = 0;
  for (std::uint32_t k = 0; k < kBeamModeCount; ++k) {
    const double f = BeamFrequency(beam, k);
    if (!InBand(f, sample_rate)) continue;
    if (count < capacity) {
      out[count].frequency_hz = static_cast<float>(f);
      out[count].decay_per_second =
          static_cast<float>(kPi * f * static_cast<double>(beam->loss_factor) + static_cast<double>(beam->base_damping));
    }
    ++count;
  }
  return count;
}

uint32_t SND_CALL snd_impact_beam_gains(const snd_impact_beam* beam, uint32_t sample_rate, float u, float* out,
                                        uint32_t capacity) {
  if (!BeamValid(beam) || !RateOk(sample_rate) || (out == nullptr && capacity > 0)) return 0;
  const double uc = Clamp01(u);
  std::uint32_t count = 0;
  for (std::uint32_t k = 0; k < kBeamModeCount; ++k) {
    if (!InBand(BeamFrequency(beam, k), sample_rate)) continue;
    if (count < capacity) out[count] = static_cast<float>(BeamShape(k, uc));
    ++count;
  }
  return count;
}

uint32_t SND_CALL snd_impact_plate_modes(const snd_impact_plate* plate, uint32_t sample_rate, snd_impact_mode* out,
                                         uint32_t capacity) {
  if (!PlateValid(plate) || !RateOk(sample_rate) || (out == nullptr && capacity > 0)) return 0;
  PlateMode list[kPlateCandidates];
  const std::uint32_t count = PlateList(plate, sample_rate, list);
  for (std::uint32_t i = 0; i < count && i < capacity; ++i) {
    out[i].frequency_hz = static_cast<float>(list[i].f);
    out[i].decay_per_second = static_cast<float>(list[i].decay);
  }
  return count;
}

uint32_t SND_CALL snd_impact_plate_gains(const snd_impact_plate* plate, uint32_t sample_rate, float x, float y,
                                         float* out, uint32_t capacity) {
  if (!PlateValid(plate) || !RateOk(sample_rate) || (out == nullptr && capacity > 0)) return 0;
  PlateMode list[kPlateCandidates];
  const std::uint32_t count = PlateList(plate, sample_rate, list);
  const double xc = Clamp01(x);
  const double yc = Clamp01(y);
  for (std::uint32_t i = 0; i < count && i < capacity; ++i) {
    out[i] = static_cast<float>(2.0 * std::sin(list[i].m * kPi * xc) * std::sin(list[i].n * kPi * yc) *
                                std::sqrt(list[i].rad));
  }
  return count;
}

size_t SND_CALL snd_impact_bank_bytes(const snd_impact_object_desc* desc) {
  if (!DescValid(desc)) return 0;
  BankLayout l;
  if (!Layout(desc, &l)) return 0;
  std::size_t total = l.total;
  if (!AddSize(&total, kAlign - 1)) return 0;
  return total;
}

snd_result SND_CALL snd_impact_bank_build(const snd_impact_object_desc* desc, void* memory, size_t bytes,
                                          snd_impact_bank** out) {
  if (out == nullptr || memory == nullptr || !DescValid(desc)) return SND_ERR_INVALID_ARGUMENT;
  BankLayout l;
  if (!Layout(desc, &l)) return SND_ERR_INVALID_ARGUMENT;
  const std::uintptr_t raw = reinterpret_cast<std::uintptr_t>(memory);
  const std::uintptr_t start = AlignUp(raw, kAlign);
  if (bytes < (start - raw) || bytes - (start - raw) < l.total) return SND_ERR_OUT_OF_BUDGET;
  unsigned char* p = reinterpret_cast<unsigned char*>(start);

  auto* bank = new (p + l.header) snd_impact_bank();
  auto* frames = reinterpret_cast<std::uint32_t*>(p + l.frames);
  auto* bases = reinterpret_cast<const float**>(p + l.bases);
  auto* state = reinterpret_cast<double*>(p + l.state);
  auto* data = reinterpret_cast<float*>(p + l.data);
  const std::uint32_t capacity = BaseCapacity(desc);
  const std::uint32_t modes = desc->mode_count;
  const double fs = desc->sample_rate;
  const double threshold_ratio = std::pow(10.0, static_cast<double>(desc->trim_db) / 20.0);

  for (std::uint32_t b = 0; b < desc->base_count; ++b) {
    const float* gains = desc->gains + static_cast<std::size_t>(b) * modes;
    float* base = data + static_cast<std::size_t>(b) * capacity;
    // Per mode: c1, c2, y[n-1], y[n-2] of the unit-impulse response g R^n cos(n w), and the
    // sample where R^n falls below 1e-12 (-240 dB, far under float resolution): the mode is
    // left out from there, which also keeps the recursion out of subnormal numbers.
    for (std::uint32_t k = 0; k < modes; ++k) {
      const double decay = desc->modes[k].decay_per_second;
      const double r = std::exp(-decay / fs);
      const double w = 2.0 * kPi * static_cast<double>(desc->modes[k].frequency_hz) / fs;
      double* s = state + 5u * k;
      s[0] = 2.0 * r * std::cos(w);  // c1
      s[1] = -r * r;                 // c2
      s[2] = 0.0;                    // y[n-1]
      s[3] = 0.0;                    // y[n-2]
      const double end = decay > 0.0 ? std::ceil(27.7 * fs / decay) : static_cast<double>(capacity);
      s[4] = end < static_cast<double>(capacity) ? end : static_cast<double>(capacity);
    }
    double peak = 0.0;
    for (std::uint32_t n = 0; n < capacity; ++n) {
      double sum = 0.0;
      const double nd = static_cast<double>(n);
      for (std::uint32_t k = 0; k < modes; ++k) {
        double* s = state + 5u * k;
        if (nd >= s[4]) continue;
        double y;
        if (n == 0) {
          y = gains[k];
        } else if (n == 1) {
          y = 0.5 * s[0] * gains[k];  // g R cos w
        } else {
          y = s[0] * s[2] + s[1] * s[3];
        }
        s[3] = s[2];
        s[2] = y;
        sum += y;
      }
      const float stored = static_cast<float>(sum);
      if (!std::isfinite(stored)) {
        bank->magic = 0;
        return SND_ERR_INVALID_ARGUMENT;  // gains too large for float samples
      }
      base[n] = stored;
      // The peak of the stored samples, so the trim below never cuts the peak itself.
      const double a = std::fabs(static_cast<double>(stored));
      if (a > peak) peak = a;
    }
    std::uint32_t used = capacity;
    if (desc->trim_db < 0.0f) {
      used = 0;
      if (peak > 0.0) {
        const double threshold = peak * threshold_ratio;
        for (std::uint32_t n = capacity; n > 0; --n) {
          if (std::fabs(static_cast<double>(base[n - 1])) >= threshold) {
            used = n;
            break;
          }
        }
      }
    }
    frames[b] = used;
    bases[b] = base;
  }
  bank->sample_rate = desc->sample_rate;
  bank->base_count = desc->base_count;
  bank->max_taps = MaxTaps(desc->sample_rate);
  bank->frames = frames;
  bank->bases = bases;
  bank->magic = kBankMagic;
  *out = bank;
  return SND_OK;
}

uint32_t SND_CALL snd_impact_bank_sample_rate(const snd_impact_bank* bank) {
  return BankValid(bank) ? bank->sample_rate : 0u;
}
uint32_t SND_CALL snd_impact_bank_base_count(const snd_impact_bank* bank) {
  return BankValid(bank) ? bank->base_count : 0u;
}
uint32_t SND_CALL snd_impact_bank_base_frames(const snd_impact_bank* bank, uint32_t base) {
  return BankValid(bank) && base < bank->base_count ? bank->frames[base] : 0u;
}
const float* SND_CALL snd_impact_bank_base(const snd_impact_bank* bank, uint32_t base) {
  return BankValid(bank) && base < bank->base_count ? bank->bases[base] : nullptr;
}

// ---------------------------------------------------------------------------
// Hits
// ---------------------------------------------------------------------------
snd_result SND_CALL snd_impact_hit_encode(const snd_impact_hit* hit, uint8_t out[8]) {
  if (hit == nullptr || out == nullptr || !HitFieldsValid(hit)) return SND_ERR_INVALID_ARGUMENT;
  // + 0.0f turns -0 into +0 (both are accepted as zero, and decoding rejects the sign bit).
  const std::uint16_t j = ToHalf(hit->strength + 0.0f);
  const std::uint16_t c = ToHalf(hit->contact_seconds + 0.0f);
  out[0] = static_cast<std::uint8_t>(hit->offset_frames & 0xFFu);
  out[1] = static_cast<std::uint8_t>((hit->offset_frames >> 8) & 0xFFu);
  out[2] = static_cast<std::uint8_t>((hit->offset_frames >> 16) & 0xFFu);
  out[3] = static_cast<std::uint8_t>(hit->base);
  out[4] = static_cast<std::uint8_t>(j & 0xFFu);
  out[5] = static_cast<std::uint8_t>(j >> 8);
  out[6] = static_cast<std::uint8_t>(c & 0xFFu);
  out[7] = static_cast<std::uint8_t>(c >> 8);
  return SND_OK;
}

snd_result SND_CALL snd_impact_hit_decode(const uint8_t in[8], snd_impact_hit* out) {
  if (in == nullptr || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  float j = 0.0f;
  float c = 0.0f;
  if (!FromHalf(static_cast<std::uint16_t>(in[4] | (in[5] << 8)), &j) ||
      !FromHalf(static_cast<std::uint16_t>(in[6] | (in[7] << 8)), &c)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  if (c > SND_IMPACT_MAX_CONTACT_SECONDS) {
    if (c > SND_IMPACT_MAX_CONTACT_SECONDS * 1.001f) return SND_ERR_INVALID_ARGUMENT;
    c = SND_IMPACT_MAX_CONTACT_SECONDS;
  }
  out->offset_frames = static_cast<std::uint32_t>(in[0]) | (static_cast<std::uint32_t>(in[1]) << 8) |
                       (static_cast<std::uint32_t>(in[2]) << 16);
  out->base = in[3];
  out->strength = j;
  out->contact_seconds = c;
  return SND_OK;
}

snd_result SND_CALL snd_impact_hertz(const snd_impact_contact* c, snd_impact_hit* hit) {
  if (c == nullptr || hit == nullptr) return SND_ERR_INVALID_ARGUMENT;
  if (!Positive(c->striker_mass_kg) || !Positive(c->striker_radius_m) || !Positive(c->striker_youngs_pa) ||
      !Poisson(c->striker_poisson) || !Positive(c->target_youngs_pa) || !Poisson(c->target_poisson) ||
      !NonNegative(c->target_mass_kg) || !NonNegative(c->speed_m_s) || !NonNegative(c->restitution) ||
      c->restitution > 1.0f) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const double nu1 = c->striker_poisson;
  const double nu2 = c->target_poisson;
  const double inv_e = (1.0 - nu1 * nu1) / c->striker_youngs_pa + (1.0 - nu2 * nu2) / c->target_youngs_pa;
  const double e_star = 1.0 / inv_e;
  const double m1 = c->striker_mass_kg;
  const double m2 = c->target_mass_kg;
  const double m_star = m2 > 0.0 ? m1 * m2 / (m1 + m2) : m1;
  const double v = c->speed_m_s;
  const double v_eff = v > 1e-4 ? v : 1e-4;
  double tau = 2.87 * std::pow(m_star * m_star / (static_cast<double>(c->striker_radius_m) * e_star * e_star * v_eff),
                               0.2);
  const double j = m_star * (1.0 + static_cast<double>(c->restitution)) * v;
  if (!std::isfinite(j) || j > SND_IMPACT_MAX_STRENGTH || !std::isfinite(tau)) return SND_ERR_INVALID_ARGUMENT;
  if (tau > SND_IMPACT_MAX_CONTACT_SECONDS) tau = SND_IMPACT_MAX_CONTACT_SECONDS;
  hit->strength = static_cast<float>(j);
  hit->contact_seconds = static_cast<float>(tau);
  if (hit->contact_seconds > SND_IMPACT_MAX_CONTACT_SECONDS) hit->contact_seconds = SND_IMPACT_MAX_CONTACT_SECONDS;
  return SND_OK;
}

// ---------------------------------------------------------------------------
// Offline rendering
// ---------------------------------------------------------------------------
snd_result SND_CALL snd_impact_render(const snd_impact_bank* bank, const snd_impact_hit* hits, uint32_t count,
                                      float* out, uint32_t frames) {
  if (!BankValid(bank) || (out == nullptr && frames > 0) || (hits == nullptr && count > 0)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  for (std::uint32_t i = 0; i < count; ++i) {
    if (!HitFieldsValid(&hits[i]) || hits[i].base >= bank->base_count) return SND_ERR_INVALID_ARGUMENT;
  }
  // The kernel lives on the stack: at most 1921 taps (192 kHz).
  float kernel[static_cast<std::size_t>(SND_IMPACT_MAX_CONTACT_SECONDS * SND_IMPACT_MAX_SAMPLE_RATE) + 2];
  for (std::uint32_t i = 0; i < count; ++i) {
    const snd_impact_hit& h = hits[i];
    if (h.offset_frames >= frames) continue;
    const std::uint32_t base_frames = bank->frames[h.base];
    if (base_frames == 0 || h.strength == 0.0f) continue;
    const std::uint32_t taps = MakeKernel(h.contact_seconds, bank->sample_rate, kernel);
    const float* base = bank->bases[h.base];
    const std::uint64_t length = static_cast<std::uint64_t>(base_frames) + taps - 1u;
    const std::uint64_t room = frames - h.offset_frames;
    const std::uint32_t n_end = static_cast<std::uint32_t>(length < room ? length : room);
    float* dst = out + h.offset_frames;
    for (std::uint32_t n = 0; n < n_end; ++n) dst[n] += HitSample(base, base_frames, kernel, taps, h.strength, n);
  }
  return SND_OK;
}

}  // extern "C"

// ---------------------------------------------------------------------------
// Player
// ---------------------------------------------------------------------------
namespace {

struct Slot {
  std::uint64_t start;  // player frame of sample 0
  const float* base;
  float* kernel;        // max_taps floats
  std::uint32_t frames; // base frames
  std::uint32_t taps;
  std::uint32_t length; // base frames + taps - 1
  float strength;
  bool active;
};

}  // namespace

static_assert(std::atomic<std::uint32_t>::is_always_lock_free, "impact player queue must be lock-free");
static_assert(std::atomic<std::uint64_t>::is_always_lock_free, "impact player stats must be lock-free");

struct snd_impact_player {
  std::uint32_t magic;
  std::uint32_t max_active;
  std::uint32_t queue_mask;
  std::uint32_t active_count;  // consumer
  const snd_impact_bank* bank;
  Slot* slots;
  snd_impact_hit* queue;
  std::uint64_t clock;  // consumer: player frames rendered so far
  alignas(64) std::atomic<std::uint32_t> head;  // written by the producer
  alignas(64) std::atomic<std::uint32_t> tail;  // written by the consumer
  alignas(64) std::atomic<std::uint64_t> submitted;
  std::atomic<std::uint64_t> queue_full;
  alignas(64) std::atomic<std::uint64_t> started;
  std::atomic<std::uint64_t> stolen;
  std::atomic<std::uint32_t> active_stat;
};

namespace {

bool PlayerValid(const snd_impact_player* p) { return p != nullptr && p->magic == kPlayerMagic; }

std::uint32_t QueueCapacity(std::uint32_t requested) {
  std::uint32_t c = 1;
  while (c < requested) c <<= 1;
  return c;
}

struct PlayerLayout {
  std::size_t slots;
  std::size_t kernels;
  std::size_t queue;
  std::size_t total;
};

bool PlayerArgsValid(const snd_impact_bank* bank, std::uint32_t max_active, std::uint32_t queue_capacity) {
  return BankValid(bank) && max_active > 0 && max_active <= kMaxActive && queue_capacity > 0 &&
         queue_capacity <= kMaxQueue;
}

PlayerLayout PlayerLayoutFor(const snd_impact_bank* bank, std::uint32_t max_active, std::uint32_t queue_capacity) {
  PlayerLayout l;
  std::size_t at = AlignUp(sizeof(snd_impact_player), kAlign);
  l.slots = at;
  at += sizeof(Slot) * max_active;
  at = AlignUp(at, kAlign);
  l.kernels = at;
  at += sizeof(float) * static_cast<std::size_t>(bank->max_taps) * max_active;
  at = AlignUp(at, alignof(snd_impact_hit));
  l.queue = at;
  at += sizeof(snd_impact_hit) * QueueCapacity(queue_capacity);
  l.total = at;
  return l;
}

// Takes a slot for a hit starting at `start` (consumer thread).
void StartHit(snd_impact_player* p, const snd_impact_hit& h, std::uint64_t start) {
  const snd_impact_bank* bank = p->bank;
  const std::uint32_t frames = bank->frames[h.base];
  std::uint32_t pick = p->max_active;
  for (std::uint32_t i = 0; i < p->max_active; ++i) {
    if (!p->slots[i].active) {
      pick = i;
      break;
    }
  }
  if (pick == p->max_active) {
    // Steal: the earliest start among those already sounding, else the latest waiting one.
    std::uint32_t oldest = p->max_active;
    std::uint32_t latest_waiting = p->max_active;
    for (std::uint32_t i = 0; i < p->max_active; ++i) {
      const Slot& s = p->slots[i];
      if (s.start <= p->clock) {
        if (oldest == p->max_active || s.start < p->slots[oldest].start) oldest = i;
      } else if (latest_waiting == p->max_active || s.start > p->slots[latest_waiting].start) {
        latest_waiting = i;
      }
    }
    pick = oldest != p->max_active ? oldest : latest_waiting;
    p->stolen.store(p->stolen.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
    --p->active_count;
  }
  Slot& s = p->slots[pick];
  s.start = start;
  s.base = bank->bases[h.base];
  s.frames = frames;
  s.taps = MakeKernel(h.contact_seconds, bank->sample_rate, s.kernel);
  s.length = frames + s.taps - 1u;
  s.strength = h.strength;
  s.active = true;
  ++p->active_count;
  p->started.store(p->started.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
}

}  // namespace

extern "C" {

size_t SND_CALL snd_impact_player_bytes(const snd_impact_bank* bank, uint32_t max_active, uint32_t queue_capacity) {
  if (!PlayerArgsValid(bank, max_active, queue_capacity)) return 0;
  return PlayerLayoutFor(bank, max_active, queue_capacity).total + kAlign - 1u;
}

snd_result SND_CALL snd_impact_player_init(void* memory, size_t bytes, const snd_impact_bank* bank,
                                           uint32_t max_active, uint32_t queue_capacity, snd_impact_player** out) {
  if (memory == nullptr || out == nullptr || !PlayerArgsValid(bank, max_active, queue_capacity)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const PlayerLayout l = PlayerLayoutFor(bank, max_active, queue_capacity);
  const std::uintptr_t raw = reinterpret_cast<std::uintptr_t>(memory);
  const std::uintptr_t start = AlignUp(raw, kAlign);
  if (bytes < (start - raw) || bytes - (start - raw) < l.total) return SND_ERR_OUT_OF_BUDGET;
  unsigned char* base = reinterpret_cast<unsigned char*>(start);
  auto* p = new (base) snd_impact_player();
  p->max_active = max_active;
  p->queue_mask = QueueCapacity(queue_capacity) - 1u;
  p->active_count = 0;
  p->bank = bank;
  p->slots = reinterpret_cast<Slot*>(base + l.slots);
  p->queue = reinterpret_cast<snd_impact_hit*>(base + l.queue);
  p->clock = 0;
  float* kernels = reinterpret_cast<float*>(base + l.kernels);
  for (std::uint32_t i = 0; i < max_active; ++i) {
    Slot* s = new (p->slots + i) Slot();
    s->kernel = kernels + static_cast<std::size_t>(bank->max_taps) * i;
    s->active = false;
  }
  p->head.store(0, std::memory_order_relaxed);
  p->tail.store(0, std::memory_order_relaxed);
  p->submitted.store(0, std::memory_order_relaxed);
  p->queue_full.store(0, std::memory_order_relaxed);
  p->started.store(0, std::memory_order_relaxed);
  p->stolen.store(0, std::memory_order_relaxed);
  p->active_stat.store(0, std::memory_order_relaxed);
  p->magic = kPlayerMagic;
  *out = p;
  return SND_OK;
}

snd_result SND_CALL snd_impact_player_submit(snd_impact_player* player, const snd_impact_hit* hit) {
  if (!PlayerValid(player) || hit == nullptr || !HitFieldsValid(hit) || hit->base >= player->bank->base_count) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const std::uint32_t head = player->head.load(std::memory_order_relaxed);
  const std::uint32_t tail = player->tail.load(std::memory_order_acquire);
  if (head - tail > player->queue_mask) {
    player->queue_full.store(player->queue_full.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
    return SND_ERR_LIMIT_REACHED;
  }
  player->queue[head & player->queue_mask] = *hit;
  player->head.store(head + 1u, std::memory_order_release);
  player->submitted.store(player->submitted.load(std::memory_order_relaxed) + 1u, std::memory_order_relaxed);
  return SND_OK;
}

void SND_CALL snd_impact_player_render(snd_impact_player* player, float* out, uint32_t frames) {
  if (out == nullptr) return;
  for (std::uint32_t i = 0; i < frames; ++i) out[i] = 0.0f;
  if (!PlayerValid(player)) return;
  snd_impact_player* p = player;
  // Take the queued hits.
  std::uint32_t tail = p->tail.load(std::memory_order_relaxed);
  const std::uint32_t head = p->head.load(std::memory_order_acquire);
  while (tail != head) {
    const snd_impact_hit h = p->queue[tail & p->queue_mask];
    ++tail;
    if (h.strength == 0.0f || p->bank->frames[h.base] == 0) continue;
    StartHit(p, h, p->clock + h.offset_frames);
  }
  p->tail.store(tail, std::memory_order_release);

  const std::uint64_t block_start = p->clock;
  const std::uint64_t block_end = block_start + frames;
  for (std::uint32_t i = 0; i < p->max_active; ++i) {
    Slot& s = p->slots[i];
    if (!s.active) continue;
    if (s.start >= block_end) continue;
    const std::uint64_t first = s.start > block_start ? s.start : block_start;  // player frame
    const std::uint64_t hit_end = s.start + s.length;
    const std::uint64_t last = hit_end < block_end ? hit_end : block_end;
    for (std::uint64_t t = first; t < last; ++t) {
      out[t - block_start] += HitSample(s.base, s.frames, s.kernel, s.taps, s.strength,
                                        static_cast<std::uint32_t>(t - s.start));
    }
    if (hit_end <= block_end) {
      s.active = false;
      --p->active_count;
    }
  }
  p->clock = block_end;
  p->active_stat.store(p->active_count, std::memory_order_relaxed);
}

snd_result SND_CALL snd_impact_player_get_stats(const snd_impact_player* player, snd_impact_player_stats* out) {
  if (!PlayerValid(player) || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  out->submitted = player->submitted.load(std::memory_order_relaxed);
  out->queue_full = player->queue_full.load(std::memory_order_relaxed);
  out->started = player->started.load(std::memory_order_relaxed);
  out->stolen = player->stolen.load(std::memory_order_relaxed);
  out->active = player->active_stat.load(std::memory_order_relaxed);
  out->reserved = 0;
  return SND_OK;
}

void SND_CALL snd_impact_player_synth_callback(void* user, float* const* out, uint32_t channels, uint32_t frames,
                                               const snd_render_context* ctx) {
  if (out == nullptr || channels == 0) return;
  const auto* player = static_cast<const snd_impact_player*>(user);
  if (ctx != nullptr && PlayerValid(player) && ctx->sample_rate != player->bank->sample_rate) {
    // The bank is not resampled: a system at another rate gets silence, not wrong pitch and timing.
    for (std::uint32_t c = 0; c < channels; ++c) {
      if (out[c] != nullptr) std::memset(out[c], 0, sizeof(float) * frames);
    }
    return;
  }
  snd_impact_player_render(static_cast<snd_impact_player*>(user), out[0], frames);
  for (std::uint32_t c = 1; c < channels; ++c) {
    if (out[c] != nullptr && out[0] != nullptr) std::memcpy(out[c], out[0], sizeof(float) * frames);
  }
}

}  // extern "C"
