// Independent tests, protocol 1.2 (WP-10, indep_v12): constants, frames, malformed messages and the
// version matrix (livelink-protocol.md §2, §3, §9.1, §9.3, §9.7; CONTRACTS.md D-235).
// Expected values come from the specification tables, never from the implementation.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "indep_v12_common.hpp"

namespace {

using namespace v12;
using indep::Tool;

// A raw tool end with its own Hello (any minor), driven while the game renders.
struct Peer {
  Fixture& f;
  lltest::RawPeer p;
  explicit Peer(Fixture& fx) : f(fx) {}
  bool Connect(std::uint16_t minor) {
    if (!p.Connect(f.link.connector())) return false;
    ll::Hello h{};
    h.protocolMajor = ll::kProtocolMajor;
    h.protocolMinor = minor;
    h.role = static_cast<std::uint32_t>(ll::Role::Tool);
    h.projectBuildHash = lltest::kProjectHash;
    if (!p.Send(ll::MessageType::Hello, &h, sizeof(h), 0, 1)) return false;
    const auto* r = Wait(ll::MessageType::HelloReply, 1);
    if (r == nullptr) return false;
    reply = ll::ReadFixed<ll::HelloReply>(r->payload.data(), static_cast<std::uint32_t>(r->payload.size()));
    return true;
  }
  // First received frame of `type` (and seq, unless ~0u), rendering meanwhile; null on timeout.
  const lltest::RawPeer::Frame* Wait(ll::MessageType type, std::uint32_t seq = ~0u, std::uint32_t ms = 20000) {
    const lltest::RawPeer::Frame* hit = nullptr;
    f.StepUntil(
        [&] {
          p.Pump(1);
          for (const auto& fr : p.frames)
            if (fr.header.type == static_cast<std::uint16_t>(type) && (seq == ~0u || fr.header.seq == seq)) {
              hit = &fr;
              return true;
            }
          return false;
        },
        ms, 50);
    return hit;
  }
  std::size_t IndexOf(ll::MessageType type, std::uint32_t seq) const {
    for (std::size_t i = 0; i < p.frames.size(); ++i)
      if (p.frames[i].header.type == static_cast<std::uint16_t>(type) && p.frames[i].header.seq == seq) return i;
    return ~std::size_t{0};
  }
  std::int32_t AckOf(std::uint32_t seq) {
    const auto* a = Wait(ll::MessageType::Ack, seq);
    if (a == nullptr) return 12345;
    return ll::ReadFixed<ll::Ack>(a->payload.data(), static_cast<std::uint32_t>(a->payload.size())).result;
  }
  // SetValue barrier (see v12::Barrier).
  bool Barrier(std::uint32_t seq) {
    const ll::SetValue v = lltest::BusVolume("Sfx", 0.0f);
    return p.Send(ll::MessageType::SetValue, &v, sizeof(v), ll::kFrameWantsAck, seq) && AckOf(seq) == SND_OK;
  }
  ll::HelloReply reply{};
};

struct Game {
  Fixture f{Hooks::Live, Cfg()};
  Game() {
    f.Load(V12Bank(), "a.sndb");
    f.StartServer();
  }
};

}  // namespace

