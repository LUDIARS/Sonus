// Output profiles in the tool (WP-11): what the runtime would choose (Resolve, Matrix, Diagnostics), the member
// table and its live rules (the tool's live columns mirror core's).
// Split by theme (each file within the static analysis time limit; shared rig: output_profile_rig.hpp):
// the document kind and the editor model in output_profile_editor_test.cpp, what the runtime would choose and the
// member table in output_profile_resolve_test.cpp, live edits in output_profile_live_test.cpp, every OPRF column of
// a hand-made bank against core's edit rule in output_profile_live_columns_test.cpp, the members' values and the
// thread's FTZ / DAZ in output_profile_values_test.cpp, the device preview, the audition router and the event-log
// line in output_profile_router_test.cpp.
// Expected winners come from the selection rule of project-format.md "outputProfile" (specificity:
// transports 2 + speakerLayouts 1, then priority, then the later bank, then the row = name order).
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <thread>

#include "doc_fixture.hpp"
#include "live_fixture.hpp"
#include "output_profile_rig.hpp"
#include "snd/buildtool/bank_writer.hpp"
#include "snd/buildtool/float_conversion.hpp"
#include "snd/core/core.hpp"
#include "snd/format/bank_check.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/internal/notify.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/session.hpp"

using namespace snd::tool;
using namespace doctest;
namespace bf = snd::bank_format;
namespace ll = snd::livelink;
namespace prof = snd::core::profile;
using namespace snd::tool::oprftest;

// --- what the runtime would choose ----------------------------------------------------------------------
SND_TEST(OutputProfileEditor, ResolveAndMatrixFollowTheSelectionRule) {
  ProjectDocument doc;
  LoadProfiles(doc);
  OutputProfileEditor ed(doc);
  const DocBuild b = BuildDocument(doc);
  OPE_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  SND_CHECK_EQ(OutputProfileEditor::Candidates(b).size(), 7u);
  auto winner = [&](std::uint32_t kind, std::uint32_t transport, std::uint32_t layout) {
    const prof::Resolved r = ed.Resolve(b, prof::DeviceInput{kind, transport, layout, 2}, 2, SND_BINAURAL_PATH_VOICE);
    if (r.source != SND_OUTPUT_PROFILE_SOURCE_BANK) return std::string("builtin");
    const std::string g = ed.ProfileOfId(r.profile);
    return g.empty() ? std::string("?") : doc.Find(g)->name();
  };
  for (std::uint32_t layout : {kStereo, kSurround5}) {
    for (std::uint32_t k = 0; k < 18u; ++k) {
      std::string want = "builtin";
      if (k == SND_DEVICE_KIND_HEADPHONES || k == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES) want = "Phones";
      if (k == SND_DEVICE_KIND_SPEAKERS && layout == kSurround5) want = "Speakers5";
      if (k == SND_DEVICE_KIND_LINE_OUT) want = "TieA";
      if (k == SND_DEVICE_KIND_HDMI) want = "HdmiHigh";
      SND_CHECK_MSG(winner(k, SND_DEVICE_TRANSPORT_UNKNOWN, layout) == want, "kind %u layout %u: %s, want %s", k, layout,
                    winner(k, SND_DEVICE_TRANSPORT_UNKNOWN, layout).c_str(), want.c_str());
    }
  }
  // A transport-only row needs the transport named: headphones over usb pick the more specific row.
  SND_CHECK_EQ(winner(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, kStereo), std::string("PhonesUsb"));
  // The resolved fields of the winner.
  const prof::Resolved r = ed.Resolve(b, prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 2, SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(r.fields.snapshot, snd::HashId("Duck"));
  SND_CHECK_EQ(r.spatialEffective, static_cast<std::uint32_t>(SND_SPATIAL_MODE_BINAURAL));
  SND_CHECK_EQ(r.fields.stage, static_cast<std::uint32_t>(SND_OUTPUT_STAGE_OFF));
  SND_CHECK_EQ(Bits(r.fields.transitionSeconds), Bits(40.0f / 1000.0f));
  SND_CHECK_EQ(Bits(r.fields.latencyOffsetSeconds), Bits(12.5f / 1000.0f));
  // A 5.1 render has no per-voice binaural path: the effective mode falls back to pan.
  const prof::Resolved r6 =
      ed.Resolve(b, prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 6, SND_BINAURAL_PATH_VIRTUALISER);
  SND_CHECK_EQ(r6.profile, snd::HashId("Phones"));
  // The matrix: one row per kind.
  const std::vector<OutputProfileChoice> m = ed.Matrix(b, SND_DEVICE_TRANSPORT_UNKNOWN, kSurround5, 6, 2, SND_BINAURAL_PATH_VOICE);
  SND_REQUIRE_EQ(m.size(), 18u);
  SND_CHECK_EQ(m[SND_DEVICE_KIND_SPEAKERS].guid, G(52));
  SND_CHECK_EQ(m[SND_DEVICE_KIND_HDMI].guid, G(56));
  SND_CHECK(m[SND_DEVICE_KIND_SPDIF].guid.empty());
  SND_CHECK_EQ(m[SND_DEVICE_KIND_SPDIF].resolved.source, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_SOURCE_BUILTIN));
}

