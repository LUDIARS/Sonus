// Narrowing a JSON number to a float column the way the build tool writes it (bank format 2.2 OPRF, WP-09;
// exported for the authoring tool, WP-11, so that the tool reads a document number as the build does without a
// second copy of the rule), and the build's range test of the OPRF float members, made on the double before the
// narrowing (exported for the tool's editor: a number the build refuses never counts as a value).
#ifndef SND_BUILDTOOL_FLOAT_CONVERSION_HPP
#define SND_BUILDTOOL_FLOAT_CONVERSION_HPP

#include <bit>
#include <cstdint>

#include "snd/format/bank_check.hpp"

namespace snd::buildtool {

// x narrowed to float with IEEE round-to-nearest-even, as without FTZ/DAZ, so the bank bytes do not
// depend on the calling thread (1e-40 -> 0x000116C2 with FTZ on as off). Results of magnitude >= FLT_MIN
// are normal and FTZ does not change them; below that the float subnormal is rounded in integers
// (the double's bits; a double subnormal is below half of the smallest float subnormal: +-0).
inline float ToFloat(double x) noexcept {
  const std::uint64_t b = std::bit_cast<std::uint64_t>(x);
  const std::uint32_t e = static_cast<std::uint32_t>((b >> 52) & 0x7FFu);
  if (e >= 1023u - 126u) return static_cast<float>(x);  // |x| >= FLT_MIN (or inf / NaN): FTZ does not apply
  const std::uint32_t sign = (b >> 63) != 0u ? 0x80000000u : 0u;
  if (e == 0u) return std::bit_cast<float>(sign);  // 0 or a double subnormal (< 2^-1022): rounds to +-0
  // |x| = m * 2^(e - 1075) = m * 2^(e - 926) units of the smallest float subnormal (2^-149).
  const std::uint64_t m = (b & 0x000FFFFFFFFFFFFFull) | (1ull << 52);
  const std::uint32_t s = 926u - e;                      // > 29, since e < 897
  if (s > 54u) return std::bit_cast<float>(sign);        // m < 2^53 <= half a unit: rounds to +-0
  std::uint64_t q = m >> s;
  const std::uint64_t rem = m & ((1ull << s) - 1u), half = 1ull << (s - 1u);
  if (rem > half || (rem == half && (q & 1u) != 0u)) ++q;  // nearest, ties to even (q = 2^23 is FLT_MIN)
  return std::bit_cast<float>(sign | static_cast<std::uint32_t>(q));
}

// The range the build accepts for an OPRF float member of a project's "outputProfile" (project-format.md),
// in the project's units, checked on the double before the narrowing.
struct NumberRange {
  double lo, hi;
};
inline constexpr NumberRange kLatencyOffsetMsRange{-1000.0, 1000.0};
inline constexpr NumberRange kStageAmountRange{0.0, 1.0};
inline constexpr NumberRange kTransitionMsRange{0.0, 10000.0};

// True when the finite x lies outside [lo, hi] (lo and hi are 0 or of magnitude >= FLT_MIN), as
// without DAZ. A double subnormal compares equal to 0 under DAZ; it lies strictly between -DBL_MIN and
// +DBL_MIN, so it is on the same side of every such bound as a float subnormal of its sign, and the
// checker's helper places it (bank_check.hpp OutsideRangeNoDaz). -0 is 0.
inline bool OutsideRange(double x, double lo, double hi) noexcept {
  const std::uint64_t b = std::bit_cast<std::uint64_t>(x);
  if ((b & 0x7FF0000000000000ull) == 0u && (b & 0x000FFFFFFFFFFFFFull) != 0u) {
    const float sameSide = std::bit_cast<float>((b >> 63) != 0u ? 0x80000001u : 0x00000001u);
    return bank_format::check::detail::OutsideRangeNoDaz(sameSide, static_cast<float>(lo), static_cast<float>(hi));
  }
  return !(x >= lo && x <= hi);
}
inline bool OutsideRange(double x, NumberRange r) noexcept { return OutsideRange(x, r.lo, r.hi); }

}  // namespace snd::buildtool

#endif  // SND_BUILDTOOL_FLOAT_CONVERSION_HPP
