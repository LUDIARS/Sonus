// Acceptance test of device-adaptive audio (contract 1.3, WP-12; the task's central chain with a
// BANK-authored profile): project JSON + WAV built in memory by the buildtool -> bank bytes in the game's
// file system -> snd_create on the mock null device -> snd_load_bank_async -> snd_report_output_device ->
// device callback / query -> profile selection in core -> the captured audio.
//
// Expectations come from the public header (snd/sonus.h, snd/types.h: the state, the flags, the
// callback rules), spatial / latency / stage rules of spec/interface/project-format.md ("outputProfile"),
// CONTRACTS.md D-225..D-232, D-244 and the snapshot blend of design.md (a snapshot's weight scales its dB
// offset, so a switch moves the level along a straight line in dB). Nothing is copied from the output of
// the implementation; the measured ramp and step values are printed for the acceptance report.
//
// Determinism (tests of the shared list): one scenario per test; every wait is for an observable (bank
// state, profile state, a counter) in a bounded number of device periods with a named failure, never
// wall-clock time or a fixed number of updates. Inside each period the rig waits for the audio thread's
// refill at most 20 s of wall clock (api_rig.hpp WaitRefill); a refill that does not come is counted
// (refillTimeouts, printed by every failed wait) and BluetoothLatencyPolicy ends at the first one. Audio is
// compared only between runs driven block by block (ExactStep: the ring is full before snd_update, so what
// an update publishes applies to the next block) or between a recording and its replay (Replay).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "api_rig.hpp"
#include "config_check.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/buildtool/diagnostics.hpp"
#include "snd/buildtool/source.hpp"
#include "snd/buildtool/wav.hpp"
#include "snd/base/allocator.hpp"
#include "snd/codec/registry.hpp"
#include "snd/core/core.hpp"
#include "snd/io/io_scheduler.hpp"
#include "snd/io/stream_pool.hpp"
#include "snd/jobs/worker_pool.hpp"
#include "snd/livelink/client.hpp"
#include "snd/livelink/replayer.hpp"
#include "snd/livelink/runtime.hpp"
#include "snd/livelink/server.hpp"
#include "snd/music/music_system.hpp"

namespace bt = snd::buildtool;

namespace {

constexpr std::uint32_t kBlock = 256;
constexpr std::uint32_t kRate = 48000;
constexpr double kToneHz = 440.0;   // 440 whole periods in the 1 s loop; the phase at block edges drifts (0.35 period
                                    // per block), so the step check sees every phase
constexpr double kToneAmp = 0.5;
constexpr std::uint32_t kMaxPeriods = 2000;  // bound of every wait (10.7 s of blocks)

// --- the project (built in memory) ------------------------------------------------------------------------

class MemorySource final : public bt::ProjectSource {
 public:
  void ListObjectFiles(std::vector<std::string>* out) const override {
    out->clear();
    for (const auto& f : files) {
      if (f.first.size() > 5 && f.first.compare(f.first.size() - 5, 5, ".json") == 0) out->push_back(f.first);
    }
  }
  bool ReadFile(const std::string& path, std::vector<std::uint8_t>* out) const override {
    const auto it = files.find(path);
    if (it == files.end()) return false;
    *out = it->second;
    return true;
  }
  void Text(const std::string& path, const std::string& text) { files[path] = std::vector<std::uint8_t>(text.begin(), text.end()); }
  std::map<std::string, std::vector<std::uint8_t>> files;
};

bt::PcmData Mono(std::vector<float> samples) {
  bt::PcmData p;
  p.channels = 1;
  p.sampleRate = kRate;
  p.frames = samples.size();
  p.samples = std::move(samples);
  return p;
}

// 1 s of the tone: 440 whole periods, so the loop is seamless.
std::vector<float> ToneSamples() {
  std::vector<float> s(kRate);
  for (std::size_t i = 0; i < s.size(); ++i) {
    s[i] = static_cast<float>(kToneAmp * std::sin(6.283185307179586 * kToneHz * static_cast<double>(i) / kRate));
  }
  return s;
}

std::vector<float> NoiseSamples(std::size_t frames) {
  std::vector<float> s(frames);
  std::uint32_t x = 12345u;
  for (std::size_t i = 0; i < frames; ++i) {
    x = x * 1664525u + 1013904223u;
    s[i] = 0.5f * (static_cast<float>(x >> 8) / 8388608.0f - 1.0f);
  }
  return s;
}

// Bank "Main": master bus, bus "Music" (0 dB), the looping tone "Tone" on Music, the 3D one-shot "Shot3d".
// Bank "Profiles": snapshot "HeadphoneMix" (Music -12 dB) and the two output profiles of WP-12 §1.
MemorySource Project() {
  MemorySource s;
  s.Text("banks/Main.json", R"({"type": "bank", "guid": "acce0000-0000-4000-8000-000000000001", "name": "Main"})");
  s.Text("banks/Profiles.json",
         R"({"type": "bank", "guid": "acce0000-0000-4000-8000-000000000002", "name": "Profiles"})");
  s.Text("buses/Master.json",
         R"({"type": "bus", "guid": "acce0000-0000-4000-8000-000000000003", "name": "Master", "master": true})");
  s.Text("buses/Music.json", R"({"type": "bus", "guid": "acce0000-0000-4000-8000-000000000004", "name": "Music",
          "parent": "Master", "volumeDb": 0})");
  s.files["audio/tone.wav"] = bt::WriteWav(Mono(ToneSamples()), bt::WavSampleFormat::Float32);
  s.files["audio/noise.wav"] = bt::WriteWav(Mono(NoiseSamples(kRate)), bt::WavSampleFormat::Float32);
  s.Text("assets/tone.json", R"({"type": "asset", "guid": "acce0000-0000-4000-8000-000000000005", "name": "tone",
          "file": "audio/tone.wav", "loadForm": "pcm", "loop": {"start": 0, "end": 48000}})");
  s.Text("assets/noise.json", R"({"type": "asset", "guid": "acce0000-0000-4000-8000-000000000006", "name": "noise",
          "file": "audio/noise.wav", "loadForm": "pcm"})");
  s.Text("events/Tone.json", R"({"type": "event", "guid": "acce0000-0000-4000-8000-000000000007", "name": "Tone",
          "bank": "Main", "bus": "Music", "tracks": [{"clips": [{"asset": "tone", "loopCount": 0}]}]})");
  s.Text("events/Shot3d.json", R"({"type": "event", "guid": "acce0000-0000-4000-8000-000000000008", "name": "Shot3d",
          "bank": "Main", "is3D": true, "tracks": [{"clips": [{"asset": "noise"}]}]})");
  s.Text("snapshots/HeadphoneMix.json",
         R"({"type": "snapshot", "guid": "acce0000-0000-4000-8000-000000000009", "name": "HeadphoneMix",
          "bank": "Profiles", "values": [{"kind": "busVolume", "bus": "Music", "value": -12}]})");
  s.Text("outputProfiles/Headphones.json",
         R"({"type": "outputProfile", "guid": "acce0000-0000-4000-8000-00000000000a", "name": "Headphones",
          "bank": "Profiles", "deviceKinds": ["headphones", "headset"], "snapshot": "HeadphoneMix",
          "spatial": "binaural", "transitionMs": 200})");
  s.Text("outputProfiles/BtLate.json",
         R"({"type": "outputProfile", "guid": "acce0000-0000-4000-8000-00000000000b", "name": "BtLate",
          "bank": "Profiles", "deviceKinds": ["bluetoothHeadphones"], "transports": ["bluetooth"],
          "latency": "devicePlusOffset", "latencyOffsetMs": 40})");
  return s;
}

