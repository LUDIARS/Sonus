// Output profiles: the pure selection (snd/core/output_profile.hpp). No core state; used by core on
// the audio thread and by the authoring tool. Allocation-free, no global state.
#include <bit>
#include <cmath>
#include <cstdint>

#include "snd/core/output_profile.hpp"

namespace snd::core::profile {

namespace {

bool Bit(std::uint32_t mask, std::uint32_t n) noexcept { return n < kMaskBits && ((mask >> n) & 1u) != 0u; }

std::uint32_t Specificity(const Candidate& c) noexcept {
  return (c.transportMask != 0u ? 2u : 0u) + (c.layoutMask != 0u ? 1u : 0u);
}

float Finite(float v, float fallback) noexcept { return std::isfinite(v) ? v : fallback; }

// The selection runs on the audio thread with FTZ/DAZ on, where a subnormal compares equal to 0. The
// helpers below give the result a comparison has without DAZ, so the resolved fields do not depend on
// the thread's floating-point mode: a subnormal is placed by its sign (it lies strictly between
// -FLT_MIN and +FLT_MIN); the bounds are 0 or normal.
// The milliseconds -> seconds division of the row reader (ForEachOutputProfileRow, output_profile_bank.cpp)
// is outside these helpers. Core selects only inside System::RenderBlock (UpdateOutputProfile; at create
// no row exists, so nothing is divided), which sets FTZ/DAZ itself on whatever thread renders (audio
// thread, device callback, the tool's hosts, compose): the seconds are computed in the render's mode, so a
// subnormal quotient is flushed exactly where the CPU flushes. On a CPU without denormal control
// platform::SetFlushDenormals changes nothing and the quotient stays subnormal (the same in the tool once
// its candidate reader holds ScopedFlushDenormals).
bool Subnormal(std::uint32_t b) noexcept { return (b & 0x7F800000u) == 0u && (b & 0x007FFFFFu) != 0u; }

// v clamped to [lo, hi]; e.g. a negative subnormal stageAmount becomes +0 (lo), as without DAZ.
float Clamp(float v, float lo, float hi) noexcept {
  const std::uint32_t b = std::bit_cast<std::uint32_t>(v);
  if (Subnormal(b)) {
    if ((b & 0x80000000u) != 0u) return !(lo < 0.0f) ? lo : (hi < 0.0f ? hi : v);
    return lo > 0.0f ? lo : (!(hi > 0.0f) ? hi : v);
  }
  return v < lo ? lo : (v > hi ? hi : v);
}

// v < 0 as without DAZ: true for every sign-set nonzero value (-0 is not below 0).
bool BelowZero(float v) noexcept { return std::bit_cast<std::uint32_t>(v) > 0x80000000u; }

bool IsSurroundLayout(std::uint32_t layout) noexcept {
  return layout == SND_SPEAKER_LAYOUT_QUAD || layout == SND_SPEAKER_LAYOUT_SURROUND_5 ||
         layout == SND_SPEAKER_LAYOUT_SURROUND_7;
}

}  // namespace

Fields NeutralFields() noexcept {
  Fields f;
  f.snapshot = 0;
  f.spatial = SND_SPATIAL_MODE_PAN;
  f.latency = SND_LATENCY_POLICY_DEVICE;
  f.stage = SND_OUTPUT_STAGE_OFF;
  f.latencyOffsetSeconds = 0.0f;
  f.stageAmount = 1.0f;
  f.transitionSeconds = -1.0f;
  return f;
}

Fields BuiltinFor(const DeviceInput& d) noexcept {
  Fields f = NeutralFields();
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
    default:  // the form is not stated (BLUETOOTH, EXTERNAL_DAC, UNKNOWN, ...) or needs nothing: neutral
      break;
  }
  return f;
}

bool Matches(const Candidate& c, const DeviceInput& d) noexcept {
  return Bit(c.kindMask, d.kind) && (c.transportMask == 0u || Bit(c.transportMask, d.transport)) &&
         (c.layoutMask == 0u || Bit(c.layoutMask, d.layout));
}

bool Precedes(const Candidate& a, const Candidate& b) noexcept {
  const std::uint32_t sa = Specificity(a), sb = Specificity(b);
  if (sa != sb) return sa > sb;
  if (a.priority != b.priority) return a.priority > b.priority;
  if (a.bankSerial != b.bankSerial) return a.bankSerial > b.bankSerial;
  return a.row < b.row;
}

