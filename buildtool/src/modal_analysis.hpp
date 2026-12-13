// Analysis for resynthesis (contract 1.4 stage 3, D-252): a recorded struck / plucked sound
// becomes a MODL mode set (snd/format/modal_program.hpp) that the runtime plays as decaying
// sinusoids, instead of keeping its samples.
//
// Method: the channels are mixed to mono; the onset is the first sample at -60 dB of the peak.
// Frames of N samples (Hann, N = 8192 up to 48 kHz, 16384 above) start at the onset every N / 8.
// Peaks of the first frame's spectrum above `floorDb` (relative to the strongest) are taken,
// strongest first, at least 3 bins apart, the frequency refined by a parabola through the log
// magnitudes. For each peak, the windowed DFT at that frequency is followed through the frames
// while it stays within 50 dB of its start and above the floor; the least-squares slope of its
// level (dB per second) gives the decay to -60 dB, and the first frame's value divided by the
// window's gain for that decay gives the amplitude. The phase is not kept (MODL starts every
// mode at a sine phase).
#pragma once
#include <string>
#include <vector>

#include "snd/buildtool/wav.hpp"
#include "snd/format/modal_program.hpp"

namespace snd::buildtool {
struct ModalAnalysisOptions {
  unsigned maxModes = 24;  // 1..kModalMaxModes
  double floorDb = -60;    // [-120, -6]: peaks below the strongest by more than this are ignored
};
// false and `why` when the sound has no frames, no peak, or a sample rate of 0.
bool AnalyzeModes(const PcmData& pcm, const ModalAnalysisOptions& options,
                  std::vector<bank_format::modal::Mode>* out, std::string* why);
}  // namespace snd::buildtool
