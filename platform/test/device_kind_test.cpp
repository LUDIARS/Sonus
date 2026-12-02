// Pure device tables and the name sanitiser (CONTRACTS.md D-221, D-222, D-225, D-226; WP-02).
// The expected values are typed from the WP-02 brief (design 2-4), not computed with the code under
// test. Rule checked everywhere: a value outside a table is UNKNOWN; EXTERNAL_DAC comes only from a
// row that names a USB / Thunderbolt / FireWire / PCI connection.
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "common/device_kind.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/test/test.hpp"
#include "snd/types.h"

using namespace snd::platform;
using namespace snd::platform::detail;

namespace {

constexpr std::uint32_t kTrunc = SND_DEVICE_INFO_NAME_TRUNCATED;
constexpr std::uint32_t kRepl = SND_DEVICE_INFO_NAME_REPLACED;

struct Sanitized {
  char out[SND_DEVICE_NAME_BYTES];
  std::uint32_t flags;
};

Sanitized San(std::string_view in) {
  Sanitized s{};
  std::memset(s.out, 0xAA, sizeof(s.out));  // the function must write every byte
  // Exactly-sized heap copy without a NUL: ASan reports any read past inBytes.
  std::vector<char> buf(in.begin(), in.end());
  s.flags = SanitizeDeviceName(buf.empty() ? "" : buf.data(), buf.size(), s.out);
  return s;
}

bool ZeroTail(const char (&out)[SND_DEVICE_NAME_BYTES]) {
  const std::size_t n = std::strlen(out);
  if (n > 127u) return false;
  for (std::size_t i = n; i < SND_DEVICE_NAME_BYTES; ++i) {
    if (out[i] != '\0') return false;
  }
  return true;
}

// Strict UTF-8 check written for the test (Unicode table 3-7).
bool ValidUtf8(const char* s) {
  const auto* p = reinterpret_cast<const unsigned char*>(s);
  while (*p != 0u) {
    const unsigned b = *p;
    std::size_t len = 0;
    unsigned lo = 0x80u, hi = 0xBFu;
    if (b < 0x80u) {
      ++p;
      continue;
    } else if (b >= 0xC2u && b <= 0xDFu) {
      len = 2;
    } else if (b >= 0xE0u && b <= 0xEFu) {
      len = 3;
      if (b == 0xE0u) lo = 0xA0u;
      if (b == 0xEDu) hi = 0x9Fu;
    } else if (b >= 0xF0u && b <= 0xF4u) {
      len = 4;
      if (b == 0xF0u) lo = 0x90u;
      if (b == 0xF4u) hi = 0x8Fu;
    } else {
      return false;
    }
    if (p[1] < lo || p[1] > hi) return false;
    for (std::size_t k = 2; k < len; ++k) {
      if ((p[k] & 0xC0u) != 0x80u) return false;
    }
    p += len;
  }
  return true;
}

const std::string kFffd = "\xEF\xBF\xBD";

}  // namespace

// ---- Speaker layout (design 2) ----

SND_TEST(DeviceKind, LayoutFromMaskBeds) {
  SND_CHECK_EQ(SpeakerLayoutFromMask(0u, 0u), SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x004u, 0u), SND_SPEAKER_LAYOUT_MONO);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x003u, 0u), SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x00Bu, 0u), SND_SPEAKER_LAYOUT_STEREO);  // 2.1
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x033u, 0u), SND_SPEAKER_LAYOUT_QUAD);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x603u, 0u), SND_SPEAKER_LAYOUT_QUAD);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x037u, 0u), SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x607u, 0u), SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x03Fu, 0u), SND_SPEAKER_LAYOUT_SURROUND_5);  // 5.1 stream mask
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x60Fu, 0u), SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x637u, 0u), SND_SPEAKER_LAYOUT_SURROUND_7);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x63Fu, 0u), SND_SPEAKER_LAYOUT_SURROUND_7);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x63Fu | 0x1000u | 0x4000u | 0x8000u | 0x20000u, 0u),
               SND_SPEAKER_LAYOUT_SURROUND_7);  // 7.1.4: height bits are not part of the bed
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x008u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // LFE only
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x800u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // top only
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x007u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // 3.0
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x70Fu, 0u), SND_SPEAKER_LAYOUT_OTHER);  // 6.1
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x0F7u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // wide 7.1
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x3FFFFu, 0u), SND_SPEAKER_LAYOUT_OTHER);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x001u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // left only
  // The internal flag wins over any mask.
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x003u, kDeviceInfoMaskUndefined), SND_SPEAKER_LAYOUT_OTHER);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0u, kDeviceInfoMaskUndefined), SND_SPEAKER_LAYOUT_OTHER);
  // Bits above the defined set are ignored by the bed (the flag reports them).
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x80000003u, 0u), SND_SPEAKER_LAYOUT_STEREO);
}

SND_TEST(DeviceKind, SpeakerCount) {
  SND_CHECK_EQ(SpeakerCount(0u), 0u);
  SND_CHECK_EQ(SpeakerCount(0x3Fu), 6u);
  SND_CHECK_EQ(SpeakerCount(0x63Fu), 8u);
  SND_CHECK_EQ(SpeakerCount(0x3FFFFu), 18u);
  SND_CHECK_EQ(SpeakerCount(0xFFFFFFFFu), 18u);
}

SND_TEST(DeviceKind, DeviceInfoDefaultsAndSame) {
  static_assert(sizeof(DeviceInfo) == 144u);
  static_assert(alignof(DeviceInfo) == 8u);
  static_assert(kDeviceKindCount == 18u && kDeviceTransportCount == 14u);
  DeviceInfo a;
  SND_CHECK_EQ(a.kind, 0u);
  SND_CHECK_EQ(a.transport, 0u);
  SND_CHECK_EQ(a.speakerMask, 0u);
  SND_CHECK_EQ(a.flags, 0u);
  for (char c : a.name) SND_CHECK_EQ(c, '\0');
  DeviceInfo b;
  SND_CHECK(SameDeviceInfo(a, b));
  b.name[127] = 'x';  // even a byte after the NUL counts
  SND_CHECK(!SameDeviceInfo(a, b));
  b = a;
  b.flags = 1u;
  SND_CHECK(!SameDeviceInfo(a, b));
  b = a;
  b.speakerMask = 3u;
  SND_CHECK(!SameDeviceInfo(a, b));
  b = a;
  b.transport = 1u;
  SND_CHECK(!SameDeviceInfo(a, b));
  b = a;
  b.kind = 1u;
  SND_CHECK(!SameDeviceInfo(a, b));
}

// ---- Name sanitiser (design 3) ----

SND_TEST(DeviceName, AsciiAndLimits) {
  Sanitized s = San("Speakers (Realtek(R) Audio)");
  SND_CHECK_EQ(std::string(s.out), std::string("Speakers (Realtek(R) Audio)"));
  SND_CHECK_EQ(s.flags, 0u);
  SND_CHECK(ZeroTail(s.out));

  const std::string a127(127, 'a');
  s = San(a127);
  SND_CHECK_EQ(std::string(s.out), a127);
  SND_CHECK_EQ(s.flags, 0u);
  SND_CHECK_EQ(s.out[127], '\0');

  for (std::size_t len : {128u, 200u, 2048u}) {
    s = San(std::string(len, 'b'));
    SND_CHECK_EQ(std::string(s.out), std::string(127, 'b'));
    SND_CHECK_EQ(s.flags, kTrunc);
    SND_CHECK_EQ(s.out[127], '\0');
  }

  // A 3-byte character never cut: 124 + 3 = 127 fits; 125 + 3 and 126 + 3 do not.
  const std::string ja = "\xE3\x81\x82";  // U+3042
  s = San(std::string(124, 'c') + ja);
  SND_CHECK_EQ(std::string(s.out), std::string(124, 'c') + ja);
  SND_CHECK_EQ(s.flags, 0u);
  s = San(std::string(125, 'c') + ja);
  SND_CHECK_EQ(std::string(s.out), std::string(125, 'c'));
  SND_CHECK_EQ(s.flags, kTrunc);
  s = San(std::string(126, 'c') + ja + "d");
  SND_CHECK_EQ(std::string(s.out), std::string(126, 'c'));
  SND_CHECK_EQ(s.flags, kTrunc);
  SND_CHECK(ZeroTail(s.out));
  // Trailing spaces beyond the limit are not "cut text".
  s = San(std::string(127, 'e') + "    ");
  SND_CHECK_EQ(s.flags, 0u);
  // A space that would be the 128th byte before more text: cut.
  s = San(std::string(127, 'e') + " f");
  SND_CHECK_EQ(std::string(s.out), std::string(127, 'e'));
  SND_CHECK_EQ(s.flags, kTrunc);
}