struct Banks {
  bool ok = false;
  std::vector<std::uint8_t> main, profiles;
};

// Built once per process (the build is deterministic; every test loads the same bytes).
const Banks& BuiltBanks() {
  static const Banks banks = [] {
    Banks b;
    MemorySource src = Project();
    std::vector<bt::OutputFile> out;
    bt::BuildOptions o;
    o.projectDir = "memory";
    o.source = &src;
    o.memoryOutput = &out;
    bt::Diagnostics d;
    bt::BuildResult br;
    if (!bt::Build(o, d, &br)) {
      for (const bt::Diagnostic& x : d.items()) std::printf("build: %s\n", bt::Diagnostics::Format(x).c_str());
      return b;
    }
    for (const bt::OutputFile& f : out) {
      if (f.path == "Main.sndb") b.main = f.bytes;
      if (f.path == "Profiles.sndb") b.profiles = f.bytes;
    }
    b.ok = !b.main.empty() && !b.profiles.empty();
    return b;
  }();
  return banks;
}

// --- the rig --------------------------------------------------------------------------------------------------

snd_config Config() {
  snd_config c = apitest::SmallConfig();  // LOD off, default 1.3 fields: mode AUTO, 16 binaural voices, downmix on
  c.max_voice_channels = 8;
  c.memory.frame_arena_bytes = 512u << 10;
  c.memory.thread_arena_bytes = 1u << 20;
  return c;
}

struct DeviceCalls {
  std::vector<snd_output_device_info> calls;
};
void SND_CALL OnDevice(void* user, const snd_output_device_info* info) {
  static_cast<DeviceCalls*>(user)->calls.push_back(*info);
}

class Acc : public apitest::Rig {
 public:
  explicit Acc(snd_config c = Config(), snd::mock::NullDeviceConfig dc = snd::mock::NullDeviceConfig{})
      : apitest::Rig(c, dc) {}

  // Loads both banks (or only Main) and waits for LOADED in a bounded number of periods.
  bool Load(bool withProfiles = true) {
    const Banks& b = BuiltBanks();
    if (!b.ok) return false;
    fs.AddFile("Main.sndb", b.main);
    fs.AddFile("Profiles.sndb", b.profiles);
    main = snd_load_bank_async(sys, "Main.sndb");
    if (withProfiles) profiles = snd_load_bank_async(sys, "Profiles.sndb");
    return StepUntil(
        [&] {
          return snd_get_bank_state(sys, main) == SND_BANK_STATE_LOADED &&
                 (!withProfiles || snd_get_bank_state(sys, profiles) == SND_BANK_STATE_LOADED);
        },
        "banks loaded");
  }

  // One period whose rendered block is known (as api_output_profile_test's ExactStep): the ring is full
  // before snd_update, what the update publishes applies at the first block rendered after the pump.
  bool ExactStep() {
    if (!WaitRefill()) return false;
    snd_update(sys);
    device.Pump(1);
    return WaitRefill();
  }

  bool StepUntil(const std::function<bool()>& done, const char* what, std::uint32_t max = kMaxPeriods) {
    for (std::uint32_t i = 0; i < max; ++i) {
      if (done()) return true;
      Step(1);
    }
    if (done()) return true;
    const snd_output_profile_state s = State();
    SND_CHECK_MSG(false,
                  "%s: not observed within %u periods (mode %u source %u profile 0x%08x snapshot 0x%08x kind %u "
                  "spatial %u stage %u flags 0x%x; refill timeouts so far %u)",
                  what, max, s.mode, s.source, s.profile, s.snapshot, s.device_kind, s.spatial_effective, s.stage,
                  s.flags, refillTimeouts);
    return false;
  }

  snd_output_profile_state State() const {
    snd_output_profile_state s = snd::MakeOutputProfileState();
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &s), SND_OK);
    return s;
  }
  snd_output_device_info Info() const {
    snd_output_device_info i = snd::MakeOutputDeviceInfo();
    SND_CHECK_EQ(snd_get_output_device_info(sys, &i), SND_OK);
    return i;
  }
  snd_binaural_info Bin() const {
    snd_binaural_info b = snd::MakeBinauralInfo();
    SND_CHECK_EQ(snd_get_binaural_info(sys, &b), SND_OK);
    return b;
  }
  snd_result Report(std::uint32_t kind, std::uint32_t mask, std::uint32_t transport = 0u, double latency = -1.0,
                    const char* name = "") {
    snd_output_device_report r;
    snd_output_device_report_init(&r);
    r.kind = kind;
    r.transport = transport;
    r.speaker_mask = mask;
    r.output_latency_seconds = latency;
    std::snprintf(r.name, sizeof r.name, "%s", name);
    return snd_report_output_device(sys, &r);
  }
  snd_playback_handle PlayTone() {
    const snd_playback_handle h = snd_play(sys, snd_hash_id("Tone"), snd_emitter_handle{0}, nullptr);
    SND_CHECK(h.value != 0u);
    return h;
  }
  void Listener() {
    const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 0}, 1.0f, 1u};
    SND_CHECK_EQ(snd_set_listener(sys, 0, &l), SND_OK);
  }
  snd_playback_handle PlayShotAt(float x, float y, float z) {
    const snd_emitter_handle e = snd_create_emitter(sys);
    SND_CHECK(e.value != 0u);
    const snd_vec3 p{x, y, z}, f{0, 0, 1}, v{0, 0, 0};
    SND_CHECK_EQ(snd_set_transform(sys, e, &p, &f, &v), SND_OK);
    const snd_playback_handle h = snd_play(sys, snd_hash_id("Shot3d"), e, nullptr);
    SND_CHECK(h.value != 0u);
    return h;
  }

  snd_bank_handle main{}, profiles{};
};

