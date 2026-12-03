// The runtime-owned output stage (output_stage.hpp; WP-07 §5, D-230).
#include "output_stage.hpp"

#include <cstring>

#include "core_impl.hpp"

namespace snd::core {

namespace {

constexpr std::uint32_t kEqParams = 16;    // snd.fx.parameq: 4 bands x (Type, FreqHz, Q, GainDb)
constexpr std::uint32_t kCompParams = 8;   // snd.fx.compressor: ThresholdDb .. UseSidechain

// Makeup gain is 0 dB in both presets: the stage never raises the level (output_stage.hpp).
// Initial values, to be tuned by listening on real devices (UNVERIFIED(sound quality of the presets):
// not listened to on a phone, a laptop or a television). Parameter indices: snd/dsp/effects.hpp.
// ParamEq band types: 0 off, 2 low shelf, 5 high-pass (12 dB / octave).
constexpr float kCompactEq[kEqParams] = {5.0f, 150.0f, 0.707f, 0.0f,  2.0f, 300.0f,  0.707f, -3.0f,
                                         0.0f, 2000.0f, 0.707f, 0.0f, 0.0f, 8000.0f, 0.707f, 0.0f};
constexpr float kCompactComp[kCompParams] = {-24.0f, 3.0f, 5.0f, 150.0f, 6.0f, 0.0f, 0.0f, 0.0f};
constexpr float kTelevisionEq[kEqParams] = {5.0f, 60.0f,  0.707f, 0.0f,  2.0f, 200.0f,  0.707f, -2.0f,
                                            0.0f, 2000.0f, 0.707f, 0.0f, 0.0f, 8000.0f, 0.707f, 0.0f};
constexpr float kTelevisionComp[kCompParams] = {-20.0f, 2.0f, 10.0f, 200.0f, 6.0f, 0.0f, 0.0f, 0.0f};

std::size_t Align64(std::size_t n) noexcept { return (n + 63u) & ~std::size_t{63}; }

EffectDesc Desc(const Impl& im, dsp::EffectKind kind, const float* params, std::uint32_t count) noexcept {
  EffectDesc d{};
  d.effect_type = dsp::GetEffectInfo(kind).typeId;
  d.channels = im.cfg.outChannels;
  d.max_frames = im.cfg.blockFrames;
  d.param_count = count;
  d.initial_params = params;
  d.sample_rate = im.cfg.sampleRate;
  return d;
}

void LoadPreset(OutputStagePriv& st, std::uint32_t preset) noexcept {
  OutputStagePreset(preset, st.eqParams, st.compParams);
  st.loaded = preset;
  dsp::EffectReset(st.eq);
  dsp::EffectReset(st.comp);
}

}  // namespace

bool OutputStagePreset(std::uint32_t stage, float* eqParams, float* compParams) noexcept {
  const float* eq = nullptr;
  const float* comp = nullptr;
  if (stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER) {
    eq = kCompactEq;
    comp = kCompactComp;
  } else if (stage == SND_OUTPUT_STAGE_TELEVISION) {
    eq = kTelevisionEq;
    comp = kTelevisionComp;
  } else {
    return false;
  }
  for (std::uint32_t i = 0; i < dsp::kMaxEffectParams; ++i) {
    eqParams[i] = i < kEqParams ? eq[i] : 0.0f;
    compParams[i] = i < kCompParams ? comp[i] : 0.0f;
  }
  return true;
}

snd_result InitOutputStage(Impl& im) noexcept {
  OutputStagePriv& st = im.outStage;
  st.channels = im.cfg.outChannels;
  st.frames = im.cfg.blockFrames;
  OutputStagePreset(SND_OUTPUT_STAGE_COMPACT_SPEAKER, st.eqParams, st.compParams);
  const EffectDesc eqDesc = Desc(im, dsp::EffectKind::ParamEq, st.eqParams, kEqParams);
  const EffectDesc compDesc = Desc(im, dsp::EffectKind::Compressor, st.compParams, kCompParams);
  const std::size_t eqBytes = dsp::EffectStateBytes(eqDesc, im.cfg.sampleRate);
  const std::size_t compBytes = dsp::EffectStateBytes(compDesc, im.cfg.sampleRate);
  if (eqBytes == 0u || compBytes == 0u) return SND_ERR_OUT_OF_BUDGET;
  const std::size_t wetBytes = Align64(sizeof(float) * std::size_t{st.channels} * st.frames);
  const std::size_t total = Align64(eqBytes) + Align64(compBytes) + wetBytes;
  if (im.allocationCount >= im.allocationCap) return SND_ERR_OUT_OF_BUDGET;
  auto* mem = static_cast<std::uint8_t*>(im.alloc->Allocate(total, 64, MemTag::DspPool));
  if (mem == nullptr) return SND_ERR_OUT_OF_BUDGET;
  im.allocations[im.allocationCount++] = Impl::Allocation{mem, MemTag::DspPool, total};
  std::memset(mem, 0, total);
  st.memory = mem;
  st.memoryBytes = total;
  st.eq = mem;
  st.comp = mem + Align64(eqBytes);
  st.wet = reinterpret_cast<float*>(mem + Align64(eqBytes) + Align64(compBytes));
  if (!dsp::EffectInit(st.eq, eqBytes, eqDesc, im.cfg.sampleRate) ||
      !dsp::EffectInit(st.comp, compBytes, compDesc, im.cfg.sampleRate)) {
    return SND_ERR_OUT_OF_BUDGET;
  }
  st.loaded = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  st.amount = TimedRamp{0.0f, 0.0f, 0u, 0u, 0u};
  return SND_OK;
}

void OutputStageSetTarget(Impl& im, std::uint32_t stage, float amount, std::uint32_t frames) noexcept {
  OutputStagePriv& st = im.outStage;
  if (st.memory == nullptr) return;
  const bool on = stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER || stage == SND_OUTPUT_STAGE_TELEVISION;
  const float target = on ? (amount > 1.0f ? 1.0f : (amount > 0.0f ? amount : 0.0f)) : 0.0f;
  const ClockSample now = im.clock;
  const float cur = RampValue(st.amount, now);
  const bool wasPending = st.pending != 0u;
  st.pending = 0u;
  if (!on) {
    st.amount = TimedRamp{cur, 0.0f, now, frames, 0u};
    return;
  }
  if (cur == 0.0f) {  // silent now: activation from 0 (fresh state), any preset
    LoadPreset(st, stage);
    st.amount = TimedRamp{0.0f, target, now, frames, 0u};
    return;
  }
  if (stage == st.loaded) {
    // Already there (the ramp ends at the target and has reached it, nothing pending): keep the ramp,
    // so a re-selection with the same preset and amount changes no sample (HANDOFF 07-1).
    if (!wasPending && st.amount.to == target && cur == target) return;
    st.amount = TimedRamp{cur, target, now, frames, 0u};
    return;
  }
  // Another preset while audible: down to 0 over F/2, then change, then up over the rest.
  const std::uint32_t down = frames / 2u;
  st.amount = TimedRamp{cur, 0.0f, now, down, 0u};
  st.pending = 1u;
  st.pendingPreset = stage;
  st.pendingAmount = target;
  st.pendingEnd = now + frames;
}

namespace {

// Frames [from, to) of the block starting at c0: wet = comp(eq(dry)), out = dry + a (wet - dry).
void RunRange(OutputStagePriv& st, float* out, ClockSample c0, std::uint32_t from, std::uint32_t to) noexcept {
  if (to <= from) return;
  const TimedRamp r = st.amount;
  if (RampValue(r, c0 + from) == 0.0f && RampValue(r, c0 + to) == 0.0f) return;  // linear: 0 throughout
  ++st.processedRanges;
  const std::uint32_t n = st.frames, len = to - from, ch = st.channels;
  const float* in[kMaxChannels] = {};  // value-initialised: gcc -O3 cannot see the loop fill them
  float* wet[kMaxChannels] = {};
  for (std::uint32_t c = 0; c < ch; ++c) {
    float* w = st.wet + std::size_t{c} * n + from;
    std::memcpy(w, out + std::size_t{c} * n + from, sizeof(float) * len);
    in[c] = w;
    wet[c] = w;
  }
  const ParamBlock eqBlock{st.eqParams, st.eqParams, kEqParams, 0u, nullptr};
  const ParamBlock compBlock{st.compParams, st.compParams, kCompParams, 0u, nullptr};
  dsp::EffectProcess(st.eq, in, wet, ch, len, &eqBlock);
  dsp::EffectProcess(st.comp, in, wet, ch, len, &compBlock);
  // A ramp with from == to is steady too: a = 1 then copies wet exactly (y += 1 (w - y) can differ by
  // one ulp).
  const bool steady =
      r.durationSamples == 0u || r.from == r.to || c0 + from >= r.startClock + r.durationSamples;
  for (std::uint32_t c = 0; c < ch; ++c) {
    float* y = out + std::size_t{c} * n + from;
    const float* w = wet[c];
    if (steady && r.to == 1.0f) {
      std::memcpy(y, w, sizeof(float) * len);
    } else if (steady) {
      for (std::uint32_t f = 0; f < len; ++f) y[f] += r.to * (w[f] - y[f]);
    } else {
      for (std::uint32_t f = 0; f < len; ++f) {
        const float a = RampValue(r, c0 + from + f);
        y[f] += a * (w[f] - y[f]);
      }
    }
  }
}

// The pending preset change at clock t (a = 0 there): new parameters, fresh state, up to pendingEnd.
void Swap(OutputStagePriv& st, ClockSample t) noexcept {
  LoadPreset(st, st.pendingPreset);
  const std::uint32_t up = st.pendingEnd > t ? static_cast<std::uint32_t>(st.pendingEnd - t) : 0u;
  st.amount = TimedRamp{0.0f, st.pendingAmount, t, up, 0u};
  st.pending = 0u;
}

}  // namespace

void OutputStageProcess(Impl& im) noexcept {
  OutputStagePriv& st = im.outStage;
  if (st.memory == nullptr) return;
  const ClockSample c0 = im.clock;
  const std::uint32_t n = st.frames;
  float* out = im.rd.outBuf;
  std::uint32_t split = n;  // frame of this block where a pending change happens (n: not in this block)
  if (st.pending != 0u) {
    const ClockSample zero = st.amount.startClock + st.amount.durationSamples;  // the down-ramp reaches 0
    split = zero <= c0 ? 0u : (zero < c0 + n ? static_cast<std::uint32_t>(zero - c0) : n);
  }
  if (split < n) {
    RunRange(st, out, c0, 0u, split);  // old preset, down to 0
    Swap(st, c0 + split);
    RunRange(st, out, c0, split, n);   // new preset from a fresh state
  } else {
    // Off (a = 0 at both ends, no change pending): RunRange returns before touching any buffer.
    RunRange(st, out, c0, 0u, n);
  }
}

}  // namespace snd::core
