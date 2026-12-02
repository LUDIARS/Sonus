// Output profiles, the pure selection (snd/core/output_profile.hpp; WP-07 §1, D-227).
// Expected values are written from the design's table and rules (WP-07 §1, FINAL F9 / F10 / F12),
// row by row, never computed with the functions under test.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "snd/core/output_profile.hpp"
#include "snd/test/test.hpp"

using namespace snd::core::profile;

namespace {

constexpr std::uint32_t kKinds = 18;    // SND_DEVICE_KIND_UNKNOWN .. VIRTUAL
constexpr std::uint32_t kLayouts = 7;   // SND_SPEAKER_LAYOUT_UNKNOWN .. OTHER

struct Expect {
  std::uint32_t spatial, stage;
};

// The built-in table of WP-07 §1 written out for every kind, for layout STEREO.
// HDMI depends on the layout and is handled in the test.
Expect TableRow(std::uint32_t kind) {
  switch (kind) {
    case 0: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};       // UNKNOWN
    case 1: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_COMPACT_SPEAKER};  // BUILTIN_SPEAKER
    case 2: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};       // BUILTIN_EARPIECE
    case 3: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};       // SPEAKERS
    case 4: return {SND_SPATIAL_MODE_BINAURAL, SND_OUTPUT_STAGE_OFF};  // HEADPHONES
    case 5: return {SND_SPATIAL_MODE_BINAURAL, SND_OUTPUT_STAGE_OFF};  // HEADSET
    case 6: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};       // LINE_OUT
    case 7: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_TELEVISION};  // HDMI (stereo)
    case 8: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};       // SPDIF
    case 9: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};       // BLUETOOTH (form unknown)
    case 10: return {SND_SPATIAL_MODE_BINAURAL, SND_OUTPUT_STAGE_OFF};  // BLUETOOTH_HEADPHONES
    case 11: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};      // BLUETOOTH_HEADSET
    case 12: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};      // BLUETOOTH_SPEAKER
    case 13: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};      // EXTERNAL_DAC
    case 14: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};      // NETWORK
    case 15: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};      // CAR_AUDIO
    case 16: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};      // HEARING_AID
    case 17: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};      // VIRTUAL
    default: return {SND_SPATIAL_MODE_PAN, SND_OUTPUT_STAGE_OFF};
  }
}

bool SameFields(const Fields& a, const Fields& b) {
  return a.snapshot == b.snapshot && a.spatial == b.spatial && a.latency == b.latency && a.stage == b.stage &&
         a.latencyOffsetSeconds == b.latencyOffsetSeconds && a.stageAmount == b.stageAmount &&
         a.transitionSeconds == b.transitionSeconds;
}
bool SameResolved(const Resolved& a, const Resolved& b) {
  return a.source == b.source && a.profile == b.profile && a.used.kind == b.used.kind &&
         a.used.transport == b.used.transport && a.used.layout == b.used.layout &&
         a.used.channels == b.used.channels && SameFields(a.fields, b.fields) &&
         a.spatialEffective == b.spatialEffective && a.flags == b.flags;
}

Request Auto() {
  Request r;
  r.mode = SND_OUTPUT_PROFILE_AUTO;
  return r;
}

const Caps kStereoVoice{2u, SND_BINAURAL_PATH_VOICE};

Candidate Row(snd::Id id, std::uint32_t kindMask, std::uint64_t serial, std::uint32_t row) {
  Candidate c;
  c.id = id;
  c.kindMask = kindMask;
  c.bankSerial = serial;
  c.row = row;
  c.fields.spatial = SND_SPATIAL_MODE_PAN;
  c.fields.latency = SND_LATENCY_POLICY_DEVICE;
  c.fields.stage = SND_OUTPUT_STAGE_OFF;
  return c;
}

constexpr std::uint32_t K(std::uint32_t kind) { return 1u << kind; }

}  // namespace

