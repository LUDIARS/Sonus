// The material table screen: materials and their numbers (renumbering said), single events,
// footsteps, defaults, the symmetric pair table (a scrolled 8 x 8 window), the resolution of a
// contact, the strength curves and a test input against EvaluateStrength, the materials' modal
// sound (the Sound tab, the modal template) and the contact preview dialog (D-255).
#include <cmath>

#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/material_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/preview/preview_engine.hpp"
#include "ui_editor_helpers.hpp"

using namespace snd::tool;
using namespace edtest;

namespace {

const std::string kPhys = doctest::G(210);

std::map<std::string, std::string> Files(int materials = 2) {
  using doctest::G;
  std::map<std::string, std::string> f = doctest::BaseFiles();
  for (int i = 0; i < 5; ++i) {
    f["events/M" + std::to_string(i) + ".json"] = "{\"type\": \"event\", \"guid\": \"" + G(200 + i) + "\", \"name\": \"SE/M" +
                                                  std::to_string(i) + "\", \"bank\": \"Main\"}";
  }
  std::string mats = "\"metal\", \"wood\"";
  for (int i = 2; i < materials; ++i) mats += ", \"m" + std::to_string(i) + "\"";
  f["materials/Phys.json"] = "{\"type\": \"materialTable\", \"guid\": \"" + G(210) + "\", \"name\": \"Phys/Default\", \"bank\": \"Main\", "
                             "\"materials\": [" + mats + "], \"single\": {\"metal\": {\"impact\": \"SE/M0\"}}}";
  return f;
}

}  // namespace

SND_TEST(ToolUiMaterial, MaterialsSinglesPairsAndResolution) {
  Editor t(ui::Screen::Material, 1280, 800, 1.0f, Files());
  SND_REQUIRE(t.app.view().material.table == kPhys);
  MaterialEditor me(t.doc, kPhys);
  SND_CHECK(t.app.view().material.material == "metal");
  SND_CHECK(t.Label("ma.mat." + ui::NameKey("metal") + "").find("0: metal") != std::string::npos);
  SND_CHECK(t.Label("ma.p.single0").find("SE/M0") == 0u);
  // A new material at the end keeps the numbers; moving it up renumbers.
  SND_REQUIRE(t.Click("ma.mat.add"));
  SND_CHECK_EQ(me.Materials().size(), 3u);
  SND_CHECK(t.app.view().material.material == "material1");
  SND_REQUIRE(t.Click("ma.mat.up"));
  SND_CHECK_EQ(me.IndexOf("material1"), 1);
  SND_CHECK(t.Label("ma.renumbered").find("1->2") != std::string::npos);
  // Singles and footsteps of wood.
  SND_REQUIRE(t.Click("ma.mat." + ui::NameKey("wood") + ""));
  SND_CHECK(t.app.view().material.material == "wood");
  SND_REQUIRE(t.Pick("ma.p.single1", "SE/M1"));
  SND_CHECK_EQ(me.Single("wood", ContactKind::Slide), doctest::G(201));
  SND_REQUIRE(t.Pick("ma.p.foot", "SE/M3"));
  SND_CHECK_EQ(me.Footstep("wood"), doctest::G(203));
  // The pair cell metal x wood (row 0, column 2), shown on both sides.
  SND_REQUIRE(t.Pick("ma.pair." + ui::NameKey("metal") + "." + ui::NameKey("wood") + "", "SE/M2"));
  SND_CHECK_EQ(me.Pair("metal", "wood"), doctest::G(202));
  SND_CHECK(t.Label("ma.pair." + ui::NameKey("wood") + "." + ui::NameKey("metal") + "").find("SE/M2") == 0u);
  // Resolution of metal x wood: the pair.
  SND_REQUIRE(t.Pick("ma.res.b", "2: wood"));
  SND_CHECK(t.Label("ma.res.text").find("pair: SE/M2") != std::string::npos);
  SND_REQUIRE(t.Pick("ma.def3", "SE/M4"));
  SND_CHECK_EQ(me.Default(ContactKind::Break), doctest::G(204));
  SND_CHECK(t.Has("ma.fb.title"));
}

