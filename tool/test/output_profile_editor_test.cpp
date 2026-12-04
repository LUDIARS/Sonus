// Output profiles in the tool (WP-11): the document kind, the editor model (setters, D-177, references,
// undo), what the runtime would choose (Resolve, Matrix, Diagnostics), the member table and its live rules
// (the tool's live columns mirror core's), live edits against the in-process 1.2 game, the device preview
// through the audition router (game and preview engine), the event-log line of a profile switch.
// Expected winners come from the selection rule of project-format.md "outputProfile" (specificity:
// transports 2 + speakerLayouts 1, then priority, then the later bank, then the row = name order).
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <thread>

#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define OPE_HAVE_MXCSR 1
#endif

#include "doc_fixture.hpp"
#include "live_fixture.hpp"
#include "livelink_v11_common.hpp"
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

#define OPE_REQUIRE_MSG(cond, ...) \
  do {                              \
    SND_CHECK_MSG(cond, __VA_ARGS__); \
    SND_REQUIRE(cond);              \
  } while (0)

namespace {

constexpr std::uint32_t kStereo = SND_SPEAKER_LAYOUT_STEREO;
constexpr std::uint32_t kSurround5 = SND_SPEAKER_LAYOUT_SURROUND_5;

std::uint32_t Bits(float f) { return std::bit_cast<std::uint32_t>(f); }
float FromBits(std::uint32_t b) { return std::bit_cast<float>(b); }

// Runs `fn` with the calling thread's FTZ and DAZ set as asked (x86; elsewhere only `off`).
template <class F>
void WithDaz(bool on, F&& fn) {
#if defined(OPE_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  _mm_setcsr(on ? (saved | 0x8040u) : (saved & ~0x8040u));
  fn();
  _mm_setcsr(saved);
#else
  if (!on) fn();
#endif
}

// Runs `fn` with exactly these MXCSR denormal bits set on the calling thread (0x40 DAZ, 0x8000 FTZ; x86 only:
// elsewhere `fn` runs only for 0).
template <class F>
void WithCsr(unsigned bits, F&& fn) {
#if defined(OPE_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  _mm_setcsr((saved & ~0x8040u) | bits);
  fn();
  _mm_setcsr(saved);
#else
  if (bits == 0u) fn();
#endif
}

std::string File(const std::string& name, const std::string& guid, const std::string& rest) {
  return "{\"type\": \"outputProfile\", \"guid\": \"" + guid + "\", \"name\": \"" + name + "\", \"bank\": \"Main\", " + rest +
         "}";
}

// The live project (live_fixture.hpp) with a snapshot and a set of profiles whose winners are known by hand:
//   Phones     headphones, bluetoothHeadphones; binaural, stage off, snapshot Duck, transition 40 ms,
//              latency devicePlusOffset 12.5 ms
//   PhonesUsb  headphones over usb (specificity 2): pan
//   Speakers5  speakers on surround5 (specificity 1): television stage, amount 0.5
//   TieA/TieB  lineOut, same specificity and priority: TieA wins by name order
//   Hidden     hdmi, priority 0 / HdmiHigh hdmi, priority 5: Hidden never wins
std::map<std::string, std::string> ProfileFiles() {
  std::map<std::string, std::string> f = livetest::LiveFiles();
  f["snapshots/Duck.json"] = "{\"type\": \"snapshot\", \"guid\": \"" + G(40) +
                             "\", \"name\": \"Duck\", \"bank\": \"Main\", \"values\": [{\"kind\": \"busVolume\", \"bus\": \"Sfx\", "
                             "\"value\": -6}]}";
  f["outputProfiles/Phones.json"] =
      File("Phones", G(50),
           "\"deviceKinds\": [\"headphones\", \"bluetoothHeadphones\"], \"snapshot\": \"Duck\", \"spatial\": \"binaural\", "
           "\"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 12.5, \"stage\": \"off\", \"transitionMs\": 40");
  f["outputProfiles/PhonesUsb.json"] =
      File("PhonesUsb", G(51), "\"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"], \"spatial\": \"pan\"");
  f["outputProfiles/Speakers5.json"] = File(
      "Speakers5", G(52),
      "\"deviceKinds\": [\"speakers\"], \"speakerLayouts\": [\"surround5\"], \"stage\": \"television\", \"stageAmount\": 0.5");
  f["outputProfiles/TieA.json"] = File("TieA", G(53), "\"deviceKinds\": [\"lineOut\"]");
  f["outputProfiles/TieB.json"] = File("TieB", G(54), "\"deviceKinds\": [\"lineOut\"]");
  f["outputProfiles/Hidden.json"] = File("Hidden", G(55), "\"deviceKinds\": [\"hdmi\"]");
  f["outputProfiles/HdmiHigh.json"] = File("HdmiHigh", G(56), "\"deviceKinds\": [\"hdmi\"], \"priority\": 5");
  return f;
}

void LoadProfiles(ProjectDocument& doc, std::map<std::string, std::string> files = ProfileFiles()) {
  doc.LoadFiles(files);
  doc.SetBinaryFile("audio/dc.wav", ToneWav(4800, 48000, 1, livetest::kDc));
  doc.SetRandom(Counter{});
}

std::vector<std::string> Keys(const json::Value& o) {
  std::vector<std::string> k;
  for (const json::Member& m : o.members) k.push_back(m.first);
  return k;
}

// The preview engine (an in-process 1.2 game behind the live link) running `doc`'s build, a connection and
// LiveSync (live_fixture.hpp's Rig, with the profile project).
struct ProfileRig {
  ProjectDocument doc;
  DocBuild gameBuild;
  std::unique_ptr<preview::PreviewEngine> engine;
  Connection conn;
  std::unique_ptr<LiveSync> sync;
  std::vector<float> out;
  bool ok = false;

