// Independent tests of the project object `outputProfile` -> bank chunk OPRF (bank format 2.2, D-233 /
// D-234). Written from spec/interface/project-format.md (the outputProfile section: members, defaults,
// ranges, errors, warnings; §3 bank assignment) and bank-format.md §6 / §6.1, not from the emitter.
// Name -> value expectations come from the SND_* constants of snd/types.h; the name lists are copied
// from project-format.md (not from output_profile_names.hpp, which is under test).
//
// Projects are held in memory (ProjectSource) and built into memory (memoryOutput); banks are read
// back with the runtime's ParseBank, so every bank the tests look at also passes the shared checker.
#include "snd/test/aligned_alloc.hpp"
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define INDEP_HAVE_MXCSR 1
#endif
#include <algorithm>
#include <bit>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "snd/bank/bank_view.hpp"
#include "snd/bank/validate.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/buildtool/diagnostics.hpp"
#include "snd/buildtool/source.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/id.h"
#include "snd/test/test.hpp"
#include "snd/types.h"

#define INDEP_REQUIRE_MSG(cond, ...)                                              \
  do {                                                                            \
    if (!(cond)) {                                                                \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__);        \
      return;                                                                     \
    }                                                                             \
  } while (0)

namespace bt = snd::buildtool;
namespace bf = snd::bank_format;
namespace bc = snd::bank::col;

namespace {

// --- in-memory project ---------------------------------------------------------------------------

class Source final : public bt::ProjectSource {
 public:
  void ListObjectFiles(std::vector<std::string>* out) const override {
    out->clear();
    for (const auto& [f, b] : files) out->push_back(f);
    if (order != nullptr) {  // enumeration order under test (a permutation of the sorted list)
      std::vector<std::string> sorted = *out;
      out->clear();
      for (std::size_t i : *order) out->push_back(sorted[i % sorted.size()]);
    }
  }
  bool ReadFile(const std::string& path, std::vector<std::uint8_t>* out) const override {
    auto it = files.find(path);
    if (it == files.end()) return false;
    out->assign(it->second.begin(), it->second.end());
    return true;
  }
  void Put(const std::string& path, const std::string& text) { files[path] = text; }
  std::map<std::string, std::string> files;
  const std::vector<std::size_t>* order = nullptr;
};

std::string Guid(std::uint32_t n) {
  char b[48];
  std::snprintf(b, sizeof b, "0b0f0000-0000-4000-8000-%012x", n);
  return b;
}

class Proj {
 public:
  // Banks: Dep2 <- Dep <- Main <- Up (Up depends on Main), Other alone. Master bus.
  // Snapshots: one per bank (SnapMain, SnapDep, SnapDep2, SnapUp, SnapOther) and SnapNoBank.
  Proj() {
    Obj("banks/Dep2.json", "bank", "Dep2", "");
    Obj("banks/Dep.json", "bank", "Dep", "\"dependsOn\": [\"Dep2\"]");
    Obj("banks/Main.json", "bank", "Main", "\"dependsOn\": [\"Dep\"]");
    Obj("banks/Up.json", "bank", "Up", "\"dependsOn\": [\"Main\"]");
    Obj("banks/Other.json", "bank", "Other", "");
    Obj("buses/Master.json", "bus", "Master", "\"master\": true");
    for (const char* b : {"Main", "Dep", "Dep2", "Up", "Other"}) {
      Obj(std::string("snapshots/Snap") + b + ".json", "snapshot", std::string("Snap") + b,
          std::string("\"bank\": \"") + b + "\", \"values\": [{\"kind\": \"busVolume\", \"bus\": \"Master\", \"value\": -6}]");
    }
    snapNoBankGuid = Obj("snapshots/SnapNoBank.json", "snapshot", "SnapNoBank",
                         "\"values\": [{\"kind\": \"busVolume\", \"bus\": \"Master\", \"value\": -3}]");
  }
  std::string Obj(const std::string& path, const std::string& type, const std::string& name, const std::string& body) {
    const std::string g = Guid(++guid_);
    std::string t = "{\"type\": \"" + type + "\", \"guid\": \"" + g + "\", \"name\": \"" + name + "\"";
    if (!body.empty()) t += ", " + body;
    t += "}\n";
    src.Put(path, t);
    guids[name] = g;
    return g;
  }
  // outputProfile in bank `bank` ("" = no bank member) with extra members `body`.
  std::string Profile(const std::string& name, const std::string& bank, const std::string& body,
                      const std::string& file = "") {
    std::string b = bank.empty() ? std::string() : "\"bank\": \"" + bank + "\"";
    if (!body.empty()) b += (b.empty() ? "" : ", ") + body;
    return Obj("outputProfiles/" + (file.empty() ? name : file) + ".json", "outputProfile", name, b);
  }
  bool Build(bt::Diagnostics* d) {
    out.clear();
    bt::BuildOptions o;
    o.projectDir = "mem";
    o.source = &src;
    o.memoryOutput = &out;
    bt::BuildResult r;
    return bt::Build(o, *d, &r);
  }
  const std::vector<std::uint8_t>* File(const std::string& path) const {
    for (const bt::OutputFile& f : out) {
      if (f.path == path) return &f.bytes;
    }
    return nullptr;
  }
  Source src;
  std::vector<bt::OutputFile> out;
  std::map<std::string, std::string> guids;
  std::string snapNoBankGuid;