SND_TEST(OutputProfileEditor, DiagnosticsNameShadowedRowsAndNameOrderTies) {
  ProjectDocument doc;
  LoadProfiles(doc);
  OutputProfileEditor ed(doc);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE(b.ok);
  const std::vector<std::string> d = ed.Diagnostics(b);
  auto has = [&](const std::string& s) {
    for (const std::string& x : d) {
      if (x.find(s) != std::string::npos) return true;
    }
    return false;
  };
  SND_CHECK(has("'Hidden' never wins"));
  SND_CHECK(has("'HdmiHigh'"));
  SND_CHECK(has("'TieA' wins over 'TieB' by name order"));
  // Rows that win somewhere and are not tied are not listed.
  SND_CHECK(!has("'Phones' never"));
  SND_CHECK(!has("'PhonesUsb' never"));
  SND_CHECK(!has("'Speakers5'"));
  SND_CHECK(has("'TieB' never wins"));  // the loser of the tie wins nowhere
  SND_CHECK_EQ(d.size(), 3u);
  // Raising TieB's priority ends the tie and shadows TieA.
  SND_REQUIRE(ed.SetPriority(G(54), 1));
  const std::vector<std::string> d2 = ed.Diagnostics(BuildDocument(doc));
  bool tieAShadowed = false, tie = false;
  for (const std::string& x : d2) {
    tieAShadowed = tieAShadowed || x.find("'TieA' never wins") != std::string::npos;
    tie = tie || x.find("by name order") != std::string::npos;
  }
  SND_CHECK(tieAShadowed);
  SND_CHECK(!tie);
}

// --- member table and live rules -------------------------------------------------------------------
SND_TEST(OutputProfileEditor, EveryMemberIsALiveCellOfTheProfileRow) {
  ProjectDocument doc;
  LoadProfiles(doc);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE(b.ok);
  const struct {
    const char* member;
    std::uint16_t column;
    const char* guid;
  } rows[] = {
      {"deviceKinds", bf::col::OPRF_kindMask, "50"},       {"deviceKinds[1]", bf::col::OPRF_kindMask, "50"},
      {"transports", bf::col::OPRF_transportMask, "51"},   {"transports[0]", bf::col::OPRF_transportMask, "51"},
      {"speakerLayouts", bf::col::OPRF_layoutMask, "52"},  {"speakerLayouts[0]", bf::col::OPRF_layoutMask, "52"},
      {"snapshot", bf::col::OPRF_snapshot, "50"},          {"spatial", bf::col::OPRF_spatialMode, "50"},
      {"latency", bf::col::OPRF_latencyPolicy, "50"},      {"latencyOffsetMs", bf::col::OPRF_latencyOffsetMs, "50"},
      {"stage", bf::col::OPRF_stagePreset, "50"},          {"stageAmount", bf::col::OPRF_stageAmount, "52"},
      {"transitionMs", bf::col::OPRF_transitionMs, "50"},  {"priority", bf::col::OPRF_priority, "56"},
  };
  for (const auto& r : rows) {
    SND_CHECK_MSG(ClassifyMember("outputProfile", r.member) == FieldEffect::Column, "%s", r.member);
    const std::string g = G(static_cast<std::uint32_t>(std::stoul(r.guid)));
    const std::vector<CellRef> c = LocateField(b, doc, g, r.member);
    OPE_REQUIRE_MSG(c.size() == 1u, "%s: %zu cells", r.member, c.size());
    SND_CHECK_EQ(c[0].chunk, bf::chunk::OPRF);
    SND_CHECK_EQ(c[0].column, static_cast<std::uint32_t>(r.column));
    SND_CHECK_MSG(c[0].liveWritable, "%s", r.member);
    SND_CHECK(c[0].addressable);
    SND_CHECK_EQ(c[0].runtimeId, snd::HashId(doc.Find(g)->name()));
  }
  // The snapshot cell carries a runtime id.
  SND_CHECK(LocateField(b, doc, G(50), "snapshot")[0].type == CellType::Id);
  // Names and the bank are structure, as for every kind.
  SND_CHECK(ClassifyMember("outputProfile", "name") == FieldEffect::Structure);
  SND_CHECK(ClassifyMember("outputProfile", "bank") == FieldEffect::Structure);
  SND_CHECK(ClassifyMember("outputProfile", "notes") == FieldEffect::NotInBank);
}

