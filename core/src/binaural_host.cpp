// Binaural hosting (device-adaptive audio WP-06): state, control surface, thinning, per-voice
// hosting and the output virtualiser. See binaural_host.hpp for the overview.
//
// Thinning (BinauralSelect, Render serial): the nearest N eligible voices of the dominant seat
// are members (target weight 1), the rest are panned (target 0); members get a 15 % distance
// bonus (hysteresis); t_v moves linearly by frames / swapFrames per block. F18: slots with
// t_v > 0 (= kernels a block may run) never exceed min(kernelCap, N + max(1, N / 2)); a promotion
// waits while that count is reached. A new voice (new assignSeq) and every slot in the first
// block after enabling (G0 = 0) jump to their target instead of sliding. A slot held by a late
// chunk (D-43), and one released from the hold this block, is frozen: weight and membership stay,
// and a frozen member keeps its place in the set (N less the frozen members are chosen).
//
// Per voice (BinauralPrepareItem): g_b = G * t_v * w_d * b_d * (1 - s_d) is the binaural share of
// the dominant seat's point source; the pan matrix loses g_b * P3_d (the seat's 3D matrix) and the
// kernel adds g_b * Binaural(x). Both ramp across the block, so promotion, demotion and the mode
// switch are complementary crossfades. g_b = 0 at both ends leaves the item untouched.
#include "binaural_host.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>

#include "access.hpp"
#include "core_impl.hpp"

