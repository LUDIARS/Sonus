// Output profiles in the tool (WP-11): the document kind and the editor model (setters, D-177, references, undo).
// Split by theme (each file within the static analysis time limit; shared rig: output_profile_rig.hpp):
// the document kind and the editor model in output_profile_editor_test.cpp, what the runtime would choose and the
// member table in output_profile_resolve_test.cpp, live edits in output_profile_live_test.cpp, every OPRF column of
// a hand-made bank against core's edit rule in output_profile_live_columns_test.cpp, the members' values and the
// thread's FTZ / DAZ in output_profile_values_test.cpp, the device preview, the audition router and the event-log
// line in output_profile_router_test.cpp.
// Expected winners come from the selection rule of project-format.md "outputProfile" (specificity:
// transports 2 + speakerLayouts 1, then priority, then the later bank, then the row = name order).
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <thread>

#include "doc_fixture.hpp"
#include "live_fixture.hpp"
#include "output_profile_rig.hpp"
#include "snd/buildtool/bank_writer.hpp"
#include "snd/buildtool/float_conversion.hpp"
#include "snd/core/core.hpp"
#include "snd/format/bank_check.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/internal/notify.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/session.hpp"

using namespace snd::tool;
using namespace doctest;
namespace bf = snd::bank_format;
namespace ll = snd::livelink;
namespace prof = snd::core::profile;
using namespace snd::tool::oprftest;

namespace {

std::vector<std::string> Keys(const json::Value& o) {
  std::vector<std::string> k;
  for (const json::Member& m : o.members) k.push_back(m.first);
  return k;
}

}  // namespace

// --- the document kind ---------------------------------------------------------------------------
SND_TEST(OutputProfileEditor, KindFolderOrderAndUndo) {
  SND_CHECK(IsObjectKind("outputProfile"));
  SND_CHECK_EQ(std::string(KindFolder("outputProfile")), std::string("outputProfiles"));
  ProjectDocument doc;
  livetest::LoadLive(doc);
  OutputProfileEditor ed(doc);
  SND_CHECK(ed.AddProfile("Bad", G(10)).empty());  // an event, not a bank
  const std::string p = ed.AddProfile("Phones", G(1));
  SND_REQUIRE(!p.empty());
  SND_REQUIRE(doc.Find(p) != nullptr);
  SND_CHECK_EQ(doc.Find(p)->file, std::string("outputProfiles/Phones.json"));
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_REQUIRE_EQ(v.deviceKinds.size(), 1u);
  SND_CHECK_EQ(v.deviceKinds[0], static_cast<std::uint32_t>(SND_DEVICE_KIND_HEADPHONES));
  SND_CHECK_EQ(v.runtimeId, snd::HashId("Phones"));
  const std::size_t steps = doc.UndoCount();
  // Members added out of order land in the project format's order.
  SND_REQUIRE(doc.Create("snapshot", "Duck", nullptr) != "");
  const std::string duck = doc.FindByName("snapshot", "Duck")->guid;
  SND_REQUIRE(doc.Set(duck, "bank", String(G(1))));
  SND_REQUIRE(ed.SetPriority(p, 3));
  SND_REQUIRE(ed.SetTransitionMs(p, 40.0f));
  SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 0.25f));
  SND_REQUIRE(ed.SetSnapshot(p, duck));
  SND_REQUIRE(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, -3.5f));
  SND_REQUIRE(ed.SetSpatial(p, SND_SPATIAL_MODE_BINAURAL));
  SND_REQUIRE(ed.SetSpeakerLayouts(p, {kStereo}));
  SND_REQUIRE(ed.SetTransports(p, {SND_DEVICE_TRANSPORT_USB}));
  const std::vector<std::string> want = {"type",    "guid",    "name",   "bank",    "deviceKinds",     "transports",
                                         "speakerLayouts", "snapshot", "spatial", "latency", "latencyOffsetMs",
                                         "stage",   "stageAmount", "transitionMs", "priority"};
  SND_CHECK(Keys(doc.Find(p)->doc) == want);
  // Rename: the file follows, the old name stays as an alias.
  SND_REQUIRE(ed.RenameProfile(p, "Ears"));
  SND_CHECK_EQ(doc.Find(p)->file, std::string("outputProfiles/Ears.json"));
  SND_CHECK_EQ(StringAt(doc.Find(p)->doc, "aliases[0]"), std::string("Phones"));
  // Undo back to the bare profile, then before it; redo all.
  while (doc.UndoCount() > steps) SND_REQUIRE(doc.Undo());
  SND_CHECK(Keys(doc.Find(p)->doc) == (std::vector<std::string>{"type", "guid", "name", "bank", "deviceKinds"}));
  SND_REQUIRE(doc.Undo());
  SND_CHECK(doc.Find(p) == nullptr);
  while (doc.CanRedo()) SND_REQUIRE(doc.Redo());
  SND_REQUIRE(doc.Find(p) != nullptr);
  SND_CHECK(Keys(doc.Find(p)->doc).size() == want.size() + 1u);  // + aliases
  SND_CHECK_EQ(doc.Find(p)->name(), std::string("Ears"));
  // Remove and undo.
  SND_REQUIRE(ed.RemoveProfile(p));
  SND_CHECK(doc.Find(p) == nullptr);
  SND_CHECK(ed.Profiles().empty());
  SND_REQUIRE(doc.Undo());
  SND_CHECK(ed.Profiles() == std::vector<std::string>{p});
  SND_CHECK(!ed.RemoveProfile(G(10)));  // not a profile
}

