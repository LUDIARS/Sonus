// Independent tests of the fixes made after the final review (device-adaptive audio), api part.
//
// Written from the decisions and the documents, before the fix or the fixer's tests were read:
//  - api-2 (STATUS.md 5 "最後の差分全体への反証"): two latencies are the same when their bits are equal or both are
//    zero, whatever the FTZ / DAZ state of the owner thread. A report of 0 followed by a positive subnormal is one
//    change (one callback, change_count + 1), the published bits are the reported bits, and
//    snd_get_output_profile_state.device_latency_seconds has them too (types.h: the value fed to core); +0 -> -0 is
//    no change. FTZ / DAZ is set on the thread that calls snd_update (the owner).
//  - design.md 4.7 / proposal 3 / acceptance report 6.3 item 4: a latency the game's device gives that is negative,
//    NaN, infinite or >= 60 s counts as 0 from snd_create on, in snd_stats.output_latency_s and in
//    snd_timing.audible_delay_seconds, also for a game built on a header before 1.3.
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "indep_rig.hpp"
#include "snd/platform/cpu.hpp"

namespace {

std::uint64_t Bits(double x) { return std::bit_cast<std::uint64_t>(x); }
double D(std::uint64_t b) { return std::bit_cast<double>(b); }
using Ull = unsigned long long;

struct Calls {
  std::vector<snd_output_device_info> list;
};
void SND_CALL OnDevice(void* user, const snd_output_device_info* info) { static_cast<Calls*>(user)->list.push_back(*info); }

snd_output_device_info Info(const snd_system* sys) {
  snd_output_device_info i;
  std::memset(&i, 0, sizeof i);
  i.struct_size = sizeof i;
  SND_CHECK_EQ(snd_get_output_device_info(sys, &i), SND_OK);
  return i;
}
std::uint64_t CoreLatencyBits(const snd_system* sys) {
  snd_output_profile_state s;
  std::memset(&s, 0, sizeof s);
  s.struct_size = sizeof s;
  SND_CHECK_EQ(snd_get_output_profile_state(sys, &s), SND_OK);
  return Bits(s.device_latency_seconds);
}

snd_result Report(snd_system* sys, std::uint32_t kind, std::uint64_t latencyBits) {
  snd_output_device_report r;
  std::memset(&r, 0, sizeof r);
  snd_output_device_report_init(&r);
  r.kind = kind;
  r.output_latency_seconds = D(latencyBits);
  return snd_report_output_device(sys, &r);
}

// snd_update on the owner thread with FTZ / DAZ as given.
void Update(snd_system* sys, bool daz) {
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
  snd_update(sys);
  snd::platform::RestoreFpControl(saved);
}

bool DazAvailable() { return snd::platform::GetCpuFeatures().denormalControl; }

}  // namespace

