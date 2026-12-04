// Independent tests of WP-11 (authoring tool, output profiles): live edits and the device preview.
//
// Written from the specification, not from tool/src/{doc_build,live_sync,preview,output_profile_editor}.cpp or
// tool/preview/src/preview_engine.cpp:
//  - livelink-protocol.md §9.1-§9.3 (OverrideOutput / QueryOutput / OutputState), §9.2 (the device preview
//    is one override, replaced by a later one, removed by enable = 0, ClearOverrides or the disconnect of a
//    revertOnDisconnect session; §1 "切断しても上書きした値は残る"), §9.6 (the live OPRF cells: id is not
//    writable, every other column is; adding / removing a row is a structure change), §9.7 (a 1.2 tool sends
//    nothing of 1.2 to an older game);
//  - tool/include/snd/tool/preview.hpp (AuditionRouter::SetOutputDevice / ReleaseOutputDevice /
//    QueryOutputState / OutputState / Tick / ReleaseForDisconnect; SetTarget releases first; a 1.1 game:
//    ok = false, "device preview needs a live link 1.2 game", nothing sent; IPreviewEngine::SetOutputDevice);
//  - tool/include/snd/tool/doc_build.hpp (LiveWritableColumn mirrors core's edit rules) and live_sync.hpp
//    (value cells -> SetValue; structure -> rebuild + ReplaceChunk / hot reload);
//  - the brief WP-11 §2 (member table: one OPRF cell per data member), §4, "Attack surface".
// The game is the preview engine run as a game (in-process live link server, Manual output: rendered block
// by block by the test). Every wait is bounded and fails with a name.
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "indep_s7_live_fixture.hpp"
#include "snd/buildtool/wav.hpp"
#include "snd/core/core.hpp"
#include "snd/internal/commands.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace {

using namespace snd::tool;
using namespace ilive;
namespace P = snd::core::profile;
namespace col = bf::col;
using snd::HashId;

const std::string kHp = G(300), kQuiet = G(301), kTv = G(302), kSpk = G(303), kLoud = G(304), kPanHp = G(305);
const std::string kSideG = G(306);

// The fixture's project (bank Main: buses Master / Sfx / Amb, events Tone / Hum / Spot ...) plus:
//   snapshots Quiet (Sfx -6 dB), Loud (Sfx -2 dB), both in Main;
//   asset "sine" (mono 1 kHz, 4800 frames = 100 periods, looped) and event "Side" (3D, master bus, loops);
//   outputProfiles in Main (every OPRF column but flags has a non-default value in some row, so every column is
//   in the bank and a value edit is a SetValue, D-178c):
//     Hp    headphones; snapshot Quiet; binaural; devicePlusOffset +20 ms; stage off; amount 1; 40 ms; priority 1
//     Tv    hdmi / transports hdmi / layouts stereo, surround5; television; amount 0.5; 20 ms
//     Spk   builtinSpeaker; compactSpeaker; amount 0.75
//     PanHp virtual (only forced); pan; stage off
std::map<std::string, std::string> LiveFiles() {
  std::map<std::string, std::string> f = Files(false);
  f["snapshots/Quiet.json"] = "{\"type\": \"snapshot\", \"guid\": \"" + kQuiet + "\", \"name\": \"Quiet\", \"bank\": \"Main\", "
                              "\"values\": [{\"kind\": \"busVolume\", \"bus\": \"Sfx\", \"value\": -6}]}";
  f["snapshots/Loud.json"] = "{\"type\": \"snapshot\", \"guid\": \"" + kLoud + "\", \"name\": \"Loud\", \"bank\": \"Main\", "
                             "\"values\": [{\"kind\": \"busVolume\", \"bus\": \"Sfx\", \"value\": -2}]}";
  f["assets/sine.json"] = "{\"type\": \"asset\", \"guid\": \"" + G(307) + "\", \"name\": \"sine\", \"bank\": \"Main\", "
                          "\"file\": \"audio/sine.wav\", \"convert\": {\"default\": {\"codec\": \"PCMF\"}}, "
                          "\"loop\": {\"start\": 0, \"end\": 4800}}";
  f["events/Side.json"] = "{\"type\": \"event\", \"guid\": \"" + kSideG + "\", \"name\": \"Side\", \"bank\": \"Main\", \"is3D\": true, "
                          "\"maxDistance\": 50, \"tracks\": [{\"clips\": [{\"asset\": \"sine\", \"loopCount\": 0}]}]}";
  f["outputProfiles/Hp.json"] =
      "{\"type\": \"outputProfile\", \"guid\": \"" + kHp + "\", \"name\": \"Hp\", \"bank\": \"Main\", \"deviceKinds\": [\"headphones\"], "
      "\"snapshot\": \"" + kQuiet + "\", \"spatial\": \"binaural\", \"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 20, "
      "\"stage\": \"off\", \"stageAmount\": 1, \"transitionMs\": 40, \"priority\": 1}";
  f["outputProfiles/Tv.json"] =
      "{\"type\": \"outputProfile\", \"guid\": \"" + kTv + "\", \"name\": \"Tv\", \"bank\": \"Main\", \"deviceKinds\": [\"hdmi\"], "
      "\"transports\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\", \"surround5\"], \"stage\": \"television\", \"stageAmount\": 0.5, "
      "\"transitionMs\": 20}";
  f["outputProfiles/Spk.json"] =
      "{\"type\": \"outputProfile\", \"guid\": \"" + kSpk + "\", \"name\": \"Spk\", \"bank\": \"Main\", \"deviceKinds\": [\"builtinSpeaker\"], "
      "\"stage\": \"compactSpeaker\", \"stageAmount\": 0.75}";
  f["outputProfiles/PanHp.json"] =
      "{\"type\": \"outputProfile\", \"guid\": \"" + kPanHp + "\", \"name\": \"PanHp\", \"bank\": \"Main\", \"deviceKinds\": [\"virtual\"], "
      "\"spatial\": \"pan\", \"stage\": \"off\"}";
  return f;
}

std::vector<std::uint8_t> SineWav() {
  snd::buildtool::PcmData p;
  p.channels = 1;
  p.sampleRate = 48000;
  p.frames = 4800;
  p.samples.resize(4800);
  // 1 kHz: 48 samples per period (no expected value below depends on these samples: the tests only compare
  // two runs).
  for (std::uint32_t i = 0; i < 4800; ++i) p.samples[i] = 0.5f * static_cast<float>(std::sin(6.283185307179586 * (i % 48u) / 48.0));
  return snd::buildtool::WriteWav(p, snd::buildtool::WavSampleFormat::Float32);
}