  explicit ProfileRig(std::map<std::string, std::string> files = ProfileFiles(),
                      preview::PreviewEngineDesc ed = preview::PreviewEngineDesc{}) {
    LoadProfiles(doc, std::move(files));
    gameBuild = BuildDocument(doc);
    if (!gameBuild.ok) {
      for (const auto& i : gameBuild.issues) std::printf("build: %s\n", i.text.c_str());
      return;
    }
    std::string err;
    engine = preview::PreviewEngine::Create(ed, &err);
    if (engine == nullptr || !engine->LoadBuild(gameBuild, &err)) {
      std::printf("engine: %s\n", err.c_str());
      return;
    }
    LiveSyncOptions so = livetest::MakeOptions();
    preview::PreviewEngine* e = engine.get();
    so.writer = [e](const BankImage& b, std::string* path, std::string*) {
      *path = e->PutRebuiltBank(b.file, b.bytes);
      return true;
    };
    sync = std::make_unique<LiveSync>(doc, so);
    sync->SetBaseline(gameBuild);
    ok = true;
  }
  bool Connect() {
    ConnectionDesc d;
    d.connector = engine->connector();
    d.reconnectDelayMs = 20;
    d.name = "profile-test";
    d.profilerMask = 0;
    return conn.Open(sync->Prepare(d)) == SND_OK;
  }
  void Frame() {
    out.clear();
    engine->Render(1, &out);
    const ConnectionEvents ev = conn.Poll();
    sync->Tick(conn, ev, livetest::Now());
  }
  template <class Pred>
  bool Run(Pred&& pred, std::uint32_t timeoutMs = 60000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!pred()) {
      if (std::chrono::steady_clock::now() > end) return false;
      Frame();
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return true;
  }
  bool Live() {
    Frame();
    return Run([&] { return sync->phase() == LivePhase::Live && sync->queued() == 0u && sync->inFlight() == 0u; });
  }
  snd_output_profile_state State() {
    snd_output_profile_state s{};
    engine->OutputState(&s);
    return s;
  }
  // Renders until the engine's core state is no longer transitioning (bounded).
  bool Settle() {
    return Run([&] { return (State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u; });
  }
};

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

// A negative subnormal written live into the game's cells (a value the build refuses, the live rule takes any
// finite value): the game's selection applies stageAmount as +0 and treats transitionMs as not authored,
// whatever the DAZ / FTZ state of the thread that renders (livelink-protocol.md §9.6).
SND_TEST(OutputProfileEditor, NegativeSubnormalLiveCellsReadTheSameWithAndWithoutDaz) {
  for (int daz = 0; daz < 2; ++daz) {
    std::map<std::string, std::string> files = ProfileFiles();
    files["outputProfiles/Room.json"] = File("Room", G(60), "\"deviceKinds\": [\"unknown\"], \"stage\": \"off\", \"transitionMs\": 40");
    ProfileRig rig(files);
    SND_REQUIRE(rig.ok);
    SND_REQUIRE(rig.Connect());
    SND_REQUIRE(rig.Live());
    WithDaz(daz == 1, [&] {
      SND_REQUIRE(rig.Settle());
      ll::Client* c = rig.conn.client();
      auto write = [&](std::uint16_t column, std::uint32_t bits) {
        ll::SetValue m{};
        m.runtimeId = snd::HashId("Room");
        m.chunk = bf::chunk::OPRF;
        m.column = column;
        m.valueType = static_cast<std::uint32_t>(ll::ValueType::F32);
        m.value = bits;
        const std::uint32_t seq = c->SetValue(m, true);
        std::int32_t result = -1;
        SND_REQUIRE(rig.Run([&] { return c->TakeAck(seq, &result); }));
        SND_CHECK_EQ(result, SND_OK);
      };
      write(bf::col::OPRF_stageAmount, 0x80000001u);
      SND_CHECK(rig.Run([&] { return Bits(rig.State().stage_amount) == 0u; }));  // +0, not -0 and not the old 1
      // transitionMs not authored: the next switch takes the config's time (250 ms), not 40 ms.
      write(bf::col::OPRF_transitionMs, 0x807FFFFFu);
      ll::SetValue spatial{};
      spatial.runtimeId = snd::HashId("Room");
      spatial.chunk = bf::chunk::OPRF;
      spatial.column = bf::col::OPRF_spatialMode;
      spatial.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
      spatial.value = SND_SPATIAL_MODE_BINAURAL;
      c->SetValue(spatial, false);
      SND_CHECK(rig.Run([&] { return rig.State().spatial_requested == SND_SPATIAL_MODE_BINAURAL; }));
      SND_CHECK_EQ(Bits(rig.State().transition_seconds), Bits(rig.engine->config().output_profile_transition_ms / 1000.0f));
    });
    if (daz == 1) {
#if !defined(OPE_HAVE_MXCSR)
      std::printf("no MXCSR on this target: the DAZ pass ran nothing\n");
#endif
    }
  }
}

// The doc build refuses a negative subnormal stageAmount / transitionMs (a build error naming the profile),
// with DAZ on and off; -0 and the range ends pass.
SND_TEST(OutputProfileEditor, DocBuildRefusesNegativeSubnormalsWithAndWithoutDaz) {
  // The number is put into the document with DAZ off (the document's own number text is not what this
  // checks); the build runs with DAZ / FTZ off and on.
  for (const char* member : {"stageAmount", "transitionMs"}) {
    for (double value : {-1.401298464324817e-45, -4.9e-324, -2.2250738585072009e-308, -1e-40}) {
      ProjectDocument doc;
      LoadProfiles(doc);
      SND_REQUIRE(doc.SetNumber(G(50), member, value));
      for (int daz = 0; daz < 2; ++daz) {
        WithDaz(daz == 1, [&] {
          const DocBuild b = BuildDocument(doc);
          SND_CHECK_MSG(!b.ok, "%s = %g built (DAZ %d)", member, value, daz);
          bool named = false;
          for (const DocIssue& i : b.issues) named = named || (i.error && i.guid == G(50));
          SND_CHECK_MSG(named, "%s = %g: no error on the profile (DAZ %d)", member, value, daz);
        });
      }
    }
    for (double value : {-0.0, 0.0, 1.0}) {
      ProjectDocument doc;
      LoadProfiles(doc);
      SND_REQUIRE(doc.SetNumber(G(50), member, value));
      for (int daz = 0; daz < 2; ++daz) {
        WithDaz(daz == 1, [&] { SND_CHECK_MSG(BuildDocument(doc).ok, "%s = %g refused (DAZ %d)", member, value, daz); });
      }
    }
  }
}

// --- device preview ----------------------------------------------------------------------------
// Against the in-process 1.2 game (the preview engine behind the live link): OverrideOutput, the state the
// game answers, release and the release on a target switch.
SND_TEST(OutputProfileEditor, DevicePreviewOnTheGameOverridesAndReleases) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_CHECK(router.DevicePreviewAvailable());
  // The first Tick of a session asks for the state.
  router.Tick();
  snd_output_profile_state s{};
  SND_CHECK(rig.Run([&] { router.Tick(); return router.OutputState(&s); }));
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, 0u);
  const std::uint64_t states = rig.conn.client()->Sequences().outputStates;
  router.Tick();  // same session: no second query
  rig.Frame();
  const AuditionResult r = router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 0);
  OPE_REQUIRE_MSG(r.ok, "%s", r.error.c_str());
  SND_CHECK(r.seq != 0u);
  SND_CHECK(router.devicePreviewActive());
  std::int32_t result = -1;
  SND_CHECK(rig.Run([&] { return rig.conn.client()->TakeAck(r.seq, &result); }));
  SND_CHECK_EQ(result, SND_OK);
  SND_CHECK(rig.Run([&] {
    router.Tick();
    return router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u &&
           s.profile == snd::HashId("Phones");
  }));
  SND_CHECK(rig.conn.client()->Sequences().outputStates > states);
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HEADPHONES));
  // A forced profile.
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, snd::HashId("TieB")).ok);
  SND_CHECK(rig.Run([&] { router.Tick(); return router.OutputState(&s) && s.profile == snd::HashId("TieB"); }));
  // Release.
  const AuditionResult rel = router.ReleaseOutputDevice();
  SND_REQUIRE(rel.ok);
  SND_CHECK(!router.devicePreviewActive());
  SND_CHECK(rig.Run([&] { router.Tick(); return router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_UNKNOWN));
  // A target switch releases the game's preview.
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  SND_CHECK(rig.Run([&] { router.Tick(); return router.OutputState(&s) && s.profile == snd::HashId("HdmiHigh"); }));
  router.SetTarget(AuditionTarget::Preview);
  SND_CHECK(!router.devicePreviewActive());
  snd_output_profile_state core{};
  SND_CHECK(rig.Run([&] {
    return rig.engine->OutputState(&core) && (core.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u;
  }));
  // Orderly disconnect: the release is sent and acknowledged before the close.
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  SND_CHECK(rig.Run([&] { return rig.engine->OutputState(&core) && (core.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
  std::thread renderer([&] {
    for (int i = 0; i < 400; ++i) {
      rig.engine->Render(1, nullptr);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  const AuditionResult bye = router.ReleaseForDisconnect(20000);
  renderer.join();
  SND_CHECK(bye.ok);
  SND_CHECK(bye.unsupported.empty());
  rig.conn.Close();
  SND_CHECK(rig.Run([&] { return rig.engine->OutputState(&core) && (core.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
}

// A 1.1 game: the device preview says why and sends nothing.
SND_TEST(OutputProfileEditor, DevicePreviewNeedsALiveLink12Game) {
  ll::MemoryLink link;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 20));
  Connection conn;
  ConnectionDesc d;
  d.connector = &link.connector();
  d.profilerMask = 0;
  d.autoReconnect = false;
  SND_REQUIRE_EQ(conn.Open(d), SND_OK);
  v11::RawGame g;
  SND_REQUIRE(g.Accept(link.acceptor()));
  const v11::RawGame::Frame* hello = g.WaitFor(ll::MessageType::Hello);
  SND_REQUIRE(hello != nullptr);
  const ll::Hello h = ll::ReadFixed<ll::Hello>(hello->payload.data(), static_cast<std::uint32_t>(hello->payload.size()));
  ll::HelloReply rep{};
  rep.protocolMajor = 1;
  rep.protocolMinor = 1;  // a 1.1 game
  rep.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
  rep.runtimeBuildHash = h.projectBuildHash;
  rep.sampleRate = 48000;
  rep.blockSize = 256;
  SND_REQUIRE(g.Send(ll::MessageType::HelloReply, &rep, sizeof(rep)));
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (conn.state() != LinkState::Online && std::chrono::steady_clock::now() < end) {
    conn.Poll();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  SND_REQUIRE(conn.state() == LinkState::Online);
  SND_REQUIRE_EQ(conn.peerMinor(), 1u);
  AuditionRouter router;
  router.Bind(&conn, nullptr);
  router.SetTarget(AuditionTarget::Game);
  std::string why;
  SND_CHECK(!router.DevicePreviewAvailable(&why));
  SND_CHECK_EQ(why, std::string("device preview needs a live link 1.2 game"));
  const AuditionResult r = router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 0);
  SND_CHECK(!r.ok);
  SND_CHECK_EQ(r.error, std::string("device preview needs a live link 1.2 game"));
  SND_CHECK_EQ(r.seq, 0u);
  SND_CHECK(!router.devicePreviewActive());
  SND_CHECK(!router.ReleaseOutputDevice().ok);
  SND_CHECK(!router.QueryOutputState().ok);
  router.Tick();
  snd_output_profile_state s{};
  SND_CHECK(!router.OutputState(&s));
  // Nothing 1.2 reached the game: a Ping round (sent after the calls above) arrives, no OverrideOutput / QueryOutput.
  const std::uint32_t pingSeq = conn.client()->ClearOverrides(true);
  SND_REQUIRE(pingSeq != 0u);
  SND_REQUIRE(g.WaitFor(ll::MessageType::ClearOverrides) != nullptr);
  for (const v11::RawGame::Frame& f : g.frames) {
    SND_CHECK_MSG(f.header.type != static_cast<std::uint16_t>(ll::MessageType::OverrideOutput) &&
                      f.header.type != static_cast<std::uint16_t>(ll::MessageType::QueryOutput),
                  "frame %u sent to a 1.1 game", f.header.type);
  }
  // The live feature table greys the control for the same reason.
  ProjectDocument doc;
  livetest::LoadLive(doc);
  LiveSync sync(doc, livetest::MakeOptions());
  bool row = false;
  for (const LiveFeature& f : sync.features()) {
    if (std::string(f.name).find("device preview") != std::string::npos) {
      row = true;
      SND_CHECK(!f.available);
      SND_CHECK_EQ(f.reason, std::string("device preview needs a live link 1.2 game"));
    }
  }
  SND_CHECK(row);
  conn.Close();
}

// Against the preview engine: its core state changes, and a lateral 3D source sounds different with a
// binaural profile than with a pan profile.
SND_TEST(OutputProfileEditor, DevicePreviewOnThePreviewEngineChangesStateAndSound) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Room.json"] = File("Room", G(60), "\"deviceKinds\": [\"speakers\"], \"spatial\": \"pan\", \"stage\": \"off\"");
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  AuditionRouter router;
  router.Bind(nullptr, rig.engine.get());
  router.SetTarget(AuditionTarget::Preview);
  SND_CHECK(router.DevicePreviewAvailable());
  snd_output_profile_state s{};
  SND_REQUIRE(router.OutputState(&s));
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_UNKNOWN));  // no compose: unknown device
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, 0u);
  // Phones (binaural) for headphones; Room (pan, stage off) for speakers. Same stage, same snapshot? Phones
  // has a snapshot (Sfx -6 dB): the 3D event plays on the master, which the snapshot does not touch.
  bool played = true;
  auto blockFor = [&](std::uint32_t kind, std::uint32_t wantSpatial) {
    played = played && router.SetOutputDevice(prof::DeviceInput{kind, 0, kStereo, 2}, 0).ok;
    rig.engine->StopAll();
    played = played && rig.Run([&] {
      return router.OutputState(&s) && s.device_kind == kind && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u &&
             (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u;
    });
    SND_CHECK_EQ(s.spatial_effective, wantSpatial);
    AuditionRequest q;
    q.eventId = snd::HashId("Dc3D");
    q.atPosition = true;
    q.position[0] = 4.0f;  // to the side of a listener at the origin facing +z
    played = played && router.PlayEvent(q).ok;
    for (int i = 0; i < 40; ++i) rig.Frame();  // past every ramp (binaural crossfade, spatial smoothing)
    return rig.out;
  };
  const std::vector<float> pan = blockFor(SND_DEVICE_KIND_SPEAKERS, SND_SPATIAL_MODE_PAN);
  const std::vector<float> bin = blockFor(SND_DEVICE_KIND_HEADPHONES, SND_SPATIAL_MODE_BINAURAL);
  SND_REQUIRE(played);
  SND_REQUIRE_EQ(pan.size(), bin.size());
  double diff = 0.0, level = 0.0;
  for (std::size_t i = 0; i < pan.size(); ++i) {
    diff += std::fabs(static_cast<double>(pan[i]) - static_cast<double>(bin[i]));
    level += std::fabs(static_cast<double>(pan[i]));
  }
  SND_CHECK(level > 0.0);
  SND_CHECK_MSG(diff > 0.01 * level, "pan and binaural output differ by %g (level %g)", diff, level);
  SND_CHECK_EQ(s.profile, snd::HashId("Phones"));
  // Release: the unknown device again.
  SND_REQUIRE(router.ReleaseOutputDevice().ok);
  SND_CHECK(rig.Run([&] { return router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_UNKNOWN));
  // Out of range: refused (OverrideOutput's checks), nothing recorded.
  SND_CHECK(!router.SetOutputDevice(prof::DeviceInput{32, 0, kStereo, 2}, 0).ok);
  SND_CHECK(!router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, 7, 2}, 0).ok);
  SND_CHECK(!router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 9}, 0).ok);
  SND_CHECK(!router.devicePreviewActive());
  // The state line in words.
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, kStereo, 2}, 0).ok);
  SND_CHECK(rig.Run([&] { return router.OutputState(&s) && s.profile == snd::HashId("PhonesUsb"); }));
  OutputProfileEditor ed(rig.doc);
  const std::string line = OutputStateText(s, &ed);
  SND_CHECK_MSG(line.find("profile 'PhonesUsb' for headphones/usb/stereo/2ch: pan") == 0u, "%s", line.c_str());
  SND_CHECK_MSG(line.find("device preview") != std::string::npos, "%s", line.c_str());
}

