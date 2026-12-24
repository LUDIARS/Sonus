// Protocol 1.2 recordings (WP-10, D-239, seam S13): the record Output (the four create-time config
// values the output-profile selection depends on and the profile inputs at the start), its reader
// rules, the replay start state (three ApplySnapshot commands with Snap ahead of the start overrides,
// leadBlocks = 1 + ceil(shortFadeFrames / block)), kReplayOutputConfig, ApplyRecordedOutputConfig, and
// the bit identity of replays against the recorded run (audio and the profile state of every block).
//
// Expected values: the record layout (livelink_protocol.hpp), the record rules (livelink-protocol.md
// §9.4), the selection rules (headphones -> binaural, capacity 0 -> BINAURAL_FALLBACK), and the lead
// block formula with the config defaults: shortFadeFrames = round(5 ms x 48 kHz) = 240, block 256 ->
// 1 + ceil(240 / 256) = 2.
#include <bit>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <random>
#include <thread>

#include "livelink_v12_common.hpp"
#include "snd/platform/cpu.hpp"

using namespace v12;

namespace {

// --- a run whose blocks are all rendered here (audio and profile state per block) ----------------

struct Track {
  std::map<std::uint64_t, snd_output_profile_state> states;  // by block index
};
void StepT(Fixture& f, Track& t) {
  f.Step();
  t.states[f.sys->LastBlock().block] = StateOf(*f.sys);
}
template <class Pred>
bool UntilT(Fixture& f, Track& t, Pred&& pred, std::uint32_t maxBlocks = 4000) {
  for (std::uint32_t i = 0; i < maxBlocks; ++i) {
    if (pred()) return true;
    StepT(f, t);
  }
  return pred();
}
void LoadT(Fixture& f, Track& t, const std::vector<std::uint8_t>& bytes) {
  f.fs.AddFile("Live.sndb", bytes);
  const snd_bank_handle h = f.sys->LoadBankAsync("Live.sndb");
  SND_REQUIRE(UntilT(f, t, [&] { return f.sys->GetBankState(h) == SND_BANK_STATE_LOADED; }, 64));
}

struct Recorded {
  std::vector<std::uint8_t> bytes;
  std::vector<float> out;  // every block of the recorded run
  Track track;
  std::uint32_t blockSamples = 0;
};

// The scene recorded in every case: a listener, a 3D noise voice to the right and the 2D "Tone".
void Scene(Fixture& f) {
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 0}, 1.0f, 1u};
  SND_REQUIRE_EQ(f.sys->SetListener(0, &l), SND_OK);
  const snd_emitter_handle e = f.sys->CreateEmitter();
  SND_REQUIRE(e.value != 0u);
  const snd_vec3 pos{3.0f, 0.0f, 1.0f}, fwd{0, 0, 1}, vel{0, 0, 0};
  SND_REQUIRE_EQ(f.sys->SetTransform(e, &pos, &fwd, &vel), SND_OK);
  SND_REQUIRE(f.sys->Play(kNoise3d, e, nullptr).value != 0u);
  SND_REQUIRE(f.sys->Play(HashId("Tone"), snd_emitter_handle{0}, nullptr).value != 0u);
}

void SinkInto(ll::ServerDesc& sd, std::vector<std::uint8_t>* bytes) {
  sd.recordUser = bytes;
  sd.recordSink = [](void* u, const std::uint8_t* p, std::size_t n) noexcept {
    auto* v = static_cast<std::vector<std::uint8_t>*>(u);
    v->insert(v->end(), p, p + n);
  };
}

// From creation (Config.livelink.record_commands: the server records from its Start, before any
// command): idle blocks (the replay host loads its bank meanwhile), the bank, the device input
// (variant 2, as the api's report records it), the scene, then a second device.
void RecordFromCreation(const snd_config& cfg, const snd::core::profile::DeviceInput& device, Recorded* rec) {
  snd_config c = cfg;
  c.livelink.record_commands = 1;
  Fixture f(Hooks::Live, c);
  SND_REQUIRE_EQ(f.created, SND_OK);
  rec->blockSamples = f.sys->BlockFrames() * f.sys->OutputChannels();
  ll::ServerDesc sd;
  SinkInto(sd, &rec->bytes);
  SND_REQUIRE_EQ(f.StartServer(sd), SND_OK);
  SND_REQUIRE(UntilT(f, rec->track, [&] { return f.rt->Recording(); }));
  for (int i = 0; i < 24; ++i) StepT(f, rec->track);
  LoadT(f, rec->track, ProfileBank(false));
  SND_REQUIRE_EQ(f.sys->SetOutputDevice(device), SND_OK);
  Scene(f);
  for (int i = 0; i < 60; ++i) StepT(f, rec->track);
  SND_REQUIRE_EQ(f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN,
                                            SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  for (int i = 0; i < 60; ++i) StepT(f, rec->track);
  f.StopServer();  // the sink gets the rest
  rec->out = f.all;
}

struct Replayed {
  std::vector<float> out;           // the recorded blocks only
  std::vector<snd_output_profile_state> states;  // the recorded blocks only
  ll::ReplayInfo info{};
  bool reproduces = false, bitExact = false;
  snd_result created = SND_OK;
  std::uint32_t leadStateFlags = 0;  // TRANSITIONING seen in the lead blocks
};

// Replay with the host's config `cfg` (as the tool's ReplayConfigFor builds it); applyHelper: the
// recorded config through ApplyRecordedOutputConfig first.
// rows: the replay host loads the bank with the OPRF rows (a recording made with them).
// snapRows: the bank also has the snapshot and its rows (ProfileBank's snapRows).
void Replay(const Recorded& rec, snd_config cfg, bool applyHelper, Replayed* rp, bool applyStart = true,
            bool rows = false, bool snapRows = false) {
  {  // the four values the helper writes come from the recording (an Info() before Create needs a parse)
    ll::RecordReader rr(rec.bytes.data(), rec.bytes.size());
    ll::RecordItem it;
    const ll::RecordOutput* recorded = nullptr;
    ll::RecordOutput o{};
    while (rr.Next(&it)) {
      if (ll::IsKind(it, ll::kRecordOutput)) {
        o = it.output;
        recorded = &o;
      }
    }
    if (applyHelper) ll::ApplyRecordedOutputConfig(recorded, &cfg);
  }
  ll::ReplayDesc rd;
  rd.config = &cfg;
  rd.allocator = &snd::base::DefaultAllocator();
  rd.record = rec.bytes.data();
  rd.bytes = rec.bytes.size();
  rd.applyStartState = applyStart;
  ll::Replayer* r = nullptr;
  rp->created = static_cast<snd_result>(ll::Replayer::Create(rd, &r));
  if (rp->created != SND_OK) return;
  {
    Fixture f(Hooks::Replay, cfg, r);
    SND_REQUIRE_EQ(f.created, SND_OK);
    f.Load(snapRows ? ProfileBank(rows, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_INHERIT, SND_OUTPUT_STAGE_COMPACT_SPEAKER, 0u, true)
                    : ProfileBank(rows));
    const std::uint64_t lead = r->Info().leadBlocks;
    SND_REQUIRE(f.sys->LastBlock().block + 1u + lead <= r->Info().firstBlock);
    while (f.sys->LastBlock().block + 1u + lead < r->Info().firstBlock) f.Step();
    r->Start();
    for (std::uint64_t i = 0; i < r->Blocks(); ++i) {
      f.sys->RenderBlock(f.out.data());
      const snd_output_profile_state s = StateOf(*f.sys);
      if (i < lead) {
        rp->leadStateFlags |= s.flags;
        continue;
      }
      rp->out.insert(rp->out.end(), f.out.begin(), f.out.end());
      rp->states.push_back(s);
    }
    SND_CHECK(r->Finished());
    rp->info = r->Info();
    rp->reproduces = r->ReproducesRecordedRun();
    rp->bitExact = r->BitExactExpected();
  }
  ll::Replayer::Destroy(r);
}

// Samples of the replay that differ from the recorded run (recorded blocks only).
std::size_t AudioDifferences(const Recorded& rec, const Replayed& rp) {
  const std::size_t from = static_cast<std::size_t>(rp.info.firstBlock) * rec.blockSamples;
  const std::size_t n = static_cast<std::size_t>(rp.info.lastBlock - rp.info.firstBlock + 1u) * rec.blockSamples;
  if (rec.out.size() < from + n || rp.out.size() < n) return ~std::size_t{0};
  std::size_t diff = 0;
  for (std::size_t i = 0; i < n; ++i) diff += std::memcmp(&rec.out[from + i], &rp.out[i], sizeof(float)) != 0 ? 1u : 0u;
  return diff;
}

// Blocks whose profile state differs (every field; `ignoreChangeCount` / `ignoreTransition` leave
// change_count / transition_seconds out).
std::size_t StateDifferences(const Recorded& rec, const Replayed& rp, bool ignoreChangeCount = false,
                             bool ignoreTransition = false) {
  std::size_t diff = 0;
  for (std::size_t i = 0; i < rp.states.size(); ++i) {
    const auto at = rec.track.states.find(rp.info.firstBlock + i);
    if (at == rec.track.states.end()) return ~std::size_t{0};
    snd_output_profile_state a = at->second, b = rp.states[i];
    if (ignoreChangeCount) a.change_count = b.change_count = 0u;
    if (ignoreTransition) a.transition_seconds = b.transition_seconds = 0.0f;
    diff += SameState(a, b) ? 0u : 1u;
  }
  return diff;
}

// Record items of a recording, in order (kind and byte offset).
struct Item {
  std::uint32_t kind;
  std::size_t at, size;
};
std::vector<Item> Items(const std::vector<std::uint8_t>& bytes) {
  std::vector<Item> v;
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  std::size_t at = 0;
  while (rr.Next(&it)) {
    const std::size_t next = static_cast<std::size_t>(rr.Offset());
    v.push_back(Item{static_cast<std::uint32_t>(it.kind), at, next - at});
    at = next;
  }
  SND_CHECK(rr.Error() == ll::RecordError::None);
  return v;
}
const Item* Find(const std::vector<Item>& items, std::uint32_t kind) {
  for (const Item& i : items)
    if (i.kind == kind) return &i;
  return nullptr;
}

snd_config BaseConfig() { return Config(); }

// A recording from creation loads its bank inside the recording: the replay skips the BankRegister
// and reports the BankMap as a bank change (protocol 1.1 rules, livelink-protocol.md §7).
constexpr std::uint32_t kFromCreationConditions = ll::kReplaySkipped | ll::kReplayBankChanges;

}  // namespace

