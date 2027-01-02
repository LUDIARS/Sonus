// Domain: score music. Synthesis engines (score_voice.hpp).
#include "score_voice.hpp"

#include <cmath>

namespace snd::music::score {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kInvChunk = 1.0f / static_cast<float>(kChunk);
constexpr float kSilence = 2.0e-5f;
constexpr std::uint32_t kQuietChunks = 24;

float KeyHz(std::uint32_t key) noexcept { return 440.0f * std::exp2((static_cast<float>(key) - 69.0f) / 12.0f); }
float Clamp(float v, float lo, float hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }

// sin(2 pi x) for any x of moderate size; about 0.1 % off, enough for modulators.
inline float Sine(float x) noexcept {
  x -= std::floor(x + 0.5f);
  const float y = 8.0f * x - 16.0f * x * std::fabs(x);
  return y + 0.225f * (y * std::fabs(y) - y);
}

// Correction that rounds a step at phase 0 over one sample each side.
inline float PolyBlep(float phase, float step) noexcept {
  if (phase < step) {
    const float t = phase / step;
    return t + t - t * t - 1.0f;
  }
  if (phase > 1.0f - step) {
    const float t = (phase - 1.0f) / step;
    return t * t + t + t + 1.0f;
  }
  return 0.0f;
}

void PanGains(float pan, float* l, float* r) noexcept {  // -1 .. 1, equal power
  const float a = (Clamp(pan, -1.0f, 1.0f) + 1.0f) * 0.25f * kPi;
  *l = std::cos(a);
  *r = std::sin(a);
}

inline float SoftClip(float x) noexcept {  // tanh-like, exact limits +-1
  x = Clamp(x, -3.0f, 3.0f);
  return x * (27.0f + x * x) / (27.0f + 9.0f * x * x);
}

float PianoReleaseSeconds(std::uint32_t key) noexcept {
  // Acoustic piano felt damper profile: heavy wound bass strings settle slower (~130 ms tau),
  // mid register damps cleanly (~75 ms tau at middle C), and top treble (F#6+) has no dampers.
  if (key >= 90u) return 2.6f;
  if (key > 84u) {
    const float t = static_cast<float>(key - 84u) / 6.0f;
    return 0.24f + t * t * (2.6f - 0.24f);
  }
  if (key <= 21u) return 0.52f;
  if (key < 48u) {
    const float t = static_cast<float>(key - 21u) / 27.0f;
    return 0.52f + t * (0.36f - 0.52f);
  }
  const float t = static_cast<float>(key - 48u) / 36.0f;
  return 0.36f + t * (0.24f - 0.36f);
}

std::uint32_t Gcd(std::uint32_t a, std::uint32_t b) noexcept {
  while (b != 0u) {
    const std::uint32_t r = a % b;
    a = b;
    b = r;
  }
  return a;
}

}  // namespace

float Voice::Random() noexcept {
  rng_ ^= rng_ << 13;
  rng_ ^= rng_ >> 17;
  rng_ ^= rng_ << 5;
  return static_cast<float>(static_cast<std::int32_t>(rng_)) * (1.0f / 2147483648.0f);
}

void Voice::Start(const NoteStart& n, float* delayLine, std::uint32_t delayFrames) noexcept {
  const std::uint32_t keepSlot = slot, keepChoke = choke;
  const std::uint64_t keepOrder = order;
  const double keepEnd = endTick;
  *this = Voice();
  slot = keepSlot;
  choke = keepChoke;
  order = keepOrder;
  endTick = keepEnd;
  patch_ = n.patch;
  fs_ = n.sampleRate;
  key_ = n.key;
  velocity_ = n.velocity;
  if (n.tone != nullptr) {
    velocity_ = Clamp(0.8f + (velocity_ - 0.8f) * n.tone->touch, 0.02f, 1.0f);
    ring_ = n.tone->ring;
    soften_ = n.tone->soften_s;
    strike_ = n.tone->strike;
    bright_ = n.tone->brightness_db / 6.0f;
  }
  delay_ = n.offset;
  rng_ = n.seed * 2654435761u + 0x9E3779B9u;
  if (rng_ == 0u) rng_ = 1u;
  line_ = delayLine;
  lineMask_ = delayFrames - 1u;
  active_ = true;
  peak_ = 1.0f;
  hz_ = KeyHz(n.key);
  vibratoPhase_ = 0.5f + 0.5f * Random();
  if (patch_ == nullptr) {
    StartDrum();
    return;
  }
  onset_ = patch_->onsetSeconds;
  releaseTime_ = patch_->keyDamped ? PianoReleaseSeconds(n.key) : patch_->release;
  amplitude_ = patch_->gain * std::pow(velocity_, 1.5f);
  PanGains((static_cast<float>(n.key) - 62.0f) / 50.0f * patch_->width, &panL_, &panR_);  // low left, high right
  switch (patch_->engine) {
    case Engine::Analog: kind_ = Kind::Analog; StartAnalog(); break;
    case Engine::Fm:
      kind_ = Kind::Fm;
      for (int i = 0; i < 4; ++i) phase_[i] = 0.0f;
      break;
    case Engine::Pluck: kind_ = Kind::Pluck; StartPluck(); break;
    case Engine::Modal: kind_ = Kind::Modal; StartModal(); if (n.tone != nullptr) Voicing(*n.tone); break;
    case Engine::Struck: kind_ = Kind::Modal; StartStruck(); if (n.tone != nullptr) Voicing(*n.tone); break;
    case Engine::Played: {
      kind_ = Kind::Played;
      PlayedStart s;
      s.model = PlayedFor(*patch_, n.key);
      s.players = patch_->players;
      s.hz = hz_;
      s.key = static_cast<float>(n.key);
      s.velocity = velocity_;
      s.tone = n.tone;
      s.seconds = n.seconds;
      s.panL = panL_;
      s.panR = panR_;
      s.width = patch_->width;
      s.tremoloHz = patch_->tremoloHz;
      s.legato = n.legato;
      s.glideCents = n.glideCents;
      s.articulation = static_cast<std::uint8_t>(patch_->articulation);
      s.seed = rng_;
      s.sampleRate = fs_;
      players_.Start(s, delayLine);
      break;
    }
  }
}

