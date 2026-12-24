// Independent tests, protocol 1.2 (WP-10, indep_v12), after the review fixes: reply room and order on the wire
// (livelink-protocol.md §5 応答と背圧, §9.1, §9.3; CONTRACTS.md D-235) and the client's ordering of OutputState.
//
// Sizes come from the protocol structs and §9.3, not from a constant of the implementation: a frame is a 16-byte
// header plus its payload; OutputState 96 + Ack 8 = the 136-byte pair §9.3 reserves per frame read; Error 64.
//   - a burst written in one go (QueryOutput with and without bit0, OverrideOutput valid and invalid, ClearOverrides
//     with bit0, a short OverrideOutput that gets an Error) is answered completely: every bit0 seq exactly once, every
//     failure without bit0 by one Error, each OutputState before its own Ack, nothing dropped (controlDropped 0);
//   - the same with a stalled link (the tool reads nothing until the server has read more frames than the link can
//     hold replies for, then drains): every query is answered by OutputState (+ Ack) or refused with
//     SND_ERR_OUT_OF_BUDGET (§9.3), nothing is lost, the pair stays in order;
//   - the client keeps the answer of the latest query it issued: an answer to an older query (or to a seq it never
//     issued) does not replace it, and WaitOutputState(seq) is true for an answer to seq or to a later query.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "indep_v12_common.hpp"

#define V12_REQ(cond, ...)                                                  \
  do {                                                                      \
    if (!(cond)) {                                                          \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__);  \
      return;                                                               \
    }                                                                       \
  } while (0)

namespace {

using namespace v12;

constexpr std::uint32_t kFrame = ll::kFrameHeaderBytes;
static_assert(sizeof(snd_output_profile_state) == 96u && sizeof(ll::Ack) == 8u && sizeof(ll::Error) == 64u);
constexpr std::uint32_t kStateFrame = kFrame + sizeof(snd_output_profile_state);  // 112
constexpr std::uint32_t kAckFrame = kFrame + sizeof(ll::Ack);                     // 24
constexpr std::uint32_t kErrorFrame = kFrame + sizeof(ll::Error);                 // 80
static_assert(kStateFrame + kAckFrame == 136u, "§9.3: the reserved pair");

enum class Req { Query, QueryAck, Override, OverrideBad, OverrideBadNoAck, OverrideShort, Clear, Barrier };

struct Sent {
  std::uint32_t seq;
  Req kind;
};

// Reply bytes the game sends for a request when it is answered normally (derived from the sizes above).
std::uint32_t ReplyBytes(Req k) {
  switch (k) {
    case Req::Query: return kStateFrame;
    case Req::QueryAck: return kStateFrame + kAckFrame;
    case Req::Override:
    case Req::OverrideBad:
    case Req::Clear:
    case Req::Barrier: return kAckFrame;
    case Req::OverrideBadNoAck:
    case Req::OverrideShort: return kErrorFrame;
  }
  return 0;
}

void Put(std::vector<std::uint8_t>& b, ll::MessageType type, const void* p, std::uint32_t n, bool ack,
         std::uint32_t seq) {
  const std::size_t at = b.size();
  b.resize(at + kFrame + n);
  ll::EncodeHeader(b.data() + at, static_cast<std::uint16_t>(type), ack ? ll::kFrameWantsAck : 0, n, seq);
  if (n != 0u) std::memcpy(b.data() + at + kFrame, p, n);
}

void PutReq(std::vector<std::uint8_t>& b, std::vector<Sent>& sent, Req k, std::uint32_t seq) {
  switch (k) {
    case Req::Query: Put(b, ll::MessageType::QueryOutput, nullptr, 0, false, seq); break;
    case Req::QueryAck: Put(b, ll::MessageType::QueryOutput, nullptr, 0, true, seq); break;
    case Req::Override: {
      const ll::OverrideOutput m = (seq % 2u) == 0u ? HpOverride() : SpkOverride();
      Put(b, ll::MessageType::OverrideOutput, &m, sizeof(m), true, seq);
      break;
    }
    case Req::OverrideBad: {  // layout 7 > OTHER
      const ll::OverrideOutput m = Ov(1, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 7, 2, 0);
      Put(b, ll::MessageType::OverrideOutput, &m, sizeof(m), true, seq);
      break;
    }
    case Req::OverrideBadNoAck: {  // kind 32
      const ll::OverrideOutput m = Ov(1, 32, 0, 0, 0, 0);
      Put(b, ll::MessageType::OverrideOutput, &m, sizeof(m), false, seq);
      break;
    }
    case Req::OverrideShort: {  // 8 of 24 bytes (§9.1: INVALID_ARGUMENT)
      const std::uint8_t p[8] = {1, 0, 0, 0, 4, 0, 0, 0};
      Put(b, ll::MessageType::OverrideOutput, p, sizeof(p), false, seq);
      break;
    }
    case Req::Clear: Put(b, ll::MessageType::ClearOverrides, nullptr, 0, true, seq); break;
    case Req::Barrier: {
      const ll::SetValue v = lltest::BusVolume("Sfx", 0.0f);
      Put(b, ll::MessageType::SetValue, &v, sizeof(v), true, seq);
      break;
    }
  }
  sent.push_back(Sent{seq, k});
}

// The burst: a mix of every request kind, then the review's pattern (140 queries without bit0, then 40
// ClearOverrides with bit0), then a SetValue whose Ack is an applied result (§5).
std::uint32_t Burst(std::vector<std::uint8_t>& b, std::vector<Sent>& sent, std::uint32_t mixed, std::uint32_t seq) {
  static const Req kMix[10] = {Req::QueryAck,  Req::Query,         Req::Override, Req::QueryAck, Req::OverrideBad,
                               Req::Clear,     Req::OverrideShort, Req::Query,    Req::QueryAck, Req::OverrideBadNoAck};
  for (std::uint32_t i = 0; i < mixed; ++i) PutReq(b, sent, kMix[i % 10u], seq++);
  for (std::uint32_t i = 0; i < 140u; ++i) PutReq(b, sent, Req::Query, seq++);
  for (std::uint32_t i = 0; i < 40u; ++i) PutReq(b, sent, Req::Clear, seq++);
  PutReq(b, sent, Req::Barrier, seq++);
  return seq;
}

struct Peer {
  Fixture& f;
  lltest::RawPeer p;
  explicit Peer(Fixture& fx) : f(fx) {}
  bool Handshake(ll::IConnector& c) {
    if (!p.Connect(c)) return false;
    if (!p.Hello()) return false;
    return f.StepUntil(
        [&] {
          p.Pump(1);
          for (const auto& fr : p.frames)
            if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::HelloReply)) return true;
          return false;
        },
        20000, 50);
  }
};

