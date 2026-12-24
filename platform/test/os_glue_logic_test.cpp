// Pure decisions of the WASAPI / Core Audio / AVAudioSession endpoint glue (WP-03):
// platform/src/windows/wasapi_endpoint_logic.hpp and platform/src/apple/endpoint_logic.hpp. They
// need no OS header, so they are checked here on every OS; the OS calls around them are not.
//
// Expected values come from the WP-03 brief and from definitions a reader can check: the FNV-1a-64
// reference below is the published algorithm (offset basis and prime of the FNV specification),
// checked first against its published test vectors; GUID strings are the ones the brief names.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "apple/endpoint_logic.hpp"
#include "common/device_kind.hpp"
#include "snd/ext.h"
#include "snd/test/test.hpp"
#include "windows/wasapi_endpoint_logic.hpp"

using namespace snd::platform::detail;

namespace {

// ---- reference FNV-1a-64 over bytes (FNV specification) ----

std::uint64_t RefFnv1a64(const std::vector<std::uint8_t>& bytes) {
  std::uint64_t h = 14695981039346656037ull;  // offset basis
  for (std::uint8_t b : bytes) {
    h ^= b;
    h *= 1099511628211ull;  // 2^40 + 2^8 + 0xB3
  }
  return h;
}

std::vector<std::uint8_t> Ascii(const char* s) {
  std::vector<std::uint8_t> v;
  for (; *s != '\0'; ++s) v.push_back(static_cast<std::uint8_t>(*s));
  return v;
}

// UTF-16 code units as bytes, low byte first (the brief: "over the UTF-16 code units").
std::vector<std::uint8_t> Utf16Le(const std::u16string& s) {
  std::vector<std::uint8_t> v;
  for (char16_t c : s) {
    v.push_back(static_cast<std::uint8_t>(c & 0xFFu));
    v.push_back(static_cast<std::uint8_t>((c >> 8) & 0xFFu));
  }
  return v;
}

std::string GuidString(const wasapi::PlainGuid& g) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", static_cast<unsigned>(g.data1),
                static_cast<unsigned>(g.data2), static_cast<unsigned>(g.data3), g.data4[0], g.data4[1], g.data4[2],
                g.data4[3], g.data4[4], g.data4[5], g.data4[6], g.data4[7]);
  return buf;
}

constexpr std::uint64_t kMs = 1000000ull;

}  // namespace

// ---- Windows: property keys ----

SND_TEST(OsGlueWasapi, PropertyKeyValuesMatchTheBrief) {
  // WP-03 brief: PKEY_AudioEndpoint_* fmtid, PKEY_Device_* fmtid (also mmdeviceapi.h:124-134 and
  // functiondiscoverykeys_devpkey.h:11 / devpkey.h:42 of mingw-w64).
  SND_CHECK(GuidString(wasapi::kFmtidAudioEndpoint) == "{1DA5D803-D492-4EDD-8C23-E0C0FFEE7F0E}");
  SND_CHECK(GuidString(wasapi::kFmtidDevice) == "{A45C254E-DF1C-4EFD-8020-67D146A850E0}");
  SND_CHECK_EQ(wasapi::kPidEndpointFormFactor, 0u);
  SND_CHECK_EQ(wasapi::kPidEndpointPhysicalSpeakers, 3u);
  SND_CHECK_EQ(wasapi::kPidEndpointJackSubType, 8u);
  SND_CHECK_EQ(wasapi::kPidDeviceFriendlyName, 14u);
  SND_CHECK_EQ(wasapi::kPidDeviceEnumeratorName, 24u);
}

SND_TEST(OsGlueWasapi, OnlyEndpointInfoKeysAreForwarded) {
  for (std::uint32_t pid = 0; pid < 40u; ++pid) {
    const bool endpoint = pid == 0u || pid == 3u || pid == 8u;
    SND_CHECK_EQ(wasapi::PropertyKeyConcernsEndpointInfo(wasapi::kFmtidAudioEndpoint, pid), endpoint);
    SND_CHECK_EQ(wasapi::PropertyKeyConcernsEndpointInfo(wasapi::kFmtidDevice, pid), pid == 14u);
  }
  // The enumerator name (bus) cannot change while the endpoint is open: not forwarded.
  SND_CHECK(!wasapi::PropertyKeyConcernsEndpointInfo(wasapi::kFmtidDevice, 24u));
  // One different byte anywhere in the fmtid: another property set.
  for (int field = 0; field < 11; ++field) {
    for (const wasapi::PlainGuid& base : {wasapi::kFmtidAudioEndpoint, wasapi::kFmtidDevice}) {
      wasapi::PlainGuid g = base;
      if (field == 0) g.data1 ^= 1u;
      if (field == 1) g.data2 = static_cast<std::uint16_t>(g.data2 ^ 0x100u);
      if (field == 2) g.data3 = static_cast<std::uint16_t>(g.data3 ^ 1u);
      if (field >= 3) g.data4[field - 3] = static_cast<std::uint8_t>(g.data4[field - 3] ^ 0x80u);
      SND_CHECK(!wasapi::SameGuid(g, base));
      SND_CHECK(!wasapi::PropertyKeyConcernsEndpointInfo(g, 0u));
      SND_CHECK(!wasapi::PropertyKeyConcernsEndpointInfo(g, 14u));
    }
  }
}

