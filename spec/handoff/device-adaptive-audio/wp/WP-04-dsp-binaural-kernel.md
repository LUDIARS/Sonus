# WP-04 — dsp: parametric binaural kernel

Read `FINAL.md` first (F8, §2 seam S10, §3 checklist). Entry: branch with WP-01 (no contract symbol is needed; the kernel takes
`quality` as a plain `std::uint32_t`, 0 = basic, 1 = pinna). File-disjoint from WP-02 / WP-03 / WP-05.
Line numbers were read at 979a121: re-check.

## Goal

A data-free, self-contained binaural renderer in the dsp module (spec 3.4): one mono (weighted multi-channel) input, two ears out,
direction and distance as parameters, click-free under motion, RT-safe, bit-identical between the SIMD and the scalar test builds.
No HRTF data set, no third-party code, no new dependency. It is **not** an `IDspEffect` and **not** a standard `EffectKind`
(`EffectKind::Count` stays 15, dsp/include/snd/dsp/effects.hpp:124-140): core calls it directly (WP-06).

## Owned files

New: `dsp/include/snd/dsp/binaural.hpp`, `dsp/src/binaural.cpp`, `dsp/test/binaural_test.cpp`,
goldens `dsp/test/golden/binaural_{front,right90,rear,up45,sweep}.sndg`.
Modified: `dsp/include/snd/dsp/pan.hpp`, `dsp/src/pan.cpp` (one accessor), `dsp/CMakeLists.txt` (:3-17, append the source),
`dsp/test/CMakeLists.txt` (:1-21, add the test to `SND_DSP_TEST_SOURCES`), `praesidium.json` (your units).
Must NOT touch: `dsp/include/snd/dsp/effects.hpp`, `dsp/src/effects.cpp`, any existing golden, anything outside `dsp/`.
(`dsp/test/indep_binaural_test.cpp` is reserved for the independent tester.)

## Design

### API (`binaural.hpp`, `namespace snd::dsp`)

```cpp
inline constexpr unsigned kBinauralPinnaTaps = 5;
struct BinauralDesign {           // per system: fixed at create
  std::uint32_t sampleRate, quality, ringFrames, reserved;
  float shadowK, shadowA1, rearK, rearA1;
};
struct BinauralDirection { float x, y, z, distance; };   // listener-local unit vector: x right, y up, z forward; distance in m
struct BinauralEar { float delay, b0, b1, gain; };       // delay in frames, includes kBaseDelayFrames
struct BinauralParams {
  BinauralEar ear[2];                                    // [0] left, [1] right
  float rearB0, rearB1;
  float pinnaDelay[kBinauralPinnaTaps];                  // frames; unused at quality 0
};
void BinauralDesignInit(BinauralDesign* d, std::uint32_t sampleRate, std::uint32_t quality) noexcept;
// Pure. (x -> -x) swaps ear[0] and ear[1] bit-exactly.
void ComputeBinauralParams(const BinauralDesign& d, const BinauralDirection& dir, BinauralParams* out) noexcept;
std::size_t BinauralStateBytes(std::uint32_t sampleRate) noexcept;   // multiple of 64
// Zeroes the state and sets the current params to p (no ramp). Writes every byte (the memory may be dirty).
void BinauralReset(void* state, std::size_t bytes, const BinauralDesign& d, const BinauralParams& p) noexcept;
// out[0][i] += g(i) * left(i), out[1][i] += g(i) * right(i), i < frames. g ramps gainStart -> gainEnd; every parameter
// ramps from the state's current value to `target` (delays slew-limited). in: inChannels buffers mixed with `weights`.
// lastOut: the values added at the final frame (for core's late-chunk tail). RT-safe: no allocation, lock, IO, log.
// A non-finite recursive state at the end of the call is reset to zero (that call's output is not repaired).
void BinauralProcess(void* state, const BinauralDesign& d, const float* const* in, const float* weights,
                     std::uint32_t inChannels, float* const* out, std::uint32_t frames,
                     const BinauralParams& target, float gainStart, float gainEnd, float lastOut[2]) noexcept;
```
`pan.hpp` / `pan.cpp`: `bool SpeakerAzimuth(SpeakerLayout layout, std::uint32_t channel, float* radians) noexcept;` — reads the
existing table `kLayouts` (dsp/src/pan.cpp:23-29: Quad ±45 / ±135; 5.1 ±30, 0, ±110; 7.1 ±30, 0, ±150, ±90; positive = right),
returns false for the LFE channel and for a channel outside the layout.

