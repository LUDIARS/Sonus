// Independent tests of the output-profile API, the device -> core hook and the binaural query (contract 1.3,
// WP-08; FINAL.md §0 F5 F9 F10 F12 F13 F14 F17, §1.1, §1.3, §1.6, §2 S3-S5 S8; CONTRACTS.md D-95 (1.3 note),
// D-227, D-228, D-232, D-236). Written from the header comments of snd_set_output_profile_mode /
// snd_select_output_profile / snd_set_output_latency_offset / snd_get_output_profile_state /
// snd_get_binaural_info (sonus.h), the types.h comments, those decisions and the WP-08 brief ("Attack surface
// for the independent tester"), before reading the implementation or the implementer's tests.
//
// Determinism: every scene is driven by ProfRig::Tick, which waits until the audio thread has refilled its ring
// (so it is idle) BEFORE snd_update publishes, then pumps one period. Commands therefore apply at a block fixed
// by the tick count, the capture is aligned with the common clock, and the synths write a pure function of
// snd_render_context.clock_sample. Two runs of the same scene are compared sample for sample; a difference is a
// finding about the code, not timing. Two timing effects are excluded explicitly: a LOW_LATENCY synth callback that
// misses its real-time deadline is muted and demoted (every check that depends on samples runs inside
// indep::WithoutDemotion, indep_demotion.hpp), and after a channel-count CHANGED Tick waits until the ring is
// refilled in the device's new format (ProfRig::WaitRefillInDeviceFormat).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <thread>
#include <vector>

#include "config_check.hpp"
#include "fake_platform_device.hpp"
#include "indep_demotion.hpp"
#include "indep_rig.hpp"

using apitest::SmallConfig;
using indep::DemotionRun;
using indep::gDemotions;
using indep::WithoutDemotion;

namespace {

constexpr std::uint32_t kStateSize = 96u;
constexpr std::uint32_t kBinauralSize = 40u;
constexpr std::uint32_t kBlock = 256u;
static_assert(sizeof(snd_output_profile_state) == kStateSize, "1.3 state size");
static_assert(sizeof(snd_binaural_info) == kBinauralSize, "1.3 binaural info size");
constexpr std::uint32_t kAllFlags = 0x7Fu;
// Transition of a switch (config default 250 ms) in blocks of 256 frames at 48 kHz, plus margin.
constexpr std::uint32_t kTransitionTicks = 47u;
constexpr std::uint32_t kSettleTicks = 120u;

// ---- expectations from the specification ---------------------------------------------------------

bool HeadphonesClass(std::uint32_t kind) {  // F12 / D-227: binaural built-ins
  return kind == SND_DEVICE_KIND_HEADPHONES || kind == SND_DEVICE_KIND_HEADSET ||
         kind == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES;
}
std::uint32_t LayoutOfMask(std::uint32_t mask) {  // types.h: bed of the mask without LFE / TOP bits, exact match
  const std::uint32_t bed = mask & ~(0x8u | 0x3F800u);
  switch (bed) {
    case 0x0u: return SND_SPEAKER_LAYOUT_UNKNOWN;
    case 0x4u: return SND_SPEAKER_LAYOUT_MONO;
    case 0x3u: return SND_SPEAKER_LAYOUT_STEREO;
    case 0x33u: case 0x603u: return SND_SPEAKER_LAYOUT_QUAD;
    case 0x37u: case 0x607u: return SND_SPEAKER_LAYOUT_SURROUND_5;
    case 0x637u: return SND_SPEAKER_LAYOUT_SURROUND_7;
    default: return SND_SPEAKER_LAYOUT_OTHER;
  }
}
bool SurroundLayout(std::uint32_t layout) {
  return layout == SND_SPEAKER_LAYOUT_QUAD || layout == SND_SPEAKER_LAYOUT_SURROUND_5 ||
         layout == SND_SPEAKER_LAYOUT_SURROUND_7;
}

struct Expect {
  std::uint32_t spatialRequested;
  std::uint32_t spatialEffective;
  std::uint32_t stage;
  std::uint32_t flags;  // among BINAURAL_FALLBACK / SURROUND_ACTIVE / SURROUND_FALLBACK
};

// The built-in profile of a device (F9, F10, F12): render / device channels and binaural capacity decide the
// effective spatial mode and the surround flag.
Expect BuiltinOf(std::uint32_t kind, std::uint32_t layout, std::uint32_t deviceChannels, std::uint32_t renderChannels,
                 std::uint32_t capacity) {
  Expect e{};
  e.spatialRequested = HeadphonesClass(kind) ? SND_SPATIAL_MODE_BINAURAL : SND_SPATIAL_MODE_PAN;
  if (kind == SND_DEVICE_KIND_BUILTIN_SPEAKER) {
    e.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  } else if (kind == SND_DEVICE_KIND_HDMI &&
             (layout == SND_SPEAKER_LAYOUT_UNKNOWN || layout == SND_SPEAKER_LAYOUT_MONO ||
              layout == SND_SPEAKER_LAYOUT_STEREO)) {
    e.stage = SND_OUTPUT_STAGE_TELEVISION;
  } else {
    e.stage = SND_OUTPUT_STAGE_OFF;
  }
  const bool pathOk = capacity > 0u && renderChannels != 1u;  // path NONE: capacity 0 or mono render
  const bool deviceMono = deviceChannels == 1u || layout == SND_SPEAKER_LAYOUT_MONO;
  e.spatialEffective = SND_SPATIAL_MODE_PAN;
  if (e.spatialRequested == SND_SPATIAL_MODE_BINAURAL) {
    if (pathOk && !deviceMono) {
      e.spatialEffective = SND_SPATIAL_MODE_BINAURAL;
    } else {
      e.flags |= SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK;
    }
  }
  if (SurroundLayout(layout)) {
    const bool wide = renderChannels == 4u || renderChannels == 6u || renderChannels == 8u;
    e.flags |= wide ? SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE : SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK;
  }
  return e;
}
constexpr std::uint32_t kExpectFlagMask = SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK |
                                          SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE |
                                          SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK;
const Expect kNeutral{SND_SPATIAL_MODE_PAN, SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF, 0u};

// What is applied, for the change_count / TRANSITIONING rule. types.h: change_count counts "switches of what is
// applied (bank id, resolved fields, effective spatial mode); a change of mode, source or device fields alone is
// not counted"; STATUS.md section 5 (the three classes): a Switch (+1, TRANSITIONING) exactly when the applied
// profile differs, a Restate or a Refresh (+0, no new TRANSITIONING) otherwise. Every built-in row has no
// snapshot, latency DEVICE, offset 0, amount 1 (WP-07 built-in table, F12), and so does the neutral profile of
// mode OFF / an unknown kind ("everything else": PAN, stage OFF): two built-ins differ exactly in the requested
// spatial mode, the effective spatial mode and the stage.
struct Applied {
  std::uint32_t requested, effective, stage;
  bool operator==(const Applied& o) const {
    return requested == o.requested && effective == o.effective && stage == o.stage;
  }
  bool operator!=(const Applied& o) const { return !(*this == o); }
};
Applied AppliedOf(const Expect& e) { return Applied{e.spatialRequested, e.spatialEffective, e.stage}; }
Applied AppliedOf(const snd_output_profile_state& s) {
  return Applied{s.spatial_requested, s.spatial_effective, s.stage};
}
// change_count after going from `from` to `to`, given the count `before`.
std::uint32_t CountAfter(std::uint32_t before, const Applied& from, const Applied& to) {
  return before + (from != to ? 1u : 0u);
}

// ---- signals (integer arithmetic: the same float everywhere) --------------------------------------

// Triangle of period 400 frames, amplitude 0.25, plus a slower one: a smooth signal with a known slope.
float Smooth(std::uint64_t n) {
  const std::int32_t a = static_cast<std::int32_t>(n % 400u);
  const std::int32_t tri = a < 200 ? a - 100 : 300 - a;  // -100..100
  const std::int32_t b = static_cast<std::int32_t>(n % 2000u);
  const std::int32_t tri2 = b < 1000 ? b - 500 : 1500 - b;  // -500..500
  return static_cast<float>(tri) / 400.0f + static_cast<float>(tri2) / 4000.0f;
}
void SND_CALL SmoothSynth(void*, float* const* out, std::uint32_t channels, std::uint32_t frames,
                          const snd_render_context* ctx) {
  for (std::uint32_t c = 0; c < channels; ++c) {
    for (std::uint32_t f = 0; f < frames; ++f) out[c][f] = Smooth(ctx->clock_sample + f);
  }
}
// 0 before the clock in *user (a uint64_t), 0.25 from it on.
void SND_CALL StepSynth(void* user, float* const* out, std::uint32_t channels, std::uint32_t frames,
                        const snd_render_context* ctx) {
  const std::uint64_t at = *static_cast<const std::uint64_t*>(user);
  for (std::uint32_t c = 0; c < channels; ++c) {
    for (std::uint32_t f = 0; f < frames; ++f) out[c][f] = ctx->clock_sample + f >= at ? 0.25f : 0.0f;
  }
}

// ---- rig ------------------------------------------------------------------------------------------

snd_config ProfileConfig(std::uint32_t renderChannels = 2u) {
  snd_config c = SmallConfig();
  c.output_channels = renderChannels;
  c.max_voice_channels = 8;
  return c;
}
snd::mock::NullDeviceConfig DeviceOf(std::uint32_t channels) {
  snd::mock::NullDeviceConfig dc;
  dc.channels = channels;
  dc.honorRequest = false;
  return dc;
}

snd_output_profile_state QueryState(const snd_system* sys) {
  snd_output_profile_state s;
  std::memset(&s, 0xEE, sizeof(s));
  s.struct_size = kStateSize;
  const snd_result r = snd_get_output_profile_state(sys, &s);
  SND_CHECK_EQ(r, SND_OK);
  return s;
}
snd_binaural_info QueryBinaural(const snd_system* sys) {
  snd_binaural_info b;
  std::memset(&b, 0xEE, sizeof(b));
  b.struct_size = kBinauralSize;
  const snd_result r = snd_get_binaural_info(sys, &b);
  SND_CHECK_EQ(r, SND_OK);
  return b;
}
snd_output_device_info QueryDevice(const snd_system* sys) {
  snd_output_device_info i{};
  i.struct_size = static_cast<std::uint32_t>(sizeof(i));
  SND_CHECK_EQ(snd_get_output_device_info(sys, &i), SND_OK);
  return i;
}

snd_output_device_report MakeReport(std::uint32_t kind, std::uint32_t mask = 0x3u, std::uint32_t transport = 0u,
                                    double latency = -1.0) {
  snd_output_device_report r;
  snd_output_device_report_init(&r);
  r.kind = kind;
  r.transport = transport;
  r.speaker_mask = mask;
  r.output_latency_seconds = latency;
  return r;
}

struct ProfRig : indep::Rig {
  explicit ProfRig(snd_config cfg = ProfileConfig(), snd::mock::NullDeviceConfig dc = DeviceOf(2))
      : indep::Rig(cfg, dc, false) {}
  ~ProfRig() { indep::gDemotions.fetch_add(indep::DemotionsOf(sys)); }  // for indep::WithoutDemotion
  ProfRig(const ProfRig&) = delete;
  ProfRig& operator=(const ProfRig&) = delete;
  // Publish only while the audio thread is idle (ring full), then let it render exactly one more period.
  void Tick(std::uint32_t periods = 1) {
    for (std::uint32_t i = 0; i < periods; ++i) {
      if (!WaitRefill()) ++refillTimeouts;
      snd_update(sys);
      device.Pump(1);
      if (!WaitRefillInDeviceFormat()) ++refillTimeouts;
    }
  }
  // After a pumped period: the ring is full again AND in the device's current channel count. After a
  // channel-count CHANGED the device plays silence without reading the ring until the audio thread has
  // answered the format request its callback posted; until then the driver's stats still describe the old
  // ring, which stays full, so "queued >= target" alone holds without the audio thread having run at all.
  // On a machine where the audio thread is not real-time (the CI runners) and the CPU is busy, the 400
  // "periods" of TickUntil then went by in a few ms with no block rendered (wakeups and blocksRendered
  // unchanged, every callback silence): the CI failure of ManualByKindIgnoresLaterDeviceChanges. The
  // device's callback ran on its current count in the pump just made, so the writer has been asked for it.
  bool WaitRefillInDeviceFormat() {
    snd::platform::AudioDriver* d = Driver();
    if (d == nullptr) return false;
    // A bound for a named failure (refillTimeouts), never a pacing: the condition is what is waited for.
    for (std::uint32_t i = 0; i < 400000u; ++i) {  // 400000 x 50 us = 20 s, as WaitRefill
      const snd::platform::DriverStats s = d->Stats().core;
      if (s.channels == device.Channels() && s.targetFrames != 0u && s.queuedFrames >= s.targetFrames) return true;
      std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    return false;
  }
  snd_result Report(std::uint32_t kind, std::uint32_t mask = 0x3u, std::uint32_t transport = 0u) {
    const snd_output_device_report r = MakeReport(kind, mask, transport);
    return snd_report_output_device(sys, &r);
  }
  snd_output_profile_state State() const { return QueryState(sys); }
  // Steps one period at a time until `done` holds, at most `max` periods (never wall-clock); false + a
  // message naming `what` when it never happens.
  bool TickUntil(const std::function<bool()>& done, const char* what, std::uint32_t max = 400u) {
    const snd::platform::AudioDriverStats before = DriverStats();
    for (std::uint32_t i = 0; i < max; ++i) {
      if (done()) return true;
      Tick();
    }
    const bool ok = done();
    SND_CHECK_MSG(ok, "%s: not observed within %u periods", what, max);
    if (!ok) Trace(what, before);
    return ok;
  }
  snd::platform::AudioDriverStats DriverStats() {
    snd::platform::AudioDriver* d = Driver();
    return d != nullptr ? d->Stats() : snd::platform::AudioDriverStats{};
  }
  // Printed only when a bounded wait failed, so that a failure on CI explains itself: what the driver, the
  // device, the device info and the profile state showed at the start of the wait and at its end.
  void Trace(const char* what, const snd::platform::AudioDriverStats& b) {
    const snd::platform::AudioDriverStats e = DriverStats();
    const snd_output_profile_state s = State();
    snd_output_device_info info{};
    info.struct_size = static_cast<std::uint32_t>(sizeof(info));
    (void)snd_get_output_device_info(sys, &info);
    std::printf("  trace (%s):\n", what);
    const auto line = [](const char* when, const snd::platform::AudioDriverStats& x) {
      std::printf("    driver %-5s: channels %u queued %u target %u blocks %llu callbacks %llu lost %llu dropped %llu "
                  "formatChanges %llu underruns %llu wakeups %llu events %llu priority %u\n",
                  when, x.core.channels, x.core.queuedFrames, x.core.targetFrames,
                  static_cast<unsigned long long>(x.core.blocksRendered),
                  static_cast<unsigned long long>(x.core.callbacks), static_cast<unsigned long long>(x.core.lostFrames),
                  static_cast<unsigned long long>(x.core.droppedFrames),
                  static_cast<unsigned long long>(x.core.formatChanges),
                  static_cast<unsigned long long>(x.core.underruns), static_cast<unsigned long long>(x.wakeups),
                  static_cast<unsigned long long>(x.events), static_cast<unsigned>(x.priority));
    };
    line("start", b);
    line("end", e);
    std::printf("    device channels %u, periods pumped %llu; device info: kind %u channels %u change_count %u; "
                "refill timeouts %u\n",
                device.Channels(), static_cast<unsigned long long>(device.PeriodsPumped()), info.kind, info.channels,
                info.change_count, refillTimeouts);
    std::printf("    state: mode %u source %u device_kind %u device_layout %u device_channels %u spatial %u/%u stage %u "
                "flags 0x%x change_count %u\n",
                s.mode, s.source, s.device_kind, s.device_layout, s.device_channels, s.spatial_requested,
                s.spatial_effective, s.stage, s.flags, s.change_count);
  }
  snd_binaural_info Binaural() const { return QueryBinaural(sys); }
  // Ticks until the state shows no transition (at most `max`); returns the ticks used.
  std::uint32_t SettleProfile(std::uint32_t max = kSettleTicks) {
    for (std::uint32_t i = 0; i < max; ++i) {
      if ((State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u) return i;
      Tick();
    }
    return max;
  }
  snd_emitter_handle emitter{0};
  std::uint64_t stepAt = 0;
};


void SetListener(snd_system* sys) {
  snd_listener_desc l{};
  l.forward = snd_vec3{0.0f, 0.0f, 1.0f};
  l.up = snd_vec3{0.0f, 1.0f, 0.0f};
  l.weight = 1.0f;
  l.enabled = 1u;
  SND_CHECK_EQ(snd_set_listener(sys, 0, &l), SND_OK);
}
// A 3D mono voice at (x, 0, z) playing `cb`.
snd_playback_handle Play3D(ProfRig& r, snd_synth_callback cb, void* user, float x, float z) {
  SetListener(r.sys);
  r.emitter = snd_create_emitter(r.sys);
  const snd_vec3 pos{x, 0.0f, z};
  SND_CHECK_EQ(snd_set_transform(r.sys, r.emitter, &pos, nullptr, nullptr), SND_OK);
  snd_synth_desc d{};
  d.callback = cb;
  d.user = user;
  d.channels = 1;
  d.mode = SND_SYNTH_LOW_LATENCY;
  d.volume = 1.0f;
  return snd_play_synth(r.sys, &d, r.emitter, nullptr);
}
snd_playback_handle Play2D(ProfRig& r, snd_synth_callback cb, void* user) {
  snd_synth_desc d{};
  d.callback = cb;
  d.user = user;
  d.channels = 1;
  d.mode = SND_SYNTH_LOW_LATENCY;
  d.volume = 1.0f;
  return snd_play_synth(r.sys, &d, snd_emitter_handle{0}, nullptr);
}

// The state fields that a built-in profile decides.
void CheckBuiltin(const snd_output_profile_state& s, const Expect& e, const char* what) {
  SND_CHECK_MSG(s.spatial_requested == e.spatialRequested, "%s: spatial_requested %u, expected %u", what,
                s.spatial_requested, e.spatialRequested);
  SND_CHECK_MSG(s.spatial_effective == e.spatialEffective, "%s: spatial_effective %u, expected %u", what,
                s.spatial_effective, e.spatialEffective);
  SND_CHECK_MSG(s.stage == e.stage, "%s: stage %u, expected %u", what, s.stage, e.stage);
  SND_CHECK_MSG((s.flags & kExpectFlagMask) == e.flags, "%s: flags 0x%x, expected 0x%x (of 0x%x)", what, s.flags,
                e.flags, kExpectFlagMask);
  SND_CHECK_MSG(s.profile == 0u && s.snapshot == 0u, "%s: profile / snapshot not 0 for a built-in", what);
  SND_CHECK_MSG((s.flags & ~kAllFlags) == 0u, "%s: undefined flag bits 0x%x", what, s.flags);
  SND_CHECK_MSG(s.stage_amount >= 0.0f && s.stage_amount <= 1.0f, "%s: stage_amount %g", what,
                static_cast<double>(s.stage_amount));
  if (e.stage != SND_OUTPUT_STAGE_OFF) {
    SND_CHECK_MSG(s.stage_amount > 0.0f, "%s: active stage with amount 0", what);
  }
  SND_CHECK_MSG(s.latency_policy != SND_LATENCY_POLICY_INHERIT, "%s: latency_policy INHERIT in the state", what);
  // timing = (policy != OFFSET_ONLY ? device : 0) + offset, exactly (same struct).
  const double t = (s.latency_policy != SND_LATENCY_POLICY_OFFSET_ONLY ? s.device_latency_seconds : 0.0) +
                   s.latency_offset_seconds;
  SND_CHECK_MSG(std::memcmp(&t, &s.timing_latency_seconds, sizeof(double)) == 0,
                "%s: timing %.17g != formula %.17g", what, s.timing_latency_seconds, t);
}

// Invariants any state must satisfy whatever thread reads it.
bool StateWellFormed(const snd_output_profile_state& s) {
  if (s.struct_size != kStateSize || s.mode > SND_OUTPUT_PROFILE_OFF) return false;
  if (s.source > SND_OUTPUT_PROFILE_SOURCE_BANK) return false;
  if (s.spatial_effective != SND_SPATIAL_MODE_PAN && s.spatial_effective != SND_SPATIAL_MODE_BINAURAL) return false;
  if (s.stage > SND_OUTPUT_STAGE_TELEVISION || s.latency_policy > SND_LATENCY_POLICY_OFFSET_ONLY) return false;
  if ((s.flags & ~kAllFlags) != 0u) return false;
  if (!(s.stage_amount >= 0.0f && s.stage_amount <= 1.0f)) return false;
  if (s.device_kind > SND_DEVICE_KIND_VIRTUAL || s.device_layout > SND_SPEAKER_LAYOUT_OTHER) return false;
  const double t = (s.latency_policy != SND_LATENCY_POLICY_OFFSET_ONLY ? s.device_latency_seconds : 0.0) +
                   s.latency_offset_seconds;
  return std::memcmp(&t, &s.timing_latency_seconds, sizeof(double)) == 0;
}

// ---- deterministic scenes for sample comparisons ---------------------------------------------------

using Action = std::function<void(ProfRig&, std::uint32_t tick)>;
struct SceneResult {
  std::vector<float> capture;
  std::vector<snd_output_profile_state> states;  // after every tick
  std::uint32_t timeouts = 0;
  bool ok = false;
};
// Creates a system, starts a 3D smooth voice at (1, 0, 1) and a 2D one, runs `ticks` ticks calling `act`
// before each tick's snd_update. Everything that reaches core is published while the audio thread is idle.
SceneResult RunScene(const snd_config& cfg, std::uint32_t deviceChannels, std::uint32_t ticks, const Action& act,
                     snd_synth_callback synth2D = &SmoothSynth, void* user2D = nullptr) {
  SceneResult out;
  ProfRig r(cfg, DeviceOf(deviceChannels));
  if (r.created != SND_OK) return out;
  if (Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value == 0u) return out;
  if (Play2D(r, synth2D, user2D).value == 0u) return out;
  for (std::uint32_t t = 0; t < ticks; ++t) {
    if (!r.WaitRefill()) ++r.refillTimeouts;
    if (act) act(r, t);
    snd_update(r.sys);
    r.device.Pump(1);
    if (!r.WaitRefill()) ++r.refillTimeouts;
    out.states.push_back(r.State());
  }
  out.capture = r.device.Captured();
  out.timeouts = r.refillTimeouts;
  out.ok = true;
  return out;
}
// First differing sample index (interleaved) or -1.
long long FirstDifference(const std::vector<float>& a, const std::vector<float>& b) {
  const std::size_t n = a.size() < b.size() ? a.size() : b.size();
  for (std::size_t i = 0; i < n; ++i) {
    if (std::memcmp(&a[i], &b[i], sizeof(float)) != 0) return static_cast<long long>(i);
  }
  return a.size() == b.size() ? -1 : static_cast<long long>(n);
}
// Largest |y[n] - y[n-1]| of channel `ch` over frames [from, to).
float MaxStep(const std::vector<float>& cap, std::uint32_t channels, std::uint32_t ch, std::size_t from, std::size_t to) {
  float m = 0.0f;
  const std::size_t frames = cap.size() / channels;
  if (to > frames) to = frames;
  for (std::size_t f = from < 1u ? 1u : from; f < to; ++f) {
    const float d = std::fabs(cap[f * channels + ch] - cap[(f - 1u) * channels + ch]);
    if (d > m) m = d;
  }
  return m;
}

float MaxStep2(const std::vector<float>& cap, std::size_t from, std::size_t to) {
  return std::max(MaxStep(cap, 2u, 0u, from, to), MaxStep(cap, 2u, 1u, from, to));
}

}  // namespace

// ================================================================================================
// Arguments, struct_size (F14) and thread rules
// ================================================================================================

SND_TEST(IndepOutputProfile, NullAndOutOfRangeArgumentsAreRefusedAndChangeNothing) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(3);
  const snd_output_profile_state before = r.State();
  SND_CHECK_EQ(snd_set_output_profile_mode(nullptr, SND_OUTPUT_PROFILE_OFF), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_select_output_profile(nullptr, SND_DEVICE_KIND_HEADPHONES, 0), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_latency_offset(nullptr, 0.1), SND_ERR_INVALID_ARGUMENT);
  snd_output_profile_state s{};
  s.struct_size = kStateSize;
  snd_binaural_info b{};
  b.struct_size = kBinauralSize;
  SND_CHECK_EQ(snd_get_output_profile_state(nullptr, &s), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_get_output_profile_state(r.sys, nullptr), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_get_binaural_info(nullptr, &b), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_get_binaural_info(r.sys, nullptr), SND_ERR_INVALID_ARGUMENT);
  for (const std::uint32_t mode : {3u, 4u, 0x100u, 0x80000000u, 0xFFFFFFFFu}) {
    SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, mode), SND_ERR_INVALID_ARGUMENT);
  }
  for (const std::uint32_t kind : {18u, 19u, 31u, 32u, 0x100u, 0xFFFFFFFFu}) {
    SND_CHECK_EQ(snd_select_output_profile(r.sys, kind, 0), SND_ERR_INVALID_ARGUMENT);
    SND_CHECK_EQ(snd_select_output_profile(r.sys, kind, 0x1234u), SND_ERR_INVALID_ARGUMENT);
  }
  const double inf = std::numeric_limits<double>::infinity();
  const double above = std::nextafter(1.0, 2.0);
  const double below = std::nextafter(-1.0, -2.0);
  for (const double v : {std::numeric_limits<double>::quiet_NaN(), -std::numeric_limits<double>::quiet_NaN(), inf, -inf,
                         above, below, 1.5, -1.5, 2.0, 1e300, -1e300}) {
    SND_CHECK_MSG(snd_set_output_latency_offset(r.sys, v) == SND_ERR_INVALID_ARGUMENT, "offset %.17g accepted", v);
  }
  r.Tick(3);
  const snd_output_profile_state after = r.State();
  SND_CHECK(std::memcmp(&before, &after, sizeof(before)) == 0);  // nothing changed
  SND_CHECK_EQ(after.mode, SND_OUTPUT_PROFILE_AUTO);
}