struct Seen {
  std::uint32_t states = 0, acks = 0, errors = 0;
  std::size_t stateAt = ~std::size_t{0}, ackAt = ~std::size_t{0};
  std::int32_t ack = 12345, error = 12345;
};

// Indexes the received frames per request seq.
std::vector<Seen> Collect(const lltest::RawPeer& p, const std::vector<Sent>& sent, std::uint32_t firstSeq) {
  std::vector<Seen> s(sent.size());
  auto slot = [&](std::uint32_t seq) -> Seen* {
    if (seq < firstSeq || seq - firstSeq >= s.size()) return nullptr;
    return &s[seq - firstSeq];
  };
  for (std::size_t i = 0; i < p.frames.size(); ++i) {
    const auto& fr = p.frames[i];
    const std::uint32_t n = static_cast<std::uint32_t>(fr.payload.size());
    if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::OutputState)) {
      if (Seen* x = slot(fr.header.seq)) {
        ++x->states;
        x->stateAt = i;
      }
    } else if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::Ack)) {
      if (Seen* x = slot(fr.header.seq)) {
        ++x->acks;
        x->ackAt = i;
        x->ack = ll::ReadFixed<ll::Ack>(fr.payload.data(), n).result;
      }
    } else if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::Error)) {
      const ll::Error e = ll::ReadFixed<ll::Error>(fr.payload.data(), n);
      if (Seen* x = slot(e.seq)) {
        ++x->errors;
        x->error = e.code;
      }
    }
  }
  return s;
}

bool AllAnswered(const lltest::RawPeer& p, const std::vector<Sent>& sent, std::uint32_t firstSeq) {
  const std::vector<Seen> s = Collect(p, sent, firstSeq);
  for (std::size_t i = 0; i < sent.size(); ++i) {
    const Seen& x = s[i];
    switch (sent[i].kind) {
      case Req::Query:
        if (x.states == 0u && x.errors == 0u) return false;
        break;
      case Req::QueryAck:
      case Req::Override:
      case Req::OverrideBad:
      case Req::Clear:
      case Req::Barrier:
        if (x.acks == 0u) return false;
        break;
      case Req::OverrideBadNoAck:
      case Req::OverrideShort:
        if (x.errors == 0u) return false;
        break;
    }
  }
  return true;
}

