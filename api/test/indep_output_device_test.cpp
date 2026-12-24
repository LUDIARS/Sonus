// Independent tests of the output device query, the device-changed callback, the host report and the
// latency refresh (contract 1.3, WP-05; CONTRACTS.md D-225, D-226, D-243, D-244; FINAL.md F1, F2, F14, §1.1, §1.3, §2 S1-S4).
// Written from the header comments of snd_get_output_device_info / snd_set_device_callback /
// snd_report_output_device (sonus.h), the types.h comments, D-225, D-226, D-243, D-244, the WP-05 brief ("Attack surface for
// the independent tester") and the WP-02 sanitiser and Android rules (as amended in STATUS.md 5), before
// reading the implementation or the implementer's tests. Expected values come from those texts.
// Properties:
//  Q1 query: INVALID_ARGUMENT for NULL sys / out and struct_size below 184, nothing written; a larger caller
//     struct is filled up to 184 bytes only, struct_size stays as the caller set it; any thread (D-243, F14).
//  Q2 state at create: source NONE for a game device / SILENT / MANUAL, kind UNKNOWN, name "", channels and
//     rate of the device, render_channels = output_channels (0 -> 2), latency = the device's, change_count 0.
//  R1 report: INVALID_ARGUMENT for each listed condition, one at a time, nothing changes; boundaries accepted;
//     a longer struct is read up to 168 bytes; applies at the next snd_update only (sonus.h).
//  R2 report contents: host values, layout / count / HEIGHT_SPEAKERS from the mask, Android raw values fill the
//     fields the host left 0 (amended WP-02 table), name sanitised (WP-02 §3), latency LATENCY_REPORTED.
//  C1 callback: not for the create state; once per update with the latest state (coalescing); only when a
//     field but change_count changed; a change made without a callback is delivered once after installation;
//     NULL clears; WRONG_THREAD elsewhere; independent of snd_callbacks; after the on_error device notices.
//  C2 change_count rises by one per delivered change; with a callback installed the query equals the last
//     delivered state whenever no call happened.
//  L1 latency: re-read after CHANGED (mock SetLatencySeconds), taken from a report, unusable values keep the
//     previous one; visible in the query and in snd_stats.output_latency_s.
//  T1 threads: reporters on several threads, a query thread and the owner updating: never a torn state, the
//     owner never waits (a reporter frozen mid-write does not stall snd_update).
//  P1 built-in (PLATFORM) path through SetOutputDeviceFactoryForTesting + FakePlatformDevice: publish +
//     CHANGED -> refresh -> callback / query; report UNSUPPORTED; publish without CHANGED waits for one.
//  D1 destroy with a callback installed and a pending change: no call.
//  N1 the device name never reaches a log line.
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "device_info.hpp"
#include "fake_platform_device.hpp"
#include "indep_rig.hpp"
#include "system.hpp"

using apitest::SmallConfig;

namespace {

constexpr std::uint32_t kInfoSize = 184u;
constexpr std::uint32_t kReportSize = 168u;
static_assert(sizeof(snd_output_device_info) == kInfoSize, "1.3 info size");
static_assert(sizeof(snd_output_device_report) == kReportSize, "1.3 report size");

// ---- helpers -------------------------------------------------------------------------------------

snd_output_device_info Query(const snd_system* sys) {
  snd_output_device_info i;
  std::memset(&i, 0xEE, sizeof(i));
  i.struct_size = kInfoSize;
  const snd_result r = snd_get_output_device_info(sys, &i);
  SND_CHECK_EQ(r, SND_OK);
  return i;
}

bool SameState(const snd_output_device_info& a, const snd_output_device_info& b) {
  return a.struct_size == b.struct_size && a.kind == b.kind && a.transport == b.transport &&
         a.speaker_layout == b.speaker_layout && a.speaker_mask == b.speaker_mask &&
         a.speaker_count == b.speaker_count && a.channels == b.channels && a.render_channels == b.render_channels &&
         a.sample_rate == b.sample_rate && a.flags == b.flags &&
         std::memcmp(&a.output_latency_seconds, &b.output_latency_seconds, sizeof(double)) == 0 &&
         a.source == b.source && std::memcmp(a.name, b.name, SND_DEVICE_NAME_BYTES) == 0;
}
bool SameAll(const snd_output_device_info& a, const snd_output_device_info& b) {
  return SameState(a, b) && a.change_count == b.change_count;
}

snd_output_device_report Report(std::uint32_t kind, std::uint32_t transport, std::uint32_t mask, const char* name,
                                double latency = -1.0) {
  snd_output_device_report r;
  std::memset(&r, 0xA5, sizeof(r));
  snd_output_device_report_init(&r);
  r.kind = kind;
  r.transport = transport;
  r.speaker_mask = mask;
  r.output_latency_seconds = latency;
  if (name != nullptr) {
    const std::size_t n = std::strlen(name);
    std::memcpy(r.name, name, n < SND_DEVICE_NAME_BYTES ? n : SND_DEVICE_NAME_BYTES);
  }
  return r;
}

snd_output_device_report AndroidReport(std::int32_t type, std::uint32_t channelMask) {
  snd_output_device_report r = Report(0, 0, 0, nullptr);
  r.raw_source = SND_DEVICE_RAW_ANDROID;
  r.raw_type = type;
  r.raw_channel_mask = channelMask;
  return r;
}

std::uint32_t PopCount(std::uint32_t v) {
  std::uint32_t n = 0;
  for (std::uint32_t b = 0; b < 32u; ++b) n += (v >> b) & 1u;
  return n;
}

// Strict UTF-8 without C0 / DEL / C1 / U+2028 / U+2029 / bidi controls / BOM; at most 127 bytes; NUL; zero
// fill; no leading, trailing or doubled spaces (WP-02 §3, rules 1-5).
bool CleanName(const char (&name)[SND_DEVICE_NAME_BYTES]) {
  std::size_t len = 0;
  while (len < SND_DEVICE_NAME_BYTES && name[len] != '\0') ++len;
  if (len > 127u) return false;
  for (std::size_t i = len; i < SND_DEVICE_NAME_BYTES; ++i) {
    if (name[i] != '\0') return false;
  }
  if (len > 0 && (name[0] == ' ' || name[len - 1] == ' ')) return false;
  const auto* s = reinterpret_cast<const unsigned char*>(name);
  std::size_t i = 0;
  while (i < len) {
    const unsigned char c = s[i];
    std::uint32_t cp = 0;
    std::size_t n = 0;
    if (c < 0x80u) {
      cp = c;
      n = 1;
    } else if (c >= 0xC2u && c <= 0xDFu) {
      cp = c & 0x1Fu;
      n = 2;
    } else if (c >= 0xE0u && c <= 0xEFu) {
      cp = c & 0x0Fu;
      n = 3;
    } else if (c >= 0xF0u && c <= 0xF4u) {
      cp = c & 0x07u;
      n = 4;
    } else {
      return false;
    }
    if (i + n > len) return false;
    for (std::size_t k = 1; k < n; ++k) {
      if ((s[i + k] & 0xC0u) != 0x80u) return false;
      cp = (cp << 6) | (s[i + k] & 0x3Fu);
    }
    if ((n == 3 && cp < 0x800u) || (n == 4 && (cp < 0x10000u || cp > 0x10FFFFu))) return false;
    if (cp >= 0xD800u && cp <= 0xDFFFu) return false;
    if (cp < 0x20u || (cp >= 0x7Fu && cp <= 0x9Fu) || cp == 0x2028u || cp == 0x2029u) return false;
    if (cp == 0x061Cu || cp == 0x200Eu || cp == 0x200Fu || (cp >= 0x202Au && cp <= 0x202Eu) ||
        (cp >= 0x2066u && cp <= 0x2069u) || cp == 0xFEFFu)
      return false;
    if (cp == 0x20u && i + 1 < len && s[i + 1] == ' ') return false;
    i += n;
  }
  return true;
}

// Callback recorder shared by the device callback and on_error (one sequence for the order).
struct Recorder {
  std::vector<snd_output_device_info> calls;
  std::vector<std::uint32_t> callSeq;
  std::vector<apitest::Error> errors;
  std::vector<std::uint32_t> errorSeq;
  std::uint32_t seq = 0;
  std::thread::id owner = std::this_thread::get_id();
  std::uint32_t offThread = 0;
  std::uint32_t depth = 0;
  std::uint32_t maxDepth = 0;
  std::uint32_t badPointer = 0;
  snd_system* sys = nullptr;
  // Optional action run inside the device callback.
  void (*inside)(Recorder* r, const snd_output_device_info* info) = nullptr;
  std::uint32_t insideCalls = 0;
  snd_output_device_info insideQuery{};
  snd_result insideResult = SND_OK;
};

void SND_CALL OnDevice(void* user, const snd_output_device_info* info) {
  auto* r = static_cast<Recorder*>(user);
  if (std::this_thread::get_id() != r->owner) ++r->offThread;
  if (info == nullptr) {
    ++r->badPointer;
    return;
  }
  ++r->depth;
  if (r->depth > r->maxDepth) r->maxDepth = r->depth;
  r->calls.push_back(*info);
  r->callSeq.push_back(r->seq++);
  if (r->inside != nullptr) {
    ++r->insideCalls;
    r->inside(r, info);
  }
  --r->depth;
}

void SND_CALL OnError(void* user, snd_result code, std::uint32_t detail, std::uint64_t object) {
  auto* r = static_cast<Recorder*>(user);
  r->errors.push_back(apitest::Error{code, detail, object});
  r->errorSeq.push_back(r->seq++);
}

void InstallDevice(snd_system* sys, Recorder* rec) {
  rec->sys = sys;
  SND_CHECK_EQ(snd_set_device_callback(sys, &OnDevice, rec), SND_OK);
}
void InstallErrors(snd_system* sys, Recorder* rec) {
  snd_callbacks cb{};
  cb.user = rec;
  cb.on_error = &OnError;
  snd_set_callbacks(sys, &cb);
}

// A rig with the mock game device, no snd_callbacks (the tests install what they need).
struct MockRig : indep::Rig {
  explicit MockRig(snd_config cfg = SmallConfig(), snd::mock::NullDeviceConfig dc = snd::mock::NullDeviceConfig{})
      : indep::Rig(cfg, dc, false) {}
  void Update(std::uint32_t n = 1) {
    for (std::uint32_t i = 0; i < n; ++i) snd_update(sys);
  }
  void Changed(std::uint32_t channels = 0, std::uint32_t rate = 0) {
    snd_device_event e{};
    e.kind = SND_DEVICE_EVENT_CHANGED;
    e.channels = channels;
    e.sample_rate = rate;
    device.EmitEvent(e);
  }
  void Lost() {
    snd_device_event e{};
    e.kind = SND_DEVICE_EVENT_LOST;
    device.EmitEvent(e);
  }
};

// A system on the built-in path: no game device, output_kind PLATFORM, device from the fake factory.
// The factory is installed only around snd_create (a system already created keeps its device).
struct PlatformRig {
  explicit PlatformRig(apitest::FakeDeviceSetup* setup, snd_config cfg = SmallConfig()) {
    cfg.output.device = nullptr;
    cfg.output_kind = SND_OUTPUT_PLATFORM;
    allocTable_ = alloc.Table();
    fsTable_ = snd::ToC(fs);
    {
      apitest::ScopedFakeFactory factory(setup);
      created = snd_create(&cfg, &allocTable_, &fsTable_, &sys);
    }
    fake = setup->created.load();
  }
  ~PlatformRig() { snd_destroy(sys); }
  PlatformRig(const PlatformRig&) = delete;
  PlatformRig& operator=(const PlatformRig&) = delete;
  void Update(std::uint32_t n = 1) {
    for (std::uint32_t i = 0; i < n; ++i) snd_update(sys);
  }