SND_TEST(DeviceName, IllFormedUtf8) {
  struct Case {
    std::string in;
    std::string want;
  };
  const Case cases[] = {
      {"a\xC0\x80" "b", "a" + kFffd + kFffd + "b"},                        // overlong NUL
      {"a\xE0\x80\x80" "b", "a" + kFffd + kFffd + kFffd + "b"},            // overlong 3-byte
      {"a\xED\xA0\x80" "b", "a" + kFffd + kFffd + kFffd + "b"},            // surrogate U+D800
      {"a\xF4\x90\x80\x80" "b", "a" + kFffd + kFffd + kFffd + kFffd + "b"},  // above U+10FFFF
      {"a\xE3\x81", "a" + kFffd + kFffd},                                   // truncated at the end
      {"a\xE3\x81" "b", "a" + kFffd + kFffd + "b"},                         // truncated inside
      {"a\x80" "b", "a" + kFffd + "b"},                                     // lone continuation
      {"\xFF\xFE", kFffd + kFffd},                                          // never valid bytes
      {"\xF5\x80\x80\x80", kFffd + kFffd + kFffd + kFffd},
  };
  for (const Case& c : cases) {
    const Sanitized s = San(c.in);
    SND_CHECK_EQ(std::string(s.out), c.want);
    SND_CHECK_EQ(s.flags, kRepl);
    SND_CHECK(ValidUtf8(s.out));
    SND_CHECK(ZeroTail(s.out));
  }
  // Well-formed multi-byte text passes unchanged (2, 3 and 4 bytes, U+FFFD itself, U+10FFFF).
  const std::string ok = "\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC \xF0\x9F\x8E\xA7 \xEF\xBF\xBD \xF4\x8F\xBF\xBF";
  const Sanitized s = San(ok);
  SND_CHECK_EQ(std::string(s.out), ok);
  SND_CHECK_EQ(s.flags, 0u);
}

SND_TEST(DeviceName, ControlsBecomeOneSpaceAndBidiIsRemoved) {
  struct Case {
    std::string in;
    std::string want;
    std::uint32_t flags;
  };
  const Case cases[] = {
      {"a\tb", "a b", kRepl},
      {"a\nb", "a b", kRepl},
      {"a\x7F" "b", "a b", kRepl},                      // DEL
      {"a\xC2\x85" "b", "a b", kRepl},                  // NEL (C1)
      {"a\xC2\x9F" "b", "a b", kRepl},                  // last C1
      {"a\xE2\x80\xA8" "b", "a b", kRepl},              // U+2028
      {"a\xE2\x80\xA9" "b", "a b", kRepl},              // U+2029
      {"a\x01\x02\x1F" "b", "a b", kRepl},              // run of controls = one space
      {"a \t b", "a b", kRepl},                         // control between spaces
      {"a\xE2\x80\xAE" "b", "ab", kRepl},               // U+202E RLO removed
      {"\xEF\xBB\xBF" "ab", "ab", kRepl},               // BOM removed
      {"a\xD8\x9C" "b", "ab", kRepl},                   // U+061C ALM
      {"a\xE2\x80\x8E\xE2\x80\x8F" "b", "ab", kRepl},   // LRM, RLM
      {"a\xE2\x80\xAA\xE2\x80\xAD" "b", "ab", kRepl},   // LRE, LRO
      {"a\xE2\x81\xA6\xE2\x81\xA9" "b", "ab", kRepl},   // LRI, PDI
      {"a\xE2\x80\x8B" "b", "a\xE2\x80\x8B" "b", 0u},   // U+200B (not a bidi control) kept
      {"a\xC2\xA0" "b", "a\xC2\xA0" "b", 0u},           // NBSP kept
      {"  a   b  ", "a b", 0u},
      {"   ", "", 0u},
      {"\t\t", "", kRepl},
      {"", "", 0u},
      {"\xE2\x80\xAE", "", kRepl},
  };
  for (const Case& c : cases) {
    const Sanitized s = San(c.in);
    SND_CHECK_EQ(std::string(s.out), c.want);
    SND_CHECK_EQ(s.flags, c.flags);
    SND_CHECK(ZeroTail(s.out));
  }
}

SND_TEST(DeviceName, BoundsNullAndIdempotence) {
  char out[SND_DEVICE_NAME_BYTES];
  std::memset(out, 0x55, sizeof(out));
  SND_CHECK_EQ(SanitizeDeviceName(nullptr, 100u, out), 0u);
  for (char c : out) SND_CHECK_EQ(c, '\0');

  // No NUL within inBytes: only inBytes are read.
  const char raw[6] = {'a', 'b', 'c', 'd', 'e', 'f'};
  std::memset(out, 0x55, sizeof(out));
  SND_CHECK_EQ(SanitizeDeviceName(raw, 3u, out), 0u);
  SND_CHECK_EQ(std::string(out), std::string("abc"));
  SND_CHECK(ZeroTail(out));
  SND_CHECK_EQ(SanitizeDeviceName(raw, 0u, out), 0u);
  SND_CHECK_EQ(out[0], '\0');
  // The first NUL ends the input; bytes after it are never copied.
  const char withNul[] = {'x', 'y', '\0', 'z', 'w'};
  SND_CHECK_EQ(SanitizeDeviceName(withNul, sizeof(withNul), out), 0u);
  SND_CHECK_EQ(std::string(out), std::string("xy"));
  SND_CHECK(ZeroTail(out));
  // A sequence cut by inBytes is ill-formed.
  const char cut[] = "a\xE3\x81\x82";
  SND_CHECK_EQ(SanitizeDeviceName(cut, 3u, out), kRepl);
  SND_CHECK_EQ(std::string(out), "a" + kFffd + kFffd);

  const std::string inputs[] = {
      "plain", "  lead and trail  ", std::string(300, 'z'), "a\xC0\x80\tb\xE2\x80\xAE c",
      std::string(120, 'q') + "\xE3\x81\x82\xE3\x81\x82\xE3\x81\x82",
      "\xEF\xBF\xBD\xEF\xBF\xBD", "x\x01\x02y\xC2\x85z",
  };
  for (const std::string& in : inputs) {
    const Sanitized once = San(in);
    const Sanitized twice = San(once.out);
    SND_CHECK_EQ(std::string(twice.out), std::string(once.out));
    SND_CHECK_EQ(twice.flags, 0u);
    SND_CHECK(ValidUtf8(once.out));
  }
}

SND_TEST(DeviceName, PseudoRandomBytesGiveValidBoundedText) {
  std::uint32_t seed = 0x12345u;
  auto next = [&seed]() {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8;
  };
  for (int iter = 0; iter < 3000; ++iter) {
    const std::size_t len = next() % 400u;
    std::string in;
    for (std::size_t i = 0; i < len; ++i) in.push_back(static_cast<char>(next() & 0xFFu));
    const Sanitized s = San(in);
    SND_CHECK(ZeroTail(s.out));
    SND_CHECK(ValidUtf8(s.out));
    const std::size_t n = std::strlen(s.out);
    if (n > 0u) {
      SND_CHECK(s.out[0] != ' ');
      SND_CHECK(s.out[n - 1u] != ' ');
    }
    for (std::size_t i = 0; i < n; ++i) {
      const auto b = static_cast<unsigned char>(s.out[i]);
      SND_CHECK(b >= 0x20u && b != 0x7Fu);
      if (i > 0u && b == 0x20u) SND_CHECK(s.out[i - 1u] != ' ');
    }
    SND_CHECK(std::string(s.out).find("\xC2\x85") == std::string::npos);
    SND_CHECK(std::string(s.out).find("\xE2\x80\xAE") == std::string::npos);
    SND_CHECK(std::string(s.out).find("\xEF\xBB\xBF") == std::string::npos);
  }
}

// ---- Windows (design 4) ----