// The checks of §5 / §9.1 / §9.3 on what arrived. `stalled`: a query may be refused with OUT_OF_BUDGET.
void CheckReplies(const char* what, const lltest::RawPeer& p, const std::vector<Sent>& sent, std::uint32_t firstSeq,
                  bool stalled, std::uint32_t* refused) {
  const std::vector<Seen> s = Collect(p, sent, firstSeq);
  std::uint32_t bad = 0, outOfOrder = 0, statesOutOfIssueOrder = 0, budget = 0;
  std::size_t lastStateAt = 0;
  bool anyState = false;
  for (std::size_t i = 0; i < sent.size(); ++i) {
    const Seen& x = s[i];
    const Sent& q = sent[i];
    bool ok = true;
    switch (q.kind) {
      case Req::Query:  // OutputState, or (stalled) one Error OUT_OF_BUDGET; never an Ack
        if (x.states == 1u) {
          ok = x.acks == 0u && x.errors == 0u;
        } else {
          ok = stalled && x.states == 0u && x.acks == 0u && x.errors == 1u && x.error == SND_ERR_OUT_OF_BUDGET;
          if (ok) ++budget;
        }
        break;
      case Req::QueryAck:  // OutputState then Ack OK, or (stalled) Ack OUT_OF_BUDGET alone
        if (x.states == 1u) {
          ok = x.acks == 1u && x.ack == SND_OK && x.errors == 0u;
          if (ok && x.ackAt < x.stateAt) ++outOfOrder;
        } else {
          ok = stalled && x.states == 0u && x.acks == 1u && x.ack == SND_ERR_OUT_OF_BUDGET && x.errors == 0u;
          if (ok) ++budget;
        }
        break;
      case Req::Override:  // accepted (§5: COMMAND_BUFFER_FULL is the tool's to resend)
      case Req::Clear:
      case Req::Barrier:
        ok = x.acks == 1u && x.errors == 0u && x.states == 0u &&
             (x.ack == SND_OK || (q.kind != Req::Barrier && x.ack == SND_ERR_COMMAND_BUFFER_FULL));
        break;
      case Req::OverrideBad:
        ok = x.acks == 1u && x.ack == SND_ERR_INVALID_ARGUMENT && x.errors == 0u;
        break;
      case Req::OverrideBadNoAck:
      case Req::OverrideShort:
        ok = x.errors == 1u && x.error == SND_ERR_INVALID_ARGUMENT && x.acks == 0u;
        break;
    }
    if (!ok) {
      if (bad < 8u)
        std::printf("%s: seq %u kind %d: states %u acks %u (result %d) errors %u (code %d)\n", what, q.seq,
                    static_cast<int>(q.kind), x.states, x.acks, x.ack, x.errors, x.error);
      ++bad;
    }
    if (x.states == 1u) {
      if (anyState && x.stateAt < lastStateAt) ++statesOutOfIssueOrder;
      lastStateAt = x.stateAt;
      anyState = true;
    }
  }
  std::printf("%s: %zu requests, %zu frames received, %u queries refused with OUT_OF_BUDGET, %u OutputStates out of "
              "issue order\n",
              what, sent.size(), p.frames.size(), budget, statesOutOfIssueOrder);
  SND_CHECK_MSG(bad == 0u, "%s: %u requests not answered as §5 / §9.1 / §9.3 say", what, bad);
  SND_CHECK_MSG(outOfOrder == 0u, "%s: %u Acks arrived before their own OutputState", what, outOfOrder);
  // Not stalled: every OutputState goes through the control queue (§9.3 "ふつうは制御の送信待ちへ"), in order.
  if (!stalled) SND_CHECK_MSG(statesOutOfIssueOrder == 0u, "%s: %u OutputStates out of order", what, statesOutOfIssueOrder);
  if (refused != nullptr) *refused = budget;
}

}  // namespace

