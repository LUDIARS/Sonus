// Shared pieces of the recipes (recipe.hpp) and the build functions of each group.
#ifndef SND_TOOL_SUGGEST_RECIPE_PARTS_HPP
#define SND_TOOL_SUGGEST_RECIPE_PARTS_HPP

#include <string>
#include <vector>

#include "snd/tool/suggest/recipe.hpp"

namespace snd::tool::suggest::parts {

// brightness 0..1 -> sine, triangle, square.
const char* Wave(float brightness);
// brightness 0..1 -> a cutoff between lo and hi (log scale).
float Cutoff(float brightness, float lo, float hi);

// A pitch sweep in `stages` steps (1..3): frequencies f0 * ratio^i, stage i loudest at
// i * length / stages. Each stage is osc * env * env (the squared ADSR keeps the later stages
// quiet until their turn): 4 nodes per stage. Returns the stage outputs.
std::vector<std::string> Stages(PatchBuilder& b, const char* wave, float f0, float ratio, int stages,
                                float lengthSeconds);

// Group build functions. Knob order = the order in the recipe table (recipe.cpp).
PatchSpec Explosion(const KnobValues& k);  // pitchHz, lengthMs, brightness
PatchSpec Hit(const KnobValues& k);        // pitchHz, lengthMs, brightness
PatchSpec Footstep(const KnobValues& k);   // pitchHz, lengthMs, brightness
PatchSpec Whoosh(const KnobValues& k);     // lengthMs, brightness

PatchSpec Coin(const KnobValues& k);       // pitchHz, lengthMs, brightness
PatchSpec Jump(const KnobValues& k);       // pitchHz, lengthMs, brightness
PatchSpec PowerUp(const KnobValues& k);    // pitchHz, lengthMs, brightness
PatchSpec Laser(const KnobValues& k);      // pitchHz, lengthMs, brightness
PatchSpec Hurt(const KnobValues& k);       // pitchHz, lengthMs, brightness
PatchSpec Click(const KnobValues& k);      // pitchHz, lengthMs, brightness
PatchSpec Beep(const KnobValues& k);       // pitchHz, lengthMs, brightness

PatchSpec Sparkle(const KnobValues& k);    // pitchHz, lengthMs, rateHz
PatchSpec Zap(const KnobValues& k);        // pitchHz, lengthMs, rateHz, brightness
PatchSpec Alarm(const KnobValues& k);      // pitchHz, rateHz, brightness
PatchSpec Wind(const KnobValues& k);       // rateHz, brightness
PatchSpec Rain(const KnobValues& k);       // rateHz, brightness
PatchSpec Fire(const KnobValues& k);       // rateHz, brightness
PatchSpec Engine(const KnobValues& k);     // pitchHz, rateHz, brightness

}  // namespace snd::tool::suggest::parts

#endif  // SND_TOOL_SUGGEST_RECIPE_PARTS_HPP
