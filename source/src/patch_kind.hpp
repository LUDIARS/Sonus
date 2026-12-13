#ifndef SND_SOURCE_PATCH_KIND_HPP
#define SND_SOURCE_PATCH_KIND_HPP
#include "modal_voice.hpp"
#include "patch_decode.hpp"
#include "resident_synth.hpp"

namespace snd::source::detail {
struct PatchState {
  std::uint32_t phase = 0, initialPhase = 0;
  double baseDt = 0, filter = 0, coefficient = 0;
  float modStart = 0, modEnd = 0;
  std::uint64_t key = 0;
  // 1.4 (D-246): Input: the smoothed game value (`primed` once a value has arrived; the
  // first one is taken without a glide). Lowpass with a modulation input: the octave offset
  // its `coefficient` was computed for.
  double input = 0;
  float modulation = 0;
  bool primed = false;
  // 1.4 stage 2 (D-249): Bandpass (TPT state variable filter: filter / band are its two
  // integrator states, coefficient / c2 / c3 its a1..a3, k = 1 / Q); Shaper (c2 = 1 / tanh(drive));
  // Delay / Comb: this node's share [line, line + length) of the voice's delay memory, the
  // write position, and Delay's fixed delay in frames.
  double band = 0, c2 = 0, c3 = 0, k = 0;
  std::uint32_t line = 0, length = 0, write = 0, frames = 0;
};
struct PatchVoice {
  bool live = false, finiteDuration = false;
  unsigned count = 0;
  std::uint64_t frame = 0, gate = 0, end = 0;
  bool refresh = true;
  std::uint32_t delayBlock = 0xFFFFFFFFu;  // 1.4 stage 2: index into the delay memory, or none
  bool modal = false;                       // 1.4 stage 3 (D-251): the program is MODL
  ModalState modalState{};
  PatchNode nodes[kPatchMaxNodes]{};
  PatchState state[kPatchMaxNodes]{};
};

class PatchKind final : public ResidentSynth<PatchKind, PatchVoice> {
 public:
  SourceKind Kind() const noexcept override { return SourceKind::Patch; }
  bool RendersAtOutputRate() const noexcept override { return true; }
  std::size_t PoolBytes(const SourceLimits& limits) const noexcept override;
  bool Init(void* pool, std::size_t bytes, const SourceLimits& limits, const SourceServices& services) noexcept override;
  bool Prepare(PatchVoice&, const SourceStartRequest&, SourceStartResult&) noexcept;
  void Retire(PatchVoice&) noexcept;
  void Control(const SourceControlOp*, std::uint32_t) noexcept override;
  void RenderBatch(const source::RenderBatch&, VoiceRenderStatus*) noexcept override;
  void AdvanceVirtual(const AdvanceItem*, std::uint32_t, VoiceRenderStatus*) noexcept override;

 private:
  float* DelayOf(const PatchVoice& v) const noexcept {
    return v.delayBlock < delaySlots_.cap ? delay_ + std::size_t{v.delayBlock} * kPatchDelayFrames : nullptr;
  }
  // 1.4 stage 2 (D-249): kPatchDelayFrames floats per block; only the audio thread pops / pushes.
  float* delay_ = nullptr;
  FreeStack delaySlots_{};
};
}  // namespace snd::source::detail
#endif
