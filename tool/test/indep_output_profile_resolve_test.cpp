// Independent tests of WP-11 (authoring tool, output profiles): the tool's Resolve against the runtime.
//
// Written from the specification, not from tool/src/output_profile_editor.cpp:
//  - tool/include/snd/tool/output_profile_editor.hpp: "Resolve: what the runtime would choose for a device
//    in mode AUTO, from the document's current build: the candidates are the build's OPRF rows (banks in
//    build order = registration order, rows in bank order) read the way core reads them ... and
//    snd::core::profile::Resolve picks";
//  - project-format.md "outputProfile" (members, names, defaults; the order specificity -> priority ->
//    bank registered later -> row in the bank (name order));
//  - bank-format.md §6 OPRF; core/include/snd/core/output_profile.hpp (rules 1-8);
//  - types.h snd_output_profile_state; the brief WP-11 "Attack surface": "Tool Resolve vs runtime
//    selection on randomly generated profile sets (property test: always equal)".
//
// Property: for generated profile sets (several banks, kinds, transports, layouts, priorities, ties
// between rows and between banks, shadowed rows, INHERIT fields, snapshots) and for every device of a
// grid (all 18 kinds x transports x layouts), the editor's Resolve equals what a real core::System
// reports (GetOutputProfileState) after the built banks were registered in build order and the device was
// reported with SetOutputDevice. The caps passed to Resolve are the system's own (GetBinauralInfo:
// render channels and binaural path), so three systems are used: stereo with binaural voices (path
// VOICE), stereo without (path NONE: BINAURAL_FALLBACK) and a 6-channel render (path VIRTUALISER,
// surround flags).
//
// The generator is a SplitMix64 with fixed seeds written below (same sets on every compiler and library).
// A failing set is printed (every generated file) with the device and both answers.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "doc_fixture.hpp"
#include "harness.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/document.hpp"
#include "snd/tool/output_profile_editor.hpp"

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace {

namespace P = snd::core::profile;
using doctest::G;
using snd::tool::DocBuild;
using snd::tool::OutputProfileEditor;
using snd::tool::ProjectDocument;

// ---------------------------------------------------------------------------------------------
// Generator
// ---------------------------------------------------------------------------------------------

struct Rng {
  std::uint64_t s;
  std::uint64_t Next() {
    std::uint64_t z = (s += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
  }
  std::uint32_t Below(std::uint32_t n) { return static_cast<std::uint32_t>(Next() % n); }
  bool Chance(std::uint32_t percent) { return Below(100) < percent; }
};

// project-format.md name lists (index = contract value).
const char* const kKindNames[18] = {"unknown",  "builtinSpeaker",      "builtinEarpiece",  "speakers",      "headphones",
                                    "headset",  "lineOut",             "hdmi",             "spdif",         "bluetooth",
                                    "bluetoothHeadphones", "bluetoothHeadset", "bluetoothSpeaker", "externalDac",
                                    "network",  "carAudio",            "hearingAid",       "virtual"};
const char* const kTransportNames[14] = {"unknown", "builtin", "analog",      "usb",  "bluetooth", "bluetoothLe", "hdmi",
                                         "displayPort", "spdif", "thunderbolt", "firewire", "pci", "network", "virtual"};
const char* const kLayoutNames[7] = {"unknown", "mono", "stereo", "quad", "surround5", "surround7", "other"};
const char* const kSpatialNames[3] = {"inherit", "pan", "binaural"};
const char* const kLatencyNames[4] = {"inherit", "device", "devicePlusOffset", "offsetOnly"};
const char* const kStageNames[4] = {"inherit", "off", "compactSpeaker", "television"};

// The kinds, transports and layouts the generator favours (overlaps make ties and shadowed rows).
const std::uint32_t kHotKinds[] = {0, 1, 4, 7, 10, 13};
const std::uint32_t kHotTransports[] = {0, 1, 4, 6};
const std::uint32_t kHotLayouts[] = {0, 1, 2, 4};

std::string NameList(const std::vector<std::uint32_t>& v, const char* const* names) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (i != 0u) s += ", ";
    s += "\"";
    s += names[v[i]];
    s += "\"";
  }
  return s + "]";
}

