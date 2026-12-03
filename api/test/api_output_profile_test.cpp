// 1.3 output profiles through the C API (D-227..D-231, D-236; FINAL seams S4 / S5): the device
// compose detects reaches core's profile selection (device change -> notification -> profile
// switch), the mode / manual selection / latency offset functions, the two caller-sized queries, the
// shorter config layouts (nothing audible changes) and the surround recipe of the public header.
// Built-in profiles only (no bank OPRF rows): headphones-class kinds -> binaural, BUILTIN_SPEAKER ->
// COMPACT_SPEAKER stage, everything else neutral.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#include "api_rig.hpp"
#include "config_check.hpp"
#include "fake_platform_device.hpp"
#include "snd/format/bank_format.hpp"
#include "system.hpp"
#include "test_bank.hpp"

namespace {

using apitest::Rig;
using apitest::SmallConfig;
using coretest::TestBank;
namespace bf = snd::bank_format;

constexpr std::uint32_t kBlock = 256;
constexpr int kMaxSteps = 400;  // 2.1 s of blocks: far above the 250 ms default transition

snd_config Config() {
  snd_config c = SmallConfig();
  c.max_voice_channels = 8;
  c.memory.frame_arena_bytes = 512u << 10;
  c.memory.thread_arena_bytes = 1u << 20;
  return c;
}

std::vector<float> Noise(std::size_t frames, std::uint32_t seed, float amp) {
  std::vector<float> d(frames);
  std::uint32_t s = seed;
  for (std::size_t i = 0; i < frames; ++i) {
    s = s * 1664525u + 1013904223u;
    d[i] = amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return d;
}

coretest::TEvent Loop3d(const char* name, std::uint32_t asset) {
  coretest::TEvent e;
  e.id = snd::HashId(name);
  e.bus = 0;
  e.flags = bf::kEvent3D;
  coretest::TTrack t;
  coretest::TClip c;
  c.target = asset;
  c.loopCount = 0;
  t.clips.push_back(c);
  e.tracks.push_back(t);
  return e;
}

// Master (channels 0 = the render layout); a looping 3D noise and a looping 3D 200 Hz tone.
std::vector<std::uint8_t> Bank() {
  TestBank b;
  b.buses.push_back(coretest::TBus{snd::HashId("Master"), coretest::kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(coretest::TAsset{snd::HashId("noise"), 1, 48000, Noise(48000, 7u, 0.5f), 0, 48000});
  b.assets.push_back(coretest::TAsset{snd::HashId("tone"), 1, 48000, coretest::Sine(48000, 200.0, 48000, 0.3f), 0, 48000});
  b.events.push_back(Loop3d("noise3d", 0));
  b.events.push_back(Loop3d("tone3d", 1));
  std::vector<float> c6(48000 * 6, 0.0f);
  const std::vector<float> s200 = coretest::Sine(48000, 200.0, 48000, 0.3f);
  for (std::size_t i = 0; i < 48000; ++i) c6[i * 6 + 2] = s200[i];
  b.assets.push_back(coretest::TAsset{snd::HashId("c6"), 6, 48000, c6, 0, 48000});
  coretest::TEvent centre = Loop3d("centre6", 2);
  centre.flags = 0;  // 2D: the 6 channels land on the 6 render channels as they are
  b.events.push_back(centre);
  return b.Build(snd::HashId("bank"));
}

void Listener(snd_system* sys) {
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 0}, 1.0f, 1u};
  SND_CHECK_EQ(snd_set_listener(sys, 0, &l), SND_OK);
}

snd_playback_handle PlayAt(snd_system* sys, const char* event, float x, float y, float z) {
  const snd_emitter_handle e = snd_create_emitter(sys);
  SND_CHECK(e.value != 0u);
  const snd_vec3 p{x, y, z}, f{0, 0, 1}, v{0, 0, 0};
  SND_CHECK_EQ(snd_set_transform(sys, e, &p, &f, &v), SND_OK);
  const snd_playback_handle h = snd_play(sys, snd::HashId(event), e, nullptr);
  SND_CHECK(h.value != 0u);
  return h;
}

snd_output_device_report Report(std::uint32_t kind, std::uint32_t mask) {
  snd_output_device_report r;
  snd_output_device_report_init(&r);
  r.kind = kind;
  r.speaker_mask = mask;
  return r;
}

void Send(snd_system* sys, std::uint32_t kind, std::uint32_t mask) {
  const snd_output_device_report r = Report(kind, mask);
  SND_CHECK_EQ(snd_report_output_device(sys, &r), SND_OK);
}

snd_output_profile_state State(const snd_system* sys) {
  snd_output_profile_state s = snd::MakeOutputProfileState();
  SND_CHECK_EQ(snd_get_output_profile_state(sys, &s), SND_OK);
  return s;
}

snd_binaural_info Bin(const snd_system* sys) {
  snd_binaural_info b = snd::MakeBinauralInfo();
  SND_CHECK_EQ(snd_get_binaural_info(sys, &b), SND_OK);
  return b;
}

snd_output_device_info DevInfo(const snd_system* sys) {
  snd_output_device_info i = snd::MakeOutputDeviceInfo();
  SND_CHECK_EQ(snd_get_output_device_info(sys, &i), SND_OK);
  return i;
}

bool Has(const snd_output_profile_state& s, std::uint32_t flag) { return (s.flags & flag) != 0u; }

// Steps the rig until pred(state) holds (true) or kMaxSteps passed (false).
template <class F>
bool StepUntil(Rig& r, F pred) {
  for (int i = 0; i < kMaxSteps; ++i) {
    if (pred(State(r.sys))) return true;
    r.Step();
  }
  return pred(State(r.sys));
}

// One period in which the next rendered block is known: the driver's ring is full before snd_update (the
// audio thread idle), so what this update publishes applies at the first block rendered after the pump,
// and that block is rendered when WaitRefill returns. The audio thread is idle again then, so the queries
// read one block's figures. false: a refill took longer than 20 s.
bool ExactStep(Rig& r) {
  if (!r.WaitRefill()) return false;
  snd_update(r.sys);
  r.device.Pump(1);
  return r.WaitRefill();
}

bool IsBinaural(const snd_output_profile_state& s) {
  return s.spatial_effective == SND_SPATIAL_MODE_BINAURAL && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
}

// Interleaved captured frames [from, to) of channel c of a stereo capture.
double Energy(const std::vector<float>& x, std::uint32_t channels, std::uint32_t c, std::size_t from, std::size_t to) {
  double e = 0;
  for (std::size_t n = from; n < to; ++n) e += static_cast<double>(x[n * channels + c]) * x[n * channels + c];
  return e;
}

float MaxStep(const std::vector<float>& x, std::uint32_t channels, std::uint32_t c, std::size_t from, std::size_t to) {
  float m = 0.0f;
  for (std::size_t n = std::max<std::size_t>(from, 1); n < to; ++n) {
    m = std::max(m, std::fabs(x[n * channels + c] - x[(n - 1) * channels + c]));
  }
  return m;
}

// Lag (frames) maximising sum_n L[n] R[n - lag]: positive = the left ear is late (source on the right).
int LeftLag(const std::vector<float>& x, std::size_t from, std::size_t to, int maxLag) {
  int best = 0;
  double bestV = -1e300;
  for (int lag = -maxLag; lag <= maxLag; ++lag) {
    double s = 0;
    for (std::size_t n = from + static_cast<std::size_t>(maxLag); n + static_cast<std::size_t>(maxLag) < to; ++n) {
      const std::size_t m = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(n) - lag);
      s += static_cast<double>(x[n * 2]) * x[m * 2 + 1];
    }
    if (s > bestV) {
      bestV = s;
      best = lag;
    }
  }
  return best;
}

struct DeviceCalls {
  std::vector<snd_output_device_info> calls;
};
void SND_CALL OnDevice(void* user, const snd_output_device_info* info) {
  static_cast<DeviceCalls*>(user)->calls.push_back(*info);
}

}  // namespace