// --- the record -----------------------------------------------------------------------------------

SND_TEST(LivelinkV12Record, OutputFollowsBeginWithTheConfig) {
  snd_config cfg = BaseConfig();
  cfg.output_profile_mode = SND_OUTPUT_PROFILE_MANUAL;
  cfg.max_binaural_voices = 3;
  cfg.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  cfg.output_profile_transition_ms = 40.0f;
  Recorded rec;
  RecordFromCreation(cfg, Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), &rec);
  ll::RecordReader rr(rec.bytes.data(), rec.bytes.size());
  ll::RecordItem it;
  std::vector<std::uint32_t> kinds;
  ll::RecordOutput o{};
  while (rr.Next(&it)) {
    kinds.push_back(static_cast<std::uint32_t>(it.kind));
    if (ll::IsKind(it, ll::kRecordOutput)) o = it.output;
  }
  SND_REQUIRE(rr.Error() == ll::RecordError::None);
  std::size_t begin = kinds.size(), outputs = 0;
  for (std::size_t i = 0; i < kinds.size(); ++i) {
    if (kinds[i] == ll::kRecordBegin) begin = i;
    outputs += kinds[i] == ll::kRecordOutput ? 1u : 0u;
  }
  SND_REQUIRE(begin + 1u < kinds.size());
  SND_CHECK_EQ(kinds[begin + 1u], ll::kRecordOutput);  // right after Begin
  SND_CHECK_EQ(outputs, 1u);
  SND_CHECK_EQ(o.kind, ll::kRecordOutput);
  SND_CHECK_EQ(o.configMode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(o.maxBinauralVoices, 3u);
  SND_CHECK_EQ(o.binauralQuality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(o.transitionMs, 40.0f);
  SND_CHECK_EQ(o.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, 0));  // from creation: no input yet
  SND_CHECK_EQ(o.manualProfile, 0u);
  SND_CHECK_EQ(o.device, 0u);
  SND_CHECK_EQ(o.playerOffsetSeconds, 0.0);
  SND_CHECK(ll::CheckRecordOutput(o));
  // The helper copies exactly the four values.
  // memcmp below compares whole snd_config objects: zero every byte first and copy with memcpy, so the
  // padding bytes (snd_config_init writes only the members) are the same in all three objects.
  snd_config host;
  std::memset(&host, 0, sizeof(host));
  snd_config_init(&host);
  snd_config untouched;
  std::memcpy(&untouched, &host, sizeof(host));
  ll::ApplyRecordedOutputConfig(&o, &host);
  SND_CHECK_EQ(host.output_profile_mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(host.max_binaural_voices, 3u);
  SND_CHECK_EQ(host.binaural_quality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(host.output_profile_transition_ms, 40.0f);
  snd_config back;
  std::memcpy(&back, &host, sizeof(host));
  back.output_profile_mode = untouched.output_profile_mode;
  back.max_binaural_voices = untouched.max_binaural_voices;
  back.binaural_quality = untouched.binaural_quality;
  back.output_profile_transition_ms = untouched.output_profile_transition_ms;
  SND_CHECK(std::memcmp(&back, &untouched, sizeof(back)) == 0);
  // A recording made before 1.3 (no record): profiles OFF, no binaural.
  snd_config old;
  snd_config_init(&old);
  ll::ApplyRecordedOutputConfig(nullptr, &old);
  SND_CHECK_EQ(old.output_profile_mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(old.max_binaural_voices, 0u);
  ll::ApplyRecordedOutputConfig(&o, nullptr);  // no crash
}

// --- replay does not depend on the host's defaults --------------------------------------------------
// Each case records from creation and replays with a config built as the tool does (snd_config_init,
// the fixture's rate / block / caps, then ApplyRecordedOutputConfig); audio and the profile state of
// every recorded block must be bit for bit the recorded run's.

SND_TEST(LivelinkV12Record, ReplayDoesNotDependOnTheHostDefaults) {
  struct Case {
    const char* what;
    std::uint32_t mode, capacity, quality;
    float transitionMs;
    std::uint32_t expectSpatial, expectFlag;
  };
  const Case cases[] = {
      {"(i) mode OFF + headphones", SND_OUTPUT_PROFILE_OFF, 16u, SND_BINAURAL_QUALITY_PINNA, 250.0f, SND_SPATIAL_MODE_PAN, 0u},
      {"(ii) capacity 0, AUTO + headphones", SND_OUTPUT_PROFILE_AUTO, 0u, SND_BINAURAL_QUALITY_PINNA, 250.0f,
       SND_SPATIAL_MODE_PAN, SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK},
      {"(iii) quality BASIC, 40 ms", SND_OUTPUT_PROFILE_AUTO, 16u, SND_BINAURAL_QUALITY_BASIC, 40.0f,
       SND_SPATIAL_MODE_BINAURAL, 0u},
      {"(iv) defaults", SND_OUTPUT_PROFILE_AUTO, 16u, SND_BINAURAL_QUALITY_PINNA, 250.0f, SND_SPATIAL_MODE_BINAURAL, 0u},
  };
  for (const Case& k : cases) {
    snd_config cfg = BaseConfig();
    cfg.output_profile_mode = k.mode;
    cfg.max_binaural_voices = k.capacity;
    cfg.binaural_quality = k.quality;
    cfg.output_profile_transition_ms = k.transitionMs;
    Recorded rec;
    RecordFromCreation(cfg, Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2), &rec);
    // The recorded run did what the case is about (the selection while the headphones were in).
    bool sawHeadphones = false;
    for (const auto& [block, s] : rec.track.states) {
      if (s.device_kind != SND_DEVICE_KIND_HEADPHONES || (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u) continue;
      sawHeadphones = true;
      SND_CHECK_MSG(s.spatial_effective == k.expectSpatial, "%s: spatial %u", k.what, s.spatial_effective);
      SND_CHECK_MSG((s.flags & k.expectFlag) == k.expectFlag, "%s: flags 0x%x", k.what, s.flags);
    }
    SND_CHECK_MSG(sawHeadphones, "%s", k.what);
    Replayed rp;
    Replay(rec, BaseConfig(), true, &rp);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_CHECK_MSG(rp.info.haveOutput, "%s", k.what);
    SND_CHECK_EQ(rp.info.leadBlocks, 0u);  // from creation: default inputs, nothing added
    // Only the conditions of a recording from creation that loads its bank inside the recording
    // (the BankRegister is skipped, the BankMap is a bank change: 1.1 rules), nothing of 1.2.
    SND_CHECK_MSG((rp.info.conditions & ~kFromCreationConditions) == 0u, "%s: conditions 0x%x", k.what, rp.info.conditions);
    SND_CHECK_MSG(AudioDifferences(rec, rp) == 0u, "%s: %zu samples differ", k.what, AudioDifferences(rec, rp));
    SND_CHECK_MSG(StateDifferences(rec, rp) == 0u, "%s: %zu blocks of state differ", k.what, StateDifferences(rec, rp));
    if (k.mode == SND_OUTPUT_PROFILE_OFF) {
      // Without the helper (plain snd_config_init: AUTO / 16) the replay renders binaural: the failure
      // the record exists to prevent, and the replay says so.
      Replayed plain;
      Replay(rec, BaseConfig(), false, &plain);
      SND_REQUIRE_EQ(plain.created, SND_OK);
      SND_CHECK_EQ(plain.info.conditions & ~kFromCreationConditions, static_cast<std::uint32_t>(ll::kReplayOutputConfig));
      SND_CHECK(!plain.reproduces);
      // Two such replays still agree with each other: the condition does not break bit-exactness.
      SND_CHECK_EQ(ll::kReplayBreaksBitExact & ll::kReplayOutputConfig, 0u);
      SND_CHECK(ll::kReplayBreaksRecordedRun & ll::kReplayOutputConfig);
      Replayed plain2;
      Replay(rec, BaseConfig(), false, &plain2);
      SND_CHECK(plain2.out == plain.out);
      SND_CHECK(AudioDifferences(rec, plain) > 0u);
      SND_CHECK(StateDifferences(rec, plain) > 0u);
    }
  }
}

// --- mid-run: the inputs set before the recording are restored ---------------------------------------

namespace {

struct MidRun {
  Recorded rec;
  std::uint64_t firstRecordedBlock = 0;
};

// Plays, reports headphones, selects MANUAL by kind with a latency offset of 0.1, waits for the end
// of the transition, stops everything, THEN starts recording (through the tool) and plays the scene.
// withInputs = false: the same without the profile inputs. pretend: a device override is active
// when the recording starts.
void RecordMidRun(bool withInputs, bool pretend, MidRun* m) {
  Fixture f(Hooks::Live, BaseConfig());
  SND_REQUIRE_EQ(f.created, SND_OK);
  Track& t = m->rec.track;
  m->rec.blockSamples = f.sys->BlockFrames() * f.sys->OutputChannels();
  LoadT(f, t, ProfileBank(false));
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  ll::Client* c = nullptr;
  SND_REQUIRE_EQ(ll::Client::Create(MemoryClient(f.link), &c), SND_OK);
  ClientGuard guard{c};  // item 47: destroyed on every way out
  c->Start();
  SND_REQUIRE(UntilT(f, t, [&] { return c->State() == ll::ClientState::Ready; }));
  auto ack = [&](std::uint32_t seq) -> std::int32_t {
    std::int32_t r = 1;
    if (seq == 0u || !UntilT(f, t, [&] { return c->TakeAck(seq, &r); })) return 3;
    return r;
  };
  const snd_playback_handle tone = f.sys->Play(HashId("Tone"), snd_emitter_handle{0}, nullptr);
  for (int i = 0; i < 8; ++i) StepT(f, t);
  if (withInputs) {
    SND_REQUIRE_EQ(f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                              SND_SPEAKER_LAYOUT_STEREO, 2)),
                   SND_OK);
    SND_REQUIRE_EQ(f.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0), SND_OK);
    SND_REQUIRE_EQ(f.sys->SetOutputLatencyOffset(0.1), SND_OK);
  }
  if (pretend) SND_CHECK_EQ(ack(c->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES))), SND_OK);
  for (int i = 0; i < 4; ++i) StepT(f, t);
  // The OverrideOutput Ack is sent before the server publishes the command's arena (the Ack is the
  // check result, §5): wait until core shows the override, so that it is in the start state, and
  // then for the end of the switch it starts.
  SND_REQUIRE(UntilT(f, t, [&] {
    const std::uint32_t fl = StateOf(*f.sys).flags;
    return (!pretend || (fl & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u) &&
           (fl & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
  SND_REQUIRE_EQ(f.sys->Stop(tone, 0.0f, nullptr), SND_OK);
  SND_REQUIRE(UntilT(f, t, [&] {
    snd_stats st{};
    f.sys->GetStats(&st);
    return st.playbacks == 0u;
  }));
  SND_REQUIRE_EQ(ack(c->StartRecording(true)), SND_OK);
  SND_REQUIRE(UntilT(f, t, [&] { return f.rt->Recording(); }));
  Scene(f);
  for (int i = 0; i < 48; ++i) StepT(f, t);
  SND_REQUIRE_EQ(ack(c->StopRecording(true)), SND_OK);
  SND_REQUIRE(UntilT(f, t, [&] { return !f.rt->Recording(); }));
  std::uint64_t last = 0;
  UntilT(f, t, [&] {
    const std::uint64_t n = c->RecordingBytes();
    const bool stable = n == last && n != 0u && f.server->Stats().recordBytes == n;
    last = n;
    return stable;
  });
  m->rec.bytes.resize(c->RecordingBytes());
  c->CopyRecording(m->rec.bytes.data(), m->rec.bytes.size());
  SND_CHECK_EQ(f.server->Stats().recordsDropped, 0u);
  m->rec.out = f.all;
  guard.Destroy();
}

std::uint32_t ExpectedSnapLead(const snd_config& c) {
  // shortFadeFrames = round(short_fade_ms x rate / 1000) (core/src/create.cpp); here 5 ms x 48 kHz = 240.
  const std::uint32_t fade = static_cast<std::uint32_t>(std::lround(c.tuning.short_fade_ms * 0.001 * c.sample_rate));
  return 1u + (fade + c.block_size - 1u) / c.block_size;
}

}  // namespace

SND_TEST(LivelinkV12Record, MidRunRestoresTheProfileInputs) {
  MidRun m;
  RecordMidRun(true, false, &m);
  // The record holds the inputs.
  ll::RecordOutput o{};
  {
    ll::RecordReader rr(m.rec.bytes.data(), m.rec.bytes.size());
    ll::RecordItem it;
    std::uint32_t outputs = 0;
    while (rr.Next(&it)) {
      if (ll::IsKind(it, ll::kRecordOutput)) {
        o = it.output;
        ++outputs;
      }
      if (ll::IsKind(it, ll::kRecordBegin)) SND_CHECK_EQ(it.begin.lostState, 0u);
    }
    SND_REQUIRE_EQ(outputs, 1u);
  }
  SND_CHECK_EQ(o.configMode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(o.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HEADPHONES, cmd::kOutputModeFlagSelect));
  SND_CHECK_EQ(o.manualProfile, 0u);
  SND_CHECK_EQ(o.device, cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                               SND_SPEAKER_LAYOUT_STEREO, 2));
  SND_CHECK_EQ(o.playerOffsetSeconds, 0.1);
  const snd_config cfg = BaseConfig();
  SND_CHECK_EQ(ExpectedSnapLead(cfg), 2u);  // 1 + ceil(240 / 256)
  Replayed rp;
  Replay(m.rec, cfg, true, &rp);
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK_EQ(rp.info.leadBlocks, ExpectedSnapLead(cfg));
  SND_CHECK(rp.info.conditions & ll::kReplayMidRun);
  SND_CHECK(rp.reproduces);
  SND_CHECK(rp.leadStateFlags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);  // the snapped switch ran in the lead
  SND_REQUIRE(!rp.states.empty());
  const snd_output_profile_state& first = rp.states[0];
  SND_CHECK_EQ(first.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(first.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(first.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(first.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  SND_CHECK_EQ(first.latency_offset_seconds, 0.1);
  // Every field but change_count and transition_seconds equals the recorded run's in every recorded
  // block: the replay switched once, snapped (shortFadeFrames), where the recorded run switched with
  // the config's transition.
  SND_CHECK_EQ(StateDifferences(m.rec, rp, true, true), 0u);
  SND_CHECK_EQ(first.transition_seconds, static_cast<float>(240.0 / 48000.0));
  SND_CHECK_EQ(AudioDifferences(m.rec, rp), 0u);
  // applyStartState = false: nothing is applied.
  Replayed bare;
  Replay(m.rec, cfg, true, &bare, false);
  SND_REQUIRE_EQ(bare.created, SND_OK);
  SND_CHECK_EQ(bare.info.leadBlocks, 0u);
  SND_REQUIRE(!bare.states.empty());
  SND_CHECK_EQ(bare.states[0].mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(bare.states[0].device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(bare.states[0].latency_offset_seconds, 0.0);
}

SND_TEST(LivelinkV12Record, MidRunWithDefaultInputsKeepsTheLeadBlocks) {
  MidRun m;
  RecordMidRun(false, false, &m);
  Replayed rp;
  Replay(m.rec, BaseConfig(), true, &rp);
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK(rp.info.haveOutput);
  SND_CHECK_EQ(rp.info.leadBlocks, 0u);
  SND_CHECK(rp.reproduces);
  SND_CHECK_EQ(AudioDifferences(m.rec, rp), 0u);
  SND_CHECK_EQ(StateDifferences(m.rec, rp), 0u);
}

// A device override active at the start: Override record of kind OutputDevice, applied in the lead
// block after the three output commands; the replay shows LIVE_OVERRIDE and matches the recorded run.
SND_TEST(LivelinkV12Record, StartStateDeviceOverrideIsReplayed) {
  MidRun m;
  RecordMidRun(false, true, &m);
  std::uint32_t deviceOverrides = 0;
  {
    ll::RecordReader rr(m.rec.bytes.data(), m.rec.bytes.size());
    ll::RecordItem it;
    while (rr.Next(&it)) {
      if (ll::IsKind(it, ll::kRecordOverride) &&
          it.override_.overrideKind == static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice)) {
        ++deviceOverrides;
        SND_CHECK_EQ(it.override_.value, cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                                               SND_SPEAKER_LAYOUT_STEREO, 2));
        SND_CHECK_EQ(it.override_.id, 0u);
      }
    }
  }
  SND_CHECK_EQ(deviceOverrides, 1u);
  Replayed rp;
  Replay(m.rec, BaseConfig(), true, &rp);
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK_EQ(rp.info.startOverrides, 1u);
  SND_CHECK_EQ(rp.info.leadBlocks, ExpectedSnapLead(BaseConfig()));
  SND_REQUIRE(!rp.states.empty());
  SND_CHECK(rp.states[0].flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE);
  SND_CHECK_EQ(rp.states[0].spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(StateDifferences(m.rec, rp, true, true), 0u);
  SND_CHECK_EQ(AudioDifferences(m.rec, rp), 0u);
}

// --- reader and replayer rules for the record ---------------------------------------------------------

namespace {

std::vector<std::uint8_t> WithOutput(const std::vector<std::uint8_t>& bytes, const Item& at, const ll::RecordOutput& o) {
  std::vector<std::uint8_t> v = bytes;
  std::memcpy(v.data() + at.at, &o, sizeof(o));
  return v;
}
int ReplayCreate(const std::vector<std::uint8_t>& bytes) {
  const snd_config cfg = BaseConfig();
  ll::ReplayDesc rd;
  rd.config = &cfg;
  rd.allocator = &snd::base::DefaultAllocator();
  rd.record = bytes.data();
  rd.bytes = bytes.size();
  ll::Replayer* r = nullptr;
  const int res = ll::Replayer::Create(rd, &r);
  ll::Replayer::Destroy(r);
  return res;
}
ll::RecordError ReaderError(const std::vector<std::uint8_t>& bytes) {
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
  }
  return rr.Error();
}

}  // namespace

SND_TEST(LivelinkV12Record, OutputRecordRules) {
  Recorded rec;
  RecordFromCreation(BaseConfig(), Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), &rec);
  const std::vector<Item> items = Items(rec.bytes);
  const Item* out = Find(items, ll::kRecordOutput);
  const Item* begin = Find(items, ll::kRecordBegin);
  const Item* arena = Find(items, static_cast<std::uint32_t>(ll::RecordKind::Arena));
  SND_REQUIRE(out != nullptr && begin != nullptr && arena != nullptr);
  SND_REQUIRE_EQ(out->size, 40u);
  SND_CHECK_EQ(ReplayCreate(rec.bytes), SND_OK);
  ll::RecordOutput valid{};
  std::memcpy(&valid, rec.bytes.data() + out->at, sizeof(valid));
  // Truncated in the record.
  {
    std::vector<std::uint8_t> v(rec.bytes.begin(), rec.bytes.begin() + static_cast<std::ptrdiff_t>(out->at + 20u));
    SND_CHECK(ReaderError(v) == ll::RecordError::Truncated);
    SND_CHECK_EQ(ReplayCreate(v), SND_ERR_CORRUPT);
  }
  auto moved = [&](std::size_t to) {  // the Output record cut out and inserted before byte `to`
    std::vector<std::uint8_t> v;
    const auto* b = rec.bytes.data();
    for (std::size_t i = 0; i < rec.bytes.size();) {
      if (i == to) v.insert(v.end(), b + out->at, b + out->at + out->size);
      if (i == out->at) {
        i += out->size;
        continue;
      }
      v.push_back(b[i]);
      ++i;
    }
    return v;
  };
  // Duplicated, before Begin, after the first arena.
  {
    std::vector<std::uint8_t> v = rec.bytes;
    v.insert(v.begin() + static_cast<std::ptrdiff_t>(out->at + out->size), rec.bytes.begin() + static_cast<std::ptrdiff_t>(out->at),
             rec.bytes.begin() + static_cast<std::ptrdiff_t>(out->at + out->size));
    SND_CHECK(ReaderError(v) == ll::RecordError::None);
    SND_CHECK_EQ(ReplayCreate(v), SND_ERR_CORRUPT);
  }
  SND_CHECK_EQ(ReplayCreate(moved(begin->at)), SND_ERR_CORRUPT);
  SND_CHECK_EQ(ReplayCreate(moved(arena->at + arena->size)), SND_ERR_CORRUPT);
  // Field by field: accepted at the bound, refused beyond (BadSections; the replay CORRUPT).
  struct Field {
    const char* what;
    void (*set)(ll::RecordOutput&);
    bool ok;
  };
  const Field fields[] = {
      {"configMode OFF", [](ll::RecordOutput& o) { o.configMode = 2u; o.modeWord = cmd::OutputModeReserved(2, 0, 0); }, true},
      {"configMode 3", [](ll::RecordOutput& o) { o.configMode = 3u; }, false},
      {"capacity 65535", [](ll::RecordOutput& o) { o.maxBinauralVoices = 65535u; }, true},
      {"capacity 65536", [](ll::RecordOutput& o) { o.maxBinauralVoices = 65536u; }, false},
      {"quality PINNA", [](ll::RecordOutput& o) { o.binauralQuality = 1u; }, true},
      {"quality 2", [](ll::RecordOutput& o) { o.binauralQuality = 2u; }, false},
      {"transition 0", [](ll::RecordOutput& o) { o.transitionMs = 0.0f; }, true},
      {"transition 10000", [](ll::RecordOutput& o) { o.transitionMs = 10000.0f; }, true},
      {"transition above 10000", [](ll::RecordOutput& o) { o.transitionMs = std::nextafter(10000.0f, 20000.0f); }, false},
      {"transition -1", [](ll::RecordOutput& o) { o.transitionMs = -1.0f; }, false},
      {"transition NaN", [](ll::RecordOutput& o) { o.transitionMs = std::numeric_limits<float>::quiet_NaN(); }, false},
      {"mode word variant 2", [](ll::RecordOutput& o) { o.modeWord = (o.modeWord & ~0xFFu) | 2u; }, false},
      {"mode 3", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(3, 0, 0); }, false},
      {"manual kind 31", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 31, 1); }, true},
      {"manual kind 32", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 32, 1); }, false},
      {"manual profile", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, 1); o.manualProfile = 7u; }, true},
      {"choice kept in AUTO", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(0, 4, 1); }, true},
      {"neutral", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, 1 | 8); }, true},
      {"neutral with kind", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 4, 1 | 8); }, false},
      {"neutral with profile",
       [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, 1 | 8); o.manualProfile = 7u; }, false},
      {"select with nothing", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, 1); }, false},
      {"kind without select", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 4, 0); }, false},
      {"profile without select", [](ll::RecordOutput& o) { o.manualProfile = 7u; }, false},
      {"freeze", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 0, 1 | 2); }, false},
      {"snap", [](ll::RecordOutput& o) { o.modeWord = cmd::OutputModeReserved(1, 4, 1 | 4); }, false},
      {"device at the bounds", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(31, 31, 6, 255); }, true},
      {"device kind 32", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(32, 0, 0, 0); }, false},
      {"device transport 32", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(4, 32, 0, 0); }, false},
      {"device layout 7", [](ll::RecordOutput& o) { o.device = cmd::PackOutputDevice(4, 2, 7, 0); }, false},
      {"offset -1", [](ll::RecordOutput& o) { o.playerOffsetSeconds = -1.0; }, true},
      {"offset 1", [](ll::RecordOutput& o) { o.playerOffsetSeconds = 1.0; }, true},
      {"offset above 1", [](ll::RecordOutput& o) { o.playerOffsetSeconds = std::nextafter(1.0, 2.0); }, false},
      {"offset NaN", [](ll::RecordOutput& o) { o.playerOffsetSeconds = std::numeric_limits<double>::quiet_NaN(); }, false},
      {"offset -inf", [](ll::RecordOutput& o) { o.playerOffsetSeconds = -std::numeric_limits<double>::infinity(); }, false},
  };
  for (const Field& k : fields) {
    ll::RecordOutput o = valid;
    k.set(o);
    SND_CHECK_MSG(ll::CheckRecordOutput(o) == k.ok, "CheckRecordOutput: %s", k.what);
    const std::vector<std::uint8_t> v = WithOutput(rec.bytes, *out, o);
    SND_CHECK_MSG((ReaderError(v) == ll::RecordError::None) == k.ok, "reader: %s", k.what);
    if (!k.ok) SND_CHECK_MSG(ReaderError(v) == ll::RecordError::BadSections, "reader error: %s", k.what);
    SND_CHECK_MSG((ReplayCreate(v) == SND_OK) == k.ok, "replayer: %s", k.what);
  }
}