// D-177: a valid value changes the document once, an invalid one is refused untouched, the same value again
// writes nothing.
SND_TEST(OutputProfileEditor, SettersRefuseInvalidValuesAndDoNotDirtyOnTheSameValue) {
  ProjectDocument doc;
  livetest::LoadLive(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("P", G(1));
  SND_REQUIRE(!p.empty());
  SND_REQUIRE(doc.Create("snapshot", "NoBank", nullptr) != "");
  const std::string noBank = doc.FindByName("snapshot", "NoBank")->guid;
  json::Value init = json::MakeObject();
  json::Add(init, "bank", String(G(1)));
  const std::string snap = doc.Create("snapshot", "Duck", &init);
  SND_REQUIRE(!snap.empty());
  doc.MarkSaved();
  struct Mark {
    std::uint64_t revision;
    std::size_t steps;
  };
  auto mark = [&] { return Mark{doc.revision(), doc.UndoCount()}; };
  auto unchanged = [&](const Mark& m) { return doc.revision() == m.revision && doc.UndoCount() == m.steps; };
  auto oneStep = [&](const Mark& m) { return doc.UndoCount() == m.steps + 1u; };
  const float negSub = FromBits(0x80000001u), posSub = FromBits(0x00000001u);
  struct Case {
    const char* what;
    std::function<bool()> set;
    bool valid;
  };
  const std::vector<Case> cases = {
      {"kinds empty", [&] { return ed.SetDeviceKinds(p, {}); }, false},
      {"kind 18", [&] { return ed.SetDeviceKinds(p, {18}); }, false},
      {"kinds", [&] { return ed.SetDeviceKinds(p, {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_SPEAKERS}); }, true},
      {"transport 14", [&] { return ed.SetTransports(p, {14}); }, false},
      {"transports", [&] { return ed.SetTransports(p, {SND_DEVICE_TRANSPORT_USB}); }, true},
      {"layout 7", [&] { return ed.SetSpeakerLayouts(p, {7}); }, false},
      {"layouts", [&] { return ed.SetSpeakerLayouts(p, {kStereo, kSurround5}); }, true},
      {"spatial 3", [&] { return ed.SetSpatial(p, 3); }, false},
      {"spatial", [&] { return ed.SetSpatial(p, SND_SPATIAL_MODE_BINAURAL); }, true},
      {"latency 4", [&] { return ed.SetLatency(p, 4, 0.0f); }, false},
      {"offset 1001", [&] { return ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, 1001.0f); }, false},
      {"offset nan", [&] { return ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, std::nanf("")); }, false},
      {"offset inf", [&] { return ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, INFINITY); }, false},
      {"latency", [&] { return ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, -1000.0f); }, true},
      {"stage 4", [&] { return ed.SetStage(p, 4, 1.0f); }, false},
      {"amount 1.1", [&] { return ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 1.1f); }, false},
      {"amount -subnormal", [&] { return ed.SetStage(p, SND_OUTPUT_STAGE_OFF, negSub); }, false},
      {"stage", [&] { return ed.SetStage(p, SND_OUTPUT_STAGE_TELEVISION, 0.1f); }, true},
      {"transition -1", [&] { return ed.SetTransitionMs(p, -1.0f); }, false},
      {"transition -subnormal", [&] { return ed.SetTransitionMs(p, negSub); }, false},
      {"transition 10000.001", [&] { return ed.SetTransitionMs(p, 10000.001f); }, false},
      {"transition", [&] { return ed.SetTransitionMs(p, 40.0f); }, true},
      {"priority", [&] { return ed.SetPriority(p, 7); }, true},
      {"snapshot in no bank", [&] { return ed.SetSnapshot(p, noBank); }, false},
      {"snapshot not a snapshot", [&] { return ed.SetSnapshot(p, G(10)); }, false},
      {"snapshot", [&] { return ed.SetSnapshot(p, snap); }, true},
      {"no profile", [&] { return ed.SetPriority(G(10), 1); }, false},
  };
  // Twice: the first run with DAZ / FTZ off, the second with them on (the ranges are decided on the bits).
  for (int pass = 0; pass < 2; ++pass) {
    WithDaz(pass == 1, [&] {
      for (const Case& c : cases) {
        const Mark before = mark();
        const bool r = c.set();
        SND_CHECK_MSG(r == c.valid, "%s (pass %d)", c.what, pass);
        if (!c.valid) {
          SND_CHECK_MSG(unchanged(before), "%s dirtied the document (pass %d)", c.what, pass);
        } else if (pass == 0) {
          SND_CHECK_MSG(oneStep(before), "%s: %zu steps", c.what, doc.UndoCount() - before.steps);
        } else {
          SND_CHECK_MSG(unchanged(before), "%s again wrote (pass %d)", c.what, pass);
        }
      }
    });
  }
  // The same meaning written another way: no step.
  Mark before = mark();
  SND_CHECK(ed.SetDeviceKinds(p, {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_SPEAKERS}));
  SND_CHECK(ed.SetSpeakerLayouts(p, {kSurround5, kStereo}));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_TELEVISION, 0.100000001f));  // the same float
  SND_CHECK(unchanged(before));
  // A subnormal offset is in range: taken (written exactly).
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, posSub));
  // Back to the defaults: [] = any, inherit, no transition.
  SND_CHECK(ed.SetTransports(p, {}));
  before = mark();
  SND_CHECK(ed.SetTransports(p, {}));
  SND_CHECK(unchanged(before));
  SND_CHECK(ed.SetTransitionMs(p, std::nullopt));
  SND_CHECK(doc.Find(p)->doc.Find("transitionMs") == nullptr);
  before = mark();
  SND_CHECK(ed.SetTransitionMs(p, std::nullopt));
  SND_CHECK(ed.SetSnapshot(p, snap));
  SND_CHECK(unchanged(before));
  // The number text is the shortest that reads back as the float: "0.1", not "0.10000000149011612".
  SND_CHECK_EQ(doc.Find(p)->doc.Find("stageAmount")->text, std::string("0.1"));
  // A null member reads as absent: setting the default writes nothing, another value replaces the null.
  SND_REQUIRE(doc.Set(p, "spatial", json::Value{}));
  before = mark();
  SND_CHECK(ed.SetSpatial(p, SND_SPATIAL_MODE_INHERIT));
  SND_CHECK(unchanged(before));
  SND_CHECK(ed.SetSpatial(p, SND_SPATIAL_MODE_PAN));
  SND_CHECK_EQ(StringAt(doc.Find(p)->doc, "spatial"), std::string("pan"));
}