// --- 1. the acceptance chain ---------------------------------------------------------------------

// Headphones reported -> device callback -> built-in binaural profile (R leads L for a source on the
// right); built-in speaker reported -> COMPACT_SPEAKER stage with pan.
SND_TEST(ApiOutputProfile, DeviceChangeSwitchesTheProfile) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadBank("b.sndb", Bank()));
  Listener(r.sys);
  DeviceCalls dc;
  SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDevice, &dc), SND_OK);
  PlayAt(r.sys, "noise3d", 2, 0, 2);  // 45 degrees to the right: pan feeds both channels
  r.Step(30);
  snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.struct_size, static_cast<std::uint32_t>(sizeof(s)));
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  const std::uint32_t c0 = s.change_count;
  SND_CHECK_EQ(Bin(r.sys).requested, 0u);
  SND_CHECK_EQ(Bin(r.sys).path, SND_BINAURAL_PATH_VOICE);
  std::size_t end = r.Frames();
  SND_CHECK_EQ(LeftLag(r.device.Captured(), end - 20 * kBlock, end, 60), 0);  // pan: no time difference

  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  r.Step(1);
  SND_REQUIRE_EQ(dc.calls.size(), 1u);  // the notification of that update
  SND_CHECK_EQ(dc.calls[0].kind, SND_DEVICE_KIND_HEADPHONES);
  bool sawTransition = false;
  float lastWeight = -1.0f;
  bool weightMonotone = true;
  const bool reached = StepUntil(r, [&](const snd_output_profile_state& x) {
    sawTransition = sawTransition || Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
    const float w = Bin(r.sys).mode_weight;
    weightMonotone = weightMonotone && w >= lastWeight;
    lastWeight = w;
    return x.device_kind == SND_DEVICE_KIND_HEADPHONES && IsBinaural(x);
  });
  SND_REQUIRE(reached);
  SND_CHECK(sawTransition);
  SND_CHECK(weightMonotone);
  s = State(r.sys);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(s.change_count, c0 + 1u);
  SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK));
  snd_binaural_info b = Bin(r.sys);
  SND_CHECK_EQ(b.requested, 1u);
  SND_CHECK_EQ(b.mode_weight, 1.0f);
  SND_CHECK_EQ(b.voice_limit, b.capacity);  // LOD off (SmallConfig): the limit is the capacity
  SND_CHECK_EQ(b.capacity, 16u);
  SND_CHECK_EQ(b.voices_binaural, 1u);
  SND_CHECK_EQ(b.voices_full, 1u);
  r.Step(30);
  end = r.Frames();
  const std::vector<float>& x = r.device.Captured();
  SND_CHECK(LeftLag(x, end - 20 * kBlock, end, 60) > 0);  // R leads L
  SND_CHECK(Energy(x, 2, 1, end - 20 * kBlock, end) > 2.0 * Energy(x, 2, 0, end - 20 * kBlock, end));

  Send(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u);
  r.Step(1);
  SND_REQUIRE_EQ(dc.calls.size(), 2u);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& y) {
    return y.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER && !Has(y, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  s = State(r.sys);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.change_count, c0 + 2u);
  b = Bin(r.sys);
  SND_CHECK_EQ(b.requested, 0u);
  SND_CHECK_EQ(b.mode_weight, 0.0f);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// The same chain on a steady 200 Hz tone: across both switches no sample step exceeds the largest step
// of the three static scenes (pan, binaural, compact speaker) by more than 10 %.
SND_TEST(ApiOutputProfile, SwitchesAreClickFree) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadBank("b.sndb", Bank()));
  Listener(r.sys);
  PlayAt(r.sys, "tone3d", 2, 0, 1);
  r.Step(60);
  const std::size_t panEnd = r.Frames();
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  r.Step(120);  // 250 ms transition = 47 blocks
  SND_CHECK(IsBinaural(State(r.sys)));
  const std::size_t binEnd = r.Frames();
  Send(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u);
  r.Step(160);
  const snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
  const std::size_t end = r.Frames();
  const std::vector<float>& x = r.device.Captured();
  const std::size_t w = 30 * kBlock;  // static windows: the last 30 blocks before each report / the end
  float bound = 0.0f, worst = 0.0f;
  for (std::uint32_t c = 0; c < 2; ++c) {
    bound = std::max({bound, MaxStep(x, 2, c, panEnd - w, panEnd), MaxStep(x, 2, c, binEnd - w, binEnd),
                      MaxStep(x, 2, c, end - w, end)});
    worst = std::max(worst, MaxStep(x, 2, c, panEnd - w, end));
  }
  std::printf("click check: max step across both switches %.6f, static-scene bound %.6f (ratio %.4f)\n",
              static_cast<double>(worst), static_cast<double>(bound), static_cast<double>(worst / bound));
  SND_CHECK(bound > 0.0f);
  SND_CHECK(worst <= 1.1f * bound);
}

// --- 2. no snd_callbacks ---------------------------------------------------------------------------

SND_TEST(ApiOutputProfile, SwitchesWithoutAnyCallback) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(snd_set_callbacks(r.sys, nullptr), SND_OK);
  r.Step(4);
  Send(r.sys, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u);
  SND_CHECK(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.device_kind == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES && IsBinaural(s);
  }));
}

// --- 3. mode OFF and back ----------------------------------------------------------------------------

SND_TEST(ApiOutputProfile, ModeOffIsNeutralAndAutoComesBack) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  SND_REQUIRE(StepUntil(r, IsBinaural));
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.mode == SND_OUTPUT_PROFILE_OFF && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);  // the device is still known
  SND_CHECK_EQ(Bin(r.sys).mode_weight, 0.0f);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& y) {
    return y.mode == SND_OUTPUT_PROFILE_AUTO && IsBinaural(y);
  }));
  s = State(r.sys);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(Bin(r.sys).mode_weight, 1.0f);
}