// §9.1, §9.8, FINAL §1.5: ids, sizes, minors; earlier values unchanged (§3: additions only).
SND_TEST(IndepV12Protocol, ConstantsOfTheSpecification) {
  SND_CHECK_EQ(ll::kProtocolMajor, 1u);
  SND_CHECK_EQ(ll::kProtocolMinor, 2u);
  SND_CHECK_EQ(static_cast<std::uint32_t>(ll::MessageType::OverrideOutput), 0x001Du);
  SND_CHECK_EQ(static_cast<std::uint32_t>(ll::MessageType::QueryOutput), 0x001Eu);
  SND_CHECK_EQ(static_cast<std::uint32_t>(ll::MessageType::OutputState), 0x010Du);
  SND_CHECK_EQ(sizeof(ll::OverrideOutput), 24u);
  SND_CHECK_EQ(sizeof(snd_output_profile_state), 96u);
  SND_CHECK_EQ(ll::FixedPayloadBytes(ll::MessageType::OverrideOutput), 24u);
  SND_CHECK_EQ(ll::FixedPayloadBytes(ll::MessageType::QueryOutput), 0u);
  SND_CHECK_EQ(ll::FixedPayloadBytes(ll::MessageType::OutputState), 96u);
  for (ll::MessageType t : {ll::MessageType::OverrideOutput, ll::MessageType::QueryOutput, ll::MessageType::OutputState}) {
    SND_CHECK_EQ(ll::MinorOf(t), 2u);
    SND_CHECK(ll::IsKnown(static_cast<std::uint16_t>(t)));
  }
  // The payload table of §9.1: offsets 0, 4, ..., 20.
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, enable), 0u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, deviceKind), 4u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, transport), 8u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, layout), 12u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, channels), 16u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, profile), 20u);
  // Record Output (§7 table): u32 kind, configMode, maxBinauralVoices, binauralQuality, f32 transitionMs, u32 modeWord,
  // manualProfile, device, f64 playerOffsetSeconds = 40 bytes.
  SND_CHECK_EQ(ll::kRecordOutput, 9u);
  SND_CHECK_EQ(sizeof(ll::RecordOutput), 40u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, configMode), 4u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, maxBinauralVoices), 8u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, binauralQuality), 12u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, transitionMs), 16u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, modeWord), 20u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, manualProfile), 24u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, device), 28u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, playerOffsetSeconds), 32u);
  // Earlier values keep their meaning.
  SND_CHECK_EQ(static_cast<std::uint32_t>(ll::MessageType::ReloadBank), 0x001Cu);
  SND_CHECK_EQ(static_cast<std::uint32_t>(ll::MessageType::ReloadStatus), 0x010Cu);
  SND_CHECK_EQ(ll::kRecordOverride, 8u);
  SND_CHECK_EQ(ll::MinorOf(ll::MessageType::SetValue), 0u);
  SND_CHECK_EQ(ll::MinorOf(ll::MessageType::OverrideParam), 0u);
  SND_CHECK_EQ(ll::MinorOf(ll::MessageType::QueryBanks), 1u);
  SND_CHECK_EQ(ll::MinorOf(ll::MessageType::BankList), 1u);
  SND_CHECK_EQ(ll::FixedPayloadBytes(ll::MessageType::OverrideParam), 16u);
  // The next free ids stay unknown (the unknown-message rule of §2 still has a probe).
  SND_CHECK(!ll::IsKnown(0x001Fu));
  SND_CHECK(!ll::IsKnown(0x010Eu));
  // 1.2 adds no profiler bit.
  SND_CHECK_EQ(ll::ProfilerMaskOf(2), ll::ProfilerMaskOf(1));
  // D-229: the override kind and its packing.
  SND_CHECK_EQ(static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice), 3u);
  SND_CHECK_EQ(cmd::PackOutputDevice(4, 2, 2, 2), 0x02020204u);
}

// §9.1 OverrideOutput range table: every field at its bound is accepted, one above is refused; profile any.
SND_TEST(IndepV12Protocol, CheckOverrideOutputAtEveryBound) {
  const ll::OverrideOutput ok = Ov(1, 31, 31, SND_SPEAKER_LAYOUT_OTHER, 8, 0xFFFFFFFFu);
  SND_CHECK_EQ(ll::CheckOverrideOutput(ok), SND_OK);
  SND_CHECK_EQ(ll::CheckOverrideOutput(Ov(0, 0, 0, 0, 0, 0)), SND_OK);
  ll::OverrideOutput m = ok;
  m.enable = 2;
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  m = ok;
  m.enable = 0xFFFFFFFFu;
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  m = ok;
  m.deviceKind = 32;
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  m = ok;
  m.transport = 32;
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  m = ok;
  m.layout = 7;
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  m = ok;
  m.channels = 9;
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  m = ok;
  m.channels = 256;  // would alias 0 once packed into a byte
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  m = ok;
  m.deviceKind = 0x100u + SND_DEVICE_KIND_HEADPHONES;  // would alias HEADPHONES once packed
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
  for (std::uint32_t p : {0u, 1u, 0x80000000u, 0xFFFFFFFFu}) {
    m = ok;
    m.profile = p;
    SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_OK);
  }
  // enable 0 is checked like enable 1 (the whole message is validated).
  m = ok;
  m.enable = 0;
  m.channels = 9;
  SND_CHECK_EQ(ll::CheckOverrideOutput(m), SND_ERR_INVALID_ARGUMENT);
}

