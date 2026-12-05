// Independent acceptance test of WP-12, subject "the chain": device change -> notification -> bank profile
// (rows 1 to 4 of the WP-12 brief's table: DeviceChangeNotifiesAndSwitchesBankProfile, QueryMatchesCallback,
// AutoCanBeStopped, ManualChoice). Expectations come from the documents, not from the implementation:
//  - sonus.h snd_set_device_callback: fn runs inside snd_update when any field but change_count changed;
//    several changes between two updates = one call with the latest state; the query is the state of the latest
//    snd_update, so the struct the callback receives equals the query in that update;
//  - WP-07 brief section 4 / CONTRACTS.md D-228: the transition time is the profile's transitionMs when authored,
//    else the snapshot's action fade, else output_profile_transition_ms (default 250 ms); the profile snapshot
//    weight is a timed ramp, and a snapshot blends linearly in dB (the weight scales the dB offset; pinned by
//    core_mix_test SnapshotWeightScalesBusVolume: weight 0.5 of -12 dB = -6 dB);
//  - WP-07 built-in table: headphones-class kinds -> binaural, stage off; BUILTIN_SPEAKER -> compact speaker;
//    SPEAKERS / UNKNOWN -> pan, stage off; mode OFF = source NONE, neutral (types.h);
//  - snd_select_output_profile (sonus.h): profile != 0 -> that bank profile; profile 0 and a kind -> what
//    automatic selection would choose for that kind.
// The tone is 1500 Hz (8 whole periods per 256-frame block), so the RMS of one block is the level of that block.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "indep_device_profile_acceptance_common.hpp"

using accept::Id;
using accept::kBlock;