// ---------------------------------------------------------------------------
// Envelope
// ---------------------------------------------------------------------------
float Voice::NextEnvelope() noexcept {
  const float dt = static_cast<float>(kChunk) / fs_;
  float e = envelope_;
  if (released_) {
    const float release = releaseTime_ * ring_;
    e *= std::exp(-dt * 4.0f / (release > 0.005f ? release : 0.005f));
  } else if (!attackDone_) {
    e = patch_->attack > dt ? e + dt / patch_->attack : 1.0f;
    if (e >= 1.0f) {
      e = 1.0f;
      attackDone_ = true;
    }
  } else {
    e = patch_->sustain + (e - patch_->sustain) * std::exp(-dt * 3.0f / patch_->decay);
  }
  return e;
}

void Voice::Render(const PartControls& given, float* left, float* right) noexcept {
  float l[kChunk] = {}, r[kChunk] = {};
  PartControls c = given;
  c.brightOctaves += bright_;
  if (kind_ == Kind::Drum) {
    Drum(l, r);
  } else if (kind_ == Kind::Played) {
    players_.Render(c.bendCents, {30.0f * c.modulation + c.vibratoCents, c.vibratoHz, c.wander}, Clamp(0.35f * given.brightOctaves, -1.0f, 1.0f), c.effort, released_, kChunk, l, r);
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      l[i] *= amplitude_;
      r[i] *= amplitude_;
    }
    if (players_.silent()) killed_ = true;
  } else {
    const Patch& p = *patch_;
    // Vibrato grows in after its delay.
    float cents = c.bendCents;
    const float wander = kind_ != Kind::Modal ? c.wander : 1.5f * (c.wander - 1.0f);  // struck metal is still by itself
    if (wander > 0.0f) {
      const float next = 1.985f * driftNow_ - 0.98515f * driftBefore_ + 0.0025f * Random();
      driftBefore_ = driftNow_;
      driftNow_ = next;
      cents += 6.0f * wander * Clamp(next, -1.0f, 1.0f);
    }
    const float depth = (p.vibratoCents + 45.0f * c.modulation + c.vibratoCents) * Clamp((age_ - (c.vibratoCents > 0.0f ? 0.0f : p.vibratoDelay)) * 4.0f, 0.0f, 1.0f);
    if (depth > 0.0f) {
      vibratoPhase_ += (c.vibratoHz > 0.0f ? c.vibratoHz : p.vibratoHz) * static_cast<float>(kChunk) / fs_;
      vibratoPhase_ -= std::floor(vibratoPhase_);
      cents += depth * Sine(vibratoPhase_);
    }
    const float bend = cents == 0.0f ? 1.0f : std::exp2(cents / 1200.0f);
    switch (kind_) {
      case Kind::Analog: Analog(hz_ * bend, c, l, r); break;
      case Kind::Fm: Fm(hz_ * bend, c, l, r); break;
      case Kind::Pluck: Pluck(hz_ * bend, c, l, r); break;
      default: Modal(bend, l, r); break;
    }
    envelopeBefore_ = envelope_;
    if (age_ == 0.0f && p.attack <= 0.0f) {
      envelopeBefore_ = envelope_ = 1.0f;
      attackDone_ = true;
    } else {
      envelope_ = NextEnvelope();
    }
    float e = envelopeBefore_ * amplitude_;
    const float step = (envelope_ * amplitude_ - e) * kInvChunk;
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      e += step;
      l[i] *= e;
      r[i] *= e;
    }
  }
  const float fadeIn = soften_ > onset_ ? soften_ : onset_;
  if (age_ < fadeIn && kind_ != Kind::Drum) {
    const float dt = 1.0f / fs_;
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      const float g = Clamp((age_ + static_cast<float>(i) * dt) / fadeIn, 0.0f, 1.0f);
      l[i] *= g;
      r[i] *= g;
    }
  }
  if (killed_) {
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      const float g = faded_ ? 0.0f : 1.0f - static_cast<float>(i + 1u) * kInvChunk;
      l[i] *= g;
      r[i] *= g;
    }
    active_ = !faded_;  // one more chunk: the held-back end of the fade
    faded_ = true;
  }
  // The note started `delay_` frames into a chunk and stays that much behind the grid.
  const std::uint32_t shift = delay_;
  float peak = 0.0f;
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    const float sl = i < shift ? heldL_[i] : l[i - shift];
    const float sr = i < shift ? heldR_[i] : r[i - shift];
    left[i] += sl;
    right[i] += sr;
    const float a = std::fabs(sl) + std::fabs(sr);
    peak = a > peak ? a : peak;
  }
  for (std::uint32_t i = 0; i < shift; ++i) {
    heldL_[i] = l[kChunk - shift + i];
    heldR_[i] = r[kChunk - shift + i];
  }
  peak_ = peak > peak_ * 0.9f ? peak : peak_ * 0.9f;
  age_ += static_cast<float>(kChunk) / fs_;
  quietChunks_ = peak < kSilence ? quietChunks_ + 1u : 0u;
  if (quietChunks_ > kQuietChunks && (released_ || kind_ == Kind::Drum || kind_ == Kind::Pluck ||
                                      (kind_ == Kind::Modal && patch_->ring > 0.0f) ||
                                      (kind_ != Kind::Modal && patch_->sustain <= 0.0f))) {
    active_ = false;
  }
}