// The tool's live columns are exactly the ones core accepts: for every column of every table the built bank
// has, the tool's rule (LiveWritableColumn) agrees with core's (LiveWriteCell without applying: UNSUPPORTED
// means "not live-editable"; any other answer, a range error included, means editable).
SND_TEST(OutputProfileEditor, LiveColumnsMirrorCoresEditRules) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  snd::core::System* sys = rig.engine->core_system();
  const BankImage* main = rig.gameBuild.FindBank("Main");
  SND_REQUIRE(main != nullptr && main->view() != nullptr);
  const ParsedBank& v = *main->view();
  std::uint32_t slots[4] = {};
  SND_REQUIRE(sys->LiveFindBanks(main->bankId, slots, 4) >= 1u);
  std::uint32_t compared = 0, oprf = 0;
  for (const bf::ChunkInfo& ci : bf::kChunks) {
    if (v.Rows(ci.fourcc) == 0u) continue;
    for (std::uint32_t col = 0; col < bf::check::kMaxTableColumns; ++col) {
      const bf::ColumnInfo* info = bf::check::FindColumnInfo(ci.fourcc, col);
      if (info == nullptr || !v.HasColumn(ci.fourcc, col)) continue;
      std::uint64_t old = 0;
      SND_REQUIRE(v.Cell(ci.fourcc, col, 0, &old));
      const std::uint64_t width = bf::ColumnTypeBytes(info->type) == 4u ? 0xFFFFFFFFull : ~0ull;
      std::uint64_t bits = (old ^ 1u) & width;
      if (info->type == bf::ColumnType::F32) bits = Bits(FromBits(static_cast<std::uint32_t>(old)) == 0.5f ? 0.25f : 0.5f);
      std::uint64_t prev = 0;
      const snd_result r = sys->LiveWriteCell(snd::core::LiveCell{slots[0], 0}, ci.fourcc, col, bits, &prev, false);
      SND_CHECK_MSG(r != SND_ERR_NOT_FOUND, "%.4s column %u: core does not find the cell", reinterpret_cast<const char*>(&ci.fourcc), col);
      const bool coreLive = r != SND_ERR_UNSUPPORTED;
      SND_CHECK_MSG(coreLive == LiveWritableColumn(ci.fourcc, col), "%.4s column %u (%s): core %s, tool %s",
                    reinterpret_cast<const char*>(&ci.fourcc), col, info->name, coreLive ? "live" : "not live",
                    LiveWritableColumn(ci.fourcc, col) ? "live" : "not live");
      ++compared;
      oprf += ci.fourcc == bf::chunk::OPRF ? 1u : 0u;
    }
  }
  SND_CHECK(compared > 50u);
  // Every OPRF column but flags is in the bank (the profiles set each one; flags is always 0 and left out).
  SND_CHECK_EQ(oprf, 12u);
}
