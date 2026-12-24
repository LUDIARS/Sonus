// Independent tests of the fixes made after the final review (device-adaptive audio), live link part.
//
// Written from the decisions and the documents, before the fix or the fixer's tests were read:
//  - livelink-1 with §9.5 / D-239: a recording started when no transition runs is replayed bit for bit from its first
//    recorded block. So after a chain of switches, each inside the previous one's transition, a recording started a few
//    blocks after the last one settles must replay exactly (design.md 4.7: no older snapshot fade goes on).
//  - livelink-3 (§9.3): the client keeps the answer of the latest query it issued; a seq it has not issued counts as
//    the oldest, the next one it will issue included. WaitOutputState(seq) needs an answer to seq or a later query.
//    The wrap of the 32-bit seq is reached with Client::SetNextSeqForTesting (client.hpp).
//  - core-3 through the live link's own edit path (SetValue's command LiveSetValue): a flipped zero is no switch.
//  - item 20 (STATUS.md 5): the published latency offset keeps its bits through a recording and its replay.
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <vector>

#include "indep_v12_replay_common.hpp"

namespace {

using namespace v12r;

const snd::Id kSnaps[2] = {HashId("FadeA"), HashId("FadeB")};

struct SRow {
  snd::Id id;
  std::uint32_t kind;
  int snap;  // index into kSnaps, -1 = none
  float transitionMs;
  std::uint32_t latency = SND_LATENCY_POLICY_DEVICE;
  float offsetMs = 0.0f;
};

// V12Bank's buses, assets and events with two snapshots (Sfx -12 dB, Sfx -5 dB) and rows that differ only in the
// snapshot, the time and the latency. A dev bank (live edits).
std::vector<std::uint8_t> SnapBank(const std::vector<SRow>& rows) {
  namespace c = bf::col;
  bt::BankWriter w;
  bt::TableBuilder ev(bf::chunk::EVNT), tr(bf::chunk::TRAK), cl(bf::chunk::CLIP), bu(bf::chunk::BUSS), as(bf::chunk::ASST),
      sn(bf::chunk::SNAP), sv(bf::chunk::SNPV), op(bf::chunk::OPRF);
  std::uint32_t r = bu.AddRow();
  bu.U32(c::BUSS_id, r, HashId("Sfx"));
  bu.U32(c::BUSS_parent, r, 1u);
  bu.U32(c::BUSS_channels, r, 2u);
  r = bu.AddRow();
  bu.U32(c::BUSS_id, r, HashId("Master"));
  bu.U32(c::BUSS_parent, r, bf::kNone);
  bu.U32(c::BUSS_channels, r, 2u);
  bu.U32(c::BUSS_flags, r, bf::kBusMaster);
  constexpr std::size_t kFrames = 4800;
  std::vector<std::uint8_t> wave(2 * kFrames * sizeof(float));
  for (std::size_t i = 0; i < kFrames; ++i) {
    const float dc = 0.25f;
    const float saw = static_cast<float>(static_cast<int>(i % 96u) - 48) / 256.0f;
    std::memcpy(wave.data() + i * 4, &dc, 4);
    std::memcpy(wave.data() + (kFrames + i) * 4, &saw, 4);
  }
  const char* const names[2] = {"Tone", "Side"};  // the events PlayScene starts
  for (std::uint32_t i = 0; i < 2; ++i) {
    const std::uint32_t a = as.AddRow();
    as.U32(c::ASST_id, a, HashId(names[i]) ^ 1u);
    as.U32(c::ASST_loadForm, a, 0);
    as.U32(c::ASST_codec, a, SND_CODEC_PCM_F32);
    as.U32(c::ASST_channels, a, 1);
    as.U32(c::ASST_sampleRate, a, 48000);
    as.U64(c::ASST_totalFrames, a, kFrames);
    as.U32(c::ASST_blockAlign, a, 4);
    as.U32(c::ASST_framesPerPacket, a, 1);
    as.U64(c::ASST_dataOffset, a, i * kFrames * 4u);
    as.U64(c::ASST_dataBytes, a, kFrames * 4u);
    const std::uint32_t e = ev.AddRow();
    ev.U32(c::EVNT_id, e, HashId(names[i]));
    ev.U32(c::EVNT_trackFirst, e, i);
    ev.U32(c::EVNT_trackCount, e, 1u);
    ev.U32(c::EVNT_bus, e, 0u);
    ev.U32(c::EVNT_flags, e, i == 0u ? 0u : bf::kEvent3D);
    const std::uint32_t t = tr.AddRow();
    tr.U32(c::TRAK_event, t, e);
    tr.U32(c::TRAK_clipFirst, t, i);
    tr.U32(c::TRAK_clipCount, t, 1u);
    const std::uint32_t k = cl.AddRow();
    cl.U32(c::CLIP_kind, k, 0u);
    cl.U32(c::CLIP_target, k, i);
    cl.U32(c::CLIP_loopCount, k, 0u);
  }
  const float db[2] = {-12.0f, -5.0f};
  for (std::uint32_t i = 0; i < 2; ++i) {
    const std::uint32_t s = sn.AddRow(), v = sv.AddRow();
    sn.U32(c::SNAP_id, s, kSnaps[i]);
    sn.U32(c::SNAP_valueFirst, s, v);
    sn.U32(c::SNAP_valueCount, s, 1u);
    sv.U32(c::SNPV_targetKind, v, 0u);  // bus volume
    sv.U32(c::SNPV_targetRow, v, 0u);
    sv.U32(c::SNPV_paramIndex, v, 0u);
    sv.F32(c::SNPV_value, v, db[i]);
  }
  for (const SRow& x : rows) {
    const std::uint32_t i = op.AddRow();
    op.U32(c::OPRF_id, i, x.id);
    op.U32(c::OPRF_kindMask, i, K(x.kind));
    op.U32(c::OPRF_snapshot, i, x.snap < 0 ? 0u : kSnaps[x.snap]);
    op.U32(c::OPRF_spatialMode, i, SND_SPATIAL_MODE_PAN);
    op.U32(c::OPRF_latencyPolicy, i, x.latency);
    op.F32(c::OPRF_latencyOffsetMs, i, x.offsetMs);
    op.U32(c::OPRF_stagePreset, i, SND_OUTPUT_STAGE_OFF);
    op.F32(c::OPRF_stageAmount, i, 1.0f);
    op.F32(c::OPRF_transitionMs, i, x.transitionMs);
  }
  w.AddTable(ev);
  w.AddTable(tr);
  w.AddTable(cl);
  w.AddTable(bu);
  w.AddTable(as);
  w.AddBlob(bf::chunk::WAVE, wave);
  w.AddTable(sn);
  w.AddTable(sv);
  w.AddTable(op);
  bt::BankHeaderInfo hi;
  hi.bankId = lltest::kBankId;
  hi.projectBuildHash = lltest::kProjectHash;
  hi.flags |= bf::kFileDevBuild;
  return w.Finish(hi);
}

bool Transitioning(const Fixture& f) { return Has(State(f), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING); }

void Select(Fixture& f, std::uint32_t kind) {
  SND_CHECK_EQ(Dev(f, kind, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
}

// Starts a recording now, plays the scene in its first block and stops it `blocks` later; `during` runs before every
// recorded block. Fills r.bytes, r.all, r.states and the arena range.
template <class During>
bool Record(Fixture& f, Recorded& r, std::uint32_t blocks, During during) {
  f.rt->RequestRecording(true);
  for (int i = 0; i < 400 && !f.rt->Recording(); ++i) StepRec(f, r);
  if (!f.rt->Recording()) return false;
  PlayScene(f);
  for (std::uint32_t i = 0; i < blocks; ++i) {
    during(i);
    StepRec(f, r);
  }
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  f.sys->SetListener(0, &l);  // a last command: the recorded range ends with the last rendered block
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
    if (it.kind != ll::RecordKind::Arena) continue;
    if (r.arenas == 0u) r.firstArenaBlock = it.arena.appliedBlock;
    r.lastArenaBlock = it.arena.appliedBlock;
    ++r.arenas;
  }
  return rr.Error() == ll::RecordError::None && r.haveBegin;
}

// v12r::Replay with this file's bank.
ReplayRun ReplaySnap(const Recorded& rec, const std::vector<std::uint8_t>& bank, bool dazCreate) {
  ReplayRun out;
  const snd_config cfg = HostConfigOf(rec);
  ll::ReplayDesc d;
  d.config = &cfg;
  d.allocator = &snd::base::DefaultAllocator();
  d.record = rec.bytes.data();
  d.bytes = rec.bytes.size();
  ll::Replayer* rp = nullptr;
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(dazCreate);
  out.created = static_cast<snd_result>(ll::Replayer::Create(d, &rp));
  if (out.created == SND_OK) {
    Fixture g(Hooks::Replay, cfg, rp);
    g.Load(bank, "a.sndb");
    g.Steps(4);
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
  if (rp != nullptr) ll::Replayer::Destroy(rp);
  snd::platform::RestoreFpControl(saved);
  return out;
}

void InitRecorded(Fixture& f, Recorded& r, const std::vector<std::uint8_t>& bank) {
  r.blockFrames = f.sys->BlockFrames();
  r.blockSamples = r.blockFrames * f.sys->OutputChannels();
  f.fs.AddFile("a.sndb", bank);
  const snd_bank_handle h = f.sys->LoadBankAsync("a.sndb");
  for (int i = 0; i < 400 && f.sys->GetBankState(h) != SND_BANK_STATE_LOADED; ++i) StepRec(f, r);
  SND_CHECK_EQ(f.sys->GetBankState(h), SND_BANK_STATE_LOADED);
  StepRec(f, r);
}

}  // namespace

// ================================================================================================
// 4. A recording started a few blocks after a chain of switches settled
// ================================================================================================

SND_TEST(IndepFinalFixesLivelink, ARecordingAfterAChainOfSwitchesReplaysEveryBlock) {
  constexpr std::uint32_t k0 = SND_DEVICE_KIND_SPEAKERS, k1 = SND_DEVICE_KIND_LINE_OUT, k2 = SND_DEVICE_KIND_SPDIF,
                          k3 = SND_DEVICE_KIND_NETWORK;
  struct Case {
    const char* name;
    std::vector<SRow> rows;
    std::vector<std::uint32_t> kinds;  // the first one is settled, the others follow `gap` blocks apart
  };
  const snd::Id a = HashId("RowA"), b = HashId("RowB"), c = HashId("RowC"), d = HashId("RowD");
  const Case cases[] = {
      {"snapshot, none long, none short", {{a, k0, 0, 20.0f}, {b, k1, -1, 1000.0f}, {c, k2, -1, 0.0f}}, {k0, k1, k2}},
      {"none, snapshot long, the same short", {{a, k0, -1, 20.0f}, {b, k1, 0, 1000.0f}, {c, k2, 0, 0.0f}}, {k0, k1, k2}},
      {"three switches over two snapshots, back to the first",
       {{a, k0, 0, 0.0f}, {b, k1, 1, 1000.0f}, {c, k2, -1, 900.0f}, {d, k3, 1, 800.0f}},
       {k0, k1, k2, k3, k0}},
  };
  constexpr std::uint32_t kGap = 40, kPlayed = 60;
  for (const Case& x : cases) {
    const std::vector<std::uint8_t> bank = SnapBank(x.rows);
    Recorded rec;
    rec.cfg = Cfg();
    {
      Fixture f(Hooks::Live, rec.cfg);
      SND_REQUIRE_EQ(f.created, SND_OK);
      InitRecorded(f, rec, bank);
      for (std::size_t i = 0; i < x.kinds.size(); ++i) {
        if (i >= 2u) {
          for (std::uint32_t n = 0; n < kGap; ++n) StepRec(f, rec);
          V12_REQUIRE_MSG(Transitioning(f), "%s: switch %zu is not inside the previous transition", x.name, i);
        }
        Select(f, x.kinds[i]);
        StepRec(f, rec);
        if (i == 0u) {
          for (int n = 0; n < 400 && Transitioning(f); ++n) StepRec(f, rec);
          for (int n = 0; n < 4; ++n) StepRec(f, rec);
        }
      }
      int n = 0;
      for (; n < 400 && Transitioning(f); ++n) StepRec(f, rec);
      V12_REQUIRE_MSG(n < 20, "%s: the last switch took %d blocks", x.name, n);
      for (int i = 0; i < 3; ++i) StepRec(f, rec);
      SND_REQUIRE(Record(f, rec, kPlayed, [](std::uint32_t) {}));
    }
    const ReplayRun rp = ReplaySnap(rec, bank, false);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    const Compare cmp = CompareRun(rec, rp, StateRule::ButSwitch);
    CheckCovered(x.name, rec, rp, cmp, kPlayed);
    SND_CHECK_MSG(rp.reproduces, "%s: ReproducesRecordedRun is false (conditions 0x%x)", x.name, rp.info.conditions);
    SND_CHECK_MSG(cmp.audioDiffBlocks == 0u, "%s: %u of %u recorded blocks differ (first %lld, last %lld)", x.name,
                  cmp.audioDiffBlocks, cmp.blocks, static_cast<long long>(cmp.firstAudioDiff), static_cast<long long>(cmp.lastAudioDiff));
    SND_CHECK_MSG(cmp.stateDiffBlocks == 0u, "%s: %u states differ (first %lld)", x.name, cmp.stateDiffBlocks,
                  static_cast<long long>(cmp.firstStateDiff));
    float peak = 0.0f;
    for (std::size_t i = rec.all.size() - 10u * rec.blockSamples; i < rec.all.size(); ++i) peak = std::max(peak, std::abs(rec.all[i]));
    SND_CHECK_MSG(peak > 0.01f, "%s: the recorded scene is silent", x.name);
  }
}

// ================================================================================================
// 8. The latency offset through a recording and its replay
// ================================================================================================

SND_TEST(IndepFinalFixesLivelink, TheLatencyOffsetKeepsItsBitsThroughARecordAndAReplay) {
  const std::uint64_t values[] = {0x0000000000000001ull, 0x8000000000000001ull, 0x000FFFFFFFFFFFFFull, 0x800FFFFFFFFFFFFFull,
                                  0x8000000000000000ull, 0x0000000000000000ull, 0x3FF0000000000000ull, 0xBFB999999999999Aull};
  constexpr std::uint32_t kN = 8;
  struct Policy {
    std::uint32_t policy;
    float offsetMs;
  };
  const Policy policies[] = {{SND_LATENCY_POLICY_DEVICE, 40.0f},
                             {SND_LATENCY_POLICY_OFFSET_ONLY, 0.0f},
                             {SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, -10.0f}};
  const bool haveDaz = DazAvailable();
  // D-231: DEVICE gives the player's bits; the other policies the double sum of the row's float (the cell's ms / 1000)
  // and the player's double, added without FTZ / DAZ (volatile: at run time, in the mode set here).
  auto promised = [](const Policy& p, std::uint64_t player) {
    if (p.policy == SND_LATENCY_POLICY_DEVICE) return player;
    const snd::platform::FpControl mode = snd::platform::SetFlushDenormals(false);
    const volatile float ms = p.offsetMs;
    const volatile float seconds = ms / 1000.0f;
    const volatile double b = DoubleOf(player);
    const std::uint64_t sum = Bits(static_cast<double>(seconds) + b);
    snd::platform::RestoreFpControl(mode);
    return sum;
  };
  for (const Policy& p : policies) {
    const std::vector<std::uint8_t> bank =
        SnapBank({{HashId("RowA"), SND_DEVICE_KIND_SPEAKERS, -1, 20.0f, p.policy, p.offsetMs}});
    for (bool daz : {false, true}) {
      if (daz && !haveDaz) continue;
      for (std::uint32_t start = 0; start < 5u; ++start) {  // the value the recording starts with (Output record)
        Recorded rec;
        rec.cfg = Cfg();
        std::vector<std::uint64_t> during;
        const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
        bool recorded = false;
        {
          Fixture f(Hooks::Live, rec.cfg);
          InitRecorded(f, rec, bank);
          Select(f, SND_DEVICE_KIND_SPEAKERS);
          SND_CHECK_EQ(f.sys->SetOutputLatencyOffset(DoubleOf(values[start])), SND_OK);
          StepRec(f, rec);
          for (int n = 0; n < 400 && Transitioning(f); ++n) StepRec(f, rec);
          for (int n = 0; n < 3; ++n) StepRec(f, rec);
          recorded = Record(f, rec, 4u * kN, [&](std::uint32_t i) {
            // The first blocks run with the start value, then every value is set in turn.
            if (i % 4u == 3u) SND_CHECK_EQ(f.sys->SetOutputLatencyOffset(DoubleOf(values[(start + 1u + i / 4u) % kN])), SND_OK);
            const std::uint32_t at = i < 4u ? start : (start + i / 4u) % kN;
            if (i != 0u && i % 4u == 1u) {
              const std::uint64_t got = Bits(State(f).latency_offset_seconds);
              if (p.policy == SND_LATENCY_POLICY_DEVICE) {
                SND_CHECK_MSG(got == values[at], "policy DEVICE, DAZ %d: set %016llx, published %016llx", daz,
                              static_cast<unsigned long long>(values[at]), static_cast<unsigned long long>(got));
              }
              const std::uint64_t want = promised(p, values[at]);
              SND_CHECK_MSG(got == want, "policy %u, row %g ms, DAZ %d: player %016llx, published %016llx, expected %016llx",
                            p.policy, double(p.offsetMs), daz, static_cast<unsigned long long>(values[at]),
                            static_cast<unsigned long long>(got), static_cast<unsigned long long>(want));
              during.push_back(got);
            }
          });
        }
        snd::platform::RestoreFpControl(saved);
        SND_REQUIRE(recorded);
        SND_CHECK_EQ(during.size(), std::size_t{kN});
        const ReplayRun rp = ReplaySnap(rec, bank, daz);
        SND_REQUIRE_EQ(rp.created, SND_OK);
        const Compare cmp = CompareRun(rec, rp, StateRule::ButSwitch);  // compares latency_offset_seconds by its bits
        SND_CHECK_EQ(cmp.blocks, cmp.expected);
        SND_CHECK(cmp.blocks >= 4u * kN);
        SND_CHECK_MSG(cmp.stateDiffBlocks == 0u && cmp.audioDiffBlocks == 0u,
                      "policy %u, DAZ %d, start %016llx: %u states (first %lld) and %u audio blocks differ", p.policy, daz,
                      static_cast<unsigned long long>(values[start]), cmp.stateDiffBlocks,
                      static_cast<long long>(cmp.firstStateDiff), cmp.audioDiffBlocks);
        SND_CHECK(rp.reproduces);
      }
    }
  }
}

// ================================================================================================
// 1. A flipped zero through the live link's edit command
// ================================================================================================

SND_TEST(IndepFinalFixesLivelink, ALiveEditThatFlipsAZeroIsNoSwitch) {
  namespace c = bf::col;
  Recorded r;
  r.cfg = Cfg();
  Fixture f(Hooks::Live, r.cfg);
  SND_REQUIRE_EQ(f.created, SND_OK);
  InitRecorded(f, r, SnapBank({{HashId("RowA"), SND_DEVICE_KIND_SPEAKERS, 0, 0.0f, SND_LATENCY_POLICY_OFFSET_ONLY, 0.0f}}));
  Select(f, SND_DEVICE_KIND_SPEAKERS);
  StepRec(f, r);
  SND_REQUIRE_EQ(State(f).profile, HashId("RowA"));
  auto settle = [&] {
    for (int n = 0; n < 400 && Transitioning(f); ++n) StepRec(f, r);
    SND_CHECK(!Transitioning(f));
  };
  auto edit = [&](std::uint32_t column, float v) {
    SND_CHECK_EQ(EditCell(f, r, HashId("RowA"), column, ll::ValueType::F32, Bits(v)), SND_OK);
  };
  settle();
  edit(c::OPRF_stageAmount, 0.0f);
  settle();
  const std::uint32_t count = State(f).change_count;
  for (std::uint32_t column : {c::OPRF_stageAmount, c::OPRF_transitionMs, c::OPRF_latencyOffsetMs}) {
    for (float v : {-0.0f, 0.0f, -0.0f}) {
      edit(column, v);
      for (int i = 0; i < 2; ++i) {
        SND_CHECK_MSG(State(f).change_count == count && !Transitioning(f), "column %u -> %g: change_count %u (before %u), flags 0x%x",
                      column, double(v), State(f).change_count, count, State(f).flags);
        StepRec(f, r);
      }
    }
  }
  edit(c::OPRF_stageAmount, FloatOf(1u));  // the smallest subnormal is a value
  StepRec(f, r);
  SND_CHECK_EQ(State(f).change_count, count + 1u);
}

// The state after such a write follows the cell, so a recording started then (its start state holds the cell) replays
// with the same state in every block (§9.5: outside a transition everything else agrees; item 21 of the second round).
SND_TEST(IndepFinalFixesLivelink, ARecordingAfterASignOnlyEditReplaysTheSameState) {
  for (float start : {0.0f, -0.0f}) {
    // The bank's value is 1: both zeros below are live edits, so the start state carries the cell.
    const std::vector<std::uint8_t> bank = SnapBank({{HashId("RowA"), SND_DEVICE_KIND_SPEAKERS, 0, 20.0f}});
    Recorded rec;
    rec.cfg = Cfg();
    std::uint32_t written = 0;
    {
      Fixture f(Hooks::Live, rec.cfg);
      SND_REQUIRE_EQ(f.created, SND_OK);
      InitRecorded(f, rec, bank);
      Select(f, SND_DEVICE_KIND_SPEAKERS);
      StepRec(f, rec);
      auto settle = [&] {
        for (int n = 0; n < 400 && Transitioning(f); ++n) StepRec(f, rec);
        for (int n = 0; n < 3; ++n) StepRec(f, rec);
      };
      settle();
      SND_CHECK_EQ(EditCell(f, rec, HashId("RowA"), bf::col::OPRF_stageAmount, ll::ValueType::F32, Bits(start)), SND_OK);
      StepRec(f, rec);
      settle();
      const std::uint32_t count = State(f).change_count;
      written = Bits(-start);
      SND_CHECK_EQ(EditCell(f, rec, HashId("RowA"), bf::col::OPRF_stageAmount, ll::ValueType::F32, written), SND_OK);
      settle();
      SND_CHECK_EQ(State(f).change_count, count);
      SND_CHECK_EQ(Bits(State(f).stage_amount), written);
      SND_REQUIRE(Record(f, rec, 40, [](std::uint32_t) {}));
    }
    const ReplayRun rp = ReplaySnap(rec, bank, false);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    const Compare cmp = CompareRun(rec, rp, StateRule::ButSwitch);  // stage_amount by its bits
    CheckCovered("after a sign-only edit", rec, rp, cmp, 40);
    SND_CHECK_MSG(cmp.stateDiffBlocks == 0u && cmp.audioDiffBlocks == 0u, "written %08x: %u states and %u audio blocks of %u differ",
                  written, cmp.stateDiffBlocks, cmp.audioDiffBlocks, cmp.blocks);
    SND_CHECK(rp.reproduces);
  }
}

// ================================================================================================
// 5. The client's order of answers
// ================================================================================================

namespace {

// A started client whose heartbeat takes no seq during the test, and the game end driven by hand.
struct Pair {
  ll::MemoryLink link;
  s7::RawGame game;
  ll::Client* c = nullptr;
  bool ok = false;
  Pair() {
    if (!link.Init(snd::base::DefaultAllocator(), 1u << 20)) return;
    ll::ClientDesc d = lltest::MemoryClient(link);
    d.autoReconnect = false;
    d.heartbeatMs = 600000;
    d.timeoutMs = 600000;
    if (ll::Client::Create(d, &c) != SND_OK || c->Start() != SND_OK) return;
    if (!game.Accept(link.acceptor(), 20000)) return;
    const s7::RawGame::Frame* h = game.WaitFor(ll::MessageType::Hello, 20000);
    if (h == nullptr) return;
    ll::HelloReply hr{};
    hr.protocolMajor = 1;
    hr.protocolMinor = 2;
    hr.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
    hr.runtimeBuildHash = lltest::kProjectHash;
    hr.sampleRate = 48000;
    hr.blockSize = 256;
    ok = game.Send(ll::MessageType::HelloReply, &hr, sizeof hr, 0, h->header.seq) && c->WaitReady(20000);
  }
  ~Pair() {
    if (c != nullptr) {
      c->Stop();
      ll::Client::Destroy(c);
    }
    game.Close();
  }
  Pair(const Pair&) = delete;
  Pair& operator=(const Pair&) = delete;

  // Sends a state and waits until the client has counted it.
  bool Answer(std::uint32_t tag, std::uint32_t seq) {
    snd_output_profile_state s{};
    s.struct_size = 96;
    s.profile = tag;
    const std::uint64_t before = c->Sequences().outputStates;
    if (!game.Send(ll::MessageType::OutputState, &s, 96, 0, seq)) return false;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (c->Sequences().outputStates == before) {
      if (std::chrono::steady_clock::now() > end) return false;
      game.PumpFor(1);
    }
    return true;
  }
  std::uint32_t Latest(std::uint32_t* seq) {
    snd_output_profile_state s{};
    *seq = 0;
    return c->LatestOutputState(&s, seq) ? s.profile : 0u;
  }
};

}  // namespace

SND_TEST(IndepFinalFixesLivelink, AStateWithASeqNotYetIssuedIsTheOldest) {
  Pair p;
  SND_REQUIRE(p.ok);
  std::uint32_t seq = 0;
  snd_output_profile_state got{};
  const std::uint32_t q1 = p.c->QueryOutput(false);
  SND_REQUIRE(q1 != 0u);
  SND_REQUIRE(p.Answer(1, q1));
  SND_CHECK_EQ(p.Latest(&seq), 1u);
  // The seqs the client would issue next, and some far ahead: none replaces the real answer.
  const std::uint32_t ahead[] = {1u, 2u, 3u, 10u, 0x7FFFFFFFu, 0x80000000u};
  std::uint32_t tag = 100;
  for (std::uint32_t n : ahead) {
    SND_REQUIRE(p.Answer(tag, q1 + n));
    SND_CHECK_MSG(p.Latest(&seq) == 1u && seq == q1, "a state with seq q1 + %u replaced the answer to q1 (state %u, seq %u)", n,
                  p.Latest(&seq), seq);
    ++tag;
  }
  // The next query takes the first of those seqs; it is not answered by what came before it was issued.
  const std::uint32_t q2 = p.c->QueryOutput(false);
  SND_CHECK_EQ(q2, q1 + 1u);  // the premise: nothing else took a seq
  SND_CHECK_MSG(!p.c->WaitOutputState(q2, 100, &got), "WaitOutputState(q2) returned state %u before q2 was answered", got.profile);
  SND_CHECK_EQ(p.Latest(&seq), 1u);
  SND_REQUIRE(p.Answer(2, q2));
  SND_CHECK(p.c->WaitOutputState(q2, 20000, &got));
  SND_CHECK_EQ(got.profile, 2u);
  // Real answers in the wrong order: the later query's stays.
  const std::uint32_t q3 = p.c->QueryOutput(false), q4 = p.c->QueryOutput(false);
  SND_REQUIRE(p.Answer(4, q4));
  SND_REQUIRE(p.Answer(3, q3));
  SND_CHECK_EQ(p.Latest(&seq), 4u);
  SND_CHECK_EQ(seq, q4);
}

// The same while the client holds nothing yet: §9.3 "答えが届いた時点で Client がまだ出していない seq は一番古いとみなす:
// 何も持っていないときだけ持ち ... WaitOutputState の答えにはならない。LatestOutputState では読める".
SND_TEST(IndepFinalFixesLivelink, AStateBeforeAnyAnswerDoesNotAnswerALaterQuery) {
  for (std::uint32_t ahead : {1u, 3u, 0x80000000u}) {
    Pair p;
    SND_REQUIRE(p.ok);
    std::uint32_t seq = 0;
    snd_output_profile_state got{};
    const std::uint32_t q1 = p.c->QueryOutput(false);
    SND_REQUIRE(q1 != 0u);
    SND_REQUIRE(p.Answer(77, q1 + ahead));
    SND_CHECK_EQ(p.Latest(&seq), 77u);  // readable: nothing else is there
    SND_CHECK(!p.c->WaitOutputState(q1, 50, &got));
    // The client issues seqs up to and past the one that state carried.
    std::uint32_t q = q1;
    for (std::uint32_t i = 0; i < 4u; ++i) {
      q = p.c->QueryOutput(false);
      SND_CHECK_EQ(q, q1 + 1u + i);
      SND_CHECK_MSG(!p.c->WaitOutputState(q, 20, &got), "seq q1 + %u: the query q1 + %u counts as answered", ahead, i + 1u);
    }
    SND_REQUIRE(p.Answer(1, q1));
    SND_CHECK_MSG(p.Latest(&seq) == 1u && seq == q1, "seq q1 + %u: the real answer to q1 did not replace it", ahead);
    SND_CHECK(p.c->WaitOutputState(q1, 20000, &got));
    SND_CHECK(!p.c->WaitOutputState(q, 50, &got));
    SND_REQUIRE(p.Answer(5, q));
    SND_CHECK(p.c->WaitOutputState(q, 20000, &got));
    SND_CHECK_EQ(got.profile, 5u);
  }
}

// §9.3: a state whose seq the client had not issued is kept "何も持っていないときだけ" (only while nothing is held). A second
// one does not replace the first; seq 0 is one of them (a client numbers from 1 and returns 0 for "not sent").
SND_TEST(IndepFinalFixesLivelink, OnlyTheFirstUnissuedStateIsKeptAndSeqZeroIsUnissued) {
  for (std::uint32_t first : {5u, 0u}) {  // how far ahead the first one is; 0: its seq is 0
    Pair p;
    SND_REQUIRE(p.ok);
    std::uint32_t seq = 1;
    snd_output_profile_state got{};
    const std::uint32_t q1 = p.c->QueryOutput(false);
    SND_REQUIRE(q1 != 0u);
    const std::uint32_t firstSeq = first == 0u ? 0u : q1 + first;
    SND_REQUIRE(p.Answer(70, firstSeq));
    SND_CHECK_MSG(p.Latest(&seq) == 70u && seq == firstSeq, "the first state (seq %u) is not readable", firstSeq);
    // Older, the same, newer and 0: none replaces it, none is an answer.
    std::uint32_t tag = 71;
    for (std::uint32_t s : {q1 + 4u, q1 + 5u, q1 + 6u, q1 + 1000u, 0u}) {
      SND_REQUIRE(p.Answer(tag, s));
      SND_CHECK_MSG(p.Latest(&seq) == 70u && seq == firstSeq, "a state of the unissued seq %u replaced the one of seq %u (state %u)", s,
                    firstSeq, p.Latest(&seq));
      ++tag;
    }
    SND_CHECK(!p.c->WaitOutputState(q1, 50, &got));
    SND_REQUIRE(p.Answer(1, q1));
    SND_CHECK(p.c->WaitOutputState(q1, 20000, &got));
    SND_CHECK_EQ(got.profile, 1u);
    SND_REQUIRE(p.Answer(99, 0u));  // nor does seq 0 replace a real answer
    SND_CHECK(p.Latest(&seq) == 1u && seq == q1);
  }
}

// The 32-bit seq wraps (0 is skipped). "Latest" is still the order in which the client issued the queries, so an answer to
// a query from before the wrap is an answer, and answers to later queries are the later ones although their seqs are smaller.
SND_TEST(IndepFinalFixesLivelink, AnswersAcrossTheWrapKeepTheOrderOfTheQueries) {
  Pair p;
  SND_REQUIRE(p.ok);
  std::uint32_t seq = 0;
  snd_output_profile_state got{};
  p.c->SetNextSeqForTesting(0xFFFFFFFEu);
  const std::uint32_t a = p.c->QueryOutput(false), b = p.c->QueryOutput(false), c = p.c->QueryOutput(false),
                      d = p.c->QueryOutput(false);
  SND_CHECK_EQ(a, 0xFFFFFFFEu);
  SND_CHECK_EQ(b, 0xFFFFFFFFu);
  SND_CHECK_EQ(c, 1u);  // 0 means "not sent": it is skipped
  SND_CHECK_EQ(d, 2u);
  SND_REQUIRE(p.Answer(1, a));  // issued before the wrap, answered after it
  SND_CHECK(p.c->WaitOutputState(a, 20000, &got));
  SND_CHECK_EQ(got.profile, 1u);
  SND_CHECK(!p.c->WaitOutputState(b, 50, &got));
  SND_CHECK(!p.c->WaitOutputState(c, 50, &got));
  SND_REQUIRE(p.Answer(3, c));
  SND_CHECK(p.Latest(&seq) == 3u && seq == c);
  SND_CHECK(p.c->WaitOutputState(b, 20000, &got));  // a later query's answer
  SND_CHECK_EQ(got.profile, 3u);
  SND_CHECK(!p.c->WaitOutputState(d, 50, &got));
  SND_REQUIRE(p.Answer(2, b));  // the older query's answer comes last: not kept
  SND_CHECK(p.Latest(&seq) == 3u && seq == c);
  SND_REQUIRE(p.Answer(4, d));
  SND_CHECK(p.Latest(&seq) == 4u && seq == d);
}

// §9.3: once every non-zero seq has been issued, "0 でないどの seq も出したもの". The seq the client will issue next was then
// last issued a whole round ago, so a state that carries it is the oldest: it does not replace the answer that is held.
SND_TEST(IndepFinalFixesLivelink, AfterTheWrapTheNextSeqIsTheOldest) {
  Pair p;
  SND_REQUIRE(p.ok);
  std::uint32_t seq = 0;
  snd_output_profile_state got{};
  p.c->SetNextSeqForTesting(0xFFFFFFFFu);
  SND_CHECK_EQ(p.c->QueryOutput(false), 0xFFFFFFFFu);
  const std::uint32_t q = p.c->QueryOutput(false);
  SND_CHECK_EQ(q, 1u);
  SND_REQUIRE(p.Answer(1, q));
  std::uint32_t tag = 50;
  for (std::uint32_t ahead : {1u, 2u, 1000u}) {
    SND_REQUIRE(p.Answer(tag++, q + ahead));
    SND_CHECK_MSG(p.Latest(&seq) == 1u && seq == q, "a state of the seq %u ahead replaced the answer that is held (state %u)", ahead,
                  p.Latest(&seq));
  }
  const std::uint32_t next = p.c->QueryOutput(false);
  SND_CHECK_EQ(next, q + 1u);
  SND_CHECK(!p.c->WaitOutputState(next, 50, &got));
  SND_REQUIRE(p.Answer(2, next));
  SND_CHECK(p.c->WaitOutputState(next, 20000, &got));
  SND_CHECK_EQ(got.profile, 2u);
}

// client.hpp, §9.3: "a state that carries the stored seq again replaces the stored one". Two answers to one query: the
// second is the one that is read, by both calls; an older query's answer after it still changes nothing.
SND_TEST(IndepFinalFixesLivelink, ASecondStateOfTheStoredSeqReplacesTheFirst) {
  for (const bool wrap : {false, true}) {
    Pair p;
    SND_REQUIRE(p.ok);
    if (wrap) p.c->SetNextSeqForTesting(0xFFFFFFFFu);
    std::uint32_t seq = 0;
    snd_output_profile_state got{};
    const std::uint32_t older = p.c->QueryOutput(false), q = p.c->QueryOutput(false);
    SND_REQUIRE(older != 0u && q != 0u);
    SND_CHECK_EQ(q < older, wrap);
    SND_REQUIRE(p.Answer(1, q));
    SND_CHECK(p.Latest(&seq) == 1u && seq == q);
    for (std::uint32_t tag : {2u, 3u}) {
      SND_REQUIRE(p.Answer(tag, q));
      SND_CHECK_MSG(p.Latest(&seq) == tag && seq == q, "state %u of the stored seq did not replace it (state %u, wrap %d)", tag,
                    p.Latest(&seq), wrap);
      got = {};
      SND_CHECK(p.c->WaitOutputState(q, 20000, &got));
      SND_CHECK_EQ(got.profile, tag);
    }
    SND_REQUIRE(p.Answer(9, older));
    SND_CHECK(p.Latest(&seq) == 3u && seq == q);
  }
}

// client.hpp: "0 (what QueryOutput returns when nothing was sent) is no query: false after the timeout", whatever is stored.
SND_TEST(IndepFinalFixesLivelink, WaitingForSeqZeroIsFalse) {
  for (const bool wrap : {false, true}) {
    Pair p;
    SND_REQUIRE(p.ok);
    if (wrap) p.c->SetNextSeqForTesting(0xFFFFFFFFu);
    snd_output_profile_state got{};
    SND_CHECK_MSG(!p.c->WaitOutputState(0u, 20, &got), "seq 0 was answered with nothing stored (wrap %d)", wrap);
    const std::uint32_t a = p.c->QueryOutput(false), b = p.c->QueryOutput(false);
    SND_REQUIRE(a != 0u && b != 0u);
    for (std::uint32_t q : {a, b}) {
      SND_REQUIRE(p.Answer(q == a ? 1u : 2u, q));
      SND_CHECK(p.c->WaitOutputState(q, 20000, &got));  // an issued state is stored
      const auto start = std::chrono::steady_clock::now();
      SND_CHECK_MSG(!p.c->WaitOutputState(0u, 50, &got), "seq 0 was answered by the state of seq %u (wrap %d)", q, wrap);
      SND_CHECK(std::chrono::steady_clock::now() - start >= std::chrono::milliseconds(50));  // "after the timeout"
    }
  }
}

// §9.3: 0 is never issued, and the wrap makes only the non-zero seqs count as issued. The held answer is one to a query from
// before the wrap, so by the numbers alone 0 lies after it.
SND_TEST(IndepFinalFixesLivelink, SeqZeroIsStillUnissuedAfterTheWrap) {
  for (const bool zeroFirst : {false, true}) {
    Pair p;
    SND_REQUIRE(p.ok);
    std::uint32_t seq = 1;
    snd_output_profile_state got{};
    p.c->SetNextSeqForTesting(0xFFFFFFFFu);
    const std::uint32_t before = p.c->QueryOutput(false), after = p.c->QueryOutput(false);
    SND_REQUIRE(before == 0xFFFFFFFFu && after == 1u);
    if (zeroFirst) {  // kept while nothing is stored, but no answer
      SND_REQUIRE(p.Answer(70, 0u));
      SND_CHECK(p.Latest(&seq) == 70u && seq == 0u);
      SND_CHECK_MSG(!p.c->WaitOutputState(before, 50, &got), "a state of seq 0 answered the query %u", before);
    }
    SND_REQUIRE(p.Answer(1, before));
    SND_CHECK(p.Latest(&seq) == 1u && seq == before);
    SND_REQUIRE(p.Answer(71, 0u));
    SND_CHECK_MSG(p.Latest(&seq) == 1u && seq == before, "a state of seq 0 replaced the answer that is held (state %u)",
                  p.Latest(&seq));
    got = {};
    SND_CHECK(p.c->WaitOutputState(before, 20000, &got));
    SND_CHECK_EQ(got.profile, 1u);
    SND_CHECK(!p.c->WaitOutputState(after, 50, &got));
  }
}

// §9.3: a state is an answer when its seq had been issued at its arrival. The last seq before the wrap is issued when its
// query is sent, not when the client takes the next seq.
SND_TEST(IndepFinalFixesLivelink, TheLastSeqIsIssuedAsSoonAsItsQueryIsSent) {
  Pair p;
  SND_REQUIRE(p.ok);
  std::uint32_t seq = 0;
  snd_output_profile_state got{};
  p.c->SetNextSeqForTesting(0xFFFFFFFFu);
  const std::uint32_t q = p.c->QueryOutput(false);
  SND_REQUIRE(q == 0xFFFFFFFFu);
  SND_REQUIRE(p.Answer(1, q));  // before the client sends anything else
  SND_CHECK_MSG(p.c->WaitOutputState(q, 2000, &got), "the answer to the seq 0xFFFFFFFF did not answer its query");
  SND_CHECK_EQ(got.profile, 1u);
  SND_CHECK(p.Latest(&seq) == 1u && seq == q);
}

// ... and it is not issued before: a state that carries it too early, with nothing held, stays readable but never becomes
// the answer to the query that takes the seq afterwards.
SND_TEST(IndepFinalFixesLivelink, TheLastSeqIsNotIssuedBeforeItsQuery) {
  Pair p;
  SND_REQUIRE(p.ok);
  std::uint32_t seq = 0;
  snd_output_profile_state got{};
  p.c->SetNextSeqForTesting(0xFFFFFFFEu);
  SND_REQUIRE(p.c->QueryOutput(false) == 0xFFFFFFFEu);
  SND_REQUIRE(p.Answer(70, 0xFFFFFFFFu));
  SND_CHECK(p.Latest(&seq) == 70u && seq == 0xFFFFFFFFu);
  const std::uint32_t q = p.c->QueryOutput(false);
  SND_REQUIRE(q == 0xFFFFFFFFu);
  SND_CHECK_MSG(!p.c->WaitOutputState(q, 50, &got), "a state from before the query 0xFFFFFFFF answered it");
  SND_REQUIRE(p.Answer(1, q));
  SND_CHECK(p.c->WaitOutputState(q, 20000, &got));
  SND_CHECK_EQ(got.profile, 1u);
}