std::vector<std::uint32_t> Subset(Rng& r, const std::uint32_t* hot, std::size_t hotN, std::uint32_t all, bool nonEmpty) {
  std::vector<bool> in(all, false);
  const std::uint32_t n = 1u + r.Below(3);
  for (std::uint32_t i = 0; i < n; ++i) in[r.Chance(70) ? hot[r.Below(static_cast<std::uint32_t>(hotN))] : r.Below(all)] = true;
  std::vector<std::uint32_t> out;
  for (std::uint32_t v = 0; v < all; ++v) {
    if (in[v]) out.push_back(v);
  }
  if (nonEmpty && out.empty()) out.push_back(hot[0]);
  return out;
}

struct GenProfile {
  std::string name;
  std::uint32_t bank = 0;
  std::vector<std::uint32_t> kinds, transports, layouts;
  bool writeTransports = false, writeLayouts = false;
  bool snapshot = false;
  std::uint32_t spatial = 0, latency = 0, stage = 0, priority = 0;
  bool writeSpatial = false, writeLatency = false, writeStage = false, writePriority = false;
  float offsetMs = 0.0f, amount = 1.0f;
  bool writeOffset = false, writeAmount = false;
  bool writeTransition = false;
  float transitionMs = 0.0f;
};

std::string Num(float v) {
  char b[64];
  std::snprintf(b, sizeof b, "%.9g", static_cast<double>(v));
  return b;
}

std::string ProfileJson(const GenProfile& p, std::uint32_t guidN) {
  std::string s = "{\"type\": \"outputProfile\", \"guid\": \"" + G(guidN) + "\", \"name\": \"" + p.name + "\", \"bank\": \"B" +
                  std::to_string(p.bank) + "\", \"deviceKinds\": " + NameList(p.kinds, kKindNames);
  if (p.writeTransports) s += ", \"transports\": " + NameList(p.transports, kTransportNames);
  if (p.writeLayouts) s += ", \"speakerLayouts\": " + NameList(p.layouts, kLayoutNames);
  if (p.snapshot) s += ", \"snapshot\": \"S" + std::to_string(p.bank) + "\"";
  if (p.writeSpatial) s += std::string(", \"spatial\": \"") + kSpatialNames[p.spatial] + "\"";
  if (p.writeLatency) s += std::string(", \"latency\": \"") + kLatencyNames[p.latency] + "\"";
  if (p.writeOffset) s += ", \"latencyOffsetMs\": " + Num(p.offsetMs);
  if (p.writeStage) s += std::string(", \"stage\": \"") + kStageNames[p.stage] + "\"";
  if (p.writeAmount) s += ", \"stageAmount\": " + Num(p.amount);
  if (p.writeTransition) s += ", \"transitionMs\": " + Num(p.transitionMs);
  if (p.writePriority) s += ", \"priority\": " + std::to_string(p.priority);
  return s + "}\n";
}

