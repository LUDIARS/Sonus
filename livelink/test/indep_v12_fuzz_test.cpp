// Independent tests, protocol 1.2 (WP-10, indep_v12): fuzz and the command rules
// (livelink-protocol.md §9.1, §9.4, §9.7; CONTRACTS.md D-235). Run under SND_SANITIZE=address,undefined.
//   - random Output records: the reader, CheckRecordOutput and the replay agree with the §9.4 table and never
//     crash;
//   - random frames of the three 1.2 types to the server (and OutputState frames to the client) never crash,
//     the connection stays, every OverrideOutput with bit0 gets the Ack the §9.1 table predicts;
//   - the replay's ApplySnapshot rule equals what core's applier accepts without a warning, probed on both sides
//     at every bound of variants 2..4 (§9.7: "core の適用側が警告なしに受け取るものちょうど"); the LiveOverride rule.
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

#include "indep_v12_common.hpp"

namespace {

using namespace v12;
using indep::Tool;

struct Lcg {
  std::uint64_t s;
  std::uint32_t Next() {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<std::uint32_t>(s >> 32);
  }
};

std::uint32_t FuzzIterations(std::uint32_t base) {
  const char* e = std::getenv("SND_FUZZ_ITERATIONS");
  if (e == nullptr) return base;
  const long v = std::strtol(e, nullptr, 10);
  return v > 0 ? static_cast<std::uint32_t>(v) : base;
}

// §9.4 table, written out.
bool OracleOutput(const ll::RecordOutput& o) {
  if (o.configMode > SND_OUTPUT_PROFILE_OFF) return false;
  if (o.maxBinauralVoices > 65535u) return false;
  if (o.binauralQuality > SND_BINAURAL_QUALITY_PINNA) return false;
  if (!std::isfinite(o.transitionMs) || !(o.transitionMs >= 0.0f) || o.transitionMs > 10000.0f) return false;
  const std::uint32_t v = o.modeWord & 0xFFu, mode = (o.modeWord >> 8) & 0xFFu, kind = (o.modeWord >> 16) & 0xFFu,
                      flags = o.modeWord >> 24;
  if (v != cmd::kSnapshotVariantOutputMode || mode > SND_OUTPUT_PROFILE_OFF || kind >= 32u) return false;
  const std::uint32_t sel = cmd::kOutputModeFlagSelect, neu = cmd::kOutputModeFlagNeutral;
  if (flags == 0u) {
    if (kind != 0u || o.manualProfile != 0u) return false;
  } else if (flags == sel) {
    if (kind == 0u && o.manualProfile == 0u) return false;
  } else if (flags == (sel | neu)) {
    if (kind != 0u || o.manualProfile != 0u) return false;
  } else {
    return false;
  }
  if ((o.device & 0xFFu) >= 32u || ((o.device >> 8) & 0xFFu) >= 32u || ((o.device >> 16) & 0xFFu) > SND_SPEAKER_LAYOUT_OTHER)
    return false;
  if (!std::isfinite(o.playerOffsetSeconds) || o.playerOffsetSeconds < -1.0 || o.playerOffsetSeconds > 1.0) return false;
  return true;
}

// A field value: either random bits or one of the interesting ones.
std::uint32_t Pick(Lcg& g, std::initializer_list<std::uint32_t> edges) {
  if (g.Next() % 3u == 0u) return g.Next();
  const std::uint32_t i = g.Next() % static_cast<std::uint32_t>(edges.size());
  return *(edges.begin() + i);
}

}  // namespace

