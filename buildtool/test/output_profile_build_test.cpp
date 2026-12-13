// Project kind "outputProfile" -> bank chunk OPRF (bank format 2.2, D-233 / D-234).
//
// Expected values come from spec/interface/project-format.md "outputProfile" and bank-format.md §6
// (bit k of a mask = value k of snd_device_kind / _transport / snd_speaker_layout in snd/types.h),
// never from the build's output. Banks are read back through the runtime's ParseBank, so every
// bank checked here is also one the runtime accepts.
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define OP_HAVE_MXCSR 1
#endif
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "sample_project.hpp"
#include "snd/bank/validate.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/buildtool/output_profile_names.hpp"
#include "snd/id.hpp"
#include "snd/test/aligned_alloc.hpp"
#include "snd/test/test.hpp"

// Checks with a message, then stops the test when false.
#define OP_REQUIRE_MSG(cond, ...)       \
  do {                                  \
    const bool op_ok_ = (cond);         \
    SND_CHECK_MSG(op_ok_, __VA_ARGS__); \
    SND_REQUIRE(op_ok_);                \
  } while (0)

// contract/public/include/snd/types.h, read at run time (CMake passes the absolute path).
#ifndef SND_OP_TYPES_H
#define SND_OP_TYPES_H "contract/public/include/snd/types.h"
#endif

namespace bf = snd::bank_format;
namespace bk = snd::bank;
namespace bt = snd::buildtool;
namespace col = bk::col;
namespace fs = std::filesystem;
using snd::HashId;

namespace {

constexpr std::uint32_t Bit(std::uint32_t v) { return 1u << v; }

// A parsed bank (64-byte aligned copy kept alive with the view).
class Parsed {
 public:
  explicit Parsed(const std::vector<std::uint8_t>& bytes) : size_(bytes.size()) {
    data_ = static_cast<std::uint8_t*>(snd::test::AlignedAlloc64(bytes.size() + 64));
    std::memcpy(data_, bytes.data(), bytes.size());
    bk::ParseOptions o;
    o.platform = bf::kPlatformLinux;
    result = bk::ParseBank(data_, size_, o, &view, &error);
  }
  ~Parsed() { snd::test::AlignedFree(data_); }
  Parsed(const Parsed&) = delete;
  Parsed& operator=(const Parsed&) = delete;
  bk::BankView view;
  bk::ParseError error;
  snd_result result = SND_ERR_CORRUPT;

 private:
  std::uint8_t* data_ = nullptr;
  std::size_t size_ = 0;
};

bt::BuildOptions Options(const fs::path& proj, const std::string& out) {
  bt::BuildOptions o;
  o.projectDir = proj.string();
  o.outDir = (proj.parent_path() / out).string();
  o.platform = bf::kPlatformLinux;
  return o;
}

std::string Dump(const bt::Diagnostics& d) {
  std::string s;
  for (const bt::Diagnostic& x : d.items()) s += bt::Diagnostics::Format(x) + "\n";
  return s;
}

// A diagnostic of the severity whose file and message contain the given texts.
bool Has(const bt::Diagnostics& d, bt::Severity sev, const std::string& file, const std::string& text) {
  for (const bt::Diagnostic& x : d.items()) {
    if (x.severity == sev && x.file.find(file) != std::string::npos && x.message.find(text) != std::string::npos) {
      return true;
    }
  }
  return false;
}

std::string Profile(const std::string& name, const std::string& members, const std::string& guidTail) {
  return "{\"type\": \"outputProfile\", \"guid\": \"5a0e0000-0000-4000-8000-" + guidTail + "\", \"name\": \"" + name +
         "\"" + (members.empty() ? "" : ", " + members) + "}";
}

std::string Guid12(std::uint32_t n) {
  char b[16];
  std::snprintf(b, sizeof(b), "%012x", 0x200u + n);
  return b;
}

// Builds the sample project with one extra profile file; returns the build result.
bool BuildWith(const std::string& tag, const std::string& rel, const std::string& json, bt::Diagnostics* d) {
  const fs::path proj = sample::MakeProject(tag);
  sample::WriteText(proj / rel, json);
  bt::BuildResult r;
  return bt::Build(Options(proj, "out"), *d, &r);
}

}  // namespace