SND_TEST(OutputProfileSelect, BuiltinTableAllKindsAndLayouts) {
  for (std::uint32_t kind = 0; kind < kKinds; ++kind) {
    for (std::uint32_t layout = 0; layout < kLayouts; ++layout) {
      const Fields f = BuiltinFor(DeviceInput{kind, 0u, layout, 2u});
      Expect e = TableRow(kind);
      if (kind == SND_DEVICE_KIND_HDMI) {
        e.stage = (layout == SND_SPEAKER_LAYOUT_UNKNOWN || layout == SND_SPEAKER_LAYOUT_MONO ||
                   layout == SND_SPEAKER_LAYOUT_STEREO)
                      ? SND_OUTPUT_STAGE_TELEVISION
                      : SND_OUTPUT_STAGE_OFF;
      }
      SND_CHECK_MSG(f.spatial == e.spatial && f.stage == e.stage, "kind %u layout %u: spatial %u stage %u",
                    kind, layout, f.spatial, f.stage);
      // Every row: no snapshot, latency DEVICE, offset 0, amount 1, transition not authored.
      SND_CHECK_EQ(f.snapshot, 0u);
      SND_CHECK_EQ(f.latency, SND_LATENCY_POLICY_DEVICE);
      SND_CHECK_EQ(f.latencyOffsetSeconds, 0.0f);
      SND_CHECK_EQ(f.stageAmount, 1.0f);
      SND_CHECK(f.transitionSeconds < 0.0f);
    }
  }
  // Transport never decides a built-in row (WP-02: many rows arrive with transport UNKNOWN).
  for (std::uint32_t kind = 0; kind < kKinds; ++kind) {
    for (std::uint32_t tr = 0; tr < 14u; ++tr) {
      const Fields a = BuiltinFor(DeviceInput{kind, tr, SND_SPEAKER_LAYOUT_STEREO, 2u});
      const Fields b = BuiltinFor(DeviceInput{kind, 0u, SND_SPEAKER_LAYOUT_STEREO, 2u});
      SND_CHECK(SameFields(a, b));
    }
  }
  // Kinds beyond the contract (a newer platform) are neutral.
  const Fields far = BuiltinFor(DeviceInput{31u, 0u, 2u, 2u});
  SND_CHECK(SameFields(far, NeutralFields()));
}

