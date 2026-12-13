// MODL v1: a sound as a set of decaying sinusoids (modal synthesis), contract 1.4 stage 3
// (D-251). Shared by the bank checker, the build tool, the recorder and the resident source.
//
// A MODL program is the second program form of a Patch synth (SYNP kind 3, PTCH chunk; the
// first is the PTCH node graph). Byte layout (little endian, no alignment assumed):
//   0  u8[4]  "MODL"
//   4  u16    version 1
//   6  u16    mode count N, 1..kModalMaxModes
//   8  u8     excitation: 0 impulse, 1 noise burst
//   9  u8[3]  reserved 0
//   12 f32    burst seconds [0, 0.1] (noise burst length; 0 with noise = one sample)
//   16 f32    brightness Hz [0, 192000]: one-pole lowpass on the excitation, 0 = none
//   20 f32    jitter cents [0, 100]: each mode detuned per voice by up to +-this (voice seed)
//   24 f32    decay scale [0.01, 100]: multiplies every decay time
//   28 u32    reserved 0
//   32 + 12i  f32 frequency Hz [1, 192000], f32 decay seconds (to -60 dB) [0.001, 60],
//             f32 amplitude [-16, 16]
// Exactly 32 + 12 N bytes. Every float finite and in range.
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace snd::bank_format::modal {
inline constexpr unsigned kModalMaxModes = 32;
inline constexpr std::size_t kModalHeaderBytes = 32;
inline constexpr std::size_t ModalProgramBytes(unsigned modes) noexcept {
  return kModalHeaderBytes + 12u * std::size_t{modes};
}
enum class Excitation : std::uint8_t { Impulse = 0, Noise = 1 };

struct Mode {
  float hz = 0, decaySeconds = 0, amplitude = 0;
};
struct Program {
  Excitation excitation = Excitation::Impulse;
  float burstSeconds = 0, brightnessHz = 0, jitterCents = 0, decayScale = 1;
  unsigned count = 0;
  Mode modes[kModalMaxModes]{};
};

inline bool In(float v, double lo, double hi) noexcept {
  return v >= static_cast<float>(lo) && v <= static_cast<float>(hi);  // false for NaN
}
inline bool Valid(const Program& p) noexcept {
  if (p.count < 1 || p.count > kModalMaxModes || static_cast<unsigned>(p.excitation) > 1u ||
      !In(p.burstSeconds, 0, 0.1) || !In(p.brightnessHz, 0, 192000) || !In(p.jitterCents, 0, 100) ||
      !In(p.decayScale, 0.01, 100))
    return false;
  for (unsigned i = 0; i < p.count; ++i) {
    const auto& m = p.modes[i];
    if (!In(m.hz, 1, 192000) || !In(m.decaySeconds, 0.001, 60) || !In(m.amplitude, -16, 16)) return false;
  }
  return true;
}

namespace wire {
inline unsigned U16(const std::uint8_t* p) noexcept { return p[0] | (unsigned{p[1]} << 8); }
inline std::uint32_t U32(const std::uint8_t* p) noexcept {
  return std::uint32_t{p[0]} | (std::uint32_t{p[1]} << 8) | (std::uint32_t{p[2]} << 16) | (std::uint32_t{p[3]} << 24);
}
inline float F32(const std::uint8_t* p) noexcept { return std::bit_cast<float>(U32(p)); }
inline void Put32(std::uint8_t* p, std::uint32_t v) noexcept {
  for (unsigned k = 0; k < 4; ++k) p[k] = static_cast<std::uint8_t>(v >> (8 * k));
}
inline void PutF(std::uint8_t* p, float v) noexcept { Put32(p, std::bit_cast<std::uint32_t>(v)); }
}  // namespace wire

inline bool IsModal(std::span<const std::uint8_t> program) noexcept {
  return program.data() && program.size() >= 4 && std::memcmp(program.data(), "MODL", 4) == 0;
}

// Fills `out` (if given) and returns true for a valid program of exactly `bytes` bytes.
inline bool Decode(std::span<const std::uint8_t> program, Program* out) noexcept {
  const std::uint8_t* data = program.data();
  const std::size_t bytes = program.size();
  if (!IsModal(program) || bytes < kModalHeaderBytes || wire::U16(data + 4) != 1) return false;
  Program p;
  p.count = wire::U16(data + 6);
  if (p.count < 1 || p.count > kModalMaxModes || bytes != ModalProgramBytes(p.count) || data[9] || data[10] ||
      data[11] || wire::U32(data + 28) != 0u)
    return false;
  p.excitation = static_cast<Excitation>(data[8]);
  p.burstSeconds = wire::F32(data + 12);
  p.brightnessHz = wire::F32(data + 16);
  p.jitterCents = wire::F32(data + 20);
  p.decayScale = wire::F32(data + 24);
  for (unsigned i = 0; i < p.count; ++i) {
    const auto* m = data + kModalHeaderBytes + 12 * i;
    p.modes[i] = {wire::F32(m), wire::F32(m + 4), wire::F32(m + 8)};
  }
  if (!Valid(p)) return false;
  if (out) *out = p;
  return true;
}

// Writes a valid program; returns its size, or 0 (nothing written) when it is invalid or
// does not fit.
inline std::size_t Encode(const Program& p, std::uint8_t* dst, std::size_t capacity) noexcept {
  if (!dst || !Valid(p) || capacity < ModalProgramBytes(p.count)) return 0;
  std::memset(dst, 0, ModalProgramBytes(p.count));
  std::memcpy(dst, "MODL", 4);
  dst[4] = 1;
  dst[6] = static_cast<std::uint8_t>(p.count);
  dst[8] = static_cast<std::uint8_t>(p.excitation);
  wire::PutF(dst + 12, p.burstSeconds);
  wire::PutF(dst + 16, p.brightnessHz);
  wire::PutF(dst + 20, p.jitterCents);
  wire::PutF(dst + 24, p.decayScale);
  for (unsigned i = 0; i < p.count; ++i) {
    auto* m = dst + kModalHeaderBytes + 12 * i;
    wire::PutF(m, p.modes[i].hz);
    wire::PutF(m + 4, p.modes[i].decaySeconds);
    wire::PutF(m + 8, p.modes[i].amplitude);
  }
  return ModalProgramBytes(p.count);
}
}  // namespace snd::bank_format::modal