SND_TEST(OutputProfileNames, TablesMatchTheContract) {
  namespace n = bt::output_profile;
  std::uint32_t v = 99;
  SND_CHECK(n::FindDeviceKind("bluetoothHeadphones", &v) && v == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES);
  SND_CHECK(n::FindDeviceKind("builtinSpeaker", &v) && v == SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK(n::FindDeviceKind("hdmi", &v) && v == SND_DEVICE_KIND_HDMI);
  SND_CHECK(n::FindDeviceKind("virtual", &v) && v == SND_DEVICE_KIND_VIRTUAL);
  SND_CHECK(n::FindTransport("displayPort", &v) && v == SND_DEVICE_TRANSPORT_DISPLAYPORT);
  SND_CHECK(n::FindTransport("bluetoothLe", &v) && v == SND_DEVICE_TRANSPORT_BLUETOOTH_LE);
  SND_CHECK(n::FindSpeakerLayout("surround5", &v) && v == SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK(n::FindSpatialMode("binaural", &v) && v == SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK(n::FindLatencyPolicy("devicePlusOffset", &v) && v == SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK(n::FindOutputStage("compactSpeaker", &v) && v == SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK(!n::FindDeviceKind("tv", &v));
  SND_CHECK(!n::FindDeviceKind("Headphones", &v));  // case-sensitive
  SND_CHECK(n::DeviceKindName(SND_DEVICE_KIND_HEARING_AID) == "hearingAid");
  SND_CHECK(n::TransportName(SND_DEVICE_TRANSPORT_FIREWIRE) == "firewire");
  SND_CHECK(n::SpeakerLayoutName(99).empty());
  static_assert(n::FindOutputStage("television", nullptr));
}

SND_TEST(OutputProfileBuild, SampleProjectHasOneRow) {
  const fs::path proj = sample::MakeProject("op-sample");
  bt::BuildResult r;
  bt::Diagnostics d;
  OP_REQUIRE_MSG(bt::Build(Options(proj, "out"), d, &r), "%s", Dump(d).c_str());
  const fs::path out = proj.parent_path() / "out";
  const std::vector<std::uint8_t> commonBytes = sample::ReadFile(out / "Common.sndb");
  Parsed common(commonBytes);
  SND_REQUIRE_EQ(common.result, SND_OK);
  const bk::BankView& v = common.view;
  SND_CHECK_EQ(v.header().formatMinor, bf::kFormatMinor);  // 2 when OPRF came (2.2); 3 since 1.4 (D-246)
  SND_REQUIRE_EQ(v.Rows(bf::chunk::OPRF), 1u);
  // outputProfiles/Headphones.json (project-format.md example values).
  SND_CHECK_EQ(v.Column<col::OPRF_id>()[0], HashId("Headphones"));
  SND_CHECK_EQ(v.Column<col::OPRF_kindMask>()[0],
               Bit(SND_DEVICE_KIND_HEADPHONES) | Bit(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES));
  SND_CHECK_EQ(v.Column<col::OPRF_transportMask>()[0],
               Bit(SND_DEVICE_TRANSPORT_BLUETOOTH) | Bit(SND_DEVICE_TRANSPORT_BLUETOOTH_LE));
  SND_CHECK_EQ(v.Column<col::OPRF_layoutMask>()[0], 0u);
  SND_CHECK_EQ(v.Column<col::OPRF_snapshot>()[0], HashId("Pause"));
  SND_CHECK_EQ(v.Column<col::OPRF_spatialMode>()[0], SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(v.Column<col::OPRF_latencyPolicy>()[0], SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_EQ(v.Column<col::OPRF_latencyOffsetMs>()[0], 40.0f);
  SND_CHECK_EQ(v.Column<col::OPRF_stagePreset>()[0], SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(v.Column<col::OPRF_stageAmount>()[0], 1.0f);
  SND_CHECK_EQ(v.Column<col::OPRF_transitionMs>()[0], 300.0f);
  SND_CHECK_EQ(v.Column<col::OPRF_priority>()[0], 0u);
  SND_CHECK_EQ(v.Column<col::OPRF_flags>()[0], 0u);
  // Name and GUID (dev build) of kind OutputProfile.
  SND_CHECK(v.Name(HashId("Headphones")) != nullptr && std::strcmp(v.Name(HashId("Headphones")), "Headphones") == 0);
  bool named = false;
  const auto nid = v.Column<col::NAME_id>();
  for (std::uint32_t i = 0; i < nid.rows(); ++i) {
    named = named || (nid[i] == HashId("Headphones") &&
                      v.Column<col::NAME_kind>()[i] == static_cast<std::uint32_t>(bf::NameKind::OutputProfile));
  }
  SND_CHECK(named);
  std::uint64_t lo = 0, hi = 0;
  SND_CHECK(v.Guid(HashId("Headphones"), &lo, &hi));
  SND_CHECK_EQ(hi, 0x5a0e000000004000ull);
  SND_CHECK_EQ(lo, 0x8000000000000101ull);
  // Only the profile's bank carries it.
  Parsed level(sample::ReadFile(out / "Level1.sndb"));
  SND_REQUIRE_EQ(level.result, SND_OK);
  SND_CHECK_EQ(level.view.Rows(bf::chunk::OPRF), 0u);
  // ids.json and the game header.
  const std::vector<std::uint8_t> ids = sample::ReadFile(out / "ids.json");
  const std::string idsText(ids.begin(), ids.end());
  SND_CHECK(idsText.find("\"kind\": \"outputProfile\"") != std::string::npos);
  SND_CHECK(idsText.find("\"name\": \"Headphones\"") != std::string::npos);
  const std::vector<std::uint8_t> hdr = sample::ReadFile(out / "sonus_ids.h");
  const std::string h(hdr.begin(), hdr.end());
  SND_CHECK(h.find("static_assert(outputProfile::id_Headphones == snd::HashId(\"Headphones\"));") != std::string::npos);
  // Without the profile the bank has no OPRF (the chunk is written only with rows).
  fs::remove_all(proj / "outputProfiles");
  bt::BuildResult r2;
  bt::Diagnostics d2;
  SND_REQUIRE(bt::Build(Options(proj, "out2"), d2, &r2));
  const std::vector<std::uint8_t> plain = sample::ReadFile(proj.parent_path() / "out2" / "Common.sndb");
  Parsed p2(plain);
  SND_REQUIRE_EQ(p2.result, SND_OK);
  SND_CHECK(!p2.view.HasChunk(bf::chunk::OPRF));
  snd::test::Note("sample Common.sndb: %zu bytes without the profile, %zu with it", plain.size(), commonBytes.size());
}

SND_TEST(OutputProfileBuild, DeterministicAndOrderIndependent) {
  const fs::path proj = sample::MakeProject("op-determinism");
  sample::WriteText(proj / "outputProfiles/Speakers.json",
                    Profile("Speakers", "\"bank\": \"Common\", \"deviceKinds\": [\"speakers\"], \"priority\": 3", Guid12(1)));
  sample::WriteText(proj / "outputProfiles/Tv.json",
                    Profile("Tv", "\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"stage\": \"television\"", Guid12(2)));
  bt::BuildResult r1, r2, r3;
  bt::Diagnostics d1, d2, d3;
  SND_REQUIRE(bt::Build(Options(proj, "out1"), d1, &r1));
  SND_REQUIRE(bt::Build(Options(proj, "out2"), d2, &r2));
  const std::vector<std::uint8_t> a = sample::ReadFile(proj.parent_path() / "out1" / "Common.sndb");
  SND_CHECK(a == sample::ReadFile(proj.parent_path() / "out2" / "Common.sndb"));
  // Rows in name order, whatever the files are called or where they are.
  Parsed p(a);
  SND_REQUIRE_EQ(p.result, SND_OK);
  SND_REQUIRE_EQ(p.view.Rows(bf::chunk::OPRF), 3u);
  SND_CHECK_EQ(p.view.Column<col::OPRF_id>()[0], HashId("Headphones"));
  SND_CHECK_EQ(p.view.Column<col::OPRF_id>()[1], HashId("Speakers"));
  SND_CHECK_EQ(p.view.Column<col::OPRF_id>()[2], HashId("Tv"));
  fs::rename(proj / "outputProfiles/Tv.json", proj / "events/aaa.json");
  fs::rename(proj / "outputProfiles/Headphones.json", proj / "zz_last.json");
  SND_REQUIRE(bt::Build(Options(proj, "out3"), d3, &r3));
  SND_CHECK(a == sample::ReadFile(proj.parent_path() / "out3" / "Common.sndb"));
}

SND_TEST(OutputProfileBuild, MemberErrors) {
  const struct {
    const char* members;
    const char* text;
  } cases[] = {
      {"\"bank\": \"Common\"", "outputProfile needs \"deviceKinds\""},
      {"\"bank\": \"Common\", \"deviceKinds\": []", "\"deviceKinds\" must not be empty"},
      {"\"bank\": \"Common\", \"deviceKinds\": \"headphones\"", "\"deviceKinds\" must be an array of names"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"tv\"]", "unknown deviceKinds name 'tv'"},
      {"\"bank\": \"Common\", \"deviceKinds\": [4]", "unknown deviceKinds name (non-string)"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"transports\": [\"wifi\"]", "unknown transports name 'wifi'"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"5.1\"]",
       "unknown speakerLayouts name '5.1'"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"spatial\": \"surround\"", "\"spatial\" must be one of"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"latency\": \"auto\"", "\"latency\" must be one of"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"stage\": \"tv\"", "\"stage\" must be one of"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"latencyOffsetMs\": 1000.5",
       "\"latencyOffsetMs\" must be in [-1000, 1000]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"latencyOffsetMs\": -1001",
       "\"latencyOffsetMs\" must be in [-1000, 1000]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"latencyOffsetMs\": \"40\"",
       "\"latencyOffsetMs\" must be a finite number"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"latencyOffsetMs\": 1e999",
       "\"latencyOffsetMs\" must be a finite number"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"stageAmount\": 1.0001", "\"stageAmount\" must be in [0, 1]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"stageAmount\": -0.5", "\"stageAmount\" must be in [0, 1]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"transitionMs\": -1", "\"transitionMs\" must be in [0, 10000]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"transitionMs\": 10000.5",
       "\"transitionMs\" must be in [0, 10000]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"priority\": 4294967296",
       "\"priority\" must be an integer in [0, 4294967295]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"priority\": -1",
       "\"priority\" must be an integer in [0, 4294967295]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"priority\": 1.5",
       "\"priority\" must be an integer in [0, 4294967295]"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"snapshot\": \"NoSuch\"", "unknown snapshot 'NoSuch'"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"snapshot\": \"SFX\"", "unknown snapshot 'SFX'"},
  };
  std::uint32_t i = 0;
  for (const auto& c : cases) {
    bt::Diagnostics d;
    const bool ok = BuildWith("op-err" + std::to_string(i++), "outputProfiles/Bad.json", Profile("Bad", c.members, Guid12(9)), &d);
    SND_CHECK_MSG(!ok, "%s: the build succeeded", c.members);
    SND_CHECK_MSG(Has(d, bt::Severity::Error, "outputProfiles/Bad.json", c.text), "%s: no error '%s' in\n%s", c.members,
                  c.text, Dump(d).c_str());
  }
  // The extremes of every range are accepted.
  bt::Diagnostics d;
  SND_CHECK_MSG(BuildWith("op-edges", "outputProfiles/Edge.json",
                          Profile("Edge",
                                  "\"bank\": \"Common\", \"deviceKinds\": [\"unknown\", \"virtual\"], "
                                  "\"transports\": [\"unknown\", \"virtual\"], \"speakerLayouts\": [\"other\"], "
                                  "\"spatial\": \"inherit\", \"latency\": \"offsetOnly\", \"latencyOffsetMs\": -1000, "
                                  "\"stage\": \"compactSpeaker\", \"stageAmount\": 0, \"transitionMs\": 10000, "
                                  "\"priority\": 4294967295",
                                  Guid12(10)),
                          &d),
                "%s", Dump(d).c_str());
}

SND_TEST(OutputProfileBuild, SnapshotMustBeInAReachableBank) {
  // A snapshot without "bank" is never emitted: the row would carry an id no bank defines.
  {
    const fs::path proj = sample::MakeProject("op-nobank-snap");
    sample::WriteText(proj / "snapshots/Loose.json",
                      "{\"type\": \"snapshot\", \"guid\": \"5a0e0000-0000-4000-8000-000000000301\", \"name\": \"Loose\","
                      " \"values\": []}");
    sample::WriteText(proj / "outputProfiles/P.json",
                      Profile("P", "\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"snapshot\": \"Loose\"", Guid12(3)));
    bt::BuildResult r;
    bt::Diagnostics d;
    SND_CHECK(!bt::Build(Options(proj, "out"), d, &r));
    SND_CHECK_MSG(Has(d, bt::Severity::Error, "outputProfiles/P.json",
                      "outputProfile 'P' maps snapshot 'Loose', which is in no bank"),
                  "%s", Dump(d).c_str());
  }
  // Level1 depends on Common, not the other way round: a Common profile cannot use a Level1 snapshot.
  {
    const fs::path proj = sample::MakeProject("op-unreachable");
    sample::WriteText(proj / "snapshots/LevelMix.json",
                      "{\"type\": \"snapshot\", \"guid\": \"5a0e0000-0000-4000-8000-000000000302\", \"name\": \"LevelMix\","
                      " \"bank\": \"Level1\", \"values\": []}");
    sample::WriteText(proj / "outputProfiles/P.json",
                      Profile("P", "\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"snapshot\": \"LevelMix\"", Guid12(4)));
    bt::BuildResult r;
    bt::Diagnostics d;
    SND_CHECK(!bt::Build(Options(proj, "out"), d, &r));
    SND_CHECK_MSG(Has(d, bt::Severity::Error, "outputProfiles/P.json",
                      "snapshot 'LevelMix' belongs to bank 'Level1' but bank 'Common' does not depend on it"),
                  "%s", Dump(d).c_str());
    // The other way round is fine: a Level1 profile uses Common's snapshot (reachable dependency), by GUID too.
    sample::WriteText(proj / "outputProfiles/P.json",
                      Profile("P",
                              "\"bank\": \"Level1\", \"deviceKinds\": [\"hdmi\"], "
                              "\"snapshot\": \"5a0e0000-0000-4000-8000-00000000000d\"",
                              Guid12(4)));
    bt::Diagnostics d2;
    OP_REQUIRE_MSG(bt::Build(Options(proj, "out2"), d2, &r), "%s", Dump(d2).c_str());
    Parsed level(sample::ReadFile(proj.parent_path() / "out2" / "Level1.sndb"));
    SND_REQUIRE_EQ(level.result, SND_OK);
    SND_REQUIRE_EQ(level.view.Rows(bf::chunk::OPRF), 1u);
    SND_CHECK_EQ(level.view.Column<col::OPRF_snapshot>()[0], HashId("Pause"));
  }
}

SND_TEST(OutputProfileBuild, BankLimitsAndWarnings) {
  // 65 profiles in one bank: error (the runtime reads at most 64).
  {
    const fs::path proj = sample::MakeProject("op-65");
    for (std::uint32_t i = 0; i < 64; ++i) {  // + the sample's Headphones = 65
      const std::string n = "P" + std::to_string(100 + i);
      sample::WriteText(proj / ("outputProfiles/" + n + ".json"),
                        Profile(n, "\"bank\": \"Common\", \"deviceKinds\": [\"lineOut\"], \"priority\": " +
                                       std::to_string(i),
                                Guid12(100 + i)));
    }
    bt::BuildResult r;
    bt::Diagnostics d;
    SND_CHECK(!bt::Build(Options(proj, "out"), d, &r));
    SND_CHECK_MSG(Has(d, bt::Severity::Error, "outputProfiles/", "bank 'Common' has more than 64 output profiles"), "%s",
                  Dump(d).c_str());
    // 64 is fine.
    fs::remove(proj / "outputProfiles/P163.json");
    bt::Diagnostics d2;
    SND_CHECK_MSG(bt::Build(Options(proj, "out2"), d2, &r), "%s", Dump(d2).c_str());
    Parsed common(sample::ReadFile(proj.parent_path() / "out2" / "Common.sndb"));
    SND_REQUIRE_EQ(common.result, SND_OK);
    SND_CHECK_EQ(common.view.Rows(bf::chunk::OPRF), 64u);
  }
  // A profile without "bank": warning, in no bank.
  {
    bt::Diagnostics d;
    SND_CHECK(BuildWith("op-nobank", "outputProfiles/Loose.json", Profile("Loose", "\"deviceKinds\": [\"hdmi\"]", Guid12(5)),
                        &d));
    SND_CHECK_MSG(Has(d, bt::Severity::Warning, "outputProfiles/Loose.json",
                      "outputProfile without \"bank\" is not built into any bank"),
                  "%s", Dump(d).c_str());
  }
  // Same device, same specificity and priority: the earlier name wins (warning on the later one).
  {
    bt::Diagnostics d;
    SND_CHECK(BuildWith("op-tie", "outputProfiles/Zz.json",
                        Profile("Zz",
                                "\"bank\": \"Common\", \"deviceKinds\": [\"headphones\"], "
                                "\"transports\": [\"bluetoothLe\"]",
                                Guid12(6)),
                        &d));
    SND_CHECK_MSG(Has(d, bt::Severity::Warning, "outputProfiles/Zz.json",
                      "outputProfile 'Zz' and 'Headphones' of bank 'Common' match the same device (kind 'headphones') "
                      "with the same specificity and priority: 'Headphones' wins by name order"),
                  "%s", Dump(d).c_str());
  }
  // No warning when they cannot match the same device or differ in priority / specificity.
  for (const char* members : {"\"bank\": \"Common\", \"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"]",
                              "\"bank\": \"Common\", \"deviceKinds\": [\"headphones\"], \"transports\": [\"bluetooth\"], "
                              "\"priority\": 1",
                              "\"bank\": \"Common\", \"deviceKinds\": [\"headphones\"]",
                              "\"bank\": \"Common\", \"deviceKinds\": [\"speakers\"], \"transports\": [\"bluetooth\"]"}) {
    bt::Diagnostics d;
    SND_CHECK(BuildWith("op-notie", "outputProfiles/Zz.json", Profile("Zz", members, Guid12(7)), &d));
    SND_CHECK_MSG(!d.Contains("wins by name order"), "%s\n%s", members, Dump(d).c_str());
  }
}

SND_TEST(OutputProfileBuild, AliasesAndUnknownMembers) {
  const fs::path proj = sample::MakeProject("op-alias");
  sample::WriteText(proj / "outputProfiles/Headphones.json",
                    "{\"type\": \"outputProfile\", \"guid\": \"5a0e0000-0000-4000-8000-000000000101\", "
                    "\"name\": \"HeadphonesBt\", \"aliases\": [\"Headphones\"], \"bank\": \"Common\", "
                    "\"deviceKinds\": [\"headphones\"], \"typo\": 1}");
  bt::BuildResult r;
  bt::Diagnostics d;
  OP_REQUIRE_MSG(bt::Build(Options(proj, "out"), d, &r), "%s", Dump(d).c_str());
  SND_CHECK(d.Contains("unknown member \"typo\" ignored"));
  Parsed common(sample::ReadFile(proj.parent_path() / "out" / "Common.sndb"));
  SND_REQUIRE_EQ(common.result, SND_OK);
  SND_CHECK_EQ(common.view.Column<col::OPRF_id>()[0], HashId("HeadphonesBt"));
  SND_CHECK_EQ(common.view.ResolveAlias(HashId("Headphones")), HashId("HeadphonesBt"));
  // A second object of the kind with the same name is an error.
  sample::WriteText(proj / "outputProfiles/Copy.json",
                    Profile("HeadphonesBt", "\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"]", Guid12(8)));
  bt::Diagnostics d2;
  SND_CHECK(!bt::Build(Options(proj, "out2"), d2, &r));
}

// The names tables of output_profile_names.hpp against snd/types.h, read at run time: every
// `#define <prefix>NAME <n>u` of each of the six families has exactly one entry of value n in its
// table. A value appended to the contract without a name fails here and names the table to extend
// (the contract's own test, contract_indep13_test, notices the new define but not the table).
SND_TEST(OutputProfileNames, TablesCoverEveryValueOfTypesH) {
  namespace n = bt::output_profile;
  std::ifstream in(SND_OP_TYPES_H);
  OP_REQUIRE_MSG(in.good(), "cannot read %s", SND_OP_TYPES_H);
  std::vector<std::pair<std::string, std::uint32_t>> defines;  // macro name, value
  std::string line;
  while (std::getline(in, line)) {
    std::istringstream ls(line);
    std::string hash, name, value;
    if (!(ls >> hash >> name >> value) || hash != "#define") continue;
    if (value.empty() || value.back() != 'u' || value.find_first_not_of("0123456789") != value.size() - 1) continue;
    defines.emplace_back(name, static_cast<std::uint32_t>(std::strtoul(value.c_str(), nullptr, 10)));
  }
  struct Family {
    const char* prefix;
    const char* table;
    const n::NameValue* entries;
    std::size_t count;
  };
  const Family families[] = {
      {"SND_DEVICE_KIND_", "kDeviceKinds", n::kDeviceKinds, std::size(n::kDeviceKinds)},
      {"SND_DEVICE_TRANSPORT_", "kTransports", n::kTransports, std::size(n::kTransports)},
      {"SND_SPEAKER_LAYOUT_", "kSpeakerLayouts", n::kSpeakerLayouts, std::size(n::kSpeakerLayouts)},
      {"SND_SPATIAL_MODE_", "kSpatialModes", n::kSpatialModes, std::size(n::kSpatialModes)},
      {"SND_LATENCY_POLICY_", "kLatencyPolicies", n::kLatencyPolicies, std::size(n::kLatencyPolicies)},
      {"SND_OUTPUT_STAGE_", "kOutputStages", n::kOutputStages, std::size(n::kOutputStages)},
  };
  std::size_t total = 0;
  for (const Family& f : families) {
    std::size_t found = 0;
    for (const auto& [name, value] : defines) {
      if (name.rfind(f.prefix, 0) != 0) continue;
      ++found;
      std::size_t hits = 0;
      for (std::size_t i = 0; i < f.count; ++i) hits += f.entries[i].value == value ? 1u : 0u;
      SND_CHECK_MSG(hits == 1u,
                    "%s = %u (types.h) has %zu entries in %s: extend buildtool/include/snd/buildtool/"
                    "output_profile_names.hpp (%s) and the name list in spec/interface/project-format.md",
                    name.c_str(), value, hits, f.table, f.table);
    }
    SND_CHECK_MSG(found == f.count,
                  "types.h defines %zu values with prefix %s, table %s has %zu entries: extend "
                  "buildtool/include/snd/buildtool/output_profile_names.hpp (%s)",
                  found, f.prefix, f.table, f.count, f.table);
    total += found;
  }
  SND_CHECK_EQ(total, 50u);  // 18 kinds + 14 transports + 7 layouts + 3 + 4 + 4 (types.h of contract 1.3)
}

// JSON null in an outputProfile (project-format.md "outputProfile"): an optional member written as
// null is the same as the member left out (its default); deviceKinds: null is the same error as a
// missing deviceKinds; aliases: null and a null item inside an array are errors; a duplicate key is an
// error whatever its value.
SND_TEST(OutputProfileBuild, NullMembers) {
  // Every optional member null: the row holds the defaults of the column table (project-format.md):
  // masks 0, no snapshot, inherit, latencyOffsetMs 0, stageAmount 1, transitionMs -1, priority 0.
  {
    const fs::path proj = sample::MakeProject("op-null-row");
    sample::WriteText(proj / "outputProfiles/Nul.json",
                      Profile("Nul",
                              "\"bank\": \"Common\", \"deviceKinds\": [\"lineOut\"], \"transports\": null, "
                              "\"speakerLayouts\": null, \"snapshot\": null, \"spatial\": null, \"latency\": null, "
                              "\"latencyOffsetMs\": null, \"stage\": null, \"stageAmount\": null, "
                              "\"transitionMs\": null, \"priority\": null, \"notes\": null",
                              Guid12(21)));
    bt::BuildResult r;
    bt::Diagnostics d;
    OP_REQUIRE_MSG(bt::Build(Options(proj, "out"), d, &r), "%s", Dump(d).c_str());
    for (const bt::Diagnostic& x : d.items()) {  // no warning either
      SND_CHECK_MSG(x.file.find("Nul.json") == std::string::npos, "%s", Dump(d).c_str());
    }
    Parsed common(sample::ReadFile(proj.parent_path() / "out" / "Common.sndb"));
    SND_REQUIRE_EQ(common.result, SND_OK);
    const bk::BankView& v = common.view;
    std::uint32_t row = 0xFFFFFFFFu;
    for (std::uint32_t i = 0; i < v.Rows(bf::chunk::OPRF); ++i) {
      if (v.Column<col::OPRF_id>()[i] == HashId("Nul")) row = i;
    }
    SND_REQUIRE(row != 0xFFFFFFFFu);
    SND_CHECK_EQ(v.Column<col::OPRF_kindMask>()[row], Bit(SND_DEVICE_KIND_LINE_OUT));
    SND_CHECK_EQ(v.Column<col::OPRF_transportMask>()[row], 0u);
    SND_CHECK_EQ(v.Column<col::OPRF_layoutMask>()[row], 0u);
    SND_CHECK_EQ(v.Column<col::OPRF_snapshot>()[row], 0u);
    SND_CHECK_EQ(v.Column<col::OPRF_spatialMode>()[row], SND_SPATIAL_MODE_INHERIT);
    SND_CHECK_EQ(v.Column<col::OPRF_latencyPolicy>()[row], SND_LATENCY_POLICY_INHERIT);
    SND_CHECK_EQ(v.Column<col::OPRF_latencyOffsetMs>()[row], 0.0f);
    SND_CHECK_EQ(v.Column<col::OPRF_stagePreset>()[row], SND_OUTPUT_STAGE_INHERIT);
    SND_CHECK_EQ(v.Column<col::OPRF_stageAmount>()[row], 1.0f);
    SND_CHECK_EQ(v.Column<col::OPRF_transitionMs>()[row], -1.0f);
    SND_CHECK_EQ(v.Column<col::OPRF_priority>()[row], 0u);
    // The same bank as with the members left out.
    sample::WriteText(proj / "outputProfiles/Nul.json",
                      Profile("Nul", "\"bank\": \"Common\", \"deviceKinds\": [\"lineOut\"]", Guid12(21)));
    bt::Diagnostics d2;
    OP_REQUIRE_MSG(bt::Build(Options(proj, "out2"), d2, &r), "%s", Dump(d2).c_str());
    SND_CHECK(sample::ReadFile(proj.parent_path() / "out" / "Common.sndb") ==
              sample::ReadFile(proj.parent_path() / "out2" / "Common.sndb"));
  }
  // "bank": null is a profile without a bank (the warning of a missing "bank").
  {
    bt::Diagnostics d;
    SND_CHECK_MSG(BuildWith("op-null-bank", "outputProfiles/Loose.json",
                            Profile("Loose", "\"bank\": null, \"deviceKinds\": [\"hdmi\"]", Guid12(23)), &d),
                  "%s", Dump(d).c_str());
    SND_CHECK_MSG(Has(d, bt::Severity::Warning, "outputProfiles/Loose.json",
                      "outputProfile without \"bank\" is not built into any bank"),
                  "%s", Dump(d).c_str());
  }
  // Errors.
  const struct {
    const char* members;
    const char* text;
  } errors[] = {
      {"\"bank\": \"Common\", \"deviceKinds\": null", "outputProfile needs \"deviceKinds\""},
      {"\"bank\": \"Common\", \"deviceKinds\": [null]", "unknown deviceKinds name (non-string)"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\", null]", "unknown deviceKinds name (non-string)"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"transports\": [null]", "unknown transports name (non-string)"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [null]",
       "unknown speakerLayouts name (non-string)"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"aliases\": null", "\"aliases\" must be an array of strings"},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"stageAmount\": null, \"stageAmount\": 0.5",
       "duplicate member \"stageAmount\""},
      {"\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], \"transitionMs\": null, \"transitionMs\": null",
       "duplicate member \"transitionMs\""},
  };
  std::uint32_t i = 0;
  for (const auto& c : errors) {
    bt::Diagnostics d;
    const bool ok =
        BuildWith("op-null-err" + std::to_string(i++), "outputProfiles/Bad.json", Profile("Bad", c.members, Guid12(22)), &d);
    SND_CHECK_MSG(!ok, "%s: the build succeeded", c.members);
    SND_CHECK_MSG(Has(d, bt::Severity::Error, "outputProfiles/Bad.json", c.text), "%s: no error '%s' in\n%s", c.members,
                  c.text, Dump(d).c_str());
  }
}

// A renamed profile (project-format.md §5, bank-format.md NAME): the NAME row of the alias carries
// the current id (kind = Alias, the string is the old name), like every other kind; the old id
// appears only in ALIS (old id -> current id, kind = OutputProfile).
SND_TEST(OutputProfileBuild, AliasRowsCarryTheCurrentId) {
  const fs::path proj = sample::MakeProject("op-alias-id");
  sample::WriteText(proj / "outputProfiles/Headphones.json",
                    "{\"type\": \"outputProfile\", \"guid\": \"5a0e0000-0000-4000-8000-000000000101\", "
                    "\"name\": \"Cans\", \"aliases\": [\"Headphones\", \"HeadphonesOld\"], \"bank\": \"Common\", "
                    "\"deviceKinds\": [\"headphones\"]}");
  bt::BuildResult r;
  bt::Diagnostics d;
  OP_REQUIRE_MSG(bt::Build(Options(proj, "out"), d, &r), "%s", Dump(d).c_str());
  Parsed common(sample::ReadFile(proj.parent_path() / "out" / "Common.sndb"));
  SND_REQUIRE_EQ(common.result, SND_OK);
  const bk::BankView& v = common.view;
  const snd::Id now = HashId("Cans");
  // NAME: one row of kind OutputProfile for the current name, one of kind Alias per old name.
  const auto nid = v.Column<col::NAME_id>();
  const auto nkind = v.Column<col::NAME_kind>();
  const auto nstr = v.Column<col::NAME_stringOffset>();
  std::uint32_t current = 0, aliases = 0;
  for (std::uint32_t i = 0; i < nid.rows(); ++i) {
    const char* text = v.String(nstr[i]);
    SND_REQUIRE(text != nullptr);
    const std::string t(text);
    if (t == "Cans") {
      ++current;
      SND_CHECK_EQ(nid[i], now);
      SND_CHECK_EQ(nkind[i], static_cast<std::uint32_t>(bf::NameKind::OutputProfile));
    } else if (t == "Headphones" || t == "HeadphonesOld") {
      ++aliases;
      SND_CHECK_MSG(nid[i] == now, "NAME alias row '%s': id %08x, expected the current id %08x (not %08x)", text, nid[i],
                    now, HashId(t.c_str()));
      SND_CHECK_EQ(nkind[i], static_cast<std::uint32_t>(bf::NameKind::Alias));
    }
  }
  SND_CHECK_EQ(current, 1u);
  SND_CHECK_EQ(aliases, 2u);
  // ALIS: old id -> current id, kind OutputProfile.
  const auto oldId = v.Column<col::ALIS_oldId>();
  const auto aid = v.Column<col::ALIS_id>();
  const auto akind = v.Column<col::ALIS_kind>();
  std::uint32_t renames = 0;
  for (std::uint32_t i = 0; i < oldId.rows(); ++i) {
    if (oldId[i] != HashId("Headphones") && oldId[i] != HashId("HeadphonesOld")) continue;
    ++renames;
    SND_CHECK_EQ(aid[i], now);
    SND_CHECK_EQ(akind[i], static_cast<std::uint32_t>(bf::NameKind::OutputProfile));
  }
  SND_CHECK_EQ(renames, 2u);
  SND_CHECK_EQ(v.ResolveAlias(HashId("Headphones")), now);
  SND_CHECK_EQ(v.ResolveAlias(HashId("HeadphonesOld")), now);
  SND_CHECK_EQ(v.Column<col::OPRF_id>()[0], now);
}

// --- the reader does not depend on the calling thread's FTZ/DAZ (STATUS.md 5, 09: ranges are read as real
//     numbers, a value below 0 is below 0, -0 is 0; the bank bytes are those without FTZ) ------------------

namespace {

// Runs f with FTZ+DAZ (MXCSR bits 15 and 6) on the calling thread when `ftzDaz`, after checking that DAZ
// is really on; false when it could not be set (no MXCSR on this CPU): that half is then not run.
template <class F>
bool WithFtzDaz(bool ftzDaz, F f) {
#if defined(OP_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  if (ftzDaz) {
    _mm_setcsr(saved | 0x8040u);
    volatile float sub = std::bit_cast<float>(0x80000001u);
    volatile float tiny = 1e-30f;
    const float product = tiny * tiny;  // 1e-60 underflows: FTZ gives exactly 0
    if (!(sub == 0.0f) || std::bit_cast<std::uint32_t>(product) != 0u) {
      _mm_setcsr(saved);
      return false;
    }
  }
  f();
  _mm_setcsr(saved);
  return true;
#else
  if (ftzDaz) return false;
  f();
  return true;
#endif
}

struct OprfFloats {
  std::uint32_t latencyOffsetMs = 0, stageAmount = 0, transitionMs = 0;  // bits
};

// Builds the sample project plus one profile "Fz" in bank Common; on success reads its float columns.
bool BuildFloats(const std::string& tag, const std::string& members, OprfFloats* out, bt::Diagnostics* d) {
  const fs::path proj = sample::MakeProject(tag);
  sample::WriteText(proj / "outputProfiles/Fz.json",
                    Profile("Fz", "\"bank\": \"Common\", \"deviceKinds\": [\"hdmi\"], " + members, Guid12(31)));
  bt::BuildResult r;
  if (!bt::Build(Options(proj, "out"), *d, &r)) return false;
  Parsed common(sample::ReadFile(proj.parent_path() / "out" / "Common.sndb"));
  if (common.result != SND_OK) return false;
  const bk::BankView& v = common.view;
  for (std::uint32_t i = 0; i < v.Rows(bf::chunk::OPRF); ++i) {
    if (v.Column<col::OPRF_id>()[i] != HashId("Fz")) continue;
    out->latencyOffsetMs = std::bit_cast<std::uint32_t>(v.Column<col::OPRF_latencyOffsetMs>()[i]);
    out->stageAmount = std::bit_cast<std::uint32_t>(v.Column<col::OPRF_stageAmount>()[i]);
    out->transitionMs = std::bit_cast<std::uint32_t>(v.Column<col::OPRF_transitionMs>()[i]);
    return true;
  }
  return false;
}

}  // namespace

SND_TEST(OutputProfileBuild, RangesDoNotDependOnDaz) {
  // Double subnormals below 0 (-4.9e-324 is the smallest negative double, -2.2250738585072009e-308 the
  // largest negative double subnormal) are below 0: an error in every member whose range starts at 0.
  // Bounds and -0 are in range, with DAZ on as off.
  const struct {
    const char* member;
    const char* text;  // "" = accepted
  } cases[] = {
      {"\"stageAmount\": -4.9e-324", "\"stageAmount\" must be in [0, 1]"},
      {"\"stageAmount\": -2.2250738585072009e-308", "\"stageAmount\" must be in [0, 1]"},
      {"\"transitionMs\": -4.9e-324", "\"transitionMs\" must be in [0, 10000]"},
      {"\"transitionMs\": -2.2250738585072009e-308", "\"transitionMs\" must be in [0, 10000]"},
      {"\"stageAmount\": -0", ""},
      {"\"transitionMs\": -0.0", ""},
      {"\"stageAmount\": 4.9e-324", ""},
      {"\"latencyOffsetMs\": -4.9e-324", ""},
      {"\"stageAmount\": 0, \"transitionMs\": 0", ""},
      {"\"stageAmount\": 1, \"transitionMs\": 10000, \"latencyOffsetMs\": -1000", ""},
      {"\"latencyOffsetMs\": 1000", ""},
  };
  std::uint32_t n = 0;
  for (const bool daz : {false, true}) {
    const bool ran = WithFtzDaz(daz, [&] {
      for (const auto& c : cases) {
        bt::Diagnostics d;
        OprfFloats f;
        const bool ok = BuildFloats("op-daz-range" + std::to_string(n++), c.member, &f, &d);
        if (*c.text == '\0') {
          SND_CHECK_MSG(ok, "%s, DAZ %s: refused\n%s", c.member, daz ? "on" : "off", Dump(d).c_str());
        } else {
          SND_CHECK_MSG(!ok, "%s, DAZ %s: accepted (a bank was written)", c.member, daz ? "on" : "off");
          SND_CHECK_MSG(Has(d, bt::Severity::Error, "outputProfiles/Fz.json", c.text), "%s, DAZ %s: no error '%s' in\n%s",
                        c.member, daz ? "on" : "off", c.text, Dump(d).c_str());
        }
      }
    });
    if (!ran) std::printf("note: FTZ/DAZ could not be set on this CPU: the DAZ-on half is not run\n");
  }
}

SND_TEST(OutputProfileBuild, FloatBytesDoNotDependOnFtz) {
  // The bank holds the value narrowed with IEEE round-to-nearest-even as without FTZ: binary32
  // subnormals keep their bits (1e-40 = 0x000116C2), with FTZ on in the calling thread as off.
  const struct {
    const char* members;
    OprfFloats bits;
  } cases[] = {
      {"\"stageAmount\": 1e-40, \"transitionMs\": 1e-40, \"latencyOffsetMs\": -1e-40",
       {0x800116C2u, 0x000116C2u, 0x000116C2u}},
      // the smallest float subnormal; just below half of it (to 0); exactly half (tie, to even = 0);
      // three halves (tie, to even = 2 units); just below FLT_MIN (rounds up to FLT_MIN)
      {"\"stageAmount\": 1.401298464324817e-45, \"transitionMs\": 7.0e-46, \"latencyOffsetMs\": -7.006492321624085e-46",
       {0x80000000u, 0x00000001u, 0x00000000u}},
      {"\"stageAmount\": 2.1019476964872256e-45, \"transitionMs\": 1.1754942e-38, \"latencyOffsetMs\": -1.1754943e-38",
       {0x80800000u, 0x00000002u, 0x007FFFFFu}},
      {"\"stageAmount\": 4.9e-324, \"transitionMs\": 1.1754943508222875e-38, \"latencyOffsetMs\": -0.5",
       {0xBF000000u, 0x00000000u, 0x00800000u}},
  };
  for (const auto& c : cases) {
    OprfFloats off, on;
    bt::Diagnostics dOff, dOn;
    bool okOff = false, okOn = false;
    WithFtzDaz(false, [&] { okOff = BuildFloats("op-ftz-off", c.members, &off, &dOff); });
    const bool ran = WithFtzDaz(true, [&] { okOn = BuildFloats("op-ftz-on", c.members, &on, &dOn); });
    OP_REQUIRE_MSG(okOff, "%s, FTZ off:\n%s", c.members, Dump(dOff).c_str());
    const OprfFloats* results[] = {&off, ran ? &on : nullptr};
    for (const OprfFloats* r : results) {
      if (r == nullptr) {
        std::printf("note: FTZ/DAZ could not be set on this CPU: the FTZ-on half is not run\n");
        continue;
      }
      if (r == &on) OP_REQUIRE_MSG(okOn, "%s, FTZ on:\n%s", c.members, Dump(dOn).c_str());
      const char* mode = r == &on ? "on" : "off";
      SND_CHECK_MSG(r->latencyOffsetMs == c.bits.latencyOffsetMs, "%s, FTZ %s: latencyOffsetMs 0x%08x, expected 0x%08x",
                    c.members, mode, r->latencyOffsetMs, c.bits.latencyOffsetMs);
      SND_CHECK_MSG(r->stageAmount == c.bits.stageAmount, "%s, FTZ %s: stageAmount 0x%08x, expected 0x%08x", c.members,
                    mode, r->stageAmount, c.bits.stageAmount);
      SND_CHECK_MSG(r->transitionMs == c.bits.transitionMs, "%s, FTZ %s: transitionMs 0x%08x, expected 0x%08x",
                    c.members, mode, r->transitionMs, c.bits.transitionMs);
    }
  }
}
