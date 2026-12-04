// Binaural hosting in core (device-adaptive audio WP-06; FINAL F7-F11, F18, seams S8 / S9).
//
// Two paths, fixed at create (BinauralPathOf):
//   VOICE        stereo render: per voice, the point share of the direct-path pan of the nearest N
//                voices is rendered by the dsp binaural kernel (snd/dsp/binaural.hpp) instead
//                (BinauralSelect / BinauralPrepareItem / BinauralPostProcess, from sys_render.cpp);
//   VIRTUALISER  4 / 6 / 8 channel render: the speaker bed is folded to L / R by one kernel per
//                positioned speaker (BinauralOutputStage, from the output chain, output_chain.cpp).
// The global mode weight G crosses between pan (0) and binaural (1) linearly; with G = 0 at both
// ends of a block nothing is touched (the render is bit-identical to a system without binaural).
//
// Known limits (kept by design, recorded in the review of 1bad6e2):
//  - Crossfade notch: during a pan <-> binaural ramp (and a thinning swap) the far ear sums the
//    undelayed pan share and the ITD-delayed binaural share, so tonal content between roughly 500 and
//    1500 Hz at lateral angles dips for the length of the ramp (1 kHz at 45 deg: about 18 dB below
//    the quieter end point; worst where the ITD is half a period). No click (core_binaural_test
//    CrossfadeNotchIsClickFree).
//  - Virtualiser level: every bed speaker is fed at unity, so the fold is hotter than the plain
//    stereo downmix (broadband, measured: fronts +3.4 dB, centre +1.4, 5.1 surrounds +8.2, 7.1 backs
//    +6.5, 7.1 sides +12.7). The fold can exceed full scale; headroom is the output stage's and the
//    game's concern.
//  - On the virtualiser path the voice counters of GetBinauralInfo (voiceLimit, voicesBinaural,
//    voicesFull, kernelCap) are 0: no voice runs a kernel there.
//
// Threads: BinauralRequest on the audio thread (ApplyCommands) or on a thread that owns the system
// while no audio thread runs; everything else in this header on the audio thread / RT chunks inside
// Render (principle 1: no allocation, lock, log or IO). Memory is taken at create (InitBinaural).
#ifndef SND_CORE_SRC_BINAURAL_HOST_HPP
#define SND_CORE_SRC_BINAURAL_HOST_HPP

#include <cstdint>

#include "snd/core/core.hpp"

namespace snd::source {
struct RenderItem;
}  // namespace snd::source

namespace snd::core {

using Impl = System::Impl;
struct ItemInput;
struct VoiceSpatialMix;
struct VoiceStatic;
struct RenderSet;

// --- control surface (seam S8) ---------------------------------------------------------
// SND_BINAURAL_PATH_* (fixed at create).
std::uint32_t BinauralPathOf(const Impl& im) noexcept;
// Audio thread (ApplyCommands) or a thread that owns the system while no audio thread runs. Sets
// the crossfade target of the global mode weight: on && path != NONE -> 1, else 0;
// modeStep = 1 / max(cfg.shortFadeFrames, fadeFrames). Idempotent. Ignored while a test pin is set
// (System::SetSpatialModeForTesting).
void BinauralRequest(Impl& im, bool on, std::uint32_t fadeFrames) noexcept;

// --- create ------------------------------------------------------------------------------
// SND_ERR_INVALID_ARGUMENT (max_binaural_voices > 65535, binaural_quality > PINNA),
// SND_ERR_OUT_OF_BUDGET (allocation failed).
snd_result InitBinaural(Impl& im) noexcept;

// --- Render, serial part -------------------------------------------------------------------
// A voice released from a render hold this block (D-43): its kernel state is reset on its next render.
void BinauralHoldReleased(Impl& im, std::uint32_t realSlot) noexcept;
// Once per block, after VfxReleaseStale and before the item loop: advances G, decides the
// thinning (nearest N, hysteresis, kernel cap, crossfade weights) and publishes the info.
void BinauralSelect(Impl& im, const RenderSet& set) noexcept;
// Per item, after the pan matrix (in.pan) is known: takes the binaural share out of in.pan and
// fills in.binaural* for the chunk. Does nothing (in.pan untouched) when the share is 0.
void BinauralPrepareItem(Impl& im, const source::RenderItem& it, ItemInput& in, const VoiceSpatialMix& mix,
                         const VoiceStatic& vs) noexcept;

// The info GetBinauralInfo reads, one block's values in one seqlock write (BinauralSelect calls it;
// the audio thread is the single writer, tests may stand in for it).
void BinauralPublishInfo(Impl& im, std::uint32_t limit, std::uint32_t binaural, std::uint32_t full) noexcept;

// --- chunk (RT worker or audio thread) -------------------------------------------------------
// Right after the direct pan step: adds the kernel's output to out[0..1] and to in.tail.
// gainStart / gainEnd: the block's gain x direct gain at the start / end (the chunk's own values).
void BinauralPostProcess(Impl& im, ItemInput& in, std::uint32_t realSlot, const float* const* voiceOut,
                         float* const* out, float gainStart, float gainEnd) noexcept;

// --- output chain (output_chain.cpp, seam S9) --------------------------------------------------
// VIRTUALISER path: folds rd.outBuf to L / R with the mode weight. Returns at once with G = 0.
void BinauralOutputStage(Impl& im) noexcept;
// Called once in MixBuses before AnalysisMixOutput (output_chain.cpp).
void RunOutputChain(Impl& im) noexcept;

}  // namespace snd::core

#endif  // SND_CORE_SRC_BINAURAL_HOST_HPP