// §9.1: a shorter OverrideOutput is refused (the exception to "missing bytes are 0"), every field beyond its
// bound is refused, and either way nothing changes; a longer one is read as its first 24 bytes (§3).
SND_TEST(IndepV12Protocol, MalformedOverrideOutputChangesNothing) {
  Game g;
  Peer t(g.f);
  SND_REQUIRE(t.Connect(2));
  SND_CHECK_EQ(t.reply.protocolMinor, 2u);
  SND_CHECK_EQ(t.reply.status, static_cast<std::uint32_t>(ll::HelloStatus::Accepted));
  SND_REQUIRE(t.Barrier(2));
  const snd_output_profile_state before = State(g.f);
  SND_CHECK(!Has(before, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE));
  std::uint32_t seq = 10;
  const ll::OverrideOutput hp = HpOverride();
  // Short with an Ack request: Ack(INVALID_ARGUMENT).
  for (std::uint32_t n : {0u, 4u, 20u, 23u}) {
    SND_REQUIRE(t.p.Send(ll::MessageType::OverrideOutput, &hp, n, ll::kFrameWantsAck, ++seq));
    SND_CHECK_MSG(t.AckOf(seq) == SND_ERR_INVALID_ARGUMENT, "short OverrideOutput of %u bytes", n);
  }
  // Short without an Ack request: Error(INVALID_ARGUMENT, seq) (§5: "bit0 が無いものは失敗のときだけ Error").
  SND_REQUIRE(t.p.Send(ll::MessageType::OverrideOutput, &hp, 23, 0, ++seq));
  const auto* e = t.Wait(ll::MessageType::Error, seq);
  SND_REQUIRE(e != nullptr);
  const auto err = ll::ReadFixed<ll::Error>(e->payload.data(), static_cast<std::uint32_t>(e->payload.size()));
  SND_CHECK_EQ(err.code, SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(err.seq, seq);
  // Each field beyond its bound.
  const ll::OverrideOutput bad[] = {Ov(2, 4, 2, 2, 2, 0), Ov(1, 32, 2, 2, 2, 0), Ov(1, 4, 32, 2, 2, 0),
                                    Ov(1, 4, 2, 7, 2, 0), Ov(1, 4, 2, 2, 9, 0)};
  for (const ll::OverrideOutput& b : bad) {
    SND_REQUIRE(t.p.Send(ll::MessageType::OverrideOutput, &b, sizeof(b), ll::kFrameWantsAck, ++seq));
    SND_CHECK_MSG(t.AckOf(seq) == SND_ERR_INVALID_ARGUMENT, "fields %u %u %u %u %u", b.enable, b.deviceKind,
                  b.transport, b.layout, b.channels);
  }
  SND_REQUIRE(t.Barrier(++seq));
  const snd_output_profile_state after = State(g.f);
  SND_CHECK_MSG(SameState(before, after), "before %s\nafter  %s", Describe(before).c_str(), Describe(after).c_str());
  // Longer: the first 24 bytes count, the rest is ignored.
  std::uint8_t longer[40] = {};
  std::memcpy(longer, &hp, sizeof(hp));
  for (std::size_t i = 24; i < sizeof(longer); ++i) longer[i] = 0xEE;
  SND_REQUIRE(t.p.Send(ll::MessageType::OverrideOutput, longer, sizeof(longer), ll::kFrameWantsAck, ++seq));
  SND_CHECK_EQ(t.AckOf(seq), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return Has(State(g.f), SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }));
  const snd_output_profile_state s = State(g.f);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(s.device_channels, 2u);
  SND_CHECK_EQ(s.profile, kHp);
}

