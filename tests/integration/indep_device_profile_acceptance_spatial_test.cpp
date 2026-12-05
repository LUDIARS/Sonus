// Independent acceptance test of WP-12, subject "space": binaural on headphones and the surround recipe
// (rows BinauralOnHeadphones and SurroundNeedsAWideRender of the WP-12 brief's table). Expectations:
//  - D-236 / D-237, types.h snd_binaural_info: a stereo render renders binaural per voice (path VOICE); the model
//    has an interaural time difference (Woodworth ITD; about 0.66 ms at 90 degrees for a head radius near
//    8.75 cm), so a source at the listener's right reaches the right ear first. The brief's bound: lag > 0.3 ms.
//    Plain panning (before any device is known: the built-in for UNKNOWN is PAN) is gains only: lag 0.
//    Which side is "right" is taken from the panning itself (louder channel 1), not from the implementation.
//  - D-232, README "サラウンドの機器で後方へ配置するには", types.h: speaker_mask 0x3F = 5.1 -> layout SURROUND_5;
//    the default render has 2 channels, so the flag is SURROUND_FALLBACK; created again with output_channels 6
//    the flag is SURROUND_ACTIVE, and a source behind the listener is louder in the 5.1 side channels (4, 5:
//    SL / SR at +-110 degrees, dsp/pan.hpp channel order L R C LFE SL SR) than in the front pair (0, 1).
//  - WP-07 built-in table: HDMI with a surround layout -> PAN, stage OFF (only HDMI stereo / mono / unknown
//    gets the television stage).
#include <cmath>
#include <cstdint>
#include <cstring>

#include "indep_device_profile_acceptance_common.hpp"

using accept::Id;
using accept::kBlock;

namespace {

// Plays Shot3D at `pos` and steps until the 100 ms burst is captured; returns the first captured frame of the
// period after the command (the burst starts at or after it).
std::uint64_t PlayShot(accept::Rig& r, snd_vec3 pos, snd_binaural_info* during = nullptr) {
  const std::uint64_t f = r.Frames();
  SND_CHECK_EQ(snd_play_at(r.sys, Id("Shot3D"), &pos, nullptr), SND_OK);
  r.Step(6);
  if (during != nullptr) *during = r.Binaural();
  r.Step(24);
  return f;
}

}  // namespace

SND_TEST(IndepAcceptance, BinauralOnHeadphonesRightEarLeads) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadMain());
  SND_REQUIRE(r.LoadProfiles());
  r.SetListenerFacingZ();
  r.Step(4);
  const snd_vec3 right{1.0f, 0.0f, 0.0f};

  // Unknown device: pan. The louder side is "right" (at +x the left channel is almost empty); half right
  // (45 degrees, both channels carry the shot) the two channels are not delayed against each other.
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_PAN);
  std::uint64_t f = PlayShot(r, right);
  double eL = accept::Energy(r, f, r.Frames(), 0u), eR = accept::Energy(r, f, r.Frames(), 1u);
  SND_REQUIRE(eL + eR > 1.0);
  SND_CHECK_MSG(eR > 4.0 * eL, "pan: source at +x is not on the right (L %.3f R %.3f)", eL, eR);
  const snd_vec3 halfRight{0.70710678f, 0.0f, 0.70710678f};
  f = PlayShot(r, halfRight);
  SND_REQUIRE(accept::Energy(r, f, r.Frames(), 0u) > 0.5);
  const int panLag = accept::LagOfRightLead(r, f, r.Frames() - f, 48);
  SND_CHECK_MSG(panLag == 0, "pan: lag %d samples, expected 0 (gains only)", panLag);

  // Headphones: binaural on the voice path; the right ear leads.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().spatial_effective == SND_SPATIAL_MODE_BINAURAL; }, "binaural"));
  SND_REQUIRE(r.StepUntil([&] { return r.Settled() && r.Binaural().mode_weight == 1.0f; }, "binaural crossfade done"));
  r.Step(8);
  snd_binaural_info b{};
  f = PlayShot(r, right, &b);
  SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(b.requested, 1u);
  SND_CHECK_EQ(b.render_channels, 2u);
  SND_CHECK(b.capacity >= 1u);
  SND_CHECK_MSG(b.voices_binaural >= 1u, "voices_binaural %u while the 3D shot plays", b.voices_binaural);
  eL = accept::Energy(r, f, r.Frames(), 0u);
  eR = accept::Energy(r, f, r.Frames(), 1u);
  SND_CHECK_MSG(eR > eL, "binaural: the right ear is not louder (L %.3f R %.3f)", eL, eR);
  const int lag = accept::LagOfRightLead(r, f, r.Frames() - f, 96);
  const double ms = static_cast<double>(lag) * 1000.0 / accept::kRate;
  snd::test::Note("binaural lag of the left ear behind the right: %d samples = %.3f ms (pan: %d)", lag, ms, panLag);
  SND_CHECK_MSG(ms > 0.3, "binaural: right leads by %.3f ms, expected > 0.3 ms", ms);
  SND_CHECK_MSG(ms < 1.0, "binaural: %.3f ms is more than a head's ITD", ms);
}

