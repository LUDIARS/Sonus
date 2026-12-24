// Reading a description of a sound effect (text_query.hpp).
#include "snd/tool/suggest/text_query.hpp"

#include <algorithm>

namespace snd::tool::suggest {
namespace {

std::string Lower(const std::string& s) {
  std::string out = s;
  for (auto& c : out) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

bool IsWordByte(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

bool Ascii(const char* k) {
  for (; *k; ++k) {
    if (static_cast<unsigned char>(*k) >= 0x80) return false;
  }
  return true;
}

// `key` in `text` (lower case): ASCII keys on word boundaries, others anywhere.
bool Contains(const std::string& text, const char* key) {
  const std::string k = key;
  if (!Ascii(key)) return text.find(k) != std::string::npos;
  for (std::size_t at = text.find(k); at != std::string::npos; at = text.find(k, at + 1)) {
    const bool before = at == 0 || !IsWordByte(static_cast<unsigned char>(text[at - 1]));
    const std::size_t end = at + k.size();
    const bool after = end >= text.size() || !IsWordByte(static_cast<unsigned char>(text[end]));
    if (before && after) return true;
  }
  return false;
}

struct ModifierRule {
  std::vector<const char*> words;
  void (*apply)(Modifiers& m);
};

const std::vector<ModifierRule>& Rules() {
  static const std::vector<ModifierRule> kRules = {
      {{"低い", "低く", "重く", "太く", "大きく", "低め", "低音", "重い", "重た", "重低音", "太い", "大きい", "大きな", "巨大", "でかい", "low", "lower", "deep",
        "heavy", "big", "huge", "giant", "bass"},
       [](Modifiers& m) { m.pitchScale *= 0.6f; }},
      {{"高い", "高く", "軽く", "小さく", "高め", "高音", "軽い", "軽め", "小さい", "小さな", "かわいい", "可愛い", "high", "higher", "light", "small",
        "tiny", "cute", "little"},
       [](Modifiers& m) { m.pitchScale *= 1.6f; }},
      {{"短い", "短く", "短め", "一瞬", "素早い", "すばやい", "歯切れ", "short", "shorter", "quick", "snappy", "brief", "tight"},
       [](Modifiers& m) { m.lengthScale *= 0.5f; }},
      {{"長い", "長く", "長め", "ゆっくり", "余韻", "伸び", "long", "longer", "slow", "lingering", "sustained"},
       [](Modifiers& m) { m.lengthScale *= 2.0f; }},
      {{"柔らかい", "柔らかく", "やわらかく", "優しく", "暗く", "やわらかい", "優しい", "やさしい", "暗い", "こもった", "くぐもった", "丸い", "soft", "dark", "muffled",
        "warm", "gentle tone", "round", "mellow"},
       [](Modifiers& m) { m.brightness = 0.15f; }},
      {{"明るい", "明るく", "鋭く", "硬く", "鋭い", "硬い", "派手", "キンキン", "シャープ", "bright", "sharp", "harsh", "hard", "crisp", "piercing"},
       [](Modifiers& m) { m.brightness = 0.85f; }},
      {{"レトロ", "8bit", "8ビット", "ファミコン", "チップチューン", "ピコピコ", "retro", "chiptune", "8-bit", "chip", "arcade"},
       [](Modifiers& m) { m.brightness = 1.0f; }},
      {{"速い", "速く", "早く", "激しく", "早い", "激しい", "せわしない", "fast", "rapid", "intense", "frantic"},
       [](Modifiers& m) { m.rateScale *= 2.0f; }},
      {{"遅い", "遅く", "穏やかに", "静かに", "穏やか", "おだやか", "静か", "のどか", "calm", "gentle", "quiet", "slow-moving"},
       [](Modifiers& m) { m.rateScale *= 0.5f; }},
  };
  return kRules;
}

}  // namespace

TextQuery ParseQuery(const std::string& text) {
  const std::string t = Lower(text);
  TextQuery q;
  for (const auto& r : Recipes()) {
    RecipeHit hit;
    hit.recipe = &r;
    for (std::size_t i = 0; i < r.keywords.size(); ++i) {
      if (!Contains(t, r.keywords[i])) continue;
      hit.score += i == 0 ? 2 : 1;
      hit.words.emplace_back(r.keywords[i]);
    }
    if (hit.score > 0) q.hits.push_back(std::move(hit));
  }
  std::stable_sort(q.hits.begin(), q.hits.end(),
                   [](const RecipeHit& a, const RecipeHit& b) { return a.score > b.score; });
  for (const auto& rule : Rules()) {
    for (const char* w : rule.words) {
      if (!Contains(t, w)) continue;
      rule.apply(q.modifiers);
      q.modifiers.words.emplace_back(w);
      break;  // one word per rule
    }
  }
  return q;
}

KnobValues ApplyModifiers(const Recipe& r, KnobValues knobs, const Modifiers& m) {
  knobs.resize(r.knobs.size());
  if (int i = KnobIndex(r, "pitchHz"); i >= 0) knobs[i] *= m.pitchScale;
  if (int i = KnobIndex(r, "lengthMs"); i >= 0) knobs[i] *= m.lengthScale;
  if (int i = KnobIndex(r, "rateHz"); i >= 0) knobs[i] *= m.rateScale;
  if (int i = KnobIndex(r, "brightness"); i >= 0 && m.brightness >= 0.0f) knobs[i] = m.brightness;
  return knobs;
}

}  // namespace snd::tool::suggest
