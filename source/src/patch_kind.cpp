#include "patch_kind.hpp"

#include "noise_kind.hpp"
#include "waveform.hpp"

namespace snd::source::detail {
static_assert(kPatchInputs == kPatchInputCount);
namespace {
constexpr double kTau = 6.2831853071795864769, kScale = 4294967296.0;
constexpr unsigned kModStep = 32;

std::uint64_t Plus(std::uint64_t t, std::uint64_t dt) noexcept {
  return dt > UINT64_MAX - t ? UINT64_MAX : t + dt;
}

std::uint32_t Increment(const PatchState& s, double pitch) noexcept {
  return static_cast<std::uint32_t>(std::round(std::clamp(s.baseDt * pitch, 0.0, 0.4999) * kScale));
}

std::uint64_t Duration(float seconds, unsigned rate) noexcept {
  return static_cast<std::uint64_t>(std::round(double(seconds) * rate));
}

double KeyboardLevel(const PatchNode& n, unsigned rate, std::uint64_t t) noexcept {
  const auto attack = Duration(n.arg[0], rate), decay = Duration(n.arg[1], rate);
  if (t < attack) return double(t) / double(attack);
  if (t - attack < decay) return 1 + (double(n.arg[2]) - 1) * double(t - attack) / double(decay);
  return n.arg[2];
}

float ModValue(const PatchVoice& v, unsigned i, unsigned rate, std::uint64_t t) noexcept {
  const auto& n = v.nodes[i];
  const auto& s = v.state[i];
  if (n.op == PatchOp::Adsr) {
    if (!v.gate || t < v.gate) return static_cast<float>(KeyboardLevel(n, rate, t));
    const auto release = Duration(n.arg[3], rate);
    const auto elapsed = t - v.gate;
    if (elapsed >= release) return 0;
    return static_cast<float>(KeyboardLevel(n, rate, v.gate) *
                              (1 - double(elapsed) / double(release)));
  }
  // Q32 cycles at sample t, modulo 2^32 whole cycles. Unsigned products wrap exactly.
  const auto cycles = t * static_cast<std::uint64_t>(std::round(double(n.arg[0]) * kScale / rate));
  if (n.op == PatchOp::RandomHold) return NoiseKind::White(s.key, cycles >> 32);
  return static_cast<float>(std::sin(kTau * static_cast<std::uint32_t>(cycles) / kScale));
}

void Advance(PatchVoice& v, float* delay, unsigned rate, std::uint64_t frames, double pitch, bool seek) noexcept {
  if (v.modal) {  // 1.4 stage 3 (D-251)
    ModalAdvance(v.modalState, frames, pitch, rate, seek);
    v.frame = seek ? frames : Plus(v.frame, frames);
    ModalCheckDone(v.modalState, v.frame);
    return;
  }
  const auto start = seek ? 0 : v.frame;
  const auto end = v.finiteDuration ? std::min(Plus(start, frames), v.end) : Plus(start, frames);
  for (unsigned i = 0; i < v.count; ++i) {
    auto& s = v.state[i];
    const auto op = v.nodes[i].op;
    if (op == PatchOp::Oscillator || op == PatchOp::PhaseMod)
      s.phase = (seek ? s.initialPhase : s.phase) +
                static_cast<std::uint32_t>((end - start) * Increment(s, pitch));
    s.filter = 0;  // no unbounded filter-history replay on a virtual return
    s.band = 0;
  }
  // 1.4 stage 2: the delay lines restart silent, like the filters.
  if (delay) std::fill_n(delay, kPatchDelayFrames, 0.0f);
  v.frame = end;
  v.refresh = true;
}

double LowpassCoefficient(double hz, unsigned rate) noexcept {
  return -std::expm1(-kTau * std::min(hz / rate, 0.5));
}

// 1.4 stage 2 (D-249): the TPT state variable filter's a1..a3 for a centre and Q.
void BandpassCoefficients(PatchState& s, double hz, double q, unsigned rate) noexcept {
  const double g = std::tan(kTau * 0.5 * std::clamp(hz / rate, 0.0, 0.49));
  s.k = 1.0 / q;
  s.coefficient = 1.0 / (1.0 + g * (g + s.k));
  s.c2 = g * s.coefficient;
  s.c3 = g * s.c2;
}

// The modulation input's octaves, or 0 without one.
double Octaves(const PatchNode& n, const float* values) noexcept {
  return n.b == kPatchNoInput ? 0.0 : static_cast<double>(values[n.b]);
}

// Reads a node's delay line `delayFrames` behind its write position, linearly interpolated.
double ReadLine(const float* line, const PatchState& s, double delayFrames) noexcept {
  const double d = std::clamp(delayFrames, 1.0, static_cast<double>(s.length - 1u));
  const auto whole = static_cast<std::uint32_t>(d);
  const double frac = d - whole;
  const auto at = [&](std::uint32_t back) { return static_cast<double>(line[(s.write + s.length - back) % s.length]); };
  return at(whole) + (at(whole + 1u < s.length ? whole + 1u : whole) - at(whole)) * frac;
}

float Evaluate(PatchVoice& v, float* values, float* delay, double pitch, unsigned rate, const PatchInputs& in) noexcept {
  const auto sub = static_cast<unsigned>(v.frame % kModStep);
  for (unsigned i = 0; i < v.count; ++i) {
    const auto& n = v.nodes[i];
    auto& s = v.state[i];
    float value = 0;
    switch (n.op) {
      case PatchOp::Constant:
        value = n.arg[0];
        break;
      case PatchOp::Oscillator: {
        // 1.4: `b` adds octaves to the frequency.
        const auto increment =
            Increment(s, n.b == kPatchNoInput ? pitch : pitch * std::exp2(static_cast<double>(values[n.b])));
        if (increment != 0)
          value = static_cast<float>(
              Waveform(n.waveform, s.phase / kScale, increment / kScale, n.arg[1]));
        s.phase += increment;
        break;
      }
      case PatchOp::WhiteNoise:
        value = NoiseKind::White(s.key, v.frame);
        break;
      case PatchOp::Add:
        value = values[n.a] + values[n.b];
        break;
      case PatchOp::Multiply:
        value = values[n.a] * values[n.b];
        break;
      case PatchOp::Lowpass:
        if (n.b != kPatchNoInput && values[n.b] != s.modulation) {  // 1.4: cutoff x 2^b
          s.modulation = values[n.b];
          s.coefficient = LowpassCoefficient(static_cast<double>(n.arg[0]) * std::exp2(static_cast<double>(s.modulation)), rate);
        }
        s.filter += s.coefficient * (values[n.a] - s.filter);
        value = static_cast<float>(s.filter);
        break;
      case PatchOp::Adsr:
      case PatchOp::RandomHold:
      case PatchOp::Lfo: {
        if (sub == 0 || v.refresh) {
          const auto knot = v.frame - sub;
          s.modStart = ModValue(v, i, rate, knot);
          s.modEnd = ModValue(v, i, rate, Plus(knot, kModStep));
        }
        value = s.modStart + (s.modEnd - s.modStart) * (static_cast<float>(sub) / kModStep);
        break;
      }
      case PatchOp::Clip:
        value = std::clamp(values[n.a], -n.arg[0], n.arg[0]);
        break;
      case PatchOp::Output:
        value = std::clamp(values[n.a], -1.f, 1.f);
        break;
      case PatchOp::Input: {  // 1.4 (D-246)
        const auto index = static_cast<unsigned>(n.arg[0]);
        if ((in.set >> index) & 1u) {
          const double target = in.value[index];
          s.input = s.primed ? s.input + s.coefficient * (target - s.input) : target;
          s.primed = true;
        }
        value = static_cast<float>(s.input);
        break;
      }
      case PatchOp::Random:  // 1.4 (D-247): fixed at Prepare
        value = s.modStart;
        break;
      // 1.4 stage 2 (D-249)
      case PatchOp::Bandpass: {
        if (n.b != kPatchNoInput && values[n.b] != s.modulation) {
          s.modulation = values[n.b];
          BandpassCoefficients(s, static_cast<double>(n.arg[0]) * std::exp2(static_cast<double>(s.modulation)),
                               static_cast<double>(n.arg[1]), rate);
        }
        const double v3 = values[n.a] - s.band;
        const double v1 = s.coefficient * s.filter + s.c2 * v3;
        const double v2 = s.band + s.c2 * s.filter + s.c3 * v3;
        s.filter = 2 * v1 - s.filter;
        s.band = 2 * v2 - s.band;
        value = static_cast<float>(s.k * v1);
        break;
      }
      case PatchOp::Highpass:
        if (n.b != kPatchNoInput && values[n.b] != s.modulation) {
          s.modulation = values[n.b];
          s.coefficient = LowpassCoefficient(static_cast<double>(n.arg[0]) * std::exp2(static_cast<double>(s.modulation)), rate);
        }
        s.filter += s.coefficient * (values[n.a] - s.filter);
        value = static_cast<float>(values[n.a] - s.filter);
        break;
      case PatchOp::PhaseMod: {
        const auto increment = Increment(s, pitch * std::exp2(Octaves(n, values)));
        const double cycles = s.phase / kScale + static_cast<double>(n.arg[1]) * values[n.a];
        value = static_cast<float>(std::sin(kTau * (cycles - std::floor(cycles))));
        s.phase += increment;
        break;
      }
      case PatchOp::Ramp: {
        const auto length = Duration(n.arg[2], rate);
        const double t = length == 0 ? 1.0 : std::min(1.0, static_cast<double>(v.frame) / static_cast<double>(length));
        value = static_cast<float>(n.arg[0] + (static_cast<double>(n.arg[1]) - n.arg[0]) * t);
        break;
      }
      case PatchOp::Shaper:
        value = n.arg[0] == 0 ? values[n.a]
                              : static_cast<float>(std::tanh(static_cast<double>(n.arg[0]) * values[n.a]) * s.c2);
        break;
      case PatchOp::Delay: {
        if (!delay || s.length < 2u) {
          value = values[n.a];
          break;
        }
        float* line = delay + s.line;
        const double wet = s.frames == 0 ? values[n.a] : line[(s.write + s.length - s.frames) % s.length];
        line[s.write] = static_cast<float>(std::clamp(values[n.a] + n.arg[1] * wet, -16.0, 16.0));
        s.write = (s.write + 1u) % s.length;
        value = static_cast<float>(values[n.a] + (wet - values[n.a]) * n.arg[2]);
        break;
      }
      case PatchOp::Comb: {
        if (!delay || s.length < 2u) {
          value = values[n.a];
          break;
        }
        float* line = delay + s.line;
        const double hz = static_cast<double>(n.arg[0]) * pitch * std::exp2(Octaves(n, values));
        const double d = ReadLine(line, s, hz > 0 ? rate / hz : static_cast<double>(s.length));
        // Damping averages the delayed sample with the previous one (Karplus-Strong at 1).
        const double damped = d + (s.filter - d) * 0.5 * n.arg[2];
        s.filter = d;
        const double y = std::clamp(values[n.a] + n.arg[1] * damped, -16.0, 16.0);
        line[s.write] = static_cast<float>(y);
        s.write = (s.write + 1u) % s.length;
        value = static_cast<float>(y);
        break;
      }
    }
    values[i] = std::clamp(value, -16.f, 16.f);
  }
  v.refresh = false;
  v.frame = Plus(v.frame, 1);
  return values[v.count - 1];
}
}  // namespace

bool PatchKind::Prepare(PatchVoice& v, const SourceStartRequest& rq, SourceStartResult& result) noexcept {
  const auto& p = *static_cast<const PatchParams*>(rq.params);
  if (p.program && bank_format::modal::IsModal({p.program, p.programBytes})) {  // 1.4 stage 3 (D-251)
    if (!ModalPrepare(v.modalState, p.program, p.programBytes, NoiseKind::VoiceKey(0, rq.seed), rate_)) return false;
    v.modal = true;
    Advance(v, nullptr, rate_, rq.startFrame, 1, true);
    return true;
  }
  v.count = DecodePatch(p.program, p.programBytes, v.nodes);
  if (!v.count) return false;
  v.gate = p.gateFrames;
  for (unsigned i = 0; i < v.count; ++i) {
    const auto& n = v.nodes[i];
    auto& s = v.state[i];
    s.key = NoiseKind::ChannelKey(NoiseKind::VoiceKey(0, rq.seed), i);
    if (n.op == PatchOp::Oscillator) {
      s.baseDt = double(n.arg[0]) / rate_;
      if (n.waveform == static_cast<unsigned>(bank_format::Waveform::Saw))
        s.initialPhase = 0x80000000u;
      if (n.waveform == static_cast<unsigned>(bank_format::Waveform::Triangle))
        s.initialPhase = 0x40000000u;
    } else if (n.op == PatchOp::Lowpass) {
      s.coefficient = LowpassCoefficient(static_cast<double>(n.arg[0]), rate_);
    } else if (n.op == PatchOp::Input) {
      // One-pole glide reaching 1 - 1/e of a step in arg1 seconds; 0 = no glide.
      s.input = n.arg[2];
      s.coefficient = n.arg[1] > 0 ? -std::expm1(-1.0 / (static_cast<double>(n.arg[1]) * rate_)) : 1.0;
    } else if (n.op == PatchOp::Bandpass) {
      BandpassCoefficients(s, static_cast<double>(n.arg[0]), static_cast<double>(n.arg[1]), rate_);
    } else if (n.op == PatchOp::Highpass) {
      s.coefficient = LowpassCoefficient(static_cast<double>(n.arg[0]), rate_);
    } else if (n.op == PatchOp::PhaseMod) {
      s.baseDt = static_cast<double>(n.arg[0]) / rate_;
    } else if (n.op == PatchOp::Shaper && n.arg[0] != 0) {
      s.c2 = 1.0 / std::tanh(static_cast<double>(n.arg[0]));
    } else if (n.op == PatchOp::Random) {
      const double u = (static_cast<double>(NoiseKind::White(s.key, 0)) + 1.0) * 0.5;
      s.modStart = static_cast<float>(static_cast<double>(n.arg[0]) + (static_cast<double>(n.arg[1]) - static_cast<double>(n.arg[0])) * u);
    } else if (n.op == PatchOp::Adsr && v.gate) {
      v.finiteDuration = true;
      const auto end = Plus(v.gate, Duration(n.arg[3], rate_));
      v.end = std::max(v.end, Plus(end, (kModStep - end % kModStep) % kModStep));
    }
  }
  // 1.4 stage 2 (D-249): Delay / Comb share one block of delay memory, split evenly.
  unsigned lines = 0;
  for (unsigned i = 0; i < v.count; ++i)
    lines += v.nodes[i].op == PatchOp::Delay || v.nodes[i].op == PatchOp::Comb ? 1u : 0u;
  if (lines != 0) {
    const auto block = delaySlots_.Pop();
    if (block == kNone) {
      result.endDetail = SND_END_DETAIL_VOICE_LIMIT;
      return false;
    }
    v.delayBlock = block;
    const std::uint32_t share = kPatchDelayFrames / lines;
    std::uint32_t next = 0;
    for (unsigned i = 0; i < v.count; ++i) {
      const auto& n = v.nodes[i];
      if (n.op != PatchOp::Delay && n.op != PatchOp::Comb) continue;
      auto& s = v.state[i];
      s.line = next;
      s.length = share;
      next += share;
      if (n.op == PatchOp::Delay) {
        const double frames = std::round(static_cast<double>(n.arg[0]) * rate_);
        s.frames = static_cast<std::uint32_t>(std::min(frames, static_cast<double>(share - 1u)));
      }
    }
  }
  Advance(v, DelayOf(v), rate_, rq.startFrame, 1, true);
  return true;
}

void PatchKind::Retire(PatchVoice& v) noexcept {
  if (v.delayBlock < delaySlots_.cap) delaySlots_.Push(v.delayBlock);
  v.delayBlock = 0xFFFFFFFFu;
}

std::size_t PatchKind::PoolBytes(const SourceLimits& limits) const noexcept {
  Carver measure{nullptr, ResidentSynth::PoolBytes(limits), 0};
  const std::size_t blocks = std::min<std::size_t>(kPatchDelayVoices, limits.maxVoices);
  measure.Take<float>(blocks * kPatchDelayFrames);
  measure.Take<SlotIndex>(blocks);
  return measure.used;
}

bool PatchKind::Init(void* pool, std::size_t bytes, const SourceLimits& limits, const SourceServices& services) noexcept {
  if (!ResidentSynth::Init(pool, bytes, limits, services)) return false;
  Carver tail{static_cast<std::uint8_t*>(pool), ResidentSynth::PoolBytes(limits), bytes};
  const auto blocks = static_cast<std::uint32_t>(std::min<std::size_t>(kPatchDelayVoices, limits.maxVoices));
  delay_ = tail.Take<float>(std::size_t{blocks} * kPatchDelayFrames);
  auto* slots = tail.Take<SlotIndex>(blocks);
  if (!tail.ok || !delay_ || !slots) return false;
  delaySlots_.Bind(slots, blocks);
  return true;
}

void PatchKind::Control(const SourceControlOp* ops, std::uint32_t count) noexcept {
  for (unsigned i = 0; i < count; ++i) {
    auto* v = Get(ops[i].sourceSlot);
    if (v && ops[i].op == ControlOp::Seek) Advance(*v, DelayOf(*v), rate_, ops[i].frame, 1, true);
  }
}
void PatchKind::AdvanceVirtual(const AdvanceItem* items, std::uint32_t count,
                               VoiceRenderStatus* status) noexcept {
  for (unsigned i = 0; i < count; ++i) {
    const auto& a = items[i];
    status[i] = {};
    auto* v = Get(a.sourceSlot);
    if (!v) {
      status[i].ended = 1;
      continue;
    }
    if (a.outputFrames) Advance(*v, DelayOf(*v), rate_, a.outputFrames, std::isfinite(a.pitch) ? a.pitch : 0, false);
    a.playhead->frame = v->frame;
    status[i].ended = v->modal ? v->modalState.done : v->finiteDuration && v->frame == v->end;
  }
}
void PatchKind::RenderBatch(const source::RenderBatch& batch, VoiceRenderStatus* status) noexcept {
  for (unsigned k = 0; k < batch.count; ++k) {
    const auto& it = batch.items[k];
    auto& st = status[k];
    st = {};
    auto* v = Get(it.sourceSlot);
    if (!v) {
      st.ended = 1;
      continue;
    }
    if (v->modal) {  // 1.4 stage 3 (D-251): pitch once per call, at the middle of the block
      const double pitch = Modulation(it.pitch, 0.5);
      for (unsigned f = 0; f < it.framesRequested; ++f) {
        const auto at = it.frameOffset + f;
        const float y = ModalStep(v->modalState, v->frame, pitch, rate_);
        v->frame = Plus(v->frame, 1);
        for (unsigned c = 0; c < std::min(it.channels, kMaxChannels); ++c) it.out[c][at] = y;
      }
      ModalCheckDone(v->modalState, v->frame);
      st.ended = v->modalState.done;
      st.framesRendered = it.framesRequested;
      it.playhead->frame = v->frame;
      continue;
    }
    const auto frames =
        v->finiteDuration
            ? static_cast<unsigned>(std::min<std::uint64_t>(it.framesRequested, v->end - v->frame))
            : it.framesRequested;
    if (frames != 0) {
      auto* scratch = batch.scratch;
      const auto mark = scratch ? scratch->used : 0;
      const auto bytes = sizeof(float) * v->count;
      auto* values = scratch && scratch->base && mark <= scratch->bytes &&
                             mark <= SIZE_MAX - bytes - alignof(float)
                         ? static_cast<float*>(scratch->Take(bytes, alignof(float)))
                         : nullptr;
      if (values) {
        for (unsigned f = 0; f < frames; ++f) {
          const auto at = it.frameOffset + f;
          const double position = double(at) / std::max(1u, batch.block.frames);
          const auto y = Evaluate(*v, values, DelayOf(*v), Modulation(it.pitch, position), rate_, it.patchInputs);
          for (unsigned c = 0; c < std::min(it.channels, kMaxChannels); ++c) it.out[c][at] = y;
        }
        scratch->used = mark;
      } else {
        Advance(*v, DelayOf(*v), rate_, frames, Modulation(it.pitch, 1), false);
        st.starved = 1;  // core zeroes all outputs before it calls a source
      }
    }
    st.ended = v->finiteDuration && v->frame == v->end;
    st.framesRendered = frames;
    it.playhead->frame = v->frame;
  }
}
}  // namespace snd::source::detail
