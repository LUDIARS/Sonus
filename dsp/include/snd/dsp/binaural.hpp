// Parametric binaural renderer (spec 3.4, FINAL F8 / seam S10): one mono input
// (a weighted mix of several channels), two ears out, direction and distance as
// parameters. No HRTF set and no code from a library.
//
// The structure follows public textbook models: the Woodworth ITD on the
// lateral angle, a first-order head-shadow shelf per ear with an
// incidence-dependent zero, a first-order rear shelf, a short pinna-echo FIR,
// and a broadband near-field ILD. The head-shadow form (1.05 + 0.95 cos(1.2
// theta), minimum at 150 deg) and the pinna-echo structure follow the published
// structural model of Brown & Duda (1998) as secondary sources describe it.
// Where the constants come from: the values came from the WP-04 brief. The
// pinna-echo coefficients (kPinnaRho, kPinnaA and kPinnaB in samples at
// 44.1 kHz, and kPinnaD = 0.85 / 0.35) appear to be the Brown & Duda (1998)
// pinna-model values as a secondary source reproduces them: two of the five
// rows were compared there, the original paper was not checked, and no Structor
// review record exists for them. The owner decided on 2026-12-23 to keep these
// values, with the source stated (owner decision O18). The three numbers of the
// head-shadow form (kShadowAlphaBase / kShadowAlphaDepth / kShadowAlphaFreq =
// 1.05 / 0.95 / 1.2) are those of the published form credited above, as
// secondary sources describe it (the paper itself was not checked; no Structor
// review record); the owner decided on 2026-12-24 to treat them like O18: kept,
// with the origin stated (owner question O22). The head radius kHeadRadiusM
// (0.0875 m) and the speed of sound kBinauralSoundSpeed (343 m/s) are commonly
// used textbook figures (the head radius is the average the public head models
// use), not values Sonus chose; the pole 2c / a and the Woodworth ITD are the
// public models' forms credited above. No paper was read for any of these; the
// task's records name no other outside source (not checked independently). The
// other constants are Sonus-defined. All of them are tuning values (FINAL O10):
// change them only together with the analytic tests in dsp/test/binaural_test.cpp.
//
// Deliberately NOT modelled: individual HRTFs, concha / ear-canal resonance,
// shoulder and torso reflection, room reflections, frequency-dependent ITD,
// near-field parallax, head tracking, headphone equalisation.
//
// Signal flow (binaural.cpp):
//   m = sum_c weights[c] in[c]  -> pinna FIR (quality 1) -> rear shelf -> ring
//   per ear: 3rd-order Lagrange fractional delay -> head shadow -> x gain x g(i)
//   -> accumulated into out[ear].
// Coordinates: listener-local unit vector, x right, y up, z forward.
// Ear index 0 = left, 1 = right.
//
// RT: BinauralProcess, BinauralReset and ComputeBinauralParams never allocate,
// lock, log or do IO. Scalar code only, no FMA contraction assumed: the SIMD and
// the scalar test builds produce identical results.
#ifndef SND_DSP_BINAURAL_HPP
#define SND_DSP_BINAURAL_HPP

#include <cstddef>
#include <cstdint>