// --- event log --------------------------------------------------------------------------------
SND_TEST(OutputProfileEditor, EventLogDecodesAProfileSwitchAndKeepsUnknownKindsRaw) {
  ll::LogEntry e{};
  e.kind = static_cast<std::uint32_t>(snd::notify::EventType::OutputProfile);
  e.id = SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_TRANSITIONING | 0x100u;
  e.handleSlot = 0x0a1b2c3du;
  e.detail = SND_DEVICE_KIND_HEADPHONES | (SND_DEVICE_TRANSPORT_USB << 8) | (kStereo << 16) | (2u << 24);
  SND_CHECK_EQ(LogEntryText(e),
           std::string("output profile  profile 0a1b2c3d  device headphones/usb/stereo/2ch  flags device preview, "
                       "transitioning, 0x00000100"));
  e.handleSlot = 0;
  e.id = 0;
  e.detail = 40u | (99u << 8);
  SND_CHECK_EQ(LogEntryText(e), std::string("output profile  profile 0 (no bank profile)  device 40/99/unknown/0ch  flags -"));
  ll::LogEntry u{};
  u.kind = 999;
  u.id = 0x12;
  u.handleSlot = 3;
  u.detail = 4;
  SND_CHECK_EQ(LogEntryText(u), std::string("event 999  id 00000012  slot 3  detail 4"));
  SND_CHECK_EQ(LogEntryKindName(999), std::string("event 999"));
}