// ---- Windows: endpoint id hash ----

SND_TEST(OsGlueWasapi, ReferenceFnvMatchesPublishedVectors) {
  SND_CHECK_EQ(RefFnv1a64(Ascii("")), 0xCBF29CE484222325ull);
  SND_CHECK_EQ(RefFnv1a64(Ascii("a")), 0xAF63DC4C8601EC8Cull);
  SND_CHECK_EQ(RefFnv1a64(Ascii("foobar")), 0x85944171F73967E8ull);
}

SND_TEST(OsGlueWasapi, HashIsFnv1a64OverUtf16CodeUnits) {
  const std::u16string ids[] = {
      u"",
      u"a",
      u"{0.0.0.00000000}.{8f2c4d0e-1a2b-4c3d-9e8f-0a1b2c3d4e5f}",
      u"€é中",  // non-ASCII units: both bytes matter
      u"\xD83D\xDE00",        // a surrogate pair is hashed as its two units
  };
  for (const std::u16string& id : ids) {
    SND_CHECK_EQ(wasapi::HashEndpointId(id.c_str()), RefFnv1a64(Utf16Le(id)));
  }
  // wchar_t (32-bit here, 16-bit on Windows) gives the same value for the same code units.
  SND_CHECK_EQ(wasapi::HashEndpointId(L"{0.0.0.00000000}.{abc}"),
               wasapi::HashEndpointId(u"{0.0.0.00000000}.{abc}"));
  // Byte order: "Ā" and "\u0001" differ.
  SND_CHECK_NE(wasapi::HashEndpointId(u"Ā"), wasapi::HashEndpointId(u"\u0001"));
}

SND_TEST(OsGlueWasapi, HashReservesZeroForNoEndpoint) {
  SND_CHECK_EQ(wasapi::HashEndpointId(static_cast<const char16_t*>(nullptr)), 0u);
  SND_CHECK_EQ(wasapi::HashEndpointId(static_cast<const wchar_t*>(nullptr)), 0u);
  SND_CHECK_NE(wasapi::HashEndpointId(u""), 0u);
  SND_CHECK(!wasapi::PropertyChangeIsForEndpoint(0u, 0u));  // nothing open: never forwarded
  SND_CHECK(!wasapi::PropertyChangeIsForEndpoint(wasapi::HashEndpointId(u"x"), 0u));
  SND_CHECK(wasapi::PropertyChangeIsForEndpoint(wasapi::HashEndpointId(u"x"), wasapi::HashEndpointId(u"x")));
  SND_CHECK(!wasapi::PropertyChangeIsForEndpoint(wasapi::HashEndpointId(u"x"), wasapi::HashEndpointId(u"y")));
}

SND_TEST(OsGlueWasapi, HashReadsAtMost512Units) {
  SND_REQUIRE_EQ(wasapi::kMaxEndpointIdUnits, 512u);
  // Exactly 512 units and no terminator: the loop must stop at the bound (ASan reports a read
  // past the heap block). Expected: the reference hash of those 512 units.
  std::vector<char16_t> raw(512u, u'z');
  raw[100] = u'あ';
  const std::u16string asString(raw.begin(), raw.end());
  SND_CHECK_EQ(wasapi::HashEndpointId(raw.data()), RefFnv1a64(Utf16Le(asString)));
  // Units beyond the bound do not take part; a difference inside it does.
  std::u16string longA(600u, u'q');
  std::u16string longB = longA;
  longB[550] = u'r';
  SND_CHECK_EQ(wasapi::HashEndpointId(longA.c_str()), wasapi::HashEndpointId(longB.c_str()));
  longB[511] = u'r';
  SND_CHECK_NE(wasapi::HashEndpointId(longA.c_str()), wasapi::HashEndpointId(longB.c_str()));
}

// ---- Windows: rate limit of the property re-read ----

