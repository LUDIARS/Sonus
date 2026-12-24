// Output profiles in the tool (WP-11), the device preview: the audition router against the in-process 1.2 game
// and the preview engine (override, state, release, target switches, the periodic state, disconnects), a 1.1
// game, LiveSync's feature row, and the event-log line of a profile switch. Split from
// output_profile_editor_test.cpp (same rig: output_profile_rig.hpp) so that each file stays within the static
// analysis time limit.
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <thread>

#include "doc_fixture.hpp"
#include "live_fixture.hpp"
#include "livelink_v11_common.hpp"
#include "output_profile_rig.hpp"
#include "snd/core/core.hpp"
#include "snd/internal/notify.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/session.hpp"

using namespace snd::tool;
using namespace snd::tool::oprftest;
using namespace doctest;
namespace bf = snd::bank_format;
namespace ll = snd::livelink;
namespace prof = snd::core::profile;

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

// W6: the refresh after a device command ends only on an answer that follows the command. A not-found preview
// (forced id in no bank) is active on headphones; forcing an existing profile on the same device: the first
// answers still show the old state (headphones, MANUAL_NOT_FOUND), which must not end the refresh.
namespace {
bool RefreshEnds(ProfileRig& rig, AuditionRouter& router) {
  return rig.Run([&] {
    router.Tick();
    return !router.refreshing();
  });
}
const prof::DeviceInput kPhones{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2};
const prof::DeviceInput kHdmi{SND_DEVICE_KIND_HDMI, 0, kStereo, 2};
}  // namespace

SND_TEST(OutputProfileEditor, FromANotFoundPreviewToAnExistingForcedProfileTheRefreshWaitsForTheCommand) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(kPhones, 0xDEADBEEFu).ok);
  SND_REQUIRE(RefreshEnds(rig, router));
  snd_output_profile_state s{};
  SND_REQUIRE(router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
  SND_REQUIRE(router.SetOutputDevice(kPhones, snd::HashId("TieA")).ok);
  SND_REQUIRE(RefreshEnds(rig, router));
  SND_REQUIRE(router.OutputState(&s));
  SND_CHECK_EQ(s.profile, snd::HashId("TieA"));
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u);
}

// W6: a forced id in no bank after a not-found preview on the same device: every field of the answer may stay as
// it was; the refresh still ends (bounded), with MANUAL_NOT_FOUND in the copied state.
SND_TEST(OutputProfileEditor, AForcedMissingIdAfterANotFoundPreviewOnTheSameDeviceEndsTheRefresh) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(kPhones, 0xDEADBEEFu).ok);
  SND_REQUIRE(RefreshEnds(rig, router));
  SND_REQUIRE(router.SetOutputDevice(kPhones, 0xFEEDF00Du).ok);
  SND_CHECK(router.refreshing());
  SND_CHECK(RefreshEnds(rig, router));
  snd_output_profile_state s{};
  SND_REQUIRE(router.OutputState(&s));
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u);
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HEADPHONES));
}

// W6: the same after a not-found preview on another device: the refresh ends on the new device's answer.
SND_TEST(OutputProfileEditor, AForcedMissingIdAfterANotFoundPreviewOnAnotherDeviceEndsOnTheNewDevice) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(router.SetOutputDevice(kHdmi, 0xDEADBEEFu).ok);
  SND_REQUIRE(RefreshEnds(rig, router));
  SND_REQUIRE(router.SetOutputDevice(kPhones, 0xFEEDF00Du).ok);
  SND_CHECK(RefreshEnds(rig, router));
  snd_output_profile_state s{};
  SND_REQUIRE(router.OutputState(&s));
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_HEADPHONES));
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
}