// ---------------------------------------------------------------------------
// Analog
// ---------------------------------------------------------------------------
void Voice::StartAnalog() noexcept {
  const Patch& p = *patch_;
  const float n = static_cast<float>(p.unison);
  for (std::uint32_t u = 0; u < p.unison; ++u) {
    const float place = p.unison > 1u ? 2.0f * static_cast<float>(u) / (n - 1.0f) - 1.0f : 0.0f;
    ratio_[u] = std::exp2((place * p.detuneCents + 1.5f * Random()) / 1200.0f);
    phase_[u] = 0.5f + 0.5f * Random();
    const float side = p.unison > 1u ? ((u & 1u) != 0u ? 1.0f : -1.0f) * (0.35f + 0.65f * std::fabs(place)) * p.width : 0.0f;
    float l, r;
    PanGains(side, &l, &r);
    gainL_[u] = l * panL_ * 1.4142f / std::sqrt(n);
    gainR_[u] = r * panR_ * 1.4142f / std::sqrt(n);
  }
}

void Voice::Analog(float hz, const PartControls& c, float* l, float* r) noexcept {
  const Patch& p = *patch_;
  const float base = Clamp(hz / fs_, 1.0e-5f, 0.45f);
  for (std::uint32_t u = 0; u < p.unison; ++u) {
    const float step = Clamp(base * ratio_[u], 1.0e-5f, 0.45f);
    float phase = phase_[u];
    const float gl = gainL_[u], gr = gainR_[u];
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      phase += step;
      if (phase >= 1.0f) phase -= 1.0f;
      const float blep = PolyBlep(phase, step);
      float s = p.saw * (2.0f * phase - 1.0f - blep);
      if (p.pulse > 0.0f) {
        float other = phase + 1.0f - p.pulseWidth;
        if (other >= 1.0f) other -= 1.0f;
        s += p.pulse * ((phase < p.pulseWidth ? 1.0f : -1.0f) + blep - PolyBlep(other, step) + 1.0f - 2.0f * p.pulseWidth);
      }
      if (p.triangle > 0.0f) s += p.triangle * (1.0f - 4.0f * std::fabs(phase - 0.5f));
      l[i] += s * gl;
      r[i] += s * gr;
    }
    phase_[u] = phase;
  }
  if (p.sub > 0.0f) {
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      subPhase_ += base * 0.5f;
      if (subPhase_ >= 1.0f) subPhase_ -= 1.0f;
      const float s = p.sub * Sine(subPhase_);
      l[i] += s * panL_;
      r[i] += s * panR_;
    }
  }
  if (p.noise > 0.0f) {
    const float level = p.noise * (1.0f + 3.0f * std::exp(-age_ * 25.0f));  // the chiff of the attack
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      const float s = level * Random();
      l[i] += s;
      r[i] += s;
    }
  }
  // Low-pass, 12 dB per octave (state variable, trapezoidal).
  const float octaves = p.cutoffOctaves + p.envelopeOctaves * std::exp(-age_ * 3.0f / p.envelopeDecay) +
                        p.velocityBright * (velocity_ - 0.8f) + c.brightOctaves;
  const float cutoff = Clamp(hz * std::exp2(octaves), 60.0f, Clamp(0.42f * fs_, 60.0f, 17000.0f));
  const float target = std::tan(kPi * cutoff / fs_);
  float g = age_ == 0.0f ? target : cutoffG_;
  const float dg = (target - g) * kInvChunk;
  const float k = 1.0f / p.q;
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    g += dg;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    const float a2 = g * a1;
    float v3 = l[i] - filter_[1];
    float v1 = a1 * filter_[0] + a2 * v3;
    float v2 = filter_[1] + g * v1;
    filter_[0] = 2.0f * v1 - filter_[0];
    filter_[1] = 2.0f * v2 - filter_[1];
    l[i] = v2;
    v3 = r[i] - filter_[3];
    v1 = a1 * filter_[2] + a2 * v3;
    v2 = filter_[3] + g * v1;
    filter_[2] = 2.0f * v1 - filter_[2];
    filter_[3] = 2.0f * v2 - filter_[3];
    r[i] = v2;
  }
  cutoffG_ = target;
  if (p.drive > 0.0f) {
    const float in = 1.0f + 9.0f * p.drive * (0.4f + 0.6f * velocity_);
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      l[i] = SoftClip(l[i] * in);
      r[i] = SoftClip(r[i] * in);
    }
  }
}

// ---------------------------------------------------------------------------
// Fm
// ---------------------------------------------------------------------------
void Voice::Fm(float hz, const PartControls& c, float* l, float* r) noexcept {
  const Patch& p = *patch_;
  const float base = hz / fs_;
  const float dt = static_cast<float>(kChunk) / fs_;
  // High notes take less modulation, or the side bands fold back.
  const float keyScale = Clamp(1.0f - (static_cast<float>(key_) - 60.0f) / 60.0f, 0.15f, 1.3f);
  const float bright = std::exp2(p.velocityBright * (velocity_ - 0.8f) + c.brightOctaves);
  for (std::uint32_t k = 0; k < 2u; ++k) {
    if (p.level[k] == 0.0f) continue;
    const auto index = [&](float t) noexcept {
      return p.index[k] * (p.indexSustain + (1.0f - p.indexSustain) * std::exp(-t * 3.0f / p.indexDecay[k])) * keyScale * bright *
             0.159155f;
    };
    float depth = index(age_);
    const float dd = (index(age_ + dt) - depth) * kInvChunk;
    const float stepC = base * p.carrier[k];
    const float modulatorHz = p.modulator[k] * hz;
    const float stepM = modulatorHz < 0.45f * fs_ ? base * p.modulator[k] : 0.0f;
    float pc = phase_[2u * k], pm = phase_[2u * k + 1u];
    const float side = (k == 0u ? -0.4f : 0.6f) * p.width;
    float gl, gr;
    PanGains(side, &gl, &gr);
    gl *= panL_ * 1.4142f * p.level[k];
    gr *= panR_ * 1.4142f * p.level[k];
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      depth += dd;
      pc += stepC;
      pm += stepM;
      if (pc >= 1.0f) pc -= 1.0f;
      if (pm >= 1.0f) pm -= 1.0f;
      const float s = Sine(pc + depth * Sine(pm));
      l[i] += s * gl;
      r[i] += s * gr;
    }
    phase_[2u * k] = pc;
    phase_[2u * k + 1u] = pm;
  }
}

