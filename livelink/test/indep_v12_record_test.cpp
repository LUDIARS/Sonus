// Independent tests, protocol 1.2 (WP-10, indep_v12): the record Output and the replay
// (livelink-protocol.md §7 「並び」「開始時の状態」, §9.4, §9.5, §9.7; CONTRACTS.md D-239; FINAL F5, S13).
//
// Recordings are taken from the runtime's record ring (no server: deterministic) while the game renders
// block by block; replays run on a fresh fixture with the bank loaded before the replay starts.
// "From creation": the recording is requested before the first block (the bank is loaded inside it).
// "Mid-run": the bank is loaded and the inputs are set before the recording starts (no voice alive then),
// so that ReproducesRecordedRun() can be true (§7 D-175: from-creation recordings that load a bank carry
// BankMap records after the start, kReplayBankChanges, which breaks it whatever 1.2 does).
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "indep_v12_common.hpp"

namespace {

using namespace v12;

struct Scene {
  std::uint32_t mode = SND_OUTPUT_PROFILE_AUTO;
  std::uint32_t capacity = 16;
  std::uint32_t device = SND_DEVICE_KIND_UNKNOWN;  // UNKNOWN, HEADPHONES, BUILTIN_SPEAKER
  bool midRun = false;
  bool offset = false;          // a player latency offset of 0.1 s
  float transitionMs = 40.0f;
  std::uint32_t recordAfter = 0;  // mid-run: blocks after the inputs before recording (0: after the transition)
  std::uint32_t blocks = 48;      // recorded blocks after the scene starts playing
};

struct Recorded {
  snd_config cfg{};
  std::vector<std::uint8_t> bytes;
  std::vector<float> all;                          // every block the recorded run rendered
  std::vector<snd_output_profile_state> states;    // after each block (index = block number)
  std::uint32_t blockSamples = 0, blockFrames = 0;
  ll::RecordBegin begin{};
  std::uint64_t lastBlock = 0;
};

void StepRec(Fixture& f, Recorded& r) {
  f.Step();
  r.states.push_back(State(f));
  Drain(f, r.bytes);
}

void SetInputs(Fixture& f, const Scene& s) {
  if (s.mode == SND_OUTPUT_PROFILE_MANUAL) SND_CHECK_EQ(f.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0), SND_OK);
  if (s.device == SND_DEVICE_KIND_HEADPHONES) SND_CHECK_EQ(Headphones(f), SND_OK);
  if (s.device == SND_DEVICE_KIND_BUILTIN_SPEAKER) SND_CHECK_EQ(Speaker(f), SND_OK);
  if (s.offset) SND_CHECK_EQ(f.sys->SetOutputLatencyOffset(0.1), SND_OK);
}

