// Domain: score music. The room: where every part stands, what the walls send back.
//
// Direct sound and the first reflection of each of the six surfaces are computed from the
// geometry (image sources) and picked up by a spaced pair of cardioid microphones at the
// listener; what follows is a feedback delay network whose decay per frequency band is the
// room's RT60 and whose level is the physical ratio of reverberant to direct sound.
#ifndef SND_MUSIC_SCORE_ROOM_HPP
#define SND_MUSIC_SCORE_ROOM_HPP

#include <cstddef>
#include <cstdint>

#include "score_voice.hpp"
#include "snd/music/score.h"

namespace snd::music::score {

// Reflections of one part.
class EarlyReflections {
 public:
  static constexpr std::uint32_t kTaps = 6;
  static std::uint32_t LineFrames(float sampleRate) noexcept;  // a power of two

  void Bind(float* line, std::uint32_t frames) noexcept;
  // pan -1 .. 1, distance in metres; keeps the line's contents.
  void Place(const snd_score_acoustics& room, float pan, float distance, float sampleRate) noexcept;
  void Clear() noexcept;
  // Feeds kChunk mono frames, adds the reflections times `gain` ramped to `gainTo`.
  void Render(const float* in, float gain, float gainTo, float* left, float* right) noexcept;

 private:
  struct Tap {
    std::uint32_t delayL = 1, delayR = 1;
    float gainL = 0.0f, gainR = 0.0f;
  };
  Tap taps_[kTaps];
  float* line_ = nullptr;
  std::uint32_t mask_ = 0, write_ = 0;
  float low_ = 0.0f, coef_ = 0.5f;  // walls take the highs
};

class LateReverb {
 public:
  static constexpr std::uint32_t kLines = 8;
  static std::uint32_t LineFrames(float sampleRate) noexcept;
  static std::uint32_t TotalFrames(float sampleRate) noexcept;  // of all lines and diffusers

  void Bind(float* memory, float sampleRate) noexcept;
  void Configure(const snd_score_acoustics& room) noexcept;
  void Clear() noexcept;
  void Render(const float* inL, const float* inR, float gain, float gainTo, float* left, float* right) noexcept;

 private:
  static constexpr std::uint32_t kDiffusers = 4;  // 2 per side
  float fs_ = 48000.0f;
  float* line_[kLines] = {};
  std::uint32_t mask_ = 0, write_ = 0;
  float delay_[kLines] = {};
  float gainMid_[kLines] = {}, addLow_[kLines] = {}, addHigh_[kLines] = {};
  float low_[kLines] = {}, high_[kLines] = {};
  float coefLow_ = 0.03f, coefHigh_ = 0.4f;
  float inGain_ = 0.2f;
  float phase_ = 0.0f;
  float* diffuser_[kDiffusers] = {};
  std::uint32_t diffuserMask_ = 0, diffuserDelay_[kDiffusers] = {};
};

// Amplitude of the reverberant sound against a direct sound of 1 at `distance`.
float ReverberantRatio(const snd_score_acoustics& room, float distance) noexcept;

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_ROOM_HPP