 private:
  std::uint32_t guid_ = 0;
};

std::string Dump(const bt::Diagnostics& d) {
  std::string s;
  for (const bt::Diagnostic& x : d.items()) s += bt::Diagnostics::Format(x) + "\n";
  return s;
}

// A diagnostic of `sev` whose formatted text contains every needle.
bool Has(const bt::Diagnostics& d, bt::Severity sev, std::initializer_list<std::string> needles) {
  for (const bt::Diagnostic& x : d.items()) {
    if (x.severity != sev) continue;
    const std::string f = bt::Diagnostics::Format(x);
    bool all = true;
    for (const std::string& n : needles) all = all && f.find(n) != std::string::npos;
    if (all) return true;
  }
  return false;
}

// A diagnostic names the object when its text carries the object's name or its file.
bool NamesObject(const bt::Diagnostic& x, const std::string& name) {
  const std::string f = bt::Diagnostics::Format(x);
  return f.find("'" + name + "'") != std::string::npos || f.find("outputProfiles/" + name + ".json") != std::string::npos;
}

// --- reading a built bank ------------------------------------------------------------------------

struct Row {
  std::uint32_t id, kindMask, transportMask, layoutMask, snapshot, spatial, latency;
  float latencyOffsetMs;
  std::uint32_t stage;
  float stageAmount, transitionMs;
  std::uint32_t priority, flags;
};

struct Read {
  bool ok = false;
  std::vector<Row> rows;
  std::vector<std::pair<std::uint32_t, std::uint32_t>> names;    // NAME (id, kind)
  std::vector<std::array<std::uint32_t, 3>> aliases;              // ALIS (oldId, id, kind)
};

Read ReadBank(const std::vector<std::uint8_t>* bytes) {
  Read r;
  if (bytes == nullptr) return r;
  void* mem = snd::test::AlignedAlloc(bytes->size() + 64, 64);
  if (mem == nullptr) return r;
  std::memcpy(mem, bytes->data(), bytes->size());
  snd::bank::BankView v;
  snd::bank::ParseError err;
  snd::bank::ParseOptions o;
  o.platform = bf::kPlatformAny;
  if (snd::bank::ParseBank(mem, bytes->size(), o, &v, &err) == SND_OK) {
    r.ok = true;
    const std::uint32_t n = v.Rows(bf::chunk::OPRF);
    for (std::uint32_t i = 0; i < n; ++i) {
      r.rows.push_back(Row{v.Column<bc::OPRF_id>().Get(i), v.Column<bc::OPRF_kindMask>().Get(i),
                           v.Column<bc::OPRF_transportMask>().Get(i), v.Column<bc::OPRF_layoutMask>().Get(i),
                           v.Column<bc::OPRF_snapshot>().Get(i), v.Column<bc::OPRF_spatialMode>().Get(i),
                           v.Column<bc::OPRF_latencyPolicy>().Get(i), v.Column<bc::OPRF_latencyOffsetMs>().Get(i),
                           v.Column<bc::OPRF_stagePreset>().Get(i), v.Column<bc::OPRF_stageAmount>().Get(i),
                           v.Column<bc::OPRF_transitionMs>().Get(i), v.Column<bc::OPRF_priority>().Get(i),
                           v.Column<bc::OPRF_flags>().Get(i)});
    }
    for (std::uint32_t i = 0; i < v.Rows(bf::chunk::NAME); ++i) {
      r.names.emplace_back(v.Column<bc::NAME_id>().Get(i), v.Column<bc::NAME_kind>().Get(i));
    }
    for (std::uint32_t i = 0; i < v.Rows(bf::chunk::ALIS); ++i) {
      r.aliases.push_back({v.Column<bc::ALIS_oldId>().Get(i), v.Column<bc::ALIS_id>().Get(i),
                           v.Column<bc::ALIS_kind>().Get(i)});
    }
  } else {
    std::printf("ParseBank: %s\n", err.message);
  }
  snd::test::AlignedFree(mem);
  return r;
}

std::uint32_t H(const std::string& s) { return snd_hash_id(s.c_str()); }
std::uint32_t Bits(float f) {
  std::uint32_t b;
  std::memcpy(&b, &f, 4);
  return b;
}
const Row* FindRow(const Read& r, const std::string& name) {
  for (const Row& x : r.rows) {
    if (x.id == H(name)) return &x;
  }
  return nullptr;
}

// Names and values (project-format.md lists; values from snd/types.h).
struct NV {
  const char* name;
  std::uint32_t value;
};
const NV kKinds[] = {{"unknown", SND_DEVICE_KIND_UNKNOWN},
                     {"builtinSpeaker", SND_DEVICE_KIND_BUILTIN_SPEAKER},
                     {"builtinEarpiece", SND_DEVICE_KIND_BUILTIN_EARPIECE},
                     {"speakers", SND_DEVICE_KIND_SPEAKERS},
                     {"headphones", SND_DEVICE_KIND_HEADPHONES},
                     {"headset", SND_DEVICE_KIND_HEADSET},
                     {"lineOut", SND_DEVICE_KIND_LINE_OUT},
                     {"hdmi", SND_DEVICE_KIND_HDMI},
                     {"spdif", SND_DEVICE_KIND_SPDIF},
                     {"bluetooth", SND_DEVICE_KIND_BLUETOOTH},
                     {"bluetoothHeadphones", SND_DEVICE_KIND_BLUETOOTH_HEADPHONES},
                     {"bluetoothHeadset", SND_DEVICE_KIND_BLUETOOTH_HEADSET},
                     {"bluetoothSpeaker", SND_DEVICE_KIND_BLUETOOTH_SPEAKER},
                     {"externalDac", SND_DEVICE_KIND_EXTERNAL_DAC},
                     {"network", SND_DEVICE_KIND_NETWORK},
                     {"carAudio", SND_DEVICE_KIND_CAR_AUDIO},
                     {"hearingAid", SND_DEVICE_KIND_HEARING_AID},
                     {"virtual", SND_DEVICE_KIND_VIRTUAL}};
const NV kTransports[] = {{"unknown", SND_DEVICE_TRANSPORT_UNKNOWN},       {"builtin", SND_DEVICE_TRANSPORT_BUILTIN},
                          {"analog", SND_DEVICE_TRANSPORT_ANALOG},         {"usb", SND_DEVICE_TRANSPORT_USB},
                          {"bluetooth", SND_DEVICE_TRANSPORT_BLUETOOTH},   {"bluetoothLe", SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
                          {"hdmi", SND_DEVICE_TRANSPORT_HDMI},             {"displayPort", SND_DEVICE_TRANSPORT_DISPLAYPORT},
                          {"spdif", SND_DEVICE_TRANSPORT_SPDIF},           {"thunderbolt", SND_DEVICE_TRANSPORT_THUNDERBOLT},
                          {"firewire", SND_DEVICE_TRANSPORT_FIREWIRE},     {"pci", SND_DEVICE_TRANSPORT_PCI},
                          {"network", SND_DEVICE_TRANSPORT_NETWORK},       {"virtual", SND_DEVICE_TRANSPORT_VIRTUAL}};
const NV kLayouts[] = {{"unknown", SND_SPEAKER_LAYOUT_UNKNOWN},       {"mono", SND_SPEAKER_LAYOUT_MONO},
                       {"stereo", SND_SPEAKER_LAYOUT_STEREO},         {"quad", SND_SPEAKER_LAYOUT_QUAD},
                       {"surround5", SND_SPEAKER_LAYOUT_SURROUND_5},  {"surround7", SND_SPEAKER_LAYOUT_SURROUND_7},
                       {"other", SND_SPEAKER_LAYOUT_OTHER}};
const NV kSpatial[] = {{"inherit", SND_SPATIAL_MODE_INHERIT}, {"pan", SND_SPATIAL_MODE_PAN}, {"binaural", SND_SPATIAL_MODE_BINAURAL}};
const NV kLatency[] = {{"inherit", SND_LATENCY_POLICY_INHERIT},
                       {"device", SND_LATENCY_POLICY_DEVICE},
                       {"devicePlusOffset", SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET},
                       {"offsetOnly", SND_LATENCY_POLICY_OFFSET_ONLY}};
const NV kStage[] = {{"inherit", SND_OUTPUT_STAGE_INHERIT},
                     {"off", SND_OUTPUT_STAGE_OFF},
                     {"compactSpeaker", SND_OUTPUT_STAGE_COMPACT_SPEAKER},
                     {"television", SND_OUTPUT_STAGE_TELEVISION}};

// Builds a project whose only change is one profile "P" in Main with `body`; expects an error that
// names P (and every extra needle), and that nothing was written.
void ExpectError(const std::string& body, std::initializer_list<std::string> needles = {}) {
  Proj p;
  p.Profile("P", "Main", body);
  bt::Diagnostics d;
  const bool ok = p.Build(&d);
  SND_CHECK_MSG(!ok, "accepted: %s", body.c_str());
  SND_CHECK_MSG(p.File("Main.sndb") == nullptr, "a bank was written for: %s", body.c_str());
  bool named = false;
  for (const bt::Diagnostic& x : d.items()) named = named || (x.severity == bt::Severity::Error && NamesObject(x, "P"));
  SND_CHECK_MSG(named, "no error names the profile for: %s\n%s", body.c_str(), Dump(d).c_str());
  for (const std::string& n : needles) {
    SND_CHECK_MSG(Has(d, bt::Severity::Error, {n}), "missing '%s' for: %s\n%s", n.c_str(), body.c_str(), Dump(d).c_str());
  }
}

// One profile "P" in Main; expects success and returns its row.
bool BuildOne(const std::string& body, Row* row, bt::Diagnostics* diag = nullptr) {
  Proj p;
  p.Profile("P", "Main", body);
  bt::Diagnostics local;
  bt::Diagnostics& d = diag != nullptr ? *diag : local;
  if (!p.Build(&d)) {
    std::printf("build failed for %s\n%s", body.c_str(), Dump(d).c_str());
    return false;
  }
  const Read r = ReadBank(p.File("Main.sndb"));
  const Row* x = r.ok ? FindRow(r, "P") : nullptr;
  if (x == nullptr || r.rows.size() != 1) return false;
  *row = *x;
  return true;
}

}  // namespace

// --- members and defaults ------------------------------------------------------------------------

SND_TEST(IndepOutputProfileBuild, EveryMemberBecomesItsColumn) {
  Proj p;
  p.Profile("HeadphonesBluetooth", "Main",
            "\"deviceKinds\": [\"headphones\", \"bluetoothHeadphones\"], \"transports\": [\"bluetooth\", \"bluetoothLe\"], "
            "\"speakerLayouts\": [\"stereo\", \"mono\"], \"snapshot\": \"SnapMain\", \"spatial\": \"binaural\", "
            "\"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 40, \"stage\": \"television\", \"stageAmount\": 0.5, "
            "\"transitionMs\": 300, \"priority\": 7");
  bt::Diagnostics d;
  SND_REQUIRE(p.Build(&d));
  SND_CHECK_EQ(d.errors(), 0u);
  const Read r = ReadBank(p.File("Main.sndb"));
  SND_REQUIRE(r.ok);
  SND_REQUIRE_EQ(r.rows.size(), std::size_t{1});
  const Row& x = r.rows[0];
  SND_CHECK_EQ(x.id, H("HeadphonesBluetooth"));
  SND_CHECK_EQ(x.kindMask, (1u << SND_DEVICE_KIND_HEADPHONES) | (1u << SND_DEVICE_KIND_BLUETOOTH_HEADPHONES));
  SND_CHECK_EQ(x.transportMask, (1u << SND_DEVICE_TRANSPORT_BLUETOOTH) | (1u << SND_DEVICE_TRANSPORT_BLUETOOTH_LE));
  SND_CHECK_EQ(x.layoutMask, (1u << SND_SPEAKER_LAYOUT_STEREO) | (1u << SND_SPEAKER_LAYOUT_MONO));
  SND_CHECK_EQ(x.snapshot, H("SnapMain"));
  SND_CHECK_EQ(x.spatial, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(x.latency, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_EQ(Bits(x.latencyOffsetMs), Bits(40.0f));
  SND_CHECK_EQ(x.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(Bits(x.stageAmount), Bits(0.5f));
  SND_CHECK_EQ(Bits(x.transitionMs), Bits(300.0f));
  SND_CHECK_EQ(x.priority, 7u);
  SND_CHECK_EQ(x.flags, 0u);  // reserved: writers write 0
  // The profile is in its own bank only (project-format.md §3).
  for (const char* other : {"Dep.sndb", "Dep2.sndb", "Up.sndb", "Other.sndb"}) {
    const Read o = ReadBank(p.File(other));
    SND_CHECK(o.ok);
    SND_CHECK_EQ(o.rows.size(), std::size_t{0});
  }
  // NAME carries the profile with NameKind::OutputProfile (8).
  bool named = false;
  for (const auto& [id, kind] : r.names) named = named || (id == H("HeadphonesBluetooth") && kind == 8u);
  SND_CHECK(named);
  // ids.json lists it.
  const std::vector<std::uint8_t>* ids = p.File("ids.json");
  SND_REQUIRE(ids != nullptr);
  const std::string idsText(ids->begin(), ids->end());
  SND_CHECK(idsText.find("HeadphonesBluetooth") != std::string::npos);
}

SND_TEST(IndepOutputProfileBuild, OmittedMembersTakeTheDocumentedDefaults) {
  Row x{};
  SND_REQUIRE(BuildOne("\"deviceKinds\": [\"speakers\"]", &x));
  SND_CHECK_EQ(x.kindMask, 1u << SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(x.transportMask, 0u);
  SND_CHECK_EQ(x.layoutMask, 0u);
  SND_CHECK_EQ(x.snapshot, 0u);
  SND_CHECK_EQ(x.spatial, SND_SPATIAL_MODE_INHERIT);
  SND_CHECK_EQ(x.latency, SND_LATENCY_POLICY_INHERIT);
  SND_CHECK_EQ(Bits(x.latencyOffsetMs), 0u);
  SND_CHECK_EQ(x.stage, SND_OUTPUT_STAGE_INHERIT);
  SND_CHECK_EQ(Bits(x.stageAmount), Bits(1.0f));
  SND_CHECK_EQ(Bits(x.transitionMs), Bits(-1.0f));  // not authored
  SND_CHECK_EQ(x.priority, 0u);
  SND_CHECK_EQ(x.flags, 0u);
  // Explicit empty arrays and explicit defaults are the same row.
  Row y{};
  SND_REQUIRE(BuildOne("\"deviceKinds\": [\"speakers\"], \"transports\": [], \"speakerLayouts\": [], \"spatial\": \"inherit\", "
                       "\"latency\": \"inherit\", \"latencyOffsetMs\": 0, \"stage\": \"inherit\", \"stageAmount\": 1, \"priority\": 0",
                       &y));
  SND_CHECK_EQ(std::memcmp(&x, &y, sizeof(Row)), 0);
}

SND_TEST(IndepOutputProfileBuild, EveryDocumentedNameMapsToItsContractValue) {
  for (const NV& k : kKinds) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"") + k.name + "\"]", &x));
    SND_CHECK_MSG(x.kindMask == (1u << k.value), "kind %s -> 0x%x", k.name, x.kindMask);
  }
  for (const NV& t : kTransports) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"transports\": [\"") + t.name + "\"]", &x));
    SND_CHECK_MSG(x.transportMask == (1u << t.value), "transport %s -> 0x%x", t.name, x.transportMask);
  }
  for (const NV& l : kLayouts) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"") + l.name + "\"]", &x));
    SND_CHECK_MSG(x.layoutMask == (1u << l.value), "layout %s -> 0x%x", l.name, x.layoutMask);
  }
  for (const NV& s : kSpatial) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"spatial\": \"") + s.name + "\"", &x));
    SND_CHECK_MSG(x.spatial == s.value, "spatial %s -> %u", s.name, x.spatial);
  }
  for (const NV& s : kLatency) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"latency\": \"") + s.name + "\"", &x));
    SND_CHECK_MSG(x.latency == s.value, "latency %s -> %u", s.name, x.latency);
  }
  for (const NV& s : kStage) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"stage\": \"") + s.name + "\"", &x));
    SND_CHECK_MSG(x.stage == s.value, "stage %s -> %u", s.name, x.stage);
  }
  // Every name at once: masks of all documented bits.
  std::string kinds, transports, layouts;
  for (const NV& k : kKinds) kinds += std::string(kinds.empty() ? "" : ", ") + "\"" + k.name + "\"";
  for (const NV& t : kTransports) transports += std::string(transports.empty() ? "" : ", ") + "\"" + t.name + "\"";
  for (const NV& l : kLayouts) layouts += std::string(layouts.empty() ? "" : ", ") + "\"" + l.name + "\"";
  Row all{};
  SND_REQUIRE(BuildOne("\"deviceKinds\": [" + kinds + "], \"transports\": [" + transports + "], \"speakerLayouts\": [" +
                           layouts + "]",
                       &all));
  SND_CHECK_EQ(all.kindMask, (1u << (SND_DEVICE_KIND_VIRTUAL + 1u)) - 1u);
  SND_CHECK_EQ(all.transportMask, (1u << (SND_DEVICE_TRANSPORT_VIRTUAL + 1u)) - 1u);
  SND_CHECK_EQ(all.layoutMask, (1u << (SND_SPEAKER_LAYOUT_OTHER + 1u)) - 1u);
}

