// Independent tests of WP-11 (authoring tool, output profiles): replay config, bug-report config, event log.
//
// Written from the specification, not from tool/src/{recording_report,profiler_streams,names}.cpp:
//  - livelink-protocol.md §9.4 (the record Output: one, right after Begin, before the first Cell / Override /
//    Arena; elsewhere, twice or before Begin the replay is SND_ERR_CORRUPT; the reader reads every order),
//    §9.5 (ApplyRecordedOutputConfig; a recording without Output: mode OFF, 0 binaural voices; the four
//    values compared by their bits, -0 and +0 differ; kReplayOutputConfig and ReproducesRecordedRun), §9.6
//    (EventLog kind 10: id = flags, handleSlot = profile id, detail = PackOutputDevice of the device used);
//  - tool/include/snd/tool/recording_report.hpp (DescribeRecording hasOutput / output; ReplayConfigFor with
//    the recorded output-profile config; ConfigText / ParseConfigLine with the stage-3 and contract 1.3
//    members; integers digits only or 0x + hex, no sign, must fit; floats finite; nothing wraps);
//  - tool/include/snd/tool/profiler_streams.hpp (LogEntryText: the output profile line; unknown kinds keep
//    their number); FINAL.md F5 and seam S13; the brief WP-11 §4b and "Attack surface".
// The recorded game is the preview engine run as a game (Manual output, rendered block by block by the test,
// recorded through the live link like a game).
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "indep_s7_live_fixture.hpp"
#include "snd/core/core.hpp"
#include "snd/internal/commands.hpp"
#include "snd/internal/notify.hpp"
#include "snd/livelink/record_format.hpp"
#include "snd/livelink/replayer.hpp"
#include "snd/tool/names.hpp"
#include "snd/tool/preview/replay_host.hpp"
#include "snd/tool/profiler.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/recording_report.hpp"
#include "test_process_id.hpp"

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace {

using namespace snd::tool;
using namespace snd::tool::preview;
using namespace ilive;
namespace P = snd::core::profile;
namespace fs = std::filesystem;

std::uint32_t Bits(float f) { return std::bit_cast<std::uint32_t>(f); }

// --- a recording from a game ----------------------------------------------------------------------------

struct Rec {
  bool ok = false;
  Recording rec;
  std::vector<ReportBank> banks;
  snd_config config{};                                  // the recorded game's config
  std::map<std::uint64_t, std::vector<float>> blocks;   // what the game rendered, by block number
};

struct RecScene {
  std::uint32_t mode = SND_OUTPUT_PROFILE_OFF;
  std::uint32_t voices = 3;
  std::uint32_t quality = SND_BINAURAL_QUALITY_BASIC;
  float transitionMs = 40.0f;
  P::DeviceInput device{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2};
};

// Records on the preview engine through the live link: the game's own device input is set before the recording
// starts (a mid-run recording: the Output record carries it), then Tone plays and stops.
Rec RecordScene(const RecScene& sc) {
  Rec out;
  preview::PreviewEngineDesc d;
  d.config.output_profile_mode = sc.mode;
  d.config.max_binaural_voices = sc.voices;
  d.config.binaural_quality = sc.quality;
  d.config.output_profile_transition_ms = sc.transitionMs;
  Rig r(d);
  if (!r.ok || !r.Connect() || !r.Settle()) return out;
  if (r.engine->core_system()->SetOutputDevice(sc.device) != SND_OK) return out;
  r.Frames(8);
  auto step = [&] {
    const std::uint64_t b = r.engine->NextBlock();
    r.Frame();
    out.blocks[b] = r.out;
  };
  auto run = [&](auto pred) {
    for (int i = 0; i < 20000; ++i) {
      if (pred()) return true;
      step();
      std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    return pred();
  };
  ll::Client* c = r.conn.client();
  Profiler prof;
  if (!prof.StartRecording(c)) return out;
  if (!run([&] {
        prof.Poll(c, Now());
        return prof.recordingState() == RecordingState::Recording;
      })) {
    return out;
  }
  for (int i = 0; i < 4; ++i) step();
  const std::uint64_t tone = r.engine->Play(snd::HashId("Tone"), nullptr);
  for (int i = 0; i < 12; ++i) step();
  r.engine->Stop(tone);
  for (int i = 0; i < 8; ++i) step();
  if (!prof.StopRecording(c)) return out;
  if (!run([&] {
        prof.Poll(c, Now());
        return prof.recordingState() == RecordingState::Ready;
      })) {
    return out;
  }
  RecordingInfo info;
  info.sampleRate = r.conn.hello().sampleRate;
  info.blockSize = r.conn.hello().blockSize;
  info.platform = r.conn.hello().platform;
  info.contractVersion = r.conn.hello().contractVersion;
  info.projectBuildHash = r.gameBuild.buildHash;
  info.runtimeBuildHash = r.conn.hello().runtimeBuildHash;
  if (!prof.TakeRecording(c, info, &out.rec)) return out;
  out.banks = BanksOf(r.gameBuild);
  out.config = r.engine->config();
  out.ok = true;
  return out;
}

const Rec& Recorded() {
  static const Rec r = RecordScene(RecScene{});
  return r;
}
// mode AUTO, 5 voices, PINNA, transition +0.
const Rec& RecordedZero() {
  static const Rec r = [] {
    RecScene s;
    s.mode = SND_OUTPUT_PROFILE_AUTO;
    s.voices = 5;
    s.quality = SND_BINAURAL_QUALITY_PINNA;
    s.transitionMs = 0.0f;
    return RecordScene(s);
  }();
  return r;
}

// The records of a stream, each as its raw bytes.
std::vector<std::vector<std::uint8_t>> Split(const std::vector<std::uint8_t>& bytes, std::vector<std::uint32_t>* kinds) {
  std::vector<std::vector<std::uint8_t>> parts;
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  std::uint64_t at = 0;
  while (rr.Next(&it)) {
    parts.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(rr.Offset()));
    std::uint32_t k = 0;
    std::memcpy(&k, bytes.data() + at, 4);
    kinds->push_back(k);
    at = rr.Offset();
  }
  return parts;
}
std::vector<std::uint8_t> Join(const std::vector<std::vector<std::uint8_t>>& parts) {
  std::vector<std::uint8_t> b;
  for (const auto& p : parts) b.insert(b.end(), p.begin(), p.end());
  return b;
}
std::size_t IndexOf(const std::vector<std::uint32_t>& kinds, std::uint32_t k) {
  for (std::size_t i = 0; i < kinds.size(); ++i) {
    if (kinds[i] == k) return i;
  }
  return kinds.size();
}

bool SameOutputConfig(const snd_config& a, const snd_config& b) {
  return a.output_profile_mode == b.output_profile_mode && a.max_binaural_voices == b.max_binaural_voices &&
         a.binaural_quality == b.binaural_quality && Bits(a.output_profile_transition_ms) == Bits(b.output_profile_transition_ms);
}

}  // namespace

