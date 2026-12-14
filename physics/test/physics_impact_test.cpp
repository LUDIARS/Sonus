// Impact synthesis from base waveforms and difference parameters (design.md 9.6,
// snd/physics/impact.h). The reference below is an independent direct modal synthesis of
// each hit (one resonator per mode, driven by the contact force), the thing the base
// waveform + difference parameters replace.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "snd/physics/impact.h"
#include "snd/physics/impact.hpp"
#include "snd/test/rt_guard.hpp"
#include "snd/test/test.hpp"

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr std::uint32_t kFs = 48000;

snd_impact_beam SteelBar() {
  snd_impact_beam b{};
  b.length_m = 0.35f;
  b.thickness_m = 0.01f;
  b.youngs_modulus_pa = 2.0e11f;
  b.density_kg_m3 = 7850.0f;
  b.loss_factor = 0.0002f;
  b.base_damping = 1.0f;
  return b;
}

// A smaller version of the sound lab's wooden table top (fewer modes keep the test quick).
snd_impact_plate WoodTop() {
  snd_impact_plate p{};
  p.width_m = 1.2f;
  p.height_m = 0.75f;
  p.thickness_m = 0.025f;
  p.youngs_modulus_pa = 8.0e9f;
  p.density_kg_m3 = 650.0f;
  p.poisson_ratio = 0.3f;
  p.loss_factor = 0.012f;
  p.base_damping = 4.0f;
  p.max_frequency_hz = 12000.0f;
  p.max_modes = 60;
  return p;
}

struct Object {
  std::vector<snd_impact_mode> modes;
  std::vector<float> gains;  // base-major
  std::uint32_t bases = 0;
};

Object PlateObject(const snd_impact_plate& p, const std::vector<float>& xy) {
  Object o;
  const std::uint32_t n = snd_impact_plate_modes(&p, kFs, nullptr, 0);
  o.modes.resize(n);
  snd_impact_plate_modes(&p, kFs, o.modes.data(), n);
  o.bases = static_cast<std::uint32_t>(xy.size() / 2);
  o.gains.resize(static_cast<std::size_t>(n) * o.bases);
  for (std::uint32_t b = 0; b < o.bases; ++b) {
    snd_impact_plate_gains(&p, kFs, xy[2 * b], xy[2 * b + 1], o.gains.data() + static_cast<std::size_t>(b) * n, n);
  }
  return o;
}

struct BankStore {
  std::vector<unsigned char> memory;
  snd_impact_bank* bank = nullptr;
};

snd_result Build(const Object& o, float seconds, float trim_db, BankStore* store) {
  snd_impact_object_desc d{};
  d.sample_rate = kFs;
  d.mode_count = static_cast<std::uint32_t>(o.modes.size());
  d.modes = o.modes.data();
  d.base_count = o.bases;
  d.gains = o.gains.data();
  d.max_seconds = seconds;
  d.trim_db = trim_db;
  const std::size_t bytes = snd_impact_bank_bytes(&d);
  if (bytes == 0) return SND_ERR_INVALID_ARGUMENT;
  // One byte in, so the bank starts at an unaligned address (the slack in bytes covers it).
  store->memory.assign(bytes + 1, 0);
  return snd_impact_bank_build(&d, store->memory.data() + 1, bytes, &store->bank);
}

