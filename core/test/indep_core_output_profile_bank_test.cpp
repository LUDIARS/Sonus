// Independent tests of core reading the output profiles of registered banks (bank format 2.2 OPRF;
// device-adaptive audio WP-09, seam S7; decisions D-227, D-233). Written from the specification, not
// from core/src/output_profile_bank.cpp:
//  - bank-format.md §6 OPRF (columns, defaults, "every row of every registered bank is a candidate";
//    the order specificity -> priority -> bank registered later -> lower row), §6.1, §7;
//  - output_profile.hpp (rules 1-8: matching by mask bit, an empty transport / layout mask matches
//    every device; INHERIT and unknown enum values take the built-in value of the device used; the
//    snapshot never inherits; manual selection by id picks the best row with that id whatever the
//    device, an id in no bank gives the automatic choice with MANUAL_NOT_FOUND);
//  - D-227 / F12 (the built-in table), D-233 (core reads every registered bank, also while it unloads,
//    at most 64 rows per bank, no cache);
//  - types.h snd_output_profile_state (seconds, SNAPSHOT_MISSING), config.h
//    (output_profile_transition_ms: the switch time when a row does not author one).
// Banks are hand-written with the low-level bank writer (an OPRF table plus, where needed, buses /
// events / snapshots), so nothing here depends on the buildtool emitter under test.
//
// The harness renders block by block with the deterministic job system; every wait is bounded and
// fails with a name. Expected values come from the documents; no value that went through libm is
// compared with a literal bit pattern (only the end level of a snapshot ramp, with a tolerance).
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "harness.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/platform/cpu.hpp"

