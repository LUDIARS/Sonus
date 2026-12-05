// Independent acceptance test of WP-12, subject "compatibility": a game built against the header before 1.3
// (row OldConfigIsUntouched of the WP-12 brief's table). Expectations:
//  - CONTRACTS.md D-220, FINAL F13 / §1.6: a shorter accepted snd_config layout (kConfigSizePre13 among them) gets
//    output_profile_mode OFF, max_binaural_voices 0 and output_downmix 0, so its sound is bit-for-bit today's: the
//    same commands with and without device reports give the same captured audio, bit for bit;
//  - sonus.h: reports are still accepted and reach the device info (the query and the callback work for every
//    game); the profile state stays mode OFF / source NONE; snd_binaural_info has capacity 0 (path NONE).
// The two runs are driven block by block in the same order (bank loads, then the capture is cleared, then the
// same plays and steps); only the reports differ.
#include <cstdint>
#include <cstring>
#include <vector>

#include "config_check.hpp"
#include "indep_device_profile_acceptance_common.hpp"

using accept::Id;

namespace {

std::vector<float> RunOld(bool withReports, std::uint32_t* callbacks) {
  snd_config cfg = accept::Config();
  cfg.struct_size = static_cast<std::uint32_t>(snd::compose::kConfigSizePre13);
  accept::Rig r(cfg);
  SND_CHECK_EQ(r.created, SND_OK);
  if (r.created != SND_OK) return {};
  SND_CHECK(r.LoadMain());
  SND_CHECK(r.LoadProfiles());
  r.SetListenerFacingZ();
  r.Step(4);
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
    const snd_binaural_info b = r.Binaural();
    SND_CHECK_EQ(b.capacity, 0u);
    SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_NONE);
  }
  r.DetStep(2);
  r.device.ClearCapture();
  SND_CHECK(snd_play(r.sys, Id("Tone"), snd_emitter_handle{0}, nullptr).value != 0u);
  r.DetStep(8);
  const snd_vec3 right{1.0f, 0.0f, 0.0f};
  struct Rep {
    snd_device_kind kind;
    std::uint32_t mask;
    snd_device_transport transport;
    double latency;
  };
  const Rep reps[] = {{SND_DEVICE_KIND_HEADPHONES, 0x3u, 0u, -1.0},
                      {SND_DEVICE_KIND_BUILTIN_SPEAKER, 0x3u, SND_DEVICE_TRANSPORT_BUILTIN, 0.02},
                      {SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI, -1.0},
                      {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_BLUETOOTH, 0.18},
                      {SND_DEVICE_KIND_HEADSET, 0x3u, 0u, -1.0}};
  for (const Rep& p : reps) {
    if (withReports) {
      SND_CHECK_EQ(r.Report(p.kind, p.mask, p.transport, p.latency), SND_OK);
    }
    SND_CHECK_EQ(snd_play_at(r.sys, Id("Shot3D"), &right, nullptr), SND_OK);
    r.DetStep(40);
    if (withReports) {
      SND_CHECK_EQ(r.Info().kind, p.kind);
      const snd_output_profile_state s = r.State();
      SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
      SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
      SND_CHECK_EQ(s.snapshot, 0u);
      SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
      SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
    }
  }
  *callbacks = static_cast<std::uint32_t>(r.log.calls.size());
  SND_CHECK_EQ(r.refillTimeouts, 0u);
  return r.device.Captured();
}

}  // namespace

SND_TEST(IndepAcceptance, OldConfigSoundsTheSameWithReports) {
  ACC_REQUIRE_BUILD();
  std::uint32_t cbWith = 0, cbWithout = 0;
  const std::vector<float> with = RunOld(true, &cbWith);
  const std::vector<float> without = RunOld(false, &cbWithout);
  SND_CHECK_EQ(cbWith, 5u);  // the callback works for an old-layout game too
  SND_CHECK_EQ(cbWithout, 0u);
  SND_REQUIRE(!with.empty());
  SND_REQUIRE_EQ(with.size(), without.size());
  std::size_t firstDiff = with.size();
  for (std::size_t i = 0; i < with.size(); ++i) {
    if (std::memcmp(&with[i], &without[i], sizeof(float)) != 0) {
      firstDiff = i;
      break;
    }
  }
  SND_CHECK_MSG(firstDiff == with.size(), "the captures differ from sample %zu (%.9g vs %.9g) of %zu", firstDiff,
                firstDiff < with.size() ? static_cast<double>(with[firstDiff]) : 0.0,
                firstDiff < with.size() ? static_cast<double>(without[firstDiff]) : 0.0, with.size());
  // Not trivially equal: the capture holds the tone and the shots.
  double e = 0;
  for (float v : with) e += static_cast<double>(v) * static_cast<double>(v);
  SND_CHECK(e > 100.0);
}