SND_TEST(OsGlueWasapi, RefreshDecisionTable) {
  using wasapi::DecideEndpointRefresh;
  const std::uint64_t last = 10000 * kMs;
  // Nothing pending: never reads, stays not pending.
  auto s = DecideEndpointRefresh(false, true, false, last + 1000 * kMs, last);
  SND_CHECK(!s.read && !s.pendingAfter);
  // Pending but no device / lost: no read, the flag stays (a re-open reads everything).
  s = DecideEndpointRefresh(true, false, false, last + 1000 * kMs, last);
  SND_CHECK(!s.read && s.pendingAfter);
  s = DecideEndpointRefresh(true, true, true, last + 1000 * kMs, last);
  SND_CHECK(!s.read && s.pendingAfter);
  // Inside 250 ms of the last read: no read, the flag stays.
  s = DecideEndpointRefresh(true, true, false, last, last);
  SND_CHECK(!s.read && s.pendingAfter);
  s = DecideEndpointRefresh(true, true, false, last + 250 * kMs - 1u, last);
  SND_CHECK(!s.read && s.pendingAfter);
  // At 250 ms and later: read, the flag is consumed.
  s = DecideEndpointRefresh(true, true, false, last + 250 * kMs, last);
  SND_CHECK(s.read && !s.pendingAfter);
  s = DecideEndpointRefresh(true, true, false, last + 5000 * kMs, last);
  SND_CHECK(s.read && !s.pendingAfter);
  // First read after open (last 0) on a clock that has run more than 250 ms.
  s = DecideEndpointRefresh(true, true, false, 300 * kMs, 0u);
  SND_CHECK(s.read && !s.pendingAfter);
  // A clock that went backwards cannot hold a change back for good.
  s = DecideEndpointRefresh(true, true, false, last - 1u, last);
  SND_CHECK(s.read && !s.pendingAfter);
}

// A property flapping every 3 ms for 2 s while the stream refills every 10 ms: at most one read
// per 250 ms (9 in 2 s: at 0, 250, ..., 2000 ms) and the last change is read after the flapping
// stops (never lost).
SND_TEST(OsGlueWasapi, FlappingPropertyIsRateLimitedAndNeverLost) {
  bool pending = false;
  std::uint64_t last = 0;
  const std::uint64_t t0 = 1000000 * kMs;
  std::uint32_t reads = 0;
  std::uint64_t lastReadAt = 0;
  std::uint64_t lastChangeAt = 0;
  std::uint64_t prevRead = 0;
  bool first = true;
  for (std::uint64_t t = 0; t <= 3000 * kMs; t += kMs) {
    if (t <= 2000 * kMs && t % (3 * kMs) == 0u) {
      pending = true;  // TakePropertyChanged
      lastChangeAt = t;
    }
    if (t % (10 * kMs) == 0u) {  // after RenderAvailable()
      const auto s = wasapi::DecideEndpointRefresh(pending, true, false, t0 + t, last);
      pending = s.pendingAfter;
      if (s.read) {
        if (!first) SND_CHECK(t - prevRead >= 250 * kMs);
        first = false;
        prevRead = t;
        last = t0 + t;
        lastReadAt = t;
        ++reads;
      }
    }
  }
  SND_CHECK(reads <= 9u);
  SND_CHECK(reads >= 8u);
  SND_CHECK(!pending);
  SND_CHECK(lastReadAt >= lastChangeAt);                // the last change was read
  SND_CHECK(lastReadAt <= lastChangeAt + 260 * kMs);  // within one interval and one refill
}

SND_TEST(OsGlueWasapi, WaitWithoutStreamMatchesTheDecision) {
  using wasapi::EndpointRefreshWaitMs;
  using wasapi::kNoEndpointWait;
  const std::uint64_t last = 777 * kMs;
  SND_CHECK_EQ(EndpointRefreshWaitMs(false, true, false, false, last + kMs, last), kNoEndpointWait);
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, false, false, false, last + kMs, last), kNoEndpointWait);
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, true, true, false, last + kMs, last), kNoEndpointWait);
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, true, false, true, last + kMs, last), kNoEndpointWait);  // refills retry
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, true, false, false, last + 100 * kMs, last), 150u);
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, true, false, false, last, last), 250u);
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, true, false, false, last + 250 * kMs - 1u, last), 1u);  // rounded up
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, true, false, false, last + 250 * kMs, last), 0u);
  SND_CHECK_EQ(EndpointRefreshWaitMs(true, true, false, false, last - 5u, last), 0u);
  // Waiting the returned time always reaches a read (no busy wake-up that reads nothing forever).
  for (std::uint64_t e = 0; e <= 300 * kMs; e += 7 * kMs + 13u) {
    const std::uint32_t w = EndpointRefreshWaitMs(true, true, false, false, last + e, last);
    SND_REQUIRE(w != kNoEndpointWait);
    const bool readNow = wasapi::DecideEndpointRefresh(true, true, false, last + e, last).read;
    SND_CHECK_EQ(w == 0u, readNow);
    SND_CHECK(wasapi::DecideEndpointRefresh(true, true, false, last + e + w * kMs, last).read);
  }
}

// ---- Windows: what a property-only re-read keeps ----