SND_TEST(IndepOutputProfile, LatencyOffsetBoundariesAreAcceptedExactly) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const double denorm = std::numeric_limits<double>::denorm_min();
  const double values[] = {1.0, -1.0, 0.0, -0.0, 0.1, -0.1, 0.123456789012345678, denorm, -denorm,
                           std::nextafter(1.0, 0.0), std::nextafter(-1.0, 0.0), 1.0 / 3.0, 1e-300};
  for (const double v : values) {
    SND_REQUIRE_EQ(snd_set_output_latency_offset(r.sys, v), SND_OK);
    r.Tick();
    const snd_output_profile_state s = r.State();
    // "the state query returns exactly the value set" (sonus.h); built-in profiles add no offset of their own.
    SND_CHECK_MSG(std::memcmp(&s.latency_offset_seconds, &v, sizeof(double)) == 0,
                  "offset %.17g came back as %.17g", v, s.latency_offset_seconds);
    CheckBuiltin(s, kNeutral, "neutral with offset");
  }
}

SND_TEST(IndepOutputProfile, StateStructSizeRulesWithGuardBytes) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  unsigned char buf[256];
  for (const std::uint32_t size : {0u, 1u, 4u, 88u, 95u}) {
    std::memset(buf, 0xCD, sizeof(buf));
    std::memcpy(buf, &size, sizeof(size));
    SND_CHECK_EQ(snd_get_output_profile_state(r.sys, reinterpret_cast<snd_output_profile_state*>(buf)),
                 SND_ERR_INVALID_ARGUMENT);
    std::uint32_t back = 0;
    std::memcpy(&back, buf, sizeof(back));
    SND_CHECK_EQ(back, size);
    for (std::size_t i = 4; i < sizeof(buf); ++i) {
      if (buf[i] != 0xCDu) {
        SND_CHECK_MSG(false, "size %u: byte %u written on error", size, static_cast<unsigned>(i));
        break;
      }
    }
  }
  const snd_output_profile_state ref = r.State();
  for (const std::uint32_t size : {96u, 97u, 100u, 104u, 200u, 256u}) {
    std::memset(buf, 0xCD, sizeof(buf));
    std::memcpy(buf, &size, sizeof(size));
    SND_CHECK_EQ(snd_get_output_profile_state(r.sys, reinterpret_cast<snd_output_profile_state*>(buf)), SND_OK);
    std::uint32_t back = 0;
    std::memcpy(&back, buf, sizeof(back));
    SND_CHECK_EQ(back, size);  // struct_size stays as the caller set it
    SND_CHECK(std::memcmp(buf + 4, reinterpret_cast<const unsigned char*>(&ref) + 4, kStateSize - 4u) == 0);
    for (std::size_t i = kStateSize; i < sizeof(buf); ++i) {
      if (buf[i] != 0xCDu) {
        SND_CHECK_MSG(false, "size %u: byte %u beyond 96 written", size, static_cast<unsigned>(i));
        break;
      }
    }
  }
}

