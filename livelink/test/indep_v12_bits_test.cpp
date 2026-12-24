// Independent tests, protocol 1.2 (WP-10, indep_v12), after the review fixes: values decided by their bits and the
// placements of the record Output.
//   - the four create-time config values are compared by their bits (livelink-protocol.md §9.5; D-239):
//     transitionMs -0 against +0 sets kReplayOutputConfig both ways, ApplyRecordedOutputConfig copies the bits,
//     each of the four values differing alone sets the condition;
//   - the transitionMs bound is decided on the bits (§9.4 field table; D-239 "DAZ の有り無しで同じ。core の作成時の
//     検査も同じ"; config.h for snd_create): the record reader, CheckRecordOutput, Replayer::Create, the System's
//     creation and snd_create give the same result with FTZ / DAZ off and on;
//   - Output before Begin, a second one, after the first start Cell, start Override or Arena: the reader reads the
//     records, the replay is SND_ERR_CORRUPT (§9.4).
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "indep_v12_replay_common.hpp"
#include "snd/ext/file_system.hpp"
#include "snd/ext/output_device.hpp"
#include "snd/mocks/memory_file_system.hpp"
#include "snd/mocks/null_output_device.hpp"
#include "snd/sonus.h"

namespace {

using namespace v12r;
namespace co = bf::col;

RecordSpec ShortHeadphones(float transitionMs) {
  RecordSpec s;
  s.cfg = Cfg(SND_OUTPUT_PROFILE_AUTO, 16u, SND_BINAURAL_QUALITY_PINNA, transitionMs);
  s.blocks = 8;
  s.before = [](Fixture& f, Recorded& r) {
    SND_REQUIRE_EQ(Headphones(f), SND_OK);
    StepRec(f, r);
  };
  return s;
}

bool OutputConfigFlag(const ReplayRun& rp) { return (rp.info.conditions & ll::kReplayOutputConfig) != 0u; }

// Replayer::Create only (no rendering), with FTZ / DAZ as given on the calling thread.
snd_result CreateOnly(const std::vector<std::uint8_t>& bytes, const snd_config& cfg, bool daz) {
  ll::ReplayDesc d;
  d.config = &cfg;
  d.allocator = &snd::base::DefaultAllocator();
  d.record = bytes.data();
  d.bytes = bytes.size();
  ll::Replayer* rp = nullptr;
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
  const int r = ll::Replayer::Create(d, &rp);
  snd::platform::RestoreFpControl(saved);
  ll::Replayer::Destroy(rp);
  return static_cast<snd_result>(r);
}

ll::RecordError ReaderError(const std::vector<std::uint8_t>& bytes, bool daz) {
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
  }
  snd::platform::RestoreFpControl(saved);
  return rr.Error();
}

// The transitionMs bit patterns and the verdict of §9.4 / config.h ("finite and in [0, 10000]"; below 0 decided by
// the bits: sign set and not -0 is below 0).
struct Pattern {
  std::uint32_t bits;
  bool ok;
  const char* what;
};
const Pattern kPatterns[] = {
    {0x80000001u, false, "-smallest subnormal"},
    {0x807FFFFFu, false, "-largest subnormal"},
    {0x80800000u, false, "-smallest normal"},
    {0x80000000u, true, "-0"},
    {0x00000000u, true, "+0"},
    {0x00000001u, true, "+smallest subnormal"},
    {0x461C4000u, true, "10000"},
    {0x461C4001u, false, "next float above 10000"},
};

}  // namespace

