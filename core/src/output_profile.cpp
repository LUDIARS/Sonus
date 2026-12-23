// Output profiles at run time (output_profile.hpp; WP-07 §2-§4, §6; D-227..D-231).
#include "output_profile.hpp"

#include <bit>
#include <cmath>
#include <thread>

#include "binaural_host.hpp"
#include "core_impl.hpp"
#include "output_stage.hpp"
#include "snd/base/atomic.hpp"

namespace snd::core {

namespace {

constexpr std::uint32_t kNoSnap = 0xFFFFFFFFu;
constexpr std::uint32_t kOutputDeviceOverride = static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice);

bool SameDevice(const profile::DeviceInput& a, const profile::DeviceInput& b) noexcept {
  return a.kind == b.kind && a.transport == b.transport && a.layout == b.layout && a.channels == b.channels;
}
// Same value: equal bits, or both zero (+0 and -0 are one value). Integer-only, so a thread with DAZ on
// decides the same as any other thread and subnormals still compare exactly.
bool SameValue(float a, float b) noexcept {
  const std::uint32_t x = std::bit_cast<std::uint32_t>(a), y = std::bit_cast<std::uint32_t>(b);
  return x == y || ((x | y) & 0x7FFFFFFFu) == 0u;
}
bool SameFields(const profile::Fields& a, const profile::Fields& b) noexcept {
  return a.snapshot == b.snapshot && a.spatial == b.spatial && a.latency == b.latency && a.stage == b.stage &&
         SameValue(a.latencyOffsetSeconds, b.latencyOffsetSeconds) && SameValue(a.stageAmount, b.stageAmount) &&
         SameValue(a.transitionSeconds, b.transitionSeconds);
}
// The applied profile: what reaches the sound (bank or not, bank id, resolved fields, effective
// spatial mode). A change of it is a switch: ramps, TRANSITIONING, change_count + 1, one event.
bool SameSelection(const profile::Resolved& a, const profile::Resolved& b) noexcept {
  return (a.source == SND_OUTPUT_PROFILE_SOURCE_BANK) == (b.source == SND_OUTPUT_PROFILE_SOURCE_BANK) &&
         a.profile == b.profile && SameFields(a.fields, b.fields) && a.spatialEffective == b.spatialEffective;
}
// Everything the selection publishes besides the applied profile: source (NONE / BUILTIN), the
// device used and the selection's flags.
bool SameResolved(const profile::Resolved& a, const profile::Resolved& b) noexcept {
  return SameSelection(a, b) && a.source == b.source && SameDevice(a.used, b.used) && a.flags == b.flags;
}

profile::DeviceInput UnpackDevice(std::uint32_t v) noexcept {
  return profile::DeviceInput{v & 0xFFu, (v >> 8) & 0xFFu, (v >> 16) & 0xFFu, (v >> 24) & 0xFFu};
}
bool ValidDevice(const profile::DeviceInput& d) noexcept {
  return d.kind < profile::kMaskBits && d.transport < profile::kMaskBits && d.layout <= SND_SPEAKER_LAYOUT_OTHER &&
         d.channels <= 0xFFu;
}

// The double of a float, from its bits: a float subnormal (a normal double) is converted exactly
// whatever the thread's DAZ (with DAZ on, the CPU's float -> double conversion reads it as 0).
double FloatToDoubleExact(float f) noexcept {
  const std::uint32_t b = std::bit_cast<std::uint32_t>(f);
  if ((b & 0x7F800000u) != 0u || (b & 0x007FFFFFu) == 0u) return static_cast<double>(f);  // not subnormal
  const double m = static_cast<double>(b & 0x007FFFFFu) * 0x1p-149;  // exact: integer times a power of 2
  return (b & 0x80000000u) != 0u ? -m : m;
}

// Latency offset of the status: DEVICE -> player; DEVICE_PLUS_OFFSET / OFFSET_ONLY -> profile + player,
// the sum as computed without FTZ/DAZ. It runs on the audio thread (FTZ/DAZ on), and the optimiser may
// turn "DEVICE ? player : profile + player" into one addition ((DEVICE ? -0.0 : profile) + player;
// clang 18 at -O1 and above does), which with DAZ on reads a subnormal player as 0. So a player offset
// that is +-0 or subnormal never goes through floating-point arithmetic: its result is chosen on the
// bits. For a normal player the addition does not depend on FTZ/DAZ: the profile (read from its bits) is +-0 or a float value
// (|x| >= 2^-149), so no input is subnormal, and the exact sum is 0, the player itself (profile +-0, a normal double) or at
// least 2^-202 in magnitude (never a subnormal result: x and a player with |p| >= 2^-150 are both multiples of 2^-202; a
// smaller player leaves |x + p| > 2^-150); there, folding the branch into the addition gives the same bits.
double EffectiveOffset(const profile::Resolved& r, double player) noexcept {
  const bool device = r.fields.latency == SND_LATENCY_POLICY_DEVICE;
  const std::uint64_t pb = std::bit_cast<std::uint64_t>(player);
  if ((pb & 0x7FF0000000000000ull) == 0u) {  // player +-0 or subnormal
    const std::uint32_t fb = std::bit_cast<std::uint32_t>(r.fields.latencyOffsetSeconds);
    if (device || (fb & 0x7FFFFFFFu) != 0u) {
      // DEVICE: the player's bits. A nonzero profile x: x + tiny rounds to x exactly (x is a float
      // value, so a subnormal is far below half an ulp of x), and x + +-0 = x.
      return device ? player : FloatToDoubleExact(r.fields.latencyOffsetSeconds);
    }
    // A profile +-0: a nonzero player is the sum; two zeros sum to -0 only when both are -0.
    const std::uint64_t zb = (fb & 0x80000000u) != 0u ? 0x8000000000000000ull : 0u;
    return std::bit_cast<double>((pb << 1) != 0u ? pb : (pb & zb));
  }
  return device ? player : FloatToDoubleExact(r.fields.latencyOffsetSeconds) + player;
}

// Seqlock write of the status (audio thread, or the creating thread before any audio thread runs).
void PublishStatus(Impl& im) noexcept {
  OutputProfilePriv& p = im.prof;
  snd_output_profile_state s{};
  s.struct_size = static_cast<std::uint32_t>(sizeof(snd_output_profile_state));
  s.mode = p.request.mode;
  s.source = p.active.source;
  s.profile = p.active.profile;
  s.device_kind = p.active.used.kind;
  s.device_transport = p.active.used.transport;
  s.device_layout = p.active.used.layout;
  s.device_channels = p.active.used.channels;
  s.render_channels = im.cfg.outChannels;
  s.snapshot = p.active.fields.snapshot;
  s.spatial_requested = p.active.fields.spatial;
  s.spatial_effective = p.active.spatialEffective;
  s.latency_policy = p.active.fields.latency;
  s.stage = p.active.fields.stage;
  s.stage_amount = p.active.fields.stageAmount;
  s.transition_seconds = p.transitionSeconds;
  s.flags = p.flags;
  s.change_count = p.changeCount;
  s.device_latency_seconds = 0.0;  // sampled by the reader
  s.latency_offset_seconds = p.offsetSeconds;
  s.timing_latency_seconds = 0.0;  // computed by the reader
  const std::uint32_t q = p.status.seq.load(std::memory_order_relaxed);
  p.status.seq.store(q + 1u, std::memory_order_relaxed);
  base::AtomicCopyIn(&p.status.s, &s, sizeof(s));  // release stores: a reader seeing one sees the odd seq
  p.status.seq.store(q + 2u, std::memory_order_release);
}

// One consistent copy of the status, at most `tries` attempts.
bool ReadStatus(const OutputProfilePriv& p, snd_output_profile_state* out, std::uint32_t tries) noexcept {
  for (std::uint32_t i = 0; i < tries; ++i) {
    const std::uint32_t s1 = p.status.seq.load(std::memory_order_acquire);
    if ((s1 & 1u) == 0u) {
      base::AtomicCopyOut(out, &p.status.s, sizeof(*out));  // acquire loads: the seq below is read after them
      if (p.status.seq.load(std::memory_order_acquire) == s1) return true;
    }
    if (i >= 64u) std::this_thread::yield();
  }
  return false;
}

std::uint32_t SnapSlotOf(const Impl& im, Id snapshot) noexcept {
  if (snapshot == 0u) return kNoSnap;
  const std::uint32_t slot = im.snapMap.Find(snapshot);
  if (slot == IdMap::kNotFound || slot >= im.cfg.snapCap) return kNoSnap;
  return base::rows::DenseOf(im.tables.Snapshot.rows, slot) == kNoSlot ? kNoSnap : slot;
}

// Transition length (WP-07 §4.1) in frames; *seconds = the length used.
std::uint32_t TransitionFrames(Impl& im, const profile::Fields& f, std::uint32_t snapSlot, float* seconds) noexcept {
  const OutputProfilePriv& p = im.prof;
  const double rate = static_cast<double>(im.cfg.sampleRate);
  const double minimum = static_cast<double>(im.cfg.shortFadeFrames) / rate;
  double t;
  if (p.snapOnce != 0u) {
    t = minimum;  // a replay restoring its start state (S13)
  } else {
    if (f.transitionSeconds >= 0.0f) {
      t = static_cast<double>(f.transitionSeconds);
    } else if (snapSlot != kNoSnap && im.snapDefs[snapSlot].actionFadeFrames > 0u) {
      t = static_cast<double>(im.snapDefs[snapSlot].actionFadeFrames) / rate;
    } else {
      t = static_cast<double>(im.config.output_profile_transition_ms) / 1000.0;
    }
    t = t < minimum ? minimum : (t > 10.0 ? 10.0 : t);
  }
  *seconds = static_cast<float>(t);
  return static_cast<std::uint32_t>(std::llround(t * rate));
}

// The profile's snapshot layer: the new slot ramps to 1 and every other slot to 0, each from its
// current value over this switch's frames. Every ramp that has not settled is re-timed, also one an
// earlier, longer switch started (a fade must not outlast the TRANSITIONING of the last switch). A
// slot already at its target with its ramp ending there is left as it is, so re-selecting the same,
// settled snapshot changes no bit.
void RampSnapshot(Impl& im, std::uint32_t slot, std::uint32_t frames) noexcept {
  OutputProfilePriv& p = im.prof;
  for (std::uint32_t s = 0; s < im.cfg.snapCap; ++s) {
    const float target = s == slot ? 1.0f : 0.0f;
    TimedRamp& w = p.snapWeight[s];
    const float cur = RampValue(w, im.clock);
    if (cur == target && w.to == target) continue;
    w = TimedRamp{cur, target, im.clock, frames, 0u};
  }
  p.snapSlot = slot;
}

void PostProfileEvent(Impl& im) noexcept {
  const OutputProfilePriv& p = im.prof;
  const profile::Resolved& r = p.active;
  const std::uint32_t before = im.eventCount;
  PostEvent(im, notify::EventType::OutputProfile, p.flags,
            std::uint64_t{r.profile} | (std::uint64_t{r.fields.snapshot} << 32), static_cast<std::uint16_t>(r.source),
            cmd::PackOutputDevice(r.used.kind, r.used.transport, r.used.layout, r.used.channels));
  if (im.eventCount == before) return;  // dropped (counted)
  notify::EventRecord& e = im.events[im.eventCount - 1u];
  e.c = (r.spatialEffective & 0xFFu) | ((r.fields.stage & 0xFFu) << 8) | ((r.fields.latency & 0xFFu) << 16) |
        ((p.request.mode & 0xFFu) << 24);
  e.arg0 = std::bit_cast<std::uint64_t>(p.offsetSeconds);
  e.arg1 = std::uint64_t{std::bit_cast<std::uint32_t>(p.transitionSeconds)};
}

void Switch(Impl& im, const profile::Resolved& r, double offset) noexcept {
  OutputProfilePriv& p = im.prof;
  const std::uint32_t slot = SnapSlotOf(im, r.fields.snapshot);
  float seconds = 0.0f;
  const std::uint32_t frames = TransitionFrames(im, r.fields, slot, &seconds);
  RampSnapshot(im, slot, frames);
  std::uint32_t flags = r.flags | SND_OUTPUT_PROFILE_FLAG_TRANSITIONING;
  if (r.fields.snapshot != 0u && slot == kNoSnap) {
    flags |= SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING;
    PostWarning(im, SND_ERR_NOT_FOUND, 0u, r.fields.snapshot);
  }
  OutputStageSetTarget(im, r.fields.stage, r.fields.stageAmount, frames);
  BinauralRequest(im, r.spatialEffective == SND_SPATIAL_MODE_BINAURAL, frames);
  p.active = r;
  p.offsetSeconds = offset;
  p.flags = flags;
  p.transitionSeconds = seconds;
  p.transitionEnd = im.clock + frames;
  p.shownMode = p.request.mode;
  ++p.changeCount;
  PublishStatus(im);
  PostProfileEvent(im);
}

// Same selection as before: only the snapshot's availability (a bank came or went) or the player
// offset may have changed. Republished without a switch, an event or a count.
void Refresh(Impl& im, double offset) noexcept {
  OutputProfilePriv& p = im.prof;
  const profile::Fields& f = p.active.fields;
  const std::uint32_t slot = SnapSlotOf(im, f.snapshot);
  if (slot != p.snapSlot) {
    float seconds = 0.0f;
    const std::uint32_t frames = TransitionFrames(im, f, slot, &seconds);
    RampSnapshot(im, slot, frames);
    if (slot != kNoSnap) {  // the snapshot ramps in (its bank registered late): report the ramp
      p.flags |= SND_OUTPUT_PROFILE_FLAG_TRANSITIONING;
      if (im.clock + frames > p.transitionEnd) p.transitionEnd = im.clock + frames;
    }
  }
  if (f.snapshot != 0u && slot == kNoSnap) {
    p.flags |= SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING;
  } else {
    p.flags &= ~SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING;
  }
  p.offsetSeconds = offset;
  PublishStatus(im);
}

// Same applied profile, but the source, the device used, the selection's flags or the requested mode
// changed: republished with one event, without a switch (no ramp, no TRANSITIONING, no count).
void Restate(Impl& im, const profile::Resolved& r, double offset) noexcept {
  OutputProfilePriv& p = im.prof;
  p.active = r;
  p.flags = r.flags | (p.flags & (SND_OUTPUT_PROFILE_FLAG_TRANSITIONING | SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING));
  p.shownMode = p.request.mode;
  Refresh(im, offset);  // snapshot availability, SNAPSHOT_MISSING, offset; publishes
  PostProfileEvent(im);
}

struct Gather {
  profile::Selector* selector;
};
void Visit(void* user, const profile::Candidate& c) noexcept { static_cast<Gather*>(user)->selector->Offer(c); }

profile::Resolved SelectNow(const Impl& im) noexcept {
  const OutputProfilePriv& p = im.prof;
  profile::Request req = p.request;
  req.live = false;
  if (p.liveUsed != 0u) {
    const profile::DeviceInput d = UnpackDevice(p.liveValue);
    if (ValidDevice(d)) {
      req.live = true;
      req.liveDevice = d;
      req.liveProfile = p.liveId;
    }
  }
  profile::Selector selector(req, p.device);
  Gather g{&selector};
  ForEachOutputProfileRow(im, &Visit, &g);
  for (std::uint32_t i = 0; i < p.testRowCount; ++i) selector.Offer(p.testRows[i]);
  return selector.Finish(profile::Caps{im.cfg.outChannels, BinauralPathOf(im)});
}

// Seam S12: the used OutputDevice live override (matched by kind only, so at most one).
void RefreshLiveSignature(Impl& im) noexcept {
  OutputProfilePriv& p = im.prof;
  std::uint32_t used = 0u, value = 0u;
  Id id = 0u;
  for (std::uint32_t i = 0; i < im.ap.overrideCount; ++i) {
    const LiveOverride& o = im.ap.overrides[i];
    if (o.used != 0u && o.kind == kOutputDeviceOverride) {
      used = 1u;
      value = o.value;
      id = o.id;
      break;
    }
  }
  if (used != p.liveUsed || value != p.liveValue || id != p.liveId) {
    p.liveUsed = used;
    p.liveValue = value;
    p.liveId = id;
    p.dirty = 1u;
  }
}

void Dropped(Impl& im, const cmd::ApplySnapshot& c) noexcept { PostWarning(im, SND_ERR_INVALID_ARGUMENT, 0u, c.snapshot); }

}  // namespace

