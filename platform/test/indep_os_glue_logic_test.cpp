// Independent tests of the pure decisions of the WASAPI / Core Audio / AVAudioSession glue (WP-03),
// written from the WP-03 brief (design "Windows", "macOS", "iOS", "Attack surface"), FINAL.md S2,
// the WP-02 brief (the tables) and STATUS.md section 5 (the corrections of those tables), and from the
// declarations of the two logic headers only (not from their bodies, nor from os_glue_logic_test.cpp).
//
// Sources of the expected values:
//  [wp03]  spec/handoff/device-adaptive-audio/wp/WP-03-platform-os-glue.md
//  [wp02]  spec/handoff/device-adaptive-audio/wp/WP-02-platform-device-core.md (design 4)
//  [st5]   spec/handoff/device-adaptive-audio/STATUS.md section 5 "設計書の訂正" (02 table rows)
//  [mmd]   MinGW-w64 mmdeviceapi.h:124-135 (PKEY_AudioEndpoint_* = {1DA5D803-...}, pid 0..8;
//          PKEY_AudioEngine_DeviceFormat = {F19F064D-082C-4E27-BC73-6882A1BB8E4C}, pid 0)
//  [ks]    MinGW-w64 ksmedia.h (KSAUDIO_SPEAKER_STEREO = 0x3, KSAUDIO_SPEAKER_5POINT1 = 0x3F)
//  [fnv]   FNV-1a, 64 bit: offset basis 0xCBF29CE484222325, prime 0x100000001B3 (the two constants
//          the brief names by "FNV-1a-64"); per byte: h ^= byte; h *= prime (mod 2^64)
//  [rt]    contract/public/include/snd/types.h (SND_DEVICE_KIND_*, _TRANSPORT_*, SND_SPEAKER_*)
// Nothing here runs an OS API: what the glue really reads on Windows / macOS / iOS is not checked.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string_view>

#include "apple/endpoint_logic.hpp"
#include "common/device_kind.hpp"
#include "common/stream_policy.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/test/test.hpp"
#include "snd/types.h"
#include "windows/wasapi_endpoint_logic.hpp"

using namespace snd::platform;
using namespace snd::platform::detail;
namespace wl = snd::platform::detail::wasapi;
namespace al = snd::platform::detail::coreaudio;