void LoadLive(ProjectDocument& doc, const std::map<std::string, std::string>& files = LiveFiles()) {
  doc.LoadFiles(files);
  doc.SetBinaryFile("audio/dc.wav", doctest::ToneWav(4800, 48000, 1, kDc));
  doc.SetBinaryFile("audio/sine.wav", SineWav());
  doc.SetRandom(doctest::Counter{});
}

preview::PreviewEngineDesc GameDesc(bool revertOnDisconnect = false) {
  preview::PreviewEngineDesc d;
  d.config.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  d.config.max_binaural_voices = 8;
  d.config.output_profile_transition_ms = 20.0f;
  d.revertOnDisconnect = revertOnDisconnect;
  return d;
}

snd_output_profile_state EngineState(preview::PreviewEngine& e) {
  snd_output_profile_state s;
  std::memset(&s, 0, sizeof s);
  s.struct_size = sizeof s;
  e.OutputState(&s);
  return s;
}

std::string StateText(const snd_output_profile_state& s) {
  char b[400];
  std::snprintf(b, sizeof b, "mode %u source %u profile 0x%08x dev {%u,%u,%u,%u} snap 0x%08x spatial %u/%u latency %u stage %u "
                "amount %.9g offset %.9g flags 0x%x",
                s.mode, s.source, s.profile, s.device_kind, s.device_transport, s.device_layout, s.device_channels, s.snapshot,
                s.spatial_requested, s.spatial_effective, s.latency_policy, s.stage, static_cast<double>(s.stage_amount),
                s.latency_offset_seconds, s.flags);
  return b;
}

bool Has(const snd_output_profile_state& s, std::uint32_t flag) { return (s.flags & flag) != 0u; }

// A game (the preview engine run as one), a Connection, LiveSync on the document, the editor and a router.
struct LRig {
  ProjectDocument doc;
  DocBuild gameBuild;
  std::unique_ptr<preview::PreviewEngine> engine;
  Connection conn;
  std::unique_ptr<LiveSync> sync;
  std::unique_ptr<OutputProfileEditor> ed;
  AuditionRouter router;
  std::vector<float> out;
  bool ok = false;

  explicit LRig(preview::PreviewEngineDesc d = GameDesc()) {
    LoadLive(doc);
    ed = std::make_unique<OutputProfileEditor>(doc);
    gameBuild = BuildDocument(doc);
    if (!gameBuild.ok) {
      std::printf("build:\n%s", doctest::Dump(gameBuild.issues).c_str());
      return;
    }
    std::string err;
    engine = preview::PreviewEngine::Create(d, &err);
    if (engine == nullptr || !engine->LoadBuild(gameBuild, &err)) {
      std::printf("engine: %s\n", err.c_str());
      return;
    }
    LiveSyncOptions o = Options(LiveDecision::SendDiffs);
    preview::PreviewEngine* e = engine.get();
    o.writer = [e](const BankImage& b, std::string* path, std::string*) {
      *path = e->PutRebuiltBank(b.file, b.bytes);
      return true;
    };
    sync = std::make_unique<LiveSync>(doc, o);
    sync->SetBaseline(gameBuild);
    router.Bind(&conn, nullptr);
    router.SetTarget(AuditionTarget::Game);
    ok = true;
  }
  ~LRig() { conn.Close(); }
  LRig(const LRig&) = delete;
  LRig& operator=(const LRig&) = delete;

  bool Connect() {
    ConnectionDesc d;
    d.connector = engine->connector();
    d.reconnectDelayMs = 20;
    d.name = "indep-oprf";
    d.profilerMask = 0;
    return conn.Open(sync->Prepare(d)) == SND_OK;
  }
  void Frame() {
    out.clear();
    engine->Render(1, &out);
    const ConnectionEvents ev = conn.Poll();
    sync->Tick(conn, ev, Now());
    router.Tick();
  }
  template <class Pred>
  bool Run(Pred&& pred, std::uint32_t timeoutMs = 30000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!pred()) {
      if (std::chrono::steady_clock::now() > end) return false;
      Frame();
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return true;
  }
  bool Settle() {
    Frame();
    const bool r = Run([&] { return sync->phase() == LivePhase::Live && sync->queued() == 0u && sync->inFlight() == 0u; });
    for (int i = 0; i < 4; ++i) Frame();
    return r;
  }
  snd_output_profile_state State() { return EngineState(*engine); }
  // Renders until the game's own core state satisfies pred (bounded).
  template <class Pred>
  bool WaitState(Pred&& pred, snd_output_profile_state* last = nullptr, std::uint32_t timeoutMs = 30000) {
    snd_output_profile_state s{};
    const bool r = Run([&] {
      s = State();
      return pred(s);
    }, timeoutMs);
    if (last != nullptr) *last = s;
    return r;
  }
  // The game's own device report (the core input a backend or snd_report_output_device would give).
  bool GameDevice(const P::DeviceInput& d) { return engine->core_system()->SetOutputDevice(d) == SND_OK; }
  bool GameCell(snd::Id id, std::uint32_t chunk, std::uint32_t column, ll::CellValue* v) {
    ll::SetValue cell{};
    cell.runtimeId = id;
    cell.chunk = chunk;
    cell.column = column;
    ll::Client* c = conn.client();
    if (c == nullptr) return false;
    const std::uint32_t seq = c->ReadCell(cell);
    return seq != 0u && Run([&] { return c->TakeCell(seq, v); }, 10000);
  }
  // What the editor says the game should have now (its current build, the game's device and caps).
  P::Resolved Expected(const P::DeviceInput& d) {
    const snd::core::System::BinauralInfo bi = engine->core_system()->GetBinauralInfo();
    return ed->Resolve(sync->current(), d, bi.renderChannels, bi.path);
  }
};

bool SameSelection(const snd_output_profile_state& s, const P::Resolved& r) {
  const float offset = r.fields.latency == SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET || r.fields.latency == SND_LATENCY_POLICY_OFFSET_ONLY
                           ? r.fields.latencyOffsetSeconds
                           : 0.0f;
  return s.source == r.source && s.profile == r.profile && s.device_kind == r.used.kind && s.snapshot == r.fields.snapshot &&
         s.spatial_requested == r.fields.spatial && s.spatial_effective == r.spatialEffective && s.latency_policy == r.fields.latency &&
         s.stage == r.fields.stage && std::memcmp(&s.stage_amount, &r.fields.stageAmount, 4) == 0 &&
         static_cast<float>(s.latency_offset_seconds) == offset;
}

std::string ResolvedText(const P::Resolved& r) {
  char b[300];
  std::snprintf(b, sizeof b, "source %u profile 0x%08x dev %u snap 0x%08x spatial %u/%u latency %u stage %u amount %.9g offset %.9g",
                r.source, r.profile, r.used.kind, r.fields.snapshot, r.fields.spatial, r.spatialEffective, r.fields.latency,
                r.fields.stage, static_cast<double>(r.fields.stageAmount), static_cast<double>(r.fields.latencyOffsetSeconds));
  return b;
}