SND_TEST(IndepOutputProfile, BinauralInfoStructSizeRulesWithGuardBytes) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  unsigned char buf[128];
  for (const std::uint32_t size : {0u, 1u, 36u, 39u}) {
    std::memset(buf, 0xCD, sizeof(buf));
    std::memcpy(buf, &size, sizeof(size));
    SND_CHECK_EQ(snd_get_binaural_info(r.sys, reinterpret_cast<snd_binaural_info*>(buf)), SND_ERR_INVALID_ARGUMENT);
    for (std::size_t i = 4; i < sizeof(buf); ++i) {
      if (buf[i] != 0xCDu) {
        SND_CHECK_MSG(false, "size %u: byte %u written on error", size, static_cast<unsigned>(i));
        break;
      }
    }
  }
  const snd_binaural_info ref = r.Binaural();
  for (const std::uint32_t size : {40u, 41u, 44u, 48u, 128u}) {
    std::memset(buf, 0xCD, sizeof(buf));
    std::memcpy(buf, &size, sizeof(size));
    SND_CHECK_EQ(snd_get_binaural_info(r.sys, reinterpret_cast<snd_binaural_info*>(buf)), SND_OK);
    std::uint32_t back = 0;
    std::memcpy(&back, buf, sizeof(back));
    SND_CHECK_EQ(back, size);
    SND_CHECK(std::memcmp(buf + 4, reinterpret_cast<const unsigned char*>(&ref) + 4, kBinauralSize - 4u) == 0);
    for (std::size_t i = kBinauralSize; i < sizeof(buf); ++i) {
      if (buf[i] != 0xCDu) {
        SND_CHECK_MSG(false, "size %u: byte %u beyond 40 written", size, static_cast<unsigned>(i));
        break;
      }
    }
  }
}

// Setters: "Any registered thread" (THREAD_NOT_REGISTERED otherwise); getters: any thread.
SND_TEST(IndepOutputProfile, ThreadRules) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  snd_result mode = SND_OK;
  snd_result select = SND_OK;
  snd_result offset = SND_OK;
  snd_result state = SND_ERR_INVALID_ARGUMENT;
  snd_result bin = SND_ERR_INVALID_ARGUMENT;
  std::thread unregistered([&] {
    mode = snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF);
    select = snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0);
    offset = snd_set_output_latency_offset(r.sys, 0.5);
    snd_output_profile_state s{};
    s.struct_size = kStateSize;
    state = snd_get_output_profile_state(r.sys, &s);
    snd_binaural_info b{};
    b.struct_size = kBinauralSize;
    bin = snd_get_binaural_info(r.sys, &b);
  });
  unregistered.join();
  SND_CHECK_EQ(mode, SND_ERR_THREAD_NOT_REGISTERED);
  SND_CHECK_EQ(select, SND_ERR_THREAD_NOT_REGISTERED);
  SND_CHECK_EQ(offset, SND_ERR_THREAD_NOT_REGISTERED);
  SND_CHECK_EQ(state, SND_OK);
  SND_CHECK_EQ(bin, SND_OK);
  r.Tick(3);
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.0);
  // A registered non-owner thread: recorded, applied after the owner's next update.
  snd_result reg = SND_ERR_INVALID_ARGUMENT;
  std::thread registered([&] {
    reg = snd_register_thread(r.sys);
    select = snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0);
    offset = snd_set_output_latency_offset(r.sys, -0.25);
    snd_flush(r.sys);
    snd_unregister_thread(r.sys);
  });
  registered.join();
  SND_REQUIRE_EQ(reg, SND_OK);
  SND_CHECK_EQ(select, SND_OK);
  SND_CHECK_EQ(offset, SND_OK);
  r.Tick(2);
  s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.latency_offset_seconds, -0.25);
  std::thread registered2([&] {
    reg = snd_register_thread(r.sys);
    mode = snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF);
    snd_flush(r.sys);
    snd_unregister_thread(r.sys);
  });
  registered2.join();
  SND_CHECK_EQ(mode, SND_OK);
  r.Tick(2);
  SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// ================================================================================================
// State at create and the built-in table (F9, F10, F12, D-227)
// ================================================================================================

SND_TEST(IndepOutputProfile, StateAtCreateWithTheDefaultConfig) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.struct_size, kStateSize);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);  // 1.3 default
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(s.device_channels, 2u);
  SND_CHECK_EQ(s.render_channels, 2u);
  SND_CHECK_EQ(s.flags & ~SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.0);
  SND_CHECK_EQ(s.device_latency_seconds, QueryDevice(r.sys).output_latency_seconds);
  CheckBuiltin(s, kNeutral, "create");
  const snd_binaural_info b = r.Binaural();
  SND_CHECK_EQ(b.struct_size, kBinauralSize);
  SND_CHECK_EQ(b.capacity, 16u);  // default, below max_real + fade_reserve (40)
  SND_CHECK_EQ(b.render_channels, 2u);
  SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(b.requested, 0u);
  SND_CHECK_EQ(b.mode_weight, 0.0f);
  SND_CHECK_EQ(b.quality, SND_BINAURAL_QUALITY_PINNA);
  SND_CHECK_EQ(b.voices_binaural, 0u);
  SND_CHECK_EQ(b.voices_full, 0u);
}

// Right after create nothing has been switched, in AUTO and in OFF (withheld F-1 (a), now that the counting
// rule is fixed: types.h "selection changes since create", STATUS.md section 5). The api's first device input
// (the null device: kind unknown, 2 channels) restates the neutral profile at most: no count, no transition.
SND_TEST(IndepOutputProfile, NothingIsSwitchedRightAfterCreate) {
  for (const std::uint32_t mode : {SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_OFF}) {
    snd_config c = ProfileConfig();
    c.output_profile_mode = mode;
    ProfRig r(c);
    SND_REQUIRE_EQ(r.created, SND_OK);
    for (std::uint32_t t = 0; t < 8u; ++t) {
      const snd_output_profile_state s = r.State();
      SND_CHECK_MSG(s.mode == mode, "mode %u: state mode %u at tick %u", mode, s.mode, t);
      SND_CHECK_MSG(s.change_count == 0u, "mode %u: change_count %u at tick %u", mode, s.change_count, t);
      SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u, "mode %u: TRANSITIONING at tick %u",
                    mode, t);
      CheckBuiltin(s, kNeutral, "right after create");
      r.Tick();
    }
    // The device the null device reports reached the state (so the first input was applied, not just absent).
    SND_CHECK_EQ(r.State().device_channels, 2u);
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
}

SND_TEST(IndepOutputProfile, BinauralCapacityIsClampedAndQualityReported) {
  snd_config c = ProfileConfig();
  c.max_real_voices = 6;
  c.fade_reserve_voices = 2;
  c.max_binaural_voices = 65535;
  c.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  ProfRig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  const snd_binaural_info b = r.Binaural();
  SND_CHECK_EQ(b.capacity, 8u);  // max_real_voices + fade_reserve_voices
  SND_CHECK_EQ(b.quality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_VOICE);
}

// Every device kind (stereo mask) through AUTO, and HDMI with every layout.
SND_TEST(IndepOutputProfile, BuiltinProfileOfEveryKindAndHdmiLayout) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  struct Case {
    std::uint32_t kind, mask, transport;
  };
  std::vector<Case> cases;
  for (std::uint32_t k = 0; k <= SND_DEVICE_KIND_VIRTUAL; ++k) cases.push_back(Case{k, 0x3u, 0u});
  for (const std::uint32_t m : {0x0u, 0x4u, 0x3u, 0xBu, 0x33u, 0x603u, 0x3Fu, 0x607u, 0x637u, 0x63Fu, 0x7u, 0x103u,
                                0x1003u})
    cases.push_back(Case{SND_DEVICE_KIND_HDMI, m, SND_DEVICE_TRANSPORT_HDMI});
  // Kinds again in another order (a switch away from each built-in, not only from neutral).
  for (std::uint32_t k = SND_DEVICE_KIND_VIRTUAL + 1u; k-- > 0u;) cases.push_back(Case{k, 0x3u, 0u});
  cases.push_back(Case{SND_DEVICE_KIND_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_USB});
  cases.push_back(Case{SND_DEVICE_KIND_BUILTIN_SPEAKER, 0x3u, SND_DEVICE_TRANSPORT_BUILTIN});
  snd_output_profile_state prev = r.State();
  // Nothing was switched since create (no device known yet: neutral in AUTO).
  SND_CHECK_EQ(prev.change_count, 0u);
  SND_CHECK_EQ(prev.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  // The expected count, from the oracle only (never read back from the state).
  std::uint32_t count = 0u;
  Applied applied = AppliedOf(kNeutral);
  for (const Case& k : cases) {
    SND_REQUIRE_EQ(r.Report(k.kind, k.mask, k.transport), SND_OK);
    r.Tick();
    const snd_output_profile_state first = r.State();
    const std::uint32_t layout = LayoutOfMask(k.mask);
    const Expect e = BuiltinOf(k.kind, layout, 2u, 2u, 16u);
    char what[64];
    std::snprintf(what, sizeof(what), "kind %u mask 0x%x", k.kind, k.mask);
    // +1 and TRANSITIONING exactly when the applied profile differs (also between two kinds whose built-ins
    // are identical: +0 in both directions, e.g. SPEAKERS <-> LINE_OUT <-> SPDIF, HDMI surround <-> SPEAKERS).
    const bool switched = AppliedOf(e) != applied;
    count = CountAfter(count, applied, AppliedOf(e));
    applied = AppliedOf(e);
    SND_CHECK_MSG(first.change_count == count, "%s: change_count %u, expected %u (%s)", what, first.change_count,
                  count, switched ? "a switch" : "the same applied profile");
    SND_CHECK_MSG(((first.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u) == switched,
                  "%s: TRANSITIONING %s, expected %s", what,
                  (first.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u ? "set" : "clear",
                  switched ? "set" : "clear");
    if (switched) {
      SND_CHECK_MSG(first.transition_seconds == 0.25f, "%s: transition_seconds %g", what,
                    static_cast<double>(first.transition_seconds));
    }
    const std::uint32_t used = r.SettleProfile();
    SND_CHECK_MSG(used <= kTransitionTicks + 4u, "%s: transition took %u ticks", what, used);
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_MSG(s.device_kind == k.kind, "%s: device_kind %u", what, s.device_kind);
    SND_CHECK_MSG(s.device_transport == k.transport, "%s: device_transport %u", what, s.device_transport);
    SND_CHECK_MSG(s.device_layout == layout, "%s: device_layout %u (expected %u)", what, s.device_layout, layout);
    SND_CHECK_EQ(s.device_channels, 2u);
    SND_CHECK_EQ(s.render_channels, 2u);
    CheckBuiltin(s, e, what);
    SND_CHECK_MSG(s.change_count == count, "%s: change_count %u after settling, expected %u", what, s.change_count,
                  count);
    const snd_binaural_info b = r.Binaural();
    SND_CHECK_MSG(b.requested == (e.spatialEffective == SND_SPATIAL_MODE_BINAURAL ? 1u : 0u), "%s: requested %u",
                  what, b.requested);
    SND_CHECK_MSG(b.mode_weight == (b.requested != 0u ? 1.0f : 0.0f), "%s: mode_weight %g after the transition",
                  what, static_cast<double>(b.mode_weight));
    prev = s;
  }
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// F9: binaural needs a binaural path (capacity > 0, render not mono) and a device that is not mono.
SND_TEST(IndepOutputProfile, BinauralFallbackConditions) {
  struct Case {
    const char* what;
    std::uint32_t render, deviceChannels, capacity, kind, mask;
  };
  const Case cases[] = {
      {"headphones", 2u, 2u, 16u, SND_DEVICE_KIND_HEADPHONES, 0x3u},
      {"headset", 2u, 2u, 16u, SND_DEVICE_KIND_HEADSET, 0x3u},
      {"bt headphones", 2u, 2u, 16u, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u},
      {"headphones, mask unknown", 2u, 2u, 16u, SND_DEVICE_KIND_HEADPHONES, 0x0u},
      {"mono device stream", 2u, 1u, 16u, SND_DEVICE_KIND_HEADPHONES, 0x3u},
      {"mono layout on a stereo stream", 2u, 2u, 16u, SND_DEVICE_KIND_HEADPHONES, 0x4u},
      {"bt headphones mono layout", 2u, 2u, 16u, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x4u},
      {"capacity 0", 2u, 2u, 0u, SND_DEVICE_KIND_HEADPHONES, 0x3u},
      {"mono render", 1u, 2u, 16u, SND_DEVICE_KIND_HEADPHONES, 0x3u},
      {"capacity 1", 2u, 2u, 1u, SND_DEVICE_KIND_HEADSET, 0x3u},
  };
  for (const Case& k : cases) {
    snd_config c = ProfileConfig(k.render);
    c.max_binaural_voices = k.capacity;
    ProfRig r(c, DeviceOf(k.deviceChannels));
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.Report(k.kind, k.mask), SND_OK);
    r.Tick();
    r.SettleProfile();
    const snd_output_profile_state s = r.State();
    const Expect e = BuiltinOf(k.kind, LayoutOfMask(k.mask), k.deviceChannels, k.render, k.capacity);
    CheckBuiltin(s, e, k.what);
    SND_CHECK_EQ(s.device_channels, k.deviceChannels);
    SND_CHECK_EQ(s.render_channels, k.render);
    const snd_binaural_info b = r.Binaural();
    const bool pathNone = k.capacity == 0u || k.render == 1u;
    SND_CHECK_MSG(b.path == (pathNone ? SND_BINAURAL_PATH_NONE : SND_BINAURAL_PATH_VOICE), "%s: path %u", k.what,
                  b.path);
    SND_CHECK_EQ(b.capacity, k.capacity);
    SND_CHECK_MSG(b.requested == (e.spatialEffective == SND_SPATIAL_MODE_BINAURAL ? 1u : 0u), "%s: requested %u",
                  k.what, b.requested);
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
}

// F10 / D-232: surround is a flag; ACTIVE only for a surround layout with a 4 / 6 / 8-channel render.
SND_TEST(IndepOutputProfile, SurroundFlagForEveryLayoutAndRender) {
  const std::uint32_t masks[] = {0x3u, 0x0u, 0x4u, 0x33u, 0x603u, 0x3Fu, 0x37u, 0x607u, 0x637u, 0x63Fu, 0x7u};
  for (const std::uint32_t render : {2u, 4u, 6u, 8u, 1u}) {
    ProfRig r(ProfileConfig(render), DeviceOf(render));
    SND_REQUIRE_EQ(r.created, SND_OK);
    r.Tick(2);
    for (const std::uint32_t m : masks) {
      SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, m), SND_OK);
      r.Tick();
      r.SettleProfile();
      const snd_output_profile_state s = r.State();
      char what[64];
      std::snprintf(what, sizeof(what), "render %u mask 0x%x", render, m);
      CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_SPEAKERS, LayoutOfMask(m), render, render, 16u), what);
      SND_CHECK_EQ(s.render_channels, render);
    }
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
}