// Item 15: the router ticks from the session's tick (the app's frame loop), whatever screen is shown: with only
// Session::Tick called, a device command's refresh ends and the copied state shows the override.
SND_TEST(OutputProfileEditor, TheRouterTicksFromTheSessionsTick) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  Session session;
  ConnectionDesc d;
  d.connector = rig.engine->connector();
  d.name = "session-tick-test";
  d.profilerMask = 0;
  d.autoReconnect = false;
  d.projectBuildHash = rig.gameBuild.buildHash;
  SND_REQUIRE(session.Connect(d) == SND_OK);
  AuditionRouter router;
  router.Bind(&session.connection(), rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  session.SetAfterTick([&router] { router.Tick(); });
  auto run = [&](auto pred) {
    for (int i = 0; i < 20000 && !pred(); ++i) {
      rig.engine->Render(1, nullptr);
      session.Tick(livetest::Now());
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return pred();
  };
  SND_REQUIRE(run([&] { return session.connection().state() == LinkState::Online; }));
  SND_REQUIRE(router.SetOutputDevice(kHdmi, 0).ok);
  SND_CHECK(run([&] { return !router.refreshing(); }));
  snd_output_profile_state s{};
  SND_CHECK(router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u &&
            s.device_kind == static_cast<std::uint32_t>(SND_DEVICE_KIND_HDMI));
  session.SetAfterTick(nullptr);
  session.Disconnect();
}

// 19b: a reconnect while the refresh waits for its ordering ReadCell (the old session's ReadCell is never answered,
// protocol §8.2): the new session ends the refresh, and the copied state follows the game again.
SND_TEST(OutputProfileEditor, AReconnectDuringTheBarrierEndsTheRefreshAndTheStateFollowsAgain) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(RefreshEnds(rig, router));  // the session's first answer
  SND_REQUIRE(router.SetOutputDevice(kHdmi, 0).ok);
  SND_REQUIRE(router.refreshing());
  rig.conn.Close();  // nothing rendered since the command: its ReadCell is not handled in this session
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Run([&] { return rig.conn.state() == LinkState::Online; }));
  router.Tick();  // the first Tick in the new session
  SND_CHECK(!router.refreshing());
  SND_CHECK(RefreshEnds(rig, router));
  snd_output_profile_state s{};
  SND_CHECK(rig.Run([&] {
    router.Tick();
    const snd_output_profile_state g = rig.State();
    return router.OutputState(&s) && s.flags == g.flags && s.profile == g.profile && s.device_kind == g.device_kind &&
           (g.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
}

// 19b: a game that renders nothing while the barrier is out (paused, device stopped): its ReadCell is recorded
// but not handled. The refresh still ends (at its time bound, set short here), and once the game renders again the periodic
// queries show the override.
SND_TEST(OutputProfileEditor, AGameThatDoesNotRenderDoesNotHoldTheRefreshForever) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(RefreshEnds(rig, router));
  router.SetRefreshTimeout(300);
  SND_REQUIRE(router.SetOutputDevice(kHdmi, 0).ok);
  bool ended = false;
  const auto cap = std::chrono::steady_clock::now() + std::chrono::seconds(60);
  while (!ended && std::chrono::steady_clock::now() < cap) {  // no Render
    const ConnectionEvents ev = rig.conn.Poll();
    rig.sync->Tick(rig.conn, ev, livetest::Now());
    router.Tick();
    ended = !router.refreshing();
    std::this_thread::sleep_for(std::chrono::microseconds(100));
  }
  SND_CHECK(ended);
  snd_output_profile_state s{};
  SND_CHECK(rig.Run([&] {
    router.Tick();
    return router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u &&
           s.device_kind == static_cast<std::uint32_t>(SND_DEVICE_KIND_HDMI);
  }));
}

// 19c-1: a command after a reconnect that Tick has not seen: the old client's barrier seqs must not be taken from
// the new client (a new Client numbers from 1 again). Every ReadCell of another component on the new client keeps
// its answer, and the refresh ends promptly.
SND_TEST(OutputProfileEditor, ACommandAfterAnUnseenReconnectDropsTheOldClientsBarriers) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(RefreshEnds(rig, router));
  ll::SetValue probe{};
  probe.chunk = bf::chunk::OPRF;
  probe.column = bf::col::OPRF_id;
  probe.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
  // Raise the old client's seqs well above what the new client will have used before the loop below, so that the
  // old barrier's seq is one the new client issues again.
  std::vector<std::uint32_t> raise;
  for (int i = 0; i < 150; ++i) raise.push_back(rig.conn.client()->ReadCell(probe, false));
  SND_REQUIRE(rig.Run([&] {
    for (std::size_t i = 0; i < raise.size();) {
      ll::CellValue cv{};
      if (rig.conn.client()->TakeCell(raise[i], &cv)) {
        raise.erase(raise.begin() + static_cast<std::ptrdiff_t>(i));
      } else {
        ++i;
      }
    }
    return raise.empty();
  }));
  SND_REQUIRE(router.SetOutputDevice(kHdmi, 0).ok);  // its barrier stays out: nothing renders, no Tick
  const std::uint32_t oldSeq = rig.conn.client()->ReadCell(probe, false);  // above the old barrier's seq
  SND_REQUIRE(oldSeq != 0u);
  rig.conn.Close();
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Run([&] { return rig.conn.state() == LinkState::Online; }));  // the router is not ticked
  SND_REQUIRE(router.SetOutputDevice(kPhones, 0).ok);
  std::vector<std::uint32_t> mine;
  for (;;) {  // the new client's seqs up to past the old client's
    const std::uint32_t seq = rig.conn.client()->ReadCell(probe, false);
    SND_REQUIRE(seq != 0u);
    mine.push_back(seq);
    if (seq > oldSeq) break;
  }
  SND_CHECK(rig.Run([&] {
    router.Tick();
    return !router.refreshing();
  }, 10000));
  std::uint32_t lost = 0;
  for (std::uint32_t seq : mine) {
    ll::CellValue cv{};
    if (!rig.conn.client()->WaitCell(seq, 5000, &cv)) ++lost;
  }
  SND_CHECK_MSG(lost == 0u, "%u of %zu ReadCell answers taken by the router", lost, mine.size());
}