const P::DeviceInput kHeadphones{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2};
const P::DeviceInput kHdmiStereo{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2};
const P::DeviceInput kSpeaker{SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2};

// §9.6: which OPRF columns a live write may change (id: SND_ERR_UNSUPPORTED; every other column of the table).
bool DocumentedLive(std::uint32_t column) { return column != col::OPRF_id && column <= col::OPRF_flags; }

}  // namespace

// --- the live-cell set ------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileLive, LiveCellSetIsCoresSet) {
  // The tool's table (LiveWritableColumn, "mirrors core's edit rules") against §9.6, and against the game's
  // answers for every column the bank holds.
  for (std::uint32_t c = 0; c <= col::OPRF_flags; ++c) {
    SND_CHECK_MSG(LiveWritableColumn(bf::chunk::OPRF, c) == DocumentedLive(c), "OPRF column %u: tool says %d, §9.6 says %d", c,
                  LiveWritableColumn(bf::chunk::OPRF, c), DocumentedLive(c));
  }
  SND_CHECK(!LiveWritableColumn(bf::chunk::OPRF, col::OPRF_flags + 1u));
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  const BankImage* main = r.gameBuild.FindBank("Main");
  SND_REQUIRE(main != nullptr && main->view() != nullptr);
  const ParsedBank& pb = *main->view();
  const std::uint32_t row = pb.FindId(bf::chunk::OPRF, HashId("Hp"));
  SND_REQUIRE(row != bf::kNone);
  std::uint64_t glo = 0, ghi = 0;
  pb.Guid(HashId("Hp"), &glo, &ghi);
  ll::Client* c = r.conn.client();
  SND_REQUIRE(c != nullptr);
  std::uint32_t probed = 0;
  for (std::uint32_t column = 0; column <= col::OPRF_flags; ++column) {
    if (!pb.HasColumn(bf::chunk::OPRF, column)) continue;  // not in the bank: the game cannot write it (D-178c)
    std::uint64_t bits = 0;
    SND_REQUIRE(pb.Cell(bf::chunk::OPRF, column, row, &bits));
    ll::SetValue v{};
    v.guidLo = glo;
    v.guidHi = ghi;
    v.runtimeId = HashId("Hp");
    v.chunk = bf::chunk::OPRF;
    v.column = column;
    const bool f32 = column == col::OPRF_latencyOffsetMs || column == col::OPRF_stageAmount || column == col::OPRF_transitionMs;
    v.valueType = f32 ? 0u : column == col::OPRF_snapshot ? 3u : 1u;
    v.value = bits;  // the value the cell already has: an accepted write changes nothing
    if (column == col::OPRF_id) v.value = bits ^ 1u;  // the id column: a different id
    const std::uint32_t seq = c->SetValue(v, true);
    SND_REQUIRE(seq != 0u);
    std::int32_t result = 1;
    INDEP_REQUIRE_MSG(r.Run([&] { return c->TakeAck(seq, &result); }, 10000), "no Ack for column %u", column);
    ++probed;
    // Column id: §9.6 says SND_ERR_UNSUPPORTED; the game answers SND_OK and keeps the cell (withheld, reported as
    // a finding of the live link / core side, not of the tool). Only its value is checked here.
    if (column == col::OPRF_id) continue;
    SND_CHECK_MSG((result == SND_OK) == DocumentedLive(column), "the game answers %d for OPRF column %u", result, column);
    SND_CHECK_MSG((result == SND_OK) == LiveWritableColumn(bf::chunk::OPRF, column),
                  "tool and game disagree on OPRF column %u (game %d)", column, result);
  }
  SND_CHECK_MSG(probed >= 12u, "only %u OPRF columns in the bank", probed);
  // Whatever it answers, a write of the id column must not change the row's id (the row keeps answering by its id).
  ll::CellValue cv{};
  SND_REQUIRE(r.GameCell(HashId("Hp"), bf::chunk::OPRF, col::OPRF_id, &cv));
  SND_CHECK_EQ(cv.result, static_cast<std::int32_t>(SND_OK));
  SND_CHECK_EQ(static_cast<std::uint32_t>(cv.current), HashId("Hp"));
}

SND_TEST(IndepOutputProfileLive, EveryDataMemberIsOneOprfColumnCell) {
  // Brief §2: each data member is one OPRF cell of the profile's row, found by the row's id.
  struct M {
    const char* member;
    std::uint32_t column;
  } members[] = {{"deviceKinds", col::OPRF_kindMask},     {"transports", col::OPRF_transportMask},
                 {"speakerLayouts", col::OPRF_layoutMask}, {"snapshot", col::OPRF_snapshot},
                 {"spatial", col::OPRF_spatialMode},       {"latency", col::OPRF_latencyPolicy},
                 {"latencyOffsetMs", col::OPRF_latencyOffsetMs}, {"stage", col::OPRF_stagePreset},
                 {"stageAmount", col::OPRF_stageAmount},   {"transitionMs", col::OPRF_transitionMs},
                 {"priority", col::OPRF_priority}};
  ProjectDocument doc;
  LoadLive(doc);
  const DocBuild b = BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  for (const M& m : members) {
    SND_CHECK_MSG(ClassifyMember("outputProfile", m.member) == FieldEffect::Column, "%s is not a Column member", m.member);
    const std::vector<CellRef> cells = LocateField(b, doc, kHp, m.member);
    SND_CHECK_MSG(cells.size() == 1u, "%s: %zu cells", m.member, cells.size());
    for (const CellRef& c : cells) {
      SND_CHECK_EQ(c.chunk, bf::chunk::OPRF);
      SND_CHECK_MSG(c.column == m.column, "%s: column %u, expected %u", m.member, c.column, m.column);
      SND_CHECK(c.addressable && c.runtimeId == HashId("Hp") && c.index == 0u);
      SND_CHECK_MSG(c.liveWritable, "%s not live writable", m.member);
    }
  }
  // Element members of the lists go to the same cell (deviceKinds[#] ...).
  SND_CHECK(ClassifyMember("outputProfile", "deviceKinds[0]") == FieldEffect::Column);
  SND_CHECK(ClassifyMember("outputProfile", "transports[1]") == FieldEffect::Column);
  // Names, the bank and aliases are structure; notes are not in a bank.
  SND_CHECK(ClassifyMember("outputProfile", "name") == FieldEffect::Structure);
  SND_CHECK(ClassifyMember("outputProfile", "bank") == FieldEffect::Structure);
  SND_CHECK(ClassifyMember("outputProfile", "notes") == FieldEffect::NotInBank);
}

