// Independent tests of the fixes made after the final review (device-adaptive audio), core part.
//
// Written from the decisions and the documents, before the fix or the fixer's tests were read:
//  - core-3 (STATUS.md 5 "最後の差分全体への反証"; D-228; types.h change_count): change_count counts switches of
//    what is applied (bank profile id, resolved fields, effective spatial mode). A live write that only flips
//    the sign of a zero in stageAmount / transitionMs / latencyOffsetMs switches nothing: no count, no
//    TRANSITIONING, no OutputProfile event. A write that changes the value does all three.
//  - livelink-1 (design.md 4.7): "切り替えは、前の切り替えで始まってまだ終わっていないスナップショットのフェードも、
//    今の値からこの切り替えの時間で引き直す（前の長い切り替えのフェードが、最後の切り替えの TRANSITIONING より長く
//    続かない）". After TRANSITIONING clears nothing moves; a re-selection of a settled profile changes no sample.
//  - item 20 (STATUS.md 5 "clang 18 の Release で落ちるテスト"; sonus.h snd_set_output_latency_offset "the state query
//    returns exactly the value set"; types.h latency_offset_seconds "profile offset + player offset"): the
//    published offset does not depend on the compiler, the optimisation level or FTZ / DAZ.
//
// What the documents promise about zeros, and what is therefore checked here:
//  - policy DEVICE: the player's offset with its bits, -0 included;
//  - the other policies: the sum of the profile offset (a float: every float subnormal is a normal double) and
//    the player offset, as the double addition without FTZ / DAZ, rounding to nearest, gives it (D-231): the bits,
//    so also the sign of a zero sum (-0 only when both are -0);
//  - a cell that holds -0: stage_amount is published with the cell's bits, also after a write that only flips the sign
//    (item 21 of the second round, STATUS.md 5: the published state follows the cell; -0 is not normalised).
// The system is driven block by block with the deterministic job system.
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

#include "harness.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/internal/notify.hpp"
#include "snd/platform/cpu.hpp"