// A recording without the record (made before 1.3; hand-stripped) replays as before: no Output,
// no kReplayOutputConfig, the same lead blocks, and the same audio as the full recording.
SND_TEST(LivelinkV12Record, RecordingWithoutTheRecordReplaysAsBefore) {
  Recorded rec;
  RecordFromCreation(BaseConfig(), Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), &rec);
  const std::vector<Item> items = Items(rec.bytes);
  const Item* out = Find(items, ll::kRecordOutput);
  SND_REQUIRE(out != nullptr);
  Recorded stripped = rec;
  stripped.bytes.erase(stripped.bytes.begin() + static_cast<std::ptrdiff_t>(out->at),
                       stripped.bytes.begin() + static_cast<std::ptrdiff_t>(out->at + out->size));
  Replayed a, b;
  Replay(rec, BaseConfig(), false, &a);
  Replay(stripped, BaseConfig(), false, &b);
  SND_REQUIRE_EQ(a.created, SND_OK);
  SND_REQUIRE_EQ(b.created, SND_OK);
  SND_CHECK(!b.info.haveOutput);
  SND_CHECK_EQ(b.info.conditions & ll::kReplayOutputConfig, 0u);
  SND_CHECK_EQ(b.info.leadBlocks, a.info.leadBlocks);
  SND_CHECK(b.out == a.out);
  SND_CHECK_EQ(AudioDifferences(rec, b), 0u);
}