snd_result InitOutputProfile(Impl& im) noexcept {
  const snd_config& c = im.config;
  // Below 0 on the bits (sign set, not -0): a negative subnormal compares equal to 0 on a thread with
  // DAZ on, and creating on such a thread must refuse what every other thread refuses (the value is
  // written into recordings, whose readers refuse it on every thread).
  if (c.output_profile_mode > SND_OUTPUT_PROFILE_OFF || !std::isfinite(c.output_profile_transition_ms) ||
      std::bit_cast<std::uint32_t>(c.output_profile_transition_ms) > 0x80000000u ||
      c.output_profile_transition_ms > 10000.0f) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  OutputProfilePriv& p = im.prof;
  p.request = profile::Request{};
  p.request.mode = c.output_profile_mode;
  p.device = profile::DeviceInput{};
  p.playerOffsetSeconds = 0.0;
  // The profile's snapshot layer: one ramp per snapshot slot (MemTag::Tables), every system.
  if (im.allocationCount >= im.allocationCap) return SND_ERR_OUT_OF_BUDGET;
  const std::size_t slots = im.cfg.snapCap != 0u ? im.cfg.snapCap : 1u;
  p.snapWeight = base::AllocateArray<TimedRamp>(*im.alloc, slots, MemTag::Tables);
  if (p.snapWeight == nullptr) return SND_ERR_OUT_OF_BUDGET;
  im.allocations[im.allocationCount++] = Impl::Allocation{p.snapWeight, MemTag::Tables, slots * sizeof(TimedRamp)};
  if (const snd_result r = InitOutputStage(im); r != SND_OK) return r;
  // State at create: no device known, no bank registered -> neutral in every mode (nothing to switch).
  p.active = SelectNow(im);
  p.flags = p.active.flags;
  p.shownMode = p.request.mode;
  p.offsetSeconds = EffectiveOffset(p.active, p.playerOffsetSeconds);
  p.dirty = 1u;
  PublishStatus(im);
  return SND_OK;
}

