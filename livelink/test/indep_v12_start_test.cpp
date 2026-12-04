// Independent tests, protocol 1.2 (WP-10, indep_v12), after the review fixes: the replay's start state.
//   - a recording started inside a profile transition counts as lost state; one started after it replays bit for
//     bit from the first recorded block (livelink-protocol.md §7 述語, §9.5 限界; CONTRACTS.md D-175, D-239);
//   - start cells on OPRF (and a start OutputDevice override, and both) make the replay add the Snap prologue
//     (§9.5 開始時の入力, D-239, replayer.hpp);
//   - an offset-only start state is decided by the offset's bits (-0, subnormals), with the replayer created with
//     FTZ / DAZ off and on (§9.5).
// Expected values come from the documents (leadBlocks = max(1.1 value, 1 + ceil(shortFadeFrames / block)) with
// shortFadeFrames = round(short_fade_ms * rate / 1000)) and from the recorded run, never from the implementation.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "indep_v12_replay_common.hpp"

namespace {

using namespace v12r;
namespace co = bf::col;

// Rows of the transition scenes: SpkRow with its own transition (ms), the rest as DefaultRows().
std::vector<ORow> RowsWithSpkTransition(float ms) {
  std::vector<ORow> rows = DefaultRows();
  for (ORow& o : rows)
    if (o.id == kSpk) o.transitionMs = ms;
  return rows;
}

// SpkRow made to match the UNKNOWN device too (default inputs: no device reported): a live kindMask edit.
void EditSpkToUnknown(Fixture& f, Recorded& r) {
  const snd_output_profile_state s0 = State(f);
  V12_REQUIRE_MSG(s0.profile != kSpk, "test assumption: SpkRow is not selected for the unknown device");
  SND_REQUIRE_EQ(EditCell(f, r, kSpk, co::OPRF_kindMask, ll::ValueType::U32,
                          K(SND_DEVICE_KIND_UNKNOWN) | K(SND_DEVICE_KIND_BUILTIN_SPEAKER)),
                 SND_OK);
}

void ReportDiff(const char* what, const Compare& c) {
  std::printf("%s: audio differs in %u of %u recorded blocks (%lld..%lld), state in %u (first %lld), replay "
              "TRANSITIONING in %u\n",
              what, c.audioDiffBlocks, c.blocks, static_cast<long long>(c.firstAudioDiff),
              static_cast<long long>(c.lastAudioDiff), c.stateDiffBlocks, static_cast<long long>(c.firstStateDiff),
              c.transitioningInReplay);
}

// The replay of a mid-run recording reproduces the recorded run from its first recorded block: every recorded block
// compared, audio bit for bit, state equal except transition_seconds / change_count (§9.5), no TRANSITIONING.
void CheckReproduced(const char* what, const Recorded& rec, const ReplayRun& rp, std::uint32_t played,
                     StateRule rule = StateRule::ButSwitch) {
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK(rp.finished);
  SND_CHECK_MSG(rp.reproduces, "%s: ReproducesRecordedRun false, conditions 0x%x lostState %u", what,
                rp.info.conditions, rp.info.lostState);
  SND_CHECK(rp.bitExact);
  SND_CHECK_EQ(rp.info.lostState, 0u);
  SND_CHECK_EQ(rp.info.conditions & ll::kReplayStateLost, 0u);
  const Compare c = CompareRun(rec, rp, rule);
  CheckCovered(what, rec, rp, c, played);
  ReportDiff(what, c);
  SND_CHECK_MSG(c.audioDiffBlocks == 0u, "%s: audio differs in %u blocks (first %lld)", what, c.audioDiffBlocks,
                static_cast<long long>(c.firstAudioDiff));
  SND_CHECK_MSG(c.stateDiffBlocks == 0u, "%s: state differs in %u blocks (first %lld)", what, c.stateDiffBlocks,
                static_cast<long long>(c.firstStateDiff));
  SND_CHECK_EQ(c.transitioningInReplay, 0u);
}

struct TransitionScene {
  const char* what;
  bool cellTrigger;  // false: a headphones report with the config's 400 ms; true: a live OPRF edit, SpkRow 1000 ms
};
RecordSpec TransitionSpec(const TransitionScene& t) {
  RecordSpec s;
  s.cfg = Cfg(SND_OUTPUT_PROFILE_AUTO, 16u, SND_BINAURAL_QUALITY_PINNA, 400.0f);  // 75 blocks of 256 at 48 kHz
  s.blocks = 120;
  if (t.cellTrigger) {
    s.rows = RowsWithSpkTransition(1000.0f);  // 188 blocks
    s.blocks = 220;
    s.before = [](Fixture& f, Recorded& r) { EditSpkToUnknown(f, r); };
  } else {
    s.before = [](Fixture& f, Recorded& r) {
      SND_REQUIRE_EQ(Headphones(f), SND_OK);
      StepRec(f, r);
    };
  }
  return s;
}

}  // namespace