// --- fixes after the independent tests (W1, W2, W4) ---------------------------------------------------------

// W1: a member that is null reads as absent; setting its default (none / not authored / inherit / any) writes
// nothing (D-177), it does not remove the null in a step of its own.
SND_TEST(OutputProfileEditor, NullMembersTakeTheirDefaultWithoutAStep) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Nulls.json"] =
      File("Nulls", G(61),
           "\"deviceKinds\": [\"spdif\"], \"transports\": null, \"speakerLayouts\": null, \"snapshot\": null, \"spatial\": null, "
           "\"latency\": null, \"latencyOffsetMs\": null, \"stage\": null, \"stageAmount\": null, \"transitionMs\": null, "
           "\"priority\": null");
  ProjectDocument doc;
  LoadProfiles(doc, files);
  OutputProfileEditor ed(doc);
  const std::string p = G(61);
  const std::uint64_t rev = doc.revision();
  const std::size_t steps = doc.UndoCount();
  SND_CHECK(ed.SetTransitionMs(p, std::nullopt));
  SND_CHECK(ed.SetSnapshot(p, ""));
  SND_CHECK(ed.SetTransports(p, {}));
  SND_CHECK(ed.SetSpeakerLayouts(p, {}));
  SND_CHECK(ed.SetSpatial(p, SND_SPATIAL_MODE_INHERIT));
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_INHERIT, 0.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_INHERIT, 1.0f));
  SND_CHECK(ed.SetPriority(p, 0));
  SND_CHECK_EQ(doc.revision(), rev);
  SND_CHECK_EQ(doc.UndoCount(), steps);
  // The members are still there as null (the file is not rewritten).
  SND_CHECK(doc.Find(p)->doc.Find("transitionMs") != nullptr && doc.Find(p)->doc.Find("transitionMs")->IsNull());
  SND_CHECK(doc.Find(p)->doc.Find("snapshot") != nullptr && doc.Find(p)->doc.Find("snapshot")->IsNull());
  // Another value replaces the null (one step).
  SND_REQUIRE(ed.SetTransitionMs(p, 40.0f));
  SND_CHECK_EQ(doc.UndoCount(), steps + 1u);
  SND_CHECK_EQ(NumberAt(doc.Find(p)->doc, "transitionMs", -1.0), 40.0);
}

