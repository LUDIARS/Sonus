// Output profiles in the tool (WP-11): the document kind, the editor model (setters, D-177, references,
// undo), what the runtime would choose (Resolve, Matrix, Diagnostics), the member table and its live rules
// (the tool's live columns mirror core's), live edits against the in-process 1.2 game. Split by theme (each
// file within the static analysis time limit; shared rig: output_profile_rig.hpp): the members' values and the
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

// --- what the runtime would choose ----------------------------------------------------------------------
SND_TEST(OutputProfileEditor, ResolveAndMatrixFollowTheSelectionRule) {
  ProjectDocument doc;
  LoadProfiles(doc);
  OutputProfileEditor ed(doc);
  const DocBuild b = BuildDocument(doc);
  OPE_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  SND_CHECK_EQ(OutputProfileEditor::Candidates(b).size(), 7u);
  auto winner = [&](std::uint32_t kind, std::uint32_t transport, std::uint32_t layout) {
    const prof::Resolved r = ed.Resolve(b, prof::DeviceInput{kind, transport, layout, 2}, 2, SND_BINAURAL_PATH_VOICE);
    if (r.source != SND_OUTPUT_PROFILE_SOURCE_BANK) return std::string("builtin");
    const std::string g = ed.ProfileOfId(r.profile);
    return g.empty() ? std::string("?") : doc.Find(g)->name();
  };
  for (std::uint32_t layout : {kStereo, kSurround5}) {
    for (std::uint32_t k = 0; k < 18u; ++k) {
      std::string want = "builtin";
      if (k == SND_DEVICE_KIND_HEADPHONES || k == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES) want = "Phones";
      if (k == SND_DEVICE_KIND_SPEAKERS && layout == kSurround5) want = "Speakers5";
      if (k == SND_DEVICE_KIND_LINE_OUT) want = "TieA";
      if (k == SND_DEVICE_KIND_HDMI) want = "HdmiHigh";
      SND_CHECK_MSG(winner(k, SND_DEVICE_TRANSPORT_UNKNOWN, layout) == want, "kind %u layout %u: %s, want %s", k, layout,
                    winner(k, SND_DEVICE_TRANSPORT_UNKNOWN, layout).c_str(), want.c_str());
    }
  }
  // A transport-only row needs the transport named: headphones over usb pick the more specific row.
  SND_CHECK_EQ(winner(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, kStereo), std::string("PhonesUsb"));
  // The resolved fields of the winner.
  const prof::Resolved r = ed.Resolve(b, prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 2, SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(r.fields.snapshot, snd::HashId("Duck"));
  SND_CHECK_EQ(r.spatialEffective, static_cast<std::uint32_t>(SND_SPATIAL_MODE_BINAURAL));
  SND_CHECK_EQ(r.fields.stage, static_cast<std::uint32_t>(SND_OUTPUT_STAGE_OFF));
  SND_CHECK_EQ(Bits(r.fields.transitionSeconds), Bits(40.0f / 1000.0f));
  SND_CHECK_EQ(Bits(r.fields.latencyOffsetSeconds), Bits(12.5f / 1000.0f));
  // A 5.1 render has no per-voice binaural path: the effective mode falls back to pan.
  const prof::Resolved r6 =
      ed.Resolve(b, prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 6, SND_BINAURAL_PATH_VIRTUALISER);
  SND_CHECK_EQ(r6.profile, snd::HashId("Phones"));
  // The matrix: one row per kind.
  const std::vector<OutputProfileChoice> m = ed.Matrix(b, SND_DEVICE_TRANSPORT_UNKNOWN, kSurround5, 6, 2, SND_BINAURAL_PATH_VOICE);
  SND_REQUIRE_EQ(m.size(), 18u);
  SND_CHECK_EQ(m[SND_DEVICE_KIND_SPEAKERS].guid, G(52));
  SND_CHECK_EQ(m[SND_DEVICE_KIND_HDMI].guid, G(56));
  SND_CHECK(m[SND_DEVICE_KIND_SPDIF].guid.empty());
  SND_CHECK_EQ(m[SND_DEVICE_KIND_SPDIF].resolved.source, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_SOURCE_BUILTIN));
}

