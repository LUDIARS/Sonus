// Domain: score music. Players: one bowed or blown note, by one player or by a section.
//
// Every player is a different person: a slightly different pitch, vibrato and place, and a
// tone that never repeats. The waveform of a period is not a recording and not a fixed cycle:
// its four groups of harmonics, its pitch and its vibrato are each carried on by a predictor
// (score_instruments.hpp Prediction) from what they just were, with the unforeseeable rest
// drawn anew. The body of the instrument stands still while the harmonics move across its
// resonances, which is what makes a vibrato shimmer.
#ifndef SND_MUSIC_SCORE_PLAYED_HPP
#define SND_MUSIC_SCORE_PLAYED_HPP

#include <cstdint>

#include "score_instruments.hpp"
#include "snd/music/score.h"

namespace snd::music::score {

struct PlayedStart {
  const PlayedModel* model = nullptr;
  std::uint32_t players = 1;
  float hz = 440.0f, key = 69.0f, velocity = 0.8f;
  float seconds = 1.0f;        // how long the note is held
  float panL = 0.7f, panR = 0.7f, width = 0.5f;
  float tremoloHz = 0.0f;      // > 0: repeated bow strokes
  bool legato = false;         // carried on from another note
  float glideCents = 0.0f;     // where it comes from
  std::uint8_t articulation = 0;  // 0 = Generic, 1 = Bowed, 2 = Blown
  const snd_score_tone* tone = nullptr;
  std::uint32_t seed = 1;
  float sampleRate = 48000.0f;
};

// What the hand adds: depth in cents, speed (0: the model's), and how much everything wanders.
struct Hand {
  float vibratoCents = 0.0f, vibratoHz = 0.0f, wander = 1.0f;
};

class Players {
 public:
  static constexpr std::uint32_t kMaxPlayers = 7;
  static constexpr std::uint32_t kWave = 512;
  static constexpr std::uint32_t kLineFrames = kWave * kHarmonicGroups;  // memory of Start

  void Start(const PlayedStart& s, float* waves) noexcept;
  // Frames per call: kChunk of score_voice.hpp. cents: bend;
  // bright: -1 .. 1; release: the player has let go. Writes l and r.
  void Render(float cents, const Hand& hand, float bright, float effort, bool released, std::uint32_t frames, float* l, float* r) noexcept;
  bool silent() const noexcept { return silent_; }
  // The next note takes over the string or the breath: end sooner.
  void HandOver() noexcept {
    const float cap = articulation_ == 2u ? 0.14f : 0.22f;
    if (ring_ > cap) ring_ = cap;
    handedOver_ = true;
  }

 private:
  struct Walk {
    float now = 0.0f, before = 0.0f;
  };
  struct Player {
    float phase = 0.0f, detune = 0.0f, late = 0.0f;
    float vibratoPhase = 0.0f, vibratoRate = 1.0f, vibratoDepth = 1.0f;
    Walk pitch, vibrato, level[kHarmonicGroups];
    float panL = 0.7f, panR = 0.7f;
    float gain[kHarmonicGroups] = {};
    float stroke = 0.0f;
  };
  float Uniform() noexcept;  // -1 .. 1
  float Normal() noexcept;
  void Begin(Walk* w, const Prediction& p) noexcept;
  void Step(Walk* w, const Prediction& p) noexcept;
  float Envelope(float age) const noexcept;

  const PlayedModel* model_ = nullptr;
  float effort_ = 1.0f;  // smoothed
  float* waves_ = nullptr;
  Player players_[kMaxPlayers];
  std::uint32_t count_ = 1, rng_ = 1;
  std::uint8_t articulation_ = 0;
  bool handedOver_ = false;
  float fs_ = 48000.0f, hz_ = 440.0f, age_ = 0.0f, since_ = 0.0f;
  float attack_ = 0.05f, bloom_ = 0.5f, start_ = 1.0f, from_ = 0.0f, ring_ = 0.5f, release_ = 1.0f;
  float freeRing_ = 0.5f, freeRelease_ = 1.0f, freeMix_ = 0.0f;
  float noiseRelease_ = 1.0f, vibratoRelease_ = 1.0f, releasePitch_ = 0.0f;
  float dynamic_ = 0.0f, glide_ = 0.0f, glideTime_ = 0.05f, vibratoScale_ = 1.0f, tremolo_ = 0.0f, noise_ = 0.03f;
  float noiseL_ = 0.0f, noiseR_ = 0.0f, noiseCoef_ = 0.5f;
  bool silent_ = false;
  float b0_[kBodySections] = {}, b1_[kBodySections] = {}, b2_[kBodySections] = {}, a1_[kBodySections] = {}, a2_[kBodySections] = {};
  float z_[2][kBodySections][2] = {};
};

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_PLAYED_HPP