// What the editor writes is what the build reads back (every member, the floats bit for bit).
SND_TEST(OutputProfileEditor, TheBuildReadsBackWhatTheEditorWrote) {
  ProjectDocument doc;
  livetest::LoadLive(doc);
  OutputProfileEditor ed(doc);
  json::Value init = json::MakeObject();
  json::Add(init, "bank", String(G(1)));
  const std::string snap = doc.Create("snapshot", "Duck", &init);
  const std::string p = ed.AddProfile("P", G(1));
  SND_REQUIRE(!p.empty() && !snap.empty());
  SND_REQUIRE(ed.SetDeviceKinds(p, {SND_DEVICE_KIND_HDMI, SND_DEVICE_KIND_LINE_OUT}));
  SND_REQUIRE(ed.SetTransports(p, {SND_DEVICE_TRANSPORT_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT}));
  SND_REQUIRE(ed.SetSpeakerLayouts(p, {kSurround5}));
  SND_REQUIRE(ed.SetSnapshot(p, snap));
  SND_REQUIRE(ed.SetSpatial(p, SND_SPATIAL_MODE_PAN));
  SND_REQUIRE(ed.SetLatency(p, SND_LATENCY_POLICY_OFFSET_ONLY, 0.1f));
  SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_COMPACT_SPEAKER, 0.3f));
  SND_REQUIRE(ed.SetTransitionMs(p, 1.0f / 3.0f));
  SND_REQUIRE(ed.SetPriority(p, 4294967295u));
  const DocBuild b = BuildDocument(doc);
  OPE_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  const std::vector<prof::Candidate> c = OutputProfileEditor::Candidates(b);
  SND_REQUIRE_EQ(c.size(), 1u);
  SND_CHECK_EQ(c[0].id, snd::HashId("P"));
  SND_CHECK_EQ(c[0].kindMask, (1u << SND_DEVICE_KIND_HDMI) | (1u << SND_DEVICE_KIND_LINE_OUT));
  SND_CHECK_EQ(c[0].transportMask, (1u << SND_DEVICE_TRANSPORT_HDMI) | (1u << SND_DEVICE_TRANSPORT_DISPLAYPORT));
  SND_CHECK_EQ(c[0].layoutMask, 1u << kSurround5);
  SND_CHECK_EQ(c[0].fields.snapshot, snd::HashId("Duck"));
  SND_CHECK_EQ(c[0].fields.spatial, static_cast<std::uint32_t>(SND_SPATIAL_MODE_PAN));
  SND_CHECK_EQ(c[0].fields.latency, static_cast<std::uint32_t>(SND_LATENCY_POLICY_OFFSET_ONLY));
  SND_CHECK_EQ(c[0].fields.stage, static_cast<std::uint32_t>(SND_OUTPUT_STAGE_COMPACT_SPEAKER));
  SND_CHECK_EQ(c[0].priority, 4294967295u);
  // The bank's float bits are the floats the setters were given.
  const ParsedBank* v = b.FindBank("Main")->view();
  SND_REQUIRE(v != nullptr);
  SND_CHECK_EQ(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_latencyOffsetMs, 0)), Bits(0.1f));
  SND_CHECK_EQ(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_stageAmount, 0)), Bits(0.3f));
  SND_CHECK_EQ(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_transitionMs, 0)), Bits(1.0f / 3.0f));
  OutputProfileValues got;
  SND_REQUIRE(ed.Get(p, &got));
  SND_CHECK(got.transitionMs.has_value() && Bits(*got.transitionMs) == Bits(1.0f / 3.0f));
  // Not authored: the column's -1.
  SND_REQUIRE(ed.SetTransitionMs(p, std::nullopt));
  const DocBuild b2 = BuildDocument(doc);
  SND_REQUIRE(b2.ok);
  SND_CHECK_EQ(Bits(b2.FindBank("Main")->view()->F32(bf::chunk::OPRF, bf::col::OPRF_transitionMs, 0)), Bits(-1.0f));
}

