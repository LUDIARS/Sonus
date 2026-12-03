// Independent tests of the output profiles in core (device-adaptive audio WP-07; FINAL F4-F7, F9-F12,
// §1.1, §1.3, §1.5, seams S5-S9, S12, S13; decisions D-227-D-231). Written from FINAL.md, the brief
// (wp/WP-07-core-output-profiles.md, "Attack surface for the independent tester"), CONTRACTS.md and the
// declarations of output_profile.hpp / core.hpp / commands.hpp / types.h only; not from the
// implementation.
//
// The selection oracle below is built from D-227 and the brief's rules 1-8:
//   used device: live override -> its device; MANUAL with a kind -> {kind, 0, actual layout, channels};
//   OFF without live -> source NONE, neutral fields; wanted id (live / MANUAL) found -> that row,
//   else MANUAL_NOT_FOUND; otherwise the first matching row in (specificity, priority, later bank,
//   smaller row) order; INHERIT / unknown enums fall back to the built-in value; snapshot never
//   inherits; floats sanitised; binaural effective only with a path, channels != 1, layout != MONO;
//   SURROUND_ACTIVE for QUAD / 5 / 7 with a 4 / 6 / 8-channel render, else SURROUND_FALLBACK.
// Built-in table (D-227, F12): HEADPHONES / HEADSET / BLUETOOTH_HEADPHONES -> BINAURAL; BUILTIN_SPEAKER
// -> COMPACT_SPEAKER; HDMI with UNKNOWN / MONO / STEREO -> TELEVISION; everything else neutral.
//
// No value that went through libm is compared with a literal bit pattern.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <thread>
#include <vector>

#include "harness.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/internal/commands.hpp"
#include "snd/internal/notify.hpp"
#include "snd/music/music_system.hpp"

using namespace coretest;
using snd::HashId;
namespace P = snd::core::profile;
namespace cmd = snd::cmd;

namespace {

// ============================================================================================
// Oracle (pure)
// ============================================================================================

P::Fields ONeutral() {
  P::Fields f;
  f.snapshot = 0;
  f.spatial = SND_SPATIAL_MODE_PAN;
  f.latency = SND_LATENCY_POLICY_DEVICE;
  f.stage = SND_OUTPUT_STAGE_OFF;
  f.latencyOffsetSeconds = 0.0f;
  f.stageAmount = 1.0f;
  f.transitionSeconds = -1.0f;
  return f;
}

P::Fields OBuiltin(const P::DeviceInput& d) {
  P::Fields f = ONeutral();
  switch (d.kind) {
    case SND_DEVICE_KIND_HEADPHONES:
    case SND_DEVICE_KIND_HEADSET:
    case SND_DEVICE_KIND_BLUETOOTH_HEADPHONES:
      f.spatial = SND_SPATIAL_MODE_BINAURAL;
      break;
    case SND_DEVICE_KIND_BUILTIN_SPEAKER:
      f.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
      break;
    case SND_DEVICE_KIND_HDMI:
      if (d.layout == SND_SPEAKER_LAYOUT_UNKNOWN || d.layout == SND_SPEAKER_LAYOUT_MONO ||
          d.layout == SND_SPEAKER_LAYOUT_STEREO) {
        f.stage = SND_OUTPUT_STAGE_TELEVISION;
      }
      break;
    default:
      break;
  }
  return f;
}

bool Bit(std::uint32_t mask, std::uint32_t n) { return n < 32u && ((mask >> n) & 1u) != 0u; }

bool OMatches(const P::Candidate& c, const P::DeviceInput& d) {
  return Bit(c.kindMask, d.kind) && (c.transportMask == 0u || Bit(c.transportMask, d.transport)) &&
         (c.layoutMask == 0u || Bit(c.layoutMask, d.layout));
}

std::uint32_t Spec(const P::Candidate& c) { return (c.transportMask != 0u ? 2u : 0u) + (c.layoutMask != 0u ? 1u : 0u); }

bool OPrecedes(const P::Candidate& a, const P::Candidate& b) {
  if (Spec(a) != Spec(b)) return Spec(a) > Spec(b);
  if (a.priority != b.priority) return a.priority > b.priority;
  if (a.bankSerial != b.bankSerial) return a.bankSerial > b.bankSerial;
  return a.row < b.row;
}

float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

P::Fields OResolveFields(const P::Fields& row, const P::DeviceInput& d) {
  const P::Fields b = OBuiltin(d);
  P::Fields f;
  f.snapshot = row.snapshot;
  f.spatial = (row.spatial == SND_SPATIAL_MODE_PAN || row.spatial == SND_SPATIAL_MODE_BINAURAL) ? row.spatial : b.spatial;
  f.latency = (row.latency >= SND_LATENCY_POLICY_DEVICE && row.latency <= SND_LATENCY_POLICY_OFFSET_ONLY) ? row.latency
                                                                                                          : b.latency;
  f.stage = (row.stage >= SND_OUTPUT_STAGE_OFF && row.stage <= SND_OUTPUT_STAGE_TELEVISION) ? row.stage : b.stage;
  f.latencyOffsetSeconds = std::isfinite(row.latencyOffsetSeconds) ? Clamp(row.latencyOffsetSeconds, -1.0f, 1.0f)
                                                                   : b.latencyOffsetSeconds;
  f.stageAmount = std::isfinite(row.stageAmount) ? Clamp(row.stageAmount, 0.0f, 1.0f) : b.stageAmount;
  if (!std::isfinite(row.transitionSeconds) || row.transitionSeconds < 0.0f) {
    f.transitionSeconds = -1.0f;
  } else {
    f.transitionSeconds = std::min(row.transitionSeconds, 10.0f);
  }
  return f;
}

P::Resolved OResolve(const P::Request& r, const P::DeviceInput& actual, const P::Candidate* c, std::uint32_t n,
                     const P::Caps& caps) {
  P::Resolved out;
  P::DeviceInput used = actual;
  if (r.live) {
    used = r.liveDevice;
  } else if (r.mode == SND_OUTPUT_PROFILE_MANUAL && r.manualKind != 0u) {
    used = P::DeviceInput{r.manualKind, 0u, actual.layout, actual.channels};
  }
  out.used = used;
  std::uint32_t flags = 0;
  if (!r.live && r.mode == SND_OUTPUT_PROFILE_MANUAL && r.neutral) {
    // Decision 1 of the WP-07 review: the neutral manual choice, whatever the device.
    out.source = SND_OUTPUT_PROFILE_SOURCE_BUILTIN;
    out.profile = 0;
    out.fields = ONeutral();
    out.spatialEffective = SND_SPATIAL_MODE_PAN;
  } else if (!r.live && r.mode == SND_OUTPUT_PROFILE_OFF) {
    out.source = SND_OUTPUT_PROFILE_SOURCE_NONE;
    out.profile = 0;
    out.fields = ONeutral();
    out.spatialEffective = SND_SPATIAL_MODE_PAN;
  } else {
    const snd::Id wanted = r.live ? r.liveProfile : (r.mode == SND_OUTPUT_PROFILE_MANUAL ? r.manualProfile : 0u);
    const P::Candidate* best = nullptr;
    if (wanted != 0u) {
      for (std::uint32_t i = 0; i < n; ++i) {
        if (c[i].id == wanted && (best == nullptr || OPrecedes(c[i], *best))) best = &c[i];
      }
      if (best == nullptr) flags |= SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND;
    }
    if (best == nullptr) {
      for (std::uint32_t i = 0; i < n; ++i) {
        if (OMatches(c[i], used) && (best == nullptr || OPrecedes(c[i], *best))) best = &c[i];
      }
    }
    if (best != nullptr) {
      out.source = SND_OUTPUT_PROFILE_SOURCE_BANK;
      out.profile = best->id;
      out.fields = OResolveFields(best->fields, used);
    } else {
      out.source = SND_OUTPUT_PROFILE_SOURCE_BUILTIN;
      out.profile = 0;
      out.fields = OBuiltin(used);
    }
    out.spatialEffective = SND_SPATIAL_MODE_PAN;
    if (out.fields.spatial == SND_SPATIAL_MODE_BINAURAL) {
      if (caps.binauralPath != SND_BINAURAL_PATH_NONE && used.channels != 1u && used.layout != SND_SPEAKER_LAYOUT_MONO) {
        out.spatialEffective = SND_SPATIAL_MODE_BINAURAL;
      } else {
        flags |= SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK;
      }
    }
  }
  if (used.layout == SND_SPEAKER_LAYOUT_QUAD || used.layout == SND_SPEAKER_LAYOUT_SURROUND_5 ||
      used.layout == SND_SPEAKER_LAYOUT_SURROUND_7) {
    const bool wide = caps.renderChannels == 4u || caps.renderChannels == 6u || caps.renderChannels == 8u;
    flags |= wide ? SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE : SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK;
  }
  if (r.live) flags |= SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE;
  out.flags = flags;
  return out;
}

bool SameFloat(float a, float b) { return a == b || (std::isnan(a) && std::isnan(b)); }
bool SameTransition(float a, float b) { return (a < 0.0f && b < 0.0f) || a == b; }

bool SameFields(const P::Fields& a, const P::Fields& b) {
  return a.snapshot == b.snapshot && a.spatial == b.spatial && a.latency == b.latency && a.stage == b.stage &&
         SameFloat(a.latencyOffsetSeconds, b.latencyOffsetSeconds) && SameFloat(a.stageAmount, b.stageAmount) &&
         SameTransition(a.transitionSeconds, b.transitionSeconds);
}
bool SameDevice(const P::DeviceInput& a, const P::DeviceInput& b) {
  return a.kind == b.kind && a.transport == b.transport && a.layout == b.layout && a.channels == b.channels;
}
bool SameResolved(const P::Resolved& a, const P::Resolved& b) {
  return a.source == b.source && a.profile == b.profile && SameDevice(a.used, b.used) && SameFields(a.fields, b.fields) &&
         a.spatialEffective == b.spatialEffective && a.flags == b.flags;
}
// STATUS 5 / types.h change_count: what is applied = bank or not, bank id, resolved fields, effective spatial mode.
// Two results with the same applied profile are not a switch (at most a restatement).
bool SameApplied(const P::Resolved& a, const P::Resolved& b) {
  return (a.source == SND_OUTPUT_PROFILE_SOURCE_BANK) == (b.source == SND_OUTPUT_PROFILE_SOURCE_BANK) &&
         a.profile == b.profile && SameFields(a.fields, b.fields) && a.spatialEffective == b.spatialEffective;
}

void Describe(const char* what, const P::Resolved& x) {
  snd::test::Note("%s: src %u prof %u used {%u,%u,%u,%u} snap %u sp %u lat %u st %u off %g amt %g tr %g eff %u flags 0x%x",
                  what, x.source, x.profile, x.used.kind, x.used.transport, x.used.layout, x.used.channels,
                  x.fields.snapshot, x.fields.spatial, x.fields.latency, x.fields.stage,
                  double(x.fields.latencyOffsetSeconds), double(x.fields.stageAmount),
                  double(x.fields.transitionSeconds), x.spatialEffective, x.flags);
}

// Deterministic generator (no libm).
struct Lcg {
  std::uint64_t s;
  std::uint32_t Next() {
    s = s * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<std::uint32_t>(s >> 33);
  }
  std::uint32_t Below(std::uint32_t n) { return Next() % n; }
};

float HostileFloat(Lcg& g) {
  static const float v[] = {0.0f, -0.0f, 0.25f, 0.5f, 1.0f, -1.0f, 2.0f, -3.0f, 11.0f, 1e-40f, 0.75f,
                            std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                            -std::numeric_limits<float>::infinity(), -0.5f};
  return v[g.Below(sizeof v / sizeof v[0])];
}

std::uint32_t RandomEnum(Lcg& g) {
  static const std::uint32_t v[] = {0u, 1u, 2u, 3u, 4u, 7u, 255u, 0xFFFFFFFFu};
  return v[g.Below(sizeof v / sizeof v[0])];
}

P::DeviceInput RandomDevice(Lcg& g) {
  static const std::uint32_t ch[] = {0u, 1u, 2u, 4u, 6u, 8u, 255u};
  return P::DeviceInput{g.Below(32), g.Below(32), g.Below(7), ch[g.Below(7)]};
}

std::uint32_t RandomMask(Lcg& g, std::uint32_t bits) {
  switch (g.Below(5)) {
    case 0: return 0u;
    case 1: return 0xFFFFFFFFu;
    case 2: return 1u << g.Below(bits);
    default: {
      std::uint32_t m = 0;
      for (std::uint32_t i = 0; i < bits; ++i) {
        if (g.Below(3) == 0u) m |= 1u << i;
      }
      return m;
    }
  }
}

std::vector<P::Candidate> RandomCandidates(Lcg& g) {
  std::vector<P::Candidate> v(g.Below(13));
  std::vector<std::uint64_t> usedKeys;
  for (std::size_t i = 0; i < v.size(); ++i) {
    P::Candidate& c = v[i];
    c.id = 1u + g.Below(5);
    c.kindMask = RandomMask(g, 20);
    c.transportMask = g.Below(2) == 0u ? 0u : RandomMask(g, 14);
    c.layoutMask = g.Below(2) == 0u ? 0u : RandomMask(g, 7);
    c.priority = g.Below(3);
    // (bankSerial, row) names one bank row: unique.
    for (;;) {
      c.bankSerial = g.Below(3);
      c.row = g.Below(64);
      const std::uint64_t key = (c.bankSerial << 32) | c.row;
      if (std::find(usedKeys.begin(), usedKeys.end(), key) == usedKeys.end()) {
        usedKeys.push_back(key);
        break;
      }
    }
    c.fields.snapshot = g.Below(2) == 0u ? 0u : 100u + g.Below(4);
    c.fields.spatial = RandomEnum(g);
    c.fields.latency = RandomEnum(g);
    c.fields.stage = RandomEnum(g);
    c.fields.latencyOffsetSeconds = HostileFloat(g);
    c.fields.stageAmount = HostileFloat(g);
    c.fields.transitionSeconds = HostileFloat(g);
  }
  return v;
}

P::Request RandomRequest(Lcg& g) {
  P::Request r;
  r.mode = g.Below(3);
  r.manualKind = g.Below(3) == 0u ? 0u : g.Below(32);
  r.manualProfile = g.Below(2) == 0u ? 0u : 1u + g.Below(7);
  // The neutral choice exists only with kind = profile = 0 (commands.hpp kOutputModeFlagNeutral).
  if (r.manualKind == 0u && r.manualProfile == 0u) r.neutral = g.Below(2) == 0u;
  r.live = g.Below(4) == 0u;
  r.liveDevice = RandomDevice(g);
  r.liveProfile = g.Below(2) == 0u ? 0u : 1u + g.Below(7);
  return r;
}

P::Caps RandomCaps(Lcg& g) {
  static const std::uint32_t rc[] = {1u, 2u, 4u, 6u, 8u};
  return P::Caps{rc[g.Below(5)], g.Below(3)};
}

}  // namespace

// ============================================================================================
// Pure selection
// ============================================================================================

// D-227 built-in table for every kind < 32 (values >= 18 are "everything else"), every layout, a spread of
// transports and channels: no snapshot, latency DEVICE, offset 0, amount 1; the transport is never read.
SND_TEST(IndepOutputProfileSelect, BuiltinTableForEveryDevice) {
  std::uint32_t checked = 0;
  for (std::uint32_t kind = 0; kind < 32; ++kind) {
    for (std::uint32_t layout = 0; layout <= SND_SPEAKER_LAYOUT_OTHER; ++layout) {
      for (std::uint32_t transport : {0u, 1u, 2u, 4u, 6u, 7u, 13u, 31u}) {
        for (std::uint32_t channels : {0u, 1u, 2u, 6u, 255u}) {
          const P::DeviceInput d{kind, transport, layout, channels};
          const P::Fields got = P::BuiltinFor(d);
          const P::Fields want = OBuiltin(d);
          if (!SameFields(got, want)) {
            SND_CHECK_MSG(false, "BuiltinFor kind %u transport %u layout %u ch %u: spatial %u stage %u latency %u", kind,
                          transport, layout, channels, got.spatial, got.stage, got.latency);
          }
          SND_CHECK_EQ(got.snapshot, 0u);
          SND_CHECK_EQ(got.latencyOffsetSeconds, 0.0f);
          SND_CHECK_EQ(got.stageAmount, 1.0f);
          ++checked;
        }
      }
    }
  }
  SND_CHECK_EQ(checked, 32u * 7u * 8u * 5u);
  // Explicit rows of the table, independent of the oracle above.
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH, 2, 2}).spatial,
               SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH, 2, 2}).spatial,
               SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, 2, 2}).stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6}).stage,
               SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_HDMI, 0, SND_SPEAKER_LAYOUT_OTHER, 3}).stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_HDMI, 0, SND_SPEAKER_LAYOUT_MONO, 1}).stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_BUILTIN_SPEAKER, 0, 0, 0}).stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(P::BuiltinFor({SND_DEVICE_KIND_HEADSET, 0, SND_SPEAKER_LAYOUT_MONO, 1}).spatial, SND_SPATIAL_MODE_BINAURAL);
}

// Rule 4 / 5: Matches by bit number; Precedes is a strict total order over distinct (bankSerial, row).
SND_TEST(IndepOutputProfileSelect, MatchesAndPrecedesAgreeWithOracle) {
  Lcg g{12345};
  for (int i = 0; i < 20000; ++i) {
    const std::vector<P::Candidate> cs = RandomCandidates(g);
    const P::DeviceInput d = RandomDevice(g);
    for (const P::Candidate& a : cs) {
      SND_CHECK_EQ(P::Matches(a, d), OMatches(a, d));
      for (const P::Candidate& b : cs) {
        const bool ab = P::Precedes(a, b), ba = P::Precedes(b, a);
        SND_CHECK_EQ(ab, OPrecedes(a, b));
        if (&a == &b) {
          SND_CHECK(!ab);
        } else {
          SND_CHECK(ab != ba);  // total over distinct rows
        }
      }
    }
  }
  // Each tie level on its own.
  P::Candidate a, b;
  a.kindMask = b.kindMask = 1u;
  a.layoutMask = 1u;
  b.priority = 100;
  SND_CHECK(P::Precedes(a, b));  // specificity beats priority
  a.layoutMask = 0;
  b.transportMask = 1u;
  a.transportMask = 0;
  a.layoutMask = 1u;
  SND_CHECK(P::Precedes(b, a));  // transport (2) beats layout (1)
  a = P::Candidate{};
  b = P::Candidate{};
  a.priority = 2;
  b.priority = 1;
  b.bankSerial = 9;
  SND_CHECK(P::Precedes(a, b));  // priority beats bank order
  a.priority = b.priority;
  SND_CHECK(P::Precedes(b, a));  // later bank wins
  a.bankSerial = b.bankSerial;
  a.row = 3;
  b.row = 4;
  SND_CHECK(P::Precedes(a, b));  // smaller row
  // An empty kind mask matches nothing; empty transport / layout masks match everything.
  P::Candidate e;
  SND_CHECK(!P::Matches(e, P::DeviceInput{0, 0, 0, 2}));
  e.kindMask = 0xFFFFFFFFu;
  SND_CHECK(P::Matches(e, P::DeviceInput{31, 31, 6, 255}));
  e.layoutMask = 1u << SND_SPEAKER_LAYOUT_STEREO;
  SND_CHECK(!P::Matches(e, P::DeviceInput{4, 2, SND_SPEAKER_LAYOUT_MONO, 1}));
  SND_CHECK(P::Matches(e, P::DeviceInput{4, 2, SND_SPEAKER_LAYOUT_STEREO, 1}));
}

// Every kind x layout x channels x mode x manual kind x render x path without bank rows.
SND_TEST(IndepOutputProfileSelect, ExhaustiveSweepWithoutRows) {
  std::uint32_t n = 0, bad = 0;
  for (std::uint32_t kind = 0; kind < 32; ++kind) {
    for (std::uint32_t transport : {0u, 1u, 4u, 6u}) {
      for (std::uint32_t layout = 0; layout <= SND_SPEAKER_LAYOUT_OTHER; ++layout) {
        for (std::uint32_t channels : {0u, 1u, 2u, 6u, 8u}) {
          for (std::uint32_t mode = 0; mode <= SND_OUTPUT_PROFILE_OFF; ++mode) {
            for (std::uint32_t manualKind : {0u, 4u, 7u, 1u}) {
              for (std::uint32_t render : {2u, 4u, 6u}) {
                for (std::uint32_t path = 0; path <= 2u; ++path) {
                  P::Request r;
                  r.mode = mode;
                  r.manualKind = manualKind;
                  const P::DeviceInput d{kind, transport, layout, channels};
                  const P::Caps caps{render, path};
                  const P::Resolved got = P::Resolve(r, d, nullptr, 0, caps);
                  const P::Resolved want = OResolve(r, d, nullptr, 0, caps);
                  ++n;
                  if (!SameResolved(got, want)) {
                    if (++bad <= 5) {
                      Describe("got ", got);
                      Describe("want", want);
                    }
                  }
                }
              }
            }
          }
        }
      }
    }
  }
  SND_CHECK_EQ(bad, 0u);
  snd::test::Note("%u requests checked", n);
}