using namespace coretest;
using snd::HashId;

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace {

// ---------------------------------------------------------------------------------------------
// Bank building
// ---------------------------------------------------------------------------------------------

struct ORow {
  snd::Id id = 0;
  std::uint32_t kindMask = 0, transportMask = 0, layoutMask = 0;
  snd::Id snapshot = 0;
  std::uint32_t spatial = 0, latency = 0;
  float offsetMs = 0.0f;
  std::uint32_t stage = 0;
  float amount = 1.0f, transitionMs = -1.0f;
  std::uint32_t priority = 0;
};

constexpr std::uint32_t K(std::uint32_t kind) { return 1u << kind; }

void AddOprf(bt::BankWriter& w, const std::vector<ORow>& rows) {
  namespace c = bf::col;
  bt::TableBuilder t(bf::chunk::OPRF);
  for (const ORow& r : rows) {
    const std::uint32_t i = t.AddRow();
    t.U32(c::OPRF_id, i, r.id);
    t.U32(c::OPRF_kindMask, i, r.kindMask);
    t.U32(c::OPRF_transportMask, i, r.transportMask);
    t.U32(c::OPRF_layoutMask, i, r.layoutMask);
    t.U32(c::OPRF_snapshot, i, r.snapshot);
    t.U32(c::OPRF_spatialMode, i, r.spatial);
    t.U32(c::OPRF_latencyPolicy, i, r.latency);
    t.F32(c::OPRF_latencyOffsetMs, i, r.offsetMs);
    t.U32(c::OPRF_stagePreset, i, r.stage);
    t.F32(c::OPRF_stageAmount, i, r.amount);
    t.F32(c::OPRF_transitionMs, i, r.transitionMs);
    t.U32(c::OPRF_priority, i, r.priority);
  }
  w.AddTable(t);
}

// A bank holding only an OPRF table.
std::vector<std::uint8_t> ProfileOnlyBank(snd::Id bankId, const std::vector<ORow>& rows) {
  bt::BankWriter w;
  AddOprf(w, rows);
  bt::BankHeaderInfo hi;
  hi.bankId = bankId;
  return w.Finish(hi);
}

const snd::Id kQuiet = HashId("Quiet");

// Buses Sfx (row 0) -> Master (row 1); a looping DC event "dc" on Sfx when `withDc`; the snapshot
// Quiet (Sfx -12 dB) when `withQuiet`.
TestBank AudioBank(bool withDc, bool withQuiet) {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 1u, 0, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  if (withDc) {
    b.assets.push_back(TAsset{HashId("dcAsset"), 1, 48000, std::vector<float>(48000, 0.5f), 0, 48000});
    TEvent dc = SimpleEvent("dc", 0);
    dc.tracks[0].clips[0].loopCount = 0;
    b.events.push_back(dc);
  }
  if (withQuiet) b.snapshots.push_back(TSnapshot{kQuiet, {{0u, 0u, 0u, -12.0f}}});
  return b;
}

// A bank with buses Sfx (row 0) -> Master (row 1), a looping DC event `eventName` on Sfx whose stop fades
// out over `fadeOutMs`, and an OPRF table (columns written like test_bank.hpp writes its tables);
// a language bank when `languageId` != 0.
std::vector<std::uint8_t> AudioProfileBank(snd::Id bankId, const char* eventName, float fadeOutMs,
                                           const std::vector<ORow>& rows, snd::Id languageId = 0) {
  namespace c = bf::col;
  bt::BankWriter w;
  bt::TableBuilder ev(bf::chunk::EVNT), tr(bf::chunk::TRAK), cl(bf::chunk::CLIP);
  const std::uint32_t e = ev.AddRow();
  ev.U32(c::EVNT_id, e, HashId(eventName));
  ev.U32(c::EVNT_trackFirst, e, 0u);
  ev.U32(c::EVNT_trackCount, e, 1u);
  ev.U32(c::EVNT_priority, e, 128u);
  ev.U32(c::EVNT_bus, e, 0u);
  ev.U32(c::EVNT_category, e, kNone);
  ev.U32(c::EVNT_limitGroup, e, kNone);
  ev.U32(c::EVNT_curveVolume, e, kNone);
  ev.U32(c::EVNT_curveLowpass, e, kNone);
  ev.U32(c::EVNT_curveSpread, e, kNone);
  ev.U32(c::EVNT_curveBlend3D, e, kNone);
  ev.F32(c::EVNT_fadeOutMs, e, fadeOutMs);
  const std::uint32_t t = tr.AddRow();
  tr.U32(c::TRAK_event, t, e);
  tr.U32(c::TRAK_clipFirst, t, 0u);
  tr.U32(c::TRAK_clipCount, t, 1u);
  tr.U32(c::TRAK_bus, t, kNone);
  const std::uint32_t k = cl.AddRow();
  cl.U32(c::CLIP_kind, k, 0u);
  cl.U32(c::CLIP_target, k, 0u);
  cl.F32(c::CLIP_weight, k, 1.0f);
  cl.U32(c::CLIP_loopCount, k, 0u);
  w.AddTable(ev);
  w.AddTable(tr);
  w.AddTable(cl);
  bt::TableBuilder bu(bf::chunk::BUSS);
  const std::uint32_t sfx = bu.AddRow();
  bu.U32(c::BUSS_id, sfx, HashId("Sfx"));
  bu.U32(c::BUSS_parent, sfx, 1u);
  const std::uint32_t master = bu.AddRow();
  bu.U32(c::BUSS_id, master, HashId("Master"));
  bu.U32(c::BUSS_parent, master, kNone);
  bu.U32(c::BUSS_flags, master, bf::kBusMaster);
  w.AddTable(bu);
  const std::vector<float> dc(48000, 0.5f);
  std::vector<std::uint8_t> wave(dc.size() * sizeof(float));
  std::memcpy(wave.data(), dc.data(), wave.size());
  bt::TableBuilder as(bf::chunk::ASST);
  const std::uint32_t a = as.AddRow();
  as.U32(c::ASST_id, a, HashId("dcAssetSlow"));
  as.U32(c::ASST_loadForm, a, 0u);
  as.U32(c::ASST_codec, a, SND_CODEC_PCM_F32);
  as.U32(c::ASST_channels, a, 1u);
  as.U32(c::ASST_sampleRate, a, 48000u);
  as.U64(c::ASST_totalFrames, a, dc.size());
  as.U32(c::ASST_blockAlign, a, 4u);
  as.U32(c::ASST_framesPerPacket, a, 1u);
  as.U64(c::ASST_dataOffset, a, 0u);
  as.U64(c::ASST_dataBytes, a, wave.size());
  as.U64(c::ASST_loopStart, a, 0u);
  as.U64(c::ASST_loopEnd, a, dc.size());
  w.AddTable(as);
  w.AddBlob(bf::chunk::WAVE, wave);
  AddOprf(w, rows);
  bt::BankHeaderInfo hi;
  hi.bankId = bankId;
  hi.languageId = languageId;
  if (languageId != 0u) hi.flags |= bf::kFileLanguageBank;
  return w.Finish(hi);
}

snd_config Cfg() {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  c.output_profile_transition_ms = 100.0f;
  return c;
}

// ---------------------------------------------------------------------------------------------
// Rig
// ---------------------------------------------------------------------------------------------

constexpr std::uint32_t kMaxWaitBlocks = 256;

struct Rig {
  explicit Rig(const snd_config& c = Cfg(), snd::IAllocator* alloc = nullptr)
      : h(std::make_unique<Harness>(c, snd::core::CoreLimits{}, nullptr, 0u, alloc)) {}

  snd_output_profile_state S() const {
    snd_output_profile_state s;
    std::memset(&s, 0, sizeof s);
    s.struct_size = sizeof s;
    SND_CHECK_EQ(h->sys->GetOutputProfileState(&s), SND_OK);
    return s;
  }
  void Dev(std::uint32_t kind, std::uint32_t transport, std::uint32_t layout, std::uint32_t channels = 2) {
    SND_CHECK_EQ(h->sys->SetOutputDevice(snd::core::profile::DeviceInput{kind, transport, layout, channels}), SND_OK);
    h->Step();
  }
  // Loads and renders until LOADED (bounded), then one more block so the selection has run after
  // the registration.
  snd_bank_handle Load(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    h->fs.AddFile(path, bytes);
    const snd_bank_handle b = h->sys->LoadBankAsync(path.c_str());
    std::uint32_t i = 0;
    for (; i < kMaxWaitBlocks && h->sys->GetBankState(b) != SND_BANK_STATE_LOADED; ++i) h->Step();
    SND_CHECK_MSG(h->sys->GetBankState(b) == SND_BANK_STATE_LOADED, "bank %s not loaded after %u blocks (state %u)",
                  path.c_str(), i, h->sys->GetBankState(b));
    h->Step();
    return b;
  }
  void Unload(snd_bank_handle b) {
    SND_CHECK_EQ(h->sys->UnloadBank(b, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
    std::uint32_t i = 0;
    for (; i < kMaxWaitBlocks && h->sys->GetBankState(b) != SND_BANK_STATE_UNLOADED; ++i) h->Step();
    SND_CHECK_MSG(h->sys->GetBankState(b) == SND_BANK_STATE_UNLOADED, "bank not unloaded after %u blocks", i);
    h->Step();
  }
  // Renders until `pred(state)` holds; false after kMaxWaitBlocks blocks.
  template <class Pred>
  bool WaitFor(Pred pred) {
    for (std::uint32_t i = 0; i < kMaxWaitBlocks; ++i) {
      if (pred(S())) return true;
      h->Step();
    }
    return pred(S());
  }
  bool WaitProfile(snd::Id id) {
    return WaitFor([id](const snd_output_profile_state& s) {
      return s.source == SND_OUTPUT_PROFILE_SOURCE_BANK && s.profile == id;
    });
  }
  bool WaitBuiltin() {
    return WaitFor([](const snd_output_profile_state& s) {
      return s.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && s.profile == 0u;
    });
  }

  std::unique_ptr<Harness> h;
};

void Describe(const char* what, const snd_output_profile_state& s) {
  SND_CHECK_MSG(false, "%s: mode %u source %u profile 0x%08x dev {%u,%u,%u,%u} snap 0x%08x spatial %u latency %u stage %u "
                "amount %.9g transition %.9g offset %.17g flags 0x%x",
                what, s.mode, s.source, s.profile, s.device_kind, s.device_transport, s.device_layout, s.device_channels,
                s.snapshot, s.spatial_requested, s.latency_policy, s.stage, double(s.stage_amount),
                double(s.transition_seconds), s.latency_offset_seconds, s.flags);
}

#define EXPECT_PROFILE(rig, id, what)                                              \
  do {                                                                              \
    if (!(rig).WaitProfile(id)) Describe(what " (expected profile " #id ")", (rig).S()); \
  } while (0)
#define EXPECT_BUILTIN(rig, what)                                     \
  do {                                                                 \
    if (!(rig).WaitBuiltin()) Describe(what " (expected built-in)", (rig).S()); \
  } while (0)

std::vector<float> Channel0(const Harness& h, std::size_t fromFrame) {
  std::vector<float> v;
  for (std::size_t f = fromFrame; f < h.TotalFrames(); ++f) v.push_back(h.At(f, 0));
  return v;
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// A bank row against the built-in table; INHERIT and unknown values
// ---------------------------------------------------------------------------------------------

// D-227: a matching bank row beats the built-in profile of the kind; output_profile.hpp rule 6:
// INHERIT fields and enum values this runtime does not know take the built-in value for the device.
SND_TEST(IndepOutputProfileBank, BankRowBeatsBuiltinAndInheritTakesTheBuiltinValue) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  r.Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_BUILTIN(r, "headphones before any bank");
  SND_CHECK_EQ(r.S().spatial_requested, SND_SPATIAL_MODE_BINAURAL);

  const snd::Id hp = HashId("HpInherit"), spk = HashId("SpkUnknownEnums"), tv = HashId("TvPan"),
                every = HashId("EveryKindMaskBit");
  ORow a;  // headphones, every field INHERIT / default
  a.id = hp;
  a.kindMask = K(SND_DEVICE_KIND_HEADPHONES);
  ORow b;  // built-in speaker, enum values above the known ones
  b.id = spk;
  b.kindMask = K(SND_DEVICE_KIND_BUILTIN_SPEAKER);
  b.spatial = 0xFFFFFFFFu;
  b.latency = SND_LATENCY_POLICY_OFFSET_ONLY + 1u;
  b.stage = 0xFFFFFFFFu;
  ORow c;  // HDMI, explicit PAN, stage INHERIT
  c.id = tv;
  c.kindMask = K(SND_DEVICE_KIND_HDMI);
  c.spatial = SND_SPATIAL_MODE_PAN;
  c.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
  ORow d;  // every bit set: matches every kind (unknown bits ignored), but only for line out transport
  d.id = every;
  d.kindMask = 0xFFFFFFFFu;
  d.transportMask = K(SND_DEVICE_TRANSPORT_PCI) | 0x80000000u;
  d.stage = SND_OUTPUT_STAGE_TELEVISION;
  r.Load("p", ProfileOnlyBank(HashId("P"), {a, b, c, d}));

  EXPECT_PROFILE(r, hp, "headphones row");
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);  // built-in of HEADPHONES
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.stage_amount, 1.0f);  // absent column: default 1
  SND_CHECK_EQ(s.latency_offset_seconds, 0.0);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);

  r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, spk, "built-in speaker row with unknown enum values");
  s = r.S();
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);  // built-in of BUILTIN_SPEAKER

  r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, tv, "HDMI stereo row");
  s = r.S();
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);  // HDMI stereo built-in
  r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6);
  EXPECT_PROFILE(r, tv, "HDMI 5.x row");
  SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_OFF);  // HDMI 5.x built-in is neutral

  // A device no row matches: the built-in profile.
  r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_BUILTIN(r, "speakers");
  // kindMask 0xFFFFFFFF matches every kind, the transport bit decides; unknown kinds included.
  for (std::uint32_t kind = SND_DEVICE_KIND_UNKNOWN; kind <= SND_DEVICE_KIND_VIRTUAL; ++kind) {
    r.Dev(kind, SND_DEVICE_TRANSPORT_PCI, SND_SPEAKER_LAYOUT_STEREO);
    EXPECT_PROFILE(r, every, "every-kind row on PCI");
    r.Dev(kind, SND_DEVICE_TRANSPORT_UNKNOWN, SND_SPEAKER_LAYOUT_STEREO);
    if (kind != SND_DEVICE_KIND_HEADPHONES && kind != SND_DEVICE_KIND_BUILTIN_SPEAKER && kind != SND_DEVICE_KIND_HDMI) {
      // A transport-specific row never matches a device whose transport is unknown
      // (project-format.md: "接続だけで当てるプロファイルは、接続が分からない機器には当たらない").
      EXPECT_BUILTIN(r, "every-kind row needs PCI");
    }
  }
}

