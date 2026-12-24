// sonus-suggest: printing suggestions (text or JSON) and writing their WAV previews.
#ifndef SND_TOOL_PREVIEW_CLI_SUGGEST_REPORT_HPP
#define SND_TOOL_PREVIEW_CLI_SUGGEST_REPORT_HPP

#include <string>
#include <vector>

#include "snd/tool/suggest/suggester.hpp"

namespace sonus_suggest {

// One line per suggestion (1-based number, title, score, reason, knobs, bytes).
void PrintText(const std::vector<snd::tool::suggest::Suggestion>& list);
// A JSON array: {recipe, title, score, variant, reason, knobs: {name: value}, programBytes, synth}.
std::string ToJson(const std::vector<snd::tool::suggest::Suggestion>& list);
// Renders every suggestion with the runtime and writes <dir>/<n>_<recipe>.wav (16-bit, mono).
// Endless patches are written `loopSeconds` long. false and `error` on the first failure.
bool WritePreviews(snd::tool::suggest::IPatchRenderer& renderer,
                   const std::vector<snd::tool::suggest::Suggestion>& list, const std::string& dir,
                   double loopSeconds, std::string* error);

}  // namespace sonus_suggest

#endif  // SND_TOOL_PREVIEW_CLI_SUGGEST_REPORT_HPP