// Unknown command variants and override kinds in a recording.
SND_TEST(LivelinkV12Record, UnknownVariantAndOverrideKindAreRefused) {
  MidRun m;
  RecordMidRun(false, true, &m);
  const std::vector<Item> items = Items(m.rec.bytes);
  {  // the start Override of kind OutputDevice made kind 4: the replay refuses the recording
    const Item* o = Find(items, ll::kRecordOverride);
    SND_REQUIRE(o != nullptr);
    std::vector<std::uint8_t> v = m.rec.bytes;
    const std::uint32_t four = 4u;
    std::memcpy(v.data() + o->at + offsetof(ll::RecordOverride, overrideKind), &four, 4);
    SND_CHECK_EQ(ReplayCreate(v), SND_ERR_CORRUPT);
  }
  {  // an ApplySnapshot of the recording (the scene has none: append one by hand into an arena) with
     // variant 9: the replay leaves it out and reports it (kReplaySkipped), like every command its
     // rules refuse.
    Recorded rec;
    snd_config cfg = BaseConfig();
    RecordFromCreation(cfg, Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), &rec);
    std::size_t patched = 0;
    for (const Item& i : Items(rec.bytes)) {
      if (i.kind != static_cast<std::uint32_t>(ll::RecordKind::Arena) || patched != 0u) continue;
      ll::RecordReader rr(rec.bytes.data() + i.at, i.size);
      ll::RecordItem it;
      if (!rr.Next(&it)) continue;
      cmd::ForEachCommand(it.normal, it.normal + it.sections.normalBytes, [&](const cmd::CommandHeader& h, const std::uint8_t* q) {
        if (patched != 0u || h.type != static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot)) return;
        cmd::ApplySnapshot c{};
        std::memcpy(&c, q, sizeof(c));
        if ((c.reserved & 0xFFu) != cmd::kSnapshotVariantOutputDevice) return;
        patched = static_cast<std::size_t>(q - rec.bytes.data()) + offsetof(cmd::ApplySnapshot, reserved);
      });
    }
    SND_REQUIRE(patched != 0u);
    Replayed before;
    Replay(rec, cfg, true, &before);
    SND_REQUIRE_EQ(before.created, SND_OK);
    SND_CHECK_EQ(before.info.invalidCommands, 0u);
    rec.bytes[patched] = 9u;  // the variant byte
    SND_CHECK(ReaderError(rec.bytes) == ll::RecordError::None);
    Replayed after;
    Replay(rec, cfg, true, &after);
    SND_REQUIRE_EQ(after.created, SND_OK);
    SND_CHECK_EQ(after.info.invalidCommands, 1u);
    SND_CHECK(after.info.conditions & ll::kReplaySkipped);
    SND_CHECK(!after.reproduces);
  }
}