// ---------------------------------------------------------------------------
// Pluck
// ---------------------------------------------------------------------------
void Voice::StartPluck() noexcept {
  const Patch& p = *patch_;
  const float hz = Clamp(hz_, kLowestHz, 0.2f * fs_);
  const auto n = static_cast<std::uint32_t>(fs_ / hz);
  for (std::uint32_t i = 0; i <= lineMask_; ++i) line_[i] = 0.0f;
  // One period of noise, darker when played softly, with the nulls of the plucking point.
  const float cutoff =
      Clamp(hz * std::exp2(p.excitationOctaves + 1.6f * p.velocityBright * (velocity_ - 0.8f) + bright_), 80.0f, 0.4f * fs_);
  const float a = 1.0f - std::exp(-2.0f * kPi * cutoff / fs_);
  float s1 = 0.0f, s2 = 0.0f;
  for (std::uint32_t i = 0; i < n; ++i) {
    s1 += a * (Random() - s1);
    s2 += a * (s1 - s2);
    line_[i] = s2;
  }
  const auto comb = static_cast<std::uint32_t>(p.pickPosition * static_cast<float>(n));
  if (comb > 0u && comb < n) {
    // Exact circular pluck-position comb y[i] = x[i] - x[(i - comb) mod n] in O(1) memory.
    const std::uint32_t cycles = Gcd(n, comb);
    for (std::uint32_t start = 0; start < cycles; ++start) {
      const float saved = line_[start];
      std::uint32_t cur = start;
      for (;;) {
        const std::uint32_t prev = cur >= comb ? cur - comb : cur + n - comb;
        if (prev == start) {
          line_[cur] = 0.7f * (line_[cur] - saved);
          break;
        }
        line_[cur] = 0.7f * (line_[cur] - line_[prev]);
        cur = prev;
      }
    }
  }
  float sum = 0.0f;
  for (std::uint32_t i = 0; i < n; ++i) sum += line_[i];
  const float mean = sum / static_cast<float>(n);
  float energy = 0.0f;
  for (std::uint32_t i = 0; i < n; ++i) {
    line_[i] -= mean;
    energy += line_[i] * line_[i];
  }
  const float scale = 0.48f / std::sqrt(energy / static_cast<float>(n) + 1.0e-9f);
  for (std::uint32_t i = 0; i < n; ++i) line_[i] = Clamp(line_[i] * scale, -1.6f, 1.6f);
  write_ = n;
  const float high = Clamp(261.6f / hz, 0.0f, 1.0f);
  loopB_ = Clamp(p.damping * (0.35f + 0.65f * high), 0.0f, 0.85f);
  const float w = 2.0f * kPi * hz / fs_;
  loopDelay_ = std::atan2(loopB_ * std::sin(w), 1.0f - loopB_ * std::cos(w)) / w;
  const float magnitude = (1.0f - loopB_) / std::sqrt(1.0f + loopB_ * loopB_ - 2.0f * loopB_ * std::cos(w));
  const float ring = p.ringSeconds * ring_ * std::exp2(-(static_cast<float>(key_) - 60.0f) / 18.0f);
  loopGain_ = Clamp(std::pow(10.0f, -3.0f / (ring * hz)) / magnitude, 0.0f, 0.99995f);
  pluckReleaseB_ = Clamp(loopB_ + p.releaseDamping * (0.82f - loopB_), loopB_, 0.82f);
  pluckReleaseGain_ = loopGain_;
  period_ = fs_ / hz;
}