// The documented recipe (D-232, O14): default 2-channel render, the device turns out 5.1 while running ->
// FALLBACK, nothing beyond L / R, no crash; the way out is re-creating with output_channels = 6.
SND_TEST(IndepOutputProfile, SurroundRecipeStereoRenderThenRecreate) {
  {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 0.0f, -2.0f).value != 0u);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3u), SND_OK);
    r.Tick(10);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI), SND_OK);  // stereo -> 5.1
    r.Tick(80);
    const snd_output_device_info i = QueryDevice(r.sys);
    SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
    SND_CHECK_EQ(i.render_channels, 2u);
    const snd_output_profile_state s = r.State();
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK) != 0u);
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE) == 0u);
    CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 2u, 2u, 16u), "hdmi 5.1 on 2ch");
    SND_CHECK(MaxStep(r.device.Captured(), 2u, 0u, 0u, r.Frames()) > 0.0f);  // still playing
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
  {
    ProfRig r(ProfileConfig(6), DeviceOf(6));
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI), SND_OK);
    r.Tick();
    r.SettleProfile();
    const snd_output_profile_state s = r.State();
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE) != 0u);
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK) == 0u);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);  // HDMI 5.1 is not the TELEVISION stage
  }
}

// 4 / 6 / 8-channel render with headphones: the virtualiser path; per-voice counts are 0 (types.h).
SND_TEST(IndepOutputProfile, WideRenderWithHeadphonesUsesTheVirtualiser) {
  for (const std::uint32_t render : {4u, 6u, 8u}) {
    for (const std::uint32_t dev : {2u, render}) {
      ProfRig r(ProfileConfig(render), DeviceOf(dev));
      SND_REQUIRE_EQ(r.created, SND_OK);
      SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value != 0u);
      SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u), SND_OK);
      r.Tick();
      r.SettleProfile();
      r.Tick(4);
      const snd_output_profile_state s = r.State();
      CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, dev, render, 16u), "virt");
      const snd_binaural_info b = r.Binaural();
      SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_VIRTUALISER);
      SND_CHECK_EQ(b.render_channels, render);
      SND_CHECK_EQ(b.requested, 1u);
      SND_CHECK_EQ(b.mode_weight, 1.0f);
      SND_CHECK_EQ(b.voice_limit, 0u);
      SND_CHECK_EQ(b.voices_binaural, 0u);
      SND_CHECK_EQ(b.voices_full, 0u);
      SND_CHECK_EQ(r.refillTimeouts, 0u);
    }
  }
}

// ================================================================================================
// Modes and manual selection (D-228)
// ================================================================================================

SND_TEST(IndepOutputProfile, ModeOffIsNeutralAndAutoFollowsTheDeviceAgain) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
  r.Tick();
  r.SettleProfile();
  const std::uint32_t c0 = r.State().change_count;
  const Applied speaker = AppliedOf(BuiltinOf(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u));
  SND_CHECK_EQ(c0, CountAfter(0u, AppliedOf(kNeutral), speaker));  // neutral at create -> the speaker's built-in
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
  r.Tick();
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(s.change_count, CountAfter(c0, speaker, AppliedOf(kNeutral)));  // the stage goes: a switch
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
  const std::uint32_t cOff = s.change_count;
  r.SettleProfile();
  s = r.State();
  CheckBuiltin(s, kNeutral, "off");
  SND_CHECK_EQ(s.flags & ~SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  // A device change in OFF moves nothing but the device fields.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  r.Tick(3);
  s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  CheckBuiltin(s, kNeutral, "off + headphones");
  SND_CHECK_EQ(r.Binaural().requested, 0u);
  // In OFF a device report changes the device fields only: not counted, no transition (types.h, F-1 (b)).
  SND_CHECK_EQ(s.change_count, cOff);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  // Back to AUTO: the device's built-in again.
  const std::uint32_t c1 = s.change_count;
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Tick();
  s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  const Applied headphones = AppliedOf(BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u));
  SND_CHECK_EQ(s.change_count, CountAfter(c1, AppliedOf(kNeutral), headphones));
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
  const std::uint32_t c2 = s.change_count;
  r.SettleProfile();
  CheckBuiltin(r.State(), BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "auto again");
  // Setting the mode that is already active is accepted.
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  // MANUAL without a selection: accepted (the header only refuses > OFF); the profile stays valid.
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_MANUAL), SND_OK);
  r.Tick(3);
  SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK(StateWellFormed(r.State()));
  // The same mode again and a change of the mode alone (same applied profile): not counted, no transition.
  SND_CHECK_EQ(r.State().change_count, c2);
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepOutputProfile, ManualByKindIgnoresLaterDeviceChanges) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  // The device's layout is known before the manual choices (a layout change alone is a change of the device
  // the selection used, types.h).
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3u), SND_OK);
  r.Tick(2);
  // SPEAKERS has the neutral built-in: from the create state nothing applied changed.
  std::uint32_t count = CountAfter(0u, AppliedOf(kNeutral),
                                   AppliedOf(BuiltinOf(SND_DEVICE_KIND_SPEAKERS, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u)));
  SND_CHECK_EQ(r.State().change_count, count);
  Applied applied = AppliedOf(kNeutral);
  for (std::uint32_t kind = 1; kind <= SND_DEVICE_KIND_VIRTUAL; ++kind) {
    SND_REQUIRE_EQ(snd_select_output_profile(r.sys, kind, 0), SND_OK);
    r.Tick();
    const Applied next = AppliedOf(BuiltinOf(kind, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u));
    count = CountAfter(count, applied, next);
    const bool switched = next != applied;
    applied = next;
    const snd_output_profile_state first = r.State();
    r.SettleProfile();
    snd_output_profile_state s = r.State();
    char what[48];
    std::snprintf(what, sizeof(what), "manual kind %u", kind);
    SND_CHECK_MSG(first.change_count == count && s.change_count == count, "%s: change_count %u / %u, expected %u",
                  what, first.change_count, s.change_count, count);
    SND_CHECK_MSG(((first.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u) == switched,
                  "%s: TRANSITIONING 0x%x, switch %d", what, first.flags, switched ? 1 : 0);
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_MSG(s.device_kind == kind, "%s: device_kind %u", what, s.device_kind);
    SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
    // The device (2 channels, stereo) decides fallbacks and the HDMI stage.
    CheckBuiltin(s, BuiltinOf(kind, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), what);
  }
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0), SND_OK);
  r.Tick();
  r.SettleProfile();
  const std::uint32_t c = r.State().change_count;
  for (const std::uint32_t kind : {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI, SND_DEVICE_KIND_SPEAKERS}) {
    SND_REQUIRE_EQ(r.Report(kind), SND_OK);
    r.Tick(4);
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_EQ(s.change_count, c);
    SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  }
  // The device still decides the fallback: a mono device stream under a manual headphones choice.
  snd_device_event e{};
  e.kind = SND_DEVICE_EVENT_CHANGED;
  e.channels = 1;
  r.device.EmitEvent(e);
  // Wait (in steps) until the profile used the new stream: the format change goes through the driver first.
  r.TickUntil([&] { return r.State().device_channels == 1u; }, "manual headphones: device_channels 1");
  r.SettleProfile();
  CheckBuiltin(r.State(), BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 1u, 2u, 16u),
               "manual headphones on a mono stream");
  // Binaural falling back to pan on the mono stream changes the effective spatial mode: one switch.
  SND_CHECK_EQ(r.State().change_count,
               CountAfter(c, AppliedOf(BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u)),
                          AppliedOf(BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 1u, 2u, 16u))));
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepOutputProfile, ManualProfileIdNotLoadedFallsBackToTheAutomaticChoice) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
  r.Tick();
  r.SettleProfile();
  {
    // profile != 0, not loaded, kind UNKNOWN -> what automatic selection chooses for the device + MANUAL_NOT_FOUND
    // (sonus.h after A-1). With a kind as well: ManualKindWithAnIdNotLoadedUsesThatKind.
    SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0xDEADBEEFu), SND_OK);
    r.Tick();
    r.SettleProfile();
    snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
    CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "not found");
    // "the automatic choice" follows the device while the id stays missing.
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
    r.Tick();
    r.SettleProfile();
    s = r.State();
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
    r.Tick();
    r.SettleProfile();
  }
  // Back to AUTO clears the flag; a manual kind clears it too.
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Tick(2);
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, 0, 0x1u), SND_OK);
  r.Tick(2);
  SND_CHECK((r.State().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_HDMI, 0), SND_OK);
  r.Tick(2);
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_TELEVISION);  // manual HDMI, device layout stereo
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// select(UNKNOWN, 0) keeps what is active now (sonus.h, D-228), in every situation the header lists.
SND_TEST(IndepOutputProfile, KeepSelectionKeepsWhatIsActive) {
  struct Case {
    const char* what;
    std::uint32_t mode;          // before the keep: AUTO / OFF / MANUAL (by kind)
    std::uint32_t manualKind;    // for MANUAL
    std::uint32_t deviceKind;    // reported before the keep (0 = none)
    std::uint32_t laterKind;     // reported after the keep
    Expect expect;               // what stays
    std::uint32_t expectKind;    // state.device_kind after the keep
  };
  const Expect hp = BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u);
  const Expect spk = BuiltinOf(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u);
  const Expect tv = BuiltinOf(SND_DEVICE_KIND_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u);
  const Case cases[] = {
      {"auto headphones", SND_OUTPUT_PROFILE_AUTO, 0u, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER, hp,
       SND_DEVICE_KIND_HEADPHONES},
      {"auto speaker", SND_OUTPUT_PROFILE_AUTO, 0u, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HEADPHONES, spk,
       SND_DEVICE_KIND_BUILTIN_SPEAKER},
      {"auto hdmi", SND_OUTPUT_PROFILE_AUTO, 0u, SND_DEVICE_KIND_HDMI, SND_DEVICE_KIND_HEADPHONES, tv,
       SND_DEVICE_KIND_HDMI},
      {"auto, no kind known", SND_OUTPUT_PROFILE_AUTO, 0u, 0u, SND_DEVICE_KIND_HEADPHONES, kNeutral,
       SND_DEVICE_KIND_UNKNOWN},
      {"off with headphones", SND_OUTPUT_PROFILE_OFF, 0u, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER,
       kNeutral, ~0u},
      {"manual headphones on a speaker", SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HEADPHONES,
       SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI, hp, SND_DEVICE_KIND_HEADPHONES},
  };
  for (const Case& k : cases) {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    if (k.deviceKind != 0u) SND_REQUIRE_EQ(r.Report(k.deviceKind), SND_OK);
    if (k.mode == SND_OUTPUT_PROFILE_OFF) SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, k.mode), SND_OK);
    if (k.mode == SND_OUTPUT_PROFILE_MANUAL) SND_REQUIRE_EQ(snd_select_output_profile(r.sys, k.manualKind, 0), SND_OK);
    r.Tick();
    r.SettleProfile();
    const snd_output_profile_state before = r.State();
    // From the neutral create state to what the setup applied (k.expect; kNeutral for OFF).
    const std::uint32_t count = CountAfter(0u, AppliedOf(kNeutral), AppliedOf(k.expect));
    SND_CHECK_MSG(before.change_count == count, "%s: change_count %u before the keep, expected %u", k.what,
                  before.change_count, count);
    SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0), SND_OK);
    r.Tick();
    snd_output_profile_state s = r.State();
    // The keep applies nothing new: not counted, no transition (whatever it restates).
    SND_CHECK_MSG(AppliedOf(s) == AppliedOf(before), "%s: the keep changed what is applied", k.what);
    SND_CHECK_MSG(s.change_count == count, "%s: change_count %u after the keep, expected %u", k.what, s.change_count,
                  count);
    SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u, "%s: TRANSITIONING after the keep", k.what);
    SND_CHECK_MSG(s.mode == SND_OUTPUT_PROFILE_MANUAL, "%s: mode %u", k.what, s.mode);
    SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) == 0u, "%s: MANUAL_NOT_FOUND", k.what);
    CheckBuiltin(s, k.expect, k.what);
    if (k.mode != SND_OUTPUT_PROFILE_OFF) {
      SND_CHECK_MSG(s.spatial_effective == before.spatial_effective && s.stage == before.stage &&
                        s.stage_amount == before.stage_amount,
                    "%s: the kept profile differs from the active one", k.what);
    }
    if (k.expectKind != ~0u) SND_CHECK_MSG(s.device_kind == k.expectKind, "%s: device_kind %u", k.what, s.device_kind);
    // A later device change does not move it.
    SND_REQUIRE_EQ(r.Report(k.laterKind), SND_OK);
    r.Tick(4);
    s = r.State();
    SND_CHECK_MSG(s.mode == SND_OUTPUT_PROFILE_MANUAL, "%s: mode after the device change %u", k.what, s.mode);
    CheckBuiltin(s, k.expect, k.what);
    SND_CHECK_MSG(s.change_count == count, "%s: change_count %u after the later device, expected %u", k.what,
                  s.change_count, count);
    SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u, "%s: TRANSITIONING after the later device",
                  k.what);
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
}

