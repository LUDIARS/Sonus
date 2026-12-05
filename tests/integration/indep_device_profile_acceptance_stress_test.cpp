// Independent acceptance test of WP-12, subject "storms": device flapping inside a transition, mode changes and a
// bank reload interleaved with reports, and the fallback when the profile bank is unloaded (row
// BankUnloadFallsBack of the WP-12 brief's table, and the brief's attack surface "device flapping, bank reload
// and mode changes interleaved"). Expectations:
//  - sonus.h snd_set_device_callback: one call per update in which a device field changed, with the latest state
//    (several reports between two updates = one call); mode changes are not device changes;
//  - WP-07 brief section 4: a switch during a transition starts every ramp from its current value (no click); the
//    profile snapshot's weight stays in [0, 1], so the Music level stays in [-12 dB, 0 dB] (+ a small margin for
//    the output stage's documented overshoot, D-230 / STATUS.md);
//  - WP-07 brief section 4 "Known limit": unloading the only bank that defines an active profile snapshot removes
//    the snapshot row at once (the level returns to 0 dB without the transition); the state falls back to the
//    built-in for the device (headphones: binaural stays);
//  - after the storm, with the bank loaded again, AUTO on headphones settles on the bank profile again.
// Click: no sample step larger than 1.5 x the tone's own largest step; dropout: no block below -30 dB.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "indep_device_profile_acceptance_common.hpp"

using accept::Id;
using accept::kBlock;

namespace {

struct Started {
  bool ok = false;
  double refRms = 0.0;
};

Started StartTone(accept::Rig& r) {
  Started s;
  if (r.created != SND_OK || !r.LoadMain() || !r.LoadProfiles()) {
    SND_CHECK_MSG(false, "create / bank load failed");
    return s;
  }
  SND_CHECK(snd_play(r.sys, Id("Tone"), snd_emitter_handle{0}, nullptr).value != 0u);
  r.Step(24);
  s.refRms = accept::BlockRms(r, r.Frames() - 4 * kBlock);
  s.ok = s.refRms > 0.01;
  return s;
}

void CheckContinuity(const accept::Rig& r, std::uint64_t from, std::uint64_t to, double refRms, double hiDb,
                     const char* what) {
  const double peak = refRms * std::sqrt(2.0);
  for (std::uint32_t ch = 0; ch < 2u; ++ch) {
    std::uint64_t at = 0;
    const double step = accept::MaxStep(r, from, to, ch, &at);
    SND_CHECK_MSG(step <= 1.5 * accept::ToneMaxStep(peak), "%s: channel %u step %.5f at frame %llu (tone's own %.5f)",
                  what, ch, step, static_cast<unsigned long long>(at), accept::ToneMaxStep(peak));
    if (ch == 0u) snd::test::Note("%s: largest step %.5f, tone's own %.5f", what, step, accept::ToneMaxStep(peak));
  }
  double lo = 1e9, hi = -1e9;
  for (std::uint64_t f = from; f + kBlock <= to; f += kBlock) {
    const double db = accept::Db(accept::BlockRms(r, f) / refRms);
    lo = std::min(lo, db);
    hi = std::max(hi, db);
    SND_CHECK_MSG(db > -30.0, "%s: block at frame %llu at %.2f dB (dropout)", what, static_cast<unsigned long long>(f),
                  db);
    SND_CHECK_MSG(db < hiDb, "%s: block at frame %llu at %.3f dB, above %.2f dB", what,
                  static_cast<unsigned long long>(f), db, hiDb);
  }
  snd::test::Note("%s: block levels within [%.3f, %.3f] dB", what, lo, hi);
}

}  // namespace