// Fuzz: a valid record with random field values (or random words) never crashes the reader or the
// replayer; what they accept satisfies the field rules.
SND_TEST(LivelinkV12Fuzz, RandomRecordOutputPayloads) {
  const char* env = std::getenv("SND_FUZZ_ITERATIONS");
  const int iterations = env != nullptr ? std::max(1, std::atoi(env)) : 400;
  Recorded rec;
  RecordFromCreation(BaseConfig(), Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), &rec);
  const std::vector<Item> items = Items(rec.bytes);
  const Item* out = Find(items, ll::kRecordOutput);
  SND_REQUIRE(out != nullptr);
  ll::RecordOutput valid{};
  std::memcpy(&valid, rec.bytes.data() + out->at, sizeof(valid));
  std::mt19937 gen(0xBADC0DEu);
  auto R = [&gen] { return static_cast<std::uint32_t>(gen()); };
  const std::uint32_t small[] = {0u, 1u, 2u, 3u, 4u, 6u, 7u, 8u, 9u, 15u, 31u, 32u, 255u, 65535u, 65536u, 0xFFFFFFFFu};
  std::uint32_t accepted = 0;
  for (int i = 0; i < iterations; ++i) {
    ll::RecordOutput o = valid;
    std::uint32_t words[10];
    std::memcpy(words, &o, sizeof(words));
    const int changes = 1 + static_cast<int>(R() % 3u);
    for (int c = 0; c < changes; ++c) {
      const std::uint32_t w = 1u + R() % 9u;  // never the kind word
      std::uint32_t v = (R() & 1u) != 0u ? small[R() % (sizeof(small) / sizeof(small[0]))] : R();
      if (w == 5u && (R() & 1u) != 0u) {  // a mode word with the right variant byte
        v = cmd::OutputModeReserved(R() % 4u, (R() & 1u) != 0u ? R() % 34u : 0u, R() % 16u);
      }
      words[w] = v;
    }
    if ((i % 50) == 49) {  // sometimes every word random
      for (std::uint32_t w = 1; w < 10u; ++w) words[w] = R();
    }
    std::memcpy(&o, words, sizeof(words));
    const std::vector<std::uint8_t> v = WithOutput(rec.bytes, *out, o);
    const ll::RecordError e = ReaderError(v);
    const bool ok = ll::CheckRecordOutput(o);
    SND_CHECK((e == ll::RecordError::None) == ok);
    if (ok) {
      ++accepted;
      SND_CHECK(o.configMode <= 2u && o.maxBinauralVoices <= 65535u && o.binauralQuality <= 1u);
      SND_CHECK(std::isfinite(o.transitionMs) && std::isfinite(o.playerOffsetSeconds));
    }
    const int r = ReplayCreate(v);
    SND_CHECK((r == SND_OK) == ok);
  }
  SND_CHECK(accepted > 0u);
}

// --- review findings (WP-10 fixes): start state that switches by itself, transitions, offsets ---------

namespace {

// A mid-run recording made after `before` ran (inputs, live edits through the client), with or without
// sound before it, with or without waiting for the end of a profile switch before StartRecording.
struct MidRunPlan {
  bool rows = false;         // the bank has the OPRF rows (the replay must load the same bank)
  bool snapRows = false;     // the bank has the snapshot and its rows (ProfileBank's snapRows)
  bool tone = false;         // "Tone" plays before the recording (stopped before it starts)
  bool waitSettled = true;   // StartRecording only once no profile switch runs
  int blocks = 48;           // rendered blocks after the scene; a closing command keeps them all recorded
  std::function<void(Fixture&, ll::Client&, const std::function<std::int32_t(std::uint32_t)>&)> before;
};
void RecordMidRunWith(const MidRunPlan& plan, MidRun* m) {
  Fixture f(Hooks::Live, BaseConfig());
  SND_REQUIRE_EQ(f.created, SND_OK);
  Track& t = m->rec.track;
  m->rec.blockSamples = f.sys->BlockFrames() * f.sys->OutputChannels();
  LoadT(f, t,
        plan.snapRows ? ProfileBank(plan.rows, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_INHERIT, SND_OUTPUT_STAGE_COMPACT_SPEAKER, 0u, true)
                      : ProfileBank(plan.rows));
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  ll::Client* c = nullptr;
  SND_REQUIRE_EQ(ll::Client::Create(MemoryClient(f.link), &c), SND_OK);
  ClientGuard guard{c};  // item 47: destroyed on every way out
  c->Start();
  SND_REQUIRE(UntilT(f, t, [&] { return c->State() == ll::ClientState::Ready; }));
  const std::function<std::int32_t(std::uint32_t)> ack = [&](std::uint32_t seq) -> std::int32_t {
    std::int32_t r = 1;
    if (seq == 0u || !UntilT(f, t, [&] { return c->TakeAck(seq, &r); })) return 3;
    return r;
  };
  snd_playback_handle tone{};
  if (plan.tone) tone = f.sys->Play(HashId("Tone"), snd_emitter_handle{0}, nullptr);
  for (int i = 0; i < 8; ++i) StepT(f, t);
  if (plan.before) plan.before(f, *c, ack);
  if (plan.tone) SND_REQUIRE_EQ(f.sys->Stop(tone, 0.0f, nullptr), SND_OK);
  if (plan.waitSettled) {
    SND_REQUIRE(UntilT(f, t, [&] { return (StateOf(*f.sys).flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u; }));
  }
  SND_REQUIRE(UntilT(f, t, [&] {
    snd_stats st{};
    f.sys->GetStats(&st);
    return st.playbacks == 0u;
  }));
  {  // StartRecording without rendering while its Ack comes (the server requests the recording before it
     // answers): the recording starts in the next rendered block, whatever the server thread's pace.
    const std::uint32_t seq = c->StartRecording(true);
    std::int32_t r = 1;
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (seq != 0u && !c->TakeAck(seq, &r) && std::chrono::steady_clock::now() < end) {
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    SND_REQUIRE_EQ(r, SND_OK);
  }
  StepT(f, t);
  SND_REQUIRE(f.rt->Recording());
  Scene(f);
  for (int i = 0; i < plan.blocks; ++i) StepT(f, t);
  {  // a closing command: the recorded span (first to last arena) covers every block rendered above
    const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 0}, 1.0f, 1u};
    SND_REQUIRE_EQ(f.sys->SetListener(0, &l), SND_OK);
    StepT(f, t);
  }
  SND_REQUIRE_EQ(ack(c->StopRecording(true)), SND_OK);
  SND_REQUIRE(UntilT(f, t, [&] { return !f.rt->Recording(); }));
  std::uint64_t last = 0;
  UntilT(f, t, [&] {
    const std::uint64_t n = c->RecordingBytes();
    const bool stable = n == last && n != 0u && f.server->Stats().recordBytes == n;
    last = n;
    return stable;
  });
  m->rec.bytes.resize(c->RecordingBytes());
  c->CopyRecording(m->rec.bytes.data(), m->rec.bytes.size());
  SND_CHECK_EQ(f.server->Stats().recordsDropped, 0u);
  m->rec.out = f.all;
  guard.Destroy();
}

ll::SetValue OprfValue(snd::Id row, std::uint32_t column, std::uint32_t valueType, std::uint32_t bits) {
  ll::SetValue v = Cell(row, bf::chunk::OPRF, column);
  v.valueType = valueType;
  v.value = bits;
  return v;
}

ll::RecordBegin BeginOf(const std::vector<std::uint8_t>& bytes) {
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
    if (ll::IsKind(it, ll::kRecordBegin)) return it.begin;
  }
  return ll::RecordBegin{};
}
ll::RecordOutput OutputOf(const std::vector<std::uint8_t>& bytes) {
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
    if (ll::IsKind(it, ll::kRecordOutput)) return it.output;
  }
  return ll::RecordOutput{};
}
std::uint64_t Bits64(double d) {
  std::uint64_t b = 0;
  std::memcpy(&b, &d, sizeof(b));
  return b;
}

}  // namespace