Recorded Record(const Scene& s) {
  Recorded r;
  r.cfg = Cfg(s.mode, s.capacity, SND_BINAURAL_QUALITY_PINNA, s.transitionMs);
  Fixture f(Hooks::Live, r.cfg);
  r.blockFrames = f.sys->BlockFrames();
  r.blockSamples = r.blockFrames * f.sys->OutputChannels();
  if (!s.midRun) {  // no command before the recording starts (FromCreation)
    f.rt->RequestRecording(true);
    for (int i = 0; i < 400 && !f.rt->Recording(); ++i) StepRec(f, r);
  }
  f.fs.AddFile("a.sndb", V12Bank());
  const snd_bank_handle h = f.sys->LoadBankAsync("a.sndb");
  for (int i = 0; i < 400 && f.sys->GetBankState(h) != SND_BANK_STATE_LOADED; ++i) StepRec(f, r);
  SND_CHECK_EQ(f.sys->GetBankState(h), SND_BANK_STATE_LOADED);
  StepRec(f, r);
  SetInputs(f, s);
  if (s.midRun) {
    if (s.recordAfter == 0u) {
      StepRec(f, r);
      for (int i = 0; i < 4000 && Has(r.states.back(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING); ++i) StepRec(f, r);
      StepRec(f, r);
    } else {
      for (std::uint32_t i = 0; i < s.recordAfter; ++i) StepRec(f, r);
    }
    f.rt->RequestRecording(true);
    for (int i = 0; i < 400 && !f.rt->Recording(); ++i) StepRec(f, r);
  }
  PlayScene(f);
  for (std::uint32_t i = 0; i < s.blocks; ++i) StepRec(f, r);
  // A last command, so that the recording's last arena (Replayer::Blocks() ends with it) is the last block.
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  f.sys->SetListener(0, &l);
  StepRec(f, r);
  f.rt->RequestRecording(false);
  for (int i = 0; i < 400 && f.rt->Recording(); ++i) StepRec(f, r);
  StepRec(f, r);
  r.all = f.all;
  ll::RecordReader rr(r.bytes.data(), r.bytes.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
    if (ll::IsKind(it, ll::kRecordBegin)) r.begin = it.begin;
    if (it.kind == ll::RecordKind::Arena) r.lastBlock = it.arena.appliedBlock;
  }
  SND_CHECK_MSG(rr.Error() == ll::RecordError::None, "reader: %s", ll::RecordErrorName(rr.Error()));
  return r;
}

const char* ModeName(std::uint32_t m) { return m == 0 ? "AUTO" : m == 1 ? "MANUAL" : "OFF"; }
const char* DevName(std::uint32_t d) { return d == 0 ? "unknown" : d == SND_DEVICE_KIND_HEADPHONES ? "headphones" : "speaker"; }

// Recorded block b is replay block leadBlocks + (b - firstBlock).
struct Compare {
  std::uint32_t audioDiffBlocks = 0, stateDiffBlocks = 0, blocks = 0;
  std::int64_t firstAudioDiff = -1, lastAudioDiff = -1;
};
Compare CompareRun(const Recorded& rec, const ReplayRun& rp, bool exceptSwitchFields) {
  Compare c;
  const std::uint64_t first = rp.info.firstBlock, last = rp.info.lastBlock;
  for (std::uint64_t b = first; b <= last; ++b) {
    const std::uint64_t j = rp.info.leadBlocks + (b - first);
    if ((b + 1u) * rec.blockSamples > rec.all.size() || (j + 1u) * rec.blockSamples > rp.audio.size() ||
        b >= rec.states.size() || j >= rp.states.size())
      break;
    ++c.blocks;
    if (std::memcmp(rec.all.data() + b * rec.blockSamples, rp.audio.data() + j * rec.blockSamples,
                    rec.blockSamples * sizeof(float)) != 0) {
      ++c.audioDiffBlocks;
      if (c.firstAudioDiff < 0) c.firstAudioDiff = static_cast<std::int64_t>(b - first);
      c.lastAudioDiff = static_cast<std::int64_t>(b - first);
    }
    const bool same = exceptSwitchFields ? SameStateButSwitch(rec.states[b], rp.states[j])
                                         : SameState(rec.states[b], rp.states[j]);
    if (!same) ++c.stateDiffBlocks;
  }
  return c;
}

// The Output record of a recording against the scene (§9.4: create-time values; the inputs at the start).
void CheckOutputRecord(const Recorded& rec, const Scene& s) {
  bool found = false;
  const ll::RecordOutput o = OutputOf(rec.bytes, &found);
  SND_REQUIRE(found);
  SND_CHECK_EQ(o.kind, ll::kRecordOutput);
  SND_CHECK_EQ(o.configMode, s.mode);
  SND_CHECK_EQ(o.maxBinauralVoices, s.capacity);
  SND_CHECK_EQ(o.binauralQuality, SND_BINAURAL_QUALITY_PINNA);
  SND_CHECK_EQ(o.transitionMs, s.transitionMs);
  SND_CHECK(ll::CheckRecordOutput(o));
  if (!s.midRun) {  // at creation: the config's mode, no choice, no device, no offset
    SND_CHECK_EQ(o.modeWord, cmd::OutputModeReserved(s.mode, 0, 0));
    SND_CHECK_EQ(o.manualProfile, 0u);
    SND_CHECK_EQ(o.device, 0u);
    SND_CHECK_EQ(o.playerOffsetSeconds, 0.0);
    return;
  }
  // Mid-run (§9.4: "手動の選択があればいつも Select を持ち、無ければ OutputModeReserved(モード, 0, 0) ちょうど").
  const std::uint32_t mode = s.mode;
  const std::uint32_t word = s.mode == SND_OUTPUT_PROFILE_MANUAL
                                 ? cmd::OutputModeReserved(mode, SND_DEVICE_KIND_BUILTIN_SPEAKER, cmd::kOutputModeFlagSelect)
                                 : cmd::OutputModeReserved(mode, 0, 0);
  SND_CHECK_EQ(o.modeWord, word);
  SND_CHECK_EQ(o.manualProfile, 0u);
  std::uint32_t dev = 0;
  if (s.device == SND_DEVICE_KIND_HEADPHONES)
    dev = cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2);
  if (s.device == SND_DEVICE_KIND_BUILTIN_SPEAKER)
    dev = cmd::PackOutputDevice(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2);
  SND_CHECK_EQ(o.device, dev);
  SND_CHECK_EQ(o.playerOffsetSeconds, s.offset ? 0.1 : 0.0);
}

bool DefaultInputs(const ll::RecordOutput& o) {
  return o.modeWord == cmd::OutputModeReserved(o.configMode, 0, 0) && o.manualProfile == 0u && o.device == 0u &&
         o.playerOffsetSeconds == 0.0;
}