namespace snd::dsp {

// ---- Constants (where they come from: see the top of this file) ----
inline constexpr double kHeadRadiusM = 0.0875;       // head radius a (m)
inline constexpr double kBinauralSoundSpeed = 343.0;  // c (m/s); fixed, independent of Config.speed_of_sound
// Woodworth ITD at 90 deg: (a / c)(pi / 2 + 1) = 6.558e-4 s (31.5 frames at 48 kHz).
inline constexpr double kMaxItdSeconds =
    kHeadRadiusM / kBinauralSoundSpeed * (3.14159265358979323846 / 2.0 + 1.0);
inline constexpr float kBaseDelayFrames = 1.0f;  // common delay of both ears (keeps the interpolator causal)
// Head-shadow pole beta = 2c / a = 7840 rad/s (about 1248 Hz).
inline constexpr double kShadowPoleRad = 2.0 * kBinauralSoundSpeed / kHeadRadiusM;
inline constexpr double kRearPoleHz = 5000.0;   // rear-shelf pole
inline constexpr double kRearShelfMin = 0.5;    // HF gain straight behind (-6 dB)
inline constexpr double kPinnaDepth = 0.5;      // scale of the pinna echo coefficients
inline constexpr double kMaxPinnaSeconds = 4.5e-4;  // clamp of the pinna delays
inline constexpr double kNearFieldRefM = 1.0;   // near-field ILD starts below this distance
inline constexpr double kNearFieldMinM = 0.175;  // ... and is full at 2a
inline constexpr double kNearFieldMaxDb = 6.0;  // broadband ILD at d = 2a, fully lateral
inline constexpr float kEarGain = 0.70710678f;  // equal power with the constant-power centre pan
inline constexpr float kMaxDelaySlew = 0.02f;   // max delay change in frames per frame (+-2 % pitch)
// Fractional delays use 3rd-order Lagrange interpolation (taps at base .. base + 3, base = max(0, floor(D) - 1)).
// Property of that interpolator, kept on purpose: it is flat only at integer delays, so the far (delayed)
// ear loses high frequencies depending on its fractional delay, i.e. on the azimuth. Worst case over the
// lateral angle at 16 kHz (analytic, confirmed by measurement): -4.6 dB at 44.1 kHz, -3.2 dB at 48 kHz,
// -0.2 dB at 96 kHz (-0.7 / -3.2 / -0.03 dB at 90 deg). A slowly moving lateral source therefore shows up to
// about 3 dB (48 kHz) of level variation at 16 kHz on the far ear. The near ear's delay is the integer
// kBaseDelayFrames and stays flat.
// Head shadow alpha(theta_e) = kShadowAlphaBase + kShadowAlphaDepth cos(kShadowAlphaFreq theta_e),
// normalised to alpha(pi / 2) (frontal incidence: flat), then clamped to [kShadowAlphaMin, kShadowAlphaMax]
// (a guard only: the model's own range is [0.132, 2.644]).
inline constexpr double kShadowAlphaBase = 1.05;
inline constexpr double kShadowAlphaDepth = 0.95;
inline constexpr double kShadowAlphaFreq = 1.2;
inline constexpr double kShadowAlphaMin = 0.05;
inline constexpr double kShadowAlphaMax = 3.0;
// Highest prewarped pole, as a fraction of pi * rate (bilinear guard: the 5 kHz rear pole is above
// Nyquist at 8 kHz; there it sits at 0.45 rate instead).
inline constexpr double kMaxPoleFraction = 0.9;

// Pinna echoes (quality 1): p(t) = x(t) + kPinnaDepth sum_n rho_n x(t - tau_n),
// tau_n = min(kMaxPinnaSeconds, (A_n cos(theta' / 2) sin(D_n (pi / 2 - phi)) + B_n) / 44100) s.
inline constexpr unsigned kBinauralPinnaTaps = 5;
inline constexpr double kPinnaRho[kBinauralPinnaTaps] = {0.5, -1.0, 0.5, -0.25, 0.25};
inline constexpr double kPinnaA[kBinauralPinnaTaps] = {1.0, 5.0, 5.0, 5.0, 5.0};
inline constexpr double kPinnaB[kBinauralPinnaTaps] = {2.0, 4.0, 7.0, 11.0, 13.0};
inline constexpr double kPinnaD[kBinauralPinnaTaps] = {0.85, 0.35, 0.35, 0.35, 0.35};
inline constexpr double kPinnaTimeBase = 44100.0;  // A_n, B_n are in units of 1 / 44100 s

inline constexpr std::uint32_t kBinauralQualityBasic = 0;  // ITD, head shadow, rear shelf, near field
inline constexpr std::uint32_t kBinauralQualityPinna = 1;  // + pinna echoes

// Per system, fixed at create.
struct BinauralDesign {
  std::uint32_t sampleRate, quality, ringFrames, reserved;
  float shadowK, shadowA1, rearK, rearA1;  // bilinear K and pole coefficient a1 of the two shelves
};
// Listener-local direction (normalised here; zero / non-finite = front) and distance in m.
struct BinauralDirection {
  float x, y, z, distance;
};
// delay in frames (includes kBaseDelayFrames); head shadow y = b0 s + b1 s1 - a1 y1; gain includes kEarGain.
struct BinauralEar {
  float delay, b0, b1, gain;
};
struct BinauralParams {
  BinauralEar ear[2];  // [0] left, [1] right
  float rearB0, rearB1;
  float pinnaDelay[kBinauralPinnaTaps];  // frames; 0 and unused at quality 0
};

// quality: 0 = basic, 1 = pinna (other values are treated as 1).
void BinauralDesignInit(BinauralDesign* d, std::uint32_t sampleRate, std::uint32_t quality) noexcept;
// Pure. (x -> -x) swaps ear[0] and ear[1] bit-exactly. Distance: NaN = 1 m, negative = 0.
void ComputeBinauralParams(const BinauralDesign& d, const BinauralDirection& dir, BinauralParams* out) noexcept;
// Ring length of BinauralDesignInit (power of two).
std::uint32_t BinauralRingFrames(std::uint32_t sampleRate) noexcept;
// --- State: caller memory, 64-byte aligned. The state holds no pointers (offsets from its own start only),
// so between calls it may be moved with memcpy to another 64-byte aligned block of the same size; the
// pointer passed to BinauralProcess / BinauralCurrentParams must be where the state currently lives. ---
std::size_t BinauralStateBytes(std::uint32_t sampleRate) noexcept;  // multiple of 64
// Zeroes the state and sets the current params to p (no ramp). Writes every byte of
// [state, state + bytes) (the memory may be dirty). With bytes < BinauralStateBytes the state is
// marked unusable and BinauralProcess adds nothing.
void BinauralReset(void* state, std::size_t bytes, const BinauralDesign& d, const BinauralParams& p) noexcept;
// out[0][i] += g(i) * left(i), out[1][i] += g(i) * right(i), i < frames; g ramps gainStart -> gainEnd
// (D-26). Every parameter ramps from the state's current value to `target`; the delay targets are
// first clamped to current +- kMaxDelaySlew * frames. in: inChannels buffers mixed with `weights`
// (nullptr weights = 1 each). lastOut (may be nullptr): the values added at the final frame.
// A non-finite recursive state at the end of the call resets the filters and rings to zero (that
// call's output is not repaired). Non-finite target fields keep the current value.
void BinauralProcess(void* state, const BinauralDesign& d, const float* const* in, const float* weights,
                     std::uint32_t inChannels, float* const* out, std::uint32_t frames,
                     const BinauralParams& target, float gainStart, float gainEnd, float lastOut[2]) noexcept;
// The current (reached) parameters of a state (tests, diagnostics). false for an unusable state.
bool BinauralCurrentParams(const void* state, BinauralParams* out) noexcept;

}  // namespace snd::dsp

#endif  // SND_DSP_BINAURAL_HPP
