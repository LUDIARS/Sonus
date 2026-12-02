// Device-name sanitiser (CONTRACTS.md D-225; WP-02 design 3). OS and host device names are
// untrusted: they may hold any bytes, they reach the game through snd_output_device_info.name and
// must never be logged. The output is strictly valid UTF-8 of at most 127 bytes without C0 / C1
// controls, line or paragraph separators, bidi controls or BOM, with single inner spaces,
// NUL-terminated and zero-filled.
#include <cstddef>
#include <cstdint>

#include "snd/platform/device_info.hpp"

namespace snd::platform {

namespace {

constexpr std::uint32_t kReplacement = 0xFFFDu;
constexpr std::size_t kMaxNameBytes = SND_DEVICE_NAME_BYTES - 1u;

inline unsigned Byte(const char* s, std::size_t i) noexcept {
  return static_cast<unsigned char>(s[i]);
}
inline bool IsCont(unsigned b) noexcept {
  return (b & 0xC0u) == 0x80u;
}

// Decodes one strictly well-formed sequence at s[i] (Unicode 15, table 3-7). Returns its length and
// the code point, or 0 when the bytes at s[i] do not start a complete well-formed sequence within
// `n`.
std::size_t DecodeStrict(const char* s, std::size_t i, std::size_t n, std::uint32_t* cp) noexcept {
  const unsigned b0 = Byte(s, i);
  if (b0 < 0x80u) {
    *cp = b0;
    return 1;
  }
  std::size_t len = 0;
  unsigned lo = 0x80u;
  unsigned hi = 0xBFu;
  std::uint32_t v = 0;
  if (b0 >= 0xC2u && b0 <= 0xDFu) {
    len = 2;
    v = b0 & 0x1Fu;
  } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
    len = 3;
    v = b0 & 0x0Fu;
    if (b0 == 0xE0u) lo = 0xA0u;  // overlong
    if (b0 == 0xEDu) hi = 0x9Fu;  // surrogates U+D800..DFFF
  } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
    len = 4;
    v = b0 & 0x07u;
    if (b0 == 0xF0u) lo = 0x90u;  // overlong
    if (b0 == 0xF4u) hi = 0x8Fu;  // above U+10FFFF
  } else {
    return 0;  // stray continuation byte, C0 / C1 (overlong 2-byte), F5..FF
  }
  if (len > n - i) return 0;  // truncated by the end of the input (or by its NUL)
  const unsigned b1 = Byte(s, i + 1u);
  if (b1 < lo || b1 > hi) return 0;
  v = (v << 6) | (b1 & 0x3Fu);
  for (std::size_t k = 2; k < len; ++k) {
    const unsigned b = Byte(s, i + k);
    if (!IsCont(b)) return 0;
    v = (v << 6) | (b & 0x3Fu);
  }
  *cp = v;
  return len;
}

enum class Class : std::uint8_t { Keep, Space, Remove };

Class Classify(std::uint32_t cp) noexcept {
  if (cp == 0x20u) return Class::Keep;  // a real space: collapsed by the caller, not flagged
  if (cp < 0x20u || cp == 0x7Fu || (cp >= 0x80u && cp <= 0x9Fu))
    return Class::Space;                                    // C0, DEL, C1
  if (cp == 0x2028u || cp == 0x2029u) return Class::Space;  // line / paragraph separator
  // Bidi controls (ALM, LRM, RLM, LRE..RLO, LRI..PDI) and the BOM / zero-width no-break space.
  if (cp == 0x061Cu || cp == 0x200Eu || cp == 0x200Fu || (cp >= 0x202Au && cp <= 0x202Eu) ||
      (cp >= 0x2066u && cp <= 0x2069u) || cp == 0xFEFFu) {
    return Class::Remove;
  }
  return Class::Keep;
}

std::size_t EncodeUtf8(std::uint32_t cp, unsigned char (&b)[4]) noexcept {
  if (cp < 0x80u) {
    b[0] = static_cast<unsigned char>(cp);
    return 1;
  }
  if (cp < 0x800u) {
    b[0] = static_cast<unsigned char>(0xC0u | (cp >> 6));
    b[1] = static_cast<unsigned char>(0x80u | (cp & 0x3Fu));
    return 2;
  }
  if (cp < 0x10000u) {
    b[0] = static_cast<unsigned char>(0xE0u | (cp >> 12));
    b[1] = static_cast<unsigned char>(0x80u | ((cp >> 6) & 0x3Fu));
    b[2] = static_cast<unsigned char>(0x80u | (cp & 0x3Fu));
    return 3;
  }
  b[0] = static_cast<unsigned char>(0xF0u | (cp >> 18));
  b[1] = static_cast<unsigned char>(0x80u | ((cp >> 12) & 0x3Fu));
  b[2] = static_cast<unsigned char>(0x80u | ((cp >> 6) & 0x3Fu));
  b[3] = static_cast<unsigned char>(0x80u | (cp & 0x3Fu));
  return 4;
}

// Bounded length: the first NUL or `cap`.
std::size_t BoundedLength(const char* s, std::size_t cap) noexcept {
  std::size_t n = 0;
  while (n < cap && s[n] != '\0') ++n;
  return n;
}

}  // namespace

std::uint32_t SanitizeDeviceName(const char* in, std::size_t inBytes,
                                 char (&out)[SND_DEVICE_NAME_BYTES]) noexcept {
  for (char& c : out) c = '\0';
  if (in == nullptr) return 0;
  const std::size_t n = BoundedLength(in, inBytes);
  std::uint32_t flags = 0;
  std::size_t used = 0;
  bool pendingSpace =
      false;  // a space waits for the next kept character (dropped at the start and end)
  std::size_t i = 0;
  while (i < n) {
    std::uint32_t cp = 0;
    std::size_t len = DecodeStrict(in, i, n, &cp);
    if (len == 0) {  // one U+FFFD per ill-formed byte; decoding resumes at the next byte
      cp = kReplacement;
      len = 1;
      flags |= SND_DEVICE_INFO_NAME_REPLACED;
    }
    i += len;
    const Class c = Classify(cp);
    if (c == Class::Remove) {
      flags |= SND_DEVICE_INFO_NAME_REPLACED;
      continue;
    }
    if (c == Class::Space) flags |= SND_DEVICE_INFO_NAME_REPLACED;
    if (c == Class::Space || cp == 0x20u) {
      pendingSpace = used != 0u;
      continue;
    }
    unsigned char enc[4] = {};
    const std::size_t encLen = EncodeUtf8(cp, enc);
    const std::size_t need = encLen + (pendingSpace ? 1u : 0u);
    if (need > kMaxNameBytes - used) {  // never cut inside a code point
      flags |= SND_DEVICE_INFO_NAME_TRUNCATED;
      break;
    }
    if (pendingSpace) out[used++] = ' ';
    pendingSpace = false;
    for (std::size_t k = 0; k < encLen; ++k) out[used++] = static_cast<char>(enc[k]);
  }
  return flags;
}

}  // namespace snd::platform