SND_TEST(IndepOutputProfileBuild, NumberSpellingsAndBoundaries) {
  struct Case {
    const char* json;
    std::uint32_t bits;
  };
  // latencyOffsetMs (-1000..1000): exponent, trailing .0, negative zero, both ends.
  for (const Case c : {Case{"1e3", Bits(1000.0f)}, Case{"-1E3", Bits(-1000.0f)}, Case{"40.0", Bits(40.0f)},
                       Case{"-1000", Bits(-1000.0f)}, Case{"1000.0", Bits(1000.0f)}, Case{"0.5", Bits(0.5f)}}) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"latencyOffsetMs\": ") + c.json, &x));
    SND_CHECK_MSG(Bits(x.latencyOffsetMs) == c.bits, "latencyOffsetMs %s -> 0x%08x", c.json, Bits(x.latencyOffsetMs));
  }
  {
    Row x{};
    SND_REQUIRE(BuildOne("\"deviceKinds\": [\"hdmi\"], \"latencyOffsetMs\": -0", &x));
    SND_CHECK(x.latencyOffsetMs == 0.0f);  // ±0 both read as zero
  }
  // stageAmount 0..1 ends; transitionMs 0..10000 ends (and -0, which is not negative).
  for (const Case c : {Case{"0", Bits(0.0f)}, Case{"1", Bits(1.0f)}, Case{"1e0", Bits(1.0f)}, Case{"0.25", Bits(0.25f)}}) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"stageAmount\": ") + c.json, &x));
    SND_CHECK_MSG(Bits(x.stageAmount) == c.bits, "stageAmount %s", c.json);
  }
  for (const Case c : {Case{"0", Bits(0.0f)}, Case{"10000", Bits(10000.0f)}, Case{"1e4", Bits(10000.0f)},
                       Case{"250.0", Bits(250.0f)}}) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"transitionMs\": ") + c.json, &x));
    SND_CHECK_MSG(Bits(x.transitionMs) == c.bits, "transitionMs %s", c.json);
  }
  {
    Row x{};
    SND_REQUIRE(BuildOne("\"deviceKinds\": [\"hdmi\"], \"transitionMs\": -0", &x));
    SND_CHECK(x.transitionMs == 0.0f);  // -0 is authored zero, not "not authored"
  }
  // priority: integer 0..4294967295.
  for (const char* pr : {"0", "1", "4294967295"}) {
    Row x{};
    SND_REQUIRE(BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"priority\": ") + pr, &x));
    SND_CHECK_EQ(x.priority, static_cast<std::uint32_t>(std::stoull(pr)));
  }
}

