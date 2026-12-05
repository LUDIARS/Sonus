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

// design.md 4.7 「後方への配置は描画のチャンネル数だけで決まる…報告された配置が決めるのは状態のフラグだけ」, README (Linux: a game
// that wants rear placement creates with output_channels 6 / 8 itself): a 6-channel render places a source behind the listener
// in the side pair with no device report at all (layout unknown: neither surround flag), the same as with a 5.1 report.
SND_TEST(IndepAcceptance, RearPlacementFollowsTheRenderOnly) {
  ACC_REQUIRE_BUILD();
  double withReport[6] = {}, without[6] = {};
  for (int pass = 0; pass < 2; ++pass) {
    accept::Rig r(accept::Config(6u), accept::Device(6u));
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE(r.LoadMain());
    r.SetListenerFacingZ();
    if (pass == 1) {
      SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI, 0x3Fu, SND_DEVICE_TRANSPORT_HDMI), SND_OK);
      SND_REQUIRE(r.StepUntil([&] { return (r.State().flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE) != 0u; },
                              "SURROUND_ACTIVE"));
    } else {
      r.Step(4);
      const snd_output_profile_state s = r.State();
      SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
      SND_CHECK_EQ(s.flags & (SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE | SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK), 0u);
    }
    r.Step(4);
    const std::uint64_t f = r.Frames();
    const snd_vec3 behind{0.0f, 0.0f, -1.0f};
    SND_CHECK_EQ(snd_play_at(r.sys, Id("Shot3D"), &behind, nullptr), SND_OK);
    r.Step(30);
    double* e = pass == 0 ? without : withReport;
    for (std::uint32_t ch = 0; ch < 6u; ++ch) e[ch] = accept::Energy(r, f, r.Frames(), ch);
  }
  snd::test::Note("behind, no report: L %.3f R %.3f SL %.3f SR %.3f; with a 5.1 report: SL %.3f SR %.3f", without[0],
                  without[1], without[4], without[5], withReport[4], withReport[5]);
  SND_REQUIRE(without[4] + without[5] > 1.0);
  SND_CHECK(without[4] + without[5] > 2.0 * (without[0] + without[1]));
  SND_CHECK_NEAR(without[4], withReport[4], 1e-6 * withReport[4] + 1e-9);
  SND_CHECK_NEAR(without[5], withReport[5], 1e-6 * withReport[5] + 1e-9);
}