  indep::CountingAllocator alloc;
  snd::mock::MemoryFileSystem fs;
  snd_system* sys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
  apitest::FakePlatformDevice* fake = nullptr;

 private:
  snd_allocator allocTable_{};
  snd_file_system fsTable_{};
};

snd::platform::DeviceInfo Facts(std::uint32_t kind, std::uint32_t transport, std::uint32_t mask, const char* name,
                                std::uint32_t flags = 0) {
  snd::platform::DeviceInfo d{};
  d.kind = kind;
  d.transport = transport;
  d.speakerMask = mask;
  d.flags = flags;
  if (name != nullptr) {
    const std::size_t n = std::strlen(name);
    std::memcpy(d.name, name, n < 127u ? n : 127u);
  }
  return d;
}

float StatsLatency(const snd_system* sys) {
  snd_stats s{};
  SND_CHECK_EQ(snd_get_stats(sys, &s), SND_OK);
  return s.output_latency_s;
}

}  // namespace

// ================================================================================================
// Q1: query struct_size rules (D-243, F14)
// ================================================================================================

SND_TEST(IndepOutputDevice, QueryRejectsNullAndShortStructsWithoutWriting) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_output_device_info i;
  i.struct_size = kInfoSize;
  SND_CHECK_EQ(snd_get_output_device_info(nullptr, &i), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_get_output_device_info(r.sys, nullptr), SND_ERR_INVALID_ARGUMENT);
  const std::uint32_t sizes[] = {0u, 1u, 4u, 8u, 56u, 100u, 176u, 180u, 183u};
  for (std::uint32_t s : sizes) {
    unsigned char buf[kInfoSize + 32];
    std::memset(buf, 0xCD, sizeof(buf));
    std::memcpy(buf, &s, sizeof(s));
    SND_CHECK_EQ(snd_get_output_device_info(r.sys, reinterpret_cast<snd_output_device_info*>(buf)),
                 SND_ERR_INVALID_ARGUMENT);
    std::uint32_t back = 0;
    std::memcpy(&back, buf, sizeof(back));
    SND_CHECK_EQ(back, s);
    bool untouched = true;
    for (std::size_t k = sizeof(std::uint32_t); k < sizeof(buf); ++k) untouched = untouched && buf[k] == 0xCD;
    SND_CHECK_MSG(untouched, "struct_size %u: bytes written on error", s);
  }
}

SND_TEST(IndepOutputDevice, QueryFillsOnlyTheRuntimeSizeAndKeepsStructSize) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_device_info ref = Query(r.sys);
  const std::uint32_t sizes[] = {184u, 185u, 187u, 192u, 200u, 256u, 4096u};
  for (std::uint32_t s : sizes) {
    std::vector<unsigned char> buf(static_cast<std::size_t>(s) + 64u, 0xAB);
    std::memcpy(buf.data(), &s, sizeof(s));
    SND_CHECK_EQ(snd_get_output_device_info(r.sys, reinterpret_cast<snd_output_device_info*>(buf.data())), SND_OK);
    std::uint32_t back = 0;
    std::memcpy(&back, buf.data(), sizeof(back));
    SND_CHECK_EQ(back, s);
    snd_output_device_info got;
    std::memcpy(&got, buf.data(), sizeof(got));
    got.struct_size = kInfoSize;
    SND_CHECK(SameAll(got, ref));
    bool guard = true;
    for (std::size_t k = kInfoSize; k < buf.size(); ++k) guard = guard && buf[k] == 0xAB;
    SND_CHECK_MSG(guard, "struct_size %u: bytes after 184 written", s);
  }
}

SND_TEST(IndepOutputDevice, QueryFromAnotherThreadEqualsOwnerQuery) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_output_device_report rep = Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, 0x3u, "USB HP");
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  r.Update();
  const snd_output_device_info owner = Query(r.sys);
  snd_output_device_info other{};
  snd_result res = SND_ERR_NOT_IMPLEMENTED;
  std::thread t([&] {
    other.struct_size = kInfoSize;
    res = snd_get_output_device_info(r.sys, &other);
  });
  t.join();
  SND_CHECK_EQ(res, SND_OK);
  SND_CHECK(SameAll(owner, other));
}

// ================================================================================================
// Q2: the state at create
// ================================================================================================

SND_TEST(IndepOutputDevice, StateAtCreateWithAGameDevice) {
  snd::mock::NullDeviceConfig dc;
  dc.sampleRate = 48000;
  dc.channels = 2;
  dc.latencySeconds = 0.010;
  MockRig r(SmallConfig(), dc);
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_device_info i = Query(r.sys);
  SND_CHECK_EQ(i.struct_size, kInfoSize);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_mask, 0u);
  SND_CHECK_EQ(i.speaker_count, 0u);
  SND_CHECK_EQ(i.channels, 2u);
  SND_CHECK_EQ(i.render_channels, 2u);
  SND_CHECK_EQ(i.sample_rate, 48000u);
  SND_CHECK_EQ(i.flags, 0u);
  SND_CHECK_EQ(i.output_latency_seconds, 0.010);
  SND_CHECK_EQ(i.change_count, 0u);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_NONE);
  bool zero = true;
  for (char c : i.name) zero = zero && c == '\0';
  SND_CHECK(zero);
}

SND_TEST(IndepOutputDevice, UnusableDeviceLatencyAtCreateStillGivesAValidEstimate) {
  // output_latency_seconds is ">= 0" (types.h); a device that reports nonsense at create must not leak it.
  const double bad[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(), -0.25,
                        120.0};
  for (double b : bad) {
    snd::mock::NullDeviceConfig dc;
    dc.latencySeconds = b;
    MockRig r(SmallConfig(), dc);
    SND_REQUIRE_EQ(r.created, SND_OK);
    const snd_output_device_info i = Query(r.sys);
    SND_CHECK_MSG(std::isfinite(i.output_latency_seconds) && i.output_latency_seconds >= 0.0 &&
                      i.output_latency_seconds < 60.0,
                  "device latency %g at create: query %g", b, i.output_latency_seconds);
    // A later usable value is taken after CHANGED.
    Recorder rec;
    InstallDevice(r.sys, &rec);
    r.device.SetLatencySeconds(0.02);
    r.Changed();
    r.Update();
    SND_CHECK_EQ(Query(r.sys).output_latency_seconds, 0.02);
  }
}

SND_TEST(IndepOutputDevice, RenderChannelsFollowTheConfigAndStreamChannelsTheDevice) {
  snd_config cfg = SmallConfig();
  cfg.output_channels = 6;
  snd::mock::NullDeviceConfig dc;
  dc.channels = 2;
  dc.sampleRate = 44100;
  dc.honorRequest = false;
  MockRig r(cfg, dc);
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_device_info i = Query(r.sys);
  SND_CHECK_EQ(i.render_channels, 6u);
  SND_CHECK_EQ(i.channels, 2u);  // stream channels, not the render
  SND_CHECK_EQ(i.sample_rate, 44100u);
  // render_channels is fixed at create: a format change does not move it.
  Recorder rec;
  InstallDevice(r.sys, &rec);
  r.Changed(8, 0);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].channels, 8u);
  SND_CHECK_EQ(rec.calls[0].render_channels, 6u);
}

SND_TEST(IndepOutputDevice, SilentAndManualStartAsNoneAndAcceptReports) {
  const snd_output_kind kinds[] = {SND_OUTPUT_SILENT, SND_OUTPUT_MANUAL};
  for (snd_output_kind k : kinds) {
    snd_config cfg = SmallConfig();
    cfg.output_kind = k;
    cfg.output.device = nullptr;
    snd::mock::MemoryFileSystem fs;
    snd_file_system fst = snd::ToC(fs);
    snd_system* sys = nullptr;
    SND_REQUIRE_EQ(snd_create(&cfg, nullptr, &fst, &sys), SND_OK);
    const snd_output_device_info a = Query(sys);
    SND_CHECK_EQ(a.source, SND_DEVICE_INFO_SOURCE_NONE);
    SND_CHECK_EQ(a.kind, SND_DEVICE_KIND_UNKNOWN);
    SND_CHECK_EQ(a.name[0], '\0');
    SND_CHECK_EQ(a.change_count, 0u);
    Recorder rec;
    InstallDevice(sys, &rec);
    snd_output_device_report rep = Report(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, "TV");
    SND_CHECK_EQ(snd_report_output_device(sys, &rep), SND_OK);
    snd_update(sys);
    SND_CHECK_EQ(rec.calls.size(), 1u);
    const snd_output_device_info b = Query(sys);
    SND_CHECK_EQ(b.source, SND_DEVICE_INFO_SOURCE_HOST);
    SND_CHECK_EQ(b.kind, SND_DEVICE_KIND_HDMI);
    SND_CHECK_EQ(b.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
    SND_CHECK_EQ(std::strcmp(b.name, "TV"), 0);
    SND_CHECK_EQ(b.change_count, 1u);
    snd_destroy(sys);
  }
}

// ================================================================================================
// C1: the create state is not delivered; a report applies at the next update only
// ================================================================================================

SND_TEST(IndepOutputDevice, CreateStateIsNotDelivered) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  r.Update(5);
  r.Step(3);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  SND_CHECK_EQ(Query(r.sys).change_count, 0u);
}