// The reference table names outputProfile.snapshot: renaming the snapshot rewrites the profile's reference
// (the build still passes), deleting it is refused while referenced and a forced delete is flagged.
SND_TEST(OutputProfileEditor, SnapshotRenameFollowsAndDeleteIsFlagged) {
  ProjectDocument doc;
  LoadProfiles(doc);
  const std::string phones = G(50), duck = G(40);
  SND_REQUIRE(BuildDocument(doc).ok);
  bool named = false;
  for (const Reference& r : doc.ReferencesTo(duck)) named = named || (r.fromGuid == phones && r.path == "snapshot");
  SND_CHECK(named);
  SND_REQUIRE(doc.Rename(duck, "Hush"));
  // The name reference is rewritten (the tool writes the GUID: it survives any later rename).
  SND_CHECK_EQ(StringAt(doc.Find(phones)->doc, "snapshot"), duck);
  const DocBuild b = BuildDocument(doc);
  SND_CHECK_MSG(b.ok, "%s", Dump(b.issues).c_str());
  SND_CHECK(!doc.Remove(duck));  // referenced by the profile
  SND_REQUIRE(doc.Remove(duck, true));
  bool flagged = false;
  for (const Reference& r : doc.BrokenReferences()) flagged = flagged || (r.fromGuid == phones && r.path == "snapshot");
  SND_CHECK(flagged);
  SND_CHECK(!BuildDocument(doc).ok);
}