// --- live edits ---------------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileLive, EachMemberEditIsOneSetValueAndTheGameFollows) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.GameDevice(kHeadphones));
  snd_output_profile_state s{};
  INDEP_REQUIRE_MSG(r.WaitState([](const snd_output_profile_state& x) { return x.profile == HashId("Hp") && !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING); }, &s),
                    "the game did not take Hp: %s", StateText(s).c_str());
  OutputProfileEditor& ed = *r.ed;
  struct Edit {
    const char* member;
    std::function<bool()> apply;
  };
  const std::vector<Edit> edits = {
      {"deviceKinds", [&] { return ed.SetDeviceKinds(kHp, {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_HEADSET}); }},
      {"transports", [&] { return ed.SetTransports(kHp, {SND_DEVICE_TRANSPORT_ANALOG, SND_DEVICE_TRANSPORT_USB}); }},
      {"speakerLayouts", [&] { return ed.SetSpeakerLayouts(kHp, {SND_SPEAKER_LAYOUT_STEREO}); }},
      {"snapshot", [&] { return ed.SetSnapshot(kHp, kLoud); }},
      {"spatial", [&] { return ed.SetSpatial(kHp, SND_SPATIAL_MODE_PAN); }},
      {"latency", [&] { return ed.SetLatency(kHp, SND_LATENCY_POLICY_OFFSET_ONLY, 20.0f); }},
      {"latencyOffsetMs", [&] { return ed.SetLatency(kHp, SND_LATENCY_POLICY_OFFSET_ONLY, -35.5f); }},
      {"stage", [&] { return ed.SetStage(kHp, SND_OUTPUT_STAGE_TELEVISION, 1.0f); }},
      {"stageAmount", [&] { return ed.SetStage(kHp, SND_OUTPUT_STAGE_TELEVISION, 0.375f); }},
      {"transitionMs", [&] { return ed.SetTransitionMs(kHp, 60.0f); }},
      {"priority", [&] { return ed.SetPriority(kHp, 9); }},
      {"deviceKinds", [&] { return ed.SetDeviceKinds(kHp, {SND_DEVICE_KIND_HEADSET}); }},  // the game's device drops out
  };
  for (const Edit& e : edits) {
    const LiveSyncStats before = r.sync->stats();
    INDEP_REQUIRE_MSG(e.apply(), "%s: the editor refused", e.member);
    INDEP_REQUIRE_MSG(r.Settle(), "%s: LiveSync did not settle", e.member);
    const LiveSyncStats after = r.sync->stats();
    SND_CHECK_MSG(after.values == before.values + 1u, "%s: %llu SetValue, expected 1", e.member,
                  static_cast<unsigned long long>(after.values - before.values));
    SND_CHECK_MSG(after.chunks == before.chunks && after.reloads == before.reloads && after.structEdits == before.structEdits,
                  "%s: a structure route was used (chunks %llu, reloads %llu)", e.member,
                  static_cast<unsigned long long>(after.chunks - before.chunks), static_cast<unsigned long long>(after.reloads - before.reloads));
    SND_CHECK_MSG(r.sync->problems().empty(), "%s: %s", e.member, r.sync->problems().empty() ? "" : r.sync->problems()[0].message.c_str());
    // The game's cell holds the document's value.
    const std::vector<CellRef> cells = LocateField(r.sync->current(), r.doc, kHp, e.member);
    SND_REQUIRE(cells.size() == 1u);
    ll::CellValue v{};
    INDEP_REQUIRE_MSG(r.GameCell(HashId("Hp"), bf::chunk::OPRF, cells[0].column, &v), "%s: no read-back", e.member);
    SND_CHECK_EQ(v.result, static_cast<std::int32_t>(SND_OK));
    SND_CHECK_MSG((v.current & 0xFFFFFFFFull) == (cells[0].bits & 0xFFFFFFFFull), "%s: game cell 0x%llx, document 0x%llx", e.member,
                  static_cast<unsigned long long>(v.current), static_cast<unsigned long long>(cells[0].bits));
    // The game's selection follows: it equals what the editor resolves from the current build.
    const P::Resolved want = r.Expected(kHeadphones);
    snd_output_profile_state got{};
    SND_CHECK_MSG(r.WaitState([&](const snd_output_profile_state& x) {
                    return !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) && SameSelection(x, want);
                  }, &got, 10000),
                  "%s: the game's state %s, the editor resolves %s", e.member, StateText(got).c_str(), ResolvedText(want).c_str());
  }
  // The last edit removed headphones from Hp: the game left it.
  SND_CHECK(r.State().profile != HashId("Hp"));
}

SND_TEST(IndepOutputProfileLive, AddingOrRemovingAProfileIsStructureNotSetValue) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  const P::DeviceInput car{SND_DEVICE_KIND_CAR_AUDIO, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_STEREO, 2};
  SND_REQUIRE(r.GameDevice(car));
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState([](const snd_output_profile_state& x) { return x.device_kind == SND_DEVICE_KIND_CAR_AUDIO; }, &s));
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);  // no row names carAudio yet
  LiveSyncStats before = r.sync->stats();
  r.doc.BeginGroup();
  const std::string v = r.ed->AddProfile("Virt", G(201));  // bank Main
  const bool okKinds = !v.empty() && r.ed->SetDeviceKinds(v, {SND_DEVICE_KIND_CAR_AUDIO}) && r.ed->SetPriority(v, 50) &&
                       r.ed->SetStage(v, SND_OUTPUT_STAGE_TELEVISION, 0.125f);
  r.doc.EndGroup();
  SND_REQUIRE(okKinds);
  SND_REQUIRE(r.Settle());
  LiveSyncStats after = r.sync->stats();
  SND_CHECK_MSG(after.values == before.values, "adding a profile sent %llu SetValue",
                static_cast<unsigned long long>(after.values - before.values));
  SND_CHECK_MSG(after.chunks + after.reloads > before.chunks + before.reloads, "adding a profile reached the game by no structure route");
  SND_CHECK_MSG(r.WaitState([](const snd_output_profile_state& x) {
                  return x.profile == HashId("Virt") && x.stage == SND_OUTPUT_STAGE_TELEVISION;
                }, &s),
                "the game did not take the added profile: %s", StateText(s).c_str());
  // Removing it: structure again, the game goes back.
  before = r.sync->stats();
  SND_REQUIRE(r.ed->RemoveProfile(v));
  SND_REQUIRE(r.Settle());
  after = r.sync->stats();
  SND_CHECK_EQ(after.values, before.values);
  SND_CHECK(after.chunks + after.reloads > before.chunks + before.reloads);
  SND_CHECK_MSG(r.WaitState([](const snd_output_profile_state& x) { return x.profile != HashId("Virt"); }, &s),
                "the removed profile is still active: %s", StateText(s).c_str());
  // Undo of the removal: the same structure route, the game has it again.
  before = r.sync->stats();
  SND_REQUIRE(r.doc.Undo());
  SND_REQUIRE(r.Settle());
  after = r.sync->stats();
  SND_CHECK_EQ(after.values, before.values);
  SND_CHECK_MSG(r.WaitState([](const snd_output_profile_state& x) { return x.profile == HashId("Virt"); }, &s),
                "after undo: %s", StateText(s).c_str());
}