SND_TEST(IndepAcceptance, FlappingDeviceInsideTransitions) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  const std::uint64_t f0 = r.Frames();
  // Back and forth, each report a few blocks after the last (a transition is 37.5 / 47 blocks long).
  const snd_device_kind seq[] = {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_SPEAKERS,   SND_DEVICE_KIND_HEADPHONES,
                                 SND_DEVICE_KIND_SPEAKERS,   SND_DEVICE_KIND_HEADSET,    SND_DEVICE_KIND_UNKNOWN,
                                 SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_SPEAKERS,   SND_DEVICE_KIND_HEADPHONES};
  const std::uint32_t gaps[] = {3u, 2u, 5u, 1u, 4u, 2u, 3u, 6u, 2u};
  std::size_t expected = 0;
  for (std::size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); ++i) {
    SND_REQUIRE_EQ(r.Report(seq[i], seq[i] == SND_DEVICE_KIND_UNKNOWN ? 0u : 0x3u), SND_OK);
    r.Step(gaps[i]);
    ++expected;
    SND_CHECK_EQ(r.log.calls.size(), expected);
    SND_CHECK_EQ(r.log.calls.back().kind, seq[i]);
  }
  // Two reports between two updates: one call with the latest.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS), SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  r.Step(1);
  // The device after the last call was HEADPHONES, and the latest report is HEADPHONES again: nothing changed.
  SND_CHECK_EQ(r.log.calls.size(), expected);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADSET), SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, 0u, -1.0, "last"), SND_OK);
  r.Step(1);
  SND_CHECK_EQ(r.log.calls.size(), expected + 1u);
  SND_CHECK_EQ(r.log.calls.back().kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK(std::strcmp(r.log.calls.back().name, "last") == 0);
  // Settles on the bank profile at -12 dB.
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones") && r.Settled(); }, "settles"));
  r.Step(8);
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.snapshot, Id("HeadphoneMix"));
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  const double db = accept::Db(accept::BlockRms(r, r.Frames() - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(db + 12.0) < 0.05, "after the storm %.3f dB, expected -12", db);
  CheckContinuity(r, f0, r.Frames(), st.refRms, 0.1, "flapping");
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepAcceptance, ModesReloadAndReportsInterleaved) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  const std::uint64_t f0 = r.Frames();
  std::size_t deviceChanges = 0;
  auto report = [&](snd_device_kind k) {
    SND_CHECK_EQ(r.Report(k), SND_OK);
    ++deviceChanges;
  };
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(4);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
  r.Step(3);
  report(SND_DEVICE_KIND_HEADSET);
  r.Step(2);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step(5);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
  r.Step(3);
  report(SND_DEVICE_KIND_SPEAKERS);
  r.Step(2);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, Id("Headphones")), SND_OK);
  r.Step(4);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0u), SND_OK);  // freeze what is active
  r.Step(2);
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(3);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step(30);
  // The profile bank goes away in the middle of a transition and comes back.
  report(SND_DEVICE_KIND_SPEAKERS);
  r.Step(3);
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(10);
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, r.profileBank, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }, "fallback"));
  SND_REQUIRE(r.StepUntil([&] { return snd_get_bank_state(r.sys, r.profileBank) == SND_BANK_STATE_UNLOADED; },
                          "unloaded"));
  report(SND_DEVICE_KIND_SPEAKERS);
  r.Step(3);
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(2);
  SND_REQUIRE(r.LoadProfiles());
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones") && r.Settled(); }, "bank back"));
  r.Step(8);
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.snapshot, Id("HeadphoneMix"));
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.log.calls.size(), deviceChanges);
  const double db = accept::Db(accept::BlockRms(r, r.Frames() - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(db + 12.0) < 0.05, "after the reload %.3f dB, expected -12", db);
  // The compact-speaker stage was on for a while: allow its documented overshoot (about 4.3 %, +0.37 dB).
  CheckContinuity(r, f0, r.Frames(), st.refRms, 0.5, "modes, reports and a reload");
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepAcceptance, BankUnloadFallsBackToTheBuiltIn) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones") && r.Settled(); }, "Headphones"));
  r.Step(4);
  const std::uint64_t f0 = r.Frames();
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, r.profileBank, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }, "fallback"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);  // the built-in for headphones
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  }
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "settled"));
  r.Step(8);
  const std::uint64_t f1 = r.Frames();
  // The tone keeps playing (its bank stays); the level goes back to 0 dB.
  double prev = accept::Db(accept::BlockRms(r, f0 - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(prev + 12.0) < 0.05, "before the unload %.3f dB", prev);
  double biggest = 0;
  std::uint64_t jumpAt = 0;
  for (std::uint64_t f = f0; f + kBlock <= f1; f += kBlock) {
    const double db = accept::Db(accept::BlockRms(r, f) / st.refRms);
    if (std::fabs(db - prev) > biggest) {
      biggest = std::fabs(db - prev);
      jumpAt = f;
    }
    prev = db;
  }
  const double last = accept::Db(accept::BlockRms(r, f1 - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(last) < 0.05, "after the unload %.3f dB, expected 0", last);
  std::uint64_t at = 0;
  const double step = accept::MaxStep(r, f0, f1, 0u, &at);
  snd::test::Note("bank unload: largest per-block level change %.3f dB at block %llu after the unload, largest sample "
                  "step %.5f (tone's own %.5f)",
                  biggest, static_cast<unsigned long long>((jumpAt - f0) / kBlock), step,
                  accept::ToneMaxStep(st.refRms * std::sqrt(2.0)));
  // Documented: the snapshot row goes at once (no 200 ms ramp): most of the 12 dB in one or two blocks.
  SND_CHECK_MSG(biggest > 4.0, "the snapshot row did not go at once (largest change %.3f dB per block)", biggest);
  for (std::uint64_t f = f0; f + kBlock <= f1; f += kBlock) {
    SND_CHECK_MSG(accept::BlockRms(r, f) > 0.1 * st.refRms, "dropout at frame %llu", static_cast<unsigned long long>(f));
  }
}
