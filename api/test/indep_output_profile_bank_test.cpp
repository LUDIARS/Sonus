// Independent test of WP-08: manual selection of a loaded bank profile through the public API (contract 1.3;
// sonus.h snd_select_output_profile, types.h snd_output_profile_state; FINAL.md §1.3, D-228, D-233). Written from
// those texts and spec/interface/project-format.md ("outputProfile"), not from the implementation.
//
// The bank comes from a project built in memory by the buildtool (no file on disk, no external data), loaded with
// snd_load_bank_async from the mock file system. Every wait is for an observable (bank state, profile state) in a
// bounded number of periods with a named failure.
//
// What is checked:
//  - profile != 0 and loaded: MANUAL, source BANK, that id, the row's fields (stage, amount, latency policy, the
//    offset in seconds = latencyOffsetMs / 1000), no MANUAL_NOT_FOUND; with kind UNKNOWN the device used is the
//    actual device, with a kind it is that kind ("device the selection used (manual kind ... included)");
//  - a later device change does not move a manual bank profile, even to a device another row of the bank matches;
//  - the same id with a kind: the bank profile still wins ("profile != 0: the bank profile with that id");
//  - AUTO afterwards picks the row that matches the device; a device no row matches gets the built-in;
//  - unloading the bank while it is selected by id: MANUAL_NOT_FOUND and the automatic choice for the device.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "indep_rig.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/buildtool/diagnostics.hpp"
#include "snd/buildtool/source.hpp"

namespace bt = snd::buildtool;

namespace {

class MemorySource final : public bt::ProjectSource {
 public:
  void ListObjectFiles(std::vector<std::string>* out) const override {
    out->clear();
    for (const auto& f : files) out->push_back(f.first);
  }
  bool ReadFile(const std::string& path, std::vector<std::uint8_t>* out) const override {
    const auto it = files.find(path);
    if (it == files.end()) return false;
    out->assign(it->second.begin(), it->second.end());
    return true;
  }
  std::map<std::string, std::string> files;
};

// Two profiles in bank "Profiles" (project-format.md, outputProfile):
//  - "TvRoom": HDMI, pan, offsetOnly with 125 ms (exactly 0.125 s), stage television at 0.5;
//  - "Phones": headphones, binaural, devicePlusOffset with 20 ms, stage off.
MemorySource Project() {
  MemorySource s;
  s.files["banks/Profiles.json"] =
      R"({"type": "bank", "guid": "8a080000-0000-4000-8000-000000000001", "name": "Profiles"})";
  s.files["buses/Master.json"] =
      R"({"type": "bus", "guid": "8a080000-0000-4000-8000-000000000002", "name": "Master", "master": true})";
  s.files["outputProfiles/TvRoom.json"] =
      R"({"type": "outputProfile", "guid": "8a080000-0000-4000-8000-000000000003", "name": "TvRoom",
          "bank": "Profiles", "deviceKinds": ["hdmi"], "spatial": "pan", "latency": "offsetOnly",
          "latencyOffsetMs": 125, "stage": "television", "stageAmount": 0.5})";
  s.files["outputProfiles/Phones.json"] =
      R"({"type": "outputProfile", "guid": "8a080000-0000-4000-8000-000000000004", "name": "Phones",
          "bank": "Profiles", "deviceKinds": ["headphones"], "spatial": "binaural", "latency": "devicePlusOffset",
          "latencyOffsetMs": 20, "stage": "off"})";
  return s;
}

std::string Dump(const bt::Diagnostics& d) {
  std::string out;
  for (const bt::Diagnostic& x : d.items()) out += bt::Diagnostics::Format(x) + "\n";
  return out;
}

struct BankRig : indep::Rig {
  BankRig() : indep::Rig(Config(), Device(), false) {}
  static snd_config Config() {
    snd_config c = apitest::SmallConfig();
    c.max_banks = 4;
    return c;
  }
  static snd::mock::NullDeviceConfig Device() {
    snd::mock::NullDeviceConfig dc;
    dc.channels = 2;
    dc.honorRequest = false;
    return dc;
  }
  snd_output_profile_state State() const {
    snd_output_profile_state s;
    std::memset(&s, 0xEE, sizeof(s));
    s.struct_size = static_cast<std::uint32_t>(sizeof(s));
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &s), SND_OK);
    return s;
  }
  snd_result Report(std::uint32_t kind, std::uint32_t mask = 0x3u) {
    snd_output_device_report r;
    snd_output_device_report_init(&r);
    r.kind = kind;
    r.speaker_mask = mask;
    return snd_report_output_device(sys, &r);
  }
  // Steps one period at a time until `done` holds (at most `max` periods, never wall-clock).
  bool StepUntil(const std::function<bool()>& done, const char* what, std::uint32_t max = 2000u) {
    for (std::uint32_t i = 0; i < max; ++i) {
      if (done()) return true;
      Step(1);
    }
    const bool ok = done();
    if (!ok) {
      const snd_output_profile_state s = State();
      SND_CHECK_MSG(ok,
                    "%s: not observed within %u periods (mode %u source %u profile 0x%08x kind %u spatial %u stage %u "
                    "flags 0x%x)",
                    what, max, s.mode, s.source, s.profile, s.device_kind, s.spatial_effective, s.stage, s.flags);
    }
    return ok;
  }
};

