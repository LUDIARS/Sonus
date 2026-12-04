// Output profiles read from registered banks (bank format 2.2 OPRF; seam S7, WP-09).
//
// Banks are built by the build tool from in-memory projects (project-format.md "outputProfile"), so
// this is the whole path: project JSON -> OPRF row -> core's row reader -> selection -> render.
// Expected values come from the design, never from the implementation's output:
//   selection   specificity (transport 2 + layout 1) -> priority -> bank registered last -> row
//               (name order); INHERIT fields take the built-in value of the device (D-227);
//   ramp        the profile weight of the snapshot is linear 0 -> 1 over F = round(T x rate) frames from
//               the switch block's start clock; the snapshot is Sfx -12 dB, the bus fader ramps per
//               block, so the first sample of block k + 1 carries the gain of the end clock of block k
//               (the pattern of core_output_profile_test / core_mix_test);
//   conversion  OPRF latencyOffsetMs / transitionMs are milliseconds, the state reports seconds.
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "harness.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/buildtool/source.hpp"
#include "snd/buildtool/wav.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/platform/cpu.hpp"
#include "snd/test/rt_guard.hpp"

using namespace coretest;
using snd::HashId;
namespace bt = snd::buildtool;
namespace pf = snd::core::profile;

namespace {

constexpr double kRate = 48000.0;
constexpr snd::Id kQuiet = HashId("Quiet");

// --- in-memory projects ----------------------------------------------------------------------
class MemSource final : public bt::ProjectSource {
 public:
  void Add(const std::string& path, const std::string& text) { files_[path] = std::vector<std::uint8_t>(text.begin(), text.end()); }
  void Add(const std::string& path, std::vector<std::uint8_t> bytes) { files_[path] = std::move(bytes); }
  void ListObjectFiles(std::vector<std::string>* out) const override {
    for (const auto& [p, b] : files_) {
      if (p.size() > 5 && p.compare(p.size() - 5, 5, ".json") == 0) out->push_back(p);
    }
  }
  bool ReadFile(const std::string& path, std::vector<std::uint8_t>* out) const override {
    auto it = files_.find(path);
    if (it == files_.end()) return false;
    *out = it->second;
    return true;
  }

