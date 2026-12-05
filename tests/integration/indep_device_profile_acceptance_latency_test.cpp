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

// ---- Shared scaffolding of the WP-12 independent acceptance tests (the same text in each of the five files:
// a shared header would be analysed by Praesidium under another unit's include paths) ----
// Written from the WP-12 brief's table (wp/WP-12-docs-acceptance.md section 1), the public headers
// (snd/sonus.h, snd/types.h), CONTRACTS.md D-220..D-239 and spec/interface/project-format.md
// ("outputProfile"), not from the implementation or the implementer's acceptance test.
//
// The project is built in memory by the buildtool (no file on disk, no external data). It has two banks so
// that a profile bank can be unloaded while the music keeps playing:
//  - "Main": master bus, bus "Music" (0 dB), a looping 1500 Hz tone on "Music" ("Tone"), a 3D one-shot of
//    deterministic noise ("Shot3D", on the master bus);
//  - "Profiles": snapshot "HeadphoneMix" (Music -12 dB), outputProfile "Headphones" (headphones + headset,
//    HeadphoneMix, binaural, 200 ms) and "BtLate" (bluetoothHeadphones over bluetooth, devicePlusOffset 40 ms).
//
// The rig is apitest::Rig: the null device is pumped period by period after the ring is refilled, so captured
// frame i is common-clock sample i. Every wait is for an observable in a bounded number of periods with a named
// failure (never wall-clock time).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "api_rig.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/buildtool/diagnostics.hpp"
#include "snd/buildtool/source.hpp"
#include "snd/buildtool/wav.hpp"

// SND_REQUIRE with a message, for void helpers.
#define ACC_REQUIRE_MSG(cond, ...)       \
  do {                                   \
    if (!(cond)) {                       \
      SND_CHECK_MSG(false, __VA_ARGS__); \
      return;                            \
    }                                    \
  } while (0)

// The project must build (every test needs its banks).
#define ACC_REQUIRE_BUILD()                                                                         \
  do {                                                                                              \
    SND_CHECK_MSG(accept::BuiltBanks().ok, "build failed:\n%s", accept::BuiltBanks().diag.c_str()); \
    SND_REQUIRE(accept::BuiltBanks().ok);                                                           \
  } while (0)

namespace accept {

namespace bt = snd::buildtool;

inline constexpr double kRate = 48000.0;
inline constexpr std::uint32_t kBlock = 256u;
inline constexpr double kToneHz = 1500.0;  // 32 samples per period: 8 whole periods per block
inline constexpr float kToneAmp = 0.5f;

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
    out->assign(it->second.begin(), it->second.end());
    return true;
  }
  std::map<std::string, std::string> files;
};

inline std::string WavText(const bt::PcmData& p) {
  const std::vector<std::uint8_t> b = bt::WriteWav(p, bt::WavSampleFormat::Float32);
  return std::string(b.begin(), b.end());
}

// 4800 frames = 150 whole periods of 1500 Hz: the loop joins without a step.
inline bt::PcmData ToneWav() {
  bt::PcmData p;
  p.channels = 1;
  p.sampleRate = 48000;
  p.frames = 4800;
  p.samples.resize(4800);
  for (std::size_t i = 0; i < 4800; ++i) {
    p.samples[i] = kToneAmp * static_cast<float>(std::sin(6.283185307179586 * kToneHz * static_cast<double>(i) / kRate));
  }
  p.hasLoop = true;
  p.loopStart = 0;
  p.loopEnd = 4800;
  return p;
}