SND_TEST(OutputProfileEditor, DiagnosticsNameShadowedRowsAndNameOrderTies) {
  ProjectDocument doc;
  LoadProfiles(doc);
  OutputProfileEditor ed(doc);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE(b.ok);
  const std::vector<std::string> d = ed.Diagnostics(b);
  auto has = [&](const std::string& s) {
    for (const std::string& x : d) {
      if (x.find(s) != std::string::npos) return true;
    }
    return false;
  };
  SND_CHECK(has("'Hidden' never wins"));
  SND_CHECK(has("'HdmiHigh'"));
  SND_CHECK(has("'TieA' wins over 'TieB' by name order"));
  // Rows that win somewhere and are not tied are not listed.
  SND_CHECK(!has("'Phones' never"));
  SND_CHECK(!has("'PhonesUsb' never"));
  SND_CHECK(!has("'Speakers5'"));
  SND_CHECK(has("'TieB' never wins"));  // the loser of the tie wins nowhere
  SND_CHECK_EQ(d.size(), 3u);
  // Raising TieB's priority ends the tie and shadows TieA.
  SND_REQUIRE(ed.SetPriority(G(54), 1));
  const std::vector<std::string> d2 = ed.Diagnostics(BuildDocument(doc));
  bool tieAShadowed = false, tie = false;
  for (const std::string& x : d2) {
    tieAShadowed = tieAShadowed || x.find("'TieA' never wins") != std::string::npos;
    tie = tie || x.find("by name order") != std::string::npos;
  }
  SND_CHECK(tieAShadowed);
  SND_CHECK(!tie);
}

// --- member table and live rules -------------------------------------------------------------------
SND_TEST(OutputProfileEditor, EveryMemberIsALiveCellOfTheProfileRow) {
  ProjectDocument doc;
  LoadProfiles(doc);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE(b.ok);
  const struct {
    const char* member;
    std::uint16_t column;
    const char* guid;
  } rows[] = {
      {"deviceKinds", bf::col::OPRF_kindMask, "50"},       {"deviceKinds[1]", bf::col::OPRF_kindMask, "50"},
      {"transports", bf::col::OPRF_transportMask, "51"},   {"transports[0]", bf::col::OPRF_transportMask, "51"},
      {"speakerLayouts", bf::col::OPRF_layoutMask, "52"},  {"speakerLayouts[0]", bf::col::OPRF_layoutMask, "52"},
      {"snapshot", bf::col::OPRF_snapshot, "50"},          {"spatial", bf::col::OPRF_spatialMode, "50"},
      {"latency", bf::col::OPRF_latencyPolicy, "50"},      {"latencyOffsetMs", bf::col::OPRF_latencyOffsetMs, "50"},
      {"stage", bf::col::OPRF_stagePreset, "50"},          {"stageAmount", bf::col::OPRF_stageAmount, "52"},
      {"transitionMs", bf::col::OPRF_transitionMs, "50"},  {"priority", bf::col::OPRF_priority, "56"},
  };
  for (const auto& r : rows) {
    SND_CHECK_MSG(ClassifyMember("outputProfile", r.member) == FieldEffect::Column, "%s", r.member);
    const std::string g = G(static_cast<std::uint32_t>(std::stoul(r.guid)));
    const std::vector<CellRef> c = LocateField(b, doc, g, r.member);
    OPE_REQUIRE_MSG(c.size() == 1u, "%s: %zu cells", r.member, c.size());
    SND_CHECK_EQ(c[0].chunk, bf::chunk::OPRF);
    SND_CHECK_EQ(c[0].column, static_cast<std::uint32_t>(r.column));
    SND_CHECK_MSG(c[0].liveWritable, "%s", r.member);
    SND_CHECK(c[0].addressable);
    SND_CHECK_EQ(c[0].runtimeId, snd::HashId(doc.Find(g)->name()));
  }
  // The snapshot cell carries a runtime id.
  SND_CHECK(LocateField(b, doc, G(50), "snapshot")[0].type == CellType::Id);
  // Names and the bank are structure, as for every kind.
  SND_CHECK(ClassifyMember("outputProfile", "name") == FieldEffect::Structure);
  SND_CHECK(ClassifyMember("outputProfile", "bank") == FieldEffect::Structure);
  SND_CHECK(ClassifyMember("outputProfile", "notes") == FieldEffect::NotInBank);
}

