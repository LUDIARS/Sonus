// Independent tests of SanitizeDeviceName (seam S1, CONTRACTS.md D-224, WP-02 design 3), written from
// the design's rules and from the Unicode definition of well-formed UTF-8 (The Unicode Standard,
// chapter 3.9, table 3-7 "Well-Formed UTF-8 Byte Sequences"), not from the implementation.
//
// Rules (design 3, in order, per decoded code point):
//  1. strict UTF-8; each ill-formed lead byte -> one U+FFFD, decoding resumes at the next byte; REPLACED
//  2. U+0000..001F, U+007F, U+0080..009F, U+2028, U+2029 -> one space; REPLACED
//  3. removed (REPLACED): U+061C, U+200E, U+200F, U+202A..202E, U+2066..2069, U+FEFF
//  4. runs of spaces -> one; leading / trailing spaces dropped (no flag)
//  5. at most 127 bytes, never inside a code point; TRUNCATED when anything was cut
// Input ends at the first NUL or after inBytes; `out` is fully written (text, NUL, zero fill);
// in == nullptr or nothing printable left -> all zero.
//
// The reference below (Ref) is a second, deliberately plain implementation of those rules. Two points
// the rules leave open are accepted either way and named where they are checked: whether REPLACED is
// raised for a replacement that lies entirely beyond the 127-byte cut (an implementation may stop
// decoding once the output is full), and the flags of an input that leaves nothing printable.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "snd/platform/device_info.hpp"
#include "snd/test/test.hpp"

using snd::platform::SanitizeDeviceName;

namespace {

constexpr std::uint32_t kTrunc = SND_DEVICE_INFO_NAME_TRUNCATED;
constexpr std::uint32_t kRepl = SND_DEVICE_INFO_NAME_REPLACED;

struct Rng {
  std::uint64_t s;
  explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 1u) {}
  std::uint32_t Next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return static_cast<std::uint32_t>(s >> 16);
  }
};

// ---- reference --------------------------------------------------------------------------------

