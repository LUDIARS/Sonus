// Independent tests of the live link protocol 1.2 (WP-10, indep_v12): helpers.
//
// Written from spec/interface/livelink-protocol.md §9 (and §3, §5, §7), CONTRACTS.md D-235 / D-239,
// FINAL.md (F5, F6, §1.5, §1.6, seams S12 / S13), STATUS.md §5 (the counting rule of
// change_count, the 07 / 10 corrections), bank-format.md (OPRF) and the declarations of
// livelink_protocol.hpp, client.hpp, record_format.hpp, replayer.hpp, runtime.hpp, commands.hpp
// and types.h. Not from the implementation of the live link (livelink/src) or core/src/live_link.cpp.
// Reuses the integration fixture (tests/integration/livelink_fixture.hpp,
// indep_livelink_common.hpp) and the 1.1 helpers (indep_s7_common.hpp) unchanged.
//
// V12Bank (bank "Live", kProjectHash, dev build):
//   BUSS  "Sfx" -> "Master" (stereo)
//   ASST  "dc" (mono, kDc, 4800 frames, loops), "sine" (mono, 500 Hz, 4800 frames = 50 periods)
//   EVNT  "Tone" (2D, dc, loops), "Side" (3D, sine, loops)
//   PARM  "Knob"
//   OPRF  kHp     headphones           -> BINAURAL, DEVICE_PLUS_OFFSET +20 ms, stage OFF, amount 1, transition -1
//         kSpk    built-in speaker     -> PAN, OFFSET_ONLY -10 ms, COMPACT_SPEAKER, amount 0.5, transition -1
//         kForced virtual (only forced) -> PAN, DEVICE, TELEVISION, amount 0.25, transition 30 ms
// Every expected value below comes from these authored numbers and the documents, never from a
// value the implementation printed.
#ifndef SND_LIVELINK_TEST_INDEP_V12_COMMON_HPP
#define SND_LIVELINK_TEST_INDEP_V12_COMMON_HPP

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "indep_s7_common.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/livelink/command_check.hpp"
#include "snd/livelink/record_format.hpp"
#include "snd/livelink/replayer.hpp"

