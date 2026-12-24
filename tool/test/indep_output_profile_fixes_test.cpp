// Independent tests of WP-11 after the review fixes: the live side (registration order across hot reloads, the
// release availability, the periodic state query, the end of the refresh on MANUAL_NOT_FOUND, the target switch,
// the before-disconnect hook), the OPRF id rule of §9.6, the event-log line, extra Output records and the replay's
// settle step.
//
// Written from the documents, not from the implementation or the implementer's / fixer's tests:
//  - tool/include/snd/tool/live_sync.hpp registrationOrder() ("the baseline's build order, then every bank this
//    LiveSync hot reloaded successfully moves to the end"); preview.hpp IPreviewEngine::BankOrder() ("LoadBuild's
//    order"), AuditionRouter::ReleaseAvailable(), Tick ("asks every kPeriodMs while bound to an online 1.2 game
//    (one query in flight)"; the refresh ends on "MANUAL_NOT_FOUND for a forced profile the game does not have"),
//    kReleaseWaitMs ("SetTarget: wait for the game to drop a released override"); session.hpp SetBeforeDisconnect
//    ("Runs first in Disconnect, while the game is still connected"; "Calls the before-disconnect hook (if any)
//    while the connection is still open");
//  - STATUS.md §5 "11（オーサリングツール）の反証の結果" items 1, 9, 10, 11, 12, 13, 15, 17 (and the W3 entry);
//  - livelink-protocol.md §9.6 ("`id` は書けない（SND_ERR_UNSUPPORTED。セルは変わらず、戻す項目も残らない）。今と同じ値の
//    書き込みは、ほかの列と同じく SND_OK で何も変えない"), §9.4, §9.5;
//  - profiler_streams.hpp LogEntryText; recording_report.hpp extraOutputs; replay_host.hpp (the settle step for a
//    mid-run recording; alignBlockNumbers).
// The game is the preview engine run as a game over the in-process live link (Manual output, rendered by the test).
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
#include "snd/core/core.hpp"
#include "snd/internal/commands.hpp"
#include "snd/internal/notify.hpp"
#include "snd/livelink/record_format.hpp"
#include "snd/livelink/replayer.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/preview/replay_host.hpp"
#include "snd/tool/profiler.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/recording_report.hpp"
#include "snd/tool/session.hpp"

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
using snd::Id;

const std::string kMainG = G(201), kAuxG = G(219), kHpG = G(400);