namespace {

// Per-block levels of channel 0 in dB relative to `ref` (linear RMS), for the blocks that start at
// from, from + 256, ... below `to`.
std::vector<double> LevelsDb(const accept::Rig& r, std::uint64_t from, std::uint64_t to, double ref) {
  std::vector<double> out;
  for (std::uint64_t f = from; f + kBlock <= to; f += kBlock) out.push_back(accept::Db(accept::BlockRms(r, f) / ref));
  return out;
}

// Checks a snapshot ramp of `fromDb` -> `toDb` over `seconds`, linear in dB, in the per-block levels `db`
// (index 0 = the first block captured after the report). The onset is the first block that left `fromDb` by
// more than 0.05 dB. Block j (from the onset) holds the gains of [j, j + 1) blocks after the start of the ramp,
// so its level is close to the line at j + 0.5 blocks; one block of tolerance on either side (the ramp may start
// at either edge of the onset block, the bus gain ramps over one block).
void CheckLinearDbRamp(const std::vector<double>& db, double fromDb, double toDb, double seconds, const char* what) {
  std::size_t onset = db.size();
  for (std::size_t j = 0; j < db.size(); ++j) {
    if (std::fabs(db[j] - fromDb) > 0.05) {
      onset = j;
      break;
    }
  }
  ACC_REQUIRE_MSG(onset < db.size(), "%s: the level never left %.2f dB", what, fromDb);
  const double blocks = seconds * accept::kRate / kBlock;
  auto line = [&](double t) {
    const double w = std::min(1.0, std::max(0.0, t / blocks));
    return fromDb + (toDb - fromDb) * w;
  };
  std::size_t end = db.size();
  double worst = 0.0;
  for (std::size_t j = onset; j < db.size(); ++j) {
    const double t = static_cast<double>(j - onset) + 0.5;
    const double lo = std::min(line(t - 1.0), line(t + 1.0)) - 0.05;
    const double hi = std::max(line(t - 1.0), line(t + 1.0)) + 0.05;
    const double off = db[j] < lo ? lo - db[j] : (db[j] > hi ? db[j] - hi : 0.0);
    worst = std::max(worst, off);
    SND_CHECK_MSG(off == 0.0, "%s: block %zu after the onset at %.3f dB, the dB-linear line allows [%.3f, %.3f]",
                  what, j - onset, db[j], lo, hi);
    if (end == db.size() && std::fabs(db[j] - toDb) < 0.05) end = j;
  }
  ACC_REQUIRE_MSG(end < db.size(), "%s: never reached %.2f dB", what, toDb);
  // Duration: the target is reached `blocks` after the onset, +- 1 block (+ the 0.05 dB threshold).
  const double took = static_cast<double>(end - onset) + 1.0;
  SND_CHECK_MSG(std::fabs(took - blocks) <= 1.0 + 0.05 / std::fabs(toDb - fromDb) * blocks + 0.5,
                "%s: reached the target after %.1f blocks, expected %.2f blocks (%.0f ms) +- 1", what, took, blocks,
                seconds * 1000.0);
  // Half time: -6 dB of a 12 dB move, not the -4.1 dB a ramp linear in gain would give.
  const std::size_t half = onset + static_cast<std::size_t>(std::floor(blocks / 2.0));
  const double tHalf = static_cast<double>(half - onset) + 0.5;
  SND_CHECK_MSG(std::fabs(db[half] - line(tHalf)) < 0.45, "%s: at half time %.3f dB, the dB-linear line gives %.3f",
                what, db[half], line(tHalf));
  snd::test::Note("%s: onset block %zu, reached %.2f dB after %.1f blocks (expected %.2f), half-time level %.3f dB "
                  "(line %.3f), worst distance outside the band %.4f dB",
                  what, onset, toDb, took, blocks, db[half], line(tHalf), worst);
}

// No click and no dropout in [from, to): no sample step above 1.5 x the tone's own largest step, and no block
// below -30 dB of the reference (the lowest documented level here is -12 dB).
void CheckNoClick(const accept::Rig& r, std::uint64_t from, std::uint64_t to, double refRms, const char* what) {
  const double peak = refRms * std::sqrt(2.0);
  for (std::uint32_t ch = 0; ch < 2u; ++ch) {
    std::uint64_t at = 0;
    const double step = accept::MaxStep(r, from, to, ch, &at);
    SND_CHECK_MSG(step <= 1.5 * accept::ToneMaxStep(peak),
                  "%s: channel %u has a step of %.5f at frame %llu, the tone's own largest step is %.5f", what, ch,
                  step, static_cast<unsigned long long>(at), accept::ToneMaxStep(peak));
    if (ch == 0u) {
      snd::test::Note("%s: largest sample step %.5f (tone's own %.5f)", what, step, accept::ToneMaxStep(peak));
    }
  }
  for (std::uint64_t f = from; f + kBlock <= to; f += kBlock) {
    SND_CHECK_MSG(accept::BlockRms(r, f) > refRms * 0.0316, "%s: block at frame %llu is silent (rms %.6f)", what,
                  static_cast<unsigned long long>(f), accept::BlockRms(r, f));
  }
}

struct Started {
  bool ok = false;
  double refRms = 0.0;
};

// Loads both banks, plays the tone and lets it settle at 0 dB on an unknown device.
Started StartTone(accept::Rig& r) {
  Started s;
  SND_CHECK_MSG(accept::BuiltBanks().ok, "build failed:\n%s", accept::BuiltBanks().diag.c_str());
  if (!accept::BuiltBanks().ok || r.created != SND_OK) return s;
  if (!r.LoadMain() || !r.LoadProfiles()) {
    SND_CHECK_MSG(false, "bank load failed");
    return s;
  }
  const snd_playback_handle h = snd_play(r.sys, Id("Tone"), snd_emitter_handle{0}, nullptr);
  SND_CHECK(h.value != 0u);
  r.Step(24);
  const std::uint64_t f = r.Frames();
  s.refRms = accept::BlockRms(r, f - 4 * kBlock);
  // The tone plays at the level of its asset (0.5) panned to the centre of the stereo master (constant power).
  SND_CHECK_MSG(std::fabs(s.refRms - 0.5 * apitest::kCenter / std::sqrt(2.0)) < 0.01, "tone rms %.5f", s.refRms);
  s.ok = s.refRms > 0.01;
  return s;
}

}  // namespace

