// SuggestService over the preview library (Sonus::tool_preview): library sonus_tool_ui_replay.
#include <memory>

#include "snd/tool/preview/patch_renderer.hpp"
#include "snd/tool/preview/replay_host.hpp"
#include "snd/tool/ui/services.hpp"

namespace snd::tool::ui {
namespace {

class PreviewSuggestService final : public SuggestService {
 public:
  suggest::IPatchRenderer& renderer() override { return renderer_; }
  bool Listen(const suggest::PatchSpec& patch, double loopSeconds, bool silent, std::string* error) override {
    StopListening();
    std::vector<std::vector<float>> out;
    const double seconds = patch.endless() ? loopSeconds : patch.LengthSeconds() + 0.1;
    if (!renderer_.Render({patch}, {seconds}, &out, error)) return false;
    player_ = std::make_unique<preview::OutputPlayer>();
    if (!player_->Start(out[0], 1, renderer_.sampleRate(), silent, error)) {
      player_.reset();
      return false;
    }
    return true;
  }
  void StopListening() override {
    if (player_ != nullptr) player_->Stop();
    player_.reset();
  }
  bool Listening() const override { return player_ != nullptr && !player_->Done(); }

 private:
  preview::PatchRenderer renderer_;
  std::unique_ptr<preview::OutputPlayer> player_;
};

}  // namespace

std::unique_ptr<SuggestService> MakeSuggestService() { return std::make_unique<PreviewSuggestService>(); }

}  // namespace snd::tool::ui
