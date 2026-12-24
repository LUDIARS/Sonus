// Helpers of the protocol 1.2 tests (livelink/test/livelink_v12_*.cpp): device emulation
// (OverrideOutput), the output-state query, live OPRF cells, the recording record Output and the
// replay start state (WP-10, D-235 / D-239). Built on the protocol 1.1 helpers and the integration
// fixture (tests/integration/livelink_fixture.hpp), included unchanged.
//
// Bank "Live" of these tests: the fixture's DevBank (buses Sfx -> Master, "dc" constant, events
// "Tone" / "Blip", parameter "Knob") plus a deterministic noise asset, a 3D event "Noise3d" (looped)
// and, when asked, OPRF rows:
//   "HpRow"  kindMask HEADPHONES, spatial PAN, stage COMPACT_SPEAKER 0.5, transition 20 ms
//   "TvRow"  kindMask HDMI, spatial PAN, stage TELEVISION 1.0, transition not authored
// and, when asked (snapRows), a snapshot "Quiet" (Sfx -12 dB) and three rows on kinds whose built-in is
// neutral (every other field INHERIT):
//   "SnapRow"  kindMask SPEAKERS, snapshot Quiet, transition 20 ms
//   "LongRow"  kindMask LINE_OUT, no snapshot, transition 1000 ms
//   "ShortRow" kindMask EXTERNAL_DAC, no snapshot, transition 0 ms (the shortest fade)
#ifndef SND_LIVELINK_TEST_V12_COMMON_HPP
#define SND_LIVELINK_TEST_V12_COMMON_HPP

#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

#include "livelink_v11_common.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/livelink/command_check.hpp"
#include "snd/types.h"