// The tool's live columns are exactly the ones core accepts: for every column of every table the built bank
// has, the tool's rule (LiveWritableColumn) agrees with core's (LiveWriteCell without applying: UNSUPPORTED
// means "not live-editable"; any other answer, a range error included, means editable).
SND_TEST(OutputProfileEditor, LiveColumnsMirrorCoresEditRules) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  snd::core::System* sys = rig.engine->core_system();
  const BankImage* main = rig.gameBuild.FindBank("Main");
  SND_REQUIRE(main != nullptr && main->view() != nullptr);
  const ParsedBank& v = *main->view();
  std::uint32_t slots[4] = {};
  SND_REQUIRE(sys->LiveFindBanks(main->bankId, slots, 4) >= 1u);
  std::uint32_t compared = 0, oprf = 0;
  for (const bf::ChunkInfo& ci : bf::kChunks) {
    if (v.Rows(ci.fourcc) == 0u) continue;
    for (std::uint32_t col = 0; col < bf::check::kMaxTableColumns; ++col) {
      const bf::ColumnInfo* info = bf::check::FindColumnInfo(ci.fourcc, col);
      if (info == nullptr || !v.HasColumn(ci.fourcc, col)) continue;
      std::uint64_t old = 0;
      SND_REQUIRE(v.Cell(ci.fourcc, col, 0, &old));
      const std::uint64_t width = bf::ColumnTypeBytes(info->type) == 4u ? 0xFFFFFFFFull : ~0ull;
      std::uint64_t bits = (old ^ 1u) & width;
      if (info->type == bf::ColumnType::F32) bits = Bits(FromBits(static_cast<std::uint32_t>(old)) == 0.5f ? 0.25f : 0.5f);
      std::uint64_t prev = 0;
      const snd_result r = sys->LiveWriteCell(snd::core::LiveCell{slots[0], 0}, ci.fourcc, col, bits, &prev, false);
      SND_CHECK_MSG(r != SND_ERR_NOT_FOUND, "%.4s column %u: core does not find the cell", reinterpret_cast<const char*>(&ci.fourcc), col);
      const bool coreLive = r != SND_ERR_UNSUPPORTED;
      SND_CHECK_MSG(coreLive == LiveWritableColumn(ci.fourcc, col), "%.4s column %u (%s): core %s, tool %s",
                    reinterpret_cast<const char*>(&ci.fourcc), col, info->name, coreLive ? "live" : "not live",
                    LiveWritableColumn(ci.fourcc, col) ? "live" : "not live");
      ++compared;
      oprf += ci.fourcc == bf::chunk::OPRF ? 1u : 0u;
    }
  }
  SND_CHECK(compared > 50u);
  // Every OPRF column but flags is in the bank (the profiles set each one; flags is always 0 and left out).
  SND_CHECK_EQ(oprf, 12u);
}