// ---------------------------------------------------------------------------------------------
// Units: milliseconds in the bank, seconds in the state
// ---------------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileBank, MillisecondsInTheBankAreSecondsInTheState) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  ORow a;
  a.id = HashId("A");
  a.kindMask = K(SND_DEVICE_KIND_SPEAKERS);
  a.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
  a.offsetMs = 250.0f;  // 0.25 s, exact in binary
  a.stage = SND_OUTPUT_STAGE_TELEVISION;
  a.amount = 0.5f;
  a.transitionMs = 500.0f;  // 0.5 s
  ORow b;
  b.id = HashId("B");
  b.kindMask = K(SND_DEVICE_KIND_LINE_OUT);
  b.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  b.offsetMs = -1000.0f;  // the lower end: -1 s
  b.amount = 0.0f;
  // b.transitionMs not authored: the create-time output_profile_transition_ms (100 ms) is used.
  ORow c;
  c.id = HashId("C");
  c.kindMask = K(SND_DEVICE_KIND_SPDIF);
  c.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
  c.offsetMs = 1000.0f;       // the upper end: 1 s
  c.transitionMs = 10000.0f;  // the upper end: 10 s
  ORow d;
  d.id = HashId("D");
  d.kindMask = K(SND_DEVICE_KIND_HDMI);
  d.offsetMs = 40.0f;  // 0.04 s (not exact in binary: compared with a tolerance)
  d.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  r.Load("p", ProfileOnlyBank(HashId("P"), {a, b, c, d}));

  r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, HashId("A"), "A");
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.latency_offset_seconds, 0.25);
  SND_CHECK_EQ(s.transition_seconds, 0.5f);
  SND_CHECK_EQ(s.stage_amount, 0.5f);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);

  r.Dev(SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, HashId("B"), "B");
  s = r.S();
  SND_CHECK_EQ(s.latency_offset_seconds, -1.0);
  SND_CHECK_MSG(std::fabs(double(s.transition_seconds) - 0.1) < 1e-6, "not authored -> config 0.1 s, got %.9g",
                double(s.transition_seconds));
  SND_CHECK_EQ(s.stage_amount, 0.0f);
  SND_CHECK_EQ(s.timing_latency_seconds, -1.0);  // OFFSET_ONLY: the offset alone (types.h)

  r.Dev(SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, HashId("C"), "C");
  s = r.S();
  SND_CHECK_EQ(s.latency_offset_seconds, 1.0);
  SND_CHECK_EQ(s.transition_seconds, 10.0f);

  r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, HashId("D"), "D");
  s = r.S();
  SND_CHECK_MSG(std::fabs(s.latency_offset_seconds - 0.04) < 1e-7, "40 ms -> %.17g s", s.latency_offset_seconds);
  // A player offset adds to the profile offset (types.h: "profile offset + player offset").
  SND_CHECK_EQ(r.h->sys->SetOutputLatencyOffset(0.5), SND_OK);
  SND_CHECK_MSG(r.WaitFor([](const snd_output_profile_state& x) { return std::fabs(x.latency_offset_seconds - 0.54) < 1e-7; }),
                "player 0.5 s + profile 40 ms -> %.17g", r.S().latency_offset_seconds);
}

// ---------------------------------------------------------------------------------------------
// Precedence across banks
// ---------------------------------------------------------------------------------------------