// --- 4. manual selection -----------------------------------------------------------------------------

SND_TEST(ApiOutputProfile, ManualSelectionFreezeAndNotFound) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step(2);
  SND_CHECK_EQ(State(r.sys).device_kind, SND_DEVICE_KIND_UNKNOWN);
  // A kind by hand while the device is unknown.
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_HEADPHONES, 0u), SND_OK);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.mode == SND_OUTPUT_PROFILE_MANUAL && s.device_kind == SND_DEVICE_KIND_HEADPHONES && IsBinaural(s);
  }));
  SND_CHECK_EQ(State(r.sys).source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  // A device report does not move a manual kind.
  Send(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u);
  r.Step(20);
  SND_CHECK(IsBinaural(State(r.sys)));
  SND_CHECK_EQ(State(r.sys).device_kind, SND_DEVICE_KIND_HEADPHONES);
  // Back to AUTO: the speaker's profile; then freeze it ((0, 0)) and report headphones.
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER && s.spatial_effective == SND_SPATIAL_MODE_PAN &&
           !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0u), SND_OK);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& s) { return s.mode == SND_OUTPUT_PROFILE_MANUAL; }));
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  r.Step(40);
  snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);  // frozen
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(DevInfo(r.sys).kind, SND_DEVICE_KIND_HEADPHONES);
  // An id no bank has: MANUAL_NOT_FOUND and the automatic choice for the device (headphones).
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, snd::HashId("NoSuchProfile")), SND_OK);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& y) {
    return Has(y, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) && IsBinaural(y);
  }));
  s = State(r.sys);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  // A kind and an id no bank has (sonus.h): MANUAL_NOT_FOUND and what automatic selection would choose for
  // that kind (the built-in speaker's profile), not what the device (headphones) would give.
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, snd::HashId("NoSuchProfile")), SND_OK);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& y) {
    return Has(y, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) && y.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER &&
           !Has(y, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  s = State(r.sys);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(DevInfo(r.sys).kind, SND_DEVICE_KIND_HEADPHONES);
}

// --- 5. latency offset ---------------------------------------------------------------------------------

namespace {
struct BeatLog {
  std::vector<double> delay;
  std::vector<std::uint64_t> clock;
};
void SND_CALL OnBeatLog(void* user, snd_transport_handle, const snd_musical_time*, const snd_timing* t) {
  auto* b = static_cast<BeatLog*>(user);
  b->delay.push_back(t->audible_delay_seconds);
  b->clock.push_back(t->clock_sample);
}
}  // namespace

// The offset reaches the state exactly and moves snd_timing.audible_delay_seconds by exactly 0.1 s. The
// events are drained only while the driver's ring is full (no block renders during the drain), so the
// newest frame is the last rendered block and audible_delay - (clock - rendered) / rate is the latency
// term plus a constant.
SND_TEST(ApiOutputProfile, LatencyOffsetReachesStateAndTiming) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.settle = false;
  BeatLog log;
  snd_callbacks cb{};
  cb.user = &log;
  cb.on_beat = &OnBeatLog;
  SND_REQUIRE_EQ(snd_set_callbacks(r.sys, &cb), SND_OK);
  snd_transport_desc td{};
  td.bpm = 600.0f;  // a beat every 4800 frames
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  SND_REQUIRE(snd_create_transport(r.sys, &td).value != 0u);
  std::vector<double> residual;  // per beat drained in a frozen update
  std::vector<int> phase;
  auto run = [&](int periods, int ph) {
    for (int i = 0; i < periods; ++i) {
      SND_REQUIRE(r.WaitRefill());
      const std::uint64_t b0 = r.Driver()->Stats().core.blocksRendered;
      const std::size_t n0 = log.delay.size();
      snd_update(r.sys);
      const std::uint64_t b1 = r.Driver()->Stats().core.blocksRendered;
      for (std::size_t k = n0; k < log.delay.size(); ++k) {
        if (b0 != b1) continue;  // a block rendered during the drain: not a fixed reference
        residual.push_back(log.delay[k] - (static_cast<double>(log.clock[k]) - static_cast<double>(b1 * kBlock)) / 48000.0);
        phase.push_back(ph);
      }
      r.device.Pump(1);
    }
  };
  run(150, 0);
  snd_stats st0{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &st0), SND_OK);
  snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.0);
  SND_CHECK_EQ(s.device_latency_seconds, 0.010);
  SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, 0.1), SND_OK);
  run(4, 1);  // the block that applies it
  s = State(r.sys);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.1);  // exact: the command carries the double
  SND_CHECK_EQ(s.timing_latency_seconds, s.device_latency_seconds + s.latency_offset_seconds);
  run(150, 2);
  snd_stats st1{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &st1), SND_OK);
  SND_CHECK_EQ(st1.output_latency_s, st0.output_latency_s);  // the device figure, not the profile's
  std::size_t before = 0, after = 0;
  double ref0 = 0, ref2 = 0;
  for (std::size_t k = 0; k < residual.size(); ++k) {
    if (phase[k] == 0) {
      if (before++ == 0) ref0 = residual[k];
      SND_CHECK_NEAR(residual[k], ref0, 1e-12);
    } else if (phase[k] == 2) {
      if (after++ == 0) ref2 = residual[k];
      SND_CHECK_NEAR(residual[k], ref2, 1e-12);
    }
  }
  SND_CHECK(before >= 5u);
  SND_CHECK(after >= 5u);
  SND_CHECK_NEAR(ref2 - ref0, 0.1, 1e-12);
  // A negative offset (calibration of an early device) and the bounds.
  SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, -1.0), SND_OK);
  SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, 1.0), SND_OK);
  SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, -0.0123456789), SND_OK);
  run(4, 3);
  SND_CHECK_EQ(State(r.sys).latency_offset_seconds, -0.0123456789);
}

// --- 6. mono device ----------------------------------------------------------------------------------------

SND_TEST(ApiOutputProfile, MonoDeviceFallsBackToPan) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_device_event e{};
  e.kind = SND_DEVICE_EVENT_CHANGED;
  e.channels = 1;
  r.device.EmitEvent(e);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.device_kind == SND_DEVICE_KIND_HEADPHONES && s.device_channels == 1u &&
           !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  const snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK(Has(s, SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK));
  SND_CHECK_EQ(Bin(r.sys).requested, 0u);
  // A mono layout reported for a stereo stream falls back too.
  e.channels = 2;
  r.device.EmitEvent(e);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_FRONT_CENTER);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& y) {
    return y.device_channels == 2u && y.device_layout == SND_SPEAKER_LAYOUT_MONO;
  }));
  r.Step(2);
  SND_CHECK(Has(State(r.sys), SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK));
  SND_CHECK_EQ(State(r.sys).spatial_effective, SND_SPATIAL_MODE_PAN);
}