// §9.4: random Output records (field-wise edges and random bits) through the reader, CheckRecordOutput and the
// replay; a valid one is replayed for a few blocks now and then.
SND_TEST(IndepV12Fuzz, RandomOutputRecords) {

  Fixture rf(Hooks::Live, Cfg());
  std::vector<std::uint8_t> base;
  {  // a small mid-run recording
    rf.Load(V12Bank(), "a.sndb");
    rf.Steps(2);
    rf.rt->RequestRecording(true);
    for (int i = 0; i < 100 && !rf.rt->Recording(); ++i) rf.Step();
    PlayScene(rf);
    rf.Steps(6);
    rf.rt->RequestRecording(false);
    for (int i = 0; i < 100 && rf.rt->Recording(); ++i) rf.Step();
    Drain(rf, base);
  }
  std::vector<Rec> idx;
  SND_REQUIRE(Index(base, &idx));
  const Rec* out = Find(idx, ll::kRecordOutput);
  SND_REQUIRE(out != nullptr && out->bytes == 40u);
  Lcg g{0x1234567u};
  const std::uint32_t n = FuzzIterations(3000);
  std::uint32_t valid = 0, replayed = 0;
  const std::uint32_t sel = cmd::kOutputModeFlagSelect, neu = cmd::kOutputModeFlagNeutral;
  for (std::uint32_t it = 0; it < n; ++it) {
    ll::RecordOutput o{};
    if (it % 4u == 0u) {  // fully random bytes (kind kept)
      std::uint8_t raw[40];
      for (std::uint8_t& b : raw) b = static_cast<std::uint8_t>(g.Next());
      std::memcpy(&o, raw, 40);
    } else {
      // A valid record of random content, then (mostly) one or two fields set to an edge or random bits.
      o.configMode = g.Next() % 3u;
      o.maxBinauralVoices = g.Next() % 65536u;
      o.binauralQuality = g.Next() % 2u;
      o.transitionMs = float(g.Next() % 10001u);
      switch (g.Next() % 3u) {
        case 0: o.modeWord = cmd::OutputModeReserved(g.Next() % 3u, 0, 0); o.manualProfile = 0; break;
        case 1: o.modeWord = cmd::OutputModeReserved(g.Next() % 3u, g.Next() % 32u, sel); o.manualProfile = g.Next() % 2u == 0u ? 0u : g.Next() | 1u;
                if ((o.modeWord >> 16 & 0xFFu) == 0u && o.manualProfile == 0u) o.manualProfile = kHp;
                break;
        default: o.modeWord = cmd::OutputModeReserved(g.Next() % 3u, 0, sel | neu); o.manualProfile = 0; break;
      }
      o.device = cmd::PackOutputDevice(g.Next() % 32u, g.Next() % 32u, g.Next() % 7u, g.Next() % 256u);
      o.playerOffsetSeconds = (double(g.Next() % 2000001u) - 1000000.0) / 1000000.0;
      const std::uint32_t edits = g.Next() % 3u;
      for (std::uint32_t e = 0; e < edits; ++e) {
        switch (g.Next() % 8u) {
          case 0: o.configMode = Pick(g, {0, 2, 3, 0xFFFFFFFFu}); break;
          case 1: o.maxBinauralVoices = Pick(g, {0, 65535, 65536}); break;
          case 2: o.binauralQuality = Pick(g, {0, 1, 2}); break;
          case 3:
            o.transitionMs = std::bit_cast<float>(Pick(g, {0, 0x80000000u, std::bit_cast<std::uint32_t>(10000.0f),
                                                           std::bit_cast<std::uint32_t>(10000.001f), 0x7FC00000u,
                                                           0x7F800000u, std::bit_cast<std::uint32_t>(-1.0f)}));
            break;
          case 4:
            o.modeWord = cmd::OutputModeReserved(Pick(g, {0, 2, 3}), Pick(g, {0, 4, 31, 32}),
                                                 Pick(g, {0, sel, sel | neu, neu, sel | cmd::kOutputModeFlagFreeze,
                                                          sel | cmd::kOutputModeFlagSnap, 0x10}));
            break;
          case 5: o.modeWord = (o.modeWord & ~0xFFu) | (g.Next() & 0xFFu); break;
          case 6: o.device = cmd::PackOutputDevice(Pick(g, {0, 31, 32}), Pick(g, {0, 31, 32}), Pick(g, {0, 6, 7}), Pick(g, {0, 255})); break;
          default: {
            const double xs[] = {1.0, -1.0, std::nextafter(1.0, 2.0), std::nextafter(-1.0, -2.0),
                                 std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
            o.playerOffsetSeconds = xs[g.Next() % 6u];
            break;
          }
        }
      }
    }
    o.kind = ll::kRecordOutput;
    const bool expect = OracleOutput(o);
    valid += expect ? 1u : 0u;
    SND_CHECK_MSG(ll::CheckRecordOutput(o) == expect, "iteration %u: CheckRecordOutput != table", it);
    std::vector<std::uint8_t> v = base;
    std::memcpy(v.data() + out->offset, &o, 40);
    ll::RecordReader rr(v.data(), v.size());
    ll::RecordItem item;
    while (rr.Next(&item)) {
    }
    SND_CHECK_MSG((rr.Error() == ll::RecordError::None) == expect, "iteration %u: reader %s, table %d", it,
                  ll::RecordErrorName(rr.Error()), int(expect));
    snd_config cfg = lltest::Config();
    if (expect) ll::ApplyRecordedOutputConfig(&o, &cfg);
    ll::ReplayDesc d;
    d.config = &cfg;
    d.allocator = &snd::base::DefaultAllocator();
    d.record = v.data();
    d.bytes = v.size();
    ll::Replayer* rp = nullptr;
    const int r = ll::Replayer::Create(d, &rp);
    SND_CHECK_MSG(expect ? r == SND_OK : r == SND_ERR_CORRUPT, "iteration %u: Create %d, table %d", it, r, int(expect));
    if (r == SND_OK && (valid % 64u) == 1u) {  // replay some of the valid ones
      Fixture rg(Hooks::Replay, cfg, rp);
      rg.Load(V12Bank(), "a.sndb");
      rp->Start();
      rg.Steps(static_cast<std::uint32_t>(rp->Blocks()) + 1u);
      SND_CHECK(rp->Finished());
      for (float x : rg.all) SND_REQUIRE(std::isfinite(x));
      ++replayed;
    }
    ll::Replayer::Destroy(rp);
  }
  std::printf("%u Output records, %u valid, %u replayed\n", n, valid, replayed);
  SND_CHECK(valid > n / 20u);
  SND_CHECK(replayed > 0u);
}

// §9.1 / §2: random frames of the three 1.2 types (sizes 0..64, random flags and bytes) never break the game end;
// the connection stays; every OverrideOutput with bit0 is answered by the Ack the §9.1 table predicts.
SND_TEST(IndepV12Fuzz, RandomFramesToTheGame) {
  Fixture f(Hooks::Live, Cfg());
  f.Load(V12Bank(), "a.sndb");
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  lltest::RawPeer p;
  SND_REQUIRE(p.Connect(f.link.connector()));
  SND_REQUIRE(p.Hello());
  SND_REQUIRE(f.StepUntil([&] {
    p.Pump(1);
    for (const auto& fr : p.frames)
      if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::HelloReply)) return true;
    return false;
  }, 20000, 50));
  Lcg g{99u};
  const std::uint32_t n = FuzzIterations(1500);
  struct Expect {
    std::uint32_t seq;
    std::int32_t result;
  };
  std::vector<Expect> expects;
  std::uint32_t seq = 100;
  for (std::uint32_t it = 0; it < n; ++it) {
    const std::uint32_t k = g.Next() % 3u;
    const ll::MessageType type = k == 0 ? ll::MessageType::OverrideOutput
                                 : k == 1 ? ll::MessageType::QueryOutput
                                          : ll::MessageType::OutputState;
    std::uint32_t size = g.Next() % 65u;
    if (type == ll::MessageType::OverrideOutput && g.Next() % 2u == 0u) size = 24;
    std::vector<std::uint8_t> payload(size);
    for (std::uint8_t& b : payload) b = static_cast<std::uint8_t>(g.Next());
    if (type == ll::MessageType::OverrideOutput && size >= 24u && g.Next() % 2u == 0u) {  // mostly-valid fields
      const ll::OverrideOutput m = Ov(g.Next() % 3u, g.Next() % 34u, g.Next() % 34u, g.Next() % 8u, g.Next() % 10u, g.Next());
      std::memcpy(payload.data(), &m, 24);
    }
    const bool ack = type == ll::MessageType::OverrideOutput && (g.Next() % 2u == 0u);
    ++seq;
    SND_REQUIRE(p.Send(type, payload.data(), size, ack ? ll::kFrameWantsAck : 0, seq));
    if (ack) {
      std::int32_t expect = SND_ERR_INVALID_ARGUMENT;
      if (size >= 24u) expect = ll::CheckOverrideOutput(ll::ReadFixed<ll::OverrideOutput>(payload.data(), size));
      expects.push_back(Expect{seq, expect});
    }
    if (it % 64u == 63u) {  // let the game catch up (the barrier is a SetValue with an applied Ack)
      const ll::SetValue v = lltest::BusVolume("Sfx", 0.0f);
      ++seq;
      SND_REQUIRE(p.Send(ll::MessageType::SetValue, &v, sizeof(v), ll::kFrameWantsAck, seq));
      const std::uint32_t b = seq;
      SND_REQUIRE(f.StepUntil([&] {
        p.Pump(1);
        for (const auto& fr : p.frames)
          if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::Ack) && fr.header.seq == b) return true;
        return false;
      }, 60000, 50));
      SND_REQUIRE(!p.closed);
    }
  }
  const ll::SetValue v = lltest::BusVolume("Sfx", 0.0f);
  SND_REQUIRE(p.Send(ll::MessageType::SetValue, &v, sizeof(v), ll::kFrameWantsAck, ++seq));
  const std::uint32_t last = seq;
  SND_REQUIRE(f.StepUntil([&] {
    p.Pump(1);
    for (const auto& fr : p.frames)
      if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::Ack) && fr.header.seq == last) return true;
    return false;
  }, 60000, 50));
  SND_CHECK(!p.closed);
  SND_CHECK(f.server->Connected());
  std::uint32_t wrong = 0, missing = 0;
  for (const Expect& e : expects) {
    std::uint32_t found = 0;
    for (const auto& fr : p.frames) {
      if (fr.header.type != static_cast<std::uint16_t>(ll::MessageType::Ack) || fr.header.seq != e.seq) continue;
      ++found;
      const auto a = ll::ReadFixed<ll::Ack>(fr.payload.data(), static_cast<std::uint32_t>(fr.payload.size()));
      if (a.result != e.result) {
        ++wrong;
        if (wrong < 5u) std::printf("seq %u: Ack %d, expected %d\n", e.seq, a.result, e.result);
      }
    }
    if (found != 1u) ++missing;
  }
  SND_CHECK_EQ(wrong, 0u);
  SND_CHECK_EQ(missing, 0u);
  SND_CHECK(expects.size() > 50u);
  for (float x : f.all) SND_REQUIRE(std::isfinite(x));
}