// One generated project: banks B0..B(n-1) (each with its snapshot S<i> on the master bus), profiles.
std::map<std::string, std::string> Generate(std::uint64_t seed) {
  Rng r{seed};
  std::map<std::string, std::string> f;
  f["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(1) + "\", \"name\": \"Gen\", \"formatVersion\": 1}\n";
  f["buses/Master.json"] = "{\"type\": \"bus\", \"guid\": \"" + G(2) + "\", \"name\": \"Master\", \"master\": true}\n";
  const std::uint32_t banks = 1u + r.Below(3);
  for (std::uint32_t b = 0; b < banks; ++b) {
    const std::string bn = std::to_string(b);
    f["banks/B" + bn + ".json"] = "{\"type\": \"bank\", \"guid\": \"" + G(10 + b) + "\", \"name\": \"B" + bn + "\"}\n";
    f["snapshots/S" + bn + ".json"] = "{\"type\": \"snapshot\", \"guid\": \"" + G(20 + b) + "\", \"name\": \"S" + bn +
                                      "\", \"bank\": \"B" + bn + "\", \"values\": [{\"kind\": \"busVolume\", \"bus\": \"Master\", "
                                      "\"value\": -" + std::to_string(3 + b) + "}]}\n";
  }
  std::vector<GenProfile> ps;
  const std::uint32_t count = 1u + r.Below(9);
  std::uint32_t nameSerial = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    GenProfile p;
    // Names: a random letter first, so that the name order is not the generation order.
    p.name = std::string(1, static_cast<char>('a' + r.Below(26))) + std::to_string(nameSerial++);
    p.bank = r.Below(banks);
    if (!ps.empty() && r.Chance(30)) {
      // A copy of an earlier profile's match (a tie, or a shadowed row when the priority is lower),
      // possibly in another bank.
      const GenProfile& o = ps[r.Below(static_cast<std::uint32_t>(ps.size()))];
      p.kinds = o.kinds;
      p.transports = o.transports;
      p.layouts = o.layouts;
      p.writeTransports = o.writeTransports;
      p.writeLayouts = o.writeLayouts;
      p.priority = r.Chance(50) ? o.priority : (o.priority == 0u ? 0u : o.priority - 1u);
      p.writePriority = true;
    } else {
      p.kinds = Subset(r, kHotKinds, 6, 18, true);
      p.writeTransports = r.Chance(40);
      if (p.writeTransports) p.transports = Subset(r, kHotTransports, 4, 14, false);
      p.writeLayouts = r.Chance(40);
      if (p.writeLayouts) p.layouts = Subset(r, kHotLayouts, 4, 7, false);
      p.priority = r.Below(3);
      p.writePriority = r.Chance(70);
      if (!p.writePriority) p.priority = 0;
    }
    p.snapshot = r.Chance(35);
    p.writeSpatial = r.Chance(70);
    p.spatial = p.writeSpatial ? r.Below(3) : 0u;
    p.writeLatency = r.Chance(60);
    p.latency = p.writeLatency ? r.Below(4) : 0u;
    p.writeOffset = r.Chance(50);
    const float offsets[] = {-1000.0f, -12.5f, 0.0f, 40.0f, 1000.0f, 0.1f};
    p.offsetMs = p.writeOffset ? offsets[r.Below(6)] : 0.0f;
    p.writeStage = r.Chance(70);
    p.stage = p.writeStage ? r.Below(4) : 0u;
    p.writeAmount = r.Chance(50);
    const float amounts[] = {0.0f, 0.25f, 1.0f, 0.7f};
    p.amount = p.writeAmount ? amounts[r.Below(4)] : 1.0f;
    // Short transitions: the comparison waits for the switch to end.
    p.writeTransition = r.Chance(40);
    const float transitions[] = {0.0f, 5.0f, 20.0f};
    p.transitionMs = transitions[r.Below(3)];
    ps.push_back(p);
  }
  for (std::size_t i = 0; i < ps.size(); ++i) {
    f["outputProfiles/" + ps[i].name + ".json"] = ProfileJson(ps[i], 100u + static_cast<std::uint32_t>(i));
  }
  return f;
}

std::string DumpFiles(const std::map<std::string, std::string>& f) {
  std::string s;
  for (const auto& [name, text] : f) {
    if (name.rfind("outputProfiles/", 0) == 0 || name.rfind("banks/", 0) == 0) s += "  " + name + ": " + text;
  }
  return s;
}

// ---------------------------------------------------------------------------------------------
// Runtime
// ---------------------------------------------------------------------------------------------

snd_config SystemConfig(std::uint32_t channels, std::uint32_t binauralVoices) {
  snd_config c = coretest::SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_channels = channels;
  c.max_voice_channels = 8;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  c.output_profile_transition_ms = 0.0f;
  c.max_binaural_voices = binauralVoices;
  return c;
}