// Every row of every registered bank is a candidate; with equal specificity and priority the bank
// registered last wins; unloading falls back to the next candidate, then to the built-in. Every load
// order and every unload order of three banks.
SND_TEST(IndepOutputProfileBank, LastRegisteredBankWinsInEveryLoadAndUnloadOrder) {
  const snd::Id ids[3] = {HashId("RowA"), HashId("RowB"), HashId("RowC")};
  std::vector<std::vector<std::uint8_t>> banks;
  for (int i = 0; i < 3; ++i) {
    ORow x;
    x.id = ids[i];
    x.kindMask = K(SND_DEVICE_KIND_HDMI) | K(SND_DEVICE_KIND_SPEAKERS);
    x.amount = 0.25f * static_cast<float>(i + 1);
    banks.push_back(ProfileOnlyBank(HashId(i == 0 ? "BA" : i == 1 ? "BB" : "BC"), {x}));
  }
  const char* paths[3] = {"a", "b", "c"};
  int load[3] = {0, 1, 2};
  int combos = 0;
  do {
    int unload[3] = {0, 1, 2};
    do {
      Rig r;
      SND_REQUIRE_EQ(r.h->created, SND_OK);
      r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO);
      EXPECT_BUILTIN(r, "no bank");
      snd_bank_handle handle[3] = {};
      std::vector<int> registered;  // in registration order
      for (int k = 0; k < 3; ++k) {
        const int b = load[k];
        handle[b] = r.Load(paths[b], banks[static_cast<std::size_t>(b)]);
        registered.push_back(b);
        EXPECT_PROFILE(r, ids[b], "after a load");
        SND_CHECK_EQ(r.S().stage_amount, 0.25f * static_cast<float>(b + 1));
      }
      for (int k = 0; k < 3; ++k) {
        const int b = unload[k];
        r.Unload(handle[b]);
        registered.erase(std::find(registered.begin(), registered.end(), b));
        if (registered.empty()) {
          EXPECT_BUILTIN(r, "every bank unloaded");
          SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_TELEVISION);  // HDMI stereo built-in
        } else {
          const int expect = registered.back();
          EXPECT_PROFILE(r, ids[expect], "after an unload");
          SND_CHECK_EQ(r.S().stage_amount, 0.25f * static_cast<float>(expect + 1));
        }
      }
      ++combos;
    } while (std::next_permutation(unload, unload + 3));
  } while (std::next_permutation(load, load + 3));
  SND_CHECK_EQ(combos, 36);

  // A bank unloaded and loaded again is registered later than the ones that stayed.
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  snd_bank_handle a = r.Load("a", banks[0]);
  r.Load("b", banks[1]);
  r.Load("c", banks[2]);
  EXPECT_PROFILE(r, ids[2], "c last");
  r.Unload(a);
  EXPECT_PROFILE(r, ids[2], "c still last");
  r.Load("a", banks[0]);
  EXPECT_PROFILE(r, ids[0], "a reloaded is the last registered");
}

// Specificity first (transport 2 + layout 1), then priority, then the later bank, then the lower row.
SND_TEST(IndepOutputProfileBank, SpecificityThenPriorityThenBankThenRow) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO);
  const std::uint32_t hdmi = K(SND_DEVICE_KIND_HDMI);
  const std::uint32_t tHdmi = K(SND_DEVICE_TRANSPORT_HDMI);
  const std::uint32_t lStereo = K(SND_SPEAKER_LAYOUT_STEREO);
  auto row = [](const char* n, std::uint32_t km, std::uint32_t tm, std::uint32_t lm, std::uint32_t prio) {
    ORow x;
    x.id = HashId(n);
    x.kindMask = km;
    x.transportMask = tm;
    x.layoutMask = lm;
    x.priority = prio;
    return x;
  };
  // Bank B: a generic row of high priority before a layout-specific row of lower priority.
  r.Load("b", ProfileOnlyBank(HashId("B"), {row("b0", hdmi, 0, 0, 100), row("b1", hdmi, 0, lStereo, 50)}));
  EXPECT_PROFILE(r, HashId("b1"), "layout-specific beats a higher priority");
  // Bank A (later): transport-specific, priority 0, beats both.
  r.Load("a", ProfileOnlyBank(HashId("A"), {row("a0", hdmi, tHdmi, 0, 0)}));
  EXPECT_PROFILE(r, HashId("a0"), "transport-specific (2) beats layout-specific (1)");
  // Bank C (later still): layout-specific priority 50 (loses on specificity) and transport-specific
  // priority 1 (same specificity as a0, higher priority).
  r.Load("c", ProfileOnlyBank(HashId("C"), {row("c0", hdmi, 0, lStereo, 50), row("c1", hdmi, tHdmi, 0, 1)}));
  EXPECT_PROFILE(r, HashId("c1"), "same specificity: higher priority");
  // Both masks (3) beat a transport-specific row of higher priority.
  snd_bank_handle d = r.Load("d", ProfileOnlyBank(HashId("D"), {row("d0", hdmi, tHdmi, lStereo, 0)}));
  EXPECT_PROFILE(r, HashId("d0"), "transport + layout (3)");
  r.Unload(d);
  EXPECT_PROFILE(r, HashId("c1"), "back to c1");
  // Another transport: a0 / c1 no longer match; b1 and c0 tie on specificity and priority: the later
  // bank (C) wins.
  r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, HashId("c0"), "later bank on a tie");
  // Another layout: only the generic b0 is left.
  r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT, SND_SPEAKER_LAYOUT_SURROUND_5, 6);
  EXPECT_PROFILE(r, HashId("b0"), "generic row");
  // Same bank, full tie: the lower row wins; a higher priority at a higher row wins.
  r.Dev(SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_STEREO);
  const std::uint32_t kBt = K(SND_DEVICE_KIND_BLUETOOTH);
  snd_bank_handle e = r.Load("e", ProfileOnlyBank(HashId("E"), {row("e0", kBt, 0, 0, 7), row("e1", kBt, 0, 0, 7)}));
  EXPECT_PROFILE(r, HashId("e0"), "lower row on a full tie");
  r.Unload(e);
  r.Load("f", ProfileOnlyBank(HashId("F"), {row("f0", kBt, 0, 0, 7), row("f1", kBt, 0, 0, 8)}));
  EXPECT_PROFILE(r, HashId("f1"), "higher priority at the higher row");
  // Priority 0xFFFFFFFF is the largest priority, not a negative one.
  r.Load("g", ProfileOnlyBank(HashId("G"), {row("g0", kBt, 0, 0, 0xFFFFFFFFu)}));
  EXPECT_PROFILE(r, HashId("g0"), "priority 0xFFFFFFFF");
  r.Load("h", ProfileOnlyBank(HashId("H"), {row("h0", kBt, 0, 0, 0xFFFFFFFEu)}));
  EXPECT_PROFILE(r, HashId("g0"), "0xFFFFFFFF beats 0xFFFFFFFE of a later bank");
}