namespace v12 {

namespace bf = snd::bank_format;
namespace bt = snd::buildtool;
namespace ll = snd::livelink;
namespace cmd = snd::cmd;
namespace P = snd::core::profile;
using snd::HashId;
using lltest::Fixture;
using lltest::Hooks;

inline const snd::Id kHp = HashId("HpRow");
inline const snd::Id kSpk = HashId("SpkRow");
inline const snd::Id kForced = HashId("Forced");
inline constexpr std::uint32_t K(std::uint32_t kind) { return 1u << kind; }

struct ORow {
  snd::Id id;
  std::uint32_t kindMask, spatial, latency;
  float offsetMs;
  std::uint32_t stage;
  float amount, transitionMs;
};
inline std::vector<ORow> DefaultRows() {
  return {
      {kHp, K(SND_DEVICE_KIND_HEADPHONES), SND_SPATIAL_MODE_BINAURAL, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, 20.0f,
       SND_OUTPUT_STAGE_OFF, 1.0f, -1.0f},
      {kSpk, K(SND_DEVICE_KIND_BUILTIN_SPEAKER), SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_OFFSET_ONLY, -10.0f,
       SND_OUTPUT_STAGE_COMPACT_SPEAKER, 0.5f, -1.0f},
      {kForced, K(SND_DEVICE_KIND_VIRTUAL), SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE, 0.0f,
       SND_OUTPUT_STAGE_TELEVISION, 0.25f, 30.0f},
  };
}

inline std::vector<std::uint8_t> V12Bank(const std::vector<ORow>& rows = DefaultRows()) {
  namespace c = bf::col;
  bt::BankWriter w;
  bt::TableBuilder ev(bf::chunk::EVNT), tr(bf::chunk::TRAK), cl(bf::chunk::CLIP), bu(bf::chunk::BUSS),
      as(bf::chunk::ASST), pa(bf::chunk::PARM), op(bf::chunk::OPRF);
  std::uint32_t r = bu.AddRow();
  bu.U32(c::BUSS_id, r, HashId("Sfx"));
  bu.U32(c::BUSS_parent, r, 1u);
  bu.U32(c::BUSS_channels, r, 2u);
  r = bu.AddRow();
  bu.U32(c::BUSS_id, r, HashId("Master"));
  bu.U32(c::BUSS_parent, r, bf::kNone);
  bu.U32(c::BUSS_channels, r, 2u);
  bu.U32(c::BUSS_flags, r, bf::kBusMaster);
  constexpr std::size_t kFrames = 4800;
  std::vector<std::uint8_t> wave(2 * kFrames * sizeof(float));
  for (std::size_t i = 0; i < kFrames; ++i) {
    const float dc = lltest::kDc;
    const float s = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 500.0 * double(i) / 48000.0));
    std::memcpy(wave.data() + i * 4, &dc, 4);
    std::memcpy(wave.data() + (kFrames + i) * 4, &s, 4);
  }
  auto asset = [&](const char* name, std::uint64_t offset) {
    const std::uint32_t a = as.AddRow();
    as.U32(c::ASST_id, a, HashId(name));
    as.U32(c::ASST_loadForm, a, 0);
    as.U32(c::ASST_codec, a, SND_CODEC_PCM_F32);
    as.U32(c::ASST_channels, a, 1);
    as.U32(c::ASST_sampleRate, a, 48000);
    as.U64(c::ASST_totalFrames, a, kFrames);
    as.U32(c::ASST_blockAlign, a, 4);
    as.U32(c::ASST_framesPerPacket, a, 1);
    as.U64(c::ASST_dataOffset, a, offset);
    as.U64(c::ASST_dataBytes, a, kFrames * 4u);
  };
  asset("dc", 0);
  asset("sine", kFrames * 4u);
  auto event = [&](const char* name, std::uint32_t assetRow, std::uint32_t flags) {
    const std::uint32_t e = ev.AddRow();
    ev.U32(c::EVNT_id, e, HashId(name));
    ev.U32(c::EVNT_trackFirst, e, tr.rows());
    ev.U32(c::EVNT_trackCount, e, 1u);
    ev.U32(c::EVNT_bus, e, 0u);
    ev.U32(c::EVNT_flags, e, flags);
    const std::uint32_t t = tr.AddRow();
    tr.U32(c::TRAK_event, t, e);
    tr.U32(c::TRAK_clipFirst, t, cl.rows());
    tr.U32(c::TRAK_clipCount, t, 1u);
    const std::uint32_t k = cl.AddRow();
    cl.U32(c::CLIP_kind, k, 0u);
    cl.U32(c::CLIP_target, k, assetRow);
    cl.U32(c::CLIP_loopCount, k, 0u);
  };
  event("Tone", 0u, 0u);
  event("Side", 1u, bf::kEvent3D);
  r = pa.AddRow();
  pa.U32(c::PARM_id, r, HashId("Knob"));
  pa.F32(c::PARM_maxValue, r, 1.0f);
  for (const ORow& o : rows) {
    const std::uint32_t i = op.AddRow();
    op.U32(c::OPRF_id, i, o.id);
    op.U32(c::OPRF_kindMask, i, o.kindMask);
    op.U32(c::OPRF_transportMask, i, 0u);
    op.U32(c::OPRF_layoutMask, i, 0u);
    op.U32(c::OPRF_snapshot, i, 0u);
    op.U32(c::OPRF_spatialMode, i, o.spatial);
    op.U32(c::OPRF_latencyPolicy, i, o.latency);
    op.F32(c::OPRF_latencyOffsetMs, i, o.offsetMs);
    op.U32(c::OPRF_stagePreset, i, o.stage);
    op.F32(c::OPRF_stageAmount, i, o.amount);
    op.F32(c::OPRF_transitionMs, i, o.transitionMs);
    op.U32(c::OPRF_priority, i, 0u);
    op.U32(c::OPRF_flags, i, 0u);
  }
  w.AddTable(ev);
  w.AddTable(tr);
  w.AddTable(cl);
  w.AddTable(bu);
  w.AddTable(as);
  w.AddBlob(bf::chunk::WAVE, wave);
  w.AddTable(pa);
  if (!rows.empty()) w.AddTable(op);
  bt::BankHeaderInfo hi;
  hi.bankId = lltest::kBankId;
  hi.projectBuildHash = lltest::kProjectHash;
  hi.flags |= bf::kFileDevBuild;
  return w.Finish(hi);
}

