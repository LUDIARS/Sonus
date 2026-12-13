// PTCH v1 (D-06). Shared by the bank checker, build tool and resident source.
// Contract 1.4 / bank 2.3 (D-246, D-247) adds, within v1: the ops Input (a game value) and
// Random (a per-voice constant from the voice seed), and an optional modulation input `b` of
// Oscillator (frequency x 2^b) and Lowpass (cutoff x 2^b). A bank below 2.3 uses none of them.
// Stage 2 of contract 1.4 (D-249) adds, still within v1 and bank 2.3: Bandpass, Highpass, PhaseMod
// (sine with phase modulation: FM), Ramp (an envelope for pitch and other controls), Shaper, Delay
// and Comb. Delay and Comb share one delay memory per voice (kPatchDelayFrames frames).
#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <iterator>

// Preserve the source helper API (including its C++ type names).
namespace snd::source {
enum class PatchOp : std::uint8_t {
  Constant,
  Oscillator,
  WhiteNoise,
  Add,
  Multiply,
  Lowpass,
  Adsr,
  Lfo,
  RandomHold,
  Clip,
  Output,
  Input,   // 1.4 (D-246): arg0 = input index, arg1 = smoothing seconds, arg2 = value until set
  Random,  // 1.4 (D-247): arg0 + (arg1 - arg0) * u, u in [0, 1) fixed per voice by its seed
  // 1.4 stage 2 (D-249)
  Bandpass,  // a; arg0 = centre Hz, arg1 = Q. Unity gain at the centre. b: centre x 2^b
  Highpass,  // a; arg0 = cutoff Hz (one pole). b: cutoff x 2^b
  PhaseMod,  // a = phase offset (cycles) x arg1; arg0 = frequency Hz, arg1 = index. Sine. b: octaves
  Ramp,      // arg0 -> arg1 linearly over arg2 seconds, then holds arg1
  Shaper,    // a; tanh(arg0 * a) / tanh(arg0), arg0 = drive (0 = pass through)
  Delay,     // a; arg0 = seconds, arg1 = feedback, arg2 = wet mix
  Comb       // a; arg0 = frequency Hz (delay 1 / f), arg1 = feedback, arg2 = damping. b: octaves
};
inline constexpr unsigned kPatchMaxNodes = 16;
inline constexpr std::uint8_t kPatchNoInput = 255;
inline constexpr unsigned kPatchInputs = 8;  // 1.4 (D-246): game values per playback
// 1.4 stage 2 (D-249): delay memory of one voice, split evenly between its Delay / Comb nodes
// (a longer time is held at the slice), and the voices that may hold such memory at once.
inline constexpr unsigned kPatchDelayFrames = 4096;
inline constexpr unsigned kPatchDelayVoices = 32;
inline constexpr std::size_t PatchProgramBytes(unsigned count) noexcept {
  return 12u + 20u * std::size_t{count};
}
struct PatchNode {
  PatchOp op = PatchOp::Constant;
  std::uint8_t a = kPatchNoInput, b = kPatchNoInput;
  std::uint8_t waveform = 0;  // oscillator: bank_format::Waveform
  float arg[4]{};             // see D-204, D-06-patch-format.md
};
}  // namespace snd::source

