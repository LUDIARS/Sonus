#pragma once
// One printf conversion with flags, width and precision chosen at run time
// (FormatLogEntry, the tool's SnprintfFinite). Each call reaches snprintf with
// a literal format ("%-+*.*lld" ...), so the compiler checks every format
// against its argument; the run-time parts go in as '*' arguments. The output
// is exactly what snprintf gives for "%<flags><width>.<precision><conversion>".
//
// RT: no allocation, no locks (snprintf only).

#include <cstddef>

namespace snd::base {

// Flag bits, in the order the formats spell them: '-' '+' ' ' '#' '0'.
inline constexpr unsigned kFormatFlagMinus = 1u;
inline constexpr unsigned kFormatFlagPlus = 2u;
inline constexpr unsigned kFormatFlagSpace = 4u;
inline constexpr unsigned kFormatFlagHash = 8u;
inline constexpr unsigned kFormatFlagZero = 16u;

struct ConversionSpec {
  unsigned flags = 0u;  // kFormatFlag* bits
  int width = 0;        // 0 = none; negative = left-justified (printf's rule for '*')
  int precision = -1;   // negative = none (printf's rule for '*')
};

// The flag bit for c, or 0 when c is not a printf flag.
unsigned FormatFlagOf(char c) noexcept;

// Each writes one conversion into out[0, n) like snprintf (NUL-terminated when
// n > 0) and returns snprintf's result: the length the full text has, or a
// negative value for a conversion letter the function does not take.
//   FormatSigned:   'd' 'i'
//   FormatUnsigned: 'u' 'o' 'x' 'X'
//   FormatFloating: 'f' 'F' 'e' 'E' 'g' 'G' 'a' 'A'
// %s, %c and %p take only '-' of the flags and no precision for %c / %p
// (the other combinations are undefined in C); the rest is ignored.
int FormatSigned(char* out, std::size_t n, const ConversionSpec& spec, long long value) noexcept;
int FormatUnsigned(char* out, std::size_t n, const ConversionSpec& spec, char conversion,
                   unsigned long long value) noexcept;
int FormatFloating(char* out, std::size_t n, const ConversionSpec& spec, char conversion, double value) noexcept;
int FormatString(char* out, std::size_t n, const ConversionSpec& spec, const char* value) noexcept;
int FormatCharacter(char* out, std::size_t n, const ConversionSpec& spec, int value) noexcept;
int FormatPointer(char* out, std::size_t n, const ConversionSpec& spec, const void* value) noexcept;

}  // namespace snd::base
