// Suggestions from a description (suggester.hpp, SuggestFromText).
#include <algorithm>

#include "snd/tool/suggest/suggester.hpp"

namespace snd::tool::suggest {
namespace {

std::string Join(const std::vector<std::string>& words) {
  std::string out;
  for (const auto& w : words) {
    if (!out.empty()) out += "・";
    out += "「" + w + "」";
  }
  return out;
}

}  // namespace

TextResult SuggestFromText(const std::string& text, const TextOptions& options) {
  TextResult result;
  result.query = ParseQuery(text);
  const auto& hits = result.query.hits;
  const std::size_t used = std::min<std::size_t>(hits.size(), std::max(1u, options.recipes));
  if (hits.empty() || options.count == 0) return result;
  const double best = hits[0].score;
  // Round r gives variant r of each used recipe, best recipe first.
  for (std::uint32_t round = 0; result.suggestions.size() < options.count && round < options.count; ++round) {
    for (std::size_t h = 0; h < used && result.suggestions.size() < options.count; ++h) {
      const Recipe& r = *hits[h].recipe;
      KnobValues knobs = ApplyModifiers(r, DefaultKnobs(r), result.query.modifiers);
      if (round > 0) knobs = Vary(r, knobs, options.seed * 0x100000001B3ull + round * 131u + h);
      Suggestion s;
      s.recipe = &r;
      s.variant = round;
      s.patch = Build(r, knobs);
      for (std::size_t i = 0; i < knobs.size(); ++i) knobs[i] = std::clamp(knobs[i], r.knobs[i].min, r.knobs[i].max);
      s.knobs = knobs;
      s.score = hits[h].score / best;
      s.programBytes = EncodeProgram(s.patch).size();
      s.reason = Join(hits[h].words) + " に一致";
      if (result.query.modifiers.any()) s.reason += "、" + Join(result.query.modifiers.words) + " を反映";
      if (round > 0) s.reason += "（バリエーション " + std::to_string(round) + "）";
      result.suggestions.push_back(std::move(s));
    }
  }
  return result;
}

}  // namespace snd::tool::suggest