namespace {

// ---- helpers --------------------------------------------------------------------------------

struct Rng {
  std::uint64_t s;
  explicit Rng(std::uint64_t seed) : s(seed * 0x9E3779B97F4A7C15ull + 0x1234567u) {}
  std::uint64_t Next() noexcept {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
  }
  std::uint32_t Below(std::uint32_t n) noexcept { return static_cast<std::uint32_t>(Next() % n); }
};

// [fnv] over the code units, each as two bytes, low byte first [wp03 "computed over the UTF-16 code
// units"; header comment of HashEndpointId], `n` units, no terminator handling.
constexpr std::uint64_t kOffset = 0xCBF29CE484222325ull;
constexpr std::uint64_t kPrime = 0x00000100000001B3ull;
std::uint64_t RefFnv(const std::uint16_t* u, std::size_t n) noexcept {
  std::uint64_t h = kOffset;
  for (std::size_t i = 0; i < n; ++i) {
    h ^= static_cast<std::uint64_t>(u[i] & 0xFFu);
    h *= kPrime;
    h ^= static_cast<std::uint64_t>(u[i] >> 8);
    h *= kPrime;
  }
  return h;
}

// The GUID of a property key as the brief writes it, data4 = 8 bytes.
constexpr wl::PlainGuid kEndpointFmtid = {
    0x1DA5D803u, 0xD492u, 0x4EDDu, {0x8Cu, 0x23u, 0xE0u, 0xC0u, 0xFFu, 0xEEu, 0x7Fu, 0x0Eu}};
constexpr wl::PlainGuid kDeviceFmtid = {
    0xA45C254Eu, 0xDF1Cu, 0x4EFDu, {0x80u, 0x20u, 0x67u, 0xD1u, 0x46u, 0xA8u, 0x50u, 0xE0u}};
constexpr wl::PlainGuid kEngineFmtid = {  // PKEY_AudioEngine_DeviceFormat [mmd]
    0xF19F064Du, 0x082Cu, 0x4E27u, {0xBCu, 0x73u, 0x68u, 0x82u, 0xA1u, 0xBBu, 0x8Eu, 0x4Cu}};

bool SameBytes(const wl::PlainGuid& a, const wl::PlainGuid& b) noexcept {
  if (a.data1 != b.data1 || a.data2 != b.data2 || a.data3 != b.data3) return false;
  for (int i = 0; i < 8; ++i)
    if (a.data4[i] != b.data4[i]) return false;
  return true;
}

// [wp03] "Signal() only when (a) ... and (b) ...": the whole decision of OnPropertyValueChanged.
bool Signals(const wl::PlainGuid& fmtid, std::uint32_t pid, const char16_t* deviceId, std::uint64_t openHash) {
  return wl::PropertyKeyConcernsEndpointInfo(fmtid, pid) &&
         wl::PropertyChangeIsForEndpoint(wl::HashEndpointId(deviceId), openHash);
}

constexpr std::uint64_t kMs = 1000000ull;
constexpr std::uint64_t kInterval = 250ull * kMs;  // [wp03] "at most one re-read per 250 ms"

std::uint32_t LayoutOf(const DeviceInfo& d) noexcept { return SpeakerLayoutFromMask(d.speakerMask, d.flags); }

// ---- the endpoint-id hash ([wp03] Property-change listener (b)) ----------------------------

SND_TEST(IndepOsGlueHash, EmptyAndNullAndOneUnitHaveTheDerivedValues) {
  // Empty string: no byte is hashed, so the value is the offset basis 0xCBF29CE484222325.
  SND_CHECK_EQ(wl::HashEndpointId(u""), 0xCBF29CE484222325ull);
  // nullptr = "no endpoint": 0 (header comment: 0 is reserved for "no endpoint").
  SND_CHECK_EQ(wl::HashEndpointId(static_cast<const char16_t*>(nullptr)), 0ull);
  // u"A" = one unit 0x0041 = bytes 0x41, 0x00:
  //   h0 = 0xCBF29CE484222325 ^ 0x41 = 0xCBF29CE484222364
  //   h1 = h0 * 0x100000001B3 mod 2^64 = 0xAF63FC4C860222EC   (the FNV-1a-64 of the byte "A")
  //   h2 = (h1 ^ 0x00) * 0x100000001B3 mod 2^64 = 0x0908A207B5A15704
  SND_CHECK_EQ(wl::HashEndpointId(u"A"), 0x0908A207B5A15704ull);
  // The two steps, each checked with the prime by itself (no table, no pasted output).
  SND_CHECK_EQ((0xCBF29CE484222364ull * kPrime), 0xAF63FC4C860222ECull);
  SND_CHECK_EQ((0xAF63FC4C860222ECull * kPrime), 0x0908A207B5A15704ull);
}

SND_TEST(IndepOsGlueHash, MatchesTheByteOrderAndEqualIdsHashEqual) {
  const char16_t a[] = u"{0.0.0.00000000}.{8d3f1c39-64e5-4e8b-ae32-f07d7bd2b2a5}";
  const char16_t b[] = u"{0.0.0.00000000}.{8d3f1c39-64e5-4e8b-ae32-f07d7bd2b2a5}";
  const char16_t c[] = u"{0.0.0.00000000}.{8d3f1c39-64e5-4e8b-ae32-f07d7bd2b2a6}";
  SND_CHECK_EQ(wl::HashEndpointId(a), wl::HashEndpointId(b));
  SND_CHECK_NE(wl::HashEndpointId(a), wl::HashEndpointId(c));
  std::uint16_t u[sizeof(a) / sizeof(a[0])] = {};
  for (std::size_t i = 0; i < sizeof(a) / sizeof(a[0]); ++i) u[i] = static_cast<std::uint16_t>(a[i]);
  SND_CHECK_EQ(wl::HashEndpointId(a), RefFnv(u, sizeof(a) / sizeof(a[0]) - 1u));
  // Low byte first: 0x0102 and 0x0201 are different ids and hash as the reference does.
  const char16_t lo[] = {0x0102, 0};
  const char16_t hi[] = {0x0201, 0};
  const std::uint16_t ulo[] = {0x0102};
  const std::uint16_t uhi[] = {0x0201};
  SND_CHECK_EQ(wl::HashEndpointId(lo), RefFnv(ulo, 1));
  SND_CHECK_EQ(wl::HashEndpointId(hi), RefFnv(uhi, 1));
  SND_CHECK_NE(wl::HashEndpointId(lo), wl::HashEndpointId(hi));
  // The unit type of the template does not change the value (wchar_t is 16 bit on Windows; here a
  // 16-bit unsigned integer stands for it).
  std::uint16_t z[sizeof(a) / sizeof(a[0])] = {};
  for (std::size_t i = 0; i < sizeof(a) / sizeof(a[0]); ++i) z[i] = static_cast<std::uint16_t>(a[i]);
  SND_CHECK_EQ(wl::HashEndpointId(static_cast<const std::uint16_t*>(z)), wl::HashEndpointId(a));
}

SND_TEST(IndepOsGlueHash, SurrogatesAnd0xFFFFAreHashedAsUnitsAnd0x0000Terminates) {
  // U+1F600 = surrogate pair D83D DE00: two units, four bytes 3D D8 00 DE.
  const char16_t pair[] = u"x\U0001F600y";
  const std::uint16_t upair[] = {0x0078, 0xD83D, 0xDE00, 0x0079};
  SND_CHECK_EQ(wl::HashEndpointId(pair), RefFnv(upair, 4));
  // A lone surrogate and 0xFFFF are not "characters" but are code units: hashed, not skipped.
  const char16_t odd[] = {0xDC00, 0xFFFF, 0xFFFE, 0xD800, 0};
  const std::uint16_t uodd[] = {0xDC00, 0xFFFF, 0xFFFE, 0xD800};
  SND_CHECK_EQ(wl::HashEndpointId(odd), RefFnv(uodd, 4));
  const char16_t ff[] = {0xFFFF, 0};
  SND_CHECK_NE(wl::HashEndpointId(ff), wl::HashEndpointId(u""));
  // 0x0000 ends the id: what follows is not read.
  const char16_t cut[] = {u'A', u'B', 0, u'C', u'D', 0};
  SND_CHECK_EQ(wl::HashEndpointId(cut), wl::HashEndpointId(u"AB"));
  const std::uint16_t uab[] = {0x41, 0x42};
  SND_CHECK_EQ(wl::HashEndpointId(cut), RefFnv(uab, 2));
}

SND_TEST(IndepOsGlueHash, LoopIsBoundedAndReadsNothingPastTheBound) {
  // [wp03] "bounded loop". The bound the header declares is kMaxEndpointIdUnits. A buffer of exactly
  // that many units without a terminator is read to its end and not one unit further (the heap
  // allocation has no slack: the address sanitizer reports a read past it).
  constexpr std::size_t n = wl::kMaxEndpointIdUnits;
  SND_CHECK(n >= 64u);  // an endpoint id ("{0.0.0.00000000}.{guid}") is 55 units
  std::unique_ptr<char16_t[]> buf(new char16_t[n]);
  std::unique_ptr<std::uint16_t[]> ref(new std::uint16_t[n]);
  for (std::size_t i = 0; i < n; ++i) {
    buf[i] = static_cast<char16_t>(0x0030u + (i % 40u));
    ref[i] = static_cast<std::uint16_t>(buf[i]);
  }
  SND_CHECK_EQ(wl::HashEndpointId(static_cast<const char16_t*>(buf.get())), RefFnv(ref.get(), n));
  // A longer id hashes like its first n units (the units past the bound are never looked at).
  std::unique_ptr<char16_t[]> longer(new char16_t[n + 9u]);
  for (std::size_t i = 0; i < n + 9u; ++i) longer[i] = static_cast<char16_t>(0x0030u + (i % 40u));
  longer[n + 8u] = 0;
  SND_CHECK_EQ(wl::HashEndpointId(static_cast<const char16_t*>(longer.get())), RefFnv(ref.get(), n));
  // n - 1 units and a terminator: all n - 1 are hashed.
  buf[n - 1u] = 0;
  SND_CHECK_EQ(wl::HashEndpointId(static_cast<const char16_t*>(buf.get())), RefFnv(ref.get(), n - 1u));
}

SND_TEST(IndepOsGlueHash, RandomIdsMatchTheReferenceAndNeverGiveZero) {
  // 0 means "no endpoint", so no real id may hash to it (header comment); random ids follow [fnv].
  Rng rng(7);
  for (int round = 0; round < 4000; ++round) {
    const std::size_t len = 1u + rng.Below(80);
    std::unique_ptr<char16_t[]> id(new char16_t[len + 1u]);
    std::unique_ptr<std::uint16_t[]> ref(new std::uint16_t[len]);
    for (std::size_t i = 0; i < len; ++i) {
      std::uint16_t v = static_cast<std::uint16_t>(rng.Next());
      if (v == 0) v = 1;
      id[i] = static_cast<char16_t>(v);
      ref[i] = v;
    }
    id[len] = 0;
    const std::uint64_t h = wl::HashEndpointId(static_cast<const char16_t*>(id.get()));
    SND_CHECK_NE(h, 0ull);
    const std::uint64_t r = RefFnv(ref.get(), len);
    SND_CHECK_EQ(h, r == 0u ? 1ull : r);
  }
}

// ---- the property-key filter ([wp03] Property-change listener (a)) -------------------------

SND_TEST(IndepOsGluePropertyKey, ConstantsAreTheBriefsKeys) {
  SND_CHECK(SameBytes(wl::kFmtidAudioEndpoint, kEndpointFmtid));
  SND_CHECK(SameBytes(wl::kFmtidDevice, kDeviceFmtid));
  SND_CHECK_EQ(wl::kPidEndpointFormFactor, 0u);
  SND_CHECK_EQ(wl::kPidEndpointPhysicalSpeakers, 3u);
  SND_CHECK_EQ(wl::kPidEndpointJackSubType, 8u);
  SND_CHECK_EQ(wl::kPidDeviceFriendlyName, 14u);    // PKEY_Device_FriendlyName
  SND_CHECK_EQ(wl::kPidDeviceEnumeratorName, 24u);  // [wp03] PKEY_Device_EnumeratorName, pid 24
  SND_CHECK(wl::SameGuid(kEndpointFmtid, wl::kFmtidAudioEndpoint));
  SND_CHECK(!wl::SameGuid(kEndpointFmtid, kDeviceFmtid));
}

SND_TEST(IndepOsGluePropertyKey, ExactlyTheListedKeysPass) {
  // [wp03]: "key.fmtid equals the AudioEndpoint fmtid and key.pid is 0, 3 or 8, or key equals the
  // friendly-name key".
  for (std::uint32_t pid = 0; pid < 64u; ++pid) {
    const bool endpointExpected = pid == 0u || pid == 3u || pid == 8u;
    SND_CHECK_MSG(wl::PropertyKeyConcernsEndpointInfo(kEndpointFmtid, pid) == endpointExpected, "endpoint pid %u",
                  static_cast<unsigned>(pid));
    SND_CHECK_MSG(wl::PropertyKeyConcernsEndpointInfo(kDeviceFmtid, pid) == (pid == 14u), "device pid %u",
                  static_cast<unsigned>(pid));
    SND_CHECK_MSG(!wl::PropertyKeyConcernsEndpointInfo(kEngineFmtid, pid), "engine pid %u",
                  static_cast<unsigned>(pid));
  }
  // The neighbours the brief names explicitly.
  for (std::uint32_t pid : {1u, 2u, 4u, 9u}) SND_CHECK(!wl::PropertyKeyConcernsEndpointInfo(kEndpointFmtid, pid));
  SND_CHECK(!wl::PropertyKeyConcernsEndpointInfo(kEndpointFmtid, 0xFFFFFFFFu));
  SND_CHECK(!wl::PropertyKeyConcernsEndpointInfo(kDeviceFmtid, 0xFFFFFFFFu));
  // A fmtid differing from the endpoint one in any single field or byte, with pid 0: not a match.
  for (int field = 0; field < 11; ++field) {
    wl::PlainGuid g = kEndpointFmtid;
    if (field == 0) g.data1 ^= 1u;
    if (field == 1) g.data2 = static_cast<std::uint16_t>(g.data2 ^ 0x8000u);
    if (field == 2) g.data3 = static_cast<std::uint16_t>(g.data3 ^ 1u);
    if (field >= 3) g.data4[field - 3] = static_cast<std::uint8_t>(g.data4[field - 3] ^ 0x01u);
    SND_CHECK_MSG(!wl::PropertyKeyConcernsEndpointInfo(g, 0u), "field %d", field);
    wl::PlainGuid d = kDeviceFmtid;
    if (field == 0) d.data1 ^= 0x80000000u;
    if (field >= 3) d.data4[field - 3] = static_cast<std::uint8_t>(d.data4[field - 3] ^ 0x80u);
    if (field == 0 || field >= 3) SND_CHECK_MSG(!wl::PropertyKeyConcernsEndpointInfo(d, 14u), "dev field %d", field);
  }
  const wl::PlainGuid zero = {0u, 0u, 0u, {0, 0, 0, 0, 0, 0, 0, 0}};
  SND_CHECK(!wl::PropertyKeyConcernsEndpointInfo(zero, 0u));
}

SND_TEST(IndepOsGluePropertyKey, AnotherEndpointNeverSignals) {
  const char16_t open[] = u"{0.0.0.00000000}.{11111111-2222-3333-4444-555555555555}";
  const char16_t other[] = u"{0.0.0.00000000}.{11111111-2222-3333-4444-555555555556}";
  const char16_t capture[] = u"{0.0.1.00000000}.{11111111-2222-3333-4444-555555555555}";
  const std::uint64_t openHash = wl::HashEndpointId(open);
  for (std::uint32_t pid : {0u, 3u, 8u}) {
    SND_CHECK(Signals(kEndpointFmtid, pid, open, openHash));
    SND_CHECK(!Signals(kEndpointFmtid, pid, other, openHash));
    SND_CHECK(!Signals(kEndpointFmtid, pid, capture, openHash));
    SND_CHECK(!Signals(kEndpointFmtid, pid, nullptr, openHash));
    SND_CHECK(!Signals(kEndpointFmtid, pid, u"", openHash));
  }
  SND_CHECK(Signals(kDeviceFmtid, 14u, open, openHash));
  SND_CHECK(!Signals(kDeviceFmtid, 14u, other, openHash));
  // Right endpoint, wrong key.
  SND_CHECK(!Signals(kEndpointFmtid, 1u, open, openHash));
  SND_CHECK(!Signals(kDeviceFmtid, 24u, open, openHash));
  // No endpoint open yet (hash 0 = "no endpoint"): nothing signals, not even a null id.
  SND_CHECK(!wl::PropertyChangeIsForEndpoint(0u, 0u));
  SND_CHECK(!Signals(kEndpointFmtid, 0u, nullptr, 0u));
  SND_CHECK(!Signals(kEndpointFmtid, 0u, open, 0u));
  SND_CHECK(wl::PropertyChangeIsForEndpoint(openHash, openHash));
  SND_CHECK(!wl::PropertyChangeIsForEndpoint(openHash, openHash ^ 1u));
}

// ---- the rate limit ([wp03] MaybeRefreshEndpoint) -----------------------------------------

SND_TEST(IndepOsGlueRefresh, BoundaryOfTheInterval) {
  SND_CHECK_EQ(wl::kEndpointRefreshIntervalNs, kInterval);
  const std::uint64_t last = 1000ull * kMs;
  // `if (t0 - lastRefreshNs_ < 250000000ull) return;` -> 250 ms exactly reads, 1 ns less does not.
  wl::EndpointRefreshStep s = wl::DecideEndpointRefresh(true, true, false, last + kInterval - 1u, last);
  SND_CHECK(!s.read);
  SND_CHECK(s.pendingAfter);
  s = wl::DecideEndpointRefresh(true, true, false, last + kInterval, last);
  SND_CHECK(s.read);
  SND_CHECK(!s.pendingAfter);
  // Nothing pending: nothing read, nothing becomes pending.
  s = wl::DecideEndpointRefresh(false, true, false, last + 10u * kInterval, last);
  SND_CHECK(!s.read);
  SND_CHECK(!s.pendingAfter);
  // Lost or no device: nothing read, the pending flag stays ([wp03] "stays pending while lost").
  for (int c = 0; c < 3; ++c) {
    const bool have = c == 2;  // (no device), (no device, lost flag), (device, lost)
    const bool lost = c != 0;
    s = wl::DecideEndpointRefresh(true, have, lost, last + 10u * kInterval, last);
    SND_CHECK(!s.read);
    SND_CHECK(s.pendingAfter);
  }
  // A clock that went backwards must not hold a change back for good (header comment).
  s = wl::DecideEndpointRefresh(true, true, false, last - 1u, last);
  SND_CHECK(s.read);
}

SND_TEST(IndepOsGlueRefresh, WaitIsTheRoundedUpRemainderAndOnlyWithoutAStream) {
  const std::uint64_t last = 5000ull * kMs;
  SND_CHECK_EQ(wl::kNoEndpointWait, 0xFFFFFFFFu);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, false, last + 1u, last), 250u);  // 249.999999 ms
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, false, last + kMs, last), 249u);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, false, last + kMs + 1u, last), 249u);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, false, last + kInterval - 1u, last), 1u);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, false, last + kInterval, last), 0u);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, false, last + 9u * kInterval, last), 0u);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, false, last - 5u, last), 0u);
  // No wake-up: nothing pending, no device, lost, or a running stream (its next refill retries).
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(false, true, false, false, last + 1u, last), wl::kNoEndpointWait);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, false, false, false, last + 1u, last), wl::kNoEndpointWait);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, true, false, last + 1u, last), wl::kNoEndpointWait);
  SND_CHECK_EQ(wl::EndpointRefreshWaitMs(true, true, false, true, last + 1u, last), wl::kNoEndpointWait);
}

