// Independent tests, protocol 1.2 (WP-10, indep_v12): live editing of OPRF cells
// (livelink-protocol.md §9.6; bank-format.md OPRF; CONTRACTS.md D-235; STATUS.md §5 counting rule).
// The out-of-range F32 cases were passed on by the independent tester of WP-09 (a bank cannot carry
// them; only a live SetValue can): finite values out of range are written and the selection brings
// them into the range when it reads them; non-finite values are refused.
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

#include "indep_v12_common.hpp"

namespace {

using namespace v12;
using indep::Tool;
namespace co = bf::col;

ll::SetValue Cell(snd::Id row, std::uint32_t column, ll::ValueType vt, std::uint64_t value) {
  ll::SetValue v{};
  v.runtimeId = row;
  v.chunk = bf::chunk::OPRF;
  v.column = column;
  v.valueType = static_cast<std::uint32_t>(vt);
  v.value = value;
  return v;
}
ll::SetValue U32Cell(snd::Id row, std::uint32_t column, std::uint32_t v) {
  return Cell(row, column, ll::ValueType::U32, v);
}
ll::SetValue F32Cell(snd::Id row, std::uint32_t column, float v) {
  return Cell(row, column, ll::ValueType::F32, indep::F32Bits(v));
}

struct Game {
  Fixture f{Hooks::Live, Cfg()};
  Game() {
    f.Load(V12Bank(), "a.sndb");
    f.StartServer();
  }
  snd_output_profile_state S() const { return State(f); }
  bool Settle() {
    return Until(f, [&] { return !Has(S(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING); });
  }
};

}  // namespace

// §9.6 table: u32 columns take any value (enums up to their bound), F32 columns any finite value, id is not
// writable (UNSUPPORTED); an enum above its bound and a non-finite F32 are INVALID_ARGUMENT.
SND_TEST(IndepV12Cells, WhichCellsAcceptWhichValues) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  struct Case {
    snd::Id row;
    std::uint32_t column;
    ll::ValueType vt;
    std::uint64_t value;
    std::int32_t expect;
  };
  const float inf = std::numeric_limits<float>::infinity();
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const Case cases[] = {
      {kForced, co::OPRF_kindMask, ll::ValueType::U32, 0xFFFFFFFFu, SND_OK},
      {kForced, co::OPRF_kindMask, ll::ValueType::U32, 0u, SND_OK},
      {kForced, co::OPRF_transportMask, ll::ValueType::U32, 0xFFFFFFFFu, SND_OK},
      {kForced, co::OPRF_layoutMask, ll::ValueType::U32, 0xFFFFFFFFu, SND_OK},
      {kForced, co::OPRF_snapshot, ll::ValueType::U32, 0xDEADBEEFu, SND_OK},
      {kForced, co::OPRF_priority, ll::ValueType::U32, 0xFFFFFFFFu, SND_OK},
      {kForced, co::OPRF_flags, ll::ValueType::U32, 0xFFFFFFFFu, SND_OK},
      {kForced, co::OPRF_spatialMode, ll::ValueType::U32, SND_SPATIAL_MODE_BINAURAL, SND_OK},
      {kForced, co::OPRF_spatialMode, ll::ValueType::U32, SND_SPATIAL_MODE_BINAURAL + 1u, SND_ERR_INVALID_ARGUMENT},
      {kForced, co::OPRF_spatialMode, ll::ValueType::U32, 0xFFFFFFFFu, SND_ERR_INVALID_ARGUMENT},
      {kForced, co::OPRF_latencyPolicy, ll::ValueType::U32, SND_LATENCY_POLICY_OFFSET_ONLY, SND_OK},
      {kForced, co::OPRF_latencyPolicy, ll::ValueType::U32, SND_LATENCY_POLICY_OFFSET_ONLY + 1u, SND_ERR_INVALID_ARGUMENT},
      {kHp, co::OPRF_stagePreset, ll::ValueType::U32, SND_OUTPUT_STAGE_TELEVISION, SND_OK},
      {kHp, co::OPRF_stagePreset, ll::ValueType::U32, SND_OUTPUT_STAGE_TELEVISION + 1u, SND_ERR_INVALID_ARGUMENT},
      {kForced, co::OPRF_id, ll::ValueType::U32, HashId("Renamed"), SND_ERR_UNSUPPORTED},
      {kForced, co::OPRF_latencyOffsetMs, ll::ValueType::F32, indep::F32Bits(1e30f), SND_OK},
      {kForced, co::OPRF_latencyOffsetMs, ll::ValueType::F32, indep::F32Bits(nan), SND_ERR_INVALID_ARGUMENT},
      {kForced, co::OPRF_stageAmount, ll::ValueType::F32, indep::F32Bits(-1e30f), SND_OK},
      {kForced, co::OPRF_stageAmount, ll::ValueType::F32, indep::F32Bits(inf), SND_ERR_INVALID_ARGUMENT},
      {kForced, co::OPRF_transitionMs, ll::ValueType::F32, indep::F32Bits(-inf), SND_ERR_INVALID_ARGUMENT},
      {kForced, co::OPRF_transitionMs, ll::ValueType::F32, indep::F32Bits(-123.0f), SND_OK},
  };
  for (const Case& c : cases) {
    const std::int32_t r = t.Ack(t.c->SetValue(Cell(c.row, c.column, c.vt, c.value), true));
    SND_CHECK_MSG(r == c.expect, "column %u value 0x%llx: %d, expected %d", c.column,
                  static_cast<unsigned long long>(c.value), r, c.expect);
    if (r == SND_OK) {
      // Read back: the cell holds the value; RevertValue puts the bank value back.
      ll::CellValue cv{};
      SND_CHECK(s7::WaitCell(t, t.c->ReadCell(Cell(c.row, c.column, c.vt, 0)), &cv));
      SND_CHECK_EQ(cv.result, SND_OK);
      SND_CHECK_EQ(cv.current & 0xFFFFFFFFu, c.value & 0xFFFFFFFFu);
      SND_CHECK_MSG((cv.flags & ll::kCellOverridden) != 0u, "column %u: CellValue flags 0x%x current 0x%llx original 0x%llx",
                    c.column, cv.flags, static_cast<unsigned long long>(cv.current),
                    static_cast<unsigned long long>(cv.original));
      SND_CHECK_EQ(t.Ack(t.c->RevertValue(Cell(c.row, c.column, c.vt, 0))), SND_OK);
    }
  }
}