SND_TEST(OsGlueWasapi, PropertyReReadKeepsTopologyAndBus) {
  WindowsEndpointRaw raw;
  raw.formFactor = 1u;
  raw.physicalSpeakers = 0x3Fu;
  raw.jack = WinJack::Headphones;
  raw.bus = WinBus::Usb;
  raw.genLocation = 2u;
  raw.portConnection = 1u;
  raw.connectionType = 6u;
  std::memset(raw.name, 'n', sizeof(raw.name) - 1u);
  wasapi::ResetPropertyStoreFields(&raw);
  SND_CHECK_EQ(raw.formFactor, 0xFFFFFFFFu);
  SND_CHECK_EQ(raw.physicalSpeakers, 0u);
  SND_CHECK(raw.jack == WinJack::None);
  for (char c : raw.name) SND_CHECK_EQ(c, '\0');
  SND_CHECK(raw.bus == WinBus::Usb);
  SND_CHECK_EQ(raw.genLocation, 2u);
  SND_CHECK_EQ(raw.portConnection, 1u);
  SND_CHECK_EQ(raw.connectionType, 6u);
  SND_CHECK(wasapi::ChooseBus(false, WinBus::Bluetooth, WinBus::Usb) == WinBus::Usb);
  SND_CHECK(wasapi::ChooseBus(true, WinBus::Bluetooth, WinBus::Usb) == WinBus::Bluetooth);
  SND_CHECK(wasapi::ChooseBus(true, WinBus::Unknown, WinBus::Usb) == WinBus::Unknown);
}

SND_TEST(OsGlueWasapi, KsJackEnumValuesKeepAbsentApart) {
  SND_CHECK_EQ(wasapi::KsJackEnumToByte(0), 0u);
  SND_CHECK_EQ(wasapi::KsJackEnumToByte(3), 3u);
  SND_CHECK_EQ(wasapi::KsJackEnumToByte(254), 254u);
  SND_CHECK_EQ(wasapi::KsJackEnumToByte(255), 0xFFu);
  SND_CHECK_EQ(wasapi::KsJackEnumToByte(256), 0xFFu);  // not cut to 0
  SND_CHECK_EQ(wasapi::KsJackEnumToByte(-1), 0xFFu);
}

// ---- macOS: channel layout ----

SND_TEST(OsGlueApple, ChannelBitmapToLabels) {
  std::uint32_t table[coreaudio::kChannelBitmapBits];
  for (std::uint32_t i = 0; i < coreaudio::kChannelBitmapBits; ++i) table[i] = 1000u + i;  // synthetic labels
  std::uint32_t out[kMaxLayoutLabels] = {};
  SND_CHECK_EQ(coreaudio::LabelsFromChannelBitmap(0u, table, out), 0u);
  SND_REQUIRE_EQ(coreaudio::LabelsFromChannelBitmap(0x3u, table, out), 2u);
  SND_CHECK_EQ(out[0], 1000u);
  SND_CHECK_EQ(out[1], 1001u);
  SND_REQUIRE_EQ(coreaudio::LabelsFromChannelBitmap((1u << 17) | (1u << 4) | 1u, table, out), 3u);
  SND_CHECK_EQ(out[0], 1000u);
  SND_CHECK_EQ(out[1], 1004u);
  SND_CHECK_EQ(out[2], 1017u);
  // A bit above 17 names no position: nothing is claimed.
  SND_CHECK_EQ(coreaudio::LabelsFromChannelBitmap(0x3u | (1u << 18), table, out), 0u);
  SND_CHECK_EQ(coreaudio::LabelsFromChannelBitmap(0x80000000u, table, out), 0u);
  // 16 bits fit, 17 do not.
  SND_REQUIRE_EQ(coreaudio::LabelsFromChannelBitmap(0xFFFFu, table, out), 16u);
  for (std::uint32_t i = 0; i < 16u; ++i) SND_CHECK_EQ(out[i], 1000u + i);
  SND_CHECK_EQ(coreaudio::LabelsFromChannelBitmap(0x1FFFFu, table, out), 0u);
  SND_CHECK_EQ(coreaudio::LabelsFromChannelBitmap(0x3FFFFu, table, out), 0u);
}

SND_TEST(OsGlueApple, LayoutDescriptionsMustFitTheReturnedData) {
  // Header 12 bytes (tag, bitmap, count), entries of 20 bytes: the AudioChannelLayout shape.
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(12u + 2u * 20u, 12u, 20u, 2u), 2u);
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(12u + 2u * 20u - 1u, 12u, 20u, 2u), 0u);  // short data
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(12u + 8u * 20u, 12u, 20u, 2u), 2u);       // longer is fine
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(512u, 12u, 20u, 0u), 0u);
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(12u + 16u * 20u, 12u, 20u, 16u), 16u);
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(12u + 17u * 20u, 12u, 20u, 17u), 0u);     // > kMaxLayoutLabels
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(8u, 12u, 20u, 1u), 0u);                    // not even a header
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(512u, 12u, 0u, 1u), 0u);
  SND_CHECK_EQ(coreaudio::LayoutLabelCount(512u, 12u, 20u, 0xFFFFFFFFu), 0u);
}

