// snd::base::Format* (format_conversion.hpp): one printf conversion with flags,
// width and precision chosen at run time. The expected strings are what C's
// printf gives for the same conversion (C 7.21.6.1), written out by hand.
#include <cstdio>
#include <string>

#include "snd/base/format_conversion.hpp"
#include "snd/test/test.hpp"

using namespace snd::base;

namespace {

ConversionSpec Spec(const char* flags, int width = 0, int precision = -1) {
  ConversionSpec s;
  for (const char* f = flags; *f != '\0'; ++f) s.flags |= FormatFlagOf(*f);
  s.width = width;
  s.precision = precision;
  return s;
}

std::string Signed(const ConversionSpec& s, long long v) {
  char b[64];
  FormatSigned(b, sizeof b, s, v);
  return b;
}
std::string Unsigned(const ConversionSpec& s, char conv, unsigned long long v) {
  char b[64];
  FormatUnsigned(b, sizeof b, s, conv, v);
  return b;
}
std::string Floating(const ConversionSpec& s, char conv, double v) {
  char b[64];
  FormatFloating(b, sizeof b, s, conv, v);
  return b;
}

}  // namespace

SND_TEST(FormatConversion, FlagsOfPrintf) {
  SND_CHECK_EQ(FormatFlagOf('-'), kFormatFlagMinus);
  SND_CHECK_EQ(FormatFlagOf('+'), kFormatFlagPlus);
  SND_CHECK_EQ(FormatFlagOf(' '), kFormatFlagSpace);
  SND_CHECK_EQ(FormatFlagOf('#'), kFormatFlagHash);
  SND_CHECK_EQ(FormatFlagOf('0'), kFormatFlagZero);
  SND_CHECK_EQ(FormatFlagOf('1'), 0u);
  SND_CHECK_EQ(FormatFlagOf('d'), 0u);
}

SND_TEST(FormatConversion, SignedDecimal) {
  SND_CHECK_EQ(Signed(Spec(""), 42), std::string("42"));
  SND_CHECK_EQ(Signed(Spec("+", 6), 42), std::string("   +42"));
  SND_CHECK_EQ(Signed(Spec("-", 6), 42), std::string("42    "));
  SND_CHECK_EQ(Signed(Spec("0", 6), -42), std::string("-00042"));
  SND_CHECK_EQ(Signed(Spec(" "), 42), std::string(" 42"));
  SND_CHECK_EQ(Signed(Spec("+ "), 42), std::string("+42"));     // '+' wins over ' '
  SND_CHECK_EQ(Signed(Spec("-0", 4), 42), std::string("42  "));  // '-' wins over '0'
  SND_CHECK_EQ(Signed(Spec("0", 6, 3), 42), std::string("   042"));  // a precision ignores '0'
  SND_CHECK_EQ(Signed(Spec("", -4), 7), std::string("7   "));    // negative width = '-'
  SND_CHECK_EQ(Signed(Spec("#", 3), 5), std::string("  5"));     // '#' does not apply to d
  SND_CHECK_EQ(Signed(Spec(""), -9223372036854775807LL - 1), std::string("-9223372036854775808"));
}

SND_TEST(FormatConversion, UnsignedRadix) {
  SND_CHECK_EQ(Unsigned(Spec("#"), 'x', 255u), std::string("0xff"));
  SND_CHECK_EQ(Unsigned(Spec("#0", 6), 'X', 255u), std::string("0X00FF"));
  SND_CHECK_EQ(Unsigned(Spec("#"), 'o', 8u), std::string("010"));
  SND_CHECK_EQ(Unsigned(Spec("+"), 'u', 7u), std::string("7"));  // no sign for unsigned
  SND_CHECK_EQ(Unsigned(Spec("-", 5, 3), 'x', 10u), std::string("00a  "));
  SND_CHECK_EQ(Unsigned(Spec(""), 'u', 18446744073709551615ULL), std::string("18446744073709551615"));
  char b[8];
  SND_CHECK(FormatUnsigned(b, sizeof b, Spec(""), 'q', 1u) < 0);
}

SND_TEST(FormatConversion, FloatingConversions) {
  SND_CHECK_EQ(Floating(Spec("", 0, 2), 'f', 3.14159), std::string("3.14"));
  SND_CHECK_EQ(Floating(Spec("+", 0, 1), 'e', 1500.0), std::string("+1.5e+03"));
  SND_CHECK_EQ(Floating(Spec("#"), 'g', 1.0), std::string("1.00000"));
  SND_CHECK_EQ(Floating(Spec("0", 8, 1), 'f', -2.5), std::string("-00002.5"));
  SND_CHECK_EQ(Floating(Spec("- ", 7, 1), 'f', 2.5), std::string(" 2.5   "));
  SND_CHECK_EQ(Floating(Spec(""), 'G', 0.0001), std::string("0.0001"));
  SND_CHECK_EQ(Floating(Spec("", 0, 0), 'a', 1.0), std::string("0x1p+0"));
  char b[8];
  SND_CHECK(FormatFloating(b, sizeof b, Spec(""), 'd', 1.0) < 0);
}

SND_TEST(FormatConversion, TextCharacterAndPointer) {
  char b[32];
  FormatString(b, sizeof b, Spec("", 5, 3), "abcdef");
  SND_CHECK_EQ(std::string(b), std::string("  abc"));
  FormatString(b, sizeof b, Spec("-", 5), "ab");
  SND_CHECK_EQ(std::string(b), std::string("ab   "));
  FormatCharacter(b, sizeof b, Spec("-", 3), 'x');
  SND_CHECK_EQ(std::string(b), std::string("x  "));
  FormatCharacter(b, sizeof b, Spec("0+", 3), 'y');  // only '-' applies to c
  SND_CHECK_EQ(std::string(b), std::string("  y"));
  char p[32];
  const int k = FormatPointer(b, sizeof b, Spec(""), b);
  std::snprintf(p, sizeof p, "%p", static_cast<const void*>(b));
  SND_CHECK_EQ(std::string(b, static_cast<std::size_t>(k)), std::string(p));
}

SND_TEST(FormatConversion, TruncatesLikeSnprintf) {
  char b[4];
  SND_CHECK_EQ(FormatSigned(b, sizeof b, Spec(""), 12345), 5);
  SND_CHECK_EQ(std::string(b), std::string("123"));
  SND_CHECK_EQ(FormatSigned(nullptr, 0, Spec(""), 12345), 5);  // size only
}