SND_TEST(IndepOutputDevice, ReportAppliesAtTheNextUpdate) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  r.Step(2);  // snd_get_stats answers after the first update
  const snd_output_device_info before = Query(r.sys);
  const float latBefore = StatsLatency(r.sys);
  snd_output_device_report rep =
      Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "Test HP", 0.020);
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  SND_CHECK(SameAll(Query(r.sys), before));  // "applies at the next snd_update()"
  SND_CHECK_EQ(rec.calls.size(), 0u);
  r.Step(1);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  const snd_output_device_info& c = rec.calls[0];
  SND_CHECK_EQ(c.struct_size, kInfoSize);
  SND_CHECK_EQ(c.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(c.transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(c.speaker_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(c.speaker_mask, 0x3u);
  SND_CHECK_EQ(c.speaker_count, 2u);
  SND_CHECK_EQ(c.flags, SND_DEVICE_INFO_LATENCY_REPORTED);
  SND_CHECK_EQ(c.output_latency_seconds, 0.020);
  SND_CHECK_EQ(c.change_count, 1u);
  SND_CHECK_EQ(c.source, SND_DEVICE_INFO_SOURCE_HOST);
  SND_CHECK_EQ(std::strcmp(c.name, "Test HP"), 0);
  SND_CHECK_EQ(c.channels, before.channels);
  SND_CHECK_EQ(c.sample_rate, before.sample_rate);
  SND_CHECK_EQ(c.render_channels, before.render_channels);
  SND_CHECK(SameAll(Query(r.sys), c));
  SND_CHECK_EQ(rec.offThread, 0u);
  // The engine's reported latency follows (8.1): +10 ms.
  r.Step(2);
  SND_CHECK_NEAR(StatsLatency(r.sys) - latBefore, 0.010, 1e-4);
}

// ================================================================================================
// R1: report errors, one condition at a time; nothing changes on error
// ================================================================================================

SND_TEST(IndepOutputDevice, ReportErrorsChangeNothing) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  snd_output_device_report good = Report(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, 0x3u, "Good", 0.03);
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &good), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  const snd_output_device_info ref = Query(r.sys);

  SND_CHECK_EQ(snd_report_output_device(nullptr, &good), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_report_output_device(r.sys, nullptr), SND_ERR_INVALID_ARGUMENT);

  const double nan = std::numeric_limits<double>::quiet_NaN();
  const double inf = std::numeric_limits<double>::infinity();
  struct Bad {
    const char* what;
    void (*mutate)(snd_output_device_report*, double, double);
  };
  const Bad bads[] = {
      {"size 0", [](snd_output_device_report* p, double, double) { p->struct_size = 0; }},
      {"size 4", [](snd_output_device_report* p, double, double) { p->struct_size = 4; }},
      {"size 40", [](snd_output_device_report* p, double, double) { p->struct_size = 40; }},
      {"size 164", [](snd_output_device_report* p, double, double) { p->struct_size = 164; }},
      {"size 167", [](snd_output_device_report* p, double, double) { p->struct_size = 167; }},
      {"kind 18", [](snd_output_device_report* p, double, double) { p->kind = 18; }},
      {"kind max", [](snd_output_device_report* p, double, double) { p->kind = 0xFFFFFFFFu; }},
      {"transport 14", [](snd_output_device_report* p, double, double) { p->transport = 14; }},
      {"raw_source 2", [](snd_output_device_report* p, double, double) { p->raw_source = 2; }},
      {"mask 0x40000", [](snd_output_device_report* p, double, double) { p->speaker_mask = 0x40000u; }},
      {"mask 0x80000003", [](snd_output_device_report* p, double, double) { p->speaker_mask = 0x80000003u; }},
      {"reserved 1", [](snd_output_device_report* p, double, double) { p->reserved = 1; }},
      {"reserved high", [](snd_output_device_report* p, double, double) { p->reserved = 0x80000000u; }},
      {"latency NaN", [](snd_output_device_report* p, double n, double) { p->output_latency_seconds = n; }},
      {"latency -NaN", [](snd_output_device_report* p, double n, double) { p->output_latency_seconds = -n; }},
      {"latency +inf", [](snd_output_device_report* p, double, double i) { p->output_latency_seconds = i; }},
      {"latency -inf", [](snd_output_device_report* p, double, double i) { p->output_latency_seconds = -i; }},
      {"latency 60", [](snd_output_device_report* p, double, double) { p->output_latency_seconds = 60.0; }},
      {"latency 1e300", [](snd_output_device_report* p, double, double) { p->output_latency_seconds = 1e300; }},
  };
  for (const Bad& b : bads) {
    // Every other field would change the state if the report were taken.
    snd_output_device_report bad = Report(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, "Bad", 0.2);
    b.mutate(&bad, nan, inf);
    SND_CHECK_MSG(snd_report_output_device(r.sys, &bad) == SND_ERR_INVALID_ARGUMENT, "%s accepted", b.what);
    r.Update();
    SND_CHECK_MSG(rec.calls.size() == 1u, "%s: callback after an error", b.what);
    SND_CHECK_MSG(SameAll(Query(r.sys), ref), "%s: state changed", b.what);
  }
  // A valid report after all the errors still applies (the errors left no half-written slot).
  snd_output_device_report next = Report(SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "Next");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &next), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].kind, SND_DEVICE_KIND_HEADSET);
  SND_CHECK_EQ(rec.calls[1].change_count, 2u);
}

SND_TEST(IndepOutputDevice, ReportBoundariesAreAccepted) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  snd_output_device_report a = Report(SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL, SND_SPEAKER_MASK_DEFINED,
                                      "Edge", 59.999);
  a.raw_source = SND_DEVICE_RAW_ANDROID;
  a.raw_type = 2;  // the host's kind and transport win anyway
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_VIRTUAL);
  SND_CHECK_EQ(rec.calls[0].transport, SND_DEVICE_TRANSPORT_VIRTUAL);
  SND_CHECK_EQ(rec.calls[0].speaker_mask, SND_SPEAKER_MASK_DEFINED);
  SND_CHECK_EQ(rec.calls[0].speaker_count, 18u);
  SND_CHECK_EQ(rec.calls[0].speaker_layout, SND_SPEAKER_LAYOUT_OTHER);
  SND_CHECK((rec.calls[0].flags & SND_DEVICE_INFO_HEIGHT_SPEAKERS) != 0u);
  SND_CHECK_EQ(rec.calls[0].output_latency_seconds, 59.999);
  // Latency 0 is a reported value; a negative finite value is "not reported" (the device's value).
  snd_output_device_report z = Report(SND_DEVICE_KIND_VIRTUAL, 0, 0, "Edge", 0.0);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &z), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].output_latency_seconds, 0.0);
  SND_CHECK((rec.calls[1].flags & SND_DEVICE_INFO_LATENCY_REPORTED) != 0u);
  snd_output_device_report n = Report(SND_DEVICE_KIND_VIRTUAL, 0, 0, "Edge", -5.0);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &n), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_CHECK_EQ(rec.calls[2].output_latency_seconds, 0.010);  // the mock's
  SND_CHECK_EQ(rec.calls[2].flags & SND_DEVICE_INFO_LATENCY_REPORTED, 0u);
}

SND_TEST(IndepOutputDevice, LongerReportIsReadUpTo168Bytes) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  const std::uint32_t sizes[] = {168u, 169u, 171u, 176u, 200u, 512u};
  std::uint32_t k = 0;
  for (std::uint32_t s : sizes) {
    std::vector<unsigned char> buf(s, 0xFF);  // a newer header's fields: garbage to us
    char name[16];
    std::snprintf(name, sizeof(name), "Long%u", s);
    snd_output_device_report rep = Report(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, 0x3u, name, 0.04);
    rep.struct_size = s;
    std::memcpy(buf.data(), &rep, sizeof(rep));
    SND_CHECK_MSG(snd_report_output_device(r.sys, reinterpret_cast<const snd_output_device_report*>(buf.data())) ==
                      SND_OK,
                  "size %u", s);
    r.Update();
    ++k;
    SND_REQUIRE_EQ(rec.calls.size(), static_cast<std::size_t>(k));
    SND_CHECK_EQ(std::strcmp(rec.calls.back().name, name), 0);
    SND_CHECK_EQ(rec.calls.back().output_latency_seconds, 0.04);
  }
}

// ================================================================================================
// R2: report contents: layouts, Android raw values, names
// ================================================================================================

SND_TEST(IndepOutputDevice, LayoutAndCountFromTheReportedMask) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  struct Row {
    std::uint32_t mask, layout;
    bool height;
  };
  const Row rows[] = {
      {0x004u, SND_SPEAKER_LAYOUT_MONO, false},       {0x003u, SND_SPEAKER_LAYOUT_STEREO, false},
      {0x00Bu, SND_SPEAKER_LAYOUT_STEREO, false},     {0x033u, SND_SPEAKER_LAYOUT_QUAD, false},
      {0x603u, SND_SPEAKER_LAYOUT_QUAD, false},       {0x037u, SND_SPEAKER_LAYOUT_SURROUND_5, false},
      {0x03Fu, SND_SPEAKER_LAYOUT_SURROUND_5, false}, {0x60Fu, SND_SPEAKER_LAYOUT_SURROUND_5, false},
      {0x637u, SND_SPEAKER_LAYOUT_SURROUND_7, false}, {0x63Fu, SND_SPEAKER_LAYOUT_SURROUND_7, false},
      {0x63Fu | 0x5000u, SND_SPEAKER_LAYOUT_SURROUND_7, true},
      {0x003u | 0x800u, SND_SPEAKER_LAYOUT_STEREO, true},
      {0x007u, SND_SPEAKER_LAYOUT_OTHER, false},      {0x001u, SND_SPEAKER_LAYOUT_OTHER, false},
      {0x0F3u, SND_SPEAKER_LAYOUT_OTHER, false},      {0x000u, SND_SPEAKER_LAYOUT_UNKNOWN, false},
  };
  std::uint32_t name = 0;
  for (const Row& row : rows) {
    char n[16];
    std::snprintf(n, sizeof(n), "M%u", name++);  // a new name each time: always a change
    snd_output_device_report rep = Report(SND_DEVICE_KIND_SPEAKERS, 0, row.mask, n);
    SND_REQUIRE_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
    r.Update();
    const snd_output_device_info i = Query(r.sys);
    SND_CHECK_MSG(i.speaker_layout == row.layout, "mask 0x%x: layout %u", row.mask, i.speaker_layout);
    SND_CHECK_EQ(i.speaker_mask, row.mask);
    SND_CHECK_EQ(i.speaker_count, PopCount(row.mask));
    SND_CHECK_MSG(((i.flags & SND_DEVICE_INFO_HEIGHT_SPEAKERS) != 0u) == row.height, "mask 0x%x: height flag",
                  row.mask);
  }
}