// Direct modal synthesis of the hits: every mode is a resonator
//   y[n] = c1 y[n-1] + c2 y[n-2] + x[n] + b1 x[n-1]
// driven by gain * the force each sample (the half-sine contact pulse integrated over the
// sample), in double.
std::vector<double> Reference(const Object& o, const std::vector<snd_impact_hit>& hits, std::uint32_t frames) {
  std::vector<double> out(frames, 0.0);
  const std::uint32_t n_modes = static_cast<std::uint32_t>(o.modes.size());
  for (const snd_impact_hit& h : hits) {
    // Force per sample.
    std::vector<double> force;
    const double span = static_cast<double>(h.contact_seconds) * kFs;
    if (span <= 1.0) {
      force.push_back(h.strength);
    } else {
      const double f0 = kPi * h.strength / (2.0 * h.contact_seconds);
      const std::uint32_t taps = static_cast<std::uint32_t>(std::ceil(span));
      for (std::uint32_t j = 0; j < taps; ++j) {
        const double t0 = j / static_cast<double>(kFs);
        const double t1 = std::fmin((j + 1) / static_cast<double>(kFs), static_cast<double>(h.contact_seconds));
        // integral of f0 sin(pi t / tau) over [t0, t1]
        const double tau = h.contact_seconds;
        force.push_back(f0 * tau / kPi * (std::cos(kPi * t0 / tau) - std::cos(kPi * t1 / tau)));
      }
    }
    for (std::uint32_t k = 0; k < n_modes; ++k) {
      const double r = std::exp(-static_cast<double>(o.modes[k].decay_per_second) / kFs);
      const double w = 2.0 * kPi * o.modes[k].frequency_hz / kFs;
      const double c1 = 2.0 * r * std::cos(w);
      const double c2 = -r * r;
      const double b1 = -r * std::cos(w);
      const double g = o.gains[static_cast<std::size_t>(h.base) * n_modes + k];
      double y1 = 0.0, y2 = 0.0, x1 = 0.0;
      for (std::uint32_t n = h.offset_frames; n < frames; ++n) {
        const std::uint32_t i = n - h.offset_frames;
        const double x = i < force.size() ? g * force[i] : 0.0;
        const double y = c1 * y1 + c2 * y2 + x + b1 * x1;
        y2 = y1;
        y1 = y;
        x1 = x;
        out[n] += y;
      }
    }
  }
  return out;
}

double SnrDb(const std::vector<double>& ref, const std::vector<float>& got) {
  double sig = 0.0, err = 0.0;
  for (std::size_t i = 0; i < ref.size(); ++i) {
    sig += ref[i] * ref[i];
    const double e = ref[i] - got[i];
    err += e * e;
  }
  if (err == 0.0) return 300.0;
  return 10.0 * std::log10(sig / err);
}

snd_impact_hit Hit(std::uint32_t offset, std::uint32_t base, float j, float tau) {
  snd_impact_hit h{};
  h.offset_frames = offset;
  h.base = base;
  h.strength = j;
  h.contact_seconds = tau;
  return h;
}

}  // namespace

// ---------------------------------------------------------------------------
// Models
// ---------------------------------------------------------------------------
SND_TEST(Impact, BeamModeRatios) {
  const snd_impact_beam bar = SteelBar();
  snd_impact_mode m[16];
  const std::uint32_t n = snd_impact_beam_modes(&bar, kFs, m, 16);
  SND_REQUIRE(n >= 4);
  // Free-free bar: (beta_n L / beta_1 L)^2 = 1 : 2.756 : 5.404 : 8.933.
  SND_CHECK_NEAR(m[1].frequency_hz / m[0].frequency_hz, 2.7565, 1e-3);
  SND_CHECK_NEAR(m[2].frequency_hz / m[0].frequency_hz, 5.4039, 1e-3);
  SND_CHECK_NEAR(m[3].frequency_hz / m[0].frequency_hz, 8.9330, 1e-3);
  // f1 = 4.73^2 / (2 pi L^2) * h * sqrt(E / 12 rho)
  const double f1 = 4.7300408 * 4.7300408 / (2.0 * kPi * 0.35 * 0.35) * 0.01 * std::sqrt(2.0e11 / (12.0 * 7850.0));
  SND_CHECK_NEAR(m[0].frequency_hz, f1, f1 * 1e-5);
  SND_CHECK_NEAR(m[0].decay_per_second, kPi * f1 * 0.0002 + 1.0, 1e-3);
  float g[16];
  SND_CHECK_EQ(snd_impact_beam_gains(&bar, kFs, 0.0f, g, 16), n);
  for (std::uint32_t k = 0; k < n; ++k) SND_CHECK_NEAR(std::fabs(g[k]), 1.0, 1e-3);  // free end: |phi| = 1
  // The middle is a node of every odd-numbered (antisymmetric) mode.
  snd_impact_beam_gains(&bar, kFs, 0.5f, g, 16);
  SND_CHECK_NEAR(g[1], 0.0, 1e-4);
  SND_CHECK_NEAR(g[3], 0.0, 1e-4);
  // Counting without output; invalid input.
  SND_CHECK_EQ(snd_impact_beam_modes(&bar, kFs, nullptr, 0), n);
  snd_impact_beam bad = bar;
  bad.length_m = 0.0f;
  SND_CHECK_EQ(snd_impact_beam_modes(&bad, kFs, m, 16), 0u);
  SND_CHECK_EQ(snd_impact_beam_modes(&bar, 4000, m, 16), 0u);
}