// §9.5 限界 / §7 述語 / D-239: a recording that starts while the profile is TRANSITIONING counts that switch as lost
// state: RecordBegin::lostState >= 1, kReplayStateLost, ReproducesRecordedRun() false, BitExactExpected() true (two
// replays agree). Only clearly-inside starts are pinned (the boundary block is conservative by the document): the
// state is TRANSITIONING in the two blocks before and the first two recorded blocks.
SND_TEST(IndepV12Start, RecordingInsideATransitionCountsAsLostState) {
  for (const TransitionScene& t : {TransitionScene{"headphones report", false}, TransitionScene{"OPRF edit", true}}) {
    for (std::int32_t after : {2, 10, 40}) {
      RecordSpec s = TransitionSpec(t);
      s.recordAfter = after;
      const Recorded rec = RecordMidRun(s);
      SND_REQUIRE(rec.ok);
    SND_REQUIRE(rec.ok);
      const snd_config host = HostConfigOf(rec);
      const ReplayRun a = Replay(rec, host), b = Replay(rec, host);
      SND_REQUIRE_EQ(a.created, SND_OK);
      const std::uint64_t first = a.info.firstBlock;
      SND_REQUIRE(first >= 2u && first + 2u < rec.states.size());
      for (std::uint64_t k = first - 2u; k < first + 2u; ++k)
        V12_REQUIRE_MSG(Has(rec.states[k], SND_OUTPUT_PROFILE_FLAG_TRANSITIONING),
                        "%s, %d blocks in: test assumption: block %llu is inside the transition", t.what, after,
                        static_cast<unsigned long long>(k));
      char what[96];
      std::snprintf(what, sizeof(what), "%s, recording %d blocks in", t.what, after);
      SND_CHECK_MSG(rec.begin.lostState >= 1u, "%s: Begin.lostState %u", what, rec.begin.lostState);
      SND_CHECK_MSG(a.info.lostState >= 1u, "%s: Info().lostState %u", what, a.info.lostState);
      SND_CHECK_MSG((a.info.conditions & ll::kReplayStateLost) != 0u, "%s: conditions 0x%x", what, a.info.conditions);
      SND_CHECK_MSG(!a.reproduces, "%s: ReproducesRecordedRun true", what);
      SND_CHECK_MSG(a.bitExact, "%s: BitExactExpected false (conditions 0x%x)", what, a.info.conditions);
      SND_CHECK_MSG(a.audio == b.audio, "%s: two replays differ", what);
      const Compare c = CompareRun(rec, a, StateRule::ButSwitch);
      CheckCovered(what, rec, a, c, s.blocks);
      ReportDiff(what, c);
      SND_CHECK(c.audioDiffBlocks > 0u);  // what lostState reports is real
    }
  }
}