### Constants (in `binaural.hpp`; these are **Sonus-defined** values — say so in the header comment)

| Constant | Value | Meaning |
| --- | --- | --- |
| `kHeadRadiusM` | 0.0875 | head radius a |
| `kBinauralSoundSpeed` | 343.0 | c in m/s; a constant (does not follow `Config.speed_of_sound`, which tunes Doppler only) |
| `kMaxItdSeconds` | (a/c)(π/2 + 1) = 6.558e-4 | Woodworth at 90° (31.5 frames at 48 kHz) |
| `kBaseDelayFrames` | 1 | common delay of both ears; keeps the interpolator causal |
| `kShadowPoleRad` | β = 2c/a = 7840 rad/s (≈ 1248 Hz) | head-shadow pole |
| `kRearPoleHz` | 5000 | rear-shelf pole |
| `kRearShelfMin` | 0.5 | HF gain straight behind (−6 dB) |
| `kPinnaDepth` | 0.5 | scale of the pinna echo coefficients |
| `kMaxPinnaSeconds` | 4.5e-4 | clamp of the pinna delays |
| `kNearFieldRefM` / `kNearFieldMinM` | 1.0 / 0.175 | near-field ILD range (2a) |
| `kNearFieldMaxDb` | 6.0 | broadband ILD at d = 2a, fully lateral |
| `kEarGain` | 0.70710678 | equal power with the constant-power pan |
| `kMaxDelaySlew` | 0.02 | max delay change in frames per frame (±2 % pitch) |

### Model (`ComputeBinauralParams`; inputs x, y, z, d)

1. **Inside-head guard**: `k = min(1, d / a)`, `xl = x·k` (lateral cues fade to the median plane inside the head; a non-finite or
   zero-length direction is treated as front, `x = 0, y = 0, z = 1`).
2. **ITD (Woodworth on the lateral angle)**: `θl = asin(clamp(|xl|, 0, 1))`; `ITD = (a/c)(θl + sin θl)` seconds. Far ear (left when
   `xl > 0`): `delay = kBaseDelayFrames + ITD·rate`; near ear: `delay = kBaseDelayFrames`. `xl == 0` gives equal delays, so L == R
   exactly. Using the lateral angle (not the azimuth) keeps elevated and rear sources on their cone of confusion and never wraps.
3. **Head shadow per ear (frequency-dependent ILD)**: ear incidence angle `θe = acos(clamp(±xl, −1, 1))` (+ right ear, − left).
   `α(θe) = 1.05 + 0.95·cos(1.2·θe)` (minimum 0.1 at 150°); free-field normalisation to frontal incidence
   `αn = clamp(α(θe) / α(π/2), 0.05, 3.0)`, `α(π/2) = 0.75644` — a frontal source is spectrally flat like the pan path. The
   model's own range is αn ∈ [0.132, 2.644] (θe = 150° / 0°), so the clamp never acts on a finite direction; it is only a
   guard. (Do not clamp at 2.0: that would cap the near ear at +6.0 dB and the 6 kHz ILD at 13.6 dB.)
   Analog `H(s) = (αn·s + β)/(s + β)`; bilinear with the pole prewarped: `K = β / tan(β / (2·rate))`,
   `b0 = (αn·K + β)/(K + β)`, `b1 = (β − αn·K)/(K + β)`, `a1 = (β − K)/(K + β)`; `y = b0·s + b1·s1 − a1·y1`.
   (DC gain 1, Nyquist gain αn.) Only b0 / b1 depend on direction; a1 is per rate (`shadowK`, `shadowA1` in the design), so linear
   interpolation of b0 / b1 is always stable. Result at 90°: near ear αn = 2.644 (+8.45 dB), far ear αn = 0.372 (−8.59 dB) at
   Nyquist, 0 dB at DC; a first-order shelf gets there slowly: at 48 kHz the near / far ears are +0.60 / −0.09 dB at 200 Hz
   (ILD 0.70 dB) and +8.30 / −7.68 dB at 6 kHz (ILD 15.98 dB; 16.00 at 44.1 kHz, 15.90 at 96 kHz). The 1.05 / 0.95 / 150° form
   follows the published structural model (Brown & Duda 1998) as far as it could be checked from secondary sources: **record it
   as Sonus-defined**; do not claim agreement with the paper.