// --- errors ----------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileBuild, DeviceKindsErrors) {
  ExpectError("");                                          // missing
  ExpectError("\"deviceKinds\": []");                       // empty
  ExpectError("\"deviceKinds\": \"headphones\"");           // not an array
  ExpectError("\"deviceKinds\": [\"Headphones\"]");         // names are case-sensitive
  ExpectError("\"deviceKinds\": [\"tv\"]");                 // F3: "TV" is hdmi
  ExpectError("\"deviceKinds\": [\"headphones\", \"x\"]");  // one unknown among known
  ExpectError("\"deviceKinds\": [4]");                      // a number is not a name
  ExpectError("\"deviceKinds\": [\"\"]");
  ExpectError("\"deviceKinds\": [\"stereo\"]");             // a layout name is not a kind name
  ExpectError("\"deviceKinds\": [\"bluetoothLe\"]");        // a transport name is not a kind name
}

SND_TEST(IndepOutputProfileBuild, UnknownNamesAreErrors) {
  const std::string k = "\"deviceKinds\": [\"hdmi\"], ";
  ExpectError(k + "\"transports\": [\"Bluetooth\"]");
  ExpectError(k + "\"transports\": [\"usb\", \"wifi\"]");
  ExpectError(k + "\"transports\": [\"displayport\"]");     // displayPort
  ExpectError(k + "\"speakerLayouts\": [\"5.1\"]");
  ExpectError(k + "\"speakerLayouts\": [\"surround51\"]");
  ExpectError(k + "\"spatial\": \"Binaural\"");
  ExpectError(k + "\"spatial\": \"stereo\"");
  ExpectError(k + "\"latency\": \"deviceplusoffset\"");
  ExpectError(k + "\"latency\": \"none\"");
  ExpectError(k + "\"stage\": \"tv\"");
  ExpectError(k + "\"stage\": \"compact\"");
  ExpectError(k + "\"transports\": [\"headphones\"]");      // a kind name is not a transport name
  ExpectError(k + "\"speakerLayouts\": [\"hdmi\"]");        // nor a layout name
  ExpectError(k + "\"spatial\": 2");                          // values are written as names
  ExpectError(k + "\"stage\": [\"off\"]");
}

SND_TEST(IndepOutputProfileBuild, OutOfRangeOrNonNumbersAreErrors) {
  const std::string k = "\"deviceKinds\": [\"hdmi\"], ";
  for (const char* v : {"1000.0001", "-1000.0001", "1001", "-1e4", "1e400", "-1e400", "\"40\"", "true", "[40]", "{}"}) {
    ExpectError(k + "\"latencyOffsetMs\": " + v);
  }
  for (const char* v : {"-0.000001", "1.000001", "2", "-1", "1e400", "\"1\"", "false"}) {
    ExpectError(k + "\"stageAmount\": " + v);
  }
  // An authored negative transition is an error (only "omitted" means not authored).
  for (const char* v : {"-1", "-0.5", "-1e-30", "10000.001", "10001", "1e5", "1e400", "\"300\""}) {
    ExpectError(k + "\"transitionMs\": " + v);
  }
  for (const char* v : {"4294967296", "-1", "1.5", "1e10", "\"3\"", "18446744073709551616", "true"}) {
    ExpectError(k + "\"priority\": " + v);
  }
}

SND_TEST(IndepOutputProfileBuild, SnapshotReferenceErrors) {
  const std::string k = "\"deviceKinds\": [\"hdmi\"], ";
  // In no bank.
  ExpectError(k + "\"snapshot\": \"SnapNoBank\"", {"which is in no bank", "SnapNoBank"});
  {  // same, referenced by GUID
    Proj p;
    p.Profile("P", "Main", k + "\"snapshot\": \"" + p.snapNoBankGuid + "\"");
    bt::Diagnostics d;
    SND_CHECK(!p.Build(&d));
    SND_CHECK(Has(d, bt::Severity::Error, {"'P'", "which is in no bank"}));
  }
  ExpectError(k + "\"snapshot\": \"NoSuchSnapshot\"", {"unknown snapshot"});
  ExpectError(k + "\"snapshot\": \"\"");  // resolves to nothing (§1 "解決できなければ ... エラー")
  // Not reachable from Main: an unrelated bank, and a bank that depends back on Main.
  ExpectError(k + "\"snapshot\": \"SnapOther\"", {"SnapOther", "Other", "Main"});
  ExpectError(k + "\"snapshot\": \"SnapUp\"", {"SnapUp", "Up", "Main"});
  // A profile of a bank that the snapshot's bank depends on (reversed direction) is also unreachable.
  {
    Proj p;
    p.Profile("P", "Dep", k + "\"snapshot\": \"SnapMain\"");
    bt::Diagnostics d;
    SND_CHECK(!p.Build(&d));
    SND_CHECK_MSG(Has(d, bt::Severity::Error, {"SnapMain"}), "%s", Dump(d).c_str());
  }
}

SND_TEST(IndepOutputProfileBuild, ReachableSnapshotsByNameAndGuid) {
  // Own bank, direct dependency, transitive dependency; by name and by GUID (all the same id).
  for (const char* s : {"SnapMain", "SnapDep", "SnapDep2"}) {
    Proj p;
    p.Profile("ByName", "Main", std::string("\"deviceKinds\": [\"hdmi\"], \"snapshot\": \"") + s + "\"");
    p.Profile("ByGuid", "Main", "\"deviceKinds\": [\"hdmi\"], \"snapshot\": \"" + p.guids[s] + "\"");
    p.Profile("ByBraceGuid", "Main", "\"deviceKinds\": [\"hdmi\"], \"snapshot\": \"{" + p.guids[s] + "}\"");
    bt::Diagnostics d;
    INDEP_REQUIRE_MSG(p.Build(&d), "%s: %s", s, Dump(d).c_str());
    const Read r = ReadBank(p.File("Main.sndb"));
    SND_REQUIRE(r.ok);
    for (const char* n : {"ByName", "ByGuid", "ByBraceGuid"}) {
      const Row* x = FindRow(r, n);
      SND_REQUIRE(x != nullptr);
      SND_CHECK_MSG(x->snapshot == H(s), "%s -> %s", n, s);
    }
  }
}

SND_TEST(IndepOutputProfileBuild, AtMost64ProfilesPerBank) {
  {
    Proj p;
    for (int i = 0; i < 64; ++i) {
      char n[16];
      std::snprintf(n, sizeof n, "P%02d", i);
      p.Profile(n, "Main", "\"deviceKinds\": [\"hdmi\"], \"priority\": " + std::to_string(i));
    }
    // 64 more in another bank: the limit is per bank.
    for (int i = 0; i < 64; ++i) {
      char n[16];
      std::snprintf(n, sizeof n, "Q%02d", i);
      p.Profile(n, "Other", "\"deviceKinds\": [\"hdmi\"], \"priority\": " + std::to_string(i));
    }
    bt::Diagnostics d;
    INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
    SND_CHECK_EQ(ReadBank(p.File("Main.sndb")).rows.size(), std::size_t{64});
    SND_CHECK_EQ(ReadBank(p.File("Other.sndb")).rows.size(), std::size_t{64});
  }
  {
    Proj p;
    for (int i = 0; i < 65; ++i) {
      char n[16];
      std::snprintf(n, sizeof n, "P%02d", i);
      p.Profile(n, "Main", "\"deviceKinds\": [\"hdmi\"], \"priority\": " + std::to_string(i));
    }
    bt::Diagnostics d;
    SND_CHECK(!p.Build(&d));
    SND_CHECK_MSG(Has(d, bt::Severity::Error, {"Main", "more than 64"}), "%s", Dump(d).c_str());
    SND_CHECK(p.File("Main.sndb") == nullptr);
  }
}

SND_TEST(IndepOutputProfileBuild, DuplicateNamesAreErrors) {
  Proj p;
  p.Profile("Same", "Main", "\"deviceKinds\": [\"hdmi\"]", "a");
  p.Profile("Same", "Other", "\"deviceKinds\": [\"speakers\"]", "b");
  bt::Diagnostics d;
  SND_CHECK(!p.Build(&d));
  SND_CHECK_MSG(Has(d, bt::Severity::Error, {"Same"}), "%s", Dump(d).c_str());
  // The same name as an object of another kind is fine: project-format.md §1 "同じ種類で一意" and §5
  // "同じ文字列を別の種類で使うのは可" (a collision is only between different strings).
  Proj q;
  q.Profile("SnapMain", "Main", "\"deviceKinds\": [\"hdmi\"], \"snapshot\": \"SnapMain\"");
  bt::Diagnostics e;
  INDEP_REQUIRE_MSG(q.Build(&e), "%s", Dump(e).c_str());
  const Read r = ReadBank(q.File("Main.sndb"));
  const Row* x = FindRow(r, "SnapMain");
  SND_REQUIRE(x != nullptr);
  SND_CHECK_EQ(x->snapshot, H("SnapMain"));
}