// The client end: random OutputState frames (any size) never crash the client; a later well-formed one is kept.
SND_TEST(IndepV12Fuzz, RandomOutputStateFramesToTheClient) {
  ll::MemoryLink link;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 20));
  ll::ClientDesc d = lltest::MemoryClient(link);
  d.autoReconnect = false;
  ll::Client* c = nullptr;
  SND_REQUIRE_EQ(ll::Client::Create(d, &c), SND_OK);
  SND_REQUIRE_EQ(c->Start(), SND_OK);
  s7::RawGame g;
  SND_REQUIRE(g.Accept(link.acceptor()));
  const s7::RawGame::Frame* h = g.WaitFor(ll::MessageType::Hello);
  SND_REQUIRE(h != nullptr);
  ll::HelloReply hr{};
  hr.protocolMajor = 1;
  hr.protocolMinor = 2;
  hr.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
  hr.runtimeBuildHash = lltest::kProjectHash;
  hr.sampleRate = 48000;
  hr.blockSize = 256;
  SND_REQUIRE(g.Send(ll::MessageType::HelloReply, &hr, sizeof(hr), 0, h->header.seq));
  SND_REQUIRE(c->WaitReady(20000));
  Lcg r{7u};
  for (std::uint32_t i = 0; i < FuzzIterations(400); ++i) {
    std::vector<std::uint8_t> payload(r.Next() % 200u);
    for (std::uint8_t& b : payload) b = static_cast<std::uint8_t>(r.Next());
    SND_REQUIRE(g.Send(ll::MessageType::OutputState, payload.data(), static_cast<std::uint32_t>(payload.size()),
                       static_cast<std::uint16_t>(r.Next() & 1u), r.Next()));
    if (i % 50u == 0u) g.PumpFor(1);
  }
  const std::uint32_t q = c->QueryOutput(false);
  SND_REQUIRE(q != 0u);
  snd_output_profile_state st{};
  st.struct_size = 96;
  st.profile = kSpk;
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &st, sizeof(st), 0, q));
  snd_output_profile_state got{};
  SND_CHECK(c->WaitOutputState(q, 20000, &got));
  SND_CHECK_EQ(std::memcmp(&got, &st, sizeof(st)), 0);
  c->Stop();
  ll::Client::Destroy(c);
  g.Close();
}