SND_TEST(Impact, PlateModes) {
  const snd_impact_plate top = WoodTop();
  const std::uint32_t n = snd_impact_plate_modes(&top, kFs, nullptr, 0);
  SND_REQUIRE(n > 0 && n <= top.max_modes);
  std::vector<snd_impact_mode> m(n);
  SND_CHECK_EQ(snd_impact_plate_modes(&top, kFs, m.data(), n), n);
  for (std::uint32_t k = 1; k < n; ++k) SND_CHECK(m[k].frequency_hz >= m[k - 1].frequency_hz);
  // f11 = pi/2 sqrt(D / rho h) (1/a^2 + 1/b^2)
  const double d = 8.0e9 * 0.025 * 0.025 * 0.025 / (12.0 * (1.0 - 0.09));
  const double f11 = kPi / 2.0 * std::sqrt(d / (650.0 * 0.025)) * (1.0 / (1.2 * 1.2) + 1.0 / (0.75 * 0.75));
  SND_CHECK_NEAR(m[0].frequency_hz, f11, f11 * 1e-5);
  std::vector<float> g(n);
  SND_CHECK_EQ(snd_impact_plate_gains(&top, kFs, 0.5f, 0.5f, g.data(), n), n);
  // Mode (1,1) is excited at the centre; an edge is a node of every mode.
  SND_CHECK(g[0] > 0.1f);
  snd_impact_plate_gains(&top, kFs, 0.0f, 0.3f, g.data(), n);
  for (float v : g) SND_CHECK_NEAR(v, 0.0, 1e-6);
}

// ---------------------------------------------------------------------------
// Bank
// ---------------------------------------------------------------------------
SND_TEST(Impact, BankBasesAreImpulseResponses) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f, 0.7f, 0.2f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.25f, 0.0f, &s) == SND_OK);
  SND_CHECK_EQ(snd_impact_bank_sample_rate(s.bank), kFs);
  SND_CHECK_EQ(snd_impact_bank_base_count(s.bank), 2u);
  SND_CHECK_EQ(snd_impact_bank_base_frames(s.bank, 0), 12000u);
  SND_CHECK(snd_impact_bank_base(s.bank, 2) == nullptr);
  // A unit ideal impulse is the base itself.
  const std::vector<double> ref = Reference(o, {Hit(0, 1, 1.0f, 0.0f)}, 12000);
  const float* base = snd_impact_bank_base(s.bank, 1);
  std::vector<float> got(base, base + 12000);
  SND_CHECK_MSG(SnrDb(ref, got) > 100.0, "snr %.1f dB", SnrDb(ref, got));
}

SND_TEST(Impact, BankTrim) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore full, cut;
  SND_REQUIRE(Build(o, 1.0f, 0.0f, &full) == SND_OK);
  SND_REQUIRE(Build(o, 1.0f, -60.0f, &cut) == SND_OK);
  const std::uint32_t n = snd_impact_bank_base_frames(cut.bank, 0);
  SND_CHECK(n > 0 && n < kFs);
  const float* b = snd_impact_bank_base(full.bank, 0);
  float peak = 0.0f;
  for (std::uint32_t i = 0; i < kFs; ++i) peak = std::fmax(peak, std::fabs(b[i]));
  for (std::uint32_t i = n; i < kFs; ++i) SND_REQUIRE(std::fabs(b[i]) < peak * 1e-3f);
  SND_CHECK(std::fabs(b[n - 1]) >= peak * 1e-3f * 0.9999f);
  // Same samples up to the cut.
  SND_CHECK(std::memcmp(b, snd_impact_bank_base(cut.bank, 0), sizeof(float) * n) == 0);
}