SND_TEST(OutputProfileSelect, AutoWithoutRowsIsBuiltin) {
  for (std::uint32_t kind = 0; kind < kKinds; ++kind) {
    const DeviceInput d{kind, 0u, SND_SPEAKER_LAYOUT_STEREO, 2u};
    const Resolved r = Resolve(Auto(), d, nullptr, 0u, kStereoVoice);
    SND_CHECK_EQ(r.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(r.profile, 0u);
    SND_CHECK(SameFields(r.fields, BuiltinFor(d)));
    SND_CHECK_EQ(r.spatialEffective, TableRow(kind).spatial);
    SND_CHECK_EQ(r.flags, 0u);
  }
}

SND_TEST(OutputProfileSelect, InheritResolution) {
  // Headphones: built-in BINAURAL / DEVICE / OFF. A row with every enum INHERIT takes them.
  const DeviceInput d{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2u};
  Candidate c = Row(77u, K(SND_DEVICE_KIND_HEADPHONES), 1u, 0u);
  c.fields = Fields{};
  c.fields.snapshot = 0x1234u;
  c.fields.spatial = SND_SPATIAL_MODE_INHERIT;
  c.fields.latency = SND_LATENCY_POLICY_INHERIT;
  c.fields.stage = SND_OUTPUT_STAGE_INHERIT;
  c.fields.latencyOffsetSeconds = 0.25f;
  c.fields.stageAmount = 0.5f;
  c.fields.transitionSeconds = 2.0f;
  const Resolved r = Resolve(Auto(), d, &c, 1u, kStereoVoice);
  SND_CHECK_EQ(r.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(r.profile, 77u);
  SND_CHECK_EQ(r.fields.snapshot, 0x1234u);
  SND_CHECK_EQ(r.fields.spatial, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(r.fields.latency, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(r.fields.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(r.fields.latencyOffsetSeconds, 0.25f);
  SND_CHECK_EQ(r.fields.stageAmount, 0.5f);
  SND_CHECK_EQ(r.fields.transitionSeconds, 2.0f);
  SND_CHECK_EQ(r.spatialEffective, SND_SPATIAL_MODE_BINAURAL);
  // Built-in speaker: INHERIT stage -> COMPACT_SPEAKER. The snapshot 0 stays 0 (never inherits).
  const DeviceInput s{SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2u};
  Candidate cs = c;
  cs.kindMask = K(SND_DEVICE_KIND_BUILTIN_SPEAKER);
  cs.fields.snapshot = 0u;
  const Resolved rs = Resolve(Auto(), s, &cs, 1u, kStereoVoice);
  SND_CHECK_EQ(rs.fields.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(rs.fields.spatial, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(rs.fields.snapshot, 0u);
  // Explicit values are kept against the built-in.
  Candidate ce = cs;
  ce.fields.spatial = SND_SPATIAL_MODE_BINAURAL;
  ce.fields.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  ce.fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  const Resolved re = Resolve(Auto(), s, &ce, 1u, kStereoVoice);
  SND_CHECK_EQ(re.fields.spatial, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(re.fields.latency, SND_LATENCY_POLICY_OFFSET_ONLY);
  SND_CHECK_EQ(re.fields.stage, SND_OUTPUT_STAGE_TELEVISION);
}

SND_TEST(OutputProfileSelect, UnknownEnumValuesInherit) {
  const DeviceInput d{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2u};
  Candidate c = Row(5u, K(SND_DEVICE_KIND_HDMI), 1u, 0u);
  c.fields.spatial = 3u;    // one past BINAURAL
  c.fields.latency = 4u;    // one past OFFSET_ONLY
  c.fields.stage = 4u;      // one past TELEVISION
  const Resolved r = Resolve(Auto(), d, &c, 1u, kStereoVoice);
  SND_CHECK_EQ(r.fields.spatial, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(r.fields.latency, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(r.fields.stage, SND_OUTPUT_STAGE_TELEVISION);
  c.fields.spatial = 0xFFFFFFFFu;
  c.fields.latency = 0x80000000u;
  c.fields.stage = 255u;
  const Resolved r2 = Resolve(Auto(), d, &c, 1u, kStereoVoice);
  SND_CHECK_EQ(r2.fields.spatial, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(r2.fields.latency, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(r2.fields.stage, SND_OUTPUT_STAGE_TELEVISION);
}

SND_TEST(OutputProfileSelect, FloatSanitising) {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  const DeviceInput d{SND_DEVICE_KIND_SPEAKERS, 0u, SND_SPEAKER_LAYOUT_STEREO, 2u};
  struct Case {
    float offset, amount, transition;
    float wantOffset, wantAmount, wantTransition;
  };
  const Case cases[] = {
      {nan, nan, nan, 0.0f, 1.0f, -1.0f},
      {inf, inf, inf, 0.0f, 1.0f, -1.0f},
      {-inf, -inf, -inf, 0.0f, 1.0f, -1.0f},
      {1.5f, 1.5f, 12.0f, 1.0f, 1.0f, 10.0f},
      {-2.0f, -0.5f, -0.5f, -1.0f, 0.0f, -1.0f},
      {-1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f},
      {1.0f, 1.0f, 10.0f, 1.0f, 1.0f, 10.0f},
      {0.125f, 0.75f, 0.25f, 0.125f, 0.75f, 0.25f},
  };
  for (const Case& k : cases) {
    Candidate c = Row(9u, K(SND_DEVICE_KIND_SPEAKERS), 1u, 0u);
    c.fields.latencyOffsetSeconds = k.offset;
    c.fields.stageAmount = k.amount;
    c.fields.transitionSeconds = k.transition;
    const Resolved r = Resolve(Auto(), d, &c, 1u, kStereoVoice);
    SND_CHECK_EQ(r.fields.latencyOffsetSeconds, k.wantOffset);
    SND_CHECK_EQ(r.fields.stageAmount, k.wantAmount);
    SND_CHECK_EQ(r.fields.transitionSeconds, k.wantTransition);
  }
}

SND_TEST(OutputProfileSelect, MatchesMasks) {
  const DeviceInput d{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2u};
  Candidate c = Row(1u, K(SND_DEVICE_KIND_HEADPHONES), 1u, 0u);
  SND_CHECK(Matches(c, d));
  c.transportMask = K(SND_DEVICE_TRANSPORT_USB);
  SND_CHECK(Matches(c, d));
  c.transportMask = K(SND_DEVICE_TRANSPORT_BLUETOOTH);
  SND_CHECK(!Matches(c, d));
  c.transportMask = 0u;
  c.layoutMask = K(SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK(Matches(c, d));
  c.layoutMask = K(SND_SPEAKER_LAYOUT_MONO);
  SND_CHECK(!Matches(c, d));
  c.layoutMask = 0u;
  c.kindMask = K(SND_DEVICE_KIND_HEADSET);
  SND_CHECK(!Matches(c, d));
  c.kindMask = 0xFFFFFFFFu;
  SND_CHECK(Matches(c, d));
  // Values outside the mask width never match (no undefined shift).
  SND_CHECK(!Matches(c, DeviceInput{32u, 0u, 2u, 2u}));
  SND_CHECK(!Matches(c, DeviceInput{0xFFFFFFFFu, 0u, 2u, 2u}));
  c.transportMask = 0xFFFFFFFFu;
  SND_CHECK(!Matches(c, DeviceInput{4u, 40u, 2u, 2u}));
  c.layoutMask = 0xFFFFFFFFu;
  SND_CHECK(!Matches(c, DeviceInput{4u, 3u, 77u, 2u}));
}

SND_TEST(OutputProfileSelect, OrderingEachTieLevel) {
  const DeviceInput d{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2u};
  const std::uint32_t kh = K(SND_DEVICE_KIND_HEADPHONES);
  // Level 1: specificity (transport 2 + layout 1) beats priority, serial and row.
  Candidate kindOnly = Row(1u, kh, 9u, 0u);
  kindOnly.priority = 100u;
  Candidate layout = Row(2u, kh, 1u, 5u);
  layout.layoutMask = K(SND_SPEAKER_LAYOUT_STEREO);
  Candidate transport = Row(3u, kh, 1u, 6u);
  transport.transportMask = K(SND_DEVICE_TRANSPORT_USB);
  Candidate both = Row(4u, kh, 1u, 7u);
  both.transportMask = K(SND_DEVICE_TRANSPORT_USB);
  both.layoutMask = K(SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK(Precedes(layout, kindOnly));
  SND_CHECK(Precedes(transport, layout));
  SND_CHECK(Precedes(both, transport));
  const Candidate all[] = {kindOnly, layout, transport, both};
  SND_CHECK_EQ(Resolve(Auto(), d, all, 4u, kStereoVoice).profile, 4u);
  SND_CHECK_EQ(Resolve(Auto(), d, all, 3u, kStereoVoice).profile, 3u);
  SND_CHECK_EQ(Resolve(Auto(), d, all, 2u, kStereoVoice).profile, 2u);
  // Level 2: equal specificity -> higher priority.
  Candidate p1 = Row(10u, kh, 9u, 0u);
  Candidate p2 = Row(11u, kh, 1u, 9u);
  p2.priority = 1u;
  SND_CHECK(Precedes(p2, p1));
  SND_CHECK(!Precedes(p1, p2));
  // Level 3: equal priority -> the bank registered last (larger serial).
  Candidate s1 = Row(12u, kh, 3u, 0u);
  Candidate s2 = Row(13u, kh, 4u, 9u);
  SND_CHECK(Precedes(s2, s1));
  SND_CHECK(!Precedes(s1, s2));
  // Level 4: same bank -> smaller row.
  Candidate r1 = Row(14u, kh, 4u, 2u);
  Candidate r2 = Row(15u, kh, 4u, 3u);
  SND_CHECK(Precedes(r1, r2));
  SND_CHECK(!Precedes(r2, r1));
  // Irreflexive.
  SND_CHECK(!Precedes(r1, r1));
}

SND_TEST(OutputProfileSelect, ManualKindUsesUnknownTransport) {
  Request r;
  r.mode = SND_OUTPUT_PROFILE_MANUAL;
  r.manualKind = SND_DEVICE_KIND_BUILTIN_SPEAKER;
  const DeviceInput actual{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2u};
  // A row that requires transport USB does not match the manual kind (transport becomes UNKNOWN).
  Candidate usb = Row(1u, K(SND_DEVICE_KIND_BUILTIN_SPEAKER), 1u, 0u);
  usb.transportMask = K(SND_DEVICE_TRANSPORT_USB);
  const Resolved a = Resolve(r, actual, &usb, 1u, kStereoVoice);
  SND_CHECK_EQ(a.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(a.used.kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(a.used.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(a.used.layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(a.used.channels, 2u);
  SND_CHECK_EQ(a.fields.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(a.spatialEffective, SND_SPATIAL_MODE_PAN);
  // A kind-only row matches.
  Candidate any = Row(2u, K(SND_DEVICE_KIND_BUILTIN_SPEAKER), 1u, 1u);
  const Resolved b = Resolve(r, actual, &any, 1u, kStereoVoice);
  SND_CHECK_EQ(b.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(b.profile, 2u);
  // MANUAL with no kind and no id follows the actual device.
  Request none;
  none.mode = SND_OUTPUT_PROFILE_MANUAL;
  const Resolved c = Resolve(none, actual, nullptr, 0u, kStereoVoice);
  SND_CHECK_EQ(c.used.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(c.used.transport, SND_DEVICE_TRANSPORT_USB);
  SND_CHECK_EQ(c.spatialEffective, SND_SPATIAL_MODE_BINAURAL);
}

SND_TEST(OutputProfileSelect, ManualIdFoundAndNotFound) {
  const DeviceInput actual{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2u};
  Candidate tv = Row(0x700u, K(SND_DEVICE_KIND_HDMI), 1u, 0u);  // does not match the device
  tv.fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  Candidate tvHigh = Row(0x700u, K(SND_DEVICE_KIND_HDMI), 2u, 0u);  // same id, later bank: wins
  tvHigh.fields.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  Candidate hp = Row(0x400u, K(SND_DEVICE_KIND_HEADPHONES), 1u, 1u);
  const Candidate rows[] = {tv, hp, tvHigh};
  Request r;
  r.mode = SND_OUTPUT_PROFILE_MANUAL;
  r.manualProfile = 0x700u;
  const Resolved a = Resolve(r, actual, rows, 3u, kStereoVoice);
  SND_CHECK_EQ(a.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(a.profile, 0x700u);
  SND_CHECK_EQ(a.fields.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(a.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  // Not loaded: automatic choice + MANUAL_NOT_FOUND.
  r.manualProfile = 0x999u;
  const Resolved b = Resolve(r, actual, rows, 3u, kStereoVoice);
  SND_CHECK_EQ(b.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(b.profile, 0x400u);
  SND_CHECK(b.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
  const Resolved c = Resolve(r, actual, nullptr, 0u, kStereoVoice);
  SND_CHECK_EQ(c.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK(c.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
  SND_CHECK_EQ(c.spatialEffective, SND_SPATIAL_MODE_BINAURAL);
  // The id is ignored outside MANUAL.
  Request a2 = Auto();
  a2.manualProfile = 0x700u;
  SND_CHECK_EQ(Resolve(a2, actual, rows, 3u, kStereoVoice).profile, 0x400u);
}

SND_TEST(OutputProfileSelect, ModeOffIsNeutral) {
  Request r;
  r.mode = SND_OUTPUT_PROFILE_OFF;
  r.manualProfile = 0x400u;
  r.manualKind = SND_DEVICE_KIND_BUILTIN_SPEAKER;
  const DeviceInput actual{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2u};
  const Candidate hp = Row(0x400u, K(SND_DEVICE_KIND_HEADPHONES), 1u, 0u);
  const Resolved a = Resolve(r, actual, &hp, 1u, kStereoVoice);
  SND_CHECK_EQ(a.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(a.profile, 0u);
  SND_CHECK_EQ(a.fields.snapshot, 0u);
  SND_CHECK_EQ(a.fields.spatial, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(a.fields.latency, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(a.fields.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(a.spatialEffective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(a.flags, 0u);
  SND_CHECK_EQ(a.used.kind, SND_DEVICE_KIND_HEADPHONES);  // OFF reports the actual device
}

SND_TEST(OutputProfileSelect, LiveOverrideWinsOverOffAndManual) {
  const DeviceInput actual{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2u};
  const DeviceInput liveDev{SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2u};
  const Candidate hp = Row(0x400u, K(SND_DEVICE_KIND_HEADPHONES), 1u, 0u);
  Candidate tv = Row(0x700u, K(SND_DEVICE_KIND_HDMI), 1u, 1u);
  tv.fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  const Candidate rows[] = {hp, tv};
  for (std::uint32_t mode : {SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_MANUAL, SND_OUTPUT_PROFILE_OFF}) {
    Request r;
    r.mode = mode;
    r.manualProfile = 0x400u;
    r.manualKind = SND_DEVICE_KIND_HEADPHONES;
    r.live = true;
    r.liveDevice = liveDev;
    // By device: the built-in speaker (no row matches it).
    const Resolved a = Resolve(r, actual, rows, 2u, kStereoVoice);
    SND_CHECK_EQ(a.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(a.used.kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
    SND_CHECK_EQ(a.used.transport, SND_DEVICE_TRANSPORT_BUILTIN);
    SND_CHECK_EQ(a.fields.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    SND_CHECK(a.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE);
    // By id: the override's profile, not the manual one.
    r.liveProfile = 0x700u;
    const Resolved b = Resolve(r, actual, rows, 2u, kStereoVoice);
    SND_CHECK_EQ(b.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
    SND_CHECK_EQ(b.profile, 0x700u);
    SND_CHECK_EQ(b.fields.stage, SND_OUTPUT_STAGE_TELEVISION);
  }
}

SND_TEST(OutputProfileSelect, BinauralEffectiveAndFallback) {
  struct Case {
    std::uint32_t path, channels, layout;
    bool binaural;
  };
  const Case cases[] = {
      {SND_BINAURAL_PATH_VOICE, 2u, SND_SPEAKER_LAYOUT_STEREO, true},
      {SND_BINAURAL_PATH_VIRTUALISER, 2u, SND_SPEAKER_LAYOUT_STEREO, true},
      {SND_BINAURAL_PATH_VOICE, 0u, SND_SPEAKER_LAYOUT_UNKNOWN, true},  // unknown is not mono
      {SND_BINAURAL_PATH_NONE, 2u, SND_SPEAKER_LAYOUT_STEREO, false},
      {SND_BINAURAL_PATH_VOICE, 1u, SND_SPEAKER_LAYOUT_STEREO, false},
      {SND_BINAURAL_PATH_VOICE, 2u, SND_SPEAKER_LAYOUT_MONO, false},
      {SND_BINAURAL_PATH_VOICE, 1u, SND_SPEAKER_LAYOUT_MONO, false},
  };
  for (const Case& k : cases) {
    const DeviceInput d{SND_DEVICE_KIND_HEADPHONES, 0u, k.layout, k.channels};
    const Resolved r = Resolve(Auto(), d, nullptr, 0u, Caps{2u, k.path});
    SND_CHECK_EQ(r.fields.spatial, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(r.spatialEffective, k.binaural ? SND_SPATIAL_MODE_BINAURAL : SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ((r.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK) != 0u, !k.binaural);
  }
  // A PAN profile never sets the fallback flag.
  const Resolved p = Resolve(Auto(), DeviceInput{SND_DEVICE_KIND_SPEAKERS, 0u, SND_SPEAKER_LAYOUT_MONO, 1u}, nullptr,
                             0u, Caps{2u, SND_BINAURAL_PATH_NONE});
  SND_CHECK_EQ(p.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK, 0u);
}

SND_TEST(OutputProfileSelect, SurroundFlags) {
  const std::uint32_t surround[] = {SND_SPEAKER_LAYOUT_QUAD, SND_SPEAKER_LAYOUT_SURROUND_5,
                                    SND_SPEAKER_LAYOUT_SURROUND_7};
  const std::uint32_t other[] = {SND_SPEAKER_LAYOUT_UNKNOWN, SND_SPEAKER_LAYOUT_MONO, SND_SPEAKER_LAYOUT_STEREO,
                                 SND_SPEAKER_LAYOUT_OTHER};
  for (std::uint32_t render : {1u, 2u, 4u, 6u, 8u}) {
    const bool active = render == 4u || render == 6u || render == 8u;
    for (std::uint32_t layout : surround) {
      for (std::uint32_t mode : {SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_OFF}) {
        Request r;
        r.mode = mode;
        const Resolved x = Resolve(r, DeviceInput{SND_DEVICE_KIND_HDMI, 0u, layout, 6u}, nullptr, 0u,
                                   Caps{render, SND_BINAURAL_PATH_NONE});
        SND_CHECK_EQ((x.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE) != 0u, active);
        SND_CHECK_EQ((x.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK) != 0u, !active);
        SND_CHECK_EQ(x.spatialEffective, SND_SPATIAL_MODE_PAN);  // surround is never a mode
        SND_CHECK_EQ(x.fields.stage, SND_OUTPUT_STAGE_OFF);  // HDMI surround: neutral
      }
    }
    for (std::uint32_t layout : other) {
      const Resolved x = Resolve(Auto(), DeviceInput{SND_DEVICE_KIND_HDMI, 0u, layout, 2u}, nullptr, 0u,
                                 Caps{render, SND_BINAURAL_PATH_NONE});
      SND_CHECK_EQ(x.flags & (SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE | SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK),
                   0u);
    }
  }
}

SND_TEST(OutputProfileSelect, ResolveEqualsSelectorWithShuffledOffers) {
  // Many rows with every tie level; every permutation family gives the same winner.
  std::vector<Candidate> rows;
  std::uint32_t seed = 12345u;
  auto next = [&seed]() {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
  };
  for (std::uint32_t i = 0; i < 48u; ++i) {
    Candidate c;
    c.id = 0x100u + next() % 6u;
    c.kindMask = (next() & 1u) != 0u ? 0xFFFFFFFFu : K(next() % kKinds);
    c.transportMask = (next() % 3u) == 0u ? K(next() % 14u) : 0u;
    c.layoutMask = (next() % 3u) == 0u ? K(next() % kLayouts) : 0u;
    c.priority = next() % 3u;
    c.bankSerial = next() % 4u;
    c.row = i;  // (serial, row) distinct
    c.fields.spatial = next() % 4u;
    c.fields.latency = next() % 5u;
    c.fields.stage = next() % 5u;
    c.fields.snapshot = next() % 3u;
    c.fields.stageAmount = static_cast<float>(next() % 5u) * 0.25f;
    rows.push_back(c);
  }
  const DeviceInput devices[] = {
      {SND_DEVICE_KIND_HEADPHONES, 2u, 2u, 2u}, {SND_DEVICE_KIND_HDMI, 6u, 4u, 6u}, {0u, 0u, 0u, 0u},
      {SND_DEVICE_KIND_BUILTIN_SPEAKER, 1u, 2u, 2u}, {SND_DEVICE_KIND_BLUETOOTH, 4u, 2u, 2u}};
  for (const DeviceInput& d : devices) {
    for (std::uint32_t wanted : {0u, 0x101u, 0x103u, 0x999u}) {
      Request r;
      r.mode = wanted != 0u ? SND_OUTPUT_PROFILE_MANUAL : SND_OUTPUT_PROFILE_AUTO;
      r.manualProfile = wanted;
      const Resolved ref = Resolve(r, d, rows.data(), static_cast<std::uint32_t>(rows.size()), kStereoVoice);
      // Brute-force winner from the rules, independent of the Selector's single pass.
      const Candidate* best = nullptr;
      if (wanted != 0u) {
        for (const Candidate& c : rows) {
          if (c.id == wanted && (best == nullptr || Precedes(c, *best))) best = &c;
        }
      }
      if (best == nullptr) {
        for (const Candidate& c : rows) {
          if (Matches(c, d) && (best == nullptr || Precedes(c, *best))) best = &c;
        }
      }
      if (best != nullptr) {
        SND_CHECK_EQ(ref.profile, best->id);
        SND_CHECK_EQ(ref.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
      } else {
        SND_CHECK_EQ(ref.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
      }
      std::vector<Candidate> shuffled = rows;
      for (std::uint32_t round = 0; round < 20u; ++round) {
        for (std::size_t i = shuffled.size(); i > 1u; --i) std::swap(shuffled[i - 1u], shuffled[next() % i]);
        Selector s(r, d);
        for (const Candidate& c : shuffled) s.Offer(c);
        SND_CHECK(SameResolved(s.Finish(kStereoVoice), ref));
      }
    }
  }
}

SND_TEST(OutputProfileSelect, NeutralManualChoice) {
  Request r;
  r.mode = SND_OUTPUT_PROFILE_MANUAL;
  r.neutral = true;
  const Candidate row = Row(0x11u, 0xFFFFFFFFu, 1u, 0u);  // matches every device
  for (std::uint32_t kind = 0; kind < kKinds; ++kind) {
    const DeviceInput d{kind, 0u, SND_SPEAKER_LAYOUT_STEREO, 2u};
    const Resolved x = Resolve(r, d, &row, 1u, kStereoVoice);
    SND_CHECK_EQ(x.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(x.profile, 0u);
    SND_CHECK(SameFields(x.fields, NeutralFields()));
    SND_CHECK_EQ(x.used.kind, kind);
  }
  // Only in MANUAL; a live override still wins.
  Request a = r;
  a.mode = SND_OUTPUT_PROFILE_AUTO;
  SND_CHECK_EQ(Resolve(a, DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0u, 2u, 2u}, nullptr, 0u, kStereoVoice).spatialEffective,
               SND_SPATIAL_MODE_BINAURAL);
  Request l = r;
  l.live = true;
  l.liveDevice = DeviceInput{SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u, 2u, 2u};
  SND_CHECK_EQ(Resolve(l, DeviceInput{}, nullptr, 0u, kStereoVoice).fields.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
}