void RunScene(const Scene& s) {
  const Recorded rec = Record(s);
  SND_REQUIRE(!rec.bytes.empty());
  CheckOutputRecord(rec, s);
  SND_CHECK_EQ(rec.begin.origin, static_cast<std::uint16_t>(s.midRun ? ll::RecordOrigin::MidRun : ll::RecordOrigin::FromCreation));
  const snd_config host = HostConfig(rec.bytes);
  const ReplayRun rp = ReplayWith(rec.bytes, host);
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK(rp.finished);
  SND_CHECK(rp.info.haveOutput);
  SND_CHECK_EQ(rp.info.conditions & ll::kReplayOutputConfig, 0u);
  const ll::RecordOutput o = rp.info.output;
  // leadBlocks (§9.5): from creation as before (0, no start state); mid-run with non-default inputs
  // max(1.1 value, 1 + ceil(shortFadeFrames / block)); with default inputs as before.
  const std::uint32_t lead = (s.midRun && !DefaultInputs(o)) ? SnapLead(host, rec.blockFrames) : 0u;
  SND_CHECK_MSG(rp.info.leadBlocks == lead, "leadBlocks %u, expected %u", rp.info.leadBlocks, lead);
  if (s.midRun) {
    SND_CHECK_MSG(rp.reproduces, "mid-run scene: ReproducesRecordedRun false, conditions 0x%x", rp.info.conditions);
    SND_CHECK(rp.bitExact);
  } else {
    SND_CHECK(!rp.reproduces);  // the bank was registered inside the recording
    SND_CHECK((rp.info.conditions & ll::kReplayBankChanges) != 0u);
  }
  const Compare c = CompareRun(rec, rp, s.midRun);
  // Every recorded block is compared: the loop did not stop early, and the range ends with the closing command.
  const std::uint64_t range = rp.info.lastBlock - rp.info.firstBlock + 1u;
  std::printf("  compared %u of %llu recorded blocks (first %llu last %llu, lead %u)\n", c.blocks,
              static_cast<unsigned long long>(range), static_cast<unsigned long long>(rp.info.firstBlock),
              static_cast<unsigned long long>(rp.info.lastBlock), rp.info.leadBlocks);
  SND_CHECK_EQ(static_cast<std::uint64_t>(c.blocks), range);
  SND_CHECK_EQ(rp.info.lastBlock, rec.lastBlock);
  SND_CHECK(c.blocks >= s.blocks);
  SND_CHECK_MSG(c.audioDiffBlocks == 0u, "audio differs in %u of %u blocks (first %lld)", c.audioDiffBlocks, c.blocks,
                static_cast<long long>(c.firstAudioDiff));
  SND_CHECK_MSG(c.stateDiffBlocks == 0u, "state differs in %u of %u blocks", c.stateDiffBlocks, c.blocks);
  if (s.midRun && c.blocks > 0u) {
    // §9.5: the replay's switch is the snapped one. Derivation: the recorded run switched at most once before the
    // recording (asserted: test assumption); if it did, the replay's start state switches once with shortFadeFrames:
    // change_count 1, transition_seconds = shortFadeFrames / rate; if it did not, the replay does not switch either
    // and both fields equal the recorded ones. No switch happens during the recording in these scenes.
    const snd_output_profile_state& rs = rec.states[rp.info.firstBlock];
    const snd_output_profile_state& ps = rp.states[rp.info.leadBlocks];
    SND_REQUIRE_EQ(rs.change_count <= 1u, true);
    if (rs.change_count == 1u) {
      SND_CHECK_EQ(ps.change_count, 1u);
      SND_CHECK_NEAR(ps.transition_seconds, double(ShortFadeFrames(host)) / double(host.sample_rate), 1e-6);
    } else {
      SND_CHECK_EQ(ps.change_count, 0u);
      SND_CHECK_EQ(ps.transition_seconds, rs.transition_seconds);
    }
    SND_CHECK(!Has(ps, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));  // ended before the first recorded block
    const std::uint64_t last = rp.info.leadBlocks + (rp.info.lastBlock - rp.info.firstBlock);
    if (last < rp.states.size()) SND_CHECK_EQ(rp.states[last].change_count, ps.change_count);
  }
}

}  // namespace

// The determinism matrix of the brief: mode {AUTO, MANUAL, OFF} x capacity {0, 16} x device {unknown, headphones,
// built-in speaker}, from creation and mid-run; the replay host builds its config with ApplyRecordedOutputConfig.
SND_TEST(IndepV12Record, DeterminismMatrix) {
  for (bool midRun : {false, true})
    for (std::uint32_t mode : {SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_MANUAL, SND_OUTPUT_PROFILE_OFF})
      for (std::uint32_t cap : {0u, 16u})
        for (std::uint32_t dev : {SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER}) {
          Scene s;
          s.mode = mode;
          s.capacity = cap;
          s.device = dev;
          s.midRun = midRun;
          s.offset = midRun && dev == SND_DEVICE_KIND_HEADPHONES;
          std::printf("scene %s %s cap %u %s%s\n", midRun ? "mid-run" : "from creation", ModeName(mode), cap,
                      DevName(dev), s.offset ? " +offset" : "");
          RunScene(s);
        }
}

// §9.5 / D-239: a replay with the host's defaults instead of the recorded config sets kReplayOutputConfig,
// ReproducesRecordedRun() is false, two such replays still agree, and the sound differs from the recorded run (the
// failure the record exists to prevent: mode OFF + headphones replayed as AUTO is binaural; capacity 0 replayed
// with 16 is binaural). With the helper the flag is clear and the sound matches.
SND_TEST(IndepV12Record, HostDefaultsAreReported) {
  struct Case {
    std::uint32_t mode, cap;
    bool midRun;
  };
  for (const Case& k : {Case{SND_OUTPUT_PROFILE_OFF, 16, false}, Case{SND_OUTPUT_PROFILE_AUTO, 0, true}}) {
    Scene s;
    s.mode = k.mode;
    s.capacity = k.cap;
    s.device = SND_DEVICE_KIND_HEADPHONES;
    s.midRun = k.midRun;
    const Recorded rec = Record(s);
    const snd_config plain = HostConfig(rec.bytes, false);
    SND_CHECK_EQ(plain.output_profile_mode, SND_OUTPUT_PROFILE_AUTO);  // snd_config_init's default
    const ReplayRun a = ReplayWith(rec.bytes, plain), b = ReplayWith(rec.bytes, plain);
    SND_REQUIRE_EQ(a.created, SND_OK);
    SND_CHECK((a.info.conditions & ll::kReplayOutputConfig) != 0u);
    SND_CHECK(!a.reproduces);
    if (k.midRun) SND_CHECK(a.bitExact);  // kReplayOutputConfig is not in kReplayBreaksBitExact
    SND_CHECK(a.audio == b.audio);
    const Compare bad = CompareRun(rec, a, k.midRun);
    std::printf("mode %u cap %u: compared %u recorded blocks with the host defaults\n", k.mode, k.cap, bad.blocks);
    SND_CHECK_EQ(static_cast<std::uint64_t>(bad.blocks), a.info.lastBlock - a.info.firstBlock + 1u);
    SND_CHECK_MSG(bad.audioDiffBlocks > 0u, "mode %u cap %u: the replay with the host defaults sounded the same",
                  k.mode, k.cap);
    const ReplayRun good = ReplayWith(rec.bytes, HostConfig(rec.bytes, true));
    SND_CHECK_EQ(good.info.conditions & ll::kReplayOutputConfig, 0u);
    const Compare ok = CompareRun(rec, good, k.midRun);
    SND_CHECK_EQ(ok.audioDiffBlocks, 0u);
    SND_CHECK_EQ(static_cast<std::uint64_t>(ok.blocks), good.info.lastBlock - good.info.firstBlock + 1u);
    SND_CHECK(ok.blocks >= s.blocks);
    // Only one of the four differing is enough for the flag.
    snd_config one = HostConfig(rec.bytes, true);
    one.output_profile_transition_ms += 1.0f;
    const ReplayRun c = ReplayWith(rec.bytes, one);
    SND_CHECK((c.info.conditions & ll::kReplayOutputConfig) != 0u);
    one = HostConfig(rec.bytes, true);
    one.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
    SND_CHECK((ReplayWith(rec.bytes, one).info.conditions & ll::kReplayOutputConfig) != 0u);
  }
}

