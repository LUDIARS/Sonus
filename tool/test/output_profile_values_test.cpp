// Output profiles in the tool (WP-11), the members' values: how the editor and the build read and write numbers
// (null and absent members, the build's reading of a member, subnormals and the float bounds) and that none of it
// depends on the thread's FTZ / DAZ. Split from output_profile_editor_test.cpp (same rig: output_profile_rig.hpp)
// so that each file stays within the static analysis time limit.
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <thread>

#include "doc_fixture.hpp"
#include "live_fixture.hpp"
#include "output_profile_rig.hpp"
#include "snd/buildtool/float_conversion.hpp"
#include "snd/core/core.hpp"
#include "snd/format/bank_check.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/output_profile_editor.hpp"

using namespace snd::tool;
using namespace snd::tool::oprftest;
using namespace doctest;
namespace bf = snd::bank_format;
namespace ll = snd::livelink;
namespace prof = snd::core::profile;

// A negative subnormal written live into the game's cells (a value the build refuses, the live rule takes any
// finite value): the game's selection applies stageAmount as +0 and treats transitionMs as not authored,
// whatever the DAZ / FTZ state of the thread that renders (livelink-protocol.md §9.6).
SND_TEST(OutputProfileEditor, NegativeSubnormalLiveCellsReadTheSameWithAndWithoutDaz) {
  for (int daz = 0; daz < 2; ++daz) {
    std::map<std::string, std::string> files = ProfileFiles();
    files["outputProfiles/Room.json"] = File("Room", G(60), "\"deviceKinds\": [\"unknown\"], \"stage\": \"off\", \"transitionMs\": 40");
    ProfileRig rig(files);
    SND_REQUIRE(rig.ok);
    SND_REQUIRE(rig.Connect());
    SND_REQUIRE(rig.Live());
    WithDaz(daz == 1, [&] {
      SND_REQUIRE(rig.Settle());
      ll::Client* c = rig.conn.client();
      auto write = [&](std::uint16_t column, std::uint32_t bits) {
        ll::SetValue m{};
        m.runtimeId = snd::HashId("Room");
        m.chunk = bf::chunk::OPRF;
        m.column = column;
        m.valueType = static_cast<std::uint32_t>(ll::ValueType::F32);
        m.value = bits;
        const std::uint32_t seq = c->SetValue(m, true);
        std::int32_t result = -1;
        SND_REQUIRE(rig.Run([&] { return c->TakeAck(seq, &result); }));
        SND_CHECK_EQ(result, SND_OK);
      };
      write(bf::col::OPRF_stageAmount, 0x80000001u);
      SND_CHECK(rig.Run([&] { return Bits(rig.State().stage_amount) == 0u; }));  // +0, not -0 and not the old 1
      // transitionMs not authored: the next switch takes the config's time (250 ms), not 40 ms.
      write(bf::col::OPRF_transitionMs, 0x807FFFFFu);
      ll::SetValue spatial{};
      spatial.runtimeId = snd::HashId("Room");
      spatial.chunk = bf::chunk::OPRF;
      spatial.column = bf::col::OPRF_spatialMode;
      spatial.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
      spatial.value = SND_SPATIAL_MODE_BINAURAL;
      c->SetValue(spatial, false);
      SND_CHECK(rig.Run([&] { return rig.State().spatial_requested == SND_SPATIAL_MODE_BINAURAL; }));
      SND_CHECK_EQ(Bits(rig.State().transition_seconds), Bits(rig.engine->config().output_profile_transition_ms / 1000.0f));
    });
    if (daz == 1) {
#if !defined(OPE_HAVE_MXCSR)
      std::printf("no MXCSR on this target: the DAZ pass ran nothing\n");
#endif
    }
  }
}

