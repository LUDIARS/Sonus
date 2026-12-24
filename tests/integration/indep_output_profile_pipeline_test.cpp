// Independent end-to-end test of bank output profiles (bank format 2.2 OPRF; D-233, D-234) through the
// public API: project JSON (in memory) -> buildtool -> bank bytes -> snd_load_bank_async ->
// snd_report_output_device -> snd_get_output_profile_state. Expectations come from
// spec/interface/project-format.md (the outputProfile members and their columns), bank-format.md §6
// (milliseconds in the bank) and snd/types.h (seconds in snd_output_profile_state, the SND_* values).
//
// The output is the mock null device, pumped by the test. Every wait is for an observable (bank
// state, profile state) in a bounded number of update / pump rounds, with a named failure; the
// generous wall-clock limit is only a backstop.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "snd/buildtool/build.hpp"
#include "snd/buildtool/diagnostics.hpp"
#include "snd/buildtool/source.hpp"
#include "snd/ext/file_system.hpp"
#include "snd/ext/output_device.hpp"
#include "snd/id.h"
#include "snd/mocks/memory_file_system.hpp"
#include "snd/mocks/null_output_device.hpp"
#include "snd/sonus.h"
#include "snd/test/test.hpp"

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace bt = snd::buildtool;

namespace {

class Source final : public bt::ProjectSource {
 public:
  void ListObjectFiles(std::vector<std::string>* out) const override {
    out->clear();
    for (const auto& [f, b] : files) out->push_back(f);
  }
  bool ReadFile(const std::string& path, std::vector<std::uint8_t>* out) const override {
    auto it = files.find(path);
    if (it == files.end()) return false;
    out->assign(it->second.begin(), it->second.end());
    return true;
  }
  std::map<std::string, std::string> files;
};

// The project of project-format.md's example, with a reachable snapshot and every member authored.
Source Project() {
  Source s;
  s.files["banks/Main.json"] = R"({"type": "bank", "guid": "0e2e0000-0000-4000-8000-000000000001", "name": "Main"})";
  s.files["buses/Master.json"] =
      R"({"type": "bus", "guid": "0e2e0000-0000-4000-8000-000000000002", "name": "Master", "master": true})";
  s.files["snapshots/HeadphoneMix.json"] =
      R"({"type": "snapshot", "guid": "0e2e0000-0000-4000-8000-000000000003", "name": "HeadphoneMix", "bank": "Main",
          "values": [{"kind": "busVolume", "bus": "Master", "value": -6}]})";
  s.files["outputProfiles/HeadphonesUsb.json"] =
      R"({"type": "outputProfile", "guid": "0e2e0000-0000-4000-8000-000000000004", "name": "HeadphonesUsb", "bank": "Main",
          "deviceKinds": ["headphones", "bluetoothHeadphones"], "transports": ["usb"], "speakerLayouts": [],
          "snapshot": "0e2e0000-0000-4000-8000-000000000003", "spatial": "pan", "latency": "devicePlusOffset",
          "latencyOffsetMs": 40, "stage": "television", "stageAmount": 0.5, "transitionMs": 300, "priority": 2})";
  s.files["outputProfiles/AnyHdmi.json"] =
      R"({"type": "outputProfile", "guid": "0e2e0000-0000-4000-8000-000000000005", "name": "AnyHdmi", "bank": "Main",
          "deviceKinds": ["hdmi"], "latency": "offsetOnly", "latencyOffsetMs": -250})";
  return s;
}

std::string Dump(const bt::Diagnostics& d) {
  std::string s;
  for (const bt::Diagnostic& x : d.items()) s += bt::Diagnostics::Format(x) + "\n";
  return s;
}

snd_config Config() {
  snd_config c;
  snd_config_init(&c);
  c.max_real_voices = 16;
  c.max_virtual_voices = 32;
  c.max_playbacks = 32;
  c.max_banks = 4;
  c.max_registered_threads = 4;
  c.jobs.realtime_workers = 0;
  c.jobs.normal_workers = 1;
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  return c;
}

class Rig {
 public:
  Rig() {
    devTable_ = snd::ToC(device);
    fsTable_ = snd::ToC(fs);
    snd_config c = Config();
    c.output.device = &devTable_;
    created = snd_create(&c, nullptr, &fsTable_, &sys);
  }
  ~Rig() { snd_destroy(sys); }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;