// --- warnings --------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileBuild, ProfileWithoutBankWarnsAndIsInNoBank) {
  Proj p;
  p.Profile("Loose", "", "\"deviceKinds\": [\"hdmi\"]");
  bt::Diagnostics d;
  INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
  bool named = false;
  for (const bt::Diagnostic& x : d.items()) named = named || (x.severity == bt::Severity::Warning && NamesObject(x, "Loose"));
  SND_CHECK_MSG(named, "%s", Dump(d).c_str());
  SND_CHECK(Has(d, bt::Severity::Warning, {"not built into any bank"}));
  for (const char* b : {"Main.sndb", "Dep.sndb", "Dep2.sndb", "Up.sndb", "Other.sndb"}) {
    SND_CHECK_EQ(ReadBank(p.File(b)).rows.size(), std::size_t{0});
  }
  // --werror turns it into a failure.
  bt::BuildOptions o;
  o.projectDir = "mem";
  o.source = &p.src;
  std::vector<bt::OutputFile> out;
  o.memoryOutput = &out;
  o.warningsAsErrors = true;
  bt::Diagnostics w;
  bt::BuildResult r;
  SND_CHECK(!bt::Build(o, w, &r));
}

SND_TEST(IndepOutputProfileBuild, AmbiguousPairWarnsOnlyWhenItCanHitTheSameDevice) {
  struct Case {
    const char* a;
    const char* b;
    const char* bankB;
    bool warn;
  };
  const Case cases[] = {
      // same kind, same specificity, same priority
      {"\"deviceKinds\": [\"hdmi\"]", "\"deviceKinds\": [\"hdmi\", \"speakers\"]", "Main", true},
      {"\"deviceKinds\": [\"hdmi\"], \"transports\": [\"hdmi\"]", "\"deviceKinds\": [\"hdmi\"], \"transports\": [\"hdmi\", \"usb\"]",
       "Main", true},
      {"\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\"], \"priority\": 3",
       "\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\"], \"priority\": 3", "Main", true},
      // no shared kind
      {"\"deviceKinds\": [\"hdmi\"]", "\"deviceKinds\": [\"speakers\"]", "Main", false},
      // different priority
      {"\"deviceKinds\": [\"hdmi\"], \"priority\": 1", "\"deviceKinds\": [\"hdmi\"]", "Main", false},
      // different specificity (transport-specific vs generic; layout vs transport)
      {"\"deviceKinds\": [\"hdmi\"], \"transports\": [\"hdmi\"]", "\"deviceKinds\": [\"hdmi\"]", "Main", false},
      {"\"deviceKinds\": [\"hdmi\"], \"transports\": [\"hdmi\"]", "\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\"]",
       "Main", false},
      // same specificity but disjoint transports: never the same device
      {"\"deviceKinds\": [\"hdmi\"], \"transports\": [\"hdmi\"]", "\"deviceKinds\": [\"hdmi\"], \"transports\": [\"usb\"]", "Main",
       false},
      {"\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"mono\"]", "\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\"]",
       "Main", false},
      // different banks
      {"\"deviceKinds\": [\"hdmi\"]", "\"deviceKinds\": [\"hdmi\"]", "Other", false},
  };
  for (const Case& c : cases) {
    Proj p;
    p.Profile("Alpha", "Main", c.a);
    p.Profile("Beta", c.bankB, c.b);
    bt::Diagnostics d;
    INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
    const bool warned = Has(d, bt::Severity::Warning, {"wins by name order"});
    SND_CHECK_MSG(warned == c.warn, "A {%s} B {%s} in %s: warned %d\n%s", c.a, c.b, c.bankB, warned ? 1 : 0, Dump(d).c_str());
    if (c.warn) {
      // "'A' wins by name order": the winner is the first by name.
      SND_CHECK_MSG(Has(d, bt::Severity::Warning, {"'Alpha'", "wins by name order"}), "%s", Dump(d).c_str());
    }
  }
}

// --- names: order, aliases, non-ASCII --------------------------------------------------------------

SND_TEST(IndepOutputProfileBuild, RowsAreInNameOrderNotFileOrder) {
  Proj p;
  // File names in the opposite order of the object names; byte order: "B" < "a" < "b" < "é…" < "ヘ…".
  p.Profile("b", "Main", "\"deviceKinds\": [\"hdmi\"], \"transports\": [\"usb\"]", "1");
  p.Profile("a", "Main", "\"deviceKinds\": [\"hdmi\"], \"transports\": [\"pci\"]", "2");
  p.Profile("B", "Main", "\"deviceKinds\": [\"speakers\"]", "3");
  p.Profile("\xE3\x83\x98\xE3\x83\x83\xE3\x83\x89\xE3\x83\x9B\xE3\x83\xB3", "Main", "\"deviceKinds\": [\"headphones\"]", "0");
  p.Profile("\xC3\xA9t\xC3\xA9", "Main", "\"deviceKinds\": [\"lineOut\"]", "00");
  bt::Diagnostics d;
  INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
  const Read r = ReadBank(p.File("Main.sndb"));
  SND_REQUIRE(r.ok);
  std::vector<std::string> names = {"b", "a", "B", "\xE3\x83\x98\xE3\x83\x83\xE3\x83\x89\xE3\x83\x9B\xE3\x83\xB3",
                                    "\xC3\xA9t\xC3\xA9"};
  std::sort(names.begin(), names.end());
  SND_REQUIRE_EQ(r.rows.size(), names.size());
  for (std::size_t i = 0; i < names.size(); ++i) {
    SND_CHECK_MSG(r.rows[i].id == H(names[i]), "row %zu is not '%s'", i, names[i].c_str());
  }
  // Non-ASCII names hash their UTF-8 bytes and are in NAME as output profiles.
  bool found = false;
  for (const auto& [id, kind] : r.names) found = found || (id == H("\xC3\xA9t\xC3\xA9") && kind == 8u);
  SND_CHECK(found);
}

SND_TEST(IndepOutputProfileBuild, RenamedProfileKeepsItsOldNameAsAlias) {
  Proj p;
  p.Profile("NewName", "Main", "\"aliases\": [\"OldName\"], \"deviceKinds\": [\"hdmi\"]");
  bt::Diagnostics d;
  INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
  const Read r = ReadBank(p.File("Main.sndb"));
  SND_REQUIRE(r.ok);
  SND_REQUIRE_EQ(r.rows.size(), std::size_t{1});
  SND_CHECK_EQ(r.rows[0].id, H("NewName"));  // the row carries the current id
  // ALIS: OldName -> NewName, kind = NameKind of the object (OutputProfile, 8).
  bool alis = false;
  for (const auto& a : r.aliases) alis = alis || (a[0] == H("OldName") && a[1] == H("NewName") && a[2] == 8u);
  SND_CHECK(alis);
  // NAME: the alias row carries the CURRENT id with kind Alias (6); the old id appears only in ALIS.oldId
  // (bank-format.md §6 NAME "別名の行（kind = Alias）は、ほかの行と同じく現在の ID を持ち ... 旧 ID は ALIS の
  // oldId にだけ現れる"; project-format.md §5, "どの種類（出力プロファイルも）でも同じ").
  std::uint32_t aliasRows = 0;
  for (const auto& [id, kind] : r.names) {
    if (kind == 6u) {
      ++aliasRows;
      SND_CHECK_MSG(id == H("NewName"), "NAME alias row has id 0x%08x, expected the current id 0x%08x", id, H("NewName"));
    }
    SND_CHECK_MSG(id != H("OldName"), "the old id 0x%08x appears in NAME (kind %u)", id, kind);
  }
  SND_CHECK_EQ(aliasRows, 1u);
  const std::vector<std::uint8_t>* ids = p.File("ids.json");
  SND_REQUIRE(ids != nullptr);
  SND_CHECK(std::string(ids->begin(), ids->end()).find("OldName") != std::string::npos);
}

// --- determinism -----------------------------------------------------------------------------------