// The same profile id in two banks: two candidates, ordered like any other rows; manual selection
// by that id takes the best of them.
SND_TEST(IndepOutputProfileBank, SameProfileIdInTwoBanks) {
  const snd::Id x = HashId("Shared");
  ORow a;
  a.id = x;
  a.kindMask = K(SND_DEVICE_KIND_HDMI);
  a.stage = SND_OUTPUT_STAGE_TELEVISION;
  a.amount = 0.25f;
  ORow b = a;
  b.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  b.amount = 0.75f;
  {
    Rig r;
    SND_REQUIRE_EQ(r.h->created, SND_OK);
    r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO);
    r.Load("a", ProfileOnlyBank(HashId("A"), {a}));
    snd_bank_handle hb = r.Load("b", ProfileOnlyBank(HashId("B"), {b}));
    EXPECT_PROFILE(r, x, "shared id");
    SND_CHECK_EQ(r.S().stage_amount, 0.75f);  // the later bank's row
    SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    // Manual by id on a device neither row matches.
    r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
    EXPECT_BUILTIN(r, "speakers, automatic");
    SND_CHECK_EQ(r.h->sys->SelectOutputProfile(0, x), SND_OK);
    EXPECT_PROFILE(r, x, "manual by id");
    snd_output_profile_state s = r.S();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(s.stage_amount, 0.75f);
    SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
    SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_SPEAKERS);
    // Unloading the later bank leaves the other row with the same id.
    r.Unload(hb);
    SND_CHECK_MSG(r.WaitFor([](const snd_output_profile_state& t) { return t.stage_amount == 0.25f; }),
                  "the remaining row with the shared id");
    SND_CHECK_EQ(r.S().profile, x);
    SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_TELEVISION);
  }
  {
    // A higher priority in the earlier bank wins over the later bank's row with the same id.
    Rig r;
    SND_REQUIRE_EQ(r.h->created, SND_OK);
    r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO);
    ORow a5 = a;
    a5.priority = 5;
    r.Load("a", ProfileOnlyBank(HashId("A"), {a5}));
    r.Load("b", ProfileOnlyBank(HashId("B"), {b}));
    EXPECT_PROFILE(r, x, "shared id, priority");
    SND_CHECK_EQ(r.S().stage_amount, 0.25f);
  }
}

// ---------------------------------------------------------------------------------------------
// Manual selection by id
// ---------------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileBank, ManualByIdWhateverTheDeviceAndNotFound) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  const snd::Id m = HashId("ForSpeakers"), later = HashId("ArrivesLater");
  ORow a;
  a.id = m;
  a.kindMask = K(SND_DEVICE_KIND_SPEAKERS);  // spatial / stage INHERIT
  r.Load("m", ProfileOnlyBank(HashId("M"), {a}));
  r.Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_BUILTIN(r, "headphones, automatic");

  SND_CHECK_EQ(r.h->sys->SelectOutputProfile(0, m), SND_OK);
  EXPECT_PROFILE(r, m, "manual by id on a device the row does not match");
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);       // the device used is the actual one
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);  // INHERIT -> built-in of that device
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);

  // An id in no registered bank: the automatic choice with MANUAL_NOT_FOUND.
  SND_CHECK_EQ(r.h->sys->SelectOutputProfile(0, later), SND_OK);
  SND_CHECK_MSG(r.WaitFor([](const snd_output_profile_state& t) {
    return (t.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u;
  }), "MANUAL_NOT_FOUND");
  s = r.S();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  // Its bank arrives: selected, the flag clears.
  ORow b;
  b.id = later;
  b.kindMask = K(SND_DEVICE_KIND_CAR_AUDIO);
  b.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  snd_bank_handle hl = r.Load("l", ProfileOnlyBank(HashId("L"), {b}));
  EXPECT_PROFILE(r, later, "manual id after its bank arrived");
  SND_CHECK_EQ(r.S().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  // And it leaves: back to the automatic choice with the flag.
  r.Unload(hl);
  SND_CHECK_MSG(r.WaitFor([](const snd_output_profile_state& t) {
    return (t.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u && t.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN;
  }), "MANUAL_NOT_FOUND after unload");
  // Manual by kind: the row of that kind is chosen for the device {kind, transport unknown, actual
  // layout, actual channels}.
  SND_CHECK_EQ(r.h->sys->SelectOutputProfile(SND_DEVICE_KIND_SPEAKERS, 0), SND_OK);
  EXPECT_PROFILE(r, m, "manual by kind");
  s = r.S();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);  // built-in of SPEAKERS
}

// ---------------------------------------------------------------------------------------------
// Snapshot of a row whose bank is not loaded
// ---------------------------------------------------------------------------------------------

// types.h SNAPSHOT_MISSING; the task brief: the profile is selected with the flag and the snapshot
// ramps in when its bank arrives (over the row's authored transition).
SND_TEST(IndepOutputProfileBank, SnapshotMissingThenRampsInWhenItsBankArrives) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  r.Load("main", AudioBank(true, false).Build(HashId("Main")));
  SND_REQUIRE(r.h->sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0u);
  r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  ORow a;
  a.id = HashId("WithQuiet");
  a.kindMask = K(SND_DEVICE_KIND_SPEAKERS);
  a.snapshot = kQuiet;
  a.transitionMs = 200.0f;  // 9600 frames at 48 kHz
  r.Load("prof", ProfileOnlyBank(HashId("Prof"), {a}));
  EXPECT_PROFILE(r, HashId("WithQuiet"), "row with a missing snapshot");
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.snapshot, kQuiet);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING) != 0u);
  r.h->Steps(4);
  const float before = r.h->At(r.h->TotalFrames() - 1u, 0);
  INDEP_REQUIRE_MSG(before > 0.01f, "the DC voice is audible (%g)", double(before));
  for (std::size_t f = r.h->TotalFrames() - 2u * r.h->Frames(); f < r.h->TotalFrames(); ++f) {
    SND_CHECK_EQ(r.h->At(f, 0), before);  // nothing ramps while the snapshot is missing
  }

  const std::size_t from = r.h->TotalFrames();
  r.Load("snap", AudioBank(false, true).Build(HashId("Snap")));
  SND_CHECK_MSG(r.WaitFor([](const snd_output_profile_state& t) {
    return (t.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING) == 0u;
  }), "SNAPSHOT_MISSING clears when the snapshot's bank arrives");
  SND_CHECK_EQ(r.S().profile, HashId("WithQuiet"));
  // Render past the transition.
  while (r.h->TotalFrames() < from + 9600u + 8u * r.h->Frames()) r.h->Step();
  const std::vector<float> x = Channel0(*r.h, from);
  const float target = before * static_cast<float>(std::pow(10.0, -12.0 / 20.0));
  const float end = x.back();
  SND_CHECK_MSG(std::fabs(end - target) <= 1e-3f * before, "end level %g, expected %g (-12 dB of %g)", double(end),
                double(target), double(before));
  // A ramp, not a step: monotone, every per-sample step small, and the move takes most of the
  // transition (at least half of the 9600 frames from the first move to within 1 % of the target).
  std::size_t firstMove = x.size(), reached = x.size();
  float maxStep = 0.0f;
  bool monotone = true;
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (firstMove == x.size() && x[i] < before * (1.0f - 1e-6f)) firstMove = i;
    if (reached == x.size() && std::fabs(x[i] - target) <= 0.01f * (before - target)) reached = i;
    if (i > 0) {
      maxStep = std::max(maxStep, std::fabs(x[i] - x[i - 1]));
      monotone = monotone && x[i] <= x[i - 1] + 1e-7f;
    }
  }
  SND_CHECK(monotone);
  SND_CHECK_MSG(firstMove < x.size() && reached < x.size(), "first move %zu, reached %zu", firstMove, reached);
  SND_CHECK_MSG(reached - firstMove >= 4800u, "the ramp took %zu frames (transition 9600)", reached - firstMove);
  SND_CHECK_MSG(maxStep <= 4.0f * (before - target) / 9600.0f, "largest step %g", double(maxStep));
}