SND_TEST(ToolUiMaterial, StrengthCurvesAndTestInput) {
  Editor t(ui::Screen::Material, 1280, 800, 1.0f, Files());
  MaterialEditor me(t.doc, kPhys);
  SND_REQUIRE(t.Click("ma.p.imp3.inc"));  // full velocity 100 -> 110
  SND_CHECK_NEAR(me.Curves("metal").impulseToVelocity[3], 110.0f, 1e-3f);
  SND_REQUIRE(t.Click("ma.p.ms1.inc"));
  SND_CHECK_NEAR(me.Curves("metal").massToPitchCents[1], 10.0f, 1e-4f);
  SND_REQUIRE(t.Click("ma.t.impulse"));
  t.ClearEntry();
  t.Type("55");
  const StrengthResult r = EvaluateStrength(me.Curves("metal"), 55.0f, 1.0f, 1.0f);
  char b[64];
  std::snprintf(b, sizeof b, "velocity %.3f", r.velocity);
  SND_CHECK(t.Label("ma.t.result").find(b) != std::string::npos);
  SND_CHECK(t.Has("ma.t.plot"));
}

SND_TEST(ToolUiMaterial, ManyMaterialsScrollThePairWindow) {
  Editor t(ui::Screen::Material, 1280, 800, 1.0f, Files(20));
  SND_CHECK(t.Has("ma.pair." + ui::NameKey("m7") + "." + ui::NameKey("m7") + ""));  // the window: materials 0..7
  SND_CHECK(!t.Has("ma.pair." + ui::NameKey("m8") + "." + ui::NameKey("metal") + ""));
  SND_CHECK(t.Label("ma.pair.row.0").find("0 metal") == 0u);
  SND_REQUIRE(t.Click("ma.pair.down"));
  SND_CHECK(t.Label("ma.pair.row.0").find("1 wood") == 0u);
  for (int i = 0; i < 30; ++i) t.Click("ma.pair.right");
  SND_CHECK_EQ(t.app.view().material.pairCol, 12u);  // 20 - 8: clamped
  SND_CHECK(t.app.runtime().elements().size() < ui::kMaxElements);
}

namespace {

std::map<std::string, std::string> SoundFiles() {
  std::map<std::string, std::string> f = Files(3);
  f["events/Hit.json"] = "{\"type\": \"event\", \"guid\": \"" + doctest::G(220) + "\", \"name\": \"SE/Hit\", "
                         "\"bank\": \"Main\", \"tracks\": [{\"clips\": [{\"synth\": {\"kind\": \"oscillator\", "
                         "\"waveform\": \"sine\", \"frequencyHz\": 440}}]}]}";
  return f;
}
void RingingMetal(ProjectDocument& d) {
  MaterialEditor m(d, kPhys);
  MaterialModal bell;
  bell.modes = {ModalMode{1000.0f, 2.0f, 0.4f}};
  bell.hardnessHz = 6000.0f;
  bell.referenceMassKg = 1.0f;
  (void)m.SetModal("metal", bell);
  (void)m.SetModalTemplate(doctest::G(220));
}

}  // namespace