using namespace coretest;
using snd::HashId;
namespace P = snd::core::profile;

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace {

constexpr std::uint32_t K(std::uint32_t kind) { return 1u << kind; }
std::uint32_t Bits(float x) { return std::bit_cast<std::uint32_t>(x); }
std::uint64_t Bits(double x) { return std::bit_cast<std::uint64_t>(x); }
float F(std::uint32_t b) { return std::bit_cast<float>(b); }
double D(std::uint64_t b) { return std::bit_cast<double>(b); }
bool IsZeroBits(double x) { return (Bits(x) << 1) == 0u; }

// Runs f with the calling thread's FTZ / DAZ set to `daz`; false when the CPU has no control for it.
template <class Fn>
bool UnderDaz(bool daz, Fn f) {
  if (daz && !snd::platform::GetCpuFeatures().denormalControl) return false;
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
  f();
  snd::platform::RestoreFpControl(saved);
  return true;
}

// Audio-thread side of the rig: OutputProfile events are counted, one live cell write is made at a block end.
struct Tap {
  std::uint32_t events = 0;
  bool pending = false;
  std::uint32_t column = 0, bits = 0;
  std::uint32_t cells = 0;
  snd_result result = SND_ERR_NOT_FOUND;
};

struct Rig {
  // snapshotSlots: the capacity of snapshot slots; 0 = the default.
  explicit Rig(const snd_config& config, std::uint32_t snapshotSlots = 0) : cfg(config) {
    kinds.kinds[static_cast<int>(snd::SourceKind::Sample)] = &sample;
    kinds.kinds[static_cast<int>(snd::SourceKind::Oscillator)] = &osc;
    snd::core::CoreDesc d;
    d.config = &cfg;
    d.allocator = &snd::base::DefaultAllocator();
    d.sources = &kinds;
    d.jobs = &jobs;
    d.bankFileSystem = &fs;
    d.rtWorkerRealtimePriority = false;
    if (snapshotSlots != 0u) d.limits.maxSnapshots = snapshotSlots;
    d.liveTap.user = &tap;
    d.liveTap.event = [](void* u, const snd::notify::EventRecord& r) noexcept {
      if (r.type == static_cast<std::uint16_t>(snd::notify::EventType::OutputProfile)) ++static_cast<Tap*>(u)->events;
    };
    d.liveTap.block = [](void* u, snd::core::System& s) noexcept {
      Tap& t = *static_cast<Tap*>(u);
      if (!t.pending) return;
      t.pending = false;
      snd::core::LiveCell cell[4];
      t.cells = s.LiveFindCells(HashId("Row"), bf::chunk::OPRF, 0, cell, 4);
      std::uint64_t previous = 0;
      if (t.cells == 1u) t.result = s.LiveWriteCell(cell[0], bf::chunk::OPRF, t.column, t.bits, &previous, true);
    };
    created = snd::core::System::Create(d, &sys);
    if (sys != nullptr) out.resize(std::size_t{sys->BlockFrames()} * sys->OutputChannels());
  }
  ~Rig() { snd::core::System::Destroy(sys); }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;

  void Step() {
    sys->Update();
    sys->RenderBlock(out.data());
    all.insert(all.end(), out.begin(), out.end());
  }
  void Steps(std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) Step();
  }
  snd_bank_handle Load(const char* path, const std::vector<std::uint8_t>& bytes) {
    fs.AddFile(path, bytes);
    const snd_bank_handle h = sys->LoadBankAsync(path);
    for (int i = 0; i < 64 && sys->GetBankState(h) != SND_BANK_STATE_LOADED; ++i) Step();
    SND_CHECK_EQ(sys->GetBankState(h), SND_BANK_STATE_LOADED);
    Step();
    return h;
  }
  snd_output_profile_state S() const {
    snd_output_profile_state s;
    std::memset(&s, 0xA5, sizeof s);
    SND_CHECK_EQ(sys->GetOutputProfileState(&s), SND_OK);
    return s;
  }
  bool Transitioning() const { return (S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u; }
  void Dev(std::uint32_t kind) {
    SND_CHECK_EQ(sys->SetOutputDevice(P::DeviceInput{kind, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2}),
                 SND_OK);
  }
  // Blocks rendered until TRANSITIONING is clear; -1 after `limit` blocks.
  int Settle(int limit = 4000) {
    for (int i = 0; i < limit; ++i) {
      if (!Transitioning()) return i;
      Step();
    }
    return -1;
  }
  // The write is made at the end of one block and seen by the selection of the next one.
  void Write(std::uint32_t column, float v) {
    tap.pending = true;
    tap.column = column;
    tap.bits = Bits(v);
    tap.result = SND_ERR_NOT_FOUND;
    Step();
    SND_CHECK_EQ(tap.cells, 1u);
    SND_CHECK_EQ(tap.result, SND_OK);
    Step();
  }
  std::uint32_t Block() const { return sys->BlockFrames(); }
  std::uint32_t Ch() const { return sys->OutputChannels(); }

  snd_config cfg;
  Tap tap;
  snd::mock::MemoryFileSystem fs;
  snd::mock::DeterministicJobSystem jobs;
  TestSampleKind sample;
  TestOscKind osc;
  snd::source::SourceKindSet kinds{};
  snd::core::System* sys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
  std::vector<float> out, all;
};

snd_config Cfg() {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  c.livelink.enabled = 1;  // dev banks get their override layer
  return c;
}

// A dev bank with one OPRF row "Row" for headphones: OFFSET_ONLY, TELEVISION, the three floats given.
std::vector<std::uint8_t> RowBank(float amount, float transitionMs, float offsetMs) {
  namespace c = bf::col;
  bt::TableBuilder t(bf::chunk::OPRF);
  const std::uint32_t i = t.AddRow();
  t.U32(c::OPRF_id, i, HashId("Row"));
  t.U32(c::OPRF_kindMask, i, K(SND_DEVICE_KIND_HEADPHONES));
  t.U32(c::OPRF_spatialMode, i, SND_SPATIAL_MODE_PAN);
  t.U32(c::OPRF_latencyPolicy, i, SND_LATENCY_POLICY_OFFSET_ONLY);
  t.F32(c::OPRF_latencyOffsetMs, i, offsetMs);
  t.U32(c::OPRF_stagePreset, i, SND_OUTPUT_STAGE_TELEVISION);
  t.F32(c::OPRF_stageAmount, i, amount);
  t.F32(c::OPRF_transitionMs, i, transitionMs);
  bt::BankWriter w;
  w.AddTable(t);
  bt::BankHeaderInfo hi;
  hi.bankId = HashId("RowBank");
  hi.flags |= bf::kFileDevBuild;
  return w.Finish(hi);
}

// Three buses, one constant source on each (distinct levels), one snapshot per bus. The master output is the sum of
// the three, so a change of any snapshot's level changes every sample.
constexpr float kLevel[3] = {0.0625f, 0.125f, 0.25f};
constexpr float kSnapDb[3] = {-12.0f, -9.0f, -6.0f};
const snd::Id kSnap[3] = {HashId("S1"), HashId("S2"), HashId("S3")};
const char* const kEvents[3] = {"dc1", "dc2", "dc3"};

TestBank SceneBank(std::uint32_t snapshots = 3) {
  TestBank b;
  for (std::uint32_t i = 0; i < 3; ++i) {
    b.buses.push_back(TBus{kSnap[i] ^ 0x55u, 3u, 0, 0, 0.0f, {}, {}});
    b.assets.push_back(TAsset{HashId(kEvents[i]) ^ 0x77u, 1, 48000, std::vector<float>(48000, kLevel[i]), 0, 48000});
  }
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  for (std::uint32_t i = 0; i < 3; ++i) {
    TEvent e = SimpleEvent(kEvents[i], i);
    e.bus = i;
    e.tracks[0].clips[0].loopCount = 0;
    b.events.push_back(e);
    if (i < snapshots) b.snapshots.push_back(TSnapshot{kSnap[i], {{0u, i, 0u, kSnapDb[i]}}});
  }
  return b;
}

// A profile row on its own device kind; everything but the snapshot and the time is neutral.
struct Prof {
  std::uint32_t kind;
  int snap;  // index into kSnap, -1 = none
  float seconds;
};

P::Candidate RowOf(const Prof& p, std::uint32_t index) {
  P::Candidate c;
  c.id = 1000u + index;
  c.kindMask = K(p.kind);
  c.row = index;
  c.fields.spatial = SND_SPATIAL_MODE_PAN;
  c.fields.latency = SND_LATENCY_POLICY_DEVICE;
  c.fields.stage = SND_OUTPUT_STAGE_OFF;
  c.fields.snapshot = p.snap < 0 ? 0u : kSnap[p.snap];
  c.fields.transitionSeconds = p.seconds;
  return c;
}

// A chain: profs[0] is settled first; then profs[order[i]] is selected gap[i] blocks after the previous one.
struct Chain {
  const char* name;
  std::vector<Prof> profs;
  std::vector<std::uint32_t> order;
  std::vector<std::uint32_t> gap;
};

float ExpectedRatio(int snap) {
  double sum = 0.0, all = 0.0;
  for (int i = 0; i < 3; ++i) {
    all += double(kLevel[i]);
    sum += double(kLevel[i]) * (i == snap ? std::pow(10.0, double(kSnapDb[i]) / 20.0) : 1.0);
  }
  return static_cast<float>(sum / all);
}

// The gain of a block is reached at its end from the previous block's: the level may still move in the block after
// the one that clears the flag. Two blocks are left out for that (the old fades went on for hundreds).
constexpr std::uint32_t kGrace = 2;

void RunChainWith(const Chain& c, std::uint32_t snapshotSlots) {
  Rig r(Cfg(), snapshotSlots);
  SND_REQUIRE_EQ(r.created, SND_OK);
  std::vector<P::Candidate> rows;
  for (std::uint32_t i = 0; i < c.profs.size(); ++i) rows.push_back(RowOf(c.profs[i], i));
  r.Load("scene", SceneBank().Build(HashId("Scene")));
  for (const char* e : kEvents) r.sys->Play(HashId(e), snd_emitter_handle{0}, nullptr);
  r.Steps(20);
  const float plain = r.out[r.out.size() - 2u];
  INDEP_REQUIRE_MSG(plain > 0.05f, "%s: the scene does not play (%g)", c.name, double(plain));
  r.sys->SetOutputProfileRowsForTesting(rows.data(), static_cast<std::uint32_t>(rows.size()));
  r.Dev(c.profs[0].kind);
  r.Steps(3);
  INDEP_REQUIRE_MSG(r.S().profile == rows[0].id, "%s: the first profile is not selected", c.name);
  SND_REQUIRE(r.Settle() >= 0);
  r.Steps(4);
  for (std::size_t i = 0; i < c.order.size(); ++i) {
    if (i != 0u) {
      r.Steps(c.gap[i]);
      INDEP_REQUIRE_MSG(r.Transitioning(), "%s: switch %zu is not inside the previous transition", c.name, i);
    }
    r.Dev(c.profs[c.order[i]].kind);
    r.Step();
    INDEP_REQUIRE_MSG(r.S().profile == rows[c.order[i]].id, "%s: switch %zu did not select its profile", c.name, i);
  }
  const Prof& last = c.profs[c.order.back()];
  const int took = r.Settle();
  // The flag is up for the last switch's time (at least the shortest fade), not an older one's.
  const int most = static_cast<int>(std::ceil(double(last.seconds) * 48000.0 / double(r.Block()))) + 2;
  SND_CHECK_MSG(took >= 0 && took <= most, "%s: TRANSITIONING clear after %d blocks, the last switch takes %d at most",
                c.name, took, most);
  r.Steps(kGrace);
  const std::size_t from = r.all.size();
  r.Steps(600);  // longer than every transition of the chains
  std::size_t changed = 0;
  for (std::size_t i = from; i < r.all.size(); ++i) changed += Bits(r.all[i]) != Bits(r.all[from + i % r.Ch()]) ? 1u : 0u;
  SND_CHECK_MSG(changed == 0u, "%s: %zu of %zu samples changed after TRANSITIONING cleared (level %.9g -> %.9g)", c.name,
                changed, r.all.size() - from, double(r.all[from]), double(r.all.back()));
  const float want = plain * ExpectedRatio(last.snap);
  SND_CHECK_MSG(std::fabs(r.all[from] - want) < 1e-4f * plain, "%s: level %.9g after the last switch, expected %.9g",
                c.name, double(r.all[from]), double(want));
}

// With the default capacity, and with exactly as many slots as the scene has snapshots: S3 is then in the last slot.
void RunChain(const Chain& c) {
  RunChainWith(c, 0u);
  RunChainWith(c, 3u);
}

constexpr std::uint32_t kKinds[6] = {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_KIND_SPDIF,
                                     SND_DEVICE_KIND_NETWORK,  SND_DEVICE_KIND_CAR_AUDIO, SND_DEVICE_KIND_EXTERNAL_DAC};

}  // namespace

