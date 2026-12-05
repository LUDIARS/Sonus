// Independent acceptance test of WP-12, subject "latency": the Bluetooth latency policy of a bank profile (row
// BluetoothLatencyPolicy of the WP-12 brief's table). Expectations:
//  - types.h snd_output_profile_state: timing_latency_seconds = (policy != OFFSET_ONLY ? device_latency_seconds
//    : 0) + latency_offset_seconds; latency_offset_seconds = profile offset + player offset; the row's offset is
//    latencyOffsetMs / 1000 (project-format.md; 40 ms travels as a float in OPRF, so 1e-7 of tolerance);
//  - D-231: the policy changes only the reported latency (snd_timing.audible_delay_seconds), not when sound
//    plays; a host-reported device latency reaches the device info (LATENCY_REPORTED) and the state;
//  - project-format.md: a profile with `transports` matches only a device whose transport is reported: a
//    Bluetooth-headphones report without a transport gets the built-in (binaural for BLUETOOTH_HEADPHONES,
//    policy DEVICE); with transport BLUETOOTH it gets "BtLate" (devicePlusOffset 40 ms), whose spatial mode
//    inherits the built-in (binaural).
// audible_delay_seconds is measured as in the api tests' method: beats drained by an update during which no block
// was rendered have audible_delay - (clock - rendered end) / rate = latency term + a constant, so the difference
// between two phases is the change of the latency term.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "indep_device_profile_acceptance_common.hpp"

using accept::Id;

namespace {

struct BeatLog {
  std::vector<double> delay;
  std::vector<std::uint64_t> clock;
};
void SND_CALL OnBeat(void* user, snd_transport_handle, const snd_musical_time*, const snd_timing* t) {
  auto* b = static_cast<BeatLog*>(user);
  b->delay.push_back(t->audible_delay_seconds);
  b->clock.push_back(t->clock_sample);
}

// Steps `periods` periods; returns the residuals of the beats drained while no block rendered.
std::vector<double> Run(accept::Rig& r, BeatLog& log, int periods) {
  std::vector<double> res;
  for (int i = 0; i < periods; ++i) {
    SND_CHECK(r.WaitRefill());
    const std::uint64_t b0 = r.Driver()->Stats().core.blocksRendered;
    const std::size_t n0 = log.delay.size();
    snd_update(r.sys);
    const std::uint64_t b1 = r.Driver()->Stats().core.blocksRendered;
    for (std::size_t k = n0; k < log.delay.size(); ++k) {
      if (b0 != b1) continue;
      res.push_back(log.delay[k] -
                    (static_cast<double>(log.clock[k]) - static_cast<double>(b1 * accept::kBlock)) / accept::kRate);
    }
    r.device.Pump(1);
  }
  return res;
}

double Spread(const std::vector<double>& v, double* mean) {
  double lo = 1e300, hi = -1e300, s = 0;
  for (double x : v) {
    lo = std::min(lo, x);
    hi = std::max(hi, x);
    s += x;
  }
  *mean = v.empty() ? 0.0 : s / static_cast<double>(v.size());
  return v.empty() ? 1e300 : hi - lo;
}

}  // namespace

SND_TEST(IndepAcceptance, BluetoothLatencyPolicyOfABankProfile) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadMain());
  SND_REQUIRE(r.LoadProfiles());
  r.settle = false;
  BeatLog log;
  snd_callbacks cb{};
  cb.user = &log;
  cb.on_beat = &OnBeat;
  SND_REQUIRE_EQ(snd_set_callbacks(r.sys, &cb), SND_OK);
  snd_transport_desc td{};
  td.bpm = 600.0f;  // a beat every 4800 frames
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  SND_REQUIRE(snd_create_transport(r.sys, &td).value != 0u);

  // Phase A: Bluetooth headphones without a transport, 180 ms: the built-in (DEVICE policy).
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_UNKNOWN, 0.18), SND_OK);
  (void)Run(r, log, 2);
  SND_REQUIRE(r.StepUntil([&] { return r.State().device_kind == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES && r.Settled(); },
                          "Bluetooth headphones, built-in"));
  {
    const snd_output_device_info i = r.Info();
    SND_CHECK_EQ(i.output_latency_seconds, 0.18);
    SND_CHECK((i.flags & SND_DEVICE_INFO_LATENCY_REPORTED) != 0u);
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(s.device_latency_seconds, 0.18);
    SND_CHECK_EQ(s.latency_offset_seconds, 0.0);
    SND_CHECK_EQ(s.timing_latency_seconds, 0.18);
  }
  const std::vector<double> a = Run(r, log, 120);
  snd_stats stA{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &stA), SND_OK);

  // Phase B: the same device over Bluetooth: "BtLate", device + 40 ms.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_BLUETOOTH, 0.18), SND_OK);
  (void)Run(r, log, 2);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("BtLate") && r.Settled(); }, "BtLate"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
    SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_BLUETOOTH);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);  // inherit -> built-in of BLUETOOTH_HEADPHONES
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.device_latency_seconds, 0.18);
    SND_CHECK_NEAR(s.latency_offset_seconds, 0.04, 1e-7);
    SND_CHECK_EQ(s.timing_latency_seconds, s.device_latency_seconds + s.latency_offset_seconds);
    SND_CHECK_NEAR(s.timing_latency_seconds, 0.18 + 0.04, 1e-7);
  }
  const std::vector<double> b = Run(r, log, 120);
  double ma = 0, mb = 0;
  const double sa = Spread(a, &ma), sb = Spread(b, &mb);
  SND_REQUIRE(a.size() >= 5u && b.size() >= 5u);
  SND_CHECK_MSG(sa < 1e-9 && sb < 1e-9, "the residual is not constant within a phase (%.3g, %.3g)", sa, sb);
  snd::test::Note("audible_delay moved by %.9f s with BtLate (state offset %.9f)", mb - ma,
                  r.State().latency_offset_seconds);
  SND_CHECK_NEAR(mb - ma, r.State().latency_offset_seconds, 1e-9);

  // Back to the transport-less report: the built-in again, the offset leaves the reported delay.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_UNKNOWN, 0.18), SND_OK);
  (void)Run(r, log, 2);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && r.Settled(); },
                          "built-in again"));
  const std::vector<double> c = Run(r, log, 120);
  double mc = 0;
  SND_CHECK(Spread(c, &mc) < 1e-9);
  SND_CHECK_NEAR(mc, ma, 1e-9);
}

// design.md 2.6: a re-read device latency (OutputLatencySeconds or the host's report) reaches
// snd_timing.audible_delay_seconds and snd_stats.output_latency_s.
SND_TEST(IndepAcceptance, ReportedDeviceLatencyReachesTheStats) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step(4);
  snd_stats s0{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &s0), SND_OK);  // the mock's 10 ms + render ahead
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_UNKNOWN, 0.18), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().device_kind == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES && r.Settled(); },
                          "built-in"));
  r.Step(4);
  snd_stats s1{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &s1), SND_OK);
  snd::test::Note("output_latency_s: mock %.6f, reported 0.18 -> %.6f", static_cast<double>(s0.output_latency_s),
                  static_cast<double>(s1.output_latency_s));
  SND_CHECK_NEAR(static_cast<double>(s1.output_latency_s) - static_cast<double>(s0.output_latency_s), 0.18 - 0.010, 1e-5);
}