// Finding live-1 / replay-1: a mid-run recording whose profile inputs are what a fresh System has (no
// device reported, AUTO, no choice, offset +0, no device override) and whose start state holds a live
// OPRF edit that changed the applied profile. The start Cell re-selects when it is written in the lead
// block: the replay applies the start state with Snap and SnapLeadBlocks (§9.5), so that switch has
// ended before the first recorded block, as it had in the recorded run. The edit makes the HpRow
// match every device kind (kindMask all bits, so also UNKNOWN): the selection for the unknown device
// goes from the built-in neutral profile to HpRow (stage COMPACT_SPEAKER 0.5). Two row transitions:
// the row's 20 ms and 1000 ms (both longer than the snapped lead: 2 blocks of 256 at 48 kHz).
SND_TEST(LivelinkV12Record, OprfStartCellWithDefaultInputsIsSnapped) {
  for (const float transitionMs : {20.0f, 1000.0f}) {
    MidRun m;
    MidRunPlan plan;
    plan.rows = true;
    plan.blocks = 200;  // longer than the 1000 ms transition (188 blocks)
    plan.before = [&](Fixture& f, ll::Client& c, const std::function<std::int32_t(std::uint32_t)>& ack) {
      SND_CHECK_EQ(ack(c.SetValue(OprfValue(kHpRow, co::OPRF_kindMask, static_cast<std::uint32_t>(ll::ValueType::U32),
                                            0xFFFFFFFFu))),
                   SND_OK);
      if (transitionMs != 20.0f) {
        SND_CHECK_EQ(ack(c.SetValue(OprfValue(kHpRow, co::OPRF_transitionMs, static_cast<std::uint32_t>(ll::ValueType::F32),
                                              Bits(transitionMs)))),
                     SND_OK);
      }
      SND_REQUIRE(UntilT(f, m.rec.track, [&] {
        const snd_output_profile_state s = StateOf(*f.sys);
        return s.profile == kHpRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
      }));
    };
    RecordMidRunWith(plan, &m);
    const ll::RecordOutput o = OutputOf(m.rec.bytes);
    SND_CHECK_EQ(o.modeWord, cmd::OutputModeReserved(o.configMode, 0, 0));  // default inputs
    SND_CHECK_EQ(o.manualProfile, 0u);
    SND_CHECK_EQ(o.device, 0u);
    SND_CHECK_EQ(Bits64(o.playerOffsetSeconds), 0u);
    SND_CHECK_EQ(BeginOf(m.rec.bytes).lostState, 0u);
    std::uint32_t oprfCells = 0;
    {
      ll::RecordReader rr(m.rec.bytes.data(), m.rec.bytes.size());
      ll::RecordItem it;
      while (rr.Next(&it)) oprfCells += ll::IsKind(it, ll::kRecordCell) && it.cell.fourcc == bf::chunk::OPRF ? 1u : 0u;
    }
    SND_CHECK_EQ(oprfCells, transitionMs != 20.0f ? 2u : 1u);
    Replayed rp;
    Replay(m.rec, BaseConfig(), true, &rp, true, true);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_CHECK_MSG(rp.info.leadBlocks == ExpectedSnapLead(BaseConfig()), "%g ms: leadBlocks %u", static_cast<double>(transitionMs),
                  rp.info.leadBlocks);
    SND_CHECK_EQ(rp.info.conditions, static_cast<std::uint32_t>(ll::kReplayMidRun));
    SND_CHECK(rp.reproduces);
    SND_REQUIRE(rp.states.size() > 200u);  // every rendered block of the recording is compared
    std::size_t transitioning = 0;
    for (const snd_output_profile_state& s : rp.states) {
      SND_CHECK_EQ(s.profile, kHpRow);
      transitioning += (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u ? 1u : 0u;
    }
    SND_CHECK_MSG(transitioning == 0u, "%g ms: %zu recorded blocks replayed TRANSITIONING", static_cast<double>(transitionMs),
                  transitioning);
    // The fields §9.5 names (change_count, transition_seconds) aside, every block is bit for bit.
    SND_CHECK_MSG(StateDifferences(m.rec, rp, true, true) == 0u, "%g ms: %zu blocks of state differ",
                  static_cast<double>(transitionMs), StateDifferences(m.rec, rp, true, true));
    SND_CHECK_MSG(AudioDifferences(m.rec, rp) == 0u, "%g ms: %zu samples differ", static_cast<double>(transitionMs),
                  AudioDifferences(m.rec, rp));
  }
}

// Finding live-2 / replay-2: a recording started while a profile switch runs does not carry that
// switch (the record holds the inputs only), so it counts as lost state: Begin.lostState >= 1,
// kReplayStateLost, ReproducesRecordedRun() false; two replays still agree (BitExactExpected()). The
// same recording started after the switch ended: nothing lost.
SND_TEST(LivelinkV12Record, RecordingStartedInsideATransitionCountsAsLostState) {
  for (const bool inside : {true, false}) {
    MidRun m;
    MidRunPlan plan;
    plan.waitSettled = !inside;
    plan.before = [&](Fixture& f, ll::Client&, const std::function<std::int32_t(std::uint32_t)>&) {
      // headphones: the built-in binaural profile, over the config's 250 ms (47 blocks)
      SND_REQUIRE_EQ(f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                                SND_SPEAKER_LAYOUT_STEREO, 2)),
                     SND_OK);
      SND_REQUIRE(UntilT(f, m.rec.track, [&] {
        return (StateOf(*f.sys).flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u;
      }));
    };
    RecordMidRunWith(plan, &m);
    Replayed rp;
    Replay(m.rec, BaseConfig(), true, &rp);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_REQUIRE(rp.states.size() >= 49u);  // the scene's 48 blocks and the closing one
    SND_REQUIRE(rp.info.firstBlock != 0u);
    // What the recorded run showed in the block the recording started after (its start state).
    const auto at = m.rec.track.states.find(rp.info.firstBlock - 1u);
    SND_REQUIRE(at != m.rec.track.states.end());
    const bool wasTransitioning = (at->second.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u;
    SND_CHECK_EQ(wasTransitioning, inside);
    const ll::RecordBegin b = BeginOf(m.rec.bytes);
    if (inside) {
      SND_CHECK_EQ(b.lostState, 1u);  // nothing else was lost: no sound, no cell, no override
      SND_CHECK_EQ(rp.info.lostState, 1u);
      SND_CHECK(rp.info.conditions & ll::kReplayStateLost);
      SND_CHECK(!rp.reproduces);
      SND_CHECK(rp.bitExact);
      SND_CHECK(AudioDifferences(m.rec, rp) > 0u);  // what the condition reports
    } else {
      SND_CHECK_EQ(b.lostState, 0u);
      SND_CHECK_EQ(rp.info.conditions & ll::kReplayStateLost, 0u);
      SND_CHECK(rp.reproduces);
      SND_CHECK_EQ(AudioDifferences(m.rec, rp), 0u);
      SND_CHECK_EQ(StateDifferences(m.rec, rp, true, true), 0u);
    }
  }
}

// Final review, livelink-1: a profile-snapshot fade an earlier, longer switch started is re-timed by the
// next switch, so it never outlasts TRANSITIONING. SnapRow (snapshot Quiet, 20 ms), then LongRow (no
// snapshot, 1000 ms) for 2 blocks, then ShortRow (no snapshot, shortest fade); the recording starts a
// few blocks after TRANSITIONING clears. Nothing is lost (no switch runs), and the replay is bit for bit
// the recorded run in every recorded block, audio and state (change_count and transition_seconds
// aside, §9.5). Without the re-timing, Quiet kept fading out over LongRow's 1000 ms while the
// recording ran, and the replay, which starts settled, differed.
SND_TEST(LivelinkV12Record, OlderSnapshotFadeEndsBeforeAMidRunRecording) {
  MidRun m;
  MidRunPlan plan;
  plan.snapRows = true;
  plan.tone = true;  // the Sfx bus carries sound while the profiles switch
  plan.before = [&](Fixture& f, ll::Client&, const std::function<std::int32_t(std::uint32_t)>&) {
    const auto device = [&](std::uint32_t kind) {
      SND_REQUIRE_EQ(f.sys->SetOutputDevice(Dev(kind, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2)), SND_OK);
    };
    device(SND_DEVICE_KIND_SPEAKERS);
    SND_REQUIRE(UntilT(f, m.rec.track, [&] {
      const snd_output_profile_state s = StateOf(*f.sys);
      return s.profile == kSnapRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
    }));
    device(SND_DEVICE_KIND_LINE_OUT);
    SND_REQUIRE(UntilT(f, m.rec.track, [&] { return StateOf(*f.sys).profile == kLongRow; }));
    StepT(f, m.rec.track);
    device(SND_DEVICE_KIND_EXTERNAL_DAC);
    SND_REQUIRE(UntilT(f, m.rec.track, [&] {
      const snd_output_profile_state s = StateOf(*f.sys);
      return s.profile == kShortRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
    }));
    for (int i = 0; i < 3; ++i) StepT(f, m.rec.track);
  };
  RecordMidRunWith(plan, &m);
  SND_CHECK_EQ(BeginOf(m.rec.bytes).lostState, 0u);
  Replayed rp;
  Replay(m.rec, BaseConfig(), true, &rp, true, false, true);
  SND_REQUIRE_EQ(rp.created, SND_OK);
  SND_CHECK_EQ(rp.info.lostState, 0u);
  SND_CHECK(rp.reproduces);
  SND_REQUIRE(rp.states.size() >= 49u);  // the scene's 48 blocks and the closing one
  for (const snd_output_profile_state& s : rp.states) SND_CHECK_EQ(s.profile, kShortRow);
  SND_CHECK_MSG(StateDifferences(m.rec, rp, true, true) == 0u, "%zu blocks of state differ",
                StateDifferences(m.rec, rp, true, true));
  // Every recorded block, one by one.
  const std::size_t from = static_cast<std::size_t>(rp.info.firstBlock) * m.rec.blockSamples;
  std::size_t blocks = 0;
  for (std::size_t b = 0; b < rp.states.size(); ++b) {
    const std::size_t at = b * m.rec.blockSamples;
    SND_REQUIRE(m.rec.out.size() >= from + at + m.rec.blockSamples && rp.out.size() >= at + m.rec.blockSamples);
    blocks += std::memcmp(&m.rec.out[from + at], &rp.out[at], m.rec.blockSamples * sizeof(float)) != 0 ? 1u : 0u;
  }
  SND_CHECK_MSG(blocks == 0u, "%zu of %zu recorded blocks differ (%zu samples)", blocks, rp.states.size(),
                AudioDifferences(m.rec, rp));
}

// Round 2, item 21 (review core-1): a live write that only flips the sign of a zero in the active row's
// stageAmount cell, then a mid-run recording. The recorded run publishes the cell's bits at once, so the
// replay (whose start state holds the same cell) shows the same state in every recorded block; without
// storing the selection on the Refresh path the recorded run kept the old zero and every block differed.
// Both directions: +0 -> -0 and -0 -> +0.
SND_TEST(LivelinkV12Record, SignOnlyCellWriteBeforeAMidRunRecordingReplaysTheSameState) {
  for (const std::uint32_t first : {0x00000000u, 0x80000000u}) {
    MidRun m;
    MidRunPlan plan;
    plan.rows = true;
    plan.before = [&](Fixture& f, ll::Client& c, const std::function<std::int32_t(std::uint32_t)>& ack) {
      SND_REQUIRE_EQ(f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                                SND_SPEAKER_LAYOUT_STEREO, 2)),
                     SND_OK);
      const auto f32 = static_cast<std::uint32_t>(ll::ValueType::F32);
      SND_CHECK_EQ(ack(c.SetValue(OprfValue(kHpRow, co::OPRF_stageAmount, f32, first))), SND_OK);
      SND_REQUIRE(UntilT(f, m.rec.track, [&] {
        const snd_output_profile_state s = StateOf(*f.sys);
        return s.profile == kHpRow && std::bit_cast<std::uint32_t>(s.stage_amount) == first &&
               (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
      }));
      SND_CHECK_EQ(ack(c.SetValue(OprfValue(kHpRow, co::OPRF_stageAmount, f32, first ^ 0x80000000u))), SND_OK);
      for (int i = 0; i < 3; ++i) StepT(f, m.rec.track);
    };
    RecordMidRunWith(plan, &m);
    Replayed rp;
    Replay(m.rec, BaseConfig(), true, &rp, true, true);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_REQUIRE(rp.states.size() >= 49u);
    SND_CHECK_EQ(std::bit_cast<std::uint32_t>(rp.states.front().stage_amount), first ^ 0x80000000u);
    SND_CHECK_MSG(StateDifferences(m.rec, rp, true, true) == 0u, "%08x -> %08x: %zu of %zu blocks of state differ", first,
                  first ^ 0x80000000u, StateDifferences(m.rec, rp, true, true), rp.states.size());
  }
}