// --- live edits --------------------------------------------------------------------------------
// A profile the engine's unknown device matches (the preview engine has no compose layer: its device is the
// unknown one): its cells reach the game as SetValue and the game's selection follows; a new profile is a
// structure change (hot reload), not a SetValue.
SND_TEST(OutputProfileEditor, LiveEditsReachTheGameAndItsSelectionFollows) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Room.json"] = File("Room", G(60), "\"deviceKinds\": [\"unknown\"], \"spatial\": \"pan\", \"stage\": \"off\"");
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Settle());
  snd_output_profile_state s = rig.State();
  SND_CHECK_EQ(s.profile, snd::HashId("Room"));
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_UNKNOWN));
  SND_CHECK_EQ(Bits(s.stage_amount), Bits(1.0f));
  OutputProfileEditor ed(rig.doc);
  const std::string room = G(60);
  LiveSyncStats before = rig.sync->stats();
  SND_REQUIRE(ed.SetStage(room, SND_OUTPUT_STAGE_OFF, 0.5f));
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values + 1u);
  SND_CHECK_EQ(rig.sync->stats().reloads, before.reloads);
  SND_CHECK(rig.Run([&] { return Bits(rig.State().stage_amount) == Bits(0.5f); }));
  const LiveItem* it = rig.sync->Find(room, "stageAmount");
  SND_REQUIRE(it != nullptr);
  SND_CHECK(it->state == LiveState::Live);
  before = rig.sync->stats();
  SND_REQUIRE(ed.SetSpatial(room, SND_SPATIAL_MODE_BINAURAL));
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values + 1u);
  SND_CHECK(rig.Run([&] { return rig.State().spatial_requested == SND_SPATIAL_MODE_BINAURAL; }));
  SND_CHECK_EQ(rig.State().spatial_effective, static_cast<std::uint32_t>(SND_SPATIAL_MODE_BINAURAL));
  // Priority alone re-selects too (another row of the same kind wins once it is higher).
  const std::string other = ed.AddProfile("Room2", G(1));
  SND_REQUIRE(!other.empty());
  SND_REQUIRE(ed.SetDeviceKinds(other, {SND_DEVICE_KIND_UNKNOWN}));
  before = rig.sync->stats();
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values);  // a new row: not a value edit
  SND_CHECK(rig.sync->stats().reloads > before.reloads);
  SND_CHECK(rig.Run([&] { return rig.sync->reloads().empty() || !rig.sync->reloading(); }));
  SND_REQUIRE(rig.Settle());
  SND_CHECK_EQ(rig.State().profile, snd::HashId("Room"));  // same specificity and priority: "Room" by name order
  before = rig.sync->stats();
  SND_REQUIRE(ed.SetPriority(other, 9));
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values + 1u);
  SND_CHECK(rig.Run([&] { return rig.State().profile == snd::HashId("Room2"); }));
}