void ApplyOutputProfileVariant(Impl& im, const cmd::ApplySnapshot& c) noexcept {
  OutputProfilePriv& p = im.prof;
  const std::uint32_t variant = c.reserved & cmd::kSnapshotVariantMask;
  const std::uint32_t b1 = (c.reserved >> 8) & 0xFFu, b2 = (c.reserved >> 16) & 0xFFu, b3 = (c.reserved >> 24) & 0xFFu;
  switch (variant) {
    case cmd::kSnapshotVariantOutputDevice: {
      const profile::DeviceInput d{c.snapshot, b1, b2, b3};
      if (!ValidDevice(d) || std::bit_cast<std::uint32_t>(c.weight) != 0u ||
          std::bit_cast<std::uint32_t>(c.timeSeconds) != 0u) {
        Dropped(im, c);
        return;
      }
      p.device = d;
      p.dirty = 1u;
      return;
    }
    case cmd::kSnapshotVariantOutputMode: {
      const std::uint32_t mode = b1, kind = b2, flags = b3;
      const bool select = (flags & cmd::kOutputModeFlagSelect) != 0u;
      const bool freeze = (flags & cmd::kOutputModeFlagFreeze) != 0u;
      const bool neutral = (flags & cmd::kOutputModeFlagNeutral) != 0u;
      const std::uint32_t known = cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagFreeze | cmd::kOutputModeFlagSnap |
                                  cmd::kOutputModeFlagNeutral;
      if (mode > SND_OUTPUT_PROFILE_OFF || kind >= profile::kMaskBits || (flags & ~known) != 0u ||
          std::bit_cast<std::uint32_t>(c.weight) != 0u || std::bit_cast<std::uint32_t>(c.timeSeconds) != 0u ||
          (!select && (kind != 0u || c.snapshot != 0u || freeze || neutral)) ||
          ((freeze || neutral) && (kind != 0u || c.snapshot != 0u)) || (freeze && neutral)) {
        Dropped(im, c);
        return;
      }
      p.request.mode = mode;
      if (freeze) {  // keep what is active when applied: never a change of sound at that moment
        p.request.manualKind = 0u;
        p.request.manualProfile = 0u;
        p.request.neutral = false;
        if (p.active.source == SND_OUTPUT_PROFILE_SOURCE_BANK) {
          p.request.manualProfile = p.active.profile;          // the bank profile, by id
        } else if (p.active.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN && p.active.used.kind != 0u &&
                   p.activeNeutral == 0u) {
          p.request.manualKind = p.active.used.kind;           // the built-in of that kind
        } else {
          p.request.neutral = true;                            // no kind known, or mode OFF: neutral
        }
      } else if (select) {
        p.request.manualKind = kind;
        p.request.manualProfile = c.snapshot;
        p.request.neutral = neutral;
      }
      if ((flags & cmd::kOutputModeFlagSnap) != 0u) p.snapOnce = 1u;
      p.dirty = 1u;
      return;
    }
    case cmd::kSnapshotVariantLatencyOffset: {
      const double x = cmd::LatencyOffsetOf(c);
      if (!std::isfinite(x) || x < -1.0 || x > 1.0 || (c.reserved & ~cmd::kSnapshotVariantMask) != 0u ||
          std::bit_cast<std::uint32_t>(c.timeSeconds) != 0u) {
        Dropped(im, c);
        return;
      }
      p.playerOffsetSeconds = x;
      p.dirty = 1u;
      return;
    }
    default:
      return;  // unknown variant (a later minor): dropped like a 1.2 applier does
  }
}