// The doc build refuses a negative subnormal stageAmount / transitionMs (a build error naming the profile),
// with DAZ on and off; -0 and the range ends pass.
SND_TEST(OutputProfileEditor, DocBuildRefusesNegativeSubnormalsWithAndWithoutDaz) {
  // The number is put into the document with DAZ off (the document's own number text is not what this
  // checks); the build runs with DAZ / FTZ off and on.
  for (const char* member : {"stageAmount", "transitionMs"}) {
    for (double value : {-1.401298464324817e-45, -4.9e-324, -2.2250738585072009e-308, -1e-40}) {
      ProjectDocument doc;
      LoadProfiles(doc);
      SND_REQUIRE(doc.SetNumber(G(50), member, value));
      for (int daz = 0; daz < 2; ++daz) {
        WithDaz(daz == 1, [&] {
          const DocBuild b = BuildDocument(doc);
          SND_CHECK_MSG(!b.ok, "%s = %g built (DAZ %d)", member, value, daz);
          bool named = false;
          for (const DocIssue& i : b.issues) named = named || (i.error && i.guid == G(50));
          SND_CHECK_MSG(named, "%s = %g: no error on the profile (DAZ %d)", member, value, daz);
        });
      }
    }
    for (double value : {-0.0, 0.0, 1.0}) {
      ProjectDocument doc;
      LoadProfiles(doc);
      SND_REQUIRE(doc.SetNumber(G(50), member, value));
      for (int daz = 0; daz < 2; ++daz) {
        WithDaz(daz == 1, [&] { SND_CHECK_MSG(BuildDocument(doc).ok, "%s = %g refused (DAZ %d)", member, value, daz); });
      }
    }
  }
}

// --- fixes after the independent tests (W1, W2, W4) ---------------------------------------------------------

// W1: a member that is null reads as absent; setting its default (none / not authored / inherit / any) writes
// nothing (D-177), it does not remove the null in a step of its own.
SND_TEST(OutputProfileEditor, NullMembersTakeTheirDefaultWithoutAStep) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Nulls.json"] =
      File("Nulls", G(61),
           "\"deviceKinds\": [\"spdif\"], \"transports\": null, \"speakerLayouts\": null, \"snapshot\": null, \"spatial\": null, "
           "\"latency\": null, \"latencyOffsetMs\": null, \"stage\": null, \"stageAmount\": null, \"transitionMs\": null, "
           "\"priority\": null");
  ProjectDocument doc;
  LoadProfiles(doc, files);
  OutputProfileEditor ed(doc);
  const std::string p = G(61);
  const std::uint64_t rev = doc.revision();
  const std::size_t steps = doc.UndoCount();
  SND_CHECK(ed.SetTransitionMs(p, std::nullopt));
  SND_CHECK(ed.SetSnapshot(p, ""));
  SND_CHECK(ed.SetTransports(p, {}));
  SND_CHECK(ed.SetSpeakerLayouts(p, {}));
  SND_CHECK(ed.SetSpatial(p, SND_SPATIAL_MODE_INHERIT));
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_INHERIT, 0.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_INHERIT, 1.0f));
  SND_CHECK(ed.SetPriority(p, 0));
  SND_CHECK_EQ(doc.revision(), rev);
  SND_CHECK_EQ(doc.UndoCount(), steps);
  // The members are still there as null (the file is not rewritten).
  SND_CHECK(doc.Find(p)->doc.Find("transitionMs") != nullptr && doc.Find(p)->doc.Find("transitionMs")->IsNull());
  SND_CHECK(doc.Find(p)->doc.Find("snapshot") != nullptr && doc.Find(p)->doc.Find("snapshot")->IsNull());
  // Another value replaces the null (one step).
  SND_REQUIRE(ed.SetTransitionMs(p, 40.0f));
  SND_CHECK_EQ(doc.UndoCount(), steps + 1u);
  SND_CHECK_EQ(NumberAt(doc.Find(p)->doc, "transitionMs", -1.0), 40.0);
}