// replayer.hpp / §9.5: ApplyRecordedOutputConfig copies the four values (non-null) or sets OFF / 0 (null) and
// leaves every other field as it was.
//
// Every byte of snd_config is compared, padding included, so that a field added later is covered too. The object
// lives in a byte buffer whose bytes all have a defined value: the padding bytes of a snd_config returned by value
// have none, and two copies of them may differ (clang -O3 did that). Three starts: a config as the hosts make it, and
// two byte patterns that are each other's complement (a write of any value differs from at least one of them).
namespace {

using ConfigBytes = std::array<unsigned char, sizeof(snd_config)>;

// Each byte read once and stored through volatile: the result holds one definite value per byte.
ConfigBytes BytesOf(const snd_config& c) {
  ConfigBytes out{};
  const auto* from = reinterpret_cast<const unsigned char*>(&c);
  for (std::size_t i = 0; i < out.size(); ++i) {
    volatile unsigned char fixed = from[i];
    out[i] = fixed;
  }
  return out;
}
template <class T>
void PutField(ConfigBytes& b, std::size_t offset, const T& value) {
  std::memcpy(b.data() + offset, &value, sizeof(value));
}
ConfigBytes Applied(const ConfigBytes& base, const ll::RecordOutput* output) {
  alignas(snd_config) unsigned char object[sizeof(snd_config)];
  std::memcpy(object, base.data(), sizeof(object));
  ll::ApplyRecordedOutputConfig(output, reinterpret_cast<snd_config*>(object));
  ConfigBytes out;
  std::memcpy(out.data(), object, sizeof(object));
  return out;
}
void CheckSameBytes(const ConfigBytes& got, const ConfigBytes& want, const char* what) {
  for (std::size_t i = 0; i < got.size(); ++i) {
    if (got[i] != want[i]) {
      SND_CHECK_MSG(false, "%s: byte %zu of snd_config is %02x, expected %02x", what, i, got[i], want[i]);
      return;
    }
  }
}

}  // namespace

SND_TEST(IndepV12Record, ApplyRecordedOutputConfigTouchesOnlyItsFields) {
  snd_config host = lltest::Config();
  host.binaural_quality = SND_BINAURAL_QUALITY_PINNA;
  host.output_profile_transition_ms = 123.0f;
  ConfigBytes bases[3] = {BytesOf(host), {}, {}};
  for (std::size_t i = 0; i < sizeof(snd_config); ++i) {
    bases[1][i] = static_cast<unsigned char>(i * 37u + 1u);
    bases[2][i] = static_cast<unsigned char>(~bases[1][i]);
  }
  ll::RecordOutput o{};
  o.kind = ll::kRecordOutput;
  o.configMode = SND_OUTPUT_PROFILE_MANUAL;
  o.maxBinauralVoices = 65535;
  o.binauralQuality = SND_BINAURAL_QUALITY_BASIC;
  o.transitionMs = 10000.0f;
  for (const ConfigBytes& base : bases) {
    ConfigBytes expect = base;
    PutField(expect, offsetof(snd_config, output_profile_mode), snd_output_profile_mode{SND_OUTPUT_PROFILE_OFF});
    PutField(expect, offsetof(snd_config, max_binaural_voices), std::uint32_t{0});
    CheckSameBytes(Applied(base, nullptr), expect, "without an Output record");
    expect = base;
    PutField(expect, offsetof(snd_config, output_profile_mode), snd_output_profile_mode{SND_OUTPUT_PROFILE_MANUAL});
    PutField(expect, offsetof(snd_config, max_binaural_voices), std::uint32_t{65535});
    PutField(expect, offsetof(snd_config, binaural_quality), snd_binaural_quality{SND_BINAURAL_QUALITY_BASIC});
    PutField(expect, offsetof(snd_config, output_profile_transition_ms), 10000.0f);
    CheckSameBytes(Applied(base, &o), expect, "with an Output record");
  }
}

