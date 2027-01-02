// Domain: score music. Tones: what each General MIDI program and drum key sounds like.
//
// A tone is a handful of numbers for one of five synthesis engines; there is no recorded
// audio. Programs that share a family share a tone.
#ifndef SND_MUSIC_SCORE_PATCHES_HPP
#define SND_MUSIC_SCORE_PATCHES_HPP

#include <cstdint>

#include "score_instruments.hpp"

namespace snd::music::score {

enum class Engine : std::uint8_t {
  Analog,  // detuned saws / pulses, sub, breath noise -> low-pass with envelope
  Fm,      // two modulator-carrier pairs
  Pluck,   // a string loop excited by a shaped noise burst
  Modal,   // decaying partials (struck bars, strings, bells) or steady ones (organ)
  Played,  // a modelled bowed or blown instrument (score_played.hpp)
  Struck,  // a modelled struck or plucked instrument
};

// Resonances of the instrument's body, applied to a whole part.
struct Body {
  float dry;
  float freq[3];
  float q[3];
  float gain[3];
};

// Which model sounds up to which key: a string part goes from basses to violins.
struct Zone {
  std::uint32_t lastKey = 127;
  const PlayedModel* played = nullptr;
  const StruckModel* struck = nullptr;
};

enum class PlayedArticulation : std::uint8_t {
  Generic,  // default / caller-supplied snd_score_instrument
  Bowed,    // string: rosin drops on bow lift while free string and body ring on
  Blown,    // woodwind air column: brisk open-bore convergence and gentle breath taper
};

struct Patch {
  Engine engine = Engine::Analog;
  float gain = 1.0f;
  float attack = 0.005f, decay = 0.5f, sustain = 1.0f, release = 0.15f;  // seconds; sustain linear
  float width = 0.3f;          // stereo spread 0 .. 1
  float vibratoCents = 0.0f, vibratoHz = 5.2f, vibratoDelay = 0.3f;
  float velocityBright = 1.0f; // octaves (Analog cutoff, Pluck excitation) or index factor over the velocity range

  // Analog
  float saw = 1.0f, pulse = 0.0f, pulseWidth = 0.5f, triangle = 0.0f, sub = 0.0f, noise = 0.0f;
  std::uint32_t unison = 1;
  float detuneCents = 0.0f;
  float cutoffOctaves = 4.0f;  // above the note
  float envelopeOctaves = 0.0f, envelopeDecay = 0.3f;
  float q = 0.7f;
  float drive = 0.0f;          // 0 .. 1: waveshaping after the filter (overdriven guitar)

  // Fm: pair k = carrier ratio, modulator ratio, index, index decay (s), level
  float carrier[2] = {1.0f, 1.0f}, modulator[2] = {1.0f, 1.0f}, index[2] = {0.0f, 0.0f}, indexDecay[2] = {1.0f, 1.0f};
  float level[2] = {1.0f, 0.0f};
  float indexSustain = 0.3f;

  // Pluck
  float ringSeconds = 3.0f;    // decay to -60 dB of the fundamental at middle C
  float damping = 0.3f;        // loop low-pass 0 .. 1
  float pickPosition = 0.2f;   // 0 .. 0.5 of the string
  float excitationOctaves = 4.0f;
  float releaseDamping = 0.0f; // extra loop low-pass damping when finger damps the string on release

  // Modal / Struck
  const float* ratios = nullptr;   // nullptr: harmonic, stretched by `stiffness`
  const float* levels = nullptr;   // nullptr: 1 / k^tilt with the strike-position comb
  std::uint32_t partials = 0;
  float tilt = 1.0f, strike = 0.0f, stiffness = 0.0f;
  float ring = 2.0f;           // seconds to -60 dB of the first partial at middle C; 0 = steady
  float ringTilt = 0.6f;       // higher partials: ring / k^ringTilt
  float pairCents = 0.0f;      // a second, detuned string per partial
  float knock = 0.0f;          // hammer / mallet / pin noise
  float knockDecay = 0.004f;   // seconds: decay constant of the transient noise
  float onsetSeconds = 0.0f;   // smooth micro-onset ramp (seconds) to avoid sample-0 click
  bool keyDamped = false;      // piano-style key-range felt damper (undamped in top treble)

  // Played, Struck
  Zone zones[4];
  std::uint32_t players = 1;
  float tremoloHz = 0.0f;
  PlayedArticulation articulation = PlayedArticulation::Generic;

  Body body = {1.0f, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
  float distance = 4.0f;       // metres from the listener
  float reverb = 1.0f;
};

const Patch& PatchFor(std::uint32_t program) noexcept;

// One hit of the drum kit: a swept tone, a second tone, filtered noise and a metal cluster.
struct DrumTone {
  float gain, pan;
  float toneHz, toneEndHz, sweep, toneDecay, toneLevel;
  float secondHz, secondLevel;
  float noiseHz, noiseQ, noiseDecay, noiseLevel;  // band-pass; noiseQ 0 = high-pass
  float metalHz, metalDecay, metalLevel;          // high-passed cluster
  std::uint32_t choke;                            // hits of one group cut each other off
  const DrumModel* model = nullptr;               // a modelled drum in place of the tones above
  float ring = 1.0f, pitch = 1.0f, lowCutHz = 0.0f;  // of the model
};
const PlayedModel* PlayedFor(const Patch& p, std::uint32_t key) noexcept;
const StruckModel* StruckFor(const Patch& p, std::uint32_t key) noexcept;
const DrumTone& DrumFor(std::uint32_t key) noexcept;

inline constexpr float kDrumDistance = 5.0f;

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_PATCHES_HPP
