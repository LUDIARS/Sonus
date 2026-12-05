// Independent tests of WP-11 items 19b / 19c: how the router's state refresh after a device-preview command is
// bounded and how it treats sessions.
//
// Written from tool/include/snd/tool/preview.hpp only (the comment above AuditionRouter::Tick, kRefreshTimeoutMs,
// SetRefreshTimeout, refreshTimeout(), kStaleBarriers, refreshing(), kPeriodMs), not from tool/src/preview.cpp or
// the implementer's tests:
//  - "the refresh ends at the latest refreshTimeout() after the command (steady_clock; default kRefreshTimeoutMs,
//    whatever the host's frame rate)";
//  - "and at once when the link is not online at a Tick ... or when a session that started after the command is
//    seen (sessions() / opens() changed ...); in that case the new session's first answer is asked for";
//  - "A command that finds a session Tick has not seen yet drops the old session's barrier and remembered ReadCells
//    (a new Client numbers its messages from 1 again)";
//  - "The answer of a ReadCell that a newer command replaced in the same session is still taken when it comes (at
//    most kStaleBarriers are remembered ...)";
//  - "Otherwise, and as soon as a refresh ends, Tick asks every kPeriodMs while bound to an online 1.2 game".
// The game is the preview engine run as a game over the in-process live link (Manual output): "a game that does
// not render" is simply one whose blocks the test does not render (its live link thread still answers queries;
// ReadCells are answered by the audio thread, i.e. when a block is rendered). Timed checks keep wide margins:
// "before the bound" is checked well before it, "after" well after it.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "indep_s7_live_fixture.hpp"
#include "snd/core/core.hpp"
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
using Clock = std::chrono::steady_clock;

// The fixture's project plus Hp (headphones, binaural, a long transition) and Tv (hdmi).
std::map<std::string, std::string> RouterFiles(int hpTransitionMs) {
  std::map<std::string, std::string> f = Files(false);
  f["outputProfiles/Hp.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(500) +
                                "\", \"name\": \"Hp\", \"bank\": \"Main\", \"deviceKinds\": [\"headphones\"], \"spatial\": \"binaural\", "
                                "\"stage\": \"off\", \"transitionMs\": " + std::to_string(hpTransitionMs) + "}";
  f["outputProfiles/Tv.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(501) +
                                "\", \"name\": \"Tv\", \"bank\": \"Main\", \"deviceKinds\": [\"hdmi\"], \"stage\": \"television\"}";
  return f;
}

const P::DeviceInput kHdmi{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2};
const P::DeviceInput kPhones{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2};

bool Has(const snd_output_profile_state& s, std::uint32_t f) { return (s.flags & f) != 0u; }

std::string StateText(const snd_output_profile_state& s) {
  char b[200];
  std::snprintf(b, sizeof b, "profile 0x%08x dev %u flags 0x%x", s.profile, s.device_kind, s.flags);
  return b;
}

struct RRig {
  ProjectDocument doc;
  DocBuild build;
  std::unique_ptr<preview::PreviewEngine> engine;
  Connection conn;
  AuditionRouter router;
  std::vector<float> out;
  bool ok = false;
  bool render = true;  // false: the game renders no block (ReadCells stay unanswered)

  explicit RRig(int hpTransitionMs = 40) {
    doc.LoadFiles(RouterFiles(hpTransitionMs));
    doc.SetBinaryFile("audio/dc.wav", doctest::ToneWav(4800, 48000, 1, kDc));
    build = BuildDocument(doc);
    if (!build.ok) return;
    preview::PreviewEngineDesc d;
    d.config.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
    d.config.max_binaural_voices = 8;
    d.config.output_profile_transition_ms = 20.0f;
    std::string err;
    engine = preview::PreviewEngine::Create(d, &err);
    if (engine == nullptr || !engine->LoadBuild(build, &err)) return;
    router.Bind(&conn, nullptr);
    router.SetTarget(AuditionTarget::Game);
    ok = true;
  }
  ~RRig() { conn.Close(); }
  RRig(const RRig&) = delete;
  RRig& operator=(const RRig&) = delete;

  bool Open() {
    ConnectionDesc d;
    d.connector = engine->connector();
    d.reconnectDelayMs = 20;
    d.profilerMask = 0;
    d.projectBuildHash = engine->projectBuildHash();
    return conn.Open(d) == SND_OK;
  }
  void Block() {
    out.clear();
    engine->Render(1, &out);
  }
  // One host frame: a block (when rendering), the connection, the router.
  void Frame(bool tick = true) {
    if (render) Block();
    conn.Poll();
    if (tick) router.Tick();
  }
  template <class Pred>
  bool Run(Pred&& pred, std::uint32_t timeoutMs = 30000, bool tick = true) {
    const auto end = Clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!pred()) {
      if (Clock::now() > end) return false;
      Frame(tick);
      std::this_thread::sleep_for(std::chrono::microseconds(300));
    }
    return true;
  }
  bool Online() { return conn.state() == LinkState::Online && conn.peerMinor() >= 2u; }
  bool ConnectAndSettle() {
    if (!Open() || !Run([&] { return Online(); })) return false;
    snd_output_profile_state s{};
    return Run([&] { return router.OutputState(&s) && s.struct_size == 96u; });
  }
  snd_output_profile_state Core() {
    snd_output_profile_state s;
    std::memset(&s, 0, sizeof s);
    s.struct_size = sizeof s;
    engine->OutputState(&s);
    return s;
  }
  // Raises the client's message numbers (QueryOutput answers are taken by nobody; harmless).
  void Burn(std::uint32_t n) {
    ll::Client* c = conn.client();
    for (std::uint32_t i = 0; i < n && c != nullptr; ++i) c->QueryOutput(false);
  }
};

}  // namespace