 private:
  std::map<std::string, std::vector<std::uint8_t>> files_;
};

std::uint32_t g_guid = 0x100;
std::string Guid() {
  char b[48];
  std::snprintf(b, sizeof(b), "6f1c0e8a-0000-4000-8000-%012x", g_guid++);
  return b;
}

// Bank "Main": Master <- Sfx, a looping DC asset (0.5) played by event "dc" on Sfx, snapshot Quiet =
// Sfx -12 dB. `banks` adds more banks ({name, dependsOn}); `objects` adds files.
std::map<std::string, std::vector<std::uint8_t>> Build(const std::vector<std::pair<std::string, std::string>>& banks,
                                                       const std::vector<std::string>& objects) {
  MemSource s;
  s.Add("banks/Main.json", "{\"type\": \"bank\", \"guid\": \"" + Guid() + "\", \"name\": \"Main\"}");
  for (const auto& [name, dep] : banks) {
    s.Add("banks/" + name + ".json", "{\"type\": \"bank\", \"guid\": \"" + Guid() + "\", \"name\": \"" + name + "\"" +
                                         (dep.empty() ? "" : ", \"dependsOn\": [\"" + dep + "\"]") + "}");
  }
  s.Add("buses/Master.json", "{\"type\": \"bus\", \"guid\": \"" + Guid() + "\", \"name\": \"Master\", \"bank\": \"Main\"}");
  s.Add("buses/Sfx.json",
        "{\"type\": \"bus\", \"guid\": \"" + Guid() + "\", \"name\": \"Sfx\", \"bank\": \"Main\", \"parent\": \"Master\"}");
  bt::PcmData pcm;
  pcm.channels = 1;
  pcm.sampleRate = 48000;
  pcm.frames = 48000;
  pcm.samples.assign(48000, 0.5f);
  s.Add("audio/dc.wav", bt::WriteWav(pcm, bt::WavSampleFormat::Float32));
  s.Add("assets/dc.json", "{\"type\": \"asset\", \"guid\": \"" + Guid() +
                              "\", \"name\": \"dc\", \"file\": \"audio/dc.wav\", \"convert\": {\"default\": {\"codec\": \"PCMF\"}}}");
  s.Add("events/dc.json", "{\"type\": \"event\", \"guid\": \"" + Guid() +
                              "\", \"name\": \"dc\", \"bank\": \"Main\", \"bus\": \"Sfx\", "
                              "\"tracks\": [{\"clips\": [{\"asset\": \"dc\", \"loopCount\": 0}]}]}");
  s.Add("snapshots/Quiet.json", "{\"type\": \"snapshot\", \"guid\": \"" + Guid() +
                                    "\", \"name\": \"Quiet\", \"bank\": \"Main\", "
                                    "\"values\": [{\"kind\": \"busVolume\", \"bus\": \"Sfx\", \"value\": -12}]}");
  std::uint32_t i = 0;
  for (const std::string& o : objects) s.Add("outputProfiles/p" + std::to_string(i++) + ".json", o);
  bt::BuildOptions opt;
  opt.source = &s;
  opt.projectDir = "mem";
  std::vector<bt::OutputFile> files;
  opt.memoryOutput = &files;
  bt::Diagnostics d;
  bt::BuildResult r;
  const bool ok = bt::Build(opt, d, &r);
  std::string why;
  for (const bt::Diagnostic& x : d.items()) why += bt::Diagnostics::Format(x) + "\n";
  SND_CHECK_MSG(ok, "%s", why.c_str());
  std::map<std::string, std::vector<std::uint8_t>> out;
  for (bt::OutputFile& f : files) out[f.path] = std::move(f.bytes);
  return out;
}

std::string Profile(const std::string& name, const std::string& bank, const std::string& members) {
  return "{\"type\": \"outputProfile\", \"guid\": \"" + Guid() + "\", \"name\": \"" + name + "\", \"bank\": \"" + bank +
         "\", " + members + "}";
}

snd_config Config() {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  return c;
}

pf::DeviceInput Dev(std::uint32_t kind, std::uint32_t transport = 0, std::uint32_t layout = SND_SPEAKER_LAYOUT_STEREO,
                    std::uint32_t channels = 2) {
  return pf::DeviceInput{kind, transport, layout, channels};
}

snd_output_profile_state State(const Harness& h) {
  snd_output_profile_state s{};
  SND_CHECK_EQ(h.sys->GetOutputProfileState(&s), SND_OK);
  return s;
}

void Select(Harness& h, const pf::DeviceInput& d) {
  SND_REQUIRE_EQ(h.sys->SetOutputDevice(d), SND_OK);
  h.Step();
}

double Clamp01(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }
double Gain(double w) { return std::pow(10.0, -12.0 * w / 20.0); }

// A bank with only an OPRF chunk, written by the low-level writer (the build tool cannot write every
// bit pattern, e.g. a negative transitionMs). One row per entry: {id, kind, snapshot, transitionMs bits}.
struct RawRow {
  snd::Id id;
  std::uint32_t kind;
  snd::Id snapshot;
  std::uint32_t transitionBits;
  std::uint32_t priority;
  std::uint32_t stageAmountBits = 0x3F800000u;  // 1.0, the column default
};
std::vector<std::uint8_t> RawProfileBank(snd::Id bankId, const std::vector<RawRow>& rows, std::uint32_t headerFlags = 0) {
  bt::TableBuilder oprf(bf::chunk::OPRF);
  for (const RawRow& x : rows) {
    const std::uint32_t r = oprf.AddRow();
    oprf.U32(bf::col::OPRF_id, r, x.id);
    oprf.U32(bf::col::OPRF_kindMask, r, 1u << x.kind);
    oprf.U32(bf::col::OPRF_snapshot, r, x.snapshot);
    oprf.F32(bf::col::OPRF_transitionMs, r, std::bit_cast<float>(x.transitionBits));
    oprf.U32(bf::col::OPRF_priority, r, x.priority);
    oprf.F32(bf::col::OPRF_stageAmount, r, std::bit_cast<float>(x.stageAmountBits));
  }
  bt::BankWriter w;
  w.AddTable(oprf);
  bt::BankHeaderInfo info;
  info.bankId = bankId;
  info.flags = headerFlags;
  return w.Finish(info);
}

}  // namespace