// §9.5 / D-239: the four create-time values are compared by their bits. A recording made with transitionMs -0 and
// replayed with +0 (and the reverse) sets kReplayOutputConfig (ReproducesRecordedRun false, BitExactExpected true);
// ApplyRecordedOutputConfig copies the bits, so a host config built with it never sets the condition; each of the four
// values differing alone sets it.
SND_TEST(IndepV12Bits, OutputConfigIsComparedByItsBits) {
  SND_REQUIRE_EQ(Bits(10000.0f), 0x461C4000u);  // the table above, derived by hand: 10000 = 1.220703125 * 2^13
  for (std::uint32_t recordedBits : {0x80000000u, 0x00000000u}) {
    const Recorded rec = RecordMidRun(ShortHeadphones(FloatOf(recordedBits)));
    SND_REQUIRE(rec.ok);
    bool found = false;
    const ll::RecordOutput o = OutputOf(rec.bytes, &found);
    SND_REQUIRE(found);
    SND_CHECK_EQ(Bits(o.transitionMs), recordedBits);
    snd_config helper = lltest::Config();
    helper.output_profile_transition_ms = 123.0f;
    ll::ApplyRecordedOutputConfig(&o, &helper);
    SND_CHECK_EQ(Bits(helper.output_profile_transition_ms), recordedBits);
    const ReplayRun same = Replay(rec, helper);
    SND_REQUIRE_EQ(same.created, SND_OK);
    SND_CHECK_MSG(!OutputConfigFlag(same), "recorded 0x%08x, host built with the helper: conditions 0x%x",
                  recordedBits, same.info.conditions);
    SND_CHECK(same.reproduces);
    snd_config other = helper;
    other.output_profile_transition_ms = FloatOf(recordedBits ^ 0x80000000u);  // the other zero
    const ReplayRun diff = Replay(rec, other);
    SND_REQUIRE_EQ(diff.created, SND_OK);
    SND_CHECK_MSG(OutputConfigFlag(diff), "recorded 0x%08x, host 0x%08x: kReplayOutputConfig not set", recordedBits,
                  Bits(other.output_profile_transition_ms));
    SND_CHECK(!diff.reproduces);
    SND_CHECK(diff.bitExact);
  }
  // Each of the four alone (recording: AUTO, 16 voices, PINNA, 40 ms).
  const Recorded rec = RecordMidRun(ShortHeadphones(40.0f));
  SND_REQUIRE(rec.ok);
  const snd_config base = HostConfigOf(rec);
  SND_REQUIRE(!OutputConfigFlag(Replay(rec, base)));
  struct One {
    const char* what;
    void (*edit)(snd_config&);
  };
  const One ones[] = {
      {"mode MANUAL", [](snd_config& c) { c.output_profile_mode = SND_OUTPUT_PROFILE_MANUAL; }},
      {"mode OFF", [](snd_config& c) { c.output_profile_mode = SND_OUTPUT_PROFILE_OFF; }},
      {"max_binaural_voices 15", [](snd_config& c) { c.max_binaural_voices = 15u; }},
      {"max_binaural_voices 0", [](snd_config& c) { c.max_binaural_voices = 0u; }},
      {"binaural_quality BASIC", [](snd_config& c) { c.binaural_quality = SND_BINAURAL_QUALITY_BASIC; }},
      {"transition one ulp above 40", [](snd_config& c) { c.output_profile_transition_ms = std::nextafter(40.0f, 1e9f); }},
  };
  for (const One& k : ones) {
    snd_config c = base;
    k.edit(c);
    const ReplayRun rp = Replay(rec, c);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_CHECK_MSG(OutputConfigFlag(rp), "%s: kReplayOutputConfig not set (conditions 0x%x)", k.what, rp.info.conditions);
    SND_CHECK_MSG(!rp.reproduces, "%s: ReproducesRecordedRun true", k.what);
  }
}