void UpdateOutputProfile(Impl& im) noexcept {
  OutputProfilePriv& p = im.prof;
  if ((p.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u && im.clock >= p.transitionEnd) {
    p.flags &= ~SND_OUTPUT_PROFILE_FLAG_TRANSITIONING;
    PublishStatus(im);
  }
  RefreshLiveSignature(im);
  if (p.dirty != 0u) {
    p.dirty = 0u;
    const profile::Resolved r = SelectNow(im);
    // The selection came from the neutral manual choice (a later freeze keeps neutral, not the kind).
    p.activeNeutral = p.request.mode == SND_OUTPUT_PROFILE_MANUAL && p.request.neutral &&
                              (r.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u ? 1u : 0u;
    const double offset = EffectiveOffset(r, p.playerOffsetSeconds);
    // What a new selection result r does against the active one (HANDOFF 07-1 / 07-4, finding F-1).
    // change_count steps exactly when a switch starts; the event ring gets one OutputProfile event per
    // Switch or Restate.
    //   case                                                    path     ramps  TRANS.  count  event
    //   applied profile differs: bank or not, bank id, any      Switch   yes    yes     +1     1
    //     resolved field, effective spatial mode (two bank
    //     rows with identical fields but different ids too;
    //     BINAURAL falling back to PAN on a mono device too)
    //   same applied profile; source (NONE <-> BUILTIN          Restate  no     kept    0      1
    //     neutral, e.g. mode OFF <-> AUTO on an unknown device),
    //     device used, selection flags or requested mode differ
    //     (mode OFF: every device report; a held manual kind or
    //     the neutral choice: a device change resolving to the
    //     same fields; the api's first device input after create;
    //     a freeze from AUTO / OFF)
    //   nothing of that differs: player offset only, or the      Refresh  no     kept    0      0
    //     snapshot's availability; a freeze that changes nothing
    //     (already MANUAL with the same choice)
    //   Refresh where the profile's snapshot becomes available   Refresh  snap   set     0      0
    //     (its bank registered late, ecb8a56): the snapshot              only   until
    //     ramps in; transition_seconds is kept                                  ramp end
    // "kept": a running TRANSITIONING (and its end) is left as it is. The selection itself stays a pure
    // function of the recorded inputs (F5); only this classification of its result is new. The Snap
    // flag of a replay's start state is consumed by this selection whatever the path (below).
    if (!SameSelection(r, p.active)) {
      Switch(im, r, offset);
    } else if (!SameResolved(r, p.active) || p.request.mode != p.shownMode) {
      Restate(im, r, offset);
    } else {
      // SameResolved holds: only the sign of a zero in the three floats can differ (SameValue). The
      // published state follows the cell (a sign-only write is no switch, but it is what is applied).
      p.active = r;
      Refresh(im, offset);
    }
  }
  p.snapOnce = 0u;  // the Snap flag belongs to the selection of the block it arrived in
}

void OutputProfileSnapshotFreed(Impl& im, std::uint32_t slot) noexcept {
  OutputProfilePriv& p = im.prof;
  if (slot >= im.cfg.snapCap) return;
  p.snapWeight[slot] = TimedRamp{};
  if (p.snapSlot == slot) p.snapSlot = kNoSnap;  // a re-registration ramps it in again
  p.dirty = 1u;
}

void OutputProfileBankRegistered(Impl& im, std::uint64_t* registerSerial) noexcept {
  *registerSerial = im.prof.bankSerialNext++;
  im.prof.dirty = 1u;
}

void OutputProfileBankUnregistered(Impl& im) noexcept { im.prof.dirty = 1u; }

double OutputTimingLatency(Impl& im) noexcept {
  OutputProfilePriv& p = im.prof;
  snd_output_profile_state s{};  // written word-wise by ReadStatus (the optimiser cannot see it)
  if (ReadStatus(p, &s, 16u)) {
    p.ownerPolicy = s.latency_policy;
    p.ownerOffset = s.latency_offset_seconds;
  }
  const double dev = im.outputLatency.load(std::memory_order_relaxed);
  return (p.ownerPolicy != SND_LATENCY_POLICY_OFFSET_ONLY ? dev : 0.0) + p.ownerOffset;
}

// ---------------------------------------------------------------------------------------------
// System (core.hpp)
// ---------------------------------------------------------------------------------------------
snd_result System::GetOutputProfileState(snd_output_profile_state* out) const noexcept {
  if (out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  const Impl& im = *impl_;
  snd_output_profile_state s{};  // written word-wise by ReadStatus
  while (!ReadStatus(im.prof, &s, 1024u)) {
  }
  s.device_latency_seconds = im.outputLatency.load(std::memory_order_relaxed);
  s.timing_latency_seconds =
      (s.latency_policy != SND_LATENCY_POLICY_OFFSET_ONLY ? s.device_latency_seconds : 0.0) + s.latency_offset_seconds;
  *out = s;
  return SND_OK;
}

void System::LiveOutputInputs(::snd::core::LiveOutputInputs* out) const noexcept {
  if (out == nullptr) return;
  const Impl& im = *impl_;
  const OutputProfilePriv& p = im.prof;
  ::snd::core::LiveOutputInputs v{};
  v.configMode = im.config.output_profile_mode;
  v.maxBinauralVoices = im.config.max_binaural_voices;
  v.binauralQuality = im.config.binaural_quality;
  v.transitionMs = im.config.output_profile_transition_ms;
  // Select whenever a manual choice exists (also a choice kept while the mode is AUTO / OFF): the
  // applier takes a kind or a profile only with Select. No choice: OutputModeReserved(mode, 0, 0).
  const bool choice = p.request.manualKind != 0u || p.request.manualProfile != 0u || p.request.neutral;
  const std::uint32_t flags =
      choice ? cmd::kOutputModeFlagSelect | (p.request.neutral ? cmd::kOutputModeFlagNeutral : 0u) : 0u;
  v.modeWord = cmd::OutputModeReserved(p.request.mode, p.request.manualKind, flags);
  v.manualProfile = p.request.manualProfile;
  v.device = cmd::PackOutputDevice(p.device.kind, p.device.transport, p.device.layout, p.device.channels);
  v.playerOffsetSeconds = p.playerOffsetSeconds;
  *out = v;
}

void System::SetOutputProfileRowsForTesting(const profile::Candidate* rows, std::uint32_t count) noexcept {
  OutputProfilePriv& p = impl_->prof;
  p.testRows = count != 0u ? rows : nullptr;
  p.testRowCount = rows != nullptr ? count : 0u;
  p.dirty = 1u;
}

}  // namespace snd::core