// ================================================================================================
// 1. A live write that only flips the sign of a zero (core-3)
// ================================================================================================

SND_TEST(IndepFinalFixesCore, SignOfAZeroIsNoSwitchAndAValueChangeIsOne) {
  namespace c = bf::col;
  struct Column {
    const char* name;
    std::uint32_t column;
    float other;  // another value of the column (not zero in seconds either)
  };
  const Column columns[] = {{"stageAmount", c::OPRF_stageAmount, 0.5f},
                            {"transitionMs", c::OPRF_transitionMs, 40.0f},
                            {"latencyOffsetMs", c::OPRF_latencyOffsetMs, -3.0f}};
  for (bool daz : {false, true}) {
    const bool ran = UnderDaz(daz, [&] {
      for (const Column& col : columns) {
        for (std::uint32_t start : {0x00000000u, 0x80000000u}) {
          Rig r(Cfg());
          SND_REQUIRE_EQ(r.created, SND_OK);
          r.Load("rows", RowBank(F(start), F(start), F(start)));
          r.Dev(SND_DEVICE_KIND_HEADPHONES);
          r.Steps(2);
          INDEP_REQUIRE_MSG(r.S().profile == HashId("Row"), "the row is not selected");
          SND_REQUIRE(r.Settle() >= 0);
          std::uint32_t count = r.S().change_count, events = r.tap.events;
          SND_CHECK(events >= 1u);  // the hook sees the events of real switches
          // -0 <-> +0, several times: nothing is switched.
          for (int i = 0; i < 4; ++i) {
            const float v = F(i % 2 == 0 ? start ^ 0x80000000u : start);
            r.Write(col.column, v);
            const snd_output_profile_state s = r.S();
            SND_CHECK_MSG(s.change_count == count, "%s flip %d (DAZ %d): change_count %u, before %u", col.name, i, daz,
                          s.change_count, count);
            SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u, "%s flip %d (DAZ %d): TRANSITIONING",
                          col.name, i, daz);
            SND_CHECK_MSG(r.tap.events == events, "%s flip %d (DAZ %d): %u OutputProfile events", col.name, i, daz,
                          r.tap.events - events);
            SND_CHECK_MSG(s.stage_amount == 0.0f && IsZeroBits(s.latency_offset_seconds),
                          "%s flip %d: amount %g offset %g", col.name, i, double(s.stage_amount), s.latency_offset_seconds);
          }
          // To another value and back to a zero: one switch each, with its flag and event.
          for (float v : {col.other, 0.0f, col.other, -0.0f}) {
            r.Write(col.column, v);
            const snd_output_profile_state s = r.S();
            SND_CHECK_MSG(s.change_count == count + 1u, "%s -> %g (DAZ %d): change_count %u, before %u", col.name,
                          double(v), daz, s.change_count, count);
            SND_CHECK_MSG(r.tap.events == events + 1u, "%s -> %g (DAZ %d): %u events", col.name, double(v), daz,
                          r.tap.events - events);
            count = s.change_count;
            events = r.tap.events;
            SND_REQUIRE(r.Settle() >= 0);
          }
        }
      }
    });
    if (!ran) snd::test::Note("no denormal control on this CPU: the DAZ half is not run");
  }
}

