// Sound-effect suggester, UI- and runtime-independent parts: every recipe gives a valid runtime
// patch (PTCH v1, <= 16 nodes) at any knob setting, words and modifiers, the text suggestions,
// the features, and putting a suggestion into a project that then builds.
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/document.hpp"
#include "snd/tool/suggest/features.hpp"
#include "snd/tool/suggest/project_insert.hpp"
#include "snd/tool/suggest/suggester.hpp"

using namespace snd::tool;
using namespace snd::tool::suggest;

namespace {

std::map<std::string, std::string> MiniProject() {
  std::map<std::string, std::string> f;
  f["project.json"] = R"({"type": "project", "guid": "11111111-0000-4000-8000-000000000001", "name": "P", "formatVersion": 1})";
  f["banks/Main.json"] = R"({"type": "bank", "guid": "11111111-0000-4000-8000-000000000002", "name": "Main"})";
  f["buses/Master.json"] =
      R"({"type": "bus", "guid": "11111111-0000-4000-8000-000000000003", "name": "Master", "bank": "Main", "master": true})";
  f["buses/Sfx.json"] =
      R"({"type": "bus", "guid": "11111111-0000-4000-8000-000000000004", "name": "Sfx", "bank": "Main", "parent": "Master"})";
  return f;
}

std::vector<float> Sine(double hz, double seconds, std::uint32_t rate, bool decay) {
  std::vector<float> x(static_cast<std::size_t>(seconds * rate));
  for (std::size_t i = 0; i < x.size(); ++i) {
    const double t = double(i) / rate;
    const double env = decay ? std::exp(-t * 6.0) : 1.0;
    x[i] = static_cast<float>(0.5 * env * std::sin(2.0 * 3.14159265358979 * hz * t));
  }
  return x;
}

std::vector<float> Noise(double seconds, std::uint32_t rate) {
  std::vector<float> x(static_cast<std::size_t>(seconds * rate));
  std::uint32_t s = 12345;
  for (auto& v : x) {
    s = s * 1664525u + 1013904223u;
    v = static_cast<float>((double(s >> 8) / double(1u << 24)) - 0.5);
  }
  return x;
}

}  // namespace

SND_TEST(Suggest, EveryRecipeIsARuntimePatchAtAnySetting) {
  SND_REQUIRE(Recipes().size() >= 15u);
  for (const auto& r : Recipes()) {
    SND_CHECK(FindRecipe(r.id) == &r);
    SND_CHECK(!r.keywords.empty());
    std::vector<KnobValues> settings = {DefaultKnobs(r)};
    KnobValues lo, hi;
    for (const auto& k : r.knobs) {
      lo.push_back(k.min - 1000.0f);  // clamped by Build
      hi.push_back(k.max + 1000.0f);
    }
    settings.push_back(lo);
    settings.push_back(hi);
    for (std::uint64_t seed = 1; seed <= 20; ++seed) settings.push_back(Vary(r, DefaultKnobs(r), seed));
    for (const auto& k : settings) {
      const PatchSpec spec = Build(r, k);
      SND_CHECK(spec.nodes.size() <= 16u);
      const auto bytes = EncodeProgram(spec);
      SND_CHECK_EQ(bytes.size(), 12u + 20u * spec.nodes.size());
      SND_CHECK_EQ(spec.endless(), r.endless);
      if (!r.endless) SND_CHECK(spec.LengthSeconds() > 0.0);
    }
  }
}

SND_TEST(Suggest, WordsAndModifiers) {
  const auto q = ParseQuery("低くて長い爆発");
  SND_REQUIRE(!q.hits.empty());
  SND_CHECK_EQ(std::string(q.hits[0].recipe->id), std::string("explosion"));
  SND_CHECK(std::abs(q.modifiers.lengthScale - 2.0f) < 1e-6f);
  SND_CHECK(std::abs(q.modifiers.pitchScale - 0.6f) < 1e-6f);  // 低く (continuative form)
  const auto q2 = ParseQuery("Short RETRO coin pickup");
  SND_REQUIRE(!q2.hits.empty());
  SND_CHECK_EQ(std::string(q2.hits[0].recipe->id), std::string("coin"));
  SND_CHECK(std::abs(q2.modifiers.lengthScale - 0.5f) < 1e-6f);
  SND_CHECK_EQ(q2.modifiers.brightness, 1.0f);
  // ASCII words on word boundaries.
  SND_CHECK(ParseQuery("rune").hits.empty());
  SND_CHECK(ParseQuery("qwerty").hits.empty());
  const auto q3 = ParseQuery("重い足音");
  SND_REQUIRE(!q3.hits.empty());
  SND_CHECK_EQ(std::string(q3.hits[0].recipe->id), std::string("footstep"));
  SND_CHECK(std::abs(q3.modifiers.pitchScale - 0.6f) < 1e-6f);
  const Recipe& step = *q3.hits[0].recipe;
  const auto k = ApplyModifiers(step, DefaultKnobs(step), q3.modifiers);
  SND_CHECK(k[KnobIndex(step, "pitchHz")] < DefaultKnobs(step)[KnobIndex(step, "pitchHz")]);
}