// 100 ms of white noise from a fixed LCG (no libm), amplitude 0.5.
inline bt::PcmData NoiseWav() {
  bt::PcmData p;
  p.channels = 1;
  p.sampleRate = 48000;
  p.frames = 4800;
  p.samples.resize(4800);
  std::uint32_t s = 0x1234567u;
  for (std::size_t i = 0; i < 4800; ++i) {
    s = s * 1664525u + 1013904223u;
    p.samples[i] = 0.5f * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return p;
}

inline MemorySource Project() {
  MemorySource s;
  auto g = [](int n) {
    char b[48];
    std::snprintf(b, sizeof b, "acce0000-0000-4000-8000-%012x", n);
    return std::string(b);
  };
  auto obj = [&](const char* type, int n, const char* name, const std::string& body) {
    return std::string("{\"type\": \"") + type + "\", \"guid\": \"" + g(n) + "\", \"name\": \"" + name + "\"" +
           (body.empty() ? std::string() : ", " + body) + "}";
  };
  s.files["banks/Main.json"] = obj("bank", 1, "Main", "");
  s.files["banks/Profiles.json"] = obj("bank", 2, "Profiles", "");
  s.files["buses/Master.json"] = obj("bus", 3, "Master", "\"master\": true");
  s.files["buses/Music.json"] = obj("bus", 4, "Music", "\"parent\": \"Master\", \"volumeDb\": 0");
  s.files["audio/tone.wav"] = WavText(ToneWav());
  s.files["audio/noise.wav"] = WavText(NoiseWav());
  s.files["assets/tone.json"] =
      obj("asset", 5, "tone", "\"file\": \"audio/tone.wav\", \"convert\": {\"default\": {\"codec\": \"PCMF\"}}");
  s.files["assets/noise.json"] =
      obj("asset", 6, "noise", "\"file\": \"audio/noise.wav\", \"convert\": {\"default\": {\"codec\": \"PCMF\"}}");
  s.files["events/Tone.json"] =
      obj("event", 7, "Tone", "\"bank\": \"Main\", \"bus\": \"Music\", \"tracks\": [{\"clips\": [{\"asset\": \"tone\", \"loopCount\": 0}]}]");
  s.files["events/Shot3D.json"] =
      obj("event", 8, "Shot3D", "\"bank\": \"Main\", \"is3D\": true, \"tracks\": [{\"clips\": [{\"asset\": \"noise\"}]}]");
  s.files["snapshots/HeadphoneMix.json"] = obj(
      "snapshot", 9, "HeadphoneMix",
      "\"bank\": \"Profiles\", \"values\": [{\"kind\": \"busVolume\", \"bus\": \"Music\", \"value\": -12}]");
  s.files["outputProfiles/Headphones.json"] =
      obj("outputProfile", 10, "Headphones",
          "\"bank\": \"Profiles\", \"deviceKinds\": [\"headphones\", \"headset\"], \"snapshot\": \"HeadphoneMix\", "
          "\"spatial\": \"binaural\", \"transitionMs\": 200");
  s.files["outputProfiles/BtLate.json"] =
      obj("outputProfile", 11, "BtLate",
          "\"bank\": \"Profiles\", \"deviceKinds\": [\"bluetoothHeadphones\"], \"transports\": [\"bluetooth\"], "
          "\"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 40");
  // A bank with a profile and no snapshot ("TvOnly"): its unload frees no snapshot slot.
  s.files["banks/TvOnly.json"] = obj("bank", 12, "TvOnly", "");
  s.files["outputProfiles/TvRow.json"] =
      obj("outputProfile", 13, "TvRow",
          "\"bank\": \"TvOnly\", \"deviceKinds\": [\"hdmi\"], \"stage\": \"off\", \"latency\": \"offsetOnly\", "
          "\"latencyOffsetMs\": 25");
  return s;
}

struct Banks {
  bool ok = false;
  std::string diag;
  std::vector<std::uint8_t> main, profiles, tvOnly;
};

inline const Banks& BuiltBanks() {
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
    b.ok = bt::Build(o, d, &br);
    for (const bt::Diagnostic& x : d.items()) b.diag += bt::Diagnostics::Format(x) + "\n";
    for (const bt::OutputFile& f : out) {
      if (f.path == "Main.sndb") b.main = f.bytes;
      if (f.path == "Profiles.sndb") b.profiles = f.bytes;
      if (f.path == "TvOnly.sndb") b.tvOnly = f.bytes;
    }
    b.ok = b.ok && !b.main.empty() && !b.profiles.empty() && !b.tvOnly.empty();
    return b;
  }();
  return banks;
}

inline snd_id Id(const char* name) { return snd_hash_id(name); }

struct DeviceLog {
  std::vector<snd_output_device_info> calls;
};
inline void SND_CALL OnDevice(void* user, const snd_output_device_info* info) {
  static_cast<DeviceLog*>(user)->calls.push_back(*info);
}

inline snd::mock::NullDeviceConfig Device(std::uint32_t channels = 2) {
  snd::mock::NullDeviceConfig dc;
  dc.channels = channels;
  return dc;
}

inline snd_config Config(std::uint32_t outChannels = 0) {
  snd_config c = apitest::SmallConfig();  // 1.3 layout: mode AUTO (snd_config_init), LOD off
  c.max_banks = 4;
  c.output_channels = outChannels;
  return c;
}

class Rig : public apitest::Rig {
 public:
  explicit Rig(snd_config cfg = Config(), snd::mock::NullDeviceConfig dc = Device()) : apitest::Rig(cfg, dc) {
    if (sys != nullptr) snd_set_device_callback(sys, &OnDevice, &log);
  }