// Length of the well-formed sequence at p[0..n), or 0 (Unicode table 3-7).
std::size_t WellFormed(const unsigned char* p, std::size_t n, std::uint32_t* cp) {
  const unsigned char b0 = p[0];
  if (b0 < 0x80u) {
    *cp = b0;
    return 1;
  }
  auto in = [](unsigned char b, unsigned lo, unsigned hi) { return b >= lo && b <= hi; };
  if (in(b0, 0xC2, 0xDF)) {
    if (n < 2 || !in(p[1], 0x80, 0xBF)) return 0;
    *cp = (static_cast<std::uint32_t>(b0 & 0x1Fu) << 6) | (p[1] & 0x3Fu);
    return 2;
  }
  if (in(b0, 0xE0, 0xEF)) {
    unsigned lo = 0x80, hi = 0xBF;
    if (b0 == 0xE0) lo = 0xA0;
    if (b0 == 0xED) hi = 0x9F;
    if (n < 3 || !in(p[1], lo, hi) || !in(p[2], 0x80, 0xBF)) return 0;
    *cp = (static_cast<std::uint32_t>(b0 & 0x0Fu) << 12) | (static_cast<std::uint32_t>(p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
    return 3;
  }
  if (in(b0, 0xF0, 0xF4)) {
    unsigned lo = 0x80, hi = 0xBF;
    if (b0 == 0xF0) lo = 0x90;
    if (b0 == 0xF4) hi = 0x8F;
    if (n < 4 || !in(p[1], lo, hi) || !in(p[2], 0x80, 0xBF) || !in(p[3], 0x80, 0xBF)) return 0;
    *cp = (static_cast<std::uint32_t>(b0 & 0x07u) << 18) | (static_cast<std::uint32_t>(p[1] & 0x3Fu) << 12) |
          (static_cast<std::uint32_t>(p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
    return 4;
  }
  return 0;  // 80..C1, F5..FF
}

bool IsControl(std::uint32_t c) {
  return c <= 0x1Fu || c == 0x7Fu || (c >= 0x80u && c <= 0x9Fu) || c == 0x2028u || c == 0x2029u;
}
bool IsRemoved(std::uint32_t c) {
  return c == 0x061Cu || c == 0x200Eu || c == 0x200Fu || (c >= 0x202Au && c <= 0x202Eu) ||
         (c >= 0x2066u && c <= 0x2069u) || c == 0xFEFFu;
}

void Encode(std::uint32_t c, std::string* s) {
  if (c < 0x80u) {
    s->push_back(static_cast<char>(c));
  } else if (c < 0x800u) {
    s->push_back(static_cast<char>(0xC0u | (c >> 6)));
    s->push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
  } else if (c < 0x10000u) {
    s->push_back(static_cast<char>(0xE0u | (c >> 12)));
    s->push_back(static_cast<char>(0x80u | ((c >> 6) & 0x3Fu)));
    s->push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
  } else {
    s->push_back(static_cast<char>(0xF0u | (c >> 18)));
    s->push_back(static_cast<char>(0x80u | ((c >> 12) & 0x3Fu)));
    s->push_back(static_cast<char>(0x80u | ((c >> 6) & 0x3Fu)));
    s->push_back(static_cast<char>(0x80u | (c & 0x3Fu)));
  }
}

struct RefOut {
  std::string text;
  std::uint32_t flags = 0;
  bool replacedBeforeCut = false;  // a replacement that influences the kept text (or no cut at all)
};

RefOut Ref(const char* in, std::size_t inBytes) {
  RefOut r;
  if (in == nullptr) return r;
  std::size_t n = 0;
  while (n < inBytes && in[n] != '\0') ++n;
  const auto* p = reinterpret_cast<const unsigned char*>(in);
  // Code points after rules 1..3, each with the input offset it came from.
  struct Cp {
    std::uint32_t c;
    std::size_t at;
  };
  std::vector<Cp> cps;
  std::vector<std::size_t> replacedAt;
  for (std::size_t i = 0; i < n;) {
    std::uint32_t c = 0;
    const std::size_t len = WellFormed(p + i, n - i, &c);
    const std::size_t at = i;
    if (len == 0) {
      c = 0xFFFDu;
      replacedAt.push_back(at);
      i += 1;
    } else {
      i += len;
    }
    if (IsControl(c)) {
      replacedAt.push_back(at);
      c = 0x20u;
    } else if (IsRemoved(c)) {
      replacedAt.push_back(at);
      continue;
    }
    cps.push_back({c, at});
  }
  // Rule 4.
  std::vector<Cp> col;
  for (const Cp& c : cps) {
    if (c.c == 0x20u && (col.empty() || col.back().c == 0x20u)) continue;
    col.push_back(c);
  }
  while (!col.empty() && col.back().c == 0x20u) col.pop_back();
  // Rule 5.
  std::size_t cutAt = SIZE_MAX;  // input offset of the first code point not kept
  for (std::size_t k = 0; k < col.size(); ++k) {
    std::string next = r.text;
    Encode(col[k].c, &next);
    if (next.size() > 127u) {
      cutAt = col[k].at;
      r.flags |= kTrunc;
      break;
    }
    r.text.swap(next);
  }
  while (!r.text.empty() && r.text.back() == ' ') r.text.pop_back();
  if (!replacedAt.empty()) r.flags |= kRepl;
  for (std::size_t a : replacedAt) r.replacedBeforeCut = r.replacedBeforeCut || a < cutAt;
  return r;
}

// ---- checks -------------------------------------------------------------------------------------

bool ValidUtf8NoForbidden(const char* s, std::size_t n) {
  const auto* p = reinterpret_cast<const unsigned char*>(s);
  for (std::size_t i = 0; i < n;) {
    std::uint32_t c = 0;
    const std::size_t len = WellFormed(p + i, n - i, &c);
    if (len == 0 || IsControl(c) || IsRemoved(c)) return false;
    i += len;
  }
  return true;
}

struct Failures {
  std::uint32_t n = 0;
};

// Runs the sanitiser on `in` (inBytes) and compares with Ref and the output invariants.
bool CheckOne(const char* in, std::size_t inBytes, Failures* fails, const char* what) {
  char out[SND_DEVICE_NAME_BYTES];
  std::memset(out, 0xAA, sizeof out);
  const std::uint32_t flags = SanitizeDeviceName(in, inBytes, out);
  const RefOut ref = Ref(in, inBytes);
  bool ok = true;
  // Text, NUL and zero fill.
  char want[SND_DEVICE_NAME_BYTES] = {};
  std::memcpy(want, ref.text.data(), ref.text.size());
  ok = ok && std::memcmp(out, want, sizeof out) == 0;
  // Flags: TRUNCATED exact; REPLACED exact unless every replacement lies beyond the cut, or nothing
  // printable is left (the rules do not say).
  ok = ok && (flags & ~(kTrunc | kRepl)) == 0u;
  ok = ok && (flags & kTrunc) == (ref.flags & kTrunc);
  if (ref.text.empty()) {
    ok = ok && (flags & kRepl) <= (ref.flags & kRepl);
  } else if ((ref.flags & kTrunc) != 0u && !ref.replacedBeforeCut) {
    ok = ok && (flags & kRepl) <= (ref.flags & kRepl);
  } else {
    ok = ok && (flags & kRepl) == (ref.flags & kRepl);
  }
  // Invariants independent of Ref.
  const std::size_t len = strnlen(out, sizeof out);
  ok = ok && len <= 127u && ValidUtf8NoForbidden(out, len);
  for (std::size_t i = len; i < sizeof out; ++i) ok = ok && out[i] == '\0';
  ok = ok && (len == 0 || (out[0] != ' ' && out[len - 1] != ' '));
  for (std::size_t i = 1; i < len; ++i) ok = ok && !(out[i] == ' ' && out[i - 1] == ' ');
  // Idempotence: a second pass changes nothing and raises no flag.
  char again[SND_DEVICE_NAME_BYTES];
  std::memset(again, 0x55, sizeof again);
  const std::uint32_t flags2 = SanitizeDeviceName(out, sizeof out, again);
  ok = ok && flags2 == 0u && std::memcmp(out, again, sizeof out) == 0;
  if (!ok) {
    if (fails->n < 10u) {
      std::string hex;
      const std::size_t show = inBytes < 48 ? inBytes : 48;
      for (std::size_t i = 0; i < show && in != nullptr; ++i) {
        char b[4];
        std::snprintf(b, sizeof b, "%02X ", static_cast<unsigned char>(in[i]));
        hex += b;
      }
      SND_CHECK_MSG(false, "%s: inBytes %zu [%s...] -> '%s' flags %u (len %zu), expected '%s' flags %u", what, inBytes,
                    hex.c_str(), out, flags, len, ref.text.c_str(), ref.flags);
    }
    ++fails->n;
  }
  return ok;
}

// Heap block of exactly `n` bytes holding `bytes`, so the address sanitizer sees any read past it.
struct Exact {
  char* p;
  explicit Exact(const std::string& bytes) : p(static_cast<char*>(std::malloc(bytes.empty() ? 1 : bytes.size()))) {
    if (bytes.empty()) {
      p[0] = '\0';  // never read (inBytes 0); initialised for the static analyzer
    } else {
      std::memcpy(p, bytes.data(), bytes.size());
    }
  }
  ~Exact() { std::free(p); }
  Exact(const Exact&) = delete;
  Exact& operator=(const Exact&) = delete;
};

std::string S(const char* s) { return std::string(s); }

struct Lit {
  std::string in;
  const char* out;
  std::uint32_t flags;
};

void CheckLiteral(const Lit& c, std::size_t idx) {
  char out[SND_DEVICE_NAME_BYTES];
  std::memset(out, 0xAA, sizeof out);
  Exact e(c.in);
  const std::uint32_t flags = SanitizeDeviceName(e.p, c.in.size(), out);
  char want[SND_DEVICE_NAME_BYTES] = {};
  std::memcpy(want, c.out, std::strlen(c.out));
  SND_CHECK_MSG(std::memcmp(out, want, sizeof out) == 0 && flags == c.flags,
                "literal #%zu: '%s' flags %u, want '%s' flags %u", idx, out, flags, c.out, c.flags);
  // The reference agrees with the literal (guards the reference itself).
  const RefOut r = Ref(c.in.data(), c.in.size());
  SND_CHECK_MSG(r.text == c.out && r.flags == c.flags, "reference #%zu: '%s' %u", idx, r.text.c_str(), r.flags);
}

}  // namespace

SND_TEST(IndepDeviceName, Literals) {
  const Lit cases[] = {
      {S("Speakers"), "Speakers", 0},
      {S(""), "", 0},
      {S("  Line   Out  "), "Line Out", 0},  // rule 4 raises no flag
      {S("     "), "", 0},
      {S("a\tb"), "a b", kRepl},
      {S("a\nb\r\nc"), "a b c", kRepl},
      {S("\t\t"), "", kRepl},  // controls only: nothing printable (flags checked below as "at most")
      {S("x\x7Fy"), "x y", kRepl},                       // DEL
      {S("x\xC2\x85y"), "x y", kRepl},                   // U+0085 NEL (C1)
      {S("x\xC2\x80y\xC2\x9F"), "x y", kRepl},           // U+0080, U+009F; trailing space dropped
      {S("x\xC2\xA0y"), "x\xC2\xA0y", 0},                 // U+00A0 is not a control
      {S("x\xE2\x80\xA8y\xE2\x80\xA9z"), "x y z", kRepl},  // U+2028, U+2029
      {S("ab\xE2\x80\xAE" "cd"), "abcd", kRepl},          // U+202E RLO removed
      {S("\xEF\xBB\xBFName"), "Name", kRepl},             // BOM removed
      {S("a\xD8\x9C" "b"), "ab", kRepl},                  // U+061C ALM
      {S("a\xE2\x80\x8E\xE2\x80\x8F" "b"), "ab", kRepl},   // LRM RLM
      {S("a\xE2\x81\xA6\xE2\x81\xA9" "b"), "ab", kRepl},   // LRI PDI
      {S("a\xE2\x80\xAA\xE2\x80\xAD" "b"), "ab", kRepl},   // LRE LRO
      {S("a\xE2\x80\x8B" "b"), "a\xE2\x80\x8B" "b", 0},    // U+200B ZWSP is not in the list
      {S("a\xE2\x81\xAA" "b"), "a\xE2\x81\xAA" "b", 0},    // U+206A is not in the list
      {S("a \xE2\x80\x8E b"), "a b", kRepl},               // removal, then the spaces collapse
      {S("\xC0\x80"), "\xEF\xBF\xBD\xEF\xBF\xBD", kRepl},  // overlong NUL: two ill-formed bytes
      {S("\xE0\x80\x80"), "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD", kRepl},
      {S("\xED\xA0\x80"), "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD", kRepl},  // surrogate D800
      {S("\xF4\x90\x80\x80"), "\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD", kRepl},  // > U+10FFFF
      {S("A\xE3\x81"), "A\xEF\xBF\xBD\xEF\xBF\xBD", kRepl},  // truncated sequence at the end
      {S("\x80" "A"), "\xEF\xBF\xBD" "A", kRepl},             // stray continuation
      {S("\xFF\xFE"), "\xEF\xBF\xBD\xEF\xBF\xBD", kRepl},
      {S("\xEF\xBF\xBD"), "\xEF\xBF\xBD", 0},                 // U+FFFD itself is valid
      {S("\xF0\x9F\x8E\xA7 Headset"), "\xF0\x9F\x8E\xA7 Headset", 0},  // U+1F3A7
      {S("\xF4\x8F\xBF\xBF"), "\xF4\x8F\xBF\xBF", 0},         // U+10FFFF
      {S("\xEF\xBF\xBE\xEF\xBF\xBF"), "\xEF\xBF\xBE\xEF\xBF\xBF", 0},  // noncharacters stay
      {S("Kopfh\xC3\xB6rer"), "Kopfh\xC3\xB6rer", 0},
      {std::string("ab\0cd", 5), "ab", 0},  // stops at the first NUL
  };
  for (std::size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    if (cases[i].out[0] == '\0' && cases[i].flags != 0u) continue;  // open point, below
    CheckLiteral(cases[i], i);
  }
  // Nothing printable left: all zero; the flag (REPLACED or not) is open.
  for (const char* s : {"\t\t", "\xE2\x80\x8E", "\xEF\xBB\xBF \xEF\xBB\xBF", "\x01\x02\x03"}) {
    char out[SND_DEVICE_NAME_BYTES];
    std::memset(out, 0xAA, sizeof out);
    const std::uint32_t f = SanitizeDeviceName(s, std::strlen(s), out);
    bool zero = true;
    for (char c : out) zero = zero && c == '\0';
    SND_CHECK(zero);
    SND_CHECK_EQ(f & kTrunc, 0u);
    snd::test::Note("nothing printable from \"%s\"-like input: flags %u", s[0] == '\t' ? "\\t\\t" : "...", f);
  }
}

SND_TEST(IndepDeviceName, NullEmptyAndBounds) {
  char out[SND_DEVICE_NAME_BYTES];
  std::memset(out, 0xAA, sizeof out);
  SND_CHECK_EQ(SanitizeDeviceName(nullptr, 0, out), 0u);
  for (char c : out) SND_CHECK_EQ(c, '\0');
  std::memset(out, 0xAA, sizeof out);
  SND_CHECK_EQ(SanitizeDeviceName(nullptr, 1000000, out), 0u);  // null wins over any length
  for (char c : out) SND_CHECK_EQ(c, '\0');
  // inBytes 0 with a pointer that must not be read at all (one past a heap block).
  char* block = static_cast<char*>(std::malloc(4));
  std::memcpy(block, "abcd", 4);
  std::memset(out, 0xAA, sizeof out);
  SND_CHECK_EQ(SanitizeDeviceName(block + 4, 0, out), 0u);
  for (char c : out) SND_CHECK_EQ(c, '\0');
  // inBytes shorter than the string: only that many bytes count, no NUL needed.
  std::memset(out, 0xAA, sizeof out);
  SND_CHECK_EQ(SanitizeDeviceName(block, 3, out), 0u);
  SND_CHECK(std::memcmp(out, "abc\0\0\0", 6) == 0);
  // inBytes ends inside a multibyte sequence: that sequence is ill-formed.
  std::free(block);
  const std::string jp = "\xE3\x81\x82\xE3\x81\x84";  // あい
  for (std::size_t n = 0; n <= jp.size(); ++n) {
    Failures f;
    Exact e(jp.substr(0, n));
    CheckOne(e.p, n, &f, "cut multibyte");
    SND_CHECK_EQ(f.n, 0u);
  }
}

SND_TEST(IndepDeviceName, TruncationOnCodePointBoundary) {
  // Exactly 127 bytes: kept whole. 128 / 200 bytes: 127 kept, TRUNCATED.
  for (std::size_t n : {126u, 127u, 128u, 129u, 200u, 255u, 256u, 2048u}) {
    const std::string s(n, 'a');
    Exact e(s);
    char out[SND_DEVICE_NAME_BYTES];
    const std::uint32_t f = SanitizeDeviceName(e.p, n, out);
    SND_CHECK_EQ(strnlen(out, sizeof out), n < 127u ? n : 127u);
    SND_CHECK_EQ(out[127], '\0');
    SND_CHECK_EQ(f, n > 127u ? kTrunc : 0u);
  }
  // A character of 2 / 3 / 4 bytes straddling byte 127 at every offset: dropped whole.
  const char* wide[] = {"\xC3\xB6", "\xE3\x81\x82", "\xF0\x9F\x8E\xA7"};
  for (const char* w : wide) {
    const std::size_t wl = std::strlen(w);
    for (std::size_t prefix = 120; prefix <= 130; ++prefix) {
      const std::string s = std::string(prefix, 'b') + w + "tail";
      Exact e(s);
      char out[SND_DEVICE_NAME_BYTES];
      const std::uint32_t f = SanitizeDeviceName(e.p, s.size(), out);
      const std::size_t len = strnlen(out, sizeof out);
      const std::size_t want = prefix >= 127u ? 127u : (prefix + wl <= 127u ? (prefix + wl + 4u > 127u ? 127u : prefix + wl + 4u) : prefix);
      SND_CHECK_MSG(len == want, "width %zu prefix %zu: len %zu want %zu", wl, prefix, len, want);
      SND_CHECK_EQ(f, s.size() > 127u ? kTrunc : 0u);
      Failures fl;
      CheckOne(e.p, s.size(), &fl, "straddle");
      SND_CHECK_EQ(fl.n, 0u);
    }
  }
  // Only trailing spaces beyond 127: dropped by rule 4, not "cut".
  const std::string sp = std::string(127, 'c') + std::string(300, ' ');
  Exact e(sp);
  char out[SND_DEVICE_NAME_BYTES];
  SND_CHECK_EQ(SanitizeDeviceName(e.p, sp.size(), out), 0u);
  SND_CHECK_EQ(strnlen(out, sizeof out), 127u);
  // A cut right after a space never leaves a trailing space (idempotence).
  const std::string sp2 = std::string(126, 'd') + " efgh";
  Exact e2(sp2);
  const std::uint32_t f2 = SanitizeDeviceName(e2.p, sp2.size(), out);
  SND_CHECK_EQ(f2, kTrunc);
  SND_CHECK_EQ(strnlen(out, sizeof out), 126u);
  // Many collapsible spaces and removed characters before the limit: counted after rules 2..4.
  std::string many;
  for (int i = 0; i < 100; ++i) many += "x   \xE2\x80\x8E\t";
  Failures fm;
  Exact em(many);
  CheckOne(em.p, many.size(), &fm, "collapse then cut");
  SND_CHECK_EQ(fm.n, 0u);
}

SND_TEST(IndepDeviceName, ExhaustiveTwoAndThreeByteSequences) {
  Failures f;
  // Every byte pair (and every single byte) with an ASCII context byte on both sides.
  for (std::uint32_t a = 1; a < 256u; ++a) {
    for (std::uint32_t b = 0; b < 256u; ++b) {
      const char s[4] = {'<', static_cast<char>(a), static_cast<char>(b), '>'};
      CheckOne(s, 4, &f, "pair");
    }
  }
  // Every three-byte sequence whose lead is E0..EF, and with lead F0..F4 + two bytes (truncated 4-byte).
  for (std::uint32_t a = 0xE0u; a <= 0xF4u; ++a) {
    for (std::uint32_t b = 0x70u; b < 0xC8u; ++b) {
      for (std::uint32_t c = 0x70u; c < 0xC8u; ++c) {
        const char s[3] = {static_cast<char>(a), static_cast<char>(b), static_cast<char>(c)};
        CheckOne(s, 3, &f, "triple");
      }
    }
  }
  // Four-byte leads F0..FF with second bytes over the whole range.
  for (std::uint32_t a = 0xF0u; a <= 0xFFu; ++a) {
    for (std::uint32_t b = 0; b < 256u; ++b) {
      for (std::uint32_t c : {0x80u, 0xBFu, 0x41u, 0xC0u}) {
        const char s[5] = {static_cast<char>(a), static_cast<char>(b), static_cast<char>(c), static_cast<char>(0x80), 'z'};
        CheckOne(s, 5, &f, "quad");
      }
    }
  }
  SND_CHECK_EQ(f.n, 0u);
}

SND_TEST(IndepDeviceName, EveryCodePointClass) {
  // Every scalar value U+0001..U+10FFFF between two letters: kept, turned into a space, or removed.
  Failures f;
  std::uint32_t kept = 0, spaced = 0, removed = 0;
  for (std::uint32_t c = 1; c <= 0x10FFFFu; ++c) {
    if (c >= 0xD800u && c <= 0xDFFFu) continue;
    if (c > 0xFFFFu && (c & 0xFFu) != 0x5Au && c != 0x10FFFFu) continue;  // sample the supplementary planes
    std::string s = "a";
    Encode(c, &s);
    s += "b";
    char out[SND_DEVICE_NAME_BYTES];
    const std::uint32_t fl = SanitizeDeviceName(s.data(), s.size(), out);
    if (std::strcmp(out, "a b") == 0 && (fl == kRepl || (c == 0x20u && fl == 0u))) {
      ++spaced;
      SND_CHECK(IsControl(c) || c == 0x20u);
    } else if (std::strcmp(out, s.c_str()) == 0 && fl == 0u) {
      ++kept;
      SND_CHECK(!IsControl(c) && !IsRemoved(c));
    } else if (std::strcmp(out, "ab") == 0 && fl == kRepl) {
      ++removed;
      SND_CHECK(IsRemoved(c));
    } else if (f.n++ < 10u) {
      SND_CHECK_MSG(false, "U+%04X -> '%s' flags %u", c, out, fl);
    }
  }
  snd::test::Note("kept %u, space %u, removed %u", kept, spaced, removed);
  SND_CHECK_EQ(spaced, 31u + 1u + 1u + 32u + 2u);  // C0 without NUL, space, DEL, C1, U+2028/2029
  SND_CHECK_EQ(removed, 1u + 2u + 5u + 4u + 1u);
  // Surrogates encoded as three bytes: three U+FFFD each.
  for (std::uint32_t c = 0xD800u; c <= 0xDFFFu; c += 0x41u) {
    const char s[3] = {static_cast<char>(0xE0u | (c >> 12)), static_cast<char>(0x80u | ((c >> 6) & 0x3Fu)),
                       static_cast<char>(0x80u | (c & 0x3Fu))};
    CheckOne(s, 3, &f, "surrogate");
  }
  SND_CHECK_EQ(f.n, 0u);
}

SND_TEST(IndepDeviceName, FuzzAtEndOfHeapBlock) {
  Rng rng(41);
  Failures f;
  const unsigned char interesting[] = {0x00, 0x09, 0x0A, 0x1F, 0x20, 0x20, 0x20, 0x41, 0x7F, 0x80, 0x85, 0x9F, 0xA0,
                                       0xBF, 0xC0, 0xC1, 0xC2, 0xD8, 0x9C, 0xDF, 0xE0, 0xE2, 0x80, 0x8E, 0xAE, 0xA8,
                                       0xED, 0xEF, 0xBB, 0xF0, 0xF4, 0x90, 0xF5, 0xFF, 0x81, 0xA6};
  for (int iter = 0; iter < 30000; ++iter) {
    const std::size_t len = (iter % 10 == 0) ? rng.Next() % 2049u : rng.Next() % 300u;
    std::string s(len, '\0');
    const std::uint32_t mode = rng.Next() % 4u;
    for (char& c : s) {
      std::uint32_t v = 0;
      if (mode == 0u) {
        v = rng.Next() & 0xFFu;  // raw random bytes
      } else if (mode == 1u) {
        v = interesting[rng.Next() % sizeof interesting];
      } else {
        v = rng.Next() % 3u == 0u ? interesting[rng.Next() % sizeof interesting] : 0x61u + rng.Next() % 26u;
      }
      if (v == 0u && rng.Next() % 8u != 0u) v = 0x20u;  // keep NULs rare
      c = static_cast<char>(v);
    }
    // Sometimes valid multibyte text with injected bidi / controls.
    if (mode == 3u) {
      s.clear();
      while (s.size() < len) {
        const std::uint32_t pick = rng.Next() % 10u;
        if (pick < 4u) Encode(0x61u + rng.Next() % 26u, &s);
        else if (pick < 6u) Encode(0x3040u + rng.Next() % 0x60u, &s);
        else if (pick == 6u) Encode(0x1F300u + rng.Next() % 0x100u, &s);
        else if (pick == 7u) Encode(0x202Au + rng.Next() % 5u, &s);
        else if (pick == 8u) Encode(0x20u, &s);
        else Encode(rng.Next() % 0x20u + 1u, &s);
      }
    }
    // inBytes: whole string, or shorter (the block still ends at inBytes).
    const std::size_t inBytes = (rng.Next() % 4u == 0u && !s.empty()) ? rng.Next() % (s.size() + 1u) : s.size();
    Exact e(s.substr(0, inBytes));
    CheckOne(e.p, inBytes, &f, "fuzz");
  }
  SND_CHECK_EQ(f.n, 0u);
}

SND_TEST(IndepDeviceName, OutputIsNotReadBeforeWriteAndAliasingSafe) {
  // The out array may hold anything before the call (here: an earlier, longer name).
  char out[SND_DEVICE_NAME_BYTES];
  std::memset(out, 'Z', sizeof out);
  SND_CHECK_EQ(SanitizeDeviceName("ab", 2, out), 0u);
  SND_CHECK(std::memcmp(out, "ab\0", 3) == 0);
  for (std::size_t i = 2; i < sizeof out; ++i) SND_CHECK_EQ(out[i], '\0');
  // Sanitising a sanitised name in a fresh buffer gives the same bytes and no flag (checked across
  // the fuzz too); a full 128-byte buffer without NUL as input is read only up to inBytes.
  char full[SND_DEVICE_NAME_BYTES];
  std::memset(full, 'q', sizeof full);
  Exact e(std::string(full, sizeof full));
  SND_CHECK_EQ(SanitizeDeviceName(e.p, sizeof full, out), kTrunc);
  SND_CHECK_EQ(strnlen(out, sizeof out), 127u);
}