// "the call must not change one output sample at the moment it is applied": the same scene with and without
// the keep call, compared sample for sample (deterministic stepping).
SND_TEST(IndepOutputProfile, KeepSelectionChangesNoOutputSample) {
  struct Case {
    const char* what;
    std::uint32_t deviceKind;
    bool off;
  };
  const Case cases[] = {{"headphones", SND_DEVICE_KIND_HEADPHONES, false},
                        {"builtin speaker", SND_DEVICE_KIND_BUILTIN_SPEAKER, false},
                        {"hdmi", SND_DEVICE_KIND_HDMI, false},
                        {"unknown", SND_DEVICE_KIND_UNKNOWN, false},
                        {"off with headphones", SND_DEVICE_KIND_HEADPHONES, true}};
  constexpr std::uint32_t kKeepAt = 80u;
  constexpr std::uint32_t kTicks = 160u;
  for (const Case& k : cases) {
    WithoutDemotion(k.what, [&] {
      auto setup = [&](ProfRig& r, std::uint32_t t) {
        if (t == 0u) {
          if (k.deviceKind != 0u) SND_CHECK_EQ(r.Report(k.deviceKind), SND_OK);
          if (k.off) SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
        }
      };
      const SceneResult a = RunScene(ProfileConfig(), 2u, kTicks, setup);
      const SceneResult a2 = RunScene(ProfileConfig(), 2u, kTicks, setup);
      const SceneResult b = RunScene(ProfileConfig(), 2u, kTicks, [&](ProfRig& r, std::uint32_t t) {
        setup(r, t);
        if (t == kKeepAt) SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0), SND_OK);
      });
      SND_REQUIRE(a.ok && a2.ok && b.ok);
      SND_CHECK_EQ(a.timeouts + a2.timeouts + b.timeouts, 0u);
      // The scene is deterministic (two runs without the call agree) ...
      const long long d0 = FirstDifference(a.capture, a2.capture);
      SND_CHECK_MSG(d0 < 0, "%s: two identical runs differ at sample %lld (frame %lld)", k.what, d0, d0 / 2);
      // ... and the keep call changes nothing that is heard.
      const long long d1 = FirstDifference(a.capture, b.capture);
      SND_CHECK_MSG(d1 < 0, "%s: keep at tick %u changed sample %lld (frame %lld, keep applied near frame %u)", k.what,
                    kKeepAt, d1, d1 / 2, (kKeepAt + 1u) * kBlock);
      SND_CHECK_EQ(b.states.back().mode, SND_OUTPUT_PROFILE_MANUAL);
    });
  }
}

// The comparison method itself (WithoutDemotion): a LOW_LATENCY callback that is deliberately late once (it
// spins 12 ms, more than the 5.33 ms deadline of a 256-frame block, at clock 40 blocks in, in the first attempt
// only) is demoted; that attempt's twin-run comparison differs and is discarded, the next attempt is clean and
// the comparison holds. Without the method the late callback would fail the comparison.
namespace {
struct LateOnce {
  std::atomic<std::uint32_t> armed{0};
  std::uint64_t at = 0;
};
void SND_CALL LateOnceSmoothSynth(void* user, float* const* out, std::uint32_t channels, std::uint32_t frames,
                                  const snd_render_context* ctx) {
  auto* late = static_cast<LateOnce*>(user);
  if (ctx->clock_sample >= late->at && late->armed.exchange(0u) != 0u) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(12);
    while (std::chrono::steady_clock::now() < until) {
    }
  }
  SmoothSynth(nullptr, out, channels, frames, ctx);
}
}  // namespace

SND_TEST(IndepOutputProfile, LateCallbackAttemptIsDiscardedByTheComparison) {
  LateOnce late;
  late.at = 40u * kBlock;
  std::uint32_t attempt = 0;
  std::uint64_t firstAttemptDemotions = 0;
  long long firstAttemptDifference = -1;
  const DemotionRun run = WithoutDemotion("late once", [&] {
    ++attempt;
    late.armed.store(attempt == 1u ? 1u : 0u);
    const SceneResult a = RunScene(ProfileConfig(), 2u, 120u, nullptr, &LateOnceSmoothSynth, &late);
    const std::uint64_t demotedA = gDemotions.load();
    const SceneResult b = RunScene(ProfileConfig(), 2u, 120u, nullptr, &LateOnceSmoothSynth, &late);
    SND_REQUIRE(a.ok && b.ok);
    const long long d = FirstDifference(a.capture, b.capture);
    if (attempt == 1u) {
      firstAttemptDemotions = demotedA;
      firstAttemptDifference = d;
    }
    SND_CHECK_MSG(d < 0, "twin runs differ at sample %lld", d);
  });
  SND_CHECK_MSG(firstAttemptDemotions >= 1u, "the late callback was not demoted (%llu)",
                static_cast<unsigned long long>(firstAttemptDemotions));
  SND_CHECK_MSG(firstAttemptDifference >= 0, "the late callback did not change the first attempt's samples");
  SND_CHECK(run.attempts >= 2u);  // the first attempt is always discarded (a later one may be too, under load)
  SND_CHECK(run.discardedFailures >= 1u);
  SND_CHECK(run.clean);
}

namespace {
void SND_CALL ScaledSmoothSynth(void* user, float* const* out, std::uint32_t channels, std::uint32_t frames,
                                const snd_render_context* ctx) {
  const float g = *static_cast<const float*>(user);
  for (std::uint32_t c = 0; c < channels; ++c) {
    for (std::uint32_t f = 0; f < frames; ++f) {
      const std::uint64_t n = ctx->clock_sample + f;
      // The smooth signal plus a 1.2 kHz square (40-frame period): low and mid content.
      const float sq = (n / 20u) % 2u == 0u ? 0.1f : -0.1f;
      out[c][f] = g * (Smooth(n) + sq);
    }
  }
}
// Sum of squares per channel of a 2D voice at `gain` over ticks [100, 200) with the device `kind` (mask 0x3).
void StageEnergy(std::uint32_t kind, float gain, double* e0, double* e1) {
  float g = gain;  // before the rig: the callback may be called until snd_destroy returns
  ProfRig r;
  *e0 = *e1 = -1.0;
  if (r.created != SND_OK) return;
  SND_CHECK(Play2D(r, &ScaledSmoothSynth, &g).value != 0u);
  SND_CHECK_EQ(r.Report(kind, 0x3u), SND_OK);
  r.Tick(100);
  const std::size_t from = r.Frames();
  r.Tick(100);
  const std::vector<float>& cap = r.device.Captured();
  double a = 0.0, b = 0.0;
  for (std::size_t f = from; f < r.Frames(); ++f) {
    a += static_cast<double>(cap[f * 2u]) * static_cast<double>(cap[f * 2u]);
    b += static_cast<double>(cap[f * 2u + 1u]) * static_cast<double>(cap[f * 2u + 1u]);
  }
  SND_CHECK_EQ(r.State().stage, BuiltinOf(kind, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u).stage);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
  *e0 = a;
  *e1 = b;
}
}  // namespace

// The output stage presets never raise the level (0 dB makeup): with the COMPACT_SPEAKER and TELEVISION stages
// the energy of a loud and of a quiet signal is at most the neutral profile's.
SND_TEST(IndepOutputProfile, OutputStagesNeverRaiseTheLevel) {
  for (const float gain : {1.0f, 0.1f, 0.003f}) {
    WithoutDemotion("OutputStagesNeverRaiseTheLevel", [&] {
      double n0 = 0.0, n1 = 0.0;
      StageEnergy(SND_DEVICE_KIND_SPEAKERS, gain, &n0, &n1);
      SND_REQUIRE(n0 > 0.0 && n1 > 0.0);
      for (const std::uint32_t kind : {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI}) {
        double s0 = 0.0, s1 = 0.0;
        StageEnergy(kind, gain, &s0, &s1);
        if (std::getenv("SND_INDEP_VERBOSE") != nullptr) {
          std::printf("stage of kind %u, gain %g: energy %.3f dB of neutral\n", kind, static_cast<double>(gain),
                      10.0 * std::log10((s0 + s1) / (n0 + n1)));
        }
        SND_CHECK_MSG(s0 <= n0 * 1.0001 && s1 <= n1 * 1.0001, "kind %u gain %g: energy %g / %g above neutral %g / %g",
                      kind, static_cast<double>(gain), s0, s1, n0, n1);
        SND_CHECK(s0 > 0.0 && s1 > 0.0);
      }
    });
  }
}

// ================================================================================================
// Latency (sonus.h: offset recorded with the full double; types.h: timing formula; D-238)
// ================================================================================================

SND_TEST(IndepOutputProfile, LatencyOffsetFollowsProfilesAndTheDeviceLatency) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  snd_stats st0{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &st0), SND_OK);
  SND_REQUIRE_EQ(snd_set_output_latency_offset(r.sys, 0.1), SND_OK);
  r.Tick();
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.latency_offset_seconds, 0.1);
  SND_CHECK_EQ(s.device_latency_seconds, QueryDevice(r.sys).output_latency_seconds);
  CheckBuiltin(s, kNeutral, "offset 0.1");
  snd_stats st1{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &st1), SND_OK);
  SND_CHECK_EQ(st1.output_latency_s, st0.output_latency_s);  // the offset goes to the timing only
  // The offset survives profile switches and mode changes.
  for (const std::uint32_t kind : {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI}) {
    SND_REQUIRE_EQ(r.Report(kind), SND_OK);
    r.Tick();
    r.SettleProfile();
    s = r.State();
    SND_CHECK_EQ(s.latency_offset_seconds, 0.1);
    CheckBuiltin(s, BuiltinOf(kind, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "offset across switches");
  }
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0), SND_OK);
  r.Tick(2);
  SND_CHECK_EQ(r.State().latency_offset_seconds, 0.1);
  // A device latency change (mock + CHANGED) shows in device_latency_seconds and the timing.
  r.device.SetLatencySeconds(0.0625);
  snd_device_event e{};
  e.kind = SND_DEVICE_EVENT_CHANGED;
  r.device.EmitEvent(e);
  r.Tick(2);
  s = r.State();
  SND_CHECK_EQ(s.device_latency_seconds, QueryDevice(r.sys).output_latency_seconds);
  SND_CHECK(s.device_latency_seconds >= 0.0625);
  CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "device latency");
  // A host-reported latency.
  const snd_output_device_report rep = MakeReport(SND_DEVICE_KIND_HEADPHONES, 0x3u, 0u, 0.2);
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  r.Tick(2);
  s = r.State();
  SND_CHECK_EQ(s.device_latency_seconds, QueryDevice(r.sys).output_latency_seconds);
  SND_CHECK(StateWellFormed(s));
  SND_REQUIRE_EQ(snd_set_output_latency_offset(r.sys, -1.0), SND_OK);
  r.Tick();
  s = r.State();
  SND_CHECK_EQ(s.latency_offset_seconds, -1.0);
  SND_CHECK(StateWellFormed(s));
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

namespace {
struct BeatLog {
  std::vector<std::uint64_t> clock;
  std::vector<double> delay;
};
void SND_CALL OnBeatLog(void* u, snd_transport_handle, const snd_musical_time*, const snd_timing* tm) {
  auto* b = static_cast<BeatLog*>(u);
  b->clock.push_back(tm->clock_sample);
  b->delay.push_back(tm->audible_delay_seconds);
}
BeatLog RunBeats(double offset) {
  BeatLog log;
  ProfRig r;
  if (r.created != SND_OK) return log;
  snd_callbacks cb{};
  cb.user = &log;
  cb.on_beat = &OnBeatLog;
  snd_set_callbacks(r.sys, &cb);
  if (offset != 0.0) SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, offset), SND_OK);
  snd_transport_desc td{};
  td.bpm = 600.0f;
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  SND_CHECK(snd_create_transport(r.sys, &td).value != 0u);
  r.Tick(400);
  return log;
}
}  // namespace

// The player offset moves the audible delay of timing callbacks by exactly the offset (two deterministic runs).
SND_TEST(IndepOutputProfile, LatencyOffsetMovesTheTimingCallbacks) {
  const BeatLog a = RunBeats(0.0);
  const BeatLog b = RunBeats(0.1);
  SND_REQUIRE(a.clock.size() >= 10u);
  SND_REQUIRE_EQ(a.clock.size(), b.clock.size());
  for (std::size_t i = 0; i < a.clock.size(); ++i) {
    SND_CHECK_EQ(a.clock[i], b.clock[i]);
    SND_CHECK_NEAR(b.delay[i] - a.delay[i], 0.1, 1e-9);
  }
}

// ================================================================================================
// End to end: device change -> notification -> profile switch
// ================================================================================================

namespace {
struct DeviceCalls {
  std::vector<snd_output_device_info> calls;
  snd_system* sys = nullptr;
  std::function<void(DeviceCalls&, const snd_output_device_info&)> inside;
  std::vector<snd_output_profile_state> stateInside;
};
void SND_CALL OnDeviceCall(void* u, const snd_output_device_info* info) {
  auto* d = static_cast<DeviceCalls*>(u);
  d->calls.push_back(*info);
  d->stateInside.push_back(QueryState(d->sys));
  if (d->inside) d->inside(*d, *info);
}
// First frame >= from where |channel| > eps.
std::size_t Onset(const std::vector<float>& cap, std::uint32_t ch, std::size_t from, float eps) {
  for (std::size_t f = from; f < cap.size() / 2u; ++f) {
    if (std::fabs(cap[f * 2u + ch]) > eps) return f;
  }
  return ~static_cast<std::size_t>(0);
}
}  // namespace

