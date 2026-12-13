// System 9: Render (design 4 steps 5-6, 2.3, 3.4; D-43, D-44).
//
// Serial part (audio thread):
//   - releases held voices once the RT pool is quiescent (D-43),
//   - initialises Render-owned columns of new voices and the render state of
//     new real assignments (playhead from Voice, resampler pool slot = real
//     slot, voice filter, pan),
//   - copies every per-block input of a voice into its item (ItemInput): rate
//     ratios (pitch x source rate / internal rate, clamped to
//     Config.maxPitchRatio), gain ramp (incl. the steal / devirtualise fade),
//     target pan matrix (basic 3D: azimuth of the nearest listener, spread and
//     2D/3D blend from the distance curves; 2D: balance with constant power),
//     filter target, accumulator segment (one per bus run inside a chunk).
// Chunks (RT workers or the audio thread): source RenderBatch per kind run,
// resampling of source-rate kinds (dsp), the voice filter, gain + pan into
// the chunk's bus accumulator. A chunk touches only its items, its
// accumulators, its thread arena and the render state of its voices.
// After the chunks: late chunks hold their voices (Voice.renderHold) and fade
// their last output (D-15); virtual voices advance (AdvanceVirtual); MixBuses.
//
// Parallel rendering only when IsQuiescent() was true at the block start; the
// set the block uses alternates with the last parallel block (frame.cpp).
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

#include "access.hpp"
#include "binaural_host.hpp"
#include "core_impl.hpp"
#include "markers.hpp"
#include "snd/platform/clock.hpp"