// "To or from a subnormal": stageAmount is applied as it is written, so every step below changes what is applied.
// (The two ms columns are divided by 1000 in the audio thread's mode, where a subnormal quotient is 0
// (output_profile_editor.hpp "Resolve"); the smallest values that differ after it are used for the offset.)
SND_TEST(IndepFinalFixesCore, SubnormalsAreValuesNotZeros) {
  namespace c = bf::col;
  const bool ran = UnderDaz(true, [&] {
    for (bool daz : {false, true}) {
      snd::platform::SetFlushDenormals(daz);
      Rig r(Cfg());
      SND_REQUIRE_EQ(r.created, SND_OK);
      r.Load("rows", RowBank(0.0f, 20.0f, 0.0f));
      r.Dev(SND_DEVICE_KIND_HEADPHONES);
      r.Steps(2);
      INDEP_REQUIRE_MSG(r.S().profile == HashId("Row"), "the row is not selected");
      SND_REQUIRE(r.Settle() >= 0);
      std::uint32_t count = r.S().change_count, events = r.tap.events;
      for (std::uint32_t bits : {0x00000001u, 0x00000002u, 0x007FFFFFu, 0x00000000u, 0x007FFFFFu, 0x80000000u, 0x00000001u,
                                 0x00800000u}) {
        r.Write(c::OPRF_stageAmount, F(bits));
        const snd_output_profile_state s = r.S();
        SND_CHECK_MSG(s.change_count == count + 1u && r.tap.events == events + 1u,
                      "stageAmount bits %08x (DAZ %d): change_count +%u, events +%u", bits, daz, s.change_count - count,
                      r.tap.events - events);
        SND_CHECK_MSG((bits << 1) == 0u ? (Bits(s.stage_amount) << 1) == 0u : Bits(s.stage_amount) == bits,
                      "stageAmount bits %08x (DAZ %d): published %08x", bits, daz, Bits(s.stage_amount));
        count = s.change_count;
        events = r.tap.events;
        SND_REQUIRE(r.Settle() >= 0);
      }
      for (float ms : {1e-34f, 0.0f, -1e-34f, -0.0f}) {  // normal after the division by 1000 (1e-37 > FLT_MIN)
        r.Write(c::OPRF_latencyOffsetMs, ms);
        const snd_output_profile_state s = r.S();
        SND_CHECK_MSG(s.change_count == count + 1u && r.tap.events == events + 1u,
                      "latencyOffsetMs %g (DAZ %d): change_count +%u, events +%u", double(ms), daz, s.change_count - count,
                      r.tap.events - events);
        count = s.change_count;
        events = r.tap.events;
        SND_REQUIRE(r.Settle() >= 0);
      }
    }
  });
  if (!ran) snd::test::Note("no denormal control on this CPU: not run");
}

// The same magnitude with the other sign is another value: a switch each time (D-228: a change of the resolved fields).
// transitionMs below 0 means "not authored" (bank-format.md): the create-time setting is used instead of the row's time.
SND_TEST(IndepFinalFixesCore, TheSameMagnitudeWithTheOtherSignIsASwitch) {
  namespace c = bf::col;
  struct Case {
    const char* name;
    std::uint32_t column;
    float first, second;
    float transitionMs, offsetMs;  // of the bank's row (its column holds `first`)
  };
  const Case cases[] = {{"latencyOffsetMs", c::OPRF_latencyOffsetMs, 3.0f, -3.0f, 20.0f, 3.0f},
                        {"transitionMs", c::OPRF_transitionMs, 1000.0f, -1.0f, 1000.0f, 0.0f}};
  for (const Case& x : cases) {
    snd_config cfg = Cfg();
    cfg.output_profile_transition_ms = 100.0f;
    Rig r(cfg);
    SND_REQUIRE_EQ(r.created, SND_OK);
    r.Load("rows", RowBank(0.5f, x.transitionMs, x.offsetMs));
    r.Dev(SND_DEVICE_KIND_HEADPHONES);
    r.Steps(2);
    INDEP_REQUIRE_MSG(r.S().profile == HashId("Row"), "the row is not selected");
    SND_REQUIRE(r.Settle() >= 0);
    std::uint32_t count = r.S().change_count, events = r.tap.events;
    for (float v : {x.second, x.first, x.second}) {
      r.Write(x.column, v);
      const snd_output_profile_state s = r.S();
      SND_CHECK_MSG(s.change_count == count + 1u && r.tap.events == events + 1u, "%s -> %g: change_count +%u, events +%u", x.name,
                    double(v), s.change_count - count, r.tap.events - events);
      SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u, "%s -> %g: no TRANSITIONING", x.name, double(v));
      if (x.column == c::OPRF_latencyOffsetMs) {
        SND_CHECK_NEAR(s.latency_offset_seconds, double(v) / 1000.0, 1e-9);
      } else {
        SND_CHECK_NEAR(double(s.transition_seconds), v < 0.0f ? 0.1 : 1.0, 1e-6);
      }
      count = s.change_count;
      events = r.tap.events;
      SND_REQUIRE(r.Settle() >= 0);
    }
  }
}