// Thousands of random candidate sets with hostile fields, requests (live included) and caps; Resolve equals
// the oracle and a Selector fed the same rows in a shuffled order.
SND_TEST(IndepOutputProfileSelect, RandomCandidateSetsMatchOracle) {
  Lcg g{0x5eed};
  std::uint32_t bad = 0, shuffledBad = 0, banks = 0, notFound = 0, live = 0;
  for (int i = 0; i < 40000; ++i) {
    std::vector<P::Candidate> cs = RandomCandidates(g);
    const P::Request r = RandomRequest(g);
    const P::DeviceInput d = RandomDevice(g);
    const P::Caps caps = RandomCaps(g);
    const P::Resolved got = P::Resolve(r, d, cs.data(), static_cast<std::uint32_t>(cs.size()), caps);
    const P::Resolved want = OResolve(r, d, cs.data(), static_cast<std::uint32_t>(cs.size()), caps);
    if (!SameResolved(got, want)) {
      if (++bad <= 5) {
        snd::test::Note("case %d: mode %u mk %u mp %u live %d lp %u dev {%u,%u,%u,%u} rows %zu render %u path %u", i,
                        r.mode, r.manualKind, r.manualProfile, r.live ? 1 : 0, r.liveProfile, d.kind, d.transport,
                        d.layout, d.channels, cs.size(), caps.renderChannels, caps.binauralPath);
        Describe("got ", got);
        Describe("want", want);
      }
    }
    banks += want.source == SND_OUTPUT_PROFILE_SOURCE_BANK ? 1u : 0u;
    notFound += (want.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u ? 1u : 0u;
    live += r.live ? 1u : 0u;
    // Shuffle (Fisher-Yates with the LCG) and offer one by one.
    for (std::size_t k = cs.size(); k > 1; --k) std::swap(cs[k - 1], cs[g.Below(static_cast<std::uint32_t>(k))]);
    P::Selector s(r, d);
    for (const P::Candidate& c : cs) s.Offer(c);
    if (!SameResolved(s.Finish(caps), want)) ++shuffledBad;
  }
  SND_CHECK_EQ(bad, 0u);
  SND_CHECK_EQ(shuffledBad, 0u);
  // The generator reaches every branch.
  SND_CHECK(banks > 5000u);
  SND_CHECK(notFound > 1000u);
  SND_CHECK(live > 5000u);
}

// Rule 6 on its own: every INHERIT / unknown enum and every hostile float of a winning row.
SND_TEST(IndepOutputProfileSelect, ResolveFieldsSanitises) {
  Lcg g{77};
  for (int i = 0; i < 20000; ++i) {
    P::Fields row;
    row.snapshot = g.Next();
    row.spatial = RandomEnum(g);
    row.latency = RandomEnum(g);
    row.stage = RandomEnum(g);
    row.latencyOffsetSeconds = HostileFloat(g);
    row.stageAmount = HostileFloat(g);
    row.transitionSeconds = HostileFloat(g);
    const P::DeviceInput d = RandomDevice(g);
    const P::Fields got = P::ResolveFields(row, d);
    SND_CHECK(SameFields(got, OResolveFields(row, d)));
    SND_CHECK(std::isfinite(got.latencyOffsetSeconds) && std::isfinite(got.stageAmount) &&
              !std::isnan(got.transitionSeconds));
  }
  // NeutralFields and UsedDevice as documented.
  SND_CHECK(SameFields(P::NeutralFields(), ONeutral()));
  P::Request r;
  r.mode = SND_OUTPUT_PROFILE_MANUAL;
  r.manualKind = SND_DEVICE_KIND_HEADPHONES;
  const P::DeviceInput actual{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6};
  SND_CHECK(SameDevice(P::UsedDevice(r, actual), P::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, SND_SPEAKER_LAYOUT_SURROUND_5, 6}));
  r.live = true;
  r.liveDevice = P::DeviceInput{SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 1, 1};
  SND_CHECK(SameDevice(P::UsedDevice(r, actual), r.liveDevice));
  r.live = false;
  r.mode = SND_OUTPUT_PROFILE_AUTO;
  SND_CHECK(SameDevice(P::UsedDevice(r, actual), actual));
}

// ============================================================================================
// Core rig
// ============================================================================================

namespace {

constexpr std::uint32_t kMaxEvents = 8192;
constexpr std::uint32_t kMaxArenas = 512;
constexpr std::size_t kPoolBytes = 4u << 20;

struct Beat {
  std::uint64_t clock;
  double delay;
};

// Audio-thread captures go into fixed storage (no allocation inside RenderBlock).
struct Capture {
  std::uint32_t events = 0;
  snd::notify::EventRecord ev[kMaxEvents];
  // LiveOutputInputs read by the block hook.
  bool readInputs = false;
  snd::core::LiveOutputInputs inputs{};
  // Arena recording and replay.
  bool record = false;
  struct Arena {
    snd::BlockIndex block;
    std::uint32_t flags;
    std::size_t normal, normalBytes, reserve, reserveBytes;
  };
  std::uint32_t arenas = 0;
  Arena arena[kMaxArenas];
  std::size_t poolUsed = 0;
  std::uint8_t pool[kPoolBytes];
  bool fallbackSeen = false;
  const Capture* replayFrom = nullptr;
  std::uint32_t replayNext = 0;
  snd::BlockIndex lastBlock = 0;  // the block index of the latest replay call (systems with a replay hook)
  // One hand-built arena served once at the next block start (raw commands the recorders refuse to write).
  alignas(8) std::uint8_t inject[256];
  std::uint32_t injectBytes = 0;
  bool injectServed = false;
};

snd::core::LiveTap MakeTap(Capture* capture) {
  snd::core::LiveTap t{};
  t.user = capture;
  t.event = [](void* u, const snd::notify::EventRecord& r) noexcept {
    Capture* c = static_cast<Capture*>(u);
    if (r.type == static_cast<std::uint16_t>(snd::notify::EventType::OutputProfile) && c->events < kMaxEvents) {
      c->ev[c->events++] = r;
    }
  };
  t.block = [](void* u, snd::core::System& sys) noexcept {
    Capture* c = static_cast<Capture*>(u);
    if (c->readInputs) sys.LiveOutputInputs(&c->inputs);
  };
  t.arena = [](void* u, const snd::core::LiveArenaView& a) noexcept {
    Capture* c = static_cast<Capture*>(u);
    if (!c->record || a.normalBytes + a.reserveBytes == 0u) return;
    if ((a.flags & cmd::kArenaHasFallback) != 0u) c->fallbackSeen = true;
    if (c->arenas >= kMaxArenas || c->poolUsed + a.normalBytes + a.reserveBytes > kPoolBytes) return;
    Capture::Arena& x = c->arena[c->arenas++];
    x.block = a.appliedBlock;
    x.flags = a.flags & ~static_cast<std::uint32_t>(cmd::kArenaHasFallback);
    x.normal = c->poolUsed;
    x.normalBytes = a.normalBytes;
    if (a.normalBytes != 0u) std::memcpy(c->pool + c->poolUsed, a.normal, a.normalBytes);
    c->poolUsed += a.normalBytes;
    x.reserve = c->poolUsed;
    x.reserveBytes = a.reserveBytes;
    if (a.reserveBytes != 0u) std::memcpy(c->pool + c->poolUsed, a.reserve, a.reserveBytes);
    c->poolUsed += a.reserveBytes;
  };
  return t;
}

snd_config Cfg(std::uint32_t outCh = 2) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_channels = outCh;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  c.max_binaural_voices = 16;
  c.max_voice_channels = 8;
  c.max_emitters = 32;
  c.commands.arena_bytes = 256u << 10;
  c.commands.reserve_bytes = 8u << 10;
  c.memory.frame_arena_bytes = 1u << 20;
  return c;
}

const snd::Id kQuiet = HashId("Quiet");
const snd::Id kLoud = HashId("Loud");

// Buses: Sfx (row 0) -> Master (row 1). Snapshots Quiet (Sfx -12 dB), Loud (Sfx +0 dB on nothing: Sfx -6 dB).
TestBank ProfileBank(std::uint32_t outCh = 2) {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 1u, 0, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  (void)outCh;
  b.assets.push_back(TAsset{HashId("dc"), 1, 48000, std::vector<float>(48000, 0.5f), 0, 48000});  // 0
  b.assets.push_back(TAsset{HashId("sine"), 1, 48000, Sine(48000, 200.0, 48000.0, 0.3f), 0, 48000});  // 1
  TEvent dc = SimpleEvent("dc", 0);
  dc.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(dc);
  TEvent s3 = SimpleEvent("sine3d", 1);
  s3.flags = bf::kEvent3D;
  s3.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(s3);
  TEvent s2 = SimpleEvent("sine2d", 1);
  s2.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(s2);
  b.snapshots.push_back(TSnapshot{kQuiet, {{0u, 0u, 0u, -12.0f}}});
  b.snapshots.push_back(TSnapshot{kLoud, {{0u, 0u, 0u, -6.0f}}});
  return b;
}

struct Rig {
  explicit Rig(const snd_config& config = Cfg(), snd::IAllocator* alloc = nullptr, bool withReplay = false,
               snd::music::IMusicSystem* music = nullptr)
      : cfg(config) {
    cap = std::make_unique<Capture>();
    kinds.kinds[static_cast<int>(snd::SourceKind::Sample)] = &sample;
    kinds.kinds[static_cast<int>(snd::SourceKind::Oscillator)] = &osc;
    snd::core::CoreDesc d;
    d.config = &cfg;
    d.allocator = alloc != nullptr ? alloc : &snd::base::DefaultAllocator();
    d.sources = &kinds;
    d.music = music;
    d.jobs = &jobs;
    d.bankFileSystem = &fs;
    d.rtWorkerRealtimePriority = false;
    d.liveTap = MakeTap(cap.get());
    if (withReplay) d.liveTap.replay = [](void* u, snd::BlockIndex block, snd::core::LiveArenaView* next) noexcept {
      Capture* c = static_cast<Capture*>(u);
      c->lastBlock = block;
      if (c->injectBytes != 0u) {
        if (c->injectServed) {
          c->injectBytes = 0;
          c->injectServed = false;
          return false;
        }
        c->injectServed = true;
        *next = snd::core::LiveArenaView{};
        next->appliedBlock = block;
        next->normal = c->inject;
        next->normalBytes = c->injectBytes;
        return true;
      }
      const Capture* src = c->replayFrom;
      if (src == nullptr) return false;
      while (c->replayNext < src->arenas && src->arena[c->replayNext].block < block) ++c->replayNext;
      if (c->replayNext >= src->arenas || src->arena[c->replayNext].block != block) return false;
      const Capture::Arena& a = src->arena[c->replayNext++];
      *next = snd::core::LiveArenaView{};
      next->flags = a.flags;
      next->appliedBlock = block;
      next->normal = src->pool + a.normal;
      next->normalBytes = static_cast<std::uint32_t>(a.normalBytes);
      next->reserve = src->pool + a.reserve;
      next->reserveBytes = static_cast<std::uint32_t>(a.reserveBytes);
      return true;
    };
    created = snd::core::System::Create(d, &sys);
    if (sys != nullptr) {
      snd_callbacks cb{};
      cb.user = this;
      cb.on_error = [](void* u, snd_result r, std::uint32_t, std::uint64_t o) {
        static_cast<Rig*>(u)->errors.push_back(Err{r, o});
      };
      cb.on_beat = [](void* u, snd_transport_handle, const snd_musical_time*, const snd_timing* t) {
        static_cast<Rig*>(u)->beats.push_back(Beat{t->clock_sample, t->audible_delay_seconds});
      };
      cb.on_bank_loaded = [](void*, snd_bank_handle, snd_result) {};
      sys->SetCallbacks(&cb);
      out.resize(std::size_t{sys->BlockFrames()} * sys->OutputChannels());
    }
  }
  ~Rig() {
    snd::core::System::Destroy(sys);
  }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;

  void Step() {
    sys->Update();
    sys->RenderBlock(out.data());
    all.insert(all.end(), out.begin(), out.end());
  }
  void Steps(std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) Step();
  }
  snd_bank_handle Load(const TestBank& b = ProfileBank()) {
    fs.AddFile("p", b.Build(HashId("P")));
    const snd_bank_handle h = sys->LoadBankAsync("p");
    for (int i = 0; i < 64 && sys->GetBankState(h) != SND_BANK_STATE_LOADED; ++i) Step();
    SND_CHECK_EQ(sys->GetBankState(h), SND_BANK_STATE_LOADED);
    sys->Update();
    return h;
  }
  snd_output_profile_state S() const {
    snd_output_profile_state s;
    std::memset(&s, 0xA5, sizeof s);
    SND_CHECK_EQ(sys->GetOutputProfileState(&s), SND_OK);
    return s;
  }
  snd_result Dev(std::uint32_t kind, std::uint32_t transport, std::uint32_t layout, std::uint32_t channels) {
    return sys->SetOutputDevice(P::DeviceInput{kind, transport, layout, channels});
  }
  // Raw ApplySnapshot commands in one hand-built arena, applied at the start of the next block before the
  // producers' commands (needs withReplay).
  void RawN(const cmd::ApplySnapshot* c, std::uint32_t n) {
    SND_CHECK_EQ(cap->injectBytes, 0u);
    SND_CHECK(n * 24u <= sizeof cap->inject);
    std::memset(cap->inject, 0, sizeof cap->inject);
    std::uint32_t at = 0;
    for (std::uint32_t i = 0; i < n && at + 24u <= sizeof cap->inject; ++i) {
      cmd::CommandHeader h{};
      h.type = static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot);
      h.sizeBytes = static_cast<std::uint16_t>(sizeof h + 16u);
      h.seq = i;
      std::memcpy(cap->inject + at, &h, sizeof h);
      std::memcpy(cap->inject + at + sizeof h, &c[i], sizeof c[i]);
      at += h.sizeBytes;
    }
    cap->injectBytes = at;
    cap->injectServed = false;
  }
  void Raw(const cmd::ApplySnapshot& c) { RawN(&c, 1); }
  std::uint32_t Events() const { return cap->events; }
  const snd::notify::EventRecord& Ev(std::uint32_t i) const { return cap->ev[i]; }
  std::uint32_t ErrorsOf(snd_result r) const {
    std::uint32_t n = 0;
    for (const Err& e : errors) n += e.code == r ? 1u : 0u;
    return n;
  }
  std::uint32_t Ch() const { return sys->OutputChannels(); }
  std::uint32_t Frames() const { return sys->BlockFrames(); }
  std::size_t T() const { return all.size() / Ch(); }
  float At(std::size_t f, std::uint32_t c) const { return all[f * Ch() + c]; }

  struct Err {
    snd_result code;
    std::uint64_t object;
  };
  snd_config cfg;
  std::unique_ptr<Capture> cap;
  snd::mock::MemoryFileSystem fs;
  snd::mock::DeterministicJobSystem jobs;
  TestSampleKind sample;
  TestOscKind osc;
  snd::source::SourceKindSet kinds{};
  snd::core::System* sys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
  std::vector<Err> errors;
  std::vector<Beat> beats;
  std::vector<float> out, all;
};

P::Candidate Row(snd::Id id, std::uint32_t kindMask, std::uint32_t row, std::uint32_t spatial, std::uint32_t latency,
                 std::uint32_t stage, float offset = 0.0f, snd::Id snapshot = 0, float transition = -1.0f) {
  P::Candidate c;
  c.id = id;
  c.kindMask = kindMask;
  c.row = row;
  c.fields.spatial = spatial;
  c.fields.latency = latency;
  c.fields.stage = stage;
  c.fields.latencyOffsetSeconds = offset;
  c.fields.snapshot = snapshot;
  c.fields.transitionSeconds = transition;
  return c;
}
constexpr std::uint32_t K(std::uint32_t kind) { return 1u << kind; }

bool SameState(const snd_output_profile_state& a, const snd_output_profile_state& b) {
  // device_latency_seconds is sampled at read time; everything else must be equal.
  snd_output_profile_state x = a, y = b;
  x.device_latency_seconds = y.device_latency_seconds = 0.0;
  x.timing_latency_seconds = y.timing_latency_seconds = 0.0;
  return std::memcmp(&x, &y, sizeof x) == 0;
}

// The state's profile fields against an oracle result.
void CheckStateAgainst(const snd_output_profile_state& s, const P::Resolved& w, std::uint32_t mode, const char* what) {
  const std::uint32_t mask = ~static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  const bool ok = s.mode == mode && s.source == w.source && s.profile == w.profile && s.device_kind == w.used.kind &&
                  s.device_transport == w.used.transport && s.device_layout == w.used.layout &&
                  s.device_channels == w.used.channels && s.snapshot == w.fields.snapshot &&
                  s.spatial_requested == w.fields.spatial && s.spatial_effective == w.spatialEffective &&
                  s.latency_policy == w.fields.latency && s.stage == w.fields.stage &&
                  s.stage_amount == w.fields.stageAmount && (s.flags & mask) == w.flags;
  if (!ok) {
    SND_CHECK_MSG(false,
                  "%s: state mode %u src %u prof %u dev {%u,%u,%u,%u} snap %u sp %u/%u lat %u st %u amt %g flags 0x%x", what,
                  s.mode, s.source, s.profile, s.device_kind, s.device_transport, s.device_layout, s.device_channels,
                  s.snapshot, s.spatial_requested, s.spatial_effective, s.latency_policy, s.stage, double(s.stage_amount),
                  s.flags);
    Describe("want", w);
  }
}

}  // namespace

// ============================================================================================
// State, config, recorders
// ============================================================================================

// F5 / D-228: the status is published at create (device unknown), so the query works before the first block.
SND_TEST(IndepOutputProfile, StateBeforeFirstBlock) {
  for (std::uint32_t mode = 0; mode <= SND_OUTPUT_PROFILE_OFF; ++mode) {
    for (std::uint32_t ch : {2u, 6u}) {
      snd_config c = Cfg(ch);
      c.output_profile_mode = mode;
      Rig r(c);
      SND_REQUIRE_EQ(r.created, SND_OK);
      const snd_output_profile_state s = r.S();
      SND_CHECK_EQ(s.struct_size, static_cast<std::uint32_t>(sizeof(snd_output_profile_state)));
      SND_CHECK_EQ(sizeof(snd_output_profile_state), std::size_t{96});
      SND_CHECK_EQ(s.mode, mode);
      SND_CHECK_EQ(s.source, mode == SND_OUTPUT_PROFILE_OFF ? SND_OUTPUT_PROFILE_SOURCE_NONE : SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
      SND_CHECK_EQ(s.profile, 0u);
      SND_CHECK_EQ(s.device_kind, 0u);
      SND_CHECK_EQ(s.device_transport, 0u);
      SND_CHECK_EQ(s.device_layout, 0u);
      SND_CHECK_EQ(s.device_channels, 0u);
      SND_CHECK_EQ(s.render_channels, ch);
      SND_CHECK_EQ(s.snapshot, 0u);
      SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
      SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
      SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
      SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
      SND_CHECK_EQ(s.flags, 0u);
      SND_CHECK_EQ(s.change_count, 0u);
      SND_CHECK_EQ(s.latency_offset_seconds, 0.0);
      SND_CHECK_EQ(s.timing_latency_seconds, s.device_latency_seconds + s.latency_offset_seconds);
      SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 0u);
      // The first blocks with an unknown device change nothing (no switch, no event).
      r.Steps(3);
      SND_CHECK(SameState(r.S(), s));
      SND_CHECK_EQ(r.Events(), 0u);
    }
  }
  Rig r;
  SND_CHECK_EQ(r.sys->GetOutputProfileState(nullptr), SND_ERR_INVALID_ARGUMENT);
}

