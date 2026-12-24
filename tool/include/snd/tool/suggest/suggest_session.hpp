// The suggester screen's model (UI independent): the description or the WAV asset asked about, the
// suggestions, the selection, and adding the selected one to the project. The Tela screen
// (tool/ui/src/suggest_view.cpp) only draws this and calls its functions; tests drive it directly.
#ifndef SND_TOOL_SUGGEST_SUGGEST_SESSION_HPP
#define SND_TOOL_SUGGEST_SUGGEST_SESSION_HPP

#include <string>
#include <vector>

#include "snd/tool/document.hpp"
#include "snd/tool/suggest/project_insert.hpp"
#include "snd/tool/suggest/suggester.hpp"

namespace snd::tool::suggest {

enum class SuggestSource : std::uint8_t { Text = 0, Asset = 1 };

class SuggestSession {
 public:
  SuggestSource source() const { return source_; }
  void SetSource(SuggestSource s) { source_ = s; }
  const std::string& text() const { return text_; }
  void SetText(std::string text) { text_ = std::move(text); }
  const std::string& asset() const { return asset_; }  // GUID
  void SetAsset(std::string guid) { asset_ = std::move(guid); }

  // Suggestions for the description (no rendering). false (and status()) if nothing matched.
  bool RunText(const TextOptions& options = {});
  // Suggestions for the selected WAV asset of `doc` (its file read through the document).
  bool RunAsset(const ProjectDocument& doc, IPatchRenderer& renderer, const AudioOptions& options = {});
  // Runs for the current source.
  bool Run(const ProjectDocument& doc, IPatchRenderer* renderer);

  const std::vector<Suggestion>& results() const { return results_; }
  int selected() const { return selected_; }  // -1 = none
  bool Select(int index);
  const Suggestion* Selected() const;
  // Turns knob `knob` of the selected suggestion (clamped to its range) and rebuilds its patch.
  bool SetKnob(std::size_t knob, float value);
  // Bytes of the asset's PCM (16-bit) of the last RunAsset, 0 otherwise.
  std::uint64_t pcmBytes() const { return pcmBytes_; }
  // One line: what the last run or add did.
  const std::string& status() const { return status_; }

  // Adds the selected suggestion as a new Event (one undoable step).
  InsertResult AddSelected(ProjectDocument& doc, const InsertOptions& options = {});

 private:
  SuggestSource source_ = SuggestSource::Text;
  std::string text_, asset_;
  std::vector<Suggestion> results_;
  int selected_ = -1;
  std::uint64_t pcmBytes_ = 0;
  std::string status_;
};

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_SUGGEST_SESSION_HPP
