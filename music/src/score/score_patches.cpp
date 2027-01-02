// Domain: score music. The tone tables (score_patches.hpp).
#include "score_patches.hpp"

#include <cmath>
#include <initializer_list>

namespace snd::music::score {

namespace {

constexpr float kBarRatios[] = {1.0f, 3.93f, 9.24f, 15.8f};              // marimba bars are tuned 1 : 4 : ~10
constexpr float kMarimba[] = {1.0f, 0.28f, 0.09f, 0.03f};
constexpr float kXyloRatios[] = {1.0f, 3.0f, 6.1f, 10.2f};
constexpr float kXylophone[] = {1.0f, 0.5f, 0.24f, 0.1f};
constexpr float kFreeBarRatios[] = {1.0f, 2.756f, 5.404f, 8.933f};       // untuned bar: glockenspiel, celesta
constexpr float kGlockenspiel[] = {1.0f, 0.42f, 0.2f, 0.08f};
constexpr float kMusicBox[] = {1.0f, 0.22f, 0.12f, 0.03f};
// Clamped-free cantilever steel tine (modes 1, 6.267, 17.55) with subtle comb-base coupling.
constexpr float kMusicBoxTineRatios[] = {1.0f, 2.002f, 6.267f, 12.15f, 17.55f};
constexpr float kMusicBoxTineLevels[] = {1.0f, 0.11f, 0.24f, 0.08f, 0.04f};
constexpr float kBellRatios[] = {0.5f, 1.0f, 1.19f, 1.5f, 2.0f, 2.52f, 2.99f, 4.02f, 5.3f, 6.7f};
constexpr float kBell[] = {0.5f, 0.9f, 0.7f, 0.35f, 0.8f, 0.3f, 0.35f, 0.25f, 0.14f, 0.08f};
constexpr float kOrganRatios[] = {0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f};
constexpr float kDrawbars[] = {0.6f, 1.0f, 0.45f, 0.5f, 0.3f, 0.22f, 0.0f, 0.12f};
constexpr float kPipes[] = {0.35f, 1.0f, 0.0f, 0.75f, 0.22f, 0.5f, 0.14f, 0.3f};
constexpr float kTimpaniRatios[] = {1.0f, 1.5f, 1.99f, 2.44f, 2.9f};
constexpr float kTimpani[] = {1.0f, 0.75f, 0.5f, 0.3f, 0.2f};

enum Tone : std::uint8_t {
  kPiano, kElectricPiano, kFmPiano, kHarpsichord, kClav, kCelesta, kMusicBoxTone, kGlock, kVibes, kMarimbaTone, kXylo,
  kTubularBells, kDulcimer, kOrgan, kChurchOrgan, kReedOrgan, kNylon, kSteel, kCleanGuitar, kMutedGuitar, kOverdrive,
  kUprightBass, kFingerBass, kPickBass, kSynthBass, kViolin, kCello, kContrabass, kTremolo, kPizzicato, kHarp,
  kTimpaniTone, kStrings, kSlowStrings, kSynthStrings, kChoir, kOrchestraHit, kTrumpet, kTrombone, kMutedTrumpet, kHorn,
  kBrass, kSynthBrass, kSax, kOboe, kClarinet, kBassoon, kFlute, kPiccolo, kRecorder, kOcarina, kSquareLead, kSawLead,
  kWarmPad, kGlassPad, kSweepPad, kCrystal, kKoto, kShamisen, kKalimba, kSteelDrum, kToneCount
};

Patch Analog(float gain, float a, float d, float s, float r) {
  Patch p;
  p.engine = Engine::Analog;
  p.gain = gain;
  p.attack = a;
  p.decay = d;
  p.sustain = s;
  p.release = r;
  return p;
}
Patch Struck(float gain, const float* ratios, const float* levels, std::uint32_t n, float ring, float release) {
  Patch p;
  p.engine = Engine::Modal;
  p.gain = gain;
  p.attack = 0.0f;
  p.release = release;
  p.ratios = ratios;
  p.levels = levels;
  p.partials = n;
  p.ring = ring;
  return p;
}
Patch String(float gain, float ring, float damping, float pick, float bright, float release) {
  Patch p;
  p.engine = Engine::Pluck;
  p.gain = gain;
  p.attack = 0.0f;
  p.ringSeconds = ring;
  p.damping = damping;
  p.pickPosition = pick;
  p.excitationOctaves = bright;
  p.release = release;
  return p;
}
Patch Bowed(float gain, float a, float r, std::uint32_t unison, float cents, float cutoff) {
  Patch p = Analog(gain, a, 0.4f, 0.85f, r);
  p.unison = unison;
  p.detuneCents = cents;
  p.cutoffOctaves = cutoff;
  p.velocityBright = 1.4f;
  p.noise = 0.012f;
  p.vibratoCents = 9.0f;
  p.vibratoHz = 5.6f;
  p.width = unison > 1u ? 0.75f : 0.25f;
  p.body = {0.75f, {290.0f, 480.0f, 2700.0f}, {2.5f, 2.5f, 1.4f}, {0.5f, 0.4f, 0.55f}};
  p.distance = 5.0f;
  return p;
}

// Measured loudness correction in dB: equal velocities of all tones sound about equally loud
// (BS.1770 over a phrase in the tone's own range; struck tones a little below held ones).
constexpr float kTrim[kToneCount] = {
    4.4f, 3.5f, 4.4f, 12.0f, 12.2f, 11.7f, 10.2f, 6.9f, 6.6f, 4.2f, 6.4f, 9.9f,
    11.7f, 13.1f, 12.3f, 14.1f, 9.7f, 12.1f, 11.0f, 11.8f, 6.9f, 7.6f, 2.5f, 2.0f,
    8.0f, -0.2f, 3.4f, 3.3f, 0.5f, 9.2f, 4.0f, 6.7f, 1.3f, 1.0f, 13.6f, 1.3f,
    9.6f, 0.7f, 2.1f, 16.6f, 3.1f, 1.2f, 14.1f, 18.1f, 0.6f, 1.9f, 2.3f, 1.0f,
    0.1f, 6.8f, 5.0f, 9.0f, 13.3f, 16.7f, 5.3f, 16.9f, 5.0f, 12.2f, 13.6f, 8.7f,
    10.8f};

// A modelled section or soloist; `ps` in rising zones of keys.
Patch Played(std::initializer_list<Zone> zones, std::uint32_t players, float width, float distance) {
  Patch p;
  p.engine = Engine::Played;
  p.players = players;
  p.width = width;
  p.distance = distance;
  std::uint32_t i = 0;
  for (const Zone& z : zones) p.zones[i++] = z;
  return p;
}
Patch StruckBy(std::initializer_list<Zone> zones, float release, float knock, float pair, float width) {
  Patch p;
  p.engine = Engine::Struck;
  p.gain = 0.5f;
  p.attack = 0.0f;
  p.release = release;
  p.knock = knock;
  p.knockDecay = 0.005f;
  p.pairCents = pair;
  p.width = width;
  std::uint32_t i = 0;
  for (const Zone& z : zones) p.zones[i++] = z;
  return p;
}

struct Bank {
  Patch tone[kToneCount];
  Bank() noexcept;
};

Bank::Bank() noexcept {
  const Body wood = {0.88f, {102.0f, 208.0f, 425.0f}, {3.2f, 3.0f, 2.4f}, {0.42f, 0.46f, 0.26f}};
  const Body soundboard = {0.93f, {165.0f, 390.0f, 1050.0f}, {1.6f, 1.5f, 1.3f}, {0.26f, 0.22f, 0.14f}};
  const Body musicBoxCase = {0.92f, {420.0f, 920.0f, 2400.0f}, {2.4f, 2.2f, 1.8f}, {0.16f, 0.14f, 0.1f}};

  Patch p = Struck(0.5f, nullptr, nullptr, 14, 9.0f, 0.14f);  // hammered steel strings
  p.tilt = 1.05f;
  p.strike = 0.125f;
  p.stiffness = 0.00035f;
  p.ringTilt = 0.75f;
  p.pairCents = 0.7f;
  p.knock = 0.25f;
  p.velocityBright = 2.2f;
  p.width = 0.55f;
  p.body = soundboard;
  tone[kPiano] = p;

  p = Patch();
  p.engine = Engine::Fm;
  p.gain = 0.42f;
  p.attack = 0.002f;
  p.decay = 2.6f;
  p.sustain = 0.0f;
  p.release = 0.18f;
  p.carrier[0] = 1.0f; p.modulator[0] = 1.0f; p.index[0] = 1.1f; p.indexDecay[0] = 0.9f; p.level[0] = 1.0f;
  p.carrier[1] = 1.0f; p.modulator[1] = 14.0f; p.index[1] = 0.45f; p.indexDecay[1] = 0.18f; p.level[1] = 0.45f;
  p.indexSustain = 0.25f;
  p.velocityBright = 1.6f;
  p.width = 0.5f;
  tone[kElectricPiano] = p;
  p.index[0] = 1.7f; p.modulator[1] = 7.0f; p.index[1] = 0.8f; p.indexDecay[1] = 0.4f;
  tone[kFmPiano] = p;

  p = String(0.42f, 3.2f, 0.05f, 0.11f, 7.0f, 0.07f);
  p.velocityBright = 0.4f;
  p.body = {0.9f, {320.0f, 900.0f, 2600.0f}, {1.5f, 1.5f, 1.5f}, {0.2f, 0.2f, 0.3f}};
  tone[kHarpsichord] = p;
  p = String(0.5f, 1.3f, 0.1f, 0.07f, 6.0f, 0.04f);
  tone[kClav] = p;

  p = Struck(0.45f, kFreeBarRatios, kMusicBox, 4, 2.6f, 0.5f);
  p.ringTilt = 1.6f;
  p.knock = 0.08f;
  tone[kCelesta] = p;
  p = Struck(0.45f, kMusicBoxTineRatios, kMusicBoxTineLevels, 5, 4.6f, 3.5f);
  p.ringTilt = 1.05f;
  p.knock = 0.11f;
  p.knockDecay = 0.0018f;
  p.onsetSeconds = 0.0005f;
  p.body = musicBoxCase;
  tone[kMusicBoxTone] = p;
  p = Struck(0.36f, kFreeBarRatios, kGlockenspiel, 4, 5.0f, 1.6f);
  p.ringTilt = 1.0f;
  p.knock = 0.1f;
  tone[kGlock] = p;
  p = Struck(0.5f, kBarRatios, kMarimba, 3, 6.0f, 0.3f);
  p.ringTilt = 1.5f;
  tone[kVibes] = p;
  p = Struck(0.75f, kBarRatios, kMarimba, 4, 1.1f, 0.6f);
  p.ringTilt = 1.3f;
  p.knock = 0.3f;
  tone[kMarimbaTone] = p;
  p = Struck(0.55f, kXyloRatios, kXylophone, 4, 0.55f, 0.4f);
  p.ringTilt = 0.9f;
  p.knock = 0.35f;
  tone[kXylo] = p;
  p = Struck(0.32f, kBellRatios, kBell, 10, 7.0f, 3.0f);
  p.ringTilt = 0.5f;
  p.distance = 7.0f;
  p.width = 0.6f;
  tone[kTubularBells] = p;
  p = String(0.42f, 4.0f, 0.05f, 0.13f, 6.0f, 1.0f);
  tone[kDulcimer] = p;

  p = Struck(0.2f, kOrganRatios, kDrawbars, 8, 0.0f, 0.05f);
  p.attack = 0.006f;
  p.knock = 0.03f;
  p.width = 0.5f;
  p.vibratoCents = 5.0f;
  p.vibratoHz = 6.4f;
  p.vibratoDelay = 0.0f;
  tone[kOrgan] = p;
  p = Struck(0.2f, kOrganRatios, kPipes, 8, 0.0f, 0.22f);
  p.attack = 0.04f;
  p.width = 0.9f;
  p.distance = 8.0f;
  tone[kChurchOrgan] = p;
  p = Analog(0.2f, 0.05f, 0.2f, 0.95f, 0.1f);
  p.pulse = 0.7f; p.saw = 0.4f; p.pulseWidth = 0.3f; p.unison = 2; p.detuneCents = 7.0f; p.cutoffOctaves = 3.2f;
  tone[kReedOrgan] = p;

  p = String(0.62f, 3.6f, 0.40f, 0.24f, 3.6f, 0.23f);
  p.releaseDamping = 0.45f;
  p.onsetSeconds = 0.0018f;
  p.body = wood;
  tone[kNylon] = p;
  p = String(0.5f, 5.2f, 0.14f, 0.16f, 5.2f, 0.21f);
  p.releaseDamping = 0.42f;
  p.onsetSeconds = 0.0014f;
  p.body = wood;
  tone[kSteel] = p;
  p = String(0.52f, 5.0f, 0.2f, 0.2f, 4.6f, 0.18f);
  p.releaseDamping = 0.35f;
  p.onsetSeconds = 0.0012f;
  p.width = 0.6f;
  tone[kCleanGuitar] = p;
  p = String(0.7f, 0.45f, 0.5f, 0.12f, 3.6f, 0.04f);
  tone[kMutedGuitar] = p;
  p = Analog(0.2f, 0.004f, 2.0f, 0.75f, 0.06f);
  p.unison = 3;
  p.detuneCents = 9.0f;
  p.cutoffOctaves = 4.6f;
  p.envelopeOctaves = 1.0f;
  p.envelopeDecay = 0.25f;
  p.drive = 0.85f;
  p.vibratoCents = 7.0f;
  p.width = 0.7f;
  p.body = {0.35f, {130.0f, 750.0f, 2500.0f}, {1.2f, 1.0f, 1.1f}, {0.9f, 0.6f, 0.9f}};
  p.reverb = 0.5f;
  tone[kOverdrive] = p;

  p = String(0.95f, 2.0f, 0.6f, 0.28f, 3.2f, 0.08f);
  p.body = {0.95f, {75.0f, 140.0f, 700.0f}, {2.0f, 2.0f, 1.5f}, {0.5f, 0.4f, 0.12f}};
  p.reverb = 0.35f;
  p.width = 0.0f;
  tone[kUprightBass] = p;
  p = String(0.95f, 4.0f, 0.45f, 0.2f, 4.0f, 0.06f);
  p.reverb = 0.25f;
  p.width = 0.0f;
  tone[kFingerBass] = p;
  p = String(0.85f, 4.0f, 0.18f, 0.1f, 6.0f, 0.05f);
  p.reverb = 0.25f;
  p.width = 0.0f;
  tone[kPickBass] = p;
  p = Analog(0.42f, 0.003f, 0.5f, 0.6f, 0.05f);
  p.sub = 0.6f; p.cutoffOctaves = 1.8f; p.envelopeOctaves = 2.4f; p.envelopeDecay = 0.16f; p.q = 1.3f; p.width = 0.0f;
  p.reverb = 0.2f;
  tone[kSynthBass] = p;

  tone[kViolin] = Bowed(0.24f, 0.05f, 0.12f, 1, 0.0f, 4.2f);
  p = Bowed(0.28f, 0.06f, 0.14f, 1, 0.0f, 4.2f);
  p.body = {0.75f, {190.0f, 380.0f, 1800.0f}, {2.5f, 2.5f, 1.4f}, {0.6f, 0.4f, 0.35f}};
  tone[kCello] = p;
  p.cutoffOctaves = 3.6f;
  p.gain = 0.34f;
  p.width = 0.1f;
  tone[kContrabass] = p;
  p = Bowed(0.24f, 0.06f, 0.2f, 5, 14.0f, 3.9f);
  p.vibratoCents = 26.0f; p.vibratoHz = 11.0f; p.vibratoDelay = 0.0f;
  tone[kTremolo] = p;
  p = String(0.85f, 0.75f, 0.45f, 0.3f, 3.8f, 0.3f);
  p.body = {0.8f, {290.0f, 480.0f, 1500.0f}, {2.5f, 2.5f, 1.4f}, {0.6f, 0.45f, 0.3f}};
  p.width = 0.45f;
  p.distance = 5.0f;
  tone[kPizzicato] = p;
  p = String(0.6f, 4.5f, 0.32f, 0.38f, 4.2f, 0.9f);
  p.width = 0.6f;
  tone[kHarp] = p;
  p = Struck(0.9f, kTimpaniRatios, kTimpani, 5, 2.4f, 0.8f);
  p.ringTilt = 0.7f;
  p.knock = 0.3f;
  p.distance = 8.0f;
  tone[kTimpaniTone] = p;

  tone[kStrings] = Bowed(0.23f, 0.045f, 0.16f, 6, 15.0f, 4.0f);
  p = Bowed(0.23f, 0.32f, 0.6f, 6, 16.0f, 3.3f);
  tone[kSlowStrings] = p;
  p = Analog(0.18f, 0.16f, 0.6f, 0.9f, 0.5f);
  p.unison = 7; p.detuneCents = 20.0f; p.cutoffOctaves = 3.3f; p.width = 1.0f;
  tone[kSynthStrings] = p;
  p = Analog(0.34f, 0.14f, 0.5f, 0.9f, 0.35f);
  p.saw = 0.7f; p.pulse = 0.3f; p.pulseWidth = 0.35f;
  p.unison = 6; p.detuneCents = 17.0f; p.cutoffOctaves = 3.4f; p.noise = 0.05f; p.width = 0.9f;
  p.vibratoCents = 11.0f; p.vibratoHz = 5.0f; p.vibratoDelay = 0.2f;
  p.body = {0.12f, {640.0f, 1080.0f, 2650.0f}, {5.0f, 6.0f, 6.0f}, {1.25f, 0.8f, 0.45f}};  // "ah"
  p.distance = 7.0f;
  tone[kChoir] = p;
  p = Analog(0.34f, 0.002f, 0.5f, 0.0f, 0.2f);
  p.unison = 7; p.detuneCents = 24.0f; p.sub = 0.6f; p.cutoffOctaves = 4.5f; p.noise = 0.15f; p.width = 1.0f;
  tone[kOrchestraHit] = p;

  p = Analog(0.27f, 0.028f, 0.25f, 0.8f, 0.08f);
  p.cutoffOctaves = 2.6f; p.envelopeOctaves = 1.3f; p.envelopeDecay = 0.18f; p.velocityBright = 2.0f;
  p.vibratoCents = 7.0f; p.noise = 0.01f; p.width = 0.15f; p.distance = 6.0f;
  p.body = {0.8f, {600.0f, 1200.0f, 2400.0f}, {1.5f, 1.2f, 1.2f}, {0.1f, 0.45f, 0.4f}};
  tone[kTrumpet] = p;
  p.cutoffOctaves = 2.9f;
  p.body = {0.85f, {480.0f, 750.0f, 1500.0f}, {1.5f, 1.2f, 1.2f}, {0.3f, 0.35f, 0.25f}};
  tone[kTrombone] = p;
  p.gain = 0.22f;
  p.body = {0.3f, {1000.0f, 1700.0f, 3200.0f}, {2.5f, 3.0f, 2.0f}, {0.4f, 1.0f, 0.5f}};
  tone[kMutedTrumpet] = p;
  p = Analog(0.38f, 0.05f, 0.3f, 0.85f, 0.14f);
  p.cutoffOctaves = 1.9f; p.envelopeOctaves = 0.7f; p.velocityBright = 1.8f; p.unison = 2; p.detuneCents = 6.0f;
  p.width = 0.4f; p.distance = 7.0f; p.vibratoCents = 3.0f;
  p.body = {0.9f, {340.0f, 700.0f, 1500.0f}, {1.5f, 1.5f, 1.5f}, {0.35f, 0.2f, 0.05f}};
  tone[kHorn] = p;
  p = Analog(0.24f, 0.03f, 0.25f, 0.8f, 0.1f);
  p.unison = 5; p.detuneCents = 11.0f; p.cutoffOctaves = 2.7f; p.envelopeOctaves = 1.4f; p.envelopeDecay = 0.2f;
  p.velocityBright = 2.0f; p.width = 0.7f; p.distance = 6.5f;
  p.body = {0.85f, {520.0f, 1100.0f, 2200.0f}, {1.5f, 1.2f, 1.2f}, {0.2f, 0.35f, 0.3f}};
  tone[kBrass] = p;
  p = Analog(0.2f, 0.02f, 0.4f, 0.7f, 0.12f);
  p.unison = 6; p.detuneCents = 18.0f; p.cutoffOctaves = 2.4f; p.envelopeOctaves = 2.0f; p.envelopeDecay = 0.35f; p.width = 0.9f;
  tone[kSynthBrass] = p;

  p = Analog(0.26f, 0.03f, 0.2f, 0.85f, 0.08f);
  p.saw = 0.7f; p.pulse = 0.4f; p.pulseWidth = 0.3f; p.cutoffOctaves = 3.0f; p.envelopeOctaves = 0.5f; p.noise = 0.04f;
  p.vibratoCents = 12.0f; p.width = 0.1f;
  p.body = {0.6f, {620.0f, 1150.0f, 2500.0f}, {1.8f, 1.8f, 1.8f}, {0.6f, 0.5f, 0.3f}};
  tone[kSax] = p;
  p = Analog(0.24f, 0.03f, 0.2f, 0.9f, 0.07f);
  p.saw = 0.0f; p.pulse = 1.0f; p.pulseWidth = 0.16f; p.cutoffOctaves = 3.4f; p.noise = 0.012f; p.vibratoCents = 9.0f; p.width = 0.1f;
  p.body = {0.4f, {1050.0f, 1500.0f, 2900.0f}, {2.0f, 2.0f, 2.0f}, {0.9f, 0.4f, 0.45f}};
  p.distance = 5.0f;
  tone[kOboe] = p;
  p = Analog(0.34f, 0.035f, 0.2f, 0.95f, 0.07f);
  p.saw = 0.0f; p.pulse = 1.0f; p.pulseWidth = 0.5f; p.cutoffOctaves = 2.5f; p.velocityBright = 1.6f; p.noise = 0.012f;
  p.vibratoCents = 2.0f; p.width = 0.1f; p.distance = 5.0f;
  tone[kClarinet] = p;
  p.pulseWidth = 0.22f; p.gain = 0.3f; p.cutoffOctaves = 3.0f;
  p.body = {0.5f, {460.0f, 1150.0f, 2200.0f}, {2.0f, 2.0f, 2.0f}, {0.9f, 0.3f, 0.15f}};
  tone[kBassoon] = p;
  p = Analog(0.5f, 0.045f, 0.2f, 0.9f, 0.1f);
  p.saw = 0.12f; p.triangle = 1.0f; p.cutoffOctaves = 2.2f; p.noise = 0.13f; p.vibratoCents = 12.0f; p.vibratoHz = 5.0f; p.width = 0.15f;
  p.distance = 5.0f;
  tone[kFlute] = p;
  p.gain = 0.4f; p.noise = 0.08f;
  tone[kPiccolo] = p;
  p.saw = 0.05f; p.noise = 0.06f; p.vibratoCents = 5.0f; p.attack = 0.02f;
  tone[kRecorder] = p;
  p.saw = 0.0f; p.noise = 0.1f; p.vibratoCents = 10.0f; p.gain = 0.5f; p.attack = 0.04f;
  tone[kOcarina] = p;

  p = Analog(0.18f, 0.004f, 0.3f, 0.85f, 0.05f);
  p.saw = 0.0f; p.pulse = 1.0f; p.cutoffOctaves = 4.5f; p.unison = 2; p.detuneCents = 6.0f; p.vibratoCents = 8.0f;
  tone[kSquareLead] = p;
  p.saw = 1.0f; p.pulse = 0.0f; p.unison = 4; p.detuneCents = 14.0f; p.width = 0.6f;
  tone[kSawLead] = p;
  p = Analog(0.2f, 0.5f, 1.0f, 0.9f, 0.9f);
  p.saw = 0.7f; p.triangle = 0.5f; p.unison = 6; p.detuneCents = 14.0f; p.cutoffOctaves = 2.0f; p.width = 1.0f; p.distance = 7.0f;
  tone[kWarmPad] = p;
  p = Patch();
  p.engine = Engine::Fm;
  p.gain = 0.3f;
  p.attack = 0.25f; p.decay = 3.0f; p.sustain = 0.6f; p.release = 1.2f;
  p.carrier[0] = 1.0f; p.modulator[0] = 2.0f; p.index[0] = 0.8f; p.indexDecay[0] = 3.0f;
  p.carrier[1] = 2.003f; p.modulator[1] = 5.01f; p.index[1] = 0.5f; p.indexDecay[1] = 2.0f; p.level[1] = 0.45f;
  p.width = 1.0f;
  p.distance = 7.0f;
  tone[kGlassPad] = p;
  p = Analog(0.2f, 0.8f, 2.0f, 0.8f, 1.2f);
  p.unison = 6; p.detuneCents = 18.0f; p.cutoffOctaves = 1.0f; p.envelopeOctaves = 2.6f; p.envelopeDecay = 3.0f; p.q = 1.8f; p.width = 1.0f;
  tone[kSweepPad] = p;
  p = Patch();
  p.engine = Engine::Fm;
  p.gain = 0.34f;
  p.attack = 0.002f; p.decay = 2.2f; p.sustain = 0.0f; p.release = 0.9f;
  p.carrier[0] = 1.0f; p.modulator[0] = 3.53f; p.index[0] = 1.2f; p.indexDecay[0] = 0.8f;
  p.carrier[1] = 2.0f; p.modulator[1] = 7.1f; p.index[1] = 0.6f; p.indexDecay[1] = 0.3f; p.level[1] = 0.35f;
  p.width = 0.8f;
  tone[kCrystal] = p;

  p = String(0.55f, 3.0f, 0.16f, 0.09f, 5.4f, 0.5f);
  p.body = {0.85f, {210.0f, 560.0f, 1300.0f}, {2.0f, 2.0f, 2.0f}, {0.4f, 0.35f, 0.25f}};
  tone[kKoto] = p;
  p = String(0.6f, 0.9f, 0.14f, 0.06f, 5.6f, 0.15f);
  p.body = {0.7f, {380.0f, 750.0f, 1700.0f}, {2.2f, 2.0f, 2.0f}, {0.5f, 0.5f, 0.35f}};
  tone[kShamisen] = p;
  p = Struck(0.6f, kXyloRatios, kMusicBox, 3, 1.4f, 0.5f);
  p.knock = 0.25f;
  tone[kKalimba] = p;
  p = Struck(0.4f, kOrganRatios + 1, kGlockenspiel, 4, 2.0f, 0.4f);
  tone[kSteelDrum] = p;

  // The modelled instruments take the place of the designed ones.
  namespace in = instrument;
  const Body harpBody = {0.88f, {135.0f, 285.0f, 680.0f}, {2.6f, 2.2f, 1.6f}, {0.28f, 0.26f, 0.14f}};
  const Zone violins[] = {{40, &in::kContrabass, nullptr}, {52, &in::kCellos, nullptr}, {59, &in::kViolas, nullptr}, {127, &in::kViolins, nullptr}};
  const std::initializer_list<Zone> section = {violins[0], violins[1], violins[2], violins[3]};
  tone[kViolin] = Played({{127, &in::kViolin, nullptr}}, 1, 0.3f, 5.0f);
  tone[kViolin].articulation = PlayedArticulation::Bowed;
  tone[kCello] = Played({{40, &in::kContrabass, nullptr}, {127, &in::kCellos, nullptr}}, 2, 0.25f, 5.0f);
  tone[kCello].articulation = PlayedArticulation::Bowed;
  tone[kContrabass] = Played({{127, &in::kContrabass, nullptr}}, 3, 0.25f, 6.0f);
  tone[kContrabass].articulation = PlayedArticulation::Bowed;
  tone[kStrings] = Played(section, 7, 0.85f, 6.0f);
  tone[kStrings].articulation = PlayedArticulation::Bowed;
  tone[kSlowStrings] = tone[kStrings];
  tone[kTremolo] = tone[kStrings];
  tone[kTremolo].tremoloHz = 11.5f;
  tone[kChoir] = Played({{127, &in::kChoirAh, nullptr}}, 7, 0.9f, 8.0f);
  tone[kFlute] = Played({{127, &in::kFlute, nullptr}}, 1, 0.15f, 5.0f);
  tone[kFlute].articulation = PlayedArticulation::Blown;
  tone[kPiccolo] = tone[kFlute];
  tone[kOboe] = Played({{127, &in::kOboe, nullptr}}, 1, 0.1f, 5.0f);
  tone[kClarinet] = Played({{127, &in::kClarinet, nullptr}}, 1, 0.1f, 5.0f);
  tone[kBassoon] = Played({{127, &in::kBassoon, nullptr}}, 1, 0.1f, 5.0f);
  tone[kHorn] = Played({{127, &in::kHorn, nullptr}}, 2, 0.4f, 8.0f);
  tone[kTrumpet] = Played({{127, &in::kTrumpet, nullptr}}, 1, 0.15f, 6.5f);
  tone[kTrombone] = Played({{127, &in::kTrombone, nullptr}}, 1, 0.15f, 6.5f);
  tone[kBrass] = Played({{46, &in::kTrombone, nullptr}, {60, &in::kHorn, nullptr}, {127, &in::kTrumpet, nullptr}}, 4, 0.7f, 7.0f);
  tone[kPiano] = StruckBy({{127, nullptr, &in::kPiano}}, 0.31f, 0.22f, 0.7f, 0.55f);
  tone[kPiano].body = soundboard;
  tone[kPiano].keyDamped = true;
  tone[kPiano].onsetSeconds = 0.0008f;
  tone[kHarp] = StruckBy({{127, nullptr, &in::kHarp}}, 3.5f, 0.06f, 0.5f, 0.6f);
  tone[kHarp].body = harpBody;
  tone[kHarp].onsetSeconds = 0.0025f;
  tone[kPizzicato] = StruckBy({{40, nullptr, &in::kBassPizzicato}, {57, nullptr, &in::kCelloPizzicato}, {127, nullptr, &in::kViolinPizzicato}},
                              1.2f, 0.25f, 4.0f, 0.5f);
  tone[kPizzicato].distance = 5.5f;
  tone[kUprightBass] = StruckBy({{127, nullptr, &in::kBassPizzicato}}, 0.3f, 0.2f, 1.0f, 0.1f);
  tone[kUprightBass].reverb = 0.4f;
  tone[kGlock] = StruckBy({{127, nullptr, &in::kGlockenspiel}}, 5.0f, 0.12f, 0.8f, 0.3f);
  tone[kMarimbaTone] = StruckBy({{127, nullptr, &in::kMarimba}}, 2.5f, 0.25f, 0.8f, 0.4f);
  tone[kXylo] = StruckBy({{127, nullptr, &in::kXylophone}}, 1.5f, 0.3f, 0.8f, 0.3f);
  tone[kTimpaniTone] = StruckBy({{127, nullptr, &in::kTimpani}}, 2.5f, 0.35f, 1.5f, 0.3f);
  tone[kTimpaniTone].distance = 9.0f;
  // Plucked, struck and electric tones of our own design: let them ring out.
  for (const Tone t : {kCelesta, kVibes, kCrystal}) tone[t].release *= 2.2f;

  for (std::uint32_t i = 0; i < kToneCount; ++i) tone[i].gain *= std::pow(10.0f, kTrim[i] / 20.0f);
}

// General MIDI program -> tone.
constexpr Tone kPrograms[128] = {
    kPiano, kPiano, kPiano, kPiano, kElectricPiano, kFmPiano, kHarpsichord, kClav,                          // 0
    kCelesta, kGlock, kMusicBoxTone, kVibes, kMarimbaTone, kXylo, kTubularBells, kDulcimer,                 // 8
    kOrgan, kOrgan, kOrgan, kChurchOrgan, kReedOrgan, kReedOrgan, kReedOrgan, kReedOrgan,                   // 16
    kNylon, kSteel, kCleanGuitar, kCleanGuitar, kMutedGuitar, kOverdrive, kOverdrive, kCleanGuitar,         // 24
    kUprightBass, kFingerBass, kPickBass, kFingerBass, kPickBass, kPickBass, kSynthBass, kSynthBass,        // 32
    kViolin, kViolin, kCello, kContrabass, kTremolo, kPizzicato, kHarp, kTimpaniTone,                       // 40
    kStrings, kSlowStrings, kSynthStrings, kSynthStrings, kChoir, kChoir, kChoir, kOrchestraHit,            // 48
    kTrumpet, kTrombone, kTrombone, kMutedTrumpet, kHorn, kBrass, kSynthBrass, kSynthBrass,                 // 56
    kSax, kSax, kSax, kSax, kOboe, kOboe, kBassoon, kClarinet,                                              // 64
    kPiccolo, kFlute, kRecorder, kFlute, kFlute, kFlute, kOcarina, kOcarina,                                // 72
    kSquareLead, kSawLead, kSquareLead, kSawLead, kSawLead, kSquareLead, kSawLead, kSawLead,                // 80
    kGlassPad, kWarmPad, kSynthStrings, kChoir, kGlassPad, kGlassPad, kWarmPad, kSweepPad,                  // 88
    kCrystal, kWarmPad, kCrystal, kGlassPad, kCrystal, kSweepPad, kGlassPad, kCrystal,                      // 96
    kKoto, kShamisen, kShamisen, kKoto, kKalimba, kReedOrgan, kViolin, kOboe,                               // 104
    kCrystal, kXylo, kSteelDrum, kXylo, kTimpaniTone, kTimpaniTone, kTimpaniTone, kSweepPad,                // 112
    kSweepPad, kSweepPad, kSweepPad, kOcarina, kCrystal, kSweepPad, kSweepPad, kOrchestraHit};              // 120

//                 gain  pan    tone  end   sweep  decay  lvl   2nd    lvl   noise    q    decay  lvl   metal   decay  lvl choke
constexpr DrumTone kKick{1.0f, 0.0f, 165, 47, 0.028f, 0.32f, 1.0f, 0, 0, 2600, 0.7f, 0.012f, 0.35f, 0, 0, 0, 0};
constexpr DrumTone kRim{0.5f, -0.2f, 1650, 1600, 0.01f, 0.03f, 0.7f, 520, 0.5f, 3000, 1.5f, 0.015f, 0.5f, 0, 0, 0, 0};
constexpr DrumTone kClap{0.6f, 0.1f, 0, 0, 0.01f, 0.01f, 0, 0, 0, 1500, 1.3f, 0.14f, 1.6f, 0, 0, 0, 0};
constexpr DrumTone kCowbell{0.4f, 0.2f, 562, 562, 0.01f, 0.18f, 0.7f, 845, 0.7f, 3000, 1.0f, 0.01f, 0.2f, 0, 0, 0, 0};
constexpr DrumTone kShaker{0.3f, -0.3f, 0, 0, 0.01f, 0.01f, 0, 0, 0, 6500, 0.8f, 0.05f, 1.0f, 0, 0, 0, 0};
constexpr DrumTone kTriangle{0.22f, 0.35f, 4100, 4100, 0.01f, 1.4f, 0.6f, 6150, 0.6f, 9000, 0, 0.02f, 0.3f, 1870, 0.9f, 0.35f, 2};
constexpr DrumTone kTriangleMute{0.22f, 0.35f, 4100, 4100, 0.01f, 0.07f, 0.6f, 6150, 0.6f, 9000, 0, 0.02f, 0.3f, 0, 0, 0, 2};
constexpr DrumTone kSlap{0.45f, 0.0f, 0, 0, 0.01f, 0.01f, 0, 0, 0, 2200, 0.8f, 0.05f, 1.6f, 0, 0, 0, 0};
constexpr DrumTone kToms[6] = {{0.75f, -0.4f, 125, 78, 0.05f, 0.4f, 1.0f, 0, 0, 1200, 0.7f, 0.03f, 0.25f, 0, 0, 0, 0},
                               {0.75f, -0.3f, 148, 94, 0.05f, 0.38f, 1.0f, 0, 0, 1300, 0.7f, 0.03f, 0.25f, 0, 0, 0, 0},
                               {0.75f, -0.15f, 176, 112, 0.045f, 0.36f, 1.0f, 0, 0, 1400, 0.7f, 0.03f, 0.25f, 0, 0, 0, 0},
                               {0.75f, 0.0f, 205, 132, 0.045f, 0.33f, 1.0f, 0, 0, 1500, 0.7f, 0.03f, 0.25f, 0, 0, 0, 0},
                               {0.72f, 0.15f, 238, 156, 0.04f, 0.3f, 1.0f, 0, 0, 1600, 0.7f, 0.03f, 0.25f, 0, 0, 0, 0},
                               {0.72f, 0.3f, 272, 182, 0.04f, 0.28f, 1.0f, 0, 0, 1700, 0.7f, 0.03f, 0.25f, 0, 0, 0, 0}};

// Modelled drums: gain, pan, model, ring, pitch, low cut.
DrumTone Modelled(float gain, float pan, const DrumModel& m, float ring = 1.0f, float pitch = 1.0f, float lowCut = 0.0f,
                  std::uint32_t choke = 0) {
  DrumTone d{};
  d.gain = gain;
  d.pan = pan;
  d.toneDecay = d.noiseDecay = d.metalDecay = d.sweep = 0.01f;
  d.choke = choke;
  d.model = &m;
  d.ring = ring;
  d.pitch = pitch;
  d.lowCutHz = lowCut;
  return d;
}
struct Kit {
  DrumTone snare = Modelled(0.394f, 0.05f, instrument::kSnareHit), softSnare = Modelled(0.464f, 0.05f, instrument::kSnareSoftHit, 0.9f, 1.05f);
  DrumTone closedHat = Modelled(0.106f, 0.3f, instrument::kCrashHit, 0.035f, 1.12f, 3500.0f, 1);
  DrumTone pedalHat = Modelled(0.067f, 0.3f, instrument::kCrashHit, 0.05f, 1.0f, 3000.0f, 1);
  DrumTone openHat = Modelled(0.116f, 0.3f, instrument::kCrashHit, 0.25f, 1.12f, 3000.0f, 1);
  DrumTone crash = Modelled(0.241f, -0.35f, instrument::kCrashHit, 1.0f, 1.0f, 250.0f), crash2 = Modelled(0.228f, 0.4f, instrument::kCrashHit, 0.85f, 1.13f, 300.0f);
  DrumTone ride = Modelled(0.097f, 0.4f, instrument::kRideHit, 0.4f, 1.0f, 400.0f), rideBell = Modelled(0.096f, 0.4f, instrument::kBellHit, 0.5f);
  DrumTone tambourine = Modelled(0.101f, 0.25f, instrument::kTambourineHit, 0.6f), sleigh = Modelled(0.083f, 0.2f, instrument::kSleighHit, 0.7f);
  DrumTone woodHigh = Modelled(0.164f, 0.25f, instrument::kClavesHit, 0.35f, 0.62f), woodLow = Modelled(0.159f, 0.15f, instrument::kClavesHit, 0.4f, 0.45f);
  DrumTone conga = Modelled(0.218f, -0.2f, instrument::kCongaHit, 0.7f, 1.25f), congaLow = Modelled(0.281f, -0.25f, instrument::kTumbaHit, 0.8f);
  DrumTone bassDrum = Modelled(0.353f, 0.0f, instrument::kBassdrumHit);
};
const Kit& TheKit() {
  static const Kit kit;  // built with the tones
  return kit;
}

const Zone& ZoneFor(const Patch& p, std::uint32_t key) noexcept {
  std::uint32_t i = 0;
  while (i < 3u && key > p.zones[i].lastKey) ++i;
  return p.zones[i];
}

}  // namespace

const PlayedModel* PlayedFor(const Patch& p, std::uint32_t key) noexcept { return ZoneFor(p, key).played; }
const StruckModel* StruckFor(const Patch& p, std::uint32_t key) noexcept { return ZoneFor(p, key).struck; }

const Patch& PatchFor(std::uint32_t program) noexcept {
  static const Bank bank;  // built on the first player's initialisation, never while rendering
  return bank.tone[kPrograms[program & 127u]];
}

const DrumTone& DrumFor(std::uint32_t key) noexcept {
  const Kit& kit = TheKit();
  switch (key) {
    case 35: return kit.bassDrum;
    case 36: return kKick;
    case 37: return kRim;
    case 38: return kit.snare;
    case 39: return kClap;
    case 40: return kit.softSnare;
    case 41: return kToms[0];
    case 43: return kToms[1];
    case 45: return kToms[2];
    case 47: return kToms[3];
    case 48: return kToms[4];
    case 50: return kToms[5];
    case 42: return kit.closedHat;
    case 44: return kit.pedalHat;
    case 46: return kit.openHat;
    case 49: return kit.crash;
    case 57: case 52: case 55: return kit.crash2;
    case 51: case 59: return kit.ride;
    case 53: return kit.rideBell;
    case 54: return kit.tambourine;
    case 56: return kCowbell;
    case 60: case 62: case 63: case 65: return kit.conga;
    case 61: case 64: case 66: return kit.congaLow;
    case 67: case 76: case 75: return kit.woodHigh;
    case 68: case 77: return kit.woodLow;
    case 69: case 70: case 82: return kShaker;
    case 73: case 74: return kSlap;
    case 80: return kTriangleMute;
    case 81: return kTriangle;
    case 83: case 84: return kit.sleigh;
    default: return key < 60u ? kSlap : kit.woodHigh;
  }
}

}  // namespace snd::music::score