SND_TEST(IndepOutputProfile, DeviceChangeNotifiesAndSwitchesTheProfile) {
  WithoutDemotion("DeviceChangeNotifiesAndSwitchesTheProfile", [&] {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    DeviceCalls calls;
    calls.sys = r.sys;
    SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDeviceCall, &calls), SND_OK);
    SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value != 0u);
    r.Tick(20);
    const std::size_t staticFrom = r.Frames();
    r.Tick(40);
    const std::size_t staticTo = r.Frames();
    SND_CHECK_EQ(calls.calls.size(), 0u);
    const std::uint32_t c0 = r.State().change_count;
    SND_CHECK_EQ(c0, 0u);  // no device known yet: nothing switched since create
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
    r.Tick();
    SND_REQUIRE_EQ(calls.calls.size(), 1u);
    SND_CHECK_EQ(calls.calls[0].kind, SND_DEVICE_KIND_HEADPHONES);
    snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(s.change_count, c0 + 1u);
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
    // mode_weight rises monotonically to 1; TRANSITIONING clears within the transition time.
    float w = r.Binaural().mode_weight;
    SND_CHECK(w > 0.0f && w < 1.0f);
    std::uint32_t ticks = 0;
    while ((r.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u && ticks < kSettleTicks) {
      r.Tick();
      ++ticks;
      const float w2 = r.Binaural().mode_weight;
      SND_CHECK(w2 >= w);
      w = w2;
    }
    SND_CHECK(ticks >= kTransitionTicks - 3u && ticks <= kTransitionTicks + 3u);
    SND_CHECK_EQ(r.Binaural().mode_weight, 1.0f);
    SND_CHECK_EQ(r.Binaural().requested, 1u);
    SND_CHECK(r.Binaural().voices_full >= 1u);
    SND_CHECK_EQ(r.State().change_count, c0 + 1u);
    r.Tick(2);
    const std::size_t binFrom = r.Frames();
    r.Tick(40);
    const std::size_t binTo = r.Frames();
    // To the built-in speaker: stage COMPACT_SPEAKER, pan; weight falls to 0.
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
    r.Tick();
    SND_CHECK_EQ(calls.calls.size(), 2u);
    s = r.State();
    SND_CHECK_EQ(s.change_count, c0 + 2u);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    r.SettleProfile();
    SND_CHECK_EQ(r.Binaural().mode_weight, 0.0f);
    SND_CHECK_EQ(r.Binaural().requested, 0u);
    r.Tick(2);
    const std::size_t spkFrom = r.Frames();
    r.Tick(40);
    const std::size_t spkTo = r.Frames();
    // No click: during each switch the sample step stays within the larger of the two steady scenes' own steps
    // (+25 %): a cross-fade never steps beyond its ends, a hard switch of a 0.25 signal would.
    const std::vector<float>& cap = r.device.Captured();
    const float panStep = MaxStep2(cap, staticFrom, staticTo);
    const float binStep = MaxStep2(cap, binFrom, binTo);
    const float spkStep = MaxStep2(cap, spkFrom, spkTo);
    const float sw1 = MaxStep2(cap, staticTo, binFrom);
    const float sw2 = MaxStep2(cap, binTo, spkFrom);
    if (std::getenv("SND_INDEP_VERBOSE") != nullptr) {
      std::printf("steady steps: pan %g binaural %g speaker %g; switch pan->binaural %g, binaural->speaker %g\n",
                  static_cast<double>(panStep), static_cast<double>(binStep), static_cast<double>(spkStep),
                  static_cast<double>(sw1), static_cast<double>(sw2));
    }
    SND_CHECK(panStep > 0.0f && binStep > 0.0f && spkStep > 0.0f);
    SND_CHECK_MSG(sw1 <= 1.25f * std::max(panStep, binStep), "step %g in the switch to binaural (steady %g / %g)",
                  static_cast<double>(sw1), static_cast<double>(panStep), static_cast<double>(binStep));
    SND_CHECK_MSG(sw2 <= 1.25f * std::max(binStep, spkStep), "step %g in the switch to the speaker (steady %g / %g)",
                  static_cast<double>(sw2), static_cast<double>(binStep), static_cast<double>(spkStep));
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  });
}

// Binaural audibly in effect: a step onset on a source to one side reaches the far ear later than the near ear
// (interaural delay); with pan both ears start in the same frame.
SND_TEST(IndepOutputProfile, HeadphonesProfileDelaysTheFarEar) {
  for (const std::uint32_t kind : {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_KIND_HEADPHONES}) {
    WithoutDemotion("HeadphonesProfileDelaysTheFarEar", [&] {
      ProfRig r;
      SND_REQUIRE_EQ(r.created, SND_OK);
      SND_REQUIRE_EQ(r.Report(kind), SND_OK);
      r.Tick();
      r.SettleProfile();
      r.stepAt = r.RenderClock() + 20u * kBlock + 77u;  // inside a block
      SND_REQUIRE(Play3D(r, &StepSynth, &r.stepAt, 2.0f, 0.5f).value != 0u);
      r.Tick(60);
      const std::vector<float>& cap = r.device.Captured();
      const std::size_t on0 = Onset(cap, 0, 0, 1e-7f);
      const std::size_t on1 = Onset(cap, 1, 0, 1e-7f);
      SND_REQUIRE(on0 != ~static_cast<std::size_t>(0) && on1 != ~static_cast<std::size_t>(0));
      const std::size_t nearOn = std::min(on0, on1);
      const std::size_t farOn = std::max(on0, on1);
      // The near ear starts with the step (the binaural kernel's interpolator may add one or two frames).
      SND_CHECK(nearOn >= static_cast<std::size_t>(r.stepAt) && nearOn <= static_cast<std::size_t>(r.stepAt) + 2u);
      if (kind == SND_DEVICE_KIND_HEADPHONES) {
        SND_CHECK_MSG(farOn >= nearOn + 8u, "far ear %zu, near ear %zu", farOn, nearOn);
      } else {
        SND_CHECK_EQ(farOn, nearOn);
      }
      SND_CHECK_EQ(r.refillTimeouts, 0u);
    });
  }
}

// The hook does not depend on snd_callbacks or a device callback.
SND_TEST(IndepOutputProfile, ProfileSwitchesWithNoCallbacksInstalled) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  r.Tick();
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
}

// The game changes the mode / selects a profile inside the device callback: recorded after the automatic
// input of that update, so the game's choice wins.
SND_TEST(IndepOutputProfile, ModeAndSelectionFromInsideTheDeviceCallback) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  DeviceCalls calls;
  calls.sys = r.sys;
  std::vector<snd_result> results;
  calls.inside = [&](DeviceCalls& d, const snd_output_device_info& info) {
    if (info.kind == SND_DEVICE_KIND_BUILTIN_SPEAKER) {
      results.push_back(snd_select_output_profile(d.sys, SND_DEVICE_KIND_HEADPHONES, 0));
    } else if (info.kind == SND_DEVICE_KIND_HDMI) {
      results.push_back(snd_set_output_profile_mode(d.sys, SND_OUTPUT_PROFILE_OFF));
    } else if (info.kind == SND_DEVICE_KIND_SPEAKERS) {
      results.push_back(snd_set_output_profile_mode(d.sys, SND_OUTPUT_PROFILE_AUTO));
      results.push_back(snd_set_output_latency_offset(d.sys, 0.03125));
    }
  };
  SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDeviceCall, &calls), SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
  r.Tick();
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  // The automatic input of that update was not lost: AUTO now follows the speaker.
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Tick();
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI), SND_OK);
  r.Tick();
  s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  r.SettleProfile();
  CheckBuiltin(r.State(), kNeutral, "off from the callback");
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3Fu), SND_OK);
  r.Tick();
  s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.03125);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK) != 0u);
  SND_CHECK_EQ(results.size(), 4u);
  for (const snd_result x : results) SND_CHECK_EQ(x, SND_OK);
  SND_CHECK_EQ(calls.calls.size(), 3u);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// Rapid flapping: 20 reports per update for 200 updates. Final state = last report; at most one callback per
// update; no allocation after create; no click; the next single report still applies at once.
SND_TEST(IndepOutputProfile, RapidDeviceFlapping) {
  WithoutDemotion("RapidDeviceFlapping", [&] {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    DeviceCalls calls;
    calls.sys = r.sys;
    SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDeviceCall, &calls), SND_OK);
    SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value != 0u);
    const std::uint32_t kinds[] = {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI,
                                   SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES};
    // The steady step of every profile the flapping can land on (each settled, 30 ticks).
    r.Tick(10);
    float steadyStep = 0.0f;
    for (const std::uint32_t kind : kinds) {
      for (const std::uint32_t mask : {0x3u, 0x3Fu}) {
        SND_REQUIRE_EQ(r.Report(kind, mask), SND_OK);
        r.Tick();
        r.SettleProfile();
        r.Tick(2);
        const std::size_t from = r.Frames();
        r.Tick(30);
        steadyStep = std::max(steadyStep, MaxStep2(r.device.Captured(), from, r.Frames()));
      }
    }
    SND_CHECK_EQ(snd_set_device_callback(r.sys, &OnDeviceCall, &calls), SND_OK);  // re-install: start counting
    calls.calls.clear();
    calls.stateInside.clear();
    const std::size_t staticTo = r.Frames();
    const std::uint64_t allocs = r.alloc.calls.load();
    std::uint32_t last = 0;
    std::uint32_t lastMask = 0;
    std::uint32_t seed = 12345u;
    for (std::uint32_t u = 0; u < 200u; ++u) {
      const std::size_t before = calls.calls.size();
      for (std::uint32_t i = 0; i < 20u; ++i) {
        seed = seed * 1664525u + 1013904223u;
        last = kinds[(seed >> 16) % 5u];
        lastMask = ((seed >> 8) & 1u) != 0u ? 0x3u : 0x3Fu;
        SND_REQUIRE_EQ(r.Report(last, lastMask), SND_OK);
      }
      r.Tick();
      SND_CHECK(calls.calls.size() <= before + 1u);
      if (calls.calls.size() == before + 1u) {
        SND_CHECK_EQ(calls.calls.back().kind, last);
        SND_CHECK_EQ(calls.calls.back().speaker_mask, lastMask);
      }
      SND_CHECK(StateWellFormed(r.State()));
    }
    SND_CHECK_EQ(r.State().device_kind, last);
    r.SettleProfile();
    CheckBuiltin(r.State(), BuiltinOf(last, LayoutOfMask(lastMask), 2u, 2u, 16u), "after flapping");
    SND_CHECK_EQ(r.alloc.calls.load(), allocs);
    const snd_binaural_info b = r.Binaural();
    SND_CHECK(b.voices_binaural <= b.capacity + std::max(1u, b.capacity / 2u));
    const std::uint32_t next = last == SND_DEVICE_KIND_HEADPHONES ? SND_DEVICE_KIND_BUILTIN_SPEAKER
                                                                   : SND_DEVICE_KIND_HEADPHONES;
    SND_REQUIRE_EQ(r.Report(next), SND_OK);
    r.Tick();
    SND_CHECK_EQ(r.State().device_kind, next);
    r.SettleProfile();
    const float flapStep = MaxStep2(r.device.Captured(), staticTo, r.Frames());
    if (std::getenv("SND_INDEP_VERBOSE") != nullptr) {
      std::printf("flapping: steady max step %g, while flapping %g\n", static_cast<double>(steadyStep),
                  static_cast<double>(flapStep));
    }
    SND_CHECK(steadyStep > 0.0f);
    SND_CHECK_MSG(flapStep <= 1.25f * steadyStep, "step %g while flapping, steady %g", static_cast<double>(flapStep),
                  static_cast<double>(steadyStep));
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  });
}

// Suspend / resume while a transition runs; LOST during a transition does not move the profile.
SND_TEST(IndepOutputProfile, SuspendResumeAndLostDuringATransition) {
  {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value != 0u);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
    r.Tick(3);
    SND_CHECK((r.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
    SND_REQUIRE_EQ(snd_suspend(r.sys), SND_OK);
    r.Tick(10);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);  // a change while suspended
    r.Tick(10);
    SND_REQUIRE_EQ(snd_resume(r.sys), SND_OK);
    r.Tick();
    r.SettleProfile();
    snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
    CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "resumed");
    // neutral -> headphones -> built-in speaker: two switches.
    const Applied hp = AppliedOf(BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u));
    const Applied spk = AppliedOf(BuiltinOf(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u));
    SND_CHECK_EQ(s.change_count, CountAfter(CountAfter(0u, AppliedOf(kNeutral), hp), hp, spk));
    SND_CHECK_EQ(r.Binaural().mode_weight, 0.0f);
    r.Tick(10);
    SND_CHECK(MaxStep(r.device.Captured(), 2u, 0u, r.Frames() - 1000u, r.Frames()) > 0.0f);  // playing again
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
  {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
    r.Tick(3);
    const std::uint32_t c = r.State().change_count;
    SND_CHECK_EQ(c, CountAfter(0u, AppliedOf(kNeutral),
                               AppliedOf(BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u))));
    SND_CHECK((r.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
    snd_device_event e{};
    e.kind = SND_DEVICE_EVENT_LOST;
    r.device.EmitEvent(e);
    r.Tick();
    SND_CHECK((QueryDevice(r.sys).flags & SND_DEVICE_INFO_LOST) != 0u);
    r.SettleProfile();
    snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(s.change_count, c);
    CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "lost");
    SND_CHECK_EQ(r.Binaural().mode_weight, 1.0f);
    e.kind = SND_DEVICE_EVENT_CHANGED;
    r.device.EmitEvent(e);
    r.Tick(3);
    SND_CHECK_EQ(QueryDevice(r.sys).flags & SND_DEVICE_INFO_LOST, 0u);
    SND_CHECK_EQ(r.State().change_count, c);
    SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
}

// A full command arena when the device input is recorded: retried at a later update, not lost.
SND_TEST(IndepOutputProfile, DeviceInputSurvivesAFullCommandArena) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Tick(2);
  std::uint32_t n = 0;
  while (snd_set_output_latency_offset(r.sys, 0.001 * static_cast<double>(n % 100u)) == SND_OK && n < 1000000u) ++n;
  SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, 0.0), SND_ERR_COMMAND_BUFFER_FULL);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  r.Tick(6);
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK(n > 10u);
}

