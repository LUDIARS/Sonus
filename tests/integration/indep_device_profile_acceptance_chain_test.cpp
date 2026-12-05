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
  r.Step(8);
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
  r.Step(8);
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