bool Has(const snd_output_profile_state& s, std::uint32_t flag) { return (s.flags & flag) != 0u; }

// --- measurements on the capture -------------------------------------------------------------------------------

// Amplitude of the tone in channel c over block b of the capture (frames [b * 256, (b + 1) * 256)): least-squares
// fit of a sin + b cos at the tone's frequency, exact for a constant gain at any phase. Reported as the RMS of that
// sine (amplitude / sqrt 2), so 0 dB = the tone at its authored level.
double BlockRms(const std::vector<float>& x, std::uint32_t channels, std::uint32_t c, std::size_t b) {
  const double w = 6.283185307179586 * kToneHz / kRate;
  double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0;
  for (std::size_t n = b * kBlock; n < (b + 1) * kBlock; ++n) {
    const double sn = std::sin(w * static_cast<double>(n)), cn = std::cos(w * static_cast<double>(n));
    const double v = x[n * channels + c];
    ss += sn * sn;
    cc += cn * cn;
    sc += sn * cn;
    xs += v * sn;
    xc += v * cn;
  }
  const double det = ss * cc - sc * sc;
  const double a = (xs * cc - xc * sc) / det, bb = (xc * ss - xs * sc) / det;
  return std::sqrt(a * a + bb * bb) / std::sqrt(2.0);
}

double Db(double ratio) { return 20.0 * std::log10(ratio); }

// The tone's largest sample-to-sample step on the stereo master: amp * centre pan * 2 sin(pi f / fs).
double ToneMaxStep() { return kToneAmp * 0.70710678 * 2.0 * std::sin(3.141592653589793 * kToneHz / kRate); }

struct Ramp {
  bool found = false;
  std::size_t first = 0, last = 0;  // first and last block strictly between the two levels
  double slopeDbPerBlock = 0;       // least-squares fit over the inner blocks (first, last)
  double maxResidualDb = 0;         // largest distance of a block from the fitted line
  double ms() const { return found ? static_cast<double>(last - first + 1) * 1000.0 * kBlock / kRate : 0.0; }
};

// Finds the ramp of channel 0 from `fromDb` to `toDb` (relative to `refRms`) in blocks [b0, b1): the blocks whose
// level lies strictly between the two (0.02 dB margin), the straight line through them and the worst residual.
Ramp FindRamp(const std::vector<float>& x, std::size_t b0, std::size_t b1, double refRms, double fromDb, double toDb) {
  Ramp r;
  const double lo = std::min(fromDb, toDb) + 0.02, hi = std::max(fromDb, toDb) - 0.02;
  std::vector<double> lv;
  for (std::size_t b = b0; b < b1; ++b) {
    const double l = Db(BlockRms(x, 2, 0, b) / refRms);
    if (l > lo && l < hi) {
      if (!r.found) r.first = b;
      r.found = true;
      r.last = b;
    }
  }
  if (!r.found) return r;
  // The line is fitted through the inner blocks: the first and the last may hold the start / end of the ramp.
  if (r.last < r.first + 3u) return r;
  const std::size_t n = r.last - r.first - 1u;
  double sx = 0, sy = 0, sxx = 0, sxy = 0;
  for (std::size_t k = 0; k < n; ++k) {
    const double y = Db(BlockRms(x, 2, 0, r.first + 1u + k) / refRms);
    lv.push_back(y);
    sx += static_cast<double>(k);
    sy += y;
    sxx += static_cast<double>(k) * static_cast<double>(k);
    sxy += static_cast<double>(k) * y;
  }
  const double dn = static_cast<double>(n);
  const double den = dn * sxx - sx * sx;
  r.slopeDbPerBlock = den != 0.0 ? (dn * sxy - sx * sy) / den : 0.0;
  const double icept = (sy - r.slopeDbPerBlock * sx) / dn;
  for (std::size_t k = 0; k < n; ++k) {
    r.maxResidualDb = std::max(r.maxResidualDb, std::fabs(lv[k] - (icept + r.slopeDbPerBlock * static_cast<double>(k))));
  }
  return r;
}

// Largest |x[n] - x[n-1]| over both channels of a stereo capture in frames [from, to).
double MaxStep(const std::vector<float>& x, std::size_t from, std::size_t to) {
  double m = 0;
  for (std::size_t n = std::max<std::size_t>(from, 1); n < to; ++n) {
    for (std::size_t c = 0; c < 2; ++c) m = std::max(m, std::fabs(static_cast<double>(x[n * 2 + c]) - x[(n - 1) * 2 + c]));
  }
  return m;
}

// Number of blocks in [b0, b1) whose two channels are all zero (a dropout).
std::size_t SilentBlocks(const std::vector<float>& x, std::size_t b0, std::size_t b1) {
  std::size_t n = 0;
  for (std::size_t b = b0; b < b1; ++b) {
    bool any = false;
    for (std::size_t f = b * kBlock; f < (b + 1) * kBlock && !any; ++f) any = x[f * 2] != 0.0f || x[f * 2 + 1] != 0.0f;
    n += any ? 0u : 1u;
  }
  return n;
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

// Mean RMS of channel 0 over the `n` blocks ending at block `end` (exclusive).
double MeanRms(const std::vector<float>& x, std::size_t end, std::size_t n) {
  double s = 0;
  for (std::size_t b = end - n; b < end; ++b) s += BlockRms(x, 2, 0, b);
  return s / static_cast<double>(n);
}

}  // namespace

