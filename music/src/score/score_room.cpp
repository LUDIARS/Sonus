// Domain: score music. Room acoustics (score_room.hpp).
#include "score_room.hpp"

#include <cmath>

namespace snd::music::score {

namespace {

constexpr float kSpeedOfSound = 343.0f;
constexpr float kPi = 3.14159265f;
constexpr float kMicrophoneSpacing = 0.34f;  // metres between the pair
constexpr float kMicrophoneAngle = 0.96f;    // 55 degrees outwards each
constexpr float kLongestReflection = 0.12f;  // seconds after the direct sound
constexpr float kLongestLine = 0.16f;

float Clamp(float v, float lo, float hi) noexcept { return v < lo ? lo : v > hi ? hi : v; }

std::uint32_t PowerOfTwo(float frames) noexcept {
  std::uint32_t n = 256;
  while (static_cast<float>(n) < frames) n <<= 1;
  return n;
}

struct Vec {
  float x, y, z;
};

// Volume, surface and the mean absorption of the surfaces that gives the RT60 (Sabine).
struct Room {
  float volume, surface, absorption;
};
Room Measure(const snd_score_acoustics& a) noexcept {
  Room r{};
  r.volume = a.width_m * a.depth_m * a.height_m;
  r.surface = 2.0f * (a.width_m * a.depth_m + a.width_m * a.height_m + a.depth_m * a.height_m);
  r.absorption = Clamp(0.161f * r.volume / (r.surface * a.rt60_mid_s), 0.01f, 0.95f);
  return r;
}

}  // namespace

float ReverberantRatio(const snd_score_acoustics& a, float distance) noexcept {
  const float critical = 0.057f * std::sqrt(a.width_m * a.depth_m * a.height_m / a.rt60_mid_s);
  return Clamp(distance / critical, 0.0f, 3.0f);
}

// ---------------------------------------------------------------------------
// First reflections
// ---------------------------------------------------------------------------
std::uint32_t EarlyReflections::LineFrames(float fs) noexcept {
  return PowerOfTwo((kLongestReflection + 0.004f) * fs + static_cast<float>(2u * kChunk));
}

void EarlyReflections::Bind(float* line, std::uint32_t frames) noexcept {
  line_ = line;
  mask_ = frames - 1u;
  Clear();
}

void EarlyReflections::Clear() noexcept {
  for (std::uint32_t i = 0; i <= mask_; ++i) line_[i] = 0.0f;
  low_ = 0.0f;
}

void EarlyReflections::Place(const snd_score_acoustics& a, float pan, float distance, float fs) noexcept {
  const Room room = Measure(a);
  const float reflect = std::sqrt(1.0f - room.absorption);
  // The listener faces +y from a third of the depth, ears at 1.4 m.
  const Vec ear = {0.5f * a.width_m, a.depth_m / 3.0f, Clamp(1.4f, 0.2f, a.height_m - 0.2f)};
  const float angle = Clamp(pan, -1.0f, 1.0f) * kPi / 3.0f;
  const Vec s = {Clamp(ear.x + distance * std::sin(angle), 0.3f, a.width_m - 0.3f),
                 Clamp(ear.y + distance * std::cos(angle), 0.3f, a.depth_m - 0.3f), Clamp(1.2f, 0.2f, a.height_m - 0.2f)};
  const auto length = [&](const Vec& p, float side) noexcept {
    const float dx = p.x - (ear.x + side), dy = p.y - ear.y, dz = p.z - ear.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
  };
  const float direct = Clamp(length(s, 0.0f), 0.3f, 1000.0f);
  const Vec images[kTaps] = {{-s.x, s.y, s.z}, {2.0f * a.width_m - s.x, s.y, s.z}, {s.x, -s.y, s.z},
                             {s.x, 2.0f * a.depth_m - s.y, s.z}, {s.x, s.y, -s.z}, {s.x, s.y, 2.0f * a.height_m - s.z}};
  for (std::uint32_t k = 0; k < kTaps; ++k) {
    const Vec& p = images[k];
    Tap t;
    const float late = (length(p, 0.0f) - direct) / kSpeedOfSound;
    if (late < kLongestReflection) {
      const float level = reflect * direct / length(p, 0.0f);
      const float azimuth = std::atan2(p.x - ear.x, p.y - ear.y);
      const auto delay = [&](float side) noexcept {
        const float d = (length(p, side) - direct) / kSpeedOfSound * fs;
        return static_cast<std::uint32_t>(Clamp(d, 1.0f, static_cast<float>(mask_ - kChunk)));
      };
      t.delayL = delay(-0.5f * kMicrophoneSpacing);
      t.delayR = delay(0.5f * kMicrophoneSpacing);
      t.gainL = level * (0.5f + 0.5f * std::cos(azimuth + kMicrophoneAngle));
      t.gainR = level * (0.5f + 0.5f * std::cos(azimuth - kMicrophoneAngle));
    }
    taps_[k] = t;
  }
  // The highs die sooner than the middle by the ratio of the decay times.
  const float corner = 2500.0f + 9000.0f * Clamp(a.rt60_high_s / a.rt60_mid_s, 0.1f, 1.0f);
  coef_ = 1.0f - std::exp(-2.0f * kPi * Clamp(corner, 500.0f, 0.4f * fs) / fs);
}

void EarlyReflections::Render(const float* in, float gain, float gainTo, float* left, float* right) noexcept {
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    low_ += coef_ * (in[i] - low_);
    line_[(write_ + i) & mask_] = low_ + 1.0e-20f;
  }
  const float step = (gainTo - gain) / static_cast<float>(kChunk);
  for (const Tap& t : taps_) {
    if (t.gainL + t.gainR <= 0.0f) continue;
    float g = gain;
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      g += step;
      left[i] += g * t.gainL * line_[(write_ + i - t.delayL) & mask_];
      right[i] += g * t.gainR * line_[(write_ + i - t.delayR) & mask_];
    }
  }
  write_ += kChunk;
}