void Voice::Pluck(float hz, const PartControls&, float* l, float* r) noexcept {
  const float clampedHz = Clamp(hz, kLowestHz, 0.2f * fs_);
  const float target = fs_ / clampedHz;
  if (released_ && patch_->releaseDamping > 0.0f && loopB_ < pluckReleaseB_ - 1.0e-4f) {
    // Finger/hand damping on release absorbs high frequencies inside the waveguide first
    // while keeping the fundamental pitch locked.
    loopB_ += (pluckReleaseB_ - loopB_) * 0.08f;
    const float w = 2.0f * kPi * clampedHz / fs_;
    loopDelay_ = std::atan2(loopB_ * std::sin(w), 1.0f - loopB_ * std::cos(w)) / w;
    const float magnitude = (1.0f - loopB_) / std::sqrt(1.0f + loopB_ * loopB_ - 2.0f * loopB_ * std::cos(w));
    const float ring = patch_->ringSeconds * ring_ * std::exp2(-(static_cast<float>(key_) - 60.0f) / 18.0f);
    loopGain_ = Clamp(std::pow(10.0f, -3.0f / (ring * clampedHz)) / magnitude, 0.0f, 0.99995f);
  }
  const float dp = (target - period_) * kInvChunk;
  float state = loopState_, period = period_;
  std::uint32_t w = write_;
  const float b = loopB_, oneMinusB = 1.0f - b, g = loopGain_;
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    period += dp;
    const float d = Clamp(period - loopDelay_, 2.0f, static_cast<float>(lineMask_ - 3u));
    const auto whole = static_cast<std::uint32_t>(d);
    const float f = d - static_cast<float>(whole);
    // Third-order Lagrange between the samples whole - 1 .. whole + 2 back.
    const float y0 = line_[(w - whole + 1u) & lineMask_], y1 = line_[(w - whole) & lineMask_];
    const float y2 = line_[(w - whole - 1u) & lineMask_], y3 = line_[(w - whole - 2u) & lineMask_];
    const float c0 = -f * (f - 1.0f) * (f - 2.0f) * (1.0f / 6.0f);
    const float c1 = (f + 1.0f) * (f - 1.0f) * (f - 2.0f) * 0.5f;
    const float c2 = -(f + 1.0f) * f * (f - 2.0f) * 0.5f;
    const float c3 = (f + 1.0f) * f * (f - 1.0f) * (1.0f / 6.0f);
    const float x = y0 * c0 + y1 * c1 + y2 * c2 + y3 * c3;
    state = oneMinusB * x + b * state + 1.0e-20f;
    line_[w & lineMask_] = state * g;
    ++w;
    l[i] = x * panL_;
    r[i] = x * panR_;
  }
  loopState_ = state;
  write_ = w;
  period_ = target;
}

// ---------------------------------------------------------------------------
// Modal
// ---------------------------------------------------------------------------
void Voice::StartModal() noexcept {
  const Patch& p = *patch_;
  const bool steady = p.ring <= 0.0f;
  const float ring = p.ring * std::exp2(-(static_cast<float>(key_) - 60.0f) / 20.0f);
  const float stiff = p.stiffness * std::exp2((static_cast<float>(key_) - 60.0f) / 9.0f);
  const float hammerHz = 700.0f + 6500.0f * velocity_ * velocity_ + 1.5f * hz_;
  const std::uint32_t copies = p.pairCents > 0.0f ? 2u : 1u;
  float energy = 0.0f;
  std::uint32_t n = 0;
  for (std::uint32_t k = 0; k < p.partials; ++k) {
    const float number = static_cast<float>(k + 1u);
    const float ratio = p.ratios != nullptr ? p.ratios[k] : number * std::sqrt(1.0f + stiff * number * number);
    float level = p.levels != nullptr ? p.levels[k] : std::pow(number, -p.tilt);
    if (p.strike > 0.0f) level *= std::fabs(std::sin(kPi * number * p.strike)) * 1.6f + 0.05f;
    const float f = hz_ * ratio;
    if (f > 0.42f * fs_ || f > 15000.0f || level == 0.0f) continue;
    if (!steady) {
      const float q = f / hammerHz;
      level /= 1.0f + q * q;
    }
    for (std::uint32_t copy = 0; copy < copies && n < kMaxPartials; ++copy) {
      const float cents = copies == 2u ? (copy == 0u ? -0.5f : 0.5f) * p.pairCents * (1.0f + 0.4f * Random()) : 0.0f;
      // A pair of strings: one gives its energy away fast, the other sings on.
      const float seconds = ring / std::pow(ratio > 1.0f ? ratio : 1.0f, p.ringTilt) *
                            (copies == 1u ? 1.0f : copy == 0u ? 0.65f : 1.6f);
      pw_[n] = 2.0f * kPi * f * std::exp2(cents / 1200.0f) / fs_;
      pd_[n] = steady ? 1.0f : std::exp(-6.9078f / (seconds * fs_));
      pc_[n] = std::cos(pw_[n]) * pd_[n];
      ps_[n] = std::sin(pw_[n]) * pd_[n];
      const float start = steady ? kPi * Random() : 0.0f;
      px_[n] = std::cos(start);
      py_[n] = std::sin(start);
      const float share = copies == 2u ? (copy == 0u ? 0.72f : 0.38f) : 1.0f;
      const float side = ((k + copy) % 2u == 0u ? -0.5f : 0.5f) * p.width * (k == 0u && copies == 1u ? 0.3f : 1.0f);
      float l, r;
      PanGains(side, &l, &r);
      pl_[n] = level * share * l * panL_ * 1.4142f;
      pr_[n] = level * share * r * panR_ * 1.4142f;
      energy += level * share * level * share;
      ++n;
    }
  }
  partials_ = n;
  const float scale = energy > 0.0f ? 0.7f / std::sqrt(energy) : 0.0f;
  for (std::uint32_t k = 0; k < n; ++k) {
    pl_[k] *= scale;
    pr_[k] *= scale;
  }
  knock_ = p.knock * (0.4f + 0.9f * velocity_);
  knockDecay_ = std::exp(-1.0f / (p.knockDecay * fs_));
  knockCoef_ = 1.0f - std::exp(-2.0f * kPi * Clamp(hammerHz * 0.6f, 200.0f, 0.4f * fs_) / fs_);
}