// §9.1 / §9.3: QueryOutput's payload is not read; the answer is OutputState (96 bytes, struct_size 96, the
// QueryOutput's seq), followed by the Ack when bit0 is set.
SND_TEST(IndepV12Protocol, QueryOutputWithPayloadIsAnsweredThenAcked) {
  Game g;
  Peer t(g.f);
  SND_REQUIRE(t.Connect(2));
  SND_REQUIRE(Headphones(g.f) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return State(g.f).profile == kHp; }));
  const std::uint8_t junk[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
  SND_REQUIRE(t.p.Send(ll::MessageType::QueryOutput, junk, sizeof(junk), ll::kFrameWantsAck, 77));
  SND_CHECK_EQ(t.AckOf(77), SND_OK);
  const std::size_t is = t.IndexOf(ll::MessageType::OutputState, 77), ia = t.IndexOf(ll::MessageType::Ack, 77);
  SND_REQUIRE(is != ~std::size_t{0});
  SND_CHECK(is < ia);
  const auto& fr = t.p.frames[is];
  SND_REQUIRE_EQ(fr.payload.size(), 96u);
  snd_output_profile_state st{};
  std::memcpy(&st, fr.payload.data(), 96);
  SND_CHECK_EQ(st.struct_size, 96u);
  SND_CHECK_EQ(st.profile, kHp);
  SND_CHECK_EQ(st.device_kind, SND_DEVICE_KIND_HEADPHONES);
  // Without bit0: the answer only, no Ack.
  SND_REQUIRE(t.p.Send(ll::MessageType::QueryOutput, nullptr, 0, 0, 78));
  SND_REQUIRE(t.Wait(ll::MessageType::OutputState, 78) != nullptr);
  SND_REQUIRE(t.Barrier(79));
  SND_CHECK_EQ(t.IndexOf(ll::MessageType::Ack, 78), ~std::size_t{0});
}

// §9.1: OutputState sent by the tool is answered with Error like every other game -> tool type; the connection
// stays. §2 / §3: unknown ids (the next free ones) are skipped without an answer even with bit0.
SND_TEST(IndepV12Protocol, WrongDirectionAndUnknownIdsKeepTheConnection) {
  Game g;
  Peer t(g.f);
  SND_REQUIRE(t.Connect(2));
  snd_output_profile_state fake{};
  fake.struct_size = 96;
  SND_REQUIRE(t.p.Send(ll::MessageType::OutputState, &fake, sizeof(fake), 0, 40));
  SND_CHECK(t.Wait(ll::MessageType::Error, 40) != nullptr);
  const std::uint8_t pad[24] = {};
  SND_REQUIRE(t.p.Send(static_cast<ll::MessageType>(0x001Fu), pad, sizeof(pad), ll::kFrameWantsAck, 41));
  SND_REQUIRE(t.p.Send(static_cast<ll::MessageType>(0x010Eu), pad, sizeof(pad), ll::kFrameWantsAck, 42));
  SND_REQUIRE(t.p.Send(ll::MessageType::QueryOutput, nullptr, 0, ll::kFrameWantsAck, 43));
  SND_CHECK_EQ(t.AckOf(43), SND_OK);
  SND_REQUIRE(t.Barrier(44));
  SND_CHECK(!t.p.closed);
  SND_CHECK(g.f.server->Connected());
  for (std::uint32_t s : {41u, 42u}) {
    SND_CHECK_MSG(t.IndexOf(ll::MessageType::Ack, s) == ~std::size_t{0}, "an Ack for unknown seq %u", s);
    SND_CHECK_MSG(t.IndexOf(ll::MessageType::Error, s) == ~std::size_t{0}, "an Error for unknown seq %u", s);
  }
}