// ---------------------------------------------------------------------------
// Late reverberation
// ---------------------------------------------------------------------------
std::uint32_t LateReverb::LineFrames(float fs) noexcept { return PowerOfTwo(kLongestLine * fs + 16.0f); }
std::uint32_t LateReverb::TotalFrames(float fs) noexcept {
  return kLines * LineFrames(fs) + kDiffusers * PowerOfTwo(0.012f * fs);
}

void LateReverb::Bind(float* memory, float fs) noexcept {
  fs_ = fs;
  const std::uint32_t frames = LineFrames(fs);
  mask_ = frames - 1u;
  for (std::uint32_t k = 0; k < kLines; ++k) line_[k] = memory + std::size_t{k} * frames;
  float* rest = memory + std::size_t{kLines} * frames;
  const std::uint32_t small = PowerOfTwo(0.012f * fs);
  diffuserMask_ = small - 1u;
  static constexpr float kSeconds[kDiffusers] = {0.0047f, 0.0083f, 0.0051f, 0.0077f};
  for (std::uint32_t k = 0; k < kDiffusers; ++k) {
    diffuser_[k] = rest + std::size_t{k} * small;
    diffuserDelay_[k] = static_cast<std::uint32_t>(kSeconds[k] * fs);
  }
  coefLow_ = 1.0f - std::exp(-2.0f * kPi * 250.0f / fs);
  coefHigh_ = 1.0f - std::exp(-2.0f * kPi * 4000.0f / fs);
  Clear();
}

void LateReverb::Clear() noexcept {
  for (std::uint32_t k = 0; k < kLines; ++k) {
    for (std::uint32_t i = 0; i <= mask_; ++i) line_[k][i] = 0.0f;
    low_[k] = high_[k] = 0.0f;
  }
  for (float* d : diffuser_) {
    for (std::uint32_t i = 0; i <= diffuserMask_; ++i) d[i] = 0.0f;
  }
}