namespace {

struct JackCase {
  const char* upper;
  WinJack jack;
};
const JackCase kJacks[] = {
    {"{DFF21CE1-F70F-11D0-B917-00A0C9223196}", WinJack::Speaker},
    {"{DFF21CE2-F70F-11D0-B917-00A0C9223196}", WinJack::Headphones},
    {"{DFF21CE3-F70F-11D0-B917-00A0C9223196}", WinJack::HeadMountedDisplay},
    {"{DFF21CE4-F70F-11D0-B917-00A0C9223196}", WinJack::DesktopSpeaker},
    {"{DFF21CE5-F70F-11D0-B917-00A0C9223196}", WinJack::RoomSpeaker},
    {"{DFF21CE6-F70F-11D0-B917-00A0C9223196}", WinJack::CommunicationSpeaker},
    {"{DFF21DE1-F70F-11D0-B917-00A0C9223196}", WinJack::Handset},
    {"{DFF21DE2-F70F-11D0-B917-00A0C9223196}", WinJack::Headset},
    {"{DFF21FE3-F70F-11D0-B917-00A0C9223196}", WinJack::LineConnector},
    {"{DFF21FE5-F70F-11D0-B917-00A0C9223196}", WinJack::SpdifInterface},
    {"{D1B9CC2A-F519-417F-91C9-55FA65481001}", WinJack::Hdmi},
    {"{E47E4031-3EA6-418D-8F9B-B73843CCBA97}", WinJack::DisplayPort},
};

std::string Lower(const char* s) {
  std::string r(s);
  for (char& c : r) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
  }
  return r;
}

struct KT {
  std::uint32_t kind;
  std::uint32_t transport;
};

// The brief's table (rows 1-15), typed independently of the implementation.
KT ExpectWindows(std::uint32_t ff, WinBus bus, WinJack jack, std::uint8_t pc, std::uint8_t gl,
                 std::uint8_t ct) {
  const KT unknown = {SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN};
  const std::uint32_t tStar = bus == WinBus::Usb ? SND_DEVICE_TRANSPORT_USB
                              : pc == 0u        ? SND_DEVICE_TRANSPORT_ANALOG
                                                : SND_DEVICE_TRANSPORT_UNKNOWN;
  const std::uint32_t tLine = bus == WinBus::Usb ? SND_DEVICE_TRANSPORT_USB
                              : ct == 5u        ? SND_DEVICE_TRANSPORT_SPDIF
                              : pc == 0u        ? SND_DEVICE_TRANSPORT_ANALOG
                                                : SND_DEVICE_TRANSPORT_UNKNOWN;
  const std::uint32_t tDisp = jack == WinJack::Hdmi          ? SND_DEVICE_TRANSPORT_HDMI
                              : jack == WinJack::DisplayPort ? SND_DEVICE_TRANSPORT_DISPLAYPORT
                                                             : SND_DEVICE_TRANSPORT_UNKNOWN;
  if (bus == WinBus::Bluetooth || bus == WinBus::BluetoothLe) {
    const std::uint32_t t =
        bus == WinBus::Bluetooth ? SND_DEVICE_TRANSPORT_BLUETOOTH : SND_DEVICE_TRANSPORT_BLUETOOTH_LE;
    if (ff == 3u) return {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, t};
    if (ff == 5u) return {SND_DEVICE_KIND_BLUETOOTH_HEADSET, t};
    if (ff == 1u) return {SND_DEVICE_KIND_BLUETOOTH_SPEAKER, t};
    return {SND_DEVICE_KIND_BLUETOOTH, t};
  }
  if (ff == 9u) return {SND_DEVICE_KIND_HDMI, tDisp};
  if (ff == 8u) return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
  if (ff == 3u) return {SND_DEVICE_KIND_HEADPHONES, tStar};
  if (ff == 5u) return {SND_DEVICE_KIND_HEADSET, tStar};
  if (ff == 1u && (gl == 1u || pc == 1u)) {
    return {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN};
  }
  if (ff == 1u) return {SND_DEVICE_KIND_SPEAKERS, tStar};
  if (ff == 2u) return {SND_DEVICE_KIND_LINE_OUT, tLine};
  if (ff == 0u) return {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK};
  if (ff == 7u) {
    if (jack == WinJack::Hdmi || jack == WinJack::DisplayPort) return {SND_DEVICE_KIND_HDMI, tDisp};
    if (jack == WinJack::SpdifInterface) return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
    return unknown;
  }
  if (ff == 6u) return unknown;
  switch (jack) {  // ff 4, 10, >= 11, absent
    case WinJack::Headphones: return {SND_DEVICE_KIND_HEADPHONES, tStar};
    case WinJack::Headset: return {SND_DEVICE_KIND_HEADSET, tStar};
    case WinJack::Speaker:
    case WinJack::DesktopSpeaker:
    case WinJack::RoomSpeaker: return {SND_DEVICE_KIND_SPEAKERS, tStar};
    case WinJack::Hdmi:
    case WinJack::DisplayPort: return {SND_DEVICE_KIND_HDMI, tDisp};
    case WinJack::SpdifInterface: return {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF};
    case WinJack::LineConnector: return {SND_DEVICE_KIND_LINE_OUT, tLine};
    default: break;
  }
  if (bus == WinBus::Usb) return {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB};
  return unknown;
}

}  // namespace

SND_TEST(DeviceKindWindows, JackGuids) {
  for (const JackCase& c : kJacks) {
    SND_CHECK(JackFromGuidString(c.upper) == c.jack);
    SND_CHECK(JackFromGuidString(Lower(c.upper)) == c.jack);
  }
  // Well-formed but not in the table (KSNODETYPE_LOW_FREQUENCY_EFFECTS_SPEAKER, a random GUID).
  SND_CHECK(JackFromGuidString("{DFF21CE7-F70F-11D0-B917-00A0C9223196}") == WinJack::Other);
  SND_CHECK(JackFromGuidString("{00000000-0000-0000-0000-000000000000}") == WinJack::Other);
  // Malformed -> None.
  SND_CHECK(JackFromGuidString("") == WinJack::None);
  SND_CHECK(JackFromGuidString("DFF21CE2-F70F-11D0-B917-00A0C9223196") == WinJack::None);  // no braces
  SND_CHECK(JackFromGuidString("{DFF21CE2-F70F-11D0-B917-00A0C922319}") == WinJack::None);  // 37
  SND_CHECK(JackFromGuidString("{DFF21CE2-F70F-11D0-B917-00A0C92231}") == WinJack::None);   // 36
  SND_CHECK(JackFromGuidString("{DFF21CE2-F70F-11D0-B917-00A0C92231966}") == WinJack::None);  // 39
  SND_CHECK(JackFromGuidString("{DFF21CE2-F70F-11D0-B917-00A0C922319G}") == WinJack::None);  // G
  SND_CHECK(JackFromGuidString("{DFF21CE2-F70F-11D0-B917+00A0C9223196}") == WinJack::None);  // +
  SND_CHECK(JackFromGuidString("(DFF21CE2-F70F-11D0-B917-00A0C9223196)") == WinJack::None);
  SND_CHECK(JackFromGuidString("{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{{}}") == WinJack::None);
  const char withNul[] = "{DFF21CE2-F70F-11D0-B917\0000A0C9223196}";
  SND_CHECK(JackFromGuidString(std::string_view(withNul, 38)) == WinJack::None);
  SND_CHECK(JackFromGuidString(std::string(5000, '{')) == WinJack::None);
}

SND_TEST(DeviceKindWindows, Enumerators) {
  SND_CHECK(BusFromEnumerator("BTHENUM") == WinBus::Bluetooth);
  SND_CHECK(BusFromEnumerator("bthenum") == WinBus::Bluetooth);
  SND_CHECK(BusFromEnumerator("BTHHFENUM") == WinBus::Bluetooth);
  SND_CHECK(BusFromEnumerator("BTHLEDEVICE") == WinBus::BluetoothLe);
  SND_CHECK(BusFromEnumerator("BthLe") == WinBus::BluetoothLe);
  SND_CHECK(BusFromEnumerator("USB") == WinBus::Usb);
  SND_CHECK(BusFromEnumerator("usb") == WinBus::Usb);
  SND_CHECK(BusFromEnumerator("HDAUDIO") == WinBus::HdAudio);
  SND_CHECK(BusFromEnumerator("") == WinBus::Unknown);
  SND_CHECK(BusFromEnumerator("BTHENUMX") == WinBus::Other);
  SND_CHECK(BusFromEnumerator("SWD") == WinBus::Other);
  SND_CHECK(BusFromEnumerator("USBX") == WinBus::Other);
  SND_CHECK(BusFromEnumerator("{2}.\\\\?\\bthenum#dev_001122334455") == WinBus::Bluetooth);
  SND_CHECK(BusFromEnumerator("\\\\?\\USB#VID_1234&PID_5678") == WinBus::Usb);
  SND_CHECK(BusFromEnumerator("USB\\VID_1234&PID_5678\\0001") == WinBus::Usb);
  SND_CHECK(BusFromEnumerator("HDAUDIO\\FUNC_01&VEN_10EC") == WinBus::HdAudio);
  SND_CHECK(BusFromEnumerator("{2}.") == WinBus::Other);
  SND_CHECK(BusFromEnumerator("{") == WinBus::Other);
  SND_CHECK(BusFromEnumerator("#") == WinBus::Other);
  SND_CHECK(BusFromEnumerator(std::string_view("USB\0", 4)) == WinBus::Other);
  SND_CHECK(BusFromEnumerator("\xC3\xBCSB") == WinBus::Other);
  SND_CHECK(BusFromEnumerator(std::string(4000, 'U')) == WinBus::Other);
}

