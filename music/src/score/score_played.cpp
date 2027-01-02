// Domain: score music. Bowed and blown notes (score_played.hpp).
#include "score_played.hpp"

#include <cmath>
#include <cstddef>

namespace snd::music::score {

namespace {

constexpr float kPi = 3.14159265f;
constexpr std::uint32_t kHarmonics = 48;

float Clamp(float v, float lo, float hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }
float Db(float db) noexcept { return std::exp(db * 0.115129255f); }
std::uint32_t GroupOf(std::uint32_t harmonic) noexcept { return harmonic <= 2u ? 0u : harmonic <= 6u ? 1u : harmonic <= 14u ? 2u : 3u; }

}  // namespace

float Players::Uniform() noexcept {
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return static_cast<float>(static_cast<std::int32_t>(rng_)) * (1.0f / 2147483648.0f);
}
float Players::Normal() noexcept { return (Uniform() + Uniform() + Uniform()); }  // variance 1

// Starts a walk somewhere in its usual range instead of in the middle.
void Players::Begin(Walk* w, const Prediction& p) noexcept {
  const float r1 = p.a1 / (1.0f - p.a2);
  const float r2 = p.a1 * r1 + p.a2;
  const float left = 1.0f - p.a1 * r1 - p.a2 * r2;
  const float usual = p.spread / std::sqrt(left > 1.0e-3f ? left : 1.0e-3f);
  w->before = usual * Normal();
  w->now = r1 * w->before + usual * std::sqrt(Clamp(1.0f - r1 * r1, 0.0f, 1.0f)) * Normal();
}
void Players::Step(Walk* w, const Prediction& p) noexcept {
  const float next = p.a1 * w->now + p.a2 * w->before + p.spread * Normal();
  w->before = w->now;
  w->now = next;
}

void Players::Start(const PlayedStart& s, float* waves) noexcept {
  *this = Players();
  const PlayedModel& m = *s.model;
  model_ = s.model;
  waves_ = waves;
  count_ = s.players < kMaxPlayers ? s.players : kMaxPlayers;
  rng_ = s.seed != 0u ? s.seed : 1u;
  articulation_ = s.articulation;
  fs_ = s.sampleRate;
  hz_ = s.hz;
  dynamic_ = Clamp((s.velocity - 0.72f) * 1.6f, -0.8f, 0.6f);
  tremolo_ = s.tremoloHz;

  // The body: peaking filters at measured resonances.
  for (std::uint32_t k = 0; k < kBodySections; ++k) {
    const BodySection& b = m.body[k];
    const float a = std::exp(b.db * 0.0575646f);
    const float w = 2.0f * kPi * Clamp(b.hz, 20.0f, 0.45f * fs_) / fs_;
    const float alpha = std::sin(w) / (2.0f * b.q);
    const float scale = 1.0f / (1.0f + alpha / a);
    b0_[k] = (1.0f + alpha * a) * scale;
    b1_[k] = a1_[k] = -2.0f * std::cos(w) * scale;
    b2_[k] = (1.0f - alpha * a) * scale;
    a2_[k] = (1.0f - alpha / a) * scale;
  }
  const auto body = [&](float hz) noexcept {  // power gain of the body at a frequency
    const float w = 2.0f * kPi * hz / fs_;
    const float c1 = std::cos(w), s1 = std::sin(w), c2 = 2.0f * c1 * c1 - 1.0f, s2 = 2.0f * s1 * c1;
    float g = 1.0f;
    for (std::uint32_t k = 0; k < kBodySections; ++k) {
      const float nr = b0_[k] + b1_[k] * c1 + b2_[k] * c2, ni = b1_[k] * s1 + b2_[k] * s2;
      const float dr = 1.0f + a1_[k] * c1 + a2_[k] * c2, di = a1_[k] * s1 + a2_[k] * s2;
      g *= (nr * nr + ni * ni) / (dr * dr + di * di + 1.0e-12f);
    }
    return g;
  };

  // One period per group of harmonics, at the string.
  for (std::uint32_t i = 0; i < kLineFrames; ++i) waves_[i] = 0.0f;
  const float octaves = Clamp((s.key - m.key) / 12.0f, -2.0f, 2.0f);
  float power = 0.0f;
  for (std::uint32_t h = 1; h <= kHarmonics; ++h) {
    const float f = s.hz * static_cast<float>(h);
    if (f > 0.42f * fs_ || f > 15000.0f) break;
    const std::uint32_t known = h <= kModelHarmonics ? h - 1u : kModelHarmonics - 1u;
    const float db = m.harmonics[known] + m.perOctave[known] * octaves - 0.9f * static_cast<float>(h - 1u - known);
    float voiced = db;
    if (s.tone != nullptr) {
      voiced += s.tone->partial_db[h < 8u ? h - 1u : 7u] + s.tone->brightness_db * std::log2(static_cast<float>(h));
    }
    const float level = Db(voiced);
    const std::uint32_t group = GroupOf(h);
    const float loud = Db(m.loudGroups[group] * dynamic_);
    power += 0.5f * level * level * loud * loud * body(f);
    // A rotating pointer draws the sine; the phases are those of a bowed or lipped edge.
    const float w = 2.0f * kPi * static_cast<float>(h) / static_cast<float>(kWave);
    const float c = std::cos(w), d = std::sin(w);
    const float start = 0.35f * Uniform();
    float x = level * std::cos(start), y = level * std::sin(start);
    float* wave = waves_ + group;  // the groups lie side by side
    for (std::uint32_t i = 0; i < kWave; ++i) {
      wave[std::size_t{i} * kHarmonicGroups] += y;
      const float nx = x * c - y * d;
      y = x * d + y * c;
      x = nx;
    }
  }
  const float scale = 0.35f / std::sqrt(power + 1.0e-9f);
  for (std::uint32_t i = 0; i < kLineFrames; ++i) waves_[i] *= scale;
  noise_ = 0.35f * Db(m.noiseDb) * 1.2f * (s.tone != nullptr ? s.tone->strike : 1.0f);
  noiseCoef_ = 1.0f - std::exp(-2.0f * kPi * 5500.0f / fs_);

  // The beginning. A long note blooms as in the recordings; a short one has to speak at once.
  const float held = Clamp(s.seconds, 0.05f, 10.0f);
  const float room = Clamp((held - 0.12f) / 0.9f, 0.0f, 1.0f);
  attack_ = Clamp(0.55f * m.attackSeconds, 0.012f, 0.16f);
  if (attack_ > 0.28f * held) attack_ = 0.28f * held;
  if (s.tremoloHz > 0.0f) attack_ = 0.03f;
  start_ = Db(-Clamp(m.bloomDb, 0.0f, 6.0f) * room);
  bloom_ = 0.25f + 0.35f * Clamp(held, 0.0f, 1.2f);
  from_ = s.legato ? 0.45f : 0.0f;
  if (s.legato) attack_ = Clamp(attack_, 0.03f, 0.07f);
  glide_ = s.legato ? Clamp(s.glideCents, -700.0f, 700.0f) : 0.0f;
  glideTime_ = 0.022f;
  const float longer = s.tone != nullptr ? s.tone->ring : 1.0f;
  if (articulation_ == 2u) {
    // Open-bore woodwind air column: low stored energy, crisp convergence after breath stops.
    ring_ = Clamp(0.44f * m.ringSeconds, 0.18f, 0.42f) * longer;
    const float most = (0.14f + 0.55f * held) * longer;
    if (ring_ > most) ring_ = most;
    freeRing_ = ring_;
    freeMix_ = 0.0f;
  } else {
    ring_ = 0.62f * m.ringSeconds * longer;
    const float most = (0.16f + 0.7f * held) * longer;
    if (ring_ > most) ring_ = most;
    if (articulation_ == 1u) {
      // Bowed string: after bow lift, the unbowed string and wooden body ring smoothly on
      // in the fundamental and low overtones, slightly longer on lower strings and sustained strokes.
      const float pitchScale = Clamp(std::exp2((67.0f - s.key) / 48.0f), 0.78f, 1.35f);
      freeRing_ = Clamp(0.86f * m.ringSeconds * pitchScale, 0.34f, 1.35f) * longer;
      const float freeCap = (0.40f + 0.75f * held) * longer;
      if (freeRing_ > freeCap) freeRing_ = freeCap;
      freeMix_ = 0.78f;
    } else {
      freeRing_ = ring_;
      freeMix_ = 0.0f;
    }
  }
  vibratoScale_ = Clamp((held - 0.1f) / 0.4f, 0.0f, 1.0f);

  const float loudness = 1.0f / std::sqrt(static_cast<float>(count_));
  const float wide = Clamp(std::exp2((66.0f - s.key) / 24.0f), 1.0f, 2.2f);  // low strings: no slow beating
  for (std::uint32_t u = 0; u < count_; ++u) {
    Player& p = players_[u];
    const float place = count_ > 1u ? 2.0f * static_cast<float>(u) / static_cast<float>(count_ - 1u) - 1.0f : 0.0f;
    p.phase = 0.5f + 0.5f * Uniform();
    p.detune = count_ > 1u ? 6.5f * wide * Normal() : 1.5f * Normal();
    p.late = count_ > 1u ? (0.5f + 0.5f * Uniform()) * Clamp(0.12f * held, 0.0f, 0.045f) : 0.0f;
    p.vibratoPhase = 0.5f + 0.5f * Uniform();
    p.vibratoRate = 1.0f + 0.09f * Normal();
    p.vibratoDepth = Clamp(1.0f + m.vibratoSpread * Normal(), 0.35f, 1.8f);
    p.stroke = 0.5f + 0.5f * Uniform();
    const float a = (place * s.width + 1.0f) * 0.25f * kPi;
    p.panL = std::cos(a) * s.panL * 1.4142f * loudness;
    p.panR = std::sin(a) * s.panR * 1.4142f * loudness;
    Begin(&p.pitch, m.pitch);
    for (std::uint32_t g = 0; g < kHarmonicGroups; ++g) Begin(&p.level[g], m.level[g]);
  }
}

float Players::Envelope(float age) const noexcept {
  if (age <= 0.0f) return from_;
  const float rise = 1.0f - (1.0f - from_) * std::exp(-2.6f * age / attack_);
  return rise * (1.0f - (1.0f - start_) * std::exp(-2.2f * age / bloom_));
}

void Players::Render(float cents, const Hand& hand, float bright, float effort, bool released, std::uint32_t frames, float* l, float* r) noexcept {
  const PlayedModel& m = *model_;
  const float seconds = static_cast<float>(frames) / fs_;
  since_ += seconds;
  while (since_ >= kPredictionSeconds) {
    since_ -= kPredictionSeconds;
    for (std::uint32_t u = 0; u < count_; ++u) {
      Player& p = players_[u];
      Step(&p.pitch, m.pitch);
      Step(&p.vibrato, {1.96f, -0.9632f, 0.0035f});  // the hand speeds up and slows down
      for (std::uint32_t g = 0; g < kHarmonicGroups; ++g) Step(&p.level[g], m.level[g]);
    }
  }
  const float between = since_ / kPredictionSeconds;
  if (released) {
    release_ *= std::exp(-4.0f * seconds / ring_);
    if (articulation_ == 1u) {
      const float effectiveFree = handedOver_ && freeRing_ > ring_ ? ring_ : freeRing_;
      freeRelease_ *= std::exp(-4.0f * seconds / effectiveFree);
      noiseRelease_ *= std::exp(-seconds / 0.024f);     // rosin friction stops once bow lifts
      vibratoRelease_ *= std::exp(-seconds / 0.12f);    // free string settles without fresh finger drive
    } else if (articulation_ == 2u) {
      freeRelease_ = release_;
      noiseRelease_ *= std::exp(-seconds / 0.036f);     // soft breath closure after jet stops
      vibratoRelease_ *= std::exp(-seconds / 0.06f);
      if (!handedOver_) releasePitch_ += (-5.0f - releasePitch_) * (1.0f - std::exp(-seconds / 0.045f));
    } else {
      freeRelease_ = release_;
    }
  }
  glide_ *= std::exp(-seconds / glideTime_);
  const float grown = Clamp((age_ - 0.12f) / 0.35f, 0.0f, 1.0f) * vibratoScale_;
  // A crescendo is more than volume: pressing harder brings out the upper harmonics and widens
  // the vibrato. It follows the hand, not the steps of the controller.
  if (age_ == 0.0f) effort_ = effort;
  effort_ += (effort - effort_) * (1.0f - std::exp(-seconds / 0.06f));
  const float held = 1.4f * (effort_ - 1.0f);  // 0 at full
  const float depth = (m.vibratoCents * grown * (1.0f + 0.35f * held) + hand.vibratoCents) * vibratoRelease_;
  const float inverse = 1.0f / static_cast<float>(frames);
  float breath[2] = {0.0f, 0.0f};
  float pulse[64];
  for (std::uint32_t i = 0; i < frames; ++i) l[i] = r[i] = 0.0f;

  // Per-harmonic-group share of the post-bow free-string resonance: fundamental & 2nd harmonic
  // ring longest while upper bow-edge harmonics damp rapidly after bow lift.
  static constexpr float kFreeShare[kHarmonicGroups] = {1.0f, 0.18f, 0.0f, 0.0f};
  const float groupExp = articulation_ == 2u ? 0.55f : articulation_ == 1u ? 0.42f : 0.25f;

  for (std::uint32_t u = 0; u < count_; ++u) {
    Player& p = players_[u];
    const auto at = [&](const Walk& w) noexcept { return w.before + (w.now - w.before) * between; };
    p.vibratoPhase += (hand.vibratoHz > 0.0f ? hand.vibratoHz : m.vibratoHz) * p.vibratoRate * Clamp(1.0f + at(p.vibrato), 0.7f, 1.3f) * seconds;
    p.vibratoPhase -= std::floor(p.vibratoPhase);
    const float swing = std::sin(2.0f * kPi * p.vibratoPhase);
    const float total = cents + p.detune + hand.wander * at(p.pitch) + glide_ + releasePitch_ + depth * p.vibratoDepth * swing;
    const float step = Clamp(hz_ * std::exp2(total / 1200.0f) / fs_, 1.0e-5f, 0.45f);
    float baseEnv = Envelope(age_ - p.late);
    if (tremolo_ > 0.0f) {  // the bow turns round: every stroke a little different in time
      p.stroke += tremolo_ * p.vibratoRate * Clamp(1.0f + 2.0f * at(p.vibrato), 0.6f, 1.4f) * seconds;
      p.stroke -= std::floor(p.stroke);
      baseEnv *= 0.3f + 0.95f * std::sqrt(std::sin(kPi * p.stroke));
    }
    const float envelope = baseEnv * release_;
    // Louder is brighter, also inside a note; letting go takes the highest first.
    const float force = dynamic_ + 0.5f * (envelope - 1.0f) + bright + held;
    float g[kHarmonicGroups], dg[kHarmonicGroups];
    for (std::uint32_t k = 0; k < kHarmonicGroups; ++k) {
      const float wander = Clamp(at(p.level[k]), -9.0f, 7.0f);
      float groupEnv = envelope;
      if (released) {
        const float driven = release_ * (k == 0u ? 1.0f : std::pow(release_, groupExp * static_cast<float>(k)));
        if (freeMix_ > 0.0f && kFreeShare[k] > 0.0f) {
          const float share = freeMix_ * kFreeShare[k];
          groupEnv = baseEnv * ((1.0f - share) * driven + share * freeRelease_);
        } else {
          groupEnv = baseEnv * driven;
        }
      }
      const float to = groupEnv * Db(m.loudGroups[k] * Clamp(force, -1.6f, 1.0f) + 0.8f * hand.wander * wander + (k > 0u ? 6.0f * bright : 0.0f));
      g[k] = p.gain[k];
      dg[k] = (to - g[k]) * inverse;
      p.gain[k] = to;
    }
    const float panL = p.panL, panR = p.panR;
    float phase = p.phase;
    for (std::uint32_t i = 0; i < frames; ++i) {
      phase += step;
      if (phase >= 1.0f) phase -= 1.0f;
      const float x = phase * static_cast<float>(kWave);
      const auto a = static_cast<std::uint32_t>(x);
      const float f = x - static_cast<float>(a);
      const float* here = waves_ + std::size_t{a & (kWave - 1u)} * kHarmonicGroups;
      const float* next = waves_ + std::size_t{(a + 1u) & (kWave - 1u)} * kHarmonicGroups;
      float part[kHarmonicGroups];
      for (std::uint32_t k = 0; k < kHarmonicGroups; ++k) {
        g[k] += dg[k];
        part[k] = g[k] * (here[k] + (next[k] - here[k]) * f);
      }
      const float s = (part[0] + part[1]) + (part[2] + part[3]);
      l[i] += s * panL;
      r[i] += s * panR;
      if (u == 0u) pulse[i] = 0.55f + 0.9f * phase;
    }
    p.phase = phase;
    const float noiseEnv = baseEnv * (articulation_ != 0u ? noiseRelease_ : release_);
    breath[0] += noiseEnv * panL;
    breath[1] += noiseEnv * panR;
  }
  // Rosin or air, strongest when the note starts, pushed along by the first player's period.
  const float noise = noise_ * (1.0f + 2.5f * std::exp(-age_ * 30.0f) * (1.0f - from_)) / std::sqrt(static_cast<float>(count_)) * 2.2f;
  for (std::uint32_t i = 0; i < frames; ++i) {
    noiseL_ += noiseCoef_ * (Uniform() - noiseL_);
    noiseR_ += noiseCoef_ * (Uniform() - noiseR_);
    l[i] += noiseL_ * noise * breath[0] * pulse[i];
    r[i] += noiseR_ * noise * breath[1] * pulse[i];
  }
  for (std::uint32_t k = 0; k < kBodySections; ++k) {
    if (model_->body[k].db == 0.0f) continue;
    const float b0 = b0_[k], b1 = b1_[k], b2 = b2_[k], a1 = a1_[k], a2 = a2_[k];
    float l1 = z_[0][k][0], l2 = z_[0][k][1], r1 = z_[1][k][0], r2 = z_[1][k][1];
    for (std::uint32_t i = 0; i < frames; ++i) {
      const float xl = l[i], xr = r[i];
      const float yl = b0 * xl + l1, yr = b0 * xr + r1;
      l1 = b1 * xl - a1 * yl + l2;
      r1 = b1 * xr - a1 * yr + r2;
      l2 = b2 * xl - a2 * yl;
      r2 = b2 * xr - a2 * yr;
      l[i] = yl;
      r[i] = yr;
    }
    z_[0][k][0] = l1;
    z_[0][k][1] = l2;
    z_[1][k][0] = r1;
    z_[1][k][1] = r2;
  }
  age_ += seconds;
  const float tail = articulation_ == 1u ? (release_ > freeRelease_ ? release_ : freeRelease_) : release_;
  silent_ = released && tail < 3.0e-4f;
}

}  // namespace snd::music::score