namespace {

// Core's side of an ApplySnapshot: a System whose replay tap (core.hpp LiveTap::replay) hands it one arena with
// the probe command; its event tap counts the warnings core posts. True if core took the command without a warning.
struct CoreProbe {
  snd_config cfg = Cfg();
  snd::mock::MemoryFileSystem fs;
  snd::mock::DeterministicJobSystem jobs;
  coretest::TestSampleKind sample;
  snd::source::SourceKindSet kinds{};
  snd::core::System* sys = nullptr;
  std::vector<std::uint8_t> arena;
  bool pending = false;
  std::uint32_t warnings = 0;
  std::vector<float> out;
  static bool Replay(void* u, snd::BlockIndex block, snd::core::LiveArenaView* next) noexcept {
    auto* p = static_cast<CoreProbe*>(u);
    if (!p->pending) return false;
    p->pending = false;
    *next = snd::core::LiveArenaView{};
    next->producer = snd::kInvalidSlot;
    next->appliedBlock = block;
    next->normal = p->arena.data();
    next->normalBytes = static_cast<std::uint32_t>(p->arena.size());
    return true;
  }
  static void Event(void* u, const snd::notify::EventRecord& r) noexcept {
    if (r.type == static_cast<std::uint16_t>(snd::notify::EventType::Warning)) ++static_cast<CoreProbe*>(u)->warnings;
  }
  CoreProbe() {
    kinds.kinds[static_cast<int>(snd::SourceKind::Sample)] = &sample;
    snd::core::CoreDesc d;
    d.config = &cfg;
    d.allocator = &snd::base::DefaultAllocator();
    d.sources = &kinds;
    d.jobs = &jobs;
    d.bankFileSystem = &fs;
    d.rtWorkerRealtimePriority = false;
    d.liveTap.user = this;
    d.liveTap.replay = &Replay;
    d.liveTap.event = &Event;
    if (snd::core::System::Create(d, &sys) == SND_OK) out.resize(std::size_t{sys->BlockFrames()} * sys->OutputChannels());
  }
  ~CoreProbe() { snd::core::System::Destroy(sys); }
  CoreProbe(const CoreProbe&) = delete;
  CoreProbe& operator=(const CoreProbe&) = delete;
  void Step() {
    sys->Update();
    sys->RenderBlock(out.data());
  }
  int AcceptsWithoutWarning(const cmd::ApplySnapshot& c) {
    if (sys == nullptr) return -1;
    Step();
    warnings = 0;
    arena.clear();
    PutCommand(arena, cmd::CommandType::ApplySnapshot, c);
    pending = true;
    Step();
    if (pending) return -1;  // the tap was not asked
    return warnings == 0u ? 1 : 0;
  }
};

bool RuleAccepts(const cmd::ApplySnapshot& c, const ll::CommandLimits& lim) {
  cmd::CommandHeader h{};
  h.type = static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot);
  h.sizeBytes = static_cast<std::uint16_t>((sizeof(h) + sizeof(c) + 7u) & ~7u);
  std::uint8_t payload[sizeof(cmd::ApplySnapshot)];
  std::memcpy(payload, &c, sizeof(c));
  return ll::CheckCommand(h, payload, lim);
}