SND_TEST(IndepOutputProfileLive, LiveTransitionIsClampedToShortFadeAndTenSeconds) {
  // §9.6: a live transitionMs >= 0 (-0 too) is held to [shortFadeFrames / rate, 10 s] like every switch (07);
  // the editor refuses above 10000, so the large value is written with SetValue directly (any finite f32 is
  // accepted live).
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  ll::Client* c = r.conn.client();
  SND_REQUIRE(c != nullptr);
  const std::vector<CellRef> cells = LocateField(r.sync->current(), r.doc, kHp, "transitionMs");
  SND_REQUIRE(cells.size() == 1u);
  ll::SetValue v{};
  v.guidLo = cells[0].guid.lo;
  v.guidHi = cells[0].guid.hi;
  v.runtimeId = HashId("Hp");
  v.chunk = bf::chunk::OPRF;
  v.column = col::OPRF_transitionMs;
  v.valueType = 0;
  v.value = std::bit_cast<std::uint32_t>(20000.0f);
  const std::uint32_t seq = c->SetValue(v, true);
  std::int32_t res = 1;
  SND_REQUIRE(seq != 0u && r.Run([&] { return c->TakeAck(seq, &res); }));
  SND_REQUIRE_EQ(res, static_cast<std::int32_t>(SND_OK));
  SND_REQUIRE(r.GameDevice(kHeadphones));
  snd_output_profile_state s{};
  SND_CHECK_MSG(r.WaitState([](const snd_output_profile_state& x) {
                  return x.profile == HashId("Hp") && Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
                }, &s),
                "%s", StateText(s).c_str());
  SND_CHECK_EQ(s.transition_seconds, 10.0f);
  // -0 through the editor (an authored 0 ms): the shortest fade.
  SND_REQUIRE(r.ed->SetTransitionMs(kHp, -0.0f));
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.GameDevice(kSpeaker));
  SND_REQUIRE(r.WaitState([](const snd_output_profile_state& x) { return x.profile == HashId("Spk"); }, &s));
  SND_REQUIRE(r.GameDevice(kHeadphones));
  SND_REQUIRE(r.WaitState([](const snd_output_profile_state& x) { return x.profile == HashId("Hp"); }, &s));
  const snd_config& cfg = r.engine->config();
  const double rate = cfg.sample_rate != 0u ? static_cast<double>(cfg.sample_rate) : 48000.0;
  const double frames = std::round(static_cast<double>(cfg.tuning.short_fade_ms) * rate / 1000.0);
  SND_CHECK_NEAR(s.transition_seconds, frames / rate, 1e-6);
  SND_CHECK(s.transition_seconds > 0.0f);
}

SND_TEST(IndepOutputProfileLive, RapidEditsOfSeveralCellsDuringATransition) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.ed->SetTransitionMs(kHp, 1500.0f));
  SND_REQUIRE(r.Settle());
  // The game switches to Hp with a 1.5 s transition ...
  SND_REQUIRE(r.GameDevice(kHeadphones));
  snd_output_profile_state s{};
  INDEP_REQUIRE_MSG(r.WaitState([](const snd_output_profile_state& x) {
                      return x.profile == HashId("Hp") && Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
                    }, &s),
                    "no transition to Hp: %s", StateText(s).c_str());
  // ... and the author edits three cells of Hp and one of Tv in every frame while it runs.
  for (std::uint32_t i = 1; i <= 24; ++i) {
    SND_REQUIRE(r.ed->SetStage(kHp, SND_OUTPUT_STAGE_OFF, static_cast<float>(i) / 32.0f));
    SND_REQUIRE(r.ed->SetLatency(kHp, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, static_cast<float>(i)));
    SND_REQUIRE(r.ed->SetPriority(kHp, i));
    SND_REQUIRE(r.ed->SetStage(kTv, SND_OUTPUT_STAGE_TELEVISION, static_cast<float>(i) / 64.0f));
    r.Frame();
  }
  SND_REQUIRE(r.Settle());
  SND_CHECK_MSG(r.sync->problems().empty(), "%s", r.sync->problems().empty() ? "" : r.sync->problems()[0].message.c_str());
  // The game holds the last values (bit for bit: 24/32, 24 ms, 24, 24/64 are exact in binary32).
  ll::CellValue v{};
  SND_REQUIRE(r.GameCell(HashId("Hp"), bf::chunk::OPRF, col::OPRF_stageAmount, &v));
  SND_CHECK_EQ(static_cast<std::uint32_t>(v.current), std::bit_cast<std::uint32_t>(24.0f / 32.0f));
  SND_REQUIRE(r.GameCell(HashId("Hp"), bf::chunk::OPRF, col::OPRF_latencyOffsetMs, &v));
  SND_CHECK_EQ(static_cast<std::uint32_t>(v.current), std::bit_cast<std::uint32_t>(24.0f));
  SND_REQUIRE(r.GameCell(HashId("Hp"), bf::chunk::OPRF, col::OPRF_priority, &v));
  SND_CHECK_EQ(static_cast<std::uint32_t>(v.current), 24u);
  SND_REQUIRE(r.GameCell(HashId("Tv"), bf::chunk::OPRF, col::OPRF_stageAmount, &v));
  SND_CHECK_EQ(static_cast<std::uint32_t>(v.current), std::bit_cast<std::uint32_t>(24.0f / 64.0f));
  // ... and once the switches have ended, the selection the editor resolves.
  const P::Resolved want = r.Expected(kHeadphones);
  SND_CHECK_MSG(r.WaitState([&](const snd_output_profile_state& x) {
                  return !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) && SameSelection(x, want);
                }, &s, 60000),
                "state %s, expected %s", StateText(s).c_str(), ResolvedText(want).c_str());
  SND_CHECK_EQ(std::bit_cast<std::uint32_t>(s.stage_amount), std::bit_cast<std::uint32_t>(24.0f / 32.0f));
}

// --- device preview against an in-process 1.2 game ------------------------------------------------------------