// The control: TRANSITIONING clear for 3 blocks before the recording is requested (and so before its first block).
// Nothing is lost and the replay reproduces the recorded run from the first recorded block.
SND_TEST(IndepV12Start, RecordingAfterATransitionReproducesTheRun) {
  for (const TransitionScene& t : {TransitionScene{"headphones report", false}, TransitionScene{"OPRF edit", true}}) {
    RecordSpec s = TransitionSpec(t);
    s.settleBlocks = 3;
    const Recorded rec = RecordMidRun(s);
    SND_REQUIRE(rec.ok);
    const ReplayRun rp = Replay(rec, HostConfigOf(rec));
    SND_REQUIRE_EQ(rp.created, SND_OK);
    const std::uint64_t first = rp.info.firstBlock;
    SND_REQUIRE(first >= 3u && first < rec.states.size());
    for (std::uint64_t k = first - 3u; k < first; ++k)
      V12_REQUIRE_MSG(rec.states[k].struct_size == 96u && !Has(rec.states[k], SND_OUTPUT_PROFILE_FLAG_TRANSITIONING),
                      "%s: test assumption: block %llu is after the transition", t.what,
                      static_cast<unsigned long long>(k));
    SND_REQUIRE(rec.states[first - 3u].change_count >= 1u);  // the transition happened before
    SND_CHECK_EQ(rec.begin.lostState, 0u);
    CheckReproduced(t.what, rec, rp, s.blocks);
  }
}

// §9.5 開始時の入力 (D-239, replayer.hpp): a mid-run recording with default profile inputs whose start state may
// switch the profile by itself — a start Cell on OPRF, a start OutputDevice override, or both — gets the three
// start commands with Snap and leadBlocks = max(1, 1 + ceil(shortFadeFrames / block)); every recorded block then
// matches in audio, and in state except transition_seconds / change_count.
SND_TEST(IndepV12Start, StartStateThatMaySwitchIsSnapped) {
  struct Case {
    const char* what;
    float spkMs;          // SpkRow's transition
    bool cell, override_;
    bool cellOnOtherRow;  // the cell does not change the applied profile (still an OPRF start cell)
  };
  const Case cases[] = {
      {"OPRF cell, 20 ms row", 20.0f, true, false, false},
      {"OPRF cell, 1000 ms row", 1000.0f, true, false, false},
      {"OPRF cell on a row that is not selected", 1000.0f, true, false, true},
      {"OutputDevice override", 1000.0f, false, true, false},
      {"OPRF cell and OutputDevice override", 1000.0f, true, true, false},
  };
  for (const Case& k : cases) {
    RecordSpec s;
    s.rows = RowsWithSpkTransition(k.spkMs);
    s.blocks = 200;
    s.before = [&k](Fixture& f, Recorded& r) {
      if (k.cell && k.cellOnOtherRow) {
        SND_REQUIRE_EQ(EditCell(f, r, kForced, co::OPRF_priority, ll::ValueType::U32, 7u), SND_OK);
      } else if (k.cell && !k.override_) {
        EditSpkToUnknown(f, r);
      } else if (k.cell) {  // with the override SpkRow is selected; the cell changes its stage
        SND_REQUIRE_EQ(EditCell(f, r, kSpk, co::OPRF_stagePreset, ll::ValueType::U32, SND_OUTPUT_STAGE_TELEVISION),
                       SND_OK);
      }
      if (k.override_) OverrideThroughTheLink(f, SpkOverride());
    };
    const Recorded rec = RecordMidRun(s);
    SND_REQUIRE(rec.ok);
    bool found = false;
    const ll::RecordOutput o = OutputOf(rec.bytes, &found);
    SND_REQUIRE(found);
    SND_CHECK_MSG(DefaultInputs(o), "%s: the profile inputs are not the defaults", k.what);
    SND_CHECK_EQ(rec.begin.lostState, 0u);
    const std::uint64_t at = rec.firstArenaBlock;
    SND_REQUIRE(at >= 1u && at - 1u < rec.states.size());
    const snd_output_profile_state& pre = rec.states[at - 1u];
    if (!k.cellOnOtherRow) {
      V12_REQUIRE_MSG(pre.profile == kSpk && pre.change_count >= 1u, "%s: test assumption: SpkRow was switched to (%s)",
                      k.what, Describe(pre).c_str());
    }
    const snd_config host = HostConfigOf(rec);
    const ReplayRun rp = Replay(rec, host);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_CHECK_EQ(rp.info.startCells, k.cell ? rec.cells : 0u);
    if (k.cell) SND_CHECK(rp.info.startCells >= 1u);
    SND_CHECK_EQ(rp.info.startOverrides, k.override_ ? 1u : 0u);
    const std::uint32_t lead = SnapLead(host, rec.blockFrames);  // 1.1 value 1 (a start state exists)
    SND_CHECK_MSG(rp.info.leadBlocks == lead, "%s: leadBlocks %u, expected %u", k.what, rp.info.leadBlocks, lead);
    CheckReproduced(k.what, rec, rp, s.blocks);
  }
}

