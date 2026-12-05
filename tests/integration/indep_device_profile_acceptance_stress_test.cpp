// Independent acceptance test of WP-12, subject "storms": device flapping inside a transition, mode changes and a
// bank reload interleaved with reports, and the fallback when the profile bank is unloaded (row
// BankUnloadFallsBack of the WP-12 brief's table, and the brief's attack surface "device flapping, bank reload
// and mode changes interleaved"). Expectations:
//  - sonus.h snd_set_device_callback: one call per update in which a device field changed, with the latest state
//    (several reports between two updates = one call); mode changes are not device changes;
//  - WP-07 brief section 4: a switch during a transition starts every ramp from its current value (no click); the
//    profile snapshot's weight stays in [0, 1], so the Music level stays in [-12 dB, 0 dB] (+ a small margin for
//    the output stage's documented overshoot, D-230 / STATUS.md);
//  - WP-07 brief section 4 "Known limit": unloading the only bank that defines an active profile snapshot removes
//    the snapshot row at once (the level returns to 0 dB without the transition); the state falls back to the
//    built-in for the device (headphones: binaural stays);
//  - after the storm, with the bank loaded again, AUTO on headphones settles on the bank profile again.
// Click: no sample step larger than 1.5 x the tone's own largest step; dropout: no block below -30 dB.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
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

struct Started {
  bool ok = false;
  double refRms = 0.0;
};

Started StartTone(accept::Rig& r) {
  Started s;
  if (r.created != SND_OK || !r.LoadMain() || !r.LoadProfiles()) {
    SND_CHECK_MSG(false, "create / bank load failed");
    return s;
  }
  SND_CHECK(snd_play(r.sys, Id("Tone"), snd_emitter_handle{0}, nullptr).value != 0u);
  r.Step(24);
  s.refRms = accept::BlockRms(r, r.Frames() - 4 * kBlock);
  s.ok = s.refRms > 0.01;
  return s;
}

void CheckContinuity(const accept::Rig& r, std::uint64_t from, std::uint64_t to, double refRms, double hiDb,
                     const char* what) {
  const double peak = refRms * std::sqrt(2.0);
  for (std::uint32_t ch = 0; ch < 2u; ++ch) {
    std::uint64_t at = 0;
    const double step = accept::MaxStep(r, from, to, ch, &at);
    SND_CHECK_MSG(step <= 1.5 * accept::ToneMaxStep(peak), "%s: channel %u step %.5f at frame %llu (tone's own %.5f)",
                  what, ch, step, static_cast<unsigned long long>(at), accept::ToneMaxStep(peak));
    if (ch == 0u) snd::test::Note("%s: largest step %.5f, tone's own %.5f", what, step, accept::ToneMaxStep(peak));
  }
  double lo = 1e9, hi = -1e9;
  for (std::uint64_t f = from; f + kBlock <= to; f += kBlock) {
    const double db = accept::Db(accept::BlockRms(r, f) / refRms);
    lo = std::min(lo, db);
    hi = std::max(hi, db);
    SND_CHECK_MSG(db > -30.0, "%s: block at frame %llu at %.2f dB (dropout)", what, static_cast<unsigned long long>(f),
                  db);
    SND_CHECK_MSG(db < hiDb, "%s: block at frame %llu at %.3f dB, above %.2f dB", what,
                  static_cast<unsigned long long>(f), db, hiDb);
  }
  snd::test::Note("%s: block levels within [%.3f, %.3f] dB", what, lo, hi);
}

}  // namespace