namespace {
// Fills the owner's command arena (and its reserve) with player-offset commands until the recorder refuses one:
// a game that uses every byte of the arena. Returns the last offset that was accepted (bounded, named failure).
double FillArena(snd_system* sys, std::uint32_t salt, bool* full) {
  double last = -2.0;
  *full = false;
  for (std::uint32_t n = 0; n < 1000000u; ++n) {
    const double x = 0.0001 * static_cast<double>((n + salt) % 1000u);
    const snd_result res = snd_set_output_latency_offset(sys, x);
    if (res == SND_ERR_COMMAND_BUFFER_FULL) {
      *full = true;
      return last;
    }
    if (res != SND_OK) break;
    last = x;
  }
  SND_CHECK_MSG(*full, "the arena never reported COMMAND_BUFFER_FULL");
  return last;
}
}  // namespace

// The callback-order sentence and its exception (sonus.h, snd_set_device_callback): when the owner's command
// arena is full, the automatic profile input of an update "is recorded again at the end of the same
// snd_update(), after fn, and applies one update later". A game that fills the arena completely before EVERY
// update therefore still gets the new device's profile: the report made before update k is in the device info
// and the callback of update k, its input is recorded at the end of update k (core's publish has just emptied
// the arena) and published by update k + 1, so the block rendered after update k + 1 applies it. Each later
// device change follows the same way: the state never stays on an old device.
SND_TEST(IndepOutputProfile, GameFillingTheArenaEveryUpdateStillGetsTheNewDevice) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  DeviceCalls calls;
  calls.sys = r.sys;
  SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDeviceCall, &calls), SND_OK);
  r.Tick(2);
  const std::uint32_t kinds[] = {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI,
                                 SND_DEVICE_KIND_HEADPHONES};
  std::uint32_t salt = 0;
  // One frame of the game: fill the arena, then update and render one period.
  const auto frame = [&](bool* full) {
    const double last = FillArena(r.sys, salt++, full);
    r.Tick();
    return last;
  };
  for (const std::uint32_t kind : kinds) {
    bool full = false;
    frame(&full);  // the arena is full before the report as well
    SND_REQUIRE(full);
    const std::size_t before = calls.calls.size();
    (void)FillArena(r.sys, salt++, &full);
    SND_REQUIRE(full);
    SND_REQUIRE_EQ(r.Report(kind), SND_OK);
    r.Tick();  // update k: the arena is full when the input is first recorded
    // The device info and the callback of update k already show the new device.
    SND_CHECK_MSG(QueryDevice(r.sys).kind == kind, "kind %u: device info %u after update k", kind,
                  QueryDevice(r.sys).kind);
    SND_CHECK_MSG(calls.calls.size() == before + 1u && calls.calls.back().kind == kind,
                  "kind %u: callbacks %zu (from %zu)", kind, calls.calls.size(), before);
    const double last = frame(&full);  // update k + 1, with the arena full again before it
    SND_REQUIRE(full);
    const snd_output_profile_state s = r.State();
    SND_CHECK_MSG(s.device_kind == kind, "kind %u: device_kind %u after update k + 1 (arena full before every update)",
                  kind, s.device_kind);
    CheckBuiltin(s, BuiltinOf(kind, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "arena full every update");
    // The game's own commands of that frame applied as well (nothing was lost to make room).
    SND_CHECK_MSG(s.latency_offset_seconds == last, "kind %u: offset %.17g, last accepted %.17g", kind,
                  s.latency_offset_seconds, last);
    // It stays.
    for (std::uint32_t t = 0; t < 6u; ++t) frame(&full);
    SND_CHECK_EQ(r.State().device_kind, kind);
  }
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// A-1 as sonus.h now words it: snd_select_output_profile(kind != UNKNOWN, an id that is not loaded) gives
// MANUAL_NOT_FOUND and "what it would choose for that kind" (not the device's choice), and a later device
// change does not move it (MANUAL).
SND_TEST(IndepOutputProfile, ManualKindWithAnIdNotLoadedUsesThatKind) {
  struct Case {
    std::uint32_t device, kind;
  };
  const Case cases[] = {{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER},
                        {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HEADPHONES},
                        {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_HDMI},
                        {SND_DEVICE_KIND_HDMI, SND_DEVICE_KIND_SPEAKERS}};
  for (const Case& k : cases) {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.Report(k.device), SND_OK);
    r.Tick();
    r.SettleProfile();
    SND_REQUIRE_EQ(snd_select_output_profile(r.sys, k.kind, 0xDEADBEEFu), SND_OK);
    r.Tick();
    r.SettleProfile();
    char what[64];
    std::snprintf(what, sizeof(what), "device %u, manual kind %u + unknown id", k.device, k.kind);
    snd_output_profile_state s = r.State();
    SND_CHECK_MSG(s.mode == SND_OUTPUT_PROFILE_MANUAL, "%s: mode %u", what, s.mode);
    SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u, "%s: no MANUAL_NOT_FOUND", what);
    SND_CHECK_MSG(s.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && s.profile == 0u, "%s: source %u profile %u", what,
                  s.source, s.profile);
    SND_CHECK_MSG(s.device_kind == k.kind, "%s: device_kind %u", what, s.device_kind);
    CheckBuiltin(s, BuiltinOf(k.kind, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), what);
    // A later device change: still that kind, still not found.
    SND_REQUIRE_EQ(r.Report(k.device == SND_DEVICE_KIND_HEADPHONES ? SND_DEVICE_KIND_HDMI : SND_DEVICE_KIND_HEADPHONES),
                   SND_OK);
    r.Tick(3);
    r.SettleProfile();
    s = r.State();
    SND_CHECK_MSG(s.device_kind == k.kind, "%s: device_kind %u after a device change", what, s.device_kind);
    SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u, "%s: flag lost", what);
    CheckBuiltin(s, BuiltinOf(k.kind, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), what);
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
}

// snd_binaural_info during a seat hand-over (D-237: the nearest N voices get the per-voice kernels, a hand-over
// cross-fades over 20 ms; types.h: voices_binaural = real voices with binaural weight > 0, may exceed voice_limit
// while voices cross-fade, never above capacity + max(1, capacity / 2); voices_full = weight 1; voice_limit =
// the effective limit). Capacity 1, binaural on: a far voice holds the seat, then a voice at a third of its
// distance starts. Read block by block (the audio thread idle between ticks): every read satisfies
// voices_full <= voices_binaural <= 2 and voice_limit == 1; one far voice alone gives 1 / 1; during the
// hand-over a block shows 2 voices with a binaural weight and only 1 at full weight; afterwards 1 / 1 again.
SND_TEST(IndepOutputProfile, BinauralFiguresDuringASeatHandOver) {
  snd_config c = ProfileConfig();
  c.max_binaural_voices = 1u;
  ProfRig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  r.Tick();
  r.SettleProfile();
  SND_REQUIRE_EQ(r.Binaural().capacity, 1u);
  SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 3.0f, 3.0f).value != 0u);
  bool single = false;
  for (std::uint32_t t = 0; t < 40u && !single; ++t) {
    r.Tick();
    const snd_binaural_info b = r.Binaural();
    single = b.voices_binaural == 1u && b.voices_full == 1u;
  }
  SND_CHECK_MSG(single, "the far voice alone never reached 1 binaural / 1 full");
  // The nearer voice (a second emitter).
  const snd_emitter_handle farEmitter = r.emitter;
  SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value != 0u);
  SND_CHECK(r.emitter.value != farEmitter.value);
  bool handOver = false;
  bool backToOne = false;
  std::uint32_t bad = 0;
  for (std::uint32_t t = 0; t < 120u; ++t) {
    r.Tick();
    const snd_binaural_info b = r.Binaural();
    if (!(b.voices_full <= b.voices_binaural && b.voices_binaural <= 2u && b.voice_limit == 1u)) {
      if (bad++ == 0u) {
        SND_CHECK_MSG(false, "tick %u: binaural %u full %u limit %u", t, b.voices_binaural, b.voices_full,
                      b.voice_limit);
      }
    }
    if (b.voices_binaural == 2u && b.voices_full == 1u) handOver = true;
    if (handOver && b.voices_binaural == 1u && b.voices_full == 1u) backToOne = true;
  }
  SND_CHECK_EQ(bad, 0u);
  SND_CHECK_MSG(handOver, "no block with 2 binaural voices and 1 at full weight (the hand-over)");
  SND_CHECK_MSG(backToOne, "the hand-over did not end at 1 binaural / 1 full");
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// The three setters themselves return SND_ERR_COMMAND_BUFFER_FULL when the arena and its reserve are full
// (sonus.h: "the command was dropped at record time"; snd_set_output_profile_mode names it), and a refused
// call changes nothing: after the next updates the mode, the selection and the offset are those of the last
// accepted calls.
SND_TEST(IndepOutputProfile, SettersReportAFullArenaAndChangeNothing) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
  r.Tick();
  r.SettleProfile();
  bool full = false;
  const double last = FillArena(r.sys, 7u, &full);
  SND_REQUIRE(full);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_ERR_COMMAND_BUFFER_FULL);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0u), SND_ERR_COMMAND_BUFFER_FULL);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0u), SND_ERR_COMMAND_BUFFER_FULL);
  SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, 0.5), SND_ERR_COMMAND_BUFFER_FULL);
  SND_CHECK(snd::SetOutputProfileMode(r.sys, snd::OutputProfileMode::Manual) == snd::Result::CommandBufferFull);
  SND_CHECK(snd::SelectOutputProfile(r.sys, snd::DeviceKind::Hdmi) == snd::Result::CommandBufferFull);
  SND_CHECK(snd::SetOutputLatencyOffset(r.sys, -0.5) == snd::Result::CommandBufferFull);
  r.Tick(3);
  r.SettleProfile();
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "after FULL");
  SND_CHECK_MSG(s.latency_offset_seconds == last, "offset %.17g, last accepted %.17g", s.latency_offset_seconds, last);
  // With room again the same calls are accepted and apply.
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0u), SND_OK);
  r.Tick();
  SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// "Both 0: keep what is active now" called from inside the device callback, in the update that reports a new
// device. The callback runs after that update's automatic input was recorded, but the state it can see (and
// "what is active now") is the latest rendered block: the previous device's profile. The keep therefore keeps
// that profile: MANUAL with the previous device's kind, no switch to the new device and back (change_count and
// TRANSITIONING unchanged at every tick), while the device info shows the new device.
SND_TEST(IndepOutputProfile, KeepFromInsideTheDeviceCallbackKeepsWhatWasActive) {
  struct Case {
    std::uint32_t from, to;
  };
  const Case cases[] = {{SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HEADPHONES},
                        {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_HDMI}};
  for (const Case& k : cases) {
    ProfRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.Report(k.from), SND_OK);
    r.Tick();
    r.SettleProfile();
    const snd_output_profile_state active = r.State();
    DeviceCalls calls;
    calls.sys = r.sys;
    std::vector<snd_result> results;
    calls.inside = [&](DeviceCalls& d, const snd_output_device_info& info) {
      if (info.kind == k.to) results.push_back(snd_select_output_profile(d.sys, SND_DEVICE_KIND_UNKNOWN, 0u));
    };
    SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDeviceCall, &calls), SND_OK);
    SND_REQUIRE_EQ(r.Report(k.to), SND_OK);
    for (std::uint32_t t = 0; t < kTransitionTicks + 8u; ++t) {
      r.Tick();
      const snd_output_profile_state s = r.State();
      char what[64];
      std::snprintf(what, sizeof(what), "keep inside the callback %u -> %u, tick %u", k.from, k.to, t);
      SND_CHECK_MSG(s.device_kind == k.from, "%s: device_kind %u", what, s.device_kind);
      SND_CHECK_MSG(s.change_count == active.change_count, "%s: change_count %u (was %u)", what, s.change_count,
                    active.change_count);
      SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u, "%s: TRANSITIONING", what);
      CheckBuiltin(s, BuiltinOf(k.from, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), what);
      if (t == 0u) SND_CHECK_MSG(s.mode == SND_OUTPUT_PROFILE_MANUAL, "%s: mode %u", what, s.mode);
    }
    SND_CHECK_EQ(QueryDevice(r.sys).kind, k.to);
    SND_CHECK_EQ(calls.calls.size(), 1u);
    SND_CHECK_EQ(results.size(), 1u);
    for (const snd_result x : results) SND_CHECK_EQ(x, SND_OK);
    SND_CHECK_EQ(calls.stateInside.size(), 1u);
    if (!calls.stateInside.empty()) {
      SND_CHECK_EQ(calls.stateInside[0].device_kind, k.from);  // what the game could see inside fn
    }
    SND_CHECK_EQ(r.refillTimeouts, 0u);
  }
}

// ================================================================================================
// Threads: queries during switches, a second registered thread selecting while the owner updates (TSan)
// ================================================================================================