// W2: subnormal amounts are written as the build reads them, whatever the thread's FTZ / DAZ: the bank holds the
// float the setter was given (bit for bit), Get reads it back, and the same value again writes nothing.
SND_TEST(OutputProfileEditor, SubnormalValuesAreWrittenTheSameWithAndWithoutDaz) {
  const std::uint32_t amountBits = 0x00000001u, transitionBits = 0x007FFFFFu, offsetBits = 0x80000001u;
  for (int daz = 0; daz < 2; ++daz) {
    ProjectDocument doc;
    LoadProfiles(doc);
    OutputProfileEditor ed(doc);
    const std::string p = G(50);
    WithDaz(daz == 1, [&] {
      SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, FromBits(amountBits)));
      SND_REQUIRE(ed.SetTransitionMs(p, FromBits(transitionBits)));
      SND_REQUIRE(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, FromBits(offsetBits)));
      OutputProfileValues v;
      SND_REQUIRE(ed.Get(p, &v));
      SND_CHECK_MSG(Bits(v.stageAmount) == amountBits, "stageAmount %08x (DAZ %d)", Bits(v.stageAmount), daz);
      SND_CHECK_MSG(v.transitionMs.has_value() && Bits(*v.transitionMs) == transitionBits, "transitionMs (DAZ %d)", daz);
      SND_CHECK_MSG(Bits(v.latencyOffsetMs) == offsetBits, "latencyOffsetMs %08x (DAZ %d)", Bits(v.latencyOffsetMs), daz);
      const std::size_t steps = doc.UndoCount();
      SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, FromBits(amountBits)));
      SND_CHECK(ed.SetTransitionMs(p, FromBits(transitionBits)));
      SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, FromBits(offsetBits)));
      SND_CHECK_EQ(doc.UndoCount(), steps);
    });
    // The build (DAZ off) reads the same bits.
    const DocBuild b = BuildDocument(doc);
    SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
    const ParsedBank* v = b.FindBank("Main")->view();
    const std::uint32_t row = v->FindId(bf::chunk::OPRF, snd::HashId("Phones"));
    SND_REQUIRE(row != bf::kNone);
    SND_CHECK_MSG(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_stageAmount, row)) == amountBits, "bank stageAmount (DAZ %d)", daz);
    SND_CHECK_MSG(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_transitionMs, row)) == transitionBits, "bank transitionMs (DAZ %d)",
                  daz);
    SND_CHECK_MSG(Bits(v->F32(bf::chunk::OPRF, bf::col::OPRF_latencyOffsetMs, row)) == offsetBits,
                  "bank latencyOffsetMs (DAZ %d)", daz);
  }
}

// W2 (document.cpp, from 979a121): the number text and the float conversions are decided on the bits. Expected
// texts are the shortest decimals that read back as the double (C strtod); expected float bits from the rounding
// rule (2^-149 units, nearest, ties to even): 1e-40 / 2^-149 = 71362.38... -> 71362 = 0x116C2.
SND_TEST(OutputProfileEditor, NumberTextAndFloatConversionsDoNotDependOnDaz) {
  for (int daz = 0; daz < 2; ++daz) {
    WithDaz(daz == 1, [&] {
      SND_CHECK_EQ(FormatNumber(-4.9e-324), std::string("-5e-324"));
      SND_CHECK_EQ(FormatNumber(4.9e-324), std::string("5e-324"));
      SND_CHECK_EQ(FormatNumber(1e-310), std::string("1e-310"));
      SND_CHECK_EQ(FormatNumber(-0.0), std::string("-0"));
      SND_CHECK_EQ(FormatNumber(0.0), std::string("0"));
      SND_CHECK_EQ(FormatNumber(0.1), std::string("0.1"));
      SND_CHECK_EQ(FormatNumber(-1000.0), std::string("-1000"));
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(1e-40)), 0x000116C2u);
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(-1e-40)), 0x800116C2u);
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(-4.9e-324)), 0x80000000u);
      SND_CHECK_EQ(Bits(snd::buildtool::ToFloat(0.1)), Bits(0.1f));
      SND_CHECK(FloatToNumber(FromBits(0x00000001u)) == 0x1p-149);
      SND_CHECK(FloatToNumber(FromBits(0x807FFFFFu)) == -0x0.fffffep-126);
      SND_CHECK(FloatToNumber(0.1f) == 0.100000001490116119384765625);
    });
  }
}

