#include "snd/base/format_conversion.hpp"

#include <cstdio>

// Every snprintf below gets a string literal, so -Wformat checks it against the
// argument. A flag combination is picked from a list of literals; width and
// precision travel as '*' arguments. Combinations C leaves undefined or that
// -Wformat reports are not in the lists; the flags are first reduced the way
// printf itself treats them:
//   '-' wins over '0', '+' wins over ' ' (C 7.21.6.1),
//   an integer conversion with a precision ignores '0',
//   '#' only for o x X and the floating conversions, '+' / ' ' only for the
//   signed and floating conversions.

namespace snd::base {

namespace {

struct Flags {
  int justify;  // 0 = right with blanks, 1 = '-', 2 = '0'
  int sign;     // 0 = none, 1 = '+', 2 = ' '
  int alt;      // 0 / 1 = '#'
};

Flags Reduce(unsigned f) noexcept {
  Flags r{};
  r.justify = (f & kFormatFlagMinus) != 0u ? 1 : (f & kFormatFlagZero) != 0u ? 2 : 0;
  r.sign = (f & kFormatFlagPlus) != 0u ? 1 : (f & kFormatFlagSpace) != 0u ? 2 : 0;
  r.alt = (f & kFormatFlagHash) != 0u ? 1 : 0;
  return r;
}

// Flag lists. Each entry is C(key, flags literal, conversion literal).
// Signed decimal: key = justify * 3 + sign.
#define SND_FMT_SIGNED_P(C, CONV) C(0, "", CONV) C(1, "+", CONV) C(2, " ", CONV) C(3, "-", CONV) C(4, "-+", CONV) C(5, "- ", CONV)
#define SND_FMT_SIGNED(C, CONV) SND_FMT_SIGNED_P(C, CONV) C(6, "0", CONV) C(7, "0+", CONV) C(8, "0 ", CONV)
// Unsigned decimal: key = justify.
#define SND_FMT_DECIMAL_P(C, CONV) C(0, "", CONV) C(1, "-", CONV)
#define SND_FMT_DECIMAL(C, CONV) SND_FMT_DECIMAL_P(C, CONV) C(2, "0", CONV)
// Octal and hexadecimal: key = justify * 2 + alt.
#define SND_FMT_RADIX_P(C, CONV) C(0, "", CONV) C(1, "#", CONV) C(2, "-", CONV) C(3, "-#", CONV)
#define SND_FMT_RADIX(C, CONV) SND_FMT_RADIX_P(C, CONV) C(4, "0", CONV) C(5, "0#", CONV)
// Floating: key = (justify * 3 + sign) * 2 + alt.
#define SND_FMT_FLOATING(C, CONV)                                                                          \
  C(0, "", CONV) C(1, "#", CONV) C(2, "+", CONV) C(3, "+#", CONV) C(4, " ", CONV) C(5, " #", CONV)         \
  C(6, "-", CONV) C(7, "-#", CONV) C(8, "-+", CONV) C(9, "-+#", CONV) C(10, "- ", CONV) C(11, "- #", CONV) \
  C(12, "0", CONV) C(13, "0#", CONV) C(14, "0+", CONV) C(15, "0+#", CONV) C(16, "0 ", CONV) C(17, "0 #", CONV)

#define SND_FMT_CASE_WIDTH(K, F, CONV) \
  case K:                              \
    return std::snprintf(out, n, "%" F "*" CONV, spec.width, value);
#define SND_FMT_CASE_PRECISION(K, F, CONV) \
  case K:                                  \
    return std::snprintf(out, n, "%" F "*.*" CONV, spec.width, spec.precision, value);

// An integer conversion: without a precision all flags of the list, with one
// the list without '0' (justify 2 is then 0).
#define SND_FMT_INTEGER(LIST_P, LIST, KEY_WIDTH, KEY_PRECISION, CONV) \
  if (spec.precision < 0) {                                           \
    switch (KEY_WIDTH) { LIST(SND_FMT_CASE_WIDTH, CONV) default: break; }          \
  } else {                                                            \
    switch (KEY_PRECISION) { LIST_P(SND_FMT_CASE_PRECISION, CONV) default: break; } \
  }                                                                   \
  return -1;

int Signed(char* out, std::size_t n, const ConversionSpec& spec, long long value) noexcept {
  const Flags k = Reduce(spec.flags);
  const int justifyP = k.justify == 2 ? 0 : k.justify;
  SND_FMT_INTEGER(SND_FMT_SIGNED_P, SND_FMT_SIGNED, k.justify * 3 + k.sign, justifyP * 3 + k.sign, "lld")
}

int Unsigned(char* out, std::size_t n, const ConversionSpec& spec, char conversion, unsigned long long value) noexcept {
  const Flags k = Reduce(spec.flags);
  const int justifyP = k.justify == 2 ? 0 : k.justify;
  switch (conversion) {
    case 'u': {
      SND_FMT_INTEGER(SND_FMT_DECIMAL_P, SND_FMT_DECIMAL, k.justify, justifyP, "llu")
    }
    case 'o': {
      SND_FMT_INTEGER(SND_FMT_RADIX_P, SND_FMT_RADIX, k.justify * 2 + k.alt, justifyP * 2 + k.alt, "llo")
    }
    case 'x': {
      SND_FMT_INTEGER(SND_FMT_RADIX_P, SND_FMT_RADIX, k.justify * 2 + k.alt, justifyP * 2 + k.alt, "llx")
    }
    case 'X': {
      SND_FMT_INTEGER(SND_FMT_RADIX_P, SND_FMT_RADIX, k.justify * 2 + k.alt, justifyP * 2 + k.alt, "llX")
    }
    default:
      return -1;
  }
}

// A negative precision is "none" for '*', so the floating formats always carry one.
#define SND_FMT_FLOATING_CASE(CONV) \
  switch (key) { SND_FMT_FLOATING(SND_FMT_CASE_PRECISION, CONV) default: break; } \
  return -1;

int Floating(char* out, std::size_t n, const ConversionSpec& spec, char conversion, double value) noexcept {
  const Flags k = Reduce(spec.flags);
  const int key = (k.justify * 3 + k.sign) * 2 + k.alt;
  switch (conversion) {
    case 'f': { SND_FMT_FLOATING_CASE("f") }
    case 'F': { SND_FMT_FLOATING_CASE("F") }
    case 'e': { SND_FMT_FLOATING_CASE("e") }
    case 'E': { SND_FMT_FLOATING_CASE("E") }
    case 'g': { SND_FMT_FLOATING_CASE("g") }
    case 'G': { SND_FMT_FLOATING_CASE("G") }
    case 'a': { SND_FMT_FLOATING_CASE("a") }
    case 'A': { SND_FMT_FLOATING_CASE("A") }
    default:
      return -1;
  }
}

#undef SND_FMT_FLOATING_CASE
#undef SND_FMT_INTEGER
#undef SND_FMT_CASE_PRECISION
#undef SND_FMT_CASE_WIDTH
#undef SND_FMT_FLOATING
#undef SND_FMT_RADIX
#undef SND_FMT_RADIX_P
#undef SND_FMT_DECIMAL
#undef SND_FMT_DECIMAL_P
#undef SND_FMT_SIGNED
#undef SND_FMT_SIGNED_P

bool Left(const ConversionSpec& spec) noexcept { return (spec.flags & kFormatFlagMinus) != 0u; }

}  // namespace

unsigned FormatFlagOf(char c) noexcept {
  switch (c) {
    case '-': return kFormatFlagMinus;
    case '+': return kFormatFlagPlus;
    case ' ': return kFormatFlagSpace;
    case '#': return kFormatFlagHash;
    case '0': return kFormatFlagZero;
    default: return 0u;
  }
}

int FormatSigned(char* out, std::size_t n, const ConversionSpec& spec, long long value) noexcept {
  return Signed(out, n, spec, value);
}

int FormatUnsigned(char* out, std::size_t n, const ConversionSpec& spec, char conversion,
                   unsigned long long value) noexcept {
  return Unsigned(out, n, spec, conversion, value);
}

int FormatFloating(char* out, std::size_t n, const ConversionSpec& spec, char conversion, double value) noexcept {
  return Floating(out, n, spec, conversion, value);
}

int FormatString(char* out, std::size_t n, const ConversionSpec& spec, const char* value) noexcept {
  return Left(spec) ? std::snprintf(out, n, "%-*.*s", spec.width, spec.precision, value)
                    : std::snprintf(out, n, "%*.*s", spec.width, spec.precision, value);
}

int FormatCharacter(char* out, std::size_t n, const ConversionSpec& spec, int value) noexcept {
  return Left(spec) ? std::snprintf(out, n, "%-*c", spec.width, value) : std::snprintf(out, n, "%*c", spec.width, value);
}

int FormatPointer(char* out, std::size_t n, const ConversionSpec& spec, const void* value) noexcept {
  return Left(spec) ? std::snprintf(out, n, "%-*p", spec.width, value) : std::snprintf(out, n, "%*p", spec.width, value);
}

}  // namespace snd::base
