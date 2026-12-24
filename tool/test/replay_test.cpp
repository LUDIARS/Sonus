// Recording and replay through the tool (group P, design.md 2.5, 11.3): record on the preview
// engine over the live link (the game's path), save, load, replay twice in fresh runtimes
// (decisions equal, bits equal under 2.5's conditions), compare with the recorded run's event log,
// check against an expectation file, write and read a bug report (and leave one for the
// sonus-replay test), write a WAV; broken input never crashes.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#endif

#include "live_fixture.hpp"
#include "runtime_host.hpp"
#include "test_process_id.hpp"
#include "snd/internal/commands.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/livelink/runtime.hpp"
#include "snd/tool/preview/replay_host.hpp"
#include "snd/tool/profiler.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/recording_report.hpp"

using namespace snd::tool;
using namespace snd::tool::preview;
using livetest::Rig;
namespace ll = snd::livelink;
namespace fs = std::filesystem;

namespace {

struct Recorded {
  Recording rec;
  RecordedRunLog log;
  std::vector<ReportBank> banks;
  snd_config config{};
  bool ok = false;
};

// Records a short session on the preview engine: sounds start and stop, a live edit, a one-shot.
void RecordSession(Recorded* out) {
  Rig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Connect());
  SND_REQUIRE(r.Settled());
  ll::Client* c = r.conn.client();
  Profiler prof;
  ProfilerStreams ps;
  ps.SetViews(kViewEventLog | kViewLod);
  auto poll = [&] {
    prof.Poll(c, livetest::Now());
    ps.Poll(c, livetest::Now());
  };
  SND_REQUIRE(r.Run([&] {
    poll();
    return ps.subscribedMask() != 0u;
  }));
  SND_REQUIRE(prof.StartRecording(c));
  SND_REQUIRE(r.Run([&] {
    poll();
    return prof.recordingState() == RecordingState::Recording;
  }));
  // The Ack comes from the live link thread; the audio thread starts recording at the next block
  // boundary. A few blocks first, so that nothing plays when the recording starts.
  r.Frames(4);
  poll();
  const std::uint64_t firstLogged = ps.log().size();
  const std::uint64_t tone = r.engine->Play(snd::HashId("Tone"), nullptr);
  r.Frames(10);
  SND_REQUIRE(r.doc.SetNumber(livetest::SfxGuid(), "volumeDb", -6.0));  // a live edit, recorded
  SND_REQUIRE(r.Settled());
  r.engine->Play(snd::HashId("Pad"), nullptr);
  r.Frames(10);
  r.engine->Stop(tone);
  r.Frames(10);
  SND_REQUIRE(prof.StopRecording(c));
  SND_REQUIRE(r.Run([&] {
    poll();
    return prof.recordingState() == RecordingState::Ready;
  }));
  r.Frames(4);
  poll();
  RecordingInfo info;
  info.sampleRate = r.conn.hello().sampleRate;
  info.blockSize = r.conn.hello().blockSize;
  info.platform = r.conn.hello().platform;
  info.contractVersion = r.conn.hello().contractVersion;
  info.projectBuildHash = r.gameBuild.buildHash;
  info.runtimeBuildHash = r.conn.hello().runtimeBuildHash;
  SND_REQUIRE(prof.TakeRecording(c, info, &out->rec));
  // The recorded run's log: the commands the audio thread took while recording.
  const std::uint32_t playKind = ll::kLogCommandBit | static_cast<std::uint32_t>(snd::cmd::CommandType::Play);
  for (std::size_t i = firstLogged; i < ps.log().size(); ++i) {
    if (ps.log()[i].entry.kind == playKind) out->log.log.push_back(ps.log()[i].entry);
  }
  out->banks = BanksOf(r.gameBuild);
  out->config = r.engine->config();
  out->ok = true;
}

}  // namespace

