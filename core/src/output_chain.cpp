// The output chain (device-adaptive audio, FINAL F11 / seam S9): runs once per block in MixBuses
// after every root bus and bus-less voice reached rd.outBuf and before AnalysisMixOutput, so the
// output meters measure what is heard. Order: binaural virtualiser (WP-06), then the output
// stage (WP-07 appends it here). Audio thread, principle 1.
#include "binaural_host.hpp"
#include "core_impl.hpp"
#include "output_stage.hpp"

namespace snd::core {

void RunOutputChain(Impl& im) noexcept {
  BinauralOutputStage(im);
  OutputStageProcess(im);  // WP-07
}

}  // namespace snd::core
