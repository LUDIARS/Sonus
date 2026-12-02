// Seam S7: the bank-authored output-profile rows of every registered bank (FINAL §2; bank format
// 2.2 chunk OPRF, D-233). Created by WP-07 visiting nothing; WP-09 reads OPRF here.
//
// Audio thread (UpdateOutputProfile, only when the profile state is dirty), allocation-free, no
// cache: the rows are read from the bank view every time, so a live cell write (dev override layer)
// is seen by the next selection. Work is bounded by maxBanks x profile::kMaxRowsPerBank row reads.
//
// Every row of every registered bank is a candidate (banks are not shared objects here); the
// selection's total order (specificity, priority, bank registered last, row) decides. Banks in
// state Unloading still offer their rows: the candidate set changes exactly at the registration and
// unregistration hooks that mark the profile dirty (bank_registry.cpp), whatever else happens.
//
// Hostile banks: ParseBank validated OPRF (bank_check.hpp CheckOutputProfiles: row count, kindMask,
// unique ids, finite floats in range). The reader still clamps the row count, and the pure selection
// treats unknown enum values as INHERIT, ignores mask bits >= 32 and sanitises every float
// (output_profile_select.cpp ResolveFields), so a field that lies cannot reach the render unchecked.
#include "core_impl.hpp"
#include "output_profile.hpp"
#include "snd/bank/bank_view.hpp"

namespace snd::core {

namespace {

bool OffersRows(const BankAudio& b) noexcept {
  return (b.state == BankAudioState::Registered || b.state == BankAudioState::Unloading) && b.rec != nullptr &&
         b.rec->view != nullptr;
}

// OPRF.transitionMs: < 0 (also NaN) = not authored; else milliseconds -> seconds.
float TransitionSeconds(float ms) noexcept { return ms >= 0.0f ? ms / 1000.0f : -1.0f; }

}  // namespace

void ForEachOutputProfileRow(const Impl& im, void (*visit)(void* user, const profile::Candidate&),
                             void* user) noexcept {
  if (visit == nullptr || im.ap.banks == nullptr) return;
  for (std::uint32_t s = 0; s < im.cfg.maxBanks; ++s) {
    const BankAudio& b = im.ap.banks[s];
    if (!OffersRows(b)) continue;
    const bk::BankView& v = *b.rec->view;
    const auto id = v.Column<bk::col::OPRF_id>();
    const auto kindMask = v.Column<bk::col::OPRF_kindMask>();
    const auto transportMask = v.Column<bk::col::OPRF_transportMask>();
    const auto layoutMask = v.Column<bk::col::OPRF_layoutMask>();
    const auto snapshot = v.Column<bk::col::OPRF_snapshot>();
    const auto spatial = v.Column<bk::col::OPRF_spatialMode>();
    const auto latency = v.Column<bk::col::OPRF_latencyPolicy>();
    const auto offsetMs = v.Column<bk::col::OPRF_latencyOffsetMs>();
    const auto stage = v.Column<bk::col::OPRF_stagePreset>();
    const auto amount = v.Column<bk::col::OPRF_stageAmount>();
    const auto transitionMs = v.Column<bk::col::OPRF_transitionMs>();
    const auto priority = v.Column<bk::col::OPRF_priority>();
    std::uint32_t rows = id.rows();
    if (rows > profile::kMaxRowsPerBank) rows = profile::kMaxRowsPerBank;
    for (std::uint32_t r = 0; r < rows; ++r) {
      profile::Candidate c;
      c.id = id.Get(r);
      c.kindMask = kindMask.Get(r);
      c.transportMask = transportMask.Get(r);
      c.layoutMask = layoutMask.Get(r);
      c.priority = priority.Get(r);
      c.bankSerial = b.rec->registerSerial;
      c.row = r;
      c.fields.snapshot = snapshot.Get(r);
      c.fields.spatial = spatial.Get(r);
      c.fields.latency = latency.Get(r);
      c.fields.stage = stage.Get(r);
      c.fields.latencyOffsetSeconds = offsetMs.Get(r) / 1000.0f;
      c.fields.stageAmount = amount.Get(r);
      c.fields.transitionSeconds = TransitionSeconds(transitionMs.Get(r));
      visit(user, c);
    }
  }
}

}  // namespace snd::core