SND_TEST(ToolReplay, RecordSaveLoadReplayTwiceAndReport) {
  Recorded rd;
  RecordSession(&rd);
  SND_REQUIRE(rd.ok);
  SND_REQUIRE(!rd.rec.records.empty());
  SND_CHECK_EQ(rd.log.log.size(), 2u);  // Tone and Pad
  // Save and load (recording_file.hpp).
  const fs::path dir = fs::temp_directory_path() / ("sonus-replay-test-" + std::to_string(tooltest::ProcessId()));
  fs::create_directories(dir);
  std::string err;
  SND_REQUIRE(SaveRecording((dir / "r.snrec").string(), rd.rec, &err));
  Recording back;
  SND_REQUIRE_MSG(LoadRecording((dir / "r.snrec").string(), &back, &err), "%s", err.c_str());
  SND_CHECK(back.info == rd.rec.info);
  SND_CHECK(back.records == rd.rec.records);
  // What it holds (1.1 records included).
  const RecordingDescription d = DescribeRecording(back);
  SND_CHECK(d.summary.valid);
  SND_CHECK(d.hasBegin);
  SND_CHECK(d.summary.arenas > 0u);
  SND_CHECK(d.commands > 0u);
  SND_CHECK_EQ(d.commandsByType[static_cast<std::size_t>(snd::cmd::CommandType::Play)], 2u);
  SND_CHECK(d.commandsByType[static_cast<std::size_t>(snd::cmd::CommandType::LiveSetValue)] >= 1u);
  SND_CHECK(!d.banks.empty());
  SND_CHECK(!d.Text().empty());
  // Replay twice in fresh runtimes with the engine's Config.
  ReplayOptions o;
  o.haveConfig = true;
  o.config = rd.config;
  o.keepOutput = true;
  ReplayRun a, b;
  const ReplayComparison c = ReplayTwice(back, rd.banks, o, &a, &b);
  SND_REQUIRE_MSG(a.ok && b.ok, "%s / %s", a.error.c_str(), b.error.c_str());
  SND_CHECK(a.finished);
  SND_CHECK_MSG(c.decisionsMatch, "%s", c.Text().c_str());
  SND_CHECK_MSG(c.bitExactExpected, "%s", c.Text().c_str());
  SND_CHECK_MSG(c.bitsMatch, "%s", c.Text().c_str());
  SND_CHECK(c.ok);
  SND_CHECK(!a.decisions.empty());
  SND_CHECK(a.samples > 0u);
  SND_CHECK_EQ(a.output.size(), a.samples);
  // The replay heard the tone (and its live edit): not silence.
  float peak = 0.0f;
  for (float s : a.output) peak = std::max(peak, std::fabs(s));
  SND_CHECK(peak > 0.05f);
  // Compared with the recorded run as the tool saw it (the event log's Play commands).
  const RecordedRunComparison rc = CompareWithRecordedRun(a, d, rd.log);
  SND_CHECK(rc.compared);
  SND_CHECK_MSG(rc.logMatches, "%s", rc.Text().c_str());
  // Expectations (tests): what the first replay did, checked by a new replay.
  const ReplayExpectation e = ExpectationOf(a, true);
  SND_REQUIRE(SaveExpectation((dir / "expected.txt").string(), e, &err));
  SND_REQUIRE(fs::create_directories(dir / "banks") || fs::exists(dir / "banks"));
  for (const ReportBank& bank : rd.banks) {
    std::ofstream f(dir / "banks" / bank.file, std::ios::binary);
    f.write(reinterpret_cast<const char*>(bank.bytes.data()), static_cast<std::streamsize>(bank.bytes.size()));
  }
  ReplayOptions o2 = o;
  o2.keepOutput = false;
  const ExpectationResult er = CheckRecordingFiles((dir / "r.snrec").string(), (dir / "banks").string(),
                                                   (dir / "expected.txt").string(), o2);
  SND_CHECK_MSG(er.ok, "%s", er.messages.empty() ? "" : er.messages[0].c_str());
  ReplayExpectation wrong = e;
  SND_REQUIRE(!wrong.decisions.empty());
  wrong.decisions[0].id ^= 1u;
  wrong.digest ^= 1u;
  const ExpectationResult bad = CheckExpectation(a, wrong);
  SND_CHECK(!bad.ok);
  SND_CHECK(bad.messages.size() >= 2u);  // the decision and the digest
  // WAV of the replayed output.
  SND_REQUIRE(WriteWav((dir / "replay.wav").string(), a.output, a.channels, a.sampleRate, &err));
  SND_CHECK(fs::file_size(dir / "replay.wav") > 44u + a.output.size() * 4u - 1u);
  // A bug report: written, read back, replayed again.
  const BugReport rep = MakeBugReport(back, rd.banks, &rd.config, "tone too quiet", "steps: play Tone, lower Sfx", true,
                                      &rd.log);
  SND_CHECK(rep.replayed && rep.decisionsMatch && rep.bitsMatch);
  const fs::path rdir = dir / "report";
  SND_REQUIRE_MSG(WriteBugReport(rdir.string(), rep, &err), "%s", err.c_str());
  BugReport got;
  SND_REQUIRE_MSG(ReadBugReport(rdir.string(), &got, &err), "%s", err.c_str());
  SND_CHECK(got.title == "tone too quiet");
  SND_CHECK(got.configKnown);
  SND_CHECK_EQ(got.config.max_playbacks, rd.config.max_playbacks);
  SND_CHECK_EQ(got.config.block_size, rd.config.block_size);
  SND_CHECK(got.recording.records == back.records);
  SND_REQUIRE_EQ(got.banks.size(), rd.banks.size());
  SND_CHECK(got.banks[0].bytes == rd.banks[0].bytes);
  SND_CHECK_EQ(got.banks[0].contentHash, rd.banks[0].contentHash);
  SND_CHECK(got.summary == rep.summary);  // D-185: every text field comes back as written
  SND_CHECK(got.notes == rep.notes);
  SND_CHECK(got.comparison == rep.comparison);
  SND_CHECK(!got.comparison.empty());
  ExpectationResult ge;
  const ReplayComparison gc = ReplayBugReport(got, &ge);
  SND_CHECK_MSG(gc.ok, "%s", gc.Text().c_str());
  SND_CHECK_MSG(ge.ok, "%s", ge.messages.empty() ? "" : ge.messages[0].c_str());
  // Leave a report for the sonus-replay test (tool_replay_cli).
  if (const char* where = std::getenv("SND_TOOL_REPLAY_REPORT_DIR")) {
    std::error_code ec;
    fs::remove_all(where, ec);
    SND_CHECK(WriteBugReport(where, rep, &err));
  }
  std::error_code ec;
  fs::remove_all(dir, ec);
}

