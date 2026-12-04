// Independent tests, protocol 1.2 (WP-10, indep_v12), after the review fixes: live OPRF cells.
//   - RevertValue and the disconnect revert (revertOnDisconnect) put back a bank enum value the bank checker accepts
//     but the live rule refuses (spatialMode 3, latencyPolicy 4, stagePreset 4): the cell and the selection return
//     (livelink-protocol.md §9.6 "この表の範囲にかかわらず書き戻す"; CONTRACTS.md D-235; bank-format.md OPRF "知らない
//     値は INHERIT");
//   - each of the 12 writable columns besides id (D-235: 9 u32, 3 f32) written alone: a column the selection reads
//     switches what is applied (change_count + 1, exactly one OutputProfile event, §9.6) and RevertValue switches back;
//     `flags` is not read (bank-format.md OPRF: "予約。書き手は 0 を書き、読み手は見ない"): a write switches nothing;
//   - a live transitionMs is brought into [shortFadeFrames / rate, 10 s]; a negative one means "not authored" (§9.6).
// Expected values come from the documents and from the state observed before each write, not from the
// implementation.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "indep_v12_common.hpp"

namespace {

using namespace v12;
using indep::Tool;
namespace co = bf::col;

#define V12_REQ(cond, ...)                                                  \
  do {                                                                      \
    if (!(cond)) {                                                          \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__);  \
      return;                                                               \
    }                                                                       \
  } while (0)

ll::SetValue Cell(snd::Id row, std::uint32_t column, ll::ValueType vt, std::uint64_t value) {
  ll::SetValue v{};
  v.runtimeId = row;
  v.chunk = bf::chunk::OPRF;
  v.column = column;
  v.valueType = static_cast<std::uint32_t>(vt);
  v.value = value;
  return v;
}

struct Game {
  Fixture f;
  explicit Game(const std::vector<ORow>& rows, bool revertOnDisconnect = false) : f(Hooks::Live, Cfg()) {
    f.Load(V12Bank(rows), "a.sndb");
    ll::ServerDesc sd;
    sd.revertOnDisconnect = revertOnDisconnect;
    started = f.StartServer(sd);
  }
  snd_output_profile_state S() const { return State(f); }
  bool Settle() {
    return Until(f, [&] { return !Has(S(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING); });
  }
  snd_result started = SND_OK;
};

bool ReadBack(Tool& t, const ll::SetValue& v, ll::CellValue* out) { return s7::WaitCell(t, t.c->ReadCell(v), out); }

const snd::Id kOdd = HashId("OddRow");
const snd::Id kColA = HashId("ColA");
const snd::Id kColB = HashId("ColB");

std::uint32_t OtherThan(std::uint32_t v, std::uint32_t lo, std::uint32_t hi) {
  for (std::uint32_t x = lo; x <= hi; ++x)
    if (x != v) return x;
  return lo;
}

}  // namespace