// 19c-2: the bound does not depend on the host's frame rate: many Ticks per rendered block (no sleep) and a
// 3 s transition; the refresh ends only once the game no longer answers TRANSITIONING.
SND_TEST(OutputProfileEditor, ManyTicksPerBlockDoNotEndTheRefreshDuringALongTransition) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Slow.json"] = File("Slow", G(61), "\"deviceKinds\": [\"virtual\"], \"transitionMs\": 3000");
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Settle());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(RefreshEnds(rig, router));
  SND_REQUIRE(router.SetOutputDevice(prof::DeviceInput{SND_DEVICE_KIND_VIRTUAL, 0, kStereo, 2}, 0).ok);
  bool sawTransition = false;
  SND_REQUIRE(rig.Run([&] {
    for (int i = 0; i < 20; ++i) router.Tick();  // a fast host: 20 Ticks per block
    sawTransition = sawTransition || (rig.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u;
    return !router.refreshing();
  }));
  SND_CHECK(sawTransition);
  snd_output_profile_state s{};
  SND_REQUIRE(router.OutputState(&s));
  SND_CHECK_EQ(s.profile, snd::HashId("Slow"));
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
}

// 19c-3: a refresh ends when the link goes offline (e.g. a release before a disconnect).
SND_TEST(OutputProfileEditor, ARefreshEndsWhenTheLinkGoesOffline) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  AuditionRouter router;
  router.Bind(&rig.conn, rig.engine.get());
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE(RefreshEnds(rig, router));
  SND_REQUIRE(router.SetOutputDevice(kHdmi, 0).ok);
  SND_REQUIRE(router.refreshing());
  rig.conn.Close();
  router.Tick();
  SND_CHECK(!router.refreshing());
}