// --- 7. errors and struct_size ---------------------------------------------------------------------------

SND_TEST(ApiOutputProfile, ArgumentsAndStructSizes) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step(2);
  snd_system* sys = r.sys;
  SND_CHECK_EQ(snd_set_output_profile_mode(nullptr, SND_OUTPUT_PROFILE_AUTO), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_profile_mode(sys, 3u), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_profile_mode(sys, 0xFFFFFFFFu), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_select_output_profile(nullptr, SND_DEVICE_KIND_HEADPHONES, 0u), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_select_output_profile(sys, 18u, 0u), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_select_output_profile(sys, 0xFFFFFFFFu, 0u), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_latency_offset(nullptr, 0.0), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_latency_offset(sys, std::nan("")), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_latency_offset(sys, 1.5), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_latency_offset(sys, -1.0000001), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_latency_offset(sys, HUGE_VAL), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_output_latency_offset(sys, -HUGE_VAL), SND_ERR_INVALID_ARGUMENT);
  r.Step(4);
  SND_CHECK_EQ(State(sys).mode, SND_OUTPUT_PROFILE_AUTO);  // nothing was recorded
  SND_CHECK_EQ(State(sys).latency_offset_seconds, 0.0);

  // snd_output_profile_state: 0 / 92 refused, nothing written; 104 with guard bytes.
  struct alignas(8) BigState {
    snd_output_profile_state s;
    unsigned char guard[8];
  };
  for (const std::uint32_t size : {0u, 4u, 92u, 95u}) {
    BigState b;
    std::memset(&b, 0xA5, sizeof(b));
    b.s.struct_size = size;
    BigState ref = b;
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &b.s), SND_ERR_INVALID_ARGUMENT);
    SND_CHECK(std::memcmp(&b, &ref, sizeof(b)) == 0);
  }
  SND_CHECK_EQ(snd_get_output_profile_state(sys, nullptr), SND_ERR_INVALID_ARGUMENT);
  {
    static_assert(sizeof(snd_output_profile_state) == 96u);
    BigState b;
    std::memset(&b, 0xA5, sizeof(b));
    b.s.struct_size = 104u;
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &b.s), SND_OK);
    SND_CHECK_EQ(b.s.struct_size, 104u);
    for (const unsigned char g : b.guard) SND_CHECK_EQ(static_cast<unsigned>(g), 0xA5u);
    snd_output_profile_state exact = State(sys);
    SND_CHECK_EQ(b.s.mode, exact.mode);
    SND_CHECK_EQ(b.s.device_latency_seconds, exact.device_latency_seconds);
    SND_CHECK_EQ(b.s.change_count, exact.change_count);
  }
  // snd_binaural_info: 36 refused, 40 exact, 48 with guard bytes.
  struct alignas(8) BigBin {
    snd_binaural_info b;
    unsigned char guard[8];
  };
  for (const std::uint32_t size : {0u, 36u, 39u}) {
    BigBin b;
    std::memset(&b, 0x5A, sizeof(b));
    b.b.struct_size = size;
    BigBin ref = b;
    SND_CHECK_EQ(snd_get_binaural_info(sys, &b.b), SND_ERR_INVALID_ARGUMENT);
    SND_CHECK(std::memcmp(&b, &ref, sizeof(b)) == 0);
  }
  SND_CHECK_EQ(snd_get_binaural_info(sys, nullptr), SND_ERR_INVALID_ARGUMENT);
  {
    static_assert(sizeof(snd_binaural_info) == 40u);
    BigBin b;
    std::memset(&b, 0x5A, sizeof(b));
    b.b.struct_size = 48u;
    SND_CHECK_EQ(snd_get_binaural_info(sys, &b.b), SND_OK);
    SND_CHECK_EQ(b.b.struct_size, 48u);
    for (const unsigned char g : b.guard) SND_CHECK_EQ(static_cast<unsigned>(g), 0x5Au);
    SND_CHECK_EQ(b.b.capacity, 16u);
    SND_CHECK_EQ(b.b.render_channels, 2u);
    SND_CHECK_EQ(b.b.path, SND_BINAURAL_PATH_VOICE);
    SND_CHECK_EQ(b.b.quality, SND_BINAURAL_QUALITY_PINNA);
    snd_binaural_info exact = snd::MakeBinauralInfo();
    SND_CHECK_EQ(snd_get_binaural_info(sys, &exact), SND_OK);
    SND_CHECK_EQ(exact.struct_size, 40u);
    SND_CHECK_EQ(exact.capacity, 16u);
  }
  // Threads: the setters need a registered thread; the queries do not.
  std::thread t([&] {
    SND_CHECK_EQ(snd_set_output_profile_mode(sys, SND_OUTPUT_PROFILE_OFF), SND_ERR_THREAD_NOT_REGISTERED);
    SND_CHECK_EQ(snd_select_output_profile(sys, SND_DEVICE_KIND_HDMI, 0u), SND_ERR_THREAD_NOT_REGISTERED);
    SND_CHECK_EQ(snd_set_output_latency_offset(sys, 0.05), SND_ERR_THREAD_NOT_REGISTERED);
    snd_output_profile_state q = snd::MakeOutputProfileState();
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &q), SND_OK);
    snd_binaural_info bq = snd::MakeBinauralInfo();
    SND_CHECK_EQ(snd_get_binaural_info(sys, &bq), SND_OK);
    // Registered: recorded, applied at the next block.
    SND_CHECK_EQ(snd_register_thread(sys), SND_OK);
    SND_CHECK_EQ(snd_set_output_latency_offset(sys, 0.05), SND_OK);
    SND_CHECK_EQ(snd_select_output_profile(sys, SND_DEVICE_KIND_HDMI, 0u), SND_OK);
    SND_CHECK_EQ(snd_flush(sys), SND_OK);
    SND_CHECK_EQ(snd_unregister_thread(sys), SND_OK);
  });
  t.join();
  SND_CHECK(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.mode == SND_OUTPUT_PROFILE_MANUAL && s.device_kind == SND_DEVICE_KIND_HDMI &&
           s.latency_offset_seconds == 0.05 && s.stage == SND_OUTPUT_STAGE_TELEVISION;
  }));
  // The C++ wrappers map the codes (D-06).
  SND_CHECK(snd::SetOutputProfileMode(sys, snd::OutputProfileMode::Auto) == snd::Result::Ok);
  SND_CHECK(snd::SelectOutputProfile(sys, snd::DeviceKind::Headphones) == snd::Result::Ok);
  SND_CHECK(snd::SetOutputLatencyOffset(sys, 2.0) == snd::Result::InvalidArgument);
  snd::OutputProfileState ws = snd::MakeOutputProfileState();
  SND_CHECK(snd::GetOutputProfileState(sys, &ws) == snd::Result::Ok);
  snd::BinauralInfo wb = snd::MakeBinauralInfo();
  SND_CHECK(snd::GetBinauralInfo(sys, &wb) == snd::Result::Ok);
}