// The published stage_amount has the bits of the cell after a write that only flips its sign, in both directions, and
// that write is still no switch (item 21: a recording started afterwards holds the cell, so its replay must agree).
SND_TEST(IndepFinalFixesCore, ASignOnlyWriteIsPublishedWithTheBitsOfTheCell) {
  for (bool daz : {false, true}) {
    const bool ran = UnderDaz(daz, [&] {
      for (std::uint32_t start : {0x00000000u, 0x80000000u}) {
        Rig r(Cfg());
        SND_REQUIRE_EQ(r.created, SND_OK);
        r.Load("rows", RowBank(F(start), 20.0f, 0.0f));
        r.Dev(SND_DEVICE_KIND_HEADPHONES);
        r.Steps(2);
        INDEP_REQUIRE_MSG(r.S().profile == HashId("Row"), "the row is not selected");
        SND_REQUIRE(r.Settle() >= 0);
        SND_CHECK_EQ(Bits(r.S().stage_amount), start);
        const std::uint32_t count = r.S().change_count, events = r.tap.events;
        for (std::uint32_t bits : {start ^ 0x80000000u, start, start ^ 0x80000000u}) {
          r.Write(bf::col::OPRF_stageAmount, F(bits));
          const snd_output_profile_state s = r.S();
          SND_CHECK_MSG(Bits(s.stage_amount) == bits, "the cell holds %08x, published %08x (DAZ %d)", bits, Bits(s.stage_amount), daz);
          SND_CHECK_EQ(s.change_count, count);
          SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
          SND_CHECK_EQ(r.tap.events, events);
        }
      }
    });
    if (!ran) snd::test::Note("no denormal control on this CPU: the DAZ half is not run");
  }
}

// A flip in the middle of a running switch does not restart it: the audio and the flag are those of a run without it.
SND_TEST(IndepFinalFixesCore, SignFlipInsideATransitionChangesNothing) {
  auto run = [](bool flip, std::vector<float>* audio, std::vector<std::uint32_t>* flags) {
    Rig r(Cfg());
    SND_REQUIRE_EQ(r.created, SND_OK);
    r.Load("scene", SceneBank().Build(HashId("Scene")));
    r.Load("rows", RowBank(1.0f, 200.0f, 0.0f));
    for (const char* e : kEvents) r.sys->Play(HashId(e), snd_emitter_handle{0}, nullptr);
    r.Steps(10);
    r.Dev(SND_DEVICE_KIND_HEADPHONES);
    r.Steps(5);
    SND_CHECK(r.Transitioning());
    r.Write(bf::col::OPRF_latencyOffsetMs, flip ? -0.0f : 0.0f);
    for (int i = 0; i < 80; ++i) {
      r.Step();
      flags->push_back(r.S().flags);
    }
    SND_CHECK_EQ(r.S().change_count, 1u);
    *audio = r.all;
  };
  std::vector<float> a, b;
  std::vector<std::uint32_t> fa, fb;
  run(false, &a, &fa);
  run(true, &b, &fb);
  SND_REQUIRE(!a.empty() && a.size() == b.size());
  SND_CHECK_EQ(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)), 0);
  SND_CHECK(fa == fb);
}

// ================================================================================================
// 3. Snapshot fades end with TRANSITIONING (livelink-1)
// ================================================================================================

SND_TEST(IndepFinalFixesCore, NamedChainsSettleWithTheLastSwitch) {
  const float kLong = 1.0f, kShort = 0.02f;
  const std::uint32_t* k = kKinds;
  const Chain chains[] = {
      {"A(S1) -> B(none, long) -> C(none, short)", {{k[0], 0, kShort}, {k[1], -1, kLong}, {k[2], -1, kShort}}, {1, 2}, {0, 40}},
      {"X(none) -> B(S1, long) -> A(S1, short)", {{k[0], -1, kShort}, {k[1], 0, kLong}, {k[2], 0, kShort}}, {1, 2}, {0, 40}},
      {"A(S1) -> B(S2, long) -> C(S3, long) -> D(none, short)",
       {{k[0], 0, kShort}, {k[1], 1, kLong}, {k[2], 2, 0.8f}, {k[3], -1, kShort}}, {1, 2, 3}, {0, 30, 30}},
      {"A(S1) -> B(S2, long) -> back to A(S1, short)", {{k[0], 0, kShort}, {k[1], 1, kLong}}, {1, 0}, {0, 50}},
      {"X -> S1 long -> S2 long -> S1 long -> X long -> S2 short (slots reused)",
       {{k[0], -1, kLong}, {k[1], 0, kLong}, {k[2], 1, kLong}, {k[3], 1, kShort}}, {1, 2, 1, 0, 3}, {0, 20, 25, 30, 35}},
      {"A(S1) -> S2 long -> S3 long -> S1 at the shortest fade",
       {{k[0], 0, 0.0f}, {k[1], 1, kLong}, {k[2], 2, kLong}}, {1, 2, 0}, {0, 3, 3}},
      {"A(S1) -> S2 long -> S3 short (ends on the last slot)",
       {{k[0], 0, kShort}, {k[1], 1, kLong}, {k[2], 2, kShort}}, {1, 2}, {0, 40}},
      {"A(S3) -> none long -> S1 short (leaves the last slot)",
       {{k[0], 2, kShort}, {k[1], -1, kLong}, {k[2], 0, kShort}}, {1, 2}, {0, 40}},
  };
  for (const Chain& c : chains) RunChain(c);
}