// §9.3: the answer is System::GetOutputProfileState at the time of the query (the latest rendered block); the
// client keeps the latest (LatestOutputState / WaitOutputState / ClientSequences::outputStates).
SND_TEST(IndepV12Protocol, ClientQueryEqualsTheCoreState) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_CHECK(t.c->Supports(ll::MessageType::OverrideOutput));
  SND_CHECK(t.c->Supports(ll::MessageType::QueryOutput));
  snd_output_profile_state none{};
  SND_CHECK(!t.c->LatestOutputState(&none));
  SND_CHECK_EQ(t.c->Sequences().outputStates, 0u);
  SND_REQUIRE(Speaker(g.f) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] {
    const auto s = State(g.f);
    return s.profile == kSpk && !Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  // Nothing renders while the query is answered: the answer equals the state of the last block.
  const snd_output_profile_state local = State(g.f);
  const std::uint32_t q = t.c->QueryOutput(true);
  SND_REQUIRE(q != 0u);
  snd_output_profile_state got{};
  SND_REQUIRE(t.c->WaitOutputState(q, 20000, &got));
  SND_CHECK_MSG(SameState(local, got), "local %s\ngot   %s", Describe(local).c_str(), Describe(got).c_str());
  SND_CHECK_EQ(got.device_latency_seconds, local.device_latency_seconds);  // the fixture's device latency is fixed
  SND_CHECK_EQ(got.timing_latency_seconds, local.timing_latency_seconds);
  std::uint32_t replySeq = 0;
  snd_output_profile_state latest{};
  SND_CHECK(t.c->LatestOutputState(&latest, &replySeq));
  SND_CHECK_EQ(replySeq, q);
  SND_CHECK_EQ(t.c->Sequences().outputStates, 1u);
  SND_CHECK_EQ(t.Ack(q), SND_OK);
  // Values of the authored row SpkRow (built-in speaker): PAN, OFFSET_ONLY -10 ms, COMPACT_SPEAKER at 0.5.
  SND_CHECK_EQ(got.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(got.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(got.latency_policy, SND_LATENCY_POLICY_OFFSET_ONLY);
  SND_CHECK_EQ(got.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(got.stage_amount, 0.5f);
  SND_CHECK_NEAR(got.latency_offset_seconds, -0.010, 1e-6);
  SND_CHECK_NEAR(got.timing_latency_seconds, -0.010, 1e-6);  // OFFSET_ONLY: the device latency is not added
}

// §3 / §9.7: a 1.2 client sends neither request to a game of minor 0 or 1 (sender returns 0, Supports false,
// nothing on the wire); against minor 2 it sends the 24 bytes as given.
SND_TEST(IndepV12Protocol, ClientAgainstOlderAndCurrentGames) {
  for (std::uint16_t minor : {std::uint16_t{0}, std::uint16_t{1}, std::uint16_t{2}}) {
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
    const auto hello = ll::ReadFixed<ll::Hello>(h->payload.data(), static_cast<std::uint32_t>(h->payload.size()));
    SND_CHECK_EQ(hello.protocolMinor, 2u);  // the client names its own minor
    ll::HelloReply hr{};
    hr.protocolMajor = 1;
    hr.protocolMinor = minor;
    hr.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
    hr.runtimeBuildHash = lltest::kProjectHash;
    hr.sampleRate = 48000;
    hr.blockSize = 256;
    SND_REQUIRE(g.Send(ll::MessageType::HelloReply, &hr, sizeof(hr), 0, h->header.seq));
    SND_REQUIRE(c->WaitReady(20000));
    SND_CHECK_EQ(c->PeerMinor(), minor);
    const bool v12 = minor >= 2u;
    SND_CHECK_EQ(c->Supports(ll::MessageType::OverrideOutput), v12);
    SND_CHECK_EQ(c->Supports(ll::MessageType::QueryOutput), v12);
    const ll::OverrideOutput m = Ov(1, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT, SND_SPEAKER_LAYOUT_SURROUND_5,
                                    6, 0xABCDEF01u);
    const std::uint32_t so = c->OverrideOutput(m, true);
    const std::uint32_t sq = c->QueryOutput(false);
    SND_CHECK_EQ(so != 0u, v12);
    SND_CHECK_EQ(sq != 0u, v12);
    // A 1.0 message after them: everything the client sent before it has arrived once it arrives.
    c->SetValue(lltest::BusVolume("Sfx", -6.0f), false);
    SND_REQUIRE(g.WaitFor(ll::MessageType::SetValue, 20000) != nullptr);
    std::uint32_t overrides = 0, queries = 0;
    for (const auto& fr : g.frames) {
      if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::OverrideOutput)) {
        ++overrides;
        SND_CHECK_EQ(fr.header.seq, so);
        SND_CHECK_EQ(fr.header.flags & ll::kFrameWantsAck, ll::kFrameWantsAck);
        SND_REQUIRE_EQ(fr.payload.size(), 24u);
        SND_CHECK_EQ(std::memcmp(fr.payload.data(), &m, 24), 0);
      }
      if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::QueryOutput)) {
        ++queries;
        SND_CHECK_EQ(fr.header.seq, sq);
        SND_CHECK_EQ(fr.payload.size(), 0u);
      }
    }
    SND_CHECK_MSG(overrides == (v12 ? 1u : 0u), "minor %u: %u OverrideOutput frames", minor, overrides);
    SND_CHECK_MSG(queries == (v12 ? 1u : 0u), "minor %u: %u QueryOutput frames", minor, queries);
    if (v12) {  // the client takes an OutputState answer and keeps the latest
      snd_output_profile_state st{};
      st.struct_size = 96;
      st.device_kind = SND_DEVICE_KIND_HDMI;
      st.change_count = 7;
      SND_REQUIRE(g.Send(ll::MessageType::OutputState, &st, sizeof(st), 0, sq));
      snd_output_profile_state got{};
      SND_CHECK(c->WaitOutputState(sq, 20000, &got));
      SND_CHECK_EQ(std::memcmp(&got, &st, sizeof(st)), 0);
    }
    c->Stop();
    ll::Client::Destroy(c);
    g.Close();
  }
}