// §9.5 limit: a recording started in the middle of a profile transition. The replay snaps to the target before the
// first recorded block, the recorded run was still fading: the blocks that differ are measured and reported; from
// the end of the recorded transition on, sound and state agree. The start counts as lost state (see below).
SND_TEST(IndepV12Record, RecordingStartedInsideATransition) {
  Scene s;
  s.device = SND_DEVICE_KIND_HEADPHONES;
  s.midRun = true;
  s.transitionMs = 400.0f;  // 75 blocks of 256 at 48 kHz
  s.recordAfter = 10;
  s.blocks = 120;
  const Recorded rec = Record(s);
  const ReplayRun rp = ReplayWith(rec.bytes, HostConfig(rec.bytes));
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_REQUIRE(Has(rec.states[rp.info.firstBlock], SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
  std::uint64_t endOfTransition = rp.info.firstBlock;
  while (endOfTransition < rec.states.size() && Has(rec.states[endOfTransition], SND_OUTPUT_PROFILE_FLAG_TRANSITIONING))
    ++endOfTransition;
  const Compare c = CompareRun(rec, rp, true);
  std::printf("recording started %u blocks into a 400 ms transition: %u of %u recorded blocks differ in sound "
              "(recorded blocks %lld..%lld), %u differ in state; the recorded transition ended %llu blocks after the "
              "first recorded block\n",
              s.recordAfter, c.audioDiffBlocks, c.blocks, static_cast<long long>(c.firstAudioDiff),
              static_cast<long long>(c.lastAudioDiff), c.stateDiffBlocks,
              static_cast<unsigned long long>(endOfTransition - rp.info.firstBlock));
  SND_CHECK(c.audioDiffBlocks > 0u);  // the documented limit is real
  SND_CHECK_EQ(static_cast<std::uint64_t>(c.blocks), rp.info.lastBlock - rp.info.firstBlock + 1u);
  SND_CHECK(c.blocks >= s.blocks);
  // §9.5 限界 / §7 述語 (D-239, after the review): the switch running at the start is counted as lost state, so
  // ReproducesRecordedRun() is false; two replays still agree (BitExactExpected() true). The recording starts clearly
  // inside the transition (TRANSITIONING in the block before the first recorded one and in that one).
  SND_REQUIRE(rp.info.firstBlock >= 1u);
  SND_REQUIRE(Has(rec.states[rp.info.firstBlock - 1u], SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
  SND_CHECK(rec.begin.lostState >= 1u);
  SND_CHECK(rp.info.lostState >= 1u);
  SND_CHECK((rp.info.conditions & ll::kReplayStateLost) != 0u);
  SND_CHECK(!rp.reproduces);
  SND_CHECK(rp.bitExact);
  const ReplayRun again = ReplayWith(rec.bytes, HostConfig(rec.bytes));
  SND_CHECK(again.audio == rp.audio);
  SND_CHECK_MSG(c.lastAudioDiff < static_cast<std::int64_t>(endOfTransition - rp.info.firstBlock) + 2,
                "sound still differs %lld blocks in, after the transition ended at %llu",
                static_cast<long long>(c.lastAudioDiff),
                static_cast<unsigned long long>(endOfTransition - rp.info.firstBlock));
}

namespace {

// A mid-run recording with headphones and an offset (non-default inputs), and its record index.
struct Base {
  Recorded rec;
  std::vector<Rec> idx;
  Base(std::uint32_t mode = SND_OUTPUT_PROFILE_AUTO, std::uint32_t cap = 16, std::uint32_t dev = SND_DEVICE_KIND_HEADPHONES) {
    Scene s;
    s.mode = mode;
    s.capacity = cap;
    s.device = dev;
    s.midRun = true;
    s.offset = dev != SND_DEVICE_KIND_UNKNOWN;
    s.blocks = 24;
    rec = Record(s);
    Index(rec.bytes, &idx);
  }
  const Rec& Of(std::uint32_t kind, std::uint32_t nth = 0) const {
    static const Rec none{};
    const Rec* r = Find(idx, kind, nth);
    return r != nullptr ? *r : none;
  }
};
snd_result CreateResult(const std::vector<std::uint8_t>& bytes) {
  const snd_config cfg = HostConfig(bytes);
  ll::ReplayDesc d;
  d.config = &cfg;
  d.allocator = &snd::base::DefaultAllocator();
  d.record = bytes.data();
  d.bytes = bytes.size();
  ll::Replayer* rp = nullptr;
  const int r = ll::Replayer::Create(d, &rp);
  ll::Replayer::Destroy(rp);
  return static_cast<snd_result>(r);
}
ll::RecordError ReaderError(const std::vector<std::uint8_t>& bytes) {
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
  }
  return rr.Error();
}
std::vector<std::uint8_t> WithOutput(const Base& b, const ll::RecordOutput& o) {
  const Rec& r = b.Of(ll::kRecordOutput);
  std::vector<std::uint8_t> v = b.rec.bytes;
  std::memcpy(v.data() + r.offset, &o, sizeof(o));
  return v;
}

}  // namespace

// §7 「並び」: Lod, BankMap, Begin, Output (exactly one), then Cell / Override, then arenas.
SND_TEST(IndepV12Record, OrderOfTheStartRecords) {
  for (bool midRun : {false, true}) {
    Scene s;
    s.midRun = midRun;
    s.device = SND_DEVICE_KIND_HEADPHONES;
    s.blocks = 8;
    const Recorded rec = Record(s);
    std::vector<Rec> idx;
    SND_REQUIRE(Index(rec.bytes, &idx));
    SND_REQUIRE(idx.size() > 3u);
    SND_CHECK_EQ(idx[0].kind, static_cast<std::uint32_t>(ll::RecordKind::Lod));
    std::size_t i = 1;
    while (i < idx.size() && idx[i].kind == static_cast<std::uint32_t>(ll::RecordKind::BankMap)) ++i;
    SND_CHECK_EQ(i, midRun ? 2u : 1u);  // the bank is registered at the start only mid-run
    SND_REQUIRE(i + 1u < idx.size());
    SND_CHECK_EQ(idx[i].kind, ll::kRecordBegin);
    SND_CHECK_EQ(idx[i + 1u].kind, ll::kRecordOutput);
    SND_CHECK_EQ(idx[i + 1u].bytes, 40u);
    std::uint32_t outputs = 0;
    for (const Rec& r : idx) outputs += r.kind == ll::kRecordOutput ? 1u : 0u;
    SND_CHECK_EQ(outputs, 1u);
  }
}

// §9.4 field table: each bound accepted, one beyond refused by the reader (BadSections) and by the replay
// (SND_ERR_CORRUPT); CheckRecordOutput says the same.
SND_TEST(IndepV12Record, OutputFieldBounds) {
  const Base b;
  bool found = false;
  const ll::RecordOutput good = OutputOf(b.rec.bytes, &found);
  SND_REQUIRE(found);
  SND_REQUIRE(ll::CheckRecordOutput(good));
  struct Case {
    const char* what;
    void (*edit)(ll::RecordOutput&);
    bool ok;
  };
  const std::uint32_t sel = cmd::kOutputModeFlagSelect, neu = cmd::kOutputModeFlagNeutral;
  static std::uint32_t sSel, sNeu;
  sSel = sel;
  sNeu = neu;
  const Case cases[] = {
      {"configMode 2", [](ll::RecordOutput& o) { o.configMode = 2; }, true},
      {"configMode 3", [](ll::RecordOutput& o) { o.configMode = 3; }, false},
      {"voices 65535", [](ll::RecordOutput& o) { o.maxBinauralVoices = 65535; }, true},
      {"voices 65536", [](ll::RecordOutput& o) { o.maxBinauralVoices = 65536; }, false},
      {"quality 1", [](ll::RecordOutput& o) { o.binauralQuality = 1; }, true},
      {"quality 2", [](ll::RecordOutput& o) { o.binauralQuality = 2; }, false},
      {"transition 0", [](ll::RecordOutput& o) { o.transitionMs = 0.0f; }, true},
      {"transition 10000", [](ll::RecordOutput& o) { o.transitionMs = 10000.0f; }, true},
      {"transition 10000.001", [](ll::RecordOutput& o) { o.transitionMs = 10000.001f; }, false},
      {"transition -1", [](ll::RecordOutput& o) { o.transitionMs = -1.0f; }, false},
      {"transition NaN", [](ll::RecordOutput& o) { o.transitionMs = std::nanf(""); }, false},
      {"transition inf", [](ll::RecordOutput& o) { o.transitionMs = HUGE_VALF; }, false},
      {"mode word variant 2", [](ll::RecordOutput& o) { o.modeWord = (o.modeWord & ~0xFFu) | 2u; }, false},
      {"mode word plain AUTO", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(0, 0, 0); o.manualProfile = 0; }, true},
      {"mode word OFF", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(2, 0, 0); o.manualProfile = 0; }, true},
      {"mode word mode 3", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(3, 0, 0); o.manualProfile = 0; }, false},
      {"select kind 31", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 31, sSel); o.manualProfile = 0; }, true},
      {"select kind 32", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 32, sSel); o.manualProfile = 0; }, false},
      {"select profile only", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(0, 0, sSel); o.manualProfile = 0xABCDu; }, true},
      {"select nothing", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, sSel); o.manualProfile = 0; }, false},
      {"select | neutral", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, sSel | sNeu); o.manualProfile = 0; }, true},
      {"select | neutral with kind", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 4, sSel | sNeu); o.manualProfile = 0; }, false},
      {"select | neutral with profile", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, sSel | sNeu); o.manualProfile = 7; }, false},
      {"neutral alone", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, sNeu); o.manualProfile = 0; }, false},
      {"freeze", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, sSel | cmd::kOutputModeFlagFreeze); o.manualProfile = 0; }, false},
      {"snap", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 4, sSel | cmd::kOutputModeFlagSnap); o.manualProfile = 0; }, false},
      {"no flags with kind", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 4, 0); o.manualProfile = 0; }, false},
      {"no flags with profile", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, 0); o.manualProfile = 9; }, false},
      {"device max", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(31, 31, 6, 255); }, true},
      {"device kind 32", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(32, 0, 0, 0); }, false},
      {"device transport 32", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(0, 32, 0, 0); }, false},
      {"device layout 7", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(0, 0, 7, 0); }, false},
      {"offset 1", [](ll::RecordOutput& o) { o.playerOffsetSeconds = 1.0; }, true},
      {"offset -1", [](ll::RecordOutput& o) { o.playerOffsetSeconds = -1.0; }, true},
      {"offset 1+ulp", [](ll::RecordOutput& o) { o.playerOffsetSeconds = std::nextafter(1.0, 2.0); }, false},
      {"offset -1-ulp", [](ll::RecordOutput& o) { o.playerOffsetSeconds = std::nextafter(-1.0, -2.0); }, false},
      {"offset NaN", [](ll::RecordOutput& o) { o.playerOffsetSeconds = std::nan(""); }, false},
  };
  for (const Case& c : cases) {
    ll::RecordOutput o = good;
    c.edit(o);
    SND_CHECK_MSG(ll::CheckRecordOutput(o) == c.ok, "CheckRecordOutput: %s", c.what);
    const std::vector<std::uint8_t> v = WithOutput(b, o);
    const ll::RecordError e = ReaderError(v);
    SND_CHECK_MSG((e == ll::RecordError::None) == c.ok, "reader: %s -> %s", c.what, ll::RecordErrorName(e));
    if (!c.ok) SND_CHECK_MSG(e == ll::RecordError::BadSections, "reader: %s -> %s", c.what, ll::RecordErrorName(e));
    const snd_result r = CreateResult(v);
    SND_CHECK_MSG((r == SND_OK) == c.ok && (c.ok || r == SND_ERR_CORRUPT), "replay: %s -> %d", c.what, r);
  }
}