SND_TEST(DeviceKindWindows, EveryFormFactorBusJackPortAndLocation) {
  const std::uint32_t ffs[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0xFFFFFFFFu};
  const WinBus buses[] = {WinBus::Unknown, WinBus::Bluetooth, WinBus::BluetoothLe,
                          WinBus::Usb,     WinBus::HdAudio,   WinBus::Other};
  const WinJack jacks[] = {WinJack::None,           WinJack::Headphones,
                           WinJack::Hdmi,           WinJack::DisplayPort,
                           WinJack::SpdifInterface, WinJack::LineConnector};
  const std::uint8_t pcs[] = {0xFF, 0, 1};
  const std::uint8_t gls[] = {0xFF, 1};
  std::uint32_t n = 0;
  for (std::uint32_t ff : ffs) {
    for (WinBus bus : buses) {
      for (WinJack jack : jacks) {
        for (std::uint8_t pc : pcs) {
          for (std::uint8_t gl : gls) {
            WindowsEndpointRaw r;
            r.formFactor = ff;
            r.bus = bus;
            r.jack = jack;
            r.portConnection = pc;
            r.genLocation = gl;
            const DeviceInfo d = MapWindowsEndpoint(r);
            const KT e = ExpectWindows(ff, bus, jack, pc, gl, 0xFF);
            SND_CHECK_MSG(d.kind == e.kind && d.transport == e.transport,
                          "ff %u bus %u jack %u pc %u gl %u: got %u/%u want %u/%u", ff,
                          static_cast<unsigned>(bus), static_cast<unsigned>(jack), static_cast<unsigned>(pc),
                          static_cast<unsigned>(gl), d.kind,
                          d.transport, e.kind, e.transport);
            SND_CHECK_EQ(d.speakerMask, 0u);
            if (d.kind == SND_DEVICE_KIND_EXTERNAL_DAC) {
              SND_CHECK(bus == WinBus::Usb && d.transport == SND_DEVICE_TRANSPORT_USB);
            }
            ++n;
          }
        }
      }
    }
  }
  SND_CHECK_EQ(n, 13u * 6u * 6u * 3u * 2u);
}