// ---- iOS: route ----

SND_TEST(OsGlueApple, IosPortCountIsTheRealCount) {
  SND_CHECK_EQ(coreaudio::kIosFilledPorts, 4u);
  SND_CHECK_EQ(coreaudio::IosPortCount(0u), 0u);
  SND_CHECK_EQ(coreaudio::IosPortCount(5u), 5u);
  SND_CHECK_EQ(coreaudio::IosPortCount(0x100000000ull), 0xFFFFFFFFu);
  SND_CHECK_EQ(coreaudio::IosPortsToFill(0u), 0u);
  SND_CHECK_EQ(coreaudio::IosPortsToFill(3u), 3u);
  SND_CHECK_EQ(coreaudio::IosPortsToFill(4u), 4u);
  SND_CHECK_EQ(coreaudio::IosPortsToFill(9u), 4u);
  SND_CHECK_EQ(coreaudio::IosLabelCount(2u), 2u);
  SND_CHECK_EQ(coreaudio::IosLabelCount(16u), 16u);
  SND_CHECK_EQ(coreaudio::IosLabelCount(17u), 0u);
  SND_CHECK_EQ(coreaudio::IosLabelCount(300u), 0u);  // not cut to 300 - 256
  // Why the count is not capped at 4: five outputs whose first four are built-in speakers (type 2)
  // must stay UNKNOWN (MapIosRoute cannot check the fifth).
  IosRouteRaw route;
  route.portCount = coreaudio::IosPortCount(5u);
  for (std::uint32_t i = 0; i < coreaudio::IosPortsToFill(5u); ++i) route.ports[i].type = 2u;
  SND_CHECK_EQ(MapIosRoute(route).kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_UNKNOWN));
  route.portCount = coreaudio::IosPortCount(4u);
  SND_CHECK_EQ(MapIosRoute(route).kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_BUILTIN_SPEAKER));
}

SND_TEST(OsGlueApple, IosRouteChangeDecision) {
  // Reasons (AVAudioSessionRouteChangeReason, stream_policy.cpp RouteChangeEvent): 7 = no suitable
  // route -> LOST; 1, 2, 4, 8 -> CHANGED; 0, 3, 5, 6 -> CHANGED only when something differs.
  SND_CHECK(coreaudio::IosRouteChangeIsLost(7u));
  for (std::uint32_t r : {0u, 1u, 2u, 3u, 4u, 5u, 6u, 8u, 9u}) SND_CHECK(!coreaudio::IosRouteChangeIsLost(r));
  for (std::uint32_t r : {0u, 3u, 5u, 6u}) {
    SND_CHECK_EQ(coreaudio::IosRouteChangeEvent(r, false, false), 0u);
    // A port change with the same format (the published info changed) now gives CHANGED.
    SND_CHECK_EQ(coreaudio::IosRouteChangeEvent(r, true, false), static_cast<std::uint32_t>(SND_DEVICE_EVENT_CHANGED));
    SND_CHECK_EQ(coreaudio::IosRouteChangeEvent(r, false, true), static_cast<std::uint32_t>(SND_DEVICE_EVENT_CHANGED));
  }
  for (std::uint32_t r : {1u, 2u, 4u, 8u}) {
    SND_CHECK_EQ(coreaudio::IosRouteChangeEvent(r, false, false), static_cast<std::uint32_t>(SND_DEVICE_EVENT_CHANGED));
  }
  SND_CHECK_EQ(coreaudio::IosRouteChangeEvent(7u, true, true), static_cast<std::uint32_t>(SND_DEVICE_EVENT_LOST));
}

SND_TEST(OsGlueApple, RouteRefreshResult) {
  SND_CHECK(!coreaudio::RouteRefreshChanged(false, 100u, 100u, 0.01, 0.01));
  SND_CHECK(coreaudio::RouteRefreshChanged(true, 100u, 100u, 0.01, 0.01));
  SND_CHECK(coreaudio::RouteRefreshChanged(false, 100u, 101u, 0.01, 0.01));
  SND_CHECK(coreaudio::RouteRefreshChanged(false, 100u, 100u, 0.01, 0.02));
  SND_CHECK(coreaudio::RouteRefreshChanged(false, 100u, 100u, 0.02, 0.01));
}

// ---- fixes after the independent test (reports/WP-03.md, R-1 and R-2) ----