// --- 8. shorter config layouts: nothing audible changes --------------------------------------------------

namespace {

// One run of a shorter config: the bank's 3D noise on the right (stereo render) or the bank's centre-only
// 2D PCM (6-channel render on the 2-channel device); `report` sends a headphones report at block 20.
// Only in-memory PCM (no synthesis callback, whose wall-clock deadline makes it load-dependent, spec
// 5.2), every period waits for the render-ahead, and the stereo capture is returned from its first
// non-zero frame (the scene's start), so two runs compare without depending on thread timing.
std::vector<float> ShortLayoutRun(std::size_t structSize, std::uint32_t renderChannels, bool report,
                                  snd_output_profile_state* last, snd_binaural_info* bin) {
  snd_config c = Config();
  c.output_channels = renderChannels;
  c.struct_size = static_cast<std::uint32_t>(structSize);
  snd::mock::NullDeviceConfig dc;
  dc.channels = 2;
  dc.honorRequest = false;
  Rig r(c, dc);
  if (r.created != SND_OK || !r.LoadBank("b.sndb", Bank())) return {};
  if (renderChannels == 2u) Listener(r.sys);
  r.WaitRefill();  // commands below apply at the first block after the next period: same block in every run
  r.device.ClearCapture();
  if (renderChannels == 2u) {
    PlayAt(r.sys, "noise3d", 3, 0, 0);
  } else {
    SND_CHECK(snd_play(r.sys, snd::HashId("centre6"), snd_emitter_handle{0}, nullptr).value != 0u);
  }
  snd_update(r.sys);
  for (int i = 0; i < 120; ++i) {
    if (i == 20 && report) {
      r.WaitRefill();
      Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
    }
    r.Step();
  }
  *last = State(r.sys);
  *bin = Bin(r.sys);
  if (r.refillTimeouts != 0u) return {};
  const std::vector<float>& x = r.device.Captured();
  std::size_t first = 0;
  while (first < x.size() && x[first] == 0.0f) ++first;
  first -= first % 2u;
  if (first == x.size()) return x;  // all silent (the 6-channel case: the centre is dropped)
  const std::size_t n = 90u * kBlock * 2u;  // 90 blocks from the scene's start
  if (first + n > x.size()) return {};
  return std::vector<float>(x.begin() + static_cast<std::ptrdiff_t>(first), x.begin() + static_cast<std::ptrdiff_t>(first + n));
}

}  // namespace

SND_TEST(ApiOutputProfile, ShorterConfigLayoutsSoundAsBefore) {
  for (const std::size_t size : {snd::compose::kConfigSizePre13, snd::compose::kConfigSize12Host}) {
    for (const std::uint32_t ch : {2u, 6u}) {
      snd_output_profile_state sa{}, sb{};
      snd_binaural_info ba{}, bb{};
      const std::vector<float> without = ShortLayoutRun(size, ch, false, &sa, &ba);
      const std::vector<float> with = ShortLayoutRun(size, ch, true, &sb, &bb);
      SND_REQUIRE(!without.empty());
      SND_CHECK_EQ(without.size(), with.size());
      SND_CHECK(without == with);  // bit for bit
      SND_CHECK_EQ(sa.mode, SND_OUTPUT_PROFILE_OFF);
      SND_CHECK_EQ(sb.mode, SND_OUTPUT_PROFILE_OFF);
      SND_CHECK_EQ(sb.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
      SND_CHECK_EQ(sb.spatial_effective, SND_SPATIAL_MODE_PAN);
      SND_CHECK_EQ(sb.stage, SND_OUTPUT_STAGE_OFF);
      SND_CHECK_EQ(sa.device_kind, SND_DEVICE_KIND_UNKNOWN);
      SND_CHECK_EQ(sb.device_kind, SND_DEVICE_KIND_HEADPHONES);  // only the device field moved
      SND_CHECK_EQ(ba.capacity, 0u);
      SND_CHECK_EQ(bb.capacity, 0u);
      SND_CHECK_EQ(bb.path, SND_BINAURAL_PATH_NONE);
      double energy = 0;
      for (const float v : with) energy += static_cast<double>(v) * v;
      if (ch == 6u) {
        SND_CHECK_EQ(energy, 0.0);  // D-95: the centre channel is dropped on the 2-channel device
      } else {
        SND_CHECK(energy > 1.0);
      }
    }
  }
  // The centre scene is not silent: the 1.3 layout (output_downmix 1) folds it into L and R.
  snd_output_profile_state s{};
  snd_binaural_info b{};
  const std::vector<float> folded = ShortLayoutRun(sizeof(snd_config), 6u, false, &s, &b);
  SND_REQUIRE(!folded.empty());
  double energy = 0;
  for (const float v : folded) energy += static_cast<double>(v) * v;
  SND_CHECK(energy > 1.0);
}

// --- 9. no binaural capacity ----------------------------------------------------------------------------

SND_TEST(ApiOutputProfile, NoBinauralCapacityFallsBack) {
  snd_config c = Config();
  c.max_binaural_voices = 0;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_binaural_info b = Bin(r.sys);
  SND_CHECK_EQ(b.capacity, 0u);
  SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_NONE);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.device_kind == SND_DEVICE_KIND_HEADPHONES && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  const snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK(Has(s, SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK));
  SND_CHECK_EQ(Bin(r.sys).requested, 0u);
}

// --- 10. the surround recipe -------------------------------------------------------------------------------

namespace {

struct SurroundRun {
  snd_output_profile_state state{};
  snd_output_device_info info{};
  snd_binaural_info bin{};
  std::vector<double> energy;  // per captured channel, last 40 blocks
};

SurroundRun RunSurround(std::uint32_t renderChannels, std::uint32_t kind, std::uint32_t mask) {
  SurroundRun out;
  snd_config c = Config();
  if (renderChannels != 0u) c.output_channels = renderChannels;
  Rig r(c);  // the mock opens with the channels compose asks for (the render's)
  if (r.created != SND_OK || !r.LoadBank("b.sndb", Bank())) return out;
  Listener(r.sys);
  PlayAt(r.sys, "noise3d", 0, 0, -3);  // behind the listener
  Send(r.sys, kind, mask);
  for (int i = 0; i < 200; ++i) {
    r.Step();
    const snd_output_profile_state s = State(r.sys);
    if (s.device_layout != SND_SPEAKER_LAYOUT_UNKNOWN && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) && i > 20) {
      break;
    }
  }
  r.Step(100);  // the captured frames trail the rendered blocks by the render-ahead: well past the crossfade
  out.state = State(r.sys);
  out.info = DevInfo(r.sys);
  out.bin = Bin(r.sys);
  const std::uint32_t ch = r.device.Channels();
  const std::size_t end = r.Frames();
  for (std::uint32_t k = 0; k < ch; ++k) out.energy.push_back(Energy(r.device.Captured(), ch, k, end - 40 * kBlock, end));
  return out;
}

}  // namespace