SND_TEST(DeviceKindWindows, TypedRows) {
  struct Row {
    std::uint32_t ff;
    WinBus bus;
    WinJack jack;
    std::uint8_t pc, gl, ct;
    std::uint32_t kind, transport;
  };
  const Row rows[] = {
      {3, WinBus::Bluetooth, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES,
       SND_DEVICE_TRANSPORT_BLUETOOTH},
      {5, WinBus::BluetoothLe, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_BLUETOOTH_HEADSET,
       SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      {1, WinBus::Bluetooth, WinJack::None, 0xFF, 1, 0xFF, SND_DEVICE_KIND_BLUETOOTH_SPEAKER,
       SND_DEVICE_TRANSPORT_BLUETOOTH},
      {9, WinBus::Bluetooth, WinJack::Hdmi, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_BLUETOOTH,
       SND_DEVICE_TRANSPORT_BLUETOOTH},
      {9, WinBus::HdAudio, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_HDMI,
       SND_DEVICE_TRANSPORT_UNKNOWN},
      {9, WinBus::HdAudio, WinJack::Hdmi, 0, 0xFF, 0xFF, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {9, WinBus::HdAudio, WinJack::DisplayPort, 0, 0xFF, 0xFF, SND_DEVICE_KIND_HDMI,
       SND_DEVICE_TRANSPORT_DISPLAYPORT},
      {8, WinBus::Usb, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF},
      {3, WinBus::Usb, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_HEADPHONES,
       SND_DEVICE_TRANSPORT_USB},
      {3, WinBus::HdAudio, WinJack::Headphones, 0, 0xFF, 0xFF, SND_DEVICE_KIND_HEADPHONES,
       SND_DEVICE_TRANSPORT_ANALOG},
      {5, WinBus::Other, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_HEADSET,
       SND_DEVICE_TRANSPORT_UNKNOWN},
      {1, WinBus::HdAudio, WinJack::Speaker, 1, 0xFF, 0xFF, SND_DEVICE_KIND_BUILTIN_SPEAKER,
       SND_DEVICE_TRANSPORT_BUILTIN},
      {1, WinBus::HdAudio, WinJack::Speaker, 0xFF, 1, 0xFF, SND_DEVICE_KIND_BUILTIN_SPEAKER,
       SND_DEVICE_TRANSPORT_BUILTIN},
      {1, WinBus::HdAudio, WinJack::Speaker, 0, 0, 0xFF, SND_DEVICE_KIND_SPEAKERS,
       SND_DEVICE_TRANSPORT_ANALOG},
      {1, WinBus::Usb, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB},
      {2, WinBus::HdAudio, WinJack::LineConnector, 0xFF, 0xFF, 5, SND_DEVICE_KIND_LINE_OUT,
       SND_DEVICE_TRANSPORT_SPDIF},
      {2, WinBus::HdAudio, WinJack::LineConnector, 0, 0xFF, 1, SND_DEVICE_KIND_LINE_OUT,
       SND_DEVICE_TRANSPORT_ANALOG},
      {2, WinBus::Usb, WinJack::None, 0, 0xFF, 5, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_USB},
      {2, WinBus::Unknown, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_LINE_OUT,
       SND_DEVICE_TRANSPORT_UNKNOWN},
      {0, WinBus::Unknown, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_NETWORK,
       SND_DEVICE_TRANSPORT_NETWORK},
      {7, WinBus::HdAudio, WinJack::Hdmi, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {7, WinBus::HdAudio, WinJack::SpdifInterface, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_SPDIF,
       SND_DEVICE_TRANSPORT_SPDIF},
      {7, WinBus::Usb, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_UNKNOWN,
       SND_DEVICE_TRANSPORT_UNKNOWN},
      {6, WinBus::Usb, WinJack::Headset, 0, 0xFF, 0xFF, SND_DEVICE_KIND_UNKNOWN,
       SND_DEVICE_TRANSPORT_UNKNOWN},
      {10, WinBus::HdAudio, WinJack::Headset, 0, 0xFF, 0xFF, SND_DEVICE_KIND_HEADSET,
       SND_DEVICE_TRANSPORT_ANALOG},
      {10, WinBus::HdAudio, WinJack::DesktopSpeaker, 0, 0xFF, 0xFF, SND_DEVICE_KIND_SPEAKERS,
       SND_DEVICE_TRANSPORT_ANALOG},
      {10, WinBus::HdAudio, WinJack::RoomSpeaker, 3, 1, 0xFF, SND_DEVICE_KIND_SPEAKERS,
       SND_DEVICE_TRANSPORT_UNKNOWN},
      {4, WinBus::Usb, WinJack::None, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_EXTERNAL_DAC,
       SND_DEVICE_TRANSPORT_USB},
      {0xFFFFFFFFu, WinBus::Usb, WinJack::Handset, 0xFF, 0xFF, 0xFF, SND_DEVICE_KIND_EXTERNAL_DAC,
       SND_DEVICE_TRANSPORT_USB},
      {0xFFFFFFFFu, WinBus::HdAudio, WinJack::Other, 0, 1, 0xFF, SND_DEVICE_KIND_UNKNOWN,
       SND_DEVICE_TRANSPORT_UNKNOWN},
      {12345u, WinBus::Other, WinJack::None, 0, 1, 0xFF, SND_DEVICE_KIND_UNKNOWN,
       SND_DEVICE_TRANSPORT_UNKNOWN},
  };
  for (const Row& r : rows) {
    WindowsEndpointRaw raw;
    raw.formFactor = r.ff;
    raw.bus = r.bus;
    raw.jack = r.jack;
    raw.portConnection = r.pc;
    raw.genLocation = r.gl;
    raw.connectionType = r.ct;
    const DeviceInfo d = MapWindowsEndpoint(raw);
    SND_CHECK_MSG(d.kind == r.kind && d.transport == r.transport, "ff %u: got %u/%u want %u/%u", r.ff,
                  d.kind, d.transport, r.kind, r.transport);
  }
}

SND_TEST(DeviceKindWindows, PhysicalSpeakersAndName) {
  WindowsEndpointRaw r;
  r.formFactor = 1u;
  r.physicalSpeakers = 0x3Fu;
  std::memcpy(r.name, "Speakers\t(USB)", 15);
  DeviceInfo d = MapWindowsEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0x3Fu);
  SND_CHECK_EQ(d.flags, kRepl);
  SND_CHECK_EQ(SpeakerLayoutFromMask(d.speakerMask, d.flags), SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(std::string(d.name), std::string("Speakers (USB)"));
  r.physicalSpeakers = 0x80000003u;  // SPEAKER_ALL
  r.name[0] = '\0';
  d = MapWindowsEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0x3u);
  SND_CHECK_EQ(d.flags, kDeviceInfoMaskUndefined);
  SND_CHECK_EQ(SpeakerLayoutFromMask(d.speakerMask, d.flags), SND_SPEAKER_LAYOUT_OTHER);
  r.physicalSpeakers = 0x00040000u;  // first reserved bit alone
  d = MapWindowsEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0u);
  SND_CHECK_EQ(SpeakerLayoutFromMask(d.speakerMask, d.flags), SND_SPEAKER_LAYOUT_OTHER);
  // A name filling the whole 256-byte field without a NUL is read only within the field.
  std::memset(r.name, 'n', sizeof(r.name));
  d = MapWindowsEndpoint(r);
  SND_CHECK_EQ(std::string(d.name), std::string(127, 'n'));
  SND_CHECK((d.flags & kTrunc) != 0u);
}

// ---- Core Audio (macOS) ----

namespace {
constexpr std::uint32_t CC(const char (&s)[5]) { return FourCC(s[0], s[1], s[2], s[3]); }

DeviceInfo Mac(std::uint32_t transport, std::uint32_t source = 0u) {
  MacEndpointRaw r;
  r.transport = transport;
  r.dataSource = source;
  return MapMacEndpoint(r);
}
}  // namespace

SND_TEST(DeviceKindMac, TransportRows) {
  static_assert(FourCC('b', 'l', 'u', 'e') == 0x626C7565u);
  struct Row {
    const char cc[5];
    std::uint32_t kind, transport;
  };
  const Row rows[] = {
      {"usb ", SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {"blue", SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {"blea", SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      {"hdmi", SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {"dprt", SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT},
      {"airp", SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},
      {"eavb", SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},
      {"thun", SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_THUNDERBOLT},
      {"1394", SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_FIREWIRE},
      {"pci ", SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_PCI},
      {"grup", SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},
      {"virt", SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},
      {"xxxx", SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {"USB ", SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},  // FourCCs are case-sensitive
  };
  for (const Row& r : rows) {
    const DeviceInfo d = Mac(CC(r.cc));
    SND_CHECK_MSG(d.kind == r.kind && d.transport == r.transport, "%s: %u/%u", r.cc, d.kind,
                  d.transport);
  }
  DeviceInfo d = Mac(0u);
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  d = Mac(CC("bltn"), CC("ispk"));
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_BUILTIN);
  d = Mac(CC("bltn"), CC("hdpn"));
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_BUILTIN);  // amendment 8: not ANALOG
  d = Mac(CC("bltn"), 0u);
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_BUILTIN);
  d = Mac(CC("bltn"), CC("lout"));
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_BUILTIN);
  d = Mac(CC("usb "), CC("hdpn"));  // the data source rows belong to the built-in device only
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_EXTERNAL_DAC);
}

SND_TEST(DeviceKindMac, ChannelLabels) {
  const std::uint32_t l51[] = {1, 2, 3, 4, 5, 6};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(l51, 6u), 0x03Fu);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x03Fu, 0u), SND_SPEAKER_LAYOUT_SURROUND_5);
  const std::uint32_t l71[] = {1, 2, 3, 4, 5, 6, 33, 34};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(l71, 8u), 0x63Fu);
  const std::uint32_t l20[] = {1, 2};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(l20, 2u), 0x3u);
  const std::uint32_t l714[] = {1, 2, 3, 4, 5, 6, 33, 34, 13, 15, 16, 18};
  const std::uint32_t m714 = SpeakerMaskFromCoreAudioLabels(l714, 12u);
  SND_CHECK_EQ(m714, 0x63Fu | 0x1000u | 0x4000u | 0x8000u | 0x20000u);
  SND_CHECK_EQ(SpeakerLayoutFromMask(m714, 0u), SND_SPEAKER_LAYOUT_SURROUND_7);
  SND_CHECK_EQ(SpeakerCount(m714), 12u);
  const std::uint32_t direct[] = {1, 2, 10, 11};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(direct, 4u), 0x603u);
  const std::uint32_t centers[] = {7, 8, 9, 12, 14, 17};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(centers, 6u), 0x40u | 0x80u | 0x100u | 0x800u | 0x2000u | 0x10000u);
  const std::uint32_t dup[] = {1, 1};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(dup, 2u), 0u);
  const std::uint32_t sideDup[] = {1, 2, 5, 10, 33};  // 5 is the side left (rear pair present) = 10
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(sideDup, 5u), 0u);
  const std::uint32_t unknown[] = {1, 0xFFFFFFFFu};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(unknown, 2u), 0u);
  const std::uint32_t other[] = {1, 2, 19};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(other, 3u), 0u);
  const std::uint32_t unused[] = {1, 0, 2};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(unused, 3u), 0x3u);
  const std::uint32_t allUnused[] = {0, 0};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(allUnused, 2u), 0u);
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(l51, 0u), 0u);
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(nullptr, 6u), 0u);

  MacEndpointRaw r;
  r.transport = CC("hdmi");
  for (std::uint32_t i = 0; i < 8u; ++i) r.labels[i] = l71[i];
  r.labelCount = 8u;
  std::memcpy(r.name, "LG TV", 6);
  DeviceInfo d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0x63Fu);
  SND_CHECK_EQ(std::string(d.name), std::string("LG TV"));
  SND_CHECK_EQ(d.flags, 0u);
  r.labelCount = kMaxLayoutLabels + 1u;  // more channels than the raw struct holds: nothing claimed
  d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0u);
  r.labelCount = 0u;
  d = MapMacEndpoint(r);
  SND_CHECK_EQ(d.speakerMask, 0u);
}

// ---- iOS ----