SND_TEST(ToolUiMaterial, SoundTabEditsTheModalProperties) {
  Editor t(ui::Screen::Material, 1280, 800, 1.0f, SoundFiles());
  MaterialEditor me(t.doc, kPhys);
  SND_REQUIRE(t.Click("ma.p.tab.1"));
  SND_CHECK_EQ(t.app.view().material.propsTab, 1u);
  SND_CHECK(!me.HasModal("metal"));
  SND_REQUIRE(t.Click("ma.s.has"));  // on: one mode, a hardness, the reference mass
  SND_REQUIRE(me.HasModal("metal"));
  SND_CHECK_EQ(me.Modal("metal").modes.size(), 1u);
  SND_REQUIRE(t.Click("ma.s.add"));
  SND_CHECK_EQ(me.Modal("metal").modes.size(), 2u);
  SND_CHECK_NEAR(me.Modal("metal").modes[1].hz, 880.0f, 1e-3f);  // an octave above the last
  SND_REQUIRE(t.Click("ma.s.mode0.hz.inc"));
  SND_CHECK(me.Modal("metal").modes[0].hz > 440.0f);
  SND_REQUIRE(t.Click("ma.s.ref.inc"));
  SND_CHECK_NEAR(me.Modal("metal").referenceMassKg, 1.1f, 1e-4f);
  SND_REQUIRE(t.Click("ma.s.noise"));
  SND_CHECK(me.Modal("metal").noise);
  SND_REQUIRE(t.Click("ma.s.mode1.x"));
  SND_CHECK_EQ(me.Modal("metal").modes.size(), 1u);
  // The template on the pairs panel, the resolution says "modal".
  SND_REQUIRE(t.Pick("ma.modaltpl", "SE/Hit"));
  SND_CHECK_EQ(me.ModalTemplate(), doctest::G(220));
  SND_CHECK(t.Label("ma.res.text").find("modal: SE/Hit") != std::string::npos);
  SND_REQUIRE(t.Click("ma.s.has"));  // off again
  SND_CHECK(!me.HasModal("metal"));
}

SND_TEST(ToolUiMaterial, ContactPreviewDialogPlaysTheContact) {
  // The preview engine on the same document as built.
  ProjectDocument built;
  doctest::LoadBase(built, SoundFiles());
  RingingMetal(built);
  const DocBuild b = BuildDocument(built);
  SND_REQUIRE(b.ok);
  preview::PreviewEngineDesc pd;
  pd.liveLink = false;
  std::string err;
  std::unique_ptr<preview::PreviewEngine> engine = preview::PreviewEngine::Create(pd, &err);
  SND_REQUIRE(engine != nullptr && engine->LoadBuild(b, &err));
  AuditionRouter router;
  router.Bind(nullptr, engine.get());
  router.SetTarget(AuditionTarget::Preview);
  ui::Workspace ws;
  ws.preview = engine.get();
  ws.audition = &router;
  Editor t(ui::Screen::Material, 1280, 800, 1.0f, SoundFiles(), ws, &RingingMetal);
  SND_CHECK(!t.Has("ma.cp"));
  SND_REQUIRE(t.Click("ma.res.preview"));  // metal x metal
  SND_CHECK(t.app.view().material.contactOpen);
  SND_REQUIRE(t.Has("ma.cp.play"));
  SND_REQUIRE(t.Pick("ma.cp.matb", "1: wood"));
  SND_CHECK_EQ(t.app.view().material.contactB, 1u);
  SND_CHECK(t.Label("ma.cp.whata").find("1 modes") != std::string::npos);
  SND_CHECK(t.Label("ma.cp.whatb").find("no modal") != std::string::npos);
  SND_REQUIRE(t.Click("ma.cp.massa.inc"));
  SND_CHECK_NEAR(t.app.view().material.contactMassA, 1.1, 1e-9);
  SND_REQUIRE(t.Click("ma.cp.play"));
  SND_CHECK(t.app.view().material.contactResult.find("modal: 1 modes") != std::string::npos);
  SND_CHECK(t.Label("ma.cp.result").find("modal") != std::string::npos);
  SND_CHECK_EQ(router.playing().size(), 1u);
  std::vector<float> out;
  engine->Render(20, &out);
  double sum = 0.0;
  for (float v : out) sum += static_cast<double>(v) * v;
  SND_CHECK(sum > 1e-3);
  // A game target cannot: the button is off and says why.
  router.SetTarget(AuditionTarget::Game);
  t.Frame();
  SND_CHECK(t.Label("ma.cp.why").find("own physics") != std::string::npos);
  router.SetTarget(AuditionTarget::Preview);
  SND_REQUIRE(t.Click("ma.cp.close"));
  SND_CHECK(!t.app.view().material.contactOpen);
  SND_CHECK(!t.Has("ma.cp"));
}