// The fixture's config with the profile fields stated (transition 40 ms).
inline snd_config Cfg(std::uint32_t mode = SND_OUTPUT_PROFILE_AUTO, std::uint32_t binaural = 16u,
                      std::uint32_t quality = SND_BINAURAL_QUALITY_PINNA, float transitionMs = 40.0f) {
  snd_config c = lltest::Config();
  c.output_profile_mode = mode;
  c.max_binaural_voices = binaural;
  c.binaural_quality = quality;
  c.output_profile_transition_ms = transitionMs;
  return c;
}

inline snd_output_profile_state State(const Fixture& f) {
  snd_output_profile_state s{};
  s.struct_size = sizeof(s);
  f.sys->GetOutputProfileState(&s);
  return s;
}
inline bool Has(const snd_output_profile_state& s, std::uint32_t flag) { return (s.flags & flag) != 0u; }

inline snd_result Dev(Fixture& f, std::uint32_t kind, std::uint32_t transport, std::uint32_t layout,
                      std::uint32_t channels) {
  P::DeviceInput d;
  d.kind = kind;
  d.transport = transport;
  d.layout = layout;
  d.channels = channels;
  return f.sys->SetOutputDevice(d);
}
inline snd_result Headphones(Fixture& f) {
  return Dev(f, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2);
}
inline snd_result Speaker(Fixture& f) {
  return Dev(f, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2);
}

inline ll::OverrideOutput Ov(std::uint32_t enable, std::uint32_t kind, std::uint32_t transport, std::uint32_t layout,
                             std::uint32_t channels, std::uint32_t profile) {
  ll::OverrideOutput m{};
  m.enable = enable;
  m.deviceKind = kind;
  m.transport = transport;
  m.layout = layout;
  m.channels = channels;
  m.profile = profile;
  return m;
}
inline ll::OverrideOutput HpOverride(std::uint32_t profile = 0u) {
  return Ov(1, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2, profile);
}
inline ll::OverrideOutput SpkOverride(std::uint32_t profile = 0u) {
  return Ov(1, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2, profile);
}

// Listener at the origin facing +z; an emitter at the right side; plays "Side" (3D) and "Tone" (2D).
inline void PlayScene(Fixture& f) {
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  f.sys->SetListener(0, &l);
  const snd_emitter_handle e = f.sys->CreateEmitter();
  const snd_vec3 p{2, 0, 1}, fw{0, 0, 1}, v{};
  f.sys->SetTransform(e, &p, &fw, &v);
  f.sys->Play(HashId("Side"), e, nullptr);
  f.sys->Play(HashId("Tone"), snd_emitter_handle{0}, nullptr);
}

// Renders (bounded by a generous wall-clock limit only as a safety net) until pred(); the caller
// names the failure.
template <class Pred>
bool Until(Fixture& f, Pred&& pred, std::uint32_t ms = 20000) {
  return f.StepUntil(pred, ms, 50);
}

// SetValue barrier: a SetValue's Ack carries the result the audio thread applied (protocol §5), and
// applied results arrive in seq order; so once it is taken, every command the server recorded
// before it has been applied and the block it was applied in has been rendered completely (the
// predicate runs between blocks on the rendering thread).
inline bool Barrier(indep::Tool& t) {
  const std::uint32_t seq = t.c->SetValue(lltest::BusVolume("Sfx", 0.0f), true);
  return seq != 0u && t.Ack(seq) == SND_OK;
}