// R-1 and the review (apple-1, logic-2): the iOS route change, every combination. While the media
// services are lost nothing is posted or published (Ignore); reason 7 (no suitable route) gives
// LOST without a channel switch and without a publish (LostOnly); after a failed
// re-initialisation (unitFailed) every other route change re-initialises the unit, also with the
// same channel count (Reinit); otherwise a changed channel count re-initialises and the same count
// refreshes and decides by RouteChangeEvent (Refresh).
SND_TEST(OsGlueApple, IosRouteChangePlan) {
  using coreaudio::IosRouteAction;
  using coreaudio::PlanIosRouteChange;
  // {mediaLost, unitFailed, channelsDiffer} -> action for reasons other than 7, and for reason 7.
  struct Row {
    bool mediaLost, unitFailed, channelsDiffer;
    IosRouteAction other, reason7;
  };
  const Row table[] = {
      {false, false, false, IosRouteAction::Refresh, IosRouteAction::LostOnly},
      {false, false, true, IosRouteAction::Reinit, IosRouteAction::LostOnly},
      {false, true, false, IosRouteAction::Reinit, IosRouteAction::LostOnly},  // same count after a failure
      {false, true, true, IosRouteAction::Reinit, IosRouteAction::LostOnly},
      {true, false, false, IosRouteAction::Ignore, IosRouteAction::Ignore},  // media services lost
      {true, false, true, IosRouteAction::Ignore, IosRouteAction::Ignore},
      {true, true, false, IosRouteAction::Ignore, IosRouteAction::Ignore},
      {true, true, true, IosRouteAction::Ignore, IosRouteAction::Ignore},
  };
  for (const Row& row : table) {
    for (std::uint32_t r = 0; r <= 9u; ++r) {
      const IosRouteAction want = r == 7u ? row.reason7 : row.other;
      SND_CHECK(PlanIosRouteChange(r, row.mediaLost, row.unitFailed, row.channelsDiffer) == want);
    }
  }
}

// The lost state: which cause, and what ends it (apple-1; the iOS lost_ that a successful
// re-initialisation never cleared).
SND_TEST(OsGlueApple, LostStateTransitions) {
  using coreaudio::AppleLostState;
  const AppleLostState none{false, false};
  const AppleLostState gone{true, false};
  const AppleLostState failed{true, true};
  const auto same = [](AppleLostState a, AppleLostState b) { return a.lost == b.lost && a.unitFailed == b.unitFailed; };
  SND_CHECK(!coreaudio::LostStateIsGone(none));
  SND_CHECK(coreaudio::LostStateIsGone(gone));
  SND_CHECK(!coreaudio::LostStateIsGone(failed));
  SND_CHECK(same(coreaudio::LostStateAfterGone(), gone));  // also replaces a unit failure
  for (const AppleLostState before : {none, failed}) {
    SND_CHECK(same(coreaudio::LostStateAfterReinit(before, true), none));  // success ends the lost state
    SND_CHECK(same(coreaudio::LostStateAfterReinit(before, false), failed));
  }
  for (const AppleLostState before : {none, gone, failed}) {
    SND_CHECK(same(coreaudio::LostStateAfterRebuild(before, true), none));
    SND_CHECK(same(coreaudio::LostStateAfterRebuild(before, false), before));
  }
  // The channel count of a re-initialisation: the wanted one, else the current one.
  SND_CHECK_EQ(coreaudio::ReinitChannels(6u, 2u), 6u);
  SND_CHECK_EQ(coreaudio::ReinitChannels(0u, 2u), 2u);
  SND_CHECK_EQ(coreaudio::ReinitChannels(2u, 2u), 2u);
  SND_CHECK(coreaudio::ChannelsDiffer(6u, 2u));
  SND_CHECK(!coreaudio::ChannelsDiffer(2u, 2u));
  SND_CHECK(!coreaudio::ChannelsDiffer(0u, 2u));  // nothing wanted: no switch
}

namespace {
// The bits of one macOS ProcessEvents pass and the device mode, enumerated.
struct MacBits {
  bool defaultChanged, devicesChanged, died, format, endpoint, followDefault;
};
template <typename Fn>
void ForEachMacBits(Fn fn) {
  for (std::uint32_t m = 0; m < 64u; ++m) {
    fn(MacBits{(m & 1u) != 0u, (m & 2u) != 0u, (m & 4u) != 0u, (m & 8u) != 0u, (m & 16u) != 0u, (m & 32u) != 0u});
  }
}
coreaudio::MacEventPlan MakePlan(const MacBits& b) {
  return coreaudio::MacEventPlan(b.defaultChanged, b.devicesChanged, b.died, b.format, b.endpoint, b.followDefault);
}
}  // namespace

// macOS step 1, the default output changed: runs only when following the default and not gone;
// re-initialises after a failure also with the same channel count.
SND_TEST(OsGlueApple, MacDefaultChangeStep) {
  ForEachMacBits([](const MacBits& b) {
    for (bool gone : {false, true}) {
      auto plan = MakePlan(b);
      const bool want = b.defaultChanged && b.followDefault && !gone;
      SND_CHECK_EQ(plan.DefaultRuns(gone), want);
    }
  });
  using coreaudio::MacEventPlan;
  SND_CHECK(!MacEventPlan::DefaultReinits(false, false));  // same count, not failed: refresh + CHANGED
  SND_CHECK(MacEventPlan::DefaultReinits(false, true));
  SND_CHECK(MacEventPlan::DefaultReinits(true, false));  // after a failed Reconfigure, same count
  SND_CHECK(MacEventPlan::DefaultReinits(true, true));
}