// §5 / §9.3: a burst written at once over the memory link (the server reads it in as few reads as its budget allows):
// every answer arrives, OutputState before its own Ack, nothing dropped.
SND_TEST(IndepV12Reply, BurstIsAnsweredCompletelyAndInOrder) {
  Fixture f(Hooks::Live, Cfg());
  f.Load(V12Bank(), "a.sndb");
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  Peer t(f);
  SND_REQUIRE(t.Handshake(f.link.connector()));
  // The review's threshold with an 80-byte reservation was about 128 acked queries in one read (16 KiB control
  // queue / (136 - 80) B overdrawn per query is about 290): 400 mixed requests + 180 cover it several times.
  std::vector<std::uint8_t> bytes;
  std::vector<Sent> sent;
  const std::uint32_t first = 1000;
  Burst(bytes, sent, 400u, first);
  std::printf("burst: %zu requests, %zu bytes in one write\n", sent.size(), bytes.size());
  SND_REQUIRE(t.p.SendBytes(bytes.data(), bytes.size()));
  V12_REQ(f.StepUntil(
                      [&] {
                        t.p.Pump(1);
                        return AllAnswered(t.p, sent, first);
                      },
                      60000, 50),
                  "not every request of the burst was answered");
  t.p.Pump(5);
  CheckReplies("burst", t.p, sent, first, false, nullptr);
  const ll::ServerStats st = f.server->Stats();
  SND_CHECK_EQ(st.controlDropped, 0u);
  SND_CHECK(!t.p.closed);
  SND_CHECK(f.server->Connected());
  // Each OutputState is the 96-byte state (struct_size 96).
  for (const auto& fr : t.p.frames)
    if (fr.header.type == static_cast<std::uint16_t>(ll::MessageType::OutputState)) {
      SND_REQUIRE_EQ(fr.payload.size(), 96u);
      std::uint32_t size = 0;
      std::memcpy(&size, fr.payload.data(), 4);
      SND_CHECK_EQ(size, 96u);
    }
}

// §5 背圧 / §9.3 with a stalled link: a small memory link (8 KiB each way), the tool reads nothing until the server has
// read more frames than the link can hold the replies of (an observable: ServerStats::framesIn), then drains. Every
// query is answered by its OutputState (+ Ack) or refused with SND_ERR_OUT_OF_BUDGET; every other request is answered
// as usual; the pair stays in order; nothing is dropped.
SND_TEST(IndepV12Reply, StalledLinkLosesNothing) {
  ll::MemoryLink link;  // before the fixture: its server uses the link until the fixture stops it
  Fixture f(Hooks::Live, Cfg());
  f.Load(V12Bank(), "a.sndb");
  constexpr std::uint32_t kLink = 8u << 10;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), kLink));
  ll::ServerDesc sd;
  sd.system = f.sys;
  sd.runtime = f.rt;
  sd.allocator = &snd::base::DefaultAllocator();
  sd.acceptor = &link.acceptor();
  sd.heartbeatMs = 600000;  // no server ping competes for the control queue during the stall
  sd.timeoutMs = 600000;
  SND_REQUIRE_EQ(ll::Server::Create(sd, &f.server), SND_OK);
  SND_REQUIRE_EQ(f.server->Start(), SND_OK);
  Peer t(f);
  SND_REQUIRE(t.Handshake(link.connector()));
  std::vector<std::uint8_t> bytes;
  std::vector<Sent> sent;
  const std::uint32_t first = 5000;
  // Only the mix (no 180-frame tail): the whole burst must fit the 8 KiB tool -> game ring at once.
  std::uint32_t seq = first;
  for (std::uint32_t i = 0; i < 260u; ++i) {
    static const Req kMix[8] = {Req::QueryAck, Req::Query,    Req::QueryAck,    Req::Override,
                                Req::QueryAck, Req::Clear,    Req::OverrideShort, Req::QueryAck};
    PutReq(bytes, sent, kMix[i % 8u], seq++);
  }
  PutReq(bytes, sent, Req::Barrier, seq++);
  V12_REQ(bytes.size() <= kLink, "test assumption: the burst (%zu bytes) fits the link", bytes.size());
  // Frames whose normal replies exceed what the link holds: once the server has read that many, its sends wait.
  std::uint32_t replyBytes = 0, stallFrames = 0;
  while (stallFrames < sent.size() && replyBytes <= kLink) replyBytes += ReplyBytes(sent[stallFrames++].kind);
  SND_REQUIRE(replyBytes > kLink);
  const std::uint64_t base = f.server->Stats().framesIn;
  SND_REQUIRE(t.p.SendBytes(bytes.data(), bytes.size()));
  V12_REQ(f.StepUntil([&] { return f.server->Stats().framesIn >= base + stallFrames; }, 60000, 50),
                  "the server did not read %u frames while the tool read nothing", stallFrames);
  std::printf("stalled after the server read %llu frames (replies of the first %u exceed the %u-byte link)\n",
              static_cast<unsigned long long>(f.server->Stats().framesIn - base), stallFrames, kLink);
  SND_CHECK(t.p.frames.size() <= 1u);  // nothing read since the HelloReply
  V12_REQ(f.StepUntil(
                      [&] {
                        t.p.Pump(1);
                        return AllAnswered(t.p, sent, first);
                      },
                      60000, 50),
                  "not every request was answered after the drain");
  t.p.Pump(5);
  std::uint32_t refused = 0;
  CheckReplies("stalled", t.p, sent, first, true, &refused);
  SND_CHECK_EQ(f.server->Stats().controlDropped, 0u);
  SND_CHECK(!t.p.closed);
  f.StopServer();
}