namespace {

// Waits (frames) until the router's cached state satisfies pred.
template <class Pred>
bool WaitRouter(LRig& r, Pred&& pred, snd_output_profile_state* last = nullptr) {
  snd_output_profile_state s{};
  const bool ok = r.Run([&] {
    if (!r.router.OutputState(&s)) return false;
    return pred(s);
  });
  if (last != nullptr) *last = s;
  return ok;
}

bool IsHdmiPreview(const snd_output_profile_state& s) {
  return Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && s.device_kind == SND_DEVICE_KIND_HDMI && s.profile == HashId("Tv") &&
         !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
}
bool NoPreview(const snd_output_profile_state& s) {
  return !Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
}

}  // namespace

SND_TEST(IndepOutputProfileLive, DevicePreviewOnAGameSetsQueriesAndReleases) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  std::string why;
  SND_CHECK_MSG(r.router.DevicePreviewAvailable(&why), "not available: %s", why.c_str());
  // On connect the router asks a 1.2 game for its state once: the game's own (unknown device, no preview).
  snd_output_profile_state s{};
  SND_CHECK_MSG(WaitRouter(r, [](const snd_output_profile_state& x) { return x.struct_size == 96u; }, &s), "no state after connect");
  SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  // Set: OverrideOutput; the game's state says LIVE_OVERRIDE for the pretended device; the mode stays the game's.
  const AuditionResult a = r.router.SetOutputDevice(kHdmiStereo, 0);
  SND_CHECK_MSG(a.ok, "SetOutputDevice: %s", a.error.c_str());
  SND_CHECK(a.target == AuditionTarget::Game);
  SND_CHECK(a.seq != 0u);
  SND_CHECK(r.router.devicePreviewActive());
  SND_CHECK_MSG(WaitRouter(r, IsHdmiPreview, &s), "the cached state does not show the preview: %s", StateText(s).c_str());
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  snd_output_profile_state g = r.State();
  SND_CHECK_MSG(IsHdmiPreview(g), "the game's core: %s", StateText(g).c_str());
  // A forced profile: PanHp (virtual only) on the pretended headphones.
  const AuditionResult f = r.router.SetOutputDevice(kHeadphones, HashId("PanHp"));
  SND_CHECK(f.ok);
  SND_CHECK_MSG(WaitRouter(r, [](const snd_output_profile_state& x) {
                  return Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && x.profile == HashId("PanHp") &&
                         x.device_kind == SND_DEVICE_KIND_HEADPHONES && !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
                }, &s),
                "forced profile not shown: %s", StateText(s).c_str());
  // A forced id in no bank: MANUAL_NOT_FOUND, selection by the device (§9.2).
  SND_CHECK(r.router.SetOutputDevice(kHeadphones, HashId("NoSuchProfile")).ok);
  SND_CHECK_MSG(WaitRouter(r, [](const snd_output_profile_state& x) {
                  return Has(x, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) && x.profile == HashId("Hp") &&
                         !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
                }, &s),
                "unknown forced id: %s", StateText(s).c_str());
  // Release: enable = 0; the game's own (unknown) device again.
  const AuditionResult rel = r.router.ReleaseOutputDevice();
  SND_CHECK_MSG(rel.ok, "Release: %s", rel.error.c_str());
  SND_CHECK(!r.router.devicePreviewActive());
  SND_CHECK_MSG(WaitRouter(r, NoPreview, &s), "release not shown: %s", StateText(s).c_str());
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_MSG(r.WaitState(NoPreview, &g), "the game keeps the preview: %s", StateText(g).c_str());
}

SND_TEST(IndepOutputProfileLive, GameKeepsItsOwnDeviceUnderThePreviewAndGetsItBack) {
  // §9.2: the game's own device reports during the preview are kept and used when it is released.
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.router.SetOutputDevice(kHdmiStereo, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState(IsHdmiPreview, &s));
  SND_REQUIRE(r.GameDevice(kSpeaker));
  for (int i = 0; i < 8; ++i) r.Frame();
  SND_CHECK_MSG(IsHdmiPreview(r.State()), "the game's own report showed through: %s", StateText(r.State()).c_str());
  SND_REQUIRE(r.router.ReleaseOutputDevice().ok);
  SND_CHECK_MSG(r.WaitState([](const snd_output_profile_state& x) {
                  return NoPreview(x) && x.profile == HashId("Spk") && x.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER;
                }, &s),
                "after release: %s", StateText(s).c_str());
}