SND_TEST(Impact, BankRejectsBadDesc) {
  Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  snd_impact_object_desc d{};
  d.sample_rate = kFs;
  d.mode_count = static_cast<std::uint32_t>(o.modes.size());
  d.modes = o.modes.data();
  d.base_count = 1;
  d.gains = o.gains.data();
  d.max_seconds = 0.1f;
  d.trim_db = -90.0f;
  const std::size_t bytes = snd_impact_bank_bytes(&d);
  SND_REQUIRE(bytes > 0);
  std::vector<unsigned char> mem(bytes);
  snd_impact_bank* bank = nullptr;
  SND_CHECK_EQ(snd_impact_bank_build(&d, mem.data(), bytes - 64, &bank), SND_ERR_OUT_OF_BUDGET);
  d.trim_db = 1.0f;
  SND_CHECK_EQ(snd_impact_bank_bytes(&d), static_cast<std::size_t>(0));
  d.trim_db = -90.0f;
  o.modes[0].frequency_hz = 24000.0f;  // at Nyquist
  SND_CHECK_EQ(snd_impact_bank_bytes(&d), static_cast<std::size_t>(0));
  o.modes[0].frequency_hz = 100.0f;
  o.gains[0] = NAN;
  SND_CHECK_EQ(snd_impact_bank_build(&d, mem.data(), bytes, &bank), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_impact_bank_base_count(nullptr), 0u);
}

// ---------------------------------------------------------------------------
// Base waveform + difference parameters == physics
// ---------------------------------------------------------------------------
SND_TEST(Impact, MatchesDirectModalSynthesis) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f, 0.7f, 0.2f, 0.5f, 0.5f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.6f, 0.0f, &s) == SND_OK);
  // Hits of different strength, contact time (ideal, 1 sample, 0.13 ms, 1.7 ms, 10 ms), base.
  const std::vector<snd_impact_hit> hits = {
      Hit(0, 0, 0.8f, 0.0f),      Hit(1200, 1, 0.05f, 1.0f / kFs), Hit(3001, 2, 2.5f, 0.00013f),
      Hit(9000, 0, 0.3f, 0.0017f), Hit(14000, 2, 1.0f, 0.01f),     Hit(14000, 1, 0.4f, 0.0005f),
  };
  const std::uint32_t frames = 28800;  // 0.6 s
  std::vector<float> got(frames, 0.0f);
  SND_REQUIRE(snd_impact_render(s.bank, hits.data(), static_cast<std::uint32_t>(hits.size()), got.data(), frames) ==
              SND_OK);
  const std::vector<double> ref = Reference(o, hits, frames);
  const double snr = SnrDb(ref, got);
  SND_CHECK_MSG(snr > 80.0, "snr %.1f dB", snr);
}

SND_TEST(Impact, HertzHitMatchesSteelBall) {
  // A 2 cm steel ball dropped on the steel bar from 10 cm.
  snd_impact_contact c{};
  c.striker_mass_kg = 0.0327f;
  c.striker_radius_m = 0.01f;
  c.striker_youngs_pa = 2.0e11f;
  c.striker_poisson = 0.3f;
  c.target_youngs_pa = 2.0e11f;
  c.target_poisson = 0.3f;
  c.target_mass_kg = 0.0f;
  c.speed_m_s = 1.4f;
  c.restitution = 0.8f;
  snd_impact_hit h = Hit(7, 3, 0.0f, 0.0f);
  SND_REQUIRE(snd_impact_hertz(&c, &h) == SND_OK);
  const double e_star = 1.0 / (2.0 * (1.0 - 0.09) / 2.0e11);
  const double tau = 2.87 * std::pow(0.0327 * 0.0327 / (0.01 * e_star * e_star * 1.4), 0.2);
  SND_CHECK_NEAR(h.contact_seconds, tau, tau * 1e-5);
  SND_CHECK_NEAR(h.strength, 0.0327 * 1.8 * 1.4, 1e-6);
  SND_CHECK_EQ(h.offset_frames, 7u);
  SND_CHECK_EQ(h.base, 3u);
  // A movable target lowers the effective mass.
  c.target_mass_kg = 0.0327f;
  SND_REQUIRE(snd_impact_hertz(&c, &h) == SND_OK);
  SND_CHECK_NEAR(h.strength, 0.0327 * 0.5 * 1.8 * 1.4, 1e-6);
  // Resting contact: no impulse, the longest contact time.
  c.speed_m_s = 0.0f;
  SND_REQUIRE(snd_impact_hertz(&c, &h) == SND_OK);
  SND_CHECK_EQ(h.strength, 0.0f);
  c.restitution = 1.5f;
  SND_CHECK_EQ(snd_impact_hertz(&c, &h), SND_ERR_INVALID_ARGUMENT);
}