// §9.4 transitionMs row and D-239: the bound is decided on the bits, the same with FTZ / DAZ off and on, for the
// record reader (BadSections), CheckRecordOutput, Replayer::Create (SND_ERR_CORRUPT) and the System's creation (core's
// create-time check "も同じ"; config.h: SND_ERR_INVALID_ARGUMENT).
SND_TEST(IndepV12Bits, TransitionBoundIsDecidedOnTheBits) {
  const bool daz = DazAvailable();
  if (!daz) snd::test::Note("no FTZ / DAZ control on this CPU: the DAZ half is not run");
  RecordSpec s = ShortHeadphones(40.0f);
  const Recorded rec = RecordMidRun(s);
  SND_REQUIRE(rec.ok);
  std::vector<Rec> idx;
  SND_REQUIRE(Index(rec.bytes, &idx));
  const Rec* out = Find(idx, ll::kRecordOutput);
  SND_REQUIRE(out != nullptr && out->bytes == sizeof(ll::RecordOutput));
  bool found = false;
  const ll::RecordOutput good = OutputOf(rec.bytes, &found);
  SND_REQUIRE(found);
  const snd_config host = Cfg();  // fixed: only the record's check decides Create here
  for (const Pattern& p : kPatterns) {
    ll::RecordOutput o = good;
    o.transitionMs = FloatOf(p.bits);
    std::vector<std::uint8_t> v = rec.bytes;
    std::memcpy(v.data() + out->offset, &o, sizeof(o));
    snd_result coreCode[2] = {SND_OK, SND_OK};
    for (int d = 0; d < 2; ++d) {
      if (d == 1 && !daz) continue;
      const bool on = d == 1;
      char what[96];
      std::snprintf(what, sizeof(what), "transitionMs 0x%08x (%s), DAZ %s", p.bits, p.what, on ? "on" : "off");
      bool check = false;
      {
        const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(on);
        SND_CHECK(snd::platform::FlushDenormalsEnabled() == on);
        check = ll::CheckRecordOutput(o);
        snd::platform::RestoreFpControl(saved);
      }
      SND_CHECK_MSG(check == p.ok, "%s: CheckRecordOutput %d", what, check ? 1 : 0);
      const ll::RecordError e = ReaderError(v, on);
      SND_CHECK_MSG(p.ok ? e == ll::RecordError::None : e == ll::RecordError::BadSections, "%s: reader %s", what,
                    ll::RecordErrorName(e));
      const snd_result c = CreateOnly(v, host, on);
      SND_CHECK_MSG(c == (p.ok ? SND_OK : SND_ERR_CORRUPT), "%s: Replayer::Create %d", what, c);
      // The System's creation with this config value.
      snd_config cfg = Cfg();
      cfg.output_profile_transition_ms = FloatOf(p.bits);
      {
        const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(on);
        Fixture f(Hooks::None, cfg);
        snd::platform::RestoreFpControl(saved);
        coreCode[d] = f.created;
      }
      SND_CHECK_MSG((coreCode[d] == SND_OK) == p.ok, "%s: System::Create %d", what, coreCode[d]);
      if (!p.ok) SND_CHECK_MSG(coreCode[d] == SND_ERR_INVALID_ARGUMENT, "%s: System::Create %d", what, coreCode[d]);
    }
    if (daz) SND_CHECK_MSG(coreCode[0] == coreCode[1], "0x%08x: System::Create %d without DAZ, %d with", p.bits,
                           coreCode[0], coreCode[1]);
  }
}

// config.h (output_profile_transition_ms "finite and in [0, 10000], else SND_ERR_INVALID_ARGUMENT") through the C API:
// the result of snd_create does not depend on FTZ / DAZ of the calling thread.
SND_TEST(IndepV12Bits, SndCreateTransitionBoundIsTheSameWithDaz) {
  const bool daz = DazAvailable();
  if (!daz) snd::test::Note("no FTZ / DAZ control on this CPU: the DAZ half is not run");
  for (const Pattern& p : kPatterns) {
    snd_result code[2] = {SND_OK, SND_OK};
    for (int d = 0; d < 2; ++d) {
      if (d == 1 && !daz) continue;
      snd_config cfg = lltest::Config();
      cfg.livelink.enabled = 0;
      cfg.output_profile_transition_ms = FloatOf(p.bits);
      snd::mock::NullOutputDevice dev;
      snd::mock::MemoryFileSystem fs;
      snd_output_device dt = snd::ToC(dev);
      snd_file_system ft = snd::ToC(fs);
      cfg.output.device = &dt;
      snd_system* sys = nullptr;
      const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(d == 1);
      code[d] = snd_create(&cfg, nullptr, &ft, &sys);
      snd::platform::RestoreFpControl(saved);
      if (code[d] != SND_OK) SND_CHECK(sys == nullptr);
      snd_destroy(sys);
      SND_CHECK_MSG(code[d] == (p.ok ? SND_OK : SND_ERR_INVALID_ARGUMENT), "0x%08x (%s), DAZ %s: snd_create %d",
                    p.bits, p.what, d == 1 ? "on" : "off", code[d]);
    }
    if (daz) SND_CHECK_MSG(code[0] == code[1], "0x%08x: snd_create %d without DAZ, %d with", p.bits, code[0], code[1]);
  }
}