SND_TEST(IndepOutputDevice, AndroidRawValuesFillWhatTheHostLeftZero) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  struct Row {
    std::int32_t type;
    std::uint32_t channelMask;
    std::uint32_t kind, transport, mask, layout;
  };
  // AudioDeviceInfo.TYPE_* (WP-02 table as amended in STATUS.md 5); CHANNEL_OUT_* = WAVE bits << 2, MONO (0x4)
  // = front centre, deprecated bits 0x1 / 0x2 -> 0.
  const Row rows[] = {
      {2, 0xCu, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, 0x3u, SND_SPEAKER_LAYOUT_STEREO},
      {1, 0x4u, SND_DEVICE_KIND_BUILTIN_EARPIECE, SND_DEVICE_TRANSPORT_BUILTIN, 0x4u, SND_SPEAKER_LAYOUT_MONO},
      {3, 0xCu, SND_DEVICE_KIND_HEADSET, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, SND_SPEAKER_LAYOUT_STEREO},
      {4, 0u, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
      {7, 0x4u, SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_TRANSPORT_BLUETOOTH, 0x4u, SND_SPEAKER_LAYOUT_MONO},
      {8, 0u, SND_DEVICE_KIND_BLUETOOTH, SND_DEVICE_TRANSPORT_BLUETOOTH, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
      {9, 0xFCu, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, SND_SPEAKER_LAYOUT_SURROUND_5},
      {9, 0x18FCu, SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x63Fu, SND_SPEAKER_LAYOUT_SURROUND_7},
      {19, 0xCu, SND_DEVICE_KIND_LINE_OUT, SND_DEVICE_TRANSPORT_UNKNOWN, 0x3u, SND_SPEAKER_LAYOUT_STEREO},
      {23, 0u, SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_UNKNOWN, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
      {26, 0xCu, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH_LE, 0x3u,
       SND_SPEAKER_LAYOUT_STEREO},
      {27, 0xCu, SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_TRANSPORT_BLUETOOTH_LE, 0x3u, SND_SPEAKER_LAYOUT_STEREO},
      {33, 0u, SND_DEVICE_KIND_HEARING_AID, SND_DEVICE_TRANSPORT_BLUETOOTH_LE, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
      {11, 0x3u, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
      {0, 0xCu, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN, 0x3u, SND_SPEAKER_LAYOUT_STEREO},
      {9999, 0u, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
      {-1, 0u, SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN, 0u, SND_SPEAKER_LAYOUT_UNKNOWN},
  };
  std::uint32_t idx = 0;
  for (const Row& row : rows) {
    snd_output_device_report rep = AndroidReport(row.type, row.channelMask);
    char n[16];
    std::snprintf(n, sizeof(n), "A%u", idx++);
    std::memcpy(rep.name, n, std::strlen(n));
    SND_REQUIRE_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
    r.Update();
    const snd_output_device_info i = Query(r.sys);
    SND_CHECK_MSG(i.kind == row.kind, "type %d: kind %u", row.type, i.kind);
    SND_CHECK_MSG(i.transport == row.transport, "type %d: transport %u", row.type, i.transport);
    SND_CHECK_MSG(i.speaker_mask == row.mask, "type %d mask 0x%x: 0x%x", row.type, row.channelMask, i.speaker_mask);
    SND_CHECK_MSG(i.speaker_layout == row.layout, "type %d mask 0x%x: layout %u", row.type, row.channelMask,
                  i.speaker_layout);
    SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_HOST);
  }
  // Android bits Sonus has no speaker for -> layout OTHER, the internal flag never leaks into `flags`.
  snd_output_device_report odd = AndroidReport(9, 0xCu | 0x100000u);
  std::memcpy(odd.name, "Odd", 3);
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &odd), SND_OK);
  r.Update();
  const snd_output_device_info o = Query(r.sys);
  SND_CHECK_EQ(o.speaker_layout, SND_SPEAKER_LAYOUT_OTHER);
  SND_CHECK_EQ(o.flags & ~static_cast<std::uint32_t>(0x3Fu), 0u);
}

SND_TEST(IndepOutputDevice, HostFieldsWinPerFieldOverRawValues) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  // Host kind, raw transport and mask.
  snd_output_device_report a = AndroidReport(8, 0xFCu);
  a.kind = SND_DEVICE_KIND_HEADPHONES;
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Update();
  snd_output_device_info i = Query(r.sys);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_BLUETOOTH);
  SND_CHECK_EQ(i.speaker_mask, 0x3Fu);
  // Host transport and mask, raw kind.
  snd_output_device_report b = AndroidReport(9, 0xFCu);
  b.transport = SND_DEVICE_TRANSPORT_DISPLAYPORT;
  b.speaker_mask = 0x3u;
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Update();
  i = Query(r.sys);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_DISPLAYPORT);
  SND_CHECK_EQ(i.speaker_mask, 0x3u);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_STEREO);
  // raw_source NONE: the raw values are ignored.
  snd_output_device_report c = Report(0, 0, 0, "Raw ignored");
  c.raw_source = SND_DEVICE_RAW_NONE;
  c.raw_type = 9;
  c.raw_channel_mask = 0xFCu;
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &c), SND_OK);
  r.Update();
  i = Query(r.sys);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_mask, 0u);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_HOST);
}

namespace {
struct NameCase {
  const char* what;
  std::vector<unsigned char> in;  // up to 128 bytes copied into report.name (rest 0)
  const char* expect;             // nullptr: only check CleanName
  std::uint32_t flags;            // NAME_* flags expected
};
std::vector<unsigned char> Bytes(const char* s) {
  return std::vector<unsigned char>(s, s + std::strlen(s));
}
std::vector<unsigned char> Repeat(unsigned char c, std::size_t n, const char* tail = "") {
  std::vector<unsigned char> v(n, c);
  for (const char* p = tail; *p != '\0'; ++p) v.push_back(static_cast<unsigned char>(*p));
  return v;
}
}  // namespace

SND_TEST(IndepOutputDevice, ReportedNamesAreSanitised) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  constexpr std::uint32_t kT = SND_DEVICE_INFO_NAME_TRUNCATED;
  constexpr std::uint32_t kR = SND_DEVICE_INFO_NAME_REPLACED;
  std::vector<NameCase> cases = {
      {"plain", Bytes("Studio Monitors"), "Studio Monitors", 0},
      {"utf8 kept", Bytes("Kopfh\xC3\xB6rer \xE2\x82\xAC \xF0\x9F\x8E\xA7"), "Kopfh\xC3\xB6rer \xE2\x82\xAC \xF0\x9F\x8E\xA7",
       0},
      {"0xFF", Bytes("A\xFF" "B"), "A\xEF\xBF\xBD" "B", kR},
      {"lone continuation", Bytes("A\x80" "B"), "A\xEF\xBF\xBD" "B", kR},
      {"overlong", Bytes("A\xC0\xAF" "B"), nullptr, kR},
      {"surrogate", Bytes("A\xED\xA0\x80" "B"), nullptr, kR},
      {"above 10FFFF", Bytes("A\xF4\x90\x80\x80" "B"), nullptr, kR},
      {"truncated seq", Bytes("A\xE3\x81"), nullptr, kR},
      {"tab", Bytes("A\tB"), "A B", kR},
      {"lf", Bytes("A\nB"), "A B", kR},
      {"del", Bytes("A\x7F" "B"), "A B", kR},
      {"c1 NEL", Bytes("A\xC2\x85" "B"), "A B", kR},
      {"escape", Bytes("A\x1B[31mB"), "A [31mB", kR},
      {"u2028", Bytes("A\xE2\x80\xA8" "B"), "A B", kR},
      {"RLO removed", Bytes("A\xE2\x80\xAE" "B"), "AB", kR},
      {"RLI removed", Bytes("A\xE2\x81\xA7" "B"), "AB", kR},
      {"RLM removed", Bytes("A\xE2\x80\x8F" "B"), "AB", kR},
      {"ALM removed", Bytes("A\xD8\x9C" "B"), "AB", kR},
      {"BOM removed", Bytes("\xEF\xBB\xBF" "AB"), "AB", kR},
      {"spaces", Bytes("  A   B  "), "A B", 0},
      {"only controls", Bytes("\x01\x02\x03"), "", kR},
      {"empty", Bytes(""), "", 0},
      {"127 bytes", Repeat('x', 127), nullptr, 0},
      {"128 bytes no NUL", Repeat('y', 128), nullptr, kT},
      {"cut before 2-byte", Repeat('a', 126, "\xC3\xA9"), nullptr, kT},
      {"cut before 3-byte", Repeat('a', 125, "\xE2\x82\xAC"), nullptr, kT},
      {"cut before 4-byte", Repeat('a', 124, "\xF0\x9F\x8E\xA7"), nullptr, kT},
      {"3-byte fits", Repeat('a', 124, "\xE2\x82\xAC"), nullptr, 0},
  };
  // Embedded NUL: the name ends there; what follows is not read.
  {
    std::vector<unsigned char> v = Bytes("AB");
    v.push_back(0);
    for (unsigned char c : Bytes("\xFF garbage")) v.push_back(c);
    cases.push_back({"embedded NUL", v, "AB", 0});
  }
  std::mt19937 rng(1234u);
  for (std::uint32_t k = 0; k < 200u; ++k) {
    std::vector<unsigned char> v(128);
    for (unsigned char& c : v) c = static_cast<unsigned char>(rng() & 0xFFu);
    cases.push_back({"random", v, nullptr, 0xFFFFFFFFu});
  }
  std::uint32_t idx = 0;
  for (const NameCase& c : cases) {
    // Alternate the kind so every report is a change even when two names sanitise equally.
    snd_output_device_report rep = Report((idx++ % 2u) == 0u ? SND_DEVICE_KIND_SPEAKERS : SND_DEVICE_KIND_HEADPHONES,
                                          0, 0, nullptr);
    if (!c.in.empty()) std::memcpy(rep.name, c.in.data(), c.in.size() < 128u ? c.in.size() : 128u);
    SND_REQUIRE_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
    r.Update();
    const snd_output_device_info i = Query(r.sys);
    SND_CHECK_MSG(CleanName(i.name), "%s: name not clean", c.what);
    const std::uint32_t nameFlags = i.flags & (kT | kR);
    if (c.flags != 0xFFFFFFFFu) SND_CHECK_MSG(nameFlags == c.flags, "%s: flags 0x%x", c.what, nameFlags);
    if (c.expect != nullptr) SND_CHECK_MSG(std::strcmp(i.name, c.expect) == 0, "%s: got '%s'", c.what, i.name);
    const std::size_t len = std::strlen(i.name);
    if (std::strcmp(c.what, "127 bytes") == 0) SND_CHECK_EQ(len, 127u);
    if (std::strcmp(c.what, "128 bytes no NUL") == 0) SND_CHECK_EQ(len, 127u);
    if (std::strcmp(c.what, "cut before 2-byte") == 0) SND_CHECK_EQ(len, 126u);
    if (std::strcmp(c.what, "cut before 3-byte") == 0) SND_CHECK_EQ(len, 125u);
    if (std::strcmp(c.what, "cut before 4-byte") == 0) SND_CHECK_EQ(len, 124u);
    if (std::strcmp(c.what, "3-byte fits") == 0) SND_CHECK_EQ(len, 127u);
  }
}