// FINAL §1.2 / D-228: create-time validation of the two profile config values (and the binaural ones).
SND_TEST(IndepOutputProfile, ConfigValidation) {
  struct Case {
    std::uint32_t mode;
    float ms;
    std::uint32_t voices, quality;
    bool ok;
  };
  const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
  const Case cases[] = {
      {0, 250.0f, 16, 1, true},       {1, 250.0f, 16, 1, true},     {2, 250.0f, 16, 1, true},
      {3, 250.0f, 16, 1, false},      {0xFFFFFFFFu, 250, 16, 1, false},
      {0, 0.0f, 16, 1, true},         {0, 10000.0f, 16, 1, true},   {0, 10000.001f, 16, 1, false},
      {0, -0.001f, 16, 1, false},     {0, nan, 16, 1, false},       {0, inf, 16, 1, false},
      {0, -inf, 16, 1, false},        {0, 250.0f, 65535, 1, true},  {0, 250.0f, 65536, 1, false},
      {0, 250.0f, 16, 2, false},      {0, 250.0f, 0, 0, true},
  };
  for (const Case& k : cases) {
    snd_config c = Cfg();
    c.output_profile_mode = k.mode;
    c.output_profile_transition_ms = k.ms;
    c.max_binaural_voices = k.voices;
    c.binaural_quality = k.quality;
    Rig r(c);
    if (k.ok) {
      SND_CHECK_EQ(r.created, SND_OK);
    } else {
      SND_CHECK_EQ(r.created, SND_ERR_INVALID_ARGUMENT);
      SND_CHECK(r.sys == nullptr);
    }
  }
}

// S5: the recorders' argument checks; a refused call changes nothing.
SND_TEST(IndepOutputProfile, RecorderValidation) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step();
  const snd_output_profile_state before = r.S();
  SND_CHECK_EQ(r.Dev(32, 0, 0, 2), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.Dev(0xFFFFFFFFu, 0, 0, 2), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.Dev(4, 32, 0, 2), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.Dev(4, 0, 7, 2), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.Dev(4, 0, 200, 2), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(3), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(0xFFFFFFFFu), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SelectOutputProfile(32, 0), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0xFFFFFFFFu, 5), SND_ERR_INVALID_ARGUMENT);
  const double bad[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                        -std::numeric_limits<double>::infinity(), 1.0000000000000002, -1.0000000000000002, 1.5, -2.0,
                        1e300};
  for (double x : bad) SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(x), SND_ERR_INVALID_ARGUMENT);
  r.Steps(2);
  SND_CHECK(SameState(r.S(), before));
  SND_CHECK_EQ(r.Events(), 0u);
  // Edges accepted; channels above 255 are recorded as 255.
  SND_CHECK_EQ(r.Dev(31, 31, SND_SPEAKER_LAYOUT_OTHER, 1000), SND_OK);
  r.Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.device_kind, 31u);
  SND_CHECK_EQ(s.device_transport, 31u);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_OTHER);
  SND_CHECK_EQ(s.device_channels, 255u);
  SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(1.0), SND_OK);
  SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(-1.0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().latency_offset_seconds, -1.0);
}

// S5: recorders from an unregistered thread are refused; the query works from any thread.
SND_TEST(IndepOutputProfile, UnregisteredThreadIsRefused) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_result res[4] = {SND_OK, SND_OK, SND_OK, SND_OK};
  snd_result query = SND_ERR_INVALID_ARGUMENT;
  std::thread t([&] {
    res[0] = r.sys->SetOutputDevice(P::DeviceInput{4, 2, 2, 2});
    res[1] = r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF);
    res[2] = r.sys->SelectOutputProfile(4, 0);
    res[3] = r.sys->SetOutputLatencyOffset(0.5);
    snd_output_profile_state s{};
    query = r.sys->GetOutputProfileState(&s);
  });
  t.join();
  for (snd_result x : res) SND_CHECK_EQ(x, SND_ERR_THREAD_NOT_REGISTERED);
  SND_CHECK_EQ(query, SND_OK);
  r.Steps(2);
  SND_CHECK_EQ(r.S().device_kind, 0u);
  SND_CHECK_EQ(r.S().change_count, 0u);
}

// D-227 through core: every kind x layout x channel count, for a stereo render with binaural, a stereo render
// without binaural memory and a 6-channel render (virtualiser path).
SND_TEST(IndepOutputProfile, BuiltinTableThroughCore) {
  struct Sys {
    std::uint32_t ch, voices, path;
  };
  for (const Sys& sy : {Sys{2, 16, SND_BINAURAL_PATH_VOICE}, Sys{2, 0, SND_BINAURAL_PATH_NONE},
                        Sys{6, 16, SND_BINAURAL_PATH_VIRTUALISER}}) {
    snd_config c = Cfg(sy.ch);
    c.max_binaural_voices = sy.voices;
    Rig r(c);
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_CHECK_EQ(r.sys->GetBinauralInfo().path, sy.path);
    std::uint32_t prevCount = 0;
    P::Request q0;  // HANDOFF 07-4: the applied profile at create (no device known) is the oracle's for {0,0,0,0}
    q0.mode = SND_OUTPUT_PROFILE_AUTO;
    P::Resolved prevW = OResolve(q0, P::DeviceInput{}, nullptr, 0, P::Caps{sy.ch, sy.path});
    std::uint32_t predicted = 0;  // switches the oracle predicts since create
    std::uint32_t prevEvents = r.Events();
    float prevT = r.S().transition_seconds;
    const float configT = c.output_profile_transition_ms / 1000.0f;
    for (std::uint32_t kind = 0; kind <= SND_DEVICE_KIND_VIRTUAL; ++kind) {
      for (std::uint32_t layout = 0; layout <= SND_SPEAKER_LAYOUT_OTHER; ++layout) {
        for (std::uint32_t chn : {1u, 2u, 6u}) {
          const P::DeviceInput d{kind, (kind * 5u) % 14u, layout, chn};
          SND_CHECK_EQ(r.sys->SetOutputDevice(d), SND_OK);
          r.Step();
          P::Request q;
          q.mode = SND_OUTPUT_PROFILE_AUTO;
          const P::Resolved w = OResolve(q, d, nullptr, 0, P::Caps{sy.ch, sy.path});
          const snd_output_profile_state s = r.S();
          CheckStateAgainst(s, w, SND_OUTPUT_PROFILE_AUTO, "builtin");
          SND_CHECK_EQ(s.render_channels, sy.ch);
          SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, w.spatialEffective == SND_SPATIAL_MODE_BINAURAL ? 1u : 0u);
          // HANDOFF 07-4: one count per switch of the applied profile (bank or not, id, resolved fields, effective
          // spatial mode); a change of the used device alone is not counted.
          const bool applied = (w.source == SND_OUTPUT_PROFILE_SOURCE_BANK) !=
                                   (prevW.source == SND_OUTPUT_PROFILE_SOURCE_BANK) ||
                               w.profile != prevW.profile || !SameFields(w.fields, prevW.fields) ||
                               w.spatialEffective != prevW.spatialEffective;
          SND_CHECK_EQ(s.change_count, prevCount + (applied ? 1u : 0u));
          predicted += applied ? 1u : 0u;
          SND_CHECK_EQ(s.change_count, predicted);
          // Switch: TRANSITIONING set (T = config 250 ms spans many blocks) and transition_seconds = the built-in T
          // (the config value); otherwise transition_seconds is still that of the last switch.
          if (applied) {
            SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
            SND_CHECK(std::fabs(s.transition_seconds - configT) <= 1e-6f);
          } else {
            SND_CHECK_EQ(s.transition_seconds, prevT);
          }
          prevT = s.transition_seconds;
          // Every input differs from the previous one in the used device: exactly one event per input.
          SND_CHECK_EQ(r.Events(), prevEvents + 1u);
          prevEvents = r.Events();
          prevCount = s.change_count;
          prevW = w;
        }
      }
    }
    // Every input here differs from the previous one in the used device: one event each (switch or not).
    SND_CHECK_EQ(r.Events(), (SND_DEVICE_KIND_VIRTUAL + 1u) * (SND_SPEAKER_LAYOUT_OTHER + 1u) * 3u);
  }
}

// Attack surface: 1000 device commands between two blocks -> one selection on the last input, one event.
// The same storm ending on the active device -> no selection change at all.
SND_TEST(IndepOutputProfile, DeviceFlappingSelectsOnce) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step();
  const std::uint32_t kinds[] = {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_HDMI, SND_DEVICE_KIND_SPEAKERS,
                                 SND_DEVICE_KIND_BLUETOOTH_HEADPHONES};
  for (std::uint32_t i = 0; i < 999; ++i) SND_REQUIRE_EQ(r.Dev(kinds[i % 4], i % 14, i % 7, 2), SND_OK);
  SND_REQUIRE_EQ(r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.change_count, 1u);
  SND_CHECK_EQ(r.Events(), 1u);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  for (std::uint32_t i = 0; i < 999; ++i) SND_REQUIRE_EQ(r.Dev(kinds[i % 4], i % 14, i % 7, 6), SND_OK);
  SND_REQUIRE_EQ(r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Steps(2);
  SND_CHECK_EQ(r.S().change_count, 1u);
  SND_CHECK_EQ(r.Events(), 1u);
}

// D-228: mode OFF is neutral; the used device (and so the surround flags) still follows the device.
SND_TEST(IndepOutputProfile, ModeOffIsNeutral) {
  Rig r(Cfg(6));
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 1u);
  const std::uint32_t countBinaural = r.S().change_count;
  SND_CHECK_EQ(countBinaural, 1u);  // create (neutral) -> built-in binaural: one switch
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
  r.Step();
  snd_output_profile_state s = r.S();
  // Binaural -> neutral changes what is applied: one more switch, and its transition starts.
  SND_CHECK_EQ(s.change_count, countBinaural + 1u);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 0u);
  const std::uint32_t count = s.change_count;
  // Let the OFF switch's own transition end (bounded; it lasts the config T = 250 ms, about 47 blocks), so that a
  // TRANSITIONING after the report can only come from the report.
  for (std::uint32_t k = 0; k < 400u && (r.S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u; ++k) r.Step();
  if ((r.S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u) {
    SND_CHECK_MSG(false, "the OFF switch's transition did not end within 400 blocks");
    return;
  }
  SND_CHECK_EQ(r.S().change_count, count);
  const std::uint32_t events = r.Events();
  const float lastT = r.S().transition_seconds;
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE, SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE);
  SND_CHECK_EQ(s.change_count, count);  // HANDOFF 07-4: a report in OFF changes the device fields only
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  SND_CHECK_EQ(s.transition_seconds, lastT);
  SND_CHECK_EQ(r.Events(), events + 1u);  // a restatement: the device fields changed, one event
  for (std::uint32_t k = 0; k < 3; ++k) {  // and nothing starts later either
    r.Step();
    SND_CHECK_EQ(r.S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
    SND_CHECK_EQ(r.S().change_count, count);
  }
  // Rows never apply in OFF (without a live override).
  const P::Candidate rows[] = {Row(7, 0xFFFFFFFFu, 0, SND_SPATIAL_MODE_BINAURAL, SND_LATENCY_POLICY_OFFSET_ONLY,
                                   SND_OUTPUT_STAGE_TELEVISION, 0.5f)};
  r.sys->SetOutputProfileRowsForTesting(rows, 1);
  r.Steps(2);
  SND_CHECK_EQ(r.S().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(r.S().latency_offset_seconds, 0.0);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// D-228: manual choice by kind; the used device keeps the actual layout / channels; AUTO follows the device again.
SND_TEST(IndepOutputProfile, ManualByKindThenAuto) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0), SND_OK);
  r.Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_transport, 0u);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(s.device_channels, 2u);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  // The actual device changes to a mono one: the manual kind stays, the layout / channels follow (fallback).
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, SND_SPEAKER_LAYOUT_MONO, 1), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_channels, 1u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK, SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.device_transport, 1u);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK, 0u);
}

// D-228 / rule 3: manual id found (masks ignored), not found (automatic choice + MANUAL_NOT_FOUND), appearing later.
SND_TEST(IndepOutputProfile, ManualByIdFoundNotFoundAndLater) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const P::Candidate rows[] = {
      Row(11, K(SND_DEVICE_KIND_HDMI), 0, SND_SPATIAL_MODE_INHERIT, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET,
          SND_OUTPUT_STAGE_INHERIT, 0.125f),
      Row(12, K(SND_DEVICE_KIND_SPEAKERS), 1, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_INHERIT, SND_OUTPUT_STAGE_TELEVISION),
  };
  r.sys->SetOutputProfileRowsForTesting(rows, 2);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, 12u);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  // Row 11 matches only HDMI; selected by id it applies to the speakers anyway (INHERIT from the speakers' built-in).
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 11), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, 11u);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.125);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  // Id with a kind: the id decides the row, the kind the used device (and INHERIT values).
  SND_CHECK_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 11), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.profile, 11u);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  // Unknown id: automatic choice for the device + MANUAL_NOT_FOUND.
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 99), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.profile, 12u);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
  // The id appears later (rows registered): it is picked up without a new command.
  const P::Candidate more[] = {rows[0], rows[1],
                               Row(99, 0, 2, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_OFFSET_ONLY, SND_OUTPUT_STAGE_OFF, -0.25f)};
  r.sys->SetOutputProfileRowsForTesting(more, 3);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.profile, 99u);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_OFFSET_ONLY);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  // ... and disappears again.
  r.sys->SetOutputProfileRowsForTesting(rows, 2);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.profile, 12u);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
  // Manual then AUTO.
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
  r.Step();
  SND_CHECK_EQ(r.S().source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
}

// Freeze (both 0): the profile active when applied is kept: BANK -> its id, else the used kind.
SND_TEST(IndepOutputProfile, FreezeKeepsTheActiveProfile) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  // Built-in active (HDMI stereo -> TELEVISION).
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  // A bank row active: freeze keeps the row by id even when the device stops matching.
  const P::Candidate rows[] = {Row(21, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE,
                                   SND_OUTPUT_STAGE_COMPACT_SPEAKER)};
  r.sys->SetOutputProfileRowsForTesting(rows, 1);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().profile, 21u);
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, 21u);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
  // Freeze with nothing known (kind UNKNOWN, built-in): the neutral manual choice, whatever the device.
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_CHECK_EQ(r.Dev(0, 0, 0, 0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  // Freeze in the same block as a device change: applied in command order (the freeze sees the old profile).
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 0), SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
}

// FINAL §1.5 / D-229: hostile recorded variants (raw commands through RecordLive) are dropped with a warning and
// change nothing; unknown variant numbers are dropped too.
SND_TEST(IndepOutputProfile, HostileVariantsAreDropped) {
  static_assert(sizeof(cmd::ApplySnapshot) == 16);
  Rig r(Cfg(), nullptr, true);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(0.25), SND_OK);
  r.Steps(60);  // past the transition (TRANSITIONING clears)
  r.errors.clear();
  const snd_output_profile_state before = r.S();
  const std::uint32_t events0 = r.Events();
  const float nanF = std::numeric_limits<float>::quiet_NaN();
  auto dev = [](std::uint32_t kind, std::uint32_t t, std::uint32_t l, std::uint32_t ch) {
    return cmd::ApplySnapshot{kind, 0.0f, 0.0f, cmd::OutputDeviceReserved(t, l, ch)};
  };
  auto mode = [](std::uint32_t m, std::uint32_t k, std::uint32_t f, snd::Id p) {
    return cmd::ApplySnapshot{p, 0.0f, 0.0f, cmd::OutputModeReserved(m, k, f)};
  };
  struct Hostile {
    cmd::ApplySnapshot c;
    const char* what;
  };
  std::vector<Hostile> hostile = {
      {dev(255, 0, 2, 2), "kind 255"},
      {dev(32, 0, 2, 2), "kind 32"},
      {dev(4, 32, 2, 2), "transport 32"},
      {dev(4, 200, 2, 2), "transport 200"},
      {dev(4, 0, 7, 2), "layout 7"},
      {dev(4, 0, 200, 2), "layout 200"},
      {cmd::ApplySnapshot{4, 0.5f, 0.0f, cmd::OutputDeviceReserved(0, 2, 2)}, "device weight"},
      {cmd::ApplySnapshot{4, 0.0f, 0.5f, cmd::OutputDeviceReserved(0, 2, 2)}, "device time"},
      {mode(3, 0, 0, 0), "mode 3"},
      {mode(7, 0, 0, 0), "mode 7"},
      {mode(1, 0, 8, 0), "flags 8"},
      {mode(1, 0, 0x80, 0), "flags 0x80"},
      {mode(1, 4, 0, 0), "kind without Select"},
      {mode(1, 0, 0, 5), "profile without Select"},
      {mode(1, 0, cmd::kOutputModeFlagFreeze, 0), "Freeze without Select"},
      {mode(1, 4, cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagFreeze, 0), "Freeze with a kind"},
      {mode(1, 0, cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagFreeze, 5), "Freeze with a profile"},
      {mode(1, 32, cmd::kOutputModeFlagSelect, 0), "manual kind 32"},
      {mode(1, 255, cmd::kOutputModeFlagSelect, 0), "manual kind 255"},
      {cmd::ApplySnapshot{0, 1.0f, 0.0f, cmd::OutputModeReserved(2, 0, 0)}, "mode weight"},
      {cmd::ApplySnapshot{0, 0.0f, 0.25f, cmd::OutputModeReserved(2, 0, 0)}, "mode time"},
      {cmd::LatencyOffsetCommand(1.5), "offset 1.5"},
      {cmd::LatencyOffsetCommand(-2.0), "offset -2"},
      {cmd::LatencyOffsetCommand(1.0000000000000002), "offset next above 1"},
      {cmd::LatencyOffsetCommand(std::numeric_limits<double>::infinity()), "offset inf"},
      {cmd::LatencyOffsetCommand(-std::numeric_limits<double>::infinity()), "offset -inf"},
      {cmd::LatencyOffsetCommand(std::numeric_limits<double>::quiet_NaN()), "offset NaN"},
      {cmd::ApplySnapshot{0, nanF, 0.0f, cmd::kSnapshotVariantLatencyOffset}, "offset weight NaN"},
      {cmd::ApplySnapshot{0, 0.0f, 0.0f, cmd::kSnapshotVariantLatencyOffset | 0x100u}, "offset extra bits"},
      {cmd::ApplySnapshot{0, 0.0f, 0.0f, cmd::kSnapshotVariantLatencyOffset | 0xFF000000u}, "offset extra bits high"},
  };
  for (const Hostile& h : hostile) {
    r.Raw(h.c);
    const std::size_t errs = r.errors.size();
    r.Step();
    r.sys->Update();
    if (!SameState(r.S(), before)) SND_CHECK_MSG(false, "state changed by hostile variant: %s", h.what);
    if (r.errors.size() <= errs) SND_CHECK_MSG(false, "no warning for: %s", h.what);
    for (std::size_t i = errs; i < r.errors.size(); ++i) SND_CHECK_EQ(r.errors[i].code, SND_ERR_INVALID_ARGUMENT);
  }
  SND_CHECK_EQ(r.Events(), events0);
  // Unknown variant numbers 5..255: dropped (silently, per the 1.2 rule for reserved > 1), state unchanged.
  r.errors.clear();
  for (std::uint32_t v = 5; v < 256; ++v) {
    r.Raw(cmd::ApplySnapshot{4, 0.0f, 0.0f, v | (2u << 16)});
    r.Step();
  }
  SND_CHECK(SameState(r.S(), before));
  SND_CHECK_EQ(r.ErrorsOf(SND_ERR_INVALID_ARGUMENT), 0u);
  // A legal raw variant 4 with both words set round-trips exactly.
  const cmd::ApplySnapshot legal{0x12345678u, 0.25f, 0.0f, cmd::kSnapshotVariantLatencyOffset};
  const double x = cmd::LatencyOffsetOf(legal);
  SND_REQUIRE(std::isfinite(x) && x > 0.0 && x < 1.0);
  r.Raw(legal);
  r.Step();
  SND_CHECK_EQ(r.S().latency_offset_seconds, x);
  // Legal raw variants are applied (the raw path works at all).
  r.Raw(dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2));
  r.Step();
  SND_CHECK_EQ(r.S().device_kind, SND_DEVICE_KIND_HEADPHONES);
}