SND_TEST(IndepFinalFixesApi, ASubnormalLatencyIsAChangeWithItsBits) {
  for (bool daz : {false, true}) {
    if (daz && !DazAvailable()) {
      snd::test::Note("no denormal control on this CPU: the DAZ half is not run");
      continue;
    }
    for (bool kindToo : {false, true}) {
      for (std::uint64_t sub : {0x0000000000000001ull, 0x000FFFFFFFFFFFFFull, 0x0008000000000000ull}) {
        indep::Rig r;
        SND_REQUIRE_EQ(r.created, SND_OK);
        Calls calls;
        SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDevice, &calls), SND_OK);
        SND_REQUIRE_EQ(Report(r.sys, SND_DEVICE_KIND_SPEAKERS, 0u), SND_OK);
        Update(r.sys, daz);
        SND_CHECK_EQ(calls.list.size(), std::size_t{1});
        std::uint32_t count = Info(r.sys).change_count;
        SND_CHECK_EQ(Bits(Info(r.sys).output_latency_seconds), 0u);
        SND_CHECK_EQ(CoreLatencyBits(r.sys), 0u);
        // 0 -> subnormal -> another subnormal -> 0 -> subnormal: a change every time.
        const std::uint64_t steps[] = {sub, sub ^ 0x2ull, 0u, sub};
        for (std::uint64_t bits : steps) {
          calls.list.clear();
          const std::uint32_t kind =
              kindToo && (count % 2u) != 0u ? SND_DEVICE_KIND_HEADPHONES : SND_DEVICE_KIND_SPEAKERS;
          SND_REQUIRE_EQ(Report(r.sys, kind, bits), SND_OK);
          Update(r.sys, daz);
          SND_CHECK_MSG(calls.list.size() == 1u, "DAZ %d, kind change %d, bits %016llx: %zu callbacks", daz, kindToo,
                        static_cast<Ull>(bits), calls.list.size());
          const snd_output_device_info i = Info(r.sys);
          SND_CHECK_MSG(i.change_count == count + 1u, "DAZ %d, kind change %d, bits %016llx: change_count %u, before %u",
                        daz, kindToo, static_cast<Ull>(bits), i.change_count, count);
          SND_CHECK_EQ(i.kind, kind);
          SND_CHECK_MSG(Bits(i.output_latency_seconds) == bits, "DAZ %d, kind change %d: reported %016llx, published %016llx",
                        daz, kindToo, static_cast<Ull>(bits), static_cast<Ull>(Bits(i.output_latency_seconds)));
          SND_CHECK_MSG(CoreLatencyBits(r.sys) == bits, "DAZ %d, kind change %d: reported %016llx, core has %016llx", daz,
                        kindToo, static_cast<Ull>(bits), static_cast<Ull>(CoreLatencyBits(r.sys)));
          if (!calls.list.empty()) {
            SND_CHECK_EQ(Bits(calls.list[0].output_latency_seconds), bits);
            SND_CHECK_EQ(calls.list[0].change_count, i.change_count);
          }
          count = i.change_count;
          // The same report again: nothing.
          calls.list.clear();
          SND_REQUIRE_EQ(Report(r.sys, kind, bits), SND_OK);
          Update(r.sys, daz);
          SND_CHECK_EQ(calls.list.size(), std::size_t{0});
          SND_CHECK_EQ(Info(r.sys).change_count, count);
        }
      }
    }
  }
}

SND_TEST(IndepFinalFixesApi, TheSignOfAZeroLatencyIsNoChange) {
  constexpr std::uint64_t kMinusZero = 0x8000000000000000ull;
  for (bool daz : {false, true}) {
    if (daz && !DazAvailable()) continue;
    for (std::uint64_t first : {std::uint64_t{0}, kMinusZero}) {
      indep::Rig r;
      SND_REQUIRE_EQ(r.created, SND_OK);
      Calls calls;
      SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDevice, &calls), SND_OK);
      SND_REQUIRE_EQ(Report(r.sys, SND_DEVICE_KIND_SPEAKERS, first), SND_OK);
      Update(r.sys, daz);
      const std::uint32_t count = Info(r.sys).change_count;
      calls.list.clear();
      for (std::uint64_t bits : {first ^ kMinusZero, first, first ^ kMinusZero}) {
        SND_REQUIRE_EQ(Report(r.sys, SND_DEVICE_KIND_SPEAKERS, bits), SND_OK);
        Update(r.sys, daz);
        SND_CHECK_MSG(calls.list.empty(), "DAZ %d: a zero of the other sign (%016llx) called back", daz, static_cast<Ull>(bits));
        SND_CHECK_EQ(Info(r.sys).change_count, count);
        SND_CHECK_EQ(Info(r.sys).output_latency_seconds, 0.0);
      }
    }
  }
}

// The same rule for the latency the game's own device gives after CHANGED.
SND_TEST(IndepFinalFixesApi, ASubnormalLatencyOfTheDeviceIsAChange) {
  for (bool daz : {false, true}) {
    if (daz && !DazAvailable()) continue;
    snd::mock::NullDeviceConfig dc;
    dc.latencySeconds = 0.0;
    indep::Rig r(apitest::SmallConfig(), dc);
    SND_REQUIRE_EQ(r.created, SND_OK);
    Calls calls;
    SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDevice, &calls), SND_OK);
    std::uint32_t want = 0;
    for (std::uint64_t bits : {0x0000000000000001ull, 0x000FFFFFFFFFFFFFull, 0x0000000000000000ull}) {
      r.device.SetLatencySeconds(D(bits));
      snd_device_event e{};
      e.kind = SND_DEVICE_EVENT_CHANGED;
      r.device.EmitEvent(e);
      Update(r.sys, daz);
      ++want;
      SND_CHECK_MSG(calls.list.size() == want && Info(r.sys).change_count == want, "DAZ %d, device latency %016llx: %zu callbacks, count %u, expected %u",
                    daz, static_cast<Ull>(bits), calls.list.size(), Info(r.sys).change_count, want);
      SND_CHECK_EQ(Bits(Info(r.sys).output_latency_seconds), bits);
      SND_CHECK_EQ(CoreLatencyBits(r.sys), bits);
    }
  }
}