// §9.3 / D-235 (the client): "最新" is by the order in which the Client issued the query seqs; an answer to an older
// query, or to a seq the Client never issued, does not replace the kept one (Sequences().outputStates still counts
// it); WaitOutputState(seq) is true once the kept answer is for seq or a later query.
SND_TEST(IndepV12Reply, ClientKeepsTheAnswerOfTheLatestQuery) {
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
  auto state = [](std::uint32_t tag) {
    snd_output_profile_state s{};
    s.struct_size = 96;
    s.profile = tag;
    s.change_count = tag;
    return s;
  };
  // Waits (bounded) until the client has received n OutputStates in all.
  auto received = [&](std::uint64_t n) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (c->Sequences().outputStates < n) {
      if (std::chrono::steady_clock::now() > end) return false;
      g.PumpFor(1);
    }
    return true;
  };
  auto latest = [&](std::uint32_t* seq) {
    snd_output_profile_state s{};
    *seq = 0;
    if (!c->LatestOutputState(&s, seq)) return 0u;
    return s.profile;
  };
  const std::uint32_t q1 = c->QueryOutput(false), q2 = c->QueryOutput(false), q3 = c->QueryOutput(false);
  SND_REQUIRE(q1 != 0u && q2 != 0u && q3 != 0u);
  // The newest answer first.
  const snd_output_profile_state s3 = state(3), s1 = state(1), s2 = state(2), sx = state(99);
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &s3, 96, 0, q3));
  snd_output_profile_state got{};
  SND_REQUIRE(c->WaitOutputState(q3, 20000, &got));
  SND_CHECK_EQ(got.profile, 3u);
  // An older answer arrives later: counted, not kept.
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &s1, 96, 0, q1));
  V12_REQ(received(2), "the second OutputState was not received");
  std::uint32_t seq = 0;
  SND_CHECK_EQ(latest(&seq), 3u);
  SND_CHECK_EQ(seq, q3);
  // A seq the client never issued counts as the oldest.
  std::uint32_t never = q3 + 1000u;
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &sx, 96, 0, never));
  V12_REQ(received(3), "the third OutputState was not received");
  SND_CHECK_EQ(latest(&seq), 3u);
  SND_CHECK_EQ(seq, q3);
  // WaitOutputState for an earlier query is satisfied by the answer to a later one.
  SND_CHECK(c->WaitOutputState(q1, 20000, &got));
  SND_CHECK_EQ(got.profile, 3u);
  SND_CHECK(c->WaitOutputState(q2, 20000, &got));
  SND_CHECK_EQ(got.profile, 3u);
  // A new query: not answered yet (negative check, short wait), then answered.
  const std::uint32_t q4 = c->QueryOutput(false);
  SND_REQUIRE(q4 != 0u);
  SND_CHECK(!c->WaitOutputState(q4, 50, &got));
  const snd_output_profile_state s4 = state(4);
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &s4, 96, 0, q4));
  SND_REQUIRE(c->WaitOutputState(q4, 20000, &got));
  SND_CHECK_EQ(got.profile, 4u);
  // The answer to q2 arrives last: still not kept.
  SND_REQUIRE(g.Send(ll::MessageType::OutputState, &s2, 96, 0, q2));
  V12_REQ(received(5), "the fifth OutputState was not received");
  SND_CHECK_EQ(latest(&seq), 4u);
  SND_CHECK_EQ(seq, q4);
  SND_CHECK_EQ(c->Sequences().outputStates, 5u);
  c->Stop();
  ll::Client::Destroy(c);
  g.Close();
}