// ================================================================================================
// C1 / C2: coalescing, change_count, delivery without a callback, NULL, WRONG_THREAD
// ================================================================================================

SND_TEST(IndepOutputDevice, SeveralChangesBetweenUpdatesAreOneCallWithTheLatest) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "One");
  snd_output_device_report b = Report(SND_DEVICE_KIND_SPEAKERS, 0, 0x3Fu, "Two", 0.05);
  snd_output_device_report c = Report(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x63Fu, "Three");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Changed();  // a CHANGED of the same format in between
  SND_CHECK_EQ(snd_report_output_device(r.sys, &c), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(std::strcmp(rec.calls[0].name, "Three"), 0);
  SND_CHECK_EQ(rec.calls[0].output_latency_seconds, 0.010);  // c reports none
  SND_CHECK_EQ(rec.calls[0].change_count, 1u);
  // The identical report again: no call, nothing moves.
  SND_CHECK_EQ(snd_report_output_device(r.sys, &c), SND_OK);
  r.Update(3);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK(SameAll(Query(r.sys), rec.calls[0]));
  // A -> back to C between two updates: nothing changed in the end, no call.
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &c), SND_OK);
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK(SameAll(Query(r.sys), rec.calls[0]));
}

SND_TEST(IndepOutputDevice, RandomReportSequencesMatchAModel) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  const snd_output_device_report pool[] = {
      Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "P0"),
      Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "P0", 0.03),
      Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, 0x3u, "P0"),
      Report(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x63Fu, "P3"),
      Report(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x63Fu, "P4"),
  };
  std::mt19937 rng(77u);
  snd_output_device_info last = Query(r.sys);
  int current = -1;  // index of the report in effect, -1 = create state
  std::uint32_t expectedCalls = 0;
  for (std::uint32_t round = 0; round < 400u; ++round) {
    const std::uint32_t n = rng() % 4u;
    int pending = current;
    for (std::uint32_t k = 0; k < n; ++k) {
      pending = static_cast<int>(rng() % 5u);
      SND_REQUIRE_EQ(snd_report_output_device(r.sys, &pool[pending]), SND_OK);
    }
    r.Update();
    const snd_output_device_info now = Query(r.sys);
    if (pending != current) {
      // Expected state = the latest report.
      const snd_output_device_report& p = pool[pending];
      SND_CHECK_EQ(now.kind, p.kind);
      SND_CHECK_EQ(now.transport, p.transport);
      SND_CHECK_EQ(std::strcmp(now.name, p.name), 0);
      SND_CHECK_EQ(now.output_latency_seconds, p.output_latency_seconds >= 0.0 ? p.output_latency_seconds : 0.010);
    }
    const bool changed = !SameState(now, last);
    if (changed) ++expectedCalls;
    SND_REQUIRE_EQ(rec.calls.size(), static_cast<std::size_t>(expectedCalls));
    if (changed) {
      SND_CHECK_EQ(now.change_count, last.change_count + 1u);
      SND_CHECK(SameAll(rec.calls.back(), now));
    } else {
      SND_CHECK(SameAll(now, last));  // no call -> nothing at all moved
    }
    // pending == current with a different state is impossible (same report = same state).
    if (pending == current) SND_CHECK(!changed);
    last = now;
    current = pending;
  }
  SND_CHECK(expectedCalls > 50u);
}

SND_TEST(IndepOutputDevice, ChangeWithoutCallbackIsDeliveredOnceAfterInstallation) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "First");
  snd_output_device_report b = Report(SND_DEVICE_KIND_SPEAKERS, 0, 0x3u, "Second");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Update();
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Update(2);
  // Without a callback only change_count may count; the query has the state.
  const snd_output_device_info q = Query(r.sys);
  SND_CHECK_EQ(q.change_count, 2u);
  SND_CHECK_EQ(std::strcmp(q.name, "Second"), 0);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  SND_CHECK_EQ(rec.calls.size(), 0u);  // not at installation, at the next update
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK(SameAll(rec.calls[0], q));
  r.Update(5);
  SND_CHECK_EQ(rec.calls.size(), 1u);
}

SND_TEST(IndepOutputDevice, NullClearsAndReinstallDeliversWhatWasMissed) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "A");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(snd_set_device_callback(r.sys, nullptr, nullptr), SND_OK);
  snd_output_device_report b = Report(SND_DEVICE_KIND_SPEAKERS, 0, 0x3u, "B");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Update(3);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  // Installed, cleared again before any update, installed again: delivered once now.
  InstallDevice(r.sys, &rec);
  SND_CHECK_EQ(snd_set_device_callback(r.sys, nullptr, nullptr), SND_OK);
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 1u);
  InstallDevice(r.sys, &rec);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(std::strcmp(rec.calls[1].name, "B"), 0);
  SND_CHECK_EQ(rec.calls[1].change_count, 2u);
  // Replacing the function: the new one gets the next change, the old one nothing.
  Recorder rec2;
  InstallDevice(r.sys, &rec2);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 2u);
  SND_REQUIRE_EQ(rec2.calls.size(), 1u);
  SND_CHECK_EQ(rec2.calls[0].change_count, 3u);
}

SND_TEST(IndepOutputDevice, SetCallbackIsOwnerThreadOnly) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  SND_CHECK_EQ(snd_set_device_callback(nullptr, &OnDevice, &rec), SND_ERR_INVALID_ARGUMENT);
  Recorder other;
  snd_result setRes = SND_OK;
  snd_result clearRes = SND_OK;
  snd_result reportRes = SND_ERR_NOT_IMPLEMENTED;
  std::thread t([&] {
    setRes = snd_set_device_callback(r.sys, &OnDevice, &other);
    clearRes = snd_set_device_callback(r.sys, nullptr, nullptr);
    snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "From thread");
    reportRes = snd_report_output_device(r.sys, &a);  // any thread
  });
  t.join();
  SND_CHECK_EQ(setRes, SND_ERR_WRONG_THREAD);
  SND_CHECK_EQ(clearRes, SND_ERR_WRONG_THREAD);
  SND_CHECK_EQ(reportRes, SND_OK);
  r.Update();
  // Neither the set nor the clear from the other thread took effect.
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(other.calls.size(), 0u);
  SND_CHECK_EQ(rec.offThread, 0u);
}

SND_TEST(IndepOutputDevice, CallbackIsIndependentOfSndCallbacks) {
  // No snd_callbacks at all.
  {
    MockRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    Recorder rec;
    InstallDevice(r.sys, &rec);
    r.Lost();
    r.Update();
    SND_REQUIRE_EQ(rec.calls.size(), 1u);
    SND_CHECK((rec.calls[0].flags & SND_DEVICE_INFO_LOST) != 0u);
  }
  // snd_callbacks with on_error == NULL (other members set).
  {
    MockRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    Recorder rec;
    snd_callbacks cb{};
    cb.user = &rec;
    cb.on_end = [](void*, snd_playback_handle, snd_end_reason, snd_end_detail) {};
    snd_set_callbacks(r.sys, &cb);
    InstallDevice(r.sys, &rec);
    snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "X");
    SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
    r.Update();
    SND_CHECK_EQ(rec.calls.size(), 1u);
    // Replacing snd_callbacks does not remove the device callback.
    snd_callbacks none{};
    snd_set_callbacks(r.sys, &none);
    snd_output_device_report b = Report(SND_DEVICE_KIND_SPEAKERS, 0, 0x3u, "Y");
    SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
    r.Update();
    SND_CHECK_EQ(rec.calls.size(), 2u);
  }
}

// ================================================================================================
// C1: LOST, CHANGED storms, order after the on_error device notices
// ================================================================================================

SND_TEST(IndepOutputDevice, LostIsNotifiedBeforeTheCallbackAndClearedByChanged) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallErrors(r.sys, &rec);
  InstallDevice(r.sys, &rec);
  snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, 0x3u, "Kept");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  r.Lost();
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  std::uint32_t lostNotices = 0;
  for (std::size_t k = 0; k < rec.errors.size(); ++k) {
    if (rec.errors[k].code == SND_ERR_NO_DEVICE && rec.errors[k].detail == SND_DEVICE_EVENT_LOST) {
      ++lostNotices;
      SND_CHECK(rec.errorSeq[k] < rec.callSeq[1]);  // on_error device notices first
    }
  }
  SND_CHECK_EQ(lostNotices, 1u);
  const snd_output_device_info& l = rec.calls[1];
  SND_CHECK_EQ(l.flags & SND_DEVICE_INFO_LOST, SND_DEVICE_INFO_LOST);
  SND_CHECK_EQ(l.kind, SND_DEVICE_KIND_HEADPHONES);  // other values = last known
  SND_CHECK_EQ(std::strcmp(l.name, "Kept"), 0);
  SND_CHECK_EQ(l.change_count, 2u);
  // A second LOST changes nothing in the state: on_error again, no device callback.
  r.Lost();
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 2u);
  // CHANGED clears LOST.
  r.Changed();
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_CHECK_EQ(rec.calls[2].flags & SND_DEVICE_INFO_LOST, 0u);
  SND_CHECK_EQ(rec.calls[2].kind, SND_DEVICE_KIND_HEADPHONES);
}