// Headphones reported -> one device callback -> the bank profile "Headphones" (snapshot HeadphoneMix, binaural):
// the Music tone falls 0 -> -12 dB along a straight line in dB over the row's 200 ms, without a click or a
// dropout. Speakers reported -> the built-in again, back to 0 dB over the default 250 ms.
SND_TEST(Acceptance, DeviceChangeNotifiesAndSwitchesBankProfile) {
  Acc r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
  DeviceCalls dc;
  SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDevice, &dc), SND_OK);
  r.PlayTone();
  r.Step(60);
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK(dc.calls.empty());  // the state at snd_create is not delivered
  const std::size_t reportBlock = r.Frames() / kBlock;

  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, 0u, -1.0, "Acceptance Phones"), SND_OK);
  r.Step(1);
  SND_REQUIRE_EQ(dc.calls.size(), 1u);
  SND_CHECK_EQ(dc.calls[0].kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(dc.calls[0].speaker_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(dc.calls[0].source, SND_DEVICE_INFO_SOURCE_HOST);
  SND_CHECK_EQ(std::strcmp(dc.calls[0].name, "Acceptance Phones"), 0);
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state x = r.State();
        return x.source == SND_OUTPUT_PROFILE_SOURCE_BANK && !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "bank profile Headphones settled"));
  s = r.State();
  SND_CHECK_EQ(s.profile, snd_hash_id("Headphones"));
  SND_CHECK_EQ(s.snapshot, snd_hash_id("HeadphoneMix"));
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING));
  SND_CHECK_NEAR(static_cast<double>(s.transition_seconds), 0.2, 1e-6);
  r.Step(100);  // the capture trails the rendered blocks by the render-ahead: well past the ramp
  SND_CHECK_EQ(dc.calls.size(), 1u);  // nothing else changed
  const std::size_t speakerBlock = r.Frames() / kBlock;

  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3u), SND_OK);
  r.Step(1);
  SND_REQUIRE_EQ(dc.calls.size(), 2u);
  SND_CHECK_EQ(dc.calls[1].kind, SND_DEVICE_KIND_SPEAKERS);
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state x = r.State();
        return x.device_kind == SND_DEVICE_KIND_SPEAKERS && !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "built-in for speakers settled"));
  s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_NEAR(static_cast<double>(s.transition_seconds), 0.25, 1e-6);
  r.Step(120);
  SND_CHECK_EQ(r.refillTimeouts, 0u);

  const std::vector<float>& x = r.device.Captured();
  const std::size_t endBlock = r.Frames() / kBlock;
  SND_REQUIRE(reportBlock > 40u && endBlock > speakerBlock + 100u);
  const double ref = MeanRms(x, reportBlock, 30);
  SND_CHECK_NEAR(ref, kToneAmp * 0.70710678 / std::sqrt(2.0), 1e-3);  // the tone at 0 dB, centre pan
  // Down: 0 -> -12 dB in 200 ms = 37.5 blocks, -0.32 dB per block, a straight line in dB.
  const Ramp down = FindRamp(x, reportBlock, speakerBlock, ref, 0.0, -12.0);
  SND_REQUIRE(down.found);
  const double headLevel = Db(MeanRms(x, speakerBlock, 20) / ref);
  // Up: -12 -> 0 dB in 250 ms = 46.875 blocks, +0.256 dB per block.
  const Ramp up = FindRamp(x, speakerBlock, endBlock, ref, -12.0, 0.0);
  SND_REQUIRE(up.found);
  const double endLevel = Db(MeanRms(x, endBlock, 20) / ref);
  const double maxStep = MaxStep(x, reportBlock * kBlock, endBlock * kBlock);
  const std::size_t silent = SilentBlocks(x, reportBlock, endBlock);
  std::printf("acceptance: down ramp %zu blocks (%.2f ms) slope %.4f dB/block residual %.4f dB; settled %.4f dB\n",
              down.last - down.first + 1, down.ms(), down.slopeDbPerBlock, down.maxResidualDb, headLevel);
  std::printf("acceptance: up ramp %zu blocks (%.2f ms) slope %.4f dB/block residual %.4f dB; settled %.4f dB\n",
              up.last - up.first + 1, up.ms(), up.slopeDbPerBlock, up.maxResidualDb, endLevel);
  std::printf("acceptance: largest sample step %.6f, tone's own largest step %.6f (ratio %.4f); silent blocks %zu\n",
              maxStep, ToneMaxStep(), maxStep / ToneMaxStep(), silent);
  SND_CHECK_NEAR(headLevel, -12.0, 0.05);
  SND_CHECK_NEAR(endLevel, 0.0, 0.05);
  // 200 ms +- 1 block, 250 ms +- 1 block (the ramp may start or end inside a block).
  SND_CHECK(std::fabs(down.ms() - 200.0) <= 1000.0 * kBlock / kRate + 1e-9);
  SND_CHECK(std::fabs(up.ms() - 250.0) <= 1000.0 * kBlock / kRate + 1e-9);
  SND_CHECK_NEAR(down.slopeDbPerBlock, -12.0 / 37.5, 0.02 * 12.0 / 37.5);
  SND_CHECK_NEAR(up.slopeDbPerBlock, 12.0 / 46.875, 0.02 * 12.0 / 46.875);
  // Straight in dB: a ramp linear in gain (0.25 .. 1) would leave the line by more than 1 dB.
  SND_CHECK(down.maxResidualDb < 0.1);
  SND_CHECK(up.maxResidualDb < 0.1);
  SND_CHECK(maxStep <= 1.5 * ToneMaxStep());
  SND_CHECK_EQ(silent, 0u);
}

// After every change, the query returns exactly the struct the callback received.
SND_TEST(Acceptance, QueryMatchesCallback) {
  Acc r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
  DeviceCalls dc;
  SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnDevice, &dc), SND_OK);
  struct Change {
    std::uint32_t kind, mask, transport;
    double latency;
    const char* name;
  };
  const Change changes[] = {
      {SND_DEVICE_KIND_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_ANALOG, -1.0, "Phones"},
      {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_BLUETOOTH, 0.18, "BT"},
      {SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI, 0.05, "TV"},
      {SND_DEVICE_KIND_UNKNOWN, 0u, 0u, -1.0, ""},
  };
  std::size_t expected = 0;
  for (const Change& c : changes) {
    SND_REQUIRE_EQ(r.Report(c.kind, c.mask, c.transport, c.latency, c.name), SND_OK);
    ++expected;
    SND_REQUIRE(r.StepUntil([&] { return dc.calls.size() >= expected; }, "device callback"));
    SND_REQUIRE_EQ(dc.calls.size(), expected);
    const snd_output_device_info q = r.Info();
    const snd_output_device_info& cb = dc.calls.back();
    SND_CHECK_MSG(std::memcmp(&q, &cb, sizeof q) == 0, "change %zu: query differs from the callback", expected);
    SND_CHECK_EQ(cb.kind, c.kind);
    SND_CHECK_EQ(cb.transport, c.transport);
    SND_CHECK_EQ(cb.speaker_mask, c.mask);
    SND_CHECK_EQ(std::strcmp(cb.name, c.name), 0);
    SND_CHECK_EQ(cb.change_count, static_cast<std::uint32_t>(expected));
  }
}