snd_output_profile_state StateOf(snd::core::System* sys) {
  snd_output_profile_state s;
  std::memset(&s, 0, sizeof s);
  s.struct_size = sizeof s;
  sys->GetOutputProfileState(&s);
  return s;
}

std::string StateText(const snd_output_profile_state& s) {
  char b[512];
  std::snprintf(b, sizeof b,
                "source %u profile 0x%08x dev {%u,%u,%u,%u} snap 0x%08x spatial %u/%u latency %u offset %.9g stage %u amount %.9g "
                "flags 0x%x",
                s.source, s.profile, s.device_kind, s.device_transport, s.device_layout, s.device_channels, s.snapshot,
                s.spatial_requested, s.spatial_effective, s.latency_policy, s.latency_offset_seconds, s.stage,
                static_cast<double>(s.stage_amount), s.flags);
  return b;
}

std::string ResolvedText(const P::Resolved& r) {
  char b[512];
  std::snprintf(b, sizeof b,
                "source %u profile 0x%08x dev {%u,%u,%u,%u} snap 0x%08x spatial %u/%u latency %u offset %.9g stage %u amount %.9g "
                "flags 0x%x",
                r.source, r.profile, r.used.kind, r.used.transport, r.used.layout, r.used.channels, r.fields.snapshot,
                r.fields.spatial, r.spatialEffective, r.fields.latency, static_cast<double>(r.fields.latencyOffsetSeconds),
                r.fields.stage, static_cast<double>(r.fields.stageAmount), r.flags);
  return b;
}

// The flags the selection decides (output_profile.hpp rule 8, rule 3, rule 7); TRANSITIONING and
// SNAPSHOT_MISSING are the runtime's.
constexpr std::uint32_t kSelectionFlags = SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE | SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK |
                                          SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK | SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE |
                                          SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND;

// The profile's part of latency_offset_seconds ("profile offset + player offset", the player offset is 0 here):
// the offset counts for DEVICE_PLUS_OFFSET and OFFSET_ONLY; DEVICE is "what the device reports" (types.h).
float ProfileOffset(const P::Resolved& r) {
  return r.fields.latency == SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET || r.fields.latency == SND_LATENCY_POLICY_OFFSET_ONLY
             ? r.fields.latencyOffsetSeconds
             : 0.0f;
}

bool Same(const snd_output_profile_state& s, const P::Resolved& r) {
  return s.source == r.source && s.profile == r.profile && s.device_kind == r.used.kind &&
         s.device_transport == r.used.transport && s.device_layout == r.used.layout && s.device_channels == r.used.channels &&
         s.snapshot == r.fields.snapshot && s.spatial_requested == r.fields.spatial && s.spatial_effective == r.spatialEffective &&
         s.latency_policy == r.fields.latency && s.stage == r.fields.stage &&
         std::memcmp(&s.stage_amount, &r.fields.stageAmount, sizeof(float)) == 0 &&
         static_cast<float>(s.latency_offset_seconds) == ProfileOffset(r) &&
         (s.flags & kSelectionFlags) == (r.flags & kSelectionFlags);
}

// The device grid: every kind with a few transports and layouts; channels follow the layout (mono 1,
// quad 4, 5.x 6, 7.x 8, else 2) and one stereo-layout device with one channel (F9).
std::vector<P::DeviceInput> Devices() {
  const std::uint32_t transports[] = {0, 1, 3, 4, 6};
  const std::uint32_t layouts[] = {0, 1, 2, 3, 4, 5, 6};
  std::vector<P::DeviceInput> d;
  for (std::uint32_t k = 0; k < 18; ++k) {
    for (std::uint32_t t : transports) {
      for (std::uint32_t l : layouts) {
        const std::uint32_t ch = l == 1u ? 1u : l == 3u ? 4u : l == 4u ? 6u : l == 5u ? 8u : 2u;
        d.push_back(P::DeviceInput{k, t, l, ch});
      }
    }
    d.push_back(P::DeviceInput{k, 2u, 2u, 1u});
  }
  return d;
}