  bool LoadMain() { return LoadBank("Main.sndb", BuiltBanks().main, &mainBank); }
  bool LoadProfiles() { return LoadBank("Profiles.sndb", BuiltBanks().profiles, &profileBank); }
  bool LoadTvOnly() { return LoadBank("TvOnly.sndb", BuiltBanks().tvOnly, &tvBank); }

  snd_output_profile_state State() const {
    snd_output_profile_state s;
    std::memset(&s, 0xEE, sizeof(s));
    s.struct_size = static_cast<std::uint32_t>(sizeof(s));
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &s), SND_OK);
    return s;
  }
  snd_output_device_info Info() const {
    snd_output_device_info i;
    std::memset(&i, 0xEE, sizeof(i));
    i.struct_size = static_cast<std::uint32_t>(sizeof(i));
    SND_CHECK_EQ(snd_get_output_device_info(sys, &i), SND_OK);
    return i;
  }
  snd_binaural_info Binaural() const {
    snd_binaural_info b;
    std::memset(&b, 0xEE, sizeof(b));
    b.struct_size = static_cast<std::uint32_t>(sizeof(b));
    SND_CHECK_EQ(snd_get_binaural_info(sys, &b), SND_OK);
    return b;
  }
  snd_result Report(snd_device_kind kind, std::uint32_t mask = 0x3u, snd_device_transport transport = 0u,
                    double latency = -1.0, const char* name = "") {
    snd_output_device_report r;
    snd_output_device_report_init(&r);
    r.kind = kind;
    r.transport = transport;
    r.speaker_mask = mask;
    r.output_latency_seconds = latency;
    std::snprintf(r.name, sizeof r.name, "%s", name);
    return snd_report_output_device(sys, &r);
  }
  // One period at a time until `done` holds, at most `max` periods (never wall-clock time).
  bool StepUntil(const std::function<bool()>& done, const char* what, std::uint32_t max = 3000u) {
    for (std::uint32_t i = 0; i < max; ++i) {
      if (done()) return true;
      Step(1);
    }
    if (done()) return true;
    const snd_output_profile_state s = State();
    SND_CHECK_MSG(false, "%s: not observed within %u periods (mode %u source %u profile 0x%08x kind %u spatial %u "
                  "stage %u snapshot 0x%08x flags 0x%x)",
                  what, max, s.mode, s.source, s.profile, s.device_kind, s.spatial_effective, s.stage, s.snapshot,
                  s.flags);
    return false;
  }
  // Deterministic period: the ring is full before the update publishes, so every command recorded before this
  // call is applied by the block rendered after this period (apitest::Rig::Step updates first and can race the
  // refill by one block). For runs compared sample by sample.
  void DetStep(std::uint32_t periods = 1) {
    for (std::uint32_t i = 0; i < periods; ++i) {
      if (!WaitRefill()) ++refillTimeouts;
      snd_update(sys);
      if (settle) Settle();
      if (!WaitRefill()) ++refillTimeouts;
      device.Pump(1);
    }
  }
  bool Settled() const { return (State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u; }
  void SetListenerFacingZ() {
    snd_listener_desc l{};
    l.forward = snd_vec3{0.0f, 0.0f, 1.0f};
    l.up = snd_vec3{0.0f, 1.0f, 0.0f};
    l.weight = 1.0f;
    l.enabled = 1u;
    SND_CHECK_EQ(snd_set_listener(sys, 0u, &l), SND_OK);
  }

  DeviceLog log;
  snd_bank_handle mainBank{}, profileBank{}, tvBank{};
};

// ---- analysis of the capture (interleaved, device.Channels() channels) ----

inline double Sample(const apitest::Rig& r, std::uint64_t frame, std::uint32_t ch) {
  const std::vector<float>& c = r.device.Captured();
  const std::size_t i = static_cast<std::size_t>(frame) * r.device.Channels() + ch;
  return i < c.size() ? static_cast<double>(c[i]) : 0.0;
}

// RMS of channel `ch` over the block that starts at frame `from`.
inline double BlockRms(const apitest::Rig& r, std::uint64_t from, std::uint32_t ch = 0u) {
  double e = 0;
  for (std::uint32_t i = 0; i < kBlock; ++i) {
    const double v = Sample(r, from + i, ch);
    e += v * v;
  }
  return std::sqrt(e / kBlock);
}

inline double Db(double ratio) { return 20.0 * std::log10(std::max(ratio, 1e-12)); }