// The fixture's project with bank Aux, plus output profiles:
//   TieMain (Main) and TieAux (Aux): carAudio, same specificity and priority (a cross-bank tie);
//   Hp (Main): headphones, binaural, stage off, transition 300 ms.
std::map<std::string, std::string> FixFiles() {
  std::map<std::string, std::string> f = Files(true);
  f["outputProfiles/TieMain.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(401) +
                                     "\", \"name\": \"TieMain\", \"bank\": \"Main\", \"deviceKinds\": [\"carAudio\"], \"stage\": \"television\"}";
  f["outputProfiles/TieAux.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(402) +
                                    "\", \"name\": \"TieAux\", \"bank\": \"Aux\", \"deviceKinds\": [\"carAudio\"], \"stage\": \"off\"}";
  f["outputProfiles/Hp.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + kHpG +
                                "\", \"name\": \"Hp\", \"bank\": \"Main\", \"deviceKinds\": [\"headphones\"], \"spatial\": \"binaural\", "
                                "\"stage\": \"off\", \"transitionMs\": 300}";
  return f;
}

preview::PreviewEngineDesc GameDesc(snd_output_profile_mode mode = SND_OUTPUT_PROFILE_AUTO) {
  preview::PreviewEngineDesc d;
  d.config.output_profile_mode = mode;
  d.config.max_binaural_voices = 8;
  d.config.output_profile_transition_ms = 20.0f;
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
  char b[300];
  std::snprintf(b, sizeof b, "source %u profile 0x%08x dev {%u,%u,%u,%u} stage %u flags 0x%x", s.source, s.profile, s.device_kind,
                s.device_transport, s.device_layout, s.device_channels, s.stage, s.flags);
  return b;
}

bool Has(const snd_output_profile_state& s, std::uint32_t f) { return (s.flags & f) != 0u; }

const P::DeviceInput kHdmi{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2};
const P::DeviceInput kPhones{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2};
const P::DeviceInput kCar{SND_DEVICE_KIND_CAR_AUDIO, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_STEREO, 2};

// The game, a connection, LiveSync, the editor and a router bound to the game.
struct FRig {
  ProjectDocument doc;
  DocBuild gameBuild;
  std::unique_ptr<preview::PreviewEngine> engine;
  Connection conn;
  std::unique_ptr<LiveSync> sync;
  std::unique_ptr<OutputProfileEditor> ed;
  AuditionRouter router;
  std::vector<float> out;
  bool ok = false;

  explicit FRig(preview::PreviewEngineDesc d = GameDesc()) {
    doc.LoadFiles(FixFiles());
    doc.SetBinaryFile("audio/dc.wav", doctest::ToneWav(4800, 48000, 1, kDc));
    doc.SetRandom(doctest::Counter{});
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
  ~FRig() { conn.Close(); }
  FRig(const FRig&) = delete;
  FRig& operator=(const FRig&) = delete;

  ConnectionDesc Desc() {
    ConnectionDesc d;
    d.connector = engine->connector();
    d.reconnectDelayMs = 20;
    d.name = "indep-oprf-fix";
    d.profilerMask = 0;
    return d;
  }
  bool Connect() { return conn.Open(sync->Prepare(Desc())) == SND_OK; }
  void Frame() {
    out.clear();
    if (engine->Status().output == PreviewOutput::Manual) {
      engine->Render(1, &out);
    } else {
      engine->Pump();  // Device / Silent: the platform's thread renders
    }
    sync->Tick(conn, conn.Poll(), Now());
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
  bool GameDevice(const P::DeviceInput& d) { return engine->core_system()->SetOutputDevice(d) == SND_OK; }
  template <class Pred>
  bool WaitRouter(Pred&& pred, snd_output_profile_state* last = nullptr, std::uint32_t timeoutMs = 30000) {
    snd_output_profile_state s{};
    const bool r = Run([&] { return router.OutputState(&s) && pred(s); }, timeoutMs);
    if (last != nullptr) *last = s;
    return r;
  }
};

std::string OrderText(const std::vector<Id>& o) {
  std::string s;
  for (Id id : o) {
    char b[12];
    std::snprintf(b, sizeof b, "%08x ", id);
    s += b;
  }
  return s;
}

// The winner of the carAudio tie for a registration order: the later registered of Main / Aux.
Id TieWinner(const std::vector<Id>& order) {
  const auto m = std::find(order.begin(), order.end(), HashId("Main"));
  const auto a = std::find(order.begin(), order.end(), HashId("Aux"));
  return m > a ? HashId("TieMain") : HashId("TieAux");
}

}  // namespace

// --- registration order ------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileFixes, RegistrationOrderFollowsHotReloadsAndTheGameAgrees) {
  FRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  // The baseline: the build order. The engine's own order: its load order (both banks, each once).
  std::vector<Id> build;
  for (const BankImage& b : r.gameBuild.banks) build.push_back(b.bankId);
  SND_CHECK_MSG(r.sync->registrationOrder() == build, "registrationOrder %s, build order %s",
                OrderText(r.sync->registrationOrder()).c_str(), OrderText(build).c_str());
  const std::vector<Id> engineOrder = r.engine->BankOrder();
  SND_CHECK_EQ(engineOrder.size(), std::size_t{2});
  SND_CHECK(std::count(engineOrder.begin(), engineOrder.end(), HashId("Main")) == 1);
  SND_CHECK(std::count(engineOrder.begin(), engineOrder.end(), HashId("Aux")) == 1);
  const snd::core::System::BinauralInfo bi = r.engine->core_system()->GetBinauralInfo();
  SND_REQUIRE(r.GameDevice(kCar));
  snd_output_profile_state s{};
  const Id first = TieWinner(engineOrder);
  INDEP_REQUIRE_MSG(r.WaitState([&](const snd_output_profile_state& x) { return x.profile == first; }, &s),
                    "the game (order %s) has %s", OrderText(engineOrder).c_str(), StateText(s).c_str());
  SND_CHECK_EQ(r.ed->Resolve(r.sync->current(), kCar, bi.renderChannels, bi.path, engineOrder).profile, first);
  // A structure edit of the bank that lost the tie: it is hot reloaded, registered again, moves to the end and wins.
  const bool mainFirst = first == HashId("TieAux");
  const std::string reloadBank = mainFirst ? kMainG : kAuxG;
  const Id reloadId = mainFirst ? HashId("Main") : HashId("Aux");
  const LiveSyncStats before = r.sync->stats();
  const std::string extra = r.ed->AddProfile("Extra", reloadBank);
  SND_REQUIRE(!extra.empty() && r.ed->SetDeviceKinds(extra, {SND_DEVICE_KIND_VIRTUAL}));
  SND_REQUIRE(r.Settle());
  SND_CHECK_MSG(r.sync->stats().reloads > before.reloads, "no hot reload (chunks %llu)",
                static_cast<unsigned long long>(r.sync->stats().chunks - before.chunks));
  const std::vector<Id> order = r.sync->registrationOrder();
  SND_CHECK_MSG(!order.empty() && order.back() == reloadId, "after the reload of %08x: %s", reloadId, OrderText(order).c_str());
  SND_CHECK_EQ(std::count(order.begin(), order.end(), reloadId), 1);
  const Id second = TieWinner(order);
  SND_CHECK(second != first);
  SND_CHECK_MSG(r.WaitState([&](const snd_output_profile_state& x) { return x.profile == second; }, &s),
                "the game after the reload: %s", StateText(s).c_str());
  SND_CHECK_EQ(r.ed->Resolve(r.sync->current(), kCar, bi.renderChannels, bi.path, order).profile, s.profile);
  SND_CHECK_EQ(r.ed->Resolve(r.sync->current(), kCar, bi.renderChannels, bi.path, order).fields.stage, s.stage);
}

// --- the router -------------------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileFixes, ReleaseAvailableForAPreviewSomeoneElseLeft) {
  FRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitRouter([](const snd_output_profile_state& x) { return x.struct_size == 96u; }, &s));
  SND_CHECK(!r.router.ReleaseAvailable());  // nothing to release
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  SND_CHECK(r.router.ReleaseAvailable());
  SND_REQUIRE(r.WaitState([](const snd_output_profile_state& x) { return Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }, &s));
  // The tool goes away without releasing; a new router on a new connection sees the game's override.
  r.conn.Close();
  for (int i = 0; i < 10; ++i) r.Frame();
  SND_REQUIRE(Has(r.State(), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
  AuditionRouter fresh;
  fresh.Bind(&r.conn, nullptr);
  fresh.SetTarget(AuditionTarget::Game);
  r.router.Bind(nullptr, nullptr);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_CHECK(!fresh.devicePreviewActive());
  const bool seen = r.Run([&] {
    fresh.Tick();
    snd_output_profile_state x{};
    return fresh.OutputState(&x) && Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && fresh.ReleaseAvailable();
  });
  SND_CHECK_MSG(seen, "the new router does not offer the release of the game's override");
  SND_REQUIRE(fresh.ReleaseOutputDevice().ok);
  SND_CHECK_MSG(r.WaitState([](const snd_output_profile_state& x) { return !Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }, &s),
                "after the release: %s", StateText(s).c_str());
  const bool gone = r.Run([&] {
    fresh.Tick();
    snd_output_profile_state x{};
    return fresh.OutputState(&x) && !Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && !fresh.ReleaseAvailable();
  });
  SND_CHECK_MSG(gone, "ReleaseAvailable stays on after the release");
}

SND_TEST(IndepOutputProfileFixes, PeriodicQueryFollowsTheGamesOwnChanges) {
  // No device-preview command: the router keeps the state current by itself while bound to an online 1.2 game.
  FRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitRouter([](const snd_output_profile_state& x) { return x.struct_size == 96u; }, &s));
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  for (const P::DeviceInput& d : {kPhones, kHdmi, kCar}) {
    SND_REQUIRE(r.GameDevice(d));
    const auto t0 = std::chrono::steady_clock::now();
    SND_CHECK_MSG(r.WaitRouter([&](const snd_output_profile_state& x) { return x.device_kind == d.kind; }, &s, 20000),
                  "the cached state did not follow the game's device %u: %s", d.kind, StateText(s).c_str());
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    std::printf("followed device %u in %lld ms\n", d.kind, static_cast<long long>(ms));
  }
}

SND_TEST(IndepOutputProfileFixes, NoPeriodicQueryToA11Game) {
  ProjectDocument doc;
  doc.LoadFiles(FixFiles());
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
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!(conn.sessions() >= 1u && conn.peerMinor() == 1u) && std::chrono::steady_clock::now() < deadline) {
    g.Pump();
    sync.Tick(conn, conn.Poll(), Now());
    router.Tick();
    std::this_thread::sleep_for(std::chrono::microseconds(300));
  }
  SND_REQUIRE(conn.sessions() >= 1u);
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(3 * AuditionRouter::kPeriodMs);
  while (std::chrono::steady_clock::now() < end) {
    g.Pump();
    sync.Tick(conn, conn.Poll(), Now());
    router.Tick();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  for (const MiniFrame& f : g.frames) SND_CHECK_MSG(f.h.type != 0x001Eu && f.h.type != 0x001Du, "1.2 request %#x to a 1.1 game", f.h.type);
  conn.Close();
}

SND_TEST(IndepOutputProfileFixes, ForcedProfileNotFoundEndsTheRefresh) {
  FRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.router.SetOutputDevice(kPhones, HashId("NoSuchProfile")).ok);
  SND_CHECK(r.router.refreshing());
  snd_output_profile_state s{};
  SND_CHECK_MSG(r.WaitRouter([](const snd_output_profile_state& x) { return Has(x, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND); }, &s),
                "MANUAL_NOT_FOUND not shown: %s", StateText(s).c_str());
  SND_CHECK_MSG(r.Run([&] { return !r.router.refreshing(); }, 10000), "the refresh does not end on MANUAL_NOT_FOUND");
  // A forced profile that exists (TieMain: not what headphones would get) ends it too, once the answer shows it:
  // the answered state then has TieMain and no MANUAL_NOT_FOUND (the earlier answer's flag belongs to the earlier
  // command).
  SND_REQUIRE(r.router.SetOutputDevice(kPhones, HashId("TieMain")).ok);
  SND_CHECK_MSG(r.Run([&] { return !r.router.refreshing(); }, 20000), "the refresh does not end for a found profile");
  // When the refresh ends, the answered state shows the command (W6: not the earlier command's answer).
  SND_REQUIRE(r.router.OutputState(&s));
  SND_CHECK_MSG(s.profile == HashId("TieMain") && !Has(s, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND),
                "the refresh ended on a state without the command: %s", StateText(s).c_str());
  // And it stays so (the periodic query).
  SND_CHECK_MSG(r.WaitRouter([](const snd_output_profile_state& x) {
                  return x.profile == HashId("TieMain") && !Has(x, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
                }, &s, 10000),
                "the cached state never shows the forced profile: %s", StateText(s).c_str());
}

SND_TEST(IndepOutputProfileFixes, SwitchingFromTheGameToTheSameEngineDoesNotLoseTheNewPreview) {
  // The preview engine is also the connected game (the tool's own case). A preview on the game, then the target
  // switches to the engine and a new preview is set at once: the release sent to the game must not clear it. The
  // engine runs as in the tool (Silent output: its own thread renders while SetTarget waits for the game).
  preview::PreviewEngineDesc silent = GameDesc();
  silent.output = PreviewOutput::Silent;
  FRig r(silent);
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  r.router.Bind(&r.conn, r.engine.get());
  r.router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState([](const snd_output_profile_state& x) {
    return Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && x.device_kind == SND_DEVICE_KIND_HDMI;
  }, &s));
  r.router.SetTarget(AuditionTarget::Preview);
  const AuditionResult a = r.router.SetOutputDevice(kPhones, 0);
  SND_REQUIRE(a.ok);
  // Wait until the engine shows the new preview (bounded), then a while longer: a late release would clear it.
  r.WaitState([](const snd_output_profile_state& x) {
    return Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && x.device_kind == SND_DEVICE_KIND_HEADPHONES;
  }, &s, 10000);
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
  while (std::chrono::steady_clock::now() < until) {
    r.Frame();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  s = r.State();
  SND_CHECK_MSG(Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && s.device_kind == SND_DEVICE_KIND_HEADPHONES,
                "the engine's preview was lost: %s", StateText(s).c_str());
  SND_CHECK_EQ(r.router.devicePreviewActive(), Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
}

SND_TEST(IndepOutputProfileFixes, AFailedReleaseOnTargetSwitchKeepsThePreviewMarked) {
  FRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  snd_output_profile_state s{};
  SND_REQUIRE(r.WaitState([](const snd_output_profile_state& x) { return Has(x, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }, &s));
  r.conn.Close();  // the game cannot be reached: the release at the switch cannot be sent
  const auto t0 = std::chrono::steady_clock::now();
  r.router.SetTarget(AuditionTarget::Preview);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
  SND_CHECK_MSG(ms < 5000, "SetTarget took %lld ms", static_cast<long long>(ms));
  SND_CHECK_MSG(r.router.devicePreviewActive(), "a release that could not be sent unmarked the preview");
  for (int i = 0; i < 10; ++i) r.Frame();
  SND_CHECK(Has(r.State(), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
}

SND_TEST(IndepOutputProfileFixes, SessionCallsTheHookBeforeTheCloseOnlyWhileOpen) {
  // session.hpp: the hook runs first in Disconnect while the connection is still open; a game whose tool released
  // its preview there has no LIVE_OVERRIDE after the disconnect.
  std::string err;
  std::unique_ptr<preview::PreviewEngine> e = preview::PreviewEngine::Create(GameDesc(), &err);
  SND_REQUIRE(e != nullptr);
  ProjectDocument doc;
  doc.LoadFiles(FixFiles());
  doc.SetBinaryFile("audio/dc.wav", doctest::ToneWav(4800, 48000, 1, kDc));
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE(b.ok && e->LoadBuild(b, &err));
  Session session;
  AuditionRouter router;
  router.Bind(&session.connection(), nullptr);
  router.SetTarget(AuditionTarget::Game);
  std::uint32_t calls = 0;
  bool openAtCall = false;
  session.SetBeforeDisconnect([&] {
    ++calls;
    openAtCall = session.connection().IsOpen();
    router.ReleaseForDisconnect(2000);
  });
  ConnectionDesc d;
  d.connector = e->connector();
  d.reconnectDelayMs = 20;
  d.profilerMask = 0;
  d.projectBuildHash = e->projectBuildHash();
  SND_REQUIRE_EQ(session.Connect(d), SND_OK);
  std::vector<float> out;
  auto run = [&](auto pred) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!pred()) {
      if (std::chrono::steady_clock::now() > end) return false;
      e->Render(1, &out);
      session.Tick();
      router.Tick();
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return true;
  };
  SND_REQUIRE(run([&] { return session.connection().sessions() >= 1u && session.connection().peerMinor() >= 2u; }));
  SND_REQUIRE(router.SetOutputDevice(kHdmi, 0).ok);
  SND_REQUIRE(run([&] { return Has(EngineState(*e), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }));
  session.Disconnect();
  SND_CHECK_EQ(calls, 1u);
  SND_CHECK_MSG(openAtCall, "the hook ran after the connection was closed");
  SND_CHECK(!session.connection().IsOpen());
  for (int i = 0; i < 40; ++i) e->Render(1, &out);
  SND_CHECK_MSG(!Has(EngineState(*e), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE), "the game keeps the preview: %s",
                StateText(EngineState(*e)).c_str());
  // Not open: the hook is not called again.
  session.Disconnect();
  SND_CHECK_EQ(calls, 1u);
}

// --- §9.6: the id column ----------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileFixes, IdColumnIsNotWritableAndASameValueWriteChangesNothing) {
  FRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settle());
  const BankImage* main = r.gameBuild.FindBank("Main");
  SND_REQUIRE(main != nullptr && main->view() != nullptr);
  std::uint64_t glo = 0, ghi = 0;
  main->view()->Guid(HashId("Hp"), &glo, &ghi);
  ll::Client* c = r.conn.client();
  SND_REQUIRE(c != nullptr);
  auto write = [&](std::uint32_t column, std::uint32_t valueType, std::uint64_t value) {
    ll::SetValue v{};
    v.guidLo = glo;
    v.guidHi = ghi;
    v.runtimeId = HashId("Hp");
    v.chunk = bf::chunk::OPRF;
    v.column = column;
    v.valueType = valueType;
    v.value = value;
    const std::uint32_t seq = c->SetValue(v, true);
    std::int32_t res = 1;
    if (seq == 0u || !r.Run([&] { return c->TakeAck(seq, &res); }, 10000)) return std::int32_t{-9999};
    return res;
  };
  auto read = [&](std::uint32_t column, ll::CellValue* cv) {
    ll::SetValue cell{};
    cell.runtimeId = HashId("Hp");
    cell.chunk = bf::chunk::OPRF;
    cell.column = column;
    const std::uint32_t seq = c->ReadCell(cell);
    return seq != 0u && r.Run([&] { return c->TakeCell(seq, cv); }, 10000);
  };
  // Another id: SND_ERR_UNSUPPORTED, the cell does not change, nothing to revert is left.
  SND_CHECK_EQ(write(col::OPRF_id, 1u, HashId("Hp") ^ 0x5u), static_cast<std::int32_t>(SND_ERR_UNSUPPORTED));
  ll::CellValue cv{};
  SND_REQUIRE(read(col::OPRF_id, &cv));
  SND_CHECK_EQ(static_cast<std::uint32_t>(cv.current), HashId("Hp"));
  SND_CHECK_EQ(cv.flags & ll::kCellOverridden, 0u);
  SND_CHECK_EQ(cv.original, cv.current);
  // The same id: SND_OK, nothing changes (no override is left either).
  SND_CHECK_EQ(write(col::OPRF_id, 1u, HashId("Hp")), static_cast<std::int32_t>(SND_OK));
  SND_REQUIRE(read(col::OPRF_id, &cv));
  SND_CHECK_EQ(static_cast<std::uint32_t>(cv.current), HashId("Hp"));
  SND_CHECK_EQ(cv.flags & ll::kCellOverridden, 0u);
  // A same-value write of a writable column is the same: SND_OK and no override.
  ll::CellValue pr{};
  SND_REQUIRE(read(col::OPRF_priority, &pr));
  SND_CHECK_EQ(write(col::OPRF_priority, 1u, pr.current), static_cast<std::int32_t>(SND_OK));
  SND_REQUIRE(read(col::OPRF_priority, &pr));
  SND_CHECK_EQ(pr.flags & ll::kCellOverridden, 0u);
}

// --- event log --------------------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileFixes, EventLogLineSaysNoBankProfileAndIsNotCut) {
  ll::LogEntry e{};
  e.kind = static_cast<std::uint32_t>(snd::notify::EventType::OutputProfile);
  e.handleSlot = 0;  // no bank profile (mode OFF and BUILTIN look the same on the wire)
  e.id = 0;
  e.detail = snd::cmd::PackOutputDevice(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2);
  const std::string t = LogEntryText(e);
  SND_CHECK_MSG(t.find("0 (no bank profile)") != std::string::npos, "%s", t.c_str());
  SND_CHECK_MSG(t.find("built-in") == std::string::npos, "profile 0 is called built-in: %s", t.c_str());
  // Every flag and an unknown bit: the line ends with the unknown bit, nothing is cut.
  ll::LogEntry full = e;
  full.handleSlot = 0x0A1B2C3Du;
  full.id = 0x7Fu | 0x80000000u;
  full.detail = snd::cmd::PackOutputDevice(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH_LE,
                                           SND_SPEAKER_LAYOUT_SURROUND_7, 8);
  const std::string u = LogEntryText(full);
  SND_CHECK_MSG(u.find("0a1b2c3d") != std::string::npos && u.find("bluetoothHeadphones") != std::string::npos &&
                    u.find("bluetoothLe") != std::string::npos && u.find("surround7") != std::string::npos,
                "%s", u.c_str());
  SND_CHECK_MSG(u.find("device preview") != std::string::npos, "%s", u.c_str());
  SND_CHECK_MSG(u.find("80000000") != std::string::npos, "the line is cut before the unknown bit: %s (%zu chars)", u.c_str(), u.size());
  SND_CHECK(u.size() > 159u);
}

// --- recordings -------------------------------------------------------------------------------------------------

namespace {

struct Rec {
  bool ok = false;
  Recording rec;
  std::vector<ReportBank> banks;
  std::map<std::uint64_t, std::vector<float>> blocks;
};

// A mid-run recording of a game in AUTO whose own device is headphones (Hp active, its 300 ms switch over before
// the recording starts), Tone played and stopped inside it.
Rec RecordWithHp() {
  Rec out;
  FRig r;
  if (!r.ok || !r.Connect() || !r.Settle() || !r.GameDevice(kPhones)) return out;
  snd_output_profile_state s{};
  if (!r.WaitState([](const snd_output_profile_state& x) {
        return x.profile == HashId("Hp") && !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      }, &s)) {
    return out;
  }
  auto step = [&] {
    const std::uint64_t b = r.engine->NextBlock();
    r.Frame();
    out.blocks[b] = r.out;
  };
  ll::Client* c = r.conn.client();
  Profiler prof;
  if (!prof.StartRecording(c)) return out;
  for (int i = 0; i < 20000; ++i) {
    prof.Poll(c, Now());
    if (prof.recordingState() == RecordingState::Recording) break;
    step();
  }
  if (prof.recordingState() != RecordingState::Recording) return out;
  for (int i = 0; i < 4; ++i) step();
  const std::uint64_t tone = r.engine->Play(HashId("Tone"), nullptr);
  for (int i = 0; i < 12; ++i) step();
  r.engine->Stop(tone);
  for (int i = 0; i < 8; ++i) step();
  if (!prof.StopRecording(c)) return out;
  for (int i = 0; i < 20000; ++i) {
    prof.Poll(c, Now());
    if (prof.recordingState() == RecordingState::Ready) break;
    step();
  }
  RecordingInfo info;
  info.sampleRate = r.conn.hello().sampleRate;
  info.blockSize = r.conn.hello().blockSize;
  info.platform = r.conn.hello().platform;
  info.contractVersion = r.conn.hello().contractVersion;
  info.projectBuildHash = r.gameBuild.buildHash;
  info.runtimeBuildHash = r.conn.hello().runtimeBuildHash;
  if (!prof.TakeRecording(c, info, &out.rec)) return out;
  out.banks = preview::BanksOf(r.gameBuild);
  out.ok = true;
  return out;
}

const Rec& Recorded() {
  static const Rec r = RecordWithHp();
  return r;
}

}  // namespace

SND_TEST(IndepOutputProfileFixes, MidRunRecordingWithAnActiveProfileReplaysAsRecorded) {
  // replay_host.hpp: loading the banks of a mid-run recording may switch the profile; the replay renders until
  // the state is not TRANSITIONING before it aligns and starts. The replay then reproduces the recorded blocks.
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  preview::ReplayOptions o;
  o.keepOutput = true;
  ReplayRun a;
  INDEP_REQUIRE_MSG(preview::Replay(rd.rec, rd.banks, o, &a), "replay: %d %s", a.result, a.error.c_str());
  SND_CHECK(a.info.haveOutput);
  SND_CHECK_MSG(a.reproducesRecordedRun, "conditions 0x%x", a.info.conditions);
  std::vector<float> recorded;
  for (std::uint64_t b = a.info.firstBlock; b <= a.info.lastBlock; ++b) {
    const auto it = rd.blocks.find(b);
    INDEP_REQUIRE_MSG(it != rd.blocks.end(), "block %llu not rendered by the game", static_cast<unsigned long long>(b));
    recorded.insert(recorded.end(), it->second.begin(), it->second.end());
  }
  SND_REQUIRE_EQ(a.output.size(), recorded.size());
  SND_CHECK_MSG(std::memcmp(a.output.data(), recorded.data(), recorded.size() * sizeof(float)) == 0,
                "the replay differs from the recorded game");
  // Without aligning the block numbers the replay still runs (and says that it did not keep them).
  preview::ReplayOptions u = o;
  u.alignBlockNumbers = false;
  ReplayRun b;
  SND_REQUIRE(preview::Replay(rd.rec, rd.banks, u, &b));
  SND_CHECK(!b.blockNumbersKept);
  SND_CHECK_EQ(b.digest, a.digest);  // the same audio for the recorded blocks
}

SND_TEST(IndepOutputProfileFixes, ExtraOutputRecordsAreCountedAndTheFirstIsUsed) {
  // recording_report.hpp: "The first Output record is used; further ones are only counted (extraOutputs: a replay
  // refuses such a recording, livelink-protocol.md §9.4)".
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  std::vector<std::vector<std::uint8_t>> parts;
  std::vector<std::uint32_t> kinds;
  {
    ll::RecordReader rr(rd.rec.records.data(), rd.rec.records.size());
    ll::RecordItem it;
    std::uint64_t at = 0;
    while (rr.Next(&it)) {
      parts.emplace_back(rd.rec.records.begin() + static_cast<std::ptrdiff_t>(at),
                         rd.rec.records.begin() + static_cast<std::ptrdiff_t>(rr.Offset()));
      std::uint32_t k = 0;
      std::memcpy(&k, rd.rec.records.data() + at, 4);
      kinds.push_back(k);
      at = rr.Offset();
    }
  }
  const std::size_t o = static_cast<std::size_t>(std::find(kinds.begin(), kinds.end(), ll::kRecordOutput) - kinds.begin());
  SND_REQUIRE(o < parts.size());
  // Two more copies right after the first, the copies with another create-time mode (OFF) and capacity (5).
  std::vector<std::uint8_t> other = parts[o];
  ll::RecordOutput ro{};
  std::memcpy(&ro, other.data(), sizeof ro);
  ro.configMode = SND_OUTPUT_PROFILE_OFF;
  ro.maxBinauralVoices = 5;
  std::memcpy(other.data(), &ro, sizeof ro);
  std::vector<std::vector<std::uint8_t>> p = parts;
  p.insert(p.begin() + static_cast<std::ptrdiff_t>(o) + 1, other);
  p.insert(p.begin() + static_cast<std::ptrdiff_t>(o) + 1, other);
  Recording r2 = rd.rec;
  r2.records.clear();
  for (const auto& x : p) r2.records.insert(r2.records.end(), x.begin(), x.end());
  const RecordingDescription d = DescribeRecording(r2);
  SND_CHECK(d.hasOutput);
  SND_CHECK_EQ(d.extraOutputs, 2u);
  SND_CHECK_EQ(d.output.configMode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_AUTO));
  SND_CHECK_EQ(d.output.maxBinauralVoices, 8u);
  const snd_config c = ReplayConfigFor(r2);
  SND_CHECK_EQ(c.output_profile_mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(c.max_binaural_voices, 8u);
  ReplayRun a;
  SND_CHECK(!preview::Replay(r2, rd.banks, preview::ReplayOptions{}, &a));
  SND_CHECK_EQ(a.result, static_cast<std::int32_t>(SND_ERR_CORRUPT));
  // The recording as made: no extra Output.
  SND_CHECK_EQ(DescribeRecording(rd.rec).extraOutputs, 0u);
}