// §9.6: a write makes the next blocks select again and switch with the usual transition; the switch shows in the
// event log as type 10 (id = flags, handleSlot = profile id, detail = PackOutputDevice of the used device).
SND_TEST(IndepV12Cells, AWriteReselectsAndSwitchesWithATransition) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(t.Ack(t.c->SetProfilerMask(ll::kProfEventLog, 30, true)) == SND_OK);
  PlayScene(g.f);
  SND_REQUIRE(Headphones(g.f) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
  SND_REQUIRE(g.Settle());
  const std::uint32_t count0 = g.S().change_count;
  SND_CHECK_EQ(g.S().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  // Waiting for the state block by block (not for the Ack, during which more blocks render): the first block
  // that shows the write also shows its transition.
  const std::uint32_t w = t.c->SetValue(U32Cell(kHp, co::OPRF_spatialMode, SND_SPATIAL_MODE_PAN), true);
  SND_REQUIRE(Until(g.f, [&] { return g.S().spatial_requested == SND_SPATIAL_MODE_PAN; }));
  snd_output_profile_state s = g.S();
  SND_CHECK_EQ(t.Ack(w), SND_OK);
  SND_CHECK_EQ(s.profile, kHp);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK(Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
  SND_CHECK_EQ(s.change_count, count0 + 1u);
  SND_CHECK_NEAR(s.transition_seconds, 0.040, 1e-6);
  // The event log carries the switch.
  const std::uint32_t devPacked = cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                                        SND_SPEAKER_LAYOUT_STEREO, 2);
  bool seen = false;
  SND_CHECK_MSG(Until(g.f,
                      [&] {
                        std::vector<ll::LogSample> log(4096);
                        const std::uint32_t n = t.c->CopyEventLog(log.data(), 4096);
                        for (std::uint32_t i = 0; i < n; ++i) {
                          const ll::LogEntry& e = log[i].entry;
                          if (e.kind == 10u && e.handleSlot == kHp && e.detail == devPacked) seen = true;
                        }
                        return seen;
                      }),
                "no EventLog entry of type 10 for HpRow");
  // A value that does not change the resolved fields is no switch.
  SND_REQUIRE(g.Settle());
  SND_CHECK_EQ(t.Ack(t.c->SetValue(U32Cell(kHp, co::OPRF_spatialMode, SND_SPATIAL_MODE_PAN))), SND_OK);
  SND_REQUIRE(Barrier(t));
  SND_CHECK_EQ(g.S().change_count, count0 + 1u);
  SND_CHECK(!Has(g.S(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
  // RevertValue: back to the bank value, a switch again.
  SND_CHECK_EQ(t.Ack(t.c->RevertValue(U32Cell(kHp, co::OPRF_spatialMode, 0))), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().spatial_effective == SND_SPATIAL_MODE_BINAURAL; }));
  SND_CHECK_EQ(g.S().change_count, count0 + 2u);
  for (float x : g.f.all) SND_REQUIRE(std::isfinite(x));
}

// §9.6 + bank-format.md OPRF ranges: finite values out of range are clamped where the selection reads them —
// latencyOffsetMs to [-1000, 1000], stageAmount to [0, 1], transitionMs above 10000 to 10000, and a negative
// transitionMs means "not authored" (the config's transition). Non-finite values are refused and change nothing.
SND_TEST(IndepV12Cells, OutOfRangeFloatsAreBroughtIntoTheRange) {
  Game g;  // config transition 40 ms
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(Speaker(g.f) == SND_OK);  // SpkRow: OFFSET_ONLY -10 ms, COMPACT_SPEAKER 0.5
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kSpk; }));
  SND_REQUIRE(g.Settle());
  auto write = [&](std::uint32_t column, float v) {
    return t.Ack(t.c->SetValue(F32Cell(kSpk, column, v)));
  };
  struct OffsetCase {
    float ms;
    double seconds;
  };
  for (const OffsetCase& c : {OffsetCase{5000.0f, 1.0}, OffsetCase{-5000.0f, -1.0}, OffsetCase{1000.0f, 1.0},
                              OffsetCase{-1000.0f, -1.0}, OffsetCase{3.4e38f, 1.0}, OffsetCase{-3.4e38f, -1.0}}) {
    SND_CHECK_EQ(write(co::OPRF_latencyOffsetMs, c.ms), SND_OK);
    SND_REQUIRE(Barrier(t));
    SND_CHECK_MSG(g.S().latency_offset_seconds == c.seconds, "latencyOffsetMs %g -> %.17g, expected %g", double(c.ms),
                  g.S().latency_offset_seconds, c.seconds);
  }
  struct AmountCase {
    float in, out;
  };
  for (const AmountCase& c : {AmountCase{7.0f, 1.0f}, AmountCase{-2.0f, 0.0f}, AmountCase{1e30f, 1.0f},
                              AmountCase{-1e-30f, 0.0f}, AmountCase{0.75f, 0.75f},
                              // 09 fix (STATUS 5): a negative subnormal is used and published as exactly +0.0f, also
                              // when the selection runs with FTZ / DAZ on (compared by bits: -0 would compare equal).
                              AmountCase{std::bit_cast<float>(0x80000001u), 0.0f},
                              AmountCase{std::bit_cast<float>(0x807FFFFFu), 0.0f}}) {
    SND_CHECK_EQ(write(co::OPRF_stageAmount, c.in), SND_OK);
    SND_REQUIRE(Barrier(t));
    SND_CHECK_MSG(std::bit_cast<std::uint32_t>(g.S().stage_amount) == std::bit_cast<std::uint32_t>(c.out), "stageAmount %g -> %g, expected %g", double(c.in),
                  double(g.S().stage_amount), double(c.out));
  }
  // transitionMs: every write changes the resolved fields of the active profile (a switch), whose transition is
  // the profile's own.
  struct TransitionCase {
    float ms;
    double seconds;
  };
  for (const TransitionCase& c : {TransitionCase{99999.0f, 10.0}, TransitionCase{-50.0f, 0.040},
                                  TransitionCase{10000.0f, 10.0}, TransitionCase{-1e30f, 0.040},
                                  TransitionCase{250.0f, 0.250}, TransitionCase{3.4e38f, 10.0},
                                  // bank-format.md OPRF after the 09 fix: every value below 0 is "not authored",
                                  // negative subnormals included (FTZ / DAZ on the audio thread); -0 is an authored 0,
                                  // which the selection clamps to the minimum transition shortFadeFrames / rate (WP-07
                                  // brief: T in [shortFadeFrames / rate, 10 s]; 5 ms at 48 kHz = 240 frames).
                                  TransitionCase{std::bit_cast<float>(0x80000001u), 0.040},
                                  TransitionCase{-0.0f, double(ShortFadeFrames(g.f.cfg_)) / double(g.f.cfg_.sample_rate)},
                                  TransitionCase{std::bit_cast<float>(0x807FFFFFu), 0.040}}) {
    const std::uint32_t before = g.S().change_count;
    SND_CHECK_EQ(write(co::OPRF_transitionMs, c.ms), SND_OK);
    SND_REQUIRE(Barrier(t));
    const snd_output_profile_state s = g.S();
    SND_CHECK_MSG(s.change_count == before + 1u, "transitionMs %g: change_count %u -> %u", double(c.ms), before,
                  s.change_count);
    SND_CHECK_MSG(std::fabs(double(s.transition_seconds) - c.seconds) <= 1e-6, "transitionMs %g -> %g s, expected %g",
                  double(c.ms), double(s.transition_seconds), c.seconds);
  }
  // Non-finite: refused, nothing changes.
  const snd_output_profile_state before = g.S();
  for (float bad : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                    -std::numeric_limits<float>::infinity()}) {
    for (std::uint32_t col : {co::OPRF_latencyOffsetMs, co::OPRF_stageAmount, co::OPRF_transitionMs}) {
      SND_CHECK_EQ(write(col, bad), SND_ERR_INVALID_ARGUMENT);
    }
  }
  SND_REQUIRE(Barrier(t));
  SND_CHECK(SameState(before, g.S()));
  for (float x : g.f.all) SND_REQUIRE(std::isfinite(x));
}

