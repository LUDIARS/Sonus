// Sound-effect suggester screen: ask with words or with a WAV asset of the project, look through
// the suggested runtime patches, turn their knobs, listen, and add one as a new Event. The model is
// suggest::SuggestSession (UI independent); the runtime comes from Workspace::suggest.
#include <algorithm>
#include <cstdio>

#include "editor_util.hpp"
#include "snd/tool/suggest/suggest_session.hpp"
#include "snd/tool/ui/app.hpp"
#include "snd/tool/ui/kit.hpp"
#include "snd/tool/ui/layout_metrics.hpp"
#include "snd/tool/ui/views.hpp"

namespace snd::tool::ui {
namespace {

namespace sg = ::snd::tool::suggest;
constexpr float kAskW = 460.0f;
constexpr float kRow = 26.0f;

std::string Percent(double v) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%.0f%%", v * 100.0);
  return buf;
}

void Ask(Kit& kit, float x, float y, float w, float h) {
  App* app = &kit.app();
  ProjectDocument* d = app->document();
  SuggestViewState* sv = &app->view().suggest;
  SuggestService* service = app->workspace().suggest;
  sg::SuggestSession* s = &sv->session;
  kit.Title("sg.title", "Suggest sound effects (runtime patches)", x, y, w);
  y += 26.0f;
  kit.Tabs("sg.source", {"Words", "WAV asset"}, static_cast<std::uint32_t>(s->source()),
           [s](std::uint32_t i) { s->SetSource(i == 0 ? sg::SuggestSource::Text : sg::SuggestSource::Asset); }, x, y,
           120.0f);
  y += kRow + 4.0f;
  if (s->source() == sg::SuggestSource::Text) {
    kit.NameField("sg.text", "Describe", s->text(), [s, d, sv](const std::string& t) {
      s->SetText(t);
      s->Run(*d, nullptr);
      sv->resultPage = 0;
      return true;
    }, x, y, w);
    y += kRow;
    kit.Action("sg.run", "Suggest", [s, d, sv] {
      s->Run(*d, nullptr);
      sv->resultPage = 0;
    }, x, y, 120.0f);
  } else {
    kit.PickField("sg.asset", "Asset", RefName(*d, "asset", s->asset()), "WAV asset to replace",
                  [d] { return DocItems(*d, "asset"); }, [s](const std::string& g) { s->SetAsset(g); }, x, y, w);
    y += kRow;
    kit.Action("sg.analyse", "Analyse", [s, d, sv, service] {
      s->Run(*d, service != nullptr ? &service->renderer() : nullptr);
      sv->resultPage = 0;
    }, x, y, 120.0f, 22.0f, service != nullptr && !s->asset().empty());
  }
  y += kRow;
  kit.Label("sg.status", s->status(), x, y, w, 20, 0.5f);
  y += 22.0f;
  if (s->pcmBytes() != 0u && s->Selected() != nullptr) {
    kit.Label("sg.saving", "PCM " + std::to_string(s->pcmBytes()) + " B -> PTCH " +
                               std::to_string(s->Selected()->programBytes) + " B", x, y, w, 20, 0.5f);
    y += 22.0f;
  }
  // The suggestions.
  const auto& results = s->results();
  const auto per = static_cast<std::uint32_t>(std::max(1.0f, (h - y - 30.0f) / (kRow * 2.0f)));
  const std::uint32_t first = kit.Pager("sg.page", static_cast<std::uint32_t>(results.size()), per, &sv->resultPage, x, h - 24.0f, w);
  for (std::uint32_t i = first; i < results.size() && i < first + per; ++i) {
    const sg::Suggestion& r = results[i];
    const std::string id = "sg.r." + std::to_string(i);
    const std::string mark = static_cast<int>(i) == s->selected() ? "> " : "  ";
    kit.Action(id, mark + std::to_string(i + 1) + ". " + r.recipe->titleJa + " (" + r.recipe->id + ")  " + Percent(r.score),
               [s, i] { s->Select(static_cast<int>(i)); }, x, y, w);
    kit.Label(id + ".why", r.reason, x + 16.0f, y + 22.0f, w - 16.0f, 18, 0.45f);
    y += kRow * 2.0f;
  }
}

void Detail(Kit& kit, float x, float y, float w, float h) {
  App* app = &kit.app();
  ProjectDocument* d = app->document();
  SuggestViewState* sv = &app->view().suggest;
  SuggestService* service = app->workspace().suggest;
  sg::SuggestSession* s = &sv->session;
  const sg::Suggestion* r = s->Selected();
  if (r == nullptr) {
    kit.Label("sg.none", "Describe a sound (\"低くて長い爆発\", \"short retro coin\") or pick a WAV asset.", x, y, w);
    return;
  }
  kit.Title("sg.sel", std::string(r->recipe->titleJa) + " / " + r->recipe->titleEn, x, y, w);
  y += 26.0f;
  for (std::size_t k = 0; k < r->recipe->knobs.size(); ++k) {
    const sg::Knob& knob = r->recipe->knobs[k];
    NumberSpec sp;
    sp.value = k < r->knobs.size() ? r->knobs[k] : knob.def;
    sp.minValue = knob.min;
    sp.maxValue = knob.max;
    sp.step = knob.logScale ? std::max(0.01, (double(knob.max) - knob.min) / 200.0) : 0.01;
    sp.decimals = knob.logScale ? 1 : 2;
    sp.document = false;
    kit.NumberField("sg.k." + std::string(knob.name), knob.name, sp,
                    [s, k](double v, std::uint32_t) { return s->SetKnob(k, static_cast<float>(v)); }, x, y, w, 110.0f);
    y += kRow;
  }
  char info[96];
  if (r->patch.endless()) {
    std::snprintf(info, sizeof info, "%zu nodes, PTCH %zu B, endless (loop)", r->patch.nodes.size(), r->programBytes);
  } else {
    std::snprintf(info, sizeof info, "%zu nodes, PTCH %zu B, %.2f s", r->patch.nodes.size(), r->programBytes,
                  r->patch.LengthSeconds());
  }
  kit.Label("sg.info", info, x, y, w, 20, 0.5f);
  y += 24.0f;
  const bool listening = service != nullptr && service->Listening();
  kit.Action("sg.listen", listening ? "Stop" : "Listen", [service, s, listening] {
    if (listening) {
      service->StopListening();
      return;
    }
    std::string error;
    if (const sg::Suggestion* sel = s->Selected()) service->Listen(sel->patch, 3.0, false, &error);
  }, x, y, 120.0f, 22.0f, service != nullptr);
  y += kRow + 8.0f;
  kit.Title("sg.add.title", "Add to the project", x, y, w);
  y += 26.0f;
  kit.PickField("sg.add.bus", "Bus", RefName(*d, "bus", sv->bus, "(master)"), "Bus of the new event",
                [d] { return DocItems(*d, "bus", "(master)"); }, [sv](const std::string& g) { sv->bus = g; }, x, y, w);
  y += kRow;
  kit.NameField("sg.add.name", "Event", sv->name.empty() ? std::string("SE/Suggest/") + r->recipe->id : sv->name,
                [sv](const std::string& n) {
                  sv->name = n;
                  return true;
                }, x, y, w);
  y += kRow;
  kit.Action("sg.add", "Add as event", [s, d, sv] {
    sg::InsertOptions o;
    o.bus = sv->bus;
    o.name = sv->name;
    if (s->AddSelected(*d, o).ok) sv->name.clear();
  }, x, y, 160.0f);
  (void)h;
}

}  // namespace

void DeclareSuggest(tela::Document& doc, ViewContext& ctx, float width, float height) {
  Kit kit(doc, ctx);
  if (!NeedDocument(kit, "sg.nodoc", width)) return;
  const float askW = std::min(kAskW, width * 0.55f);
  Panel(doc, "sg.ask", 0, 0, askW, height, [&] { Ask(kit, 0, 0, askW - 12, height - 12); }, 6.0f);
  const float dx = askW + 8.0f, dw = std::max(200.0f, width - dx);
  Panel(doc, "sg.detail", dx, 0, dw, height, [&] { Detail(kit, 0, 0, dw - 12, height - 12); }, 6.0f);
}

}  // namespace snd::tool::ui