// --- 19d: a QueryOutput that cannot be sent (the client's send queue is full) ---------------------------------
// A hand-driven 1.2 game over a small MemoryLink: it reads only when told to, so the tool's send queue fills.
namespace {
bool Handshake12(v11::RawGame& g, ll::MemoryLink& link, Connection& conn) {
  if (!g.Accept(link.acceptor())) return false;
  const v11::RawGame::Frame* hello = g.WaitFor(ll::MessageType::Hello);
  if (hello == nullptr) return false;
  const ll::Hello h = ll::ReadFixed<ll::Hello>(hello->payload.data(), static_cast<std::uint32_t>(hello->payload.size()));
  ll::HelloReply rep{};
  rep.protocolMajor = 1;
  rep.protocolMinor = 2;
  rep.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
  rep.runtimeBuildHash = h.projectBuildHash;
  rep.sampleRate = 48000;
  rep.blockSize = 256;
  if (!g.Send(ll::MessageType::HelloReply, &rep, sizeof(rep))) return false;
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (conn.state() != LinkState::Online && std::chrono::steady_clock::now() < end) {
    conn.Poll();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  return conn.state() == LinkState::Online && conn.peerMinor() == 2u;
}
ConnectionDesc RawDesc(ll::MemoryLink& link) {
  ConnectionDesc d;
  d.connector = &link.connector();
  d.profilerMask = 0;
  d.autoReconnect = false;
  d.timeoutMs = 60000;  // the hand-driven game answers no Ping
  return d;
}
// Sends ReadCells until the client refuses one: its send queue is full (the game does not read).
std::uint32_t FillSendQueue(Connection& conn) {
  ll::SetValue cell{};
  cell.chunk = bf::chunk::OPRF;
  cell.column = bf::col::OPRF_id;
  cell.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
  std::uint32_t n = 0;
  while (n < 1000000u && conn.client()->ReadCell(cell, false) != 0u) ++n;
  return n;
}
// Reads everything the tool sent so far (the queue drains) and forgets it.
void Drain(v11::RawGame& g, Connection& conn) {
  for (int quiet = 0; quiet < 20;) {
    const std::size_t before = g.frames.size();
    conn.Poll();
    g.Pump(5);
    quiet = g.frames.size() == before ? quiet + 1 : 0;
    g.frames.clear();
  }
}
snd_output_profile_state StateFor(const prof::DeviceInput& d, std::uint32_t flags, snd::Id profile) {
  snd_output_profile_state s{};
  s.struct_size = sizeof(s);
  s.source = SND_OUTPUT_PROFILE_SOURCE_BANK;
  s.profile = profile;
  s.device_kind = d.kind;
  s.device_transport = d.transport;
  s.device_layout = d.layout;
  s.device_channels = d.channels;
  s.flags = flags;
  return s;
}
}  // namespace

// 19d (a): the first query of a new session (a new client) cannot be sent. The router must not keep waiting for the
// old client's query: once the queue drains, the periodic queries reach the game.
SND_TEST(OutputProfileEditor, AFailedFirstQueryOfANewSessionDoesNotStopThePeriodicQueries) {
  ll::MemoryLink link;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 14));
  const ConnectionDesc d = RawDesc(link);
  Connection conn;
  AuditionRouter router;
  router.Bind(&conn, nullptr);
  router.SetTarget(AuditionTarget::Game);
  SND_REQUIRE_EQ(conn.Open(d), SND_OK);
  {
    v11::RawGame first;
    SND_REQUIRE(Handshake12(first, link, conn));
    router.Tick();  // the first session's query: a seq of the first client
    SND_REQUIRE(first.WaitFor(ll::MessageType::QueryOutput) != nullptr);
    conn.Close();
  }
  SND_REQUIRE_EQ(conn.Open(d), SND_OK);  // a new client
  v11::RawGame second;
  SND_REQUIRE(Handshake12(second, link, conn));
  SND_REQUIRE(FillSendQueue(conn) > 0u);
  router.Tick();  // the new session's first query cannot be sent
  Drain(second, conn);
  bool asked = false;
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (!asked && std::chrono::steady_clock::now() < end) {
    conn.Poll();
    router.Tick();
    second.Pump(5);
    for (const v11::RawGame::Frame& f : second.frames) {
      asked = asked || f.header.type == static_cast<std::uint16_t>(ll::MessageType::QueryOutput);
    }
    second.frames.clear();
  }
  SND_CHECK_MSG(asked, "no state query reached the game after the queue drained");
  conn.Close();
}