namespace {
Proj DeterminismProject() {
  Proj p;
  const char* bodies[] = {"\"deviceKinds\": [\"hdmi\"], \"snapshot\": \"SnapMain\", \"transitionMs\": 100",
                          "\"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"], \"spatial\": \"binaural\"",
                          "\"deviceKinds\": [\"speakers\"], \"speakerLayouts\": [\"surround5\"], \"snapshot\": \"SnapDep\"",
                          "\"deviceKinds\": [\"builtinSpeaker\"], \"stage\": \"compactSpeaker\", \"stageAmount\": 0.75",
                          "\"deviceKinds\": [\"bluetoothHeadphones\"], \"latency\": \"offsetOnly\", \"latencyOffsetMs\": -12.5"};
  const char* names[] = {"Zeta", "alpha", "Mu", "\xE3\x83\x86\xE3\x83\xAC\xE3\x83\x93", "beta"};
  for (int i = 0; i < 5; ++i) p.Profile(names[i], i == 3 ? "Other" : "Main", bodies[i]);
  return p;
}
}  // namespace

SND_TEST(IndepOutputProfileBuild, BuildsAreByteIdenticalUnderAnyEnumerationOrder) {
  Proj ref = DeterminismProject();
  bt::Diagnostics d0;
  INDEP_REQUIRE_MSG(ref.Build(&d0), "%s", Dump(d0).c_str());
  const std::vector<bt::OutputFile> first = ref.out;
  SND_REQUIRE(!first.empty());
  // Same project twice.
  bt::Diagnostics d1;
  SND_REQUIRE(ref.Build(&d1));
  SND_CHECK_EQ(ref.out.size(), first.size());
  for (std::size_t i = 0; i < first.size() && i < ref.out.size(); ++i) {
    SND_CHECK_EQ(ref.out[i].path, first[i].path);
    SND_CHECK_MSG(ref.out[i].bytes == first[i].bytes, "%s differs on a second build", first[i].path.c_str());
  }
  // Enumeration reversed and shuffled (fixed seeds).
  const std::size_t n = ref.src.files.size();
  std::vector<std::vector<std::size_t>> orders;
  std::vector<std::size_t> rev(n);
  for (std::size_t i = 0; i < n; ++i) rev[i] = n - 1 - i;
  orders.push_back(rev);
  std::uint64_t s = 0x9E3779B97F4A7C15ull;
  for (int k = 0; k < 6; ++k) {
    std::vector<std::size_t> o(n);
    for (std::size_t i = 0; i < n; ++i) o[i] = i;
    for (std::size_t i = n; i > 1; --i) {  // Fisher-Yates over o[0..i)
      s ^= s << 13;
      s ^= s >> 7;
      s ^= s << 17;
      std::swap(o[i - 1], o[static_cast<std::size_t>(s % i)]);
    }
    orders.push_back(o);
  }
  for (const std::vector<std::size_t>& o : orders) {
    Proj p = DeterminismProject();
    p.src.order = &o;
    bt::Diagnostics d;
    INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
    SND_CHECK_EQ(p.out.size(), first.size());
    for (const bt::OutputFile& f : first) {
      const std::vector<std::uint8_t>* g = p.File(f.path);
      SND_CHECK_MSG(g != nullptr && *g == f.bytes, "%s differs under a shuffled enumeration", f.path.c_str());
    }
  }
  // And the rows of Main are in name order: "Mu" < "Zeta" < "alpha" < "beta" (bytes).
  const Read r = ReadBank(ref.File("Main.sndb"));
  SND_REQUIRE_EQ(r.rows.size(), std::size_t{4});
  SND_CHECK_EQ(r.rows[0].id, H("Mu"));
  SND_CHECK_EQ(r.rows[1].id, H("Zeta"));
  SND_CHECK_EQ(r.rows[2].id, H("alpha"));
  SND_CHECK_EQ(r.rows[3].id, H("beta"));
  SND_CHECK_EQ(Bits(r.rows[3].latencyOffsetMs), Bits(-12.5f));
  SND_CHECK_EQ(ReadBank(ref.File("Other.sndb")).rows.size(), std::size_t{1});
}

SND_TEST(IndepOutputProfileBuild, ProjectWithoutProfilesHasNoOprfChunk) {
  // bank-format.md §7 2.2: a bank without OPRF has zero profile rows; a project with no outputProfile
  // writes none (and the header says 2.2).
  Proj p;
  bt::Diagnostics d;
  INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
  const std::vector<std::uint8_t>* b = p.File("Main.sndb");
  SND_REQUIRE(b != nullptr);
  std::uint16_t minor;
  std::memcpy(&minor, b->data() + 6, 2);
  SND_CHECK_EQ(minor, bf::kFormatMinor);  // the current minor: 2 for 2.2, 3 since 1.4 (D-246)
  std::uint32_t chunkCount;
  std::uint64_t table;
  std::memcpy(&chunkCount, b->data() + 60, 4);
  std::memcpy(&table, b->data() + 72, 8);
  bool hasOprf = false;
  for (std::uint32_t i = 0; i < chunkCount; ++i) {
    std::uint32_t fc;
    std::memcpy(&fc, b->data() + table + 32u * i, 4);
    hasOprf = hasOprf || fc == bf::chunk::OPRF;
  }
  SND_CHECK(!hasOprf);
}

SND_TEST(IndepOutputProfileBuild, IdsHeaderListsTheProfileInItsKindNamespace) {
  // project-format.md §5: sonus_ids.h has `namespace snd_ids::<kind>` with `id_` + name, and a
  // static_assert against snd::HashId of the name; ids.json lists kind, name, id.
  Proj p;
  p.Profile("Tv/Living Room", "Main", "\"deviceKinds\": [\"hdmi\"]");
  bt::Diagnostics d;
  INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
  const std::vector<std::uint8_t>* h = p.File("sonus_ids.h");
  SND_REQUIRE(h != nullptr);
  const std::string text(h->begin(), h->end());
  SND_CHECK(text.find("outputProfile") != std::string::npos);
  SND_CHECK(text.find("id_Tv_Living_Room") != std::string::npos);
  SND_CHECK(text.find("\"Tv/Living Room\"") != std::string::npos);
  const std::vector<std::uint8_t>* ids = p.File("ids.json");
  SND_REQUIRE(ids != nullptr);
  const std::string json(ids->begin(), ids->end());
  SND_CHECK(json.find("\"outputProfile\"") != std::string::npos);
  SND_CHECK(json.find("Tv/Living Room") != std::string::npos);
}

SND_TEST(IndepOutputProfileBuild, UnknownMemberWarnsAndNamesTheMember) {
  // project-format.md §1: an unknown member is a warning at every level (a misspelt member must not
  // silently become its default).
  Proj p;
  p.Profile("P", "Main", "\"deviceKinds\": [\"hdmi\"], \"transitionMS\": 300");
  bt::Diagnostics d;
  INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
  SND_CHECK_MSG(Has(d, bt::Severity::Warning, {"transitionMS"}), "%s", Dump(d).c_str());
  const Read r = ReadBank(p.File("Main.sndb"));
  SND_REQUIRE_EQ(r.rows.size(), std::size_t{1});
  SND_CHECK_EQ(Bits(r.rows[0].transitionMs), Bits(-1.0f));  // the misspelt member is not read
}

SND_TEST(IndepOutputProfileBuild, ProfileNameCollidingWithAnotherStringIsAnError) {
  // project-format.md §5: different strings with the same runtime id are a build error, across kinds.
  // "costarring" and "liquid" are a known FNV-1a 32 collision pair (checked below with snd_hash_id,
  // not assumed).
  if (H("costarring") != H("liquid")) {
    SND_CHECK_MSG(false, "the pair does not collide under snd_hash_id");
    return;
  }
  Proj p;
  p.Profile("costarring", "Main", "\"deviceKinds\": [\"hdmi\"]");
  p.Obj("snapshots/liquid.json", "snapshot", "liquid",
        "\"bank\": \"Main\", \"values\": [{\"kind\": \"busVolume\", \"bus\": \"Master\", \"value\": -1}]");
  bt::Diagnostics d;
  SND_CHECK(!p.Build(&d));
  SND_CHECK_MSG(Has(d, bt::Severity::Error, {"id collision", "costarring", "liquid"}), "%s", Dump(d).c_str());
}

// --- compatibility with the buildtool of 979a121 -----------------------------------------------------

