// Recipes of the sound-effect suggester: one kind of sound effect each (explosion, coin, laser ...),
// made of runtime patch ops only (patch_spec.hpp) and turned by a few knobs.
//
// Knobs share their names across recipes so that words and analysis can turn them the same way:
//   pitchHz     the main frequency (thump, tone, first stage of a sweep)
//   lengthMs    how long the sound lasts (one-shots) or the length of one cycle (loops)
//   brightness  0 = dark / soft (sine, low cutoff) .. 1 = bright / harsh (square, high cutoff)
//   rateHz      speed of the movement in loops and crackles (tremolo, sparkle, alarm)
// A recipe has only the knobs it uses. Knob values outside the range are clamped by Build.
//
// The PTCH v1 oscillator has a fixed frequency, so a pitch sweep (jump, laser, power-up) is made of
// stages: one oscillator per step, each faded in and out by its own ADSR, peaking one after the
// other (patch_spec.hpp keeps it inside 16 nodes).
#ifndef SND_TOOL_SUGGEST_RECIPE_HPP
#define SND_TOOL_SUGGEST_RECIPE_HPP

#include <string>
#include <vector>

#include "snd/tool/suggest/patch_spec.hpp"

namespace snd::tool::suggest {

struct Knob {
  const char* name;
  float min, max, def;
  bool logScale;  // frequencies and times: varied by ratios, not by differences
};

using KnobValues = std::vector<float>;  // one value per Recipe::knobs entry, in order

struct Recipe {
  const char* id;        // stable name ("explosion"); also the default event name's last part
  const char* titleJa;
  const char* titleEn;
  std::vector<const char*> keywords;  // lower case; the first is the main one (weight 2)
  std::vector<Knob> knobs;
  bool endless = false;  // a loop (wind, engine): gateFrames 0
  PatchSpec (*build)(const KnobValues& knobs);
};

const std::vector<Recipe>& Recipes();
const Recipe* FindRecipe(const std::string& id);

// Defaults of every knob.
KnobValues DefaultKnobs(const Recipe& r);
// Index of a knob by name, -1 if the recipe does not have it.
int KnobIndex(const Recipe& r, const char* name);
// Clamps to the ranges and builds the patch.
PatchSpec Build(const Recipe& r, KnobValues knobs);

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_RECIPE_HPP