// Random chains: 3 to 7 switches, each inside the previous transition, the last one short.
SND_TEST(IndepFinalFixesCore, RandomChainsSettleWithTheLastSwitch) {
  std::uint32_t seed = 20261223u;
  auto below = [&seed](std::uint32_t n) {
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 12) % n;
  };
  for (int run = 0; run < 16; ++run) {
    Chain c;
    c.name = "random chain";
    for (std::uint32_t i = 0; i < 5; ++i) c.profs.push_back({kKinds[i], static_cast<int>(below(4)) - 1, 0.4f + 0.1f * float(below(12))});
    c.profs.push_back({kKinds[5], static_cast<int>(below(4)) - 1, 0.01f * float(1u + below(5))});
    std::uint32_t at = 0;
    const std::uint32_t n = 2u + below(5);
    for (std::uint32_t i = 0; i < n; ++i) {
      at = (at + 1u + below(4)) % 5u;  // another of the five long ones
      c.order.push_back(at);
      c.gap.push_back(1u + below(40));
    }
    c.order.push_back(5);
    c.gap.push_back(1u + below(40));
    RunChain(c);
  }
}

// A slot whose bank goes away in the middle of its fade and is taken by another bank's snapshot. snapshotSlots
// as for Rig: the two snapshots are never loaded together, so with one slot they share the last one.
void RunFreedSlot(std::uint32_t snapshotSlots) {
  Rig r(Cfg(), snapshotSlots);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Load("scene", SceneBank(0).Build(HashId("Scene")));
  auto snapBank = [](int i) {
    TestBank b = SceneBank(0);
    b.events.clear();
    b.assets.clear();
    b.snapshots.push_back(TSnapshot{kSnap[i], {{0u, static_cast<std::uint32_t>(i), 0u, kSnapDb[i]}}});
    return b;
  };
  const snd_bank_handle first = r.Load("one", snapBank(0).Build(HashId("One")));
  for (const char* e : kEvents) r.sys->Play(HashId(e), snd_emitter_handle{0}, nullptr);
  r.Steps(20);
  const float plain = r.out[0];
  const P::Candidate rows[] = {RowOf({kKinds[0], 0, 0.02f}, 0), RowOf({kKinds[1], -1, 1.0f}, 1), RowOf({kKinds[2], 1, 1.0f}, 2),
                               RowOf({kKinds[3], -1, 0.02f}, 3)};
  r.sys->SetOutputProfileRowsForTesting(rows, 4);
  r.Dev(kKinds[0]);
  r.Steps(2);
  SND_REQUIRE(r.Settle() >= 0);
  r.Steps(4);
  SND_CHECK_NEAR(r.out[0], plain * ExpectedRatio(0), 1e-4f * plain);
  r.Dev(kKinds[1]);  // S1 fades out over 1 s ...
  r.Steps(30);
  SND_CHECK_EQ(r.sys->UnloadBank(first, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);  // ... and goes away with its bank
  for (int i = 0; i < 200 && r.sys->GetBankState(first) == SND_BANK_STATE_UNLOADING; ++i) r.Step();
  r.Load("two", snapBank(1).Build(HashId("Two")));
  // design.md 4.7: S2 has the slot, no profile selects it yet, so its weight is 0 (the fade of S1 would still run here).
  SND_CHECK(r.Transitioning());
  for (std::size_t f = 0; f < r.Block(); f += r.Block() - 1u) {
    SND_CHECK_MSG(std::fabs(r.out[f * r.Ch()] - plain) < 1e-4f * plain,
                  "%u slots, frame %zu: level %.9g after the slot was taken again, plain %.9g", snapshotSlots, f,
                  double(r.out[f * r.Ch()]), double(plain));
  }
  r.Dev(kKinds[2]);  // S2 fades in over 1 s
  r.Steps(30);
  SND_CHECK(r.Transitioning());
  SND_CHECK(r.out[0] < plain * 0.9999f);
  r.Dev(kKinds[3]);  // none, short
  r.Step();
  SND_REQUIRE(r.Settle() >= 0);
  r.Steps(kGrace);
  const std::size_t from = r.all.size();
  r.Steps(400);
  std::size_t changed = 0;
  for (std::size_t i = from; i < r.all.size(); ++i) changed += Bits(r.all[i]) != Bits(r.all[from]) ? 1u : 0u;
  SND_CHECK_MSG(changed == 0u, "%zu samples changed after TRANSITIONING cleared", changed);
  SND_CHECK_NEAR(r.all[from], plain, 1e-4f * plain);
}

SND_TEST(IndepFinalFixesCore, SlotFreedDuringAFadeAndTakenAgain) {
  RunFreedSlot(0);  // the default capacity
  RunFreedSlot(1);  // the slot is the last one
}

// A fade that is re-timed starts from the current value. Two checks:
//  - the step per frame. It is coarse: a jump is spread over one block, so the bound catches only a jump of more than
//    about 7.5 % of the plain level (a fade that restarts at its old target is only just above it);
//  - the level at the start of each block after the second switch, which is what pins the start value (design.md 4.7).
SND_TEST(IndepFinalFixesCore, RetimedFadesStartFromTheCurrentValue) {
  Rig r(Cfg());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Load("scene", SceneBank().Build(HashId("Scene")));
  for (const char* e : kEvents) r.sys->Play(HashId(e), snd_emitter_handle{0}, nullptr);
  r.Steps(20);
  const float plain = r.out[0];
  const P::Candidate rows[] = {RowOf({kKinds[0], 0, 0.02f}, 0), RowOf({kKinds[1], 2, 1.0f}, 1), RowOf({kKinds[2], 1, 0.2f}, 2)};
  r.sys->SetOutputProfileRowsForTesting(rows, 3);
  r.Dev(kKinds[0]);
  r.Steps(2);
  SND_REQUIRE(r.Settle() >= 0);
  r.Steps(4);
  const std::size_t from = r.all.size();
  r.Dev(kKinds[1]);
  r.Steps(60);
  r.Dev(kKinds[2]);
  r.Steps(120);
  SND_CHECK(!r.Transitioning());
  float most = 0.0f;
  for (std::size_t i = from + r.Ch(); i < r.all.size(); i += r.Ch()) most = std::max(most, std::fabs(r.all[i] - r.all[i - r.Ch()]));
  // 0.2 s = 9600 frames. Linear in dB, the slope is steepest at the loud end: at most ln(10)/20 * 12 dB = 1.4 times
  // the plain level over the time; twice that is allowed for the per-block interpolation.
  const float bound = 2.0f * 1.4f * plain / 9600.0f;
  SND_CHECK_MSG(most <= bound, "largest step %.3g, bound %.3g", double(most), double(bound));
  // design.md 4.7: the weights move linearly over the switch's time from their current value and multiply the dB value.
  // 60 blocks into the 1 s switch S1 has the weight 1 - p and S3 the weight p; from there the 0.2 s switch takes both to
  // 0 and S2 to 1. S1 is then neither the old nor the new snapshot. The tolerance, 1e-4 of the plain level (0.0009 dB),
  // is far above float rounding of the mix and below a start 0.5 % of the way to the old target.
  const double p = 60.0 * double(r.Block()) / 48000.0;
  const std::size_t second = from + std::size_t{60} * r.Block() * r.Ch();
  for (std::uint32_t k = 0; k < 12; ++k) {
    const double q = double(k) * double(r.Block()) / 9600.0;
    const double weight[3] = {(1.0 - p) * (1.0 - q), q, p * (1.0 - q)};
    double sum = 0.0, all = 0.0;
    for (int i = 0; i < 3; ++i) {
      all += double(kLevel[i]);
      sum += double(kLevel[i]) * std::pow(10.0, double(kSnapDb[i]) * weight[i] / 20.0);
    }
    const double want = double(plain) * sum / all, got = double(r.all[second + std::size_t{k} * r.Block() * r.Ch()]);
    SND_CHECK_MSG(std::fabs(got - want) < 1e-4 * double(plain), "block %u after the second switch: level %.9g, expected %.9g", k,
                  got, want);
  }
}

// Two switches at one clock: while the system is suspended commands are applied but the clock stands still. Away from a
// settled snapshot and back leaves it fully applied after the resume, and the mirror case leaves it off.
SND_TEST(IndepFinalFixesCore, AwayAndBackWhileSuspendedKeepsTheSettledState) {
  for (int settled : {0, -1}) {  // the snapshot of the settled profile (-1 = none)
    for (int rounds : {1, 3}) {
      Rig r(Cfg());
      SND_REQUIRE_EQ(r.created, SND_OK);
      r.Load("scene", SceneBank().Build(HashId("Scene")));
      for (const char* e : kEvents) r.sys->Play(HashId(e), snd_emitter_handle{0}, nullptr);
      r.Steps(20);
      const float plain = r.out[0];
      const P::Candidate rows[] = {RowOf({kKinds[0], settled, 0.02f}, 0), RowOf({kKinds[1], settled == 0 ? -1 : 0, 1.0f}, 1)};
      r.sys->SetOutputProfileRowsForTesting(rows, 2);
      r.Dev(kKinds[0]);
      r.Steps(2);
      SND_REQUIRE(r.Settle() >= 0);
      r.Steps(4);
      const float level = r.out[0];
      SND_CHECK_NEAR(level, plain * ExpectedRatio(settled), 1e-4f * plain);
      std::uint32_t count = r.S().change_count;
      SND_CHECK_EQ(r.sys->Suspend(), SND_OK);
      r.Steps(40);  // the fade to silence is over
      for (int n = 0; n < rounds; ++n) {
        for (std::uint32_t i : {1u, 0u}) {
          r.Dev(kKinds[i]);
          r.Step();
          SND_CHECK_EQ(r.S().profile, rows[i].id);
          SND_CHECK_EQ(r.S().change_count, ++count);  // the premise: each one is a switch
        }
      }
      SND_CHECK_EQ(r.sys->Resume(), SND_OK);
      r.Step();
      SND_REQUIRE(r.Settle() >= 0);
      r.Steps(40);  // the resume's own fade-in
      const std::size_t from = r.all.size();
      r.Steps(400);  // longer than the 1 s switch
      std::size_t changed = 0;
      for (std::size_t i = from; i < r.all.size(); ++i) changed += Bits(r.all[i]) != Bits(r.all[from]) ? 1u : 0u;
      SND_CHECK_MSG(changed == 0u && std::fabs(r.all[from] - level) < 1e-4f * plain,
                    "settled snapshot %d, %d rounds: %zu samples changed after TRANSITIONING cleared, level %.9g -> %.9g, before the suspension %.9g",
                    settled, rounds, changed, double(r.all[from]), double(r.all.back()), double(level));
    }
  }
}

// A re-selection of the settled profile: by id, by freezing, and by another row with the same snapshot and fields.
SND_TEST(IndepFinalFixesCore, ReselectingASettledProfileChangesNoSample) {
  auto run = [](int how) {
    Rig r(Cfg());
    SND_CHECK_EQ(r.created, SND_OK);
    r.Load("scene", SceneBank().Build(HashId("Scene")));
    for (const char* e : kEvents) r.sys->Play(HashId(e), snd_emitter_handle{0}, nullptr);
    const P::Candidate rows[] = {RowOf({kKinds[0], 0, 0.1f}, 0), RowOf({kKinds[1], 0, 0.5f}, 1)};
    r.sys->SetOutputProfileRowsForTesting(rows, 2);
    r.Dev(kKinds[0]);
    r.Steps(2);
    SND_CHECK(r.Settle() >= 0);
    r.Steps(5);
    if (how == 1) SND_CHECK_EQ(r.sys->SelectOutputProfile(0, rows[0].id), SND_OK);
    if (how == 2) SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 0), SND_OK);
    if (how == 3) r.Dev(kKinds[1]);  // another profile with the same snapshot: a switch, but nothing to fade
    if (how == 4) r.Dev(kKinds[0]);
    r.Steps(150);
    if (how == 3) SND_CHECK_EQ(r.S().profile, rows[1].id);
    if (how != 3) SND_CHECK_EQ(r.S().profile, rows[0].id);
    return r.all;
  };
  const std::vector<float> control = run(0);
  SND_REQUIRE(!control.empty());
  for (int how = 1; how <= 4; ++how) {
    const std::vector<float> got = run(how);
    SND_CHECK_MSG(got.size() == control.size() && std::memcmp(got.data(), control.data(), got.size() * sizeof(float)) == 0,
                  "re-selection %d changed the output", how);
  }
}

