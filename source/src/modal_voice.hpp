// MODL programs at run time (modal synthesis, contract 1.4 stage 3, D-251): a Patch voice
// whose program is MODL (snd/format/modal_program.hpp) renders a sum of decaying sinusoids.
// Each mode is a complex one-pole z <- r e^{i w} z + e(n) excited by e(n) (an impulse or a
// noise burst, optionally low-passed); the output is the sum of amplitude x Im(z). Pitch
// scales both the frequencies and the decay (as a resampled recording would); it is taken
// once per render call. A virtual stretch or a seek rotates the modes analytically.
#ifndef SND_SOURCE_MODAL_VOICE_HPP
#define SND_SOURCE_MODAL_VOICE_HPP
#include <cstddef>
#include <cstdint>

#include "snd/format/modal_program.hpp"

namespace snd::source::detail {
using bank_format::modal::kModalMaxModes;

struct ModalState {
  unsigned count = 0;
  double re[kModalMaxModes]{}, im[kModalMaxModes]{};
  double cr[kModalMaxModes]{}, ci[kModalMaxModes]{};  // r e^{i w} at `pitch`
  double hz[kModalMaxModes]{}, decay[kModalMaxModes]{};  // after jitter / decay scale
  float amplitude[kModalMaxModes]{};
  double pitch = -1;  // the pitch cr / ci were computed for (-1 = none yet)
  bool noise = false;
  std::uint64_t burstFrames = 1, excitationEnd = 1, key = 0;
  double brightness = 1, filter = 0;  // excitation one-pole (1 = no filter)
  bool done = false;                  // every mode below the silence threshold
};

// Reads a MODL program; false when it is not a valid one. `key` is the voice's noise key
// (jitter and the noise burst).
bool ModalPrepare(ModalState& s, const std::uint8_t* program, std::size_t bytes, std::uint64_t key,
                  unsigned rate) noexcept;
// One output sample at voice frame `frame` (frames advance by one per call).
float ModalStep(ModalState& s, std::uint64_t frame, double pitch, unsigned rate) noexcept;
// Moves the modes `frames` ahead without rendering (seek: from the start, as if excited by an
// impulse at frame 0).
void ModalAdvance(ModalState& s, std::uint64_t frames, double pitch, unsigned rate, bool seek) noexcept;
// Sets `done` once the excitation is over and every mode is below -100 dB of full scale.
void ModalCheckDone(ModalState& s, std::uint64_t frame) noexcept;
}  // namespace snd::source::detail
#endif