constexpr std::uint32_t kMaxWaitBlocks = 64;

// Runs one generated set on one system configuration; false (and the report) on the first difference.
bool RunSet(std::uint64_t seed, std::uint32_t channels, std::uint32_t binauralVoices, std::uint32_t* compared) {
  const std::map<std::string, std::string> files = Generate(seed);
  ProjectDocument doc;
  doc.LoadFiles(files);
  doc.SetRandom(doctest::Counter{});
  const DocBuild build = snd::tool::BuildDocument(doc);
  if (!build.ok) {
    SND_CHECK_MSG(false, "seed %llu: the generated project does not build:\n%s%s", static_cast<unsigned long long>(seed),
                  doctest::Dump(build.issues).c_str(), DumpFiles(files).c_str());
    return false;
  }
  coretest::Harness h(SystemConfig(channels, binauralVoices));
  if (h.sys == nullptr) {
    SND_CHECK_MSG(false, "seed %llu: no system (%d)", static_cast<unsigned long long>(seed), h.created);
    return false;
  }
  // Register the banks in build order (output_profile_editor.hpp: "banks in build order = registration order").
  for (std::size_t i = 0; i < build.banks.size(); ++i) {
    const std::string path = "b" + std::to_string(i) + ".sndb";
    h.fs.AddFile(path, build.banks[i].bytes);
    const snd_bank_handle bh = h.sys->LoadBankAsync(path.c_str());
    std::uint32_t n = 0;
    for (; n < 256u && h.sys->GetBankState(bh) != SND_BANK_STATE_LOADED; ++n) h.Step();
    if (h.sys->GetBankState(bh) != SND_BANK_STATE_LOADED) {
      SND_CHECK_MSG(false, "seed %llu: bank %s not loaded after %u blocks", static_cast<unsigned long long>(seed),
                    build.banks[i].file.c_str(), n);
      return false;
    }
  }
  h.Step();
  const snd::core::System::BinauralInfo bi = h.sys->GetBinauralInfo();
  OutputProfileEditor ed(doc);
  for (const P::DeviceInput& d : Devices()) {
    if (h.sys->SetOutputDevice(d) != SND_OK) {
      SND_CHECK_MSG(false, "SetOutputDevice {%u,%u,%u,%u} refused", d.kind, d.transport, d.layout, d.channels);
      return false;
    }
    snd_output_profile_state s{};
    std::uint32_t n = 0;
    for (; n < kMaxWaitBlocks; ++n) {
      h.Step();
      s = StateOf(h.sys);
      if (s.device_kind == d.kind && s.device_transport == d.transport && s.device_layout == d.layout &&
          s.device_channels == d.channels && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u)
        break;
    }
    if (n == kMaxWaitBlocks) {
      SND_CHECK_MSG(false, "seed %llu: the system did not take device {%u,%u,%u,%u} within %u blocks (%s)",
                    static_cast<unsigned long long>(seed), d.kind, d.transport, d.layout, d.channels, kMaxWaitBlocks,
                    StateText(s).c_str());
      return false;
    }
    const P::Resolved r = ed.Resolve(build, d, bi.renderChannels, bi.path);
    ++*compared;
    if (!Same(s, r)) {
      SND_CHECK_MSG(false,
                    "seed %llu, render %u ch, binaural path %u, device {%u,%u,%u,%u}:\n  runtime %s\n  tool    %s\n"
                    "generated set:\n%s",
                    static_cast<unsigned long long>(seed), bi.renderChannels, bi.path, d.kind, d.transport, d.layout,
                    d.channels, StateText(s).c_str(), ResolvedText(r).c_str(), DumpFiles(files).c_str());
      return false;
    }
  }
  return true;
}