// ---------------------------------------------------------------------------------------------
// 64 rows x 4 banks against an oracle, with the RT checks on and no allocation
// ---------------------------------------------------------------------------------------------

namespace {

struct Lcg {
  std::uint64_t s;
  std::uint32_t Next() {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<std::uint32_t>(s >> 33);
  }
  std::uint32_t Below(std::uint32_t n) { return Next() % n; }
};

struct OracleRow {
  ORow r;
  std::uint32_t order;  // registration order of its bank
  std::uint32_t row;
};

std::uint32_t Specificity(const ORow& r) { return (r.transportMask != 0u ? 2u : 0u) + (r.layoutMask != 0u ? 1u : 0u); }
bool Has(std::uint32_t mask, std::uint32_t n) { return n < 32u && ((mask >> n) & 1u) != 0u; }
bool OMatches(const ORow& r, std::uint32_t kind, std::uint32_t transport, std::uint32_t layout) {
  return Has(r.kindMask, kind) && (r.transportMask == 0u || Has(r.transportMask, transport)) &&
         (r.layoutMask == 0u || Has(r.layoutMask, layout));
}
bool OPrecedes(const OracleRow& a, const OracleRow& b) {
  if (Specificity(a.r) != Specificity(b.r)) return Specificity(a.r) > Specificity(b.r);
  if (a.r.priority != b.r.priority) return a.r.priority > b.r.priority;
  if (a.order != b.order) return a.order > b.order;
  return a.row < b.row;
}
std::uint32_t BuiltinSpatial(std::uint32_t kind) {
  return (kind == SND_DEVICE_KIND_HEADPHONES || kind == SND_DEVICE_KIND_HEADSET ||
          kind == SND_DEVICE_KIND_BLUETOOTH_HEADPHONES)
             ? SND_SPATIAL_MODE_BINAURAL
             : SND_SPATIAL_MODE_PAN;
}
std::uint32_t BuiltinStage(std::uint32_t kind, std::uint32_t layout) {
  if (kind == SND_DEVICE_KIND_BUILTIN_SPEAKER) return SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  if (kind == SND_DEVICE_KIND_HDMI && (layout == SND_SPEAKER_LAYOUT_UNKNOWN || layout == SND_SPEAKER_LAYOUT_MONO ||
                                       layout == SND_SPEAKER_LAYOUT_STEREO)) {
    return SND_OUTPUT_STAGE_TELEVISION;
  }
  return SND_OUTPUT_STAGE_OFF;
}

std::vector<ORow> RandomRows(Lcg& g, std::uint32_t bank) {
  std::vector<ORow> rows(64);
  for (std::uint32_t i = 0; i < 64; ++i) {
    ORow& r = rows[i];
    r.id = 0x10000u + bank * 64u + i;  // unique across banks: the state's profile names the row
    // One to three kinds (sometimes with a bit no kind has), sparse transports / layouts.
    r.kindMask = K(g.Below(18)) | (g.Below(2) == 0 ? K(g.Below(18)) : 0u) | (g.Below(8) == 0 ? 0x80000000u : 0u);
    r.transportMask = g.Below(3) == 0 ? (K(g.Below(14)) | K(g.Below(14))) : 0u;
    r.layoutMask = g.Below(3) == 0 ? (K(g.Below(7)) | K(g.Below(7))) : 0u;
    r.priority = g.Below(4);
    const std::uint32_t sp = g.Below(4);
    r.spatial = sp == 3u ? 0xFFFFFFFFu : sp;
    r.latency = g.Below(6);  // 0 INHERIT, 1-3 known, 4-5 unknown
    r.stage = g.Below(5);    // 0 INHERIT, 1-3 known, 4 unknown
    r.amount = static_cast<float>(bank * 64u + i + 1u) / 1024.0f;  // exact, unique, in (0, 0.25]
    r.offsetMs = 0.0f;
  }
  return rows;
}

}  // namespace

SND_TEST(IndepOutputProfileBank, SixtyFourRowsTimesFourBanksAgainstTheOrder) {
  CountingAllocator alloc;
  Rig r(Cfg(), &alloc);
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  Lcg g{0x5EED0909u};
  std::vector<std::vector<ORow>> rows;
  std::vector<std::vector<std::uint8_t>> bytes;
  for (std::uint32_t b = 0; b < 4; ++b) {
    rows.push_back(RandomRows(g, b));
    bytes.push_back(ProfileOnlyBank(HashId(("Big" + std::to_string(b)).c_str()), rows.back()));
  }
  const char* paths[4] = {"big0", "big1", "big2", "big3"};
  snd_bank_handle handle[4] = {};
  std::vector<std::uint32_t> order;  // bank indices in registration order
  for (std::uint32_t b : {2u, 0u, 3u, 1u}) {
    handle[b] = r.Load(paths[b], bytes[b]);
    order.push_back(b);
  }

  auto sweep = [&](std::uint32_t phase, std::uint32_t count) {
    r.h->all.clear();
    r.h->all.reserve(std::size_t{count + 2u} * r.h->out.size());
    const std::uint64_t allocBefore = alloc.allocations.load();
    std::uint32_t mismatches = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
      const std::uint32_t kind = (i + phase) % 18u, transport = (i * 5u + phase) % 14u, layout = (i * 3u) % 7u;
      r.Dev(kind, transport, layout, 2);
      // Oracle over the registered banks.
      const OracleRow* best = nullptr;
      std::vector<OracleRow> all;
      all.reserve(256);
      for (std::uint32_t k = 0; k < order.size(); ++k) {
        for (std::uint32_t j = 0; j < 64; ++j) all.push_back(OracleRow{rows[order[k]][j], k, j});
      }
      for (const OracleRow& c : all) {
        if (OMatches(c.r, kind, transport, layout) && (best == nullptr || OPrecedes(c, *best))) best = &c;
      }
      const snd_output_profile_state s = r.S();
      bool ok = s.device_kind == kind && s.device_transport == transport && s.device_layout == layout;
      if (best == nullptr) {
        ok = ok && s.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && s.profile == 0u;
      } else {
        const ORow& w = best->r;
        const std::uint32_t spatial = (w.spatial == SND_SPATIAL_MODE_PAN || w.spatial == SND_SPATIAL_MODE_BINAURAL)
                                          ? w.spatial
                                          : BuiltinSpatial(kind);
        const std::uint32_t latency =
            (w.latency >= SND_LATENCY_POLICY_DEVICE && w.latency <= SND_LATENCY_POLICY_OFFSET_ONLY) ? w.latency
                                                                                                    : SND_LATENCY_POLICY_DEVICE;
        const std::uint32_t stage = (w.stage >= SND_OUTPUT_STAGE_OFF && w.stage <= SND_OUTPUT_STAGE_TELEVISION)
                                        ? w.stage
                                        : BuiltinStage(kind, layout);
        ok = ok && s.source == SND_OUTPUT_PROFILE_SOURCE_BANK && s.profile == w.id && s.snapshot == 0u &&
             s.spatial_requested == spatial && s.latency_policy == latency && s.stage == stage &&
             s.stage_amount == w.amount;
      }
      if (!ok && mismatches++ < 5u) {
        SND_CHECK_MSG(false, "device {%u,%u,%u}: expected %s 0x%08x", kind, transport, layout,
                      best == nullptr ? "built-in" : "row", best == nullptr ? 0u : best->r.id);
        Describe("got", s);
      }
    }
    SND_CHECK_EQ(mismatches, 0u);
    // No allocation through the core allocator while rows are read and selected (the RT scope of
    // RenderBlock also reports any heap use to the test kit).
    SND_CHECK_EQ(alloc.allocations.load(), allocBefore);
  };
  sweep(0, 300);
  // Unload the second registered bank, load it again (now the last), and sweep again.
  r.Unload(handle[0]);
  order.erase(std::find(order.begin(), order.end(), 0u));
  sweep(1, 150);
  handle[0] = r.Load(paths[0], bytes[0]);
  order.push_back(0u);
  sweep(2, 300);
}