// A simulated device thread: notifications, render wake-ups, timed wake-ups without a stream, loss,
// re-open, close. The model of the glue is the brief's code: notify branch -> pending = true (only for
// a signalling key); MaybeRefreshEndpoint -> DecideEndpointRefresh; Reopen -> pending = false.
SND_TEST(IndepOsGlueRefresh, RandomSequencesNeverLoseAChangeAndNeverReadTwiceIn250ms) {
  const char16_t openId[] = u"{0.0.0.00000000}.{aaaaaaaa-0000-0000-0000-000000000001}";
  const char16_t otherId[] = u"{0.0.0.00000000}.{aaaaaaaa-0000-0000-0000-000000000002}";
  const std::uint64_t openHash = wl::HashEndpointId(openId);
  std::uint64_t totalReads = 0, totalTimed = 0, totalHeld = 0;
  for (std::uint64_t seq = 0; seq < 3000u; ++seq) {
    Rng rng(seq + 11u);
    std::uint64_t now = (1u + rng.Below(100000)) * kMs;  // a monotonic clock that started long ago
    std::uint64_t last = 0;                               // no re-read yet
    std::uint64_t prevRead = 0;
    bool havePrevRead = false;
    bool pending = false, have = true, lost = false, running = rng.Below(2) == 0u;
    std::uint64_t changeSince = 0;  // time of the oldest change not yet read (valid while pending)
    const int steps = 200 + static_cast<int>(rng.Below(400));
    for (int step = 0; step < steps; ++step) {
      const std::uint32_t ev = rng.Below(100);
      bool decide = false;
      if (ev < 30u) {  // a notification (right or wrong endpoint, right or wrong key)
        const std::uint32_t pid = rng.Below(10);
        const bool right = rng.Below(4) != 0u;
        const bool sig = Signals(kEndpointFmtid, pid, right ? openId : otherId, have ? openHash : 0u);
        SND_CHECK_EQ(sig, have && right && (pid == 0u || pid == 3u || pid == 8u));
        if (sig) {
          if (!pending) changeSince = now;
          pending = true;
          ++totalHeld;
        }
        decide = !running;  // notify branch: "if (!streamRunning_) MaybeRefreshEndpoint();"
      } else if (ev < 70u) {  // time passes; a running stream refills (period 1..20 ms)
        now += (1u + rng.Below(20)) * kMs + rng.Below(1000);
        decide = running;
      } else if (ev < 80u) {  // no stream: the timed wake-up the device thread would arm
        const std::uint32_t w = wl::EndpointRefreshWaitMs(pending, have, lost, running, now, last);
        if (w != wl::kNoEndpointWait) {
          SND_CHECK(!running && pending && have && !lost);
          now += static_cast<std::uint64_t>(w) * kMs;
          const wl::EndpointRefreshStep s = wl::DecideEndpointRefresh(pending, have, lost, now, last);
          SND_CHECK_MSG(s.read, "timed wake-up after %u ms did not read", static_cast<unsigned>(w));
          if (w > 0u) {  // one millisecond earlier would have been too early
            const wl::EndpointRefreshStep e = wl::DecideEndpointRefresh(pending, have, lost, now - kMs, last);
            SND_CHECK(!e.read);
          }
          ++totalTimed;
          decide = true;
        }
      } else if (ev < 86u) {
        running = !running;
      } else if (ev < 91u) {
        if (have) lost = true;  // device invalidated: LOST posted, re-open pending
      } else if (ev < 96u) {    // re-open succeeded: everything re-read, pending cleared
        have = true;
        lost = false;
        pending = false;
      } else {
        have = false;  // closed
        lost = false;
      }
      if (!decide) continue;
      const bool wasPending = pending;
      const wl::EndpointRefreshStep s = wl::DecideEndpointRefresh(pending, have, lost, now, last);
      const bool expectRead = pending && have && !lost && (now < last || now - last >= kInterval);
      SND_CHECK_EQ(s.read, expectRead);
      if (s.read) {
        SND_CHECK(!s.pendingAfter);
        if (havePrevRead) SND_CHECK_MSG(now - prevRead >= kInterval, "two reads %llu ns apart",
                                        static_cast<unsigned long long>(now - prevRead));
        prevRead = now;
        havePrevRead = true;
        last = now;
        ++totalReads;
      } else {
        SND_CHECK_EQ(s.pendingAfter, wasPending);  // never dropped, never invented
      }
      pending = s.pendingAfter;
      // Liveness on a running stream: a change is read no later than 250 ms after the later of the
      // change and the previous read, plus one refill (at most 20 ms here).
      if (pending && have && !lost && running) {
        const std::uint64_t from = changeSince > last ? changeSince : last;
        SND_CHECK(now - from < kInterval + 21u * kMs || now < from);
      }
    }
  }
  SND_CHECK(totalReads > 1000u);
  SND_CHECK(totalTimed > 100u);
  SND_CHECK(totalHeld > 1000u);
}