// editor-3: DAZ alone and FTZ alone. DAZ alone: the setters write the subnormal they were given (±0x00000001,
// 0x000116C2) and Get reads it back. FTZ alone: replacing a stored 1e-40 (0x000116C2) by 0 is a change (a
// conversion that flushes would read the stored number as 0 already and write nothing).
SND_TEST(OutputProfileEditor, DazAloneAndFtzAloneDoNotChangeWhatIsWritten) {
  for (unsigned csr : {0x0040u, 0x8000u}) {
    ProjectDocument doc;
    LoadProfiles(doc);
    OutputProfileEditor ed(doc);
    const std::string p = G(50);
    WithCsr(csr, [&] {
      for (std::uint32_t bits : {0x00000001u, 0x000116C2u}) {
        SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, FromBits(bits)));
        SND_REQUIRE(ed.SetTransitionMs(p, FromBits(bits)));
        OutputProfileValues v;
        SND_REQUIRE(ed.Get(p, &v));
        SND_CHECK_MSG(Bits(v.stageAmount) == bits, "stageAmount %08x, want %08x (csr %04x)", Bits(v.stageAmount), bits, csr);
        SND_CHECK_MSG(v.transitionMs.has_value() && Bits(*v.transitionMs) == bits, "transitionMs (csr %04x)", csr);
      }
      for (std::uint32_t bits : {0x00000001u, 0x80000001u}) {
        SND_REQUIRE(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, FromBits(bits)));
        OutputProfileValues v;
        SND_REQUIRE(ed.Get(p, &v));
        SND_CHECK_MSG(Bits(v.latencyOffsetMs) == bits, "latencyOffsetMs %08x, want %08x (csr %04x)", Bits(v.latencyOffsetMs),
                      bits, csr);
      }
      // 1e-40 stored, then 0: one step, and the document holds 0.
      SND_REQUIRE(doc.SetNumber(p, "stageAmount", 1e-40));
      const std::size_t steps = doc.UndoCount();
      SND_REQUIRE(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 0.0f));
      SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "setting 0 over 1e-40 wrote %zu steps (csr %04x)", doc.UndoCount() - steps, csr);
      SND_CHECK_EQ(doc.Find(p)->doc.Find("stageAmount")->text, std::string("0"));
    });
  }
}