// Partials of a real string or bar: each dies away in two stages, fast and slow, a hair apart
// in pitch, so that the end of a note beats and lives. No two strokes are the same.
void Voice::StartStruck() noexcept {
  const StruckModel& m = *StruckFor(*patch_, key_);
  const float key = static_cast<float>(key_);
  const float octaves = (key - 60.0f) / 12.0f;
  const float stiff = m.stiffness > 0.0f ? m.stiffness * std::exp(m.stiffnessPerOctave * octaves) : 0.0f;
  const float row = Clamp((key - m.firstKey) / m.keyStep, 0.0f, static_cast<float>(m.nodes - 1u));
  const auto below = static_cast<std::uint32_t>(row);
  const std::uint32_t above = below + 1u < m.nodes ? below + 1u : below;
  const float between = row - static_cast<float>(below);
  std::uint32_t own = key_ * 7919u + 77u;  // what this key always does
  std::uint32_t n = 0;
  float energy = 0.0f;
  for (std::uint32_t k = 0; k < m.partials; ++k) {
    const float number = static_cast<float>(k + 1u);
    const float ratio = m.ratios[k] * std::sqrt((1.0f + stiff * number * number) / (1.0f + stiff));
    const float f = hz_ * ratio;
    own = own * 1664525u + 1013904223u;
    const float habit = static_cast<float>(own >> 16) / 32768.0f - 1.0f;
    float db = m.db[below][k] + (m.db[above][k] - m.db[below][k]) * between + (k > 0u ? 2.5f * habit : 0.0f) + 1.2f * Random();
    db -= (1.0f - velocity_) * 6.0f * std::log2(ratio > 1.0f ? ratio : 1.0f) * patch_->velocityBright;  // soft strokes are dull
    if (f > 0.42f * fs_ || f > 16000.0f || db < -58.0f) continue;
    const float level = std::exp(db * 0.115129255f);
    const float log = std::log(number);
    const float early = Clamp(std::exp(m.early[0] + m.early[1] * octaves + m.early[2] * log), 0.05f, 25.0f);
    const float late = Clamp(1.35f * std::exp(m.late[0] + m.late[1] * octaves + m.late[2] * log), 1.3f * early, 32.0f);
    for (std::uint32_t copy = 0; copy < 2u && n < kMaxPartials; ++copy) {
      const float seconds = (copy == 0u ? early : late) * (1.0f + 0.12f * Random());
      const float cents = copy == 0u ? 0.0f : patch_->pairCents * (0.6f + 0.5f * Random());
      const float share = copy == 0u ? 0.75f : 0.33f;
      pw_[n] = 2.0f * kPi * f * std::exp2(cents / 1200.0f) / fs_;
      pd_[n] = std::exp(-6.9078f / (seconds * fs_));
      pc_[n] = std::cos(pw_[n]) * pd_[n];
      ps_[n] = std::sin(pw_[n]) * pd_[n];
      px_[n] = 1.0f;
      py_[n] = 0.0f;
      float l, r;
      PanGains(((k + copy) % 2u == 0u ? -0.45f : 0.45f) * patch_->width, &l, &r);
      pl_[n] = level * share * l * panL_ * 1.4142f;
      pr_[n] = level * share * r * panR_ * 1.4142f;
      energy += level * share * level * share;
      ++n;
    }
  }
  partials_ = n;
  const float scale = energy > 0.0f ? 0.7f / std::sqrt(energy) : 0.0f;
  for (std::uint32_t k = 0; k < n; ++k) {
    pl_[k] *= scale;
    pr_[k] *= scale;
  }
  knock_ = patch_->knock * (0.3f + 1.0f * velocity_) * (1.0f + 0.2f * Random());
  knockDecay_ = std::exp(-1.0f / (patch_->knockDecay * fs_));
  knockCoef_ = 1.0f - std::exp(-2.0f * kPi * Clamp(900.0f + 2500.0f * velocity_, 200.0f, 0.4f * fs_) / fs_);
}

// The waveform as the caller wants it: the partials reshaped at the same loudness.
void Voice::Voicing(const snd_score_tone& t) noexcept {
  float before = 0.0f, after = 0.0f;
  std::uint32_t n = partials_;
  const float base = n > 0u ? pw_[0] : 1.0f;
  const std::uint32_t set = patch_->engine == Engine::Struck ? 2u : 1u;  // copies of one partial lie side by side
  for (std::uint32_t k = 0; k < n; ++k) {
    before += pl_[k] * pl_[k] + pr_[k] * pr_[k];
    const std::uint32_t number = k / set;
    const float up = std::log2(pw_[k] / base);
    const float db = t.partial_db[number < 8u ? number : 7u] + t.brightness_db * (up > 0.0f ? up : 0.0f) + (t.wander != 1.0f ? 0.8f * (t.wander - 1.0f) * Random() : 0.0f);
    const float g = std::exp(db * 0.115129255f);
    pl_[k] *= g;
    pr_[k] *= g;
    if (pd_[k] < 1.0f) pd_[k] = std::pow(pd_[k], 1.0f / t.ring);
  }
  if (t.beat_cents > 0.0f) {
    const float up = std::exp2(t.beat_cents / 1200.0f);
    for (std::uint32_t k = 0; k < n && partials_ < kMaxPartials; ++k) {
      const std::uint32_t i = partials_++;
      pw_[i] = pw_[k] * up;
      pd_[i] = pd_[k];
      px_[i] = px_[k];
      py_[i] = py_[k];
      pl_[i] = 0.6f * pl_[k];
      pr_[i] = 0.6f * pr_[k];
    }
    n = partials_;
  }
  for (std::uint32_t k = 0; k < n; ++k) {
    after += pl_[k] * pl_[k] + pr_[k] * pr_[k];
    pc_[k] = std::cos(pw_[k]) * pd_[k];
    ps_[k] = std::sin(pw_[k]) * pd_[k];
  }
  const float scale = after > 0.0f ? std::sqrt(before / after) : 0.0f;
  for (std::uint32_t k = 0; k < n; ++k) {
    pl_[k] *= scale;
    pr_[k] *= scale;
  }
  knock_ *= t.strike;
}