// §9.6: kindMask = 0 written live matches no device; the selection falls back (headphones: the built-in).
SND_TEST(IndepV12Cells, ZeroKindMaskMatchesNothing) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(Headphones(g.f) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
  SND_CHECK_EQ(t.Ack(t.c->SetValue(U32Cell(kHp, co::OPRF_kindMask, 0u))), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }));
  snd_output_profile_state s = g.S();
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);  // F12: headphones' built-in
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  // Another row made to match headphones takes over (kindMask is any value).
  SND_CHECK_EQ(t.Ack(t.c->SetValue(U32Cell(kForced, co::OPRF_kindMask, K(SND_DEVICE_KIND_HEADPHONES)))), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kForced; }));
  SND_CHECK_EQ(t.Ack(t.c->RevertValue(U32Cell(kForced, co::OPRF_kindMask, 0))), SND_OK);
  SND_CHECK_EQ(t.Ack(t.c->RevertValue(U32Cell(kHp, co::OPRF_kindMask, 0))), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
}

// §9.6, principle 1: a storm of OPRF writes while the game renders and other threads read the state (the RT
// checks of the test kit watch RenderBlock; run under the thread sanitizer for races).
SND_TEST(IndepV12Cells, WriteStormWhileRendering) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  PlayScene(g.f);
  SND_REQUIRE(Headphones(g.f) == SND_OK);
  std::atomic<bool> stop{false};
  std::atomic<std::uint32_t> bad{0}, reads{0};
  std::thread reader([&] {
    while (!stop.load(std::memory_order_acquire)) {
      snd_output_profile_state s{};
      if (g.f.sys->GetOutputProfileState(&s) != SND_OK) bad.fetch_add(1);
      if (s.struct_size != 96u || !(s.stage_amount >= 0.0f && s.stage_amount <= 1.0f) ||
          !(std::fabs(s.latency_offset_seconds) <= 2.0) || s.mode > SND_OUTPUT_PROFILE_OFF)
        bad.fetch_add(1);
      reads.fetch_add(1);
      std::this_thread::yield();
    }
  });
  std::atomic<std::uint32_t> lastSeq{0};
  std::atomic<bool> toolDone{false};
  std::thread tool([&] {
    std::uint32_t x = 12345u;
    for (std::uint32_t i = 0; i < 2000u; ++i) {
      x = x * 1664525u + 1013904223u;
      const snd::Id row = (x >> 8) % 2u == 0u ? kHp : kSpk;
      ll::SetValue v{};
      switch ((x >> 12) % 6u) {
        case 0: v = U32Cell(row, co::OPRF_spatialMode, (x >> 20) % 3u); break;
        case 1: v = F32Cell(row, co::OPRF_stageAmount, float((x >> 16) % 300u) / 100.0f - 1.0f); break;
        case 2: v = F32Cell(row, co::OPRF_latencyOffsetMs, float((x >> 16) % 4000u) - 2000.0f); break;
        case 3: v = U32Cell(row, co::OPRF_stagePreset, (x >> 20) % 4u); break;
        case 4: v = F32Cell(row, co::OPRF_transitionMs, float((x >> 16) % 300u) - 100.0f); break;
        default: v = U32Cell(row, co::OPRF_kindMask, (x >> 20) % 2u == 0u ? 0u : 0xFFFFFFFFu); break;
      }
      std::uint32_t seq = 0;
      while ((seq = t.c->SetValue(v, (i % 100u) == 99u)) == 0u) std::this_thread::yield();
      if ((i % 100u) == 99u) lastSeq.store(seq, std::memory_order_release);
      if (i % 50u == 0u) t.c->QueryOutput(false);
    }
    toolDone.store(true, std::memory_order_release);
  });
  // Render until the tool thread finished and the last acknowledged write came back.
  std::int32_t lastResult = 1;
  const bool done = Until(g.f, [&] {
    if (!toolDone.load(std::memory_order_acquire)) return false;
    return t.c->TakeAck(lastSeq.load(std::memory_order_acquire), &lastResult);
  }, 120000);
  tool.join();
  stop.store(true, std::memory_order_release);
  reader.join();
  SND_CHECK_MSG(done, "the storm's last Ack did not arrive");
  SND_CHECK_EQ(bad.load(), 0u);
  SND_CHECK(reads.load() > 0u);
  for (float v : g.f.all) SND_REQUIRE(std::isfinite(v));
  // Afterwards the game still answers and selects.
  for (std::uint32_t col : {co::OPRF_spatialMode, co::OPRF_stageAmount, co::OPRF_latencyOffsetMs, co::OPRF_stagePreset,
                            co::OPRF_transitionMs, co::OPRF_kindMask}) {
    for (snd::Id row : {kHp, kSpk}) {
      // §5: a request refused with COMMAND_BUFFER_FULL (the storm's backlog still flowing) is resent by the tool.
      std::int32_t r = SND_ERR_COMMAND_BUFFER_FULL;
      for (int attempt = 0; attempt < 200 && r == SND_ERR_COMMAND_BUFFER_FULL; ++attempt) {
        r = t.Ack(t.c->RevertValue(U32Cell(row, col, 0)));
        if (r == SND_ERR_COMMAND_BUFFER_FULL) g.f.Step();
      }
      SND_CHECK_EQ(r, SND_OK);
    }
  }
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
}
