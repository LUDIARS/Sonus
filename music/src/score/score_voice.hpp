// Domain: score music. One sounding note (or drum hit).
//
// Voices render in fixed chunks of kChunk frames, so the sound does not depend on the block
// size of the host. Control values (envelopes, pitch, cutoff) are computed once per chunk and
// interpolated inside it where a step would be heard. No allocation: the string engine's
// delay line is handed in by the player.
#ifndef SND_MUSIC_SCORE_VOICE_HPP
#define SND_MUSIC_SCORE_VOICE_HPP

#include <cstdint>

#include "score_patches.hpp"
#include "score_played.hpp"
#include "snd/music/score.h"

namespace snd::music::score {

inline constexpr std::uint32_t kChunk = 32;
inline constexpr std::uint32_t kMaxPartials = 32;
inline constexpr std::uint32_t kMaxUnison = 7;
inline constexpr float kLowestHz = 24.0f;  // the string engine's delay line reaches down to here

// Per-part modulation, one value per chunk.
struct PartControls {
  float bendCents = 0.0f;
  float modulation = 0.0f;       // 0 .. 1: extra vibrato
  float brightOctaves = 0.0f;    // CC 74
  float effort = 1.0f;           // CC 11, 0 .. 1: how hard the note is bowed or blown
  float wander = 1.0f, vibratoCents = 0.0f, vibratoHz = 0.0f;  // snd_score_tone
};

struct NoteStart {
  const Patch* patch = nullptr;  // nullptr: a drum hit
  std::uint32_t key = 60;
  float velocity = 0.8f;         // 0 .. 1
  std::uint32_t offset = 0;      // frames into the chunk
  float seconds = 1.0f;          // how long it is held
  bool legato = false;           // Played: goes on from the note before, `glideCents` away
  float glideCents = 0.0f;
  const snd_score_tone* tone = nullptr;
  std::uint32_t seed = 1;
  float sampleRate = 48000.0f;
};

class Voice {
 public:
  void Start(const NoteStart& n, float* delayLine, std::uint32_t delayFrames) noexcept;
  void Release() noexcept { released_ = true; }
  // The next note of a line carries on from this one.
  void HandOver() noexcept {
    released_ = true;
    players_.HandOver();
  }
  bool played() const noexcept { return kind_ == Kind::Played; }
  std::uint32_t key() const noexcept { return key_; }
  // Silences the voice within one chunk (stolen, choked, muted part).
  void Kill() noexcept { killed_ = true; }
  bool active() const noexcept { return active_; }
  bool released() const noexcept { return released_; }
  bool killed() const noexcept { return killed_; }
  float level() const noexcept { return peak_; }  // recent peak, for stealing
  // Adds kChunk frames.
  void Render(const PartControls& c, float* left, float* right) noexcept;

  // The player's bookkeeping.
  std::uint32_t slot = 0;
  std::uint32_t choke = 0;
  std::uint64_t order = 0;
  double endTick = 0.0;

 private:
  enum class Kind : std::uint8_t { Analog, Fm, Pluck, Modal, Drum, Played };

  float Random() noexcept;  // -1 .. 1
  float NextEnvelope() noexcept;
  void StartAnalog() noexcept;
  void StartPluck() noexcept;
  void StartModal() noexcept;
  void StartStruck() noexcept;
  void StartDrum() noexcept;
  void Voicing(const snd_score_tone& t) noexcept;  // of the partials
  void Analog(float hz, const PartControls& c, float* l, float* r) noexcept;
  void Fm(float hz, const PartControls& c, float* l, float* r) noexcept;
  void Pluck(float hz, const PartControls& c, float* l, float* r) noexcept;
  void Modal(float bend, float* l, float* r) noexcept;
  void Drum(float* l, float* r) noexcept;
  void DrumByModel(float* out) noexcept;

  const Patch* patch_ = nullptr;
  const DrumTone* drum_ = nullptr;
  Kind kind_ = Kind::Analog;
  bool active_ = false, released_ = false, killed_ = false, faded_ = false;
  float fs_ = 48000.0f, hz_ = 440.0f, velocity_ = 0.8f, amplitude_ = 0.0f, panL_ = 0.7f, panR_ = 0.7f;
  std::uint32_t key_ = 60, delay_ = 0, rng_ = 1, quietChunks_ = 0;
  float heldL_[kChunk] = {}, heldR_[kChunk] = {};  // the last delay_ frames, for the next chunk
  float age_ = 0.0f;       // seconds
  float ring_ = 1.0f, soften_ = 0.0f, onset_ = 0.0f, strike_ = 1.0f, bright_ = 0.0f;  // snd_score_tone + onset
  float releaseTime_ = 0.15f;
  float peak_ = 0.0f;
  float envelope_ = 0.0f, envelopeBefore_ = 0.0f;
  bool attackDone_ = false, damped_ = false;
  float vibratoPhase_ = 0.0f;

  float phase_[kMaxUnison] = {}, ratio_[kMaxUnison] = {}, gainL_[kMaxUnison] = {}, gainR_[kMaxUnison] = {};
  float subPhase_ = 0.0f;
  float filter_[4] = {};
  float cutoffG_ = 0.0f;

  float* line_ = nullptr;
  std::uint32_t lineMask_ = 0, write_ = 0;
  float loopB_ = 0.0f, loopGain_ = 0.0f, loopState_ = 0.0f, loopDelay_ = 0.0f, period_ = 0.0f;
  float pluckReleaseB_ = 0.0f, pluckReleaseGain_ = 0.0f;

  std::uint32_t partials_ = 0;
  float px_[kMaxPartials] = {}, py_[kMaxPartials] = {}, pc_[kMaxPartials] = {}, ps_[kMaxPartials] = {};
  float pl_[kMaxPartials] = {}, pr_[kMaxPartials] = {}, pw_[kMaxPartials] = {}, pd_[kMaxPartials] = {};
  float bendBefore_ = 1.0f;
  float bandG_[kDrumBands] = {}, bandLevel_[kDrumBands] = {}, bandFade_[kDrumBands] = {}, band_[kDrumBands][2] = {};
  float driftNow_ = 0.0f, driftBefore_ = 0.0f;  // cents: nothing holds a pitch perfectly still
  Players players_;
  float knock_ = 0.0f, knockDecay_ = 0.0f, knockCoef_ = 0.0f, knockState_ = 0.0f;
};

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_VOICE_HPP