SND_TEST(IndepOutputDevice, LostChangedAndReportInOneUpdate) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallErrors(r.sys, &rec);
  InstallDevice(r.sys, &rec);
  // LOST then a report: one call, LOST set, the report's facts.
  r.Lost();
  snd_output_device_report a = Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH, 0x3u, "BT");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK((rec.calls[0].flags & SND_DEVICE_INFO_LOST) != 0u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES);
  // CHANGED (new rate), then LOST, then a report: LOST is the last device event -> set.
  r.Changed(0, 44100);
  r.Lost();
  snd_output_device_report b = Report(SND_DEVICE_KIND_SPEAKERS, 0, 0x3u, "Spk");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK((rec.calls[1].flags & SND_DEVICE_INFO_LOST) != 0u);
  SND_CHECK_EQ(rec.calls[1].sample_rate, 44100u);
  SND_CHECK_EQ(rec.calls[1].kind, SND_DEVICE_KIND_SPEAKERS);
  // Every on_error of that update came before the device callback.
  for (std::size_t k = 0; k < rec.errors.size(); ++k) SND_CHECK(rec.errorSeq[k] < rec.callSeq[1]);
  // The state is LOST now; LOST again then CHANGED of the same format: LOST cleared, one call.
  r.Lost();
  r.Changed();
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_CHECK_EQ(rec.calls[2].flags & SND_DEVICE_INFO_LOST, 0u);
  // LOST then CHANGED again from a clear state: net no change -> no call (on_error still once).
  const std::size_t errorsBefore = rec.errors.size();
  r.Lost();
  r.Changed();
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 3u);
  std::size_t lost = 0;
  for (std::size_t k = errorsBefore; k < rec.errors.size(); ++k) lost += rec.errors[k].code == SND_ERR_NO_DEVICE ? 1u : 0u;
  SND_CHECK_EQ(lost, 1u);
}

SND_TEST(IndepOutputDevice, RateChangeNoticeComesBeforeTheCallback) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallErrors(r.sys, &rec);
  InstallDevice(r.sys, &rec);
  r.Step(2);
  // The other-rate notice (D-95) is raised by the audio thread once it has served a period at the new rate;
  // wait until it is pending, so the notice and the device change belong to the same update.
  r.Changed(0, 44100);
  const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(20);
  while (r.sys->deviceEvents.rateMismatch.load() != 1u && std::chrono::steady_clock::now() < until) {
    r.device.Pump(1);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  SND_REQUIRE_EQ(r.sys->deviceEvents.rateMismatch.load(), 1u);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].sample_rate, 44100u);
  bool sawRate = false;
  for (std::size_t k = 0; k < rec.errors.size(); ++k) {
    if (rec.errors[k].code == SND_ERR_UNSUPPORTED) {
      sawRate = true;
      SND_CHECK(rec.errorSeq[k] < rec.callSeq[0]);
    }
  }
  SND_CHECK(sawRate);
}

SND_TEST(IndepOutputDevice, ChangedStormsCoalesce) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  // Same format only: no call.
  for (std::uint32_t k = 0; k < 1000u; ++k) r.Changed();
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 0u);
  // Alternating channel counts, ending at 6: one call with 6.
  for (std::uint32_t k = 0; k < 1001u; ++k) r.Changed((k % 2u) == 0u ? 6u : 2u);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].channels, 6u);
  SND_CHECK_EQ(rec.calls[0].change_count, 1u);
  // Ending where it started: no call.
  for (std::uint32_t k = 0; k < 1000u; ++k) r.Changed((k % 2u) == 0u ? 2u : 6u);
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 1u);
  // The system still renders on the new format.
  r.Step(4);
  SND_CHECK_EQ(r.refillTimeouts, 0u);
}

// ================================================================================================
// Inside the callback: report, query, clear
// ================================================================================================

SND_TEST(IndepOutputDevice, ReportFromInsideTheCallbackIsDeliveredByTheNextUpdate) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  rec.inside = [](Recorder* self, const snd_output_device_info* info) {
    if (self->insideCalls == 1u) {
      // Inside: the query equals what is being delivered.
      self->insideQuery.struct_size = kInfoSize;
      SND_CHECK_EQ(snd_get_output_device_info(self->sys, &self->insideQuery), SND_OK);
      SND_CHECK(SameAll(self->insideQuery, *info));
      snd_output_device_report y = Report(SND_DEVICE_KIND_SPEAKERS, 0, 0x3u, "From callback");
      self->insideResult = snd_report_output_device(self->sys, &y);
    }
  };
  InstallDevice(r.sys, &rec);
  snd_output_device_report x = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "X");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &x), SND_OK);
  r.Update();
  SND_CHECK_EQ(rec.insideResult, SND_OK);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.maxDepth, 1u);
  SND_CHECK_EQ(std::strcmp(Query(r.sys).name, "X"), 0);  // not applied in that update
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(std::strcmp(rec.calls[1].name, "From callback"), 0);
  SND_CHECK_EQ(rec.calls[1].change_count, 2u);
  r.Update(3);
  SND_CHECK_EQ(rec.calls.size(), 2u);
}

SND_TEST(IndepOutputDevice, CallbackMayClearItselfAndModifyItsCopy) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  rec.inside = [](Recorder* self, const snd_output_device_info* info) {
    // The callback gets a copy: scribbling over it must not change the state (const_cast is the game's sin).
    auto* w = const_cast<snd_output_device_info*>(info);
    w->kind = 99u;
    w->name[0] = 'Z';
    SND_CHECK_EQ(snd_set_device_callback(self->sys, nullptr, nullptr), SND_OK);
  };
  InstallDevice(r.sys, &rec);
  snd_output_device_report x = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "X");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &x), SND_OK);
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 1u);
  const snd_output_device_info q = Query(r.sys);
  SND_CHECK_EQ(q.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(std::strcmp(q.name, "X"), 0);
  snd_output_device_report y = Report(SND_DEVICE_KIND_SPEAKERS, 0, 0x3u, "Y");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &y), SND_OK);
  r.Update(2);
  SND_CHECK_EQ(rec.calls.size(), 1u);
}

// ================================================================================================
// L1: latency
// ================================================================================================

SND_TEST(IndepOutputDevice, DeviceLatencyIsReReadAfterChanged) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  r.Step(2);
  const float lat0 = StatsLatency(r.sys);
  // Without CHANGED the new value is not read (the refresh is event-driven).
  r.device.SetLatencySeconds(0.050);
  r.Update(2);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  SND_CHECK_EQ(Query(r.sys).output_latency_seconds, 0.010);
  r.Changed();
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].output_latency_seconds, 0.050);
  SND_CHECK_EQ(rec.calls[0].flags & SND_DEVICE_INFO_LATENCY_REPORTED, 0u);
  SND_CHECK_EQ(rec.calls[0].source, SND_DEVICE_INFO_SOURCE_NONE);
  r.Step(2);
  SND_CHECK_NEAR(StatsLatency(r.sys) - lat0, 0.040, 1e-4);
  // A host latency wins over the device's while reported; withdrawing it returns to the device's value.
  snd_output_device_report h = Report(0, 0, 0, nullptr, 0.200);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &h), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].output_latency_seconds, 0.200);
  SND_CHECK_EQ(rec.calls[1].flags & SND_DEVICE_INFO_LATENCY_REPORTED, SND_DEVICE_INFO_LATENCY_REPORTED);
  SND_CHECK_EQ(rec.calls[1].source, SND_DEVICE_INFO_SOURCE_HOST);
  r.Step(2);
  SND_CHECK_NEAR(StatsLatency(r.sys) - lat0, 0.190, 1e-4);
  // A device latency change while the host's is in effect: the host's stays.
  r.device.SetLatencySeconds(0.070);
  r.Changed();
  r.Update();
  SND_CHECK_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(Query(r.sys).output_latency_seconds, 0.200);
  snd_output_device_report w = Report(0, 0, 0, nullptr, -1.0);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &w), SND_OK);
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_CHECK_EQ(rec.calls[2].output_latency_seconds, 0.070);
  SND_CHECK_EQ(rec.calls[2].flags & SND_DEVICE_INFO_LATENCY_REPORTED, 0u);
  r.Step(2);
  SND_CHECK_NEAR(StatsLatency(r.sys) - lat0, 0.060, 1e-4);
}

SND_TEST(IndepOutputDevice, UnusableDeviceLatencyKeepsThePreviousValue) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  r.device.SetLatencySeconds(0.025);
  r.Changed();
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  const double bad[] = {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity(),
                        -std::numeric_limits<double>::infinity(), -0.5, 60.0, 1e9};
  for (double b : bad) {
    r.device.SetLatencySeconds(b);
    r.Changed();
    r.Update();
    const snd_output_device_info i = Query(r.sys);
    SND_CHECK_MSG(i.output_latency_seconds == 0.025, "device latency %g: query %g", b, i.output_latency_seconds);
  }
  SND_CHECK_EQ(rec.calls.size(), 1u);
  r.device.SetLatencySeconds(0.0);
  r.Changed();
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].output_latency_seconds, 0.0);
}

// ================================================================================================
// N1: the name never reaches a log line
// ================================================================================================

namespace {
struct LogCapture {
  std::mutex m;
  std::vector<std::string> formats;
  std::vector<std::uint64_t> args;
};
void SND_CALL OnLog(void* user, snd_log_level, const char* format, std::uint64_t a0, std::uint64_t a1) {
  auto* c = static_cast<LogCapture*>(user);
  std::lock_guard<std::mutex> lock(c->m);
  c->formats.emplace_back(format != nullptr ? format : "");
  c->args.push_back(a0);
  c->args.push_back(a1);
}
}  // namespace