namespace {
// A project without output profiles, valid for the buildtool of 979a121 and of bank format 2.2.
inline void FillCompatProject(std::map<std::string, std::string>& f) {
  f["banks/Dep.json"] = R"({"type": "bank", "guid": "c0a70000-0000-4000-8000-000000000001", "name": "Dep"})";
  f["banks/Main.json"] =
      R"({"type": "bank", "guid": "c0a70000-0000-4000-8000-000000000002", "name": "Main", "dependsOn": ["Dep"]})";
  f["buses/Master.json"] =
      R"({"type": "bus", "guid": "c0a70000-0000-4000-8000-000000000003", "name": "Master", "master": true, "meter": true})";
  f["buses/Rev.json"] = R"({"type": "bus", "guid": "c0a70000-0000-4000-8000-000000000004", "name": "Rev", "parent": "Master"})";
  f["buses/Sfx.json"] =
      R"({"type": "bus", "guid": "c0a70000-0000-4000-8000-000000000005", "name": "Sfx", "parent": "Master", "volumeDb": -3,
          "sends": [{"bus": "Rev", "levelDb": -6}], "effects": [{"type": "snd.fx.lowpass", "params": [8000, 0.7]}]})";
  f["categories/SE.json"] = R"({"type": "category", "guid": "c0a70000-0000-4000-8000-000000000006", "name": "SE"})";
  f["parameters/Speed.json"] =
      R"({"type": "parameter", "guid": "c0a70000-0000-4000-8000-000000000007", "name": "Speed", "min": 0, "max": 10,
          "default": 1, "rampRate": 5})";
  f["snapshots/Pause.json"] =
      R"({"type": "snapshot", "guid": "c0a70000-0000-4000-8000-000000000008", "name": "Pause", "bank": "Main",
          "values": [{"kind": "busVolume", "bus": "Sfx", "value": -10}, {"kind": "sendLevel", "bus": "Sfx", "send": 0, "value": -20}]})";
  f["mix/Duck.json"] =
      R"({"type": "ducking", "guid": "c0a70000-0000-4000-8000-000000000009", "bank": "Main", "kind": "rule", "source": "SE",
          "target": "Rev", "amountDb": -6})";
  f["events/Beep.json"] =
      R"({"type": "event", "guid": "c0a70000-0000-4000-8000-00000000000a", "name": "SE/Beep", "bank": "Main", "bus": "Sfx",
          "category": "SE", "aliases": ["SE/Bip"],
          "curves": [{"parameter": "Speed", "target": "pitch", "points": [[0, 0], [10, 1200]]}],
          "tracks": [{"clips": [{"synth": {"kind": "oscillator", "waveform": "square", "frequencyHz": 220}}]}]})";
  f["events/Tone.json"] =
      R"({"type": "event", "guid": "c0a70000-0000-4000-8000-00000000000b", "name": "Dep/Tone", "bank": "Dep", "bus": "Master",
          "tracks": [{"clips": [{"synth": {"kind": "oscillator", "waveform": "sine", "frequencyHz": 440}}]}]})";
}

// FNV-1a 64 of a file with the format minor (bytes 6..7) and the header checksum (52..55) zeroed.
std::uint64_t MaskedFnv(const std::vector<std::uint8_t>& b) {
  std::uint64_t h = 0xcbf29ce484222325ull;
  for (std::size_t i = 0; i < b.size(); ++i) {
    const std::uint8_t x = ((i >= 6 && i < 8) || (i >= 52 && i < 56)) ? std::uint8_t{0} : b[i];
    h ^= x;
    h *= 0x100000001b3ull;
  }
  return h;
}
}  // namespace

// Task brief (bank 2.2 compatibility): a bank built from a project without profiles is byte-identical to
// the one the buildtool of 979a121 (bank format 2.1) builds, except the format minor and the header
// checksum. The sizes and digests below were produced by a program linked against the buildtool built
// from commit 979a121 (`git worktree add <dir> 979a121`, target sonus_buildtool), building this same
// in-memory project and printing MaskedFnv of every output; they are a property of that old tool, not
// of the code under test. ids.json and sonus_ids.h did not change either.
SND_TEST(IndepOutputProfileBuild, ProjectWithoutProfilesMatchesThe979a121Build) {
  Source src;
  FillCompatProject(src.files);
  std::vector<bt::OutputFile> out;
  bt::BuildOptions o;
  o.projectDir = "mem";
  o.source = &src;
  o.memoryOutput = &out;
  bt::Diagnostics d;
  bt::BuildResult br;
  INDEP_REQUIRE_MSG(bt::Build(o, d, &br), "%s", Dump(d).c_str());
  struct Expect {
    const char* path;
    std::size_t size;
    std::uint64_t fnv;
    bool bank;
  };
  const Expect expect[] = {{"Dep.sndb", 2496u, 0xdba5ae21f0c648fdull, true},
                           {"Main.sndb", 6848u, 0x5827968e926b5472ull, true},
                           {"ids.json", 2082u, 0xa56f3fa0d4ce2df4ull, false},
                           {"sonus_ids.h", 1746u, 0xdfec43d5131b29b2ull, false}};
  SND_CHECK_EQ(out.size(), sizeof(expect) / sizeof(expect[0]));
  for (const Expect& e : expect) {
    const bt::OutputFile* f = nullptr;
    for (const bt::OutputFile& x : out) {
      if (x.path == e.path) f = &x;
    }
    INDEP_REQUIRE_MSG(f != nullptr, "%s missing", e.path);
    SND_CHECK_MSG(f->bytes.size() == e.size, "%s: %zu bytes, 979a121 wrote %zu", e.path, f->bytes.size(), e.size);
    SND_CHECK_MSG(MaskedFnv(f->bytes) == e.fnv, "%s differs from the 979a121 build beyond the minor and the header checksum",
                  e.path);
    if (e.bank) {
      std::uint16_t minor = 0;
      std::memcpy(&minor, f->bytes.data() + 6, 2);
      SND_CHECK_EQ(minor, bf::kFormatMinor);  // the current minor (2.2 when written; 2.3 since 1.4, D-246)
      SND_CHECK(ReadBank(&f->bytes).ok);  // the new header checksum is valid
    }
  }
}

// --- null (project-format.md "`null` の読み方", the outputProfile section) -------------------------

SND_TEST(IndepOutputProfileBuild, NullOfAnOptionalMemberIsTheOmittedMember) {
  // "任意のメンバ ... を null にすると、書かないのと同じになる（上の表の既定値）".
  Row omitted{};
  SND_REQUIRE(BuildOne("\"deviceKinds\": [\"hdmi\"]", &omitted));
  for (const char* m : {"transports", "speakerLayouts", "snapshot", "spatial", "latency", "latencyOffsetMs", "stage",
                        "stageAmount", "transitionMs", "priority", "notes"}) {
    Row x{};
    bt::Diagnostics d;
    const bool ok = BuildOne(std::string("\"deviceKinds\": [\"hdmi\"], \"") + m + "\": null", &x, &d);
    SND_CHECK_MSG(ok, "%s: null was not read as omitted\n%s", m, Dump(d).c_str());
    if (ok) SND_CHECK_MSG(std::memcmp(&x, &omitted, sizeof(Row)) == 0, "%s: null gives another row than omitting it", m);
    SND_CHECK_MSG(d.errors() == 0u, "%s: %s", m, Dump(d).c_str());
  }
  // Every optional member null at once.
  Row all{};
  SND_REQUIRE(BuildOne("\"deviceKinds\": [\"hdmi\"], \"transports\": null, \"speakerLayouts\": null, \"snapshot\": null, "
                       "\"spatial\": null, \"latency\": null, \"latencyOffsetMs\": null, \"stage\": null, \"stageAmount\": null, "
                       "\"transitionMs\": null, \"priority\": null, \"notes\": null",
                       &all));
  SND_CHECK_EQ(std::memcmp(&all, &omitted, sizeof(Row)), 0);
  // "bank: null は bank の無いプロファイルで、上の警告が出る".
  Proj p;
  p.Profile("NullBank", "", "\"bank\": null, \"deviceKinds\": [\"hdmi\"]");
  bt::Diagnostics d;
  INDEP_REQUIRE_MSG(p.Build(&d), "%s", Dump(d).c_str());
  SND_CHECK_MSG(Has(d, bt::Severity::Warning, {"not built into any bank"}), "%s", Dump(d).c_str());
  for (const char* b : {"Main.sndb", "Dep.sndb", "Dep2.sndb", "Up.sndb", "Other.sndb"}) {
    SND_CHECK_EQ(ReadBank(p.File(b)).rows.size(), std::size_t{0});
  }
}