SND_TEST(CoreOutputProfileBank, BankRowBeatsBuiltinAndRamps) {
  auto banks = Build({}, {Profile("Spk", "Main",
                                  "\"deviceKinds\": [\"speakers\"], \"snapshot\": \"Quiet\", \"transitionMs\": 50")});
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("Main.sndb", banks["Main.sndb"])), SND_BANK_STATE_LOADED);
  SND_REQUIRE(h.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
  h.Steps(8);
  const float ref = h.At(h.TotalFrames() - 1, 0);
  SND_REQUIRE(ref > 0.1f);
  SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB)), SND_OK);
  const std::size_t c0 = h.TotalFrames();
  const double F = 0.05 * kRate;  // 2400 frames
  for (std::uint32_t k = 0; k < 14; ++k) {
    const std::size_t blockStart = h.TotalFrames();
    h.Step();
    const double p = Clamp01((static_cast<double>(blockStart) - static_cast<double>(c0)) / F);
    SND_CHECK_NEAR(h.At(blockStart, 0) / ref, Gain(p), 2e-5);
  }
  const snd_output_profile_state s = State(h);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, HashId("Spk"));
  SND_CHECK_EQ(s.snapshot, kQuiet);
  SND_CHECK_EQ(s.transition_seconds, 0.05f);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);  // inherit: the built-in of SPEAKERS
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);
  // A device of another kind: the built-in (no snapshot), ramping back.
  Select(h, Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI));
  SND_CHECK_EQ(State(h).source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(State(h).snapshot, 0u);
  SND_CHECK_EQ(State(h).stage, SND_OUTPUT_STAGE_TELEVISION);  // HDMI stereo built-in
}

SND_TEST(CoreOutputProfileBank, InheritTakesTheBuiltinAndUnitsConvert) {
  auto banks = Build({}, {Profile("Hp", "Main",
                                  "\"deviceKinds\": [\"headphones\", \"builtinSpeaker\"], \"snapshot\": \"Quiet\", "
                                  "\"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 40")});
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  h.Load("Main.sndb", banks["Main.sndb"]);
  Select(h, Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG));
  snd_output_profile_state s = State(h);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);  // inherit -> built-in of headphones
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_NEAR(s.latency_offset_seconds, 0.04, 1e-7);  // 40 ms (float column)
  SND_CHECK_EQ(s.transition_seconds, 0.25f);             // not authored: the config time (250 ms)
  // The same row on a built-in speaker: its built-in stage, pan.
  Select(h, Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN));
  s = State(h);
  SND_CHECK_EQ(s.profile, HashId("Hp"));
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
}

