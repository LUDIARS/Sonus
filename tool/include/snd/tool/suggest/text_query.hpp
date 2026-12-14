// Reading a description of a sound effect ("低くて重い爆発", "short retro coin").
//
// Words are matched against the recipes' keywords (recipe.hpp): Japanese by substring, ASCII words
// on word boundaries (case ignored), so "run" does not match inside "rune". A recipe's score is the
// number of its keywords found, the main keyword counting twice. Modifier words turn the shared
// knobs of whatever recipe is chosen:
//   pitch       低い 重い 太い 大きい low deep heavy big ...      x0.6
//               高い 軽い 小さい かわいい high light small cute ... x1.6
//   length      短い 一瞬 素早い short quick snappy ...            x0.5
//               長い ゆっくり 余韻 long slow ...                    x2
//   brightness  柔らかい 暗い こもった soft dark muffled warm ...   0.15
//               明るい 鋭い 派手 bright sharp harsh ...            0.85
//               レトロ 8bit ファミコン retro chiptune ...           1.0 (square waves)
//   rate        速い 激しい fast intense ... x2, 遅い 穏やか calm gentle ... x0.5
// No match is not an error: the result has no recipe and the caller lists what it understands.
#ifndef SND_TOOL_SUGGEST_TEXT_QUERY_HPP
#define SND_TOOL_SUGGEST_TEXT_QUERY_HPP

#include <string>
#include <vector>

#include "snd/tool/suggest/recipe.hpp"

namespace snd::tool::suggest {

struct RecipeHit {
  const Recipe* recipe = nullptr;
  int score = 0;
  std::vector<std::string> words;  // the keywords found
};

struct Modifiers {
  float pitchScale = 1.0f;
  float lengthScale = 1.0f;
  float rateScale = 1.0f;
  float brightness = -1.0f;        // < 0: keep the recipe's value
  std::vector<std::string> words;  // the modifier words found
  bool any() const { return !words.empty(); }
};

struct TextQuery {
  std::vector<RecipeHit> hits;  // best first (ties: table order); only score > 0
  Modifiers modifiers;
};

TextQuery ParseQuery(const std::string& text);
// The recipe's knobs with the modifiers applied (then clamped by Build).
KnobValues ApplyModifiers(const Recipe& r, KnobValues knobs, const Modifiers& m);

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_TEXT_QUERY_HPP