// W2: subnormal amounts are written as the build reads them, whatever the thread's FTZ / DAZ: the bank holds the
// float the setter was given (bit for bit), Get reads it back, and the same value again writes nothing.
SND_TEST(OutputProfileEditor, SubnormalValuesAreWrittenTheSameWithAndWithoutDaz) {
  const std::uint32_t amountBits = 0x00000001u, transitionBits = 0x007FFFFFu, offsetBits = 0x80000001u;
  for (int daz = 0; daz < 2; ++daz) {
    ProjectDocument doc;
    LoadProfiles(doc);
    OutputProfileEditor ed(doc);
    const std::string p = G(50);
    WithDaz(daz == 1, [&] {
      SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, FromBits(amountBits)));
      SND_REQUIRE(ed.SetTransitionMs(p, FromBits(transitionBits)));
      SND_REQUIRE(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, FromBits(offsetBits)));
      OutputProfileValues v;
      SND_REQUIRE(ed.Get(p, &v));
      SND_CHECK_MSG(Bits(v.stageAmount) == amountBits, "stageAmount %08x (DAZ %d)", Bits(v.stageAmount), daz);
      SND_CHECK_MSG(v.transitionMs.has_value() && Bits(*v.transitionMs) == transitionBits, "transitionMs (DAZ %d)", daz);
      SND_CHECK_MSG(Bits(v.latencyOffsetMs) == offsetBits, "latencyOffsetMs %08x (DAZ %d)", Bits(v.latencyOffsetMs), daz);
      const std::size_t steps = doc.UndoCount();
      SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, FromBits(amountBits)));
      SND_CHECK(ed.SetTransitionMs(p, FromBits(transitionBits)));
      SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, FromBits(offsetBits)));
      SND_CHECK_EQ(doc.UndoCount(), steps);
    });
    // The build (DAZ off) reads the same bits.
    const DocBuild b = BuildDocument(doc);
    SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
    const ParsedBank* v = b.FindBank("Main")->view();
    const std::uint32_t row = v->FindId(bf::chunk::OPRF, snd::HashId("Phones"));
    SND_REQUIRE(row != bf::kNone);
    SND_CHECK_MSG(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_stageAmount, row)) == amountBits, "bank stageAmount (DAZ %d)", daz);
    SND_CHECK_MSG(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_transitionMs, row)) == transitionBits, "bank transitionMs (DAZ %d)",
                  daz);
    SND_CHECK_MSG(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_latencyOffsetMs, row)) == offsetBits,
                  "bank latencyOffsetMs (DAZ %d)", daz);
  }
}

// W2 (document.cpp, from 979a121): the number text and the float conversions are decided on the bits. Expected
// texts are the shortest decimals that read back as the double (C strtod); expected float bits from the rounding
// rule (2^-149 units, nearest, ties to even): 1e-40 / 2^-149 = 71362.38... -> 71362 = 0x116C2.
SND_TEST(OutputProfileEditor, NumberTextAndFloatConversionsDoNotDependOnDaz) {
  for (int daz = 0; daz < 2; ++daz) {
    WithDaz(daz == 1, [&] {
      SND_CHECK_EQ(FormatNumber(-4.9e-324), std::string("-5e-324"));
      SND_CHECK_EQ(FormatNumber(4.9e-324), std::string("5e-324"));
      SND_CHECK_EQ(FormatNumber(1e-310), std::string("1e-310"));
      SND_CHECK_EQ(FormatNumber(-0.0), std::string("-0"));
      SND_CHECK_EQ(FormatNumber(0.0), std::string("0"));
      SND_CHECK_EQ(FormatNumber(0.1), std::string("0.1"));
      SND_CHECK_EQ(FormatNumber(-1000.0), std::string("-1000"));
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(1e-40)), 0x000116C2u);
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(-1e-40)), 0x800116C2u);
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(-4.9e-324)), 0x80000000u);
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(0.1)), Bits(0.1f));
      SND_CHECK(FloatToNumber(FromBits(0x00000001u)) == 0x1p-149);
      SND_CHECK(FloatToNumber(FromBits(0x807FFFFFu)) == -0x0.fffffep-126);
      SND_CHECK(FloatToNumber(0.1f) == 0.100000001490116119384765625);
    });
  }
}

namespace {
// An engine that implements only the pure functions (no device preview).
class PlainEngine final : public IPreviewEngine {
 public:
  bool LoadBuild(const DocBuild&, std::string*) override { return true; }
  bool PutFile(const std::string&, const std::vector<std::uint8_t>&) override { return true; }
  std::string PutRebuiltBank(const std::string& f, const std::vector<std::uint8_t>&) override { return f; }
  ll::IConnector* connector() override { return nullptr; }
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
  PreviewStatus Status() const override { return PreviewStatus{}; }
  double StreamPrimeMs() const override { return 0.0; }
};
}  // namespace

// W4: an engine without the device-preview functions is not offered (the reason is said); the preview engine is.
SND_TEST(OutputProfileEditor, DevicePreviewIsNotOfferedByAnEngineWithoutIt) {
  PlainEngine plain;
  AuditionRouter router;
  router.Bind(nullptr, &plain);
  router.SetTarget(AuditionTarget::Preview);
  std::string why;
  SND_CHECK(!router.DevicePreviewAvailable(&why));
  SND_CHECK_EQ(why, std::string("the preview engine has no device preview"));
  SND_CHECK(!router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 0).ok);
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  router.Bind(nullptr, rig.engine.get());
  SND_CHECK(router.DevicePreviewAvailable(&why));
  SND_CHECK(why.empty());
}

// editor-3: DAZ alone and FTZ alone. DAZ alone: the setters write the subnormal they were given (±0x00000001,
// 0x000116C2) and Get reads it back. FTZ alone: replacing a stored 1e-40 (0x000116C2) by 0 is a change (a
// conversion that flushes would read the stored number as 0 already and write nothing).
SND_TEST(OutputProfileEditor, DazAloneAndFtzAloneDoNotChangeWhatIsWritten) {
  for (unsigned csr : {0x0040u, 0x8000u}) {
    ProjectDocument doc;
    LoadProfiles(doc);
    OutputProfileEditor ed(doc);
    const std::string p = G(50);
    WithCsr(csr, [&] {
      for (std::uint32_t bits : {0x00000001u, 0x000116C2u}) {
        SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, FromBits(bits)));
        SND_REQUIRE(ed.SetTransitionMs(p, FromBits(bits)));
        OutputProfileValues v;
        SND_REQUIRE(ed.Get(p, &v));
        SND_CHECK_MSG(Bits(v.stageAmount) == bits, "stageAmount %08x, want %08x (csr %04x)", Bits(v.stageAmount), bits, csr);
        SND_CHECK_MSG(v.transitionMs.has_value() && Bits(*v.transitionMs) == bits, "transitionMs (csr %04x)", csr);
      }
      for (std::uint32_t bits : {0x00000001u, 0x80000001u}) {
        SND_REQUIRE(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, FromBits(bits)));
        OutputProfileValues v;
        SND_REQUIRE(ed.Get(p, &v));
        SND_CHECK_MSG(Bits(v.latencyOffsetMs) == bits, "latencyOffsetMs %08x, want %08x (csr %04x)", Bits(v.latencyOffsetMs),
                      bits, csr);
      }
      // 1e-40 stored, then 0: one step, and the document holds 0.
      SND_REQUIRE(doc.SetNumber(p, "stageAmount", 1e-40));
      const std::size_t steps = doc.UndoCount();
      SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 0.0f));
      SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "setting 0 over 1e-40 wrote %zu steps (csr %04x)", doc.UndoCount() - steps, csr);
      SND_CHECK_EQ(doc.Find(p)->doc.Find("stageAmount")->text, std::string("0"));
    });
  }
}