// Default create: the 5.1 layout is known only after snd_create; the render stays stereo
// (SURROUND_FALLBACK). The documented way: query, then re-create with output_channels 6.
SND_TEST(ApiOutputProfile, SurroundRecipe) {
  const SurroundRun stereo = RunSurround(0u, SND_DEVICE_KIND_UNKNOWN, 0x3Fu);
  SND_REQUIRE_EQ(stereo.energy.size(), 2u);  // nothing beyond L / R
  SND_CHECK_EQ(stereo.info.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(stereo.info.render_channels, 2u);
  SND_CHECK(Has(stereo.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK));
  SND_CHECK(!Has(stereo.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE));
  SND_CHECK(stereo.energy[0] > 0.0 && stereo.energy[1] > 0.0);  // the rear source folds to the front

  const SurroundRun six = RunSurround(6u, SND_DEVICE_KIND_UNKNOWN, 0x3Fu);
  SND_REQUIRE_EQ(six.energy.size(), 6u);
  SND_CHECK_EQ(six.info.render_channels, 6u);
  SND_CHECK(Has(six.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE));
  SND_CHECK(!Has(six.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK));
  SND_CHECK_EQ(six.state.render_channels, 6u);
  SND_CHECK(six.energy[4] + six.energy[5] > 10.0 * (six.energy[0] + six.energy[1]));
  SND_CHECK(six.energy[4] > 0.0 && six.energy[5] > 0.0);

  // 6-channel render on headphones: the bed is folded to L/R by the virtualiser.
  const SurroundRun hp = RunSurround(6u, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  SND_CHECK_EQ(hp.bin.path, SND_BINAURAL_PATH_VIRTUALISER);
  SND_CHECK_EQ(hp.state.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(hp.bin.requested, 1u);
  SND_CHECK_EQ(hp.bin.mode_weight, 1.0f);
  // types.h: on the virtualiser path per-voice binaural is off; the three voice figures are 0, the capacity not.
  SND_CHECK_EQ(hp.bin.capacity, 16u);
  SND_CHECK_EQ(hp.bin.voice_limit, 0u);
  SND_CHECK_EQ(hp.bin.voices_binaural, 0u);
  SND_CHECK_EQ(hp.bin.voices_full, 0u);
  SND_REQUIRE_EQ(hp.energy.size(), 6u);
  SND_CHECK(hp.energy[0] > 0.0 && hp.energy[1] > 0.0);
  for (std::size_t k = 2; k < 6; ++k) {
    SND_CHECK_EQ(hp.energy[k], 0.0);
  }

  const SurroundRun eight = RunSurround(8u, SND_DEVICE_KIND_UNKNOWN, 0x63Fu);
  SND_CHECK_EQ(eight.info.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_7);
  SND_CHECK(Has(eight.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE));
}

// --- 11. a full arena delays the device input, it does not lose it ------------------------------------------

SND_TEST(ApiOutputProfile, FullArenaRetriesTheDeviceInput) {
  snd_config c = Config();
  c.commands.arena_bytes = 4u << 10;
  c.commands.reserve_bytes = 1u << 10;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step(2);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  int recorded = 0;
  while (snd_set_output_latency_offset(r.sys, 0.0) == SND_OK && recorded < 100000) ++recorded;
  SND_REQUIRE(recorded < 100000);
  SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, 0.0), SND_ERR_COMMAND_BUFFER_FULL);
  // The device refresh runs before core publishes the arena and cannot record the input; the retry right
  // after core's Update records it into the fresh arena (published by the next update).
  snd_update(r.sys);
  SND_CHECK(!r.sys->deviceInputPending);
  SND_CHECK_EQ(DevInfo(r.sys).kind, SND_DEVICE_KIND_HEADPHONES);
  SND_REQUIRE(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.device_kind == SND_DEVICE_KIND_HEADPHONES && IsBinaural(s);
  }));
  SND_CHECK(!r.sys->deviceInputPending);
}

namespace {

// Records latency offsets until the owner's arena refuses one (normal and reserve region used up): the state
// of a game that fills its arena. The number recorded.
int FillArena(snd_system* sys) {
  int n = 0;
  while (snd_set_output_latency_offset(sys, 0.0) == SND_OK && n < 100000) ++n;
  SND_CHECK(n < 100000);
  SND_CHECK_EQ(snd_set_output_latency_offset(sys, 0.0), SND_ERR_COMMAND_BUFFER_FULL);
  return n;
}

}  // namespace