// editor-5: a language bank is built once per language with the same bank id and the same rows; the runtime
// registers one. Its profiles are one candidate each, not one per language.
SND_TEST(OutputProfileEditor, LanguageBankVariantsAreOneBank) {
  std::map<std::string, std::string> files = livetest::LiveFiles();
  files["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(100) +
                          "\", \"name\": \"Live\", \"formatVersion\": 1, \"languages\": [\"en\", \"ja\"]}";
  files["banks/Voice.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(70) + "\", \"name\": \"Voice\", \"language\": true}";
  auto profile = [&](const char* name, std::uint32_t n) {
    files[std::string("outputProfiles/") + name + ".json"] =
        "{\"type\": \"outputProfile\", \"guid\": \"" + G(n) + "\", \"name\": \"" + name +
        "\", \"bank\": \"Voice\", \"deviceKinds\": [\"headphones\"]}";
  };
  profile("Ears", 71);
  ProjectDocument doc;
  LoadProfiles(doc, files);
  OutputProfileEditor ed(doc);
  DocBuild b = BuildDocument(doc);
  SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  std::uint32_t voiceImages = 0;
  for (const BankImage& i : b.banks) voiceImages += i.name == "Voice" ? 1u : 0u;
  SND_CHECK_EQ(voiceImages, 2u);  // en and ja
  SND_CHECK_EQ(OutputProfileEditor::Candidates(b).size(), 1u);
  SND_CHECK(ed.Diagnostics(b).empty());
  SND_CHECK_EQ(ed.Resolve(b, prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 2, SND_BINAURAL_PATH_VOICE).profile,
               snd::HashId("Ears"));
  // Two tied profiles in the language bank: the two lines a normal bank gives, no more.
  profile("Ears2", 72);
  ProjectDocument doc2;
  LoadProfiles(doc2, files);
  OutputProfileEditor ed2(doc2);
  b = BuildDocument(doc2);
  SND_REQUIRE(b.ok);
  const std::vector<std::string> d = ed2.Diagnostics(b);
  SND_CHECK_EQ(d.size(), 2u);
}

// editor-1: equal rows in two banks. The warning names the bank order and does not call the loser "never wins";
// after a live hot reload of the first bank (it registers again, last), the editor resolves with LiveSync's
// registration order as the game does, while the build order gives the other row.
SND_TEST(OutputProfileEditor, TiesAcrossBanksFollowTheLiveRegistrationOrder) {
  std::map<std::string, std::string> files = livetest::LiveFiles();
  files["banks/Zed.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(80) + "\", \"name\": \"Zed\"}";
  files["outputProfiles/RoomMain.json"] = File("RoomMain", G(81), "\"deviceKinds\": [\"unknown\"], \"stage\": \"off\"");
  files["outputProfiles/RoomZed.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(82) +
                                         "\", \"name\": \"RoomZed\", \"bank\": \"Zed\", \"deviceKinds\": [\"unknown\"]}";
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  OutputProfileEditor ed(rig.doc);
  // The engine loaded Main then Zed (build order, no dependencies): Zed's equal row wins.
  SND_CHECK(rig.engine->BankOrder() == (std::vector<snd::Id>{snd::HashId("Main"), snd::HashId("Zed")}));
  const std::vector<std::string> d = ed.Diagnostics(rig.gameBuild);
  bool byBank = false, never = false;
  for (const std::string& x : d) {
    byBank = byBank || x.find("'RoomZed' wins over 'RoomMain' by bank registration order") != std::string::npos;
    never = never || x.find("'RoomMain' never wins") != std::string::npos;
  }
  SND_CHECK(byBank);
  SND_CHECK(!never);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Settle());
  const prof::DeviceInput unknown{SND_DEVICE_KIND_UNKNOWN, 0, 0, 0};
  SND_CHECK_EQ(rig.State().profile, snd::HashId("RoomZed"));
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE, rig.sync->registrationOrder()).profile,
               snd::HashId("RoomZed"));
  // A structure change in Main (a new profile): Main is hot reloaded and registers again, after Zed.
  SND_REQUIRE(!ed.AddProfile("Other", G(1)).empty());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Run([&] { return !rig.sync->reloading(); }));
  SND_REQUIRE(rig.Settle());
  SND_CHECK(rig.sync->registrationOrder() == (std::vector<snd::Id>{snd::HashId("Zed"), snd::HashId("Main")}));
  SND_CHECK_EQ(rig.State().profile, snd::HashId("RoomMain"));
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE, rig.sync->registrationOrder()).profile,
               snd::HashId("RoomMain"));
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE).profile, snd::HashId("RoomZed"));
  // A bank the order does not name is not registered there: it offers nothing.
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE, {snd::HashId("Main")}).profile,
               snd::HashId("RoomMain"));
}

