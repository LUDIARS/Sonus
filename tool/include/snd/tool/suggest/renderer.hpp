// How the suggester hears a patch: rendered by the runtime the game uses.
//
// The tool's core does not link the source kinds (design.md 12.1: tool = buildtool, dsp, core,
// livelink), so the renderer is an interface. Sonus::tool_preview implements it with the preview
// engine (snd/tool/preview/patch_renderer.hpp): what the suggester measures is what the game plays.
#ifndef SND_TOOL_SUGGEST_RENDERER_HPP
#define SND_TOOL_SUGGEST_RENDERER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "snd/tool/suggest/patch_spec.hpp"

namespace snd::tool::suggest {

class IPatchRenderer {
 public:
  virtual ~IPatchRenderer() = default;
  virtual std::uint32_t sampleRate() const = 0;
  // Each spec alone from its start: seconds[i] of mono output into (*out)[i].
  // false and `error` if the patches could not be built or played (nothing in `out` then).
  virtual bool Render(const std::vector<PatchSpec>& specs, const std::vector<double>& seconds,
                      std::vector<std::vector<float>>* out, std::string* error) = 0;
};

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_RENDERER_HPP