// 1. The time bound: a game that renders nothing never answers the ordering ReadCells.
SND_TEST(IndepOutputProfileRouter, RefreshEndsAtItsTimeBoundThenPeriodicQueriesCatchUp) {
  RRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.ConnectAndSettle());
  constexpr std::uint32_t kBoundMs = 1500;
  r.router.SetRefreshTimeout(kBoundMs);
  SND_CHECK_EQ(r.router.refreshTimeout(), kBoundMs);
  r.render = false;
  const auto t0 = Clock::now();
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  SND_CHECK(r.router.refreshing());
  // Well before the bound: still refreshing.
  bool endedEarly = false;
  while (Clock::now() - t0 < std::chrono::milliseconds(kBoundMs / 3)) {
    r.Frame();
    endedEarly = endedEarly || !r.router.refreshing();
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  SND_CHECK_MSG(!endedEarly, "the refresh ended before its bound with no answer from the game");
  // After the bound: the first Tick ends it.
  const bool ended = r.Run([&] { return !r.router.refreshing(); }, 10000);
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
  SND_CHECK_MSG(ended, "the refresh did not end after its bound");
  SND_CHECK_MSG(ms >= static_cast<long long>(kBoundMs) - 50, "ended after %lld ms, before the bound of %u ms", static_cast<long long>(ms), kBoundMs);
  SND_CHECK_MSG(ms < static_cast<long long>(kBoundMs) + 3000, "ended only after %lld ms (bound %u ms)", static_cast<long long>(ms), kBoundMs);
  // The game renders again: the periodic queries bring the copied state to the command.
  r.render = true;
  snd_output_profile_state s{};
  SND_CHECK_MSG(r.Run([&] {
                  return r.router.OutputState(&s) && Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) &&
                         s.device_kind == SND_DEVICE_KIND_HDMI && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
                }, 10000),
                "the copied state did not catch up: %s", StateText(s).c_str());
  SND_CHECK(!r.router.refreshing());
}

// 2. The default bound does not depend on how often Tick runs: many Ticks per block during a long switch.
SND_TEST(IndepOutputProfileRouter, DefaultBoundIsATimeNotATickCount) {
  RRig r(3000);  // Hp switches in 3 s: TRANSITIONING for about 563 blocks
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.ConnectAndSettle());
  SND_CHECK_EQ(r.router.refreshTimeout(), AuditionRouter::kRefreshTimeoutMs);
  SND_REQUIRE(r.router.SetOutputDevice(kPhones, 0).ok);
  std::uint64_t ticks = 0, blocks = 0;
  bool sawTransition = false, endedDuringTransition = false;
  const auto end = Clock::now() + std::chrono::milliseconds(AuditionRouter::kRefreshTimeoutMs - 5000);  // well inside
  while (r.router.refreshing() && Clock::now() < end) {
    r.Block();
    ++blocks;
    for (int i = 0; i < 200; ++i) {  // 200 Ticks per block
      r.conn.Poll();
      r.router.Tick();
      ++ticks;
    }
    const snd_output_profile_state c = r.Core();
    const bool transitioning = Has(c, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
    sawTransition = sawTransition || transitioning;
    if (transitioning && !r.router.refreshing()) endedDuringTransition = true;
  }
  SND_CHECK_MSG(sawTransition, "no transition was seen (the test's premise)");
  SND_CHECK_MSG(!endedDuringTransition, "the refresh ended while the game was still switching");
  SND_CHECK_MSG(!r.router.refreshing(), "the refresh did not end within %u ms (%llu blocks, %llu Ticks)",
                AuditionRouter::kRefreshTimeoutMs - 5000, static_cast<unsigned long long>(blocks),
                static_cast<unsigned long long>(ticks));
  SND_CHECK_MSG(ticks > 20000u, "only %llu Ticks (the test needs many Ticks per block)", static_cast<unsigned long long>(ticks));
  snd_output_profile_state s{};
  SND_REQUIRE(r.router.OutputState(&s));
  SND_CHECK_MSG(s.profile == HashId("Hp") && Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING),
                "the refresh ended on %s", StateText(s).c_str());
}