SND_TEST(DeviceKindIos, PortTypes) {
  struct Row {
    std::uint8_t type;
    std::uint32_t kind, transport;
  };
  const Row rows[] = {
      {0, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {1, SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN},
      {2, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},
      {3, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_UNKNOWN},  // amendment 6
      {4, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN},    // amendment 6
      {5, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {6, SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},
      {7, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {8, SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {9, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      {10, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {11, SND_DEVICE_KIND_CAR_AUDIO, SND_DEVICE_TRANSPORT_UNKNOWN},
      {12, SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},
      {13, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT},
      {14, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_FIREWIRE},
      {15, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_PCI},
      {16, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_THUNDERBOLT},
      {17, SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},
      {18, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {255, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
  };
  for (const Row& row : rows) {
    IosRouteRaw r;
    r.portCount = 1u;
    r.ports[0].type = row.type;
    const DeviceInfo d = MapIosRoute(r);
    SND_CHECK_MSG(d.kind == row.kind && d.transport == row.transport, "type %u: %u/%u", static_cast<unsigned>(row.type),
                  d.kind, d.transport);
    SND_CHECK_EQ(d.flags, 0u);
  }
}

SND_TEST(DeviceKindIos, SeveralPorts) {
  IosRouteRaw r;
  SND_CHECK_EQ(MapIosRoute(r).kind, SND_DEVICE_KIND_UNKNOWN);  // portCount 0
  SND_CHECK_EQ(MapIosRoute(r).flags, 0u);
  r.ports[0].type = 3;
  SND_CHECK_EQ(MapIosRoute(r).kind, SND_DEVICE_KIND_UNKNOWN);  // still portCount 0
  r.portCount = 2u;
  r.ports[1].type = 3;
  DeviceInfo d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(d.flags, SND_DEVICE_INFO_MULTIPLE_OUTPUTS);
  r.ports[1].type = 2;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(d.flags, SND_DEVICE_INFO_MULTIPLE_OUTPUTS);
  r.portCount = 4u;
  for (IosPortRaw& p : r.ports) p.type = 6;  // four AirPlay outputs
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_NETWORK);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_NETWORK);
  SND_CHECK_EQ(d.flags, SND_DEVICE_INFO_MULTIPLE_OUTPUTS);
  r.portCount = 5u;  // a fifth port cannot be checked
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(d.flags, SND_DEVICE_INFO_MULTIPLE_OUTPUTS);
  // Mask from port 0's labels; the name of the route.
  r.portCount = 1u;
  r.ports[0].type = 5;
  r.ports[0].labelCount = 2;
  r.ports[0].labels[0] = 1u;
  r.ports[0].labels[1] = 2u;
  std::memcpy(r.name, "\xE2\x80\xAETV", 6);
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.speakerMask, 0x3u);
  SND_CHECK_EQ(std::string(d.name), std::string("TV"));
  SND_CHECK_EQ(d.flags, kRepl);
  r.ports[0].labelCount = 17;
  SND_CHECK_EQ(MapIosRoute(r).speakerMask, 0u);
}

// ---- Android ----

SND_TEST(DeviceKindAndroid, Types) {
  struct Row {
    std::int32_t type;
    std::uint32_t kind, transport;
  };
  const Row rows[] = {
      {-1, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {0, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {1, SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN},
      {2, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},
      {3, SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_ANALOG},
      {4, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG},
      {5, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_ANALOG},
      {6, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN},
      {7, SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {8, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH},
      {9, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {10, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {11, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {12, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {13, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {14, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {15, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {16, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {17, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {18, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {19, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN},  // amendment 5
      {20, SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK},
      {21, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {22, SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_USB},
      {23, SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_UNKNOWN},  // amendment 4
      {24, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN},
      {25, SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL},
      {26, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},  // amendment 3
      {27, SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      {28, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {29, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI},
      {30, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      {31, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {32, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {33, SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_BLUETOOTH_LE},  // amendment 4
      {34, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {35, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {1000, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {INT32_MIN, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
      {INT32_MAX, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN},
  };
  for (const Row& r : rows) {
    SND_CHECK_MSG(KindFromAndroidDeviceType(r.type) == r.kind, "type %d", r.type);
    SND_CHECK_MSG(TransportFromAndroidDeviceType(r.type) == r.transport, "type %d", r.type);
  }
}

SND_TEST(DeviceKindAndroid, ChannelMasks) {
  std::uint32_t flags = 0;
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0u, &flags), 0u);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x1u, &flags), 0u);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x2u, &flags), 0u);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0xEu, &flags), 0u);  // 0x2 set: old value
  SND_CHECK_EQ(flags, 0u);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0xCu, &flags), 0x3u);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x3u, flags), SND_SPEAKER_LAYOUT_STEREO);
  // Amendment 2: CHANNEL_OUT_MONO = CHANNEL_OUT_FRONT_LEFT (0x4) alone is the mono mask.
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x4u, &flags), 0x4u);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x4u, flags), SND_SPEAKER_LAYOUT_MONO);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x10u, &flags), 0x4u);  // CHANNEL_OUT_FRONT_CENTER
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x14u, &flags), 0x5u);  // FL + FC: not mono
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0xFCu, &flags), 0x3Fu);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x3Fu, flags), SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x18FCu, &flags), 0x63Fu);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x63Fu, flags), SND_SPEAKER_LAYOUT_SURROUND_7);
  SND_CHECK_EQ(flags, 0u);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0xFFFFCu, &flags), 0x3FFFFu);  // all defined
  SND_CHECK_EQ(flags, 0u);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x10000Cu, &flags), 0x3u);
  SND_CHECK_EQ(flags, kDeviceInfoMaskUndefined);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x3u, flags), SND_SPEAKER_LAYOUT_OTHER);
  SND_CHECK_EQ(SpeakerMaskFromAndroidChannelMask(0x10000Cu, nullptr), 0x3u);  // null flags is fine
}

// ---- ALSA ----

namespace {

DeviceInfo Alsa(const char* pcm, int type, const char* id = "", const char* driver = nullptr,
                const char* card = "Card", bool priv = false) {
  AlsaEndpointRaw r;
  std::strncpy(r.pcmName, pcm, sizeof(r.pcmName) - 1u);
  r.pcmType = type;
  std::strncpy(r.pcmId, id, sizeof(r.pcmId) - 1u);
  r.privateConfig = priv;
  if (driver != nullptr) {
    r.hasCard = true;
    std::strncpy(r.cardDriver, driver, sizeof(r.cardDriver) - 1u);
    std::strncpy(r.cardName, card, sizeof(r.cardName) - 1u);
  }
  return MapAlsaEndpoint(r);
}

}  // namespace