// §9.4: Output only once, after Begin, before the first arena; a duplicate, one before Begin, one after the first
// arena: SND_ERR_CORRUPT. A truncated Output: the reader stops (Truncated), the replay refuses.
SND_TEST(IndepV12Record, MisplacedDuplicatedOrTruncatedOutput) {
  const Base b;
  const Rec& out = b.Of(ll::kRecordOutput);
  const Rec& begin = b.Of(ll::kRecordBegin);
  const Rec& arena = b.Of(static_cast<std::uint32_t>(ll::RecordKind::Arena));
  SND_REQUIRE(out.bytes == 40u && begin.bytes == 16u && arena.bytes != 0u);
  const std::uint8_t* o = b.rec.bytes.data() + out.offset;
  SND_CHECK_EQ(CreateResult(b.rec.bytes), SND_OK);
  // duplicate right after it
  SND_CHECK_EQ(CreateResult(Insert(b.rec.bytes, out.offset + 40u, o, 40)), SND_ERR_CORRUPT);
  // before Begin (moved)
  {
    const std::vector<std::uint8_t> without = Without(b.rec.bytes, out);
    SND_CHECK_EQ(CreateResult(Insert(without, begin.offset, o, 40)), SND_ERR_CORRUPT);
  }
  // after the first arena (moved)
  {
    const std::vector<std::uint8_t> without = Without(b.rec.bytes, out);
    std::vector<Rec> idx;
    SND_REQUIRE(Index(without, &idx));
    const Rec* a = Find(idx, static_cast<std::uint32_t>(ll::RecordKind::Arena));
    SND_REQUIRE(a != nullptr);
    SND_CHECK_EQ(CreateResult(Insert(without, a->offset + a->bytes, o, 40)), SND_ERR_CORRUPT);
    // and at the very end
    SND_CHECK_EQ(CreateResult(Insert(without, without.size(), o, 40)), SND_ERR_CORRUPT);
  }
  // truncated: the stream ends inside the Output record
  for (std::uint64_t keep : {8u, 24u, 32u, 39u}) {
    const std::vector<std::uint8_t> cut(b.rec.bytes.begin(), b.rec.bytes.begin() + static_cast<std::ptrdiff_t>(out.offset + keep));
    SND_CHECK_MSG(ReaderError(cut) == ll::RecordError::Truncated, "keep %llu: %s", static_cast<unsigned long long>(keep),
                  ll::RecordErrorName(ReaderError(cut)));
    SND_CHECK_EQ(CreateResult(cut), SND_ERR_CORRUPT);
  }
}