SND_TEST(CoreOutputProfileBank, SpecificityPriorityAndRowOrder) {
  auto banks = Build({}, {
      Profile("A", "Main", "\"deviceKinds\": [\"headphones\"], \"priority\": 5"),
      Profile("B", "Main", "\"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"]"),
      Profile("C", "Main", "\"deviceKinds\": [\"headphones\"], \"speakerLayouts\": [\"stereo\"], \"priority\": 9"),
      Profile("D", "Main", "\"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"], \"speakerLayouts\": [\"stereo\"]"),
      Profile("E", "Main", "\"deviceKinds\": [\"headphones\"], \"priority\": 6"),
      Profile("F", "Main", "\"deviceKinds\": [\"headphones\", \"speakers\"]"),
      Profile("G", "Main", "\"deviceKinds\": [\"speakers\"]"),
  });
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  h.Load("Main.sndb", banks["Main.sndb"]);
  const struct {
    pf::DeviceInput d;
    const char* winner;
  } cases[] = {
      {Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO), "D"},      // 3
      {Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_MONO, 1), "B"},     // 2
      {Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO), "C"},   // 1
      {Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_MONO, 1), "E"},  // 0, priority 6
      {Dev(SND_DEVICE_KIND_SPEAKERS), "F"},                                                            // 0, 0, row F < G
  };
  for (const auto& c : cases) {
    Select(h, c.d);
    SND_CHECK_MSG(State(h).profile == HashId(c.winner), "device %u/%u/%u: profile %08x, expected %s", c.d.kind,
                  c.d.transport, c.d.layout, State(h).profile, c.winner);
  }
  // Manual selection by profile id (no Matches test), and an id that is in no bank.
  SND_REQUIRE_EQ(h.sys->SelectOutputProfile(0u, HashId("G")), SND_OK);
  Select(h, Dev(SND_DEVICE_KIND_HDMI));
  SND_CHECK_EQ(State(h).profile, HashId("G"));
  SND_CHECK_EQ(State(h).flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  SND_REQUIRE_EQ(h.sys->SelectOutputProfile(0u, HashId("Nope")), SND_OK);
  h.Step();
  SND_CHECK(State(h).flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
}

// Bank registration order across banks; unloading falls back.
SND_TEST(CoreOutputProfileBank, LastRegisteredBankWinsAndUnloadFallsBack) {
  auto banks = Build({{"X1", "Main"}, {"X2", "Main"}},
                     {Profile("InMain", "Main", "\"deviceKinds\": [\"speakers\"], \"stage\": \"off\""),
                      Profile("One", "X1", "\"deviceKinds\": [\"speakers\"], \"stage\": \"compactSpeaker\""),
                      Profile("Two", "X2", "\"deviceKinds\": [\"speakers\"], \"stage\": \"television\"")});
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  const snd_bank_handle main = h.Load("Main.sndb", banks["Main.sndb"]);
  Select(h, Dev(SND_DEVICE_KIND_SPEAKERS));
  SND_CHECK_EQ(State(h).profile, HashId("InMain"));
  const snd_bank_handle x2 = h.Load("X2.sndb", banks["X2.sndb"]);
  SND_CHECK_EQ(State(h).profile, HashId("Two"));
  const snd_bank_handle x1 = h.Load("X1.sndb", banks["X1.sndb"]);
  SND_CHECK_EQ(State(h).profile, HashId("One"));  // registered last
  SND_CHECK_EQ(State(h).stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_REQUIRE_EQ(h.sys->UnloadBank(x1, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  h.Steps(8);
  SND_CHECK_EQ(State(h).profile, HashId("Two"));
  SND_REQUIRE_EQ(h.sys->UnloadBank(x2, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  h.Steps(8);
  SND_CHECK_EQ(State(h).profile, HashId("InMain"));
  SND_REQUIRE_EQ(h.sys->UnloadBank(main, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  h.Steps(8);
  SND_CHECK_EQ(State(h).source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(State(h).profile, 0u);
}

SND_TEST(CoreOutputProfileBank, LateBankLoadRampsIn) {
  // The build tool never writes a profile whose snapshot is in no reachable bank, and the runtime
  // refuses to unload a bank another one depends on (SND_ERR_BANK_IN_USE). A hand-written bank
  // without a dependency (another tool, an older project) can still name a snapshot that arrives
  // later: SNAPSHOT_MISSING first, then the snapshot ramps in when its bank registers.
  bt::TableBuilder oprf(bf::chunk::OPRF);
  const std::uint32_t r = oprf.AddRow();
  oprf.U32(bf::col::OPRF_id, r, HashId("Late"));
  oprf.U32(bf::col::OPRF_kindMask, r, 1u << SND_DEVICE_KIND_SPEAKERS);
  oprf.U32(bf::col::OPRF_snapshot, r, kQuiet);
  oprf.F32(bf::col::OPRF_transitionMs, r, 50.0f);
  bt::BankWriter w;
  w.AddTable(oprf);
  bt::BankHeaderInfo info;
  info.bankId = HashId("Prof");
  const std::vector<std::uint8_t> prof = w.Finish(info);
  auto banks = Build({}, {});
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("Prof.sndb", prof)), SND_BANK_STATE_LOADED);
  Select(h, Dev(SND_DEVICE_KIND_SPEAKERS));
  SND_CHECK_EQ(State(h).profile, HashId("Late"));
  SND_CHECK_EQ(State(h).snapshot, kQuiet);
  SND_CHECK(State(h).flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING);
  h.Load("Main.sndb", banks["Main.sndb"]);
  SND_CHECK_EQ(State(h).flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);
  SND_CHECK_EQ(State(h).profile, HashId("Late"));
  // Play DC: the profile weight of Quiet ramps from where the registration put it to 1 (-12 dB).
  SND_REQUIRE(h.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
  h.Steps(16);  // > 50 ms after the registration
  const float quiet = h.At(h.TotalFrames() - 1, 0);
  // Reference: a line output has a neutral built-in (no snapshot, no stage); the weight ramps back to 0
  // over the config time (250 ms = 47 blocks).
  Select(h, Dev(SND_DEVICE_KIND_LINE_OUT));
  h.Steps(60);
  const float ref = h.At(h.TotalFrames() - 1, 0);
  SND_REQUIRE(ref > 0.1f);
  SND_CHECK_NEAR(quiet / ref, Gain(1.0), 2e-5);
}

// The core reader and the test setter give the same selection for the same rows (seam S7).
SND_TEST(CoreOutputProfileBank, BankRowsEqualSetterRows) {
  const std::vector<std::string> profiles = {
      Profile("Hp", "Main",
              "\"deviceKinds\": [\"headphones\", \"bluetoothHeadphones\"], \"transports\": [\"bluetooth\", \"bluetoothLe\"], "
              "\"snapshot\": \"Quiet\", \"spatial\": \"binaural\", \"latency\": \"devicePlusOffset\", "
              "\"latencyOffsetMs\": 40, \"stage\": \"off\", \"stageAmount\": 1, \"transitionMs\": 300"),
      Profile("Tv", "Main",
              "\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\", \"mono\"], \"stage\": \"television\", "
              "\"stageAmount\": 0.25, \"latency\": \"offsetOnly\", \"latencyOffsetMs\": -12.5, \"priority\": 3"),
      Profile("Any", "Main", "\"deviceKinds\": [\"unknown\", \"speakers\", \"hdmi\"], \"spatial\": \"pan\", \"transitionMs\": 0"),
  };
  // The same rows by hand, from project-format.md / bank-format.md (rows in name order: Any, Hp, Tv).
  pf::Candidate rows[3];
  rows[0].id = HashId("Any");
  rows[0].kindMask = (1u << SND_DEVICE_KIND_UNKNOWN) | (1u << SND_DEVICE_KIND_SPEAKERS) | (1u << SND_DEVICE_KIND_HDMI);
  rows[0].fields.spatial = SND_SPATIAL_MODE_PAN;
  rows[0].fields.transitionSeconds = 0.0f;
  rows[1].id = HashId("Hp");
  rows[1].kindMask = (1u << SND_DEVICE_KIND_HEADPHONES) | (1u << SND_DEVICE_KIND_BLUETOOTH_HEADPHONES);
  rows[1].transportMask = (1u << SND_DEVICE_TRANSPORT_BLUETOOTH) | (1u << SND_DEVICE_TRANSPORT_BLUETOOTH_LE);
  rows[1].fields.snapshot = kQuiet;
  rows[1].fields.spatial = SND_SPATIAL_MODE_BINAURAL;
  rows[1].fields.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
  rows[1].fields.latencyOffsetSeconds = 40.0f / 1000.0f;
  rows[1].fields.stage = SND_OUTPUT_STAGE_OFF;
  rows[1].fields.transitionSeconds = 300.0f / 1000.0f;
  rows[2].id = HashId("Tv");
  rows[2].kindMask = 1u << SND_DEVICE_KIND_HDMI;
  rows[2].layoutMask = (1u << SND_SPEAKER_LAYOUT_STEREO) | (1u << SND_SPEAKER_LAYOUT_MONO);
  rows[2].fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  rows[2].fields.stageAmount = 0.25f;
  rows[2].fields.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  rows[2].fields.latencyOffsetSeconds = -12.5f / 1000.0f;
  rows[2].priority = 3;
  for (std::uint32_t r = 0; r < 3; ++r) {
    rows[r].bankSerial = 1;  // the first registration
    rows[r].row = r;
  }
  auto withRows = Build({}, profiles);
  auto without = Build({}, {});
  Harness a(Config()), b(Config());
  SND_REQUIRE(a.created == SND_OK && b.created == SND_OK);
  // The setter's rows are offered from the block the bank registers in, like the bank's own rows.
  b.sys->SetOutputProfileRowsForTesting(rows, 3u);
  a.Load("Main.sndb", withRows["Main.sndb"]);
  b.Load("Main.sndb", without["Main.sndb"]);
  const pf::DeviceInput devices[] = {
      Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH),
      Dev(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH_LE),
      Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_UNKNOWN),
      Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI),
      Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6),
      Dev(SND_DEVICE_KIND_SPEAKERS),
      Dev(SND_DEVICE_KIND_UNKNOWN, 0, SND_SPEAKER_LAYOUT_UNKNOWN, 0),
      Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN),
  };
  for (const pf::DeviceInput& d : devices) {
    Select(a, d);
    Select(b, d);
    snd_output_profile_state sa = State(a), sb = State(b);
    sa.device_latency_seconds = sb.device_latency_seconds = 0.0;  // sampled at query time
    sa.timing_latency_seconds = sb.timing_latency_seconds = 0.0;
    if (std::memcmp(&sa, &sb, sizeof(sa)) != 0) {
      const auto* pa = reinterpret_cast<const std::uint32_t*>(&sa);
      const auto* pb = reinterpret_cast<const std::uint32_t*>(&sb);
      for (std::size_t w = 0; w < sizeof(sa) / 4; ++w) {
        if (pa[w] != pb[w]) snd::test::Note("word %zu: %08x vs %08x", w, pa[w], pb[w]);
      }
    }
    SND_CHECK_MSG(std::memcmp(&sa, &sb, sizeof(sa)) == 0, "device %u/%u/%u: bank %08x / setter %08x", d.kind, d.transport,
                  d.layout, sa.profile, sb.profile);
  }
  SND_CHECK_EQ(a.all.size(), b.all.size());
  SND_CHECK(a.all == b.all);  // same output, sample for sample
  b.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
}

// Several banks of 64 rows each: the selection reads them on the audio thread without allocating.
SND_TEST(CoreOutputProfileBank, ManyRowsUnderTheRtHooks) {
  std::vector<std::pair<std::string, std::string>> extra;
  std::vector<std::string> profiles;
  const char* kinds[] = {"speakers", "headphones", "hdmi", "lineOut"};
  for (std::uint32_t b = 0; b < 4; ++b) {
    const std::string bank = "Many" + std::to_string(b);
    extra.emplace_back(bank, "Main");
    for (std::uint32_t r = 0; r < 64; ++r) {
      profiles.push_back(Profile(bank + "_" + std::to_string(100 + r), bank,
                                 std::string("\"deviceKinds\": [\"") + kinds[r % 4] + "\"], \"priority\": " +
                                     std::to_string(r)));
    }
  }
  auto banks = Build(extra, profiles);
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  h.Load("Main.sndb", banks["Main.sndb"]);
  for (std::uint32_t b = 0; b < 4; ++b) {
    const std::string f = "Many" + std::to_string(b) + ".sndb";
    h.Load(f, banks[f]);
  }
  SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_LINE_OUT)), SND_OK);
  h.sys->Update();
  {
    SND_RT_SCOPE();
    h.sys->RenderBlock(h.out.data());
  }
  SND_CHECK_EQ(snd::test::rt::UnexpectedTotal(), 0u);
  // Highest priority for lineOut is row 63 (63 % 4 == 3); the bank registered last wins the tie.
  SND_CHECK_EQ(State(h).profile, HashId("Many3_163"));
}