SND_TEST(Impact, StrengthIsLinear) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.2f, -90.0f, &s) == SND_OK);
  std::vector<float> a(9600, 0.0f), b(9600, 0.0f);
  const snd_impact_hit h1 = Hit(10, 0, 0.75f, 0.0004f);
  const snd_impact_hit h2 = Hit(10, 0, 1.5f, 0.0004f);
  snd_impact_render(s.bank, &h1, 1, a.data(), 9600);
  snd_impact_render(s.bank, &h2, 1, b.data(), 9600);
  for (std::size_t i = 0; i < a.size(); ++i) SND_REQUIRE(b[i] == 2.0f * a[i]);
  for (std::size_t i = 0; i < 10; ++i) SND_CHECK_EQ(a[i], 0.0f);
}

SND_TEST(Impact, RenderRejectsBadHitsWithoutWriting) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.1f, -90.0f, &s) == SND_OK);
  std::vector<float> out(100, 1.0f);
  const snd_impact_hit hits[2] = {Hit(0, 0, 1.0f, 0.0f), Hit(0, 1, 1.0f, 0.0f)};  // base 1 does not exist
  SND_CHECK_EQ(snd_impact_render(s.bank, hits, 2, out.data(), 100), SND_ERR_INVALID_ARGUMENT);
  for (float v : out) SND_REQUIRE(v == 1.0f);
  const snd_impact_hit long_contact = Hit(0, 0, 1.0f, 0.02f);
  SND_CHECK_EQ(snd_impact_render(s.bank, &long_contact, 1, out.data(), 100), SND_ERR_INVALID_ARGUMENT);
}