// D-228 / D-229: the player offset comes back exactly (full double); an offset-only change republishes the state
// without a switch, an event or a change_count step.
SND_TEST(IndepOutputProfile, LatencyOffsetIsExact) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step();
  const double special[] = {0.1, -0.1, 1e-9, 1.0, -1.0, 0.0, 4.9406564584124654e-324, -2.2250738585072014e-308,
                            0.9999999999999999, -0.9999999999999999, 1.0 / 3.0, 0.30000000000000004};
  for (double x : special) {
    SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(x), SND_OK);
    r.Step();
    const snd_output_profile_state s = r.S();
    SND_CHECK_EQ(s.latency_offset_seconds, x);
    SND_CHECK_EQ(s.timing_latency_seconds, s.device_latency_seconds + x);
    SND_CHECK_EQ(s.change_count, 0u);
  }
  // Random doubles in [-1, 1] (bit patterns, not libm).
  Lcg g{99};
  for (int i = 0; i < 300; ++i) {
    const std::uint64_t bits = (std::uint64_t{g.Next()} << 32) | g.Next();
    double x;
    std::memcpy(&x, &bits, sizeof x);
    if (!std::isfinite(x) || x < -1.0 || x > 1.0) {
      x = static_cast<double>(static_cast<std::int64_t>(bits >> 11)) / 9007199254740992.0 - 0.5;  // [-0.5, 0.5)
    }
    // Several in one block: the last one wins.
    SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(0.5), SND_OK);
    SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(x), SND_OK);
    r.Step();
    SND_CHECK_EQ(r.S().latency_offset_seconds, x);
  }
  SND_CHECK_EQ(r.S().change_count, 0u);
  SND_CHECK_EQ(r.Events(), 0u);
}

// D-231 / §6 of the brief: policy and offset of the profile; timing = (policy != OFFSET_ONLY ? device : 0) + offset;
// offset = player for DEVICE, profile + player otherwise.
SND_TEST(IndepOutputProfile, LatencyPolicyInTheState) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.sys->SetOutputLatency(0.04);
  const P::Candidate rows[] = {
      Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, 0, SND_LATENCY_POLICY_DEVICE, 0, 0.5f),
      Row(2, K(SND_DEVICE_KIND_LINE_OUT), 1, 0, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, 0, 0.0625f),
      Row(3, K(SND_DEVICE_KIND_SPDIF), 2, 0, SND_LATENCY_POLICY_OFFSET_ONLY, 0, -0.125f),
      Row(4, K(SND_DEVICE_KIND_NETWORK), 3, 0, SND_LATENCY_POLICY_INHERIT, 0, 2.0f),
  };
  r.sys->SetOutputProfileRowsForTesting(rows, 4);
  SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(0.25), SND_OK);
  struct Case {
    std::uint32_t kind, policy;
    double offset;
  };
  const Case cases[] = {{SND_DEVICE_KIND_SPEAKERS, SND_LATENCY_POLICY_DEVICE, 0.25},
                        {SND_DEVICE_KIND_LINE_OUT, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, 0.3125},
                        {SND_DEVICE_KIND_SPDIF, SND_LATENCY_POLICY_OFFSET_ONLY, 0.125},
                        {SND_DEVICE_KIND_NETWORK, SND_LATENCY_POLICY_DEVICE, 0.25},  // INHERIT -> built-in DEVICE
                        {SND_DEVICE_KIND_HEADPHONES, SND_LATENCY_POLICY_DEVICE, 0.25}};
  for (const Case& k : cases) {
    SND_CHECK_EQ(r.Dev(k.kind, 0, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
    r.Step();
    const snd_output_profile_state s = r.S();
    SND_CHECK_EQ(s.latency_policy, k.policy);
    SND_CHECK_EQ(s.latency_offset_seconds, k.offset);
    SND_CHECK_EQ(s.device_latency_seconds, 0.04);
    SND_CHECK_EQ(s.timing_latency_seconds,
                 (s.latency_policy != SND_LATENCY_POLICY_OFFSET_ONLY ? s.device_latency_seconds : 0.0) +
                     s.latency_offset_seconds);
  }
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

namespace {
// Two systems run the same script; the second one adds `setup` (latency inputs) after creation.
struct BeatRun {
  std::vector<Beat> beats;
  float statsLatency = 0.0f;
};
template <class Setup>
BeatRun RunBeats(Setup setup) {
  snd::music::MusicSystem music;
  Rig r(Cfg(), nullptr, false, &music);
  if (r.created != SND_OK) {
    SND_CHECK(false);
    return {};
  }
  r.sys->SetOutputLatency(0.04);
  setup(r);
  r.Step();
  const snd_transport_desc desc{240.0f, 4, 4, 1, 0};
  const snd_transport_handle th = r.sys->CreateTransport(&desc);
  SND_CHECK(th.value != 0u);
  r.Steps(600);
  r.sys->Update();
  BeatRun out;
  out.beats = r.beats;
  snd_stats st{};
  SND_CHECK_EQ(r.sys->GetStats(&st), SND_OK);
  out.statsLatency = st.output_latency_s;
  return out;
}
}  // namespace

// D-231: the policy and the offset move the reported timing (a beat's audible delay) and nothing else
// (output_latency_s keeps its meaning).
SND_TEST(IndepOutputProfile, LatencyPolicyMovesBeatTimingOnly) {
  static const P::Candidate rows[] = {
      Row(3, K(SND_DEVICE_KIND_SPDIF), 0, 0, SND_LATENCY_POLICY_OFFSET_ONLY, 0, 0.25f),
      Row(2, K(SND_DEVICE_KIND_LINE_OUT), 1, 0, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, 0, 0.0625f),
  };
  const BeatRun base = RunBeats([](Rig&) {});
  SND_REQUIRE(base.beats.size() > 10u);
  struct Case {
    std::uint32_t kind;
    double player, shift;
  };
  const Case cases[] = {{0, 0.125, 0.125},
                        {SND_DEVICE_KIND_SPDIF, 0.125, 0.25 + 0.125 - 0.04},
                        {SND_DEVICE_KIND_LINE_OUT, -0.5, 0.0625 - 0.5},
                        {SND_DEVICE_KIND_SPDIF, 0.0, 0.25 - 0.04}};
  for (const Case& k : cases) {
    const BeatRun run = RunBeats([&](Rig& r) {
      r.sys->SetOutputProfileRowsForTesting(rows, 2);
      if (k.kind != 0u) SND_CHECK_EQ(r.Dev(k.kind, 0, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
      SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(k.player), SND_OK);
    });
    SND_REQUIRE_EQ(run.beats.size(), base.beats.size());
    double maxErr = 0.0;
    for (std::size_t i = 0; i < run.beats.size(); ++i) {
      SND_CHECK_EQ(run.beats[i].clock, base.beats[i].clock);
      maxErr = std::max(maxErr, std::fabs((run.beats[i].delay - base.beats[i].delay) - k.shift));
    }
    SND_CHECK_MSG(maxErr < 1e-9, "kind %u: beat delay shift off by %g", k.kind, maxErr);
    SND_CHECK_EQ(run.statsLatency, base.statsLatency);
  }
}

// Attack surface / D-231: four reader threads while the policy and offset switch every block; every struct read
// satisfies the timing equation and carries one of the two legal (policy, offset) pairs, never a mixture.
// The writer waits after every block until each reader has completed a read that it started after that block was
// published (bounded number of yields, named failure), so every reader reads at least once per switch and both
// pairs are seen.
SND_TEST(IndepOutputProfile, StateIsConsistentUnderConcurrentReads) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const P::Candidate rows[] = {
      Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, 0, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, 0, 0.25f),
      Row(2, K(SND_DEVICE_KIND_LINE_OUT), 1, 0, SND_LATENCY_POLICY_OFFSET_ONLY, 0, -0.125f),
  };
  r.sys->SetOutputProfileRowsForTesting(rows, 2);
  SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(0.5), SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 0, 2, 2), SND_OK);
  r.Step();
  constexpr std::uint32_t kReaders = 4;
  constexpr std::uint32_t kBlocks = 400;
  constexpr std::uint64_t kMaxYieldsPerBlock = 20000000;  // a stuck reader fails by name, it does not hang
  std::atomic<bool> stop{false};
  std::atomic<std::uint64_t> published{0};  // blocks published so far (written by the writer after each Step)
  std::atomic<std::uint32_t> badEq{0}, badPair{0}, badCall{0}, readsA{0}, readsB{0};
  // seen[i]: the value of `published` that reader i read before its latest completed read started.
  std::atomic<std::uint64_t> seen[kReaders];
  std::atomic<std::uint64_t> reads[kReaders];
  for (std::uint32_t i = 0; i < kReaders; ++i) {
    seen[i].store(0);
    reads[i].store(0);
  }
  auto reader = [&](std::uint32_t id) {
    while (!stop.load(std::memory_order_acquire)) {
      const std::uint64_t at = published.load(std::memory_order_acquire);
      snd_output_profile_state s;
      if (r.sys->GetOutputProfileState(&s) != SND_OK) {
        badCall.fetch_add(1);
        continue;
      }
      const double t = (s.latency_policy != SND_LATENCY_POLICY_OFFSET_ONLY ? s.device_latency_seconds : 0.0) +
                       s.latency_offset_seconds;
      if (!(t == s.timing_latency_seconds)) badEq.fetch_add(1);
      const bool a = s.latency_policy == SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET && s.latency_offset_seconds == 0.75 &&
                     s.profile == 1u && s.device_kind == SND_DEVICE_KIND_SPEAKERS;
      const bool b = s.latency_policy == SND_LATENCY_POLICY_OFFSET_ONLY && s.latency_offset_seconds == 0.375 &&
                     s.profile == 2u && s.device_kind == SND_DEVICE_KIND_LINE_OUT;
      if (!a && !b) badPair.fetch_add(1);
      if (a) readsA.fetch_add(1, std::memory_order_relaxed);
      if (b) readsB.fetch_add(1, std::memory_order_relaxed);
      reads[id].fetch_add(1, std::memory_order_relaxed);
      seen[id].store(at, std::memory_order_release);
    }
  };
  std::thread th[kReaders] = {std::thread(reader, 0u), std::thread(reader, 1u), std::thread(reader, 2u),
                              std::thread(reader, 3u)};
  std::uint32_t stuck = 0;
  for (std::uint32_t i = 0; i < kBlocks && stuck == 0u; ++i) {
    SND_CHECK_EQ(r.Dev(i % 2 == 0 ? SND_DEVICE_KIND_LINE_OUT : SND_DEVICE_KIND_SPEAKERS, 0, 2, 2), SND_OK);
    r.sys->SetOutputLatency(i % 3 == 0 ? 0.01 : 0.03);  // the device value moves too (sampled at read)
    r.Step();
    const std::uint64_t now = published.fetch_add(1, std::memory_order_acq_rel) + 1u;
    for (std::uint32_t k = 0; k < kReaders; ++k) {
      std::uint64_t y = 0;
      while (seen[k].load(std::memory_order_acquire) < now && y < kMaxYieldsPerBlock) {
        std::this_thread::yield();
        ++y;
      }
      if (seen[k].load(std::memory_order_acquire) < now) {
        SND_CHECK_MSG(false, "reader %u completed no read after block %u within %llu yields", k, i,
                      static_cast<unsigned long long>(kMaxYieldsPerBlock));
        ++stuck;
      }
    }
  }
  stop.store(true, std::memory_order_release);
  for (std::thread& t : th) t.join();
  SND_CHECK_EQ(stuck, 0u);
  SND_CHECK_EQ(badCall.load(), 0u);
  SND_CHECK_EQ(badEq.load(), 0u);
  SND_CHECK_EQ(badPair.load(), 0u);
  std::uint64_t total = 0;
  for (std::uint32_t k = 0; k < kReaders; ++k) {
    // At least one completed read per block per reader.
    SND_CHECK_MSG(reads[k].load() >= kBlocks, "reader %u made %llu reads over %u blocks", k,
                  static_cast<unsigned long long>(reads[k].load()), kBlocks);
    total += reads[k].load();
  }
  // Both legal pairs were read (the switches were observed, not only one side of them).
  SND_CHECK(readsA.load() > 0u);
  SND_CHECK(readsB.load() > 0u);
  snd::test::Note("concurrent reads: %llu total (%u pair A, %u pair B)", static_cast<unsigned long long>(total),
                  readsA.load(), readsB.load());
  SND_CHECK_EQ(r.S().change_count, 401u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// FINAL §1.5: the OutputProfile event carries the selection; one per selection change.
SND_TEST(IndepOutputProfile, OutputProfileEventFields) {
  Rig r(Cfg(6));
  SND_REQUIRE_EQ(r.created, SND_OK);
  const P::Candidate rows[] = {Row(0xABCDu, K(SND_DEVICE_KIND_LINE_OUT), 0, SND_SPATIAL_MODE_PAN,
                                   SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, SND_OUTPUT_STAGE_TELEVISION, 0.25f, kQuiet, 0.5f)};
  r.sys->SetOutputProfileRowsForTesting(rows, 1);
  SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(0.125), SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_SURROUND_5, 6), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(r.Events(), 1u);
  const snd::notify::EventRecord& e = r.Ev(0);
  const snd_output_profile_state s = r.S();
  SND_CHECK_EQ(e.detail, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(e.object, std::uint64_t{0xABCDu} | (std::uint64_t{kQuiet} << 32));
  SND_CHECK_EQ(e.b, cmd::PackOutputDevice(SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG,
                                          SND_SPEAKER_LAYOUT_SURROUND_5, 6));
  SND_CHECK_EQ(e.c, SND_SPATIAL_MODE_PAN | (SND_OUTPUT_STAGE_TELEVISION << 8) |
                        (SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET << 16) | (SND_OUTPUT_PROFILE_AUTO << 24));
  double off;
  std::memcpy(&off, &e.arg0, sizeof off);
  SND_CHECK_EQ(off, 0.375);
  SND_CHECK_EQ(off, s.latency_offset_seconds);
  const std::uint32_t tbits = static_cast<std::uint32_t>(e.arg1);
  float t;
  std::memcpy(&t, &tbits, sizeof t);
  SND_CHECK_EQ(t, 0.5f);
  SND_CHECK_EQ(t, s.transition_seconds);
  const std::uint32_t noTr = ~static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  SND_CHECK_EQ(e.a & noTr, s.flags & noTr);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE) != 0u);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING) != 0u);  // no bank holds Quiet here
  // The game dispatch ignores the event: no callback fires for it.
  r.sys->Update();
  SND_CHECK_EQ(r.ErrorsOf(SND_ERR_INVALID_ARGUMENT), 0u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// Brief §4 step 1: transition time = authored, else the snapshot's action transition, else the config value;
// clamped to [short fade, 10 s]. The Snap flag (start state of a replay) uses the short fade for the switch
// decided in its block only.
SND_TEST(IndepOutputProfile, TransitionTimeOrder) {
  snd_config c = Cfg();
  c.output_profile_transition_ms = 250.0f;
  Rig r(c, nullptr, true);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Load();
  const float shortFade = c.tuning.short_fade_ms / 1000.0f;
  SND_REQUIRE_EQ(r.sys->SetSnapshotActionTransition(kLoud, 1.5f), SND_OK);
  const P::Candidate rows[] = {
      Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, 0, 0.5f),
      Row(2, K(SND_DEVICE_KIND_LINE_OUT), 1, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, 0, 0.0f),
      Row(3, K(SND_DEVICE_KIND_SPDIF), 2, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, 0, 50.0f),
      Row(4, K(SND_DEVICE_KIND_NETWORK), 3, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kLoud, -1.0f),
      Row(5, K(SND_DEVICE_KIND_CAR_AUDIO), 4, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kLoud, 0.75f),
      Row(6, K(SND_DEVICE_KIND_VIRTUAL), 5, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kQuiet, -1.0f),
  };
  r.sys->SetOutputProfileRowsForTesting(rows, 6);
  struct Case {
    std::uint32_t kind;
    float t;
  };
  const Case cases[] = {{SND_DEVICE_KIND_SPEAKERS, 0.5f},  {SND_DEVICE_KIND_LINE_OUT, shortFade},
                        {SND_DEVICE_KIND_SPDIF, 10.0f},     {SND_DEVICE_KIND_NETWORK, 1.5f},
                        {SND_DEVICE_KIND_CAR_AUDIO, 0.75f}, {SND_DEVICE_KIND_VIRTUAL, 0.25f},
                        {SND_DEVICE_KIND_HDMI, 0.25f}};
  for (const Case& k : cases) {
    SND_CHECK_EQ(r.Dev(k.kind, 0, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
    r.Step();
    const snd_output_profile_state s = r.S();
    SND_CHECK_MSG(std::fabs(s.transition_seconds - k.t) <= 1e-6f * std::max(1.0f, k.t), "kind %u: T %g, want %g", k.kind,
                  double(s.transition_seconds), double(k.t));
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
  }
  // TRANSITIONING clears once T (0.25 s = 12000 frames) has passed.
  const std::uint32_t blocks = (12000u + r.Frames() - 1u) / r.Frames();
  r.Steps(blocks + 1u);
  SND_CHECK_EQ(r.S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  // Snap (raw variant 3 with the Snap flag, mode AUTO): the switch of that block takes the short fade ...
  r.Raw(cmd::ApplySnapshot{0, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_AUTO, 0, cmd::kOutputModeFlagSnap)});
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 0, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_MSG(std::fabs(r.S().transition_seconds - shortFade) <= 1e-6f, "snap T %g", double(r.S().transition_seconds));
  SND_CHECK_EQ(r.ErrorsOf(SND_ERR_INVALID_ARGUMENT), 0u);
  // ... the one after it the normal time.
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_CAR_AUDIO, 0, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_MSG(std::fabs(r.S().transition_seconds - 0.75f) <= 1e-6f, "after snap T %g", double(r.S().transition_seconds));
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
  // Config transition 0 clamps up to the short fade.
  snd_config c0 = Cfg();
  c0.output_profile_transition_ms = 0.0f;
  Rig z(c0);
  SND_REQUIRE_EQ(z.created, SND_OK);
  SND_CHECK_EQ(z.Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), SND_OK);
  z.Step();
  SND_CHECK(std::fabs(z.S().transition_seconds - shortFade) <= 1e-6f);
}

namespace {
// Rig with ProfileBank loaded and the "dc" 2D voice playing on Sfx; LOD off.
struct DcRig {
  explicit DcRig(const snd_config& c = Cfg()) : r(c) {
    SND_REQUIRE_EQ(r.created, SND_OK);
    bank = r.Load();
    SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0u);
    r.Steps(4);
    r.all.clear();
  }
  float Level() const { return r.out[0]; }  // last sample of channel 0 is enough for DC
  float LastBlockMax() const {
    float m = 0;
    for (std::size_t i = 0; i < r.out.size(); i += r.Ch()) m = std::max(m, std::fabs(r.out[i]));
    return m;
  }
  float LastBlockMin() const {
    float m = 1e9f;
    for (std::size_t i = 0; i < r.out.size(); i += r.Ch()) m = std::min(m, std::fabs(r.out[i]));
    return m;
  }
  Rig r;
  snd_bank_handle bank{};
};
float MaxStep(const Rig& r, std::uint32_t c) {
  float m = 0;
  for (std::size_t i = 1; i < r.T(); ++i) m = std::max(m, std::fabs(r.At(i, c) - r.At(i - 1, c)));
  return m;
}
}  // namespace