// ---- property-only re-read ([wp03] "must reset only the property-store fields") -------------

SND_TEST(IndepOsGlueRefresh, PropertyOnlyReReadResetsTheStoreFieldsAndKeepsTheTopology) {
  WindowsEndpointRaw raw;
  raw.formFactor = 1u;
  raw.physicalSpeakers = 0x3Fu;
  raw.jack = WinJack::Speaker;
  raw.bus = WinBus::HdAudio;
  raw.genLocation = 1u;
  raw.portConnection = 1u;
  raw.connectionType = 5u;
  std::memcpy(raw.name, "Speakers", 9);
  wl::ResetPropertyStoreFields(&raw);
  const WindowsEndpointRaw fresh;
  SND_CHECK_EQ(raw.formFactor, fresh.formFactor);
  SND_CHECK_EQ(raw.physicalSpeakers, fresh.physicalSpeakers);
  SND_CHECK(raw.jack == fresh.jack);
  SND_CHECK_EQ(raw.name[0], '\0');
  // Topology (KSJACK) facts of the last open are kept.
  SND_CHECK_EQ(raw.genLocation, 1u);
  SND_CHECK_EQ(raw.portConnection, 1u);
  SND_CHECK_EQ(raw.connectionType, 5u);
  // The bus: kept unless the enumerator property was read again.
  SND_CHECK(raw.bus == WinBus::HdAudio);
  SND_CHECK(wl::ChooseBus(false, WinBus::Unknown, WinBus::HdAudio) == WinBus::HdAudio);
  SND_CHECK(wl::ChooseBus(false, WinBus::Usb, WinBus::Bluetooth) == WinBus::Bluetooth);
  SND_CHECK(wl::ChooseBus(true, WinBus::Usb, WinBus::HdAudio) == WinBus::Usb);
  SND_CHECK(wl::ChooseBus(true, WinBus::Bluetooth, WinBus::Unknown) == WinBus::Bluetooth);
}