// Equal except the two latency fields sampled at the time of the query (§9.3).
inline bool SameState(const snd_output_profile_state& a, const snd_output_profile_state& b) {
  return std::memcmp(&a, &b, offsetof(snd_output_profile_state, device_latency_seconds)) == 0 &&
         std::memcmp(&a.latency_offset_seconds, &b.latency_offset_seconds, sizeof(double)) == 0;
}
// Equal except transition_seconds and change_count (the documented replay limit, §9.5).
inline bool SameStateButSwitch(snd_output_profile_state a, snd_output_profile_state b) {
  a.transition_seconds = b.transition_seconds = 0.0f;
  a.change_count = b.change_count = 0u;
  return SameState(a, b);
}
inline std::string Describe(const snd_output_profile_state& s) {
  char b[400];
  std::snprintf(b, sizeof(b),
                "mode %u src %u prof %08x dev %u/%u/%u/%u snap %u req %u eff %u lat %u stage %u amt %g tr %g fl 0x%x "
                "cc %u off %.9g",
                s.mode, s.source, s.profile, s.device_kind, s.device_transport, s.device_layout, s.device_channels,
                s.snapshot, s.spatial_requested, s.spatial_effective, s.latency_policy, s.stage,
                double(s.stage_amount), double(s.transition_seconds), s.flags, s.change_count,
                s.latency_offset_seconds);
  return b;
}

// --- recordings -------------------------------------------------------------------------------
// Drains the runtime's record ring (end marker removed) into `out`.
inline void Drain(Fixture& f, std::vector<std::uint8_t>& out) {
  std::uint32_t n = 0;
  while (f.rt->records().Next(&n)) {
    std::vector<std::uint8_t> m(n);
    f.rt->records().Copy(0, m.data(), n);
    f.rt->records().Pop();
    std::uint32_t kind = 0;
    std::memcpy(&kind, m.data(), 4);
    if (kind == ll::kRecordEndMarker) continue;
    out.insert(out.end(), m.begin(), m.end());
  }
}

struct Rec {
  std::uint64_t offset = 0, bytes = 0;
  std::uint32_t kind = 0;
};
// Offsets of the records of a valid stream (empty + false if the reader stops with an error).
inline bool Index(const std::vector<std::uint8_t>& s, std::vector<Rec>* out) {
  ll::RecordReader rr(s.data(), s.size());
  ll::RecordItem it;
  std::uint64_t prev = 0;
  std::uint32_t kind = 0;
  bool first = true;
  out->clear();
  while (rr.Next(&it)) {
    if (!first) out->push_back(Rec{prev, it.offset - prev, kind});
    first = false;
    prev = it.offset;
    kind = static_cast<std::uint32_t>(it.kind);
  }
  if (!first) out->push_back(Rec{prev, s.size() - prev, kind});
  return rr.Error() == ll::RecordError::None;
}
inline std::vector<std::uint8_t> Without(const std::vector<std::uint8_t>& s, const Rec& r) {
  std::vector<std::uint8_t> o(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(r.offset));
  o.insert(o.end(), s.begin() + static_cast<std::ptrdiff_t>(r.offset + r.bytes), s.end());
  return o;
}
inline std::vector<std::uint8_t> Insert(const std::vector<std::uint8_t>& s, std::uint64_t at, const void* p,
                                        std::size_t n) {
  std::vector<std::uint8_t> o(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(at));
  const auto* b = static_cast<const std::uint8_t*>(p);
  o.insert(o.end(), b, b + n);
  o.insert(o.end(), s.begin() + static_cast<std::ptrdiff_t>(at), s.end());
  return o;
}
inline const Rec* Find(const std::vector<Rec>& v, std::uint32_t kind, std::uint32_t nth = 0) {
  for (const Rec& r : v)
    if (r.kind == kind && nth-- == 0u) return &r;
  return nullptr;
}
inline ll::RecordOutput OutputOf(const std::vector<std::uint8_t>& s, bool* found = nullptr) {
  ll::RecordReader rr(s.data(), s.size());
  ll::RecordItem it;
  while (rr.Next(&it)) {
    if (ll::IsKind(it, ll::kRecordOutput)) {
      if (found != nullptr) *found = true;
      return it.output;
    }
  }
  if (found != nullptr) *found = false;
  return ll::RecordOutput{};
}