4. **Rear shelf (front / back cue, both ears)**: `αr = 1 − (1 − kRearShelfMin)·max(0, −z)`; same first-order structure with pole
   `2π·kRearPoleHz` (`rearK`, `rearA1`), coefficients `rearB0`, `rearB1`. Straight behind (αr = 0.5) the −6 dB is the Nyquist
   limit; with the 5 kHz pole the response at 48 kHz is −0.01 dB at 300 Hz, −2.04 dB at 5 kHz, −4.29 dB at 10 kHz, −5.56 dB at
   16 kHz (−4.35 dB at 10 kHz at 44.1 kHz, −4.05 dB at 96 kHz). The constants stay as listed (tuned later by listening, FINAL
   O10); the tests assert this analytic response, not round numbers.
5. **Pinna echoes (quality 1 only; elevation cue, both ears)**: `θ' = atan2(xl, |z|)`, `φ = asin(clamp(y, −1, 1))`;
   `p(t) = x(t) + kPinnaDepth·Σ ρn·x(t − τn)`, `τn = min(kMaxPinnaSeconds, (An·cos(θ'/2)·sin(Dn·(π/2 − φ)) + Bn) / 44100)` seconds,
   stored as frames in `pinnaDelay[n]`:

   | n | ρn | An | Bn | Dn |
   | --- | --- | --- | --- | --- |
   | 1 | 0.5 | 1 | 2 | 0.85 |
   | 2 | −1.0 | 5 | 4 | 0.35 |
   | 3 | 0.5 | 5 | 7 | 0.35 |
   | 4 | −0.25 | 5 | 11 | 0.35 |
   | 5 | 0.25 | 5 | 13 | 0.35 |

   Sonus-defined values (structure after the same model). Tests check structure (the notch moves with elevation, L/R symmetry), not
   literature values.