// editor-6: "the same value" is decided as the build reads the member. A priority literal the build refuses ("-0",
// "1e3", "5.0", "1e400") is rewritten (one step) even when its value equals the requested one; a non-finite float
// member (±1e400) is never "the same" as 0. After each set the document builds.
SND_TEST(OutputProfileEditor, MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame) {
  struct Case {
    const char* literal;
    std::uint32_t priority;
    const char* written;
  };
  for (const Case& c : {Case{"-0", 0, "0"}, Case{"1e3", 1000, "1000"}, Case{"5.0", 5, "5"}, Case{"1e400", 0, "0"}}) {
    std::map<std::string, std::string> files = ProfileFiles();
    files["outputProfiles/HdmiHigh.json"] = File("HdmiHigh", G(56), std::string("\"deviceKinds\": [\"hdmi\"], \"priority\": ") + c.literal);
    ProjectDocument doc;
    LoadProfiles(doc, files);
    SND_CHECK_MSG(!BuildDocument(doc).ok, "priority %s builds", c.literal);
    OutputProfileEditor ed(doc);
    const std::size_t steps = doc.UndoCount();
    SND_REQUIRE(ed.SetPriority(G(56), c.priority));
    SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "priority %s: %zu steps", c.literal, doc.UndoCount() - steps);
    const json::Value* pv = doc.Find(G(56))->doc.Find("priority");
    SND_CHECK_MSG(pv != nullptr && pv->text == c.written, "priority %s written as '%s'", c.literal, pv != nullptr ? pv->text.c_str() : "");
    const DocBuild b = BuildDocument(doc);
    SND_CHECK_MSG(b.ok, "priority %s: %s", c.literal, Dump(b.issues).c_str());
  }
  for (const char* member : {"latencyOffsetMs", "stageAmount", "transitionMs"}) {
    for (const char* literal : {"1e400", "-1e400"}) {
      std::map<std::string, std::string> files = ProfileFiles();
      files["outputProfiles/HdmiHigh.json"] =
          File("HdmiHigh", G(56), std::string("\"deviceKinds\": [\"hdmi\"], \"") + member + "\": " + literal);
      ProjectDocument doc;
      LoadProfiles(doc, files);
      SND_CHECK_MSG(!BuildDocument(doc).ok, "%s %s builds", member, literal);
      OutputProfileEditor ed(doc);
      const std::size_t steps = doc.UndoCount();
      const std::string m = member;
      const bool ok = m == "latencyOffsetMs"   ? ed.SetLatency(G(56), SND_LATENCY_POLICY_INHERIT, 0.0f)
                      : m == "stageAmount"     ? ed.SetStage(G(56), SND_OUTPUT_STAGE_INHERIT, 0.0f)
                                               : ed.SetTransitionMs(G(56), 0.0f);
      SND_REQUIRE(ok);
      SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "%s %s -> 0: %zu steps", member, literal, doc.UndoCount() - steps);
      SND_CHECK_EQ(doc.Find(G(56))->doc.Find(member)->text, std::string("0"));
      const DocBuild b = BuildDocument(doc);
      SND_CHECK_MSG(b.ok, "%s %s: %s", member, literal, Dump(b.issues).c_str());
    }
  }
}

// editor-8: the bounds are inclusive and the next float past them is refused; setting the default on an absent
// member writes nothing; SetBank by GUID and by name.
SND_TEST(OutputProfileEditor, NextFloatBoundsDefaultsWhenAbsentAndSetBank) {
  ProjectDocument doc;
  livetest::LoadLive(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("P", G(1));
  SND_REQUIRE(!p.empty());
  const std::size_t steps = doc.UndoCount();
  const std::uint64_t rev = doc.revision();
  SND_CHECK(!ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, std::nextafter(1000.0f, INFINITY)));
  SND_CHECK(!ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, std::nextafter(-1000.0f, -INFINITY)));
  SND_CHECK(!ed.SetStage(p, SND_OUTPUT_STAGE_OFF, std::nextafter(1.0f, 2.0f)));
  SND_CHECK(!ed.SetStage(p, SND_OUTPUT_STAGE_OFF, std::nextafter(-0.0f, -1.0f)));
  SND_CHECK(!ed.SetTransitionMs(p, std::nextafter(10000.0f, INFINITY)));
  // The defaults on absent members: nothing written, the members stay absent.
  SND_CHECK(ed.SetPriority(p, 0));
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_INHERIT, 0.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_INHERIT, 1.0f));
  SND_CHECK(ed.SetSpatial(p, SND_SPATIAL_MODE_INHERIT));
  SND_CHECK(ed.SetTransports(p, {}));
  SND_CHECK(ed.SetSpeakerLayouts(p, {}));
  SND_CHECK(ed.SetSnapshot(p, ""));
  SND_CHECK(ed.SetTransitionMs(p, std::nullopt));
  SND_CHECK_EQ(doc.UndoCount(), steps);
  SND_CHECK_EQ(doc.revision(), rev);
  for (const char* m : {"priority", "latency", "latencyOffsetMs", "stage", "stageAmount", "spatial", "transports",
                        "speakerLayouts", "snapshot", "transitionMs"}) {
    SND_CHECK_MSG(doc.Find(p)->doc.Find(m) == nullptr, "%s written", m);
  }
  // The inclusive ends are taken.
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, 1000.0f));
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, -1000.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 1.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 0.0f));
  SND_CHECK(ed.SetTransitionMs(p, 10000.0f));
  // SetBank: the same bank by GUID, the same bank written by name (no step, the text stays), a non-bank, another bank.
  json::Value bank2 = json::MakeObject();
  const std::string other = doc.Create("bank", "Other", &bank2);
  SND_REQUIRE(!other.empty());
  std::size_t s0 = doc.UndoCount();
  SND_CHECK(ed.SetBank(p, G(1)));
  SND_CHECK_EQ(doc.UndoCount(), s0);
  SND_REQUIRE(doc.Set(p, "bank", String("Main")));
  s0 = doc.UndoCount();
  SND_CHECK(ed.SetBank(p, G(1)));
  SND_CHECK_EQ(doc.UndoCount(), s0);
  SND_CHECK_EQ(StringAt(doc.Find(p)->doc, "bank"), std::string("Main"));
  SND_CHECK(!ed.SetBank(p, G(10)));  // an event
  SND_CHECK_EQ(doc.UndoCount(), s0);
  SND_CHECK(ed.SetBank(p, other));
  SND_CHECK_EQ(doc.UndoCount(), s0 + 1u);
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK_EQ(v.bank, other);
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