  void Round() {
    snd_update(sys);
    device.Pump(1);
    std::this_thread::yield();
  }
  // Rounds until pred() holds; at most kMaxRounds rounds (and a 120 s backstop).
  template <class Pred>
  bool WaitFor(Pred pred) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(120);
    for (std::uint32_t i = 0; i < kMaxRounds; ++i) {
      if (pred()) return true;
      Round();
      if (std::chrono::steady_clock::now() > until) break;
    }
    return pred();
  }
  snd_output_profile_state State() const {
    snd_output_profile_state s;
    std::memset(&s, 0, sizeof s);
    s.struct_size = sizeof s;
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &s), SND_OK);
    return s;
  }
  snd_result Report(snd_device_kind kind, snd_device_transport transport, std::uint32_t mask) {
    snd_output_device_report r;
    snd_output_device_report_init(&r);
    r.kind = kind;
    r.transport = transport;
    r.speaker_mask = mask;
    return snd_report_output_device(sys, &r);
  }

  static constexpr std::uint32_t kMaxRounds = 200000;
  snd::mock::NullOutputDevice device;
  snd::mock::MemoryFileSystem fs;
  snd_system* sys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;

 private:
  snd_output_device devTable_{};
  snd_file_system fsTable_{};
};

void Describe(const char* what, const snd_output_profile_state& s) {
  SND_CHECK_MSG(false, "%s: mode %u source %u profile 0x%08x dev {%u,%u,%u,%u} snapshot 0x%08x spatial %u latency %u "
                "stage %u amount %.9g transition %.9g offset %.17g flags 0x%x",
                what, s.mode, s.source, s.profile, s.device_kind, s.device_transport, s.device_layout, s.device_channels,
                s.snapshot, s.spatial_requested, s.latency_policy, s.stage, double(s.stage_amount),
                double(s.transition_seconds), s.latency_offset_seconds, s.flags);
}

}  // namespace