SND_TEST(IndepAcceptance, DeviceChangeSwitchesTheBankProfileLinearInDb) {
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);  // default of a 1.3 config
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ(s.snapshot, 0u);
  }
  SND_CHECK_EQ(r.log.calls.size(), 0u);  // the state at snd_create is not delivered

  // Headphones: one notification in the next update, then the bank profile, ramping Music to -12 dB in 200 ms.
  const std::uint64_t f0 = r.Frames();
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_UNKNOWN, -1.0, "Accept Phones"), SND_OK);
  r.Step(1);
  SND_REQUIRE_EQ(r.log.calls.size(), 1u);
  SND_CHECK_EQ(r.log.calls[0].kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.log.calls[0].speaker_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(r.log.calls[0].source, SND_DEVICE_INFO_SOURCE_HOST);
  SND_CHECK(std::strcmp(r.log.calls[0].name, "Accept Phones") == 0);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BANK; }, "bank profile"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.profile, Id("Headphones"));
    SND_CHECK_EQ(s.snapshot, Id("HeadphoneMix"));
    SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);  // inherit -> the built-in of headphones
    SND_CHECK_NEAR(s.transition_seconds, 0.2f, 1e-6f);
  }
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "transition to Headphones ends"));
  r.Step(8);
  SND_CHECK_EQ(r.log.calls.size(), 1u);  // a profile switch is not a device change
  const std::uint64_t f1 = r.Frames();
  CheckLinearDbRamp(LevelsDb(r, f0, f1, st.refRms), 0.0, -12.0, 0.200, "0 -> -12 dB (Headphones, 200 ms)");
  CheckNoClick(r, f0 - 8 * kBlock, f1, st.refRms, "switch to Headphones");

  // Speakers: back to 0 dB over the default transition (250 ms: the built-in has no transition and no snapshot).
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS), SND_OK);
  r.Step(1);
  SND_REQUIRE_EQ(r.log.calls.size(), 2u);
  SND_CHECK_EQ(r.log.calls[1].kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(r.log.calls[1].name[0], '\0');
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }, "built-in"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_NEAR(s.transition_seconds, 0.25f, 1e-6f);
  }
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "transition to the built-in ends"));
  r.Step(8);
  const std::uint64_t f2 = r.Frames();
  CheckLinearDbRamp(LevelsDb(r, f1, f2, st.refRms), -12.0, 0.0, 0.250, "-12 -> 0 dB (built-in, 250 ms)");
  CheckNoClick(r, f1, f2, st.refRms, "switch to the built-in");
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepAcceptance, QueryEqualsTheCallbackStruct) {
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(StartTone(r).ok);
  struct Change {
    snd_device_kind kind;
    std::uint32_t mask;
    snd_device_transport transport;
    double latency;
    const char* name;
  };
  const Change changes[] = {
      {SND_DEVICE_KIND_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_ANALOG, -1.0, "Jack"},
      {SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI, 0.05, "TV"},
      {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_BLUETOOTH, 0.18, "Buds"},
      {SND_DEVICE_KIND_UNKNOWN, 0u, SND_DEVICE_TRANSPORT_UNKNOWN, -1.0, ""},
  };
  std::size_t expected = 0;
  for (const Change& c : changes) {
    SND_REQUIRE_EQ(r.Report(c.kind, c.mask, c.transport, c.latency, c.name), SND_OK);
    snd_update(r.sys);  // the callback runs inside this update; the query is the state of this update
    ++expected;
    SND_REQUIRE_EQ(r.log.calls.size(), expected);
    const snd_output_device_info q = r.Info();
    const snd_output_device_info& cb = r.log.calls.back();
    SND_CHECK_MSG(std::memcmp(&q, &cb, sizeof q) == 0, "change %zu: query and callback differ (kind %u/%u count %u/%u)",
                  expected, q.kind, cb.kind, q.change_count, cb.change_count);
    SND_CHECK_EQ(cb.kind, c.kind);
    SND_CHECK_EQ(cb.transport, c.transport);
    SND_CHECK_EQ(cb.speaker_mask, c.mask);
    SND_CHECK(std::strcmp(cb.name, c.name) == 0);
    if (c.latency >= 0.0) {
      SND_CHECK_EQ(cb.output_latency_seconds, c.latency);
      SND_CHECK((cb.flags & SND_DEVICE_INFO_LATENCY_REPORTED) != 0u);
    }
    SND_CHECK_EQ(cb.change_count, static_cast<std::uint32_t>(expected));
    r.Step(2);
    SND_CHECK_EQ(r.log.calls.size(), expected);  // nothing changed since: no further call
  }
  // Two reports between two updates: one call, with the latest state.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADSET, 0x3u), SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3u), SND_OK);
  snd_update(r.sys);
  SND_REQUIRE_EQ(r.log.calls.size(), expected + 1u);
  SND_CHECK_EQ(r.log.calls.back().kind, SND_DEVICE_KIND_SPEAKERS);
  const snd_output_device_info q = r.Info();
  SND_CHECK(std::memcmp(&q, &r.log.calls.back(), sizeof q) == 0);
  // The same report again changes no field: no call.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3u), SND_OK);
  r.Step(3);
  SND_CHECK_EQ(r.log.calls.size(), expected + 1u);
}