SND_TEST(ToolReplay, BrokenInputIsRefusedWithoutCrashing) {
  std::string err;
  // A recording whose records are garbage: Decode refuses it, a replay refuses it.
  Recording junk;
  junk.info.sampleRate = 48000;
  junk.info.blockSize = 256;
  for (std::uint32_t i = 0; i < 200; ++i) junk.records.push_back(static_cast<std::uint8_t>(i * 37u + 11u));
  const std::vector<std::uint8_t> bytes = EncodeRecording(junk);
  Recording out;
  SND_CHECK(!DecodeRecording(bytes.data(), bytes.size(), &out, &err));
  ReplayRun run;
  SND_CHECK(!Replay(junk, {}, ReplayOptions{}, &run));
  SND_CHECK(!run.ok);
  SND_CHECK(!run.error.empty());
  const RecordingDescription d = DescribeRecording(junk);
  SND_CHECK(!d.summary.valid);
  SND_CHECK(!d.Text().empty());
  // Truncated and bit-flipped files.
  for (std::size_t cut = 0; cut < bytes.size(); cut += 17) {
    SND_CHECK(!DecodeRecording(bytes.data(), cut, &out, &err));
  }
  // Missing report folder, broken report text, broken expectation text.
  BugReport rep;
  SND_CHECK(!ReadBugReport("/nonexistent/sonus/report", &rep, &err));
  const fs::path dir = fs::temp_directory_path() / ("sonus-replay-broken-" + std::to_string(tooltest::ProcessId()));
  fs::create_directories(dir);
  {
    std::ofstream f(dir / "report.txt");
    f << "format = sonus-bug-report 1\nbanks = 2\nbank.7.file = ../x\n";
  }
  SND_CHECK(!ReadBugReport(dir.string(), &rep, &err));
  ReplayExpectation e;
  SND_CHECK(!DecodeExpectation("not one", &e, &err));
  SND_CHECK(!DecodeExpectation("sonus-replay-expectation 1\ndecisions 2\n1 2 3 4 5\n", &e, &err));
  SND_CHECK(!DecodeExpectation("sonus-replay-expectation 1\n1 2 3 4 5\n", &e, &err));
  SND_CHECK(DecodeExpectation("sonus-replay-expectation 1\ndigest 00000000000000ff\ndecisions 1\n1 2 3 4 5\n", &e, &err));
  SND_CHECK(e.hasDigest && e.digest == 0xFFu && e.decisions.size() == 1u && e.decisions[0].detail == 5u);
  // Config text round trip.
  snd_config c;
  snd_config_init(&c);
  c.max_playbacks = 77;
  c.tuning.short_fade_ms = 7.5f;
  c.dev_reserve.bytes = 12345;
  snd_config r2;
  snd_config_init(&r2);
  const std::string text = ConfigText(c);
  std::size_t at = 0;
  while (at < text.size()) {
    const std::size_t nl = text.find('\n', at);
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    const std::size_t eq = line.find(" = ");
    SND_REQUIRE(eq != std::string::npos);
    SND_CHECK(ParseConfigLine(line.substr(0, eq), line.substr(eq + 3), &r2));
  }
  SND_CHECK_EQ(r2.max_playbacks, 77u);
  SND_CHECK_EQ(r2.tuning.short_fade_ms, 7.5f);
  SND_CHECK_EQ(r2.dev_reserve.bytes, 12345u);
  SND_CHECK(!ParseConfigLine("no_such", "1", &r2));
  SND_CHECK(!ParseConfigLine("max_playbacks", "x", &r2));
  // D-185: sign, range and type are checked (no wrap-around), for every member.
  {
    snd_config d0;
    snd_config_init(&d0);
    std::size_t at2 = 0;
    std::uint32_t refused = 0, lines = 0;
    const std::string all = ConfigText(d0);
    while (at2 < all.size()) {
      const std::size_t nl = all.find('\n', at2);
      const std::string line = all.substr(at2, nl - at2);
      at2 = nl + 1;
      const std::string name = line.substr(0, line.find(" = "));
      ++lines;
      snd_config t = d0;
      refused += !ParseConfigLine(name, "-1", &t) ? 1u : 0u;
      refused += !ParseConfigLine(name, "99999999999999999999999", &t) ? 1u : 0u;
      refused += !ParseConfigLine(name, "1 2", &t) ? 1u : 0u;
      refused += !ParseConfigLine(name, "nan", &t) ? 1u : 0u;
      SND_CHECK_MSG(std::memcmp(&t, &d0, sizeof t) == 0 || name.find("_ms") != std::string::npos ||
                        name.find("ratio") != std::string::npos || name.find("hysteresis") != std::string::npos ||
                        name == "doppler_factor" || name == "speed_of_sound",
                    "%s changed by a refused value", name.c_str());
    }
    // Floats take -1 (a finite number); every integer member refuses all four.
    SND_CHECK(refused >= lines * 3u);
  }
  SND_CHECK(!ParseConfigLine("max_banks", "4294967296", &r2));
  SND_CHECK(ParseConfigLine("max_banks", "4294967295", &r2));
  SND_CHECK(!ParseConfigLine("memory.stream_pool_bytes", "18446744073709551616", &r2));
  SND_CHECK(ParseConfigLine("memory.stream_pool_bytes", "18446744073709551615", &r2));
  std::error_code ec;
  fs::remove_all(dir, ec);
}

SND_TEST(ToolReplay, OutputPlayerPlaysEverySample) {
  // Listening to a replay: the samples go to an output device in real time. A silent timer
  // device stands in for the platform's (none in the test machine).
  std::vector<float> samples(2u * 256u * 8u, 0.25f);
  OutputPlayer p;
  std::string err;
  SND_REQUIRE_MSG(p.Start(samples, 2, 48000, true, &err), "%s", err.c_str());
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
  while (!p.Done() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(2));
  SND_CHECK(p.Done());
  SND_CHECK_EQ(p.FramesPlayed(), samples.size() / 2u);
  p.Stop();
}

SND_TEST(ToolReplay, HugeBlockNumbersAreBounded) {
  // D-185: a well-formed record stream with absurd block numbers (Lod + empty arenas).
  auto make = [](std::uint64_t first, std::uint64_t last) {
    std::vector<std::uint8_t> b;
    auto put = [&](const void* p, std::size_t n) {
      const auto* c = static_cast<const std::uint8_t*>(p);
      b.insert(b.end(), c, c + n);
    };
    const ll::RecordLod lod{static_cast<std::uint32_t>(ll::RecordKind::Lod), 0u, first};
    put(&lod, sizeof lod);
    for (const std::uint64_t block : {first, last}) {
      const ll::RecordArena a{static_cast<std::uint32_t>(ll::RecordKind::Arena), 0u, block, 16u, 0u};
      put(&a, sizeof a);
      const ll::ArenaSections s{0u, 0u, 0u, 0u};
      put(&s, sizeof s);
    }
    Recording r;
    r.info.sampleRate = 48000;
    r.info.blockSize = 256;
    r.records = std::move(b);
    return r;
  };
  ReplayRun run;
  const auto t0 = std::chrono::steady_clock::now();
  SND_CHECK(!Replay(make(0, 1000000000000000ull), {}, ReplayOptions{}, &run));  // longer than an hour: refused
  SND_CHECK(run.error.find("limit") != std::string::npos);
  ReplayOptions small;
  small.maxBlocks = 100;
  SND_CHECK(!Replay(make(0, 200), {}, small, &run));
  SND_CHECK(Replay(make(5, 50), {}, small, &run));
  SND_CHECK(run.blockNumbersKept);
  // A huge first block: replayed without bringing the runtime up to it.
  SND_CHECK(Replay(make(1000000000000000ull, 1000000000000010ull), {}, ReplayOptions{}, &run));
  SND_CHECK(run.ok);
  SND_CHECK(!run.blockNumbersKept);
  SND_CHECK(run.finished);
  SND_CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(60));
}

