// Independent tests of the live link protocol 1.2 (WP-10, indep_v12), after the review fixes: recording and
// replay helpers shared by indep_v12_start_test.cpp and indep_v12_bits_test.cpp.
//
// Written from livelink-protocol.md §7, §9.4, §9.5, CONTRACTS.md D-175 / D-239 and the declarations of
// replayer.hpp / record_format.hpp / runtime.hpp, not from the implementation. Recordings are taken from the
// runtime's record ring (no live link thread reads it while recording: deterministic) while the game renders
// block by block; replays run on a fresh fixture whose bank is loaded before the replay starts.
#ifndef SND_LIVELINK_TEST_INDEP_V12_REPLAY_COMMON_HPP
#define SND_LIVELINK_TEST_INDEP_V12_REPLAY_COMMON_HPP

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>

#include "indep_v12_common.hpp"
#include "snd/platform/cpu.hpp"

// SND_REQUIRE with a message (the test kit has none); the second form returns `ret` from a value-returning helper.
#define V12_REQUIRE_MSG(cond, ...)                                              \
  do {                                                                          \
    if (!(cond)) {                                                              \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__);      \
      return;                                                                   \
    }                                                                           \
  } while (0)
#define V12_REQUIRE_OR(ret, cond, ...)                                          \
  do {                                                                          \
    if (!(cond)) {                                                              \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__);      \
      return ret;                                                               \
    }                                                                           \
  } while (0)