// Brief §4: a profile snapshot ramps in over T with no step; the level reaches the snapshot's value.
SND_TEST(IndepOutputProfile, SnapshotProfileRampsWithoutStep) {
  DcRig d;
  const P::Candidate rows[] = {Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kQuiet, 0.2f)};
  d.r.sys->SetOutputProfileRowsForTesting(rows, 1);
  d.r.Step();
  const float l0 = d.Level();
  SND_REQUIRE(l0 > 0.1f);
  d.r.all.clear();
  SND_CHECK_EQ(d.r.Dev(SND_DEVICE_KIND_SPEAKERS, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  const std::uint32_t tBlocks = (9600u + d.r.Frames() - 1u) / d.r.Frames();
  d.r.Steps(tBlocks + 4u);
  const snd_output_profile_state s = d.r.S();
  SND_CHECK_EQ(s.snapshot, kQuiet);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);
  const float lf = d.Level();
  const float want = l0 * 0.25118864f;  // -12 dB
  SND_CHECK_MSG(std::fabs(lf - want) <= 2e-3f * l0, "final level %g, want %g", double(lf), double(want));
  // No step: the largest sample-to-sample change stays a small multiple of the average slope.
  const float slope = (l0 - lf) / 9600.0f;
  const float step = MaxStep(d.r, 0);
  SND_CHECK_MSG(step <= 4.0f * slope, "max step %g, slope %g", double(step), double(slope));
  // Monotone and not finished early (at T / 2 at most ~ 3/4 of the way, past T + 1 block done).
  const std::size_t half = 4800;
  SND_CHECK(std::fabs(d.r.At(half, 0)) > lf + 0.15f * (l0 - lf));
  for (std::size_t i = 1; i < d.r.T(); ++i) SND_CHECK(d.r.At(i, 0) <= d.r.At(i - 1, 0) + 1e-7f);
  // Ramp out again when the profile goes.
  // The ramp out takes the new (built-in) profile's time: the config value, 0.25 s.
  d.r.all.clear();
  SND_CHECK_EQ(d.r.Dev(0, 0, 0, 0), SND_OK);
  d.r.Steps((12000u + d.r.Frames() - 1u) / d.r.Frames() + 2u);
  SND_CHECK(std::fabs(d.Level() - l0) <= 1e-5f * l0);
  SND_CHECK(MaxStep(d.r, 0) <= 4.0f * slope);
  d.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// Attack surface: reversal at every block; the snapshot layer stays continuous and inside [snapshot, dry].
SND_TEST(IndepOutputProfile, SwitchStormIsContinuous) {
  DcRig d;
  const P::Candidate rows[] = {Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kQuiet, 0.1f),
                               Row(2, K(SND_DEVICE_KIND_LINE_OUT), 1, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kLoud, 0.05f)};
  d.r.sys->SetOutputProfileRowsForTesting(rows, 2);
  d.r.Step();
  const float l0 = d.Level();
  d.r.all.clear();
  const std::uint32_t kinds[] = {SND_DEVICE_KIND_SPEAKERS, 0, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_KIND_SPEAKERS};
  for (std::uint32_t i = 0; i < 120; ++i) {
    SND_CHECK_EQ(d.r.Dev(kinds[(i / (1u + i % 3u)) % 4u], 0, 2, 2), SND_OK);
    d.r.Step();
  }
  const float lQuiet = l0 * 0.25118864f;
  for (std::size_t i = 0; i < d.r.T(); ++i) {
    const float v = d.r.At(i, 0);
    if (!(v >= lQuiet - 1e-4f && v <= l0 + 1e-4f)) {
      SND_CHECK_MSG(false, "frame %zu level %g outside [%g, %g]", i, double(v), double(lQuiet), double(l0));
      break;
    }
  }
  // The fastest legal ramp is (l0 - lQuiet) over 0.05 s.
  const float slope = (l0 - lQuiet) / (0.05f * 48000.0f);
  SND_CHECK_MSG(MaxStep(d.r, 0) <= 4.0f * slope, "max step %g, slope %g", double(MaxStep(d.r, 0)), double(slope));
  SND_CHECK(d.r.S().change_count > 50u);
  d.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// Brief §4 step 2: the game's own weight on the same snapshot and the profile's add, capped at 1; neither
// overwrites the other.
SND_TEST(IndepOutputProfile, GameAndProfileWeightsAdd) {
  DcRig d;
  const P::Candidate rows[] = {Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kQuiet, 0.0f)};
  d.r.sys->SetOutputProfileRowsForTesting(rows, 1);
  d.r.Step();
  const float l0 = d.Level();
  auto settle = [&] { d.r.Steps(60); };  // > 0.25 s (the built-in profile's transition when the row goes)
  SND_CHECK_EQ(d.r.sys->ApplySnapshot(kQuiet, 0.5f, 0.0f), SND_OK);
  settle();
  const float lGame = d.Level();
  SND_CHECK(lGame < l0 && lGame > l0 * 0.2512f);
  SND_CHECK_EQ(d.r.Dev(SND_DEVICE_KIND_SPEAKERS, 0, 2, 2), SND_OK);
  settle();
  const float lBoth = d.Level();
  SND_CHECK(std::fabs(lBoth - l0 * 0.25118864f) <= 2e-3f * l0);  // 0.5 + 1 capped at 1
  SND_CHECK_EQ(d.r.sys->ApplySnapshot(kQuiet, 0.0f, 0.0f), SND_OK);  // the game releases: the profile keeps it
  settle();
  SND_CHECK(std::fabs(d.Level() - lBoth) <= 1e-5f);
  SND_CHECK_EQ(d.r.sys->ApplySnapshot(kQuiet, 0.5f, 0.0f), SND_OK);
  settle();
  SND_CHECK(std::fabs(d.Level() - lBoth) <= 1e-5f);
  SND_CHECK_EQ(d.r.Dev(0, 0, 0, 0), SND_OK);  // the profile goes: the game's 0.5 stays
  settle();
  SND_CHECK(std::fabs(d.Level() - lGame) <= 1e-5f);
  SND_CHECK_EQ(d.r.sys->ApplySnapshot(kQuiet, 0.0f, 0.0f), SND_OK);
  settle();
  SND_CHECK(std::fabs(d.Level() - l0) <= 1e-5f);
  d.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// Brief §4 step 2: a snapshot no bank holds -> SNAPSHOT_MISSING and one NOT_FOUND warning per selection change; a
// bank registered later brings it in.
SND_TEST(IndepOutputProfile, SnapshotMissingWarnsOnceAndLaterBankBringsItIn) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const P::Candidate rows[] = {Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kQuiet, 0.0f)};
  r.sys->SetOutputProfileRowsForTesting(rows, 1);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 0, 2, 2), SND_OK);
  r.Steps(10);
  r.sys->Update();
  SND_CHECK((r.S().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING) != 0u);
  std::uint32_t nf = 0;
  for (const Rig::Err& e : r.errors) nf += (e.code == SND_ERR_NOT_FOUND && e.object == kQuiet) ? 1u : 0u;
  SND_CHECK_EQ(nf, 1u);
  // Loading a bank with the snapshot clears the flag (and plays it in).
  r.Load();
  r.Steps(2);
  SND_CHECK_EQ(r.S().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);
  SND_CHECK_EQ(r.S().snapshot, kQuiet);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// Attack surface: bank unload during a profile-snapshot transition (and while a game applies it) stays finite.
SND_TEST(IndepOutputProfile, BankUnloadDuringTransition) {
  DcRig d;
  const P::Candidate rows[] = {Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kQuiet, 0.5f)};
  d.r.sys->SetOutputProfileRowsForTesting(rows, 1);
  SND_CHECK_EQ(d.r.sys->ApplySnapshot(kQuiet, 0.3f, 0.2f), SND_OK);
  SND_CHECK_EQ(d.r.Dev(SND_DEVICE_KIND_SPEAKERS, 0, 2, 2), SND_OK);
  d.r.Steps(10);
  SND_CHECK_EQ(d.r.sys->UnloadBank(d.bank, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  d.r.Steps(20);
  SND_CHECK_EQ(d.r.Dev(0, 0, 0, 0), SND_OK);
  d.r.Steps(5);
  SND_CHECK_EQ(d.r.Dev(SND_DEVICE_KIND_SPEAKERS, 0, 2, 2), SND_OK);
  d.r.Steps(5);
  SND_CHECK((d.r.S().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING) != 0u);
  for (float v : d.r.all) SND_REQUIRE(std::isfinite(v));
  // Reload while the profile wants the snapshot: it ramps in again.
  d.bank = d.r.Load();
  d.r.Steps(4);
  SND_CHECK_EQ(d.r.S().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);
  d.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// F7 / brief §4 step 4: pan <-> binaural through the profile has no click (a 200 Hz tone at the side).
SND_TEST(IndepOutputProfile, PanBinauralSwitchHasNoClick) {
  snd_config c = Cfg();
  c.output_profile_transition_ms = 100.0f;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Load();
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  SND_CHECK_EQ(r.sys->SetListener(0, &l), SND_OK);
  const snd_emitter_handle e = r.sys->CreateEmitter();
  const snd_vec3 p{2, 0, 1}, f{0, 0, 1}, v{};
  SND_CHECK_EQ(r.sys->SetTransform(e, &p, &f, &v), SND_OK);
  SND_REQUIRE(r.sys->Play(HashId("sine3d"), e, nullptr).value != 0u);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 2, 2, 2), SND_OK);
  r.Steps(20);
  r.all.clear();
  r.Steps(20);
  float steady = 0;
  for (std::uint32_t ch = 0; ch < 2; ++ch) steady = std::max(steady, MaxStep(r, ch));
  r.all.clear();
  for (std::uint32_t k = 0; k < 6; ++k) {
    SND_CHECK_EQ(r.Dev(k % 2 == 0 ? SND_DEVICE_KIND_HEADPHONES : SND_DEVICE_KIND_SPEAKERS, 2, 2, 2), SND_OK);
    r.Steps(k == 2 ? 3u : 25u);  // one reversal in the middle of a transition
    if (k % 2 == 0) SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 1u);
  }
  float during = 0;
  for (std::uint32_t ch = 0; ch < 2; ++ch) during = std::max(during, MaxStep(r, ch));
  // Sum of a pan and a binaural path can be up to ~2x the steady slope; a click is far above that.
  SND_CHECK_MSG(during <= 2.5f * steady, "max step %g during switches, %g steady", double(during), double(steady));
  for (float x : r.all) SND_REQUIRE(std::isfinite(x));
}

// S12: a live OutputDevice override wins over OFF and MANUAL, is matched by kind only, and LiveClearOverrides
// restores the request.
SND_TEST(IndepOutputProfile, LiveOverrideWinsAndClears) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const P::Candidate rows[] = {Row(31, 0, 0, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_OFFSET_ONLY, SND_OUTPUT_STAGE_OFF, 0.5f)};
  r.sys->SetOutputProfileRowsForTesting(rows, 1);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 2, 2, 2), SND_OK);
  r.Step();
  auto over = [&](snd::Id id, std::uint32_t value, std::uint32_t enable) {
    cmd::LiveOverride o{};
    o.kind = static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice);
    o.id = id;
    o.value = value;
    o.enable = enable;
    return r.sys->RecordLive(cmd::CommandType::LiveOverride, &o, sizeof o);
  };
  SND_CHECK_EQ(over(0, cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH, 2, 2), 1), SND_OK);
  r.Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_BLUETOOTH);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u);
  // A second override with another id replaces the first (one device override, matched by kind only).
  SND_CHECK_EQ(over(31, cmd::PackOutputDevice(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 2, 2), 1), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, 31u);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_OFFSET_ONLY);
  // Live id not found -> automatic choice + MANUAL_NOT_FOUND.
  SND_CHECK_EQ(over(77, cmd::PackOutputDevice(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2), 1), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u);
  // Wins over MANUAL too.
  SND_CHECK_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(r.S().mode, SND_OUTPUT_PROFILE_MANUAL);
  // Clear: back to the manual request.
  SND_CHECK_EQ(r.sys->RecordLive(cmd::CommandType::LiveClearOverrides, nullptr, 0), SND_OK);
  r.Step();
  s = r.S();
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, 0u);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  // Enable 0 removes an override.
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
  SND_CHECK_EQ(over(0, cmd::PackOutputDevice(SND_DEVICE_KIND_HEADSET, 2, 2, 2), 1), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().device_kind, SND_DEVICE_KIND_HEADSET);
  SND_CHECK_EQ(over(0, 0, 0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(r.S().device_kind, SND_DEVICE_KIND_SPEAKERS);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// S13: LiveOutputInputs reflects the create-time config and the requests (freeze resolved, live excluded).
SND_TEST(IndepOutputProfile, LiveOutputInputsReflectsRequests) {
  snd_config c = Cfg();
  c.output_profile_mode = SND_OUTPUT_PROFILE_MANUAL;
  c.output_profile_transition_ms = 125.0f;
  c.max_binaural_voices = 7;
  c.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.cap->readInputs = true;
  r.Step();
  snd::core::LiveOutputInputs x = r.cap->inputs;
  SND_CHECK_EQ(x.configMode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(x.maxBinauralVoices, 7u);
  SND_CHECK_EQ(x.binauralQuality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(x.transitionMs, 125.0f);
  SND_CHECK_EQ(x.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, 0));
  SND_CHECK_EQ(x.device, 0u);
  SND_CHECK_EQ(x.playerOffsetSeconds, 0.0);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT, SND_SPEAKER_LAYOUT_SURROUND_7, 8), SND_OK);
  SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(-0.3), SND_OK);
  r.Step();
  x = r.cap->inputs;
  SND_CHECK_EQ(x.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_AUTO, 0, 0));
  SND_CHECK_EQ(x.device, cmd::PackOutputDevice(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT,
                                               SND_SPEAKER_LAYOUT_SURROUND_7, 8));
  SND_CHECK_EQ(x.playerOffsetSeconds, -0.3);
  SND_CHECK_EQ(x.configMode, SND_OUTPUT_PROFILE_MANUAL);  // as given at create
  SND_CHECK_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADSET, 0x77u), SND_OK);
  r.Step();
  x = r.cap->inputs;
  SND_CHECK_EQ(x.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HEADSET, cmd::kOutputModeFlagSelect));
  SND_CHECK_EQ(x.manualProfile, 0x77u);
  // Freeze is resolved into the kind of the active (built-in) profile: the manual kind HEADSET of the request.
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 0), SND_OK);
  r.Step();
  x = r.cap->inputs;
  SND_CHECK_EQ(x.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HDMI, cmd::kOutputModeFlagSelect));
  SND_CHECK_EQ(x.manualProfile, 0u);
  // A live override is not part of it.
  cmd::LiveOverride o{};
  o.kind = static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice);
  o.value = cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, 0, 2, 2);
  o.enable = 1;
  SND_CHECK_EQ(r.sys->RecordLive(cmd::CommandType::LiveOverride, &o, sizeof o), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().device_kind, SND_DEVICE_KIND_HEADPHONES);
  x = r.cap->inputs;
  SND_CHECK_EQ(x.device, cmd::PackOutputDevice(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT,
                                               SND_SPEAKER_LAYOUT_SURROUND_7, 8));
  SND_CHECK_EQ(x.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HDMI, cmd::kOutputModeFlagSelect));
}

namespace {
// The scripted device / mode / offset sequence of the replay test (and of the allocation test).
void Script(Rig& r, std::uint32_t k) {
  switch (k % 16u) {
    case 0: SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), SND_OK); break;
    case 1: SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(0.1 * double(k % 5u) - 0.2), SND_OK); break;
    case 2: SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2), SND_OK); break;
    case 3: SND_CHECK_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HDMI, 0), SND_OK); break;
    case 5: SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 3, 2, 2), SND_OK); break;
    case 6: SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 0), SND_OK); break;  // freeze (resolved at apply)
    case 7: SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADSET, 2, 2, 2), SND_OK); break;
    case 8: SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK); break;
    case 9:
      SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HDMI, 6, 2, 2), SND_OK);
      SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2), SND_OK);
      break;
    case 10: SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK); break;
    case 11: SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_LINE_OUT, 2, 2, 2), SND_OK); break;
    case 12: SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK); break;
    case 13: SND_CHECK_EQ(r.sys->SelectOutputProfile(0, 41), SND_OK); break;
    case 14: SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HDMI, 6, SND_SPEAKER_LAYOUT_MONO, 1), SND_OK); break;
    default: break;
  }
}
const P::Candidate kScriptRows[] = {
    Row(41, K(SND_DEVICE_KIND_LINE_OUT), 0, SND_SPATIAL_MODE_BINAURAL, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET,
        SND_OUTPUT_STAGE_TELEVISION, 0.05f, kQuiet, 0.08f),
    Row(42, K(SND_DEVICE_KIND_SPEAKERS), 1, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_OFFSET_ONLY,
        SND_OUTPUT_STAGE_COMPACT_SPEAKER, -0.05f, kLoud, 0.03f),
};
struct ScriptRun {
  std::vector<float> audio;
  std::vector<snd_output_profile_state> states;
};
// Records (record = true) or replays (from != null) the script with the 3D tone and the DC voice playing.
ScriptRun RunScript(Capture* recordInto, const Capture* replayFrom) {
  Rig r(Cfg(), nullptr, true);
  if (r.created != SND_OK) {
    SND_CHECK(false);
    return {};
  }
  r.Load();
  r.sys->SetOutputProfileRowsForTesting(kScriptRows, 2);
  const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
  SND_CHECK_EQ(r.sys->SetListener(0, &l), SND_OK);
  const snd_emitter_handle e = r.sys->CreateEmitter();
  const snd_vec3 p{-1.5f, 0, 2}, f{0, 0, 1}, v{};
  SND_CHECK_EQ(r.sys->SetTransform(e, &p, &f, &v), SND_OK);
  SND_CHECK(r.sys->Play(HashId("sine3d"), e, nullptr).value != 0u);
  SND_CHECK(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0u);
  r.Steps(2);
  r.all.clear();
  r.cap->record = recordInto != nullptr;
  r.cap->replayFrom = replayFrom;
  ScriptRun out;
  for (std::uint32_t k = 0; k < 160; ++k) {
    if (replayFrom == nullptr && k % 3u == 0u) Script(r, k / 3u);
    r.Step();
    out.states.push_back(r.S());
  }
  out.audio = r.all;
  if (recordInto != nullptr) {
    SND_CHECK(!r.cap->fallbackSeen);
    std::memcpy(static_cast<void*>(recordInto), static_cast<const void*>(r.cap.get()), sizeof(Capture));
  }
  return out;
}
}  // namespace

// F5 / D-227: selection is a pure function of the recorded command stream: the recorded arenas of a scripted
// device / mode / offset sequence replayed into a fresh system give the same audio bit for bit and the same states.
SND_TEST(IndepOutputProfile, RecordReplayIsBitIdentical) {
  const std::unique_ptr<Capture> rec = std::make_unique<Capture>();
  const ScriptRun a = RunScript(rec.get(), nullptr);
  SND_CHECK(rec->arenas > 20u);
  const ScriptRun b = RunScript(nullptr, rec.get());
  const ScriptRun c = RunScript(nullptr, nullptr);  // and the plain rerun
  SND_REQUIRE_EQ(a.audio.size(), b.audio.size());
  SND_CHECK(std::memcmp(a.audio.data(), b.audio.data(), a.audio.size() * sizeof(float)) == 0);
  SND_CHECK(std::memcmp(a.audio.data(), c.audio.data(), a.audio.size() * sizeof(float)) == 0);
  SND_REQUIRE_EQ(a.states.size(), b.states.size());
  std::uint32_t bad = 0;
  for (std::size_t i = 0; i < a.states.size(); ++i) bad += SameState(a.states[i], b.states[i]) ? 0u : 1u;
  SND_CHECK_EQ(bad, 0u);
  SND_CHECK(a.states.back().change_count > 20u);
  // The replay did not just replay silence: the script changed the audio.
  const std::unique_ptr<Capture> empty = std::make_unique<Capture>();
  const ScriptRun none = RunScript(nullptr, empty.get());
  SND_CHECK(none.audio.size() == a.audio.size() &&
            std::memcmp(a.audio.data(), none.audio.data(), a.audio.size() * sizeof(float)) != 0);
}

// Principle 1: switching, storms and the state query allocate nothing after create.
SND_TEST(IndepOutputProfile, NoAllocationWhileSwitching) {
  CountingAllocator alloc;
  Rig r(Cfg(), &alloc);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Load();
  r.sys->SetOutputProfileRowsForTesting(kScriptRows, 2);
  SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0u);
  r.Steps(4);
  r.all.reserve(r.all.size() + 400u * r.out.size());
  const std::uint64_t before = alloc.allocations.load();
  for (std::uint32_t k = 0; k < 320; ++k) {
    Script(r, k);
    if (k % 7u == 0u) {
      for (std::uint32_t i = 0; i < 50; ++i) SND_CHECK_EQ(r.Dev(i % 18u, i % 14u, i % 7u, 2), SND_OK);
    }
    r.Step();
    (void)r.S();
  }
  SND_CHECK_EQ(alloc.allocations.load(), before);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// ============================================================================================
// Decisions of the WP-07 review (orchestrator, 2026-12-02): neutral freeze, start state, Select | Neutral.
// ============================================================================================

namespace {

const P::Candidate kFreezeRows[] = {
    Row(51, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET,
        SND_OUTPUT_STAGE_TELEVISION, 0.0625f, kQuiet, 0.05f),
    Row(52, K(SND_DEVICE_KIND_LINE_OUT), 1, SND_SPATIAL_MODE_BINAURAL, SND_LATENCY_POLICY_OFFSET_ONLY,
        SND_OUTPUT_STAGE_COMPACT_SPEAKER, -0.125f, kLoud, 0.04f),
};

// A system with the bank, the test rows, a 3D tone at the side and the DC voice playing.
struct Scene {
  explicit Scene(const snd_config& c = Cfg(), bool replay = false) : r(c, nullptr, replay) {
    SND_REQUIRE_EQ(r.created, SND_OK);
    r.Load();
    r.sys->SetOutputProfileRowsForTesting(kFreezeRows, 2);
    const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
    SND_CHECK_EQ(r.sys->SetListener(0, &l), SND_OK);
    e = r.sys->CreateEmitter();
    const snd_vec3 p{1.5f, 0, 1}, f{0, 0, 1}, v{};
    SND_CHECK_EQ(r.sys->SetTransform(e, &p, &f, &v), SND_OK);
  }
  void Play() {
    SND_CHECK(r.sys->Play(HashId("sine3d"), e, nullptr).value != 0u);
    SND_CHECK(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0u);
  }
  Rig r;
  snd_emitter_handle e{};
};

bool Bits(const std::vector<float>& a, const std::vector<float>& b) {
  return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0;
}

}  // namespace