// OPRF.transitionMs below 0 = not authored (bank-format.md §6 OPRF); +0 and -0 are an authored 0 ms.
// The reader runs on the audio thread with FTZ/DAZ on (design.md; frame.cpp), where a negative
// subnormal compares equal to -0: the decision must not depend on that. Expected lengths
// (FINAL §1.5 / WP-07 §4.1): not authored -> the snapshot's action fade if the row's snapshot has one
// (300 ms here), otherwise the create-time output_profile_transition_ms (250 ms, snd_config default);
// an authored 0 -> the shortest fade, tuning.short_fade_ms = 5 ms (240 frames at 48 kHz).
SND_TEST(CoreOutputProfileBank, NegativeSubnormalTransitionIsNotAuthored) {
  const std::uint32_t kNegSub1 = 0x80000001u;     // -denorm_min
  const std::uint32_t kNegSubMax = 0x807FFFFFu;   // the largest negative subnormal
  const std::uint32_t kMinusZero = 0x80000000u;
  const std::uint32_t kPlusZero = 0x00000000u;
  const std::uint32_t kMinusFltMin = std::bit_cast<std::uint32_t>(-FLT_MIN);
  const std::uint32_t kMinusFltMax = std::bit_cast<std::uint32_t>(-FLT_MAX);
  const double kConfig = 0.25, kAction = 0.3, kShortest = 240.0 / kRate;
  const struct {
    const char* name;
    std::uint32_t kind;
    bool snapshot;
    std::uint32_t bits;
    double expected;
  } cases[] = {
      {"SubSnap", SND_DEVICE_KIND_BUILTIN_SPEAKER, true, kNegSub1, kAction},
      {"SubMaxSnap", SND_DEVICE_KIND_BUILTIN_EARPIECE, true, kNegSubMax, kAction},
      {"Sub", SND_DEVICE_KIND_SPEAKERS, false, kNegSub1, kConfig},
      {"SubMax", SND_DEVICE_KIND_HEADPHONES, false, kNegSubMax, kConfig},
      {"MinusZero", SND_DEVICE_KIND_HEADSET, false, kMinusZero, kShortest},
      {"PlusZero", SND_DEVICE_KIND_LINE_OUT, false, kPlusZero, kShortest},
      {"MinusFltMin", SND_DEVICE_KIND_HDMI, false, kMinusFltMin, kConfig},
      {"MinusFltMax", SND_DEVICE_KIND_SPDIF, false, kMinusFltMax, kConfig},
      {"MinusZeroSnap", SND_DEVICE_KIND_BLUETOOTH, true, kMinusZero, kShortest},
      {"MinusFltMinSnap", SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, true, kMinusFltMin, kAction},
  };
  std::vector<RawRow> rows;
  for (const auto& c : cases) rows.push_back(RawRow{HashId(c.name), c.kind, c.snapshot ? kQuiet : 0u, c.bits, 0u});
  const std::vector<std::uint8_t> prof = RawProfileBank(HashId("Prof"), rows);
  auto banks = Build({}, {});
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("Main.sndb", banks["Main.sndb"])), SND_BANK_STATE_LOADED);
  // The real load path (LoadBankAsync -> ParseBank -> registration): the checker accepts every row.
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("Prof.sndb", prof)), SND_BANK_STATE_LOADED);
  SND_REQUIRE_EQ(h.sys->SetSnapshotActionTransition(kQuiet, static_cast<float>(kAction)), SND_OK);
  h.Step();
  for (const auto& c : cases) {
    Select(h, Dev(c.kind));
    const snd_output_profile_state s = State(h);
    SND_CHECK_MSG(s.profile == HashId(c.name), "%s: profile %08x", c.name, s.profile);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
    SND_CHECK_MSG(std::fabs(static_cast<double>(s.transition_seconds) - c.expected) < 1e-6,
                  "%s (transitionMs bits %08x): transition_seconds %.9g, expected %.9g", c.name, c.bits,
                  static_cast<double>(s.transition_seconds), c.expected);
    SND_CHECK_MSG(!std::signbit(s.transition_seconds), "%s: a negative length was published", c.name);
  }
}