// 3. A new session after the command ends the refresh at once and its first answer is asked for.
SND_TEST(IndepOutputProfileRouter, NewSessionEndsTheRefreshAndItsFirstAnswerIsAsked) {
  RRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.ConnectAndSettle());
  r.render = false;  // the command's ReadCells stay unanswered in the old session
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  for (int i = 0; i < 5; ++i) r.Frame();
  SND_REQUIRE(r.router.refreshing());
  // The game applies the command (it was recorded), then the connection is replaced.
  r.render = true;
  SND_REQUIRE(r.Run([&] { return Has(r.Core(), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }, 10000, false));  // no Tick
  r.conn.Close();
  SND_REQUIRE(r.Open());
  SND_REQUIRE(r.Run([&] { return r.Online(); }, 30000, false));  // no Tick yet
  // The first Tick that sees the new session ends the refresh.
  r.Frame();
  SND_CHECK_MSG(!r.router.refreshing(), "the refresh goes on after a new session");
  // And the new session's first answer is asked for: the copied state is the game's (LIVE_OVERRIDE, HDMI) well
  // before a periodic query would be due.
  snd_output_profile_state s{};
  const auto t0 = Clock::now();
  SND_CHECK_MSG(r.Run([&] { return r.router.OutputState(&s) && Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) && s.device_kind == SND_DEVICE_KIND_HDMI; },
                      10000),
                "the new session's state was not taken: %s", StateText(s).c_str());
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
  // A periodic query would come kPeriodMs after the Tick that saw the session at the earliest.
  SND_CHECK_MSG(ms < static_cast<long long>(AuditionRouter::kPeriodMs) * 9 / 10,
                "the new session's state came after %lld ms: it was not asked for when the session was seen",
                static_cast<long long>(ms));
}

// 4. A command after a reconnect that Tick has not seen: the old client's barrier must not take a ReadCell answer
//    of another part on the new client (the new client numbers its messages from 1 again).
SND_TEST(IndepOutputProfileRouter, AnUnseenReconnectDropsTheOldBarrier) {
  RRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.ConnectAndSettle());
  // Old client: numbers raised to about 60, then a command whose ReadCells stay unanswered.
  r.Burn(60);
  r.render = false;
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  for (int i = 0; i < 3; ++i) r.Frame();
  SND_REQUIRE(r.router.refreshing());
  ll::Client* old = r.conn.client();
  SND_REQUIRE(old != nullptr);
  const std::uint32_t oldNext = old->QueryOutput(false);  // > every seq the router used on the old client
  // Reconnect without a Tick; then a new command (it finds a session Tick has not seen).
  r.conn.Close();
  SND_REQUIRE(r.Open());
  r.render = true;
  SND_REQUIRE(r.Run([&] { return r.Online(); }, 30000, false));
  SND_REQUIRE(r.router.SetOutputDevice(kPhones, 0).ok);
  // Another part reads real cells on the new client, its numbers covering every seq the old client used.
  ll::Client* c = r.conn.client();
  SND_REQUIRE(c != nullptr);  // (the new Client may sit at the old one's address)
  std::vector<std::uint32_t> mine;
  while (true) {
    ll::SetValue cell{};
    cell.runtimeId = HashId("Hp");
    cell.chunk = bf::chunk::OPRF;
    cell.column = col::OPRF_kindMask;
    const std::uint32_t seq = c->ReadCell(cell);
    if (seq == 0u) {
      r.Frame();
      continue;
    }
    mine.push_back(seq);
    if (seq > oldNext + 5u) break;
    if (mine.size() > 400u) break;
  }
  INDEP_REQUIRE_MSG(mine.back() > oldNext, "the new client's numbers did not pass the old client's (%u <= %u)", mine.back(), oldNext);
  // The router gets every chance first: blocks are rendered (the ReadCells are answered) and Tick runs many
  // times before this part looks for its answers.
  for (int i = 0; i < 60; ++i) {
    r.Frame();
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  std::set<std::uint32_t> left(mine.begin(), mine.end());
  const bool all = r.Run([&] {
    for (auto it = left.begin(); it != left.end();) {
      ll::CellValue v{};
      if (c->TakeCell(*it, &v)) {
        it = left.erase(it);
      } else {
        ++it;
      }
    }
    return left.empty();
  }, 20000);
  SND_CHECK_MSG(all, "%zu of %zu ReadCell answers of another part were taken by someone else (first seq %u)", left.size(), mine.size(),
                left.empty() ? 0u : *left.begin());
}

