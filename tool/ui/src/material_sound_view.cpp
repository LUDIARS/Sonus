// The material table screen's sound parts (material_sound_view.hpp): a material's modal properties
// (D-253) through MaterialEditor, and the contact preview dialog (D-255) through the audition router.
// No rule of its own: the sound is the physics module's (the preview engine computes it).
#include "material_sound_view.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>

#include "editor_util.hpp"
#include "snd/ext.h"
#include "snd/id.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/live_sync.hpp"
#include "snd/tool/material_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/ui/app.hpp"
#include "snd/tool/ui/layout_metrics.hpp"
#include "snd/tool/ui/views.hpp"

namespace snd::tool::ui {
namespace {

constexpr float kRow = 26.0f;

NumberSpec Num(double v, double step, double mn, double mx, int decimals, const char* unit = "") {
  NumberSpec s;
  s.value = v;
  s.step = step;
  s.minValue = mn;
  s.maxValue = mx;
  s.decimals = decimals;
  s.unit = unit;
  return s;
}

// A setter that edits one field of the material's modal properties.
template <typename Edit>
NumberSetter ModalSetter(ProjectDocument* d, const std::string& g, const std::string& m, Edit edit) {
  return [d, g, m, edit](double v, std::uint32_t) {
    MaterialEditor e(*d, g);
    MaterialModal x = e.Modal(m);
    float f = 0.0f;
    if (!ToF32(v, &f)) return false;
    edit(x, f);
    return e.SetModal(m, x);
  };
}

std::vector<PickerItem> MaterialItems(const std::vector<std::string>& mats) {
  std::vector<PickerItem> v;
  for (std::size_t i = 0; i < mats.size(); ++i) v.push_back(PickerItem{std::to_string(i) + ": " + mats[i], std::to_string(i)});
  return v;
}

std::string OutcomeText(const ProjectDocument& d, const ContactOutcome& o) {
  char b[200];
  std::string t = std::string("-> ") + ContactStageName(o.stage);
  if (o.stage == ContactStage::Modal) {
    std::snprintf(b, sizeof b, ": %u modes, strike %.0f Hz", o.modes, static_cast<double>(o.brightnessHz));
    t += b;
  }
  for (const Id e : o.events) {
    std::string name = "?";
    for (const DocObject* x : d.OfKind("event")) {
      if (HashId(x->name()) == e) name = x->name();
    }
    t += " " + name;
  }
  std::snprintf(b, sizeof b, "  volume %.2f  velocity %.2f", static_cast<double>(o.volume), static_cast<double>(o.velocity));
  t += b;
  if (o.belowThreshold) t += "  (a game drops it: below the first layer threshold)";
  return t;
}

// The PHYS chunk of the table's bank in the tool's latest build (LiveSync builds the document every
// few frames); empty when there is none (the engine then reads its loaded banks).
std::vector<std::uint8_t> CurrentPhys(App& app, const DocObject* table) {
  const LiveSync* live = app.session().live();
  if (live == nullptr || table == nullptr || !live->current().ok) return {};
  const ProjectDocument* d = app.document();
  const DocObject* bo = d != nullptr ? d->Resolve("bank", StringAt(table->doc, "bank")) : nullptr;
  const BankImage* bank = bo != nullptr ? live->current().FindBank(bo->name()) : nullptr;
  const ParsedBank* view = bank != nullptr ? bank->view() : nullptr;
  std::uint64_t bytes = 0;
  const std::uint8_t* data = view != nullptr ? view->Chunk(SND_FOURCC('P', 'H', 'Y', 'S'), &bytes) : nullptr;
  return data != nullptr ? std::vector<std::uint8_t>(data, data + bytes) : std::vector<std::uint8_t>{};
}

}  // namespace

void MaterialSound(Kit& kit, const std::string& g, float x, float y, float w, float h) {
  App* app = &kit.app();
  ProjectDocument* d = app->document();
  MaterialView* mv = &app->view().material;
  MaterialEditor me(*d, g);
  const std::string m = mv->material;
  const MaterialModal md = me.Modal(m);
  const bool has = me.HasModal(m);
  kit.Toggle("ma.s.has", "modal sound (Impact / Break of this material ring with these modes)", has, [d, g, m, has] {
    MaterialEditor e(*d, g);
    if (has) {
      e.ClearModal(m);
    } else {
      MaterialModal n;
      n.modes.push_back(ModalMode{});
      n.hardnessHz = 4000.0f;
      n.referenceMassKg = 1.0f;
      e.SetModal(m, n);
    }
  }, x, y, w);
  y += kRow;
  if (!has) {
    kit.Label("ma.s.none", "no modal properties: contacts use the events (pairs, singles, defaults)", x, y, w, 20, 0.5f);
    return;
  }
  const float hw = (w - 8.0f) * 0.5f;
  kit.Toggle("ma.s.analyze", "analyze a WAV (the build finds the modes)", !md.analyzeFile.empty(), [d, g, m, md] {
    MaterialModal n = md;
    if (n.analyzeFile.empty()) {
      n.analyzeFile = "sounds/" + m + ".wav";
    } else {
      n.analyzeFile.clear();
      if (n.modes.empty()) n.modes.push_back(ModalMode{});
    }
    MaterialEditor(*d, g).SetModal(m, n);
  }, x, y, w);
  y += kRow;
  if (!md.analyzeFile.empty()) {
    kit.NameField("ma.s.file", "file", md.analyzeFile, [d, g, m](const std::string& f) {
      if (f.empty()) return false;
      MaterialEditor e(*d, g);
      MaterialModal n = e.Modal(m);
      n.analyzeFile = f;
      return e.SetModal(m, n);
    }, x, y, w, 40);
    y += kRow;
  } else {
    kit.Label("ma.s.modes", "modes: Hz, decay s, amplitude (" + std::to_string(md.modes.size()) + " / 12)", x, y, w - 70, 20, 0.5f);
    kit.Action("ma.s.add", "+ mode", [d, g, m, md] {
      MaterialModal n = md;
      ModalMode next;
      if (!n.modes.empty()) next.hz = std::min(192000.0f, n.modes.back().hz * 2.0f);
      n.modes.push_back(next);
      MaterialEditor(*d, g).SetModal(m, n);
    }, x + w - 64, y, 64, 22, md.modes.size() < MaterialModal::kMaxModes);
    y += 24.0f;
    const std::uint32_t per = static_cast<std::uint32_t>(std::max(1.0f, (h - y - 5.0f * kRow) / kRow));
    const std::size_t modeCount = md.modes.size();
    if (modeCount > 0xFFFFu) return;  // a document no build takes (at most 12 modes)
    const std::uint32_t first = kit.Pager("ma.s.pager", static_cast<std::uint32_t>(modeCount), per, &mv->modePage, x, y, w);
    if (md.modes.size() > per) y += 22.0f;
    const float cw = (w - 30.0f) / 3.0f;
    for (std::uint32_t i = first; i < md.modes.size() && i < first + per; ++i) {
      const std::string id = "ma.s.mode" + std::to_string(i);
      const ModalMode& mo = md.modes[i];
      kit.NumberField(id + ".hz", "", Num(mo.hz, std::max(1.0, mo.hz * 0.02), 1, 192000, 1, "Hz"),
                      ModalSetter(d, g, m, [i](MaterialModal& n, float f) { n.modes[i].hz = f; }), x, y, cw - 2, 0);
      kit.NumberField(id + ".decay", "", Num(mo.decaySeconds, 0.05, 0.001, 60, 3, "s"),
                      ModalSetter(d, g, m, [i](MaterialModal& n, float f) { n.modes[i].decaySeconds = f; }), x + cw, y,
                      cw - 2, 0);
      kit.NumberField(id + ".amp", "", Num(mo.amplitude, 0.05, -16, 16, 3),
                      ModalSetter(d, g, m, [i](MaterialModal& n, float f) { n.modes[i].amplitude = f; }), x + 2 * cw, y,
                      cw - 2, 0);
      kit.Action(id + ".x", "x", [d, g, m, md, i] {
        MaterialModal n = md;
        n.modes.erase(n.modes.begin() + static_cast<std::ptrdiff_t>(i));
        MaterialEditor(*d, g).SetModal(m, n);
      }, x + 3 * cw, y, 26);
      y += kRow;
    }
  }
  y += 4.0f;
  kit.NumberField("ma.s.hard", "hardness", Num(md.hardnessHz, 100, 0, 192000, 0, "Hz"),
                  ModalSetter(d, g, m, [](MaterialModal& n, float f) { n.hardnessHz = f; }), x, y, hw, 64);
  kit.NumberField("ma.s.ref", "ref mass", Num(md.referenceMassKg, 0.1, 0, 1e6, 3, "kg"),
                  ModalSetter(d, g, m, [](MaterialModal& n, float f) { n.referenceMassKg = f; }), x + hw + 8, y, hw, 64);
  y += kRow;
  kit.NumberField("ma.s.decay", "decay x", Num(md.decayScale, 0.1, 0.01, 100, 2),
                  ModalSetter(d, g, m, [](MaterialModal& n, float f) { n.decayScale = f; }), x, y, hw, 64);
  kit.NumberField("ma.s.jitter", "jitter", Num(md.jitterCents, 1, 0, 100, 1, "ct"),
                  ModalSetter(d, g, m, [](MaterialModal& n, float f) { n.jitterCents = f; }), x + hw + 8, y, hw, 64);
  y += kRow;
  kit.Toggle("ma.s.noise", "noise strike (scrape, gravel)", md.noise, [d, g, m, md] {
    MaterialModal n = md;
    n.noise = !n.noise;
    MaterialEditor(*d, g).SetModal(m, n);
  }, x, y, hw);
  kit.NumberField("ma.s.burst", "burst", Num(md.burstMs, 0.5, 0, 100, 1, "ms"),
                  ModalSetter(d, g, m, [](MaterialModal& n, float f) { n.burstMs = f; }), x + hw + 8, y, hw, 64);
  y += kRow + 4.0f;
  const int idx = me.IndexOf(m);
  kit.Action("ma.s.preview", "Preview contact...", [app, idx] {
    const std::uint32_t a = idx < 0 ? 0u : static_cast<std::uint32_t>(idx);
    OpenContactPreview(*app, a, a);
  }, x, y, w);
}

void ModalTemplateRow(Kit& kit, const std::string& g, float x, float y, float w) {
  ProjectDocument* d = kit.app().document();
  MaterialEditor me(*d, g);
  kit.PickField("ma.modaltpl", "modal template", RefName(*d, "event", me.ModalTemplate(), "(none)"),
                "Modal template (routing, 3D, limits of a modal contact sound)",
                [d] { return DocItems(*d, "event", "(none)"); },
                [d, g](const std::string& v) { MaterialEditor(*d, g).SetModalTemplate(v); }, x, y, w, 100);
}

void OpenContactPreview(App& app, std::uint32_t a, std::uint32_t b) {
  MaterialView& mv = app.view().material;
  mv.contactOpen = true;
  mv.contactA = a;
  mv.contactB = b;
  mv.contactResult.clear();
}

void ContactPreviewDialog(Kit& kit, const std::string& g, float width, float height) {
  App* app = &kit.app();
  MaterialView* mv = &app->view().material;
  if (!mv->contactOpen) return;
  ProjectDocument* d = app->document();
  MaterialEditor me(*d, g);
  const std::vector<std::string> mats = me.Materials();
  const std::size_t count = mats.size();
  if (count == 0u || count > 0xFFFFu) {  // PHYS numbers materials with 16 bits
    mv->contactOpen = false;
    return;
  }
  const std::uint32_t n = static_cast<std::uint32_t>(count);
  if (mv->contactA >= n) mv->contactA = 0;
  if (mv->contactB >= n) mv->contactB = 0;
  // The screen under the dialog takes no clicks (an exclusive button under it); Close closes.
  Button(kit.doc(), "ma.cp.scrim", std::string(), [] {}, 0, 0, width, height);
  const float w = std::min(520.0f, width - 20.0f);
  const float h = std::min(240.0f, height - 20.0f);
  const float px = (width - w) * 0.5f, py = (height - h) * 0.5f;
  Panel(kit.doc(), "ma.cp", px, py, w, h, [&] {
    float y = 0.0f;
    const float iw = w - 12.0f;
    kit.Title("ma.cp.title", "Contact preview: the sound a game's physics makes", 0, y, iw - 80);
    kit.Action("ma.cp.close", "Close", [mv] { mv->contactOpen = false; }, iw - 72, y, 72);
    y += 28.0f;
    const float half = (iw - 8.0f) * 0.5f;
    NumberSpec mass = Num(0, 0.1, 0, 1e6, 3, "kg");
    mass.document = false;
    for (int side = 0; side < 2; ++side) {
      std::uint32_t* mat = side == 0 ? &mv->contactA : &mv->contactB;
      double* kg = side == 0 ? &mv->contactMassA : &mv->contactMassB;
      const float cx = side == 0 ? 0.0f : half + 8.0f;
      const std::string sid = side == 0 ? "a" : "b";
      kit.PickField("ma.cp.mat" + sid, side == 0 ? "object A" : "object B", mats[*mat], "Material",
                    [mats] { return MaterialItems(mats); },
                    [mat](const std::string& v) { (void)std::from_chars(v.data(), v.data() + v.size(), *mat); }, cx, y, half, 70);
      mass.value = *kg;
      mass.step = std::max(0.01, *kg * 0.1);
      kit.NumberField("ma.cp.mass" + sid, "mass", mass, [kg](double v, std::uint32_t) {
        float f = 0.0f;
        return ToF32(v, &f) && v >= 0.0 && (*kg = v, true);
      }, cx, y + kRow, half, 70);
      const MaterialModal md = me.Modal(mats[*mat]);
      const std::string what = !me.HasModal(mats[*mat]) ? "no modal properties"
                               : md.Rings()             ? (md.analyzeFile.empty() ? std::to_string(md.modes.size()) + " modes"
                                                                                  : "modes from " + md.analyzeFile)
                                                        : "strike only (does not ring)";
      kit.Label("ma.cp.what" + sid, what, cx, y + 2 * kRow, half, 20, 0.48f);
    }
    y += 3 * kRow + 4.0f;
    NumberSpec imp = Num(mv->contactImpulse, std::max(0.01, mv->contactImpulse * 0.1), 0, 1e9, 3, "N s");
    imp.document = false;
    kit.NumberField("ma.cp.impulse", "impulse", imp, [mv](double v, std::uint32_t) {
      float f = 0.0f;
      return ToF32(v, &f) && v >= 0.0 && (mv->contactImpulse = v, true);
    }, 0, y, half, 70);
    static const char* const kKinds[] = {"impact", "break"};
    kit.PickField("ma.cp.kind", "kind", kKinds[std::min<std::uint32_t>(mv->contactKind, 1u)], "Contact kind", [] {
      return std::vector<PickerItem>{PickerItem{"impact", "0"}, PickerItem{"break", "1"}};
    }, [mv](const std::string& v) { mv->contactKind = v == "1" ? 1u : 0u; }, half + 8.0f, y, half, 70);
    y += kRow + 6.0f;
    AuditionRouter* router = app->workspace().audition;
    std::string why = "no audition router";
    bool ready = false;
    if (router != nullptr && router->target() == AuditionTarget::Game) {
      why = "a game plays contacts from its own physics: switch the audition to the preview";
    } else {
      ready = router != nullptr && router->Ready(&why);
    }
    const DocObject* table = d->Find(g);
    const Id tableId = table != nullptr ? HashId(table->name()) : 0u;
    kit.Action("ma.cp.play", "Play", [router, mv, d, app, tableId, g] {
      ContactAudition c;
      c.table = tableId;
      c.phys = CurrentPhys(*app, d->Find(g));
      c.kind = mv->contactKind == 1u ? ContactKind::Break : ContactKind::Impact;
      c.materialA = mv->contactA;
      c.materialB = mv->contactB;
      (void)ToF32(mv->contactMassA, &c.massA);
      (void)ToF32(mv->contactMassB, &c.massB);
      (void)ToF32(mv->contactImpulse, &c.impulse);
      ContactOutcome o;
      const AuditionResult r = router->PlayContact(c, &o);
      mv->contactResult = r.ok ? OutcomeText(*d, o) : "not played: " + r.error;
      if (!r.ok) app->Message("contact preview: " + r.error);
    }, 0, y, half, 22, ready);
    kit.Action("ma.cp.stop", "Stop", [router] { (void)router->StopAll(); }, half + 8.0f, y, half, 22, ready);
    y += kRow;
    if (!ready) {
      kit.Label("ma.cp.why", "audition: " + why, 0, y, iw, 18, 0.45f);
      y += 20.0f;
    }
    kit.Label("ma.cp.result", mv->contactResult.empty() ? std::string("(computed from the document as it is now, unsaved edits included)")
                                                         : mv->contactResult,
              0, y, iw, 36, 0.48f);
  }, 6.0f);
}

}  // namespace snd::tool::ui