SND_TEST(DeviceKindAlsa, Rows) {
  struct Row {
    const char* pcm;
    int type;
    const char* id;
    const char* driver;  // nullptr = no card
    bool priv;
    std::uint32_t kind, transport;
    const char* name;
  };
  const int hw = kAlsaTypeHw;
  const int io = kAlsaTypeIoPlug;
  const int other = 6;  // SND_PCM_TYPE_PLUG
  const int hooks = 1;  // SND_PCM_TYPE_HOOKS
  const Row rows[] = {
      {"default", other, "", nullptr, false, 0, 0, "default"},
      {"default", hw, "HDMI 0", "HDA-Intel", false, 0, 0, "default"},  // routed name wins
      {"pulse", io, "", nullptr, false, 0, 0, "pulse"},
      {"pipewire", io, "", nullptr, false, 0, 0, "pipewire"},
      {"sysdefault:CARD=x", hw, "HDMI 0", "HDA-Intel", false, 0, 0, "sysdefault:CARD=x"},
      {"dmix:CARD=0", other, "", "USB-Audio", false, 0, 0, "dmix:CARD=0"},
      {"plug:hw:0", other, "", nullptr, false, 0, 0, "plug:hw:0"},
      {"hdmi", hw, "", nullptr, false, SND_DEVICE_KIND_HDMI, 0, "hdmi"},
      {"hdmi:CARD=PCH,DEV=0", hw, "HDMI 0", "HDA-Intel", false, SND_DEVICE_KIND_HDMI, 0, "Card"},
      {"hdmix", hw, "", nullptr, false, 0, 0, "hdmix"},
      {"HDMI:0", hw, "", nullptr, false, 0, 0, "HDMI:0"},  // case-sensitive prefix
      {"iec958:0", hw, "", nullptr, false, SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF, "iec958:0"},
      {"spdif", hw, "", "HDA-Intel", false, SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF, "Card"},
      // Amendment 1: on a hw PCM of a USB-Audio card the iec958 alias is alsa-lib's default
      // mapping to device 0 (cards/USB-Audio.conf), not a statement of S/PDIF.
      {"iec958:CARD=Dac,AES0=4", hw, "USB Audio", "USB-Audio", false, SND_DEVICE_KIND_EXTERNAL_DAC,
       SND_DEVICE_TRANSPORT_USB, "Card"},
      {"spdif", hw, "USB Audio", "USB-Audio", false, SND_DEVICE_KIND_EXTERNAL_DAC,
       SND_DEVICE_TRANSPORT_USB, "Card"},
      {"iec958:1", hw, "IEC958 Out", "USB-Audio", false, SND_DEVICE_KIND_SPDIF,
       SND_DEVICE_TRANSPORT_SPDIF, "Card"},  // the PCM id row still names S/PDIF
      {"iec958:1", hooks, "", "USB-Audio", false, 0, 0, "Card"},  // any type on a USB-Audio card
      {"iec958:0", hooks, "IEC958", "USB-Audio", false, 0, 0, "Card"},  // id row needs hw
      {"iec958:0", hooks, "", "HDA-Intel", false, SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF,
       "Card"},  // other drivers: the alias row stays
      {"iec958:0", hooks, "", nullptr, false, SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF,
       "iec958:0"},  // no card: the alias row stays
      // Routed prefixes with a card present: a fall-through would publish the card name.
      {"jack", other, "", "HDA-Intel", false, 0, 0, "jack"},
      {"asym:x", hw, "HDMI 0", "HDA-Intel", false, 0, 0, "asym:x"},
      {"dsnoop:CARD=0", hw, "", "USB-Audio", false, 0, 0, "dsnoop:CARD=0"},
      {"hw:1,0", hw, "USB Audio", "USB-Audio", false, SND_DEVICE_KIND_EXTERNAL_DAC,
       SND_DEVICE_TRANSPORT_USB, "Card"},
      {"hw:1,0", hw, "ALC295 Analog", "HDA-Intel", false, 0, 0, "Card"},
      {"hw:0,3", hw, "HDMI 0", "HDA-Intel", false, SND_DEVICE_KIND_HDMI, 0, "Card"},
      {"hw:0,3", hw, "hdmi 0", "HDA-Intel", false, 0, 0, "Card"},  // case-sensitive id
      {"hw:0,3", hw, "IEC958", "HDA-Intel", false, SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF,
       "Card"},
      {"hw:0,0", hw, "ALC295 Analog", "HDA-Intel", false, 0, 0, "Card"},
      {"hw:2,0", hw, "HDMI 0", "USB-Audio", false, SND_DEVICE_KIND_HDMI, 0, "Card"},  // id row first
      {"hw:0,3", io, "HDMI 0", "HDA-Intel", false, 0, 0, "hw:0,3"},
      {"hw:0,3", other, "HDMI 0", "HDA-Intel", false, 0, 0, "Card"},  // not a hw PCM
      {"hw:1,0", other, "", "USB-Audio", false, 0, 0, "Card"},        // USB row needs a hw PCM
      {"hw:1,0", hw, "", nullptr, false, 0, 0, "hw:1,0"},              // no card: PCM name
      {"sndnull", other, "", nullptr, true, 0, 0, "sndnull"},
      {"hdmi:0", hw, "HDMI 0", "HDA-Intel", true, 0, 0, "hdmi:0"},  // private config wins
  };
  for (const Row& r : rows) {
    const DeviceInfo d = Alsa(r.pcm, r.type, r.id, r.driver, "Card", r.priv);
    SND_CHECK_MSG(d.kind == r.kind && d.transport == r.transport, "%s/%s: %u/%u", r.pcm, r.id,
                  d.kind, d.transport);
    SND_CHECK_EQ(d.speakerMask, 0u);
    SND_CHECK_EQ(std::string(d.name), std::string(r.name));
  }
  // A card with an empty name falls back to the PCM name.
  const DeviceInfo d = Alsa("hw:1,0", hw, "", "USB-Audio", "");
  SND_CHECK_EQ(std::string(d.name), std::string("hw:1,0"));
  // Unterminated raw fields are read only within their arrays.
  AlsaEndpointRaw r;
  std::memset(r.pcmName, 'h', sizeof(r.pcmName));
  std::memset(r.pcmId, 'H', sizeof(r.pcmId));
  std::memset(r.cardDriver, 'U', sizeof(r.cardDriver));
  r.pcmType = hw;
  const DeviceInfo u = MapAlsaEndpoint(r);
  SND_CHECK_EQ(u.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(std::string(u.name), std::string(127, 'h'));
}

// ---- No guess (design 4: values outside the tables) ----

SND_TEST(DeviceKind, NoGuessSweeps) {
  // iOS: every one-byte type outside 1..17.
  for (std::uint32_t t = 0; t < 256u; ++t) {
    IosRouteRaw r;
    r.portCount = 1u;
    r.ports[0].type = static_cast<std::uint8_t>(t);
    const DeviceInfo d = MapIosRoute(r);
    if (t == 0u || t >= 18u) {
      SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
      SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
    }
    if (d.kind == SND_DEVICE_KIND_EXTERNAL_DAC) SND_CHECK(t == 10u || (t >= 14u && t <= 16u));
  }
  // Android: a wide integer range.
  const std::int32_t listed[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 19, 20, 22, 23, 24, 25, 26, 27, 29, 30, 33};
  for (std::int32_t t = -2000; t <= 2000; ++t) {
    bool inList = false;
    for (std::int32_t l : listed) inList = inList || l == t;
    const std::uint32_t k = KindFromAndroidDeviceType(t);
    if (!inList) {
      SND_CHECK_EQ(k, SND_DEVICE_KIND_UNKNOWN);
      SND_CHECK_EQ(TransportFromAndroidDeviceType(t), SND_DEVICE_TRANSPORT_UNKNOWN);
    }
    if (k == SND_DEVICE_KIND_EXTERNAL_DAC) SND_CHECK(t == 11 || t == 12);
  }
  // Core Audio: pseudo-random FourCCs and every one-letter change of the listed ones.
  const char* knownCc[] = {"bltn", "usb ", "blue", "blea", "hdmi", "dprt", "airp",
                           "eavb", "thun", "1394", "pci ", "grup", "virt"};
  std::uint32_t seed = 7u;
  for (int i = 0; i < 20000; ++i) {
    seed = seed * 1664525u + 1013904223u;
    bool known = false;
    for (const char* k : knownCc) known = known || seed == FourCC(k[0], k[1], k[2], k[3]);
    if (known) continue;
    MacEndpointRaw r;
    r.transport = seed;
    r.dataSource = FourCC('i', 's', 'p', 'k');
    const DeviceInfo d = MapMacEndpoint(r);
    SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
    SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  }
  for (const char* k : knownCc) {
    for (int pos = 0; pos < 4; ++pos) {
      char m[4] = {k[0], k[1], k[2], k[3]};
      m[pos] = static_cast<char>(m[pos] ^ 0x01);
      MacEndpointRaw r;
      r.transport = FourCC(m[0], m[1], m[2], m[3]);
      bool known = false;
      for (const char* k2 : knownCc) known = known || r.transport == FourCC(k2[0], k2[1], k2[2], k2[3]);
      if (known) continue;
      SND_CHECK_EQ(MapMacEndpoint(r).kind, SND_DEVICE_KIND_UNKNOWN);
    }
  }
  // Windows: unknown form factors with no jack and a bus that is neither USB nor Bluetooth.
  const WinBus quiet[] = {WinBus::Unknown, WinBus::HdAudio, WinBus::Other};
  for (std::uint32_t ff : {4u, 6u, 10u, 11u, 12u, 255u, 0x7FFFFFFFu, 0xFFFFFFFEu, 0xFFFFFFFFu}) {
    for (WinBus bus : quiet) {
      for (std::uint32_t pc = 0; pc < 256u; pc += 51u) {
        WindowsEndpointRaw r;
        r.formFactor = ff;
        r.bus = bus;
        r.portConnection = static_cast<std::uint8_t>(pc);
        r.genLocation = 1;
        const DeviceInfo d = MapWindowsEndpoint(r);
        SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
        SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
      }
    }
  }
}

// ---- Review round 1 (amendments 1-9 and the missing tests of the review) ----

SND_TEST(DeviceKind, NonSurroundBedsAreOther) {
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x0C7u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // FL FR FC FLC FRC
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x133u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // FL FR BL BR BC
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x107u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // FL FR FC BC
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x203u, 0u), SND_SPEAKER_LAYOUT_OTHER);  // FL FR SL
}