SND_TEST(IndepOutputProfileBuild, NullWhereNullIsAnError) {
  // "deviceKinds: null は、deviceKinds を書かないのと同じエラー（outputProfile needs "deviceKinds"）".
  ExpectError("\"deviceKinds\": null", {"outputProfile needs \"deviceKinds\""});
  // "aliases: null はエラー（"aliases" must be an array of strings）".
  ExpectError("\"aliases\": null, \"deviceKinds\": [\"hdmi\"]", {"\"aliases\" must be an array of strings"});
  // "配列の要素の null（["hdmi", null] など）は、知らない名前のエラー（unknown deviceKinds name (non-string)。
  //  transports と speakerLayouts も同じ）".
  ExpectError("\"deviceKinds\": [\"hdmi\", null]", {"unknown deviceKinds name (non-string)"});
  ExpectError("\"deviceKinds\": [null]", {"unknown deviceKinds name (non-string)"});
  ExpectError("\"deviceKinds\": [\"hdmi\"], \"transports\": [\"usb\", null]", {"unknown transports name (non-string)"});
  ExpectError("\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [null, \"stereo\"]",
              {"unknown speakerLayouts name (non-string)"});
  // "同じメンバを 2 回書くのは、値が null でもエラー（1 節。duplicate member）".
  ExpectError("\"deviceKinds\": [\"hdmi\"], \"stageAmount\": 0.5, \"stageAmount\": null", {"duplicate member"});
  ExpectError("\"deviceKinds\": [\"hdmi\"], \"priority\": null, \"priority\": null", {"duplicate member"});
  ExpectError("\"deviceKinds\": [\"hdmi\"], \"transports\": null, \"transports\": [\"usb\"]", {"duplicate member"});
  ExpectError("\"deviceKinds\": null, \"deviceKinds\": [\"hdmi\"]", {"duplicate member"});
}

// --- negative subnormals and -0 (project-format.md: stageAmount 0..1, transitionMs 0..10000, read as real
//     numbers: a negative subnormal is below 0, -0 is 0) -----------------------------------------------

namespace {

// Runs f with FTZ+DAZ (MXCSR bits 15 and 6) on the calling thread when `daz`; false when this CPU has
// no MXCSR (the DAZ half is then not run).
template <class F>
bool WithDaz(bool daz, F f) {
#if defined(INDEP_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  if (daz) {
    _mm_setcsr(saved | 0x8040u);
    volatile float sub = std::bit_cast<float>(0x80000001u);
    if (!(sub == 0.0f)) {  // DAZ is not on: do not pretend
      _mm_setcsr(saved);
      return false;
    }
  }
  f();
  _mm_setcsr(saved);
  return true;
#else
  if (daz) return false;
  f();
  return true;
#endif
}

}  // namespace

SND_TEST(IndepOutputProfileBuild, NegativeSubnormalsAreBelowZeroAndMinusZeroIsZero) {
  const std::string k = "\"deviceKinds\": [\"hdmi\"], ";
  for (bool daz : {false, true}) {
    const bool ran = WithDaz(daz, [&] {
      // Below 0: an error for both members. -1.401298464324817e-45 and -1.1754942106924411e-38 are the
      // binary32 negative subnormals 0x80000001 and 0x807FFFFF; -1e-40 is one in between.
      for (const char* v : {"-1.401298464324817e-45", "-1.1754942106924411e-38", "-1e-40"}) {
        ExpectError(k + "\"stageAmount\": " + v);
        ExpectError(k + "\"transitionMs\": " + v);  // an authored negative transition
      }
      // -0 is 0: inside both ranges; "transitionMs: -0 は書かれた 0 ms" (not the "not authored" -1).
      Row x{};
      if (BuildOne(k + "\"stageAmount\": -0, \"transitionMs\": -0", &x)) {
        SND_CHECK(x.stageAmount == 0.0f);
        SND_CHECK(x.transitionMs == 0.0f);
        SND_CHECK(Bits(x.transitionMs) != Bits(-1.0f));
      } else {
        SND_CHECK_MSG(false, "-0 refused (DAZ %s)", daz ? "on" : "off");
      }
    });
    if (!ran) snd::test::Note("no MXCSR / DAZ on this CPU: the DAZ half is not run");
  }
}

SND_TEST(IndepOutputProfileBuild, BuildBytesDoNotDependOnDaz) {
  // The same project builds the same bytes whatever the calling thread's FTZ/DAZ, with -0 and the range
  // ends authored.
  auto build = [](std::vector<bt::OutputFile>* out) {
    Proj p;
    p.Profile("Zeros", "Main",
              "\"deviceKinds\": [\"hdmi\"], \"stageAmount\": -0, \"transitionMs\": -0, \"latencyOffsetMs\": -0");
    p.Profile("Ends", "Main",
              "\"deviceKinds\": [\"speakers\"], \"stageAmount\": 1, \"transitionMs\": 10000, \"latencyOffsetMs\": -1000");
    bt::Diagnostics d;
    const bool ok = p.Build(&d);
    *out = p.out;
    return ok;
  };
  std::vector<bt::OutputFile> off, on;
  bool okOff = false, okOn = false;
  WithDaz(false, [&] { okOff = build(&off); });
  if (!WithDaz(true, [&] { okOn = build(&on); })) {
    snd::test::Note("no MXCSR / DAZ on this CPU: the DAZ half is not run");
    return;
  }
  SND_REQUIRE(okOff && okOn);
  SND_REQUIRE_EQ(off.size(), on.size());
  for (std::size_t i = 0; i < off.size(); ++i) {
    SND_CHECK_EQ(off[i].path, on[i].path);
    SND_CHECK_MSG(off[i].bytes == on[i].bytes, "%s differs with DAZ on", off[i].path.c_str());
  }
}
SND_TEST(IndepOutputProfileBuild, DoubleSubnormalBelowZeroDoesNotDependOnDaz) {
  // project-format.md: stageAmount 0..1, transitionMs 0..10000, read as real numbers (STATUS.md 5, 09: a value
  // below 0 is below 0, whatever the calling thread's FTZ/DAZ). -4.9e-324 is the smallest negative double
  // (a double subnormal): below 0, so an error with DAZ on as with DAZ off.
  const std::string k = "\"deviceKinds\": [\"hdmi\"], ";
  for (bool daz : {false, true}) {
    const bool ran = WithDaz(daz, [&] {
      ExpectError(k + "\"stageAmount\": -4.9e-324");
      ExpectError(k + "\"transitionMs\": -4.9e-324");
      ExpectError(k + "\"stageAmount\": -2.2250738585072009e-308");  // the largest negative double subnormal
    });
    if (!ran) snd::test::Note("no MXCSR / DAZ on this CPU: the DAZ half is not run");
  }
}

SND_TEST(IndepOutputProfileBuild, SubnormalBytesDoNotDependOnFtz) {
  // The bytes a build writes do not depend on the calling thread's FTZ/DAZ (STATUS.md 5, 09). A value in a
  // binary32 subnormal is written as its correctly rounded binary32 value: 1e-40 / 2^-149 = 71362.38...,
  // so 1e-40 -> 71362 * 2^-149 = 0x000116C2 and -1e-40 -> 0x800116C2 (checked with FTZ off and on).
  const std::string body =
      "\"deviceKinds\": [\"hdmi\"], \"stageAmount\": 1e-40, \"transitionMs\": 1e-40, \"latencyOffsetMs\": -1e-40";
  for (bool daz : {false, true}) {
    const bool ran = WithDaz(daz, [&] {
      Row x{};
      if (!BuildOne(body, &x)) {
        SND_CHECK_MSG(false, "build failed (FTZ/DAZ %s)", daz ? "on" : "off");
        return;
      }
      SND_CHECK_MSG(Bits(x.stageAmount) == 0x000116C2u, "FTZ %s: stageAmount 0x%08x", daz ? "on" : "off", Bits(x.stageAmount));
      SND_CHECK_MSG(Bits(x.transitionMs) == 0x000116C2u, "FTZ %s: transitionMs 0x%08x", daz ? "on" : "off", Bits(x.transitionMs));
      SND_CHECK_MSG(Bits(x.latencyOffsetMs) == 0x800116C2u, "FTZ %s: latencyOffsetMs 0x%08x", daz ? "on" : "off",
                    Bits(x.latencyOffsetMs));
    });
    if (!ran) snd::test::Note("no MXCSR / DAZ on this CPU: the DAZ half is not run");
  }
}