SND_TEST(IndepAcceptance, AutoCanBeStoppedAndResumed) {
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().mode == SND_OUTPUT_PROFILE_OFF; }, "mode OFF"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  }
  // A headphones report changes the device info, not the mix.
  const std::uint64_t f0 = r.Frames();
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  r.Step(1);
  SND_REQUIRE_EQ(r.log.calls.size(), 1u);
  SND_CHECK_EQ(r.Info().kind, SND_DEVICE_KIND_HEADPHONES);
  r.Step(60);  // longer than any transition of this project (250 ms = 47 blocks)
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  }
  const std::uint64_t f1 = r.Frames();
  for (std::uint64_t f = f0; f + kBlock <= f1; f += kBlock) {
    const double db = accept::Db(accept::BlockRms(r, f) / st.refRms);
    SND_CHECK_MSG(std::fabs(db) < 0.02, "mode OFF: block at %llu is %.3f dB", static_cast<unsigned long long>(f), db);
  }
  // Back to AUTO: the bank profile for the device that is there now.
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones"); }, "AUTO again -> Headphones"));
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "transition ends"));
  r.Step(4);
  SND_CHECK_EQ(r.State().source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  const double db = accept::Db(accept::BlockRms(r, r.Frames() - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(db + 12.0) < 0.05, "AUTO with Headphones: %.3f dB, expected -12", db);
  CheckNoClick(r, f0, r.Frames(), st.refRms, "OFF -> AUTO");
  SND_CHECK_EQ(r.log.calls.size(), 1u);  // mode changes are not device changes
}

SND_TEST(IndepAcceptance, ManualChoiceAndBackToAuto) {
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  SND_CHECK_EQ(r.Info().kind, SND_DEVICE_KIND_UNKNOWN);
  // The bank profile by id on an unknown device.
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, Id("Headphones")), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones"); }, "manual Headphones"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
    SND_CHECK_EQ(s.snapshot, Id("HeadphoneMix"));
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
    SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
    // A stereo render; the device's stream has 2 channels and its layout is unknown (not mono): binaural.
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  }
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "manual Headphones settles"));
  r.Step(2);
  double db = accept::Db(accept::BlockRms(r, r.Frames() - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(db + 12.0) < 0.05, "manual Headphones: %.3f dB", db);
  // The kind of a built-in speaker: the built-in compact-speaker stage, no snapshot.
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER; }, "manual speaker kind"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ(s.stage_amount, 1.0f);
  }
  SND_CHECK_EQ(r.Info().kind, SND_DEVICE_KIND_UNKNOWN);  // a manual kind is not a device report
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "manual speaker settles"));
  // AUTO again on an unknown device: the neutral built-in.
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().mode == SND_OUTPUT_PROFILE_AUTO; }, "AUTO"));
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "AUTO settles"));
  r.Step(60);  // the compact-speaker stage ramps out with the switch
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  }
  db = accept::Db(accept::BlockRms(r, r.Frames() - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(db) < 0.05, "AUTO on an unknown device: %.3f dB, expected the untouched 0 dB", db);
  SND_CHECK_EQ(r.log.calls.size(), 0u);
}