6. **Near-field ILD (d < 1 m, broadband)**: `ILD = kNearFieldMaxDb·|xl|·clamp((1/d − 1)/(1/kNearFieldMinM − 1), 0, 1)` dB; near ear
   `gain = 10^(+ILD/40)`, far ear `10^(−ILD/40)`. Distance loudness is not applied here (core's distance gain does it).
7. **Output gain**: both ears × `kEarGain` (folded into `BinauralEar::gain`). Front: L = R = 0.707 at DC, as the constant-power centre
   pan (dsp/include/snd/dsp/pan.hpp:40); fully lateral: power 1. Pan <-> binaural crossfades are therefore level-neutral at low
   frequencies.

Deliberately not modelled (list them in the header comment): individual HRTFs, concha / ear-canal resonance, shoulder and torso
reflection, room reflections, frequency-dependent ITD, near-field parallax, head tracking, headphone equalisation.

### Signal flow and state (`binaural.cpp`)

`m = Σc weights[c]·in[c]` -> [pinna FIR reading ring P] -> [rear shelf] -> ring I -> per ear: fractional-delay tap at `delay_e` ->
head shadow e -> × `gain_e` × `g(i)` -> accumulate into `out`.

- Rings: `R = NextPow2(ceil(rate·(kMaxItdSeconds + kMaxPinnaSeconds)) + kBaseDelayFrames + 4)` frames each (48 kHz: 64; 192 kHz:
  256). `BinauralStateBytes = RoundUp64(2·R·sizeof(float) + header)`; header = write index, filter states (rear 2, shadow 2×2),
  the current `BinauralParams` (48 kHz: 640 bytes). Build the layout with `detail::Carver` (dsp/src/detail.hpp:46-66): offsets only,
  position independent. Rings hold input samples only.
- Fractional delay: **3rd-order Lagrange** (new; the existing `detail::ReadFrac` is linear, dsp/src/detail.hpp:110-119). For delay
  D >= 1 (D = 0 is the sample just written): `base = floor(D) − 1`, `u = D − base` ∈ [1, 2), taps at base .. base+3:
  `h0 = −(u−1)(u−2)(u−3)/6, h1 = u(u−2)(u−3)/2, h2 = −u(u−1)(u−3)/2, h3 = u(u−1)(u−2)/6`. Worst case u = 1.5: |H| = 0.884 at fs/4.
- Parameter smoothing: every parameter is interpolated per sample from the state's current value to the block-end target with
  `start + (end − start)·i/n` (the D-26 convention, dsp/include/snd/dsp/kernels.hpp:8-9). The delay target is first clamped to
  `current ± kMaxDelaySlew·frames`, so a teleport across the head glides (about 64 ms at 48 kHz) instead of clicking. After the call
  the current values equal what was reached.
- Recursive states are flushed per block with `detail::FlushState` (dsp/src/detail.hpp:37); do not rely on FTZ.
- Scalar loop only (compiled with `-ffp-contract=off`): results are bit-identical in `dsp_test` and `dsp_test_scalar`, which share
  goldens (dsp/test/CMakeLists.txt:24-35). `std::` maths only, explicit casts on every narrowing, no GNU builtins (MSVC `/W4 /WX`).
- Keep functions short (Praesidium analyses each file under a 120 s limit): params computation, per-ear loop, pinna stage and
  reset as separate functions.

## Steps

1. Header + constants + `BinauralDesignInit` + `ComputeBinauralParams` with the pure parameter tests.
2. State layout, `BinauralReset`, `BinauralProcess` (basic quality), measurement tests.
3. Pinna stage, moving-source smoothing, non-finite recovery.
4. `SpeakerAzimuth`.
5. Goldens: `SND_UPDATE_GOLDEN=1 ./build/dsp/test/dsp_test` (then confirm `dsp_test_scalar` passes against the same files), commit them.
6. Cost notes from the Release build. 7. `praesidium.json`.

## Implementer tests (`dsp/test/binaural_test.cpp`; runs in `dsp_test` and `dsp_test_scalar`)

| Test | Assertion |
| --- | --- |
| `Binaural.ParamsItdIsWoodworth` | for `xl = sin θ`, θ ∈ {0°, 15°, …, 90°}: `ear[far].delay − ear[near].delay == (a/c)(θ + sin θ)·rate` within 1e-4 frames at 22050, 44100, 48000, 96000, 192000 |
| `Binaural.MeasuredItd` | band-limited click at 90°, 45°, 30°: cross-correlation peak of L / R (parabolic interpolation) = ITD ± 0.02 ms; the right ear leads for x > 0 |
| `Binaural.IldIsFrequencyDependent` | static source at 90°, quality 0, at 44.1 / 48 / 96 kHz: each ear's measured magnitude (`dsptest::ToneAmplitude`, dsp/test/dsp_test_util.hpp:71-120) matches the analytic \|H(e^jω)\| within 0.2 dB from 100 Hz to 16 kHz. The test computes the expected value itself from the brief's formulas (αn, `K = β/tan(β/2fs)`, b0, b1, a1; shadow × rear × gains) — a helper in the test file, not a call into `binaural.cpp`. Sanity pins at 48 kHz: ILD at 200 Hz = 0.70 ± 0.2 dB (< 1 dB), ILD at 6 kHz = 15.98 ± 0.3 dB, near-ear gain at 6 kHz relative to `kEarGain` = +8.30 ± 0.3 dB (this fails if αn is clamped at 2.0) |
| `Binaural.SymmetryBitExact` | params(x) and params(−x) swap ears exactly; processed outputs swap bit-exactly for seeded random directions |
| `Binaural.MedianPlaneIsMonoExact` | x = 0, any y / z (front, back, up, down): L == R bit-exactly |
| `Binaural.PowerMatchesPanAtLowFrequency` | 150 Hz tone, azimuth in 15° steps: L² + R² within ±0.5 dB of the constant-power pan |
| `Binaural.RearShelf` | z = −1 vs z = +1 (x = 0), quality 0, at 44.1 / 48 / 96 kHz: the level difference on both ears equals the analytic shelf (αr = 0.5, pole 5 kHz, same helper) within 0.2 dB at 300 Hz, 5 kHz, 10 kHz and 16 kHz. Sanity pins at 48 kHz: −4.29 ± 0.3 dB at 10 kHz, less than 0.1 dB at 300 Hz, and the difference grows monotonically with frequency toward −6 dB |
| `Binaural.PinnaMovesWithElevation` | quality 1, front: the deepest notch in 4..16 kHz rises monotonically from φ = −30° to +60° (15° steps); quality 0: response independent of y |
| `Binaural.NearField` | at 90°: (ILD at d = 0.2 m) − (ILD at d = 2 m), measured at 200 Hz and at 6 kHz (the near-field term is broadband and adds to the head shadow) = `kNearFieldMaxDb·(1/0.2 − 1)/(1/0.175 − 1)` = 5.09 ± 0.1 dB; d >= 1 m: no difference; d < a: lateral cues scale by d/a; d = 0 equals x = 0 exactly |
| `Binaural.MovingSourceHasNoClicks` | noise and a 1 kHz sine, 360° sweep in 2 s with 256-frame blocks, and a teleport front -> +90° -> −90°: no sample step above 1.5 × the static-reference maximum (sine); energy above 18 kHz of the moving noise <= static + 3 dB; the delay never moves faster than `kMaxDelaySlew` |
| `Binaural.BlockSplitInvariance` | constant params: block splits {256, 100, 1, 155, 512} bit-identical (pattern dsp/test/effects_test.cpp:148-173); ramped params: difference < 2e-4 |
| `Binaural.GainRampMatchesMixGainRamp` | constant params, one ear: output equals `MixGainRamp` of the filtered signal within 1e-6 |
| `Binaural.SilenceClearsState` | after the input stops the output is exactly 0 after `ringFrames + 64` frames, no denormals (`HasDenormal`, kernels.hpp:163-164), with FTZ off |
| `Binaural.NonFiniteInputRecovers` | a NaN burst then finite input: output finite after one block and equal to a fresh state after `ringFrames` |
| `Binaural.ResetOnDirtyMemory` | reset on 0xFF-filled memory (`AlignedMem`, dsp_test_util.hpp:18-44) behaves as on zeroed memory |
| `Binaural.StateBytes` | multiple of 64; the process never writes outside it (guard bytes) at every rate up to 192 kHz |
| `Binaural.LagrangeResponse` | delay 1.5: |H(fs/4)| = 0.884 ± 0.001; integer delays are exact copies |
| `Binaural.DegenerateDirection` | (0,0,0), NaN components, non-unit vectors: finite params, treated as front / normalised |
| `Binaural.RtSafe` | `BinauralProcess`, `BinauralReset`, `ComputeBinauralParams` inside `SND_RT_SCOPE()` (pattern effects_test.cpp:46-50) |
| `Binaural.Golden` | `SND_CHECK_GOLDEN` for the five goldens (front, right 90°, rear, up 45°, sweep), tolerance maxAbs 2e-4, maxRms 2e-5 (as effects_test.cpp:190-193) |
| `Binaural.SpeakerAzimuth` | equals the pan.cpp table for Quad / 5.1 / 7.1; false for LFE and out-of-range channels |
| `Binaural.Cost` | modelled on `Convolution.Cost` (dsp/test/convolution_test.cpp:500-552): 400 blocks under NDEBUG else 40; `Note` mean and worst µs per voice-block for quality 0 / 1, mono / stereo input, % of a 256-frame block at 48 kHz (5333 µs), `simd::kPathName`, state bytes. No assertion |

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 -R '^dsp' --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 -R '^dsp' --output-on-failure
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-rel && ctest --test-dir build-rel -R '^dsp_test' -V | grep -i binaural
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- `dsp_test` and `dsp_test_scalar` pass with every `Binaural.*` test, on gcc and clang (goldens created by gcc must pass under clang
  within the tolerance; if not, report the difference instead of loosening the tolerance).
- Every pre-existing dsp test and golden is unchanged (`git status dsp/test/golden` shows only the five new files).
- Praesidium `passed` (FINAL §3, F19). Step 0: register the pre-existing `dsp/src/pan.cpp` (362 lines) before you edit it and
  fix whatever the first analysis finds in its own commit. Then `dsp/src/binaural.cpp`, `dsp/test/binaural_test.cpp` (includes /
  defines copied from the `dsp/src/fx_reverb.cpp` unit; tests as an existing dsp test unit).

## Report back

Exact `BinauralStateBytes` at 44.1 / 48 / 96 / 192 kHz; `Binaural.Cost` numbers (machine, compiler, build type, SIMD path); the
measured ITD / ILD table; any constant you changed and why; which statements about the literature you could verify (default: none —
"Sonus-defined"); Praesidium line.

## Attack surface for the independent tester (`dsp/test/indep_binaural_test.cpp`)

- Rates 8 kHz .. 192 kHz and block sizes 1 .. 4096: ring bounds, no write outside `BinauralStateBytes`.
- Direction exactly behind with float noise in x (no ear flip, symmetry), exactly overhead, inside the head, d = 0, d = 1e9.
- Parameter targets that jump every block (random directions): output bounded, no NaN, slew limit respected.
- Gain ramps 0 -> 1 -> 0 around resets: no step at the reset block when gainStart == 0.
- Analytic checks independent of the implementation: recompute Woodworth ITD and the shelf magnitudes from this brief
  (reference values at 48 kHz, computed outside the code: ILD 0.70 dB at 200 Hz and 15.98 dB at 6 kHz at 90°; rear shelf
  −2.04 / −4.29 / −5.56 dB at 5 / 10 / 16 kHz).
- Scalar vs SIMD build: bit-identical outputs for the same inputs.
- Mono-compatibility statement: median plane L == R; lateral sources comb in a mono sum (measure and report the notch — this is
  expected physics, and the reason core never enables binaural on a mono device).