DeviceInput UsedDevice(const Request& r, const DeviceInput& actual) noexcept {
  if (r.live) return r.liveDevice;
  if (r.mode == SND_OUTPUT_PROFILE_MANUAL && r.manualKind != 0u) {
    return DeviceInput{r.manualKind, SND_DEVICE_TRANSPORT_UNKNOWN, actual.layout, actual.channels};
  }
  return actual;
}

Fields ResolveFields(const Fields& row, const DeviceInput& d) noexcept {
  const Fields b = BuiltinFor(d);
  Fields f = row;  // the snapshot never inherits
  if (f.spatial == SND_SPATIAL_MODE_INHERIT || f.spatial > SND_SPATIAL_MODE_BINAURAL) f.spatial = b.spatial;
  if (f.latency == SND_LATENCY_POLICY_INHERIT || f.latency > SND_LATENCY_POLICY_OFFSET_ONLY) f.latency = b.latency;
  if (f.stage == SND_OUTPUT_STAGE_INHERIT || f.stage > SND_OUTPUT_STAGE_TELEVISION) f.stage = b.stage;
  f.latencyOffsetSeconds = Clamp(Finite(f.latencyOffsetSeconds, 0.0f), -1.0f, 1.0f);
  f.stageAmount = Clamp(Finite(f.stageAmount, 1.0f), 0.0f, 1.0f);
  const float t = Finite(f.transitionSeconds, -1.0f);
  f.transitionSeconds = BelowZero(t) ? -1.0f : (t > 10.0f ? 10.0f : t);
  return f;
}

Selector::Selector(const Request& r, const DeviceInput& actual) noexcept
    : request_(r), used_(UsedDevice(r, actual)) {
  if (r.live) {
    wanted_ = r.liveProfile;
  } else if (r.mode == SND_OUTPUT_PROFILE_MANUAL) {
    wanted_ = r.manualProfile;
  }
}

void Selector::Offer(const Candidate& c) noexcept {
  if (wanted_ != 0u && c.id == wanted_ && (!haveWanted_ || Precedes(c, wantedBest_))) {
    wantedBest_ = c;
    haveWanted_ = true;
  }
  if (Matches(c, used_) && (!haveMatch_ || Precedes(c, matchBest_))) {
    matchBest_ = c;
    haveMatch_ = true;
  }
}

Resolved Selector::Finish(const Caps& caps) const noexcept {
  Resolved r;
  r.used = used_;
  if (request_.live) r.flags |= SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE;
  if (IsSurroundLayout(used_.layout)) {
    const std::uint32_t ch = caps.renderChannels;
    r.flags |= (ch == 4u || ch == 6u || ch == 8u) ? SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE
                                                  : SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK;
  }
  if (request_.mode == SND_OUTPUT_PROFILE_OFF && !request_.live) {
    r.source = SND_OUTPUT_PROFILE_SOURCE_NONE;
    r.fields = NeutralFields();
  } else if (request_.mode == SND_OUTPUT_PROFILE_MANUAL && request_.neutral && !request_.live) {
    r.source = SND_OUTPUT_PROFILE_SOURCE_BUILTIN;  // the neutral manual choice (a frozen neutral)
    r.fields = NeutralFields();
  } else {
    const Candidate* winner = nullptr;
    if (wanted_ != 0u) {
      if (haveWanted_) {
        winner = &wantedBest_;
      } else {
        r.flags |= SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND;
      }
    }
    if (winner == nullptr && haveMatch_) winner = &matchBest_;
    if (winner != nullptr) {
      r.source = SND_OUTPUT_PROFILE_SOURCE_BANK;
      r.profile = winner->id;
      r.fields = ResolveFields(winner->fields, used_);
    } else {
      r.source = SND_OUTPUT_PROFILE_SOURCE_BUILTIN;
      r.fields = BuiltinFor(used_);
    }
  }
  r.spatialEffective = SND_SPATIAL_MODE_PAN;
  if (r.fields.spatial == SND_SPATIAL_MODE_BINAURAL) {
    if (caps.binauralPath != SND_BINAURAL_PATH_NONE && used_.channels != 1u &&
        used_.layout != SND_SPEAKER_LAYOUT_MONO) {
      r.spatialEffective = SND_SPATIAL_MODE_BINAURAL;
    } else {
      r.flags |= SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK;
    }
  }
  return r;
}

Resolved Resolve(const Request& r, const DeviceInput& actual, const Candidate* c, std::uint32_t n,
                 const Caps& caps) noexcept {
  Selector s(r, actual);
  for (std::uint32_t i = 0; c != nullptr && i < n; ++i) s.Offer(c[i]);
  return s.Finish(caps);
}

}  // namespace snd::core::profile
