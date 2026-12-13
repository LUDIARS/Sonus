// Sound-effect suggester with the runtime (PatchRenderer on the preview engine): every recipe
// sounds, one-shots end at their length, rendering is deterministic, and a sound made by a recipe is
// recognised again from its audio alone.
#include <cmath>
#include <string>
#include <vector>

#include "snd/test/test.hpp"
#include "snd/tool/preview/patch_renderer.hpp"
#include "snd/tool/suggest/suggester.hpp"

using namespace snd::tool::suggest;
using snd::tool::preview::PatchRenderer;

namespace {

double Peak(const std::vector<float>& x, std::size_t from = 0, std::size_t to = SIZE_MAX) {
  double p = 0.0;
  for (std::size_t i = from; i < x.size() && i < to; ++i) p = std::max(p, double(std::abs(x[i])));
  return p;
}

PatchSpec Default(const char* id) {
  const Recipe& r = *FindRecipe(id);
  return Build(r, DefaultKnobs(r));
}

}  // namespace

SND_TEST(SuggestRender, EveryRecipeSoundsAndOneShotsEnd) {
  PatchRenderer renderer;
  std::vector<PatchSpec> specs;
  std::vector<double> seconds;
  for (const auto& r : Recipes()) {
    specs.push_back(Build(r, DefaultKnobs(r)));
    seconds.push_back(r.endless ? 1.0 : specs.back().LengthSeconds() + 0.5);
  }
  std::vector<std::vector<float>> out;
  std::string error;
  SND_REQUIRE(renderer.Render(specs, seconds, &out, &error));
  SND_REQUIRE_EQ(out.size(), specs.size());
  const std::uint32_t rate = renderer.sampleRate();
  SND_REQUIRE(rate > 0u);
  for (std::size_t i = 0; i < specs.size(); ++i) {
    const auto& r = Recipes()[i];
    SND_CHECK(Peak(out[i]) > 0.01);
    if (!r.endless) {
      // Silent shortly after the note and its release.
      const auto end = static_cast<std::size_t>((specs[i].LengthSeconds() + 0.05) * rate);
      if (Peak(out[i], end) != 0.0) std::printf("%s rings past its length\n", r.id);
      SND_CHECK_EQ(Peak(out[i], end), 0.0);
    }
  }
  // Deterministic: a fresh renderer gives the same samples (the noise seeds follow the engine's
  // playbacks, so a second batch on the same renderer differs where the patch has noise).
  PatchRenderer fresh;
  std::vector<std::vector<float>> again;
  SND_REQUIRE(fresh.Render(specs, seconds, &again, &error));
  SND_CHECK(again == out);
}

SND_TEST(SuggestRender, RecognisesARecipeFromItsSound) {
  PatchRenderer renderer;
  for (const char* id : {"explosion", "coin", "wind", "click"}) {
    std::vector<std::vector<float>> out;
    std::string error;
    const PatchSpec spec = Default(id);
    SND_REQUIRE(renderer.Render({spec}, {spec.endless() ? 2.0 : spec.LengthSeconds() + 0.2}, &out, &error));
    AudioOptions o;
    o.count = 3;
    o.refineRounds = 1;
    const auto r = SuggestFromAudio(out[0], 1, renderer.sampleRate(), renderer, o);
    SND_REQUIRE(r.ok);
    SND_REQUIRE(!r.suggestions.empty());
    std::printf("%s ->", id);
    for (const auto& s : r.suggestions) std::printf(" %s(%.2f)", s.recipe->id, s.score);
    std::printf("\n");
    bool found = false;
    for (const auto& s : r.suggestions) found |= std::string(s.recipe->id) == id;
    SND_CHECK(found);
    SND_CHECK(r.suggestions[0].score > 0.4);
    SND_CHECK(r.pcmBytes > r.suggestions[0].programBytes * 10u);
  }
}

SND_TEST(SuggestRender, RefusesBadInput) {
  PatchRenderer renderer;
  std::vector<std::vector<float>> out;
  std::string error;
  SND_CHECK(!renderer.Render({Default("coin")}, {}, &out, &error));  // one length per patch
  const auto silent = SuggestFromAudio(std::vector<float>(4800, 0.0f), 1, 48000, renderer);
  SND_CHECK(!silent.ok);
  SND_CHECK(!silent.error.empty());
}