SND_TEST(Suggest, TextSuggestionsAreDeterministic) {
  TextOptions o;
  o.count = 6;
  const auto a = SuggestFromText("レーザー 銃 高い", o);
  const auto b = SuggestFromText("レーザー 銃 高い", o);
  SND_REQUIRE_EQ(a.suggestions.size(), std::size_t{6});
  SND_CHECK_EQ(std::string(a.suggestions[0].recipe->id), std::string("laser"));
  SND_CHECK_EQ(a.suggestions[0].variant, 0u);
  SND_CHECK_EQ(a.suggestions[0].score, 1.0);
  for (std::size_t i = 0; i < a.suggestions.size(); ++i) {
    SND_CHECK(a.suggestions[i].knobs == b.suggestions[i].knobs);
    SND_CHECK(a.suggestions[i].programBytes > 0u);
    SND_CHECK(!a.suggestions[i].reason.empty());
  }
  // Variations differ from the base.
  bool differs = false;
  for (const auto& s : a.suggestions) {
    if (s.recipe == a.suggestions[0].recipe && s.variant > 0) differs |= s.knobs != a.suggestions[0].knobs;
  }
  SND_CHECK(differs);
  SND_CHECK(SuggestFromText("zzzz").suggestions.empty());
}

SND_TEST(Suggest, Features) {
  const std::uint32_t rate = 48000;
  const Features tone = Analyze(Sine(440.0, 0.5, rate, false), rate);
  SND_REQUIRE(!tone.silent);
  SND_CHECK(std::abs(tone.pitchHz - 440.0) < 10.0);
  SND_CHECK(tone.flatness < 0.1);
  SND_CHECK(std::abs(tone.lengthSeconds - 0.5) < 0.03);
  const Features noise = Analyze(Noise(0.5, rate), rate);
  SND_CHECK(noise.flatness > 0.5);
  SND_CHECK(noise.centroidHz > 5000.0);
  const Features pluck = Analyze(Sine(440.0, 2.0, rate, true), rate);
  SND_CHECK(pluck.attackSeconds < 0.05);
  SND_CHECK(pluck.envelope[kEnvelopePoints - 1] > pluck.envelope[0]);  // quieter at the end
  SND_CHECK(Distance(tone, tone) < 1e-9);
  SND_CHECK(Distance(tone, noise) > Distance(tone, Analyze(Sine(450.0, 0.5, rate, false), rate)));
  SND_CHECK(Analyze(std::vector<float>(4800, 0.0f), rate).silent);
  // Stereo mono mix.
  SND_CHECK_EQ(MonoMix({1.0f, 0.0f, 0.5f, 0.5f}, 2), (std::vector<float>{0.5f, 0.5f}));
}

SND_TEST(Suggest, InsertIntoAProjectThatBuilds) {
  ProjectDocument doc;
  SND_REQUIRE(doc.LoadFiles(MiniProject()));
  const auto text = SuggestFromText("爆発", TextOptions{2, 1, 1});
  SND_REQUIRE_EQ(text.suggestions.size(), std::size_t{2});
  InsertOptions o;
  o.bus = "Sfx";
  const auto a = InsertSuggestion(doc, text.suggestions[0], o);
  SND_REQUIRE(a.ok);
  SND_CHECK_EQ(a.name, std::string("SE/Suggest/explosion"));
  const auto b = InsertSuggestion(doc, text.suggestions[1], o);
  SND_REQUIRE(b.ok);
  SND_CHECK_EQ(b.name, std::string("SE/Suggest/explosion_2"));
  o.name = "SE/Suggest/explosion";
  SND_CHECK(!InsertSuggestion(doc, text.suggestions[0], o).ok);  // name taken
  o.name.clear();
  o.bus = "NoSuchBus";
  SND_CHECK(!InsertSuggestion(doc, text.suggestions[0], o).ok);
  SND_CHECK(doc.Undo());  // one step per insert
  SND_CHECK(doc.FindByName("event", "SE/Suggest/explosion_2") == nullptr);
  const DocBuild build = BuildDocument(doc);
  for (const auto& i : build.issues) std::printf("%s\n", i.text.c_str());
  SND_CHECK(build.ok);
  // Every recipe's patch builds as an event.
  for (const auto& r : Recipes()) {
    Suggestion s;
    s.recipe = &r;
    s.knobs = DefaultKnobs(r);
    s.patch = Build(r, s.knobs);
    SND_CHECK(InsertSuggestion(doc, s).ok);
  }
  const DocBuild all = BuildDocument(doc);
  for (const auto& i : all.issues) std::printf("%s\n", i.text.c_str());
  SND_CHECK(all.ok);
}