// §9.5: playerOffsetSeconds is a non-default input when its bits are not +0 (-0 and subnormals included, the same
// on a thread with DAZ). Offset-only mid-run recordings under a row with the DEVICE latency policy (the player offset
// is the whole latency_offset_seconds): the prologue is added and the replay's state equals the recorded one bit for
// bit in every recorded block (latency_offset_seconds included), with the replayer created with DAZ off and on.
SND_TEST(IndepV12Start, OffsetOnlyStartStateByItsBits) {
  const snd::Id kDev = HashId("DeviceRow");
  std::vector<ORow> rows = DefaultRows();
  rows.push_back(ORow{kDev, K(SND_DEVICE_KIND_UNKNOWN), SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE, 0.0f,
                      SND_OUTPUT_STAGE_OFF, 1.0f, -1.0f});
  const bool daz = DazAvailable();
  if (!daz) snd::test::Note("no FTZ / DAZ control on this CPU: the DAZ half is not run");
  const std::uint64_t offsets[] = {
      0x8000000000000000ull,  // -0
      0x0000000000000001ull,  // smallest positive subnormal
      0x8000000000000001ull,  // smallest negative subnormal
      Bits(-0.25),
      Bits(0.25),
  };
  for (std::uint64_t bits : offsets) {
    const double x = DoubleOf(bits);
    RecordSpec s;
    s.rows = rows;
    s.blocks = 40;
    s.before = [x](Fixture& f, Recorded& r) {
      SND_REQUIRE_EQ(f.sys->SetOutputLatencyOffset(x), SND_OK);
      StepRec(f, r);
    };
    const Recorded rec = RecordMidRun(s);
    SND_REQUIRE(rec.ok);
    bool found = false;
    const ll::RecordOutput o = OutputOf(rec.bytes, &found);
    SND_REQUIRE(found);
    SND_CHECK_MSG(Bits(o.playerOffsetSeconds) == bits, "offset 0x%016llx recorded as 0x%016llx",
                  static_cast<unsigned long long>(bits), static_cast<unsigned long long>(Bits(o.playerOffsetSeconds)));
    SND_CHECK(o.modeWord == cmd::OutputModeReserved(o.configMode, 0, 0) && o.manualProfile == 0u && o.device == 0u);
    const snd_output_profile_state& at = rec.states[rec.firstArenaBlock];
    V12_REQUIRE_MSG(at.profile == kDev && at.latency_policy == SND_LATENCY_POLICY_DEVICE,
                    "test assumption: DeviceRow (policy DEVICE) is selected: %s", Describe(at).c_str());
    std::printf("offset 0x%016llx: recorded latency_offset_seconds 0x%016llx\n", static_cast<unsigned long long>(bits),
                static_cast<unsigned long long>(Bits(at.latency_offset_seconds)));
    if (bits == 0x8000000000000000ull)  // -0 stays -0 in the recorded run (else this case could not see a +0 replay)
      SND_REQUIRE_EQ(Bits(at.latency_offset_seconds), bits);
    const snd_config host = HostConfigOf(rec);
    for (bool dazCreate : {false, true}) {
      if (dazCreate && !daz) continue;
      char what[96];
      std::snprintf(what, sizeof(what), "offset 0x%016llx, replayer created with DAZ %s",
                    static_cast<unsigned long long>(bits), dazCreate ? "on" : "off");
      const ReplayRun rp = Replay(rec, host, dazCreate);
      SND_REQUIRE_EQ(rp.created, SND_OK);
      SND_CHECK_EQ(Bits(rp.info.output.playerOffsetSeconds), bits);
      const std::uint32_t lead = SnapLead(host, rec.blockFrames);
      SND_CHECK_MSG(rp.info.leadBlocks == lead, "%s: leadBlocks %u, expected %u", what, rp.info.leadBlocks, lead);
      CheckReproduced(what, rec, rp, s.blocks, StateRule::All);
    }
  }
}