SND_TEST(IndepOutputDevice, DeviceNameNeverReachesTheLog) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  LogCapture logs;
  snd_callbacks cb{};
  cb.user = &logs;
  cb.on_log = &OnLog;
  snd_set_callbacks(r.sys, &cb);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  const char* secret = "QXJ7 Jane Doe's AirPods";
  snd_output_device_report a = Report(SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_TRANSPORT_BLUETOOTH, 0x3u,
                                      secret, 0.15);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Step(2);
  // Also names that need sanitising, LOST and a CHANGED (paths that might log).
  snd_output_device_report b = Report(SND_DEVICE_KIND_HEADSET, 0, 0x3u, "QXJ7\x01\xFF\xE2\x80\xAE Jane");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Lost();
  r.Step(1);
  r.Changed(0, 44100);
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 3u);
  std::lock_guard<std::mutex> lock(logs.m);
  for (const std::string& f : logs.formats) {
    SND_CHECK_MSG(f.find("QXJ7") == std::string::npos && f.find("Jane") == std::string::npos, "log line: %s",
                  f.c_str());
  }
  for (std::uint64_t v : logs.args) {
    char bytes[9] = {};
    std::memcpy(bytes, &v, 8);
    SND_CHECK(std::strstr(bytes, "QXJ") == nullptr && std::strstr(bytes, "Jan") == nullptr);
  }
}

// ================================================================================================
// T1: threads
// ================================================================================================

namespace {
// Report number `i` of thread `t`: every field derives from (t, i), and the name encodes both.
snd_output_device_report ThreadReport(std::uint32_t t, std::uint32_t i) {
  static const std::uint32_t masks[] = {0x3u, 0x4u, 0x3Fu, 0x63Fu, 0x33u, 0x7u};
  char name[40];
  std::snprintf(name, sizeof(name), "T%u-%u", t, i);
  return Report(1u + (t * 5u + i) % 17u, (t + i) % 14u, masks[(t + i * 3u) % 6u], name,
                static_cast<double>((t * 13u + i) % 100u) * 0.001);
}
// Parses "T<t>-<i>"; false when the name is not one.
bool ParseThreadName(const char* n, std::uint32_t* t, std::uint32_t* i) {
  if (n[0] != 'T') return false;
  std::uint32_t a = 0;
  std::uint32_t b = 0;
  std::size_t k = 1;
  if (n[k] < '0' || n[k] > '9') return false;
  while (n[k] >= '0' && n[k] <= '9') a = a * 10u + static_cast<std::uint32_t>(n[k++] - '0');
  if (n[k++] != '-') return false;
  if (n[k] < '0' || n[k] > '9') return false;
  while (n[k] >= '0' && n[k] <= '9') b = b * 10u + static_cast<std::uint32_t>(n[k++] - '0');
  if (n[k] != '\0') return false;
  *t = a;
  *i = b;
  return true;
}
// The info is exactly what report (t, i) produces (no mixture of two reports).
bool ConsistentWithItsName(const snd_output_device_info& info) {
  std::uint32_t t = 0;
  std::uint32_t i = 0;
  if (!ParseThreadName(info.name, &t, &i)) return false;
  const snd_output_device_report rep = ThreadReport(t, i);
  return info.kind == rep.kind && info.transport == rep.transport && info.speaker_mask == rep.speaker_mask &&
         info.speaker_count == PopCount(rep.speaker_mask) && info.output_latency_seconds == rep.output_latency_seconds &&
         info.source == SND_DEVICE_INFO_SOURCE_HOST && info.struct_size == kInfoSize &&
         (info.flags & SND_DEVICE_INFO_LATENCY_REPORTED) != 0u;
}
struct ThreadRec {
  std::uint32_t calls = 0;
  std::uint32_t bad = 0;
  std::uint32_t lastCount = 0;
  std::uint32_t countJumps = 0;
};
void SND_CALL OnThreadDevice(void* user, const snd_output_device_info* info) {
  auto* r = static_cast<ThreadRec*>(user);
  ++r->calls;
  if (!ConsistentWithItsName(*info)) ++r->bad;
  if (info->change_count != r->lastCount + 1u) ++r->countJumps;
  r->lastCount = info->change_count;
}
}  // namespace

SND_TEST(IndepOutputDevice, ReportersQueryAndOwnerRaceWithoutTearing) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  ThreadRec rec;
  SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnThreadDevice, &rec), SND_OK);
  constexpr std::uint32_t kThreads = 4;
  constexpr std::uint32_t kReports = 3000;
  std::atomic<std::uint32_t> running{kThreads};
  std::atomic<std::uint32_t> reportErrors{0};
  std::atomic<bool> stopQuery{false};
  std::atomic<std::uint32_t> queries{0};
  std::atomic<std::uint32_t> tornQueries{0};
  // Every thread provably does a stated minimum of work, whatever the scheduler does (the test once ended
  // before the query thread had run at all: queries 0): the reporters start only after the query thread has
  // made its first query, the owner updates at least once after releasing them, and before the end the query
  // thread has made at least kMinQueries queries. Each wait is bounded and fails by name.
  constexpr std::uint32_t kMinQueries = 64;
  constexpr std::uint32_t kWaitSteps = 400000;  // x 50 us: a bound for a named failure, not a pacing
  std::atomic<bool> go{false};
  std::vector<std::thread> reporters;
  for (std::uint32_t t = 0; t < kThreads; ++t) {
    reporters.emplace_back([&, t] {
      while (!go.load()) std::this_thread::yield();
      for (std::uint32_t i = 0; i < kReports; ++i) {
        const snd_output_device_report rep = ThreadReport(t, i);
        if (snd_report_output_device(r.sys, &rep) != SND_OK) reportErrors.fetch_add(1);
      }
      running.fetch_sub(1);
    });
  }
  std::thread querier([&] {
    while (!stopQuery.load()) {
      snd_output_device_info q{};
      q.struct_size = kInfoSize;
      if (snd_get_output_device_info(r.sys, &q) != SND_OK) {
        tornQueries.fetch_add(1);
        continue;
      }
      // Before the first applied report the state is the create state; afterwards always one whole report.
      if (q.change_count != 0u && !ConsistentWithItsName(q)) tornQueries.fetch_add(1);
      queries.fetch_add(1);
    }
  });
  bool querierStarted = false;
  for (std::uint32_t i = 0; i < kWaitSteps && !querierStarted; ++i) {
    querierStarted = queries.load() >= 1u;
    if (!querierStarted) std::this_thread::sleep_for(std::chrono::microseconds(50));
  }
  SND_CHECK_MSG(querierStarted, "the query thread made no query before the reporters were to start");
  go.store(true);
  std::uint64_t updates = 0;
  do {
    snd_update(r.sys);  // returns while reporters spin: the owner never waits for them
    ++updates;
  } while (running.load() != 0u);
  for (std::thread& th : reporters) th.join();
  snd_update(r.sys);
  bool enoughQueries = false;
  for (std::uint32_t i = 0; i < kWaitSteps && !enoughQueries; ++i) {
    enoughQueries = queries.load() >= kMinQueries;
    if (!enoughQueries) std::this_thread::sleep_for(std::chrono::microseconds(50));
  }
  SND_CHECK_MSG(enoughQueries, "the query thread made %u queries, at least %u expected", queries.load(), kMinQueries);
  stopQuery.store(true);
  querier.join();
  SND_CHECK_EQ(reportErrors.load(), 0u);
  SND_CHECK_EQ(tornQueries.load(), 0u);
  SND_CHECK_EQ(rec.bad, 0u);
  SND_CHECK_EQ(rec.countJumps, 0u);
  SND_CHECK(rec.calls >= 1u);
  SND_CHECK(updates >= 1u);
  SND_CHECK(queries.load() >= kMinQueries);
  // The final state is the last report of one of the threads.
  const snd_output_device_info fin = Query(r.sys);
  SND_CHECK(ConsistentWithItsName(fin));
  std::uint32_t t = 0;
  std::uint32_t i = 0;
  SND_CHECK(ParseThreadName(fin.name, &t, &i));
  SND_CHECK_EQ(i, kReports - 1u);
  SND_CHECK_EQ(fin.change_count, rec.lastCount);
  std::printf("  owner updates during the race: %llu, callbacks: %u, queries: %u\n",
              static_cast<unsigned long long>(updates), rec.calls, queries.load());
}

SND_TEST(IndepOutputDevice, FrozenReporterDoesNotStallTheOwner) {
  MockRig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  InstallDevice(r.sys, &rec);
  snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "Frozen");
  SND_REQUIRE_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  // A reporter preempted between its odd and its even store (D-225: at most 8 read attempts per update).
  std::atomic<std::uint32_t>& seq = r.sys->hostReport.seq;
  const std::uint32_t even = seq.load();
  SND_REQUIRE(even != 0u && (even & 1u) == 0u);
  seq.store(even + 1u);
  const snd_output_device_info before = Query(r.sys);
  for (std::uint32_t k = 0; k < 50u; ++k) snd_update(r.sys);
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  SND_CHECK(SameAll(Query(r.sys), before));
  seq.store(even + 2u);  // the writer finishes
  r.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(std::strcmp(rec.calls[0].name, "Frozen"), 0);
  r.Update(3);
  SND_CHECK_EQ(rec.calls.size(), 1u);
}

// ================================================================================================
// D1: destroy
// ================================================================================================

SND_TEST(IndepOutputDevice, DestroyWithACallbackAndAPendingChangeCallsNothing) {
  Recorder rec;
  {
    MockRig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    InstallDevice(r.sys, &rec);
    snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "Pending");
    SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
    r.Lost();
    r.Changed(6);
  }  // snd_destroy
  SND_CHECK_EQ(rec.calls.size(), 0u);
}

SND_TEST(IndepOutputDevice, DestroyRightAfterAReporterThreadStops) {
  for (std::uint32_t round = 0; round < 5u; ++round) {
    ThreadRec rec;
    {
      MockRig r;
      SND_REQUIRE_EQ(r.created, SND_OK);
      SND_REQUIRE_EQ(snd_set_device_callback(r.sys, &OnThreadDevice, &rec), SND_OK);
      std::atomic<bool> stop{false};
      std::thread reporter([&] {
        std::uint32_t i = 0;
        while (!stop.load()) {
          const snd_output_device_report rep = ThreadReport(0, i++);
          snd_report_output_device(r.sys, &rep);
        }
      });
      for (std::uint32_t k = 0; k < 200u; ++k) snd_update(r.sys);
      stop.store(true);
      reporter.join();
      const std::uint32_t before = rec.calls;
      snd_destroy(r.sys);
      r.sys = nullptr;
      SND_CHECK_EQ(rec.calls, before);
      SND_CHECK_EQ(rec.bad, 0u);
    }
  }
}

