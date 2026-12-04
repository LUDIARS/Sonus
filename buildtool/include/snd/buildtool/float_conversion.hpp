// Narrowing a JSON number to a float column the way the build tool writes it (bank format 2.2 OPRF, WP-09;
// exported for the authoring tool, WP-11, so that the tool reads a document number as the build does without a
// second copy of the rule).
#ifndef SND_BUILDTOOL_FLOAT_CONVERSION_HPP
#define SND_BUILDTOOL_FLOAT_CONVERSION_HPP

#include <bit>
#include <cstdint>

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

}  // namespace snd::buildtool

#endif  // SND_BUILDTOOL_FLOAT_CONVERSION_HPP