SND_TEST(IndepOutputProfilePipeline, ProjectProfileReachesTheStateThroughThePublicApi) {
  // 1. Build the project in memory.
  Source src = Project();
  std::vector<bt::OutputFile> out;
  bt::BuildOptions o;
  o.projectDir = "mem";
  o.source = &src;
  o.memoryOutput = &out;
  bt::Diagnostics d;
  bt::BuildResult br;
  INDEP_REQUIRE_MSG(bt::Build(o, d, &br), "build failed:\n%s", Dump(d).c_str());
  const std::vector<std::uint8_t>* bank = nullptr;
  for (const bt::OutputFile& f : out) {
    if (f.path == "Main.sndb") bank = &f.bytes;
  }
  INDEP_REQUIRE_MSG(bank != nullptr, "no Main.sndb");

  // 2. Load it into a running system.
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.fs.AddFile("Main.sndb", *bank);
  const snd_bank_handle h = snd_load_bank_async(r.sys, "Main.sndb");
  SND_REQUIRE(h.value != 0u);
  INDEP_REQUIRE_MSG(r.WaitFor([&] { return snd_get_bank_state(r.sys, h) == SND_BANK_STATE_LOADED; }),
                    "bank not loaded (state %u)", snd_get_bank_state(r.sys, h));

  // 3. The game reports wired USB headphones (stereo): the bank row wins over the built-in.
  const snd_id prof = snd_hash_id("HeadphonesUsb");
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, 0x3u), SND_OK);
  if (!r.WaitFor([&] {
        const snd_output_profile_state s = r.State();
        return s.source == SND_OUTPUT_PROFILE_SOURCE_BANK && s.profile == prof;
      })) {
    Describe("the bank profile was not selected", r.State());
    return;
  }
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_USB);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(s.snapshot, snd_hash_id("HeadphoneMix"));
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(s.stage_amount, 0.5f);
  SND_CHECK_MSG(std::fabs(double(s.transition_seconds) - 0.3) < 1e-6, "300 ms -> %.9g s", double(s.transition_seconds));
  SND_CHECK_MSG(std::fabs(s.latency_offset_seconds - 0.04) < 1e-7, "40 ms -> %.17g s", s.latency_offset_seconds);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);  // its bank is loaded

  // 4. The same headphones over Bluetooth: the row's transports exclude it -> the built-in
  //    (headphones: binaural).
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH, 0x3u), SND_OK);
  if (!r.WaitFor([&] {
        const snd_output_profile_state t = r.State();
        return t.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && t.device_transport == SND_DEVICE_TRANSPORT_BLUETOOTH;
      })) {
    Describe("the built-in profile was not selected", r.State());
    return;
  }
  s = r.State();
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);

  // 5. A TV over HDMI: the generic HDMI row, its other members at their defaults (stage inherit ->
  //    the HDMI stereo built-in, television; amount 1; offset -250 ms).
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3u), SND_OK);
  if (!r.WaitFor([&] { return r.State().profile == snd_hash_id("AnyHdmi"); })) {
    Describe("the HDMI profile was not selected", r.State());
    return;
  }
  s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_OFFSET_ONLY);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(s.stage_amount, 1.0f);
  SND_CHECK_EQ(s.latency_offset_seconds, -0.25);
  SND_CHECK_EQ(s.timing_latency_seconds, -0.25);  // OFFSET_ONLY: the device latency is not added

  // 6. Unloading the bank falls back to the built-in for the same device.
  SND_CHECK_EQ(snd_unload_bank(r.sys, h, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  if (!r.WaitFor([&] { return r.State().source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; })) {
    Describe("no fallback after unload", r.State());
    return;
  }
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(r.State().latency_policy, SND_LATENCY_POLICY_DEVICE);
}

// project-format.md: `-0` is 0 (stageAmount 0..1; "transitionMs: -0 は書かれた 0 ms"), a `null` optional member
// is the omitted member; STATUS.md 5 (09): a written stageAmount -0 is published as -0. Through the public API:
// the row carries the authored zero transition (the shortest fade, not the 250 ms create-time default) and
// stage_amount -0.
SND_TEST(IndepOutputProfilePipeline, MinusZeroAndNullThroughThePublicApi) {
  Source src = Project();
  src.files["outputProfiles/Zeros.json"] =
      R"({"type": "outputProfile", "guid": "0e2e0000-0000-4000-8000-000000000006", "name": "Zeros", "bank": "Main",
          "deviceKinds": ["speakers"], "stage": "compactSpeaker", "stageAmount": -0, "transitionMs": -0,
          "latencyOffsetMs": null, "priority": null, "transports": null})";
  std::vector<bt::OutputFile> out;
  bt::BuildOptions o;
  o.projectDir = "mem";
  o.source = &src;
  o.memoryOutput = &out;
  bt::Diagnostics d;
  bt::BuildResult br;
  INDEP_REQUIRE_MSG(bt::Build(o, d, &br), "build failed:\n%s", Dump(d).c_str());
  const std::vector<std::uint8_t>* bank = nullptr;
  for (const bt::OutputFile& f : out) {
    if (f.path == "Main.sndb") bank = &f.bytes;
  }
  INDEP_REQUIRE_MSG(bank != nullptr, "no Main.sndb");
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.fs.AddFile("Main.sndb", *bank);
  const snd_bank_handle h = snd_load_bank_async(r.sys, "Main.sndb");
  INDEP_REQUIRE_MSG(r.WaitFor([&] { return snd_get_bank_state(r.sys, h) == SND_BANK_STATE_LOADED; }),
                    "bank not loaded (state %u)", snd_get_bank_state(r.sys, h));
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, 0x3u), SND_OK);
  if (!r.WaitFor([&] { return r.State().profile == snd_hash_id("Zeros"); })) {
    Describe("the profile was not selected", r.State());
    return;
  }
  const snd_output_profile_state s = r.State();
  std::uint32_t amountBits = 0;
  std::memcpy(&amountBits, &s.stage_amount, 4);
  SND_CHECK_MSG(amountBits == 0x80000000u, "stage_amount bits 0x%08x, expected -0", amountBits);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_MSG(s.transition_seconds >= 0.0f && s.transition_seconds < 0.05f,
                "authored 0 ms gave %.9g s (the default is 0.25 s)", double(s.transition_seconds));
  SND_CHECK_EQ(s.latency_offset_seconds, 0.0);  // null = omitted = 0
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_USB);  // transports null = any
}