// ================================================================================================
// 8. The published latency offset (item 20)
// ================================================================================================

namespace {

const std::uint64_t kPlayerBits[] = {
    0x0000000000000000ull, 0x8000000000000000ull,  // +-0
    0x0000000000000001ull, 0x8000000000000001ull,  // the smallest subnormals
    0x000FFFFFFFFFFFFFull, 0x800FFFFFFFFFFFFFull,  // the largest subnormals
    0x0008000000000000ull, 0x8000000012345678ull,  // subnormals in between
    0x0010000000000000ull, 0x8010000000000000ull,  // +-DBL_MIN
    0x3FF0000000000000ull, 0xBFF0000000000000ull,  // +-1
    0x3FEFFFFFFFFFFFFFull, 0xBFB999999999999Aull,  // 1 - ulp, -0.1
    0x36A0000000000000ull, 0xB6A0000000000000ull,  // +-2^-149 (cancels the smallest float subnormal)
    0x3F9999999999999Aull, 0x3E112E0BE826D695ull,  // 0.025, 1e-9
};
const std::uint32_t kProfileBits[] = {0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007FFFFFu,
                                      0x807FFFFFu, 0x00800000u, 0x3CCCCCCDu, 0xBCCCCCCDu, 0x3F800000u, 0xBF800000u};

struct OffsetRun {
  std::vector<std::uint64_t> bits;
};

// Every player value under one policy and profile offset; the calls on this thread run with DAZ as given.
OffsetRun PublishedOffsets(std::uint32_t policy, std::uint32_t profileBits, bool daz) {
  OffsetRun o;
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
  {
    Rig r(Cfg());
    SND_CHECK_EQ(r.created, SND_OK);
    P::Candidate row = RowOf({kKinds[0], -1, 0.0f}, 0);
    row.fields.latency = policy;
    row.fields.latencyOffsetSeconds = F(profileBits);
    r.sys->SetOutputProfileRowsForTesting(&row, 1);
    r.Dev(kKinds[0]);
    r.Steps(2);
    SND_CHECK_EQ(r.S().profile, row.id);
    SND_CHECK_EQ(r.S().latency_policy, policy);
    for (std::uint64_t b : kPlayerBits) {
      SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(D(b)), SND_OK);
      r.Step();
      o.bits.push_back(Bits(r.S().latency_offset_seconds));
    }
    SND_CHECK_EQ(r.S().change_count, 1u);
  }
  snd::platform::RestoreFpControl(saved);
  return o;
}

}  // namespace