SND_TEST(IndepAcceptance, SurroundNeedsAWideRender) {
  ACC_REQUIRE_BUILD();
  // The default create: 2-channel render on a 2-channel stream, the device says 5.1.
  {
    accept::Rig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI), SND_OK);
    r.Step(1);
    const snd_output_device_info i = r.Info();
    SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
    SND_CHECK_EQ(i.speaker_count, 6u);
    SND_CHECK_EQ(i.render_channels, 2u);
    SND_REQUIRE(r.StepUntil([&] { return r.State().device_kind == SND_DEVICE_KIND_HDMI; }, "HDMI used"));
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
    SND_CHECK_EQ(s.render_channels, 2u);
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK) != 0u);
    SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE, 0u);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);  // HDMI with a surround layout: no television stage
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    // The recipe's test: surround layout and a 2-channel render -> destroy and create again with 6.
    SND_CHECK(i.speaker_layout == SND_SPEAKER_LAYOUT_SURROUND_5 && i.render_channels == 2u);
  }
  // Created again with output_channels = 6 on a 6-channel stream.
  accept::Rig r(accept::Config(6u), accept::Device(6u));
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.device.Channels(), 6u);
  SND_REQUIRE(r.LoadMain());
  r.SetListenerFacingZ();
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI), SND_OK);
  r.Step(1);
  SND_CHECK_EQ(r.Info().render_channels, 6u);
  SND_CHECK_EQ(r.Info().channels, 6u);
  SND_REQUIRE(r.StepUntil([&] { return (r.State().flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE) != 0u; },
                          "SURROUND_ACTIVE"));
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK, 0u);
  SND_CHECK_EQ(r.State().render_channels, 6u);
  r.Step(4);
  const std::uint64_t f = r.Frames();
  const snd_vec3 behind{0.0f, 0.0f, -1.0f};
  SND_CHECK_EQ(snd_play_at(r.sys, Id("Shot3D"), &behind, nullptr), SND_OK);
  r.Step(30);
  double e[6] = {};
  for (std::uint32_t ch = 0; ch < 6u; ++ch) e[ch] = accept::Energy(r, f, r.Frames(), ch);
  snd::test::Note("behind on 5.1: energy L %.3f R %.3f C %.3f LFE %.3f SL %.3f SR %.3f", e[0], e[1], e[2], e[3], e[4],
                  e[5]);
  SND_REQUIRE(e[4] + e[5] > 1.0);
  SND_CHECK_MSG(e[4] + e[5] > 2.0 * (e[0] + e[1]), "behind: side pair %.3f is not louder than the front pair %.3f",
                e[4] + e[5], e[0] + e[1]);
}