// §9.7: tools of minor 0 and 1 work unchanged against the 1.2 game (Accepted; earlier requests answered) and
// never receive a 1.2 type (OutputState only answers QueryOutput).
SND_TEST(IndepV12Protocol, OlderToolsAgainstTheGame) {
  for (std::uint16_t minor : {std::uint16_t{0}, std::uint16_t{1}}) {
    Game g;
    Peer t(g.f);
    SND_REQUIRE(t.Connect(minor));
    SND_CHECK_EQ(t.reply.protocolMajor, 1u);
    SND_CHECK_EQ(t.reply.protocolMinor, 2u);
    SND_CHECK_EQ(t.reply.status, static_cast<std::uint32_t>(ll::HelloStatus::Accepted));
    ll::SetProfilerMask pm{ll::ProfilerMaskOf(minor), 30};
    SND_REQUIRE(t.p.Send(ll::MessageType::SetProfilerMask, &pm, sizeof(pm), ll::kFrameWantsAck, 2));
    SND_CHECK_EQ(t.AckOf(2), SND_OK);
    ll::OverrideParam op{HashId("Knob"), 1, 0.5f, 0};
    SND_REQUIRE(t.p.Send(ll::MessageType::OverrideParam, &op, sizeof(op), ll::kFrameWantsAck, 3));
    SND_CHECK_EQ(t.AckOf(3), SND_OK);
    // The game switches profiles meanwhile (an OutputProfile event goes to the event log; §9.6).
    SND_REQUIRE(Headphones(g.f) == SND_OK);
    SND_REQUIRE(Until(g.f, [&] { return State(g.f).profile == kHp; }));
    SND_REQUIRE(t.Barrier(4));
    SND_REQUIRE(t.Barrier(5));
    for (const auto& fr : t.p.frames) {
      SND_CHECK_MSG(ll::MinorOf(static_cast<ll::MessageType>(fr.header.type)) <= minor,
                    "minor %u tool received type 0x%04x", minor, fr.header.type);
    }
    SND_CHECK(g.f.server->Connected());
  }
}
