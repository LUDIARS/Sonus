#include "snd/base/log.hpp"

#include <bit>
#include <cstdint>
#include <cstring>

#include "snd/base/format_conversion.hpp"
#include "snd/internal/rt_check.hpp"

namespace snd::base {

namespace {

struct Out {
  char* p;
  std::size_t n;    // capacity including NUL
  std::size_t len;  // characters written so far
  void Put(const char* s, std::size_t k) noexcept {
    for (std::size_t i = 0; i < k && len + 1u < n; ++i) p[len++] = s[i];
  }
  void Put(char c) noexcept { Put(&c, 1u); }
};

bool IsDigit(char c) noexcept { return c >= '0' && c <= '9'; }
bool IsLength(char c) noexcept {
  return c == 'h' || c == 'l' || c == 'L' || c == 'q' || c == 'j' || c == 'z' || c == 't';
}

// Reads up to 8 digits into *value (further digits stay in the format, as the
// spec buffer of the earlier version left them).
const char* ReadNumber(const char* f, int* value) noexcept {
  int v = 0;
  for (int i = 0; i < 8 && IsDigit(*f); ++i) v = v * 10 + (*f++ - '0');
  *value = v;
  return f;
}

// One Format* call writes straight into the remaining output, so one
// conversion can use all of it; k is snprintf's result.
void Advance(Out& o, int k) noexcept {
  if (k <= 0) return;
  const std::size_t room = o.n - o.len;  // includes the NUL
  o.len += static_cast<std::size_t>(k) < room ? static_cast<std::size_t>(k) : room - 1u;
}

}  // namespace

std::size_t FormatLogEntry(const LogEntry& e, char* out, std::size_t n) noexcept {
  SND_RT_NOTE(Log);
  if (out == nullptr || n == 0u) return 0;
  Out o{out, n, 0};
  const char* f = e.format != nullptr ? e.format : "(null format)";
  std::uint32_t argi = 0;
  while (*f != '\0') {
    if (*f != '%') {
      o.Put(*f++);
      continue;
    }
    const char* start = f++;
    if (*f == '%') {
      o.Put('%');
      ++f;
      continue;
    }
    // '%' flags width .precision (length dropped) conversion
    ConversionSpec spec;
    for (int i = 0; i < 7 && FormatFlagOf(*f) != 0u; ++i) spec.flags |= FormatFlagOf(*f++);
    f = ReadNumber(f, &spec.width);
    if (*f == '.') f = ReadNumber(f + 1, &spec.precision);
    while (IsLength(*f)) ++f;
    const char conv = *f;
    if (conv == '\0') {  // dangling '%': print it literally
      o.Put(start, static_cast<std::size_t>(f - start));
      break;
    }
    ++f;
    const bool known = std::strchr("diuoxXcpsfFeEgGaA", conv) != nullptr;
    if (!known) {
      o.Put(start, static_cast<std::size_t>(f - start));
      continue;
    }
    if (argi >= e.argCount || argi >= kLogMaxArgs) {
      o.Put("<?>", 3u);
      continue;
    }
    const std::uint64_t a = e.args[argi++];
    if (o.len + 1u >= o.n) continue;  // output full
    char* const at = o.p + o.len;
    const std::size_t room = o.n - o.len;  // includes the NUL
    switch (conv) {
      case 'd':
      case 'i':
        Advance(o, FormatSigned(at, room, spec, static_cast<long long>(a)));
        break;
      case 'u':
      case 'o':
      case 'x':
      case 'X':
        Advance(o, FormatUnsigned(at, room, spec, conv, static_cast<unsigned long long>(a)));
        break;
      case 'c':
        Advance(o, FormatCharacter(at, room, spec, static_cast<int>(static_cast<unsigned char>(a))));
        break;
      case 'p':
        Advance(o, FormatPointer(at, room, spec, reinterpret_cast<const void*>(static_cast<std::uintptr_t>(a))));
        break;
      case 's': {
        const char* s = reinterpret_cast<const char*>(static_cast<std::uintptr_t>(a));
        Advance(o, FormatString(at, room, spec, s != nullptr ? s : "(null)"));
        break;
      }
      default:  // floating point
        Advance(o, FormatFloating(at, room, spec, conv, std::bit_cast<double>(a)));
        break;
    }
  }
  out[o.len] = '\0';
  return o.len;
}

}  // namespace snd::base