// ---------------------------------------------------------------------------
// 8-byte hits
// ---------------------------------------------------------------------------
SND_TEST(Impact, HitEncodingRoundTrip) {
  SND_CHECK_EQ(sizeof(std::uint8_t[SND_IMPACT_HIT_BYTES]), static_cast<std::size_t>(8));
  const snd_impact_hit cases[] = {Hit(0, 0, 0.0f, 0.0f),        Hit(0xFFFFFF, 255, 65504.0f, 0.01f),
                                  Hit(48000, 7, 0.0824f, 3.1e-5f), Hit(12345, 42, 1.2345f, 0.00137f),
                                  Hit(1, 1, 6.0e-8f, 1.0e-7f)};
  for (const snd_impact_hit& h : cases) {
    std::uint8_t bytes[8];
    SND_REQUIRE(snd_impact_hit_encode(&h, bytes) == SND_OK);
    snd_impact_hit back{};
    SND_REQUIRE(snd_impact_hit_decode(bytes, &back) == SND_OK);
    SND_CHECK_EQ(back.offset_frames, h.offset_frames);
    SND_CHECK_EQ(back.base, h.base);
    // binary16: relative error <= 2^-11 for normal values, absolute <= 2^-25 below 2^-14.
    SND_CHECK_NEAR(back.strength, h.strength, std::fmax(h.strength * 4.9e-4, 3.0e-8));
    SND_CHECK_NEAR(back.contact_seconds, h.contact_seconds, std::fmax(h.contact_seconds * 4.9e-4, 3.0e-8));
    SND_CHECK(back.contact_seconds <= SND_IMPACT_MAX_CONTACT_SECONDS);
  }
  // Exact layout of one hit.
  std::uint8_t bytes[8];
  const snd_impact_hit h = Hit(0x030201, 4, 1.0f, 0.0f);
  SND_REQUIRE(snd_impact_hit_encode(&h, bytes) == SND_OK);
  const std::uint8_t expect[8] = {0x01, 0x02, 0x03, 0x04, 0x00, 0x3C, 0x00, 0x00};
  SND_CHECK(std::memcmp(bytes, expect, 8) == 0);
  // Out of range.
  snd_impact_hit bad = Hit(0x1000000, 0, 1.0f, 0.0f);
  SND_CHECK_EQ(snd_impact_hit_encode(&bad, bytes), SND_ERR_INVALID_ARGUMENT);
  bad = Hit(0, 256, 1.0f, 0.0f);
  SND_CHECK_EQ(snd_impact_hit_encode(&bad, bytes), SND_ERR_INVALID_ARGUMENT);
  bad = Hit(0, 0, -1.0f, 0.0f);
  SND_CHECK_EQ(snd_impact_hit_encode(&bad, bytes), SND_ERR_INVALID_ARGUMENT);
  bad = Hit(0, 0, 1.0f, INFINITY);
  SND_CHECK_EQ(snd_impact_hit_encode(&bad, bytes), SND_ERR_INVALID_ARGUMENT);
  // Decoding a negative or infinite field fails and leaves the output alone.
  const std::uint8_t neg[8] = {0, 0, 0, 0, 0x00, 0xBC, 0, 0};
  const std::uint8_t inf[8] = {0, 0, 0, 0, 0x00, 0x3C, 0x00, 0x7C};
  const std::uint8_t big[8] = {0, 0, 0, 0, 0x00, 0x3C, 0x00, 0x24};  // contact 0.0156 s
  snd_impact_hit keep = Hit(9, 9, 9.0f, 0.0f);
  SND_CHECK_EQ(snd_impact_hit_decode(neg, &keep), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_impact_hit_decode(inf, &keep), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_impact_hit_decode(big, &keep), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(keep.offset_frames, 9u);
}

// ---------------------------------------------------------------------------
// Real-time player
// ---------------------------------------------------------------------------
namespace {

struct PlayerStore {
  std::vector<unsigned char> memory;
  snd_impact_player* player = nullptr;
};

snd_result MakePlayer(const snd_impact_bank* bank, std::uint32_t active, std::uint32_t queue, PlayerStore* s) {
  const std::size_t bytes = snd_impact_player_bytes(bank, active, queue);
  if (bytes == 0) return SND_ERR_INVALID_ARGUMENT;
  s->memory.assign(bytes, 0);
  return snd_impact_player_init(s->memory.data(), bytes, bank, active, queue, &s->player);
}

std::vector<float> PlayInBlocks(const snd_impact_bank* bank, const std::vector<snd_impact_hit>& hits,
                                std::uint32_t frames, std::uint32_t block) {
  PlayerStore p;
  if (MakePlayer(bank, 16, 64, &p) != SND_OK) return {};
  for (const snd_impact_hit& h : hits) snd_impact_player_submit(p.player, &h);
  std::vector<float> out(frames, 0.0f);
  for (std::uint32_t at = 0; at < frames; at += block) {
    const std::uint32_t n = frames - at < block ? frames - at : block;
    SND_RT_SCOPE();
    snd_impact_player_render(p.player, out.data() + at, n);
  }
  return out;
}

}  // namespace

SND_TEST(Impact, PlayerMatchesOfflineForAnyBlockSize) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f, 0.6f, 0.6f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.3f, -90.0f, &s) == SND_OK);
  const std::vector<snd_impact_hit> hits = {Hit(0, 0, 1.0f, 0.0003f), Hit(100, 1, 0.5f, 0.002f),
                                            Hit(4800, 0, 0.2f, 0.0f), Hit(4801, 1, 2.0f, 0.01f)};
  const std::uint32_t frames = 24000;
  std::vector<float> offline(frames, 0.0f);
  SND_REQUIRE(snd_impact_render(s.bank, hits.data(), 4, offline.data(), frames) == SND_OK);
  for (std::uint32_t block : {1u, 7u, 64u, 480u, 24000u}) {
    const std::vector<float> got = PlayInBlocks(s.bank, hits, frames, block);
    SND_REQUIRE(got.size() == frames);
    SND_CHECK_MSG(std::memcmp(got.data(), offline.data(), sizeof(float) * frames) == 0, "block %u", block);
  }
  SND_CHECK_EQ(snd::test::rt::UnexpectedTotal(), 0u);
}

SND_TEST(Impact, PlayerQueueAndStealing) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.5f, 0.0f, &s) == SND_OK);
  PlayerStore p;
  SND_REQUIRE(MakePlayer(s.bank, 2, 3, &p) == SND_OK);  // queue rounds up to 4
  const snd_impact_hit h = Hit(0, 0, 1.0f, 0.0f);
  for (int i = 0; i < 4; ++i) SND_CHECK_EQ(snd_impact_player_submit(p.player, &h), SND_OK);
  SND_CHECK_EQ(snd_impact_player_submit(p.player, &h), SND_ERR_LIMIT_REACHED);
  const snd_impact_hit wrong_base = Hit(0, 1, 1.0f, 0.0f);
  SND_CHECK_EQ(snd_impact_player_submit(p.player, &wrong_base), SND_ERR_INVALID_ARGUMENT);
  float block[256];
  {
    SND_RT_SCOPE();
    snd_impact_player_render(p.player, block, 256);
  }
  snd_impact_player_stats st{};
  SND_REQUIRE(snd_impact_player_get_stats(p.player, &st) == SND_OK);
  SND_CHECK_EQ(st.submitted, 4u);
  SND_CHECK_EQ(st.queue_full, 1u);
  SND_CHECK_EQ(st.started, 4u);
  SND_CHECK_EQ(st.stolen, 2u);
  SND_CHECK_EQ(st.active, 2u);
  // The bases ran out after 0.5 s: no hit left.
  for (int i = 0; i < 100; ++i) snd_impact_player_render(p.player, block, 256);
  SND_REQUIRE(snd_impact_player_get_stats(p.player, &st) == SND_OK);
  SND_CHECK_EQ(st.active, 0u);
  for (float v : block) SND_REQUIRE(v == 0.0f);
}