cmd::ApplySnapshot Snap(std::uint32_t snapshot, std::uint32_t weightBits, std::uint32_t timeBits, std::uint32_t reserved) {
  return cmd::ApplySnapshot{snapshot, std::bit_cast<float>(weightBits), std::bit_cast<float>(timeBits), reserved};
}

}  // namespace

// §9.7: the replay's ApplySnapshot rule accepts exactly what core's applier takes without a warning, for every
// variant 2..4 at and beyond each bound; unknown variants and 0 / 1 with other bits set are refused (core drops them);
// variants 0 / 1 keep the 1.1 rule (finite weight).
SND_TEST(IndepV12Fuzz, ApplySnapshotRuleEqualsTheApplier) {
  CoreProbe core;
  SND_REQUIRE(core.sys != nullptr);
  const ll::CommandLimits lim = ll::LimitsOf(core.cfg);
  std::vector<cmd::ApplySnapshot> probes;
  const std::uint32_t weights[] = {0u, 0x80000000u, 0x3F800000u, 0x7FC00000u};
  for (std::uint32_t kind : {0u, 31u, 32u, 255u})
    for (std::uint32_t tr : {0u, 31u, 32u})
      for (std::uint32_t lay : {0u, 6u, 7u})
        for (std::uint32_t ch : {0u, 8u, 9u, 255u})
          for (std::uint32_t w : weights)
            for (std::uint32_t t : {0u, 0x80000000u, 0x3F800000u})
              probes.push_back(Snap(kind, w, t, cmd::OutputDeviceReserved(tr, lay, ch)));
  for (std::uint32_t mode : {0u, 2u, 3u})
    for (std::uint32_t kind : {0u, 1u, 31u, 32u})
      for (std::uint32_t flags = 0; flags <= 17u; ++flags)
        for (std::uint32_t snap : {0u, 5u})
          for (std::uint32_t w : {0u, 0x80000000u})
            for (std::uint32_t t : {0u, 0x3F800000u})
              probes.push_back(Snap(snap, w, t, cmd::OutputModeReserved(mode, kind, flags == 17u ? 0x80u : flags)));
  const double xs[] = {0.0, -0.0, 0.1, -0.1, 1.0, -1.0, std::nextafter(1.0, 2.0), std::nextafter(-1.0, -2.0), 2.0,
                       std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::denorm_min()};
  for (double x : xs)
    for (std::uint32_t hi : {0u, 0x100u, 0x01000000u})
      for (std::uint32_t t : {0u, 0x80000000u, 0x3F800000u}) {
        cmd::ApplySnapshot c = cmd::LatencyOffsetCommand(x);
        c.reserved |= hi;
        c.timeSeconds = std::bit_cast<float>(t);
        probes.push_back(c);
      }
  for (std::uint32_t r : {5u, 6u, 0x7Fu, 0xFFu, 0x100u, 0x101u, 0xFF00u, 0x105u}) probes.push_back(Snap(0, 0, 0, r));
  std::uint32_t mismatches = 0, recorded = 0, warned = 0, taken = 0;
  for (const cmd::ApplySnapshot& c : probes) {
    const int coreOk = core.AcceptsWithoutWarning(c);
    if (coreOk < 0) continue;  // the tap was not asked (reported below)
    ++recorded;
    warned += coreOk == 0 ? 1u : 0u;
    taken += coreOk == 1 && (c.reserved & 0xFFu) >= 2u && (c.reserved & 0xFFu) <= 4u ? 1u : 0u;
    const std::uint32_t variant = c.reserved & 0xFFu;
    const bool known = variant >= 2u && variant <= 4u;
    const bool expect = known && coreOk == 1;
    const bool rule = RuleAccepts(c, lim);
    if (rule != expect) {
      ++mismatches;
      if (mismatches <= 20u)
        std::printf("mismatch: snapshot %u weight 0x%08x time 0x%08x reserved 0x%08x: rule %d, core %d\n", c.snapshot,
                    std::bit_cast<std::uint32_t>(c.weight), std::bit_cast<std::uint32_t>(c.timeSeconds), c.reserved,
                    int(rule), coreOk);
    }
  }
  std::printf("%u probes, %u applied, %u warned by core, %u taken by core, %u mismatches\n",
              static_cast<unsigned>(probes.size()), recorded, warned, taken, mismatches);
  SND_CHECK(warned > 100u);  // the probe sees core's warnings
  SND_CHECK(taken > 40u);
  SND_CHECK_EQ(recorded, static_cast<std::uint32_t>(probes.size()));
  SND_CHECK_EQ(mismatches, 0u);
  // Variants 0 / 1: a weight in [0, 1] is accepted, NaN refused. Before 1.4 any finite weight was
  // (the 1.1 rule; weight -1 with variant 1 was accepted), 1.4 (D-245) refuses one outside [0, 1].
  SND_CHECK(RuleAccepts(Snap(HashId("S"), 0x3F800000u, 0u, 0u), lim));
  SND_CHECK(RuleAccepts(Snap(HashId("S"), 0x00000000u, 0x3F800000u, 1u), lim));
  SND_CHECK(!RuleAccepts(Snap(HashId("S"), 0xBF800000u, 0x3F800000u, 1u), lim));
  SND_CHECK(!RuleAccepts(Snap(HashId("S"), 0x40000000u, 0u, 0u), lim));
  SND_CHECK(!RuleAccepts(Snap(HashId("S"), 0x7FC00000u, 0u, 0u), lim));
  SND_CHECK(!RuleAccepts(Snap(HashId("S"), 0x7FC00000u, 0u, 1u), lim));
}

