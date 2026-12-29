// Domain: score music. Models of real instruments: numbers measured on recordings.
//
// No recording is stored or played. An orchestral recording library (VSCO 2 Community Edition,
// Versilian Studios, CC0 1.0) was analysed once by music/tools/instrument-model; what is kept is
// how the instruments behave: the strength of the harmonics, the resonances of the body, how
// fast notes begin and die away, and how the sound wanders while it is held.
#ifndef SND_MUSIC_SCORE_INSTRUMENTS_HPP
#define SND_MUSIC_SCORE_INSTRUMENTS_HPP

#include <cstdint>

namespace snd::music::score {

inline constexpr std::uint32_t kModelHarmonics = 32;
inline constexpr std::uint32_t kBodySections = 10;
inline constexpr std::uint32_t kHarmonicGroups = 4;  // harmonics 1-2, 3-6, 7-14, 15 and up
inline constexpr std::uint32_t kStruckPartials = 16;
inline constexpr std::uint32_t kDrumBands = 10;      // logarithmic, 60 Hz .. 16 kHz
inline constexpr std::uint32_t kDrumPeaks = 5;
inline constexpr float kPredictionSeconds = 0.005f;  // the step of the predictors

// x[n] = a1 x[n-1] + a2 x[n-2] + spread * noise: what comes next follows from what was, plus
// the part nobody can foresee. Fitted to how the recordings wander (linear prediction).
struct Prediction {
  float a1, a2, spread;
};
struct BodySection {
  float hz, q, db;  // a peaking filter
};

// A bowed or blown note.
struct PlayedModel {
  float key;                              // where `harmonics` was measured
  float harmonics[kModelHarmonics];       // dB at the string / reed / lips
  float perOctave[kModelHarmonics];       // dB change an octave up
  BodySection body[kBodySections];
  float loudGroups[kHarmonicGroups];      // dB from soft to loud, beyond the overall level
  Prediction level[kHarmonicGroups];      // dB, per harmonic group
  Prediction pitch;                       // cents, vibrato taken out
  float vibratoHz, vibratoCents, vibratoSpread;
  float noiseDb;                          // bow / breath noise against the tone
  float attackSeconds, bloomDb, ringSeconds;  // ring: to -60 dB after the note is let go
};

// A struck or plucked note: every partial dies away in two stages.
struct StruckModel {
  std::uint32_t partials, nodes;
  float firstKey, keyStep;                // of the rows of `db`
  float db[6][kStruckPartials];
  float ratios[kStruckPartials];
  float stiffness, stiffnessPerOctave;    // at key 60; log per octave. 0: ratios as they are
  float early[3], late[3];                // log seconds to -60 dB = [0] + [1] octaves above 60 + [2] log(number)
};

struct DrumPeak {
  float hz, db, seconds;
};
struct DrumModel {
  float bandDb[kDrumBands], bandSeconds[kDrumBands];
  DrumPeak peaks[kDrumPeaks];
};

namespace instrument {
extern const PlayedModel kViolin, kViolins, kViolas, kCellos, kContrabass, kFlute, kOboe, kClarinet, kBassoon, kHorn,
    kTrumpet, kTrombone, kChoirAh;
extern const StruckModel kPiano, kHarp, kViolinPizzicato, kCelloPizzicato, kBassPizzicato, kGlockenspiel, kMarimba,
    kXylophone, kTimpani;
extern const DrumModel kSnareHit, kSnareSoftHit, kCrashHit, kRideHit, kBellHit, kTambourineHit, kSleighHit, kClavesHit,
    kCongaHit, kTumbaHit, kBassdrumHit;
}  // namespace instrument

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_INSTRUMENTS_HPP