SND_TEST(IndepFinalFixesCore, DevicePolicyPublishesThePlayersBits) {
  const bool haveDaz = snd::platform::GetCpuFeatures().denormalControl;
  for (bool daz : {false, true}) {
    if (daz && !haveDaz) {
      snd::test::Note("no denormal control on this CPU: the DAZ half is not run");
      continue;
    }
    for (std::uint32_t p : kProfileBits) {
      const OffsetRun o = PublishedOffsets(SND_LATENCY_POLICY_DEVICE, p, daz);
      SND_REQUIRE_EQ(o.bits.size(), std::size(kPlayerBits));
      for (std::size_t i = 0; i < o.bits.size(); ++i) {
        SND_CHECK_MSG(o.bits[i] == kPlayerBits[i], "DAZ %d, profile offset %08x (not used by DEVICE): set %016llx, published %016llx",
                      daz, p, static_cast<unsigned long long>(kPlayerBits[i]), static_cast<unsigned long long>(o.bits[i]));
      }
    }
  }
}

SND_TEST(IndepFinalFixesCore, OtherPoliciesPublishTheIeeeSum) {
  const bool haveDaz = snd::platform::GetCpuFeatures().denormalControl;
  // This thread computes the expected sums without FTZ / DAZ (volatile: at run time, in this mode).
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(false);
  for (std::uint32_t policy : {SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, SND_LATENCY_POLICY_OFFSET_ONLY}) {
    for (std::uint32_t p : kProfileBits) {
      const OffsetRun off = PublishedOffsets(policy, p, false);
      SND_REQUIRE_EQ(off.bits.size(), std::size(kPlayerBits));
      for (std::size_t i = 0; i < off.bits.size(); ++i) {
        const volatile float profile = F(p);
        const volatile double player = D(kPlayerBits[i]);
        const double want = static_cast<double>(profile) + player;
        SND_CHECK_MSG(off.bits[i] == Bits(want), "policy %u, profile %08x + player %016llx: published %016llx, expected %016llx", policy, p,
                      static_cast<unsigned long long>(kPlayerBits[i]), static_cast<unsigned long long>(off.bits[i]),
                      static_cast<unsigned long long>(Bits(want)));
      }
      if (haveDaz) {
        const OffsetRun on = PublishedOffsets(policy, p, true);
        SND_CHECK_MSG(on.bits == off.bits, "policy %u, profile %08x: the published bits depend on the caller's DAZ", policy, p);
      }
    }
  }
  snd::platform::RestoreFpControl(saved);
}