SND_TEST(IndepAcceptance, FlappingDeviceInsideTransitions) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  const std::uint64_t f0 = r.Frames();
  // Back and forth, each report a few blocks after the last (a transition is 37.5 / 47 blocks long).
  const snd_device_kind seq[] = {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_SPEAKERS,   SND_DEVICE_KIND_HEADPHONES,
                                 SND_DEVICE_KIND_SPEAKERS,   SND_DEVICE_KIND_HEADSET,    SND_DEVICE_KIND_UNKNOWN,
                                 SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_SPEAKERS,   SND_DEVICE_KIND_HEADPHONES};
  const std::uint32_t gaps[] = {3u, 2u, 5u, 1u, 4u, 2u, 3u, 6u, 2u};
  std::size_t expected = 0;
  for (std::size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); ++i) {
    SND_REQUIRE_EQ(r.Report(seq[i], seq[i] == SND_DEVICE_KIND_UNKNOWN ? 0u : 0x3u), SND_OK);
    r.Step(gaps[i]);
    ++expected;
    SND_CHECK_EQ(r.log.calls.size(), expected);
    SND_CHECK_EQ(r.log.calls.back().kind, seq[i]);
  }
  // Two reports between two updates: one call with the latest.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS), SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  r.Step(1);
  // The device after the last call was HEADPHONES, and the latest report is HEADPHONES again: nothing changed.
  SND_CHECK_EQ(r.log.calls.size(), expected);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADSET), SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, 0u, -1.0, "last"), SND_OK);
  r.Step(1);
  SND_CHECK_EQ(r.log.calls.size(), expected + 1u);
  SND_CHECK_EQ(r.log.calls.back().kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK(std::strcmp(r.log.calls.back().name, "last") == 0);
  // Settles on the bank profile at -12 dB.
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones") && r.Settled(); }, "settles"));
  r.Step(8);
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.snapshot, Id("HeadphoneMix"));
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  const double db = accept::Db(accept::BlockRms(r, r.Frames() - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(db + 12.0) < 0.05, "after the storm %.3f dB, expected -12", db);
  CheckContinuity(r, f0, r.Frames(), st.refRms, 0.1, "flapping");
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepAcceptance, ModesReloadAndReportsInterleaved) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  const std::uint64_t f0 = r.Frames();
  std::size_t deviceChanges = 0;
  auto report = [&](snd_device_kind k) {
    SND_CHECK_EQ(r.Report(k), SND_OK);
    ++deviceChanges;
  };
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(4);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
  r.Step(3);
  report(SND_DEVICE_KIND_HEADSET);
  r.Step(2);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step(5);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
  r.Step(3);
  report(SND_DEVICE_KIND_SPEAKERS);
  r.Step(2);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, Id("Headphones")), SND_OK);
  r.Step(4);
  SND_CHECK_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, 0u), SND_OK);  // freeze what is active
  r.Step(2);
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(3);
  SND_CHECK_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step(30);
  // The profile bank goes away in the middle of a transition and comes back.
  report(SND_DEVICE_KIND_SPEAKERS);
  r.Step(3);
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(10);
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, r.profileBank, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }, "fallback"));
  SND_REQUIRE(r.StepUntil([&] { return snd_get_bank_state(r.sys, r.profileBank) == SND_BANK_STATE_UNLOADED; },
                          "unloaded"));
  report(SND_DEVICE_KIND_SPEAKERS);
  r.Step(3);
  report(SND_DEVICE_KIND_HEADPHONES);
  r.Step(2);
  SND_REQUIRE(r.LoadProfiles());
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones") && r.Settled(); }, "bank back"));
  r.Step(8);
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.snapshot, Id("HeadphoneMix"));
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.log.calls.size(), deviceChanges);
  const double db = accept::Db(accept::BlockRms(r, r.Frames() - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(db + 12.0) < 0.05, "after the reload %.3f dB, expected -12", db);
  // The compact-speaker stage was on for a while: allow its documented overshoot (about 4.3 %, +0.37 dB).
  CheckContinuity(r, f0, r.Frames(), st.refRms, 0.5, "modes, reports and a reload");
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

SND_TEST(IndepAcceptance, BankUnloadFallsBackToTheBuiltIn) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const Started st = StartTone(r);
  SND_REQUIRE(st.ok);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("Headphones") && r.Settled(); }, "Headphones"));
  r.Step(8);
  const std::uint64_t f0 = r.Frames();
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, r.profileBank, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }, "fallback"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);  // the built-in for headphones
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  }
  SND_REQUIRE(r.StepUntil([&] { return r.Settled(); }, "settled"));
  r.Step(8);
  const std::uint64_t f1 = r.Frames();
  // The tone keeps playing (its bank stays); the level goes back to 0 dB.
  double prev = accept::Db(accept::BlockRms(r, f0 - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(prev + 12.0) < 0.05, "before the unload %.3f dB", prev);
  double biggest = 0;
  std::uint64_t jumpAt = 0;
  for (std::uint64_t f = f0; f + kBlock <= f1; f += kBlock) {
    const double db = accept::Db(accept::BlockRms(r, f) / st.refRms);
    if (std::fabs(db - prev) > biggest) {
      biggest = std::fabs(db - prev);
      jumpAt = f;
    }
    prev = db;
  }
  const double last = accept::Db(accept::BlockRms(r, f1 - kBlock) / st.refRms);
  SND_CHECK_MSG(std::fabs(last) < 0.05, "after the unload %.3f dB, expected 0", last);
  std::uint64_t at = 0;
  const double step = accept::MaxStep(r, f0, f1, 0u, &at);
  snd::test::Note("bank unload: largest per-block level change %.3f dB at block %llu after the unload, largest sample "
                  "step %.5f (tone's own %.5f)",
                  biggest, static_cast<unsigned long long>((jumpAt - f0) / kBlock), step,
                  accept::ToneMaxStep(st.refRms * std::sqrt(2.0)));
  // Documented: the snapshot row goes at once (no 200 ms ramp): most of the 12 dB in one or two blocks.
  SND_CHECK_MSG(biggest > 4.0, "the snapshot row did not go at once (largest change %.3f dB per block)", biggest);
  for (std::uint64_t f = f0; f + kBlock <= f1; f += kBlock) {
    SND_CHECK_MSG(accept::BlockRms(r, f) > 0.1 * st.refRms, "dropout at frame %llu", static_cast<unsigned long long>(f));
  }
}

// WP-07 brief section 3 (bank_registry.cpp hooks: "at unregistration dirty = 1"), D-227: the selection reads every
// registered bank, so unloading a bank whose profile is active falls back at once, also when that bank holds no
// snapshot (no snapshot slot is freed to trigger anything else). TvRow: HDMI, offsetOnly 25 ms, stage off.
SND_TEST(IndepAcceptance, ProfileOnlyBankUnloadFallsBack) {
  ACC_REQUIRE_BUILD();
  accept::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(r.LoadTvOnly());
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI, 0x3u, SND_DEVICE_TRANSPORT_HDMI, 0.03), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == Id("TvRow") && r.Settled(); }, "TvRow"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_OFFSET_ONLY);
    SND_CHECK_NEAR(s.timing_latency_seconds, 0.025, 1e-7);  // offset only: the device's 30 ms is not counted
  }
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, r.tvBank, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }, "fallback", 200u));
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);  // built-in: HDMI with a stereo layout
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(s.timing_latency_seconds, 0.03);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}
