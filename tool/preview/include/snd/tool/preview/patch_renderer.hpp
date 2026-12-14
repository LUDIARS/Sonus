// The suggester's renderer (snd/tool/suggest/renderer.hpp) on the preview engine: each batch of
// patches becomes a small in-memory project (one bank, a master bus, one Event per patch with the
// patch as its inline clip), built with the build tool and played by the same runtime as the game
// (Manual output, deterministic). The engine is created on the first Render and kept.
// Threads: the owner thread only (like the preview engine).
#ifndef SND_TOOL_PREVIEW_PATCH_RENDERER_HPP
#define SND_TOOL_PREVIEW_PATCH_RENDERER_HPP

#include <memory>
#include <string>
#include <vector>

#include "snd/tool/suggest/renderer.hpp"

namespace snd::tool::preview {

class PreviewEngine;

class PatchRenderer final : public suggest::IPatchRenderer {
 public:
  PatchRenderer();
  ~PatchRenderer() override;
  PatchRenderer(const PatchRenderer&) = delete;
  PatchRenderer& operator=(const PatchRenderer&) = delete;

  std::uint32_t sampleRate() const override;
  bool Render(const std::vector<suggest::PatchSpec>& specs, const std::vector<double>& seconds,
              std::vector<std::vector<float>>* out, std::string* error) override;

  // The project files of a batch (tests, and the CLI's --dump).
  static std::vector<std::pair<std::string, std::string>> BatchFiles(const std::vector<suggest::PatchSpec>& specs);

 private:
  bool EnsureEngine(std::string* error);
  std::unique_ptr<PreviewEngine> engine_;
};

}  // namespace snd::tool::preview

#endif  // SND_TOOL_PREVIEW_PATCH_RENDERER_HPP