SND_TEST(IndepOsGlueRefresh, KsJackValuesOutsideAByteAreAbsentNotCut) {
  for (long long v = 0; v <= 254; ++v) SND_CHECK_EQ(wl::KsJackEnumToByte(v), static_cast<std::uint8_t>(v));
  SND_CHECK_EQ(wl::KsJackEnumToByte(255), 0xFFu);
  SND_CHECK_EQ(wl::KsJackEnumToByte(256), 0xFFu);  // would be cut to 0 = ePortConnJack
  SND_CHECK_EQ(wl::KsJackEnumToByte(257), 0xFFu);  // would be cut to 1 = eGenLocInternal
  SND_CHECK_EQ(wl::KsJackEnumToByte(-1), 0xFFu);
  SND_CHECK_EQ(wl::KsJackEnumToByte(0x100000001ll), 0xFFu);
  SND_CHECK_EQ(wl::KsJackEnumToByte(-0x7FFFFFFFFFFFFFFFll - 1), 0xFFu);
}

// ---- macOS: channel bitmap -> labels ([wp03] "..._UseChannelBitmap") ------------------------

// The table the glue must use: bit i -> the WAVE position i, i.e. AudioChannelLabel i + 1 ([wp02]
// label list: 1 Left .. 18 TopBackRight in WAVE order).
constexpr std::uint32_t kWaveLabels[al::kChannelBitmapBits] = {1,  2,  3,  4,  5,  6,  7,  8,  9,
                                                               10, 11, 12, 13, 14, 15, 16, 17, 18};
// Sentinels to see which entry was taken.
constexpr std::uint32_t kSentinels[al::kChannelBitmapBits] = {
    1001, 1002, 1003, 1004, 1005, 1006, 1007, 1008, 1009, 1010, 1011, 1012, 1013, 1014, 1015, 1016, 1017, 1018};

SND_TEST(IndepOsGlueBitmap, EveryBitAloneAndCombinationsInBitOrder) {
  SND_CHECK_EQ(al::kChannelBitmapBits, 18u);
  for (std::uint32_t i = 0; i < 18u; ++i) {
    std::uint32_t out[kMaxLayoutLabels] = {};
    SND_CHECK_EQ(al::LabelsFromChannelBitmap(1u << i, kSentinels, out), 1u);
    SND_CHECK_EQ(out[0], 1001u + i);
  }
  std::uint32_t out[kMaxLayoutLabels] = {};
  SND_CHECK_EQ(al::LabelsFromChannelBitmap(0u, kSentinels, out), 0u);
  // 5.1 in WAVE order: bits 0..5.
  SND_CHECK_EQ(al::LabelsFromChannelBitmap(0x3Fu, kSentinels, out), 6u);
  for (std::uint32_t i = 0; i < 6u; ++i) SND_CHECK_EQ(out[i], 1001u + i);
  // Scattered bits come out in bit order, not in table order.
  SND_CHECK_EQ(al::LabelsFromChannelBitmap((1u << 17) | (1u << 9) | 1u, kSentinels, out), 3u);
  SND_CHECK_EQ(out[0], 1001u);
  SND_CHECK_EQ(out[1], 1010u);
  SND_CHECK_EQ(out[2], 1018u);
  // Exactly kMaxLayoutLabels bits: all kept.
  SND_CHECK_EQ(al::LabelsFromChannelBitmap(0xFFFFu, kSentinels, out), 16u);
  for (std::uint32_t i = 0; i < 16u; ++i) SND_CHECK_EQ(out[i], 1001u + i);
  SND_CHECK_EQ(al::LabelsFromChannelBitmap(0x3FFFCu, kSentinels, out), 16u);
  for (std::uint32_t i = 0; i < 16u; ++i) SND_CHECK_EQ(out[i], 1003u + i);
}

SND_TEST(IndepOsGlueBitmap, AllBitsMoreThanTheLimitOrUnnamedBitsGiveNothing) {
  std::uint32_t out[kMaxLayoutLabels] = {};
  // All 18 bits = 18 labels > kMaxLayoutLabels: not every position can be kept -> 0.
  SND_CHECK_EQ(al::LabelsFromChannelBitmap(0x3FFFFu, kSentinels, out), 0u);
  SND_CHECK_EQ(al::LabelsFromChannelBitmap(0x1FFFFu, kSentinels, out), 0u);  // 17
  // Any bit above 17 -> 0, alone or with named bits.
  for (std::uint32_t i = 18; i < 32u; ++i) {
    SND_CHECK_EQ(al::LabelsFromChannelBitmap(1u << i, kSentinels, out), 0u);
    SND_CHECK_EQ(al::LabelsFromChannelBitmap((1u << i) | 0x3u, kSentinels, out), 0u);
  }
  SND_CHECK_EQ(al::LabelsFromChannelBitmap(0xFFFFFFFFu, kSentinels, out), 0u);
}