// live-6 (a): every OPRF column, flags included (the build tool never writes flags, so the built bank lacks it): a
// bank written by hand with each column away from its default. Core's edit rule of each column (LiveWriteCell
// refuses a column it does not take live with SND_ERR_UNSUPPORTED) equals the tool's LiveWritableColumn.
SND_TEST(OutputProfileEditor, EveryOprfColumnOfAHandMadeBankMirrorsCoresEditRule) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  namespace c = bf::col;
  snd::buildtool::TableBuilder op(bf::chunk::OPRF);
  const std::uint32_t r = op.AddRow();
  op.U32(c::OPRF_id, r, snd::HashId("HandMade"));
  op.U32(c::OPRF_kindMask, r, 1u << SND_DEVICE_KIND_VIRTUAL);
  op.U32(c::OPRF_transportMask, r, 1u << SND_DEVICE_TRANSPORT_USB);
  op.U32(c::OPRF_layoutMask, r, 1u << SND_SPEAKER_LAYOUT_STEREO);
  op.U32(c::OPRF_snapshot, r, snd::HashId("NoSuchSnapshot"));
  op.U32(c::OPRF_spatialMode, r, SND_SPATIAL_MODE_PAN);
  op.U32(c::OPRF_latencyPolicy, r, SND_LATENCY_POLICY_OFFSET_ONLY);
  op.F32(c::OPRF_latencyOffsetMs, r, 5.0f);
  op.U32(c::OPRF_stagePreset, r, SND_OUTPUT_STAGE_TELEVISION);
  op.F32(c::OPRF_stageAmount, r, 0.5f);
  op.F32(c::OPRF_transitionMs, r, 30.0f);
  op.U32(c::OPRF_priority, r, 3u);
  op.U32(c::OPRF_flags, r, 1u);  // reserved: readers do not look at it; non-zero so the writer keeps the column
  snd::buildtool::BankWriter w;
  w.AddTable(op);
  snd::buildtool::BankHeaderInfo hi;
  hi.bankId = snd::HashId("HandMade");
  hi.projectBuildHash = rig.gameBuild.buildHash;
  hi.flags |= bf::kFileDevBuild;
  const std::string path = rig.engine->PutRebuiltBank("HandMade.sndb", w.Finish(hi));
  snd::core::System* sys = rig.engine->core_system();
  const snd_bank_handle h = sys->LoadBankAsync(path.c_str());
  SND_REQUIRE(h.value != 0u);
  SND_REQUIRE(rig.Run([&] { return sys->GetBankState(h) != SND_BANK_STATE_LOADING; }));
  SND_REQUIRE(sys->GetBankState(h) == SND_BANK_STATE_LOADED);
  std::uint32_t slots[4] = {};
  SND_REQUIRE(sys->LiveFindBanks(snd::HashId("HandMade"), slots, 4) >= 1u);
  std::uint32_t compared = 0;
  for (std::uint32_t col = 0; col < bf::check::kMaxTableColumns; ++col) {
    const bf::ColumnInfo* info = bf::check::FindColumnInfo(bf::chunk::OPRF, col);
    if (info == nullptr) continue;
    // A value other than the one written (each written value above differs from both of these).
    const std::uint64_t bits = info->type == bf::ColumnType::F32 ? Bits(7.0f) : 2u;
    std::uint64_t prev = 0;
    const snd_result res = sys->LiveWriteCell(snd::core::LiveCell{slots[0], 0}, bf::chunk::OPRF, col, bits, &prev, false);
    SND_CHECK_MSG(res != SND_ERR_NOT_FOUND, "OPRF column %u (%s): core does not find the cell", col, info->name);
    const bool coreLive = res != SND_ERR_UNSUPPORTED;
    SND_CHECK_MSG(coreLive == LiveWritableColumn(bf::chunk::OPRF, col), "OPRF column %u (%s): core %s, tool %s", col,
                  info->name, coreLive ? "live" : "not live", LiveWritableColumn(bf::chunk::OPRF, col) ? "live" : "not live");
    ++compared;
  }
  SND_CHECK_EQ(compared, 13u);  // bank-format.md OPRF: id .. flags
  SND_CHECK(LiveWritableColumn(bf::chunk::OPRF, c::OPRF_flags));  // core's kU32Rules has flags
}
// Item 16: the view uses LiveSync's build. currentRevision() says which document revision current() is: the
// latest after a good build, the last good one after a failed build (current() is kept), the latest again after
// the fix.
SND_TEST(OutputProfileEditor, LiveSyncSaysWhichRevisionItsBuildIs) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->currentRevision(), rig.doc.revision());
  const std::uint64_t good = rig.doc.revision();
  SND_REQUIRE(rig.doc.SetNumber(G(52), "stageAmount", 5.0));  // outside [0, 1]: the build refuses it
  SND_REQUIRE(rig.Run([&] { return rig.sync->builtRevision() == rig.doc.revision(); }));
  SND_CHECK_EQ(rig.sync->currentRevision(), good);
  SND_CHECK(rig.sync->current().ok);
  SND_REQUIRE(rig.doc.SetNumber(G(52), "stageAmount", 0.5));
  SND_CHECK(rig.Run([&] { return rig.sync->currentRevision() == rig.doc.revision(); }));
  SND_CHECK(rig.sync->current().ok);
}