// editor-6: "the same value" is decided as the build reads the member. A priority literal the build refuses ("-0",
// "1e3", "5.0", "1e400") is rewritten (one step) even when its value equals the requested one; a non-finite float
// member (±1e400) is never "the same" as 0. After each set the document builds.
SND_TEST(OutputProfileEditor, MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame) {
  struct Case {
    const char* literal;
    std::uint32_t priority;
    const char* written;
  };
  for (const Case& c : {Case{"-0", 0, "0"}, Case{"1e3", 1000, "1000"}, Case{"5.0", 5, "5"}, Case{"1e400", 0, "0"}}) {
    std::map<std::string, std::string> files = ProfileFiles();
    files["outputProfiles/HdmiHigh.json"] = File("HdmiHigh", G(56), std::string("\"deviceKinds\": [\"hdmi\"], \"priority\": ") + c.literal);
    ProjectDocument doc;
    LoadProfiles(doc, files);
    SND_CHECK_MSG(!BuildDocument(doc).ok, "priority %s builds", c.literal);
    OutputProfileEditor ed(doc);
    const std::size_t steps = doc.UndoCount();
    SND_REQUIRE(ed.SetPriority(G(56), c.priority));
    SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "priority %s: %zu steps", c.literal, doc.UndoCount() - steps);
    const json::Value* pv = doc.Find(G(56))->doc.Find("priority");
    SND_CHECK_MSG(pv != nullptr && pv->text == c.written, "priority %s written as '%s'", c.literal, pv != nullptr ? pv->text.c_str() : "");
    const DocBuild b = BuildDocument(doc);
    SND_CHECK_MSG(b.ok, "priority %s: %s", c.literal, Dump(b.issues).c_str());
  }
  for (const char* member : {"latencyOffsetMs", "stageAmount", "transitionMs"}) {
    for (const char* literal : {"1e400", "-1e400"}) {
      std::map<std::string, std::string> files = ProfileFiles();
      files["outputProfiles/HdmiHigh.json"] =
          File("HdmiHigh", G(56), std::string("\"deviceKinds\": [\"hdmi\"], \"") + member + "\": " + literal);
      ProjectDocument doc;
      LoadProfiles(doc, files);
      SND_CHECK_MSG(!BuildDocument(doc).ok, "%s %s builds", member, literal);
      OutputProfileEditor ed(doc);
      const std::size_t steps = doc.UndoCount();
      const std::string m = member;
      const bool ok = m == "latencyOffsetMs"   ? ed.SetLatency(G(56), SND_LATENCY_POLICY_INHERIT, 0.0f)
                      : m == "stageAmount"     ? ed.SetStage(G(56), SND_OUTPUT_STAGE_INHERIT, 0.0f)
                                               : ed.SetTransitionMs(G(56), 0.0f);
      SND_REQUIRE(ok);
      SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "%s %s -> 0: %zu steps", member, literal, doc.UndoCount() - steps);
      SND_CHECK_EQ(doc.Find(G(56))->doc.Find(member)->text, std::string("0"));
      const DocBuild b = BuildDocument(doc);
      SND_CHECK_MSG(b.ok, "%s %s: %s", member, literal, Dump(b.issues).c_str());
    }
  }
  // Final review, tooling-1: a number the build refuses for its range (decided on the double, before the
  // narrowing) whose float is in range (or is the value set) is not the same value either: one undo step, the
  // canonical text, and a document that builds.
  struct RangeCase {
    const char* member;
    const char* literal;
    float value;
    const char* written;
  };
  for (const RangeCase& c : {RangeCase{"stageAmount", "1.0000000000000002", 1.0f, "1"},
                             RangeCase{"latencyOffsetMs", "1000.0000000000001", 1000.0f, "1000"},
                             RangeCase{"latencyOffsetMs", "1000.00003", 1000.0f, "1000"},
                             RangeCase{"latencyOffsetMs", "-1000.0000000000001", -1000.0f, "-1000"},
                             RangeCase{"transitionMs", "10000.000000000002", 10000.0f, "10000"},
                             RangeCase{"stageAmount", "-1e-300", -0.0f, "-0"}}) {
    std::map<std::string, std::string> files = ProfileFiles();
    files["outputProfiles/HdmiHigh.json"] =
        File("HdmiHigh", G(56), std::string("\"deviceKinds\": [\"hdmi\"], \"") + c.member + "\": " + c.literal);
    ProjectDocument doc;
    LoadProfiles(doc, files);
    SND_CHECK_MSG(!BuildDocument(doc).ok, "%s %s builds", c.member, c.literal);
    OutputProfileEditor ed(doc);
    const std::size_t steps = doc.UndoCount();
    const std::string m = c.member;
    const bool ok = m == "latencyOffsetMs" ? ed.SetLatency(G(56), SND_LATENCY_POLICY_INHERIT, c.value)
                    : m == "stageAmount"   ? ed.SetStage(G(56), SND_OUTPUT_STAGE_INHERIT, c.value)
                                           : ed.SetTransitionMs(G(56), c.value);
    SND_REQUIRE(ok);
    SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "%s %s -> %g: %zu steps", c.member, c.literal, static_cast<double>(c.value),
                  doc.UndoCount() - steps);
    const json::Value* v = doc.Find(G(56))->doc.Find(c.member);
    SND_CHECK_MSG(v != nullptr && v->text == c.written, "%s %s written as '%s'", c.member, c.literal,
                  v != nullptr ? v->text.c_str() : "(absent)");
    const DocBuild b = BuildDocument(doc);
    SND_CHECK_MSG(b.ok, "%s %s: %s", c.member, c.literal, Dump(b.issues).c_str());
  }
  {  // Control: 0.99999999999999999 is the double 1 (in range), whose float is 1: Set(1) changes nothing.
    std::map<std::string, std::string> files = ProfileFiles();
    files["outputProfiles/HdmiHigh.json"] =
        File("HdmiHigh", G(56), "\"deviceKinds\": [\"hdmi\"], \"stageAmount\": 0.99999999999999999");
    ProjectDocument doc;
    LoadProfiles(doc, files);
    SND_CHECK(BuildDocument(doc).ok);
    OutputProfileEditor ed(doc);
    const std::size_t steps = doc.UndoCount();
    const std::uint64_t rev = doc.revision();
    SND_REQUIRE(ed.SetStage(G(56), SND_OUTPUT_STAGE_INHERIT, 1.0f));
    SND_CHECK_EQ(doc.UndoCount(), steps);
    SND_CHECK_EQ(doc.revision(), rev);
    SND_CHECK_EQ(doc.Find(G(56))->doc.Find("stageAmount")->text, std::string("0.99999999999999999"));
  }
  // Round 2, item 23 (review livelink-tool-3): the same on a thread with DAZ on (MXCSR DAZ, and FTZ + DAZ).
  // A negative double subnormal is refused by the build (decided on the bits) and must not count as the
  // -0 that is set: "the same meaning" of two numbers is decided on the bits too.
  for (const unsigned csr : {0x0040u, 0x8040u}) {
    for (const RangeCase& c : {RangeCase{"stageAmount", "-1e-320", -0.0f, "-0"}, RangeCase{"transitionMs", "-4.9e-324", -0.0f, "-0"}}) {
      std::map<std::string, std::string> files = ProfileFiles();
      files["outputProfiles/HdmiHigh.json"] =
          File("HdmiHigh", G(56), std::string("\"deviceKinds\": [\"hdmi\"], \"") + c.member + "\": " + c.literal);
      ProjectDocument doc;
      LoadProfiles(doc, files);
      SND_CHECK_MSG(!BuildDocument(doc).ok, "%s %s builds", c.member, c.literal);
      OutputProfileEditor ed(doc);
      const std::size_t steps = doc.UndoCount();
      const std::string m = c.member;
      bool ok = false;
      WithCsr(csr, [&] {
        ok = m == "stageAmount" ? ed.SetStage(G(56), SND_OUTPUT_STAGE_INHERIT, c.value) : ed.SetTransitionMs(G(56), c.value);
      });
      SND_REQUIRE(ok);
      SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "MXCSR %04x, %s %s -> -0: %zu steps", csr, c.member, c.literal,
                    doc.UndoCount() - steps);
      const json::Value* v = doc.Find(G(56))->doc.Find(c.member);
      SND_CHECK_MSG(v != nullptr && v->text == c.written, "MXCSR %04x, %s %s written as '%s'", csr, c.member, c.literal,
                    v != nullptr ? v->text.c_str() : "(absent)");
      const DocBuild b = BuildDocument(doc);
      SND_CHECK_MSG(b.ok, "MXCSR %04x, %s %s: %s", csr, c.member, c.literal, Dump(b.issues).c_str());
    }
  }
  // Round 2, item 42 (review code-1): a literal that underflows a double is refused by the build (from_chars:
  // out of range), so it is not the zero of the same sign that strtod reads: setting that zero rewrites it (one undo
  // step, the zero's text, a document that builds), with DAZ off and on.
  for (const unsigned csr : {0x0000u, 0x0040u, 0x8040u}) {
    for (const char* member : {"latencyOffsetMs", "stageAmount", "transitionMs"}) {
      struct ZeroCase {
        const char* literal;
        float value;
        const char* written;
      };
      for (const ZeroCase& c : {ZeroCase{"1e-400", 0.0f, "0"}, ZeroCase{"-1e-400", -0.0f, "-0"}, ZeroCase{"2e-324", 0.0f, "0"},
                                ZeroCase{"-2e-324", -0.0f, "-0"}}) {
        std::map<std::string, std::string> files = ProfileFiles();
        files["outputProfiles/HdmiHigh.json"] =
            File("HdmiHigh", G(56), std::string("\"deviceKinds\": [\"hdmi\"], \"") + member + "\": " + c.literal);
        ProjectDocument doc;
        LoadProfiles(doc, files);
        SND_CHECK_MSG(!BuildDocument(doc).ok, "%s %s builds", member, c.literal);
        OutputProfileEditor ed(doc);
        const std::size_t steps = doc.UndoCount();
        const std::string m = member;
        bool ok = false;
        WithCsr(csr, [&] {
          ok = m == "latencyOffsetMs" ? ed.SetLatency(G(56), SND_LATENCY_POLICY_INHERIT, c.value)
               : m == "stageAmount"   ? ed.SetStage(G(56), SND_OUTPUT_STAGE_INHERIT, c.value)
                                      : ed.SetTransitionMs(G(56), c.value);
        });
        SND_REQUIRE(ok);
        SND_CHECK_MSG(doc.UndoCount() == steps + 1u, "MXCSR %04x, %s %s -> %s: %zu steps", csr, member, c.literal, c.written,
                      doc.UndoCount() - steps);
        const json::Value* v = doc.Find(G(56))->doc.Find(member);
        SND_CHECK_MSG(v != nullptr && v->text == c.written, "MXCSR %04x, %s %s written as '%s'", csr, member, c.literal,
                      v != nullptr ? v->text.c_str() : "(absent)");
        const DocBuild b = BuildDocument(doc);
        SND_CHECK_MSG(b.ok, "MXCSR %04x, %s %s: %s", csr, member, c.literal, Dump(b.issues).c_str());
      }
    }
  }
}