namespace v12 {

using namespace v11;
namespace co = bf::col;

inline constexpr snd::Id kHpRow = HashId("HpRow");
inline constexpr snd::Id kTvRow = HashId("TvRow");
inline constexpr snd::Id kNoise3d = HashId("Noise3d");
inline constexpr snd::Id kQuietSnap = HashId("Quiet");
inline constexpr snd::Id kSnapRow = HashId("SnapRow");
inline constexpr snd::Id kLongRow = HashId("LongRow");
inline constexpr snd::Id kShortRow = HashId("ShortRow");
inline constexpr std::uint32_t kNoiseFrames = 4800;

inline std::uint32_t Bit(std::uint32_t v) { return 1u << v; }

// Deterministic noise (32-bit LCG; exact in float: k / 2^23 scaled into [-0.25, 0.25)).
inline std::vector<float> NoiseSamples() {
  std::vector<float> v(kNoiseFrames);
  std::uint32_t s = 0x1234567u;
  for (float& x : v) {
    s = s * 1664525u + 1013904223u;
    x = static_cast<float>(static_cast<std::int32_t>(s >> 9) - (1 << 22)) / static_cast<float>(1 << 24);
  }
  return v;
}

// hpSpatial / hpLatency / hpStage: the HpRow's enum values (an unknown value, above the last one the
// live rule accepts, is accepted by the bank checker and read as INHERIT); knobScope: PARM "Knob"
// scopeMask when not 0. The defaults give the bank described above.
inline std::vector<std::uint8_t> ProfileBank(bool rows, std::uint32_t hpSpatial = SND_SPATIAL_MODE_PAN,
                                             std::uint32_t hpLatency = SND_LATENCY_POLICY_INHERIT,
                                             std::uint32_t hpStage = SND_OUTPUT_STAGE_COMPACT_SPEAKER,
                                             std::uint32_t knobScope = 0u, bool snapRows = false) {
  bt::BankWriter w;
  bt::TableBuilder ev(bf::chunk::EVNT), tr(bf::chunk::TRAK), cl(bf::chunk::CLIP), bu(bf::chunk::BUSS),
      as(bf::chunk::ASST), pa(bf::chunk::PARM), op(bf::chunk::OPRF);
  std::uint32_t r = bu.AddRow();
  bu.U32(co::BUSS_id, r, HashId("Sfx"));
  bu.U32(co::BUSS_parent, r, 1u);
  bu.U32(co::BUSS_channels, r, 2u);
  r = bu.AddRow();
  bu.U32(co::BUSS_id, r, HashId("Master"));
  bu.U32(co::BUSS_parent, r, bf::kNone);
  bu.U32(co::BUSS_channels, r, 2u);
  bu.U32(co::BUSS_flags, r, bf::kBusMaster);
  std::vector<std::uint8_t> wave((4800 + kNoiseFrames) * sizeof(float));
  for (std::size_t i = 0; i < 4800; ++i) std::memcpy(wave.data() + i * 4, &kDc, 4);
  const std::vector<float> noise = NoiseSamples();
  std::memcpy(wave.data() + 4800 * 4, noise.data(), noise.size() * 4);
  auto asset = [&](const char* name, std::uint64_t offset, std::uint64_t frames) {
    const std::uint32_t a = as.AddRow();
    as.U32(co::ASST_id, a, HashId(name));
    as.U32(co::ASST_loadForm, a, 0);
    as.U32(co::ASST_codec, a, SND_CODEC_PCM_F32);
    as.U32(co::ASST_channels, a, 1);
    as.U32(co::ASST_sampleRate, a, 48000);
    as.U64(co::ASST_totalFrames, a, frames);
    as.U32(co::ASST_blockAlign, a, 4);
    as.U32(co::ASST_framesPerPacket, a, 1);
    as.U64(co::ASST_dataOffset, a, offset);
    as.U64(co::ASST_dataBytes, a, frames * 4u);
  };
  asset("dc", 0, 4800);
  asset("noise", 4800 * 4, kNoiseFrames);
  auto event = [&](const char* name, std::uint32_t loopCount, std::uint32_t assetRow, std::uint32_t flags) {
    const std::uint32_t e = ev.AddRow();
    ev.U32(co::EVNT_id, e, HashId(name));
    ev.U32(co::EVNT_trackFirst, e, tr.rows());
    ev.U32(co::EVNT_trackCount, e, 1u);
    ev.U32(co::EVNT_bus, e, 0u);
    ev.U32(co::EVNT_flags, e, flags);
    const std::uint32_t t = tr.AddRow();
    tr.U32(co::TRAK_event, t, e);
    tr.U32(co::TRAK_clipFirst, t, cl.rows());
    tr.U32(co::TRAK_clipCount, t, 1u);
    const std::uint32_t k = cl.AddRow();
    cl.U32(co::CLIP_kind, k, 0u);
    cl.U32(co::CLIP_target, k, assetRow);
    cl.U32(co::CLIP_loopCount, k, loopCount);
  };
  event("Tone", 0u, 0u, 0u);
  event("Blip", 1u, 0u, 0u);
  event("Noise3d", 0u, 1u, bf::kEvent3D);
  r = pa.AddRow();
  pa.U32(co::PARM_id, r, HashId("Knob"));
  pa.F32(co::PARM_maxValue, r, 1.0f);
  if (knobScope != 0u) pa.U32(co::PARM_scopeMask, r, knobScope);
  auto row = [&](snd::Id id, std::uint32_t kindMask, std::uint32_t spatial, std::uint32_t latency, std::uint32_t stage,
                 float amount, float transitionMs, snd::Id snapshot = 0u) {
    const std::uint32_t o = op.AddRow();
    op.U32(co::OPRF_id, o, id);
    op.U32(co::OPRF_kindMask, o, kindMask);
    op.U32(co::OPRF_transportMask, o, 0u);
    op.U32(co::OPRF_layoutMask, o, 0u);
    op.U32(co::OPRF_snapshot, o, snapshot);
    op.U32(co::OPRF_spatialMode, o, spatial);
    op.U32(co::OPRF_latencyPolicy, o, latency);
    op.F32(co::OPRF_latencyOffsetMs, o, 0.0f);
    op.U32(co::OPRF_stagePreset, o, stage);
    op.F32(co::OPRF_stageAmount, o, amount);
    op.F32(co::OPRF_transitionMs, o, transitionMs);
    op.U32(co::OPRF_priority, o, 0u);
    op.U32(co::OPRF_flags, o, 0u);
  };
  if (rows) {
    row(kHpRow, Bit(SND_DEVICE_KIND_HEADPHONES), hpSpatial, hpLatency, hpStage, 0.5f, 20.0f);
    row(kTvRow, Bit(SND_DEVICE_KIND_HDMI), SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_INHERIT, SND_OUTPUT_STAGE_TELEVISION,
        1.0f, -1.0f);
  }
  if (snapRows) {
    row(kSnapRow, Bit(SND_DEVICE_KIND_SPEAKERS), SND_SPATIAL_MODE_INHERIT, SND_LATENCY_POLICY_INHERIT,
        SND_OUTPUT_STAGE_INHERIT, 1.0f, 20.0f, kQuietSnap);
    row(kLongRow, Bit(SND_DEVICE_KIND_LINE_OUT), SND_SPATIAL_MODE_INHERIT, SND_LATENCY_POLICY_INHERIT,
        SND_OUTPUT_STAGE_INHERIT, 1.0f, 1000.0f);
    row(kShortRow, Bit(SND_DEVICE_KIND_EXTERNAL_DAC), SND_SPATIAL_MODE_INHERIT, SND_LATENCY_POLICY_INHERIT,
        SND_OUTPUT_STAGE_INHERIT, 1.0f, 0.0f);
  }
  w.AddTable(ev);
  w.AddTable(tr);
  w.AddTable(cl);
  w.AddTable(bu);
  w.AddTable(as);
  w.AddBlob(bf::chunk::WAVE, wave);
  w.AddTable(pa);
  if (rows || snapRows) w.AddTable(op);
  if (snapRows) {
    bt::TableBuilder sn(bf::chunk::SNAP), sv(bf::chunk::SNPV);
    const std::uint32_t q = sn.AddRow(), v = sv.AddRow();
    sn.U32(co::SNAP_id, q, kQuietSnap);
    sn.U32(co::SNAP_valueFirst, q, 0u);
    sn.U32(co::SNAP_valueCount, q, 1u);
    sv.U32(co::SNPV_targetKind, v, 0u);  // bus volume of row 0 (Sfx)
    sv.U32(co::SNPV_targetRow, v, 0u);
    sv.U32(co::SNPV_paramIndex, v, 0u);
    sv.F32(co::SNPV_value, v, -12.0f);
    w.AddTable(sn);
    w.AddTable(sv);
  }
  bt::BankHeaderInfo hi;
  hi.bankId = kBankId;
  hi.projectBuildHash = kProjectHash;
  hi.flags |= bf::kFileDevBuild;
  return w.Finish(hi);
}

inline snd::core::profile::DeviceInput Dev(std::uint32_t kind, std::uint32_t transport = 0, std::uint32_t layout = 0,
                                           std::uint32_t channels = 0) {
  snd::core::profile::DeviceInput d;
  d.kind = kind;
  d.transport = transport;
  d.layout = layout;
  d.channels = channels;
  return d;
}

inline ll::OverrideOutput Pretend(std::uint32_t kind, std::uint32_t transport = SND_DEVICE_TRANSPORT_ANALOG,
                                  std::uint32_t layout = SND_SPEAKER_LAYOUT_STEREO, std::uint32_t channels = 2,
                                  snd::Id profile = 0, std::uint32_t enable = 1) {
  return ll::OverrideOutput{enable, kind, transport, layout, channels, profile};
}

inline snd_output_profile_state StateOf(const snd::core::System& sys) {
  snd_output_profile_state s{};
  SND_CHECK_EQ(sys.GetOutputProfileState(&s), SND_OK);
  return s;
}

inline bool SameState(const snd_output_profile_state& a, const snd_output_profile_state& b) {
  return std::memcmp(&a, &b, sizeof(a)) == 0;
}

// Destroys a client on every way out of a scope, a failed SND_REQUIRE included (round 2, item 47: a client left
// running after its fixture's link was destroyed crashed a later test when it reconnected). Declare it after
// everything the client uses (the fixture, the link) so that the client goes first; Destroy() ends it early.
struct ClientGuard {
  ll::Client*& c;
  void Destroy() noexcept {
    ll::Client::Destroy(c);
    c = nullptr;
  }
  ~ClientGuard() { Destroy(); }
};

// A game (core System with the live runtime, the bank above, a server) and a 1.2 client.
struct Game {
  Fixture f;
  ll::Client* client = nullptr;
  // bank: the bank to load instead of ProfileBank(rows).
  explicit Game(const snd_config& cfg = Config(), bool rows = true, ll::ServerDesc sd = {},
                const std::vector<std::uint8_t>* bank = nullptr)
      : f(Hooks::Live, cfg) {
    f.Load(bank != nullptr ? *bank : ProfileBank(rows));
    SND_REQUIRE_EQ(f.StartServer(sd), SND_OK);
    SND_REQUIRE_EQ(ll::Client::Create(MemoryClient(f.link), &client), SND_OK);
    SND_REQUIRE_EQ(client->Start(), SND_OK);
    SND_REQUIRE(f.StepUntil([&] { return client->State() == ll::ClientState::Ready && f.server->Connected(); }));
  }
  ~Game() {
    ll::Client::Destroy(client);
    f.StopServer();
  }
  Game(const Game&) = delete;
  Game& operator=(const Game&) = delete;
  std::int32_t Ack(std::uint32_t seq) {
    std::int32_t r = 1;
    if (seq == 0u) return 2;
    if (!f.StepUntil([&] { return client->TakeAck(seq, &r); })) return 3;
    return r;
  }
  snd_output_profile_state State() const { return StateOf(*f.sys); }
  // Renders until the profile state satisfies pred (bounded; false on timeout).
  template <class Pred>
  bool Until(Pred&& pred) {
    return f.StepUntil([&] { return pred(State()); }, 20000, 50);
  }
  bool Settled() {
    return Until([](const snd_output_profile_state& s) { return (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u; });
  }
  // QueryOutput without rendering: the reply is the state of the last rendered block.
  bool Query(snd_output_profile_state* out) {
    const std::uint32_t seq = client->QueryOutput();
    if (seq == 0u) return false;
    return client->WaitOutputState(seq, 20000, out);
  }
};

}  // namespace v12

#endif  // SND_LIVELINK_TEST_V12_COMMON_HPP