namespace snd::bank_format::patch {
using snd::source::PatchOp;
using snd::source::PatchNode;
using snd::source::kPatchMaxNodes;
using snd::source::kPatchNoInput;
using snd::source::PatchProgramBytes;
using snd::source::kPatchInputs;
using snd::source::kPatchDelayFrames;
struct Bounds { double lo, hi; };
struct OpInfo {
  const char* name;
  unsigned inputs, args;
  Bounds bounds[4];
  bool modulation = false;  // 1.4: `b` may name an earlier node (octaves added to the rate)
};
// Index is the wire opcode. Unused arguments must contain zero.
inline constexpr OpInfo kOps[] = {
    {"constant", 0, 1, {{-16, 16}}}, {"oscillator", 0, 2, {{0, 192000}, {0, 1}}, true},
    {"whiteNoise", 0, 0, {}}, {"add", 2, 0, {}}, {"multiply", 2, 0, {}},
    {"lowpass", 1, 1, {{0, 192000}}, true}, {"adsr", 0, 4, {{0, 60}, {0, 60}, {0, 1}, {0, 60}}},
    {"lfo", 0, 1, {{0, 200}}}, {"randomHold", 0, 1, {{0, 200}}}, {"clip", 1, 1, {{0, 16}}},
    {"output", 1, 0, {}},
    {"input", 0, 3, {{0, kPatchInputs - 1}, {0, 10}, {-16, 16}}},
    {"random", 0, 2, {{-16, 16}, {-16, 16}}},
    {"bandpass", 1, 2, {{0, 192000}, {0.1, 64}}, true},
    {"highpass", 1, 1, {{0, 192000}}, true},
    {"phaseMod", 1, 2, {{0, 192000}, {0, 16}}, true},
    {"ramp", 0, 3, {{-16, 16}, {-16, 16}, {0, 60}}},
    {"shaper", 1, 1, {{0, 64}}},
    {"delay", 1, 3, {{0, 1}, {-0.99, 0.99}, {0, 1}}},
    {"comb", 1, 3, {{1, 20000}, {-0.999, 0.999}, {0, 1}}, true}};
static_assert(std::size(kOps) == static_cast<unsigned>(PatchOp::Comb) + 1);

inline bool ValidGraph(const PatchNode* nodes, unsigned count) noexcept {
  if (!nodes || count < 2 || count > kPatchMaxNodes || nodes[count - 1].op != PatchOp::Output)
    return false;
  unsigned used = 1u << (count - 1);
  for (unsigned i = count; i-- > 0;) {
    const auto& n = nodes[i];
    if (!(used & (1u << i)) || (n.op == PatchOp::Output && i + 1 != count)) return false;
    const auto op = static_cast<unsigned>(n.op);
    if (op >= std::size(kOps) || n.waveform > 4) return false;
    const auto& info = kOps[op];
    const auto inputs = info.inputs;
    for (unsigned j = 0; j < 4; ++j) {
      // Compared as binary32, the type of the argument: a bound such as -0.99 means -0.99f.
      if (!(n.arg[j] >= static_cast<float>(info.bounds[j].lo) && n.arg[j] <= static_cast<float>(info.bounds[j].hi)))
        return false;
    }
    if (n.op != PatchOp::Oscillator && n.waveform != 0) return false;
    if (n.op == PatchOp::Input && n.arg[0] != static_cast<float>(static_cast<unsigned>(n.arg[0]))) return false;
    const bool b = inputs == 2 || (info.modulation && n.b != kPatchNoInput);
    if (inputs >= 1 ? n.a >= i : n.a != kPatchNoInput) return false;
    if (b ? n.b >= i : n.b != kPatchNoInput) return false;
    if (inputs >= 1) used |= 1u << n.a;
    if (b) used |= 1u << n.b;
  }
  return true;
}
inline unsigned U16(const std::uint8_t* p) noexcept {
  return p[0] | (unsigned(p[1]) << 8);
}

inline unsigned Decode(const std::uint8_t* data, std::size_t bytes, PatchNode* out) noexcept {
  if (!data || bytes < 12 || std::memcmp(data, "PTCH", 4) || U16(data + 4) != 1 ||
      U16(data + 10) != 0)
    return 0;
  const unsigned count = U16(data + 6);
  if (!count || count > kPatchMaxNodes || U16(data + 8) != count - 1 ||
      bytes != PatchProgramBytes(count))
    return 0;
  PatchNode nodes[kPatchMaxNodes];
  for (unsigned i = 0; i < count; ++i) {
    const auto* p = data + 12 + 20 * i;
    auto& n = nodes[i];
    n.op = static_cast<PatchOp>(p[0]);
    n.a = p[1];
    n.b = p[2];
    n.waveform = p[3];
    for (unsigned j = 0; j < 4; ++j) {
      const auto* f = p + 4 + 4 * j;
      std::uint32_t bits = 0;
      for (unsigned k = 0; k < 4; ++k) bits |= std::uint32_t{f[k]} << (8 * k);
      n.arg[j] = std::bit_cast<float>(bits);
    }
  }
  if (!ValidGraph(nodes, count)) return 0;
  if (out) std::copy_n(nodes, count, out);
  return count;
}
inline bool ValidatePatchProgram(const std::uint8_t* data, std::size_t bytes) noexcept {
  return Decode(data, bytes, nullptr) != 0;
}
inline std::size_t Encode(const PatchNode* nodes, unsigned count, std::uint8_t* dst,
                              std::size_t capacity) noexcept {
  if (!dst || capacity < PatchProgramBytes(count) || !ValidGraph(nodes, count)) return 0;
  const std::uint8_t header[] = {'P',
                                 'T',
                                 'C',
                                 'H',
                                 1,
                                 0,
                                 static_cast<std::uint8_t>(count),
                                 0,
                                 static_cast<std::uint8_t>(count - 1),
                                 0,
                                 0,
                                 0};
  std::memcpy(dst, header, sizeof(header));
  for (unsigned i = 0; i < count; ++i) {
    auto* p = dst + 12 + 20 * i;
    const auto& n = nodes[i];
    p[0] = static_cast<std::uint8_t>(n.op);
    p[1] = n.a;
    p[2] = n.b;
    p[3] = n.waveform;
    for (unsigned j = 0; j < 4; ++j) {
      const auto bits = std::bit_cast<std::uint32_t>(n.arg[j]);
      for (unsigned k = 0; k < 4; ++k)
        p[4 + 4 * j + k] = static_cast<std::uint8_t>(bits >> (8 * k));
    }
  }
  return PatchProgramBytes(count);
}
}  // namespace snd::bank_format::patch