SND_TEST(IndepOsGlueBitmap, LayoutDescriptionCountIsBoundedByTheDataAndTheLimit) {
  // AudioChannelLayout: three UInt32 (tag, bitmap, count) = 12 bytes before mChannelDescriptions;
  // AudioChannelDescription: label, flags, 3 floats = 20 bytes. Buffer of [wp03]: 512 bytes.
  constexpr std::size_t hdr = 12, ent = 20;
  SND_CHECK_EQ(al::LayoutLabelCount(hdr + 2u * ent, hdr, ent, 2u), 2u);
  SND_CHECK_EQ(al::LayoutLabelCount(512u, hdr, ent, 6u), 6u);
  SND_CHECK_EQ(al::LayoutLabelCount(512u, hdr, ent, 16u), 16u);
  SND_CHECK_EQ(al::LayoutLabelCount(512u, hdr, ent, 17u), 0u);  // more than kMaxLayoutLabels
  SND_CHECK_EQ(al::LayoutLabelCount(hdr + 2u * ent - 1u, hdr, ent, 2u), 0u);  // short data
  SND_CHECK_EQ(al::LayoutLabelCount(hdr - 1u, hdr, ent, 1u), 0u);            // not even the header
  SND_CHECK_EQ(al::LayoutLabelCount(0u, hdr, ent, 0u), 0u);
  SND_CHECK_EQ(al::LayoutLabelCount(512u, hdr, ent, 0u), 0u);
  SND_CHECK_EQ(al::LayoutLabelCount(512u, hdr, ent, 0xFFFFFFFFu), 0u);  // no overflow of count * 20
  SND_CHECK_EQ(al::LayoutLabelCount(static_cast<std::size_t>(-1), hdr, ent, 0x80000000u), 0u);
  // Extra data after the descriptions is fine.
  SND_CHECK_EQ(al::LayoutLabelCount(hdr + 4u * ent + 7u, hdr, ent, 4u), 4u);
}

// ---- iOS: ports and the route decision ([wp03] Design iOS, Route change) --------------------

SND_TEST(IndepOsGlueIos, PortAndLabelCounts) {
  SND_CHECK_EQ(al::kIosFilledPorts, 4u);
  for (std::uint64_t n = 0; n <= 4u; ++n) {
    SND_CHECK_EQ(al::IosPortCount(n), static_cast<std::uint32_t>(n));
    SND_CHECK_EQ(al::IosPortsToFill(n), static_cast<std::uint32_t>(n));
  }
  // More than four outputs: never more than four filled; the count must stay above four so that the
  // mapping cannot treat a five-output route as a fully checked one (WP-02 header: "> 4: only the
  // first 4 are filled"; see the report for the brief's "capped at 4").
  for (std::uint64_t n : {5ull, 6ull, 100ull, 0xFFFFFFFFull, 0x100000000ull, 0xFFFFFFFFFFFFFFFFull}) {
    SND_CHECK_EQ(al::IosPortsToFill(n), 4u);
    SND_CHECK(al::IosPortCount(n) > 4u);
  }
  for (std::uint64_t c = 0; c <= kMaxLayoutLabels; ++c) SND_CHECK_EQ(al::IosLabelCount(c), static_cast<std::uint8_t>(c));
  for (std::uint64_t c : {17ull, 18ull, 255ull, 256ull, 0x100000010ull}) SND_CHECK_EQ(al::IosLabelCount(c), 0u);
}

SND_TEST(IndepOsGlueIos, RouteDecisionKeepsStreamPolicyAndAddsThePortChange) {
  // [wp03]: "RouteChangeEvent(reason, differs) is unchanged, a port change with an unchanged format
  // now yields CHANGED, and a LOST route keeps the last published device".
  for (std::uint32_t reason = 0; reason < 12u; ++reason) {
    SND_CHECK_EQ(al::IosRouteChangeIsLost(reason), reason == 7u);
    for (int m = 0; m < 4; ++m) {
      const bool refresh = (m & 1) != 0, format = (m & 2) != 0;
      SND_CHECK_EQ(al::IosRouteChangeEvent(reason, refresh, format), RouteChangeEvent(reason, refresh || format));
    }
  }
  // The cases spelled out.
  SND_CHECK_EQ(al::IosRouteChangeEvent(3u, true, false), SND_DEVICE_EVENT_CHANGED);   // CategoryChange, new port
  SND_CHECK_EQ(al::IosRouteChangeEvent(0u, true, false), SND_DEVICE_EVENT_CHANGED);   // Unknown, new port
  SND_CHECK_EQ(al::IosRouteChangeEvent(6u, true, false), SND_DEVICE_EVENT_CHANGED);   // WakeFromSleep
  SND_CHECK_EQ(al::IosRouteChangeEvent(3u, false, false), 0u);                        // nothing changed
  SND_CHECK_EQ(al::IosRouteChangeEvent(7u, false, false), SND_DEVICE_EVENT_LOST);
  SND_CHECK_EQ(al::IosRouteChangeEvent(7u, true, true), SND_DEVICE_EVENT_LOST);
  SND_CHECK_EQ(al::IosRouteChangeEvent(2u, false, false), SND_DEVICE_EVENT_CHANGED);  // unplugged
  // stream_policy itself (stream_policy_test.cpp is not edited; its semantics as the header says).
  SND_CHECK_EQ(RouteChangeEvent(1u, false), SND_DEVICE_EVENT_CHANGED);
  SND_CHECK_EQ(RouteChangeEvent(7u, true), SND_DEVICE_EVENT_LOST);
  SND_CHECK_EQ(RouteChangeEvent(3u, false), 0u);
}

SND_TEST(IndepOsGlueIos, RouteRefreshChangedIsPublishOrLatency) {
  // [wp03] "returns published || latencyChanged".
  SND_CHECK(!al::RouteRefreshChanged(false, 256u, 256u, 0.005, 0.005));
  SND_CHECK(al::RouteRefreshChanged(true, 256u, 256u, 0.005, 0.005));
  SND_CHECK(al::RouteRefreshChanged(false, 256u, 512u, 0.005, 0.005));
  SND_CHECK(al::RouteRefreshChanged(false, 256u, 256u, 0.005, 0.010));
  SND_CHECK(al::RouteRefreshChanged(true, 0u, 512u, 0.0, 0.2));
}

// ---- end to end through WP-02's mapping: the hardware checklist of [wp03] -------------------

struct Expect {
  std::uint32_t kind, transport, layout;
};
void CheckInfo(const DeviceInfo& d, Expect e, const char* what) {
  SND_CHECK_MSG(d.kind == e.kind, "%s: kind %u", what, static_cast<unsigned>(d.kind));
  SND_CHECK_MSG(d.transport == e.transport, "%s: transport %u", what, static_cast<unsigned>(d.transport));
  SND_CHECK_MSG(LayoutOf(d) == e.layout, "%s: layout %u", what, static_cast<unsigned>(LayoutOf(d)));
}

// The raw struct the Windows glue is specified to produce: strings through the WP-02 parsers, KSJACK
// enums through KsJackEnumToByte.
WindowsEndpointRaw Win(std::uint32_t ff, std::uint32_t speakers, std::string_view jackGuid, std::string_view enumerator,
                       long long genLoc, long long portConn, long long connType) {
  WindowsEndpointRaw r;
  r.formFactor = ff;
  r.physicalSpeakers = speakers;
  r.jack = JackFromGuidString(jackGuid);
  r.bus = BusFromEnumerator(enumerator);
  r.genLocation = wl::KsJackEnumToByte(genLoc);
  r.portConnection = wl::KsJackEnumToByte(portConn);
  r.connectionType = wl::KsJackEnumToByte(connType);
  return r;
}