// Largest |x[n] - x[n-1]| of channel `ch` in [from, to).
inline double MaxStep(const apitest::Rig& r, std::uint64_t from, std::uint64_t to, std::uint32_t ch,
                      std::uint64_t* at = nullptr) {
  double m = 0;
  for (std::uint64_t n = from + 1; n < to; ++n) {
    const double d = std::fabs(Sample(r, n, ch) - Sample(r, n - 1, ch));
    if (d > m) {
      m = d;
      if (at != nullptr) *at = n;
    }
  }
  return m;
}

// The tone's own largest step between two samples at amplitude `peak`: peak * 2 sin(pi f / fs).
inline double ToneMaxStep(double peak) { return peak * 2.0 * std::sin(3.141592653589793 * kToneHz / kRate); }

// Cross-correlation lag (in samples) of R against L over [from, from + n): the k in [-maxLag, maxLag] that
// maximises sum L[i] * R[i - k]. k > 0: L is a delayed copy of R (R leads).
inline int LagOfRightLead(const apitest::Rig& r, std::uint64_t from, std::uint64_t n, int maxLag) {
  int best = 0;
  double bestV = -1e300;
  for (int k = -maxLag; k <= maxLag; ++k) {
    double v = 0;
    for (std::uint64_t i = static_cast<std::uint64_t>(maxLag); i < n; ++i) {
      v += Sample(r, from + i, 0u) * Sample(r, from + i - static_cast<std::uint64_t>(static_cast<std::int64_t>(k)), 1u);
    }
    if (v > bestV) {
      bestV = v;
      best = k;
    }
  }
  return best;
}

inline double Energy(const apitest::Rig& r, std::uint64_t from, std::uint64_t to, std::uint32_t ch) {
  double e = 0;
  for (std::uint64_t n = from; n < to; ++n) e += Sample(r, n, ch) * Sample(r, n, ch);
  return e;
}

}  // namespace accept

// ---- end of the shared scaffolding ----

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

// CONTRACTS.md D-231 (corrected 2026-12-05), design.md 8.1, types.h `output_latency_s`
// ("IOutputDevice::OutputLatencySeconds + render ahead"): a re-read device latency reaches snd_stats.output_latency_s;
// the profile's policy and offset move only snd_timing.audible_delay_seconds, never output_latency_s.
SND_TEST(IndepAcceptance, ReportedLatencyReachesTheStats) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadProfiles());
  r.settle = false;
  BeatLog log;
  snd_callbacks cb{};
  cb.user = &log;
  cb.on_beat = &OnBeat;
  SND_REQUIRE_EQ(snd_set_callbacks(r.sys, &cb), SND_OK);
  snd_transport_desc td{};
  td.bpm = 600.0f;
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  SND_REQUIRE(snd_create_transport(r.sys, &td).value != 0u);
  (void)Run(r, log, 4);
  snd_stats s0{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &s0), SND_OK);  // the mock's 10 ms + render ahead
  // Device latency re-read: 0.010 -> 0.18 reaches the stat.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_UNKNOWN, 0.18), SND_OK);
  (void)Run(r, log, 2);
  SND_REQUIRE(r.StepUntil([&] { return r.State().device_kind == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES && r.Settled(); },
                          "built-in"));
  const std::vector<double> a = Run(r, log, 120);
  snd_stats s1{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &s1), SND_OK);
  SND_CHECK_NEAR(static_cast<double>(s1.output_latency_s) - static_cast<double>(s0.output_latency_s), 0.18 - 0.010, 1e-5);
  // BtLate (+40 ms): the beats move by the offset, the stat does not.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, 0x3u, SND_DEVICE_TRANSPORT_BLUETOOTH, 0.18), SND_OK);
  (void)Run(r, log, 2);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("BtLate") && r.Settled(); }, "BtLate"));
  const std::vector<double> b = Run(r, log, 120);
  snd_stats s2{};
  SND_REQUIRE_EQ(snd_get_stats(r.sys, &s2), SND_OK);
  snd::test::Note("output_latency_s: mock %.6f, device 0.18 %.6f, BtLate %.6f", static_cast<double>(s0.output_latency_s),
                  static_cast<double>(s1.output_latency_s), static_cast<double>(s2.output_latency_s));
  SND_CHECK_EQ(s2.output_latency_s, s1.output_latency_s);
  double ma = 0, mb = 0;
  SND_REQUIRE(a.size() >= 5u && b.size() >= 5u);
  SND_CHECK(Spread(a, &ma) < 1e-9 && Spread(b, &mb) < 1e-9);
  SND_CHECK_NEAR(mb - ma, 0.04, 1e-7);
}