// Mode OFF: neutral; a headphones report changes the device info but not the mix; AUTO again: the bank profile.
SND_TEST(Acceptance, AutoCanBeStopped) {
  Acc r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
  r.PlayTone();
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().mode == SND_OUTPUT_PROFILE_OFF; }, "mode OFF"));
  r.Step(60);
  const std::size_t before = r.Frames() / kBlock;
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.Info().kind == SND_DEVICE_KIND_HEADPHONES; }, "device info headphones"));
  r.Step(120);
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(r.Bin().requested, 0u);
  const std::vector<float>& x = r.device.Captured();
  const std::size_t end = r.Frames() / kBlock;
  const double ref = MeanRms(x, before, 30);
  for (std::size_t b = before; b < end; ++b) {
    SND_CHECK_MSG(std::fabs(Db(BlockRms(x, 2, 0, b) / ref)) < 0.01, "mode OFF: block %zu moved the mix", b);
  }
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state x2 = r.State();
        return x2.source == SND_OUTPUT_PROFILE_SOURCE_BANK && !Has(x2, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "AUTO picks the bank profile"));
  s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.profile, snd_hash_id("Headphones"));
  SND_CHECK_EQ(s.snapshot, snd_hash_id("HeadphoneMix"));
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
}

// Manual choice on an unknown device: the bank profile by id, then the built-in of a kind (compact speaker
// stage), then AUTO again: neutral for the unknown device.
SND_TEST(Acceptance, ManualChoice) {
  Acc r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
  r.Step(8);
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, snd_hash_id("Headphones")), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == snd_hash_id("Headphones"); }, "manual Headphones"));
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.snapshot, snd_hash_id("HeadphoneMix"));
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND));

  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }, "manual kind"));
  s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.snapshot, 0u);

  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().mode == SND_OUTPUT_PROFILE_AUTO; }, "AUTO again"));
  s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.profile, 0u);
}

// Headphones: a 3D one-shot at the listener's right reaches the right ear first (ITD), on the per-voice path.
SND_TEST(Acceptance, BinauralOnHeadphones) {
  Acc r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
  r.Listener();
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u), SND_OK);
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state s = r.State();
        return s.spatial_effective == SND_SPATIAL_MODE_BINAURAL && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "binaural"));
  r.Step(60);  // the switch has left the capture too
  const std::size_t start = r.Frames();
  r.PlayShotAt(2.0f, 0.0f, 0.0f);  // 90 degrees to the right
  std::uint32_t peakBinaural = 0;
  for (int i = 0; i < 60; ++i) {
    r.Step(1);
    const snd_binaural_info b = r.Bin();
    peakBinaural = std::max(peakBinaural, b.voices_binaural);
  }
  const snd_binaural_info b = r.Bin();
  SND_CHECK_EQ(b.path, SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(b.requested, 1u);
  SND_CHECK(peakBinaural >= 1u);
  const std::size_t end = r.Frames();
  SND_REQUIRE(end > start + 40u * kBlock);
  const int lag = LeftLag(r.device.Captured(), start, end, 60);
  std::printf("acceptance: binaural lag of the left ear %d frames (%.3f ms)\n", lag, 1000.0 * lag / kRate);
  SND_CHECK(1000.0 * lag / kRate > 0.3);  // R leads L by more than 0.3 ms
}

// Bluetooth headphones over Bluetooth with 0.18 s reported: the bank row BtLate (device + 40 ms); the state's
// timing latency and snd_timing.audible_delay_seconds of a beat move by exactly the change of that latency.
namespace {
struct BeatLog {
  std::vector<double> delay;
  std::vector<std::uint64_t> clock;
};
void SND_CALL OnBeatLog(void* u, snd_transport_handle, const snd_musical_time*, const snd_timing* t) {
  auto* l = static_cast<BeatLog*>(u);
  l->delay.push_back(t->audible_delay_seconds);
  l->clock.push_back(t->clock_sample);
}
}  // namespace

SND_TEST(Acceptance, BluetoothLatencyPolicy) {
  Acc r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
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
  // Residual of each beat drained in an update during which no block rendered: delay minus the distance of the
  // beat from the newest rendered frame = the latency term plus a constant.
  std::vector<double> residual;
  std::vector<int> phase;
  // false at the first refill that does not come within the rig's bound (20 s): the case ends there.
  auto run = [&](int periods, int ph) -> bool {
    for (int i = 0; i < periods; ++i) {
      if (!r.WaitRefill()) return false;
      const std::uint64_t b0 = r.Driver()->Stats().core.blocksRendered;
      const std::size_t n0 = log.delay.size();
      snd_update(r.sys);
      const std::uint64_t b1 = r.Driver()->Stats().core.blocksRendered;
      for (std::size_t k = n0; k < log.delay.size(); ++k) {
        if (b0 != b1) continue;
        residual.push_back(log.delay[k] -
                           (static_cast<double>(log.clock[k]) - static_cast<double>(b1 * kBlock)) / kRate);
        phase.push_back(ph);
      }
      r.device.Pump(1);
    }
    return true;
  };
  SND_REQUIRE(run(150, 0));
  const snd_output_profile_state s0 = r.State();
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_BLUETOOTH, 0.18), SND_OK);
  for (std::uint32_t i = 0; i < kMaxPeriods && r.State().profile != snd_hash_id("BtLate"); ++i) SND_REQUIRE(run(1, 1));
  SND_REQUIRE(run(150, 2));
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, snd_hash_id("BtLate"));
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_BLUETOOTH);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_EQ(s.device_latency_seconds, 0.18);
  SND_CHECK_NEAR(s.latency_offset_seconds, 0.04, 1e-7);  // 40 ms carried as a float in the row
  SND_CHECK_EQ(s.timing_latency_seconds, s.device_latency_seconds + s.latency_offset_seconds);
  SND_CHECK_NEAR(s.timing_latency_seconds, 0.18 + 0.04, 1e-7);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);  // "inherit": the built-in of Bluetooth headphones
  SND_CHECK_EQ(r.Info().output_latency_seconds, 0.18);
  std::size_t before = 0, after = 0;
  double ref0 = 0, ref2 = 0;
  for (std::size_t k = 0; k < residual.size(); ++k) {
    if (phase[k] == 0) {
      if (before++ == 0) ref0 = residual[k];
      SND_CHECK_NEAR(residual[k], ref0, 1e-9);
    } else if (phase[k] == 2) {
      if (after++ == 0) ref2 = residual[k];
      SND_CHECK_NEAR(residual[k], ref2, 1e-9);
    }
  }
  SND_CHECK(before >= 5u);
  SND_CHECK(after >= 5u);
  std::printf("acceptance: audible delay moved by %.9f s (timing latency %.9f -> %.9f)\n", ref2 - ref0,
              s0.timing_latency_seconds, s.timing_latency_seconds);
  SND_CHECK_NEAR(ref2 - ref0, s.timing_latency_seconds - s0.timing_latency_seconds, 1e-9);
}