void Voice::Modal(float bend, float* l, float* r) noexcept {
  bool refresh = bend != bendBefore_;
  if (released_ && !damped_ && patch_->keyDamped) {
    damped_ = true;
    if (key_ < 90u && partials_ > 0u) {
      // Piano felt damper absorbs upper harmonics faster than the warm fundamental on key-off.
      // Bass keys carry their main energy in partials 2-6, so wedge dampers attenuate them gently.
      const float dampWeight = key_ <= 84u ? 1.0f : static_cast<float>(90u - key_) / 6.0f;
      const float baseW = 2.0f * kPi * hz_ / fs_;
      const float keyScale = releaseTime_ / 0.31f;
      const float dampBase = 0.42f * keyScale * keyScale;
      const float minRatio = key_ < 48u ? 3.5f : 1.5f;
      for (std::uint32_t k = 0; k < partials_; ++k) {
        const float ratio = pw_[k] / (baseW > 1.0e-6f ? baseW : 1.0f);
        if (ratio <= minRatio) continue;
        const float extraSec = Clamp(dampBase / std::pow(ratio / minRatio, 0.65f), 0.04f, 1.2f) * ring_ / dampWeight;
        pd_[k] *= std::exp(-6.9078f / (extraSec * fs_));
      }
      refresh = true;
    }
  }
  if (refresh) {
    for (std::uint32_t k = 0; k < partials_; ++k) {
      pc_[k] = std::cos(pw_[k] * bend) * pd_[k];
      ps_[k] = std::sin(pw_[k] * bend) * pd_[k];
    }
    bendBefore_ = bend;
  }
  const std::uint32_t count = partials_;
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    float sl = 0.0f, sr = 0.0f;
    for (std::uint32_t k = 0; k < count; ++k) {
      const float x = px_[k] * pc_[k] - py_[k] * ps_[k];
      const float y = px_[k] * ps_[k] + py_[k] * pc_[k];
      px_[k] = x;
      py_[k] = y;
      sl += y * pl_[k];
      sr += y * pr_[k];
    }
    l[i] = sl;
    r[i] = sr;
  }
  const bool steady = patch_->ring <= 0.0f;
  if (steady) {  // rounding must not make a held organ note grow or fade
    for (std::uint32_t k = 0; k < partials_; ++k) {
      const float m = 1.5f - 0.5f * (px_[k] * px_[k] + py_[k] * py_[k]);
      px_[k] *= m;
      py_[k] *= m;
    }
  } else {
    // Swap-pop partials that have decayed below -114 dB so the contiguous SIMD inner loop
    // shrinks quickly during long Harp, Piano, and Music Box tails.
    for (std::uint32_t k = 0; k < partials_;) {
      if ((std::fabs(px_[k]) + std::fabs(py_[k])) * (std::fabs(pl_[k]) + std::fabs(pr_[k])) < 2.0e-6f) {
        const std::uint32_t last = --partials_;
        if (k != last) {
          px_[k] = px_[last];
          py_[k] = py_[last];
          pc_[k] = pc_[last];
          ps_[k] = ps_[last];
          pl_[k] = pl_[last];
          pr_[k] = pr_[last];
          pw_[k] = pw_[last];
          pd_[k] = pd_[last];
        }
      } else {
        ++k;
      }
    }
  }
  if (knock_ > 1.0e-5f) {
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      knockState_ += knockCoef_ * (Random() * knock_ - knockState_);
      knock_ *= knockDecay_;
      l[i] += knockState_ * panL_;
      r[i] += knockState_ * panR_;
    }
  }
}

// ---------------------------------------------------------------------------
// Drum
// ---------------------------------------------------------------------------
void Voice::StartDrum() noexcept {
  drum_ = &DrumFor(key_);
  kind_ = Kind::Drum;
  released_ = true;  // a hit rings out by itself
  amplitude_ = drum_->gain * std::pow(velocity_, 1.5f) * 2.4f * (1.0f + 0.06f * Random());
  PanGains(drum_->pan * 0.8f, &panL_, &panR_);
  for (std::uint32_t k = 1; k < 7u; ++k) phase_[k] = 0.5f + 0.5f * Random();
}