// Round 2, item 23: the document layer's "same meaning" of two numbers does not depend on DAZ: two
// different subnormal literals, a subnormal and 0, and +0 / -0 are not the same; equal bits are.
SND_TEST(OutputProfileEditor, NumbersOfTheSameMeaningAreDecidedOnTheBits) {
  const json::Value a = Number(std::numeric_limits<double>::denorm_min()), b = Number(1e-320), z = Number(0.0),
                    nz = Number(-0.0), a2 = Number(std::numeric_limits<double>::denorm_min());
  for (const unsigned csr : {0x0000u, 0x0040u, 0x8040u}) {
    WithCsr(csr, [&] {
      SND_CHECK_MSG(!JsonSameMeaning(a, b), "MXCSR %04x: two subnormals the same", csr);
      SND_CHECK_MSG(!JsonSameMeaning(a, z), "MXCSR %04x: a subnormal and 0 the same", csr);
      SND_CHECK_MSG(!JsonSameMeaning(z, nz), "MXCSR %04x: +0 and -0 the same", csr);
      SND_CHECK_MSG(JsonSameMeaning(a, a2), "MXCSR %04x: equal bits not the same", csr);
    });
  }
  // Round 2, item 42: a literal the build refuses is the same only as the identical text.
  const json::Value under = json::MakeNumber("1e-400"), under2 = json::MakeNumber("1e-400"), nunder = json::MakeNumber("-1e-400"),
                    over = json::MakeNumber("1e400");
  for (const unsigned csr : {0x0000u, 0x0040u, 0x8040u}) {
    WithCsr(csr, [&] {
      SND_CHECK_MSG(!JsonSameMeaning(under, z), "MXCSR %04x: 1e-400 and 0 the same", csr);
      SND_CHECK_MSG(!JsonSameMeaning(nunder, nz), "MXCSR %04x: -1e-400 and -0 the same", csr);
      SND_CHECK_MSG(!JsonSameMeaning(z, under), "MXCSR %04x: 0 and 1e-400 the same", csr);
      SND_CHECK_MSG(!JsonSameMeaning(over, json::MakeNumber("2e400")), "MXCSR %04x: 1e400 and 2e400 the same", csr);
      SND_CHECK_MSG(JsonSameMeaning(under, under2), "MXCSR %04x: identical texts not the same", csr);
    });
  }
}