// 19d (b): the query after the two ordering ReadCells cannot be sent. The answer to the query sent with the command
// (it may predate the command: here it looks like the command applied) must not end the refresh; the refresh ends on
// the answer to a query sent later.
SND_TEST(OutputProfileEditor, AQueryLostAfterTheBarrierDoesNotEndTheRefreshOnAnOlderAnswer) {
  ll::MemoryLink link;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 14));
  const ConnectionDesc d = RawDesc(link);
  Connection conn;
  SND_REQUIRE_EQ(conn.Open(d), SND_OK);
  v11::RawGame g;
  SND_REQUIRE(Handshake12(g, link, conn));
  AuditionRouter router;
  router.Bind(&conn, nullptr);
  router.SetTarget(AuditionTarget::Game);
  router.Tick();
  SND_REQUIRE(g.WaitFor(ll::MessageType::QueryOutput) != nullptr);
  const snd::Id forced = 0xDEADBEEFu;
  SND_REQUIRE(router.SetOutputDevice(kPhones, forced).ok);
  const v11::RawGame::Frame* b1 = g.WaitFor(ll::MessageType::ReadCell);
  SND_REQUIRE(b1 != nullptr);
  const std::uint32_t b1Seq = b1->header.seq;
  const v11::RawGame::Frame* q1 = g.WaitFor(ll::MessageType::QueryOutput);
  SND_REQUIRE(q1 != nullptr);
  const std::uint32_t q1Seq = q1->header.seq;
  // The answer to the command's own query looks applied (LIVE_OVERRIDE, the device, MANUAL_NOT_FOUND).
  const snd_output_profile_state looksDone =
      StateFor(kPhones, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0x1111u);
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &looksDone, sizeof(looksDone), q1Seq));
  const ll::CellValue c1{b1Seq, SND_ERR_NOT_FOUND, 0u, 0u, 0u, 0u};
  SND_REQUIRE(g.Send(ll::MessageType::CellValue, &c1, sizeof(c1), b1Seq));
  std::uint32_t b2Seq = 0;
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (b2Seq == 0u && std::chrono::steady_clock::now() < end) {
    conn.Poll();
    router.Tick();
    g.Pump(2);
    for (const v11::RawGame::Frame& f : g.frames) {
      if (f.header.type == static_cast<std::uint16_t>(ll::MessageType::ReadCell)) b2Seq = f.header.seq;
    }
    g.frames.clear();
  }
  SND_REQUIRE(b2Seq != 0u);
  const ll::CellValue c2{b2Seq, SND_ERR_NOT_FOUND, 0u, 0u, 0u, 0u};
  SND_REQUIRE(g.Send(ll::MessageType::CellValue, &c2, sizeof(c2), b2Seq));
  // An OutputState after it (same old query): once it is counted, the CellValue before it has arrived too.
  const std::uint64_t states = conn.client()->Sequences().outputStates;
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &looksDone, sizeof(looksDone), q1Seq));
  const auto end2 = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (conn.client()->Sequences().outputStates == states && std::chrono::steady_clock::now() < end2) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  SND_REQUIRE(conn.client()->Sequences().outputStates != states);
  SND_REQUIRE(FillSendQueue(conn) > 0u);
  for (int i = 0; i < 5; ++i) {
    conn.Poll();
    router.Tick();  // the first: the second ReadCell's answer, then a query that cannot be sent
  }
  SND_CHECK(router.refreshing());
  // The queue drains; the router asks again; the answer to that query ends the refresh.
  Drain(g, conn);
  std::uint32_t q2Seq = 0;
  const auto end3 = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (q2Seq == 0u && std::chrono::steady_clock::now() < end3) {
    conn.Poll();
    router.Tick();
    g.Pump(2);
    for (const v11::RawGame::Frame& f : g.frames) {
      if (f.header.type == static_cast<std::uint16_t>(ll::MessageType::QueryOutput)) q2Seq = f.header.seq;
    }
    g.frames.clear();
  }
  SND_REQUIRE(q2Seq != 0u);
  const snd_output_profile_state applied =
      StateFor(kPhones, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0x2222u);
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &applied, sizeof(applied), q2Seq));
  const auto end4 = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (router.refreshing() && std::chrono::steady_clock::now() < end4) {
    conn.Poll();
    router.Tick();
    g.Pump(2);
    g.frames.clear();
  }
  SND_CHECK(!router.refreshing());
  snd_output_profile_state s{};
  SND_CHECK(router.OutputState(&s) && s.profile == 0x2222u);
  conn.Close();
}