// Every bank slot offers its rows, the last one (maxBanks - 1) too. BankManager hands out the lowest
// free slot, so with every slot filled the bank loaded last sits in the last slot; it holds the
// highest priority and must win. Unloaded, the next one wins; loaded again, it takes the last slot
// again and wins again.
SND_TEST(CoreOutputProfileBank, TheLastBankSlotOffersItsRows) {
  snd_config cfg = Config();
  SND_REQUIRE_EQ(cfg.max_banks, 8u);
  Harness h(cfg);
  SND_REQUIRE_EQ(h.created, SND_OK);
  std::vector<std::vector<std::uint8_t>> bytes;
  std::vector<snd_bank_handle> handles;
  for (std::uint32_t i = 0; i < cfg.max_banks; ++i) {
    const std::string n = "Slot" + std::to_string(i);
    bytes.push_back(RawProfileBank(HashId(n.c_str()), {RawRow{HashId(n.c_str()), SND_DEVICE_KIND_SPEAKERS, 0u,
                                                              std::bit_cast<std::uint32_t>(-1.0f), 10u + i}}));
    handles.push_back(h.Load(n + ".sndb", bytes.back()));
    SND_REQUIRE_EQ(h.sys->GetBankState(handles.back()), SND_BANK_STATE_LOADED);
  }
  Select(h, Dev(SND_DEVICE_KIND_SPEAKERS));
  SND_CHECK_EQ(State(h).profile, HashId("Slot7"));
  SND_REQUIRE_EQ(h.sys->UnloadBank(handles.back(), SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  h.Steps(8);
  SND_CHECK_EQ(State(h).profile, HashId("Slot6"));
  handles.back() = h.Load("Slot7.sndb", bytes.back());
  SND_REQUIRE_EQ(h.sys->GetBankState(handles.back()), SND_BANK_STATE_LOADED);
  SND_CHECK_EQ(State(h).profile, HashId("Slot7"));
}

namespace {

// Part 3 of NegativeSubnormalStageAmountIsZero (a Harness with live link on and a dev bank loaded).
void LiveCellHalf(Harness& lh) {
  Select(lh, Dev(SND_DEVICE_KIND_HEADPHONES));
  SND_REQUIRE_EQ(State(lh).profile, HashId("Good"));
  SND_CHECK_EQ(State(lh).stage_amount, 0.5f);
  snd::core::LiveCell cell{};
  const std::uint32_t found = lh.sys->LiveFindCells(HashId("Good"), bf::chunk::OPRF, 0, &cell, 1);
  SND_REQUIRE_EQ(found, 1u);
  SND_REQUIRE_EQ(lh.sys->LiveWriteCell(cell, bf::chunk::OPRF, bf::col::OPRF_stageAmount, 0x80000001u, nullptr, true),
                 SND_OK);
  lh.Steps(2);
  SND_CHECK_EQ(State(lh).profile, HashId("Good"));
  SND_CHECK_MSG(std::bit_cast<std::uint32_t>(State(lh).stage_amount) == 0u,
                "live stageAmount 80000001: stage_amount bits %08x, expected +0 (00000000)",
                std::bit_cast<std::uint32_t>(State(lh).stage_amount));
}
}  // namespace

// A negative subnormal stageAmount (bank-format.md §6: 0..1) does not depend on FTZ/DAZ:
//  - through the load path with DAZ on in the loading thread (the harness runs the load jobs on the
//    calling thread; the runtime's job workers run with DAZ on), the checker refuses the bank as it
//    does without DAZ;
//  - a row whose stageAmount is a negative subnormal that reaches the selection anyway (the test
//    setter, or a live cell write, which checks only that the value is finite) resolves to 0 and
//    publishes stage_amount == +0.0f exactly (the clamp to [0, 1] without DAZ), not a sign-set value;
//  - a negative subnormal transitionSeconds reaching the selection is "not authored" (the config
//    time, 250 ms), as without DAZ, not an authored 0 (the shortest fade).
SND_TEST(CoreOutputProfileBank, NegativeSubnormalStageAmountIsZero) {
  const std::uint32_t kNotAuthored = std::bit_cast<std::uint32_t>(-1.0f);
  // 1. The load path, DAZ on and off.
  for (const std::uint32_t bits : {0x80000001u, 0x807FFFFFu}) {
    for (const bool daz : {false, true}) {
      const std::vector<std::uint8_t> bad =
          RawProfileBank(HashId("Bad"), {RawRow{HashId("Bad"), SND_DEVICE_KIND_SPEAKERS, 0u, kNotAuthored, 0u, bits}});
      Harness h(Config());
      SND_REQUIRE_EQ(h.created, SND_OK);
      snd_bank_handle bh{};
      {
        const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
        if (daz && snd::platform::GetCpuFeatures().denormalControl) SND_CHECK(snd::platform::FlushDenormalsEnabled());
        bh = h.Load("Bad.sndb", bad);
        snd::platform::RestoreFpControl(saved);
      }
      SND_CHECK_MSG(h.sys->GetBankState(bh) == SND_BANK_STATE_FAILED, "stageAmount bits %08x, DAZ %s: bank state %u",
                    bits, daz ? "on" : "off", h.sys->GetBankState(bh));
    }
  }
  // 2. Rows that reach the selection: the test setter (rendered blocks run with DAZ on).
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  pf::Candidate rows[3];
  rows[0].id = HashId("NegSub");
  rows[0].kindMask = 1u << SND_DEVICE_KIND_SPEAKERS;
  rows[0].fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  rows[0].fields.stageAmount = std::bit_cast<float>(0x80000001u);
  rows[1].id = HashId("NegSubMax");
  rows[1].kindMask = 1u << SND_DEVICE_KIND_HDMI;
  rows[1].fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  rows[1].fields.stageAmount = std::bit_cast<float>(0x807FFFFFu);
  rows[2].id = HashId("NegSubTransition");
  rows[2].kindMask = 1u << SND_DEVICE_KIND_LINE_OUT;
  rows[2].fields.transitionSeconds = std::bit_cast<float>(0x80000001u);
  for (std::uint32_t r = 0; r < 3; ++r) rows[r].row = r;
  h.sys->SetOutputProfileRowsForTesting(rows, 3u);
  h.Step();
  for (const auto& [kind, name] : {std::pair{SND_DEVICE_KIND_SPEAKERS, "NegSub"}, std::pair{SND_DEVICE_KIND_HDMI, "NegSubMax"}}) {
    Select(h, Dev(kind));
    const snd_output_profile_state s = State(h);
    SND_CHECK_EQ(s.profile, HashId(name));
    SND_CHECK_MSG(std::bit_cast<std::uint32_t>(s.stage_amount) == 0u, "%s: stage_amount bits %08x, expected +0 (00000000)",
                  name, std::bit_cast<std::uint32_t>(s.stage_amount));
  }
  Select(h, Dev(SND_DEVICE_KIND_LINE_OUT));
  SND_CHECK_EQ(State(h).profile, HashId("NegSubTransition"));
  SND_CHECK_MSG(std::fabs(static_cast<double>(State(h).transition_seconds) - 0.25) < 1e-6,
                "transitionSeconds bits 80000001: transition_seconds %.9g, expected the config time 0.25",
                static_cast<double>(State(h).transition_seconds));
  h.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  h.Step();
  // 3. A live cell write into a loaded dev bank's row (the override layer exists with live link on; only
  // finiteness is checked on that path).
  const std::vector<std::uint8_t> good = RawProfileBank(
      HashId("Good"), {RawRow{HashId("Good"), SND_DEVICE_KIND_HEADPHONES, 0u, kNotAuthored, 0u, 0x3F000000u}},
      bf::kFileDevBuild);
  snd_config live = Config();
  live.livelink.enabled = 1;
  Harness lh(live);
  SND_REQUIRE_EQ(lh.created, SND_OK);
  SND_REQUIRE_EQ(lh.sys->GetBankState(lh.Load("Good.sndb", good)), SND_BANK_STATE_LOADED);
  LiveCellHalf(lh);
}