// editor-8: the bounds are inclusive and the next float past them is refused; setting the default on an absent
// member writes nothing; SetBank by GUID and by name.
SND_TEST(OutputProfileEditor, NextFloatBoundsDefaultsWhenAbsentAndSetBank) {
  ProjectDocument doc;
  livetest::LoadLive(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("P", G(1));
  SND_REQUIRE(!p.empty());
  const std::size_t steps = doc.UndoCount();
  const std::uint64_t rev = doc.revision();
  SND_CHECK(!ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, std::nextafter(1000.0f, INFINITY)));
  SND_CHECK(!ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, std::nextafter(-1000.0f, -INFINITY)));
  SND_CHECK(!ed.SetStage(p, SND_OUTPUT_STAGE_OFF, std::nextafter(1.0f, 2.0f)));
  SND_CHECK(!ed.SetStage(p, SND_OUTPUT_STAGE_OFF, std::nextafter(-0.0f, -1.0f)));
  SND_CHECK(!ed.SetTransitionMs(p, std::nextafter(10000.0f, INFINITY)));
  // The defaults on absent members: nothing written, the members stay absent.
  SND_CHECK(ed.SetPriority(p, 0));
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_INHERIT, 0.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_INHERIT, 1.0f));
  SND_CHECK(ed.SetSpatial(p, SND_SPATIAL_MODE_INHERIT));
  SND_CHECK(ed.SetTransports(p, {}));
  SND_CHECK(ed.SetSpeakerLayouts(p, {}));
  SND_CHECK(ed.SetSnapshot(p, ""));
  SND_CHECK(ed.SetTransitionMs(p, std::nullopt));
  SND_CHECK_EQ(doc.UndoCount(), steps);
  SND_CHECK_EQ(doc.revision(), rev);
  for (const char* m : {"priority", "latency", "latencyOffsetMs", "stage", "stageAmount", "spatial", "transports",
                        "speakerLayouts", "snapshot", "transitionMs"}) {
    SND_CHECK_MSG(doc.Find(p)->doc.Find(m) == nullptr, "%s written", m);
  }
  // The inclusive ends are taken.
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, 1000.0f));
  SND_CHECK(ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, -1000.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 1.0f));
  SND_CHECK(ed.SetStage(p, SND_OUTPUT_STAGE_OFF, 0.0f));
  SND_CHECK(ed.SetTransitionMs(p, 10000.0f));
  // SetBank: the same bank by GUID, the same bank written by name (no step, the text stays), a non-bank, another bank.
  json::Value bank2 = json::MakeObject();
  const std::string other = doc.Create("bank", "Other", &bank2);
  SND_REQUIRE(!other.empty());
  std::size_t s0 = doc.UndoCount();
  SND_CHECK(ed.SetBank(p, G(1)));
  SND_CHECK_EQ(doc.UndoCount(), s0);
  SND_REQUIRE(doc.Set(p, "bank", String("Main")));
  s0 = doc.UndoCount();
  SND_CHECK(ed.SetBank(p, G(1)));
  SND_CHECK_EQ(doc.UndoCount(), s0);
  SND_CHECK_EQ(StringAt(doc.Find(p)->doc, "bank"), std::string("Main"));
  SND_CHECK(!ed.SetBank(p, G(10)));  // an event
  SND_CHECK_EQ(doc.UndoCount(), s0);
  SND_CHECK(ed.SetBank(p, other));
  SND_CHECK_EQ(doc.UndoCount(), s0 + 1u);
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK_EQ(v.bank, other);
}
