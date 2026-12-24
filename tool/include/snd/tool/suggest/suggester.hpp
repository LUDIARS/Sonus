// The sound-effect suggester: proposes runtime patches (computable waveforms) instead of PCM.
//
//   SuggestFromText   a description ("低くて長い爆発") -> recipes whose keywords it names, with the
//                     modifier words applied, and seeded variations of them. No rendering.
//   SuggestFromAudio  a recorded sound (a WAV asset) -> the recipes whose rendered patch sounds most
//                     like it (features.hpp), each refined by a coordinate search over its knobs.
//                     Tells how many bytes the patch takes against the PCM it could replace.
// Deterministic: the same input, options and renderer give the same suggestions.
#ifndef SND_TOOL_SUGGEST_SUGGESTER_HPP
#define SND_TOOL_SUGGEST_SUGGESTER_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "snd/tool/suggest/features.hpp"
#include "snd/tool/suggest/recipe.hpp"
#include "snd/tool/suggest/renderer.hpp"
#include "snd/tool/suggest/text_query.hpp"

namespace snd::tool::suggest {

struct Suggestion {
  const Recipe* recipe = nullptr;
  KnobValues knobs;
  PatchSpec patch;
  double score = 0.0;         // text: share of the best hit's score; audio: Similarity, both in [0, 1]
  std::uint32_t variant = 0;  // 0 = the recipe as asked, 1.. = seeded variations
  std::string reason;         // why (Japanese, one line)
  std::size_t programBytes = 0;  // PTCH bytes in the bank
};

struct TextOptions {
  std::uint32_t count = 5;    // suggestions at most
  std::uint32_t recipes = 3;  // matched recipes used at most
  std::uint64_t seed = 1;
};

struct TextResult {
  TextQuery query;
  std::vector<Suggestion> suggestions;  // empty if no recipe matched
};

TextResult SuggestFromText(const std::string& text, const TextOptions& options = {});

struct AudioOptions {
  std::uint32_t count = 3;         // suggestions at most (one per recipe)
  std::uint32_t refineRecipes = 3; // recipes refined after the first pass
  std::uint32_t refineRounds = 3;  // coordinate-search rounds
  std::vector<std::string> only;   // recipe ids to try (empty = all)
};

struct AudioResult {
  bool ok = false;
  std::string error;
  Features target;
  std::uint64_t pcmBytes = 0;  // the source as 16-bit PCM (frames x channels x 2)
  std::vector<Suggestion> suggestions;  // best first
};

AudioResult SuggestFromAudio(const std::vector<float>& interleaved, std::uint32_t channels, std::uint32_t sampleRate,
                             IPatchRenderer& renderer, const AudioOptions& options = {});

// Seeded variation of knobs (log knobs by up to x/÷ 1.4, linear ones by up to +-0.25).
KnobValues Vary(const Recipe& r, const KnobValues& knobs, std::uint64_t seed);
// One-line summary of the knobs ("pitchHz 55 Hz, lengthMs 1400 ms, brightness 0.30").
std::string DescribeKnobs(const Recipe& r, const KnobValues& knobs);

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_SUGGESTER_HPP