// ================================================================================================
// P1: the built-in (PLATFORM) path through the factory seam and the fake device
// ================================================================================================

SND_TEST(IndepOutputDevice, PlatformFactsAtCreateAndReportUnsupported) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen = Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "Fake HP");
  setup.latencySeconds = 0.012;
  PlatformRig p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  SND_REQUIRE(p.fake != nullptr);
  SND_CHECK_EQ(setup.made.load(), 1u);
  const snd_output_device_info i = Query(p.sys);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(i.speaker_count, 2u);
  SND_CHECK_EQ(std::strcmp(i.name, "Fake HP"), 0);
  SND_CHECK_EQ(i.change_count, 0u);
  SND_CHECK_EQ(i.output_latency_seconds, 0.012);
  SND_CHECK_EQ(i.channels, 2u);
  SND_CHECK_EQ(i.sample_rate, 48000u);
  SND_CHECK_EQ(i.flags, 0u);
  Recorder rec;
  InstallDevice(p.sys, &rec);
  p.Update(3);
  SND_CHECK_EQ(rec.calls.size(), 0u);  // the create state is not delivered
  snd_output_device_report rep = Report(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, "Host TV", 0.1);
  SND_CHECK_EQ(snd_report_output_device(p.sys, &rep), SND_ERR_UNSUPPORTED);
  p.Update(2);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  SND_CHECK(SameAll(Query(p.sys), i));
}

SND_TEST(IndepOutputDevice, PlatformPublishAndChangedDriveTheRefresh) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen = Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "Fake HP");
  PlatformRig p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  SND_REQUIRE(p.fake != nullptr);
  Recorder rec;
  InstallErrors(p.sys, &rec);
  InstallDevice(p.sys, &rec);
  // Publish + CHANGED -> one call at the next update.
  SND_CHECK(p.fake->Publish(Facts(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, "Living room TV")));
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(rec.calls[0].speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(rec.calls[0].speaker_count, 6u);
  SND_CHECK_EQ(rec.calls[0].change_count, 1u);
  SND_CHECK_EQ(rec.calls[0].source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(std::strcmp(rec.calls[0].name, "Living room TV"), 0);
  SND_CHECK(SameAll(Query(p.sys), rec.calls[0]));
  // The identical info again + CHANGED: no call.
  SND_CHECK(!p.fake->Publish(Facts(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, "Living room TV")));
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Update(2);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  // A publish without CHANGED waits for the next CHANGED (event-driven, not polled).
  SND_CHECK(p.fake->Publish(Facts(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, 0x3u, "Desk speakers",
                                  SND_DEVICE_INFO_MULTIPLE_OUTPUTS)));
  p.Update(5);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(Query(p.sys).kind, SND_DEVICE_KIND_HDMI);
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK((rec.calls[1].flags & SND_DEVICE_INFO_MULTIPLE_OUTPUTS) != 0u);
  SND_CHECK_EQ(rec.calls[1].change_count, 2u);
  // CHANGED without a new publish but a new format: one call, the facts unchanged.
  p.fake->Emit(snd::DeviceEventKind::Changed, 6, 0, 0);
  p.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_CHECK_EQ(rec.calls[2].channels, 6u);
  SND_CHECK_EQ(rec.calls[2].kind, SND_DEVICE_KIND_SPEAKERS);
  // Latency follows after CHANGED.
  p.fake->SetLatencySeconds(0.080);
  p.Update();
  SND_CHECK_EQ(rec.calls.size(), 3u);
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 4u);
  SND_CHECK_EQ(rec.calls[3].output_latency_seconds, 0.080);
  SND_CHECK_EQ(rec.calls[3].flags & SND_DEVICE_INFO_LATENCY_REPORTED, 0u);
  // LOST: on_error first, then the callback with LOST and the facts kept.
  p.fake->Emit(snd::DeviceEventKind::Lost);
  p.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 5u);
  SND_CHECK((rec.calls[4].flags & SND_DEVICE_INFO_LOST) != 0u);
  SND_CHECK_EQ(rec.calls[4].kind, SND_DEVICE_KIND_SPEAKERS);
  bool sawLost = false;
  for (std::size_t k = 0; k < rec.errors.size(); ++k) {
    if (rec.errors[k].code == SND_ERR_NO_DEVICE) {
      sawLost = true;
      SND_CHECK(rec.errorSeq[k] < rec.callSeq[4]);
    }
  }
  SND_CHECK(sawLost);
  // Height speakers through the backend's mask.
  SND_CHECK(p.fake->Publish(Facts(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_DISPLAYPORT, 0x63Fu | 0x5000u, "Atmos")));
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Update();
  SND_REQUIRE_EQ(rec.calls.size(), 6u);
  SND_CHECK_EQ(rec.calls[5].speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_7);
  SND_CHECK_EQ(rec.calls[5].speaker_count, 10u);
  SND_CHECK((rec.calls[5].flags & SND_DEVICE_INFO_HEIGHT_SPEAKERS) != 0u);
  SND_CHECK_EQ(rec.calls[5].flags & SND_DEVICE_INFO_LOST, 0u);
  SND_CHECK_EQ(snd_report_output_device(p.sys, nullptr), SND_ERR_INVALID_ARGUMENT);
}

SND_TEST(IndepOutputDevice, PlatformBackendThatNeverPublishes) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = false;
  PlatformRig p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  const snd_output_device_info i = Query(p.sys);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(i.name[0], '\0');
  SND_CHECK_EQ(i.change_count, 0u);
  snd_output_device_report rep = Report(SND_DEVICE_KIND_HEADPHONES, 0, 0x3u, "Host");
  SND_CHECK_EQ(snd_report_output_device(p.sys, &rep), SND_ERR_UNSUPPORTED);
  Recorder rec;
  InstallDevice(p.sys, &rec);
  p.fake->Emit(snd::DeviceEventKind::Changed);
  p.Update(2);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  SND_CHECK(SameAll(Query(p.sys), i));
}

SND_TEST(IndepOutputDevice, PlatformPublisherQueryAndOwnerRace) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen = Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "HP");
  PlatformRig p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  SND_REQUIRE(p.fake != nullptr);
  ThreadRec rec;
  // Each published info is self-describing through its name (same encoding as the host reports, with
  // latency left to the device: checked separately below).
  struct Cb {
    static void SND_CALL Fn(void* user, const snd_output_device_info* info) {
      auto* r = static_cast<ThreadRec*>(user);
      ++r->calls;
      if (info->change_count != r->lastCount + 1u) ++r->countJumps;
      r->lastCount = info->change_count;
      std::uint32_t t = 0;
      std::uint32_t i = 0;
      if (!ParseThreadName(info->name, &t, &i)) {
        ++r->bad;
        return;
      }
      const snd_output_device_report e = ThreadReport(t, i);
      if (info->kind != e.kind || info->transport != e.transport || info->speaker_mask != e.speaker_mask ||
          info->source != SND_DEVICE_INFO_SOURCE_PLATFORM)
        ++r->bad;
    }
  };
  SND_REQUIRE_EQ(snd_set_device_callback(p.sys, &Cb::Fn, &rec), SND_OK);
  constexpr std::uint32_t kPublishes = 3000;
  std::atomic<bool> done{false};
  std::atomic<bool> stopQuery{false};
  std::atomic<std::uint32_t> torn{0};
  std::thread publisher([&] {
    for (std::uint32_t i = 0; i < kPublishes; ++i) {
      const snd_output_device_report e = ThreadReport(1, i);
      p.fake->Publish(Facts(e.kind, e.transport, e.speaker_mask, e.name));
      p.fake->Emit(snd::DeviceEventKind::Changed);
    }
    done.store(true);
  });
  std::thread querier([&] {
    while (!stopQuery.load()) {
      snd_output_device_info q{};
      q.struct_size = kInfoSize;
      if (snd_get_output_device_info(p.sys, &q) != SND_OK) {
        torn.fetch_add(1);
        continue;
      }
      if (q.change_count == 0u) continue;
      std::uint32_t t = 0;
      std::uint32_t i = 0;
      if (!ParseThreadName(q.name, &t, &i)) {
        torn.fetch_add(1);
        continue;
      }
      const snd_output_device_report e = ThreadReport(t, i);
      if (q.kind != e.kind || q.transport != e.transport || q.speaker_mask != e.speaker_mask) torn.fetch_add(1);
    }
  });
  std::uint64_t updates = 0;
  while (!done.load()) {
    snd_update(p.sys);
    ++updates;
  }
  publisher.join();
  snd_update(p.sys);
  stopQuery.store(true);
  querier.join();
  SND_CHECK_EQ(torn.load(), 0u);
  SND_CHECK_EQ(rec.bad, 0u);
  SND_CHECK_EQ(rec.countJumps, 0u);
  const snd_output_device_info fin = Query(p.sys);
  std::uint32_t t = 0;
  std::uint32_t i = 0;
  SND_CHECK(ParseThreadName(fin.name, &t, &i));
  SND_CHECK_EQ(i, kPublishes - 1u);
  SND_CHECK(updates >= 1u);
}

SND_TEST(IndepOutputDevice, FactoryResetWhileASystemLivesThenDestroy) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen = Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "HP");
  {
    PlatformRig p(&setup);  // the factory is removed again right after snd_create
    SND_REQUIRE_EQ(p.created, SND_OK);
    Recorder rec;
    InstallDevice(p.sys, &rec);
    SND_CHECK(p.fake->Publish(Facts(SND_DEVICE_KIND_SPEAKERS, 0, 0x3u, "Later")));
    p.fake->Emit(snd::DeviceEventKind::Changed);
    p.Update();
    SND_CHECK_EQ(rec.calls.size(), 1u);
    SND_CHECK_EQ(Query(p.sys).source, SND_DEVICE_INFO_SOURCE_PLATFORM);
    SND_CHECK_EQ(setup.made.load(), 1u);
  }  // snd_destroy of a system whose device came from a factory no longer installed
}