// live-1: a disconnect through the session releases the game's device preview first (its before-disconnect hook),
// so the game does not keep it (the in-process game does not revert on disconnect).
SND_TEST(OutputProfileEditor, SessionDisconnectReleasesTheDevicePreview) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  Session session;
  ConnectionDesc d;
  d.connector = rig.engine->connector();
  d.name = "session-test";
  d.profilerMask = 0;
  d.autoReconnect = false;
  d.projectBuildHash = rig.gameBuild.buildHash;
  SND_REQUIRE(session.Connect(d) == SND_OK);
  AuditionRouter router;
  router.Bind(&session.connection(), rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  session.SetBeforeDisconnect([&router] { router.ReleaseForDisconnect(20000); });
  auto frame = [&] {
    rig.engine->Render(1, nullptr);
    session.Tick(livetest::Now());
    router.Tick();
  };
  auto run = [&](auto pred) {
    for (int i = 0; i < 20000 && !pred(); ++i) {
      frame();
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return pred();
  };
  SND_REQUIRE(run([&] { return session.connection().state() == LinkState::Online; }));
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  SND_REQUIRE(run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
  std::atomic<bool> stop{false};
  std::thread renderer([&] {
    while (!stop.load()) {
      rig.engine->Render(1, nullptr);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  session.Disconnect();
  stop.store(true);
  renderer.join();
  SND_CHECK(!session.connection().IsOpen());
  SND_CHECK(run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
  SND_CHECK(!router.devicePreviewActive());
}

namespace {
ConnectionDesc SecondConnection(ProfileRig& rig, const char* name) {
  ConnectionDesc d;
  d.connector = rig.engine->connector();
  d.name = name;
  d.profilerMask = 0;
  d.autoReconnect = false;
  d.projectBuildHash = rig.gameBuild.buildHash;
  return d;
}
}  // namespace

// live-2: a preview another connection left in the game (it closed without a release) can be released by a new
// router: ReleaseAvailable follows the game's state, not only what this router set.
SND_TEST(OutputProfileEditor, ReleaseIsAvailableForAPreviewAnotherConnectionLeft) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  Connection other;
  SND_REQUIRE(other.Open(SecondConnection(rig, "other-tool")) == SND_OK);
  AuditionRouter a;
  a.Bind(&other, rig.engine.get());
  a.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(rig.Run([&] {
    other.Poll();
    return other.state() == LinkState::Online;
  }));
  SND_REQUIRE(a.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  SND_REQUIRE(rig.Run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
  other.Close();  // no release: the game keeps the override
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter b;
  b.Bind(&rig.conn, rig.engine.get());
  b.SetTarget(AuditionTarget::Game);
  SND_CHECK(!b.devicePreviewActive());
  SND_CHECK(rig.Run([&] {
    b.Tick();
    return b.ReleaseAvailable();
  }));
  SND_REQUIRE(b.ReleaseOutputDevice().ok);
  SND_CHECK(rig.Run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
  SND_CHECK(rig.Run([&] {
    b.Tick();
    return !b.ReleaseAvailable();
  }));
}

// live-2: switching the target while disconnected cannot release the game's preview: the router keeps it marked
// active (instead of forgetting it).
SND_TEST(OutputProfileEditor, ATargetSwitchWhileDisconnectedKeepsThePreviewMarked) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  SND_REQUIRE(rig.Run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
  rig.conn.Close();
  router.SetTarget(AuditionTarget::Preview);
  SND_CHECK(router.devicePreviewActive());
  for (int i = 0; i < 4; ++i) rig.Frame();
  SND_CHECK((rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u);  // still in the game
}

// live-3: the copied game state follows a live edit without any device-preview command (periodic queries).
SND_TEST(OutputProfileEditor, TheCopiedGameStateFollowsLiveEdits) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Room.json"] = File("Room", G(60), "\"deviceKinds\": [\"unknown\"], \"stage\": \"off\"");
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  snd_output_profile_state s{};
  SND_REQUIRE(rig.Run([&] {
    router.Tick();
    return router.OutputState(&s) && s.profile == snd::HashId("Room") && Bits(s.stage_amount) == Bits(1.0f);
  }));
  OutputProfileEditor ed(rig.doc);
  SND_REQUIRE(ed.SetStage(G(60), SND_OUTPUT_STAGE_OFF, 0.25f));
  SND_CHECK(rig.Run([&] {
    router.Tick();
    return router.OutputState(&s) && Bits(s.stage_amount) == Bits(0.25f);
  }));
}

// live-3: a forced profile id the game does not have: the game answers MANUAL_NOT_FOUND and the router stops its
// refresh at that answer (no run of queries up to the limit).
SND_TEST(OutputProfileEditor, AForcedProfileTheGameDoesNotHaveEndsTheRefresh) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  const std::uint64_t states = rig.conn.client()->Sequences().outputStates;
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0xDEADBEEFu).ok);
  snd_output_profile_state s{};
  SND_CHECK(rig.Run([&] {
    router.Tick();
    return !router.refreshing();
  }));
  SND_CHECK(router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
  const std::uint64_t asked = rig.conn.client()->Sequences().outputStates - states;
  SND_CHECK_MSG(asked < 200u, "%llu states for one command", static_cast<unsigned long long>(asked));
}

// live-5: Game -> Preview and a preview set at once on the engine (the in-process game is the same core): the
// game's release is applied before the switch returns, so it does not cancel the new preview.
SND_TEST(OutputProfileEditor, ASwitchToThePreviewEngineIsNotUndoneByTheGamesRelease) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  SND_REQUIRE(rig.Run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
  std::atomic<bool> stop{false};
  std::thread renderer([&] {
    while (!stop.load()) {
      rig.engine->Render(1, nullptr);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  });
  router.SetTarget(AuditionTarget::Preview);
  stop.store(true);
  renderer.join();
  // The game's release is already applied in core when the switch returns (read from core, nothing rendered since).
  SND_CHECK((rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u);
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 0).ok);
  for (int i = 0; i < 10; ++i) rig.Frame();
  SND_REQUIRE(rig.Settle());
  const snd_output_profile_state s = rig.State();
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u);
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HEADPHONES));
  SND_CHECK(router.devicePreviewActive());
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

// live-6 (b): after a release the copied state is asked for again (not left at the set's last answer): the
// set's refresh has ended before the release.
SND_TEST(OutputProfileEditor, TheCopiedStateIsAskedForAgainAfterARelease) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(rig.Run([&] {
    router.Tick();
    return !router.refreshing();
  }));
  SND_REQUIRE(router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u);
  SND_REQUIRE(router.ReleaseOutputDevice().ok);
  SND_CHECK(router.refreshing());
  SND_CHECK(rig.Run([&] {
    router.Tick();
    return !router.refreshing();
  }));
  SND_CHECK(router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u);
}

// live-6 (c): LiveSync's feature row of the device preview with a 1.1 game connected through it (peer minor 1):
// not available, with the reason; the 1.1 rows are available (the peer's minor was read).
SND_TEST(OutputProfileEditor, TheFeatureRowOfTheDevicePreviewWithAMinor1Peer) {
  ll::MemoryLink link;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 20));
  ProjectDocument doc;
  livetest::LoadLive(doc);
  LiveSync sync(doc, livetest::MakeOptions());
  Connection conn;
  ConnectionDesc d;
  d.connector = &link.connector();
  d.profilerMask = 0;
  d.autoReconnect = false;
  SND_REQUIRE_EQ(conn.Open(sync.Prepare(d)), SND_OK);
  v11::RawGame g;
  SND_REQUIRE(g.Accept(link.acceptor()));
  const v11::RawGame::Frame* hello = g.WaitFor(ll::MessageType::Hello);
  SND_REQUIRE(hello != nullptr);
  const ll::Hello h = ll::ReadFixed<ll::Hello>(hello->payload.data(), static_cast<std::uint32_t>(hello->payload.size()));
  ll::HelloReply rep{};
  rep.protocolMajor = 1;
  rep.protocolMinor = 1;  // a 1.1 game
  rep.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
  rep.runtimeBuildHash = h.projectBuildHash;
  rep.sampleRate = 48000;
  rep.blockSize = 256;
  SND_REQUIRE(g.Send(ll::MessageType::HelloReply, &rep, sizeof(rep)));
  auto rowOf = [&](const char* part) -> std::optional<LiveFeature> {
    for (const LiveFeature& f : sync.features()) {
      if (std::string(f.name).find(part) != std::string::npos) return f;
    }
    return std::nullopt;
  };
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (std::chrono::steady_clock::now() < end) {
    const ConnectionEvents ev = conn.Poll();
    sync.Tick(conn, ev, livetest::Now());
    const std::optional<LiveFeature> banks = rowOf("QueryBanks");
    if (conn.state() == LinkState::Online && banks && banks->available) break;
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  SND_REQUIRE_EQ(conn.peerMinor(), 1u);
  const std::optional<LiveFeature> banks = rowOf("QueryBanks");
  SND_REQUIRE(banks.has_value());
  SND_REQUIRE(banks->available);  // the minor-1 peer is known to LiveSync
  const std::optional<LiveFeature> row = rowOf("device preview");
  SND_REQUIRE(row.has_value());
  SND_CHECK(!row->available);
  SND_CHECK_EQ(row->reason, std::string("device preview needs a live link 1.2 game"));
  conn.Close();
}

// live-6 (d): the refresh after a set does not end while the game's state is still TRANSITIONING (a 1000 ms
// transition: many blocks of the rig).
SND_TEST(OutputProfileEditor, TheRefreshDoesNotEndWhileTheGameIsTransitioning) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Slow.json"] = File("Slow", G(61), "\"deviceKinds\": [\"virtual\"], \"transitionMs\": 1000");
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Settle());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_VIRTUAL, 0, kStereo, 2}, 0).ok);
  bool sawTransition = false;
  SND_REQUIRE(rig.Run([&] {
    router.Tick();
    sawTransition = sawTransition || (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u;
    return !router.refreshing();
  }));
  SND_CHECK(sawTransition);  // the switch did transition in the game
  snd_output_profile_state s{};
  SND_REQUIRE(router.OutputState(&s));
  SND_CHECK_EQ(s.profile, snd::HashId("Slow"));
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
}