// §9.6 / D-235: bank values above the live range (accepted by the bank checker, read as INHERIT) are restored by
// RevertValue and by the disconnect revert; the cell reads the bank value again and the selection is what it was.
SND_TEST(IndepV12Columns, RevertRestoresBankEnumsAboveTheLiveRange) {
  const std::vector<ORow> rows = {
      {kOdd, K(SND_DEVICE_KIND_HEADPHONES), 3u, 4u, 20.0f, 4u, 1.0f, -1.0f},
      DefaultRows()[1],
      DefaultRows()[2],
  };
  struct Col {
    std::uint32_t column, bank, lo, hi;
    const char* name;
  };
  const Col cols[] = {
      {co::OPRF_spatialMode, 3u, SND_SPATIAL_MODE_PAN, SND_SPATIAL_MODE_BINAURAL, "spatialMode"},
      {co::OPRF_latencyPolicy, 4u, SND_LATENCY_POLICY_DEVICE, SND_LATENCY_POLICY_OFFSET_ONLY, "latencyPolicy"},
      {co::OPRF_stagePreset, 4u, SND_OUTPUT_STAGE_OFF, SND_OUTPUT_STAGE_TELEVISION, "stagePreset"},
  };
  auto fieldOf = [](const snd_output_profile_state& s, std::uint32_t column) -> std::uint32_t {
    if (column == co::OPRF_spatialMode) return s.spatial_requested;
    if (column == co::OPRF_latencyPolicy) return s.latency_policy;
    return s.stage;
  };
  for (bool disconnect : {false, true}) {
    Game g(rows, disconnect);
    SND_REQUIRE_EQ(g.started, SND_OK);
    SND_REQUIRE_EQ(Headphones(g.f), SND_OK);
    SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kOdd; }));
    SND_REQUIRE(g.Settle());
    const snd_output_profile_state before = g.S();
    {
      Tool t(g.f);
      SND_REQUIRE(t.Ready());
      for (const Col& c : cols) {
        const ll::SetValue v = Cell(kOdd, c.column, ll::ValueType::U32, 0);
        ll::CellValue cv{};
        SND_REQUIRE(ReadBack(t, v, &cv));
        SND_CHECK_MSG(cv.current == c.bank, "%s: the bank value reads %llu", c.name,
                      static_cast<unsigned long long>(cv.current));
        // A value inside the live range that changes the outcome (INHERIT resolved to what `before` shows).
        const std::uint32_t edit = OtherThan(fieldOf(before, c.column), c.lo, c.hi);
        const std::uint32_t cc = g.S().change_count;
        SND_CHECK_EQ(t.Ack(t.c->SetValue(Cell(kOdd, c.column, ll::ValueType::U32, edit))), SND_OK);
        SND_CHECK_MSG(Until(g.f, [&] { return fieldOf(g.S(), c.column) == edit; }), "%s: the edit %u was not applied",
                      c.name, edit);
        SND_CHECK_EQ(g.S().change_count, cc + 1u);
        SND_REQUIRE(g.Settle());
        if (disconnect) continue;
        SND_CHECK_EQ(t.Ack(t.c->RevertValue(v)), SND_OK);
        SND_CHECK_MSG(Until(g.f, [&] { return fieldOf(g.S(), c.column) == fieldOf(before, c.column); }),
                      "%s: RevertValue did not bring the selection back", c.name);
        SND_REQUIRE(g.Settle());
        SND_CHECK_MSG(SameStateButSwitch(before, g.S()), "%s after RevertValue:\nbefore %s\nnow    %s", c.name,
                      Describe(before).c_str(), Describe(g.S()).c_str());
        SND_REQUIRE(ReadBack(t, v, &cv));
        SND_CHECK_MSG(cv.current == c.bank && (cv.flags & ll::kCellOverridden) == 0u,
                      "%s after RevertValue: current %llu flags 0x%x", c.name,
                      static_cast<unsigned long long>(cv.current), cv.flags);
      }
    }  // the tool disconnects here
    if (!disconnect) continue;
    SND_CHECK_MSG(Until(g.f,
                        [&] {
                          const snd_output_profile_state s = g.S();
                          return !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) && SameStateButSwitch(before, s);
                        }),
                  "the disconnect revert did not bring the selection back:\nbefore %s\nnow    %s",
                  Describe(before).c_str(), Describe(g.S()).c_str());
    Tool t2(g.f);
    SND_REQUIRE(t2.Ready());
    for (const Col& c : cols) {
      ll::CellValue cv{};
      SND_REQUIRE(ReadBack(t2, Cell(kOdd, c.column, ll::ValueType::U32, 0), &cv));
      SND_CHECK_MSG(cv.current == c.bank && (cv.flags & ll::kCellOverridden) == 0u,
                    "%s after the disconnect revert: current %llu flags 0x%x", c.name,
                    static_cast<unsigned long long>(cv.current), cv.flags);
    }
  }
}