// 19d (c): the Refresh line (final review, tooling-2). The command (OverrideOutput, 40 bytes on the wire) is queued
// but neither its barrier ReadCell (64) nor its QueryOutput (16) fits after it. The router's last query before the
// command was answered with a state that looks applied (LIVE_OVERRIDE, the same device, not transitioning); that
// answer predates the command and must not end the refresh: Refresh forgets the old query (lastQuery_ = 0 when the
// new one is not sent), so the refresh is still running after two Ticks.
// The precondition depends on the client's I/O thread (it moves queued bytes into the link while the queue is
// filled), so it is checked, not assumed: the queue is filled until about 40 bytes stay free (from the bytes sent
// so far), and a try counts only when SetOutputDevice queued exactly one frame (framesOut + 1: the OverrideOutput,
// with the barrier and the query refused). Each try uses a fresh link, connection and router; one of at most 10
// tries must meet the precondition.
namespace {
// Queues ReadCells (64 bytes) and QueryOutputs (16) on the client until about `leave` bytes of its bulk queue
// stay free, by the bytes queued and the bytes the I/O thread sent since the call; settles when nothing more is
// sent (the link is full). false: a push was refused before that.
bool FillLeaving(Connection& conn, std::uint64_t leave) {
  ll::Client* c = conn.client();
  const std::uint64_t capacity = ll::ClientDesc{}.sendBufferBytes;
  const std::uint64_t sent0 = c->Stats().bytesOut;
  std::uint64_t queued = 0;
  ll::SetValue cell{};
  cell.chunk = bf::chunk::OPRF;
  cell.column = bf::col::OPRF_id;
  cell.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
  std::uint64_t lastSent = ~std::uint64_t{0};
  for (int settled = 0, rounds = 0; settled < 3 && rounds < 200000; ++rounds) {
    const std::uint64_t sent = c->Stats().bytesOut - sent0;
    const std::uint64_t freeBytes = capacity + sent > queued ? capacity + sent - queued : 0u;
    if (freeBytes >= leave + 64u) {
      if (c->ReadCell(cell, false) == 0u) return false;
      queued += 64u;
      settled = 0;
    } else if (freeBytes >= leave + 16u) {
      if (c->QueryOutput(false) == 0u) return false;
      queued += 16u;
      settled = 0;
    } else {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      settled = sent == lastSent ? settled + 1 : 0;
      lastSent = sent;
    }
  }
  return true;
}
}  // namespace

SND_TEST(OutputProfileEditor, ACommandWhoseBarrierAndQueryCannotBeSentDoesNotEndTheRefreshOnAnOlderAnswer) {
  bool met = false;
  int tries = 0;
  for (; tries < 10 && !met; ++tries) {
    ll::MemoryLink link;
    SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 14));
    const ConnectionDesc d = RawDesc(link);
    Connection conn;
    SND_REQUIRE_EQ(conn.Open(d), SND_OK);
    v11::RawGame g;
    SND_REQUIRE(Handshake12(g, link, conn));
    AuditionRouter router;
    router.Bind(&conn, nullptr);
    router.SetTarget(AuditionTarget::Game);
    router.Tick();
    const v11::RawGame::Frame* q0 = g.WaitFor(ll::MessageType::QueryOutput);
    SND_REQUIRE(q0 != nullptr);
    const snd_output_profile_state looksApplied = StateFor(kPhones, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, 0x1111u);
    SND_REQUIRE(g.Send(ll::MessageType::OutputState, &looksApplied, sizeof(looksApplied), q0->header.seq));
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (conn.client()->Sequences().outputStates == 0u && std::chrono::steady_clock::now() < end) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    SND_REQUIRE(conn.client()->Sequences().outputStates != 0u);
    conn.Poll();
    router.Tick();  // takes the answer (the router's last query is answered)
    Drain(g, conn);
    if (!FillLeaving(conn, 40u)) {
      conn.Close();
      continue;
    }
    const std::uint64_t framesBefore = conn.client()->Stats().framesOut;
    const bool ok = router.SetOutputDevice(kPhones, 0u).ok;
    const std::uint64_t queuedFrames = conn.client()->Stats().framesOut - framesBefore;
    if (!ok || queuedFrames != 1u) {  // the precondition was not met: another try
      conn.Close();
      continue;
    }
    met = true;
    SND_REQUIRE(router.refreshing());
    for (int i = 0; i < 2; ++i) {
      conn.Poll();
      router.Tick();
    }
    SND_CHECK_MSG(router.refreshing(), "the refresh ended on the answer to a query sent before the command (try %d)",
                  tries + 1);
    conn.Close();
  }
  SND_CHECK_MSG(met, "the precondition (only the OverrideOutput queued) was not met in %d tries", tries);
  SND_REQUIRE(met);
}