// live-6 (e): a target switch with no game: the preview on the preview engine is released there, and the router
// is no longer active.
SND_TEST(OutputProfileEditor, ATargetSwitchWithNoGameReleasesOnThePreviewEngine) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());  // the connection is never opened
  router.SetTarget(AuditionTarget::Preview);
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_HDMI, 0, kStereo, 2}, 0).ok);
  SND_REQUIRE(rig.Run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
  router.SetTarget(AuditionTarget::Game);
  SND_CHECK(!router.devicePreviewActive());
  SND_CHECK(rig.Run([&] { return (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
  std::string why;
  SND_CHECK(!router.DevicePreviewAvailable(&why));
  SND_CHECK(!router.ReleaseAvailable());
}

// live-4: a long line is not cut (every flag set, the longest names): the whole text is there.
SND_TEST(OutputProfileEditor, TheEventLogLineIsNotCut) {
  ll::LogEntry e{};
  e.kind = static_cast<std::uint32_t>(snd::notify::EventType::OutputProfile);
  e.id = SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_TRANSITIONING |
         SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING | SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE |
         SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK | SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK |
         SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND | 0x80000000u;
  e.handleSlot = 0x0a1b2c3du;
  e.detail = snd::cmd::PackOutputDevice(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH,
                                        SND_SPEAKER_LAYOUT_SURROUND_7, 8);
  // Names from the build tool's tables (DeviceKindName etc.); flags in the order LogEntryText lists them.
  const std::string want = "output profile  profile 0a1b2c3d  device " + DeviceKindName(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES) +
                           "/" + TransportName(SND_DEVICE_TRANSPORT_BLUETOOTH) + "/" +
                           SpeakerLayoutName(SND_SPEAKER_LAYOUT_SURROUND_7) +
                           "/8ch  flags device preview, transitioning, snapshot missing, surround, surround fallback, "
                           "binaural fallback, manual profile not found, 0x80000000";
  SND_CHECK(want.size() > 160u);
  SND_CHECK_EQ(LogEntryText(e), want);
}