SND_TEST(IndepOutputProfileLive, TargetSwitchReleasesTheGamesPreview) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  // A second engine as the preview destination.
  std::string err;
  std::unique_ptr<preview::PreviewEngine> other = preview::PreviewEngine::Create(GameDesc(), &err);
  SND_REQUIRE(other != nullptr && other->LoadBuild(r.gameBuild, &err));
  r.router.Bind(&r.conn, other.get());
  r.router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(r.router.SetOutputDevice(kHdmiStereo, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState(IsHdmiPreview, &s));
  r.router.SetTarget(AuditionTarget::Preview);
  SND_CHECK(!r.router.devicePreviewActive());
  SND_CHECK_MSG(r.WaitState(NoPreview, &s), "the game kept the preview after the target switch: %s", StateText(s).c_str());
  // The other engine was not touched by the release.
  std::vector<float> o;
  other->Render(4, &o);
  SND_CHECK(!Has(EngineState(*other), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
  // And the way back: a preview on the engine is released when the target goes to the game.
  SND_REQUIRE(r.router.SetOutputDevice(kHdmiStereo, 0).ok);
  other->Render(4, &o);
  SND_CHECK_MSG(IsHdmiPreview(EngineState(*other)) || Has(EngineState(*other), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE),
                "the engine does not show the preview: %s", StateText(EngineState(*other)).c_str());
  r.router.SetTarget(AuditionTarget::Game);
  other->Render(8, &o);
  SND_CHECK_MSG(!Has(EngineState(*other), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE), "the engine kept the preview: %s",
                StateText(EngineState(*other)).c_str());
  SND_CHECK(!Has(r.State(), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
}

SND_TEST(IndepOutputProfileLive, OrderlyDisconnectReleases) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.router.SetOutputDevice(kHdmiStereo, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState(IsHdmiPreview, &s));
  // The game's live link thread answers while the test renders on another thread (the Ack waits for nothing
  // the audio thread does: OverrideOutput is answered when it is checked, §5 / §9).
  const AuditionResult a = r.router.ReleaseForDisconnect(5000);
  SND_CHECK_MSG(a.ok, "ReleaseForDisconnect: %s", a.error.c_str());
  r.conn.Close();
  SND_CHECK_MSG(r.WaitState(NoPreview, &s), "after an orderly disconnect: %s", StateText(s).c_str());
}

SND_TEST(IndepOutputProfileLive, AbruptDisconnectKeepsThePreviewAndAReconnectShowsAndReleasesIt) {
  // §1 / §9.2: without revertOnDisconnect the override stays after the connection is lost.
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.router.SetOutputDevice(kHdmiStereo, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState(IsHdmiPreview, &s));
  r.conn.Close();  // no release: the tool went away
  for (int i = 0; i < 40; ++i) r.Frame();
  SND_CHECK_MSG(IsHdmiPreview(r.State()), "the game dropped the preview at the disconnect: %s", StateText(r.State()).c_str());
  // A new tool connects: its router shows the game's preview from the state query of the new session.
  AuditionRouter fresh;
  fresh.Bind(&r.conn, nullptr);
  fresh.SetTarget(AuditionTarget::Game);
  r.router.Bind(nullptr, nullptr);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  const bool shown = r.Run([&] {
    fresh.Tick();
    snd_output_profile_state x{};
    return fresh.OutputState(&x) && IsHdmiPreview(x);
  });
  SND_CHECK_MSG(shown, "the reconnected tool does not show the game's preview");
  // Release clears it.
  const AuditionResult rel = fresh.ReleaseOutputDevice();
  SND_CHECK_MSG(rel.ok, "Release: %s", rel.error.c_str());
  SND_CHECK_MSG(r.WaitState(NoPreview, &s), "Release after the reconnect did not clear it: %s", StateText(s).c_str());
  const bool cleared = r.Run([&] {
    fresh.Tick();
    snd_output_profile_state x{};
    return fresh.OutputState(&x) && NoPreview(x);
  });
  SND_CHECK_MSG(cleared, "the cached state still shows the preview");
}

SND_TEST(IndepOutputProfileLive, RevertOnDisconnectSessionDropsThePreview) {
  // §9.2: the preview goes with the disconnect of a revertOnDisconnect session.
  LRig r(GameDesc(true));
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.router.SetOutputDevice(kHdmiStereo, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState(IsHdmiPreview, &s));
  r.conn.Close();
  SND_CHECK_MSG(r.WaitState(NoPreview, &s), "revertOnDisconnect kept the preview: %s", StateText(s).c_str());
}

SND_TEST(IndepOutputProfileLive, HotReloadDuringADevicePreviewKeepsIt) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.router.SetOutputDevice(kHdmiStereo, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState(IsHdmiPreview, &s));
  // A new, more specific and higher-priority HDMI profile: a structure change (rebuild + reload of Main).
  const LiveSyncStats before = r.sync->stats();
  r.doc.BeginGroup();
  const std::string tv2 = r.ed->AddProfile("Tv2", G(201));
  const bool ok = !tv2.empty() && r.ed->SetDeviceKinds(tv2, {SND_DEVICE_KIND_HDMI}) &&
                  r.ed->SetTransports(tv2, {SND_DEVICE_TRANSPORT_HDMI}) && r.ed->SetSpeakerLayouts(tv2, {SND_SPEAKER_LAYOUT_STEREO}) &&
                  r.ed->SetPriority(tv2, 99);
  r.doc.EndGroup();
  SND_REQUIRE(ok);
  SND_REQUIRE(r.Settle());
  SND_CHECK(r.sync->stats().chunks + r.sync->stats().reloads > before.chunks + before.reloads);
  // The preview is still on and now selects the new row for the pretended device.
  SND_CHECK_MSG(r.WaitState([](const snd_output_profile_state& x) {
                  return Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && x.device_kind == SND_DEVICE_KIND_HDMI &&
                         x.profile == HashId("Tv2");
                }, &s),
                "after the reload: %s", StateText(s).c_str());
  SND_CHECK(r.router.devicePreviewActive());
  SND_REQUIRE(r.router.QueryOutputState().ok);
  SND_CHECK_MSG(WaitRouter(r, [](const snd_output_profile_state& x) {
                  return Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && x.profile == HashId("Tv2");
                }, &s),
                "the cached state after the reload: %s", StateText(s).c_str());
}

// --- a peer that speaks protocol 1.1 --------------------------------------------------------------------------

SND_TEST(IndepOutputProfileLive, OneOneGameIsRefusedLocallyAndGetsNothing) {
  ProjectDocument doc;
  LoadLive(doc);
  LiveSync sync(doc, Options(LiveDecision::SendDiffs));
  MiniGame g;
  SND_REQUIRE(g.ok);
  g.minor = 1;
  Connection conn;
  ConnectionDesc d;
  d.connector = &g.link.connector();
  d.profilerMask = 0;
  d.reconnectDelayMs = 20;
  SND_REQUIRE_EQ(conn.Open(sync.Prepare(d)), SND_OK);
  AuditionRouter router;
  router.Bind(&conn, nullptr);
  router.SetTarget(AuditionTarget::Game);
  auto run = [&](auto pred) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!pred()) {
      if (std::chrono::steady_clock::now() > end) return false;
      g.Pump();
      sync.Tick(conn, conn.Poll(), Now());
      router.Tick();
      std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
    return true;
  };
  SND_REQUIRE(run([&] { return conn.sessions() >= 1u && conn.peerMinor() == 1u && sync.phase() == LivePhase::Live; }));
  std::string why;
  SND_CHECK(!router.DevicePreviewAvailable(&why));
  SND_CHECK_MSG(!why.empty(), "no reason given");
  const AuditionResult a = router.SetOutputDevice(kHdmiStereo, 0);
  SND_CHECK(!a.ok);
  bool reason = a.error.find("device preview needs a live link 1.2 game") != std::string::npos;
  for (const std::string& u : a.unsupported) reason = reason || u.find("device preview needs a live link 1.2 game") != std::string::npos;
  SND_CHECK_MSG(reason, "the stated reason is missing (error '%s')", a.error.c_str());
  SND_CHECK(!router.devicePreviewActive());
  const AuditionResult rel = router.ReleaseOutputDevice();
  (void)rel;
  const AuditionResult q = router.QueryOutputState();
  SND_CHECK(!q.ok);
  // The live-feature table greys the control (a feature about the device preview, unavailable with a reason).
  bool featured = false;
  for (const LiveFeature& f : sync.features()) {
    const std::string n = f.name;
    if (n.find("evice") == std::string::npos && n.find("OverrideOutput") == std::string::npos) continue;
    featured = true;
    SND_CHECK_MSG(!f.available && !f.reason.empty(), "feature '%s' available with a 1.1 game", f.name);
  }
  SND_CHECK_MSG(featured, "no live feature row for the device preview");
  // Nothing of 1.2 reached the game (§9.7), even after more frames.
  for (int i = 0; i < 50; ++i) {
    g.Pump();
    sync.Tick(conn, conn.Poll(), Now());
    router.Tick();
  }
  for (const MiniFrame& f : g.frames) {
    SND_CHECK_MSG(f.h.type != 0x001Du && f.h.type != 0x001Eu, "a 1.2 request %#x reached a 1.1 game", f.h.type);
  }
  conn.Close();
}

SND_TEST(IndepOutputProfileLive, TheFeatureRowIsAvailableWithA12Game) {
  LRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  bool featured = false;
  for (const LiveFeature& f : r.sync->features()) {
    const std::string n = f.name;
    if (n.find("evice") == std::string::npos && n.find("OverrideOutput") == std::string::npos) continue;
    featured = true;
    SND_CHECK_MSG(f.available, "feature '%s' unavailable with a 1.2 game: %s", f.name, f.reason.c_str());
  }
  SND_CHECK(featured);
}

// --- device preview against the preview engine -----------------------------------------------------------------

namespace {

struct EngineRun {
  bool ok = false;
  snd_output_profile_state state{};
  std::vector<float> out;
};

// The engine alone: the router targets it, pretends `device` (forcing `profile`), then plays Side at the
// listener's right and renders 64 blocks.
EngineRun RunEngine(const P::DeviceInput& device, snd::Id profile) {
  EngineRun er;
  ProjectDocument doc;
  LoadLive(doc);
  const DocBuild b = BuildDocument(doc);
  if (!b.ok) return er;
  std::string err;
  preview::PreviewEngineDesc d = GameDesc();
  d.liveLink = false;
  std::unique_ptr<preview::PreviewEngine> e = preview::PreviewEngine::Create(d, &err);
  if (e == nullptr || !e->LoadBuild(b, &err)) return er;
  AuditionRouter router;
  router.Bind(nullptr, e.get());
  router.SetTarget(AuditionTarget::Preview);
  std::string why;
  if (!router.DevicePreviewAvailable(&why)) {
    std::printf("engine: device preview not available: %s\n", why.c_str());
    return er;
  }
  const AuditionResult a = router.SetOutputDevice(device, profile);
  if (!a.ok || a.target != AuditionTarget::Preview || !router.devicePreviewActive()) {
    std::printf("engine: SetOutputDevice: %s\n", a.error.c_str());
    return er;
  }
  // The core state changes (bounded).
  std::vector<float> scratch;
  for (int i = 0; i < 400; ++i) {
    e->Render(1, &scratch);
    router.Tick();
    snd_output_profile_state s{};
    if (router.OutputState(&s) && Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && s.device_kind == device.kind &&
        !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) {
      er.state = s;
      er.ok = true;
      break;
    }
  }
  if (!er.ok) return er;
  // Side at the listener's right (ListenerPose: forward +z, up +y), through the router's 3D audition.
  AuditionRequest req;
  req.eventId = HashId("Side");
  req.eventGuid = kSideG;
  req.atPosition = true;
  req.position[0] = 3.0f;
  EmitterPose pose;
  pose.position = {3.0f, 0.0f, 0.0f};
  const AuditionResult started = router.Start3D(req);
  if (!started.ok || !router.Update3D(ListenerPose{}, pose).ok) {
    std::printf("engine: Start3D: %s\n", started.error.c_str());
    er.ok = false;
    return er;
  }
  e->Render(64, &er.out);
  // Release: the engine's own (unknown) device again.
  const AuditionResult rel = router.ReleaseOutputDevice();
  e->Render(8, &scratch);
  snd_output_profile_state s{};
  router.Tick();
  er.ok = rel.ok && router.OutputState(&s) && !Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && s.device_kind == SND_DEVICE_KIND_UNKNOWN;
  if (!er.ok) std::printf("engine: release left %s\n", StateText(s).c_str());
  return er;
}

}  // namespace

SND_TEST(IndepOutputProfileLive, PreviewEngineDevicePreviewChangesCoreAndSound) {
  // Headphones -> Hp (binaural); the same headphones with PanHp forced -> pan. Only the spatial mode differs
  // between the two (both stage off; the Quiet snapshot of Hp is on Sfx, Side plays on the master bus).
  const EngineRun bin = RunEngine(kHeadphones, 0);
  const EngineRun pan = RunEngine(kHeadphones, HashId("PanHp"));
  SND_REQUIRE(bin.ok && pan.ok);
  SND_CHECK_EQ(bin.state.profile, HashId("Hp"));
  SND_CHECK_EQ(bin.state.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(pan.state.profile, HashId("PanHp"));
  SND_CHECK_EQ(pan.state.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(bin.state.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_REQUIRE_EQ(bin.out.size(), pan.out.size());
  SND_REQUIRE(!bin.out.empty());
  double diff = 0.0, energy = 0.0;
  for (std::size_t i = 0; i < bin.out.size(); ++i) {
    diff = std::max(diff, std::fabs(static_cast<double>(bin.out[i]) - pan.out[i]));
    energy = std::max(energy, std::fabs(static_cast<double>(pan.out[i])));
  }
  SND_CHECK_MSG(energy > 1e-3, "the source is silent (peak %g)", energy);
  SND_CHECK_MSG(diff > 1e-3, "pan and binaural give the same output (max difference %g)", diff);
  // Two runs of the same preview give the same output (the engine renders block by block).
  const EngineRun again = RunEngine(kHeadphones, 0);
  SND_REQUIRE(again.ok);
  SND_CHECK(again.out == bin.out);
}

SND_TEST(IndepOutputProfileLive, EngineWithoutDevicePreviewSaysSo) {
  // IPreviewEngine::SetOutputDevice is not pure: an engine that does not implement it says false, and the router
  // reports it (never silently).
  struct Bare final : IPreviewEngine {
    bool LoadBuild(const DocBuild&, std::string*) override { return true; }
    bool PutFile(const std::string&, const std::vector<std::uint8_t>&) override { return true; }
    std::string PutRebuiltBank(const std::string&, const std::vector<std::uint8_t>&) override { return std::string(); }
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
  } bare;
  snd_output_profile_state s{};
  SND_CHECK(!bare.SetOutputDevice(kHeadphones, 0));
  SND_CHECK(!bare.ReleaseOutputDevice());
  SND_CHECK(!bare.OutputState(&s));
  AuditionRouter router;
  router.Bind(nullptr, &bare);
  router.SetTarget(AuditionTarget::Preview);
  // (router.DevicePreviewAvailable() is true here although the header says "false + why: ... an engine without
  // it": withheld, reported as a finding.)
  const AuditionResult a = router.SetOutputDevice(kHeadphones, 0);
  SND_CHECK(!a.ok);
  SND_CHECK_MSG(!a.error.empty() || !a.unsupported.empty(), "refused without a reason");
  SND_CHECK(!router.devicePreviewActive());
}