SND_TEST(DeviceName, EveryC1ControlAndBidiCodePoint) {
  auto utf8 = [](std::uint32_t cp) {
    std::string r;
    if (cp < 0x800u) {
      r.push_back(static_cast<char>(0xC0u | (cp >> 6)));
      r.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
      r.push_back(static_cast<char>(0xE0u | (cp >> 12)));
      r.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
      r.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
    return r;
  };
  for (std::uint32_t cp = 0x80u; cp <= 0x9Fu; ++cp) {
    const Sanitized s = San("a" + utf8(cp) + "b");
    SND_CHECK_MSG(std::string(s.out) == "a b", "U+%04X", cp);
    SND_CHECK_EQ(s.flags, kRepl);
  }
  const std::uint32_t removed[] = {0x061Cu, 0x200Eu, 0x200Fu, 0x202Au, 0x202Bu, 0x202Cu, 0x202Du,
                                   0x202Eu, 0x2066u, 0x2067u, 0x2068u, 0x2069u, 0xFEFFu};
  for (std::uint32_t cp : removed) {
    const Sanitized s = San("a" + utf8(cp) + "b");
    SND_CHECK_MSG(std::string(s.out) == "ab", "U+%04X", cp);
    SND_CHECK_EQ(s.flags, kRepl);
  }
  const std::uint32_t kept[] = {0x00A0u, 0x061Bu, 0x061Du, 0x200Du, 0x2010u,
                                0x202Fu, 0x2065u, 0x206Au, 0xFEFEu, 0xFF00u};
  for (std::uint32_t cp : kept) {
    const std::string in = "a" + utf8(cp) + "b";
    const Sanitized s = San(in);
    SND_CHECK_MSG(std::string(s.out) == in, "U+%04X", cp);
    SND_CHECK_EQ(s.flags, 0u);
  }
  // 4-byte overlong of U+FFFF.
  const Sanitized s = San("a\xF0\x8F\xBF\xBF" "b");
  SND_CHECK_EQ(std::string(s.out), "a" + kFffd + kFffd + kFffd + kFffd + "b");
  SND_CHECK_EQ(s.flags, kRepl);
}

SND_TEST(DeviceKindWindows, EveryJackOnQuietBuses) {
  const WinJack all[] = {WinJack::None,          WinJack::Speaker,        WinJack::Headphones,
                         WinJack::HeadMountedDisplay, WinJack::DesktopSpeaker, WinJack::RoomSpeaker,
                         WinJack::CommunicationSpeaker, WinJack::Handset, WinJack::Headset,
                         WinJack::LineConnector, WinJack::SpdifInterface, WinJack::Hdmi,
                         WinJack::DisplayPort,   WinJack::Other};
  const WinBus buses[] = {WinBus::Unknown, WinBus::HdAudio, WinBus::Other, WinBus::Usb};
  for (std::uint32_t ff : {4u, 6u, 7u, 10u, 11u, 0xFFFFFFFFu}) {
    for (WinBus bus : buses) {
      for (WinJack jack : all) {
        for (std::uint8_t pc : {std::uint8_t{0xFF}, std::uint8_t{0}, std::uint8_t{1}}) {
          WindowsEndpointRaw r;
          r.formFactor = ff;
          r.bus = bus;
          r.jack = jack;
          r.portConnection = pc;
          const DeviceInfo d = MapWindowsEndpoint(r);
          const KT e = ExpectWindows(ff, bus, jack, pc, 0xFF, 0xFF);
          SND_CHECK_MSG(d.kind == e.kind && d.transport == e.transport,
                        "ff %u bus %u jack %u pc %u: got %u/%u want %u/%u", ff,
                        static_cast<unsigned>(bus), static_cast<unsigned>(jack),
                        static_cast<unsigned>(pc), d.kind, d.transport, e.kind, e.transport);
          const bool noRow = jack == WinJack::None || jack == WinJack::HeadMountedDisplay ||
                             jack == WinJack::CommunicationSpeaker || jack == WinJack::Handset ||
                             jack == WinJack::Other;
          if (noRow && ff != 7u) {
            // Form factor without a row and a jack without a row: only the USB bus names a kind.
            const std::uint32_t wantKind =
                bus == WinBus::Usb ? SND_DEVICE_KIND_EXTERNAL_DAC : SND_DEVICE_KIND_UNKNOWN;
            const std::uint32_t wantTransport =
                bus == WinBus::Usb ? SND_DEVICE_TRANSPORT_USB : SND_DEVICE_TRANSPORT_UNKNOWN;
            if (ff == 6u) {
              SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);  // handset form factor: no kind
            } else {
              SND_CHECK_EQ(d.kind, wantKind);
              SND_CHECK_EQ(d.transport, wantTransport);
            }
          }
          if (noRow && ff == 7u) SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_UNKNOWN);
        }
      }
    }
  }
}

SND_TEST(DeviceKindIos, SeveralPortsTransportOnlyWhenAllAgree) {
  // Amendment 7: {HDMI, DisplayPort} in both orders -> HDMI, transport not said.
  for (int order = 0; order < 2; ++order) {
    IosRouteRaw r;
    r.portCount = 2u;
    r.ports[0].type = order == 0 ? 5 : 13;
    r.ports[1].type = order == 0 ? 13 : 5;
    const DeviceInfo d = MapIosRoute(r);
    SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_HDMI);
    SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
    SND_CHECK_EQ(d.flags, SND_DEVICE_INFO_MULTIPLE_OUTPUTS);
  }
  // A2DP + LE: kind BLUETOOTH both, transports differ.
  IosRouteRaw r;
  r.portCount = 2u;
  r.ports[0].type = 7;
  r.ports[1].type = 9;
  DeviceInfo d = MapIosRoute(r);
  SND_CHECK_EQ(d.kind, SND_DEVICE_KIND_BLUETOOTH);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  // Same kind and transport: kept.
  r.ports[1].type = 7;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_BLUETOOTH);
  // Different labels: the mask comes from port 0.
  r.ports[0].type = 5;
  r.ports[1].type = 5;
  r.ports[0].labelCount = 2;
  r.ports[0].labels[0] = 1u;
  r.ports[0].labels[1] = 2u;
  r.ports[1].labelCount = 6;
  for (std::uint32_t i = 0; i < 6u; ++i) r.ports[1].labels[i] = i + 1u;
  d = MapIosRoute(r);
  SND_CHECK_EQ(d.speakerMask, 0x3u);
  SND_CHECK_EQ(d.transport, SND_DEVICE_TRANSPORT_HDMI);
}

SND_TEST(DeviceKindMac, MonoLabelAlone) {
  // Amendment 9: kAudioChannelLabel_Mono (42) as the only label -> FRONT_CENTER (MONO).
  const std::uint32_t mono[] = {42u};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(mono, 1u), 0x4u);
  SND_CHECK_EQ(SpeakerLayoutFromMask(0x4u, 0u), SND_SPEAKER_LAYOUT_MONO);
  const std::uint32_t monoUnused[] = {0u, 42u, 0u};  // not exactly one label
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(monoUnused, 3u), 0u);
  const std::uint32_t monoAndLeft[] = {42u, 1u};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(monoAndLeft, 2u), 0u);  // not positional among others
  const std::uint32_t twoMono[] = {42u, 42u};
  SND_CHECK_EQ(SpeakerMaskFromCoreAudioLabels(twoMono, 2u), 0u);
  MacEndpointRaw r;
  r.transport = FourCC('u', 's', 'b', ' ');
  r.labels[0] = 42u;
  r.labelCount = 1u;
  SND_CHECK_EQ(MapMacEndpoint(r).speakerMask, 0x4u);
}

SND_TEST(DeviceKindAlsa, NameCutByTheGlueIsReportedTruncated) {
  AlsaEndpointRaw r;
  r.pcmType = kAlsaTypeHw;
  std::memset(r.pcmName, 'p', 100);
  DeviceInfo d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, 0u);
  r.pcmNameCut = true;  // the PCM name was longer than the field
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, kTrunc);
  SND_CHECK_EQ(std::string(d.name), std::string(100, 'p'));
  // The card name is used: its own flag counts, the PCM's does not.
  r.hasCard = true;
  std::memcpy(r.cardName, "Card", 5);
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, 0u);
  SND_CHECK_EQ(std::string(d.name), std::string("Card"));
  r.cardNameCut = true;
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, kTrunc);
  // Routed / private PCMs use the PCM name and its flag.
  r.privateConfig = true;
  r.cardNameCut = false;
  d = MapAlsaEndpoint(r);
  SND_CHECK_EQ(d.flags, kTrunc);
  SND_CHECK_EQ(std::string(d.name), std::string(100, 'p'));
  // A 200-byte name now fits the raw field and is truncated by the sanitiser.
  AlsaEndpointRaw w;
  std::memset(w.pcmName, 'w', 200);
  d = MapAlsaEndpoint(w);
  SND_CHECK_EQ(d.flags, kTrunc);
  SND_CHECK_EQ(std::string(d.name), std::string(127, 'w'));
  static_assert(sizeof(AlsaEndpointRaw{}.pcmName) == 256u && sizeof(AlsaEndpointRaw{}.cardName) == 256u);
}