// Decision 1: a freeze never changes one output sample when applied, in each of the three states (bank profile,
// a non-neutral built-in, neutral: unknown device and mode OFF); later device changes leave the frozen choice
// (bank id, built-in of the frozen kind, neutral) in place.
SND_TEST(IndepOutputProfile, FreezeChangesNoSampleAndSurvivesDeviceChanges) {
  struct Start {
    const char* what;
    std::uint32_t mode, kind, transport;
    std::uint32_t stage;  // the stage the state shows before the freeze (rows 51 / 52, built-in table, OFF)
  };
  const Start starts[] = {
      {"bank row 51 (speakers)", SND_OUTPUT_PROFILE_AUTO, SND_DEVICE_KIND_SPEAKERS, 3, SND_OUTPUT_STAGE_TELEVISION},
      {"bank row 52 (binaural line out)", SND_OUTPUT_PROFILE_AUTO, SND_DEVICE_KIND_LINE_OUT, 2,
       SND_OUTPUT_STAGE_COMPACT_SPEAKER},
      {"built-in speaker (COMPACT stage)", SND_OUTPUT_PROFILE_AUTO, SND_DEVICE_KIND_BUILTIN_SPEAKER, 1,
       SND_OUTPUT_STAGE_COMPACT_SPEAKER},
      {"built-in TV", SND_OUTPUT_PROFILE_AUTO, SND_DEVICE_KIND_HDMI, 6, SND_OUTPUT_STAGE_TELEVISION},
      {"built-in headphones (binaural)", SND_OUTPUT_PROFILE_AUTO, SND_DEVICE_KIND_HEADPHONES, 2, SND_OUTPUT_STAGE_OFF},
      {"unknown device", SND_OUTPUT_PROFILE_AUTO, 0, 0, SND_OUTPUT_STAGE_OFF},
      {"mode OFF with headphones", SND_OUTPUT_PROFILE_OFF, SND_DEVICE_KIND_HEADPHONES, 2, SND_OUTPUT_STAGE_OFF},
      {"mode OFF with a built-in speaker", SND_OUTPUT_PROFILE_OFF, SND_DEVICE_KIND_BUILTIN_SPEAKER, 1,
       SND_OUTPUT_STAGE_OFF},
  };
  for (const Start& st : starts) {
    Scene a, b;  // b gets the freeze, a does not
    for (Scene* s : {&a, &b}) {
      SND_CHECK_EQ(s->r.sys->SetOutputProfileMode(st.mode), SND_OK);
      SND_CHECK_EQ(s->r.Dev(st.kind, st.transport, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
      s->Play();
      s->r.Steps(80);  // every transition done
      s->r.all.clear();
    }
    const snd_output_profile_state before = b.r.S();
    SND_CHECK_MSG(before.stage == st.stage, "%s: stage %u before the freeze, want %u", st.what, before.stage, st.stage);
    SND_CHECK_EQ(before.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
    const std::uint32_t eventsBefore = b.r.Events();
    SND_CHECK_EQ(b.r.sys->SelectOutputProfile(0, 0), SND_OK);
    a.r.Steps(60);
    for (std::uint32_t k = 0; k < 60; ++k) {
      b.r.Step();
      // STATUS 5 (the three classes): a freeze is never a switch. No transition, no count, whatever it restates.
      const snd_output_profile_state s = b.r.S();
      if ((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u || s.change_count != before.change_count) {
        SND_CHECK_MSG(false, "%s: block %u after the freeze: flags 0x%x, change_count %u (was %u)", st.what, k, s.flags,
                      s.change_count, before.change_count);
      }
    }
    if (!Bits(a.r.all, b.r.all)) SND_CHECK_MSG(false, "%s: the freeze changed the output", st.what);
    const snd_output_profile_state frozen = b.r.S();
    // The freeze changes the published state (mode AUTO / OFF -> MANUAL): exactly one event (a restatement).
    SND_CHECK_MSG(b.r.Events() == eventsBefore + 1u, "%s: %u events for the freeze, want 1", st.what,
                  b.r.Events() - eventsBefore);
    SND_CHECK_EQ(frozen.transition_seconds, before.transition_seconds);
    // Freezing again while the same choice is held: nothing changes, no event.
    SND_CHECK_EQ(b.r.sys->SelectOutputProfile(0, 0), SND_OK);
    b.r.Steps(2);
    if (!SameState(b.r.S(), frozen)) SND_CHECK_MSG(false, "%s: a second freeze changed the state", st.what);
    SND_CHECK_MSG(b.r.Events() == eventsBefore + 1u, "%s: a second freeze posted %u events", st.what,
                  b.r.Events() - eventsBefore - 1u);
    SND_CHECK_EQ(frozen.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(frozen.stage, before.stage);
    SND_CHECK_EQ(frozen.spatial_effective, before.spatial_effective);
    SND_CHECK_EQ(frozen.snapshot, before.snapshot);
    SND_CHECK_EQ(frozen.latency_policy, before.latency_policy);
    SND_CHECK_EQ(frozen.latency_offset_seconds, before.latency_offset_seconds);
    SND_CHECK_EQ(frozen.profile, before.profile);
    // Later device changes: the frozen choice stays.
    const bool neutral = before.source == SND_OUTPUT_PROFILE_SOURCE_NONE ||
                         (before.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && before.device_kind == 0u);
    const std::uint32_t later[] = {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI,
                                   SND_DEVICE_KIND_SPEAKERS, 0};
    for (std::uint32_t k : later) {
      SND_CHECK_EQ(b.r.Dev(k, 6, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
      b.r.Steps(2);
      const snd_output_profile_state s = b.r.S();
      SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
      if (before.source == SND_OUTPUT_PROFILE_SOURCE_BANK) {
        SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
        SND_CHECK_EQ(s.profile, before.profile);
        SND_CHECK_EQ(s.stage, before.stage);
        SND_CHECK_EQ(s.snapshot, before.snapshot);
      } else if (neutral) {
        if (s.stage != SND_OUTPUT_STAGE_OFF || s.spatial_requested != SND_SPATIAL_MODE_PAN || s.snapshot != 0u ||
            s.latency_policy != SND_LATENCY_POLICY_DEVICE || s.source != SND_OUTPUT_PROFILE_SOURCE_BUILTIN ||
            (s.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK) != 0u) {
          SND_CHECK_MSG(false, "%s, then kind %u: not neutral (stage %u spatial %u snap %u src %u)", st.what, k, s.stage,
                        s.spatial_requested, s.snapshot, s.source);
        }
        SND_CHECK_EQ(s.device_kind, k);
      } else {
        SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
        SND_CHECK_EQ(s.device_kind, before.device_kind);
        SND_CHECK_EQ(s.stage, before.stage);
        SND_CHECK_EQ(s.spatial_requested, before.spatial_requested);
      }
    }
    // AUTO releases the freeze: the device is followed again.
    SND_CHECK_EQ(b.r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
    SND_CHECK_EQ(b.r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
    b.r.Step();
    SND_CHECK_EQ(b.r.S().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    b.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
    a.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
  }
}

// commands.hpp kOutputModeFlagNeutral: Select | Neutral is accepted only with kind = profile = 0 (any mode word
// MANUAL / AUTO / OFF keeps the choice); with a kind, a profile, without Select or with Freeze it is dropped with a
// warning and changes nothing.
SND_TEST(IndepOutputProfile, NeutralFlagOnlyWithoutKindAndProfile) {
  Rig r(Cfg(), nullptr, true);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Steps(60);
  r.errors.clear();
  const snd_output_profile_state before = r.S();
  const std::uint32_t sn = cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagNeutral;
  struct Bad {
    cmd::ApplySnapshot c;
    const char* what;
  };
  const Bad bad[] = {
      {{0, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HDMI, sn)}, "with a kind"},
      {{77, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, sn)}, "with a profile"},
      {{0, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, cmd::kOutputModeFlagNeutral)}, "without Select"},
      {{0, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, sn | cmd::kOutputModeFlagFreeze)}, "with Freeze"},
      {{0, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, sn | 16u)}, "with flag 16"},
      {{0, 0.5f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, sn)}, "with a weight"},
  };
  for (const Bad& x : bad) {
    const std::size_t errs = r.errors.size();
    r.Raw(x.c);
    r.Step();
    r.sys->Update();
    if (!SameState(r.S(), before)) SND_CHECK_MSG(false, "state changed: Select | Neutral %s", x.what);
    if (r.errors.size() <= errs) SND_CHECK_MSG(false, "no warning: Select | Neutral %s", x.what);
  }
  // Accepted in MANUAL: neutral whatever the device.
  r.Raw(cmd::ApplySnapshot{0, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0, sn)});
  r.Step();
  snd_output_profile_state s = r.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK, 0u);
  SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 0u);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_OFF);
  // Accepted with mode AUTO: the choice is kept, unused until MANUAL.
  r.Raw(cmd::ApplySnapshot{0, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_AUTO, 0, sn)});
  r.Step();
  SND_CHECK_EQ(r.S().mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_MANUAL), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().stage, SND_OUTPUT_STAGE_OFF);
  // A public manual choice replaces it.
  SND_CHECK_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.S().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
}

namespace {

// The start-state commands a replay writes from LiveOutputInputs (S13): device, mode word with Snap, offset.
void FeedStartState(Rig& r, const snd::core::LiveOutputInputs& in) {
  const std::uint32_t d = in.device;
  const cmd::ApplySnapshot c[3] = {
      cmd::ApplySnapshot{d & 0xFFu, 0.0f, 0.0f, cmd::OutputDeviceReserved((d >> 8) & 0xFFu, (d >> 16) & 0xFFu, d >> 24)},
      cmd::ApplySnapshot{in.manualProfile, 0.0f, 0.0f, in.modeWord | (cmd::kOutputModeFlagSnap << 24)},
      cmd::LatencyOffsetCommand(in.playerOffsetSeconds),
  };
  r.RawN(c, 3);
}

snd_output_profile_state Comparable(snd_output_profile_state s) {
  s.change_count = 0;
  s.transition_seconds = 0.0f;
  s.flags &= ~static_cast<std::uint32_t>(SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  return s;
}

// The oracle's request and device for what a replay's start state carries (FINAL §1.5, commands.hpp variant 3: bits
// 8-15 mode, 16-23 manual kind, 24-31 flags; the manual choice only with Select; Neutral only with Select).
P::Request RequestFromStartState(const snd::core::LiveOutputInputs& in) {
  P::Request q;
  q.mode = (in.modeWord >> 8) & 0xFFu;
  const std::uint32_t flags = in.modeWord >> 24;
  if ((flags & cmd::kOutputModeFlagSelect) != 0u) {
    q.manualKind = (in.modeWord >> 16) & 0xFFu;
    q.manualProfile = in.manualProfile;
    q.neutral = (flags & cmd::kOutputModeFlagNeutral) != 0u;
  }
  return q;
}
P::DeviceInput DeviceFromStartState(const snd::core::LiveOutputInputs& in) {
  return P::DeviceInput{in.device & 0xFFu, (in.device >> 8) & 0xFFu, (in.device >> 16) & 0xFFu, in.device >> 24};
}

}  // namespace

// Decision 2: modeWord carries Select whenever a manual choice exists (kind, profile or neutral), in any mode; with
// none it is exactly OutputModeReserved(configMode, 0, 0). Feeding LiveOutputInputs() into a fresh system as
// start-state commands reproduces the state, what later mode / device changes do with it, and the audio.
SND_TEST(IndepOutputProfile, StartStateRoundTripForEveryRequestState) {
  struct Setup {
    const char* what;
    std::uint32_t configMode;
    void (*run)(Rig&);
    bool hasChoice;
  };
  const Setup setups[] = {
      {"AUTO, no choice", SND_OUTPUT_PROFILE_AUTO, [](Rig& r) { (void)r.Dev(SND_DEVICE_KIND_HDMI, 6, 2, 2); }, false},
      {"config MANUAL, no choice", SND_OUTPUT_PROFILE_MANUAL,
       [](Rig& r) { (void)r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2); }, false},
      {"config OFF, no choice", SND_OUTPUT_PROFILE_OFF, [](Rig& r) { (void)r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2); },
       false},
      {"MANUAL by kind", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_SPEAKERS, 3, 2, 2);
         (void)r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0);
       },
       true},
      {"MANUAL by id", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_HDMI, 6, 2, 2);
         (void)r.sys->SelectOutputProfile(0, 52);
       },
       true},
      {"MANUAL by an id not loaded", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_SPEAKERS, 3, 2, 2);
         (void)r.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 99);
       },
       true},
      {"frozen bank row", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_SPEAKERS, 3, 2, 2);
         r.Steps(2);
         (void)r.sys->SelectOutputProfile(0, 0);
         r.Step();
         (void)r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2);
       },
       true},
      {"frozen built-in", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2);
         r.Steps(2);
         (void)r.sys->SelectOutputProfile(0, 0);
         r.Step();
         (void)r.Dev(SND_DEVICE_KIND_HDMI, 6, 2, 2);
       },
       true},
      {"frozen unknown (neutral)", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         r.Step();
         (void)r.sys->SelectOutputProfile(0, 0);
         r.Step();
         (void)r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2);
       },
       true},
      {"frozen in OFF (neutral)", SND_OUTPUT_PROFILE_OFF,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2);
         r.Steps(2);
         (void)r.sys->SelectOutputProfile(0, 0);
       },
       true},
      {"manual kind, then AUTO", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_LINE_OUT, 2, 2, 2);
         (void)r.sys->SelectOutputProfile(SND_DEVICE_KIND_HDMI, 0);
         r.Step();
         (void)r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO);
       },
       true},
      {"manual id, then OFF, offset", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_SURROUND_5, 6);
         (void)r.sys->SelectOutputProfile(0, 51);
         (void)r.sys->SetOutputLatencyOffset(-0.3);
         r.Step();
         (void)r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF);
       },
       true},
  };
  for (const Setup& su : setups) {
    snd_config c = Cfg();
    c.output_profile_mode = su.configMode;
    c.output_profile_transition_ms = 60.0f;
    Scene a(c, false);
    a.r.cap->readInputs = true;
    su.run(a.r);
    a.r.Steps(40);
    const snd::core::LiveOutputInputs in = a.r.cap->inputs;
    const std::uint32_t mode = (in.modeWord >> 8) & 0xFFu;
    const std::uint32_t flags = in.modeWord >> 24;
    SND_CHECK_EQ(in.modeWord & cmd::kSnapshotVariantMask, cmd::kSnapshotVariantOutputMode);
    SND_CHECK_EQ(mode, a.r.S().mode);
    if (su.hasChoice) {
      SND_CHECK_MSG((flags & cmd::kOutputModeFlagSelect) != 0u, "%s: modeWord 0x%08x without Select", su.what, in.modeWord);
    } else {
      SND_CHECK_MSG(in.modeWord == cmd::OutputModeReserved(su.configMode, 0, 0) && in.manualProfile == 0u,
                    "%s: modeWord 0x%08x", su.what, in.modeWord);
    }
    // A fresh system with the recorded config values and the start state.
    snd_config cb = Cfg();
    cb.output_profile_mode = in.configMode;
    cb.max_binaural_voices = in.maxBinauralVoices;
    cb.binaural_quality = in.binauralQuality;
    cb.output_profile_transition_ms = in.transitionMs;
    Scene b(cb, true);
    const snd_output_profile_state bCreate = b.r.S();
    const std::uint32_t bEvents0 = b.r.Events();
    FeedStartState(b.r, in);
    b.r.Step();
    snd_output_profile_state sa = Comparable(a.r.S()), sb = Comparable(b.r.S());
    if (!SameState(sa, sb)) {
      SND_CHECK_MSG(false, "%s: start state differs (mode %u/%u src %u/%u prof %u/%u kind %u/%u stage %u/%u sp %u/%u)", su.what,
                    sa.mode, sb.mode, sa.source, sb.source, sa.profile, sb.profile, sa.device_kind, sb.device_kind,
                    sa.stage, sb.stage, sa.spatial_effective, sb.spatial_effective);
    }
    // STATUS 5 (the three classes): the start state is a switch (short fade, one count) only when the profile it
    // applies differs from the one b applies at create; else at most a restatement (one event when the published
    // state changes, no count, transition_seconds unchanged). Both sides come from the oracle, fed with what b gets:
    // the create-time config and the start-state words.
    {
      const P::Caps caps{b.r.Ch(), b.r.sys->GetBinauralInfo().path};
      P::Request q0;
      q0.mode = in.configMode;
      const P::Resolved w0 = OResolve(q0, P::DeviceInput{}, kFreezeRows, 2, caps);
      const P::Request q1 = RequestFromStartState(in);
      const P::DeviceInput d1 = DeviceFromStartState(in);
      const P::Resolved w1 = OResolve(q1, d1, kFreezeRows, 2, caps);
      const bool startSwitches = !SameApplied(w0, w1);
      const bool startEvent = startSwitches || q1.mode != q0.mode || !SameResolved(w0, w1);
      const snd_output_profile_state s1 = b.r.S();
      CheckStateAgainst(s1, w1, q1.mode, su.what);
      SND_CHECK_MSG(s1.change_count == (startSwitches ? 1u : 0u), "%s: change_count %u after the start state, want %u",
                    su.what, s1.change_count, startSwitches ? 1u : 0u);
      SND_CHECK_MSG(b.r.Events() - bEvents0 == (startEvent ? 1u : 0u), "%s: %u events for the start state, want %u",
                    su.what, b.r.Events() - bEvents0, startEvent ? 1u : 0u);
      if (startSwitches) {
        SND_CHECK(std::fabs(s1.transition_seconds - c.tuning.short_fade_ms / 1000.0f) <= 1e-6f);
      } else {
        SND_CHECK_EQ(s1.transition_seconds, bCreate.transition_seconds);
        SND_CHECK_EQ(s1.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
      }
    }
    // Settle b, then both start the same voices and render the same blocks: identical audio.
    b.r.Steps(39);
    a.r.all.clear();
    b.r.all.clear();
    a.Play();
    b.Play();
    a.r.Steps(30);
    b.r.Steps(30);
    if (!Bits(a.r.all, b.r.all)) SND_CHECK_MSG(false, "%s: audio after the start state differs", su.what);
    // What the stored choice does later is the same too.
    // The later changes switch in a exactly when they switch in b, and a switch takes the same time in both (a Snap
    // left armed in b would give b's first switch the short fade).
    auto both = [&](auto f) {
      const snd_output_profile_state a0 = a.r.S(), b0 = b.r.S();
      const std::uint32_t ea = a.r.Events(), eb = b.r.Events();
      f(a.r);
      f(b.r);
      a.r.Steps(2);
      b.r.Steps(2);
      const snd_output_profile_state a1 = a.r.S(), b1 = b.r.S();
      sa = Comparable(a1);
      sb = Comparable(b1);
      if (!SameState(sa, sb)) SND_CHECK_MSG(false, "%s: states differ after a later change", su.what);
      if (a1.change_count - a0.change_count != b1.change_count - b0.change_count ||
          a.r.Events() - ea != b.r.Events() - eb) {
        SND_CHECK_MSG(false, "%s: a later change: switches %u / %u, events %u / %u", su.what,
                      a1.change_count - a0.change_count, b1.change_count - b0.change_count, a.r.Events() - ea,
                      b.r.Events() - eb);
      }
      if (a1.change_count != a0.change_count && a1.transition_seconds != b1.transition_seconds) {
        SND_CHECK_MSG(false, "%s: a later switch took %g s here and %g s in the replay", su.what,
                      double(a1.transition_seconds), double(b1.transition_seconds));
      }
      if ((a1.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != (b1.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) {
        SND_CHECK_MSG(false, "%s: TRANSITIONING 0x%x here, 0x%x in the replay", su.what, a1.flags, b1.flags);
      }
    };
    both([](Rig& r) { (void)r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_MANUAL); });
    both([](Rig& r) { (void)r.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, 2, 2); });
    both([](Rig& r) { (void)r.Dev(SND_DEVICE_KIND_HEADSET, 2, 2, 2); });
    both([](Rig& r) { (void)r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO); });
    a.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
    b.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
  }
}

