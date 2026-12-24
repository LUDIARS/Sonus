// Output profiles in the tool (WP-11): every OPRF column of a hand-made bank against core's edit rule (live edits).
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


// --- live edits (OPRF columns) ----------------------------------------------------------------------
// live-6 (a): every OPRF column, flags included (the build tool never writes flags, so the built bank lacks it): a
// bank written by hand with each column away from its default. Core's edit rule of each column (LiveWriteCell
// refuses a column it does not take live with SND_ERR_UNSUPPORTED) equals the tool's LiveWritableColumn.
SND_TEST(OutputProfileEditor, EveryOprfColumnOfAHandMadeBankMirrorsCoresEditRule) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  namespace c = bf::col;
  snd::buildtool::TableBuilder op(bf::chunk::OPRF);
  const std::uint32_t r = op.AddRow();
  op.U32(c::OPRF_id, r, snd::HashId("HandMade"));
  op.U32(c::OPRF_kindMask, r, 1u << SND_DEVICE_KIND_VIRTUAL);
  op.U32(c::OPRF_transportMask, r, 1u << SND_DEVICE_TRANSPORT_USB);
  op.U32(c::OPRF_layoutMask, r, 1u << SND_SPEAKER_LAYOUT_STEREO);
  op.U32(c::OPRF_snapshot, r, snd::HashId("NoSuchSnapshot"));
  op.U32(c::OPRF_spatialMode, r, SND_SPATIAL_MODE_PAN);
  op.U32(c::OPRF_latencyPolicy, r, SND_LATENCY_POLICY_OFFSET_ONLY);
  op.F32(c::OPRF_latencyOffsetMs, r, 5.0f);
  op.U32(c::OPRF_stagePreset, r, SND_OUTPUT_STAGE_TELEVISION);
  op.F32(c::OPRF_stageAmount, r, 0.5f);
  op.F32(c::OPRF_transitionMs, r, 30.0f);
  op.U32(c::OPRF_priority, r, 3u);
  op.U32(c::OPRF_flags, r, 1u);  // reserved: readers do not look at it; non-zero so the writer keeps the column
  snd::buildtool::BankWriter w;
  w.AddTable(op);
  snd::buildtool::BankHeaderInfo hi;
  hi.bankId = snd::HashId("HandMade");
  hi.projectBuildHash = rig.gameBuild.buildHash;
  hi.flags |= bf::kFileDevBuild;
  const std::string path = rig.engine->PutRebuiltBank("HandMade.sndb", w.Finish(hi));
  snd::core::System* sys = rig.engine->core_system();
  const snd_bank_handle h = sys->LoadBankAsync(path.c_str());
  SND_REQUIRE(h.value != 0u);
  SND_REQUIRE(rig.Run([&] { return sys->GetBankState(h) != SND_BANK_STATE_LOADING; }));
  SND_REQUIRE(sys->GetBankState(h) == SND_BANK_STATE_LOADED);
  std::uint32_t slots[4] = {};
  SND_REQUIRE(sys->LiveFindBanks(snd::HashId("HandMade"), slots, 4) >= 1u);
  std::uint32_t compared = 0;
  for (std::uint32_t col = 0; col < bf::check::kMaxTableColumns; ++col) {
    const bf::ColumnInfo* info = bf::check::FindColumnInfo(bf::chunk::OPRF, col);
    if (info == nullptr) continue;
    // A value other than the one written (each written value above differs from both of these).
    const std::uint64_t bits = info->type == bf::ColumnType::F32 ? Bits(7.0f) : 2u;
    std::uint64_t prev = 0;
    const snd_result res = sys->LiveWriteCell(snd::core::LiveCell{slots[0], 0}, bf::chunk::OPRF, col, bits, &prev, false);
    SND_CHECK_MSG(res != SND_ERR_NOT_FOUND, "OPRF column %u (%s): core does not find the cell", col, info->name);
    const bool coreLive = res != SND_ERR_UNSUPPORTED;
    SND_CHECK_MSG(coreLive == LiveWritableColumn(bf::chunk::OPRF, col), "OPRF column %u (%s): core %s, tool %s", col,
                  info->name, coreLive ? "live" : "not live", LiveWritableColumn(bf::chunk::OPRF, col) ? "live" : "not live");
    ++compared;
  }
  SND_CHECK_EQ(compared, 13u);  // bank-format.md OPRF: id .. flags
  SND_CHECK(LiveWritableColumn(bf::chunk::OPRF, c::OPRF_flags));  // core's kU32Rules has flags
}