// A hand-made Arena record holding `commands` (each a full command: header + payload, multiple of 8).
inline std::vector<std::uint8_t> ArenaRecord(std::uint32_t producer, std::uint64_t block,
                                             const std::vector<std::uint8_t>& commands) {
  ll::RecordArena a{};
  a.kind = static_cast<std::uint32_t>(ll::RecordKind::Arena);
  a.producer = producer;
  a.appliedBlock = block;
  a.bytes = static_cast<std::uint32_t>(sizeof(ll::ArenaSections) + commands.size());
  ll::ArenaSections sec{};
  sec.normalBytes = static_cast<std::uint32_t>(commands.size());
  std::vector<std::uint8_t> o(sizeof(a) + sizeof(sec));
  std::memcpy(o.data(), &a, sizeof(a));
  std::memcpy(o.data() + sizeof(a), &sec, sizeof(sec));
  o.insert(o.end(), commands.begin(), commands.end());
  return o;
}
template <class T>
void PutCommand(std::vector<std::uint8_t>& v, cmd::CommandType type, const T& payload, std::uint32_t seq = 0) {
  cmd::CommandHeader h{};
  h.type = static_cast<std::uint16_t>(type);
  const std::size_t size = (sizeof(h) + sizeof(T) + 7u) & ~std::size_t{7};
  h.sizeBytes = static_cast<std::uint16_t>(size);
  h.seq = seq;
  const std::size_t at = v.size();
  v.resize(at + size);
  std::memcpy(v.data() + at, &h, sizeof(h));
  std::memcpy(v.data() + at + sizeof(h), &payload, sizeof(T));
}

// Replay of a recording on a fresh fixture with `cfg` (bank loaded before the replay starts):
// the audio of every block after Start and the state after each block.
struct ReplayRun {
  snd_result created = SND_OK;
  ll::ReplayInfo info{};
  std::uint64_t blocks = 0;
  bool reproduces = false, bitExact = false, finished = false;
  std::vector<float> audio;                         // from the first block after Start
  std::vector<snd_output_profile_state> states;     // one per block after Start
};
inline ReplayRun ReplayWith(const std::vector<std::uint8_t>& rec, const snd_config& cfg, bool applyStart = true,
                            const std::vector<ORow>& rows = DefaultRows()) {
  ReplayRun out;
  ll::ReplayDesc d;
  d.config = &cfg;
  d.allocator = &snd::base::DefaultAllocator();
  d.record = rec.data();
  d.bytes = rec.size();
  d.applyStartState = applyStart;
  ll::Replayer* rp = nullptr;
  out.created = static_cast<snd_result>(ll::Replayer::Create(d, &rp));
  if (out.created != SND_OK) return out;
  {
    Fixture g(Hooks::Replay, cfg, rp);
    g.Load(V12Bank(rows), "a.sndb");
    g.Steps(4);
    const std::size_t from = g.all.size();
    rp->Start();
    out.blocks = rp->Blocks();
    for (std::uint64_t b = 0; b < out.blocks; ++b) {
      g.Step();
      out.states.push_back(State(g));
    }
    out.audio.assign(g.all.begin() + static_cast<std::ptrdiff_t>(from), g.all.end());
    out.finished = rp->Finished();
    out.reproduces = rp->ReproducesRecordedRun();
    out.bitExact = rp->BitExactExpected();
    out.info = rp->Info();
  }
  ll::Replayer::Destroy(rp);
  return out;
}
// The replaying host's config as the tool builds it: snd_config_init + the fixture's sizes, then the
// recorded four values.
inline snd_config HostConfig(const std::vector<std::uint8_t>& rec, bool useHelper = true) {
  snd_config c = lltest::Config();
  bool found = false;
  const ll::RecordOutput o = OutputOf(rec, &found);
  if (useHelper) ll::ApplyRecordedOutputConfig(found ? &o : nullptr, &c);
  return c;
}

// shortFadeFrames as core computes it (STATUS / livelink-protocol.md §9.5: round(ms * rate / 1000)).
inline std::uint32_t ShortFadeFrames(const snd_config& c) {
  return static_cast<std::uint32_t>(std::lround(double(c.tuning.short_fade_ms) * double(c.sample_rate) / 1000.0));
}
inline std::uint32_t SnapLead(const snd_config& c, std::uint32_t blockFrames) {
  return 1u + (ShortFadeFrames(c) + blockFrames - 1u) / blockFrames;
}

}  // namespace v12

#endif  // SND_LIVELINK_TEST_INDEP_V12_COMMON_HPP