namespace snd::core {

namespace {

constexpr schema::SystemId kSys = schema::SystemId::Render;
constexpr float kPi = 3.14159265358979f;

struct RenderCtx {
  Impl* im;
  RenderSet* set;
  source::BlockInfo block;
  std::uint32_t lod;
  std::uint32_t reserved;
};

float* SegBuffer(const Impl& im, RenderSet& set, std::uint32_t chunk, std::uint32_t seg) noexcept {
  return set.accum + (std::size_t{chunk} * im.cfg.segmentsPerChunk + seg) * kMaxChannels * im.cfg.blockFrames;
}

std::uint8_t* ResamplerState(const Impl& im, SlotIndex real) noexcept {
  return im.rd.resamplerPool + im.cfg.resamplerSlotBytes * real;
}

// Identity-ish routing for channel counts the dsp layouts do not cover.
void PlainMatrix(std::uint32_t in, std::uint32_t out, PanMatrix* m) noexcept {
  dsp::ClearPanMatrix(m);
  if (out == 0u) return;
  const std::uint32_t inCount = in < kMaxChannels ? in : kMaxChannels;
  const std::uint32_t last = (out < kMaxChannels ? out : kMaxChannels) - 1u;
  for (std::uint32_t i = 0; i < inCount; ++i) m->gain[i][i < last ? i : last] = 1.0f;
}

void PanFor(const Impl& im, const VoiceStatic& vs, float pan, std::uint32_t outChannels, const float* azimuth, float spread,
            float blend3d, PanMatrix* m) noexcept {
  dsp::SpeakerLayout outLayout = dsp::SpeakerLayout::Stereo;
  const bool outKnown = dsp::LayoutForChannels(outChannels, &outLayout);
  dsp::SpeakerLayout inLayout = dsp::SpeakerLayout::Stereo;
  const bool inKnown = dsp::LayoutForChannels(vs.channels, &inLayout);
  if (!outKnown || !inKnown) {
    PlainMatrix(vs.channels, outChannels, m);
    return;
  }
  PanMatrix p2{};
  dsp::ComputeStereoPanMatrix(vs.channels, outLayout, pan, dsp::PanLaw::ConstantPower, &p2);
  if (azimuth == nullptr || blend3d <= 0.0f) {
    *m = p2;
    return;
  }
  PanMatrix p3{};
  dsp::ComputePanMatrix(vs.channels, outLayout, *azimuth, spread, &p3);
  if (blend3d >= 1.0f) {
    *m = p3;
    return;
  }
  dsp::LerpPanMatrix(p2, p3, blend3d, m);
  (void)im;
}

void SpatialMatrix(const Impl& im, const VoiceStatic& vs, const VoiceSpatialMix& mix, float pan,
                   std::uint32_t channels, PanMatrix& matrix, PanMatrix* seatMatrices) noexcept {
  if (mix.count == 0) {
    PanFor(im, vs, pan, channels, nullptr, 0, 0, &matrix);
    return;
  }
  for (unsigned i = 0; i < mix.count; ++i) {
    const ListenerContribution& item = mix.listeners[i];
    PanMatrix part{};
    PanFor(im, vs, pan, channels, &item.azimuth, item.spread, item.blend, &part);
    seatMatrices[i] = part;
    if (mix.count == 1) { matrix = part; return; }
    for (unsigned c = 0; c < vs.channels; ++c)
      for (unsigned o = 0; o < channels; ++o) matrix.gain[c][o] += part.gain[c][o] * item.weight;
  }
}

unsigned Segment(ChunkInfo& ci, ChunkSeg* segs, SlotIndex bus, unsigned channels) noexcept {
  for (unsigned i = 0; i < ci.segCount; ++i) if (segs[i].bus == bus) return i;
  segs[ci.segCount] = ChunkSeg{bus, channels};
  return ci.segCount++;
}

SlotIndex CurveSendBus(const Impl& im, const BankRecord* rec, unsigned event) noexcept {
  if (!rec || event >= rec->view->Rows(bf::chunk::EVNT)) return kNoSlot;
  const auto& view = *rec->view;
  const auto row = view.Column<bk::col::EVNT_bus>()[event];
  if (row >= rec->busCount || !view.Column<bk::col::BUSS_sendCount>()[row]) return kNoSlot;
  const auto first = view.Column<bk::col::BUSS_sendFirst>()[row];
  if (first >= view.Rows(bf::chunk::SEND)) return kNoSlot;
  const auto target = view.Column<bk::col::SEND_targetBus>()[first];
  if (target >= rec->busCount || !base::rows::IsLive(im.tables.Bus.rows, rec->busSlot[target])) return kNoSlot;
  return rec->busSlot[target];
}

// Different seats can hear different zones. Combine each seat's strongest zones
// by its contribution to the voice, then retain at most four individual zones.
void ListenerZones(const Impl& im, const VoiceSpatialMix& mix, ZoneSend (&selected)[kMaxZones]) noexcept {
  if (mix.count == 1) {
    std::copy_n(im.dp.zones[mix.dominant], kMaxZones, selected);
    return;
  }
  ZoneSend candidates[SND_MAX_LISTENERS * kMaxZones]{};
  unsigned count = 0;
  for (unsigned l = 0; l < mix.count; ++l) {
    const auto& seat = mix.listeners[l];
    if (seat.weight <= 0) continue;
    for (const auto& zone : im.dp.zones[seat.listener]) {
      if (!zone.amount) break;
      unsigned at = 0;
      while (at < count && candidates[at].emitter != zone.emitter) ++at;
      if (at == count) candidates[count++] = {zone.bus, zone.emitter, 0};
      candidates[at].amount += seat.weight * zone.amount;
    }
  }
  for (unsigned i = 0; i < count; ++i) {
    auto zone = candidates[i];
    for (auto& current : selected) {
      if (zone.amount > current.amount || (zone.amount == current.amount && zone.emitter < current.emitter)) {
        std::swap(current, zone);
        if (zone.amount == 0) break;
      }
    }
  }
}

void ScaleMatrix(const PanMatrix& in, float g, PanMatrix* out) noexcept {
  *out = in;
  dsp::ScalePanMatrix(out, g);
}

// --- chunk function (RT workers / audio thread) ---------------------------------
void PostProcessItem(Impl& im, RenderSet& set, const source::RenderItem& it, ItemInput& in, std::uint32_t chunk,
                     float* const* voiceOut, schema::Tables& t) noexcept {
  const std::uint32_t frames = im.cfg.blockFrames;
  const SlotIndex r = it.realSlot;
  // D-132: heavy voice effects run after the voice filter and before the envelopes, so the
  // envelopes (stop / steal fades, sample-accurate stop) also end the effect output (D-134).
  const bool vfx = in.vfxSlot != 0u;
  if (vfx) {
    if (in.filterActive != 0u) {
      dsp::VoiceFilterProcess(t.RealVoice.col.filterState[r], voiceOut, in.channels, frames, in.filter, im.cfg.sampleRate);
    }
    VfxProcess(im, in.vfxSlot - 1u, voiceOut, in.channels);
  }
  // Release envelope (sample accurate): 1 before the release starts, linear to 0 at stopClock.
  if (in.releaseActive != 0u) {
    for (std::uint32_t f = 0; f < frames; ++f) {
      float e = (static_cast<float>(in.releaseStop) - static_cast<float>(f)) / in.releaseFrames;
      if (e >= 1.0f) continue;
      e = e < 0.0f ? 0.0f : e;
      for (std::uint32_t c = 0; c < in.channels; ++c) voiceOut[c][f] *= e;
    }
  }
  // Assignment fade (D-15: steal fade out, devirtualise / hold-release fade in), per sample.
  if (in.fadeActive != 0u) {
    for (std::uint32_t f = 0; f < frames; ++f) {
      float e = in.fade0 + in.fadeDelta * static_cast<float>(f + 1u);
      e = e < 0.0f ? 0.0f : (e > 1.0f ? 1.0f : e);
      for (std::uint32_t c = 0; c < in.channels; ++c) voiceOut[c][f] *= e;
    }
  }
  // Stage 3 (group 4): fade toward the clip's end (CLIP.fadeOutMs), per sample.
  if (in.endFadeActive != 0u) {
    for (std::uint32_t f = in.endFadeFrom; f < frames; ++f) {
      float e = in.endFade0 + in.endFadeDelta * static_cast<float>(f - in.endFadeFrom);
      e = e < 0.0f ? 0.0f : (e > 1.0f ? 1.0f : e);
      for (std::uint32_t c = 0; c < in.channels; ++c) voiceOut[c][f] *= e;
    }
  }
  if (in.fadeInActive != 0u) {  // D-146: the play's fade-in
    for (std::uint32_t f = in.fadeInFrom; f < frames; ++f) {
      double e = in.fadeIn0 + in.fadeInDelta * static_cast<double>(f - in.fadeInFrom);
      const float g = e >= 1.0 ? 1.0f : static_cast<float>(e);
      for (std::uint32_t c = 0; c < in.channels; ++c) voiceOut[c][f] *= g;
    }
  }
  if (in.clipEnds != 0u) in.status.ended = 1u;  // D-142: the last pass of a counted loop ended
  // Sample-accurate stop: silence after frameEnd.
  if (in.frameEnd < frames) {
    for (std::uint32_t c = 0; c < in.channels; ++c) std::memset(voiceOut[c] + in.frameEnd, 0, sizeof(float) * (frames - in.frameEnd));
  }
  if (in.filterActive != 0u && !vfx) {
    dsp::VoiceFilterProcess(t.RealVoice.col.filterState[r], voiceOut, in.channels, frames, in.filter, im.cfg.sampleRate);
  }
  // Stop both paths after all shared stateful processing (finite loops and scheduled stops).
  auto cut = [&](float* const* buffers) {
    if (in.frameEnd < frames) {
      for (unsigned c = 0; c < in.channels; ++c)
        std::memset(buffers[c] + in.frameEnd, 0, sizeof(float) * (frames - in.frameEnd));
    }
  };
  if (in.filterActive && !vfx && (in.spatialFilter || in.sends || in.removedCount)) cut(voiceOut);
  PathHistory& history = im.rd.paths[r];
  const bool fresh = (in.flags & kItemInitPan) != 0u;
  if (fresh) {
    dsp::VoiceFilterInit(history.directFilter, FilterTarget{in.directLp, 0});
    dsp::VoiceFilterInit(history.sendFilter, FilterTarget{in.sendLp, 0});
    history.directGain = in.directGain;
  }
  float* wet[kMaxChannels];
  for (unsigned c = 0; c < in.channels; ++c) wet[c] = voiceOut[c];
  if (in.sends || in.removedCount) {
    if (in.sendLp < dsp::kVoiceLowpassOffHz || !dsp::VoiceFilterIsOpen(history.sendFilter, im.cfg.sampleRate)) {
      float* memory = im.rd.sendInput + std::size_t{r} * im.cfg.maxVoiceChannels * frames;
      for (unsigned c = 0; c < in.channels; ++c) {
        wet[c] = memory + std::size_t{c} * frames;
        std::memcpy(wet[c], voiceOut[c], sizeof(float) * frames);
      }
      dsp::VoiceFilterProcess(history.sendFilter, wet, in.channels, frames, FilterTarget{in.sendLp, 0}, im.cfg.sampleRate);
      cut(wet);
    }
  }
  for (unsigned j = 0; j < in.sends; ++j) {
    const auto& route = in.aux[j];
    PanMatrix old{}, next{};
    if (fresh) ScaleMatrix(route.pan, in.gain0, &old);
    else {
      for (unsigned n = 0; n < history.sends; ++n) {
        const auto& previous = history.previous[n];
        if (previous.bus == route.bus && previous.generation == route.generation) {
          ScaleMatrix(previous.pan, in.gain0, &old);
          break;
        }
      }
    }
    ScaleMatrix(route.pan, in.gain1, &next);
    float* output[kMaxChannels];
    float* segment = SegBuffer(im, set, chunk, route.segment);
    for (unsigned c = 0; c < route.channels; ++c) output[c] = segment + std::size_t{c} * frames;
    dsp::ApplyPanMatrix(wet, in.channels, output, route.channels, frames, old, next, true);
  }
  for (unsigned j = 0; j < in.removedCount; ++j) {
    const auto removed = in.removed[j];
    const auto& previous = history.previous[removed.previous];
    PanMatrix old{}, silent{};
    ScaleMatrix(previous.pan, in.gain0, &old);
    float* output[kMaxChannels];
    float* segment = SegBuffer(im, set, chunk, removed.segment);
    for (unsigned c = 0; c < previous.channels; ++c) output[c] = segment + std::size_t{c} * frames;
    dsp::ApplyPanMatrix(wet, in.channels, output, previous.channels, frames, old, silent, true);
  }
  if (history.sends && !in.sends) dsp::VoiceFilterInit(history.sendFilter, FilterTarget{in.sendLp, 0});
  history.sends = in.sends;
  for (unsigned j = 0; j < in.sends; ++j) history.previous[j] = in.aux[j];
  if (in.directLp < dsp::kVoiceLowpassOffHz || !dsp::VoiceFilterIsOpen(history.directFilter, im.cfg.sampleRate)) {
    dsp::VoiceFilterProcess(history.directFilter, voiceOut, in.channels, frames, FilterTarget{in.directLp, 0}, im.cfg.sampleRate);
    cut(voiceOut);
  }
  PanMatrix from{}, to{};
  const PanMatrix& prev = (in.flags & kItemInitPan) != 0u ? in.pan : t.RealVoice.col.panMatrix[r];
  ScaleMatrix(prev, in.gain0 * history.directGain, &from);
  ScaleMatrix(in.pan, in.gain1 * in.directGain, &to);
  const float directGain0 = history.directGain;  // WP-06: the binaural gain ramps like the matrix
  history.directGain = in.directGain;
  float* seg = SegBuffer(im, set, chunk, in.segment);
  float* outPtr[kMaxChannels];
  for (std::uint32_t c = 0; c < in.outChannels; ++c) outPtr[c] = seg + std::size_t{c} * frames;
  dsp::ApplyPanMatrix(voiceOut, in.channels, outPtr, in.outChannels, frames, from, to, true);
  for (std::uint32_t o = 0; o < in.outChannels; ++o) {
    float v = 0.0f;
    for (std::uint32_t i = 0; i < in.channels; ++i) v += voiceOut[i][frames - 1u] * to.gain[i][o];
    in.tail[o] = v;
  }
  BinauralPostProcess(im, in, r, voiceOut, outPtr, in.gain0 * directGain0, in.gain1 * in.directGain);  // WP-06
  t.RealVoice.col.panMatrix[r] = in.pan;
  in.status.late = 0u;
  t.RealVoice.col.renderStatus[r] = in.status;
}

void RenderRun(Impl& im, RenderSet& set, std::uint32_t chunk, std::uint32_t first, std::uint32_t count,
               source::Scratch& scratch, std::uint32_t generation, const source::BlockInfo& block,
               std::uint32_t lod) noexcept {
  schema::Tables& t = im.tables;
  const SourceKind kind = static_cast<SourceKind>(set.inputs[first].kind);
  source::ISourceKind* src = im.kinds[static_cast<std::size_t>(kind)];
  const std::uint32_t frames = im.cfg.blockFrames;
  std::uint32_t i = first;
  while (i < first + count) {
    // Sub-batch: as many items as the thread arena holds at once.
    const std::size_t mark = scratch.used;
    std::uint32_t j = i;
    for (; j < first + count; ++j) {
      source::RenderItem& it = set.items[j];
      ItemInput& in = set.inputs[j];
      float** ptrs = static_cast<float**>(scratch.Take(sizeof(float*) * kMaxChannels, 16));
      if (ptrs == nullptr) break;
      bool ok = true;
      if ((in.flags & kItemSourceRate) != 0u) {
        std::uint8_t* rs = ResamplerState(im, it.realSlot);
        const std::uint32_t outFrames = frames - in.frameOffset;
        const std::uint32_t n = dsp::ResamplerInputFrames(rs, outFrames, in.ratio0, in.ratio1);
        const std::uint32_t pad = dsp::ResamplerPadFrames(dsp::ResamplerGetQuality(rs), im.cfg.maxPitchRatio);
        for (std::uint32_t c = 0; c < in.channels && ok; ++c) {
          float* b = static_cast<float*>(scratch.Take(sizeof(float) * (pad + n)));
          if (b == nullptr) {
            ok = false;
            break;
          }
          std::memset(b + pad, 0, sizeof(float) * n);
          ptrs[c] = b + pad;
        }
        it.frameOffset = 0;
        it.framesRequested = n;
      } else {
        for (std::uint32_t c = 0; c < in.channels && ok; ++c) {
          float* b = static_cast<float*>(scratch.Take(sizeof(float) * frames));
          if (b == nullptr) {
            ok = false;
            break;
          }
          std::memset(b, 0, sizeof(float) * frames);
          ptrs[c] = b;
        }
        it.frameOffset = in.frameOffset;
        it.framesRequested = frames - in.frameOffset;
      }
      if (!ok) break;
      it.channels = in.channels;
      it.out = ptrs;
      it.playhead = &t.RealVoice.col.playhead[it.realSlot];
    }
    if (j == i) {  // not even one item fits: silence, reported as starved (3.3)
      set.inputs[i].status = VoiceRenderStatus{0, 1, 0, 0, 0};
      t.RealVoice.col.renderStatus[set.items[i].realSlot] = set.inputs[i].status;
      for (std::uint32_t o = 0; o < kMaxChannels; ++o) set.inputs[i].tail[o] = 0.0f;
      scratch.used = mark;
      ++i;
      continue;
    }
    VoiceRenderStatus* status = static_cast<VoiceRenderStatus*>(scratch.Take(sizeof(VoiceRenderStatus) * (j - i), 16));
    if (status == nullptr) {
      scratch.used = mark;
      for (std::uint32_t k = i; k < j; ++k) {
        set.inputs[k].status = VoiceRenderStatus{0, 1, 0, 0, 0};
        t.RealVoice.col.renderStatus[set.items[k].realSlot] = set.inputs[k].status;
      }
      i = j;
      continue;
    }
    for (std::uint32_t k = 0; k < j - i; ++k) status[k] = VoiceRenderStatus{};
    if (src != nullptr) {
      source::RenderBatch b{};
      b.kind = kind;
      b.lodLevel = static_cast<std::uint8_t>(lod);
      b.count = j - i;
      b.items = set.items + i;
      b.block = block;
      b.scratch = &scratch;
      b.chunkIndex = chunk;
      b.chunkGeneration = generation;
      src->RenderBatch(b, status);
    }
    for (std::uint32_t k = i; k < j; ++k) {
      source::RenderItem& it = set.items[k];
      ItemInput& in = set.inputs[k];
      in.status = status[k - i];
      const std::size_t itemMark = scratch.used;
      const std::uint32_t channels = in.channels;  // one count for the loops below
      float* voiceOut[kMaxChannels];
      if ((in.flags & kItemSourceRate) != 0u) {
        bool ok = true;
        for (std::uint32_t c = 0; c < channels; ++c) {
          voiceOut[c] = static_cast<float*>(scratch.Take(sizeof(float) * frames));
          if (voiceOut[c] == nullptr) ok = false;
        }
        if (!ok) {
          scratch.used = itemMark;
          in.status.starved = 1u;
          t.RealVoice.col.renderStatus[it.realSlot] = in.status;
          continue;
        }
        std::uint8_t* rs = ResamplerState(im, it.realSlot);
        const std::uint32_t pad = dsp::ResamplerPadFrames(dsp::ResamplerGetQuality(rs), im.cfg.maxPitchRatio);
        float* inBase[kMaxChannels];
        float* outAt[kMaxChannels];
        for (std::uint32_t c = 0; c < channels; ++c) {
          inBase[c] = it.out[c] - pad;
          if (in.frameOffset != 0u) std::memset(voiceOut[c], 0, sizeof(float) * in.frameOffset);
          outAt[c] = voiceOut[c] + in.frameOffset;
        }
        dsp::ResamplerProcess(rs, inBase, it.framesRequested, outAt, frames - in.frameOffset, in.ratio0, in.ratio1);
      } else {
        for (std::uint32_t c = 0; c < channels; ++c) voiceOut[c] = it.out[c];
      }
      PostProcessItem(im, set, it, in, chunk, voiceOut, t);
      scratch.used = itemMark;
    }
    scratch.used = mark;
    i = j;
  }
}

void ChunkFn(void* p, const jobs::RtChunkContext& c) noexcept {
  RenderCtx& ctx = *static_cast<RenderCtx*>(p);
  Impl& im = *ctx.im;
  RenderSet& set = *ctx.set;
  const ChunkInfo& ci = set.chunks[c.chunkIndex];
  // Zero this chunk's accumulator segments.
  for (std::uint32_t s = 0; s < ci.segCount; ++s) {
    const ChunkSeg& seg = set.segs[c.chunkIndex * im.cfg.segmentsPerChunk + s];
    std::memset(SegBuffer(im, set, c.chunkIndex, s), 0, sizeof(float) * seg.channels * im.cfg.blockFrames);
  }
  source::Scratch& scratch = *c.scratch;
  const std::size_t base = scratch.used;
  std::uint32_t i = ci.firstItem;
  const std::uint32_t end = ci.firstItem + ci.itemCount;
  while (i < end) {
    std::uint32_t j = i + 1u;
    while (j < end && set.inputs[j].kind == set.inputs[i].kind) ++j;
    RenderRun(im, set, c.chunkIndex, i, j - i, scratch, c.generation, ctx.block, ctx.lod);
    scratch.used = base;
    i = j;
  }
}

void TakeLookahead(Impl& im, SlotIndex v, const VoiceStatic& vs, Playhead& ph) noexcept;

// Initial render state of a new real assignment (serial: the voice is in no running chunk).
void InitRenderState(Impl& im, SlotIndex r, SlotIndex v, std::uint32_t vd, const VoiceStatic& vs, bool sourceRate) noexcept {
  schema::Tables& t = im.tables;
  // D-140 "restart": the promoted voice starts again at its start frame, at full level.
  const bool restart = (vs.flags & kVsRestartReturn) != 0u;
  if (restart) im.ev.vs[v].flags &= ~kVsRestartReturn;
  Playhead ph = restart ? Playhead{vs.startFrame, 0u, 0u} : SND_W(Voice_playhead)[vd];
  if (restart) {
    im.rd.voiceLookahead[v] = 0.0;
  } else {
    TakeLookahead(im, v, vs, ph);  // continue where the output was (D-140)
    SND_W(Voice_playhead)[vd] = ph;
  }
  t.RealVoice.col.playhead[r] = ph;
  t.RealVoice.col.renderStatus[r] = VoiceRenderStatus{};
  dsp::VoiceFilterInit(t.RealVoice.col.filterState[r], SND_R(Voice_filterTarget)[vd]);
  if (sourceRate) {
    const dsp::ResamplerQuality q = im.rd.lod >= 2u ? dsp::kResamplerLight : dsp::kResamplerHigh;
    dsp::ResamplerInit(ResamplerState(im, r), q, vs.channels, im.cfg.maxPitchRatio);
    if (vs.sourceKind == static_cast<unsigned>(SourceKind::Granular))
      dsp::ResamplerSetFraction(ResamplerState(im, r), ph.fraction);
  }
  im.rd.stateChannels[r] = vs.channels;
  // The previous owner's last output must not be faded into a bus by this voice.
  for (std::uint32_t o = 0; o < kMaxChannels; ++o) im.rd.tail[std::size_t{r} * kMaxChannels + o] = 0.0f;
  im.rd.tailBus[r] = kNoSlot;
  im.rd.tailChannels[r] = 0u;
  // Fresh starts begin at full level (sample-accurate start); devirtualised voices fade in (D-15).
  const bool fresh = ph.frame == vs.startFrame && ph.loopCount == 0u && ph.fraction == 0u;
  im.rd.fade[r] = fresh ? 1.0f : 0.0f;
}

// Stage 3 (group 4), D-142 / CLIP.fadeOutMs: source frames played since the voice's start
// frame (loops unrolled: the loop region [loopStartFrame, loopEndFrame) of a counted loop).
double PlayedSourceFrames(const VoiceStatic& vs, const Playhead& ph) noexcept {
  const double pos = static_cast<double>(ph.frame) + static_cast<double>(ph.fraction) * (1.0 / 4294967296.0);
  const double start = static_cast<double>(vs.startFrame);
  if (vs.loopEndFrame == 0u || ph.loopCount == 0u) return pos - start;
  const double lb = static_cast<double>(vs.loopStartFrame), le = static_cast<double>(vs.loopEndFrame);
  return (le - start) + static_cast<double>(ph.loopCount - 1u) * (le - lb) + (pos - lb);
}

// The source position a voice that stops being real resumes from: its playhead is the
// frames the source handed to the resampler, which reads ResamplerLookaheadFrames ahead of
// the output; the output position is that minus the look-ahead noted at its last render
// (Render (e)). Applied once, when the voice is next advanced virtually or re-assigned, so
// "continue" (D-140) and the markers of virtual voices follow the timeline that was heard.
void TakeLookahead(Impl& im, SlotIndex v, const VoiceStatic& vs, Playhead& ph) noexcept {
  double la = im.rd.voiceLookahead[v];
  im.rd.voiceLookahead[v] = 0.0;
  if (la == 0.0 || (la < 0.0 && vs.sourceKind != static_cast<unsigned>(SourceKind::Granular))) return;
  double pos = static_cast<double>(ph.frame) + static_cast<double>(ph.fraction) * (1.0 / 4294967296.0) - la;
  if (vs.loopEndFrame != 0u && ph.loopCount != 0u && pos < static_cast<double>(vs.loopStartFrame)) {
    pos += static_cast<double>(vs.loopEndFrame - vs.loopStartFrame);  // back across the wrap
    --ph.loopCount;
  }
  if (pos < 0.0) pos = 0.0;
  const double fl = std::floor(pos);
  ph.frame = static_cast<std::uint64_t>(fl);
  ph.fraction = static_cast<std::uint32_t>((pos - fl) * 4294967296.0);
}

// The resampler integrates pitch in Q32, including the slope across this block.
// Split the product to retain fractional carries even across many held blocks.
void AdvanceGrainClock(Playhead& ph, std::uint32_t frames, float start, float end, float maxRatio,
                       std::uint64_t blocks = 1) noexcept {
  const auto delta = dsp::ResamplerAdvanceQ32(frames, start, end, maxRatio);
  const std::uint64_t frac = static_cast<std::uint32_t>(delta);
  const auto low = frac * static_cast<std::uint32_t>(blocks) + ph.fraction;
  ph.frame += (delta >> 32) * blocks + frac * (blocks >> 32) + (low >> 32);
  ph.fraction = static_cast<std::uint32_t>(low);
}

// Posts the markers of an effect clip (markers.hpp) crossed while the voice's played
// position moves over [from, to); clockOf(played) gives the clock of the crossing.
template <class ClockOf>
void PostMarkers(Impl& im, SlotIndex v, std::uint32_t d, double from, double to, ClockOf&& clockOf) noexcept {
  const VoiceStatic& vs = im.ev.vs[v];
  if (vs.markerCount == 0u) return;
  if (vs.playFrames != 0u && to > static_cast<double>(vs.playFrames)) to = static_cast<double>(vs.playFrames);
  const schema::Tables& t = im.tables;
  const SlotIndex pb = SND_R(Voice_playbackSlot)[d];
  const std::uint64_t handle = pb < im.cfg.maxPlaybacks ? HandleRef{pb, t.Playback.rows.generation[pb]}.Value() : 0u;
  ForEachMarkerCrossing(vs.markerFrames, vs.markerCount, vs.startFrame, vs.loopStartFrame, vs.loopEndFrame, from, to,
                        [&](std::uint32_t k, double played) {
                          const std::uint32_t before0 = im.eventCount;
                          PostEvent(im, notify::EventType::Marker, vs.markerIds[k], handle);
                          if (im.eventCount != before0) im.events[im.eventCount - 1u].clock = clockOf(played);
                        });
}

// The clip's timeline in this block (source-rate asset voices). Output frame i (from
// frameOffset) is the source position pos(i) = pos0 + i r0 + (r1 - r0) i (i - 1) / (2 n)
// (dsp resampler: ratio(i) = r0 + (r1 - r0) i / n), pos0 = played frames + the resampler's
// pending offset (the frames it read ahead). From it, sample by sample:
//  - D-142: a counted loop is cut at the end of its last pass (frameEnd; the chunk reports `ended`);
//  - CLIP.fadeOutMs: the last F = fadeOutMs frames of the clip (end - F .. end - 1) fade
//    linearly from 1 to 0, reaching 0 on the last frame;
//  - markers: a marker at played position p is reported at the first output frame with
//    pos(i) >= p (exact at ratio 1, within a frame otherwise).
void ClipTimeline(Impl& im, const VoiceStatic& vs, SlotIndex v, std::uint32_t d, SlotIndex r, ItemInput& in) noexcept {
  const bool cut = vs.loopEndFrame != 0u && vs.playFrames != 0u;  // a counted loop
  const bool fade = vs.endFadeSeconds > 0.0f && vs.playFrames != 0u;
  if ((!cut && !fade && vs.markerCount == 0u) || (in.flags & kItemSourceRate) == 0u) return;
  const std::uint32_t frames = im.cfg.blockFrames;
  if (in.frameOffset >= frames) return;
  const std::uint32_t n = frames - in.frameOffset;
  double pos0 = PlayedSourceFrames(vs, im.tables.RealVoice.col.playhead[r]);
  if ((in.flags & kItemInitPan) == 0u) pos0 += dsp::ResamplerPendingOffset(im.rd.resamplerPool + im.cfg.resamplerSlotBytes * r);
  const double r0 = in.ratio0, r1 = in.ratio1;
  auto posAt = [&](double i) noexcept { return pos0 + i * r0 + (r1 - r0) * i * (i - 1.0) / (2.0 * n); };
  const double end = static_cast<double>(vs.playFrames);
  if (fade) {
    double fadeFrames = std::floor(static_cast<double>(vs.endFadeSeconds) * vs.sourceRate + 0.5);
    if (fadeFrames > end) fadeFrames = end;
    if (fadeFrames >= 2.0 && posAt(n) > end - fadeFrames) {
      // env(p) = (end - 1 - p) / (F - 1), clamped per sample; p is linear over the block
      // (the ratio ramp's curvature is far below a frame).
      in.endFadeActive = 1u;
      in.endFadeFrom = in.frameOffset;
      in.endFade0 = static_cast<float>((end - 1.0 - pos0) / (fadeFrames - 1.0));
      in.endFadeDelta = static_cast<float>(-(posAt(n) - pos0) / n / (fadeFrames - 1.0));
    }
  }
  if (cut && posAt(n) >= end) {
    std::uint32_t i = 0;
    while (i < n && posAt(i) < end) ++i;
    const std::uint32_t at = in.frameOffset + i;
    if (at < in.frameEnd) in.frameEnd = at;
    in.clipEnds = 1u;
  }
  if (vs.markerCount != 0u) {
    const ClockSample base = im.clock + in.frameOffset;
    PostMarkers(im, v, d, posAt(0.0), posAt(n), [&](double p) noexcept {
      std::uint32_t i = 0;
      while (i < n && posAt(i) < p - 1e-9) ++i;
      return base + i;
    });
  }
}

// Adds this block's part of the D-15 fade of a held voice's last output.
void FadeTail(Impl& im, SlotIndex r, std::uint32_t frames) noexcept {
  RenderPriv& rd = im.rd;
  schema::Tables& t = im.tables;
  const std::uint32_t total = im.cfg.shortFadeFrames == 0u ? 1u : im.cfg.shortFadeFrames;
  std::uint32_t left = rd.tailFadeLeft[r];
  const std::uint32_t n = left < frames ? left : frames;
  SlotIndex bus = RoutedBus(im, rd.tailFadeBus[r]);
  if (bus != kNoSlot && !base::rows::IsLive(t.Bus.rows, bus)) bus = kNoSlot;  // freed meanwhile
  float* dst = bus == kNoSlot ? rd.outBuf : rd.busBuf + std::size_t{bus} * kMaxChannels * frames;
  const float* tail = rd.tailFade + std::size_t{r} * kMaxChannels;
  const std::uint32_t done = total - left;
  for (std::uint32_t o = 0; o < rd.tailFadeChannels[r] && o < kMaxChannels; ++o) {
    const float v0 = tail[o];
    for (std::uint32_t f = 0; f < n; ++f) {
      dst[std::size_t{o} * frames + f] += v0 * (1.0f - static_cast<float>(done + f + 1u) / static_cast<float>(total));
    }
  }
  rd.tailFadeLeft[r] = left - n;
}

}  // namespace

void Render(Impl& im) noexcept {
  schema::Tables& t = im.tables;
  RenderPriv& rd = im.rd;
  if (im.routesPending) {
    for (SlotIndex r = 0; r < im.cfg.realTotal; ++r) {
      if (rd.tailBus[r] != kNoSlot) rd.tailBus[r] = im.retiredRoutes[rd.tailBus[r]];
      if (rd.tailFadeBus[r] != kNoSlot) rd.tailFadeBus[r] = im.retiredRoutes[rd.tailFadeBus[r]];
    }
    im.routesPending = false;
  }
  RenderSet& set = rd.sets[rd.currentSet];
  const std::uint32_t frames = im.cfg.blockFrames;
  const ClockSample blockEnd = im.clock + frames;
  const schema::TableRows& vr = t.Voice.rows;
  Playhead* vPlayhead = SND_W(Voice_playhead);
  VoiceRenderStatus* vStatus = SND_W(Voice_renderStatus);
  VoiceRenderHold* vHold = SND_W(Voice_renderHold);
  const SlotIndex* vReal = SND_R(Voice_realSlot);
  im.profile.heldVoices = 0;

  // a) New voices: Render-owned columns. Held voices: release once quiescent (D-43).
  for (std::uint32_t d = 0; d < vr.count; ++d) {
    const SlotIndex v = base::rows::SlotAt(vr, d);
    const VoiceStatic& vs = im.ev.vs[v];
    if (rd.voiceGen[v] != vs.generation) {
      rd.voiceGen[v] = vs.generation;
      rd.voicePlayed[v] = 0u;
      rd.voiceLookahead[v] = 0.0;
      vPlayhead[d] = Playhead{vs.startFrame, 0u, 0u};
      vStatus[d] = VoiceRenderStatus{};
      vHold[d] = VoiceRenderHold{};
      continue;
    }
    if (vHold[d].held != 0u) {
      if (im.blockQuiescent) {
        const SlotIndex r = vReal[d];
        if (r != kNoSlot && r < im.cfg.realTotal) {
          // D-43: the state is what the late chunk wrote; the voice also missed the
          // blocks it was held (and this one): advance it like a virtual voice to
          // catch up with the clock, then fade in from 0 (D-15) from the next block.
          const std::uint64_t missed = im.block > rd.holdBlock[v] ? im.block - rd.holdBlock[v] : 0u;
          source::ISourceKind* src = im.kinds[static_cast<std::size_t>(SND_R(Voice_sourceKind)[d])];
          const SlotIndex srcSlot = SND_R(Voice_sourceSlot)[d];
          if (missed != 0u && src != nullptr && srcSlot != kNoSlot) {
            float ratio = SND_R(Voice_pitch)[d].end *
                          ((vs.flags & kVsSourceRate) != 0u ? vs.sourceRate / static_cast<float>(im.cfg.sampleRate) : 1.0f);
            ratio = ratio > im.cfg.maxPitchRatio ? im.cfg.maxPitchRatio : ratio;
            auto& ph = t.RealVoice.col.playhead[r];
            source::AdvanceItem item{v, srcSlot, static_cast<std::uint32_t>(missed * frames), ratio, &ph};
            source::GrainOffsets held{};
            if (vs.sourceKind == static_cast<unsigned>(SourceKind::Granular)) {
              auto* rs = ResamplerState(im, r);
              rd.voiceLookahead[v] = -dsp::ResamplerPendingOffset(rs);
              TakeLookahead(im, v, vs, ph);
              AdvanceGrainClock(ph, frames, ratio, ratio, im.cfg.maxPitchRatio, missed);
              auto atEnd = [](Ramp ramp) { return Ramp{ramp.end, ramp.end}; };
              held = {atEnd(vs.grain.density), atEnd(vs.grain.lengthMs),
                      atEnd(vs.grain.position), atEnd(vs.grain.pitchJitterCents)};
              item.grain = &held;
              dsp::ResamplerReset(rs);
              dsp::ResamplerSetFraction(rs, ph.fraction);
            }
            VoiceRenderStatus st{};
            src->AdvanceVirtual(&item, 1u, &st);
            t.RealVoice.col.renderStatus[r] = st;
          }
          BinauralHoldReleased(im, r);  // WP-06: its kernel state is reset at the next render
          vPlayhead[d] = t.RealVoice.col.playhead[r];
          vStatus[d] = t.RealVoice.col.renderStatus[r];
          vStatus[d].late = 0u;
          rd.fade[r] = 0.0f;
        }
        vHold[d] = VoiceRenderHold{};
      } else {
        ++im.profile.heldVoices;
      }
    }
  }
  if (im.blockQuiescent) {
    rd.sets[0].inUseLate = 0u;
    rd.sets[1].inUseLate = 0u;
  }

  // b) Serial preparation of the items.
  VfxReleaseStale(im);  // D-133: slots of voices that left their real assignment go back
  BinauralSelect(im, set);  // WP-06: mode weight, thinning and kernel cap of this block
  const float rate = static_cast<float>(im.cfg.sampleRate);
  for (std::uint32_t c = 0; c < set.chunkCount; ++c) set.chunks[c].segCount = 0;
  for (std::uint32_t i = 0; i < set.itemCount; ++i) {
    source::RenderItem& it = set.items[i];
    ItemInput& in = set.inputs[i];
    const SlotIndex r = it.realSlot;
    const SlotIndex v = it.voiceSlot;
    const std::uint32_t d = base::rows::DenseOf(vr, v);
    const VoiceStatic& vs = im.ev.vs[v];
    const SourceKind kind = SND_R(Voice_sourceKind)[d];
    const bool sourceRate = (vs.flags & kVsSourceRate) != 0u;
    const RealVoiceAssign& as = SND_R(RealVoice_assign)[r];
    in = ItemInput{};
    in.kind = static_cast<std::uint32_t>(kind);
    in.channels = vs.channels;
    if (rd.lastAssign[r] != as.assignSeq) {
      rd.lastAssign[r] = as.assignSeq;
      InitRenderState(im, r, v, d, vs, sourceRate);
      in.flags |= kItemInitPan;
    }
    // Bus and accumulator segment.
    SlotIndex bus = RoutedBus(im, SND_R(Voice_busSlot)[d]);
    if (bus != kNoSlot && !base::rows::IsLive(t.Bus.rows, bus)) bus = rd.masterSlot;
    in.outChannels = bus == kNoSlot ? im.cfg.outChannels : im.busDefs[bus].channels;
    const std::uint32_t chunk = i / im.cfg.voicesPerChunk;
    ChunkInfo& ci = set.chunks[chunk];
    ChunkSeg* segs = set.segs + std::size_t{chunk} * im.cfg.segmentsPerChunk;
    in.segment = Segment(ci, segs, bus, in.outChannels);
    // Timing (4.4 sample-accurate start; stop of a released voice).
    const VoiceLifecycle& lc = SND_R(Voice_lifecycle)[d];
    in.frameOffset = lc.startClock > im.clock ? static_cast<std::uint32_t>(lc.startClock - im.clock) : 0u;
    in.frameEnd = frames;
    if (lc.state == static_cast<std::uint8_t>(VoiceStateId::Releasing)) {
      if (lc.stopClock < blockEnd) {
        in.frameEnd = lc.stopClock > im.clock ? static_cast<std::uint32_t>(lc.stopClock - im.clock) : 0u;
      }
      const float relFrames = lc.releaseSeconds * rate;
      const std::int64_t stop = static_cast<std::int64_t>(lc.stopClock) - static_cast<std::int64_t>(im.clock);
      if (relFrames >= 1.0f && static_cast<float>(stop) - relFrames < static_cast<float>(frames)) {
        in.releaseActive = 1u;
        in.releaseStop = stop;
        in.releaseFrames = relFrames;
      }
    }
    // Rate.
    const Ramp pitch = SND_R(Voice_pitch)[d];
    const float srcRatio = sourceRate ? vs.sourceRate / rate : 1.0f;
    auto clampRatio = [&](float x) noexcept {
      if (!(x > dsp::kResamplerMinRatio)) return dsp::kResamplerMinRatio;
      return x > im.cfg.maxPitchRatio ? im.cfg.maxPitchRatio : x;
    };
    in.ratio0 = clampRatio(pitch.start * srcRatio);
    in.ratio1 = clampRatio(pitch.end * srcRatio);
    if (sourceRate) in.flags |= kItemSourceRate;
    it.grainResampled = kind == SourceKind::Granular;
    it.grainDensityOffset = vs.grain.density;
    it.grainLengthMsOffset = vs.grain.lengthMs;
    it.grainPositionOffset = vs.grain.position;
    it.grainPitchJitterCentsOffset = vs.grain.pitchJitterCents;
    it.patchInputs = vs.patchInputs;  // 1.4 (D-246)
    it.pitch = Ramp{in.ratio0, in.ratio1};
    // 1.2 (D-90): followed transport (synth voices), as of this block's first frame.
    it.transportBeats = vs.followTransport.generation != 0u ? vs.transportBeats : -1.0;
    it.transportBeatsPerSample = vs.followTransport.generation != 0u ? vs.transportBeatsPerSample : 0.0;
    // Gain, with the steal fade (out) / devirtualise fade (in).
    const Ramp gain = SND_R(Voice_gain)[d];
    // D-15: the fade lasts shortFadeFrames exactly (it may span blocks), per sample.
    const float perFrame = im.cfg.shortFadeFrames == 0u ? 1.0f : 1.0f / static_cast<float>(im.cfg.shortFadeFrames);
    const float f0 = rd.fade[r];
    const float fadeTarget = as.fadingOut != 0u ? 0.0f : 1.0f;
    if (f0 != fadeTarget) {
      in.fadeActive = 1u;
      in.fade0 = f0;
      in.fadeDelta = as.fadingOut != 0u ? -perFrame : perFrame;
      float f1 = f0 + in.fadeDelta * static_cast<float>(frames);
      rd.fade[r] = f1 < 0.0f ? 0.0f : (f1 > 1.0f ? 1.0f : f1);
    }
    in.gain0 = (in.flags & kItemInitPan) != 0u ? gain.end : gain.start;
    in.gain1 = gain.end;
    t.RealVoice.col.appliedGain[r] = gain.end;
    const VoiceSpatialMix& mix = im.dp.mix[v];
    PanMatrix seatMatrices[SND_MAX_LISTENERS];
    SpatialMatrix(im, vs, mix, im.dp.pan[v], in.outChannels, in.pan, seatMatrices);
    in.spatialFilter = mix.obstruction > 0 || mix.occlusion > 0;
    in.directGain = mix.obstruction > 0 ? DbToGain(-18 * mix.obstruction) : 1;
    in.directLp = mix.obstruction > 0 ? dsp::kVoiceLowpassOffHz * std::pow(0.04f, mix.obstruction) : dsp::kVoiceLowpassOffHz;
    in.sendLp = mix.occlusion > 0 ? dsp::kVoiceLowpassOffHz * std::pow(0.05f, mix.occlusion) : dsp::kVoiceLowpassOffHz;
    in.directLp = std::min(in.directLp, in.sendLp);
    BinauralPrepareItem(im, it, in, mix, vs);  // WP-06: binaural share out of in.pan (none: untouched)
    if (mix.count) {
      float seatAmounts[kMaxAuxSends][SND_MAX_LISTENERS]{};
      auto add = [&](SlotIndex target, unsigned seat, float amount) {
        if (target == kNoSlot || amount <= 0) return;
        unsigned j = 0;
        while (j < in.sends && in.aux[j].bus != target) ++j;
        if (j == in.sends) {
          auto& route = in.aux[in.sends++];
          route.bus = target;
          route.generation = t.Bus.rows.generation[target];
          route.channels = im.busDefs[target].channels;
          route.segment = Segment(ci, segs, target, route.channels);
        }
        seatAmounts[j][seat] = std::min(1.0f, seatAmounts[j][seat] + amount);
      };
      if (mix.curveSend > 0) {
        const auto* rec = RegisteredBank(im, SND_R(Voice_clipRef)[d].bankSlot);
        const SlotIndex target = CurveSendBus(im, rec, vs.eventRow);
        for (unsigned l = 0; l < mix.count; ++l) add(target, l, mix.listeners[l].curveSend);
      }
      ZoneSend zones[kMaxZones]{};
      ListenerZones(im, mix, zones);
      for (const ZoneSend& zone : zones) {
        if (zone.amount == 0) break;
        const SlotIndex target = im.busMap.Find(zone.bus);
        for (unsigned l = 0; l < mix.count; ++l) {
          const unsigned seat = mix.listeners[l].listener;
          for (const auto& candidate : im.dp.zones[seat]) {
            if (candidate.amount == 0) break;
            if (candidate.emitter == zone.emitter) add(target, l, candidate.amount);
          }
        }
      }
      for (unsigned j = 0; j < in.sends; ++j) {
        AuxRoute& route = in.aux[j];
        // Only a seat hearing this send contributes its pan matrix. A zone at
        // the left seat must stay on that side in the combined stereo output.
        for (unsigned l = 0; l < mix.count; ++l) {
          const float amount = mix.listeners[l].weight * seatAmounts[j][l];
          if (amount <= 0) continue;
          PanMatrix alternate;
          const PanMatrix* matrix = &seatMatrices[l];
          if (route.channels != in.outChannels) {
            const auto& item = mix.listeners[l];
            PanFor(im, vs, im.dp.pan[v], route.channels, &item.azimuth,
                   item.spread, item.blend, &alternate);
            matrix = &alternate;
          }
          for (unsigned c = 0; c < in.channels; ++c)
            for (unsigned o = 0; o < route.channels; ++o) route.pan.gain[c][o] += amount * matrix->gain[c][o];
        }
      }
    }
    if ((in.flags & kItemInitPan) == 0u) {
      const PathHistory& history = rd.paths[r];
      for (unsigned n = 0; n < history.sends; ++n) {
        const auto& previous = history.previous[n];
        if (!base::rows::IsLive(t.Bus.rows, previous.bus) || previous.generation != t.Bus.rows.generation[previous.bus]) continue;
        bool retained = false;
        for (unsigned j = 0; j < in.sends; ++j) retained |= in.aux[j].bus == previous.bus;
        if (!retained) in.removed[in.removedCount++] = {n, Segment(ci, segs, previous.bus, previous.channels)};
      }
    }
    // Filter.
    in.filter = SND_R(Voice_filterTarget)[d];
    const float sharedLp = std::min(in.filter.lowpassHz, dsp::kVoiceLowpassOffHz);
    if (in.directLp < sharedLp) {
      // A stricter path needs a separate cutoff. Run exactly one lowpass per
      // route after the voice effects; keep the common highpass before them.
      in.sendLp = std::min(sharedLp, in.sendLp);
      in.filter.lowpassHz = dsp::kVoiceLowpassOffHz;
      if (in.flags & kItemInitPan) dsp::VoiceFilterInit(t.RealVoice.col.filterState[r], in.filter);
    } else {
      // The existing clip/parameter/distance cutoff already dominates both.
      in.directLp = dsp::kVoiceLowpassOffHz;
      in.sendLp = dsp::kVoiceLowpassOffHz;
    }
    const bool targetOpen = in.filter.lowpassHz >= dsp::kVoiceLowpassOffHz && in.filter.highpassHz <= dsp::kVoiceHighpassOffHz;
    in.filterActive = (!targetOpen || !dsp::VoiceFilterIsOpen(t.RealVoice.col.filterState[r], im.cfg.sampleRate)) ? 1u : 0u;
    VfxPrepareItem(im, it, in);  // D-132: voice-effect slot and this block's parameters
    ClipTimeline(im, vs, v, d, r, in);  // stage 3 (group 4): D-142 cut, CLIP.fadeOutMs, markers
    // D-146: the play's fade-in, per sample, by the voice's played frames (held while the
    // playback pauses or stops).
    if (vs.fadeInFrames != 0u && rd.voicePlayed[v] < vs.fadeInFrames && in.frameOffset < frames) {
      const bool hold = (vs.flags & kVsFadeInHold) != 0u;
      in.fadeInActive = 1u;
      in.fadeInFrom = in.frameOffset;
      in.fadeIn0 = static_cast<double>(rd.voicePlayed[v]) / vs.fadeInFrames;
      in.fadeInDelta = hold ? 0.0 : 1.0 / vs.fadeInFrames;
    }
    if (in.frameOffset < frames && (vs.flags & kVsFadeInHold) == 0u) rd.voicePlayed[v] += frames - in.frameOffset;
  }
  (void)kPi;

  // c) Zero the bus buffers and the output.
  for (std::uint32_t d = 0; d < t.Bus.rows.count; ++d) {
    const SlotIndex s = base::rows::SlotAt(t.Bus.rows, d);
    std::memset(rd.busBuf + std::size_t{s} * kMaxChannels * frames, 0, sizeof(float) * kMaxChannels * frames);
  }
  std::memset(rd.outBuf, 0, sizeof(float) * kMaxChannels * frames);

  // d) Chunks: parallel only when the pool was quiescent at the block start (D-43).
  static_assert(sizeof(RenderCtx) <= sizeof(set.chunkCtx));
  RenderCtx& ctx = *new (set.chunkCtx) RenderCtx{&im, &set, source::BlockInfo{im.block, im.clock, frames, im.cfg.sampleRate}, rd.lod, 0u};
  bool parallel = false;
  std::uint32_t generation = 0;
  im.profile.chunks = set.chunkCount;
  im.profile.lateChunks = 0;
  if (set.chunkCount != 0u) {
    if (im.blockQuiescent && im.rt.Workers() != 0u && set.chunkCount > 1u) {
      const jobs::RtRunResult rr = im.rt.Run(set.chunkCount, &ChunkFn, &ctx);
      parallel = true;
      generation = rr.generation;
      im.profile.lateChunks = rr.late;
    } else {
      source::Scratch& sc = im.rt.CallerScratch();
      for (std::uint32_t c = 0; c < set.chunkCount; ++c) {
        sc.used = 0;
        jobs::RtChunkContext cc{c, 0u, 0u, 0u, &sc};
        ChunkFn(&ctx, cc);
      }
    }
  }
  rd.parallel = parallel ? 1u : 0u;
  if (parallel) rd.lastParallelSet = rd.currentSet;

  // e) After the chunks: copy state of done chunks; hold voices of late ones (D-43).
  for (std::uint32_t c = 0; c < set.chunkCount; ++c) {
    const bool done = !parallel || im.rt.ChunkDone(c);
    const ChunkInfo& ci = set.chunks[c];
    if (!done) {
      set.inUseLate = 1u;
      ++im.stats.late_chunks;
    }
    for (std::uint32_t i = ci.firstItem; i < ci.firstItem + ci.itemCount; ++i) {
      const SlotIndex r = set.items[i].realSlot;
      const std::uint32_t d = base::rows::DenseOf(vr, set.items[i].voiceSlot);
      if (d == kNoSlot) continue;
      float* tail = rd.tail + std::size_t{r} * kMaxChannels;
      if (done) {
        vPlayhead[d] = t.RealVoice.col.playhead[r];
        // The resampler's read-ahead at this render (TakeLookahead).
        rd.voiceLookahead[set.items[i].voiceSlot] =
            (set.inputs[i].flags & kItemSourceRate) != 0u ? -dsp::ResamplerPendingOffset(ResamplerState(im, r)) : 0.0;
        vStatus[d] = set.inputs[i].status;
        for (std::uint32_t o = 0; o < kMaxChannels; ++o) tail[o] = set.inputs[i].tail[o];
        rd.tailBus[r] = set.segs[std::size_t{c} * im.cfg.segmentsPerChunk + set.inputs[i].segment].bus;
        rd.tailChannels[r] = set.inputs[i].outChannels;
        continue;
      }
      vHold[d] = VoiceRenderHold{1u, {0, 0, 0}, generation};
      rd.holdBlock[set.items[i].voiceSlot] = im.block;
      ++im.profile.heldVoices;
      vStatus[d].late = 1u;
      // D-15: fade the voice's last output to silence instead of cutting it (below).
      float* from = rd.tailFade + std::size_t{r} * kMaxChannels;
      for (std::uint32_t o = 0; o < kMaxChannels; ++o) {
        from[o] = tail[o];
        tail[o] = 0.0f;
      }
      rd.tailFadeBus[r] = rd.tailBus[r];
      rd.tailFadeChannels[r] = rd.tailChannels[r];
      rd.tailFadeLeft[r] = im.cfg.shortFadeFrames == 0u ? 1u : im.cfg.shortFadeFrames;
    }
  }
  // Tail fades of held voices (D-15, shortFadeFrames long, continued across blocks).
  for (SlotIndex r = 0; r < im.cfg.realTotal; ++r) {
    if (rd.tailFadeLeft[r] != 0u) FadeTail(im, r, frames);
  }
  im.profile.renderedVoices = set.itemCount;
  im.profile.parallel = rd.parallel;
  im.profile.renderSet = rd.currentSet;

  // f) Virtual voices: advance without rendering (4.4), batched per kind.
  {
    source::AdvanceItem* adv = im.frameArena.AllocateArray<source::AdvanceItem>(vr.count == 0u ? 1u : vr.count);
    VoiceRenderStatus* st = im.frameArena.AllocateArray<VoiceRenderStatus>(vr.count == 0u ? 1u : vr.count);
    std::uint32_t* dens = im.frameArena.AllocateArray<std::uint32_t>(vr.count == 0u ? 1u : vr.count);
    double* before = im.frameArena.AllocateArray<double>(vr.count == 0u ? 1u : vr.count);
    if (adv != nullptr && st != nullptr && dens != nullptr && before != nullptr) {
      for (std::size_t k = 0; k < static_cast<std::size_t>(SourceKind::Count); ++k) {
        source::ISourceKind* src = im.kinds[k];
        if (src == nullptr) continue;
        std::uint32_t n = 0;
        for (std::uint32_t d = 0; d < vr.count; ++d) {
          if (static_cast<std::size_t>(SND_R(Voice_sourceKind)[d]) != k) continue;
          if (vReal[d] != kNoSlot || vHold[d].held != 0u) continue;
          const VoiceLifecycle& lc = SND_R(Voice_lifecycle)[d];
          if ((lc.flags & kVoicePausedFlag) != 0u || lc.startClock >= blockEnd) continue;
          const SlotIndex srcSlot = SND_R(Voice_sourceSlot)[d];
          if (srcSlot == kNoSlot) continue;
          const SlotIndex v = base::rows::SlotAt(vr, d);
          const VoiceStatic& vs = im.ev.vs[v];
          const std::uint32_t off = lc.startClock > im.clock ? static_cast<std::uint32_t>(lc.startClock - im.clock) : 0u;
          float ratio = SND_R(Voice_pitch)[d].end * ((vs.flags & kVsSourceRate) != 0u ? vs.sourceRate / rate : 1.0f);
          ratio = ratio > im.cfg.maxPitchRatio ? im.cfg.maxPitchRatio : ratio;
          TakeLookahead(im, v, vs, vPlayhead[d]);  // a voice that was real: from where the output was
          before[n] = PlayedSourceFrames(vs, vPlayhead[d]);
          if ((vs.flags & kVsFadeInHold) == 0u) rd.voicePlayed[v] += frames - off;  // D-146: played time
          adv[n] = source::AdvanceItem{v, srcSlot, frames - off, ratio, &vPlayhead[d]};
          if (k == static_cast<unsigned>(SourceKind::Granular)) {
            const auto pitch = SND_R(Voice_pitch)[d];
            const auto scale = vs.sourceRate / rate;
            auto& ph = vPlayhead[d];
            AdvanceGrainClock(ph, frames - off, pitch.start * scale, pitch.end * scale, im.cfg.maxPitchRatio);
            adv[n].grain = &vs.grain;
          }
          st[n] = VoiceRenderStatus{};
          dens[n] = d;
          ++n;
        }
        if (n == 0u) continue;
        src->AdvanceVirtual(adv, n, st);
        for (std::uint32_t i = 0; i < n; ++i) {
          // D-142: a virtual voice of a counted loop ends once its last pass is over.
          const VoiceStatic& vs = im.ev.vs[adv[i].voiceSlot];
          const double after = PlayedSourceFrames(vs, vPlayhead[dens[i]]);
          if (vs.loopEndFrame != 0u && vs.playFrames != 0u && after >= static_cast<double>(vs.playFrames)) {
            st[i].ended = 1u;
          }
          vStatus[dens[i]] = st[i];
          // Markers crossed while virtual are reported too (the game's logic does not depend
          // on the voice budget, 2.5), at the clock from the advance's mean rate.
          if (vs.markerCount != 0u && after > before[i]) {
            const ClockSample from = blockEnd - adv[i].outputFrames;
            const double perFrame = (after - before[i]) / static_cast<double>(adv[i].outputFrames);
            PostMarkers(im, adv[i].voiceSlot, dens[i], before[i], after, [&](double p) noexcept {
              return from + static_cast<ClockSample>((p - before[i]) / perFrame + 0.5);
            });
          }
        }
      }
    }
  }

  // g) Buses.
  MixBuses(im);
}

}  // namespace snd::core