// 5. Answers of ReadCells that newer commands replaced in the same session are taken by the router when they come
//    (none is left in the client), for up to kStaleBarriers replaced ones.
SND_TEST(IndepOutputProfileRouter, ReplacedBarrierAnswersAreTakenWhenTheyCome) {
  RRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.ConnectAndSettle());
  ll::Client* c = r.conn.client();
  SND_REQUIRE(c != nullptr);
  const std::uint32_t first = c->QueryOutput(false);
  r.render = false;  // no ReadCell is answered while the commands are replaced
  const std::uint32_t replacements = static_cast<std::uint32_t>(AuditionRouter::kStaleBarriers) - 2u;
  for (std::uint32_t i = 0; i <= replacements; ++i) {
    SND_REQUIRE(r.router.SetOutputDevice(i % 2u == 0u ? kHdmi : kPhones, 0).ok);
    r.Frame();
  }
  const std::uint32_t last = c->QueryOutput(false);
  r.render = true;
  snd_output_profile_state s{};
  SND_REQUIRE(r.Run([&] { return !r.router.refreshing(); }, 20000));
  for (int i = 0; i < 40; ++i) r.Frame();  // late answers come and are taken
  // No ReadCell answer of the router's is left in the client: nothing between first and last can be taken.
  std::uint32_t leftover = 0;
  for (std::uint32_t seq = first; seq <= last; ++seq) {
    ll::CellValue v{};
    if (c->TakeCell(seq, &v)) ++leftover;
  }
  SND_CHECK_MSG(leftover == 0u, "%u ReadCell answers of replaced barriers were left in the client (%u replacements)", leftover,
                replacements);
  SND_REQUIRE(r.router.OutputState(&s));
  SND_CHECK_EQ(s.device_kind, replacements % 2u == 0u ? SND_DEVICE_KIND_HDMI : SND_DEVICE_KIND_HEADPHONES);
}

// 6. Offline: ReleaseForDisconnect, the disconnect; the first Tick offline ends the refresh; the next session's
//    state is asked for once it is online.
SND_TEST(IndepOutputProfileRouter, OfflineEndsTheRefreshAndTheNextSessionIsAsked) {
  RRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.ConnectAndSettle());
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  SND_REQUIRE(r.Run([&] { return !r.router.refreshing(); }, 20000));
  r.render = false;  // the release's ordering ReadCells are not answered before the disconnect
  const AuditionResult rel = r.router.ReleaseForDisconnect(2000);
  SND_CHECK(rel.ok);
  SND_CHECK(r.router.refreshing());
  r.conn.Close();
  r.Frame();  // a Tick while not online
  SND_CHECK_MSG(!r.router.refreshing(), "the refresh is still on after a Tick offline");
  for (int i = 0; i < 20; ++i) r.Frame();
  SND_CHECK(!r.router.refreshing());
  // The game changes its own device while the tool is away; the next session's state shows it.
  r.render = true;
  for (int i = 0; i < 8; ++i) r.Block();
  SND_REQUIRE(r.engine->core_system()->SetOutputDevice(kPhones) == SND_OK);
  for (int i = 0; i < 8; ++i) r.Block();
  SND_REQUIRE(r.Open());
  snd_output_profile_state s{};
  SND_CHECK_MSG(r.Run([&] {
                  return r.router.OutputState(&s) && s.device_kind == SND_DEVICE_KIND_HEADPHONES &&
                         !Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE);
                }, 10000),
                "the next session's state was not asked for: %s", StateText(s).c_str());
}