// §9.6 / D-235: each writable column alone. ColA and ColB both match headphones with the same specificity; ColA wins
// by row order (bank-format.md OPRF: 特定度 → priority → 後から登録したバンク → 行の小さいほう). A write to a column the
// selection reads changes what is applied: change_count + 1 and one EventLog entry of type 10 (handleSlot = the
// profile id); RevertValue switches back. `flags` is not read: its write switches nothing.
SND_TEST(IndepV12Columns, EveryColumnAloneReselects) {
  const std::vector<ORow> rows = {
      {kColA, K(SND_DEVICE_KIND_HEADPHONES), SND_SPATIAL_MODE_BINAURAL, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, 20.0f,
       SND_OUTPUT_STAGE_COMPACT_SPEAKER, 0.5f, 30.0f},
      {kColB, K(SND_DEVICE_KIND_HEADPHONES), SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE, 0.0f,
       SND_OUTPUT_STAGE_TELEVISION, 0.25f, 30.0f},
      DefaultRows()[1],
      DefaultRows()[2],
  };
  Game g(rows);
  SND_REQUIRE_EQ(g.started, SND_OK);
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(t.Ack(t.c->SetProfilerMask(ll::kProfEventLog, 30, true)) == SND_OK);
  SND_REQUIRE_EQ(Headphones(g.f), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kColA; }));
  SND_REQUIRE(g.Settle());
  std::vector<ll::LogSample> log(1u << 16);
  auto switches = [&](std::vector<std::uint32_t>* slots) {
    const std::uint32_t n = t.c->CopyEventLog(log.data(), static_cast<std::uint32_t>(log.size()));
    std::uint32_t k = 0;
    for (std::uint32_t i = 0; i < n; ++i)
      if (log[i].entry.kind == 10u) {
        ++k;
        if (slots != nullptr) slots->push_back(log[i].entry.handleSlot);
      }
    return k;
  };
  // The switch to ColA is in the log before the loop starts (the log is delivered in order).
  V12_REQ(Until(g.f,
                [&] {
                  std::vector<std::uint32_t> s;
                  switches(&s);
                  return !s.empty() && s.back() == kColA;
                }),
          "no OutputProfile event for the switch to ColA");
  const std::uint32_t n0 = switches(nullptr);
  const snd_output_profile_state initial = g.S();
  SND_REQUIRE_EQ(initial.profile, kColA);
  struct Col {
    const char* name;
    snd::Id row;
    std::uint32_t column;
    ll::ValueType vt;
    std::uint64_t value;
    snd::Id expect;  // the profile after the write
  };
  const Col cols[] = {
      {"kindMask", kColA, co::OPRF_kindMask, ll::ValueType::U32, K(SND_DEVICE_KIND_BUILTIN_SPEAKER), kColB},
      {"transportMask", kColA, co::OPRF_transportMask, ll::ValueType::U32, 1u << SND_DEVICE_TRANSPORT_USB, kColB},
      {"layoutMask", kColA, co::OPRF_layoutMask, ll::ValueType::U32, 1u << SND_SPEAKER_LAYOUT_MONO, kColB},
      {"snapshot", kColA, co::OPRF_snapshot, ll::ValueType::U32, 0x12345678u, kColA},
      {"spatialMode", kColA, co::OPRF_spatialMode, ll::ValueType::U32, SND_SPATIAL_MODE_PAN, kColA},
      {"latencyPolicy", kColA, co::OPRF_latencyPolicy, ll::ValueType::U32, SND_LATENCY_POLICY_OFFSET_ONLY, kColA},
      {"stagePreset", kColA, co::OPRF_stagePreset, ll::ValueType::U32, SND_OUTPUT_STAGE_TELEVISION, kColA},
      {"priority", kColB, co::OPRF_priority, ll::ValueType::U32, 1u, kColB},
      {"latencyOffsetMs", kColA, co::OPRF_latencyOffsetMs, ll::ValueType::F32, indep::F32Bits(50.0f), kColA},
      {"stageAmount", kColA, co::OPRF_stageAmount, ll::ValueType::F32, indep::F32Bits(0.75f), kColA},
      {"transitionMs", kColA, co::OPRF_transitionMs, ll::ValueType::F32, indep::F32Bits(60.0f), kColA},
  };
  std::vector<std::uint32_t> expected;
  for (const Col& c : cols) {
    const snd_output_profile_state pre = g.S();
    const std::uint32_t cc = pre.change_count;
    SND_CHECK_EQ(t.Ack(t.c->SetValue(Cell(c.row, c.column, c.vt, c.value))), SND_OK);
    SND_CHECK_MSG(Until(g.f, [&] { return g.S().change_count == cc + 1u; }), "%s: the write did not switch", c.name);
    SND_REQUIRE(g.Settle());
    const snd_output_profile_state post = g.S();
    SND_CHECK_MSG(post.change_count == cc + 1u, "%s: change_count %u -> %u", c.name, cc, post.change_count);
    SND_CHECK_MSG(post.profile == c.expect, "%s: profile %08x, expected %08x", c.name, post.profile, c.expect);
    if (c.column == co::OPRF_transitionMs) {  // only the switch's own transition changes: the new value
      SND_CHECK_NEAR(post.transition_seconds, 0.060, 1e-6);
    } else {
      SND_CHECK_MSG(!SameStateButSwitch(pre, post), "%s: the state did not change", c.name);
    }
    expected.push_back(post.profile);
    SND_CHECK_EQ(t.Ack(t.c->RevertValue(Cell(c.row, c.column, c.vt, 0))), SND_OK);
    SND_CHECK_MSG(Until(g.f, [&] { return g.S().change_count == cc + 2u; }), "%s: RevertValue did not switch back",
                  c.name);
    SND_REQUIRE(g.Settle());
    SND_CHECK_MSG(SameStateButSwitch(initial, g.S()), "%s after RevertValue:\ninitial %s\nnow     %s", c.name,
                  Describe(initial).c_str(), Describe(g.S()).c_str());
    expected.push_back(g.S().profile);
  }
  // flags: not read by the selection. Negative check: the write is applied (its Ack, then a SetValue barrier), then
  // a few more blocks render (§9.6: re-selection happens in the next block).
  {
    const snd_output_profile_state pre = g.S();
    SND_CHECK_EQ(t.Ack(t.c->SetValue(Cell(kColA, co::OPRF_flags, ll::ValueType::U32, 0xFFFFFFFFu))), SND_OK);
    SND_REQUIRE(Barrier(t));
    g.f.Steps(4);
    SND_CHECK_MSG(SameState(pre, g.S()), "flags: the write changed the state:\nbefore %s\nnow    %s",
                  Describe(pre).c_str(), Describe(g.S()).c_str());
    SND_CHECK_EQ(t.Ack(t.c->RevertValue(Cell(kColA, co::OPRF_flags, ll::ValueType::U32, 0))), SND_OK);
    SND_REQUIRE(Barrier(t));
    g.f.Steps(4);
    SND_CHECK(SameState(pre, g.S()));
  }
  // A last known switch marks the end of the log: once it arrived, every earlier event has arrived too.
  {
    const std::uint32_t cc = g.S().change_count;
    SND_CHECK_EQ(t.Ack(t.c->SetValue(Cell(kColA, co::OPRF_spatialMode, ll::ValueType::U32, SND_SPATIAL_MODE_PAN))),
                 SND_OK);
    SND_CHECK(Until(g.f, [&] { return g.S().change_count == cc + 1u; }));
    expected.push_back(kColA);
  }
  V12_REQ(Until(g.f, [&] { return switches(nullptr) >= n0 + expected.size(); }),
          "OutputProfile events: %u after the start, expected %zu", switches(nullptr) - n0, expected.size());
  std::vector<std::uint32_t> slots;
  switches(&slots);
  const std::vector<std::uint32_t> got(slots.begin() + n0, slots.end());
  SND_CHECK_MSG(got.size() == expected.size(), "OutputProfile events: %zu, expected %zu (one per switch)", got.size(),
                expected.size());
  for (std::size_t i = 0; i < got.size() && i < expected.size(); ++i)
    SND_CHECK_MSG(got[i] == expected[i], "event %zu: profile %08x, expected %08x", i, got[i], expected[i]);
}

