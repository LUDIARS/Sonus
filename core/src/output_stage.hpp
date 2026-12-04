// The runtime-owned output stage (device-adaptive audio WP-07 §5; D-230): a low cut + dynamics on the
// mixed output for built-in speakers and televisions, run once per block in the output chain
// (output_chain.cpp) after the binaural virtualiser and before AnalysisMixOutput.
//
// One standard ParamEq and one Compressor for the render channels, no limiter (no look-ahead: zero
// added latency).
//
// The presets narrow the dynamics and reduce the low end; they do not raise the level (compressor
// makeup 0 dB). The stage runs after the game's own master limiter and has no look-ahead, so a makeup
// gain would reach an onset after quiet in full before the attack pulls the gain down and would
// create an over (0.99 in gave a 1.45 peak with +4 dB). A louder small-speaker sound is for the game
// to author, through a bank profile (snapshot) ahead of its own limiter.
// What remains is the EQ's own transient on a hard onset, before the compressor's attack acts: the
// low cut is a second-order Butterworth high-pass (Q 0.707, zeta = 1 / sqrt(2)), whose step response
// swings past zero by exp(-zeta pi / sqrt(1 - zeta^2)) = exp(-pi) = 4.32 % of the step. A tone below
// the cut-off that starts at its peak after silence is close to such a step, so the output can exceed
// the input peak by up to about 4.3 % (0.37 dB); measured 3.7 % (COMPACT_SPEAKER, 60 Hz at 0.1 from its
// peak; indep_core_output_stage_test). The low shelf only cuts and the compressor only lowers the gain.
// No ceiling is applied (owner decision).
//
// The memory is taken at create for every system (also mode OFF): a mode change or the tool's device
// preview can switch the stage on in any running game (FINAL §1.6).
//
// Mixing: out = dry + a (wet - dry), a = the amount ramp (0..1) evaluated per sample. A preset change
// while a > 0 goes through 0: down over F/2, parameters + EffectReset at the very frame where a
// reaches 0 (the block is processed in two parts), up over the rest, so it ends at now + F; an
// activation from 0 resets the effects first. With a = 0 at both ends of a block and no ramp pending
// the stage returns before touching any buffer: the output is bit-identical and costs nothing.
// It is never bypassed by LOD.
//
// Threads: InitOutputStage on the creating thread; the rest on the audio thread (principle 1: no
// allocation, lock, log or IO).
#ifndef SND_CORE_SRC_OUTPUT_STAGE_HPP
#define SND_CORE_SRC_OUTPUT_STAGE_HPP

#include <cstddef>
#include <cstdint>

#include "snd/core/core.hpp"
#include "snd/dsp/effects.hpp"
#include "snd/internal/common.hpp"

namespace snd::core {

using Impl = System::Impl;

struct OutputStagePriv {
  // create
  std::uint8_t* memory = nullptr;  // one DspPool block: eq state | compressor state | wet buffer
  std::size_t memoryBytes = 0;
  void* eq = nullptr;
  void* comp = nullptr;
  float* wet = nullptr;  // [outChannels * blockFrames]
  std::uint32_t channels = 0, frames = 0;
  // audio thread
  float eqParams[dsp::kMaxEffectParams]{};
  float compParams[dsp::kMaxEffectParams]{};
  std::uint32_t loaded = SND_OUTPUT_STAGE_OFF;  // preset whose parameters the effects hold
  TimedRamp amount{};                           // a, 0..1
  std::uint32_t pending = 0;                    // 1: ramping to 0 to change the preset
  std::uint32_t pendingPreset = SND_OUTPUT_STAGE_OFF;
  float pendingAmount = 0.0f;
  ClockSample pendingEnd = 0;       // the change's end: now + F at OutputStageSetTarget
  std::uint64_t processedRanges = 0;  // block parts the stage read or wrote (tests: 0 while off)
};

// Create: SND_ERR_OUT_OF_BUDGET when the allocation fails.
snd_result InitOutputStage(Impl& im) noexcept;
// Audio thread (UpdateOutputProfile): stage SND_OUTPUT_STAGE_* (INHERIT / OFF / unknown = off), amount
// 0..1, over `frames` frames from the current block start.
void OutputStageSetTarget(Impl& im, std::uint32_t stage, float amount, std::uint32_t frames) noexcept;
// Audio thread (output chain): processes rd.outBuf in place.
void OutputStageProcess(Impl& im) noexcept;
// The parameter values of a preset (COMPACT_SPEAKER / TELEVISION); false for any other value.
bool OutputStagePreset(std::uint32_t stage, float* eqParams, float* compParams) noexcept;

}  // namespace snd::core

#endif  // SND_CORE_SRC_OUTPUT_STAGE_HPP