// §9.7: a recording made before 1.2 (no Output; hand-stripped from one made with what such a runtime had: mode
// OFF, no binaural) reads and replays as before: ApplyRecordedOutputConfig(nullptr) gives OFF / 0, no
// kReplayOutputConfig, and the replay renders the recorded run bit for bit (and the same as with the record).
SND_TEST(IndepV12Record, RecordingWithoutOutputReplaysAsBefore) {
  const Base b(SND_OUTPUT_PROFILE_OFF, 0, SND_DEVICE_KIND_UNKNOWN);
  const std::vector<std::uint8_t> old = Without(b.rec.bytes, b.Of(ll::kRecordOutput));
  SND_REQUIRE_EQ(ReaderError(old), ll::RecordError::None);
  const snd_config cfg = HostConfig(old);  // finds no Output -> the null helper
  SND_CHECK_EQ(cfg.output_profile_mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(cfg.max_binaural_voices, 0u);
  const ReplayRun a = ReplayWith(old, cfg);
  SND_REQUIRE_EQ(a.created, SND_OK);
  SND_CHECK(!a.info.haveOutput);
  SND_CHECK_EQ(a.info.conditions & ll::kReplayOutputConfig, 0u);
  SND_CHECK(a.reproduces);
  const Compare c = CompareRun(b.rec, a, false);
  SND_CHECK(c.blocks > 0u);
  std::printf("compared %u recorded blocks without the Output record\n", c.blocks);
  SND_CHECK_EQ(static_cast<std::uint64_t>(c.blocks), a.info.lastBlock - a.info.firstBlock + 1u);
  SND_CHECK(c.blocks >= 24u);  // Base: 24 played blocks
  SND_CHECK_EQ(c.audioDiffBlocks, 0u);
  SND_CHECK_EQ(c.stateDiffBlocks, 0u);
  const ReplayRun withRecord = ReplayWith(b.rec.bytes, HostConfig(b.rec.bytes));
  SND_CHECK_EQ(withRecord.info.leadBlocks, a.info.leadBlocks);  // default inputs: nothing added
  SND_CHECK(withRecord.audio == a.audio);
  // A recording without Output whose host config is AUTO / 16 (no helper): no condition is raised either (the
  // record is what makes a difference detectable).
  const ReplayRun plain = ReplayWith(old, HostConfig(old, false));
  SND_CHECK_EQ(plain.info.conditions & ll::kReplayOutputConfig, 0u);
}

// §7 1.1 rule + §9.2 "同時に 1 つ … 開始時の状態の記録も同じ": a start state with two OutputDevice overrides is
// replayed in order (the later wins); an override kind beyond OutputDevice is SND_ERR_CORRUPT (as for 1.1 kinds).
SND_TEST(IndepV12Record, StartStateWithTwoDeviceOverrides) {
  const Base b(SND_OUTPUT_PROFILE_AUTO, 16, SND_DEVICE_KIND_UNKNOWN);
  const Rec& out = b.Of(ll::kRecordOutput);
  ll::RecordOverride hp{}, spk{};
  hp.kind = spk.kind = ll::kRecordOverride;
  hp.overrideKind = spk.overrideKind = static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice);
  hp.value = cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2);
  spk.value = cmd::PackOutputDevice(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2);
  std::uint8_t two[48];
  std::memcpy(two, &hp, 24);
  std::memcpy(two + 24, &spk, 24);
  const std::vector<std::uint8_t> v = Insert(b.rec.bytes, out.offset + out.bytes, two, sizeof(two));
  SND_REQUIRE_EQ(ReaderError(v), ll::RecordError::None);
  const snd_config host = HostConfig(v);
  const ReplayRun rp = ReplayWith(v, host);
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK_EQ(rp.info.startOverrides, 2u);
  // An OutputDevice override at the start makes the inputs non-default (§9.5): the snapped lead.
  SND_CHECK_EQ(rp.info.leadBlocks, SnapLead(host, b.rec.blockFrames));
  SND_REQUIRE(rp.states.size() > rp.info.leadBlocks);
  const snd_output_profile_state& s = rp.states[rp.info.leadBlocks];
  SND_CHECK(Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.profile, kSpk);
  SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
  // Kind 4: refused.
  ll::RecordOverride k4 = spk;
  k4.overrideKind = 4;
  SND_CHECK_EQ(CreateResult(Insert(b.rec.bytes, out.offset + out.bytes, &k4, 24)), SND_ERR_CORRUPT);
  // applyStartState = false: nothing of the start state is applied.
  const ReplayRun none = ReplayWith(v, host, false);
  SND_REQUIRE_EQ(none.created, SND_OK);
  SND_REQUIRE(none.states.size() > none.info.leadBlocks);
  const snd_output_profile_state& n = none.states[none.info.leadBlocks];
  SND_CHECK(!Has(n, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
  SND_CHECK_EQ(n.device_kind, SND_DEVICE_KIND_UNKNOWN);
}

// Mid-run with the inputs of the Base scene (headphones + 0.1 s offset): applyStartState = false applies none.
SND_TEST(IndepV12Record, NoStartStateMeansNoInputs) {
  const Base b;
  const snd_config host = HostConfig(b.rec.bytes);
  const ReplayRun with = ReplayWith(b.rec.bytes, host), without = ReplayWith(b.rec.bytes, host, false);
  SND_REQUIRE(with.states.size() > with.info.leadBlocks && without.states.size() > without.info.leadBlocks);
  const snd_output_profile_state& a = with.states[with.info.leadBlocks];
  const snd_output_profile_state& z = without.states[without.info.leadBlocks];
  SND_CHECK_EQ(a.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(a.profile, kHp);
  SND_CHECK_NEAR(a.latency_offset_seconds, 0.1 + 0.020, 1e-6);  // DEVICE_PLUS_OFFSET: row + player
  SND_CHECK_EQ(z.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK(z.profile != kHp);
}

// §9.7 command rules in a replay: variants 2..4 at their bounds are kept (and applied: the state shows them); an
// unknown variant is left out and counted (kReplaySkipped), not a refusal of the recording.
SND_TEST(IndepV12Record, RecordedVariantsAtAndBeyondTheirBounds) {
  const Base b(SND_OUTPUT_PROFILE_AUTO, 16, SND_DEVICE_KIND_UNKNOWN);
  const std::uint64_t at = b.rec.lastBlock + 1u;
  std::vector<std::uint8_t> cmds;
  PutCommand(cmds, cmd::CommandType::ApplySnapshot,
             cmd::ApplySnapshot{31u, 0.0f, 0.0f, cmd::OutputDeviceReserved(31, SND_SPEAKER_LAYOUT_OTHER, 255)});
  PutCommand(cmds, cmd::CommandType::ApplySnapshot,
             cmd::ApplySnapshot{SND_DEVICE_KIND_VIRTUAL, 0.0f, 0.0f,
                                cmd::OutputDeviceReserved(SND_DEVICE_TRANSPORT_VIRTUAL, SND_SPEAKER_LAYOUT_STEREO, 2)});
  PutCommand(cmds, cmd::CommandType::ApplySnapshot,
             cmd::ApplySnapshot{0u, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 31, cmd::kOutputModeFlagSelect)});
  PutCommand(cmds, cmd::CommandType::ApplySnapshot,
             cmd::ApplySnapshot{0u, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_AUTO, 0, 0)});
  PutCommand(cmds, cmd::CommandType::ApplySnapshot, cmd::LatencyOffsetCommand(-1.0));
  std::vector<std::uint8_t> v = b.rec.bytes;
  const std::vector<std::uint8_t> arena = ArenaRecord(0, at, cmds);
  v.insert(v.end(), arena.begin(), arena.end());
  SND_REQUIRE_EQ(ReaderError(v), ll::RecordError::None);
  ReplayRun rp = ReplayWith(v, HostConfig(v));
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK_EQ(rp.info.invalidCommands, 0u);
  SND_CHECK_EQ(rp.info.conditions & ll::kReplaySkipped, 0u);
  SND_REQUIRE(!rp.states.empty());
  const snd_output_profile_state& s = rp.states.back();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_VIRTUAL);
  SND_CHECK_EQ(s.profile, kForced);
  SND_CHECK_EQ(s.latency_offset_seconds, -1.0);  // Forced: policy DEVICE -> the player offset alone
  // Beyond: variant 5, and variant 4 at 1 + ulp.
  for (int k = 0; k < 2; ++k) {
    std::vector<std::uint8_t> c2;
    if (k == 0) PutCommand(c2, cmd::CommandType::ApplySnapshot, cmd::ApplySnapshot{0u, 0.0f, 0.0f, 5u});
    if (k == 1) PutCommand(c2, cmd::CommandType::ApplySnapshot, cmd::LatencyOffsetCommand(std::nextafter(1.0, 2.0)));
    std::vector<std::uint8_t> w = b.rec.bytes;
    const std::vector<std::uint8_t> a2 = ArenaRecord(0, at, c2);
    w.insert(w.end(), a2.begin(), a2.end());
    rp = ReplayWith(w, HostConfig(w));
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_CHECK_EQ(rp.info.invalidByType[static_cast<std::size_t>(cmd::CommandType::ApplySnapshot)], 1u);
    SND_CHECK((rp.info.conditions & ll::kReplaySkipped) != 0u);
    SND_CHECK(!rp.reproduces);
  }
}