// --- WP-11 (seam S13): the output-profile config of a replay and of a bug report -------------------

namespace {

std::uint32_t F32Bits(float f) {
  std::uint32_t b = 0;
  std::memcpy(&b, &f, 4);
  return b;
}

// The banks of the live project with one profile that the unknown device matches (a preview engine or a replay
// host has no compose layer: its device stays unknown) and a long transition: loading the bank switches.
std::map<std::string, std::string> SlowProfileFiles() {
  std::map<std::string, std::string> f = livetest::LiveFiles();
  f["outputProfiles/Room.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + doctest::G(60) +
                                  "\", \"name\": \"Room\", \"bank\": \"Main\", \"deviceKinds\": [\"unknown\", \"headphones\"], "
                                  "\"spatial\": \"pan\", \"stage\": \"compactSpeaker\", \"transitionMs\": 1000}";
  return f;
}

// A recording from creation on a runtime host (live hooks, no server: the test drains the record ring), with
// `cfg`; the device input is headphones. Keeps the output of every recorded block (by block number).
struct FromCreation {
  Recording rec;
  std::vector<ReportBank> banks;
  std::map<std::uint64_t, std::vector<float>> audio;  // block number -> interleaved output
  bool ok = false;
};
void RecordFromCreation(const snd_config& cfg, FromCreation* out) {
  ProjectDocument doc;
  doc.LoadFiles(SlowProfileFiles());
  doc.SetBinaryFile("audio/dc.wav", doctest::ToneWav(4800, 48000, 1, livetest::kDc));
  const DocBuild build = BuildDocument(doc);
  SND_REQUIRE(build.ok);
  RuntimeHost host;
  RuntimeHostDesc hd;
  hd.config = cfg;
  hd.hooks = HostHooks::Live;
  hd.output = HostOutput::Manual;
  std::string err;
  SND_REQUIRE_MSG(host.Create(hd, &err) == SND_OK, "%s", err.c_str());
  std::vector<std::uint8_t> bytes;
  auto drain = [&] {
    std::uint32_t n = 0;
    while (host.live()->records().Next(&n)) {
      std::vector<std::uint8_t> m(n);
      host.live()->records().Copy(0, m.data(), n);
      host.live()->records().Pop();
      std::uint32_t kind = 0;
      if (n >= 4u) std::memcpy(&kind, m.data(), 4);
      if (kind != ll::kRecordEndMarker) bytes.insert(bytes.end(), m.begin(), m.end());
    }
  };
  std::vector<float> block(std::size_t{host.BlockFrames()} * host.Channels());
  auto step = [&] {
    const std::uint64_t n = host.BlocksRendered();
    host.Step(block.data());
    out->audio[n] = block;
    drain();
  };
  host.live()->RequestRecording(true);  // before any command: a recording from creation
  step();
  SND_REQUIRE(host.live()->Recording());
  snd::core::System* sys = host.core_system();
  SND_REQUIRE(sys->SetOutputDevice(snd::core::profile::DeviceInput{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB,
                                                                    SND_SPEAKER_LAYOUT_STEREO, 2}) == SND_OK);
  step();
  const BankImage* main = build.FindBank("Main");
  SND_REQUIRE(main != nullptr);
  host.fs().Put("Main.sndb", main->bytes);
  const snd_bank_handle bank = sys->LoadBankAsync("Main.sndb");
  SND_REQUIRE(bank.value != 0u);
  for (int i = 0; i < 4000 && sys->GetBankState(bank) != SND_BANK_STATE_LOADED; ++i) step();
  SND_REQUIRE(sys->GetBankState(bank) == SND_BANK_STATE_LOADED);
  SND_REQUIRE(sys->Play(snd::HashId("Tone"), snd_emitter_handle{0}, nullptr).value != 0u);
  for (int i = 0; i < 40; ++i) step();
  host.live()->RequestRecording(false);
  for (int i = 0; i < 400 && host.live()->Recording(); ++i) step();
  SND_REQUIRE(!host.live()->Recording());
  step();
  out->rec.records = bytes;
  out->rec.info.sampleRate = host.SampleRate();
  out->rec.info.blockSize = host.BlockFrames();
  out->rec.info.projectBuildHash = build.buildHash;
  out->banks = BanksOf(build);
  out->ok = true;
}

// The config a game would run with: the defaults, mode OFF and the other three profile values not at their
// defaults; the rest as ReplayConfigFor sets it (so that only the profile values can differ).
snd_config GameConfig() {
  snd_config c;
  snd_config_init(&c);
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  c.output_profile_transition_ms = 40.0f;
  c.max_binaural_voices = 3;
  c.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  c.tuning.lod_down_blocks = 0;
  c.jobs.realtime_workers = 0;
  return c;
}

// The output of the recorded blocks [first, first + count) as one interleaved vector.
std::vector<float> RecordedAudio(const FromCreation& r, std::uint64_t first, std::uint64_t count) {
  std::vector<float> a;
  for (std::uint64_t b = first; b < first + count; ++b) {
    auto it = r.audio.find(b);
    if (it == r.audio.end()) return {};
    a.insert(a.end(), it->second.begin(), it->second.end());
  }
  return a;
}

}  // namespace

SND_TEST(ToolReplay, ReplayConfigCarriesTheRecordedOutputProfileConfig) {
  FromCreation rec;
  RecordFromCreation(GameConfig(), &rec);
  SND_REQUIRE(rec.ok);
  const RecordingDescription d = DescribeRecording(rec.rec);
  SND_REQUIRE(d.summary.valid);
  SND_CHECK_EQ(d.origin, static_cast<std::uint32_t>(ll::RecordOrigin::FromCreation));
  SND_REQUIRE(d.hasOutput);
  SND_CHECK_EQ(d.output.configMode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(d.output.maxBinauralVoices, 3u);
  SND_CHECK_EQ(d.output.binauralQuality, static_cast<std::uint32_t>(SND_BINAURAL_QUALITY_BASIC));
  SND_CHECK_EQ(F32Bits(d.output.transitionMs), F32Bits(40.0f));
  const std::string text = d.Text();
  SND_CHECK_MSG(text.find("output profiles: config mode off, binaural voices 3, quality basic, transition 40 ms") !=
                    std::string::npos,
                "%s", text.c_str());
  // ReplayConfigFor: the recorded four values.
  const snd_config c = ReplayConfigFor(rec.rec);
  SND_CHECK_EQ(c.output_profile_mode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(c.max_binaural_voices, 3u);
  SND_CHECK_EQ(c.binaural_quality, static_cast<std::uint32_t>(SND_BINAURAL_QUALITY_BASIC));
  SND_CHECK_EQ(F32Bits(c.output_profile_transition_ms), F32Bits(40.0f));
  // Replayed with it: the recorded run, bit for bit, twice.
  ReplayOptions o;
  o.keepOutput = true;
  ReplayRun a, b;
  SND_REQUIRE(Replay(rec.rec, rec.banks, o, &a));
  SND_REQUIRE(Replay(rec.rec, rec.banks, o, &b));
  SND_REQUIRE_MSG(a.ok, "%s", a.error.c_str());
  SND_CHECK_EQ(a.info.conditions & ll::kReplayOutputConfig, 0u);
  // The bank was loaded inside the recording: outside 2.5 (bank changes, the registration commands are left
  // out), so the replay does not promise the recorded run; nothing else breaks it (no profile-config condition).
  SND_CHECK((a.info.conditions & ll::kReplayBankChanges) != 0u);
  SND_CHECK_EQ(a.info.conditions & ~(ll::kReplayBankChanges | ll::kReplaySkipped), 0u);
  SND_CHECK_EQ(a.digest, b.digest);
  const std::vector<float> recorded = RecordedAudio(rec, a.info.firstBlock, a.output.size() / (std::size_t{a.channels} * 256u));
  SND_REQUIRE(!recorded.empty());
  SND_CHECK(recorded.size() == a.output.size());
  SND_CHECK_MSG(recorded == a.output, "the replay's output differs from the recorded run's");
  float peak = 0.0f;
  for (float x : recorded) peak = std::max(peak, std::fabs(x));
  SND_CHECK(peak > 0.1f);  // the tone is in the recorded blocks
  // A plain snd_config_init config: the profile config differs; two replays still agree, the recorded run is not
  // reproduced, and the reason is said.
  ReplayOptions plain;
  plain.haveConfig = true;
  snd_config_init(&plain.config);
  plain.config.tuning.lod_down_blocks = 0;
  plain.config.jobs.realtime_workers = 0;
  ReplayRun p;
  SND_REQUIRE(Replay(rec.rec, rec.banks, plain, &p));
  SND_REQUIRE(p.ok);
  SND_CHECK_EQ(p.info.conditions & ~(ll::kReplayBankChanges | ll::kReplaySkipped), static_cast<std::uint32_t>(ll::kReplayOutputConfig));
  SND_CHECK(!p.reproducesRecordedRun);
  bool said = false;
  for (const std::string& r : ConditionReasons(p.info.conditions)) said = said || r.find("output-profile config") != std::string::npos;
  SND_CHECK(said);
  // A recording made before 1.3 (no Output record): profiles off, no binaural voices.
  Recording old = rec.rec;
  {
    ll::RecordReader reader(old.records.data(), old.records.size());
    ll::RecordItem item;
    std::uint64_t at = ~0ull;
    while (reader.Next(&item)) {
      if (ll::IsKind(item, ll::kRecordOutput)) at = item.offset;
    }
    SND_REQUIRE(at != ~0ull);
    old.records.erase(old.records.begin() + static_cast<std::ptrdiff_t>(at),
                      old.records.begin() + static_cast<std::ptrdiff_t>(at + sizeof(ll::RecordOutput)));
  }
  const RecordingDescription od = DescribeRecording(old);
  SND_CHECK(od.summary.valid);
  SND_CHECK(!od.hasOutput);
  SND_CHECK(od.Text().find("no Output record") != std::string::npos);
  const snd_config oc = ReplayConfigFor(old);
  SND_CHECK_EQ(oc.output_profile_mode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(oc.max_binaural_voices, 0u);
}

// A mid-run recording whose bank row matches the replaying System's (unknown) device: loading the bank switches
// the profile with a long transition. The recorded run had settled; the replay host waits for the same state
// before Start, so the replay reproduces the recorded blocks.
SND_TEST(ToolReplay, MidRunReplaySettlesTheProfileAfterLoadingTheBanks) {
  ProjectDocument doc;
  doc.LoadFiles(SlowProfileFiles());
  doc.SetBinaryFile("audio/dc.wav", doctest::ToneWav(4800, 48000, 1, livetest::kDc));
  const DocBuild build = BuildDocument(doc);
  SND_REQUIRE(build.ok);
  std::string err;
  PreviewEngineDesc ed;
  ed.liveLink = true;
  std::unique_ptr<PreviewEngine> engine = PreviewEngine::Create(ed, &err);
  SND_REQUIRE_MSG(engine != nullptr && engine->LoadBuild(build, &err), "%s", err.c_str());
  snd_output_profile_state st{};
  std::vector<float> out;
  // Settle: the bank's row matches the unknown device; 1000 ms of transition.
  bool settled = false;
  for (int i = 0; i < 4000 && !settled; ++i) {
    engine->Render(1, nullptr);
    SND_REQUIRE(engine->OutputState(&st));
    settled = st.profile == snd::HashId("Room") && (st.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }
  SND_REQUIRE(settled);
  // Record through the live link as the tool does (Profiler).
  Connection conn;
  ConnectionDesc cd;
  cd.connector = engine->connector();
  cd.profilerMask = 0;
  cd.projectBuildHash = build.buildHash;
  SND_REQUIRE(conn.Open(cd) == SND_OK);
  Profiler prof;
  std::map<std::uint64_t, std::vector<float>> audio;
  auto frame = [&] {
    const std::uint64_t n = engine->NextBlock();
    out.clear();
    engine->Render(1, &out);
    audio[n] = out;
    conn.Poll();
    prof.Poll(conn.client(), livetest::Now());
  };
  auto run = [&](auto pred) {
    for (int i = 0; i < 20000 && !pred(); ++i) {
      frame();
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return pred();
  };
  SND_REQUIRE(run([&] { return conn.state() == LinkState::Online; }));
  SND_REQUIRE(prof.StartRecording(conn.client()));
  SND_REQUIRE(run([&] { return prof.recordingState() == RecordingState::Recording; }));
  for (int i = 0; i < 4; ++i) frame();
  SND_REQUIRE(engine->Play(snd::HashId("Tone"), nullptr) != 0u);
  for (int i = 0; i < 30; ++i) frame();
  SND_REQUIRE(prof.StopRecording(conn.client()));
  SND_REQUIRE(run([&] { return prof.recordingState() == RecordingState::Ready; }));
  RecordingInfo info;
  info.sampleRate = conn.hello().sampleRate;
  info.blockSize = conn.hello().blockSize;
  info.projectBuildHash = build.buildHash;
  Recording rec;
  SND_REQUIRE(prof.TakeRecording(conn.client(), info, &rec));
  conn.Close();
  const RecordingDescription d = DescribeRecording(rec);
  SND_REQUIRE(d.hasBegin);
  SND_CHECK_EQ(d.origin, static_cast<std::uint32_t>(ll::RecordOrigin::MidRun));
  // ReplayConfigFor carries the engine's four values (the defaults of snd_config_init).
  const snd_config rc = ReplayConfigFor(rec);
  SND_CHECK_EQ(rc.output_profile_mode, engine->config().output_profile_mode);
  SND_CHECK_EQ(rc.max_binaural_voices, engine->config().max_binaural_voices);
  SND_CHECK_EQ(rc.binaural_quality, engine->config().binaural_quality);
  SND_CHECK_EQ(F32Bits(rc.output_profile_transition_ms), F32Bits(engine->config().output_profile_transition_ms));
  ReplayOptions o;
  o.haveConfig = true;
  o.config = engine->config();
  o.keepOutput = true;
  // Not aligned to the recorded block numbers (whatever number of blocks the bank load takes): without the
  // settling the replay would start inside the 1000 ms transition the bank load starts.
  o.alignBlockNumbers = false;
  ReplayRun a;
  SND_REQUIRE(Replay(rec, BanksOf(build), o, &a));
  SND_REQUIRE_MSG(a.ok, "%s", a.error.c_str());
  SND_CHECK(!a.blockNumbersKept);
  SND_CHECK(a.reproducesRecordedRun);
  std::vector<float> recorded;
  const std::uint64_t blocks = a.output.size() / (std::size_t{a.channels} * 256u);
  for (std::uint64_t b = a.info.firstBlock; b < a.info.firstBlock + blocks; ++b) {
    auto it = audio.find(b);
    SND_REQUIRE(it != audio.end());
    recorded.insert(recorded.end(), it->second.begin(), it->second.end());
  }
  float peak = 0.0f;
  for (float x : recorded) peak = std::max(peak, std::fabs(x));
  SND_CHECK(peak > 0.1f);
  SND_CHECK_MSG(recorded == a.output, "the replay does not reproduce the recorded blocks (%zu samples)", recorded.size());
}

// The bug-report config: every stage-3 and contract 1.3 member survives ConfigText -> ParseConfigLine and a
// written and read bug report; malformed and out-of-range values of the new names are refused like the others.
SND_TEST(ToolReplay, BugReportConfigKeepsTheStage3And13Members) {
  snd_config c;
  snd_config_init(&c);
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  c.output_profile_transition_ms = 40.0f;
  c.max_binaural_voices = 3;
  c.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  c.output_downmix = 0;
  c.max_voice_effects = 9;
  c.voice_effect_chain = 3;
  c.voice_effect_bytes = 4096;
  c.voice_effect_settings = 17;
  c.doppler_factor = 0.5f;
  c.speed_of_sound = 300.25f;
  const std::string text = ConfigText(c);
  for (const char* name : {"output_profile_mode", "output_profile_transition_ms", "max_binaural_voices", "binaural_quality",
                           "output_downmix", "max_voice_effects", "voice_effect_chain", "voice_effect_bytes",
                           "voice_effect_settings", "doppler_factor", "speed_of_sound"}) {
    SND_CHECK_MSG(text.find(std::string("\n") + name + " = ") != std::string::npos, "%s not written", name);
  }
  snd_config r;
  snd_config_init(&r);
  std::size_t at = 0;
  while (at < text.size()) {
    const std::size_t nl = text.find('\n', at);
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    const std::size_t eq = line.find(" = ");
    SND_REQUIRE(eq != std::string::npos);
    SND_CHECK_MSG(ParseConfigLine(line.substr(0, eq), line.substr(eq + 3), &r), "%s", line.c_str());
  }
  SND_CHECK_EQ(ConfigText(r), text);
  SND_CHECK_EQ(r.output_profile_mode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(F32Bits(r.output_profile_transition_ms), F32Bits(40.0f));
  SND_CHECK_EQ(r.max_binaural_voices, 3u);
  SND_CHECK_EQ(r.binaural_quality, static_cast<std::uint32_t>(SND_BINAURAL_QUALITY_BASIC));
  SND_CHECK_EQ(r.output_downmix, 0u);
  SND_CHECK_EQ(r.max_voice_effects, 9u);
  SND_CHECK_EQ(r.voice_effect_chain, 3u);
  SND_CHECK_EQ(r.voice_effect_bytes, 4096u);
  SND_CHECK_EQ(r.voice_effect_settings, 17u);
  SND_CHECK_EQ(F32Bits(r.doppler_factor), F32Bits(0.5f));
  SND_CHECK_EQ(F32Bits(r.speed_of_sound), F32Bits(300.25f));
  // Refused like the existing members (D-185): no sign, no wrap, finite floats only.
  snd_config t = r;
  SND_CHECK(!ParseConfigLine("max_binaural_voices", "-1", &t));
  SND_CHECK(!ParseConfigLine("max_binaural_voices", "4294967296", &t));
  SND_CHECK(!ParseConfigLine("output_profile_mode", "1 2", &t));
  SND_CHECK(!ParseConfigLine("output_downmix", "x", &t));
  SND_CHECK(!ParseConfigLine("doppler_factor", "nan", &t));
  SND_CHECK(!ParseConfigLine("output_profile_transition_ms", "inf", &t));
  SND_CHECK(!ParseConfigLine("speed_of_sound", "", &t));
  SND_CHECK(std::memcmp(&t, &r, sizeof t) == 0);
  // Through a bug report written and read back.
  FromCreation rec;
  RecordFromCreation(GameConfig(), &rec);
  SND_REQUIRE(rec.ok);
  const BugReport rep = MakeBugReport(rec.rec, rec.banks, &c, "profiles", "notes", false, nullptr);
  const fs::path dir = fs::temp_directory_path() / ("sonus-profile-report-" + std::to_string(tooltest::ProcessId()));
  std::string err;
  SND_REQUIRE_MSG(WriteBugReport(dir.string(), rep, &err), "%s", err.c_str());
  BugReport back;
  SND_REQUIRE_MSG(ReadBugReport(dir.string(), &back, &err), "%s", err.c_str());
  SND_CHECK(back.configKnown);
  SND_CHECK_EQ(ConfigText(back.config), text);
  // A report whose config is derived (configKnown false) carries the recorded profile config.
  const BugReport derived = MakeBugReport(rec.rec, rec.banks, nullptr, "derived", "", false, nullptr);
  SND_CHECK_EQ(derived.config.output_profile_mode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(derived.config.max_binaural_voices, 3u);
  std::error_code ec;
  fs::remove_all(dir, ec);
}

// W5 (979a121): every finite float ConfigText writes reads back bit for bit (FLT_MAX is written as
// "3.40282347e+38", above FLT_MAX as a double, and was refused), whatever the thread's FTZ / DAZ; values that
// round to infinity are refused as before.
SND_TEST(ToolReplay, EveryFiniteConfigFloatReadsBackExactly) {
  const std::uint32_t patterns[] = {0x7F7FFFFFu, 0xFF7FFFFFu, 0x00800000u, 0x80800000u, 0x00000001u, 0x807FFFFFu,
                                    0x3DCCCCCDu, 0x4B7FFFFFu, 0x00000000u, 0x80000000u, 0x7F7FFFFEu, 0x3F800001u};
  auto lineOf = [](const std::string& text, const std::string& name) {
    const std::size_t at = text.find("\n" + name + " = ");
    if (at == std::string::npos) return std::string();
    const std::size_t from = at + name.size() + 4u;
    return text.substr(from, text.find('\n', from) - from);
  };
  for (int daz = 0; daz < 2; ++daz) {
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
    const unsigned saved = _mm_getcsr();
    _mm_setcsr(daz == 1 ? (saved | 0x8040u) : (saved & ~0x8040u));
#else
    if (daz == 1) continue;
#endif
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 2000 + static_cast<int>(std::size(patterns)); ++i) {
      std::uint32_t bits = 0;
      if (i < static_cast<int>(std::size(patterns))) {
        bits = patterns[i];
      } else {
        state = state * 6364136223846793005ull + 1442695040888963407ull;
        bits = static_cast<std::uint32_t>(state >> 32);
        if ((bits & 0x7F800000u) == 0x7F800000u) bits &= 0xFF7FFFFFu;  // finite only
      }
      float f = 0.0f;
      std::memcpy(&f, &bits, 4);
      snd_config c;
      snd_config_init(&c);
      c.doppler_factor = f;
      const std::string value = lineOf(ConfigText(c), "doppler_factor");
      snd_config r;
      snd_config_init(&r);
      const bool parsed = ParseConfigLine("doppler_factor", value, &r);
      std::uint32_t back = 0;
      std::memcpy(&back, &r.doppler_factor, 4);
      SND_CHECK_MSG(parsed && back == bits, "%08x -> \"%s\" -> %08x (parsed %d, DAZ %d)", bits, value.c_str(), back,
                    parsed ? 1 : 0, daz);
    }
    snd_config t;
    snd_config_init(&t);
    SND_CHECK(ParseConfigLine("doppler_factor", "3.40282347e+38", &t));
    SND_CHECK(!ParseConfigLine("doppler_factor", "3.4028235677973366e+38", &t));  // FLT_MAX + half an ulp: infinity
    SND_CHECK(!ParseConfigLine("doppler_factor", "1e39", &t));
    SND_CHECK(!ParseConfigLine("doppler_factor", "-1e39", &t));
    SND_CHECK(!ParseConfigLine("doppler_factor", "inf", &t));
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
    _mm_setcsr(saved);
#endif
  }
}

// --- WP-11 fixes (replay-2, replay-3, replay-4) ------------------------------------------------------------------

// replay-2: when the recorded block numbers are not kept, the reason names every cause (loading the banks, settling
// the output profile, a start beyond maxAlignBlocks, ReplayOptions::alignBlockNumbers off), not bank loading alone.
SND_TEST(ToolReplay, LostBlockNumbersNameEveryCause) {
  ReplayRun a, b;
  a.ok = b.ok = true;
  b.blockNumbersKept = false;
  const ReplayComparison c = CompareRuns(a, b);
  const std::string want =
      "the replay did not keep the recorded block numbers (loading the banks and settling the output profile took "
      "more blocks than the recording's start allows, the start is beyond maxAlignBlocks, or the alignment was "
      "turned off)";
  SND_CHECK_MSG(std::find(c.reasons.begin(), c.reasons.end(), want) != c.reasons.end(), "%s", c.Text().c_str());
  const ReplayComparison kept = CompareRuns(a, a);
  for (const std::string& r : kept.reasons) SND_CHECK_MSG(r.find("block numbers") == std::string::npos, "%s", r.c_str());
}

// replay-3: the description prints the recorded transition with 9 significant digits (the float's own value):
// 0.1f is 0.100000001490116..., "%g" would print 0.1.
SND_TEST(ToolReplay, DescriptionPrintsTheRecordedTransitionToTheBit) {
  snd_config cfg = GameConfig();
  cfg.output_profile_transition_ms = 0.1f;
  FromCreation rec;
  RecordFromCreation(cfg, &rec);
  SND_REQUIRE(rec.ok);
  const RecordingDescription d = DescribeRecording(rec.rec);
  SND_REQUIRE(d.hasOutput);
  SND_CHECK_EQ(F32Bits(d.output.transitionMs), F32Bits(0.1f));
  const std::string text = d.Text();
  SND_CHECK_MSG(text.find("transition 0.100000001 ms") != std::string::npos, "%s", text.c_str());
}

// replay-4: a recording with two Output records (livelink-protocol.md §9.4: a replay refuses it). The description,
// ReplayConfigFor and the bug report's config use the first one; the description counts the extra one.
SND_TEST(ToolReplay, SecondOutputRecordIsCountedNotUsed) {
  FromCreation rec;
  RecordFromCreation(GameConfig(), &rec);
  SND_REQUIRE(rec.ok);
  Recording two = rec.rec;
  {
    ll::RecordReader reader(two.records.data(), two.records.size());
    ll::RecordItem item;
    std::uint64_t at = ~0ull;
    while (reader.Next(&item)) {
      if (ll::IsKind(item, ll::kRecordOutput) && at == ~0ull) at = item.offset;
    }
    SND_REQUIRE(at != ~0ull);
    ll::RecordOutput second{};
    std::memcpy(&second, two.records.data() + at, sizeof second);
    SND_REQUIRE(second.maxBinauralVoices == 3u);
    second.configMode = SND_OUTPUT_PROFILE_AUTO;  // differs from the first in every config value
    second.maxBinauralVoices = 7u;
    second.binauralQuality = SND_BINAURAL_QUALITY_PINNA;
    second.transitionMs = 900.0f;
    const auto* p = reinterpret_cast<const std::uint8_t*>(&second);
    const auto after = two.records.begin() + static_cast<std::ptrdiff_t>(at + sizeof(ll::RecordOutput));
    two.records.insert(after, p, p + sizeof second);
  }
  const RecordingDescription d = DescribeRecording(two);
  SND_REQUIRE(d.summary.valid);
  SND_REQUIRE(d.hasOutput);
  SND_CHECK_EQ(d.extraOutputs, 1u);
  SND_CHECK_EQ(d.output.configMode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(d.output.maxBinauralVoices, 3u);
  SND_CHECK_EQ(d.output.binauralQuality, static_cast<std::uint32_t>(SND_BINAURAL_QUALITY_BASIC));
  SND_CHECK_EQ(F32Bits(d.output.transitionMs), F32Bits(40.0f));
  const std::string text = d.Text();
  SND_CHECK_MSG(text.find("output profiles: config mode off, binaural voices 3, quality basic, transition 40 ms") !=
                    std::string::npos,
                "%s", text.c_str());
  SND_CHECK_MSG(text.find("\n1 extra Output record (a replay refuses this recording, §9.4)\n") != std::string::npos, "%s",
                text.c_str());
  SND_CHECK_EQ(DescribeRecording(rec.rec).extraOutputs, 0u);
  SND_CHECK(DescribeRecording(rec.rec).Text().find("extra Output") == std::string::npos);
  const snd_config c = ReplayConfigFor(two);
  SND_CHECK_EQ(c.output_profile_mode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(c.max_binaural_voices, 3u);
  SND_CHECK_EQ(c.binaural_quality, static_cast<std::uint32_t>(SND_BINAURAL_QUALITY_BASIC));
  SND_CHECK_EQ(F32Bits(c.output_profile_transition_ms), F32Bits(40.0f));
  const BugReport br = MakeBugReport(two, rec.banks, nullptr, "two Output records", "", false);
  SND_CHECK(!br.configKnown);
  SND_CHECK_EQ(br.config.output_profile_mode, static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_OFF));
  SND_CHECK_EQ(br.config.max_binaural_voices, 3u);
  SND_CHECK_EQ(br.config.binaural_quality, static_cast<std::uint32_t>(SND_BINAURAL_QUALITY_BASIC));
  SND_CHECK_EQ(F32Bits(br.config.output_profile_transition_ms), F32Bits(40.0f));
  SND_CHECK(br.summary.find("1 extra Output record") != std::string::npos);
  // The replay refuses the recording (§9.4), as the description says.
  ReplayRun r;
  SND_CHECK(!Replay(two, rec.banks, ReplayOptions{}, &r));
  SND_CHECK(!r.ok);
  SND_CHECK_EQ(r.result, static_cast<std::int32_t>(SND_ERR_CORRUPT));
}