void LateReverb::Configure(const snd_score_acoustics& a) noexcept {
  const Room room = Measure(a);
  // Delays around the mean free path 4 V / S, spread so that no two echo together.
  const float path = 4.0f * room.volume / room.surface / kSpeedOfSound;
  static constexpr float kSpread[kLines] = {0.613f, 0.731f, 0.857f, 0.971f, 1.103f, 1.259f, 1.427f, 1.607f};
  float mean = 0.0f;
  for (std::uint32_t k = 0; k < kLines; ++k) {
    const float seconds = Clamp(path * kSpread[k], 0.006f * kSpread[k], kLongestLine - 0.002f);
    delay_[k] = seconds * fs_;
    const auto gain = [&](float rt60) noexcept { return std::pow(10.0f, -3.0f * seconds / rt60); };
    gainMid_[k] = gain(a.rt60_mid_s);
    addLow_[k] = gain(a.rt60_low_s) - gainMid_[k];
    addHigh_[k] = gain(a.rt60_high_s) - gainMid_[k];
    mean += gainMid_[k] * gainMid_[k] / static_cast<float>(kLines);
  }
  // Steady input of power 1 per side comes back with power 1 per side.
  inGain_ = std::sqrt((1.0f - mean) * 2.0f / static_cast<float>(kLines));
}

void LateReverb::Render(const float* inL, const float* inR, float gain, float gainTo, float* left, float* right) noexcept {
  const float step = (gainTo - gain) / static_cast<float>(kChunk);
  // The lines drift by up to 5 samples, each at its own phase: no metallic ring.
  phase_ += 0.31f * static_cast<float>(kChunk) / fs_;
  if (phase_ >= 1.0f) phase_ -= 1.0f;
  std::uint32_t whole[kLines];
  float fraction[kLines];
  for (std::uint32_t k = 0; k < kLines; ++k) {
    const float wobble = 5.0f * std::sin(2.0f * kPi * (phase_ + static_cast<float>(k) * 0.125f)) + 6.0f;
    const float d = delay_[k] + wobble;
    whole[k] = static_cast<std::uint32_t>(d);
    fraction[k] = d - static_cast<float>(whole[k]);
  }
  float g = gain;
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    const std::uint32_t w = write_ + i;
    float side[2] = {inL[i], inR[i]};
    for (std::uint32_t k = 0; k < kDiffusers; ++k) {
      float& x = side[k / 2u];
      const float delayed = diffuser_[k][(w - diffuserDelay_[k]) & diffuserMask_];
      const float v = x - 0.6f * delayed;
      diffuser_[k][w & diffuserMask_] = v + 1.0e-20f;
      x = delayed + 0.6f * v;
    }
    float out[kLines];
    float sum = 0.0f;
    for (std::uint32_t k = 0; k < kLines; ++k) {
      const float a = line_[k][(w - whole[k]) & mask_];
      const float b = line_[k][(w - whole[k] - 1u) & mask_];
      const float x = a + (b - a) * fraction[k];
      low_[k] += coefLow_ * (x - low_[k]);
      high_[k] += coefHigh_ * (x - high_[k]);
      out[k] = gainMid_[k] * x + addLow_[k] * low_[k] + addHigh_[k] * (x - high_[k]);
      sum += out[k];
    }
    sum *= 2.0f / static_cast<float>(kLines);
    float l = 0.0f, r = 0.0f;
    for (std::uint32_t k = 0; k < kLines; ++k) {
      const float sign = (k & 2u) != 0u ? -1.0f : 1.0f;
      line_[k][w & mask_] = out[k] - sum + sign * inGain_ * side[k & 1u] + 1.0e-20f;  // Householder
      if ((k & 1u) == 0u) l += sign * out[k];
      else r += sign * out[k];
    }
    g += step;
    left[i] += g * 0.7f * (l + 0.25f * r);
    right[i] += g * 0.7f * (r + 0.25f * l);
  }
  write_ += kChunk;
}

}  // namespace snd::music::score