void CheckTvRoom(const snd_output_profile_state& s, snd_id tv, std::uint32_t kind, const char* what) {
  SND_CHECK_MSG(s.mode == SND_OUTPUT_PROFILE_MANUAL, "%s: mode %u", what, s.mode);
  SND_CHECK_MSG(s.source == SND_OUTPUT_PROFILE_SOURCE_BANK && s.profile == tv, "%s: source %u profile 0x%08x", what,
                s.source, s.profile);
  SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) == 0u, "%s: MANUAL_NOT_FOUND", what);
  SND_CHECK_MSG(s.device_kind == kind, "%s: device_kind %u, expected %u", what, s.device_kind, kind);
  SND_CHECK_MSG(s.spatial_requested == SND_SPATIAL_MODE_PAN && s.spatial_effective == SND_SPATIAL_MODE_PAN,
                "%s: spatial %u / %u", what, s.spatial_requested, s.spatial_effective);
  SND_CHECK_MSG(s.stage == SND_OUTPUT_STAGE_TELEVISION && s.stage_amount == 0.5f, "%s: stage %u amount %g", what,
                s.stage, static_cast<double>(s.stage_amount));
  SND_CHECK_MSG(s.latency_policy == SND_LATENCY_POLICY_OFFSET_ONLY, "%s: latency policy %u", what, s.latency_policy);
  SND_CHECK_MSG(s.latency_offset_seconds == 0.125, "%s: offset %.17g", what, s.latency_offset_seconds);
  SND_CHECK_MSG(s.timing_latency_seconds == 0.125, "%s: timing %.17g (offset only)", what, s.timing_latency_seconds);
  SND_CHECK_MSG(s.snapshot == 0u, "%s: snapshot 0x%08x", what, s.snapshot);
}

}  // namespace

SND_TEST(IndepOutputProfileBank, ManualSelectionOfALoadedBankProfile) {
  MemorySource src = Project();
  std::vector<bt::OutputFile> out;
  bt::BuildOptions o;
  o.projectDir = "memory";
  o.source = &src;
  o.memoryOutput = &out;
  bt::Diagnostics d;
  bt::BuildResult br;
  const bool built = bt::Build(o, d, &br);
  SND_CHECK_MSG(built, "build failed:\n%s", Dump(d).c_str());
  SND_REQUIRE(built);
  const std::vector<std::uint8_t>* bank = nullptr;
  for (const bt::OutputFile& f : out) {
    if (f.path == "Profiles.sndb") bank = &f.bytes;
  }
  SND_REQUIRE(bank != nullptr);

  BankRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.fs.AddFile("Profiles.sndb", *bank);
  const snd_bank_handle h = snd_load_bank_async(r.sys, "Profiles.sndb");
  SND_REQUIRE(h.value != 0u);
  SND_REQUIRE(r.StepUntil([&] { return snd_get_bank_state(r.sys, h) == SND_BANK_STATE_LOADED; }, "bank loaded"));
  const snd_id tv = snd_hash_id("TvRoom");
  const snd_id phones = snd_hash_id("Phones");

  // A device no row matches: the built-in (compact speaker stage).
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER; }, "speaker"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  }
  // Manual by the loaded id, kind UNKNOWN: the row's fields; the device used is the actual one.
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, tv), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == tv; }, "manual TvRoom"));
  CheckTvRoom(r.State(), tv, SND_DEVICE_KIND_BUILTIN_SPEAKER, "manual TvRoom on the speaker");
  // A later device that another row matches does not move it.
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HEADPHONES), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().device_kind == SND_DEVICE_KIND_HEADPHONES; }, "headphones used"));
  r.Step(8);
  CheckTvRoom(r.State(), tv, SND_DEVICE_KIND_HEADPHONES, "manual TvRoom on headphones");
  // The same id with a kind: the bank profile wins; the device used is the manual kind.
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_BUILTIN_SPEAKER, tv), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER; }, "kind + id"));
  CheckTvRoom(r.State(), tv, SND_DEVICE_KIND_BUILTIN_SPEAKER, "manual built-in speaker kind + TvRoom");
  // The other row by id.
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, phones), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == phones; }, "manual Phones"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);  // a stereo device and a stereo render
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
    SND_CHECK_EQ(s.latency_offset_seconds, static_cast<double>(0.02f));  // 20 ms carried as a float in the row
  }
  // AUTO: the row that matches the device (headphones -> Phones), then the built-in of a device no row matches.
  SND_REQUIRE_EQ(snd_set_output_profile_mode(r.sys, SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_REQUIRE_EQ(r.Report(SND_DEVICE_KIND_HDMI), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().profile == tv && r.State().mode == SND_OUTPUT_PROFILE_AUTO; },
                          "auto picks TvRoom for HDMI"));
  // Back to manual TvRoom, then the bank goes away: MANUAL_NOT_FOUND and the automatic choice for the device
  // (HDMI, stereo: the television built-in).
  SND_REQUIRE_EQ(snd_select_output_profile(r.sys, SND_DEVICE_KIND_UNKNOWN, tv), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return r.State().mode == SND_OUTPUT_PROFILE_MANUAL; }, "manual again"));
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, h, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  SND_REQUIRE(r.StepUntil([&] { return (r.State().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u; },
                          "MANUAL_NOT_FOUND after the unload"));
  {
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(s.profile, 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HDMI);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  }
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}