// Unloading the profile bank while "Headphones" is active: the built-in for headphones (binaural stays), the
// snapshot row goes at once (the documented immediate removal: a level step, measured and printed), no dropout.
SND_TEST(Acceptance, BankUnloadFallsBack) {
  Acc r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
  const snd_playback_handle tone = r.PlayTone();
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u), SND_OK);
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state s = r.State();
        return s.source == SND_OUTPUT_PROFILE_SOURCE_BANK && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "Headphones active"));
  r.Step(100);
  const std::size_t unloadBlock = r.Frames() / kBlock;
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, r.profiles, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return snd_get_bank_state(r.sys, r.profiles) == SND_BANK_STATE_UNLOADED; },
                          "profile bank unloaded"));
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state s = r.State();
        return s.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "built-in after the unload"));
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  r.Step(120);
  SND_CHECK_EQ(snd_get_playback_state(r.sys, tone), SND_PLAYBACK_STATE_PLAYING);  // the tone's bank stays
  const std::vector<float>& x = r.device.Captured();
  const std::size_t end = r.Frames() / kBlock;
  const double before = MeanRms(x, unloadBlock, 20);
  const double after = MeanRms(x, end, 20);
  // Largest block-to-block level change after the unload, and the largest sample step.
  double worstBlockDb = 0;
  for (std::size_t b = unloadBlock + 1; b < end; ++b) {
    worstBlockDb = std::max(worstBlockDb, std::fabs(Db(BlockRms(x, 2, 0, b) / BlockRms(x, 2, 0, b - 1))));
  }
  const double maxStep = MaxStep(x, unloadBlock * kBlock, end * kBlock);
  std::printf("acceptance: unload: level %.4f dB -> %.4f dB (re 0 dB tone), largest block-to-block change %.4f dB, "
              "largest sample step %.6f (tone's own %.6f)\n",
              Db(before / (kToneAmp * 0.70710678 / std::sqrt(2.0))), Db(after / (kToneAmp * 0.70710678 / std::sqrt(2.0))),
              worstBlockDb, maxStep, ToneMaxStep());
  SND_CHECK_NEAR(Db(after / before), 12.0, 0.1);  // the snapshot's -12 dB is gone
  SND_CHECK_EQ(SilentBlocks(x, unloadBlock, end), 0u);
}

// A game built against the header before 1.3: the same reports change nothing audible.
namespace {
std::vector<float> OldConfigRun(bool report) {
  snd_config c = Config();
  c.struct_size = static_cast<std::uint32_t>(snd::compose::kConfigSizePre13);
  Acc r(c);
  if (r.created != SND_OK || !r.Load()) return {};
  r.Listener();
  r.PlayTone();
  r.PlayShotAt(2.0f, 0.0f, 1.0f);
  std::vector<float> out;
  for (int i = 0; i < 200; ++i) {
    if (report && i == 20) r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u);
    if (report && i == 90) r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0x3u);
    if (report && i == 150) r.Report(SND_DEVICE_KIND_HDMI, 0x3Fu);
    if (!r.ExactStep()) return {};
  }
  if (report) {
    SND_CHECK_EQ(r.Info().kind, SND_DEVICE_KIND_HDMI);  // the reports did arrive
    SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_OFF);
    SND_CHECK_EQ(r.Bin().capacity, 0u);
  }
  // From the first non-zero frame: the runs may differ in how many blocks the bank load took.
  const std::vector<float>& x = r.device.Captured();
  std::size_t first = 0;
  while (first < x.size() && x[first] == 0.0f) ++first;
  first -= first % 2u;
  out.assign(x.begin() + static_cast<std::ptrdiff_t>(first), x.end());
  return out;
}
}  // namespace

SND_TEST(Acceptance, OldConfigIsUntouched) {
  const std::vector<float> quiet = OldConfigRun(false);
  const std::vector<float> reported = OldConfigRun(true);
  SND_REQUIRE(quiet.size() > 150u * kBlock * 2u);
  const std::size_t n = std::min(quiet.size(), reported.size());
  SND_REQUIRE(n > 150u * kBlock * 2u);
  SND_CHECK_MSG(std::memcmp(quiet.data(), reported.data(), n * sizeof(float)) == 0,
                "a pre-1.3 config changed the sound after device reports");
}

// The README recipe: default create (2-channel render) on a 5.1 device -> SURROUND_FALLBACK; re-created with
// output_channels = 6 -> SURROUND_ACTIVE and a source behind the listener sounds in the back channels.
namespace {
struct SurroundRun {
  bool ok = false;
  snd_output_device_info info{};
  snd_output_profile_state state{};
  std::vector<double> energy;
};
SurroundRun RunSurround(std::uint32_t outputChannels) {
  SurroundRun out;
  snd_config c = Config();
  c.output_channels = outputChannels;  // 0 = the default stereo render
  Acc r(c);  // the mock opens with the channels compose asks for
  if (r.created != SND_OK || !r.Load()) return out;
  r.Listener();
  SND_CHECK_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3Fu), SND_OK);
  if (!r.StepUntil(
          [&] {
            const snd_output_profile_state s = r.State();
            return s.device_layout == SND_SPEAKER_LAYOUT_SURROUND_5 && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
          },
          "5.1 layout")) {
    return out;
  }
  r.PlayShotAt(0.0f, 0.0f, -2.0f);  // behind the listener
  r.Step(60);
  out.info = r.Info();
  out.state = r.State();
  const std::uint32_t ch = r.device.Channels();
  const std::vector<float>& x = r.device.Captured();
  const std::size_t end = r.Frames();
  out.energy.assign(ch, 0.0);
  for (std::size_t n = end - 40u * kBlock; n < end; ++n) {
    for (std::uint32_t k = 0; k < ch; ++k) out.energy[k] += static_cast<double>(x[n * ch + k]) * x[n * ch + k];
  }
  out.ok = true;
  return out;
}
}  // namespace

