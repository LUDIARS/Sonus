// The sound-effect suggester screen: words -> suggestions, selecting one, turning a knob, adding it as
// an Event (one undo step); a WAV asset analysed through the suggest service (the runtime); and
// without a service the analysis says it cannot run.
#include "snd/test/test.hpp"
#include "snd/tool/suggest/suggest_session.hpp"
#include "snd/tool/ui/services.hpp"
#include "ui_editor_helpers.hpp"

using namespace snd::tool;
using namespace edtest;

namespace {

ui::Workspace WithSuggest(ui::SuggestService* s) {
  ui::Workspace w;
  w.suggest = s;
  return w;
}

}  // namespace

SND_TEST(ToolUiSuggest, WordsSelectTurnAndAdd) {
  std::unique_ptr<ui::SuggestService> service = ui::MakeSuggestService();
  Editor t(ui::Screen::Suggest, 1280, 800, 1.0f, doctest::BaseFiles(), WithSuggest(service.get()));
  SND_CHECK(t.Has("sg.none"));
  SND_REQUIRE(t.Click("sg.text"));
  t.Type("short retro coin");
  const auto& session = t.app.view().suggest.session;
  SND_REQUIRE(!session.results().empty());
  SND_CHECK_EQ(std::string(session.results()[0].recipe->id), std::string("coin"));
  SND_CHECK(t.Has("sg.r.0") && t.Has("sg.r.0.why"));
  SND_CHECK(t.Has("sg.k.pitchHz") && t.Has("sg.listen") && t.Has("sg.add"));
  // Select the second suggestion and turn its length up.
  SND_REQUIRE(t.Click("sg.r.1"));
  SND_CHECK_EQ(session.selected(), 1);
  const float before = session.Selected()->knobs[1];
  SND_REQUIRE(t.Click("sg.k.lengthMs.inc"));
  SND_CHECK(session.Selected()->knobs[1] > before);
  // Add it on the Sfx bus: a new event, one undo step.
  SND_REQUIRE(t.Pick("sg.add.bus", "Sfx"));
  const std::size_t undo0 = t.doc.UndoCount();
  SND_REQUIRE(t.Click("sg.add"));
  const DocObject* e = t.doc.FindByName("event", "SE/Suggest/coin");
  SND_REQUIRE(e != nullptr);
  SND_CHECK_EQ(StringAt(e->doc, "tracks[0].clips[0].synth.kind"), std::string("patch"));
  SND_CHECK_EQ(t.doc.UndoCount(), undo0 + 1u);
  SND_CHECK(t.Label("sg.status").find("SE/Suggest/coin") != std::string::npos);
  // Words it does not know.
  SND_REQUIRE(t.Click("sg.text"));
  t.ClearEntry();
  t.Type("qwerty");
  SND_CHECK(session.results().empty());
  SND_CHECK(t.Has("sg.none"));
}

SND_TEST(ToolUiSuggest, AnalyseAWavAsset) {
  std::unique_ptr<ui::SuggestService> service = ui::MakeSuggestService();
  Editor t(ui::Screen::Suggest, 1280, 800, 1.0f, doctest::BaseFiles(), WithSuggest(service.get()));
  SND_REQUIRE(t.Click("sg.source.1"));
  SND_REQUIRE(t.Pick("sg.asset", "tone"));
  SND_REQUIRE(t.Click("sg.analyse"));
  const auto& session = t.app.view().suggest.session;
  SND_REQUIRE(!session.results().empty());
  SND_CHECK(session.pcmBytes() > 0u);
  SND_CHECK(t.Has("sg.saving"));
}

SND_TEST(ToolUiSuggest, NoServiceNoAnalysis) {
  Editor t(ui::Screen::Suggest);
  SND_REQUIRE(t.Click("sg.source.1"));
  SND_REQUIRE(t.Pick("sg.asset", "tone"));
  t.app.view().suggest.session.Run(t.doc, nullptr);
  SND_CHECK(t.app.view().suggest.session.results().empty());
  SND_CHECK(!t.app.view().suggest.session.status().empty());
}