constexpr std::string_view kJackSpeaker = "{DFF21CE1-F70F-11D0-B917-00A0C9223196}";
constexpr std::string_view kJackHeadphones = "{DFF21CE2-F70F-11D0-B917-00A0C9223196}";
constexpr std::string_view kJackHeadset = "{DFF21DE2-F70F-11D0-B917-00A0C9223196}";
constexpr std::string_view kJackSpdif = "{DFF21FE5-F70F-11D0-B917-00A0C9223196}";
constexpr std::string_view kJackHdmi = "{D1B9CC2A-F519-417F-91C9-55FA65481001}";
constexpr long long kAbsent = 255;  // a KSJACK value the glue could not read

SND_TEST(IndepOsGlueEndToEnd, WindowsChecklist) {
  // Laptop speakers: Speakers form factor, internal / integrated jack -> BUILTIN_SPEAKER (row 9).
  CheckInfo(MapWindowsEndpoint(Win(1u, 0x3u, kJackSpeaker, "HDAUDIO", 1, 1, 0)),
            {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO}, "laptop");
  // Same endpoint without the KSJACK description: SPEAKERS, transport not said (row 10, T*).
  CheckInfo(MapWindowsEndpoint(Win(1u, 0x3u, kJackSpeaker, "HDAUDIO", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_UNKNOWN, SND_SPEAKER_LAYOUT_STEREO}, "laptop-nojack");
  // 3.5 mm headphones: Headphones form factor, port connection jack (0) -> ANALOG (row 7).
  CheckInfo(MapWindowsEndpoint(Win(3u, 0x3u, kJackHeadphones, "HDAUDIO", 2, 0, 1)),
            {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO}, "3.5mm");
  // USB headset: Headset form factor on the USB bus (row 8).
  CheckInfo(MapWindowsEndpoint(Win(5u, 0x3u, kJackHeadset, "USB", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO}, "usb-headset");
  // USB interface whose form Windows does not report (UnknownFormFactor, no jack): EXTERNAL_DAC.
  CheckInfo(MapWindowsEndpoint(Win(10u, 0u, "", "USB", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_UNKNOWN}, "usb-dac");
  // Bus read through the topology fallback (a device path instead of the enumerator name).
  CheckInfo(MapWindowsEndpoint(Win(5u, 0x3u, "", "{2}.\\\\?\\usb#vid_046d&pid_0a8f&mi_00#7&1234&0&0000#{x}", kAbsent,
                                   kAbsent, kAbsent)),
            {SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO}, "usb-headset-path");
  // HDMI TV: DigitalAudioDisplayDevice; transport HDMI only when the jack says HDMI (row 5).
  CheckInfo(MapWindowsEndpoint(Win(9u, 0x3u, kJackHdmi, "HDAUDIO", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO}, "hdmi");
  CheckInfo(MapWindowsEndpoint(Win(9u, 0u, "", "HDAUDIO", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_UNKNOWN, SND_SPEAKER_LAYOUT_UNKNOWN}, "hdmi-nojack");
  // S/PDIF (row 6).
  CheckInfo(MapWindowsEndpoint(Win(8u, 0x3u, kJackSpdif, "HDAUDIO", kAbsent, kAbsent, 5)),
            {SND_DEVICE_KIND_SPDIF, SND_DEVICE_TRANSPORT_SPDIF, SND_SPEAKER_LAYOUT_STEREO}, "spdif");
  // Bluetooth A2DP headphones and the hands-free headset (rows 1, 2), a Bluetooth speaker (row 3).
  CheckInfo(MapWindowsEndpoint(Win(3u, 0x3u, "", "BTHENUM", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_STEREO}, "a2dp");
  CheckInfo(MapWindowsEndpoint(Win(5u, 0x4u, "", "BTHHFENUM", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_MONO}, "hfp");
  CheckInfo(MapWindowsEndpoint(Win(1u, 0x3u, "", "BTHENUM", kAbsent, kAbsent, kAbsent)),
            {SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_STEREO}, "bt-spk");
  // Bluetooth bus seen only through a topology device path.
  CheckInfo(MapWindowsEndpoint(Win(3u, 0x3u, "", "{2}.\\\\?\\bthenum#{0000110b-0000-1000-8000-00805f9b34fb}", kAbsent,
                                   kAbsent, kAbsent)),
            {SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_STEREO},
            "a2dp-path");
  // A 5.1-configured endpoint: PhysicalSpeakers = KSAUDIO_SPEAKER_5POINT1 (0x3F) [ks].
  CheckInfo(MapWindowsEndpoint(Win(1u, 0x3Fu, kJackSpeaker, "HDAUDIO", 3, 0, 1)),
            {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_SURROUND_5}, "5.1");
}

SND_TEST(IndepOsGlueEndToEnd, WindowsFailedReadsNeverBecomeAGuessedKind) {
  // Every property read failed (the glue leaves the defaults): UNKNOWN, mask 0, whatever topology says.
  const WindowsEndpointRaw none;
  CheckInfo(MapWindowsEndpoint(none), {0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN}, "all-absent");
  CheckInfo(MapWindowsEndpoint(Win(0xFFFFFFFFu, 0u, "", "", 1, 1, 0)), {0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
            "absent-with-internal-jack");
  CheckInfo(MapWindowsEndpoint(Win(0xFFFFFFFFu, 0u, "", "HDAUDIO", 1, 1, 0)), {0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
            "absent-hdaudio");
  // A property-only re-read on a laptop endpoint whose property reads now fail: the kept topology and
  // bus do not make up a kind.
  WindowsEndpointRaw r = Win(1u, 0x3u, kJackSpeaker, "HDAUDIO", 1, 1, 0);
  SND_CHECK_EQ(MapWindowsEndpoint(r).kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  wl::ResetPropertyStoreFields(&r);
  CheckInfo(MapWindowsEndpoint(r), {0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN}, "reread-failed");
  // ... and when the form factor is read again, the kept KSJACK facts give the open's answer back.
  r.formFactor = 1u;
  SND_CHECK_EQ(MapWindowsEndpoint(r).kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  // "Configure speakers" switched the endpoint to 5.1 while it stays open: a different info.
  r.physicalSpeakers = 0x3Fu;
  const DeviceInfo after = MapWindowsEndpoint(r);
  SND_CHECK_EQ(LayoutOf(after), SND_SPEAKER_LAYOUT_SURROUND_5);
  r.physicalSpeakers = 0x3u;
  SND_CHECK(!SameDeviceInfo(after, MapWindowsEndpoint(r)));
  // The same property values read twice give the same info (no CHANGED storm while a property flaps
  // back to its value: PublishDeviceInfo returns false for identical info).
  SND_CHECK(SameDeviceInfo(MapWindowsEndpoint(r), MapWindowsEndpoint(r)));
  // A KSJACK value outside a byte does not turn into "internal" / "jack".
  CheckInfo(MapWindowsEndpoint(Win(1u, 0x3u, "", "HDAUDIO", 257, 256, 0)),
            {SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_UNKNOWN, SND_SPEAKER_LAYOUT_STEREO}, "jack-wrap");
}

MacEndpointRaw Mac(std::uint32_t transport, std::uint32_t dataSource, std::uint32_t bitmap) {
  MacEndpointRaw r;
  r.transport = transport;
  r.dataSource = dataSource;
  r.labelCount = al::LabelsFromChannelBitmap(bitmap, kWaveLabels, r.labels);
  return r;
}

SND_TEST(IndepOsGlueEndToEnd, MacChecklist) {
  const std::uint32_t bltn = FourCC('b', 'l', 't', 'n'), ispk = FourCC('i', 's', 'p', 'k'),
                      hdpn = FourCC('h', 'd', 'p', 'n');
  // Intel Mac built-in speakers / headphone jack (data source) [wp02], [st5] (hdpn: BUILTIN).
  CheckInfo(MapMacEndpoint(Mac(bltn, ispk, 0x3u)),
            {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO}, "bltn-ispk");
  CheckInfo(MapMacEndpoint(Mac(bltn, hdpn, 0x3u)),
            {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO}, "bltn-hdpn");
  // Built-in device without a data source (Apple silicon, unverified): UNKNOWN with transport BUILTIN.
  CheckInfo(MapMacEndpoint(Mac(bltn, 0u, 0x3u)), {0u, SND_DEVICE_TRANSPORT_BUILTIN, SND_SPEAKER_LAYOUT_STEREO},
            "bltn-none");
  CheckInfo(MapMacEndpoint(Mac(FourCC('b', 'l', 'u', 'e'), 0u, 0x3u)),
            {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH, SND_SPEAKER_LAYOUT_STEREO}, "airpods");
  CheckInfo(MapMacEndpoint(Mac(FourCC('h', 'd', 'm', 'i'), 0u, 0x3Fu)),
            {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5}, "hdmi-5.1");
  CheckInfo(MapMacEndpoint(Mac(FourCC('u', 's', 'b', ' '), 0u, 0x3u)),
            {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO}, "usb");
  CheckInfo(MapMacEndpoint(Mac(FourCC('a', 'i', 'r', 'p'), 0u, 0x3u)),
            {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK, SND_SPEAKER_LAYOUT_STEREO}, "airplay");
  // A bitmap the table cannot name entirely gives no layout (not a partial guess).
  CheckInfo(MapMacEndpoint(Mac(FourCC('u', 's', 'b', ' '), 0u, 0x3u | (1u << 20))),
            {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_UNKNOWN}, "usb-bit20");
  // Every property read failed: nothing.
  const MacEndpointRaw none;
  CheckInfo(MapMacEndpoint(none), {0u, 0u, SND_SPEAKER_LAYOUT_UNKNOWN}, "mac-absent");
  // A layout with descriptions that do not fit the returned data: labelCount 0 -> mask 0.
  MacEndpointRaw cut = Mac(FourCC('u', 's', 'b', ' '), 0u, 0u);
  cut.labelCount = al::LayoutLabelCount(12u + 20u, 12u, 20u, 2u);
  CheckInfo(MapMacEndpoint(cut), {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_UNKNOWN},
            "desc-cut");
}

IosRouteRaw Ios(std::initializer_list<std::uint8_t> types, std::uint64_t realCount) {
  IosRouteRaw r;
  r.portCount = al::IosPortCount(realCount);
  std::uint32_t i = 0;
  for (std::uint8_t t : types) {
    if (i >= al::IosPortsToFill(realCount)) break;
    r.ports[i].type = t;
    r.ports[i].labelCount = al::IosLabelCount(2u);
    r.ports[i].labels[0] = 1u;
    r.ports[i].labels[1] = 2u;
    ++i;
  }
  return r;
}

SND_TEST(IndepOsGlueEndToEnd, IosChecklist) {
  // Types of [wp03]; kinds of [wp02] with the [st5] corrections (headphones / line out: transport unknown).
  CheckInfo(MapIosRoute(Ios({2}, 1)), {SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, 2u}, "speaker");
  CheckInfo(MapIosRoute(Ios({1}, 1)), {SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN, 2u}, "receiver");
  CheckInfo(MapIosRoute(Ios({3}, 1)), {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_UNKNOWN, 2u}, "wired");
  CheckInfo(MapIosRoute(Ios({7}, 1)), {SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH, 2u}, "a2dp");
  CheckInfo(MapIosRoute(Ios({8}, 1)), {SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH, 2u}, "hfp");
  CheckInfo(MapIosRoute(Ios({6}, 1)), {SND_DEVICE_KIND_NETWORK, SND_DEVICE_TRANSPORT_NETWORK, 2u}, "airplay");
  CheckInfo(MapIosRoute(Ios({11}, 1)), {SND_DEVICE_KIND_CAR_AUDIO, SND_DEVICE_TRANSPORT_UNKNOWN, 2u}, "carplay");
  CheckInfo(MapIosRoute(Ios({10}, 1)), {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, 2u}, "usb");
  CheckInfo(MapIosRoute(Ios({5}, 1)), {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 2u}, "hdmi");
  CheckInfo(MapIosRoute(Ios({0}, 1)), {0u, 0u, 2u}, "unknown-port-string");
  // No output at all.
  CheckInfo(MapIosRoute(Ios({}, 0)), {0u, 0u, 0u}, "none");
  // Multiple outputs: same kind -> kept; different -> UNKNOWN; flag set.
  const DeviceInfo two = MapIosRoute(Ios({5, 5}, 2));
  CheckInfo(two, {SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 2u}, "hdmi+hdmi");
  SND_CHECK((two.flags & SND_DEVICE_INFO_MULTIPLE_OUTPUTS) != 0u);
  CheckInfo(MapIosRoute(Ios({5, 2}, 2)), {0u, 0u, 2u}, "hdmi+speaker");
  // Five outputs of which four are filled and all HDMI: the fifth is not known -> UNKNOWN.
  const DeviceInfo five = MapIosRoute(Ios({5, 5, 5, 5, 5}, 5));
  SND_CHECK_EQ(five.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK((five.flags & SND_DEVICE_INFO_MULTIPLE_OUTPUTS) != 0u);
  // A port with more channels than kMaxLayoutLabels: its labels count as none -> mask 0.
  IosRouteRaw wide = Ios({10}, 1);
  wide.ports[0].labelCount = al::IosLabelCount(24u);
  CheckInfo(MapIosRoute(wide), {SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, 0u}, "usb-24ch");
}

}  // namespace