// §9.6: a live transitionMs of 0 or more (-0 too) is brought into [shortFadeFrames / rate, 10 s]; a negative one is
// "not authored" (the config's transition, 40 ms here). Each value differs from the previous resolved one, so each
// write is a switch whose transition_seconds is the new value.
SND_TEST(IndepV12Columns, LiveTransitionIsBroughtIntoItsRange) {
  Game g(DefaultRows());
  SND_REQUIRE_EQ(g.started, SND_OK);
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE_EQ(Headphones(g.f), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
  SND_REQUIRE(g.Settle());
  const double fade = double(ShortFadeFrames(g.f.cfg_)) / double(g.f.cfg_.sample_rate);  // 240 / 48000 = 5 ms
  struct Case {
    float ms;
    double seconds;
  };
  const Case cases[] = {{0.0f, fade},     {7.5f, 0.0075}, {1.0f, fade},   {10000.5f, 10.0},
                        {250.0f, 0.250},  {-0.5f, 0.040}, {4.0f, fade},   {20000.0f, 10.0},
                        {-1e-30f, 0.040}, {5.0f, 0.005}};
  for (const Case& c : cases) {
    const std::uint32_t cc = g.S().change_count;
    SND_CHECK_EQ(t.Ack(t.c->SetValue(Cell(kHp, co::OPRF_transitionMs, ll::ValueType::F32, indep::F32Bits(c.ms)))),
                 SND_OK);
    const bool switched = Until(g.f, [&] { return g.S().change_count == cc + 1u; });
    const snd_output_profile_state s = g.S();
    SND_CHECK_MSG(switched, "transitionMs %g: no switch", double(c.ms));
    SND_CHECK_MSG(std::fabs(double(s.transition_seconds) - c.seconds) <= 1e-6, "transitionMs %g -> %.9g s, expected %g",
                  double(c.ms), double(s.transition_seconds), c.seconds);
    SND_REQUIRE(g.Settle());
  }
}