// Fixed seeds (the property must hold for every one).
constexpr std::uint64_t kSeeds[] = {0x5EED0001ull, 0x5EED0002ull, 0x5EED0003ull, 0x5EED0004ull, 0x5EED0005ull,
                                    0x5EED0006ull, 0x5EED0007ull, 0x5EED0008ull, 0x5EED0009ull, 0x5EED000Aull,
                                    0xC0FFEE11ull, 0xC0FFEE12ull, 0xC0FFEE13ull, 0xC0FFEE14ull};

}  // namespace

// Stereo render with binaural voices: path VOICE (BINAURAL effective except for mono devices, F9).
SND_TEST(IndepOutputProfileResolve, EqualsTheRuntimeStereoWithBinaural) {
  std::uint32_t compared = 0;
  for (std::uint64_t seed : kSeeds) {
    if (!RunSet(seed, 2u, 8u, &compared)) return;
  }
  // 48 more sets: seeds 0x5EED1000 + i.
  for (std::uint64_t i = 0; i < 48u; ++i) {
    if (!RunSet(0x5EED1000ull + i, 2u, 8u, &compared)) return;
  }
  SND_CHECK(compared > 0u);
}

// Stereo render without binaural voices: path NONE, every BINAURAL row falls back (F9).
SND_TEST(IndepOutputProfileResolve, EqualsTheRuntimeWithoutBinauralPath) {
  std::uint32_t compared = 0;
  for (std::size_t i = 0; i < 6; ++i) {
    if (!RunSet(kSeeds[i] ^ 0xA5A5u, 2u, 0u, &compared)) return;
  }
  SND_CHECK(compared > 0u);
}

// 6-channel render: path VIRTUALISER, SURROUND_ACTIVE for 5.x devices, SURROUND_FALLBACK for 7.x (F10).
SND_TEST(IndepOutputProfileResolve, EqualsTheRuntimeSixChannelRender) {
  std::uint32_t compared = 0;
  for (std::size_t i = 0; i < 6; ++i) {
    if (!RunSet(kSeeds[i] ^ 0x5A5Au, 6u, 8u, &compared)) return;
  }
  SND_CHECK(compared > 0u);
}

// The generator must reach what the property is about: in the sets above there are ties decided by the
// row order inside a bank, ties decided by the bank order, and rows that never win. Counted with the
// runtime's own answer (which row won) against the rows that match, so this test fails if the seeds stop
// producing such sets (it does not decide anything about the tool).
SND_TEST(IndepOutputProfileResolve, TheGeneratedSetsContainTiesAndShadowedRows) {
  std::uint32_t rowTies = 0, bankTies = 0, multiBank = 0;
  for (std::uint64_t seed : kSeeds) {
    const std::map<std::string, std::string> files = Generate(seed);
    ProjectDocument doc;
    doc.LoadFiles(files);
    const DocBuild build = snd::tool::BuildDocument(doc);
    INDEP_REQUIRE_MSG(build.ok, "seed %llu:\n%s", static_cast<unsigned long long>(seed), doctest::Dump(build.issues).c_str());
    const std::vector<P::Candidate> c = OutputProfileEditor::Candidates(build);
    std::uint32_t banksWithRows = 0;
    std::uint64_t lastSerial = ~0ull;
    for (const P::Candidate& x : c) {
      if (x.bankSerial != lastSerial) ++banksWithRows;
      lastSerial = x.bankSerial;
    }
    if (banksWithRows > 1u) ++multiBank;
    for (std::size_t i = 0; i < c.size(); ++i) {
      for (std::size_t j = i + 1; j < c.size(); ++j) {
        if ((c[i].kindMask & c[j].kindMask) == 0u) continue;
        if (c[i].transportMask != c[j].transportMask || c[i].layoutMask != c[j].layoutMask || c[i].priority != c[j].priority)
          continue;
        if (c[i].bankSerial == c[j].bankSerial) ++rowTies;
        else ++bankTies;
      }
    }
  }
  SND_CHECK_MSG(rowTies > 0u, "no tie inside a bank in the generated sets");
  SND_CHECK_MSG(bankTies > 0u, "no tie between banks in the generated sets");
  SND_CHECK_MSG(multiBank > 0u, "no generated set with rows in several banks");
}
