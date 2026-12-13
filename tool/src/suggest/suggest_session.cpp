// The suggester screen's model (suggest_session.hpp).
#include "snd/tool/suggest/suggest_session.hpp"

#include <algorithm>
#include <cmath>

#include "snd/buildtool/wav.hpp"

namespace snd::tool::suggest {

bool SuggestSession::RunText(const TextOptions& options) {
  const auto r = SuggestFromText(text_, options);
  results_ = r.suggestions;
  pcmBytes_ = 0;
  selected_ = results_.empty() ? -1 : 0;
  status_ = results_.empty() ? "no recipe matches the description" : std::to_string(results_.size()) + " suggestions";
  return !results_.empty();
}

bool SuggestSession::RunAsset(const ProjectDocument& doc, IPatchRenderer& renderer, const AudioOptions& options) {
  results_.clear();
  selected_ = -1;
  pcmBytes_ = 0;
  const DocObject* a = doc.Find(asset_);
  if (a == nullptr || a->kind() != "asset") {
    status_ = "choose a WAV asset";
    return false;
  }
  const std::string file = StringAt(a->doc, "file");
  std::vector<std::uint8_t> bytes;
  buildtool::PcmData pcm;
  std::string error;
  if (file.empty() || !doc.ReadBinaryFile(file, &bytes)) {
    status_ = "cannot read the asset's file '" + file + "'";
    return false;
  }
  if (!buildtool::ReadWav(bytes, &pcm, &error)) {
    status_ = file + ": " + error;
    return false;
  }
  const auto r = SuggestFromAudio(pcm.samples, pcm.channels, pcm.sampleRate, renderer, options);
  if (!r.ok) {
    status_ = r.error;
    return false;
  }
  results_ = r.suggestions;
  pcmBytes_ = r.pcmBytes;
  selected_ = results_.empty() ? -1 : 0;
  status_ = std::to_string(results_.size()) + " suggestions for " + a->name();
  return !results_.empty();
}

bool SuggestSession::Run(const ProjectDocument& doc, IPatchRenderer* renderer) {
  if (source_ == SuggestSource::Text) return RunText();
  if (renderer == nullptr) {
    status_ = "analysing a WAV needs the runtime (not available in this host)";
    return false;
  }
  return RunAsset(doc, *renderer);
}

bool SuggestSession::Select(int index) {
  if (index < 0 || index >= static_cast<int>(results_.size())) return false;
  selected_ = index;
  return true;
}

const Suggestion* SuggestSession::Selected() const {
  return selected_ >= 0 && selected_ < static_cast<int>(results_.size()) ? &results_[selected_] : nullptr;
}

bool SuggestSession::SetKnob(std::size_t knob, float value) {
  if (Selected() == nullptr) return false;
  Suggestion& s = results_[static_cast<std::size_t>(selected_)];
  if (knob >= s.recipe->knobs.size() || !std::isfinite(value)) return false;
  const Knob& k = s.recipe->knobs[knob];
  s.knobs.resize(s.recipe->knobs.size());
  s.knobs[knob] = std::clamp(value, k.min, k.max);
  s.patch = Build(*s.recipe, s.knobs);
  s.programBytes = EncodeProgram(s.patch).size();
  return true;
}

InsertResult SuggestSession::AddSelected(ProjectDocument& doc, const InsertOptions& options) {
  const Suggestion* s = Selected();
  if (s == nullptr) {
    InsertResult r;
    r.error = "select a suggestion first";
    status_ = r.error;
    return r;
  }
  InsertResult r = InsertSuggestion(doc, *s, options);
  status_ = r.ok ? "added event " + r.name : r.error;
  return r;
}

}  // namespace snd::tool::suggest