SND_TEST(Impact, SynthCallbackFillsEveryChannel) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.1f, -90.0f, &s) == SND_OK);
  PlayerStore p;
  SND_REQUIRE(MakePlayer(s.bank, 4, 4, &p) == SND_OK);
  const snd_impact_hit h = Hit(3, 0, 1.0f, 0.0f);
  SND_REQUIRE(snd::phys::impact::Submit(p.player, h) == SND_OK);
  float l[64], r[64];
  float* chans[2] = {l, r};
  snd_render_context ctx{};
  ctx.sample_rate = kFs;
  snd::phys::impact::kPlayerSynthCallback(p.player, chans, 2, 64, &ctx);
  SND_CHECK(std::memcmp(l, r, sizeof(l)) == 0);
  SND_CHECK_EQ(l[2], 0.0f);
  SND_CHECK_EQ(l[3], snd_impact_bank_base(s.bank, 0)[0]);
}

// ---------------------------------------------------------------------------
// Edge cases found in review
// ---------------------------------------------------------------------------
SND_TEST(Impact, NegativeZeroRoundTrips) {
  std::uint8_t bytes[8];
  const snd_impact_hit h = Hit(5, 1, -0.0f, -0.0f);
  SND_REQUIRE(snd_impact_hit_encode(&h, bytes) == SND_OK);
  snd_impact_hit back{};
  SND_REQUIRE(snd_impact_hit_decode(bytes, &back) == SND_OK);
  SND_CHECK_EQ(back.strength, 0.0f);
  SND_CHECK(!std::signbit(back.strength));
  SND_CHECK_EQ(back.contact_seconds, 0.0f);
  // 10 ms encodes as binary16 0x211F (0.0100021 s), which decodes clamped to 10 ms; so does
  // 0x2120 (0.0100098 s, within 0.1 %); 0x2121 (0.0100174 s) is out of range.
  const snd_impact_hit longest = Hit(0, 0, 1.0f, SND_IMPACT_MAX_CONTACT_SECONDS);
  SND_REQUIRE(snd_impact_hit_encode(&longest, bytes) == SND_OK);
  SND_CHECK_EQ(bytes[6], 0x1F);
  SND_CHECK_EQ(bytes[7], 0x21);
  SND_REQUIRE(snd_impact_hit_decode(bytes, &back) == SND_OK);
  SND_CHECK_EQ(back.contact_seconds, SND_IMPACT_MAX_CONTACT_SECONDS);
  const std::uint8_t near[8] = {0, 0, 0, 0, 0x00, 0x3C, 0x20, 0x21};
  SND_REQUIRE(snd_impact_hit_decode(near, &back) == SND_OK);
  SND_CHECK_EQ(back.contact_seconds, SND_IMPACT_MAX_CONTACT_SECONDS);
  const std::uint8_t over[8] = {0, 0, 0, 0, 0x00, 0x3C, 0x21, 0x21};
  SND_CHECK_EQ(snd_impact_hit_decode(over, &back), SND_ERR_INVALID_ARGUMENT);
}

SND_TEST(Impact, BaseLengthIsTheNearestFrame) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  for (float secs : {0.1f, 0.3f, 0.6f, 1.1f}) {
    BankStore s;
    SND_REQUIRE(Build(o, secs, 0.0f, &s) == SND_OK);
    SND_CHECK_EQ(snd_impact_bank_base_frames(s.bank, 0),
                 static_cast<std::uint32_t>(std::lround(static_cast<double>(secs) * kFs)));
  }
}