SND_TEST(Acceptance, SurroundNeedsAWideRender) {
  const SurroundRun stereo = RunSurround(0u);
  SND_REQUIRE(stereo.ok);
  SND_CHECK_EQ(stereo.info.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(stereo.info.render_channels, 2u);
  SND_CHECK(Has(stereo.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK));
  SND_CHECK(!Has(stereo.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE));
  SND_REQUIRE_EQ(stereo.energy.size(), 2u);

  const SurroundRun six = RunSurround(6u);
  SND_REQUIRE(six.ok);
  SND_CHECK_EQ(six.info.render_channels, 6u);
  SND_CHECK_EQ(six.info.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK(Has(six.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE));
  SND_CHECK(!Has(six.state, SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK));
  SND_REQUIRE_EQ(six.energy.size(), 6u);
  std::printf("acceptance: 6-channel render, source behind: energy FL %.4f FR %.4f BL %.4f BR %.4f\n", six.energy[0],
              six.energy[1], six.energy[4], six.energy[5]);
  SND_CHECK(six.energy[4] > six.energy[0] && six.energy[5] > six.energy[1]);
  SND_CHECK(six.energy[4] + six.energy[5] > 0.0);
}

// The first scenario, recorded through the live link of the snd_create system (a loopback client on its
// server, livelink-protocol.md §7) and replayed in a fresh core System built from the recorded
// configuration (ApplyRecordedOutputConfig, D-239): every replayed block equals the block the recorded run
// rendered at the same block number, through both switches. The recorded system runs with a non-default
// output_profile_transition_ms (120 ms), which the built-in switch back to the speakers uses, so a replay
// built from the default configuration renders other audio.
namespace {
namespace ll = snd::livelink;

constexpr float kRecordedTransitionMs = 120.0f;

// A core System with the composition root's parts (api/compose/compose.cpp), no output device and no live
// link: the test renders it block by block.
class ReplayHost {
 public:
  ~ReplayHost() { Destroy(); }
  bool Create(const snd_config& c, ll::Replayer* replayer) {
    snd::IAllocator& a = snd::base::DefaultAllocator();
    cfg_ = c;
    cfg_.livelink.enabled = 0;
    snd::jobs::WorkerPoolConfig wc;
    wc.workers = cfg_.jobs.normal_workers == 0u ? 1u : cfg_.jobs.normal_workers;
    wc.threadName = "snd-replay-worker";
    if (!workers_.Init(a, wc)) return false;
    workersStarted_ = true;
    if (codecs_.Init(nullptr, 0) != snd::codec::RegistryStatus::Ok) return false;
    if (!streamPool_.Init(a, cfg_.memory.stream_pool_bytes, cfg_.memory.stream_chunk_bytes, cfg_.max_streams)) return false;
    if (!io_.Init(a, fs, streamPool_, snd::io::MakeIoSchedulerConfig(cfg_))) return false;
    ioInit_ = true;
    if (!io_.Start()) return false;
    ioStarted_ = true;
    if (!kinds_.Init(a, &io_, &streamPool_, cfg_.max_voice_channels, cfg_.max_banks)) return false;
    snd::core::CoreDesc d;
    d.config = &cfg_;
    d.allocator = &a;
    d.sources = kinds_.Kinds();
    d.music = &music_;
    d.jobs = &workers_;
    d.bankScheduler = &io_;
    d.bankUnregistered = &snd::compose::SourceKinds::BankUnregistered;
    d.bankUser = kinds_.BankUser();
    d.findCodec = &snd::codec::CodecRegistry::FindForSource;
    d.codecUser = &codecs_;
    d.rtWorkerRealtimePriority = false;
    d.limits.maxBuses = cfg_.max_buses;
    d.limits.maxCategories = cfg_.max_categories;
    d.limits.maxSnapshots = cfg_.max_snapshots;
    d.limits.maxLimitGroups = cfg_.max_limit_groups;
    d.limits.maxParamDefs = cfg_.max_param_defs;
    d.limits.maxDuckRules = cfg_.max_duck_rules;
    replayer->Install(&d);
    if (snd::core::System::Create(d, &sys) != SND_OK) return false;
    replayer->Bind(sys);
    block_.assign(std::size_t{cfg_.block_size == 0u ? 256u : cfg_.block_size} * 2u, 0.0f);
    return true;
  }
  const std::vector<float>& Step() {
    sys->Update();
    sys->RenderBlock(block_.data());
    ++rendered;
    return block_;
  }
  // Loads a bank: polls the owner side and renders one block per 20 polls (the bank registers at a block
  // boundary), so loading costs few blocks; at most 20 * kMaxPeriods polls of about 1 ms.
  bool Load(const char* path) {
    const snd_bank_handle h = sys->LoadBankAsync(path);
    if (h.value == 0u) return false;
    for (std::uint32_t i = 0; i < 20u * kMaxPeriods; ++i) {
      sys->Update();
      const snd_bank_state st = sys->GetBankState(h);
      if (st == SND_BANK_STATE_LOADED) return true;
      if (st == SND_BANK_STATE_FAILED) return false;
      if (i % 20u == 19u) {
        Step();
      } else {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
      }
    }
    return false;
  }
  void Destroy() {
    if (ioStarted_) io_.Shutdown();
    ioStarted_ = false;
    if (workersStarted_) workers_.Shutdown();
    workersStarted_ = false;
    if (sys != nullptr) snd::core::System::Destroy(sys);
    sys = nullptr;
    kinds_.Destroy();
    if (ioInit_) io_.Destroy();
    ioInit_ = false;
    streamPool_.Destroy();
  }

  snd::mock::MemoryFileSystem fs;
  snd::core::System* sys = nullptr;
  std::uint64_t rendered = 0;

 private:
  snd_config cfg_{};
  snd::jobs::WorkerPool workers_;
  snd::codec::CodecRegistry codecs_;
  snd::io::StreamPool streamPool_;
  snd::io::IoScheduler io_;
  snd::compose::SourceKinds kinds_;
  snd::music::MusicSystem music_;
  std::vector<float> block_;
  bool workersStarted_ = false, ioInit_ = false, ioStarted_ = false;
};

struct ClientGuard {
  ll::Client* c = nullptr;
  ~ClientGuard() {
    if (c != nullptr) {
      c->Stop();
      ll::Client::Destroy(c);
    }
  }
};

struct ReplayerGuard {
  ll::Replayer* r = nullptr;
  ~ReplayerGuard() { ll::Replayer::Destroy(r); }
};
}  // namespace

SND_TEST(Acceptance, Replay) {
  snd_config c = Config();
  c.livelink.enabled = 1;
  c.livelink.port = 0;  // any free port
  c.output_profile_transition_ms = kRecordedTransitionMs;  // not the default: the replay must take it from the record
  Acc r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.Load());
  const snd::compose::Parts parts = snd::compose::PartsOf(r.sys);
  SND_REQUIRE(parts.server != nullptr && parts.live != nullptr);

  // Record: loopback client, StartRecording, wait until the runtime records before anything is played.
  ll::ClientDesc cd;
  cd.port = parts.server->Port();
  cd.autoReconnect = false;
  ClientGuard client;
  SND_REQUIRE_EQ(ll::Client::Create(cd, &client.c), SND_OK);
  SND_REQUIRE_EQ(client.c->Start(), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return client.c->State() == ll::ClientState::Ready; }, "live link client ready"));
  // The replay host loads the banks before the first recorded block: leave it room (block numbers kept).
  SND_REQUIRE(r.StepUntil([&] { return r.Frames() / kBlock >= 600u; }, "600 blocks before the recording"));
  const std::uint32_t startSeq = client.c->StartRecording(true);
  SND_REQUIRE(startSeq != 0u);
  std::int32_t ack = -1;
  SND_REQUIRE(r.StepUntil([&] { return client.c->TakeAck(startSeq, &ack); }, "StartRecording acknowledged"));
  SND_REQUIRE_EQ(ack, SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return parts.live->Recording(); }, "the runtime records"));

  r.PlayTone();
  r.Step(30);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u), SND_OK);
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state x = r.State();
        return x.source == SND_OUTPUT_PROFILE_SOURCE_BANK && !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "recorded run: bank profile Headphones settled"));
  r.Step(20);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, 0x3u), SND_OK);
  SND_REQUIRE(r.StepUntil(
      [&] {
        const snd_output_profile_state x = r.State();
        return x.device_kind == SND_DEVICE_KIND_SPEAKERS && !Has(x, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
      },
      "recorded run: built-in for speakers settled"));
  SND_CHECK_NEAR(static_cast<double>(r.State().transition_seconds), kRecordedTransitionMs / 1000.0, 1e-6);
  r.Step(20);
  const std::uint32_t stopSeq = client.c->StopRecording(true);
  SND_REQUIRE(stopSeq != 0u);
  SND_REQUIRE(r.StepUntil([&] { return client.c->TakeAck(stopSeq, &ack); }, "StopRecording acknowledged"));
  SND_REQUIRE_EQ(ack, SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return !parts.live->Recording(); }, "the runtime stopped recording"));
  std::uint64_t last = 0;
  SND_REQUIRE(r.StepUntil(
      [&] {
        const std::uint64_t n = client.c->RecordingBytes();
        const bool stable = n != 0u && n == last && parts.server->Stats().recordBytes == n;
        last = n;
        return stable;
      },
      "all recorded bytes at the client"));
  std::vector<std::uint8_t> rec(static_cast<std::size_t>(client.c->RecordingBytes()));
  bool truncated = true;
  client.c->CopyRecording(rec.data(), rec.size(), &truncated);
  SND_REQUIRE(!truncated);
  SND_CHECK_EQ(parts.server->Stats().recordsDropped, 0u);

  // Replay configuration: the recorded system's, with the four create-time values of the Output record.
  snd_config rc = Config();
  ll::ReplayDesc rd;
  rd.config = &rc;
  rd.allocator = &snd::base::DefaultAllocator();
  rd.record = rec.data();
  rd.bytes = rec.size();
  ReplayerGuard probe;
  SND_REQUIRE_EQ(ll::Replayer::Create(rd, &probe.r), SND_OK);
  const ll::ReplayInfo pi = probe.r->Info();
  SND_REQUIRE(pi.haveOutput);
  ll::ApplyRecordedOutputConfig(&pi.output, &rc);
  SND_CHECK_EQ(rc.output_profile_transition_ms, kRecordedTransitionMs);
  ReplayerGuard rep;
  SND_REQUIRE_EQ(ll::Replayer::Create(rd, &rep.r), SND_OK);
  const ll::ReplayInfo info = rep.r->Info();
  SND_CHECK_EQ(info.skippedCommands, 0u);
  SND_CHECK_EQ(info.invalidCommands, 0u);

  // The recorded run keeps rendering until its capture covers the replayed blocks and 150 blocks more.
  const std::uint64_t extra = 150;
  const std::uint64_t needBlock = info.firstBlock + (rep.r->Blocks() - info.leadBlocks) + extra;
  SND_REQUIRE(r.StepUntil([&] { return r.Frames() / kBlock >= needBlock; }, "capture covers the replayed blocks"));

  ReplayHost host;
  const Banks& b = BuiltBanks();
  host.fs.AddFile("Main.sndb", b.main);
  host.fs.AddFile("Profiles.sndb", b.profiles);
  SND_REQUIRE(host.Create(rc, rep.r));
  SND_REQUIRE(host.Load("Main.sndb"));
  SND_REQUIRE(host.Load("Profiles.sndb"));
  const std::uint64_t lead = info.leadBlocks;
  // Keep the recorded block numbers: the replay host needs fewer blocks to load the banks than the recorded run
  // had rendered before its first recorded block.
  const bool aligned = host.rendered + lead <= info.firstBlock;
  SND_CHECK_MSG(aligned, "replay host rendered %llu blocks to load the banks, lead %llu, recorded first block %llu",
                static_cast<unsigned long long>(host.rendered), static_cast<unsigned long long>(lead),
                static_cast<unsigned long long>(info.firstBlock));
  if (!aligned) return;
  while (host.rendered + lead < info.firstBlock) host.Step();
  rep.r->Start();
  const std::vector<float>& x = r.device.Captured();
  std::uint64_t compared = 0, differing = 0, firstDiff = 0;
  float maxDiff = 0.0f;
  for (std::uint64_t i = 0; i < rep.r->Blocks() + extra; ++i) {
    const std::vector<float>& y = host.Step();
    if (i < lead) continue;
    const std::uint64_t blk = info.firstBlock + (i - lead);
    const float* rec0 = x.data() + static_cast<std::size_t>(blk) * kBlock * 2u;
    ++compared;
    if (std::memcmp(rec0, y.data(), y.size() * sizeof(float)) != 0) {
      if (differing++ == 0u) firstDiff = blk;
      for (std::size_t k = 0; k < y.size(); ++k) maxDiff = std::max(maxDiff, std::fabs(rec0[k] - y[k]));
    }
  }
  SND_CHECK(rep.r->Finished());
  std::printf("acceptance: replay: %zu bytes, arenas %u, commands %u, lead %u, first block %llu, compared %llu blocks, "
              "differing %llu (first %llu, max |diff| %g), conditions 0x%x\n",
              rec.size(), info.arenas, info.commands, info.leadBlocks, static_cast<unsigned long long>(info.firstBlock),
              static_cast<unsigned long long>(compared), static_cast<unsigned long long>(differing),
              static_cast<unsigned long long>(firstDiff), static_cast<double>(maxDiff), rep.r->Info().conditions);
  SND_CHECK(compared > 200u);
  SND_CHECK_MSG(differing == 0u, "replayed blocks differ from the recorded run (first block %llu, max |diff| %g)",
                static_cast<unsigned long long>(firstDiff), static_cast<double>(maxDiff));
  SND_CHECK(rep.r->BitExactExpected());
  SND_CHECK(rep.r->ReproducesRecordedRun());
  snd_output_profile_state st = snd::MakeOutputProfileState();
  SND_REQUIRE_EQ(host.sys->GetOutputProfileState(&st), SND_OK);
  SND_CHECK_EQ(st.device_kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(st.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}