// §9.4: "Begin の前、2 つ目、最初の Cell / Override / Arena の後にあれば再生は SND_ERR_CORRUPT（読み手はどの種別の
// 位置も調べないので、これらの並びも読める）". One recording with start Cells and no Override, one with a start
// Override and no Cell (so each condition is seen alone).
SND_TEST(IndepV12Bits, MisplacedOutputIsCorruptButReadable) {
  for (bool cells : {true, false}) {
    RecordSpec s;
    s.blocks = 8;
    if (cells) {
      s.before = [](Fixture& f, Recorded& r) {
        SND_REQUIRE_EQ(EditCell(f, r, kForced, co::OPRF_priority, ll::ValueType::U32, 7u), SND_OK);
        SND_REQUIRE_EQ(EditCell(f, r, kSpk, co::OPRF_stageAmount, ll::ValueType::F32, Bits(0.75f)), SND_OK);
      };
    } else {
      s.before = [](Fixture& f, Recorded&) { OverrideThroughTheLink(f, HpOverride()); };
    }
    const Recorded rec = RecordMidRun(s);
    SND_REQUIRE(rec.ok);
    const char* what = cells ? "cells only" : "override only";
    V12_REQUIRE_MSG(cells ? (rec.cells >= 2u && rec.overrides == 0u) : (rec.cells == 0u && rec.overrides == 1u),
                    "%s: test assumption: %u cells, %u overrides", what, rec.cells, rec.overrides);
    const snd_config host = HostConfigOf(rec);
    std::vector<Rec> idx;
    SND_REQUIRE(Index(rec.bytes, &idx));
    const Rec* out = Find(idx, ll::kRecordOutput);
    const Rec* begin = Find(idx, ll::kRecordBegin);
    SND_REQUIRE(out != nullptr && begin != nullptr);
    const std::vector<std::uint8_t> o(rec.bytes.begin() + static_cast<std::ptrdiff_t>(out->offset),
                                      rec.bytes.begin() + static_cast<std::ptrdiff_t>(out->offset + out->bytes));
    SND_CHECK_EQ(CreateOnly(rec.bytes, host, false), SND_OK);
    const std::vector<std::uint8_t> without = Without(rec.bytes, *out);
    std::vector<Rec> w;
    SND_REQUIRE(Index(without, &w));
    const std::uint32_t startKind = cells ? ll::kRecordCell : ll::kRecordOverride;
    const Rec* firstStart = Find(w, startKind);
    const Rec* firstArena = Find(w, static_cast<std::uint32_t>(ll::RecordKind::Arena));
    SND_REQUIRE(firstStart != nullptr && firstArena != nullptr);
    struct Moved {
      const char* where;
      std::vector<std::uint8_t> bytes;
    };
    std::vector<Moved> moved;
    moved.push_back({"after the first start record", Insert(without, firstStart->offset + firstStart->bytes, o.data(), o.size())});
    moved.push_back({"before Begin", Insert(without, begin->offset, o.data(), o.size())});
    moved.push_back({"a second one", Insert(rec.bytes, out->offset + out->bytes, o.data(), o.size())});
    moved.push_back({"after the first Arena", Insert(without, firstArena->offset + firstArena->bytes, o.data(), o.size())});
    if (cells) {  // after the last start Cell too (still before the first Arena)
      const Rec* second = Find(w, ll::kRecordCell, 1);
      SND_REQUIRE(second != nullptr);
      moved.push_back({"after the second start Cell", Insert(without, second->offset + second->bytes, o.data(), o.size())});
    }
    for (const Moved& m : moved) {
      const ll::RecordError e = ReaderError(m.bytes, false);
      SND_CHECK_MSG(e == ll::RecordError::None, "%s, Output %s: reader %s", what, m.where, ll::RecordErrorName(e));
      const snd_result r = CreateOnly(m.bytes, host, false);
      SND_CHECK_MSG(r == SND_ERR_CORRUPT, "%s, Output %s: Replayer::Create %d", what, m.where, r);
    }
  }
}