// Findings replay-4 and replay-3 (M9, M13): a mid-run recording whose only non-default input is the
// player offset, with the DEVICE latency policy (no device reported: the built-in neutral profile),
// where the reported latency_offset_seconds is the player offset itself. -0 is not what a fresh System
// holds (+0): the start state is applied (bits, not a value comparison), and the replay's state is the
// recorded one bit for bit in every recorded block, -0 included. A negative offset keeps its sign.
// The offset alone re-selects without a switch (no event, change_count kept): every field equal.
SND_TEST(LivelinkV12Record, OffsetOnlyStartStateIsReplayedBitForBit) {
  const double offsets[] = {-0.0, -0.25, -1.0, 0.25, std::numeric_limits<double>::denorm_min()};
  for (const double x : offsets) {
    MidRun m;
    MidRunPlan plan;
    plan.before = [&](Fixture& f, ll::Client&, const std::function<std::int32_t(std::uint32_t)>&) {
      SND_REQUIRE_EQ(f.sys->SetOutputLatencyOffset(x), SND_OK);
      SND_REQUIRE(UntilT(f, m.rec.track, [&] {
        return Bits64(StateOf(*f.sys).latency_offset_seconds) == Bits64(x);
      }));
    };
    RecordMidRunWith(plan, &m);
    const ll::RecordOutput o = OutputOf(m.rec.bytes);
    SND_CHECK_EQ(Bits64(o.playerOffsetSeconds), Bits64(x));
    SND_CHECK_EQ(o.device, 0u);
    SND_CHECK_EQ(o.modeWord, cmd::OutputModeReserved(o.configMode, 0, 0));
    Replayed rp;
    Replay(m.rec, BaseConfig(), true, &rp);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    SND_CHECK_MSG(rp.info.leadBlocks == ExpectedSnapLead(BaseConfig()), "offset %a: leadBlocks %u", x, rp.info.leadBlocks);
    SND_CHECK(rp.reproduces);
    SND_REQUIRE(rp.states.size() >= 49u);  // the scene's 48 blocks and the closing one
    SND_CHECK_EQ(rp.states[0].latency_policy, SND_LATENCY_POLICY_DEVICE);
    SND_CHECK_MSG(Bits64(rp.states[0].latency_offset_seconds) == Bits64(x), "offset %a: replayed %a", x,
                  rp.states[0].latency_offset_seconds);
    SND_CHECK_MSG(StateDifferences(m.rec, rp) == 0u, "offset %a: %zu blocks of state differ", x, StateDifferences(m.rec, rp));
    SND_CHECK_EQ(AudioDifferences(m.rec, rp), 0u);
    // The decision does not depend on the thread's DAZ: a replayer created with FTZ/DAZ on sees the
    // subnormal offset as non-default too (a value comparison would read it as 0 there).
    for (const bool daz : {false, true}) {
      const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
      const snd_config cfg = BaseConfig();
      ll::ReplayDesc rd;
      rd.config = &cfg;
      rd.allocator = &snd::base::DefaultAllocator();
      rd.record = m.rec.bytes.data();
      rd.bytes = m.rec.bytes.size();
      ll::Replayer* r = nullptr;
      const int res = ll::Replayer::Create(rd, &r);
      const std::uint32_t lead = r != nullptr ? r->Info().leadBlocks : 0u;
      ll::Replayer::Destroy(r);
      snd::platform::RestoreFpControl(saved);
      SND_CHECK_EQ(res, SND_OK);
      SND_CHECK_MSG(lead == ExpectedSnapLead(cfg), "offset %a, DAZ %d: leadBlocks %u", x, daz ? 1 : 0, lead);
    }
  }
}