namespace snd::core {

namespace {

constexpr schema::SystemId kSys = schema::SystemId::Render;
constexpr std::uint32_t kMaxBinauralVoices = 65535u;
constexpr float kMemberBonus = 0.85f;      // hysteresis: members' distance key x 0.85
constexpr float kSwapSeconds = 0.020f;     // thinning crossfade (at least the short fade)
constexpr float kVirtualDistanceM = 2.0f;  // virtual speakers of the output virtualiser
constexpr float kLfeFold = 0.70710678f;    // LFE into L and R (ComputeDownmixMatrix includeLfe)
constexpr std::uint8_t kFresh = 1u;
constexpr std::uint8_t kWanted = 2u;
constexpr std::uint8_t kFrozen = 4u;  // held (D-43) or released this block: not advanced
// BinauralPriv::forceReset bits.
constexpr std::uint8_t kResetState = 1u;   // reset the kernel state at the next kernel run
constexpr std::uint8_t kResetHeld = 2u;    // released from a hold, not rendered yet (frozen)

// Logged allocation of `count` value-initialised T (the pattern of create.cpp).
template <class T>
T* Allocate(Impl& im, std::size_t count, MemTag tag) noexcept {
  if (count == 0u) count = 1u;
  if (im.allocationCount >= im.allocationCap) return nullptr;
  T* p = base::AllocateArray<T>(*im.alloc, count, tag);
  if (p == nullptr) return nullptr;
  im.allocations[im.allocationCount++] = Impl::Allocation{p, tag, count * sizeof(T)};
  return p;
}

// Logged 64-byte aligned raw memory (kernel states).
std::uint8_t* AllocateStates(Impl& im, std::size_t count, std::size_t stateBytes) noexcept {
  std::size_t bytes = 0;
  if (count == 0u || !base::CheckedMul(count, stateBytes, &bytes)) return nullptr;
  if (im.allocationCount >= im.allocationCap) return nullptr;
  auto* p = static_cast<std::uint8_t*>(im.alloc->Allocate(bytes, 64, MemTag::DspPool));
  if (p == nullptr) return nullptr;
  std::memset(p, 0, bytes);
  im.allocations[im.allocationCount++] = Impl::Allocation{p, MemTag::DspPool, bytes};
  return p;
}

std::uint32_t Bits(float v) noexcept { return std::bit_cast<std::uint32_t>(v); }

// The contribution of the dominant seat, or nullptr (not 3D).
const ListenerContribution* DominantSeat(const VoiceSpatialMix& mix) noexcept {
  for (std::uint32_t i = 0; i < mix.count && i < SND_MAX_LISTENERS; ++i) {
    if (mix.listeners[i].listener == mix.dominant) return &mix.listeners[i];
  }
  return nullptr;
}

bool LayoutKnown(std::uint32_t channels) noexcept {
  dsp::SpeakerLayout layout = dsp::SpeakerLayout::Stereo;
  return dsp::LayoutForChannels(channels, &layout);
}

// Channels of the bus the voice renders into (the rule of Render's item loop).
std::uint32_t RoutedChannels(const Impl& im, SlotIndex voiceBus) noexcept {
  SlotIndex bus = RoutedBus(im, voiceBus);
  if (bus != kNoSlot && !base::rows::IsLive(im.tables.Bus.rows, bus)) bus = im.rd.masterSlot;
  return bus == kNoSlot ? im.cfg.outChannels : im.busDefs[bus].channels;
}

// The seat's point-source share w b (1 - s): the part of the voice the kernel renders.
float PointShare(const ListenerContribution& seat) noexcept {
  return seat.weight * seat.blend * (1.0f - std::clamp(seat.spread, 0.0f, 1.0f));
}

// The seat a voice is rendered binaurally from, if the voice can be: 3D, the seat hears it with a
// point share > 0 (blend > 0, spread < 1), a finite distance (a NaN key would break the ordering),
// a stereo bus, a source layout the 3D pan knows.
const ListenerContribution* EligibleSeat(const VoiceSpatialMix& mix, std::uint32_t outChannels,
                                         std::uint32_t sourceChannels) noexcept {
  if (mix.count == 0u || outChannels != 2u || !LayoutKnown(sourceChannels)) return nullptr;
  const ListenerContribution* seat = DominantSeat(mix);
  if (seat == nullptr || !(PointShare(*seat) > 0.0f) || !std::isfinite(seat->distance)) return nullptr;
  return seat;
}

std::uint32_t EffectiveLimit(const BinauralPriv& b, std::uint32_t lod) noexcept {
  const std::uint32_t n = std::min(b.limit, b.capacity);
  if (lod == 0u) return n;
  if (lod == 1u) return n * 3u / 4u;
  if (lod == 2u) return n / 2u;
  return n / 4u;
}

float Toward(float value, float target, float step) noexcept {
  if (value < target) return value + step >= target ? target : value + step;
  return value - step <= target ? target : value - step;
}

void SetModeStep(Impl& im, std::uint32_t fadeFrames) noexcept {
  const std::uint32_t frames = std::max(1u, std::max(im.cfg.shortFadeFrames, fadeFrames));
  im.bin.modeStep = 1.0f / static_cast<float>(frames);
}

bool InitVirtualiser(Impl& im, dsp::SpeakerLayout layout) noexcept {
  BinauralPriv& b = im.bin;
  const std::uint32_t n = dsp::LayoutChannels(layout);
  const int lfe = dsp::LayoutLfeChannel(layout);
  b.virtLfe = lfe >= 0 ? static_cast<std::uint32_t>(lfe) : 0xFFFFFFFFu;
  b.virtCount = 0;
  for (std::uint32_t ch = 0; ch < n && ch < kMaxChannels; ++ch) {
    float az = 0.0f;
    if (!dsp::SpeakerAzimuth(layout, ch, &az)) continue;
    const dsp::BinauralDirection dir{std::sin(az), 0.0f, std::cos(az), kVirtualDistanceM};
    dsp::ComputeBinauralParams(b.design, dir, &b.virtParams[b.virtCount]);
    b.virtChannel[b.virtCount++] = ch;
  }
  b.virtStates = AllocateStates(im, b.virtCount, b.stateBytes);
  b.fold = Allocate<float>(im, std::size_t{2} * im.cfg.blockFrames, MemTag::Tables);
  return b.virtStates != nullptr && b.fold != nullptr;
}

bool InitVoicePath(Impl& im) noexcept {
  BinauralPriv& b = im.bin;
  const std::uint32_t n = im.cfg.realTotal;
  b.voiceStates = AllocateStates(im, n, b.stateBytes);
  b.swap = Allocate<float>(im, n, MemTag::Tables);
  b.member = Allocate<std::uint8_t>(im, n, MemTag::Tables);
  b.gainPrev = Allocate<float>(im, n, MemTag::Tables);
  b.forceReset = Allocate<std::uint8_t>(im, n, MemTag::Tables);
  b.lastAssign = Allocate<std::uint32_t>(im, n, MemTag::Tables);
  b.fresh = Allocate<std::uint8_t>(im, n, MemTag::Tables);
  b.itemOf = Allocate<std::uint32_t>(im, n, MemTag::Tables);
  b.keys = Allocate<BinauralPriv::Key>(im, n, MemTag::Tables);
  if (b.voiceStates == nullptr || b.swap == nullptr || b.member == nullptr ||
      b.gainPrev == nullptr || b.forceReset == nullptr || b.lastAssign == nullptr || b.fresh == nullptr ||
      b.itemOf == nullptr || b.keys == nullptr) {
    return false;
  }
  for (std::uint32_t r = 0; r < n; ++r) b.lastAssign[r] = 0xFFFFFFFFu;
  return true;
}

}  // namespace

// Seqlock write (the single writer, the audio thread): odd while the fields change; each field is a
// release store, so a reader that sees any new field also sees the odd count (the same scheme as the
// output profile status, output_profile.cpp). Wait-free: six stores and two counter stores.
void BinauralPublishInfo(Impl& im, std::uint32_t limit, std::uint32_t binaural, std::uint32_t full) noexcept {
  BinauralPriv& b = im.bin;
  if (binaural > b.kernelPeak) b.kernelPeak = binaural;
  const std::uint32_t q = b.infoSeq.load(std::memory_order_relaxed);
  b.infoSeq.store(q + 1u, std::memory_order_relaxed);
  b.infoRequested.store(b.modeTarget, std::memory_order_release);
  b.infoModeWeight.store(Bits(b.modeWeight), std::memory_order_release);
  b.infoVoiceLimit.store(limit, std::memory_order_release);
  b.infoVoicesBinaural.store(binaural, std::memory_order_release);
  b.infoVoicesFull.store(full, std::memory_order_release);
  b.infoKernelPeak.store(b.kernelPeak, std::memory_order_release);
  b.infoSeq.store(q + 2u, std::memory_order_release);
}

// --- control surface -------------------------------------------------------------------------

std::uint32_t BinauralPathOf(const Impl& im) noexcept { return im.bin.path; }

void BinauralRequest(Impl& im, bool on, std::uint32_t fadeFrames) noexcept {
  BinauralPriv& b = im.bin;
  if (b.pinned != 0u) return;
  b.modeTarget = on && b.path != SND_BINAURAL_PATH_NONE ? 1u : 0u;
  SetModeStep(im, fadeFrames);
}

snd_result InitBinaural(Impl& im) noexcept {
  const snd_config& c = im.config;
  const Cfg& g = im.cfg;
  BinauralPriv& b = im.bin;
  if (c.max_binaural_voices > kMaxBinauralVoices || c.binaural_quality > SND_BINAURAL_QUALITY_PINNA) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  b.quality = c.binaural_quality;
  b.capacity = std::min(c.max_binaural_voices, g.realTotal);
  b.limit = b.capacity;
  const auto swap = static_cast<std::uint32_t>(std::lround(static_cast<double>(kSwapSeconds) * g.sampleRate));
  b.swapFrames = std::max(1u, std::max(g.shortFadeFrames, swap));
  SetModeStep(im, 0u);
  dsp::BinauralDesignInit(&b.design, g.sampleRate, b.quality);
  b.stateBytes = dsp::BinauralStateBytes(g.sampleRate);
  b.path = SND_BINAURAL_PATH_NONE;
  if (b.capacity == 0u) return SND_OK;
  dsp::SpeakerLayout layout = dsp::SpeakerLayout::Stereo;
  if (g.outChannels == 2u) {
    if (!InitVoicePath(im)) return SND_ERR_OUT_OF_BUDGET;
    b.path = SND_BINAURAL_PATH_VOICE;
    b.kernelCap = std::min(g.realTotal, b.capacity + std::max(1u, b.capacity / 2u));
  } else if ((g.outChannels == 4u || g.outChannels == 6u || g.outChannels == 8u) &&
             dsp::LayoutForChannels(g.outChannels, &layout)) {
    if (!InitVirtualiser(im, layout)) return SND_ERR_OUT_OF_BUDGET;
    b.path = SND_BINAURAL_PATH_VIRTUALISER;
  }
  return SND_OK;
}

// --- Render, serial ----------------------------------------------------------------------------

void BinauralHoldReleased(Impl& im, std::uint32_t realSlot) noexcept {
  BinauralPriv& b = im.bin;
  if (b.path == SND_BINAURAL_PATH_VOICE && realSlot < im.cfg.realTotal) b.forceReset[realSlot] = kResetState | kResetHeld;
}

void BinauralSelect(Impl& im, const RenderSet& set) noexcept {
  BinauralPriv& b = im.bin;
  if (b.path == SND_BINAURAL_PATH_NONE) return;
  const std::uint32_t frames = im.cfg.blockFrames;
  // The global mode weight G (once per block).
  b.g0 = b.modeWeight;
  b.g1 = Toward(b.g0, b.modeTarget != 0u ? 1.0f : 0.0f, static_cast<float>(frames) * b.modeStep);
  b.modeWeight = b.g1;
  const std::uint32_t limit = EffectiveLimit(b, im.rd.lod);
  if (b.path != SND_BINAURAL_PATH_VOICE) {
    BinauralPublishInfo(im, 0u, 0u, 0u);
    return;
  }
  const std::uint32_t total = im.cfg.realTotal;
  // 0. Idle: pan mode and G back at 0. One branch per block; re-enabling starts clean.
  if (b.modeTarget == 0u && b.g0 == 0.0f) {
    if (b.selectActive != 0u) {
      for (std::uint32_t r = 0; r < total; ++r) {
        b.swap[r] = 0.0f;
        b.member[r] = 0u;
        b.gainPrev[r] = 0.0f;
      }
      b.selectActive = 0u;
    }
    BinauralPublishInfo(im, limit, 0u, 0u);
    return;
  }
  b.selectActive = 1u;
  schema::Tables& t = im.tables;
  const schema::TableRows& rr = t.RealVoice.rows;
  const schema::TableRows& vr = t.Voice.rows;
  // 1. New assignments: a voice that takes over a slot inherits neither weight nor bonus.
  for (std::uint32_t r = 0; r < total; ++r) {
    b.fresh[r] = 0u;
    b.itemOf[r] = kNoSlot;
    if (!base::rows::IsLive(rr, r)) {
      b.swap[r] = 0.0f;
      b.member[r] = 0u;
      b.gainPrev[r] = 0.0f;
      continue;
    }
    const std::uint32_t seq = SND_R(RealVoice_assign)[r].assignSeq;
    if (b.lastAssign[r] != seq) {
      b.lastAssign[r] = seq;
      b.swap[r] = 0.0f;
      b.member[r] = 0u;
      b.gainPrev[r] = 0.0f;
      b.forceReset[r] = 0u;
      b.fresh[r] = kFresh;
    }
  }
  // 2. Slots not rendered this block that keep their state: held by a late chunk (D-43), or
  // released from the hold this block (rendered again from the next one). A frozen member keeps
  // its place in the set. Other unrendered slots (paused, not started) are not members.
  for (std::uint32_t i = 0; i < set.itemCount; ++i) {
    if (set.items[i].realSlot < total) b.itemOf[set.items[i].realSlot] = i;
  }
  const VoiceRenderHold* hold = SND_W(Voice_renderHold);
  std::uint32_t frozenMembers = 0;
  for (std::uint32_t r = 0; r < total; ++r) {
    if (b.itemOf[r] != kNoSlot || !base::rows::IsLive(rr, r)) continue;
    const std::uint32_t d = base::rows::DenseOf(vr, SND_R(RealVoice_voiceSlot)[r]);
    if ((d != kNoSlot && hold[d].held != 0u) || (b.forceReset[r] & kResetHeld) != 0u) {
      b.fresh[r] |= kFrozen;
      frozenMembers += b.member[r] != 0u ? 1u : 0u;
    }
  }
  // 3. Eligible items, keyed by the dominant seat's distance (members x 0.85).
  std::uint32_t eligible = 0;
  for (std::uint32_t i = 0; i < set.itemCount; ++i) {
    const source::RenderItem& it = set.items[i];
    const SlotIndex r = it.realSlot;
    if (r >= total) continue;
    const std::uint32_t d = base::rows::DenseOf(vr, it.voiceSlot);
    if (d == kNoSlot) continue;
    const VoiceStatic& vs = im.ev.vs[it.voiceSlot];
    const VoiceSpatialMix& mix = im.dp.mix[it.voiceSlot];
    const ListenerContribution* seat = EligibleSeat(mix, RoutedChannels(im, SND_R(Voice_busSlot)[d]), vs.channels);
    if (seat == nullptr) continue;
    b.keys[eligible++] = BinauralPriv::Key{seat->distance * (b.member[r] != 0u ? kMemberBonus : 1.0f), r};
  }
  // 4. The wanted set: the first N (less the frozen members) in the total order (key, real slot).
  const std::uint32_t wanted = std::min(limit > frozenMembers ? limit - frozenMembers : 0u, eligible);
  auto less = [](const BinauralPriv::Key& x, const BinauralPriv::Key& y) noexcept {
    return x.key < y.key || (x.key == y.key && x.slot < y.slot);
  };
  if (wanted != 0u && wanted < eligible) std::nth_element(b.keys, b.keys + wanted, b.keys + eligible, less);
  std::sort(b.keys, b.keys + wanted, less);
  for (std::uint32_t k = 0; k < wanted; ++k) b.fresh[b.keys[k].slot] |= kWanted;
  // 5. Kernel cap (F18): demote members that are no longer wanted (they fade and still count),
  // promote wanted slots nearest first while the count is below the cap.
  std::uint32_t active = 0;
  for (std::uint32_t r = 0; r < total; ++r) {
    if ((b.fresh[r] & (kWanted | kFrozen)) == 0u) b.member[r] = 0u;
    if (b.swap[r] > 0.0f) ++active;
  }
  const std::uint32_t capNow = std::min(b.kernelCap, limit + std::max(1u, limit / 2u));
  for (std::uint32_t k = 0; k < wanted; ++k) {
    const std::uint32_t r = b.keys[k].slot;
    if (b.member[r] != 0u) continue;
    if (b.swap[r] > 0.0f) {
      b.member[r] = 1u;  // still fading out: already counted
    } else if (active < capNow) {
      b.member[r] = 1u;
      ++active;
    }
  }
  // 6. Weights. Fresh slots and every slot while G0 = 0 jump to their target.
  const float step = static_cast<float>(frames) / static_cast<float>(b.swapFrames);
  const bool jump = b.g0 == 0.0f;
  std::uint32_t binaural = 0, full = 0;
  for (std::uint32_t r = 0; r < total; ++r) {
    if (!base::rows::IsLive(rr, r)) continue;
    const float target = b.member[r] != 0u ? 1.0f : 0.0f;
    if (b.itemOf[r] == kNoSlot) {
      // Not rendered this block. Frozen: unchanged. Otherwise (paused, not started yet): not a
      // member, the weight runs down unheard.
      if ((b.fresh[r] & kFrozen) != 0u) continue;
      b.swap[r] = Toward(b.swap[r], 0.0f, step);
      if (b.swap[r] == 0.0f) b.gainPrev[r] = 0.0f;
      continue;
    }
    const bool snap = jump || (b.fresh[r] & kFresh) != 0u;
    const float t0 = snap ? target : b.swap[r];
    const float t1 = snap ? target : Toward(t0, target, step);
    b.swap[r] = t1;
    if (t0 > 0.0f || t1 > 0.0f) ++binaural;
    if (t1 == 1.0f) ++full;
  }
  // 7. Info.
  BinauralPublishInfo(im, limit, binaural, full);
}

void BinauralPrepareItem(Impl& im, const source::RenderItem& it, ItemInput& in, const VoiceSpatialMix& mix,
                         const VoiceStatic& vs) noexcept {
  BinauralPriv& b = im.bin;
  if (b.path != SND_BINAURAL_PATH_VOICE || b.selectActive == 0u) return;
  const SlotIndex r = it.realSlot;
  if (r >= im.cfg.realTotal) return;
  if (in.outChannels != 2u) {
    // Routed onto a bus that is not stereo (a live reroute, a bus removed): the kernel has two
    // outputs only. Abandon the share at once (pan takes over: nothing is subtracted from in.pan)
    // and reset the state when the voice is back on a stereo bus.
    b.gainPrev[r] = 0.0f;
    b.forceReset[r] = kResetState;
    return;
  }
  const ListenerContribution* seat = EligibleSeat(mix, in.outChannels, vs.channels);
  float g1 = 0.0f;
  if (seat != nullptr) {
    g1 = b.g1 * b.swap[r] * PointShare(*seat);
    if (!(g1 > 0.0f)) g1 = 0.0f;
  }
  const bool init = (in.flags & kItemInitPan) != 0u;
  // The share applied at the end of the slot's last render; a new assignment jumps (as its pan).
  float g0 = init ? g1 : b.gainPrev[r];
  const bool forced = (b.forceReset[r] & kResetState) != 0u;
  bool reset = init || (b.gainPrev[r] == 0.0f && g1 > 0.0f) || forced;
  b.forceReset[r] = 0u;
  if (seat == nullptr && reset) g0 = 0.0f;  // no target to reset to: stop here (the state is reset on re-entry)
  b.gainPrev[r] = g1;
  if (g0 == 0.0f && g1 == 0.0f) return;  // today's path, untouched
  if (forced && reset) ++b.forcedResets;
  if (g1 > 0.0f) {
    PanMatrix p3{};
    dsp::ComputePanMatrix(vs.channels, dsp::SpeakerLayout::Stereo, seat->azimuth, seat->spread, &p3);
    for (std::uint32_t c = 0; c < vs.channels && c < kMaxChannels; ++c) {
      for (std::uint32_t o = 0; o < 2u; ++o) {
        const float v = in.pan.gain[c][o] - g1 * p3.gain[c][o];
        in.pan.gain[c][o] = v > 0.0f ? v : 0.0f;
      }
    }
  }
  in.binaural = 1u;
  in.binauralReset = reset ? 1u : 0u;
  in.binauralGain0 = g0;
  in.binauralGain1 = g1;
  // Mono sum: 1 / sqrt(positioned channels), the LFE of a 6 / 8 channel source excluded (the
  // row scaling and LFE rule of dsp::ComputePanMatrix).
  dsp::SpeakerLayout layout = dsp::SpeakerLayout::Stereo;
  const int lfe = dsp::LayoutForChannels(vs.channels, &layout) ? dsp::LayoutLfeChannel(layout) : -1;
  const std::uint32_t positioned = vs.channels - (lfe >= 0 ? 1u : 0u);
  const float w = positioned > 0u ? 1.0f / std::sqrt(static_cast<float>(positioned)) : 0.0f;
  for (std::uint32_t c = 0; c < kMaxChannels; ++c) {
    in.binauralWeights[c] = c < vs.channels && static_cast<int>(c) != lfe ? w : 0.0f;
  }
  if (seat != nullptr) {
    const dsp::BinauralDirection dir{seat->direction.x, seat->direction.y, seat->direction.z, seat->distance};
    dsp::ComputeBinauralParams(b.design, dir, &in.binauralTarget);
  } else {
    // Fading out without a direction: non-finite target fields keep the kernel's current values.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    dsp::BinauralParams& p = in.binauralTarget;
    for (dsp::BinauralEar& ear : p.ear) ear = dsp::BinauralEar{nan, nan, nan, nan};
    p.rearB0 = nan;
    p.rearB1 = nan;
    for (float& delay : p.pinnaDelay) delay = nan;
  }
}

// --- chunk ------------------------------------------------------------------------------------

void BinauralPostProcess(Impl& im, ItemInput& in, std::uint32_t realSlot, const float* const* voiceOut,
                         float* const* out, float gainStart, float gainEnd) noexcept {
  if (in.binaural == 0u || in.outChannels < 2u) return;  // the kernel writes out[0] and out[1]
  BinauralPriv& b = im.bin;
  void* state = b.voiceStates + std::size_t{realSlot} * b.stateBytes;
  if (in.binauralReset != 0u) dsp::BinauralReset(state, b.stateBytes, b.design, in.binauralTarget);
  float last[2] = {0.0f, 0.0f};
  dsp::BinauralProcess(state, b.design, voiceOut, in.binauralWeights, in.channels, out, im.cfg.blockFrames,
                       in.binauralTarget, in.binauralGain0 * gainStart, in.binauralGain1 * gainEnd, last);
  in.tail[0] += last[0];
  in.tail[1] += last[1];
}

// --- output virtualiser -------------------------------------------------------------------------

void BinauralOutputStage(Impl& im) noexcept {
  BinauralPriv& b = im.bin;
  if (b.path != SND_BINAURAL_PATH_VIRTUALISER) return;
  if (b.g0 == 0.0f && b.g1 == 0.0f) {
    b.virtActive = 0u;
    return;  // pan: the output is untouched
  }
  const std::uint32_t frames = im.cfg.blockFrames;
  if (b.virtActive == 0u) {
    for (std::uint32_t k = 0; k < b.virtCount; ++k) {
      dsp::BinauralReset(b.virtStates + std::size_t{k} * b.stateBytes, b.stateBytes, b.design, b.virtParams[k]);
    }
    b.virtActive = 1u;
  }
  float* left = b.fold;
  float* right = b.fold + frames;
  std::memset(left, 0, sizeof(float) * 2u * frames);
  float* fold[2] = {left, right};
  float* out = im.rd.outBuf;
  for (std::uint32_t k = 0; k < b.virtCount; ++k) {
    const float* in = out + std::size_t{b.virtChannel[k]} * frames;
    dsp::BinauralProcess(b.virtStates + std::size_t{k} * b.stateBytes, b.design, &in, nullptr, 1u, fold, frames,
                         b.virtParams[k], 1.0f, 1.0f, nullptr);
  }
  if (b.virtLfe < im.cfg.outChannels) {
    const float* lfe = out + std::size_t{b.virtLfe} * frames;
    for (std::uint32_t f = 0; f < frames; ++f) {
      left[f] += kLfeFold * lfe[f];
      right[f] += kLfeFold * lfe[f];
    }
  }
  const float g0 = b.g0, dg = (b.g1 - b.g0) / static_cast<float>(frames);
  for (std::uint32_t f = 0; f < frames; ++f) {
    const float g = g0 + dg * static_cast<float>(f + 1u);
    const float keep = 1.0f - g;
    out[f] = keep * out[f] + g * left[f];
    out[frames + f] = keep * out[frames + f] + g * right[f];
    for (std::uint32_t c = 2; c < im.cfg.outChannels; ++c) out[std::size_t{c} * frames + f] *= keep;
  }
}

// --- System members ---------------------------------------------------------------------------

System::BinauralInfo System::GetBinauralInfo() const noexcept {
  const BinauralPriv& b = impl_->bin;
  BinauralInfo info{};
  info.capacity = b.capacity;
  info.renderChannels = impl_->cfg.outChannels;
  info.path = b.path;
  info.quality = b.quality;
  info.kernelCap = b.kernelCap;
  // One block's values (seqlock, BinauralPublishInfo): retry while a write is in progress or when one
  // happened during the read; acquire loads, so the second count is read after the fields (F-2).
  for (std::uint32_t i = 0;; ++i) {
    const std::uint32_t s1 = b.infoSeq.load(std::memory_order_acquire);
    if ((s1 & 1u) == 0u) {
      info.requested = b.infoRequested.load(std::memory_order_acquire);
      info.modeWeight = std::bit_cast<float>(b.infoModeWeight.load(std::memory_order_acquire));
      info.voiceLimit = b.infoVoiceLimit.load(std::memory_order_acquire);
      info.voicesBinaural = b.infoVoicesBinaural.load(std::memory_order_acquire);
      info.voicesFull = b.infoVoicesFull.load(std::memory_order_acquire);
      info.kernelPeak = b.infoKernelPeak.load(std::memory_order_acquire);
      if (b.infoSeq.load(std::memory_order_acquire) == s1) break;
    }
    if (i >= 64u) std::this_thread::yield();
  }
  return info;
}

void System::SetSpatialModeForTesting(bool binaural, std::uint32_t voiceLimit, float fadeSeconds) noexcept {
  Impl& im = *impl_;
  BinauralPriv& b = im.bin;
  b.pinned = 1u;
  b.modeTarget = binaural && b.path != SND_BINAURAL_PATH_NONE ? 1u : 0u;
  float fade = std::isfinite(fadeSeconds) ? std::clamp(fadeSeconds, 0.0f, 10.0f) : 0.0f;
  SetModeStep(im, static_cast<std::uint32_t>(std::lround(static_cast<double>(fade) * im.cfg.sampleRate)));
  if (voiceLimit != 0xFFFFFFFFu) b.limit = std::min(voiceLimit, b.capacity);
}

float System::BinauralWeightForTesting(snd_playback_handle playback) const noexcept {
  const Impl& im = *impl_;
  const BinauralPriv& b = im.bin;
  if (b.path != SND_BINAURAL_PATH_VOICE) return 0.0f;
  const HandleRef h = HandleRef::FromValue(playback.value);
  const schema::Tables& t = im.tables;
  if (h.IsNone() || h.slot >= im.cfg.maxPlaybacks || t.Playback.rows.generation[h.slot] != h.generation) return 0.0f;
  for (std::uint32_t r = 0; r < im.cfg.realTotal; ++r) {
    if (!base::rows::IsLive(t.RealVoice.rows, r)) continue;
    const SlotIndex v = t.RealVoice.col.voiceSlot[r];
    const std::uint32_t d = base::rows::DenseOf(t.Voice.rows, v);
    if (d == kNoSlot || t.Voice.col.realSlot[d] != r || t.Voice.col.playbackSlot[d] != h.slot) continue;
    return b.swap[r];
  }
  return 0.0f;
}

}  // namespace snd::core
