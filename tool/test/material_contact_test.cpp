// The material table's sound in the tool (D-253, D-255): the materials' modal properties in the
// editor model (set / read back / ranges / rename and removal follow / resolution), and the contact
// preview: the preview engine resolves and plays a contact of two materials from the build's PHYS
// table with the physics module's rule (heavier objects ring lower, as in a game), through the
// audition router (a game cannot: its own physics plays contacts).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "snd/ext.h"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/material_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/preview/preview_engine.hpp"

using namespace snd::tool;

namespace {

std::string G(std::uint32_t n) {
  char b[48];
  std::snprintf(b, sizeof b, "d0c00000-0000-4000-8000-%012x", n);
  return b;
}

struct Counter {  // deterministic GUIDs
  std::uint64_t n = 0;
  std::uint64_t operator()() { return 0x1111111111111111ull * (++n); }
};

void LoadBase(ProjectDocument& doc, const std::map<std::string, std::string>& files) {
  doc.LoadFiles(files, std::string());
  doc.SetRandom(Counter{});
}

std::map<std::string, std::string> Files() {
  std::map<std::string, std::string> f;
  f["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(100) + "\", \"name\": \"Doc\", \"formatVersion\": 1}";
  f["banks/Main.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(1) + "\", \"name\": \"Main\"}";
  f["buses/Master.json"] = "{\"type\": \"bus\", \"guid\": \"" + G(2) + "\", \"name\": \"Master\", \"master\": true}";
  f["categories/SE.json"] = "{\"type\": \"category\", \"guid\": \"" + G(5) + "\", \"name\": \"SE\"}";
  f["events/Hit.json"] = "{\"type\": \"event\", \"guid\": \"" + G(220) + "\", \"name\": \"SE/Hit\", \"bank\": \"Main\", "
                         "\"tracks\": [{\"clips\": [{\"synth\": {\"kind\": \"oscillator\", \"waveform\": \"sine\", "
                         "\"frequencyHz\": 440}}]}]}";
  f["events/Wood.json"] = "{\"type\": \"event\", \"guid\": \"" + G(221) + "\", \"name\": \"SE/Wood\", \"bank\": \"Main\", "
                          "\"tracks\": [{\"clips\": [{\"synth\": {\"kind\": \"oscillator\", \"waveform\": \"sine\", "
                          "\"frequencyHz\": 330}}]}]}";
  f["materials/Phys.json"] = "{\"type\": \"materialTable\", \"guid\": \"" + G(210) +
                             "\", \"name\": \"Phys/Default\", \"bank\": \"Main\", "
                             "\"materials\": [\"metal\", \"rubber\", \"wood\"], "
                             "\"single\": {\"wood\": {\"impact\": \"SE/Wood\"}}}";
  return f;
}

MaterialModal Bell() {
  MaterialModal m;
  m.modes = {ModalMode{1000.0f, 2.0f, 0.4f}};
  m.hardnessHz = 6000.0f;
  m.referenceMassKg = 1.0f;
  return m;
}

// Zero crossings per frame of the left channel of interleaved stereo.
double CrossingRate(const std::vector<float>& lr) {
  std::size_t n = 0, frames = lr.size() / 2;
  for (std::size_t i = 1; i < frames; ++i) {
    if ((lr[2 * i] >= 0.0f) != (lr[2 * (i - 1)] >= 0.0f)) ++n;
  }
  return frames > 1 ? static_cast<double>(n) / static_cast<double>(frames - 1) : 0.0;
}
double Rms(const std::vector<float>& x) {
  double s = 0.0;
  for (float v : x) s += static_cast<double>(v) * v;
  return x.empty() ? 0.0 : std::sqrt(s / static_cast<double>(x.size()));
}

}  // namespace

SND_TEST(MaterialContact, ModalPropertiesInTheModel) {
  ProjectDocument doc;
  LoadBase(doc, Files());
  MaterialEditor m(doc, G(210));
  SND_REQUIRE(m.valid());
  SND_CHECK(!m.HasModal("metal"));
  SND_CHECK(!m.Modal("metal").Rings());
  SND_CHECK(m.SetModal("metal", Bell()));
  SND_CHECK(m.HasModal("metal"));
  MaterialModal back = m.Modal("metal");
  SND_REQUIRE_EQ(back.modes.size(), std::size_t{1});
  SND_CHECK_EQ(back.modes[0].hz, 1000.0f);
  SND_CHECK_EQ(back.modes[0].decaySeconds, 2.0f);
  SND_CHECK_EQ(back.hardnessHz, 6000.0f);
  SND_CHECK_EQ(back.decayScale, 1.0f);  // the build's default, not written
  SND_CHECK(FindPath(doc.Find(G(210))->doc, "modal.metal.decayScale") == nullptr);
  SND_CHECK(back.Rings());
  // A strike-only material (no modes): takes part, does not ring.
  MaterialModal soft;
  soft.hardnessHz = 300.0f;
  soft.noise = true;
  soft.burstMs = 4.0f;
  SND_CHECK(m.SetModal("rubber", soft));
  SND_CHECK(!m.Modal("rubber").Rings() && m.Modal("rubber").noise);
  SND_CHECK_EQ(StringAt(doc.Find(G(210))->doc, "modal.rubber.excitation"), std::string("noise"));
  // Out of range: refused, nothing changes.
  MaterialModal bad = Bell();
  bad.modes[0].hz = 0.5f;
  SND_CHECK(!m.SetModal("metal", bad));
  bad = Bell();
  bad.modes.assign(13, ModalMode{});
  SND_CHECK(!m.SetModal("metal", bad));
  bad = Bell();
  bad.decayScale = 0.0f;
  SND_CHECK(!m.SetModal("metal", bad));
  bad = Bell();
  bad.hardnessHz = std::nanf("");
  SND_CHECK(!m.SetModal("metal", bad));
  SND_CHECK(!m.SetModal("stone", Bell()));  // unknown material
  SND_CHECK_EQ(m.Modal("metal").modes.size(), std::size_t{1});
  // Analyze: the file is written in "analyze", its other members stay.
  SND_REQUIRE(doc.Set(G(210), "modal.wood", json::MakeObject()));
  json::Value an = json::MakeObject();
  json::Add(an, "file", String("audio/tone.wav"));
  json::Add(an, "modes", Number(4));
  SND_REQUIRE(doc.Set(G(210), "modal.wood.analyze", an));
  MaterialModal w = m.Modal("wood");
  SND_CHECK_EQ(w.analyzeFile, std::string("audio/tone.wav"));
  SND_CHECK(w.Rings());
  w.hardnessHz = 2000.0f;
  SND_CHECK(m.SetModal("wood", w));
  SND_CHECK_EQ(NumberAt(doc.Find(G(210))->doc, "modal.wood.analyze.modes", 0), 4.0);
  SND_CHECK(m.ClearModal("wood"));
  SND_CHECK(!m.HasModal("wood"));
  // Template.
  SND_CHECK(m.SetModalTemplate(G(220)));
  SND_CHECK_EQ(m.ModalTemplate(), G(220));
  SND_CHECK(!m.SetModalTemplate(G(2)));  // not an event
  // Resolution: pair -> modal (Impact / Break) -> singles.
  MaterialResolution r = m.Resolve(0, 1, ContactKind::Impact);
  SND_CHECK_EQ(r.source, std::string("modal"));
  SND_CHECK(r.events == std::vector<std::string>{G(220)});
  SND_CHECK_EQ(m.Resolve(0, 1, ContactKind::Slide).source, std::string("none"));
  SND_CHECK_EQ(m.Resolve(1, 2, ContactKind::Impact).source, std::string("single"));  // rubber does not ring
  SND_CHECK(m.SetPair("metal", "rubber", G(221)));
  SND_CHECK_EQ(m.Resolve(0, 1, ContactKind::Impact).source, std::string("pair"));
  SND_CHECK(m.SetPair("metal", "rubber", ""));
  for (const MaterialResolution& f : m.Fallbacks()) SND_CHECK(f.source != "modal");
  // Rename and removal follow.
  SND_CHECK(m.RenameMaterial("metal", "steel"));
  SND_CHECK(m.HasModal("steel") && !m.HasModal("metal"));
  SND_CHECK(m.RemoveMaterial("steel"));
  SND_CHECK(FindPath(doc.Find(G(210))->doc, "modal.steel") == nullptr);
  // The document builds without warnings about the members it wrote.
  const std::vector<DocIssue> issues = CheckDocument(doc);
  for (const DocIssue& i : issues) {
    if (i.file.find("Phys") != std::string::npos) snd::test::Note("%s", i.text.c_str());
    SND_CHECK(i.file.find("Phys") == std::string::npos);
  }
}

namespace {

struct Engine {
  ProjectDocument doc;
  DocBuild build;
  std::unique_ptr<preview::PreviewEngine> engine;
  bool ok = false;
  explicit Engine(bool withModal) {
    LoadBase(doc, Files());
    MaterialEditor m(doc, G(210));
    if (withModal) {
      MaterialModal soft;
      soft.hardnessHz = 300.0f;
      ok = m.SetModal("metal", Bell()) && m.SetModal("rubber", soft) && m.SetModalTemplate(G(220));
    } else {
      ok = true;
    }
    build = BuildDocument(doc);
    if (!build.ok) {
      for (const DocIssue& i : build.issues) snd::test::Note("%s", i.text.c_str());
      ok = false;
      return;
    }
    preview::PreviewEngineDesc d;
    d.liveLink = false;
    std::string err;
    engine = preview::PreviewEngine::Create(d, &err);
    ok = ok && engine != nullptr && engine->LoadBuild(build, &err);
    if (!err.empty()) snd::test::Note("engine: %s", err.c_str());
  }
  std::vector<std::uint8_t> Phys() const {
    const BankImage* b = build.FindBank("Main");
    std::uint64_t bytes = 0;
    const std::uint8_t* p = b != nullptr && b->view() != nullptr ? b->view()->Chunk(SND_FOURCC('P', 'H', 'Y', 'S'), &bytes) : nullptr;
    return p != nullptr ? std::vector<std::uint8_t>(p, p + bytes) : std::vector<std::uint8_t>{};
  }
};

ContactAudition Hit(float massA, float massB) {
  ContactAudition c;
  c.table = snd::HashId("Phys/Default");
  c.materialA = 0;  // metal
  c.materialB = 1;  // rubber
  c.massA = massA;
  c.massB = massB;
  c.impulse = 50.0f;
  return c;
}

}  // namespace

SND_TEST(MaterialContact, PreviewEnginePlaysTheContact) {
  Engine e(true);
  SND_REQUIRE(e.ok);
  SND_CHECK(e.engine->SupportsContacts());
  // From the engine's loaded banks.
  ContactOutcome o;
  SND_REQUIRE(e.engine->PlayContact(Hit(1.0f, 1.0f), &o));
  SND_CHECK(o.stage == ContactStage::Modal);
  SND_CHECK_EQ(o.modalTemplate, snd::HashId("SE/Hit"));
  SND_CHECK_EQ(o.modes, 1u);
  SND_CHECK(o.brightnessHz > 0.0f && o.brightnessHz <= 300.0f);  // the soft partner darkens the strike
  SND_CHECK_EQ(o.playbacks.size(), std::size_t{1});
  SND_CHECK(!o.belowThreshold);
  std::vector<float> out;
  e.engine->Render(40, &out);
  SND_CHECK(Rms(out) > 1e-3);
  // From the given PHYS chunk (the tool's latest build): the same outcome.
  ContactAudition c = Hit(1.0f, 1.0f);
  c.phys = e.Phys();
  SND_REQUIRE(!c.phys.empty());
  ContactOutcome o2;
  SND_REQUIRE(e.engine->PlayContact(c, &o2));
  SND_CHECK(o2.stage == ContactStage::Modal && o2.modes == o.modes);
  SND_CHECK_EQ(o2.volume, o.volume);
  SND_CHECK_EQ(o2.velocity, o.velocity);
  // Rubber x wood: no side rings -> wood's single event.
  ContactAudition rw = Hit(1.0f, 1.0f);
  rw.materialA = 1;
  rw.materialB = 2;
  ContactOutcome o3;
  SND_REQUIRE(e.engine->PlayContact(rw, &o3));
  SND_CHECK(o3.stage == ContactStage::Single);
  SND_CHECK(o3.events == std::vector<snd::Id>{snd::HashId("SE/Wood")});
  // Refusals.
  ContactAudition slide = Hit(1.0f, 1.0f);
  slide.kind = ContactKind::Slide;
  ContactOutcome o4;
  SND_CHECK(!e.engine->PlayContact(slide, &o4));
  SND_CHECK(!o4.error.empty());
  ContactAudition none = Hit(1.0f, 1.0f);
  none.table = snd::HashId("Phys/None");
  SND_CHECK(!e.engine->PlayContact(none, &o4));
  ContactAudition quiet = Hit(1.0f, 1.0f);
  quiet.impulse = 0.01f;
  SND_REQUIRE(e.engine->PlayContact(quiet, &o4));
  SND_CHECK(o4.belowThreshold);
}

// The result of the two objects: heavier objects (8 kg, reference 1 kg) ring an octave lower.
SND_TEST(MaterialContact, MassesChangeTheSound) {
  auto rate = [](float mass) -> double {
    Engine e(true);
    ContactOutcome o;
    SND_CHECK(e.ok);
    if (!e.ok || !e.engine->PlayContact(Hit(mass, mass), &o)) return 0.0;
    std::vector<float> out;
    e.engine->Render(4, nullptr);  // past the strike
    e.engine->Render(24, &out);
    SND_CHECK(Rms(out) > 1e-3);
    return CrossingRate(out);
  };
  const double light = rate(1.0f);
  const double heavy = rate(8.0f);
  snd::test::Note("crossing rate light %.5f heavy %.5f (ratio %.4f)", light, heavy, heavy / light);
  SND_CHECK(light > 0.0);
  SND_CHECK_NEAR(heavy / light, 0.5, 0.03);
}

SND_TEST(MaterialContact, TheRouterSendsContactsToThePreviewOnly) {
  Engine e(true);
  SND_REQUIRE(e.ok);
  AuditionRouter router;
  router.Bind(nullptr, e.engine.get());
  router.SetTarget(AuditionTarget::Preview);
  ContactOutcome o;
  const AuditionResult r = router.PlayContact(Hit(1.0f, 1.0f), &o);
  SND_REQUIRE(r.ok);
  SND_CHECK(r.playback != 0u && router.playing().size() == 1u);
  SND_CHECK(o.stage == ContactStage::Modal);
  ContactAudition quiet = Hit(1.0f, 1.0f);
  quiet.impulse = 0.01f;
  const AuditionResult q = router.PlayContact(quiet);
  SND_CHECK(q.ok && q.unsupported.size() == 1u);  // a game would drop it: said
  router.SetTarget(AuditionTarget::Game);
  const AuditionResult g = router.PlayContact(Hit(1.0f, 1.0f), &o);
  SND_CHECK(!g.ok);
  SND_CHECK(g.error.find("own physics") != std::string::npos);
  // An engine that does not implement contacts says so.
  struct Plain final : IPreviewEngine {
    bool LoadBuild(const DocBuild&, std::string*) override { return true; }
    bool PutFile(const std::string&, const std::vector<std::uint8_t>&) override { return true; }
    std::string PutRebuiltBank(const std::string&, const std::vector<std::uint8_t>&) override { return {}; }
    snd::livelink::IConnector* connector() override { return nullptr; }
    std::uint64_t projectBuildHash() const override { return 0; }
    std::uint64_t Play(snd::Id, const EmitterPose*) override { return 0; }
    bool MoveEmitter(std::uint64_t, const EmitterPose&) override { return false; }
    bool SetListener(const ListenerPose&) override { return false; }
    bool SetParam(snd::Id, float) override { return false; }
    bool SetMusicState(std::uint64_t, snd::Id, std::uint64_t) override { return false; }
    bool Stop(std::uint64_t) override { return false; }
    std::uint32_t StopAll() override { return 0; }
    std::uint64_t NextBlock() const override { return 0; }
    std::uint32_t Render(std::uint32_t, std::vector<float>*) override { return 0; }
    void Pump() override {}
    PreviewStatus Status() const override { return {}; }
    double StreamPrimeMs() const override { return 0.0; }
  } plain;
  AuditionRouter r2;
  r2.Bind(nullptr, &plain);
  r2.SetTarget(AuditionTarget::Preview);
  SND_CHECK(!plain.SupportsContacts());
  const AuditionResult p = r2.PlayContact(Hit(1.0f, 1.0f));
  SND_CHECK(!p.ok && p.error.find("does not play") != std::string::npos);
}