// ================================================================================================
// The create-time clamp of the game device's latency
// ================================================================================================

namespace {

struct Delays {
  std::vector<std::uint64_t> clock;
  std::vector<double> delay;
  float stats = -1.0f;
  std::uint64_t info = 0;
};

// A run of a game whose device gives `latency`; `preV13`: with the config size of a header before 1.3 (408 on LP64: the
// last field ends at 404, FINAL.md F13).
Delays RunGame(double latency, bool preV13) {
  Delays d;
  snd::mock::NullDeviceConfig dc;
  dc.latencySeconds = latency;
  snd_config cfg = apitest::SmallConfig();
  if (preV13) cfg.struct_size = 408u;
  indep::Rig r(cfg, dc, false);
  SND_CHECK_EQ(r.created, SND_OK);
  if (r.created != SND_OK) return d;
  snd_callbacks cb{};
  cb.user = &d;
  cb.on_beat = [](void* u, snd_transport_handle, const snd_musical_time*, const snd_timing* t) {
    static_cast<Delays*>(u)->clock.push_back(t->clock_sample);
    static_cast<Delays*>(u)->delay.push_back(t->audible_delay_seconds);
  };
  snd_set_callbacks(r.sys, &cb);
  snd_transport_desc td{};
  td.bpm = 600.0f;
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  SND_CHECK(snd_create_transport(r.sys, &td).value != 0u);
  // The delay of a beat contains (clock - rendered end) / rate at the update that delivers it. The audio thread
  // refills after every pumped period, so each update waits until it has: otherwise the same beat is one block
  // (5.3 ms) nearer or farther from run to run.
  bool refilled = r.WaitRefill();
  for (int i = 0; i < 120 && refilled; ++i) {
    snd_update(r.sys);
    r.device.Pump(1);
    refilled = r.WaitRefill();
  }
  SND_CHECK_MSG(refilled, "the audio thread did not refill the ring");
  snd_stats s{};
  SND_CHECK_EQ(snd_get_stats(r.sys, &s), SND_OK);
  d.stats = s.output_latency_s;
  d.info = Bits(Info(r.sys).output_latency_seconds);
  return d;
}

}  // namespace

SND_TEST(IndepFinalFixesApi, AnUnusableLatencyAtCreateIsZeroFromTheStart) {
  if constexpr (offsetof(snd_config, output_profile_mode) != 404u || sizeof(snd_config) != 424u) {
    snd::test::Note("not LP64: the size of the older config is not 408 here, not run");
    return;
  } else {
    const double kInf = std::numeric_limits<double>::infinity();
    const double kNan = std::numeric_limits<double>::quiet_NaN();
    for (bool preV13 : {false, true}) {
      const Delays zero = RunGame(0.0, preV13);
      const Delays most = RunGame(59.0, preV13);  // the largest whole second that is used as it is
      SND_REQUIRE(zero.clock.size() >= 4u && most.clock.size() == zero.clock.size());
      SND_CHECK_NEAR(double(most.stats) - double(zero.stats), 59.0, 1e-4);
      for (std::size_t i = 0; i < zero.clock.size(); ++i) SND_CHECK_NEAR(most.delay[i] - zero.delay[i], 59.0, 1e-9);
      for (double bad : {-1e-9, -0.25, -kInf, kInf, kNan, -kNan, 60.0, 1e300, -5e-324}) {
        const Delays b = RunGame(bad, preV13);
        SND_CHECK_MSG(std::bit_cast<std::uint32_t>(b.stats) == std::bit_cast<std::uint32_t>(zero.stats),
                      "latency %g, older header %d: output_latency_s %g, with 0 it is %g", bad, preV13, double(b.stats),
                      double(zero.stats));
        SND_CHECK_EQ(b.info, 0u);
        SND_CHECK_MSG(b.clock == zero.clock, "latency %g: other beats", bad);
        if (b.clock != zero.clock) continue;
        for (std::size_t i = 0; i < b.delay.size(); ++i) {
          SND_CHECK_MSG(Bits(b.delay[i]) == Bits(zero.delay[i]), "latency %g, older header %d, beat %zu: audible delay %g, with 0 it is %g",
                        bad, preV13, i, b.delay[i], zero.delay[i]);
        }
      }
    }
  }
}