SND_TEST(IndepOutputProfile, QueriesFromOtherThreadsDuringSwitchesAreNeverTorn) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value != 0u);
  std::atomic<bool> stop{false};
  std::atomic<std::uint32_t> bad{0};
  std::atomic<std::uint32_t> reads{0};
  std::atomic<std::uint32_t> badState{0};
  std::atomic<std::uint32_t> badPair{0};
  std::atomic<std::uint32_t> badBinaural{0};
  std::atomic<std::uint32_t> readsOf[2] = {0u, 0u};
  auto querier = [&](std::uint32_t who) {
    while (!stop.load()) {
      const snd_output_profile_state s = QueryState(r.sys);
      if (!StateWellFormed(s) || s.mode != SND_OUTPUT_PROFILE_AUTO) badState.fetch_add(1);
      // Only HEADPHONES (binaural) and BUILTIN_SPEAKER (compact stage) alternate: the fields of one status
      // write belong together.
      bool pair = true;
      if (s.device_kind == SND_DEVICE_KIND_HEADPHONES) {
        pair = s.spatial_effective == SND_SPATIAL_MODE_BINAURAL && s.stage == SND_OUTPUT_STAGE_OFF;
      } else if (s.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER) {
        pair = s.spatial_effective == SND_SPATIAL_MODE_PAN && s.stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER;
      }
      if (!pair) badPair.fetch_add(1);
      const snd_binaural_info b = QueryBinaural(r.sys);
      // The relations types.h defines between the fields of one snd_binaural_info, for the scene's single real
      // voice on the VOICE path: capacity / path / quality / render fixed at create; mode_weight in [0, 1];
      // requested 0 or 1; voice_limit "capacity, LOD" so at most capacity; voices_binaural "real voices with
      // weight > 0" so at most the one real voice (and the documented capacity + max(1, capacity / 2));
      // voices_full "weight 1" so never above voices_binaural (F-2, fixed in core 5b08c93: now asserted).
      const bool binOk = b.struct_size == kBinauralSize && b.mode_weight >= 0.0f && b.mode_weight <= 1.0f &&
                         b.voices_binaural <= b.capacity + std::max(1u, b.capacity / 2u) &&
                         b.path == SND_BINAURAL_PATH_VOICE && b.capacity == 16u && b.render_channels == 2u &&
                         b.quality == SND_BINAURAL_QUALITY_PINNA && b.requested <= 1u && b.voice_limit <= b.capacity &&
                         b.voices_binaural <= 1u;
      if (!binOk) badBinaural.fetch_add(1);
      if (b.voices_full > b.voices_binaural) bad.fetch_add(1);
      reads.fetch_add(1);
      readsOf[who].fetch_add(1);
    }
  };
  std::thread q1(querier, 0u);
  std::thread q2(querier, 1u);
  // At least 40 device switches, and at least kMinReads reads by EACH reader while they run (bounded: a reader
  // that never gets there fails by name).
  constexpr std::uint32_t kMinReads = 1000u;
  bool enough = false;
  for (std::uint32_t i = 0; i < 40u || !enough; ++i) {
    if (i >= 20000u) break;
    SND_REQUIRE_EQ(r.Report(i % 2u == 0u ? SND_DEVICE_KIND_HEADPHONES : SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
    r.Tick(1u + i % 7u);
    enough = readsOf[0].load() >= kMinReads && readsOf[1].load() >= kMinReads;
  }
  stop.store(true);
  q1.join();
  q2.join();
  SND_CHECK_MSG(enough, "reads per reader %u / %u, at least %u each expected", readsOf[0].load(), readsOf[1].load(),
                kMinReads);
  SND_CHECK_EQ(badState.load(), 0u);
  SND_CHECK_EQ(badPair.load(), 0u);
  SND_CHECK_EQ(badBinaural.load(), 0u);
  SND_CHECK_MSG(bad.load() == 0u, "voices_full > voices_binaural in %u of %u reads", bad.load(), reads.load());
  if (std::getenv("SND_INDEP_VERBOSE") != nullptr) {
    std::printf("queries: %u reads (%u / %u), voices_full > voices_binaural in %u\n", reads.load(),
                readsOf[0].load(), readsOf[1].load(), bad.load());
  }
  SND_CHECK(reads.load() > 0u);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepOutputProfile, SecondRegisteredThreadSelectsWhileTheOwnerUpdates) {
  ProfRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(Play3D(r, &SmoothSynth, nullptr, 1.0f, 1.0f).value != 0u);
  std::atomic<bool> stop{false};
  std::atomic<bool> finished{false};
  std::atomic<std::uint32_t> failures{0};
  std::atomic<std::uint32_t> calls{0};
  std::thread game([&] {
    if (snd_register_thread(r.sys) != SND_OK) {
      failures.fetch_add(1);
      finished.store(true);
      return;
    }
    std::uint32_t i = 0;
    while (!stop.load()) {
      snd_result x = SND_OK;
      switch (i % 5u) {
        case 0: x = snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0); break;
        case 1: x = snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF); break;
        case 2: x = snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0); break;
        case 3: x = snd_set_output_latency_offset(r.sys, 0.001 * static_cast<double>(i % 1000u)); break;
        default: x = snd_select_output_profile(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0x77u); break;
      }
      if (x != SND_OK && x != SND_ERR_COMMAND_BUFFER_FULL) failures.fetch_add(1);
      calls.fetch_add(1);
      ++i;
      if (i % 16u == 0u) snd_flush(r.sys);  // a non-owner thread publishes its arena with snd_flush
      if (i % 64u == 0u) std::this_thread::yield();
    }
    // The last word of this thread (retried while the owner's updates drain a full arena).
    snd_result x = SND_ERR_COMMAND_BUFFER_FULL;
    while ((x = snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO)) == SND_ERR_COMMAND_BUFFER_FULL) {
      snd_flush(r.sys);
      std::this_thread::yield();
    }
    if (x != SND_OK) failures.fetch_add(1);
    while ((x = snd_set_output_latency_offset(r.sys, 0.5)) == SND_ERR_COMMAND_BUFFER_FULL) {
      snd_flush(r.sys);
      std::this_thread::yield();
    }
    if (x != SND_OK) failures.fetch_add(1);
    if (snd_flush(r.sys) != SND_OK) failures.fetch_add(1);
    snd_unregister_thread(r.sys);
    finished.store(true);
  });
  std::uint32_t i = 0;
  while (!finished.load()) {
    if (i >= 100u && calls.load() >= 200u) stop.store(true);  // the game thread made progress, whatever the load
    if (!stop.load()) SND_CHECK_EQ(r.Report(i % 3u == 0u ? SND_DEVICE_KIND_HDMI : SND_DEVICE_KIND_HEADPHONES), SND_OK);
    r.Tick();
    SND_CHECK(StateWellFormed(r.State()));
    ++i;
  }
  game.join();
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  SND_CHECK_EQ(failures.load(), 0u);
  SND_CHECK(calls.load() > 0u);
  r.Tick(2);
  r.SettleProfile();
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.5);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "after the race");
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// ================================================================================================
// Compatibility (F13, §1.6): every accepted shorter snd_config layout is OFF with capacity 0, and device
// reports change nothing that is heard.
// ================================================================================================

SND_TEST(IndepOutputProfile, ShorterLayoutsAreOffAndReportsChangeNoSample) {
  const std::size_t sizes[] = {snd::compose::kConfigSize10, snd::compose::kConfigSize11, snd::compose::kConfigSize12,
                               snd::compose::kConfigSize12Host, snd::compose::kConfigSizePre13};
  constexpr std::uint32_t kTicks = 120u;
  for (const std::size_t size : sizes) {
    for (const std::uint32_t render : {2u, 6u, 8u}) {
      WithoutDemotion("ShorterLayouts", [&] {
        snd_config cfg = ProfileConfig(render);
        cfg.struct_size = static_cast<std::uint32_t>(size);
        const SceneResult a = RunScene(cfg, 2u, kTicks, nullptr);
        const SceneResult b = RunScene(cfg, 2u, kTicks, [](ProfRig& r, std::uint32_t t) {
          if (t == 5u) SND_CHECK_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
          if (t == 40u) SND_CHECK_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
          if (t == 70u) SND_CHECK_EQ(r.Report(SND_DEVICE_KIND_HDMI, 0x3u, SND_DEVICE_TRANSPORT_HDMI), SND_OK);
          if (t == 100u) SND_CHECK_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3Fu), SND_OK);
        });
        SND_REQUIRE(a.ok && b.ok);
        SND_CHECK_EQ(a.timeouts + b.timeouts, 0u);
        const long long d = FirstDifference(a.capture, b.capture);
        SND_CHECK_MSG(d < 0, "struct_size %u render %u: reports changed sample %lld (frame %lld)",
                      static_cast<unsigned>(size), render, d, d / 2);
        for (std::size_t t = 0; t < b.states.size(); ++t) {
          const snd_output_profile_state& s = b.states[t];
          if (s.mode != SND_OUTPUT_PROFILE_OFF || s.source != SND_OUTPUT_PROFILE_SOURCE_NONE ||
              s.spatial_effective != SND_SPATIAL_MODE_PAN || s.stage != SND_OUTPUT_STAGE_OFF ||
              (s.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK) != 0u) {
            SND_CHECK_MSG(false, "struct_size %u render %u tick %u: mode %u source %u spatial %u stage %u flags 0x%x",
                          static_cast<unsigned>(size), render, static_cast<unsigned>(t), s.mode, s.source,
                          s.spatial_effective, s.stage, s.flags);
            break;
          }
          // Everything but the device fields equals the run without reports.
          const snd_output_profile_state& o = a.states[t];
          // change_count and TRANSITIONING too: in OFF a report changes the device fields only (F-1 (b)).
          if (s.latency_offset_seconds != o.latency_offset_seconds || s.render_channels != o.render_channels ||
              s.stage_amount != o.stage_amount || s.change_count != o.change_count ||
              (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) !=
                  (o.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) {
            SND_CHECK_MSG(false, "struct_size %u render %u tick %u: state differs beyond the device fields",
                          static_cast<unsigned>(size), render, static_cast<unsigned>(t));
            break;
          }
        }
        // The wide renders keep the D-95 drop: the 2-channel device carries render channels 0 and 1 only.
        ProfRig probe(cfg, DeviceOf(2));
        SND_REQUIRE_EQ(probe.created, SND_OK);
        const snd_binaural_info bi = probe.Binaural();
        SND_CHECK_EQ(bi.capacity, 0u);
        SND_CHECK_EQ(bi.path, SND_BINAURAL_PATH_NONE);
        SND_CHECK_EQ(bi.requested, 0u);
      });
    }
  }
}

// ================================================================================================
// The built-in (PLATFORM) path: FakePlatformDevice through SetOutputDeviceFactoryForTesting
// ================================================================================================

namespace {
snd::platform::DeviceInfo Facts(std::uint32_t kind, std::uint32_t transport, std::uint32_t mask) {
  snd::platform::DeviceInfo d{};
  d.kind = kind;
  d.transport = transport;
  d.speakerMask = mask;
  return d;
}
struct PlatformRig {
  explicit PlatformRig(apitest::FakeDeviceSetup* setup, snd_config cfg = ProfileConfig()) {
    cfg.output.device = nullptr;
    cfg.output_kind = SND_OUTPUT_PLATFORM;
    fsTable_ = snd::ToC(fs);
    {
      apitest::ScopedFakeFactory factory(setup);
      created = snd_create(&cfg, nullptr, &fsTable_, &sys);
    }
    fake = setup->created.load();
  }
  ~PlatformRig() { snd_destroy(sys); }
  PlatformRig(const PlatformRig&) = delete;
  PlatformRig& operator=(const PlatformRig&) = delete;
  bool WaitRefill() {
    snd::platform::AudioDriver* d = snd::compose::PartsOf(sys).driver;
    if (d == nullptr) return false;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    for (;;) {
      const snd::platform::AudioDriverStats s = d->Stats();
      if (s.core.queuedFrames >= s.core.targetFrames && s.core.targetFrames != 0u) return true;
      if (std::chrono::steady_clock::now() > until) return false;
      std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
  }
  void Tick(std::uint32_t n = 1) {
    for (std::uint32_t i = 0; i < n; ++i) {
      if (!WaitRefill()) ++timeouts;
      snd_update(sys);
      fake->Pump(1);
    }
    if (!WaitRefill()) ++timeouts;
  }
  void Settle() {
    for (std::uint32_t i = 0; i < kSettleTicks; ++i) {
      if ((QueryState(sys).flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u) return;
      Tick();
    }
  }
  snd::mock::MemoryFileSystem fs;
  snd_system* sys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
  apitest::FakePlatformDevice* fake = nullptr;
  std::uint32_t timeouts = 0;

 private:
  snd_file_system fsTable_{};
};
}  // namespace

SND_TEST(IndepOutputProfile, PlatformDeviceDrivesTheProfileEndToEnd) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen = Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u);
  PlatformRig p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  SND_REQUIRE(p.fake != nullptr);
  DeviceCalls calls;
  calls.sys = p.sys;
  SND_REQUIRE_EQ(snd_set_device_callback(p.sys, &OnDeviceCall, &calls), SND_OK);
  p.Tick(2);
  // The facts at create reach core without any report (the initial hook call).
  snd_output_profile_state s = QueryState(p.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(calls.calls.size(), 0u);  // the create state is not delivered
  // The facts at open are core's first device input: neutral -> headphones, one switch.
  const Applied hpApplied = AppliedOf(BuiltinOf(SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u));
  SND_CHECK_EQ(s.change_count, CountAfter(0u, AppliedOf(kNeutral), hpApplied));
  // Publish + CHANGED -> callback and profile.
  SND_REQUIRE(p.fake->Publish(Facts(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, 0x3u)));
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Tick();
  SND_CHECK_EQ(calls.calls.size(), 1u);
  s = QueryState(p.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  p.Settle();
  const std::uint32_t c = QueryState(p.sys).change_count;
  SND_CHECK_EQ(c, CountAfter(CountAfter(0u, AppliedOf(kNeutral), hpApplied), hpApplied,
                             AppliedOf(BuiltinOf(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u))));
  // LOST: the profile does not move.
  p.fake->Emit(snd::DeviceEventKind::Lost);
  p.Tick(4);
  s = QueryState(p.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.change_count, c);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  // Published without CHANGED: no switch until the event.
  SND_REQUIRE(p.fake->Publish(Facts(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3u)));
  p.Tick(6);
  s = QueryState(p.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.change_count, c);
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Tick();
  p.Settle();
  s = QueryState(p.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HDMI);
  CheckBuiltin(s, BuiltinOf(SND_DEVICE_KIND_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2u, 2u, 16u), "platform hdmi");
  SND_CHECK_EQ(s.change_count, c + 1u);  // COMPACT_SPEAKER -> TELEVISION stage: one switch
  // A host report is refused on this path, and the profile API still works.
  const snd_output_device_report rep = MakeReport(SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(snd_report_output_device(p.sys, &rep), SND_ERR_UNSUPPORTED);
  SND_REQUIRE_EQ(snd_select_output_profile(p.sys, SND_DEVICE_KIND_HEADPHONES, 0), SND_OK);
  p.Tick();
  SND_CHECK_EQ(QueryState(p.sys).spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(p.timeouts, 0u);
}

// The fake publishes nothing: the profile stays neutral (kind UNKNOWN is never guessed).
SND_TEST(IndepOutputProfile, PlatformDeviceWithoutFactsStaysNeutral) {
  apitest::FakeDeviceSetup setup;
  PlatformRig p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  p.Tick(4);
  const snd_output_profile_state s = QueryState(p.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  CheckBuiltin(s, kNeutral, "platform, no facts");
}