// macOS steps 2 and 3: the chosen device died; the same UID is back.
SND_TEST(OsGlueApple, MacDiedAndRebuildSteps) {
  using coreaudio::MacDiedAction;
  using coreaudio::MacEventPlan;
  ForEachMacBits([](const MacBits& b) {
    const auto plan = MakePlan(b);
    SND_CHECK_EQ(plan.ChecksAlive(), b.died && !b.followDefault);
    for (std::uint32_t k = 0; k < 8u; ++k) {
      const bool gone = (k & 1u) != 0u, reopen = (k & 2u) != 0u, uid = (k & 4u) != 0u;
      SND_CHECK_EQ(plan.Rebuilds(gone, reopen, uid), b.devicesChanged && !b.followDefault && gone && reopen && uid);
    }
  });
  SND_CHECK(MacEventPlan::DiedAction(true, false) == MacDiedAction::None);
  SND_CHECK(MacEventPlan::DiedAction(true, true) == MacDiedAction::None);
  SND_CHECK(MacEventPlan::DiedAction(false, false) == MacDiedAction::MarkGoneAndPostLost);
  SND_CHECK(MacEventPlan::DiedAction(false, true) == MacDiedAction::MarkGone);  // one LOST only
}

// macOS steps 4 and 5: format and endpoint. The format step runs unless the default step actually
// ran (R-5: a format bit with a default-change bit on a chosen device is not dropped). While lost
// neither step publishes or posts CHANGED (apple-1).
SND_TEST(OsGlueApple, MacFormatAndEndpointSteps) {
  ForEachMacBits([](const MacBits& b) {
    for (bool gone : {false, true}) {
      for (bool lostNow : {false, true}) {
        auto plan = MakePlan(b);
        const bool defaultRan = plan.DefaultRuns(gone);
        const bool formatRan = plan.FormatRuns();
        SND_CHECK_EQ(formatRan, b.format && !(b.defaultChanged && b.followDefault && !gone));
        SND_CHECK_EQ(plan.EndpointRuns(lostNow), b.endpoint && !defaultRan && !formatRan && !lostNow);
      }
    }
  });
  using coreaudio::MacEventPlan;
  SND_CHECK(MacEventPlan::FormatPublishes(false));
  SND_CHECK(!MacEventPlan::FormatPublishes(true));
  for (std::uint32_t k = 0; k < 8u; ++k) {
    const bool refreshed = (k & 1u) != 0u, period = (k & 2u) != 0u, rate = (k & 4u) != 0u;
    SND_CHECK_EQ(MacEventPlan::FormatPostsChanged(false, refreshed, period, rate), k != 0u);
    SND_CHECK(!MacEventPlan::FormatPostsChanged(true, refreshed, period, rate));  // never while lost
  }
}

// The cases the review named, as the glue runs them (each step with the state of that moment).
SND_TEST(OsGlueApple, MacPassScenarios) {
  using coreaudio::MacDiedAction;
  using coreaudio::MacEventPlan;
  // R-5: chosen device, a default-change bit coalesced with a format bit: the format step runs.
  {
    MacEventPlan plan(true, false, false, true, false, false);
    SND_CHECK(!plan.DefaultRuns(false));
    SND_CHECK(plan.FormatRuns());
  }
  // Following the default: the default step ran, so the format step does not run again.
  {
    MacEventPlan plan(true, false, false, true, true, true);
    SND_CHECK(plan.DefaultRuns(false));
    SND_CHECK(!plan.FormatRuns());
    SND_CHECK(!plan.EndpointRuns(false));
  }
  // Died + endpoint on a chosen device that was not lost on entry: the died step makes it lost,
  // so the endpoint step must not refresh (a plan made on entry would).
  {
    MacEventPlan plan(false, false, true, false, true, false);
    bool lost = false;
    SND_CHECK(!plan.DefaultRuns(false));
    SND_CHECK(plan.ChecksAlive());
    SND_CHECK(MacEventPlan::DiedAction(false, lost) == MacDiedAction::MarkGoneAndPostLost);
    lost = true;
    SND_CHECK(!plan.FormatRuns());
    SND_CHECK(!plan.EndpointRuns(lost));
  }
  // Died + format coalesced: LOST, and the format step keeps period / latency without a CHANGED.
  {
    MacEventPlan plan(false, false, true, true, false, false);
    SND_CHECK(!plan.DefaultRuns(false));
    SND_CHECK(MacEventPlan::DiedAction(false, false) == MacDiedAction::MarkGoneAndPostLost);
    SND_CHECK(plan.FormatRuns());
    SND_CHECK(!MacEventPlan::FormatPublishes(true));
    SND_CHECK(!MacEventPlan::FormatPostsChanged(true, true, true, true));
  }
  // Following the default after a failed Reconfigure: a default change to a device with the same
  // channel count re-initialises the unit.
  {
    MacEventPlan plan(true, false, false, false, false, true);
    const coreaudio::AppleLostState failed{true, true};
    SND_CHECK(plan.DefaultRuns(coreaudio::LostStateIsGone(failed)));
    SND_CHECK(MacEventPlan::DefaultReinits(failed.unitFailed, coreaudio::ChannelsDiffer(2u, 2u)));
  }
}