// §9.7: LiveOverride kinds up to OutputDevice; for OutputDevice the value is a device within the OverrideOutput
// ranges (channels <= 8) and there is no target.
SND_TEST(IndepV12Fuzz, LiveOverrideRule) {
  const ll::CommandLimits lim = ll::LimitsOf(lltest::Config());
  auto check = [&](const cmd::LiveOverride& o) {
    cmd::CommandHeader h{};
    h.type = static_cast<std::uint16_t>(cmd::CommandType::LiveOverride);
    h.sizeBytes = static_cast<std::uint16_t>((sizeof(h) + sizeof(o) + 7u) & ~7u);
    std::uint8_t payload[sizeof(cmd::LiveOverride)];
    std::memcpy(payload, &o, sizeof(o));
    return ll::CheckCommand(h, payload, lim);
  };
  const std::uint32_t od = static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice);
  for (std::uint32_t kind : {0u, 31u, 32u})
    for (std::uint32_t tr : {0u, 31u, 32u})
      for (std::uint32_t lay : {0u, 6u, 7u})
        for (std::uint32_t ch : {0u, 8u, 9u, 255u})
          for (std::uint32_t en : {0u, 1u})
            for (std::uint32_t id : {0u, 0xFFFFFFFFu}) {
              cmd::LiveOverride o{};
              o.kind = od;
              o.id = id;
              o.value = cmd::PackOutputDevice(kind, tr, lay, ch);
              o.enable = en;
              const bool expect = kind < 32u && tr < 32u && lay <= 6u && ch <= 8u;
              SND_CHECK_MSG(check(o) == expect, "OutputDevice %u/%u/%u/%u enable %u: rule %d", kind, tr, lay, ch, en,
                            int(check(o)));
              o.target = snd::HandleRef{1u, 1u};
              SND_CHECK_MSG(!check(o), "OutputDevice with a target accepted");
            }
  for (std::uint32_t k : {4u, 5u, 0xFFFFFFFFu}) {
    cmd::LiveOverride o{};
    o.kind = k;
    o.enable = 1;
    SND_CHECK_MSG(!check(o), "LiveOverride kind %u accepted", k);
  }
}