SND_TEST(Impact, TrimNeverCutsThePeak) {
  Object o;
  o.modes = {{440.0f, 5.0f}, {1000.0f, 7.0f}};
  o.gains = {0.1f, 0.201f};
  o.bases = 1;
  BankStore s;
  SND_REQUIRE(Build(o, 0.1f, -1e-7f, &s) == SND_OK);
  SND_CHECK(snd_impact_bank_base_frames(s.bank, 0) >= 1u);
}

SND_TEST(Impact, HugeGainsAreRejected) {
  Object o;
  o.modes = {{440.0f, 5.0f}, {1000.0f, 7.0f}};
  o.gains = {3e38f, 3e38f};
  o.bases = 1;
  BankStore s;
  SND_CHECK_EQ(Build(o, 0.1f, 0.0f, &s), SND_ERR_INVALID_ARGUMENT);
}

SND_TEST(Impact, StealsTheLatestWaitingHitWhenNoneSounds) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.1f, 0.0f, &s) == SND_OK);
  PlayerStore p;
  SND_REQUIRE(MakePlayer(s.bank, 2, 8, &p) == SND_OK);
  // Two waiting hits (starting at 1000 and 2000), then one at 0 takes the slot of the 2000 one.
  const snd_impact_hit hits[3] = {Hit(1000, 0, 1.0f, 0.0f), Hit(2000, 0, 1.0f, 0.0f), Hit(0, 0, 1.0f, 0.0f)};
  for (const snd_impact_hit& h : hits) SND_REQUIRE(snd_impact_player_submit(p.player, &h) == SND_OK);
  std::vector<float> got(4800, 0.0f);
  snd_impact_player_render(p.player, got.data(), 4800);
  std::vector<float> expect(4800, 0.0f);
  const snd_impact_hit kept[2] = {hits[0], hits[2]};
  SND_REQUIRE(snd_impact_render(s.bank, kept, 2, expect.data(), 4800) == SND_OK);
  for (std::size_t i = 0; i < expect.size(); ++i) SND_REQUIRE(std::fabs(got[i] - expect[i]) <= 1e-6f * (1.0f + std::fabs(expect[i])));
  snd_impact_player_stats st{};
  SND_REQUIRE(snd_impact_player_get_stats(p.player, &st) == SND_OK);
  SND_CHECK_EQ(st.stolen, 1u);
}

SND_TEST(Impact, SynthCallbackAtAnotherRateIsSilent) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.1f, -90.0f, &s) == SND_OK);
  PlayerStore p;
  SND_REQUIRE(MakePlayer(s.bank, 4, 4, &p) == SND_OK);
  const snd_impact_hit h = Hit(0, 0, 1.0f, 0.0f);
  SND_REQUIRE(snd_impact_player_submit(p.player, &h) == SND_OK);
  float l[64], r[64];
  std::memset(l, 0x7F, sizeof(l));
  std::memset(r, 0x7F, sizeof(r));
  float* chans[2] = {l, r};
  snd_render_context ctx{};
  ctx.sample_rate = 44100;
  snd_impact_player_synth_callback(p.player, chans, 2, 64, &ctx);
  for (int i = 0; i < 64; ++i) SND_REQUIRE(l[i] == 0.0f && r[i] == 0.0f);
  // The hit stays queued and plays at the bank's rate.
  ctx.sample_rate = kFs;
  snd_impact_player_synth_callback(p.player, chans, 2, 64, &ctx);
  SND_CHECK_EQ(l[0], snd_impact_bank_base(s.bank, 0)[0]);
}

SND_TEST(Impact, PlayerAcceptsUnalignedMemory) {
  const Object o = PlateObject(WoodTop(), {0.3f, 0.4f});
  BankStore s;
  SND_REQUIRE(Build(o, 0.1f, -90.0f, &s) == SND_OK);
  const std::size_t bytes = snd_impact_player_bytes(s.bank, 4, 4);
  std::vector<unsigned char> mem(bytes + 3);
  snd_impact_player* player = nullptr;
  SND_REQUIRE(snd_impact_player_init(mem.data() + 3, bytes, s.bank, 4, 4, &player) == SND_OK);
  const snd_impact_hit h = Hit(0, 0, 1.0f, 0.0f);
  SND_CHECK_EQ(snd_impact_player_submit(player, &h), SND_OK);
  float out[16];
  snd_impact_player_render(player, out, 16);
  SND_CHECK_EQ(out[0], snd_impact_bank_base(s.bank, 0)[0]);
}