namespace v12r {

using namespace v12;

struct Recorded {
  snd_config cfg{};
  std::vector<ORow> rows;
  std::vector<std::uint8_t> bytes;
  std::vector<float> all;                        // every block the recorded run rendered
  std::vector<snd_output_profile_state> states;  // after each block (index = block number)
  std::uint32_t blockSamples = 0, blockFrames = 0;
  ll::RecordBegin begin{};
  bool haveBegin = false;
  std::uint64_t firstArenaBlock = 0, lastArenaBlock = 0;
  std::uint32_t arenas = 0, cells = 0, overrides = 0;
  bool ok = true;  // false: a step of RecordMidRun failed (reported)
};

// Renders one block and keeps its state at the block's number (blocks rendered elsewhere, e.g. by a Tool waiting
// for its handshake, get an empty state: struct_size 0).
inline void StepRec(Fixture& f, Recorded& r) {
  f.Step();
  const std::size_t n = f.all.size() / r.blockSamples;
  r.states.resize(n - 1u);
  r.states.push_back(State(f));
  Drain(f, r.bytes);
}

struct RecordSpec {
  snd_config cfg = Cfg();
  std::vector<ORow> rows = DefaultRows();
  // Runs after the bank is loaded and before the recording is requested (inputs, live edits, a server session that
  // is stopped again before returning). Every block it renders must go through StepRec.
  std::function<void(Fixture&, Recorded&)> before;
  // < 0: request the recording once TRANSITIONING has been clear for `settleBlocks` blocks in a row;
  // >= 0: request it this many blocks after `before` returned, whatever the state.
  std::int32_t recordAfter = -1;
  std::uint32_t settleBlocks = 3;
  std::uint32_t blocks = 48;  // blocks rendered after the scene starts playing (inside the recording)
  bool play = true;
};

// Mid-run recording (the bank is registered before the start; no voice is alive at the start, so lostState counts
// only what the start state itself lacks). The scene starts in the first recorded block; a last command after the
// last rendered block makes that block the last recorded arena (Replayer::Blocks() ends with the last arena).
inline Recorded RecordMidRun(const RecordSpec& s) {
  Recorded r;
  r.cfg = s.cfg;
  r.rows = s.rows;
  Fixture f(Hooks::Live, r.cfg);
  r.blockFrames = f.sys->BlockFrames();
  r.blockSamples = r.blockFrames * f.sys->OutputChannels();
  f.fs.AddFile("a.sndb", V12Bank(s.rows));
  const snd_bank_handle h = f.sys->LoadBankAsync("a.sndb");
  for (int i = 0; i < 400 && f.sys->GetBankState(h) != SND_BANK_STATE_LOADED; ++i) StepRec(f, r);
  r.ok = false;
  V12_REQUIRE_OR(r, f.sys->GetBankState(h) == SND_BANK_STATE_LOADED, "the bank did not load");
  StepRec(f, r);
  if (s.before) s.before(f, r);
  if (s.recordAfter >= 0) {
    for (std::int32_t i = 0; i < s.recordAfter; ++i) StepRec(f, r);
  } else {
    std::uint32_t clear = 0;
    for (int i = 0; i < 20000 && clear < s.settleBlocks; ++i) {
      StepRec(f, r);
      clear = Has(r.states.back(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) ? 0u : clear + 1u;
    }
    V12_REQUIRE_OR(r, clear >= s.settleBlocks, "the profile did not settle for %u blocks before the recording",
                    s.settleBlocks);
  }
  f.rt->RequestRecording(true);
  for (int i = 0; i < 400 && !f.rt->Recording(); ++i) StepRec(f, r);
  V12_REQUIRE_OR(r, f.rt->Recording(), "the recording did not start");
  if (s.play) PlayScene(f);
  for (std::uint32_t i = 0; i < s.blocks; ++i) StepRec(f, r);
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  f.sys->SetListener(0, &l);
  StepRec(f, r);
  f.rt->RequestRecording(false);
  for (int i = 0; i < 400 && f.rt->Recording(); ++i) StepRec(f, r);
  StepRec(f, r);
  r.all = f.all;
  ll::RecordReader rr(r.bytes.data(), r.bytes.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
    if (ll::IsKind(it, ll::kRecordBegin)) {
      r.begin = it.begin;
      r.haveBegin = true;
    }
    if (ll::IsKind(it, ll::kRecordCell)) ++r.cells;
    if (ll::IsKind(it, ll::kRecordOverride)) ++r.overrides;
    if (it.kind == ll::RecordKind::Arena) {
      if (r.arenas == 0u) r.firstArenaBlock = it.arena.appliedBlock;
      r.lastArenaBlock = it.arena.appliedBlock;
      ++r.arenas;
    }
  }
  SND_CHECK_MSG(rr.Error() == ll::RecordError::None, "reader: %s", ll::RecordErrorName(rr.Error()));
  SND_CHECK(r.haveBegin);
  r.ok = rr.Error() == ll::RecordError::None && r.haveBegin;
  return r;
}

// Replay on a fresh fixture (bank of the recording's rows). `dazCreate`: Replayer::Create runs with FTZ / DAZ on
// (MXCSR) on the calling thread; rendering is unaffected (core sets its own mode inside the block).
inline ReplayRun Replay(const Recorded& rec, const snd_config& cfg, bool dazCreate = false, bool applyStart = true) {
  ReplayRun out;
  ll::ReplayDesc d;
  d.config = &cfg;
  d.allocator = &snd::base::DefaultAllocator();
  d.record = rec.bytes.data();
  d.bytes = rec.bytes.size();
  d.applyStartState = applyStart;
  ll::Replayer* rp = nullptr;
  {
    const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(dazCreate);
    out.created = static_cast<snd_result>(ll::Replayer::Create(d, &rp));
    snd::platform::RestoreFpControl(saved);
  }
  if (out.created != SND_OK) return out;
  {
    Fixture g(Hooks::Replay, cfg, rp);
    g.Load(V12Bank(rec.rows), "a.sndb");
    g.Steps(4);
    // §7: a mid-run recording reproduces the recorded run only from the same core state; the recorded run's profile
    // had settled after the bank load (a row may match the unknown device: the load itself switches).
    SND_CHECK_MSG(g.StepUntil([&] { return !Has(State(g), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING); }, 20000, 50),
                  "the replaying System's profile did not settle after the bank load");
    const std::size_t from = g.all.size();
    rp->Start();
    out.blocks = rp->Blocks();
    for (std::uint64_t b = 0; b < out.blocks; ++b) {
      g.Step();
      out.states.push_back(State(g));
    }
    out.audio.assign(g.all.begin() + static_cast<std::ptrdiff_t>(from), g.all.end());
    out.finished = rp->Finished();
    out.reproduces = rp->ReproducesRecordedRun();
    out.bitExact = rp->BitExactExpected();
    out.info = rp->Info();
  }
  ll::Replayer::Destroy(rp);
  return out;
}

// Recorded block b is replay block leadBlocks + (b - firstBlock) (replayer.hpp ReplayInfo::leadBlocks).
struct Compare {
  std::uint32_t blocks = 0;       // recorded blocks compared
  std::uint32_t expected = 0;     // lastBlock - firstBlock + 1
  std::uint32_t audioDiffBlocks = 0, stateDiffBlocks = 0, transitioningInReplay = 0;
  std::int64_t firstAudioDiff = -1, lastAudioDiff = -1, firstStateDiff = -1;
};
enum class StateRule { All, ButSwitch };
inline Compare CompareRun(const Recorded& rec, const ReplayRun& rp, StateRule rule) {
  Compare c;
  const std::uint64_t first = rp.info.firstBlock, last = rp.info.lastBlock;
  c.expected = static_cast<std::uint32_t>(last - first + 1u);
  for (std::uint64_t b = first; b <= last; ++b) {
    const std::uint64_t j = rp.info.leadBlocks + (b - first);
    if ((b + 1u) * rec.blockSamples > rec.all.size() || (j + 1u) * rec.blockSamples > rp.audio.size() ||
        b >= rec.states.size() || j >= rp.states.size())
      break;
    ++c.blocks;
    if (std::memcmp(rec.all.data() + b * rec.blockSamples, rp.audio.data() + j * rec.blockSamples,
                    rec.blockSamples * sizeof(float)) != 0) {
      ++c.audioDiffBlocks;
      if (c.firstAudioDiff < 0) c.firstAudioDiff = static_cast<std::int64_t>(b - first);
      c.lastAudioDiff = static_cast<std::int64_t>(b - first);
    }
    const bool same = rule == StateRule::ButSwitch ? SameStateButSwitch(rec.states[b], rp.states[j])
                                                   : SameState(rec.states[b], rp.states[j]);
    if (!same) {
      ++c.stateDiffBlocks;
      if (c.firstStateDiff < 0) c.firstStateDiff = static_cast<std::int64_t>(b - first);
    }
    if (Has(rp.states[j], SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) ++c.transitioningInReplay;
  }
  return c;
}

// The whole recorded range was compared (no early stop) and it covers the played blocks.
inline void CheckCovered(const char* what, const Recorded& rec, const ReplayRun& rp, const Compare& c,
                         std::uint32_t played) {
  std::printf("%s: compared %u recorded blocks (first %llu last %llu, lead %u)\n", what, c.blocks,
              static_cast<unsigned long long>(rp.info.firstBlock), static_cast<unsigned long long>(rp.info.lastBlock),
              rp.info.leadBlocks);
  SND_CHECK_MSG(c.blocks == c.expected, "%s: compared %u of %u recorded blocks", what, c.blocks, c.expected);
  SND_CHECK_MSG(c.blocks >= played, "%s: compared %u blocks, the scene played %u", what, c.blocks, played);
  SND_CHECK_EQ(rp.info.firstBlock, rec.firstArenaBlock);
  SND_CHECK_EQ(rp.info.lastBlock, rec.lastArenaBlock);
}

inline snd_config HostConfigOf(const Recorded& rec) { return HostConfig(rec.bytes, true); }

inline std::uint32_t Bits(float x) {
  std::uint32_t b = 0;
  std::memcpy(&b, &x, 4);
  return b;
}
inline std::uint64_t Bits(double x) {
  std::uint64_t b = 0;
  std::memcpy(&b, &x, 8);
  return b;
}
inline float FloatOf(std::uint32_t b) {
  float x = 0;
  std::memcpy(&x, &b, 4);
  return x;
}
inline double DoubleOf(std::uint64_t b) {
  double x = 0;
  std::memcpy(&x, &b, 8);
  return x;
}

// True if FTZ / DAZ can be set on this CPU (MXCSR on x86); the DAZ halves are skipped otherwise.
inline bool DazAvailable() {
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(true);
  const bool on = snd::platform::FlushDenormalsEnabled();
  snd::platform::RestoreFpControl(saved);
  return on;
}

// One live cell edit from the owner thread, applied in the next block (no live link thread: deterministic). Returns
// the result the runtime reported for it.
inline std::int32_t EditCell(Fixture& f, Recorded& r, snd::Id row, std::uint32_t column, ll::ValueType vt,
                             std::uint64_t value) {
  cmd::LiveSetValue c{};
  c.objectId = row;
  c.field = ll::EncodeField(bf::chunk::OPRF, column);
  c.valueType = static_cast<std::uint32_t>(vt);
  c.index = 0;
  c.value = value;
  if (f.sys->RecordLive(cmd::CommandType::LiveSetValue, &c, sizeof(c)) != SND_OK) return 12345;
  StepRec(f, r);
  ll::ApplyResult ar{0u, 12345, 0u, 0u}, out{0u, 12345, 0u, 0u};
  while (f.rt->results().TryPop(ar)) out = ar;
  return out.result;
}

// Default profile inputs: what a System created with the recorded config has (§9.5; the offset by its bits).
inline bool DefaultInputs(const ll::RecordOutput& o) {
  return o.modeWord == cmd::OutputModeReserved(o.configMode, 0, 0) && o.manualProfile == 0u && o.device == 0u &&
         Bits(o.playerOffsetSeconds) == 0u;
}

// A device override through the live link (OverrideOutput), applied in core, then the server is stopped (no
// revertOnDisconnect: the override stays, §9.2) so that the record ring has one reader again.
inline void OverrideThroughTheLink(Fixture& f, const ll::OverrideOutput& m) {
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  {
    indep::Tool t(f);
    SND_REQUIRE(t.Ready());
    SND_REQUIRE_EQ(t.Ack(t.c->OverrideOutput(m, true)), SND_OK);
    // The Ack is the check result (§5, §9.1): wait until core shows the override.
    V12_REQUIRE_MSG(Until(f, [&] { return Has(State(f), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }),
                    "the device override did not reach core");
  }
  f.StopServer();
}

}  // namespace v12r

#endif  // SND_LIVELINK_TEST_INDEP_V12_REPLAY_COMMON_HPP