// Finding replay-3 (M8, M8c): the replay's config differs from the recorded one in one of the four
// values only: kReplayOutputConfig, ReproducesRecordedRun() false.
SND_TEST(LivelinkV12Record, EachOfTheFourConfigValuesIsCompared) {
  Recorded rec;
  RecordFromCreation(BaseConfig(), Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), &rec);
  const ll::RecordOutput o = OutputOf(rec.bytes);
  struct Change {
    const char* what;
    void (*set)(snd_config&);
  };
  const Change changes[] = {
      {"none", [](snd_config&) {}},
      {"max_binaural_voices", [](snd_config& c) { c.max_binaural_voices = c.max_binaural_voices != 0u ? 0u : 16u; }},
      {"output_profile_mode", [](snd_config& c) {
         c.output_profile_mode = c.output_profile_mode != SND_OUTPUT_PROFILE_OFF ? SND_OUTPUT_PROFILE_OFF : SND_OUTPUT_PROFILE_AUTO;
       }},
      {"binaural_quality", [](snd_config& c) {
         c.binaural_quality = c.binaural_quality != SND_BINAURAL_QUALITY_BASIC ? SND_BINAURAL_QUALITY_BASIC : SND_BINAURAL_QUALITY_PINNA;
       }},
      {"output_profile_transition_ms", [](snd_config& c) { c.output_profile_transition_ms += 1.0f; }},
  };
  for (const Change& k : changes) {
    snd_config cfg = BaseConfig();
    ll::ApplyRecordedOutputConfig(&o, &cfg);
    k.set(cfg);
    Replayed rp;
    Replay(rec, cfg, false, &rp);
    SND_REQUIRE_EQ(rp.created, SND_OK);
    const bool same = std::strcmp(k.what, "none") == 0;
    SND_CHECK_MSG(((rp.info.conditions & ll::kReplayOutputConfig) == 0u) == same, "%s: conditions 0x%x", k.what,
                  rp.info.conditions);
    if (!same) SND_CHECK_MSG(!rp.reproduces, "%s", k.what);
  }
}

// Findings protocol-4 / replay-5 / live-7 (and M16): Output after the first start Cell, or after a start
// Override in a recording without Cells, is refused by the replay (SND_ERR_CORRUPT); the reader, which
// checks no record's position, accepts both.
SND_TEST(LivelinkV12Record, OutputAfterAStartCellOrOverrideIsCorrupt) {
  auto moveOutputAfter = [](const std::vector<std::uint8_t>& bytes, std::uint32_t kind) -> std::vector<std::uint8_t> {
    const std::vector<Item> items = Items(bytes);
    const Item* out = Find(items, ll::kRecordOutput);
    const Item* after = Find(items, kind);
    SND_CHECK(out != nullptr && after != nullptr && out->at < after->at);
    if (out == nullptr || after == nullptr || out->at >= after->at) return {};
    std::vector<std::uint8_t> v;
    v.insert(v.end(), bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(out->at));
    v.insert(v.end(), bytes.begin() + static_cast<std::ptrdiff_t>(out->at + out->size),
             bytes.begin() + static_cast<std::ptrdiff_t>(after->at + after->size));
    v.insert(v.end(), bytes.begin() + static_cast<std::ptrdiff_t>(out->at),
             bytes.begin() + static_cast<std::ptrdiff_t>(out->at + out->size));
    v.insert(v.end(), bytes.begin() + static_cast<std::ptrdiff_t>(after->at + after->size), bytes.end());
    return v;
  };
  {  // start Cells, no Override
    MidRun m;
    MidRunPlan plan;
    plan.rows = true;
    plan.before = [&](Fixture&, ll::Client& c, const std::function<std::int32_t(std::uint32_t)>& ack) {
      SND_CHECK_EQ(ack(c.SetValue(OprfValue(kHpRow, co::OPRF_priority, static_cast<std::uint32_t>(ll::ValueType::U32), 3u))),
                   SND_OK);
    };
    RecordMidRunWith(plan, &m);
    const std::vector<Item> items = Items(m.rec.bytes);
    SND_REQUIRE(Find(items, ll::kRecordCell) != nullptr);
    SND_REQUIRE(Find(items, ll::kRecordOverride) == nullptr);
    SND_CHECK_EQ(ReplayCreate(m.rec.bytes), SND_OK);
    const std::vector<std::uint8_t> v = moveOutputAfter(m.rec.bytes, ll::kRecordCell);
    SND_CHECK(ReaderError(v) == ll::RecordError::None);
    SND_CHECK_EQ(ReplayCreate(v), SND_ERR_CORRUPT);
  }
  {  // a start Override, no Cell
    MidRun m;
    RecordMidRun(false, true, &m);
    const std::vector<Item> items = Items(m.rec.bytes);
    SND_REQUIRE(Find(items, ll::kRecordOverride) != nullptr);
    SND_REQUIRE(Find(items, ll::kRecordCell) == nullptr);
    SND_CHECK_EQ(ReplayCreate(m.rec.bytes), SND_OK);
    const std::vector<std::uint8_t> v = moveOutputAfter(m.rec.bytes, ll::kRecordOverride);
    SND_CHECK(ReaderError(v) == ll::RecordError::None);
    SND_CHECK_EQ(ReplayCreate(v), SND_ERR_CORRUPT);
  }
}

// Finding protocol-3: the record check of transitionMs gives the same verdict with and without
// FTZ/DAZ: a negative subnormal is below 0 (refused), -0 and +0 are 0 (accepted), and the bounds.
SND_TEST(LivelinkV12Record, OutputCheckDoesNotDependOnDaz) {
  Recorded rec;
  RecordFromCreation(BaseConfig(), Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), &rec);
  const std::vector<Item> items = Items(rec.bytes);
  const Item* out = Find(items, ll::kRecordOutput);
  SND_REQUIRE(out != nullptr);
  const ll::RecordOutput valid = OutputOf(rec.bytes);
  struct Case {
    std::uint32_t bits;
    bool ok;
  };
  const Case cases[] = {{0x80000001u, false}, {0x807FFFFFu, false}, {0x80800000u, false}, {0x80000000u, true},
                        {0x00000000u, true},  {0x00000001u, true},  {0x461C4000u, true},  {0x461C4001u, false}};
  for (const Case& k : cases) {
    ll::RecordOutput o = valid;
    std::memcpy(&o.transitionMs, &k.bits, 4);
    const std::vector<std::uint8_t> v = WithOutput(rec.bytes, *out, o);
    for (const bool daz : {false, true}) {
      const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
      const bool check = ll::CheckRecordOutput(o);
      const ll::RecordError e = ReaderError(v);
      const int replay = ReplayCreate(v);
      snd::platform::RestoreFpControl(saved);
      SND_CHECK_MSG(check == k.ok, "bits %08x, DAZ %d: CheckRecordOutput %d", k.bits, daz ? 1 : 0, check ? 1 : 0);
      SND_CHECK_MSG((e == ll::RecordError::None) == k.ok, "bits %08x, DAZ %d: reader", k.bits, daz ? 1 : 0);
      SND_CHECK_MSG((replay == SND_OK) == k.ok, "bits %08x, DAZ %d: replay %d", k.bits, daz ? 1 : 0, replay);
    }
  }
}

// Finding protocol-3 (core, WP-07's create check): the create-time output_profile_transition_ms is
// checked on its bits as well: a System created on a thread with FTZ/DAZ on refuses a negative
// subnormal as every other thread does; -0, +0 and the bounds as without DAZ.
SND_TEST(LivelinkV12Record, CreateCheckOfTheTransitionDoesNotDependOnDaz) {
  struct Case {
    std::uint32_t bits;
    bool ok;
  };
  const Case cases[] = {{0x80000001u, false}, {0x807FFFFFu, false}, {0xBF800000u, false}, {0x80000000u, true},
                        {0x00000000u, true},  {0x00000001u, true},  {0x461C4000u, true},  {0x461C4001u, false}};
  for (const Case& k : cases) {
    for (const bool daz : {false, true}) {
      snd_config cfg = BaseConfig();
      std::memcpy(&cfg.output_profile_transition_ms, &k.bits, 4);
      const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
      if (daz && snd::platform::GetCpuFeatures().denormalControl) SND_CHECK(snd::platform::FlushDenormalsEnabled());
      snd_result created = SND_OK;
      {
        Fixture f(Hooks::None, cfg);
        created = f.created;
      }
      snd::platform::RestoreFpControl(saved);
      SND_CHECK_MSG((created == SND_OK) == k.ok, "bits %08x, DAZ %d: create %d", k.bits, daz ? 1 : 0, created);
      if (!k.ok) SND_CHECK_MSG(created == SND_ERR_INVALID_ARGUMENT, "bits %08x: %d", k.bits, created);
    }
  }
}