void Voice::DrumByModel(float* out) noexcept {
  const DrumModel& m = *drum_->model;
  if (age_ == 0.0f) {
    const float tune = drum_->pitch * std::exp2(0.02f * Random());
    const float density = (1.0f / 3.0f) / (0.5f * fs_);
    for (std::uint32_t k = 0; k < kDrumBands; ++k) {
      const float hz = Clamp(60.0f * std::pow(266.667f, (static_cast<float>(k) + 0.5f) / 10.0f) * tune, 20.0f, 0.4f * fs_);
      float db = m.bandDb[k] + 1.6f * Random() - (1.0f - velocity_) * 1.2f * static_cast<float>(k);
      if (hz < drum_->lowCutHz) db -= 18.0f * std::log2(drum_->lowCutHz / hz) + 6.0f;
      bandG_[k] = std::tan(kPi * hz / fs_);
      bandLevel_[k] = db < -60.0f ? 0.0f : std::exp(db * 0.115129255f) / std::sqrt(density * hz * 0.9f);
      bandFade_[k] = std::exp(-6.9078f / (m.bandSeconds[k] * drum_->ring * (1.0f + 0.08f * Random()) * fs_));
    }
    partials_ = 0;
    for (const DrumPeak& p : m.peaks) {
      if (p.hz <= 30.0f || p.hz * tune > 0.42f * fs_ || p.hz * tune < drum_->lowCutHz) continue;
      const std::uint32_t n = partials_++;
      pw_[n] = 2.0f * kPi * p.hz * tune / fs_;
      pd_[n] = std::exp(-6.9078f / (p.seconds * drum_->ring * fs_));
      pc_[n] = std::cos(pw_[n]) * pd_[n];
      ps_[n] = std::sin(pw_[n]) * pd_[n];
      px_[n] = std::exp((p.db + 1.5f * Random()) * 0.115129255f);
      py_[n] = 0.0f;
    }
  }
  // One noise through ten bands side by side.
  constexpr float kDamp = 0.57f;
  float g[kDrumBands], a1[kDrumBands], level[kDrumBands], fade[kDrumBands], s1[kDrumBands], s2[kDrumBands];
  for (std::uint32_t k = 0; k < kDrumBands; ++k) {
    g[k] = bandG_[k];
    a1[k] = 1.0f / (1.0f + g[k] * (g[k] + kDamp));
    level[k] = bandLevel_[k];
    fade[k] = bandFade_[k];
    s1[k] = band_[k][0];
    s2[k] = band_[k][1];
  }
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    const float noise = Random();
    float v[kDrumBands];
    for (std::uint32_t k = 0; k < kDrumBands; ++k) {
      const float v1 = a1[k] * (s1[k] + g[k] * (noise - s2[k]));
      const float v2 = s2[k] + g[k] * v1;
      s1[k] = 2.0f * v1 - s1[k];
      s2[k] = 2.0f * v2 - s2[k];
      v[k] = level[k] * kDamp * v1;
      level[k] *= fade[k];
    }
    float sum = 0.0f;
    for (const float x : v) sum += x;
    out[i] += sum;
  }
  for (std::uint32_t k = 0; k < kDrumBands; ++k) {
    bandLevel_[k] = level[k] < 1.0e-9f ? 0.0f : level[k];
    band_[k][0] = s1[k];
    band_[k][1] = s2[k];
  }
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    for (std::uint32_t k = 0; k < partials_; ++k) {
      const float x = px_[k] * pc_[k] - py_[k] * ps_[k];
      py_[k] = px_[k] * ps_[k] + py_[k] * pc_[k];
      px_[k] = x;
      out[i] += py_[k];
    }
  }
  for (std::uint32_t k = 0; k < partials_; ++k) {
    if (std::fabs(px_[k]) + std::fabs(py_[k]) < 1.0e-9f) px_[k] = py_[k] = 0.0f;
  }
}

void Voice::Drum(float* l, float* r) noexcept {
  const DrumTone& d = *drum_;
  static constexpr float kCluster[6] = {1.0f, 1.342f, 1.231f, 1.654f, 1.952f, 2.137f};
  const float chunkSeconds = static_cast<float>(kChunk) / fs_;
  const auto decayStep = [&](float seconds) noexcept { return std::exp(-6.9078f / (seconds * fs_)); };
  float out[kChunk] = {};
  if (d.model != nullptr) DrumByModel(out);
  if (d.toneLevel > 0.0f) {
    float e = d.toneLevel * std::exp(-6.9078f * age_ / d.toneDecay);
    const float fade = decayStep(d.toneDecay);
    const float from = d.toneEndHz + (d.toneHz - d.toneEndHz) * std::exp(-age_ / d.sweep);
    const float to = d.toneEndHz + (d.toneHz - d.toneEndHz) * std::exp(-(age_ + chunkSeconds) / d.sweep);
    float f = from / fs_;
    const float df = (to - from) / fs_ * kInvChunk;
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      f += df;
      phase_[0] += f;
      if (phase_[0] >= 1.0f) phase_[0] -= 1.0f;
      subPhase_ += d.secondHz / fs_;
      if (subPhase_ >= 1.0f) subPhase_ -= 1.0f;
      out[i] += e * (Sine(phase_[0]) + d.secondLevel * Sine(subPhase_));
      e *= fade;
    }
  }
  if (d.noiseLevel > 0.0f) {
    float e = d.noiseLevel * std::exp(-6.9078f * age_ / d.noiseDecay);
    const float fade = decayStep(d.noiseDecay);
    const float g = std::tan(kPi * Clamp(d.noiseHz, 20.0f, 0.42f * fs_) / fs_);
    const float k = d.noiseQ > 0.0f ? 1.0f / d.noiseQ : 1.2f;
    const float a1 = 1.0f / (1.0f + g * (g + k));
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      const float x = Random();
      const float v3 = x - filter_[1];
      const float v1 = a1 * filter_[0] + g * a1 * v3;
      const float v2 = filter_[1] + g * v1;
      filter_[0] = 2.0f * v1 - filter_[0];
      filter_[1] = 2.0f * v2 - filter_[1];
      out[i] += e * (d.noiseQ > 0.0f ? k * v1 : x - k * v1 - v2);
      e *= fade;
    }
  }
  if (d.metalLevel > 0.0f) {
    float e = d.metalLevel * std::exp(-6.9078f * age_ / d.metalDecay) * 0.3f;
    const float fade = decayStep(d.metalDecay);
    const float g = std::tan(kPi * Clamp(7000.0f, 20.0f, 0.42f * fs_) / fs_);
    const float a1 = 1.0f / (1.0f + g * (g + 1.0f));
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      float s = 0.0f;
      for (std::uint32_t k = 1; k < 7u; ++k) {
        phase_[k] += d.metalHz * kCluster[k - 1u] / fs_;
        if (phase_[k] >= 1.0f) phase_[k] -= 1.0f;
        s += phase_[k] < 0.5f ? 1.0f : -1.0f;
      }
      const float v3 = s - filter_[3];
      const float v1 = a1 * filter_[2] + g * a1 * v3;
      const float v2 = filter_[3] + g * v1;
      filter_[2] = 2.0f * v1 - filter_[2];
      filter_[3] = 2.0f * v2 - filter_[3];
      out[i] += e * (s - v1 - v2);
      e *= fade;
    }
  }
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    const float s = SoftClip(out[i]) * amplitude_;
    l[i] = s * panL_;
    r[i] = s * panR_;
  }
}

}  // namespace snd::music::score