// A game that fills its arena before every snd_update (one update per frame, no settle): the input the device
// refresh cannot record is recorded right after core's Update, into the arena core has just emptied, so the
// profile follows the device. (Before that retry existed the input waited for an update with room, which
// such a game never gives: the device read headphones while the profile stayed on pan.)
SND_TEST(ApiOutputProfile, FullArenaBeforeEveryUpdateStillRecordsTheDeviceInput) {
  snd_config c = Config();
  c.commands.arena_bytes = 4u << 10;
  c.commands.reserve_bytes = 1u << 10;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.settle = false;  // one snd_update per frame, as a game
  r.Step(4);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  bool pendingAfterFirstUpdate = true;
  bool reached = false;
  for (int frame = 0; frame < kMaxSteps && !reached; ++frame) {
    FillArena(r.sys);
    r.Step();
    if (frame == 0) pendingAfterFirstUpdate = r.sys->deviceInputPending;
    const snd_output_profile_state s = State(r.sys);
    reached = s.device_kind == SND_DEVICE_KIND_HEADPHONES && IsBinaural(s);
  }
  SND_CHECK_MSG(!pendingAfterFirstUpdate, "the update that could not record the device input left it pending");
  SND_CHECK_MSG(reached, "headphones never reached the profile in %d frames with the arena full before each update",
                kMaxSteps);
  SND_CHECK(!r.sys->deviceInputPending);
  SND_CHECK_EQ(DevInfo(r.sys).kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// While core cannot publish at all (the device is not pumped: every other arena is still with the audio
// thread) the input stays pending across updates; a newer report replaces it, and once the audio runs again
// the newest device is the one recorded (the older one is never applied after it).
SND_TEST(ApiOutputProfile, NewerReportReplacesAPendingDeviceInput) {
  snd_config c = Config();
  c.commands.arena_bytes = 4u << 10;
  c.commands.reserve_bytes = 1u << 10;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step(4);
  SND_REQUIRE(r.WaitRefill());  // the ring is full: the audio thread takes no arena until the next pump
  for (std::uint32_t k = 0; k < c.commands.arenas_per_thread + 1u; ++k) {
    SND_CHECK_EQ(snd_set_output_latency_offset(r.sys, 0.0), SND_OK);
    snd_update(r.sys);  // after arenas_per_thread - 1 of these, core's publish fails and keeps the arena
  }
  FillArena(r.sys);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  snd_update(r.sys);
  SND_CHECK_MSG(r.sys->deviceInputPending, "precondition: core published although the audio thread was idle");
  SND_REQUIRE(r.sys->deviceInputPending);
  SND_CHECK_EQ(DevInfo(r.sys).kind, SND_DEVICE_KIND_HEADPHONES);
  Send(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u);
  snd_update(r.sys);
  SND_REQUIRE(r.sys->deviceInputPending);
  SND_CHECK_EQ(DevInfo(r.sys).kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  bool sawHeadphones = false;
  SND_CHECK(StepUntil(r, [&](const snd_output_profile_state& s) {
    sawHeadphones = sawHeadphones || s.device_kind == SND_DEVICE_KIND_HEADPHONES;
    return s.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER && s.stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER &&
           !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  SND_CHECK(!sawHeadphones);
  SND_CHECK(!r.sys->deviceInputPending);
  r.Step(40);
  SND_CHECK_EQ(State(r.sys).device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
}

// S4: the device a report brings is recorded in the update that detects it, before the game's device
// callback: the first block after that update already selects for it. A mode the callback sets lands in the
// same block (recorded after the device input).
namespace {
struct ModeFromCallback {
  snd_system* sys = nullptr;
  int calls = 0;
};
void SND_CALL SetOffFromCallback(void* user, const snd_output_device_info*) {
  auto* m = static_cast<ModeFromCallback*>(user);
  ++m->calls;
  SND_CHECK_EQ(snd_set_output_profile_mode(m->sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
}
}  // namespace

SND_TEST(ApiOutputProfile, DeviceInputAppliesInTheBlockAfterItsUpdate) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step(4);
  SND_REQUIRE_EQ(State(r.sys).device_kind, SND_DEVICE_KIND_UNKNOWN);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  SND_REQUIRE(ExactStep(r));
  snd_output_profile_state s = State(r.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK(Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));

  ModeFromCallback m;
  m.sys = r.sys;
  SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &SetOffFromCallback, &m), SND_OK);
  Send(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u);
  SND_REQUIRE(ExactStep(r));
  SND_CHECK_EQ(m.calls, 1);
  s = State(r.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(snd_set_device_callback(r.sys, nullptr, nullptr), SND_OK);
}

// snd_binaural_info's voice figures (types.h) with a capacity of 1: one voice is fully binaural; a nearer
// voice takes the seat over, and while the farther one fades out two voices run kernels and only the new
// one has weight 1 (voices_full < voices_binaural); afterwards one voice again. Read only between blocks
// (ExactStep), so every reading is one block's figures.
SND_TEST(ApiOutputProfile, BinauralVoiceFiguresDuringAHandOver) {
  snd_config c = Config();
  c.max_binaural_voices = 1;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadBank("b.sndb", Bank()));
  Listener(r.sys);
  Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  SND_REQUIRE(StepUntil(r, IsBinaural));
  PlayAt(r.sys, "noise3d", 3, 0, 0);
  bool one = false;
  for (int i = 0; i < kMaxSteps && !one; ++i) {
    SND_REQUIRE(ExactStep(r));
    const snd_binaural_info b = Bin(r.sys);
    one = b.voices_binaural == 1u && b.voices_full == 1u;
  }
  SND_CHECK_MSG(one, "the first voice never became fully binaural");
  SND_REQUIRE(one);
  snd_binaural_info b = Bin(r.sys);
  SND_CHECK_EQ(b.capacity, 1u);
  SND_CHECK_EQ(b.voice_limit, 1u);
  SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_VOICE);
  PlayAt(r.sys, "tone3d", 1, 0, 0);  // nearer: takes the seat
  bool handOver = false, back = false;
  for (int i = 0; i < kMaxSteps && !(handOver && back); ++i) {
    SND_REQUIRE(ExactStep(r));
    b = Bin(r.sys);
    SND_CHECK_MSG(b.voices_full <= b.voices_binaural, "block %d: voices_full %u > voices_binaural %u", i, b.voices_full,
                  b.voices_binaural);
    SND_CHECK_MSG(b.voices_binaural <= 2u, "block %d: %u voices binaural, capacity 1 allows 2", i, b.voices_binaural);
    SND_CHECK_EQ(b.voice_limit, 1u);
    if (b.voices_binaural == 2u && b.voices_full == 1u) handOver = true;
    if (handOver && b.voices_binaural == 1u && b.voices_full == 1u) back = true;
  }
  SND_CHECK_MSG(handOver, "no block with two voices binaural and one fully binaural");
  SND_CHECK_MSG(back, "the hand-over never ended");
}

// --- 12. the built-in (PLATFORM) path ------------------------------------------------------------------------

namespace {

snd::platform::DeviceInfo Facts(std::uint32_t kind, std::uint32_t transport, std::uint32_t mask) {
  snd::platform::DeviceInfo f{};
  f.kind = kind;
  f.transport = transport;
  f.speakerMask = mask;
  return f;
}

struct PlatformSystem {
  explicit PlatformSystem(apitest::FakeDeviceSetup* setup) {
    apitest::ScopedFakeFactory f(setup);
    snd_config c = Config();
    c.output_kind = SND_OUTPUT_PLATFORM;
    created = snd_create(&c, nullptr, nullptr, &sys);
    dev = setup->created.load();
  }
  ~PlatformSystem() { snd_destroy(sys); }
  PlatformSystem(const PlatformSystem&) = delete;
  PlatformSystem& operator=(const PlatformSystem&) = delete;
  // One period: update, wait for the driver's render-ahead, pump.
  void Step(int periods = 1) {
    for (int i = 0; i < periods; ++i) {
      snd_update(sys);
      snd::platform::AudioDriver* d = snd::compose::PartsOf(sys).driver;
      const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
      while (d != nullptr && std::chrono::steady_clock::now() < until) {
        const snd::platform::AudioDriverStats s = d->Stats();
        if (s.core.targetFrames != 0u && s.core.blocksRendered * kBlock - s.core.framesConsumed >= s.core.targetFrames) {
          break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(50));
      }
      dev->Pump(1);
    }
  }
  template <class F>
  bool StepUntil(F pred) {
    for (int i = 0; i < kMaxSteps; ++i) {
      if (pred(State(sys))) return true;
      Step();
    }
    return pred(State(sys));
  }
  snd_system* sys = nullptr;
  apitest::FakePlatformDevice* dev = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
};

}  // namespace

SND_TEST(ApiOutputProfile, PlatformDeviceDrivesTheProfile) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen = Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u);
  PlatformSystem p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  SND_REQUIRE(p.dev != nullptr);
  // The device at create reaches the profile without any report.
  SND_REQUIRE(p.StepUntil([](const snd_output_profile_state& s) {
    return s.device_kind == SND_DEVICE_KIND_HEADPHONES && IsBinaural(s);
  }));
  snd_output_profile_state s = State(p.sys);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_ANALOG);
  // The OS says: built-in speaker.
  SND_CHECK(p.dev->Publish(Facts(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, 0x3u)));
  p.dev->Emit(snd::DeviceEventKind::Changed);
  SND_REQUIRE(p.StepUntil([](const snd_output_profile_state& y) {
    return y.stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER && !Has(y, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  s = State(p.sys);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  const std::uint32_t changes = s.change_count;
  // LOST: only the info flag moves; the profile stays.
  p.dev->Emit(snd::DeviceEventKind::Lost);
  p.Step(30);
  SND_CHECK((DevInfo(p.sys).flags & SND_DEVICE_INFO_LOST) != 0u);
  s = State(p.sys);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(s.change_count, changes);
  // New facts without CHANGED: nothing until the event.
  SND_CHECK(p.dev->Publish(Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, 0x3u)));
  p.Step(30);
  SND_CHECK_EQ(State(p.sys).device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(State(p.sys).stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  p.dev->Emit(snd::DeviceEventKind::Changed);
  SND_REQUIRE(p.StepUntil([](const snd_output_profile_state& y) {
    return y.device_kind == SND_DEVICE_KIND_HEADPHONES && y.device_transport == SND_DEVICE_TRANSPORT_USB &&
           IsBinaural(y);
  }));
  SND_CHECK_EQ(State(p.sys).change_count, changes + 1u);
}

// --- threads: queries from other threads during switches (meant for the thread sanitizer) ------------------

SND_TEST(ApiOutputProfile, QueriesAndSettersFromOtherThreadsDuringSwitches) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  std::atomic<bool> stop{false};
  std::atomic<std::uint32_t> bad{0};
  std::thread reader([&] {
    while (!stop.load()) {
      snd_output_profile_state s = snd::MakeOutputProfileState();
      snd_binaural_info b = snd::MakeBinauralInfo();
      if (snd_get_output_profile_state(r.sys, &s) != SND_OK || snd_get_binaural_info(r.sys, &b) != SND_OK) bad++;
      if (s.timing_latency_seconds !=
          (s.latency_policy != SND_LATENCY_POLICY_OFFSET_ONLY ? s.device_latency_seconds : 0.0) + s.latency_offset_seconds) {
        bad++;
      }
      if (!(b.mode_weight >= 0.0f && b.mode_weight <= 1.0f)) bad++;
    }
  });
  std::thread writer([&] {
    if (snd_register_thread(r.sys) != SND_OK) {
      bad++;
      return;
    }
    for (int i = 0; i < 200 && !stop.load(); ++i) {
      const snd_result a = snd_set_output_latency_offset(r.sys, (i % 3) * 0.01);
      if (a != SND_OK && a != SND_ERR_COMMAND_BUFFER_FULL) bad++;
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    snd_flush(r.sys);
    snd_unregister_thread(r.sys);
  });
  for (int k = 0; k < 6; ++k) {
    Send(r.sys, (k % 2) == 0 ? SND_DEVICE_KIND_HEADPHONES : SND_DEVICE_KIND_BUILTIN_SPEAKER, 0x3u);
    r.Step(15);
  }
  writer.join();
  stop.store(true);
  reader.join();
  SND_CHECK_EQ(bad.load(), 0u);
  // The last report wins.
  SND_CHECK(StepUntil(r, [](const snd_output_profile_state& s) {
    return s.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER && s.stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER &&
           !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
}

// --- the neutral freeze (snd_select_output_profile(UNKNOWN, 0) with nothing to keep) ----------------------

namespace {

struct NeutralRun {
  std::vector<float> audio;  // stereo, from the scene's first frame, 120 blocks
  snd_output_profile_state state{};
};

// The bank's 3D noise on the right. `modeOff`: mode OFF and a built-in speaker report first. `freeze`: the
// call (UNKNOWN, 0) after 20 blocks, then a headphones report after 40 more. Without `freeze`: neither.
NeutralRun RunNeutral(bool modeOff, bool freeze) {
  NeutralRun out;
  Rig r(Config());
  if (r.created != SND_OK || !r.LoadBank("b.sndb", Bank())) return out;
  Listener(r.sys);
  if (modeOff) {
    SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
    Send(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u);
    if (!StepUntil(r, [](const snd_output_profile_state& s) {
          return s.mode == SND_OUTPUT_PROFILE_OFF && s.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER;
        })) {
      return out;
    }
  }
  r.WaitRefill();
  r.device.ClearCapture();
  PlayAt(r.sys, "noise3d", 2, 0, 2);
  r.Step(20);
  if (freeze) SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0u), SND_OK);
  r.Step(40);
  if (freeze) Send(r.sys, SND_DEVICE_KIND_HEADPHONES, 0x3u);
  r.Step(100);
  out.state = State(r.sys);
  if (r.refillTimeouts != 0u) return out;
  const std::vector<float>& x = r.device.Captured();
  std::size_t first = 0;
  while (first < x.size() && x[first] == 0.0f) ++first;
  first -= first % 2u;
  const std::size_t n = 120u * kBlock * 2u;
  if (first + n <= x.size()) {
    out.audio.assign(x.begin() + static_cast<std::ptrdiff_t>(first), x.begin() + static_cast<std::ptrdiff_t>(first + n));
  }
  return out;
}

}  // namespace

// Device unknown (AUTO, nothing reported): the call makes the neutral profile the manual choice. Nothing
// audible changes at the call, and a later headphones report does not switch to binaural: the capture is
// bit-identical to a twin system that never made the call and never got the report.
SND_TEST(ApiOutputProfile, NeutralFreezeOnAnUnknownDevice) {
  const NeutralRun twin = RunNeutral(false, false);
  const NeutralRun frozen = RunNeutral(false, true);
  SND_REQUIRE(!twin.audio.empty() && !frozen.audio.empty());
  SND_CHECK(frozen.audio == twin.audio);
  SND_CHECK_EQ(frozen.state.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(frozen.state.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(frozen.state.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(frozen.state.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(frozen.state.snapshot, 0u);
  SND_CHECK_EQ(twin.state.mode, SND_OUTPUT_PROFILE_AUTO);
}

// Mode OFF with a built-in speaker reported: the call is the neutral manual choice too (not the speaker's
// built-in, which would switch the compact stage on); a later headphones report changes nothing.
SND_TEST(ApiOutputProfile, NeutralFreezeInModeOff) {
  const NeutralRun twin = RunNeutral(true, false);
  const NeutralRun frozen = RunNeutral(true, true);
  SND_REQUIRE(!twin.audio.empty() && !frozen.audio.empty());
  SND_CHECK(frozen.audio == twin.audio);
  SND_CHECK_EQ(frozen.state.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(frozen.state.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(frozen.state.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(frozen.state.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(twin.state.mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(twin.state.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
}