// ---------------------------------------------------------------------------------------------
// Banks without OPRF
// ---------------------------------------------------------------------------------------------

// bank-format.md §7 2.2: a bank without OPRF (2.1 and older included) has no profile rows.
SND_TEST(IndepOutputProfileBank, BankWithoutOprfHasNoRows) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  r.Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  r.Load("plain", AudioBank(true, true).Build(HashId("Plain")));
  EXPECT_BUILTIN(r, "a bank without OPRF");
  SND_CHECK_EQ(r.S().spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  // A bank with an empty OPRF table is the same (the writer omits a table without rows).
  r.Load("empty", ProfileOnlyBank(HashId("Empty"), {}));
  EXPECT_BUILTIN(r, "an empty OPRF");
}

// D-233: core reads the rows of every registered bank, those in state Unloading included ("登録済みと
// 解放中"). design 10.4: after a language switch the previous language's bank is unloaded only when its
// last voice ends, so it stays in the Unloading state while that voice plays. A device change in that
// window still selects the row of the old language bank; once the voice ends the bank is unregistered
// and the built-in profile follows.
SND_TEST(IndepOutputProfileBank, ABankThatIsUnloadingStillOffersItsRows) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  SND_CHECK_EQ(r.h->sys->DeclareLanguage("en"), SND_OK);
  SND_CHECK_EQ(r.h->sys->DeclareLanguage("ja"), SND_OK);
  const snd::Id u = HashId("FromEnglish");
  ORow a;
  a.id = u;
  a.kindMask = K(SND_DEVICE_KIND_SPEAKERS) | K(SND_DEVICE_KIND_LINE_OUT);
  a.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  a.amount = 0.5f;
  r.h->fs.AddFile("Voice.ja.sndb", AudioProfileBank(HashId("Voice"), "Line", 0.0f, {}, HashId("ja")));
  r.Load("Voice.en.sndb", AudioProfileBank(HashId("Voice"), "Line", 0.0f, {a}, HashId("en")));
  const snd_playback_handle line = r.h->sys->Play(HashId("Line"), snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(line.value != 0u);
  r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, u, "row of the English bank");
  r.h->Steps(2);
  INDEP_REQUIRE_MSG(r.h->At(r.h->TotalFrames() - 1u, 0) > 0.01f, "the English voice plays");
  // Switch to Japanese: the runtime loads "Voice.ja.sndb" (sonus.h snd_declare_language: language banks
  // are "<base>.<name>.sndb"); wait for its on_bank_loaded.
  const std::uint32_t loadedBefore = r.h->ends.loaded;
  SND_CHECK_EQ(r.h->sys->SetLanguage(HashId("ja")), SND_OK);
  std::uint32_t i = 0;
  for (; i < kMaxWaitBlocks && r.h->ends.loaded == loadedBefore; ++i) r.h->Step();
  INDEP_REQUIRE_MSG(r.h->ends.loaded > loadedBefore, "the Japanese bank was not loaded after %u blocks", i);
  r.h->Step();  // the owner records the drain of the English bank in an update; the block applies it
  INDEP_REQUIRE_MSG(r.h->At(r.h->TotalFrames() - 1u, 0) > 0.01f, "the English voice still plays");
  // A new device while the English bank drains: the selection runs again and still sees its row.
  r.Dev(SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO);
  r.h->Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_LINE_OUT);
  if (s.source != SND_OUTPUT_PROFILE_SOURCE_BANK || s.profile != u) Describe("while the English bank drains", s);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  // The last English voice ends: the bank is unregistered, its row leaves the candidates.
  SND_CHECK_EQ(r.h->sys->Stop(line, 0.0f, nullptr), SND_OK);
  EXPECT_BUILTIN(r, "after the English bank is unregistered");
  SND_CHECK_EQ(r.S().device_kind, SND_DEVICE_KIND_LINE_OUT);
}

// bank-format.md §6 OPRF.transitionMs: "0 未満 = 書かれていない" -- 0 is an authored transition (the
// shortest), not the create-time default (100 ms here).
SND_TEST(IndepOutputProfileBank, AuthoredZeroTransitionIsNotTheDefault) {
  Rig r;
  SND_REQUIRE_EQ(r.h->created, SND_OK);
  ORow a;
  a.id = HashId("Zero");
  a.kindMask = K(SND_DEVICE_KIND_SPEAKERS);
  a.transitionMs = 0.0f;
  ORow b;
  b.id = HashId("Unauthored");
  b.kindMask = K(SND_DEVICE_KIND_LINE_OUT);
  r.Load("p", ProfileOnlyBank(HashId("P"), {a, b}));
  r.Dev(SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, HashId("Unauthored"), "unauthored");
  SND_CHECK_MSG(std::fabs(double(r.S().transition_seconds) - 0.1) < 1e-6, "default %.9g", double(r.S().transition_seconds));
  r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
  EXPECT_PROFILE(r, HashId("Zero"), "authored 0 ms");
  const float t = r.S().transition_seconds;
  SND_CHECK_MSG(t >= 0.0f && t < 0.05f, "authored 0 ms gave %.9g s (the 100 ms default is for unauthored rows)",
                double(t));
}