// Item 4 of the WP-07 review (ecb8a56): a profile whose snapshot no bank holds is selected and its own transition
// ends; a bank with the snapshot registered later ramps it in. TRANSITIONING is set from the block the ramp starts
// until it ends, transition_seconds stays that of the last switch, no event, no change_count step, and the level
// moves without a step. (Banks that define the same bus id share one bus: indep_core_bank_test N4.)
SND_TEST(IndepOutputProfile, LateSnapshotRampInSetsTransitioning) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  TestBank voices = ProfileBank();
  voices.snapshots.clear();
  r.Load(voices);
  SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0u);
  const P::Candidate rows[] = {Row(1, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, 0, 0, 0.0f, kQuiet, 0.2f)};
  r.sys->SetOutputProfileRowsForTesting(rows, 1);
  r.Steps(4);
  const float l0 = r.out[0];
  SND_REQUIRE(l0 > 0.1f);
  SND_CHECK_EQ(r.Dev(SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
  r.Steps(60);  // the switch's own transition (0.2 s) is over
  const snd_output_profile_state before = r.S();
  SND_CHECK_EQ(before.snapshot, kQuiet);
  SND_CHECK((before.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING) != 0u);
  SND_CHECK_EQ(before.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  SND_CHECK(std::fabs(r.out[0] - l0) <= 1e-6f);  // nothing to ramp yet
  const std::uint32_t events = r.Events();
  // Register a second bank holding Quiet (on the shared bus Sfx).
  TestBank snap;
  snap.buses = ProfileBank().buses;
  snap.snapshots.push_back(TSnapshot{kQuiet, {{0u, 0u, 0u, -12.0f}}});
  r.fs.AddFile("late", snap.Build(HashId("Late")));
  const snd_bank_handle h = r.sys->LoadBankAsync("late");
  r.all.clear();
  std::vector<std::uint32_t> tr;
  std::vector<float> level;
  for (std::uint32_t k = 0; k < 120; ++k) {
    r.Step();
    const snd_output_profile_state s = r.S();
    tr.push_back(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
    level.push_back(r.out[(r.Frames() - 1u) * r.Ch()]);
    SND_CHECK_EQ(s.change_count, before.change_count);
    SND_CHECK_EQ(s.transition_seconds, before.transition_seconds);
  }
  SND_REQUIRE_EQ(r.sys->GetBankState(h), SND_BANK_STATE_LOADED);
  SND_CHECK_EQ(r.Events(), events);
  SND_CHECK_EQ(r.S().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);
  const float lf = l0 * 0.25118864f;
  SND_CHECK(std::fabs(level.back() - lf) <= 2e-3f * l0);
  // Ramp blocks: the first block whose output moved, the first block at the final value.
  std::size_t start = level.size(), done = level.size();
  for (std::size_t k = 0; k < r.T(); ++k) {
    if (std::fabs(r.At(k, 0) - l0) > 1e-6f) {
      start = k / r.Frames();
      break;
    }
  }
  for (std::size_t k = 0; k < level.size(); ++k) {
    if (k > start && std::fabs(level[k] - level.back()) <= 1e-7f) {
      done = k;
      break;
    }
  }
  SND_REQUIRE(start < level.size() && done < level.size());
  snd::test::Note("ramp: blocks %zu..%zu (%zu blocks; 0.2 s = 37.5)", start, done, done - start);
  SND_CHECK(done - start >= 30u);  // the profile's time, not a short fade
  for (std::size_t k = 0; k + 1 < start; ++k) SND_CHECK_MSG(tr[k] == 0u, "TRANSITIONING before the ramp, block %zu", k);
  for (std::size_t k = start; k < done; ++k) SND_CHECK_MSG(tr[k] != 0u, "TRANSITIONING clear during the ramp, block %zu", k);
  for (std::size_t k = done + 2; k < tr.size(); ++k) SND_CHECK_MSG(tr[k] == 0u, "TRANSITIONING after the ramp, block %zu", k);
  // Without a step.
  const float slope = (l0 - lf) / 9600.0f;
  SND_CHECK_MSG(MaxStep(r, 0) <= 4.0f * slope, "max step %g, slope %g", double(MaxStep(r, 0)), double(slope));
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// ============================================================================================
// The counting rule (STATUS.md 5, "設計書の訂正", 07: switch / restatement / update only; types.h change_count,
// transition_seconds "of the last switch", TRANSITIONING "during that switch"). Expectations from the oracle:
//   switch      = the applied profile differs (bank or not, bank id, resolved fields, effective spatial mode):
//                 a transition, TRANSITIONING, change_count + 1, one event, transition_seconds = its T;
//   restatement = same applied profile, but the source, the used device, the selection's flags or the mode differ:
//                 one event, nothing else (no transition, no count, transition_seconds unchanged);
//   nothing     = the published state stays (no event).
// ============================================================================================

namespace {

struct Track {
  // The oracle's view of one system: what it was asked and what it applies.
  P::Request q;
  P::DeviceInput dev;
  const P::Candidate* rows = nullptr;
  std::uint32_t nRows = 0;
  P::Caps caps;
  P::Resolved w;
  std::uint32_t switches = 0, events = 0;
  Track(const Rig& r, std::uint32_t configMode, const P::Candidate* c = nullptr, std::uint32_t n = 0)
      : rows(c), nRows(n), caps{r.Ch(), r.sys->GetBinauralInfo().path} {
    q.mode = configMode;
    w = OResolve(q, dev, rows, nRows, caps);
  }
  struct Step {
    bool switched, event;
  };
  // The next result after the inputs changed to (q2, d2).
  Step Next(const P::Request& q2, const P::DeviceInput& d2) {
    const P::Resolved w2 = OResolve(q2, d2, rows, nRows, caps);
    Step st{!SameApplied(w, w2), false};
    st.event = st.switched || q2.mode != q.mode || !SameResolved(w, w2);
    switches += st.switched ? 1u : 0u;
    events += st.event ? 1u : 0u;
    q = q2;
    dev = d2;
    w = w2;
    return st;
  }
  Step Device(const P::DeviceInput& d2) { return Next(q, d2); }
  Step Mode(std::uint32_t mode) {
    P::Request q2 = q;
    q2.mode = mode;
    return Next(q2, dev);
  }
  Step Manual(std::uint32_t kind, snd::Id profile) {  // SelectOutputProfile(kind, profile) with kind or profile set
    P::Request q2;
    q2.mode = SND_OUTPUT_PROFILE_MANUAL;
    q2.manualKind = kind;
    q2.manualProfile = profile;
    return Next(q2, dev);
  }
  Step FreezeNeutral() {  // SelectOutputProfile(0, 0) while only neutral is active
    P::Request q2;
    q2.mode = SND_OUTPUT_PROFILE_MANUAL;
    q2.neutral = true;
    return Next(q2, dev);
  }
};

// After one block with a change whose class the oracle gave: the state, the count, the events, TRANSITIONING and
// transition_seconds. `t` is the switch's T (checked when it switched); `lastT` is updated.
void CheckClass(const Rig& r, const Track& tr, const Track::Step& st, float t, float* lastT, const char* what) {
  const snd_output_profile_state s = r.S();
  CheckStateAgainst(s, tr.w, tr.q.mode, what);
  const bool transitioning = (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u;
  if (s.change_count != tr.switches || r.Events() != tr.events || transitioning != st.switched) {
    SND_CHECK_MSG(false, "%s: change_count %u (want %u), events %u (want %u), TRANSITIONING %d (want %d)", what,
                  s.change_count, tr.switches, r.Events(), tr.events, int(transitioning), int(st.switched));
  }
  if (st.switched) {
    if (std::fabs(s.transition_seconds - t) > 1e-6f * std::max(1.0f, t)) {
      SND_CHECK_MSG(false, "%s: transition_seconds %g, want %g", what, double(s.transition_seconds), double(t));
    }
  } else if (s.transition_seconds != *lastT) {
    SND_CHECK_MSG(false, "%s: transition_seconds %g changed without a switch (was %g)", what, double(s.transition_seconds),
                  double(*lastT));
  }
  *lastT = s.transition_seconds;
}

// Renders until TRANSITIONING clears (bounded); the count and the events do not move meanwhile.
bool Settle(Rig& r, const Track& tr, const char* what) {
  for (std::uint32_t k = 0; k < 1000u; ++k) {
    const snd_output_profile_state s = r.S();
    if (s.change_count != tr.switches || r.Events() != tr.events) {
      SND_CHECK_MSG(false, "%s: change_count %u / events %u moved while settling (want %u / %u)", what, s.change_count,
                    r.Events(), tr.switches, tr.events);
      return false;
    }
    if ((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u) return true;
    r.Step();
  }
  SND_CHECK_MSG(false, "%s: TRANSITIONING did not clear within 1000 blocks", what);
  return false;
}

// A system with the profile bank, a 3D tone beside the listener and the DC voice on Sfx.
struct ToneRig {
  explicit ToneRig(const snd_config& c, bool replay = false) : r(c, nullptr, replay) {
    if (r.created != SND_OK) return;
    r.Load();
    const snd_listener_desc l{{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {}, 1.0f, 1};
    SND_CHECK_EQ(r.sys->SetListener(0, &l), SND_OK);
    const snd_emitter_handle e = r.sys->CreateEmitter();
    const snd_vec3 p{1.5f, 0, 1}, f{0, 0, 1}, v{};
    SND_CHECK_EQ(r.sys->SetTransform(e, &p, &f, &v), SND_OK);
    SND_CHECK(r.sys->Play(HashId("sine3d"), e, nullptr).value != 0u);
    SND_CHECK(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0u);
  }
  Rig r;
};

}  // namespace

// types.h change_count "since create", TRANSITIONING "during that switch": right after create, in every mode, no
// count, no TRANSITIONING and no event while nothing is reported; a first device input that keeps the applied profile
// (unknown stereo device; any device in OFF) is a restatement (one event, no count, no TRANSITIONING); one that
// changes it (headphones in AUTO / MANUAL without a choice) is one switch.
SND_TEST(IndepOutputProfile, CountingRuleRightAfterCreate) {
  struct First {
    const char* what;
    bool report;
    P::DeviceInput d;
  };
  const First firsts[] = {
      {"no report", false, {}},
      {"unknown stereo device", true, {0, 0, SND_SPEAKER_LAYOUT_STEREO, 2}},
      {"unknown device with only a channel count", true, {0, 0, 0, 2}},
      {"headphones", true, {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2}},
      {"built-in speaker", true, {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2}},
      {"speakers 5.1", true, {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6}},
  };
  for (std::uint32_t mode = 0; mode <= SND_OUTPUT_PROFILE_OFF; ++mode) {
    for (std::uint32_t ch : {2u, 6u}) {
      for (const First& f : firsts) {
        snd_config c = Cfg(ch);
        c.output_profile_mode = mode;
        Rig r(c);
        SND_REQUIRE_EQ(r.created, SND_OK);
        Track tr(r, mode);
        float lastT = r.S().transition_seconds;
        char what[128];
        std::snprintf(what, sizeof what, "mode %u, %u channels, %s", mode, ch, f.what);
        Track::Step st{false, false};
        if (f.report) {
          SND_CHECK_EQ(r.sys->SetOutputDevice(f.d), SND_OK);
          st = tr.Device(f.d);
        }
        r.Step();
        CheckClass(r, tr, st, c.output_profile_transition_ms / 1000.0f, &lastT, what);
        // The classes the specification gives for these inputs (the oracle must agree with them).
        const bool changesApplied = mode != SND_OUTPUT_PROFILE_OFF && f.report &&
                                    (f.d.kind == SND_DEVICE_KIND_HEADPHONES || f.d.kind == SND_DEVICE_KIND_BUILTIN_SPEAKER);
        SND_CHECK_MSG(st.switched == changesApplied, "%s: oracle switch %d", what, int(st.switched));
        SND_CHECK_MSG(st.event == f.report, "%s: oracle event %d", what, int(st.event));
        // Without a switch nothing starts in the following blocks either.
        if (!st.switched) {
          for (std::uint32_t k = 0; k < 4; ++k) {
            r.Step();
            Track::Step none{false, false};
            CheckClass(r, tr, none, 0.0f, &lastT, what);
          }
        } else {
          Settle(r, tr, what);
        }
      }
    }
  }
}

// HANDOFF 07-4 / brief §3 ("a report in OFF changes the device fields only"): in mode OFF a sequence of reports of
// every kind, layout and several channel counts changes the device fields (and with them the surround flags) only:
// change_count stays 0, TRANSITIONING stays clear, one event per report that changes the published device and none for
// a repeated one, and the output is bit-identical to a system that got no report.
SND_TEST(IndepOutputProfile, CountingRuleModeOffReportsChangeDeviceFieldsOnly) {
  for (std::uint32_t ch : {2u, 6u}) {
    snd_config c = Cfg(ch);
    c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
    ToneRig a(c), b(c);  // a gets the reports, b none
    SND_REQUIRE_EQ(a.r.created, SND_OK);
    SND_REQUIRE_EQ(b.r.created, SND_OK);
    Track tr(a.r, SND_OUTPUT_PROFILE_OFF);
    float lastT = a.r.S().transition_seconds;
    const std::uint32_t chans[] = {1u, 2u, 6u, 8u, 0u, 255u, 2u};
    std::uint32_t n = 0;
    for (std::uint32_t kind = 0; kind < 32u; ++kind) {
      for (std::uint32_t layout = 0; layout <= SND_SPEAKER_LAYOUT_OTHER; ++layout) {
        const P::DeviceInput d{kind, (kind * 3u + layout) % 32u, layout, chans[(kind + layout) % 7u]};
        const std::uint32_t repeats = (kind + layout) % 5u == 0u ? 2u : 1u;  // some reports come twice
        for (std::uint32_t k = 0; k < repeats; ++k) {
          SND_CHECK_EQ(a.r.sys->SetOutputDevice(d), SND_OK);
          const Track::Step st = tr.Device(d);
          a.r.Step();
          b.r.Step();
          char what[96];
          std::snprintf(what, sizeof what, "OFF, %u channels, report %u (kind %u layout %u)", ch, n, kind, layout);
          CheckClass(a.r, tr, st, 0.0f, &lastT, what);
          SND_CHECK(!st.switched);
          SND_CHECK_EQ(st.event, k == 0u);  // a repeated report changes nothing
          ++n;
        }
      }
    }
    SND_CHECK_EQ(a.r.S().change_count, 0u);
    SND_CHECK_EQ(a.r.S().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
    SND_CHECK(a.r.Events() > 200u);
    if (!Bits(a.r.all, b.r.all)) SND_CHECK_MSG(false, "OFF, %u channels: the reports changed the output", ch);
  }
}

// STATUS 5: while a manual kind or the neutral choice is held, device changes that leave every resolved field equal do
// not count and start no transition (a restatement when the published device changes, nothing when the used device is
// the same); a device change that changes what is applied (the effective spatial mode falls back on a mono device, and
// comes back) counts once per change and switches without a click. A twin system that gets only the switching changes
// renders bit-identical audio.
SND_TEST(IndepOutputProfile, CountingRuleHeldChoices) {
  snd_config c = Cfg();
  c.output_profile_transition_ms = 100.0f;
  const float T = 0.1f;
  ToneRig a(c), b(c);  // a gets every change, b only those the oracle calls switches
  SND_REQUIRE_EQ(a.r.created, SND_OK);
  SND_REQUIRE_EQ(b.r.created, SND_OK);
  Track tr(a.r, SND_OUTPUT_PROFILE_AUTO);
  float lastT = a.r.S().transition_seconds;
  auto both = [&](auto f) {
    f(a.r);
    f(b.r);
  };
  // Pan on speakers, then the manual headphones choice (binaural): two switches.
  const P::DeviceInput spk{SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2};
  both([&](Rig& r) { SND_CHECK_EQ(r.sys->SetOutputDevice(spk), SND_OK); });
  Track::Step st = tr.Device(spk);
  both([](Rig& r) { r.Step(); });
  CheckClass(a.r, tr, st, T, &lastT, "speakers");
  Settle(a.r, tr, "speakers");
  while (b.r.T() < a.r.T()) b.r.Step();
  a.r.all.clear();
  b.r.all.clear();
  a.r.Steps(20);
  b.r.Steps(20);
  float steady = 0;
  for (std::uint32_t k = 0; k < 2; ++k) steady = std::max(steady, MaxStep(a.r, k));
  both([](Rig& r) { SND_CHECK_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0), SND_OK); });
  st = tr.Manual(SND_DEVICE_KIND_HEADPHONES, 0);
  SND_CHECK(st.switched);
  both([](Rig& r) { r.Step(); });
  CheckClass(a.r, tr, st, T, &lastT, "manual headphones");
  Settle(a.r, tr, "manual headphones");
  while (b.r.T() < a.r.T()) b.r.Step();
  a.r.all.clear();
  b.r.all.clear();
  a.r.Steps(20);
  b.r.Steps(20);
  for (std::uint32_t k = 0; k < 2; ++k) steady = std::max(steady, MaxStep(a.r, k));
  a.r.all.clear();
  b.r.all.clear();
  // Device changes while the manual kind is held.
  struct Change {
    const char* what;
    P::DeviceInput d;
    bool switches, event;  // the class the specification gives
  };
  const Change changes[] = {
      {"other kind, same layout and channels", {SND_DEVICE_KIND_LINE_OUT, 2, SND_SPEAKER_LAYOUT_STEREO, 2}, false, false},
      {"5.1 HDMI device (surround fallback flag)", {SND_DEVICE_KIND_HDMI, 6, SND_SPEAKER_LAYOUT_SURROUND_5, 6}, false, true},
      {"mono device (binaural falls back)", {SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_MONO, 1}, true, true},
      {"stereo layout with one channel (still mono)", {SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_STEREO, 1}, false,
       true},
      {"stereo again (binaural comes back)", {SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_STEREO, 2}, true, true},
      {"another kind again", {SND_DEVICE_KIND_SPDIF, 4, SND_SPEAKER_LAYOUT_STEREO, 2}, false, false},
      {"mono layout with two channels", {SND_DEVICE_KIND_SPDIF, 4, SND_SPEAKER_LAYOUT_MONO, 2}, true, true},
      {"back", {SND_DEVICE_KIND_SPDIF, 4, SND_SPEAKER_LAYOUT_STEREO, 2}, true, true},
  };
  float during = 0;
  for (const Change& ch : changes) {
    SND_CHECK_EQ(a.r.sys->SetOutputDevice(ch.d), SND_OK);
    st = tr.Device(ch.d);
    SND_CHECK_MSG(st.switched == ch.switches && st.event == ch.event, "%s: oracle %d/%d", ch.what, int(st.switched),
                  int(st.event));
    if (st.switched) SND_CHECK_EQ(b.r.sys->SetOutputDevice(ch.d), SND_OK);
    both([](Rig& r) { r.Step(); });
    CheckClass(a.r, tr, st, T, &lastT, ch.what);
    Settle(a.r, tr, ch.what);
    while (b.r.T() < a.r.T()) b.r.Step();
    for (std::uint32_t k = 0; k < 2; ++k) during = std::max(during, MaxStep(a.r, k));
  }
  SND_CHECK_MSG(during <= 2.5f * steady, "max step %g across the fallback switches, %g steady", double(during),
                double(steady));
  if (!Bits(a.r.all, b.r.all)) SND_CHECK_MSG(false, "manual kind: a change that is not a switch changed the output");
  // The neutral choice: an unknown device (built-in neutral: a switch from binaural), then the freeze (neutral).
  a.r.all.clear();
  b.r.all.clear();
  const P::DeviceInput unk{0, 0, SND_SPEAKER_LAYOUT_STEREO, 2};
  both([&](Rig& r) {
    SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
    SND_CHECK_EQ(r.sys->SetOutputDevice(unk), SND_OK);
  });
  {
    P::Request q2;  // both inputs in one block: one selection on the last state of the inputs
    q2.mode = SND_OUTPUT_PROFILE_AUTO;
    st = tr.Next(q2, unk);
  }
  SND_CHECK(st.switched);
  both([](Rig& r) { r.Step(); });
  CheckClass(a.r, tr, st, T, &lastT, "AUTO on an unknown device");
  Settle(a.r, tr, "AUTO on an unknown device");
  while (b.r.T() < a.r.T()) b.r.Step();
  SND_CHECK_EQ(a.r.sys->SelectOutputProfile(0, 0), SND_OK);
  st = tr.FreezeNeutral();
  SND_CHECK(!st.switched && st.event);
  both([](Rig& r) { r.Step(); });
  CheckClass(a.r, tr, st, T, &lastT, "freeze of neutral");
  const P::DeviceInput later[] = {
      {SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2},
      {SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, SND_SPEAKER_LAYOUT_STEREO, 2},
      {SND_DEVICE_KIND_HDMI, 6, SND_SPEAKER_LAYOUT_STEREO, 2},
      {SND_DEVICE_KIND_HEADSET, 2, SND_SPEAKER_LAYOUT_MONO, 1},
      {SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_SURROUND_7, 8},
      {SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_SURROUND_7, 8},
  };
  for (const P::DeviceInput& d : later) {
    SND_CHECK_EQ(a.r.sys->SetOutputDevice(d), SND_OK);
    st = tr.Device(d);
    SND_CHECK(!st.switched);
    both([](Rig& r) { r.Step(); });
    CheckClass(a.r, tr, st, T, &lastT, "neutral held, device change");
    for (std::uint32_t k = 0; k < 3; ++k) {
      both([](Rig& r) { r.Step(); });
      SND_CHECK_EQ(a.r.S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
    }
  }
  SND_CHECK_EQ(a.r.S().change_count, tr.switches);
  if (!Bits(a.r.all, b.r.all)) SND_CHECK_MSG(false, "neutral held: a device change changed the output");
}

// STATUS 5: OFF <-> AUTO <-> MANUAL (without a choice) with the same applied profile is a restatement each time (one
// event, no count, no transition, no sample changed); two mode commands in one block that end where they started
// change nothing. Two bank rows with identical fields and different ids are different profiles: a switch, counted.
SND_TEST(IndepOutputProfile, CountingRuleModeChangesAndIdenticalRows) {
  snd_config c = Cfg();
  c.output_profile_transition_ms = 120.0f;
  const float T = 0.12f;
  ToneRig a(c), b(c);  // b never gets the mode changes
  SND_REQUIRE_EQ(a.r.created, SND_OK);
  SND_REQUIRE_EQ(b.r.created, SND_OK);
  Track tr(a.r, SND_OUTPUT_PROFILE_AUTO);
  float lastT = a.r.S().transition_seconds;
  const P::DeviceInput spk{SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2};
  for (Rig* r : {&a.r, &b.r}) SND_CHECK_EQ(r->sys->SetOutputDevice(spk), SND_OK);
  Track::Step st = tr.Device(spk);
  SND_CHECK(!st.switched && st.event);
  a.r.Step();
  b.r.Step();
  CheckClass(a.r, tr, st, T, &lastT, "speakers");
  a.r.all.clear();
  b.r.all.clear();
  const std::uint32_t modes[] = {SND_OUTPUT_PROFILE_OFF, SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_MANUAL,
                                 SND_OUTPUT_PROFILE_OFF, SND_OUTPUT_PROFILE_MANUAL, SND_OUTPUT_PROFILE_AUTO};
  for (std::uint32_t m : modes) {
    SND_CHECK_EQ(a.r.sys->SetOutputProfileMode(m), SND_OK);
    st = tr.Mode(m);
    SND_CHECK(!st.switched && st.event);
    a.r.Step();
    b.r.Step();
    char what[64];
    std::snprintf(what, sizeof what, "mode -> %u", m);
    CheckClass(a.r, tr, st, T, &lastT, what);
    for (std::uint32_t k = 0; k < 3; ++k) {
      a.r.Step();
      b.r.Step();
      CheckClass(a.r, tr, Track::Step{false, false}, T, &lastT, what);
    }
  }
  // OFF and back to AUTO before the block: the inputs end where they were, nothing is published.
  SND_CHECK_EQ(a.r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
  SND_CHECK_EQ(a.r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  a.r.Step();
  b.r.Step();
  CheckClass(a.r, tr, Track::Step{false, false}, T, &lastT, "OFF and AUTO in one block");
  if (!Bits(a.r.all, b.r.all)) SND_CHECK_MSG(false, "a mode change that is not a switch changed the output");
  // Identical fields, different ids.
  const P::Candidate rows[] = {
      Row(61, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE, SND_OUTPUT_STAGE_OFF, 0.0f, 0,
          0.15f),
      Row(62, K(SND_DEVICE_KIND_LINE_OUT), 1, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE, SND_OUTPUT_STAGE_OFF, 0.0f, 0,
          0.15f),
  };
  SND_CHECK(SameFields(rows[0].fields, rows[1].fields));
  a.r.sys->SetOutputProfileRowsForTesting(rows, 2);
  tr.rows = rows;
  tr.nRows = 2;
  struct Change {
    const char* what;
    P::DeviceInput d;
    bool switches;
  };
  const Change changes[] = {
      {"row 61 (built-in neutral -> bank)", spk, true},
      {"row 62 (same fields, other id)", {SND_DEVICE_KIND_LINE_OUT, 2, SND_SPEAKER_LAYOUT_STEREO, 2}, true},
      {"row 61 again", {SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_STEREO, 2}, true},
      {"row 61, other transport (restatement)", {SND_DEVICE_KIND_SPEAKERS, 5, SND_SPEAKER_LAYOUT_STEREO, 2}, false},
      {"row 62 once more", {SND_DEVICE_KIND_LINE_OUT, 2, SND_SPEAKER_LAYOUT_STEREO, 2}, true},
  };
  for (const Change& ch : changes) {
    SND_CHECK_EQ(a.r.sys->SetOutputDevice(ch.d), SND_OK);
    st = tr.Device(ch.d);
    SND_CHECK_MSG(st.switched == ch.switches && st.event, "%s: oracle %d/%d", ch.what, int(st.switched), int(st.event));
    a.r.Step();
    CheckClass(a.r, tr, st, 0.15f, &lastT, ch.what);
    Settle(a.r, tr, ch.what);
  }
  SND_CHECK_EQ(a.r.S().change_count, 4u);
  a.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
}

// types.h: transition_seconds is "of the last switch": a restatement keeps it even when the T a switch would take now
// is different (here: the snapshot's action transition changed in between; values exact in frames at 48 kHz), and a
// restatement in the middle of a running transition neither ends nor extends it (TRANSITIONING block by block and the
// audio equal a twin system that got no restatement).
SND_TEST(IndepOutputProfile, CountingRuleTransitionSecondsIsOfTheLastSwitch) {
  {
    snd_config c = Cfg();
    Rig r(c);
    SND_REQUIRE_EQ(r.created, SND_OK);
    r.Load();
    const P::Candidate rows[] = {Row(71, K(SND_DEVICE_KIND_SPEAKERS), 0, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE,
                                     SND_OUTPUT_STAGE_OFF, 0.0f, kLoud, -1.0f)};
    r.sys->SetOutputProfileRowsForTesting(rows, 1);
    Track tr(r, SND_OUTPUT_PROFILE_AUTO, rows, 1);
    float lastT = r.S().transition_seconds;
    SND_REQUIRE_EQ(r.sys->SetSnapshotActionTransition(kLoud, 0.375f), SND_OK);
    const P::DeviceInput d1{SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_STEREO, 2};
    SND_CHECK_EQ(r.sys->SetOutputDevice(d1), SND_OK);
    Track::Step st = tr.Device(d1);
    SND_CHECK(st.switched);
    r.Step();
    CheckClass(r, tr, st, 0.375f, &lastT, "row 71 (action transition 0.375 s)");
    Settle(r, tr, "row 71");
    SND_REQUIRE_EQ(r.sys->SetSnapshotActionTransition(kLoud, 0.5f), SND_OK);
    const P::DeviceInput d2{SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_SURROUND_5, 6};
    SND_CHECK_EQ(r.sys->SetOutputDevice(d2), SND_OK);
    st = tr.Device(d2);
    SND_CHECK(!st.switched && st.event);
    r.Step();
    CheckClass(r, tr, st, 0.0f, &lastT, "restatement after the action transition changed");
    SND_CHECK_EQ(r.S().transition_seconds, 0.375f);
    SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
    st = tr.Mode(SND_OUTPUT_PROFILE_OFF);
    SND_CHECK(st.switched);
    r.Step();
    CheckClass(r, tr, st, c.output_profile_transition_ms / 1000.0f, &lastT, "OFF (config T)");
    Settle(r, tr, "OFF");
    SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
    st = tr.Mode(SND_OUTPUT_PROFILE_AUTO);
    SND_CHECK(st.switched);
    r.Step();
    CheckClass(r, tr, st, 0.5f, &lastT, "row 71 again (action transition now 0.5 s)");
    r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
  }
  {
    snd_config c = Cfg();
    c.output_profile_transition_ms = 200.0f;
    ToneRig a(c), b(c);  // a gets a restatement in the middle of the transition, b does not
    SND_REQUIRE_EQ(a.r.created, SND_OK);
    SND_REQUIRE_EQ(b.r.created, SND_OK);
    const P::DeviceInput hp{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2};
    const P::DeviceInput hp2{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2};
    for (Rig* r : {&a.r, &b.r}) {
      r->Steps(4);
      SND_CHECK_EQ(r->sys->SetOutputDevice(hp), SND_OK);
      r->all.clear();
    }
    std::uint32_t setA = 0, setB = 0, differ = 0;
    for (std::uint32_t k = 0; k < 80; ++k) {
      if (k == 5) SND_CHECK_EQ(a.r.sys->SetOutputDevice(hp2), SND_OK);
      if (k == 9) SND_CHECK_EQ(a.r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_MANUAL), SND_OK);
      a.r.Step();
      b.r.Step();
      const snd_output_profile_state sa = a.r.S(), sb = b.r.S();
      const bool ta = (sa.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u;
      const bool tb = (sb.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u;
      setA += ta ? 1u : 0u;
      setB += tb ? 1u : 0u;
      differ += ta != tb || sa.change_count != sb.change_count || sa.transition_seconds != sb.transition_seconds ? 1u : 0u;
    }
    SND_CHECK_EQ(differ, 0u);
    SND_CHECK_EQ(setA, setB);
    SND_CHECK(setB >= 30u && setB <= 45u);  // 0.2 s = 37.5 blocks of 256 frames
    SND_CHECK_EQ(a.r.S().change_count, 1u);
    SND_CHECK_EQ(a.r.Events(), b.r.Events() + 2u);  // the two restatements
    if (!Bits(a.r.all, b.r.all)) SND_CHECK_MSG(false, "a restatement during a transition changed the output");
  }
}

// STATUS 5 (snapOnce) and commands.hpp kOutputModeFlagSnap ("the switch decided in this block uses the minimum
// transition"): a replay's start state that causes no switch (it applies what create applies) must not leave the
// short fade armed; the first real switch of the replay takes its own T (here the config's 200 ms) exactly as in the
// recorded run. The recording uses core's public recording interface (LiveTap arenas from the start block on, the
// start state from LiveOutputInputs), the replay feeds the start state then the recorded arenas, and the two agree
// on the state at every block (change_count relative to the start; transition_seconds once a switch was replayed).
SND_TEST(IndepOutputProfile, CountingRuleReplayStartStateDoesNotArmTheShortFade) {
  struct Setup {
    const char* what;
    std::uint32_t configMode;
    void (*run)(Rig&);
  };
  const Setup setups[] = {
      {"AUTO, unknown stereo device", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) { (void)r.Dev(0, 0, SND_SPEAKER_LAYOUT_STEREO, 2); }},
      {"config OFF, headphones", SND_OUTPUT_PROFILE_OFF,
       [](Rig& r) { (void)r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2); }},
      {"config OFF, nothing reported", SND_OUTPUT_PROFILE_OFF, [](Rig&) {}},
      {"config AUTO, nothing reported", SND_OUTPUT_PROFILE_AUTO, [](Rig&) {}},
      {"neutral freeze", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(0, 0, SND_SPEAKER_LAYOUT_STEREO, 2);
         r.Step();
         (void)r.sys->SelectOutputProfile(0, 0);
       }},
      {"manual kind with a neutral built-in", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) {
         (void)r.Dev(SND_DEVICE_KIND_SPEAKERS, 3, SND_SPEAKER_LAYOUT_STEREO, 2);
         (void)r.sys->SelectOutputProfile(SND_DEVICE_KIND_LINE_OUT, 0);
       }},
      {"headphones (the start state switches)", SND_OUTPUT_PROFILE_AUTO,
       [](Rig& r) { (void)r.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2); }},
  };
  constexpr std::uint32_t kSpan = 70;
  for (const Setup& su : setups) {
    snd_config c = Cfg();
    c.output_profile_mode = su.configMode;
    c.output_profile_transition_ms = 200.0f;
    const float T = 0.2f, shortFade = c.tuning.short_fade_ms / 1000.0f;
    // The recorded run.
    Rig a(c, nullptr, true);
    SND_REQUIRE_EQ(a.created, SND_OK);
    a.cap->readInputs = true;
    su.run(a);
    a.Steps(60);
    if ((a.S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u) {
      SND_CHECK_MSG(false, "%s: still transitioning at the start of the recording", su.what);
      continue;
    }
    const snd::core::LiveOutputInputs in = a.cap->inputs;
    const snd_output_profile_state aStart = a.S();
    a.cap->readInputs = false;
    a.cap->record = true;
    std::vector<snd_output_profile_state> sa;
    std::vector<snd::BlockIndex> blocksA;
    for (std::uint32_t j = 1; j <= kSpan; ++j) {
      if (j == 2) {  // the first real switch: AUTO on a built-in speaker (COMPACT stage) in every setup
        SND_CHECK_EQ(a.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
        SND_CHECK_EQ(a.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 1, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
      }
      if (j == 25) SND_CHECK_EQ(a.Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, 4, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
      if (j == 50) SND_CHECK_EQ(a.Dev(SND_DEVICE_KIND_HEADPHONES, 2, SND_SPEAKER_LAYOUT_STEREO, 2), SND_OK);
      a.Step();
      sa.push_back(a.S());
      blocksA.push_back(a.cap->lastBlock);
    }
    SND_CHECK(!a.cap->fallbackSeen);
    SND_CHECK(a.cap->arenas >= 3u);
    // The replay: fresh system with the recorded config values, the start state at its first block, then the arenas.
    snd_config cb = Cfg();
    cb.output_profile_mode = in.configMode;
    cb.max_binaural_voices = in.maxBinauralVoices;
    cb.binaural_quality = in.binauralQuality;
    cb.output_profile_transition_ms = in.transitionMs;
    Rig b(cb, nullptr, true);
    SND_REQUIRE_EQ(b.created, SND_OK);
    const snd_output_profile_state bCreate = b.S();
    FeedStartState(b, in);
    b.Step();
    const snd::BlockIndex b0 = b.cap->lastBlock;
    // Remap the recorded arenas: A's block of step j -> B's block of step j (b0 + j).
    const std::unique_ptr<Capture> rec = std::make_unique<Capture>();
    std::memcpy(static_cast<void*>(rec.get()), static_cast<const void*>(a.cap.get()), sizeof(Capture));
    for (std::uint32_t i = 0; i < rec->arenas; ++i) {
      bool mapped = false;
      for (std::uint32_t j = 1; j <= kSpan; ++j) {
        if (rec->arena[i].block == blocksA[j - 1u]) {
          rec->arena[i].block = b0 + j;
          mapped = true;
        }
      }
      SND_CHECK_MSG(mapped, "%s: recorded arena %u (block %llu) outside the span", su.what, i,
                    static_cast<unsigned long long>(rec->arena[i].block));
    }
    b.cap->replayFrom = rec.get();
    b.cap->replayNext = 0;
    // The start state: equal to the recorded state; a switch exactly when the oracle says it applies something else
    // than create (only the last setup).
    const snd_output_profile_state s0 = b.S();
    if (!SameState(Comparable(s0), Comparable(aStart))) SND_CHECK_MSG(false, "%s: start state differs", su.what);
    {
      const P::Caps caps{b.Ch(), b.sys->GetBinauralInfo().path};
      P::Request q0;
      q0.mode = in.configMode;
      const bool switches = !SameApplied(OResolve(q0, P::DeviceInput{}, nullptr, 0, caps),
                                         OResolve(RequestFromStartState(in), DeviceFromStartState(in), nullptr, 0, caps));
      SND_CHECK_EQ(switches, &su == &setups[6]);
      SND_CHECK_EQ(s0.change_count, switches ? 1u : 0u);
      if (switches) {
        SND_CHECK(std::fabs(s0.transition_seconds - shortFade) <= 1e-6f);
      } else {
        SND_CHECK_EQ(s0.transition_seconds, bCreate.transition_seconds);
        SND_CHECK_EQ(s0.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
      }
    }
    bool switchedYet = false;
    std::uint32_t bad = 0;
    for (std::uint32_t j = 1; j <= kSpan; ++j) {
      b.Step();
      SND_CHECK_EQ(b.cap->lastBlock, b0 + j);
      const snd_output_profile_state x = sa[j - 1u], y = b.S();
      const std::uint32_t dx = x.change_count - aStart.change_count, dy = y.change_count - s0.change_count;
      switchedYet = switchedYet || dx != 0u;
      const bool ok = SameState(Comparable(x), Comparable(y)) && dx == dy &&
                      (x.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == (y.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) &&
                      (!switchedYet || x.transition_seconds == y.transition_seconds);
      if (!ok && bad++ < 3u) {
        SND_CHECK_MSG(false, "%s: block %u: recorded count +%u T %g flags 0x%x, replay count +%u T %g flags 0x%x",
                      su.what, j, dx, double(x.transition_seconds), x.flags, dy, double(y.transition_seconds), y.flags);
      }
      if (j == 2u) {
        // The first real switch takes the config's T in the replay too (not the short fade).
        SND_CHECK_EQ(dy, 1u);
        if (std::fabs(y.transition_seconds - T) > 1e-6f) {
          SND_CHECK_MSG(false, "%s: the first switch of the replay took %g s, want %g s", su.what,
                        double(y.transition_seconds), double(T));
        }
      }
    }
    SND_CHECK_EQ(bad, 0u);
    SND_CHECK(b.cap->replayNext == rec->arenas);
  }
}

// D-231 (the latency policy and offset change reported timings only, never the sound) with brief §5 (the stage amount
// ramps only towards a new target): a switch whose new profile keeps the output-stage preset and amount, pan and no
// snapshot, and changes only the latency policy and offset, changes no output sample. Twin systems, one of which gets
// the switch (a bank row replacing the built-in of the same device), render bit-identically through the whole
// transition and after it.
SND_TEST(IndepOutputProfile, SwitchKeepingTheStageChangesNoSample) {
  struct Case {
    const char* what;
    P::DeviceInput d;
    std::uint32_t stage;
  };
  const Case cases[] = {
      {"built-in speaker (COMPACT)", {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO, 2},
       SND_OUTPUT_STAGE_COMPACT_SPEAKER},
      {"HDMI TV (TELEVISION)", {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2},
       SND_OUTPUT_STAGE_TELEVISION},
  };
  for (const Case& k : cases) {
    snd_config c = Cfg();
    c.output_profile_transition_ms = 300.0f;
    ToneRig a(c), b(c);  // a gets the switch, b does not
    SND_REQUIRE_EQ(a.r.created, SND_OK);
    SND_REQUIRE_EQ(b.r.created, SND_OK);
    for (Rig* r : {&a.r, &b.r}) {
      SND_CHECK_EQ(r->sys->SetOutputDevice(k.d), SND_OK);
      r->Steps(80);  // the built-in's own transition is over
      r->all.clear();
    }
    const snd_output_profile_state before = a.r.S();
    SND_CHECK_EQ(before.stage, k.stage);
    SND_CHECK_EQ(before.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
    SND_CHECK_EQ(before.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
    // A bank row for this device with the same stage at amount 1, pan, no snapshot; another latency policy.
    P::Candidate row = Row(81, K(k.d.kind), 0, SND_SPATIAL_MODE_PAN, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, k.stage, 0.125f);
    row.fields.stageAmount = 1.0f;
    a.r.sys->SetOutputProfileRowsForTesting(&row, 1);
    SND_CHECK_EQ(a.r.sys->SetOutputDevice(k.d), SND_OK);  // the same device again: the selection runs
    a.r.Step();
    b.r.Step();
    const snd_output_profile_state s = a.r.S();
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
    SND_CHECK_EQ(s.profile, 81u);
    SND_CHECK_EQ(s.stage, k.stage);
    SND_CHECK_EQ(s.stage_amount, 1.0f);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
    SND_CHECK_EQ(s.change_count, before.change_count + 1u);  // it is a switch (another profile is applied)
    SND_CHECK((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u);
    a.r.Steps(80);
    b.r.Steps(80);
    SND_CHECK_EQ(a.r.S().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
    if (!Bits(a.r.all, b.r.all)) {
      std::size_t first = 0;
      float worst = 0.0f;
      for (std::size_t i = 0; i < a.r.all.size() && i < b.r.all.size(); ++i) {
        const float dd = std::fabs(a.r.all[i] - b.r.all[i]);
        if (dd > 0.0f && worst == 0.0f) first = i / a.r.Ch();
        worst = std::max(worst, dd);
      }
      SND_CHECK_MSG(false, "%s: the switch changed the output from frame %zu (max |diff| %g)", k.what, first,
                    double(worst));
    }
    a.r.sys->SetOutputProfileRowsForTesting(nullptr, 0);
  }
}