// iOS, resuming a suspended device (final review, platform-4). The glue (coreaudio_output_device.cpp,
// ProcessEvents' interruption end and Start()) does: plan; started = plan.startUnit && StartUnit();
// if IosResumeCommits(plan, started) { interrupted = false; post RESUMED }. Every combination of
// lost, wantRunning (the ended interruption only) and the start's result, against the rule:
//   ended with ShouldResume  lost: resume without a start; not lost, the app wants it running: start,
//                            resume only when the start succeeded; the app does not want it running:
//                            resume without a start (as at 979a121);
//   Start() while suspended  lost: resume without a start (Start returns true); not lost: start,
//                            resume (and return true) only when the start succeeded.
SND_TEST(OsGlueApple, IosResumeAfterInterruption) {
  using coreaudio::IosInterruptionEndAction;
  using coreaudio::IosResumeCommits;
  using coreaudio::IosResumePlan;
  using coreaudio::IosStartWhileInterruptedAction;
  struct Outcome {
    bool startCalled, resumed;
  };
  auto run = [](IosResumePlan plan, bool startOk) {
    const bool started = plan.startUnit && startOk;
    return Outcome{plan.startUnit, IosResumeCommits(plan, started)};
  };
  for (const bool lost : {false, true}) {
    for (const bool wantRunning : {false, true}) {
      for (const bool startOk : {false, true}) {
        const Outcome o = run(IosInterruptionEndAction(lost, wantRunning), startOk);
        const bool expectStart = !lost && wantRunning;
        const bool expectResume = !expectStart || startOk;
        SND_CHECK_MSG(o.startCalled == expectStart && o.resumed == expectResume,
                      "end: lost %d want %d startOk %d -> start %d resumed %d", lost, wantRunning, startOk, o.startCalled,
                      o.resumed);
      }
    }
    for (const bool startOk : {false, true}) {
      const Outcome o = run(IosStartWhileInterruptedAction(lost), startOk);
      const bool expectStart = !lost;
      const bool expectResume = lost || startOk;
      SND_CHECK_MSG(o.startCalled == expectStart && o.resumed == expectResume,
                    "Start(): lost %d startOk %d -> start %d resumed %d", lost, startOk, o.startCalled, o.resumed);
    }
  }
  // The four rows the review named, spelled out.
  SND_CHECK(!IosInterruptionEndAction(true, true).startUnit);           // lost: no StartUnit
  SND_CHECK(IosResumeCommits(IosInterruptionEndAction(true, true), false));  // ... and RESUMED
  SND_CHECK(!IosResumeCommits(IosInterruptionEndAction(false, true), false));  // failed start: stays suspended
  SND_CHECK(!IosStartWhileInterruptedAction(true).startUnit);
  SND_CHECK(!IosResumeCommits(IosStartWhileInterruptedAction(false), false));
}

// R-2: Stats().infoRefreshMaxNs counts only re-reads on a running stream (the DeviceStats comment
// and FINAL.md S2).
SND_TEST(OsGlueWasapi, RefreshMaxCountsOnlyRunningStream) {
  using wasapi::NextInfoRefreshMaxNs;
  SND_CHECK_EQ(NextInfoRefreshMaxNs(0u, 5000000u, false), 0u);         // stopped: unchanged
  SND_CHECK_EQ(NextInfoRefreshMaxNs(1000u, 5000000u, false), 1000u);
  SND_CHECK_EQ(NextInfoRefreshMaxNs(0u, 5000000u, true), 5000000u);    // running: a new maximum
  SND_CHECK_EQ(NextInfoRefreshMaxNs(7000u, 5000u, true), 7000u);       // running: smaller, kept
  SND_CHECK_EQ(NextInfoRefreshMaxNs(7000u, 7000u, true), 7000u);
  // A sequence: a slow read while stopped, then faster reads while running.
  std::uint64_t m = 0;
  m = NextInfoRefreshMaxNs(m, 90000000u, false);
  m = NextInfoRefreshMaxNs(m, 200000u, true);
  m = NextInfoRefreshMaxNs(m, 300000u, true);
  m = NextInfoRefreshMaxNs(m, 250000u, true);
  SND_CHECK_EQ(m, 300000u);
}