// ---------------------------------------------------------------------------------------------
// Negative subnormals and -0 (bank-format.md §6 OPRF: ranges read as real numbers; transitionMs "0 未満 =
// 書かれていない"; STATUS.md 5, 09: -0 is an authored 0 ms, a negative subnormal is below 0, stageAmount -0
// is published as -0). Each scenario runs with FTZ+DAZ on and off in the calling thread (which renders the
// blocks and runs the load jobs in this harness): the results must be the same.
// ---------------------------------------------------------------------------------------------

namespace {

std::uint32_t FBits(float f) { return std::bit_cast<std::uint32_t>(f); }

// Runs f(daz) with the calling thread's FTZ/DAZ set to `daz`; false when the CPU has no control for it.
template <class F>
bool UnderDaz(bool daz, F f) {
  if (daz && !snd::platform::GetCpuFeatures().denormalControl) return false;
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
  if (daz && !snd::platform::FlushDenormalsEnabled()) {
    snd::platform::RestoreFpControl(saved);
    SND_CHECK_MSG(false, "FTZ/DAZ could not be turned on");
    return false;
  }
  f();
  snd::platform::RestoreFpControl(saved);
  return true;
}

}  // namespace

SND_TEST(IndepOutputProfileBank, TransitionSignDecidesAuthoredWhateverDaz) {
  for (bool daz : {false, true}) {
    const bool ran = UnderDaz(daz, [daz] {
      Rig r;  // config transition 100 ms
      SND_REQUIRE_EQ(r.h->created, SND_OK);
      struct Case {
        const char* name;
        std::uint32_t bits;
        bool authoredZero;  // else not authored -> the create-time 100 ms
      };
      const Case cases[] = {{"NegSub1", 0x80000001u, false},
                            {"NegSubMax", 0x807FFFFFu, false},
                            {"MinusZero", 0x80000000u, true},
                            {"PlusZero", 0x00000000u, true}};
      std::vector<ORow> rows;
      const std::uint32_t kinds[] = {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_KIND_SPDIF,
                                     SND_DEVICE_KIND_NETWORK};
      for (int i = 0; i < 4; ++i) {
        ORow x;
        x.id = HashId(cases[i].name);
        x.kindMask = K(kinds[i]);
        x.transitionMs = std::bit_cast<float>(cases[i].bits);
        rows.push_back(x);
      }
      r.Load("p", ProfileOnlyBank(HashId("P"), rows));
      for (int i = 0; i < 4; ++i) {
        r.Dev(kinds[i], SND_DEVICE_TRANSPORT_UNKNOWN, SND_SPEAKER_LAYOUT_STEREO);
        EXPECT_PROFILE(r, HashId(cases[i].name), "transition case");
        const double t = double(r.S().transition_seconds);
        if (cases[i].authoredZero) {
          SND_CHECK_MSG(t >= 0.0 && t < 0.05, "%s (DAZ %s): authored 0 ms gave %.9g s", cases[i].name, daz ? "on" : "off", t);
        } else {
          SND_CHECK_MSG(std::fabs(t - 0.1) < 1e-6, "%s (DAZ %s): not authored should give the 100 ms default, got %.9g s",
                        cases[i].name, daz ? "on" : "off", t);
        }
      }
    });
    if (!ran) snd::test::Note("no denormal control on this CPU: the DAZ half is not run");
  }
}

SND_TEST(IndepOutputProfileBank, MinusZeroAmountIsPublishedAsMinusZeroWhateverDaz) {
  for (bool daz : {false, true}) {
    const bool ran = UnderDaz(daz, [daz] {
      Rig r;
      SND_REQUIRE_EQ(r.h->created, SND_OK);
      ORow a;
      a.id = HashId("MinusZeroAmount");
      a.kindMask = K(SND_DEVICE_KIND_SPEAKERS);
      a.stage = SND_OUTPUT_STAGE_TELEVISION;
      a.amount = std::bit_cast<float>(0x80000000u);
      ORow b;
      b.id = HashId("SubnormalAmount");
      b.kindMask = K(SND_DEVICE_KIND_LINE_OUT);
      b.stage = SND_OUTPUT_STAGE_TELEVISION;
      b.amount = std::bit_cast<float>(0x00000001u);  // inside [0, 1]: passes the checker
      r.Load("p", ProfileOnlyBank(HashId("P"), {a, b}));
      r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
      EXPECT_PROFILE(r, HashId("MinusZeroAmount"), "-0 amount");
      SND_CHECK_MSG(FBits(r.S().stage_amount) == 0x80000000u, "DAZ %s: stage_amount bits 0x%08x, expected -0",
                    daz ? "on" : "off", FBits(r.S().stage_amount));
      r.Dev(SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO);
      EXPECT_PROFILE(r, HashId("SubnormalAmount"), "subnormal amount");
      const float amt = r.S().stage_amount;
      SND_CHECK_MSG(amt >= 0.0f && amt <= 1.0f && !std::signbit(amt), "DAZ %s: stage_amount %g", daz ? "on" : "off",
                    double(amt));
    });
    if (!ran) snd::test::Note("no denormal control on this CPU: the DAZ half is not run");
  }
}

SND_TEST(IndepOutputProfileBank, NegativeSubnormalAmountIsRefusedAtLoadWhateverDaz) {
  for (bool daz : {false, true}) {
    const bool ran = UnderDaz(daz, [daz] {
      for (std::uint32_t bits : {0x80000001u, 0x807FFFFFu}) {
        Rig r;
        SND_REQUIRE_EQ(r.h->created, SND_OK);
        ORow a;
        a.id = HashId("Bad");
        a.kindMask = K(SND_DEVICE_KIND_SPEAKERS);
        a.amount = std::bit_cast<float>(bits);
        r.h->fs.AddFile("bad", ProfileOnlyBank(HashId("Bad"), {a}));
        const snd_bank_handle h = r.h->sys->LoadBankAsync("bad");
        std::uint32_t i = 0;
        for (; i < kMaxWaitBlocks && r.h->sys->GetBankState(h) == SND_BANK_STATE_LOADING; ++i) r.h->Step();
        SND_CHECK_MSG(r.h->sys->GetBankState(h) == SND_BANK_STATE_FAILED, "bits 0x%08x DAZ %s: bank state %u, expected FAILED",
                      bits, daz ? "on" : "off", r.h->sys->GetBankState(h));
        r.Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO);
        EXPECT_BUILTIN(r, "the refused bank offers no row");
      }
    });
    if (!ran) snd::test::Note("no denormal control on this CPU: the DAZ half is not run");
  }
}