// --- describing a recording and its replay config (S13) ---------------------------------------------------

SND_TEST(IndepOutputProfileReplay, DescriptionAndReplayConfigCarryTheRecordedOutputConfig) {
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  const RecordingDescription d = DescribeRecording(rd.rec);
  SND_REQUIRE(d.hasOutput);
  SND_CHECK_EQ(d.output.kind, ll::kRecordOutput);
  SND_CHECK_EQ(d.output.configMode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(d.output.maxBinauralVoices, 3u);
  SND_CHECK_EQ(d.output.binauralQuality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(Bits(d.output.transitionMs), Bits(40.0f));
  SND_CHECK_EQ(d.output.device, snd::cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB,
                                                           SND_SPEAKER_LAYOUT_STEREO, 2));
  SND_CHECK_EQ(d.output.modeWord, snd::cmd::OutputModeReserved(SND_OUTPUT_PROFILE_OFF, 0, 0));
  SND_CHECK_EQ(d.output.manualProfile, 0u);
  // The summary has a line about it (brief §4b: mode, binaural voices, quality, transition, device kind, ...).
  const std::string text = d.Text();
  const std::size_t line = text.find("output profile");
  SND_CHECK_MSG(line != std::string::npos, "the summary has no output-profile line:\n%s", text.c_str());
  if (line != std::string::npos) {
    const std::string l = text.substr(line, text.find('\n', line) - line);
    SND_CHECK_MSG(l.find("40") != std::string::npos && (l.find("headphones") != std::string::npos || l.find("kind 4") != std::string::npos),
                  "the output-profile line misses the transition or the device kind: %s", l.c_str());
  }
  // ReplayConfigFor: the four create-time values of the recording, bit for bit.
  const snd_config c = ReplayConfigFor(rd.rec);
  SND_CHECK(SameOutputConfig(c, rd.config));
  SND_CHECK_EQ(c.output_profile_mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(c.max_binaural_voices, 3u);
  SND_CHECK_EQ(c.binaural_quality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(Bits(c.output_profile_transition_ms), Bits(40.0f));
  const snd_config z = ReplayConfigFor(RecordedZero().rec);
  SND_REQUIRE(RecordedZero().ok);
  SND_CHECK(SameOutputConfig(z, RecordedZero().config));
  SND_CHECK_EQ(Bits(z.output_profile_transition_ms), 0u);
}

SND_TEST(IndepOutputProfileReplay, ReplayThroughReplayConfigForReproducesTheRecordedRun) {
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  ReplayOptions o;  // no config: ReplayConfigFor
  o.keepOutput = true;
  ReplayRun a, b;
  const ReplayComparison cmp = ReplayTwice(rd.rec, rd.banks, o, &a, &b);
  INDEP_REQUIRE_MSG(a.ok && b.ok, "replay: %s / %s", a.error.c_str(), b.error.c_str());
  SND_CHECK(a.info.haveOutput);
  SND_CHECK_EQ(a.info.conditions & ll::kReplayOutputConfig, 0u);
  SND_CHECK_MSG(a.reproducesRecordedRun, "conditions 0x%x", a.info.conditions);
  SND_CHECK(cmp.decisionsMatch);
  SND_CHECK(a.bitExactExpected && cmp.digestsMatch);
  // The replay's recorded blocks are the game's, sample for sample.
  const std::uint64_t first = a.info.firstBlock, last = a.info.lastBlock;
  std::vector<float> recorded;
  bool complete = true;
  for (std::uint64_t blk = first; blk <= last; ++blk) {
    const auto it = rd.blocks.find(blk);
    if (it == rd.blocks.end()) {
      complete = false;
      break;
    }
    recorded.insert(recorded.end(), it->second.begin(), it->second.end());
  }
  SND_REQUIRE(complete);
  SND_REQUIRE_EQ(a.output.size(), recorded.size());
  SND_CHECK_MSG(std::memcmp(a.output.data(), recorded.data(), recorded.size() * sizeof(float)) == 0,
                "the replay differs from the recorded run");
}

SND_TEST(IndepOutputProfileReplay, ADefaultOutputConfigReportsTheCondition) {
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  // The four values as snd_config_init has them (AUTO, 16, PINNA, 250 ms); everything else as ReplayConfigFor.
  snd_config plain;
  snd_config_init(&plain);
  ReplayOptions o;
  o.haveConfig = true;
  o.config = ReplayConfigFor(rd.rec);
  o.config.output_profile_mode = plain.output_profile_mode;
  o.config.max_binaural_voices = plain.max_binaural_voices;
  o.config.binaural_quality = plain.binaural_quality;
  o.config.output_profile_transition_ms = plain.output_profile_transition_ms;
  ReplayRun a;
  SND_REQUIRE(Replay(rd.rec, rd.banks, o, &a));
  SND_CHECK(a.info.conditions & ll::kReplayOutputConfig);
  SND_CHECK(!a.reproducesRecordedRun);
  SND_CHECK(!ConditionReasons(a.info.conditions).empty());
  SND_CHECK(ConditionReasons(ll::kReplayOutputConfig).size() == 1u);
  // One value off is enough, each of the four (compared by bits).
  for (int which = 0; which < 4; ++which) {
    ReplayOptions w;
    w.haveConfig = true;
    w.config = ReplayConfigFor(rd.rec);
    if (which == 0) w.config.output_profile_mode = SND_OUTPUT_PROFILE_MANUAL;
    if (which == 1) w.config.max_binaural_voices = 4;
    if (which == 2) w.config.binaural_quality = SND_BINAURAL_QUALITY_PINNA;
    if (which == 3) w.config.output_profile_transition_ms = std::nextafter(40.0f, 50.0f);
    ReplayRun x;
    SND_REQUIRE(Replay(rd.rec, rd.banks, w, &x));
    SND_CHECK_MSG(x.info.conditions & ll::kReplayOutputConfig, "value %d: no output-config condition", which);
  }
}

SND_TEST(IndepOutputProfileReplay, TransitionMinusZeroAgainstPlusZeroIsADifferentConfig) {
  // §9.5: "4 項目はビット列で比べる（transitionMs の −0 と +0 は違うと判断する）".
  const Rec& rd = RecordedZero();
  SND_REQUIRE(rd.ok);
  ReplayRun same, minus;
  SND_REQUIRE(Replay(rd.rec, rd.banks, ReplayOptions{}, &same));
  SND_CHECK_EQ(same.info.conditions & ll::kReplayOutputConfig, 0u);
  ReplayOptions o;
  o.haveConfig = true;
  o.config = ReplayConfigFor(rd.rec);
  o.config.output_profile_transition_ms = -0.0f;
  SND_REQUIRE(Replay(rd.rec, rd.banks, o, &minus));
  SND_CHECK(minus.info.conditions & ll::kReplayOutputConfig);
  // The bug-report config text keeps the sign, so a report of this game replays with +0 and a report of a -0
  // game with -0.
  snd_config back;
  snd_config_init(&back);
  const std::string t = ConfigText(o.config);
  const std::string key = "output_profile_transition_ms = ";
  const std::size_t at = t.find(key);
  SND_REQUIRE(at != std::string::npos);
  const std::size_t eol = t.find('\n', at);
  SND_REQUIRE(ParseConfigLine("output_profile_transition_ms", t.substr(at + key.size(), eol - at - key.size()), &back));
  SND_CHECK_EQ(Bits(back.output_profile_transition_ms), 0x80000000u);
}

SND_TEST(IndepOutputProfileReplay, ARecordingWithoutOutputGetsOffAndNoVoices) {
  // §9.5 / §9.7: a recording made before contract 1.3 (no Output record) replays with mode OFF and 0 binaural
  // voices. Made here from a real recording with its Output record taken out.
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  std::vector<std::uint32_t> kinds;
  std::vector<std::vector<std::uint8_t>> parts = Split(rd.rec.records, &kinds);
  const std::size_t o = IndexOf(kinds, ll::kRecordOutput);
  SND_REQUIRE(o < parts.size());
  parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(o));
  Recording old = rd.rec;
  old.records = Join(parts);
  const RecordingDescription d = DescribeRecording(old);
  SND_CHECK(d.summary.valid);
  SND_CHECK(!d.hasOutput);
  const snd_config c = ReplayConfigFor(old);
  SND_CHECK_EQ(c.output_profile_mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(c.max_binaural_voices, 0u);
  ReplayRun a;
  SND_REQUIRE(Replay(old, rd.banks, ReplayOptions{}, &a));
  SND_CHECK(!a.info.haveOutput);
  SND_CHECK_EQ(a.info.conditions & ll::kReplayOutputConfig, 0u);
  // The same recording through a plain config: the same mode OFF / 0 is what the replay uses (no condition is
  // possible without an Output record; the replays agree).
  ReplayRun b;
  SND_REQUIRE(Replay(old, rd.banks, ReplayOptions{}, &b));
  SND_CHECK_EQ(a.digest, b.digest);
}

SND_TEST(IndepOutputProfileReplay, OutputRecordOutOfPlaceIsCorrupt) {
  // §9.4: one Output, after Begin, before the first Cell / Override / Arena; otherwise the replay is
  // SND_ERR_CORRUPT, while the reader (DescribeRecording) still reads it.
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  std::vector<std::uint32_t> kinds;
  const std::vector<std::vector<std::uint8_t>> parts = Split(rd.rec.records, &kinds);
  const std::size_t o = IndexOf(kinds, ll::kRecordOutput), begin = IndexOf(kinds, ll::kRecordBegin),
                    arena = IndexOf(kinds, static_cast<std::uint32_t>(ll::RecordKind::Arena));
  INDEP_REQUIRE_MSG(o < parts.size() && begin < o && arena > o && arena < parts.size(), "order: begin %zu output %zu arena %zu", begin,
                    o, arena);
  SND_CHECK_EQ(o, begin + 1u);  // "Begin のすぐ後へ Output を 1 つ書く"
  auto replay = [&](const std::vector<std::vector<std::uint8_t>>& p, const char* what) {
    Recording r = rd.rec;
    r.records = Join(p);
    const RecordingDescription d = DescribeRecording(r);
    SND_CHECK_MSG(d.summary.valid && d.hasOutput, "%s: the reader does not read it", what);
    // ReplayConfigFor still gives the recorded config (the description has it).
    SND_CHECK_MSG(SameOutputConfig(ReplayConfigFor(r), rd.config), "%s: ReplayConfigFor", what);
    ReplayRun a;
    const bool ok = Replay(r, rd.banks, ReplayOptions{}, &a);
    SND_CHECK_MSG(!ok && a.result == SND_ERR_CORRUPT, "%s: replay ok %d result %d (%s)", what, ok, a.result, a.error.c_str());
  };
  {  // after the first Arena
    std::vector<std::vector<std::uint8_t>> p = parts;
    const std::vector<std::uint8_t> out = p[o];
    p.erase(p.begin() + static_cast<std::ptrdiff_t>(o));
    p.insert(p.begin() + static_cast<std::ptrdiff_t>(arena), out);  // arena moved down by one: after it
    replay(p, "after the first Arena");
  }
  {  // twice
    std::vector<std::vector<std::uint8_t>> p = parts;
    p.insert(p.begin() + static_cast<std::ptrdiff_t>(o) + 1, parts[o]);
    replay(p, "twice");
  }
  {  // before Begin
    std::vector<std::vector<std::uint8_t>> p = parts;
    const std::vector<std::uint8_t> out = p[o];
    p.erase(p.begin() + static_cast<std::ptrdiff_t>(o));
    p.insert(p.begin() + static_cast<std::ptrdiff_t>(begin), out);
    replay(p, "before Begin");
  }
  // In place it replays.
  ReplayRun ok;
  SND_CHECK(Replay(rd.rec, rd.banks, ReplayOptions{}, &ok));
}

// --- bug-report config ------------------------------------------------------------------------------------

namespace {

// The 1.3 and stage-3 members at non-default values (config.h lists SND_CONFIG_TOP_1_3, _S3_VOICE_FX, _S3_SPATIAL).
snd_config NonDefault() {
  snd_config c;
  snd_config_init(&c);
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  c.output_profile_transition_ms = 40.5f;
  c.max_binaural_voices = 3;
  c.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  c.output_downmix = 0;
  c.max_voice_effects = 7;
  c.voice_effect_chain = 3;
  c.voice_effect_bytes = 12345;
  c.voice_effect_settings = 99;
  c.doppler_factor = 0.5f;
  c.speed_of_sound = 300.25f;
  return c;
}

#define INDEP_NEW_MEMBERS(X)                                                                                        \
  SND_CONFIG_TOP_1_3(X)                                                                                             \
  SND_CONFIG_TOP_S3_VOICE_FX(X)                                                                                     \
  SND_CONFIG_TOP_S3_SPATIAL(X)

// Every "name = value" line of ConfigText into `out` (snd_config_init first); false on the first line refused.
bool ParseAll(const std::string& text, snd_config* out, std::string* bad) {
  snd_config_init(out);
  std::size_t at = 0;
  while (at < text.size()) {
    std::size_t eol = text.find('\n', at);
    if (eol == std::string::npos) eol = text.size();
    const std::string line = text.substr(at, eol - at);
    at = eol + 1;
    if (line.empty()) continue;
    const std::size_t eq = line.find(" = ");
    if (eq == std::string::npos || !ParseConfigLine(line.substr(0, eq), line.substr(eq + 3), out)) {
      *bad = line;
      return false;
    }
  }
  return true;
}

}  // namespace

SND_TEST(IndepOutputProfileReplay, ConfigTextRoundTripsEveryNewMember) {
  const snd_config c = NonDefault();
  snd_config def;
  snd_config_init(&def);
  const std::string text = ConfigText(c);
  // Each new member has its line, once.
#define INDEP_CHECK_LINE(m, camel, ct, cppt, d)                                                                           \
  {                                                                                                                      \
    const std::string k = std::string("\n") + #m + " = ";                                                                \
    const std::string t = "\n" + text;                                                                                   \
    const std::size_t first = t.find(k);                                                                                 \
    SND_CHECK_MSG(first != std::string::npos && t.find(k, first + 1) == std::string::npos, "line %s missing or twice", #m); \
    SND_CHECK_MSG(std::memcmp(&c.m, &def.m, sizeof c.m) != 0, "%s is not at a non-default value in this test", #m);       \
  }
  INDEP_NEW_MEMBERS(INDEP_CHECK_LINE)
#undef INDEP_CHECK_LINE
  snd_config back;
  std::string bad;
  INDEP_REQUIRE_MSG(ParseAll(text, &back, &bad), "refused line: %s", bad.c_str());
#define INDEP_CHECK_SAME(m, camel, ct, cppt, d) SND_CHECK_MSG(std::memcmp(&c.m, &back.m, sizeof c.m) == 0, "%s did not round trip", #m);
  INDEP_NEW_MEMBERS(INDEP_CHECK_SAME)
#undef INDEP_CHECK_SAME
  SND_CHECK_EQ(ConfigText(back), text);
  // Floats keep their bits: -0 and a subnormal.
  snd_config z = c;
  z.output_profile_transition_ms = -0.0f;
  z.doppler_factor = std::bit_cast<float>(0x00000001u);
  z.speed_of_sound = std::bit_cast<float>(0x7F7FFFFFu);  // FLT_MAX: finite, so it must read back (D-185)
  INDEP_REQUIRE_MSG(ParseAll(ConfigText(z), &back, &bad), "refused line: %s", bad.c_str());
  SND_CHECK_EQ(Bits(back.output_profile_transition_ms), 0x80000000u);
  SND_CHECK_EQ(Bits(back.doppler_factor), 0x00000001u);
  SND_CHECK_EQ(Bits(back.speed_of_sound), 0x7F7FFFFFu);
  // The documented ends of the new members (config.h: transition 0..10000, doppler 0..16, speed of sound 1..100000,
  // max_binaural_voices 0..65535) and the floats just inside them read back bit for bit.
  snd_config e = c;
  e.output_profile_transition_ms = 10000.0f;
  e.doppler_factor = 16.0f;
  e.speed_of_sound = 100000.0f;
  e.max_binaural_voices = 65535;
  SND_REQUIRE(ParseAll(ConfigText(e), &back, &bad));
  SND_CHECK_EQ(Bits(back.output_profile_transition_ms), Bits(10000.0f));
  SND_CHECK_EQ(Bits(back.doppler_factor), Bits(16.0f));
  SND_CHECK_EQ(Bits(back.speed_of_sound), Bits(100000.0f));
  SND_CHECK_EQ(back.max_binaural_voices, 65535u);
  e.output_profile_transition_ms = std::nextafter(10000.0f, 0.0f);
  e.doppler_factor = std::nextafter(16.0f, 0.0f);
  e.speed_of_sound = std::nextafter(100000.0f, 0.0f);
  SND_REQUIRE(ParseAll(ConfigText(e), &back, &bad));
  SND_CHECK_EQ(Bits(back.output_profile_transition_ms), Bits(e.output_profile_transition_ms));
  SND_CHECK_EQ(Bits(back.doppler_factor), Bits(e.doppler_factor));
  SND_CHECK_EQ(Bits(back.speed_of_sound), Bits(e.speed_of_sound));
}

// A snd_config compared byte for byte, padding included. The object lives in a byte buffer whose bytes all have a
// defined value: the padding bytes of a snd_config returned by value have none, so two copies of them may differ.
namespace {

using ConfigBytes = std::array<unsigned char, sizeof(snd_config)>;

ConfigBytes BytesOf(const snd_config& c) {  // each byte read once, through volatile: one definite value
  ConfigBytes out{};
  const auto* from = reinterpret_cast<const unsigned char*>(&c);
  for (std::size_t i = 0; i < out.size(); ++i) {
    volatile unsigned char fixed = from[i];
    out[i] = fixed;
  }
  return out;
}

class ConfigObject {
 public:
  explicit ConfigObject(const ConfigBytes& bytes) { std::memcpy(object_, bytes.data(), sizeof object_); }
  snd_config* get() { return reinterpret_cast<snd_config*>(object_); }
  ConfigBytes Bytes() const {
    ConfigBytes b;
    std::memcpy(b.data(), object_, sizeof object_);
    return b;
  }

 private:
  alignas(snd_config) unsigned char object_[sizeof(snd_config)];
};

}  // namespace

SND_TEST(IndepOutputProfileReplay, ParseConfigLineRefusesBadValuesOfTheNewMembers) {
  const ConfigBytes before = BytesOf(NonDefault());
  const char* u32s[] = {"output_profile_mode", "max_binaural_voices", "binaural_quality", "output_downmix",
                        "max_voice_effects",   "voice_effect_chain",  "voice_effect_bytes", "voice_effect_settings"};
  const char* f32s[] = {"output_profile_transition_ms", "doppler_factor", "speed_of_sound"};
  const char* badInts[] = {"-1", "+1", "4294967296", "99999999999999999999", "1.5", "1e3", "abc", "", " 3", "3 ", "0x", "0x100000000",
                           "nan"};
  const char* badFloats[] = {"nan", "NaN", "inf", "-inf", "1e39", "-1e39", "abc", "", "1.5.2", "0x"};
  for (const char* n : u32s) {
    for (const char* v : badInts) {
      ConfigObject c(before);
      SND_CHECK_MSG(!ParseConfigLine(n, v, c.get()), "%s = '%s' accepted", n, v);
      SND_CHECK_MSG(c.Bytes() == before, "%s = '%s' changed the config", n, v);
    }
    // At the ends of the type: taken.
    snd_config c = NonDefault();
    SND_CHECK_MSG(ParseConfigLine(n, "4294967295", &c), "%s = 4294967295 refused", n);
    SND_CHECK_MSG(ParseConfigLine(n, "0", &c), "%s = 0 refused", n);
    SND_CHECK_MSG(ParseConfigLine(n, "0x10", &c), "%s = 0x10 refused", n);
  }
  snd_config h = NonDefault();
  SND_REQUIRE(ParseConfigLine("max_binaural_voices", "0x10", &h));
  SND_CHECK_EQ(h.max_binaural_voices, 16u);
  for (const char* n : f32s) {
    for (const char* v : badFloats) {
      ConfigObject c(before);
      SND_CHECK_MSG(!ParseConfigLine(n, v, c.get()), "%s = '%s' accepted", n, v);
      SND_CHECK_MSG(c.Bytes() == before, "%s = '%s' changed the config", n, v);
    }
  }
  snd_config c = NonDefault();
  SND_CHECK(!ParseConfigLine("output_profile_moda", "1", &c));  // unknown name
  SND_CHECK(!ParseConfigLine("Output_profile_mode", "1", &c));
}

SND_TEST(IndepOutputProfileReplay, BugReportKeepsTheConfigAndReplaysWithIt) {
  const Rec& rd = Recorded();
  SND_REQUIRE(rd.ok);
  BugReport rep = MakeBugReport(rd.rec, rd.banks, &rd.config, "oprf", "notes", true);
  SND_CHECK(rep.configKnown);
  SND_CHECK(rep.replayed && rep.decisionsMatch);
  const fs::path dir = fs::temp_directory_path() / ("sonus-indep-oprf-report-" + std::to_string(tooltest::ProcessId()));
  std::error_code ec;
  fs::remove_all(dir, ec);
  std::string err;
  INDEP_REQUIRE_MSG(WriteBugReport(dir.string(), rep, &err), "%s", err.c_str());
  BugReport back;
  INDEP_REQUIRE_MSG(ReadBugReport(dir.string(), &back, &err), "%s", err.c_str());
  fs::remove_all(dir, ec);
  SND_CHECK_EQ(ConfigText(back.config), ConfigText(rd.config));
  SND_CHECK(SameOutputConfig(back.config, rd.config));
  SND_CHECK_EQ(back.config.output_profile_mode, SND_OUTPUT_PROFILE_OFF);
  // Replaying the report: no output-config condition (the report's config is the recorded game's).
  ReplayRun first;
  const ReplayComparison cmp = ReplayBugReport(back, nullptr, &first);
  SND_CHECK(cmp.decisionsMatch);
  SND_CHECK_EQ(first.info.conditions & ll::kReplayOutputConfig, 0u);
  SND_CHECK(first.reproducesRecordedRun);
  // A report written without the recorded config derives it (ReplayConfigFor): the same four values.
  BugReport derived = MakeBugReport(rd.rec, rd.banks, nullptr, "oprf", "", false);
  SND_CHECK(!derived.configKnown);
  SND_CHECK(SameOutputConfig(derived.config, rd.config));
}

// --- the event log ----------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileReplay, OutputProfileEventIsDecodedAndUnknownKindsKeepTheirNumber) {
  // §9.6: kind 10, id = state flags, handleSlot = profile id, detail = PackOutputDevice of the device used.
  const std::uint32_t profile = 0x0A1B2C3Du;
  ll::LogEntry e{};
  e.clockSample = 4800;
  e.kind = static_cast<std::uint32_t>(snd::notify::EventType::OutputProfile);
  e.id = SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE;
  e.handleSlot = profile;
  e.detail = snd::cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2);
  SND_CHECK_EQ(LogKindName(10), std::string("output profile"));
  SND_CHECK_EQ(LogEntryKindName(10), std::string("output profile"));
  const std::string t = LogEntryText(e);
  SND_CHECK_MSG(t.find("output profile") != std::string::npos, "%s", t.c_str());
  SND_CHECK_MSG(t.find(Hex32(profile)) != std::string::npos, "the profile id (handleSlot) is not shown: %s", t.c_str());
  SND_CHECK_MSG(t.find("headphones") != std::string::npos && t.find("usb") != std::string::npos &&
                    t.find("stereo") != std::string::npos,
                "the device (detail) is not decoded: %s", t.c_str());
  // Another device and profile: the text follows the fields (not a fixed line).
  ll::LogEntry f = e;
  f.id = 0;
  f.handleSlot = 0x11223344u;
  f.detail = snd::cmd::PackOutputDevice(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6);
  const std::string u = LogEntryText(f);
  SND_CHECK_MSG(u.find("11223344") != std::string::npos && u.find("hdmi") != std::string::npos && u.find("surround5") != std::string::npos,
                "%s", u.c_str());
  SND_CHECK(u.find("headphones") == std::string::npos);
  // Unknown kinds: shown with their number, never dropped.
  for (std::uint32_t k : {11u, 999u, 0x3FFFu}) {
    ll::LogEntry x{};
    x.kind = k;
    x.id = 7;
    const std::string s = LogEntryText(x);
    SND_CHECK_MSG(!s.empty() && s.find(std::to_string(k)) != std::string::npos, "kind %u: '%s'", k, s.c_str());
    SND_CHECK_MSG(LogKindName(k).find(std::to_string(k)) != std::string::npos, "kind %u: name '%s'", k, LogKindName(k).c_str());
  }
  // The event filter keeps it with the other events.
  LogFilter all;
  SND_CHECK(all.Matches(e));
  LogFilter only;
  only.kinds = {10u};
  SND_CHECK(only.Matches(e));
  LogFilter noEvents;
  noEvents.events = false;
  SND_CHECK(!noEvents.Matches(e));
}
