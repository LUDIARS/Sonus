// 1.3 output device facts through the C API (D-225, D-226, D-243, D-244): the query, the device-changed callback,
// the host report, the latency refresh and the built-in (PLATFORM) path with a fake backend.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "api_rig.hpp"
#include "device_info.hpp"
#include "fake_platform_device.hpp"
#include "snd/platform/cpu.hpp"
#include "system.hpp"

namespace {

using apitest::Rig;
using apitest::SmallConfig;
using snd::compose::DeviceInfoInputs;

snd_output_device_info Info(const snd_system* sys) {
  snd_output_device_info i = snd::MakeOutputDeviceInfo();
  SND_CHECK_EQ(snd_get_output_device_info(sys, &i), SND_OK);
  return i;
}

snd_output_device_report Report(std::uint32_t kind, std::uint32_t mask, const char* name, double latency = -1.0) {
  snd_output_device_report r;
  snd_output_device_report_init(&r);
  r.kind = kind;
  r.speaker_mask = mask;
  r.output_latency_seconds = latency;
  if (name != nullptr) std::memcpy(r.name, name, std::min<std::size_t>(std::strlen(name), SND_DEVICE_NAME_BYTES));
  return r;
}

bool Same(const snd_output_device_info& a, const snd_output_device_info& b) {
  return std::memcmp(&a, &b, sizeof(a)) == 0;
}

// Records the device callback and the order against on_error (shared sequence counter).
struct Recorder {
  snd_system* sys = nullptr;
  std::vector<snd_output_device_info> calls;
  std::vector<int> order;                 // 1 = on_error LOST, 2 = device callback
  int depth = 0;
  int maxDepth = 0;
  // Optional actions inside the callback.
  bool clearInside = false;
  bool queryInside = false;
  int reportInsideOnce = 0;  // > 0: report from inside the callback this many times
  snd_result reportResult = SND_ERR_INVALID_ARGUMENT;
  snd_result queryResult = SND_ERR_INVALID_ARGUMENT;
};

void SND_CALL OnDevice(void* user, const snd_output_device_info* info) {
  auto* r = static_cast<Recorder*>(user);
  ++r->depth;
  r->maxDepth = std::max(r->maxDepth, r->depth);
  r->calls.push_back(*info);
  r->order.push_back(2);
  if (r->queryInside) {
    snd_output_device_info q = snd::MakeOutputDeviceInfo();
    r->queryResult = snd_get_output_device_info(r->sys, &q);
  }
  if (r->reportInsideOnce > 0) {
    --r->reportInsideOnce;
    const snd_output_device_report rep = Report(SND_DEVICE_KIND_SPEAKERS, 0x3Fu, "Inside", 0.04);
    r->reportResult = snd_report_output_device(r->sys, &rep);
  }
  if (r->clearInside) snd_set_device_callback(r->sys, nullptr, nullptr);
  --r->depth;
}

void SND_CALL OnErrorSeq(void* user, snd_result code, std::uint32_t detail, std::uint64_t) {
  auto* r = static_cast<Recorder*>(user);
  if (code == SND_ERR_NO_DEVICE && detail == SND_DEVICE_EVENT_LOST) r->order.push_back(1);
}

void Install(snd_system* sys, Recorder* rec, bool withOnError = true) {
  rec->sys = sys;
  SND_CHECK_EQ(snd_set_device_callback(sys, &OnDevice, rec), SND_OK);
  if (withOnError) {
    snd_callbacks cb{};
    cb.user = rec;
    cb.on_error = &OnErrorSeq;
    SND_CHECK_EQ(snd_set_callbacks(sys, &cb), SND_OK);
  }
}

snd::DeviceEvent Ev(std::uint32_t kind, std::uint32_t channels = 0, std::uint32_t rate = 0) {
  snd::DeviceEvent e{};
  e.kind = kind;
  e.channels = channels;
  e.sample_rate = rate;
  return e;
}

float StatsLatency(snd_system* sys) {
  snd_stats s{};
  SND_CHECK_EQ(snd_get_stats(sys, &s), SND_OK);
  return s.output_latency_s;
}

// Steps until the published stats show `want` (the audio thread publishes them per block).
bool WaitStatsLatency(Rig& r, float want) {
  for (int i = 0; i < 64; ++i) {
    if (std::fabs(StatsLatency(r.sys) - want) < 1e-5f) return true;
    r.Step();
  }
  return false;
}

}  // namespace

// 1. The state right after snd_create (a game device nobody described).
SND_TEST(ApiOutputDevice, StateAfterCreate) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_device_info i = Info(r.sys);
  SND_CHECK_EQ(i.struct_size, static_cast<std::uint32_t>(sizeof(snd_output_device_info)));
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_mask, 0u);
  SND_CHECK_EQ(i.speaker_count, 0u);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_NONE);
  SND_CHECK_EQ(i.channels, r.device.Channels());
  SND_CHECK_EQ(i.sample_rate, r.device.SampleRate());
  SND_CHECK_EQ(i.render_channels, 2u);
  SND_CHECK_EQ(i.output_latency_seconds, 0.010);
  SND_CHECK_EQ(i.change_count, 0u);
  SND_CHECK_EQ(i.flags, 0u);
  SND_CHECK_EQ(i.name[0], '\0');
}

// 2. Query argument checks and caller-sized structs (F14).
SND_TEST(ApiOutputDevice, QueryErrorsAndSizes) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_output_device_info i = snd::MakeOutputDeviceInfo();
  SND_CHECK_EQ(snd_get_output_device_info(nullptr, &i), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_get_output_device_info(r.sys, nullptr), SND_ERR_INVALID_ARGUMENT);
  for (std::uint32_t size : {0u, 8u, 180u, 183u}) {
    std::memset(&i, 0x5A, sizeof(i));
    i.struct_size = size;
    SND_CHECK_EQ(snd_get_output_device_info(r.sys, &i), SND_ERR_INVALID_ARGUMENT);
    SND_CHECK_EQ(i.struct_size, size);
    SND_CHECK_EQ(i.kind, 0x5A5A5A5Au);  // nothing written
  }
  alignas(8) unsigned char big[192];
  std::memset(big, 0xAB, sizeof(big));
  const std::uint32_t size = 192;
  std::memcpy(big, &size, sizeof(size));
  SND_CHECK_EQ(snd_get_output_device_info(r.sys, reinterpret_cast<snd_output_device_info*>(big)), SND_OK);
  std::uint32_t after = 0;
  std::memcpy(&after, big, sizeof(after));
  SND_CHECK_EQ(after, 192u);
  for (std::size_t k = 184; k < 192; ++k) SND_CHECK_EQ(big[k], 0xABu);
  snd_output_device_info got{};
  std::memcpy(&got, big, sizeof(got));
  got.struct_size = static_cast<std::uint32_t>(sizeof(got));
  SND_CHECK(Same(got, Info(r.sys)));
  // The C++ wrapper.
  snd::OutputDeviceInfo w = snd::MakeOutputDeviceInfo();
  SND_CHECK(snd::GetOutputDeviceInfo(r.sys, &w) == snd::Result::Ok);
}

// 3. A host report applies at the next update; the callback gets it once; latency feeds core.
SND_TEST(ApiOutputDevice, HostReportHeadphones) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  r.Step(2);
  const float lat0 = StatsLatency(r.sys);
  const snd_output_device_info before = Info(r.sys);
  const snd_output_device_report rep = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "Test HP", 0.02);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  SND_CHECK(Same(Info(r.sys), before));  // not before the update
  SND_CHECK_EQ(rec.calls.size(), 0u);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  const snd_output_device_info& c = rec.calls[0];
  SND_CHECK_EQ(c.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(c.speaker_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(c.speaker_count, 2u);
  SND_CHECK_EQ(c.flags, SND_DEVICE_INFO_LATENCY_REPORTED);
  SND_CHECK_EQ(c.source, SND_DEVICE_INFO_SOURCE_HOST);
  SND_CHECK_EQ(c.change_count, 1u);
  SND_CHECK_EQ(c.output_latency_seconds, 0.02);
  SND_CHECK_EQ(std::string(c.name), std::string("Test HP"));
  SND_CHECK(Same(Info(r.sys), c));
  SND_CHECK(WaitStatsLatency(r, lat0 + 0.01f));
  SND_CHECK_EQ(rec.calls.size(), 1u);
}

// 4. Android raw values fill the fields the host left 0.
SND_TEST(ApiOutputDevice, AndroidRawValues) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  struct Case {
    std::uint32_t kind;
    std::int32_t type;
    std::uint32_t mask;
    std::uint32_t wantKind, wantLayout;
  };
  const Case cases[] = {
      {0u, 8, 0u, SND_DEVICE_KIND_BLUETOOTH, SND_SPEAKER_LAYOUT_UNKNOWN},
      {0u, 26, 0xCu, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_SPEAKER_LAYOUT_STEREO},  // BLE_HEADSET
      {0u, 8, 0x4u, SND_DEVICE_KIND_BLUETOOTH, SND_SPEAKER_LAYOUT_MONO},  // CHANNEL_OUT_MONO alone
      {0u, 9999, 0u, SND_DEVICE_KIND_UNKNOWN, SND_SPEAKER_LAYOUT_UNKNOWN},
      {SND_DEVICE_KIND_HEADPHONES, 8, 0u, SND_DEVICE_KIND_HEADPHONES, SND_SPEAKER_LAYOUT_UNKNOWN},
  };
  for (const Case& k : cases) {
    snd_output_device_report rep = Report(k.kind, 0u, "A");
    rep.raw_source = SND_DEVICE_RAW_ANDROID;
    rep.raw_type = k.type;
    rep.raw_channel_mask = k.mask;
    SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
    snd_update(r.sys);
    const snd_output_device_info i = Info(r.sys);
    SND_CHECK_EQ(i.kind, k.wantKind);
    SND_CHECK_EQ(i.transport, snd::platform::TransportFromAndroidDeviceType(k.type));
    SND_CHECK_EQ(i.speaker_layout, k.wantLayout);
    SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_HOST);
  }
  // The literal transports of the cases above, from the WP-02 tables as amended (STATUS.md 5).
  SND_CHECK_EQ(snd::platform::TransportFromAndroidDeviceType(8), SND_DEVICE_TRANSPORT_BLUETOOTH);
  SND_CHECK_EQ(snd::platform::TransportFromAndroidDeviceType(26), SND_DEVICE_TRANSPORT_BLUETOOTH_LE);
  SND_CHECK_EQ(snd::platform::TransportFromAndroidDeviceType(9999), SND_DEVICE_TRANSPORT_UNKNOWN);
  // Host transport and host mask win over the raw values.
  snd_output_device_report rep = Report(0u, 0x3Fu, "A");
  rep.transport = SND_DEVICE_TRANSPORT_USB;
  rep.raw_source = SND_DEVICE_RAW_ANDROID;
  rep.raw_type = 8;
  rep.raw_channel_mask = 0xCu;
  SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  snd_update(r.sys);
  snd_output_device_info i = Info(r.sys);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_BLUETOOTH);  // the field the host left 0
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_USB);
  SND_CHECK_EQ(i.speaker_mask, 0x3Fu);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
  // raw_source NONE: the raw values are ignored.
  rep = Report(0u, 0u, "B");
  rep.raw_source = SND_DEVICE_RAW_NONE;
  rep.raw_type = 8;
  rep.raw_channel_mask = 0xCu;
  SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  snd_update(r.sys);
  i = Info(r.sys);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_mask, 0u);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  // A raw mask with a bit Sonus has no speaker for: layout OTHER, the internal flag stays internal.
  rep = Report(0u, 0u, "C");
  rep.raw_source = SND_DEVICE_RAW_ANDROID;
  rep.raw_type = 8;
  rep.raw_channel_mask = 0xCu | 0x100000u;
  SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  snd_update(r.sys);
  i = Info(r.sys);
  SND_CHECK_EQ(i.speaker_mask, 0x3u);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_OTHER);
  SND_CHECK_EQ(i.flags & snd::platform::kDeviceInfoMaskUndefined, 0u);
  SND_CHECK_EQ(i.flags, 0u);
}

// 5. Invalid reports change nothing; a newer (longer) struct is read up to our size.
SND_TEST(ApiOutputDevice, InvalidReports) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  const snd_output_device_info before = Info(r.sys);
  const snd_output_device_report good = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "X", 0.02);
  SND_CHECK_EQ(snd_report_output_device(nullptr, &good), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_report_output_device(r.sys, nullptr), SND_ERR_INVALID_ARGUMENT);
  auto bad = [&](void (*edit)(snd_output_device_report&)) {
    snd_output_device_report b = good;
    edit(b);
    SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_ERR_INVALID_ARGUMENT);
  };
  bad([](snd_output_device_report& b) { b.struct_size = 0u; });
  bad([](snd_output_device_report& b) { b.struct_size = 164u; });
  bad([](snd_output_device_report& b) { b.struct_size = 167u; });
  bad([](snd_output_device_report& b) { b.kind = 18u; });
  bad([](snd_output_device_report& b) { b.transport = 14u; });
  bad([](snd_output_device_report& b) { b.raw_source = 2u; });
  bad([](snd_output_device_report& b) { b.speaker_mask = 0x40000u; });
  bad([](snd_output_device_report& b) { b.reserved = 1u; });
  bad([](snd_output_device_report& b) { b.output_latency_seconds = std::numeric_limits<double>::quiet_NaN(); });
  bad([](snd_output_device_report& b) { b.output_latency_seconds = std::numeric_limits<double>::infinity(); });
  bad([](snd_output_device_report& b) { b.output_latency_seconds = -std::numeric_limits<double>::infinity(); });
  bad([](snd_output_device_report& b) { b.output_latency_seconds = 60.0; });
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  SND_CHECK(Same(Info(r.sys), before));
  // 176 bytes: a newer caller; the tail is not ours.
  alignas(8) unsigned char longer[176];
  std::memset(longer, 0xCD, sizeof(longer));
  std::memcpy(longer, &good, sizeof(good));
  const std::uint32_t size = 176;
  std::memcpy(longer, &size, sizeof(size));
  SND_CHECK_EQ(snd_report_output_device(r.sys, reinterpret_cast<const snd_output_device_report*>(longer)), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(std::string(rec.calls[0].name), std::string("X"));
  // Latency boundaries that are accepted: just under 60, 0, and negative (= not reported).
  snd_output_device_report edge = good;
  edge.output_latency_seconds = 59.999;
  SND_CHECK_EQ(snd_report_output_device(r.sys, &edge), SND_OK);
  edge.output_latency_seconds = 0.0;
  SND_CHECK_EQ(snd_report_output_device(r.sys, &edge), SND_OK);
  edge.output_latency_seconds = -5.0;
  SND_CHECK_EQ(snd_report_output_device(r.sys, &edge), SND_OK);
  SND_CHECK(snd::ReportOutputDevice(r.sys, &edge) == snd::Result::Ok);
}

// 6. Coalescing: several reports between two updates = one call with the latest.
SND_TEST(ApiOutputDevice, ReportsCoalesce) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  const snd_output_device_report b = Report(SND_DEVICE_KIND_HDMI, 0x3Fu, "B");
  const snd_output_device_report c = Report(SND_DEVICE_KIND_SPEAKERS, 0x3u, "C");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &c), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(std::string(rec.calls[0].name), std::string("C"));
  SND_CHECK_EQ(rec.calls[0].change_count, 1u);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &c), SND_OK);  // identical
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(Info(r.sys).change_count, 1u);
  // A different one again: change_count strictly + 1.
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].change_count, 2u);
}

// 7. CHANGED re-reads the format; the same format is no change.
SND_TEST(ApiOutputDevice, ChangedEventFormat) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  const snd_output_device_info before = Info(r.sys);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED));
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED, 6u));
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  snd_output_device_info want = before;
  want.channels = 6u;
  want.change_count = 1u;
  SND_CHECK(Same(rec.calls[0], want));
}

// 8. LOST: on_error first, then the device callback with LOST; CHANGED clears it.
SND_TEST(ApiOutputDevice, LostOrderAndFlag) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_LOST));
  snd_update(r.sys);
  SND_REQUIRE_EQ(rec.order.size(), 2u);
  SND_CHECK_EQ(rec.order[0], 1);  // on_error(NO_DEVICE, LOST) exactly once
  SND_CHECK_EQ(rec.order[1], 2);  // then the device callback
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].flags & SND_DEVICE_INFO_LOST, SND_DEVICE_INFO_LOST);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_UNKNOWN);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED));
  snd_update(r.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].flags & SND_DEVICE_INFO_LOST, 0u);
  SND_CHECK_EQ(rec.order.size(), 3u);
}

// 9. Changes before the callback is installed are delivered once after installation.
SND_TEST(ApiOutputDevice, LateInstallDeliversOnce) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  // Nothing changed since create: installing delivers nothing.
  Recorder idle;
  SND_CHECK_EQ(snd_set_device_callback(r.sys, &OnDevice, &idle), SND_OK);
  r.Step(2);
  SND_CHECK_EQ(idle.calls.size(), 0u);
  SND_CHECK_EQ(snd_set_device_callback(r.sys, nullptr, nullptr), SND_OK);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  const snd_output_device_report b = Report(SND_DEVICE_KIND_HDMI, 0x3u, "B");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Step();
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Step();
  Recorder rec;
  rec.sys = r.sys;
  SND_CHECK_EQ(snd_set_device_callback(r.sys, &OnDevice, &rec), SND_OK);
  SND_CHECK_EQ(rec.calls.size(), 0u);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(rec.calls[0].change_count, 2u);
  r.Step(3);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(idle.calls.size(), 0u);
}

// 10. The device callback does not depend on snd_callbacks.
SND_TEST(ApiOutputDevice, WithoutCallbacks) {
  for (int variant = 0; variant < 2; ++variant) {
    Rig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    if (variant == 0) {
      SND_CHECK_EQ(snd_set_callbacks(r.sys, nullptr), SND_OK);
    } else {
      snd_callbacks cb{};  // installed, but no on_error
      cb.on_end = [](void*, snd_playback_handle, snd_end_reason, snd_end_detail) {};
      SND_CHECK_EQ(snd_set_callbacks(r.sys, &cb), SND_OK);
    }
    Recorder rec;
    Install(r.sys, &rec, false);
    r.device.EmitEvent(Ev(SND_DEVICE_EVENT_LOST));
    r.Step();
    SND_REQUIRE_EQ(rec.calls.size(), 1u);
    SND_CHECK_EQ(rec.calls[0].flags & SND_DEVICE_INFO_LOST, SND_DEVICE_INFO_LOST);
    const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
    SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
    r.Step();
    SND_CHECK_EQ(rec.calls.size(), 2u);
  }
}

// 11. snd_set_device_callback is owner-thread only.
SND_TEST(ApiOutputDevice, SetCallbackWrongThread) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_CHECK_EQ(snd_set_device_callback(nullptr, nullptr, nullptr), SND_ERR_INVALID_ARGUMENT);
  snd_result got = SND_OK;
  std::thread t([&] { got = snd_set_device_callback(r.sys, &OnDevice, nullptr); });
  t.join();
  SND_CHECK_EQ(got, SND_ERR_WRONG_THREAD);
  SND_CHECK(snd::SetDeviceCallback(r.sys, nullptr, nullptr) == snd::Result::Ok);
}

// 12. The device's own latency is re-read on CHANGED and feeds core.
SND_TEST(ApiOutputDevice, DeviceLatencyRefresh) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  r.Step(2);
  const float lat0 = StatsLatency(r.sys);
  r.device.SetLatencySeconds(0.05);
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 0u);  // event-driven, not polled
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED));
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].output_latency_seconds, 0.05);
  SND_CHECK_EQ(rec.calls[0].flags & SND_DEVICE_INFO_LATENCY_REPORTED, 0u);
  SND_CHECK(WaitStatsLatency(r, lat0 + 0.04f));
  // An unusable device value keeps the previous one.
  r.device.SetLatencySeconds(std::numeric_limits<double>::quiet_NaN());
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED));
  r.Step();
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(Info(r.sys).output_latency_seconds, 0.05);
  // A host latency wins over the device's; a report without latency falls back to the device.
  r.device.SetLatencySeconds(0.03);
  const snd_output_device_report h = Report(0u, 0u, "", 0.2);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &h), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].output_latency_seconds, 0.2);
  SND_CHECK_EQ(rec.calls[1].flags, SND_DEVICE_INFO_LATENCY_REPORTED);
  const snd_output_device_report n = Report(0u, 0u, "", -1.0);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &n), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_CHECK_EQ(rec.calls[2].output_latency_seconds, 0.03);
  SND_CHECK_EQ(rec.calls[2].flags, 0u);
}

// 13. Concurrent reporters and a query thread while the owner updates: never a mixture.
SND_TEST(ApiOutputDevice, ConcurrentReportsNeverMix) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  constexpr int kReports = 10000;
  constexpr int kReporters = 4;
  // Reporter t: kind and latency follow t, the name carries t and a counter.
  auto consistent = [](const snd_output_device_info& i) {
    if (i.source == SND_DEVICE_INFO_SOURCE_NONE) return i.kind == 0u && i.name[0] == '\0';
    if (i.name[0] != 'T' || i.name[1] < '0' || i.name[1] >= '0' + kReporters) return false;
    const std::uint32_t t = static_cast<std::uint32_t>(i.name[1] - '0');
    return i.kind == t + 1u && i.output_latency_seconds == 0.01 * double(t + 1u) && i.speaker_mask == (1u << t);
  };
  std::atomic<int> running{kReporters};
  std::atomic<bool> stopQuery{false};
  std::atomic<int> badQueries{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < kReporters; ++t) {
    threads.emplace_back([&, t] {
      for (int k = 0; k < kReports; ++k) {
        const std::string name = "T" + std::to_string(t) + "-" + std::to_string(k);
        const snd_output_device_report rep =
            Report(static_cast<std::uint32_t>(t) + 1u, 1u << t, name.c_str(), 0.01 * double(t + 1));
        if (snd_report_output_device(r.sys, &rep) != SND_OK) badQueries.fetch_add(1000000);
      }
      running.fetch_sub(1);
    });
  }
  std::thread q([&] {
    while (!stopQuery.load()) {
      snd_output_device_info i = snd::MakeOutputDeviceInfo();
      if (snd_get_output_device_info(r.sys, &i) != SND_OK || !consistent(i)) badQueries.fetch_add(1);
    }
  });
  while (running.load() != 0) snd_update(r.sys);
  for (std::thread& t : threads) t.join();
  snd_update(r.sys);
  stopQuery.store(true);
  q.join();
  SND_CHECK_EQ(badQueries.load(), 0);
  SND_CHECK(!rec.calls.empty());
  for (std::size_t k = 0; k < rec.calls.size(); ++k) {
    SND_CHECK(consistent(rec.calls[k]));
    SND_CHECK_EQ(rec.calls[k].change_count, static_cast<std::uint32_t>(k + 1u));  // + 1 per delivery
  }
  const snd_output_device_info last = Info(r.sys);
  SND_CHECK(consistent(last));
  SND_CHECK_EQ(last.source, SND_DEVICE_INFO_SOURCE_HOST);
  // The last state is one reporter's final report (the slot is never left behind).
  const std::string nm(last.name);
  SND_CHECK(nm.size() > 3u && nm.substr(nm.find('-') + 1u) == std::to_string(kReports - 1));
}

// 14. Built-in silent devices (SILENT, MANUAL): nobody describes them; the host may.
SND_TEST(ApiOutputDevice, SilentAndManualAcceptReports) {
  for (snd_output_kind kind : {SND_OUTPUT_SILENT, SND_OUTPUT_MANUAL}) {
    snd_config c = SmallConfig();
    c.output_kind = kind;
    snd_system* sys = nullptr;
    SND_REQUIRE_EQ(snd_create(&c, nullptr, nullptr, &sys), SND_OK);
    snd_output_device_info i = Info(sys);
    SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_NONE);
    SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
    SND_CHECK_EQ(i.name[0], '\0');
    const snd_output_device_report rep = Report(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0x3u, "Phone");
    SND_CHECK_EQ(snd_report_output_device(sys, &rep), SND_OK);
    SND_CHECK_EQ(snd_update(sys), SND_OK);
    i = Info(sys);
    SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_HOST);
    SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
    snd_destroy(sys);
  }
}

// 15. Report names are sanitised.
SND_TEST(ApiOutputDevice, ReportNameSanitised) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_output_device_report rep = Report(SND_DEVICE_KIND_HEADPHONES, 0u, "Bad\xff\x01Name");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  snd_update(r.sys);
  snd_output_device_info i = Info(r.sys);
  SND_CHECK_EQ(i.flags & SND_DEVICE_INFO_NAME_REPLACED, SND_DEVICE_INFO_NAME_REPLACED);
  for (std::size_t k = 0; i.name[k] != '\0'; ++k) {
    SND_CHECK(static_cast<unsigned char>(i.name[k]) >= 0x20u && static_cast<unsigned char>(i.name[k]) != 0xFFu);
  }
  SND_CHECK_EQ(i.name[SND_DEVICE_NAME_BYTES - 1u], '\0');
  // 128 bytes without a NUL: truncated to 127.
  std::memset(rep.name, 'a', SND_DEVICE_NAME_BYTES);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
  snd_update(r.sys);
  i = Info(r.sys);
  SND_CHECK_EQ(std::strlen(i.name), 127u);
  SND_CHECK_EQ(i.flags & SND_DEVICE_INFO_NAME_TRUNCATED, SND_DEVICE_INFO_NAME_TRUNCATED);
  SND_CHECK_EQ(i.flags & SND_DEVICE_INFO_NAME_REPLACED, 0u);
}

// 16. The callback may clear itself and query.
SND_TEST(ApiOutputDevice, CallbackClearsItselfAndQueries) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  rec.clearInside = true;
  rec.queryInside = true;
  Install(r.sys, &rec);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  const snd_output_device_report b = Report(SND_DEVICE_KIND_HDMI, 0x3u, "B");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  r.Step();
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.queryResult, SND_OK);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 1u);
}

// Correction to FINAL 1.3 (D-225): a report from inside the device callback is accepted, does not
// recurse and is delivered by the following update.
SND_TEST(ApiOutputDevice, ReportFromInsideCallback) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  rec.reportInsideOnce = 1;
  Install(r.sys, &rec);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.reportResult, SND_OK);
  SND_CHECK_EQ(rec.maxDepth, 1);
  SND_CHECK_EQ(Info(r.sys).kind, SND_DEVICE_KIND_HEADPHONES);  // not applied inside the update
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(std::string(rec.calls[1].name), std::string("Inside"));
  SND_CHECK_EQ(rec.calls[1].change_count, 2u);
  SND_CHECK_EQ(rec.maxDepth, 1);
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_CHECK_EQ(rec.calls.size(), 2u);
}

// A pending report is not delivered by snd_destroy.
SND_TEST(ApiOutputDevice, DestroyDoesNotCallBack) {
  Recorder rec;
  {
    Rig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    Install(r.sys, &rec);
    const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
    SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
    r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED, 6u));
  }
  SND_CHECK_EQ(rec.calls.size(), 0u);
}

// 17. Pure functions.
SND_TEST(ApiOutputDevice, PureReportAllowedAndValidate) {
  SND_CHECK(!snd::compose::ReportAllowed(SND_DEVICE_INFO_SOURCE_PLATFORM));
  SND_CHECK(snd::compose::ReportAllowed(SND_DEVICE_INFO_SOURCE_NONE));
  SND_CHECK(snd::compose::ReportAllowed(SND_DEVICE_INFO_SOURCE_HOST));
  snd_output_device_report r;
  snd_output_device_report_init(&r);
  SND_CHECK_EQ(snd::compose::ValidateDeviceReport(r), SND_OK);
  auto v = [&](void (*edit)(snd_output_device_report&)) {
    snd_output_device_report b = r;
    edit(b);
    return snd::compose::ValidateDeviceReport(b);
  };
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.kind = SND_DEVICE_KIND_VIRTUAL; }), SND_OK);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.kind = SND_DEVICE_KIND_VIRTUAL + 1u; }), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.transport = SND_DEVICE_TRANSPORT_VIRTUAL; }), SND_OK);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.transport = SND_DEVICE_TRANSPORT_VIRTUAL + 1u; }),
               SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.raw_source = SND_DEVICE_RAW_ANDROID; }), SND_OK);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.raw_source = SND_DEVICE_RAW_ANDROID + 1u; }),
               SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.speaker_mask = SND_SPEAKER_MASK_DEFINED; }), SND_OK);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.speaker_mask = 0x80000000u; }), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.reserved = 0x80000000u; }), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.output_latency_seconds = 59.999999; }), SND_OK);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.output_latency_seconds = -1e300; }), SND_OK);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.struct_size = 167u; }), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(v([](snd_output_device_report& b) { b.struct_size = 0xFFFFFFFFu; }), SND_OK);
}

SND_TEST(ApiOutputDevice, PureBuildDeviceInfo) {
  DeviceInfoInputs in;
  in.facts.kind = SND_DEVICE_KIND_HDMI;
  in.facts.transport = SND_DEVICE_TRANSPORT_DISPLAYPORT;
  in.facts.speakerMask = 0x63Fu | SND_SPEAKER_TOP_FRONT_LEFT | SND_SPEAKER_TOP_FRONT_RIGHT;
  in.facts.flags = SND_DEVICE_INFO_NAME_TRUNCATED | snd::platform::kDeviceInfoMaskUndefined;
  std::memcpy(in.facts.name, "Monitor", 7);
  in.source = SND_DEVICE_INFO_SOURCE_PLATFORM;
  in.channels = 8;
  in.sampleRate = 48000;
  in.renderChannels = 2;
  in.latency = 0.03;
  in.lost = true;
  const snd_output_device_info o = snd::compose::BuildDeviceInfo(in);
  SND_CHECK_EQ(o.struct_size, 184u);
  SND_CHECK_EQ(o.kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(o.transport, SND_DEVICE_TRANSPORT_DISPLAYPORT);
  SND_CHECK_EQ(o.speaker_mask, 0x563Fu);
  SND_CHECK_EQ(o.speaker_layout, SND_SPEAKER_LAYOUT_OTHER);  // the undefined-mask flag
  SND_CHECK_EQ(o.speaker_count, 10u);
  SND_CHECK_EQ(o.channels, 8u);
  SND_CHECK_EQ(o.sample_rate, 48000u);
  SND_CHECK_EQ(o.render_channels, 2u);
  SND_CHECK_EQ(o.flags, SND_DEVICE_INFO_NAME_TRUNCATED | SND_DEVICE_INFO_HEIGHT_SPEAKERS | SND_DEVICE_INFO_LOST);
  SND_CHECK_EQ(o.output_latency_seconds, 0.03);
  SND_CHECK_EQ(o.change_count, 0u);
  SND_CHECK_EQ(o.source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(std::string(o.name), std::string("Monitor"));
  for (std::size_t k = 7; k < SND_DEVICE_NAME_BYTES; ++k) SND_CHECK_EQ(o.name[k], '\0');
  // Without the undefined flag the same bed is SURROUND_7.
  DeviceInfoInputs in7 = in;
  in7.facts.flags = 0;
  SND_CHECK_EQ(snd::compose::BuildDeviceInfo(in7).speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_7);
  // All zero: unknown.
  const snd_output_device_info z = snd::compose::BuildDeviceInfo(DeviceInfoInputs{});
  SND_CHECK_EQ(z.kind, 0u);
  SND_CHECK_EQ(z.speaker_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(z.source, SND_DEVICE_INFO_SOURCE_NONE);
  SND_CHECK_EQ(z.flags, 0u);
  SND_CHECK_EQ(z.name[0], '\0');
  DeviceInfoInputs rep;
  rep.latencyReported = true;
  rep.facts.flags = SND_DEVICE_INFO_MULTIPLE_OUTPUTS | SND_DEVICE_INFO_NAME_REPLACED | 0x100u;  // 0x100: not passed
  SND_CHECK_EQ(snd::compose::BuildDeviceInfo(rep).flags,
               SND_DEVICE_INFO_LATENCY_REPORTED | SND_DEVICE_INFO_MULTIPLE_OUTPUTS | SND_DEVICE_INFO_NAME_REPLACED);
  // SameDeviceState ignores change_count only.
  snd_output_device_info a = o, b = o;
  b.change_count = 7;
  SND_CHECK(snd::compose::SameDeviceState(a, b));
  b.name[127] = 'x';
  SND_CHECK(!snd::compose::SameDeviceState(a, b));
  b = o;
  b.output_latency_seconds = 0.0300001;
  SND_CHECK(!snd::compose::SameDeviceState(a, b));
  b = o;
  b.flags ^= SND_DEVICE_INFO_LOST;
  SND_CHECK(!snd::compose::SameDeviceState(a, b));
  b = o;
  b.source = SND_DEVICE_INFO_SOURCE_HOST;
  SND_CHECK(!snd::compose::SameDeviceState(a, b));
}

// 18. The built-in (PLATFORM) path end to end: backend publish -> CHANGED -> refresh -> callback.
namespace {
struct PlatformSystem {
  explicit PlatformSystem(apitest::FakeDeviceSetup* setup) {
    apitest::ScopedFakeFactory f(setup);
    snd_config c = SmallConfig();
    c.output_kind = SND_OUTPUT_PLATFORM;
    created = snd_create(&c, nullptr, nullptr, &sys);
    dev = setup->created.load();
  }
  ~PlatformSystem() { snd_destroy(sys); }
  PlatformSystem(const PlatformSystem&) = delete;
  PlatformSystem& operator=(const PlatformSystem&) = delete;
  snd_system* sys = nullptr;
  apitest::FakePlatformDevice* dev = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
};

snd::platform::DeviceInfo Facts(std::uint32_t kind, std::uint32_t transport, std::uint32_t mask, const char* name) {
  snd::platform::DeviceInfo f{};
  f.kind = kind;
  f.transport = transport;
  f.speakerMask = mask;
  std::memcpy(f.name, name, std::strlen(name));
  return f;
}
}  // namespace

SND_TEST(ApiOutputDevice, PlatformPathEndToEnd) {
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen = Facts(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, 0x3u, "Fake HP");
  PlatformSystem p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  SND_REQUIRE(p.dev != nullptr);
  Recorder rec;
  Install(p.sys, &rec);
  snd_output_device_info i = Info(p.sys);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(std::string(i.name), std::string("Fake HP"));
  SND_CHECK_EQ(i.change_count, 0u);
  SND_CHECK_EQ(i.output_latency_seconds, 0.010);
  // Sonus's own backend is the device: the host may not report.
  const snd_output_device_report rep = Report(SND_DEVICE_KIND_HDMI, 0x3u, "Host");
  SND_CHECK_EQ(snd_report_output_device(p.sys, &rep), SND_ERR_UNSUPPORTED);
  snd_update(p.sys);
  SND_CHECK(Same(Info(p.sys), i));
  SND_CHECK_EQ(rec.calls.size(), 0u);
  // Route change to HDMI 5.1.
  SND_CHECK(p.dev->Publish(Facts(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, "TV")));
  p.dev->Emit(snd::DeviceEventKind::Changed);
  snd_update(p.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(rec.calls[0].speaker_layout, SND_SPEAKER_LAYOUT_SURROUND_5);
  SND_CHECK_EQ(rec.calls[0].change_count, 1u);
  // The identical info again: no change.
  SND_CHECK(!p.dev->Publish(Facts(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, 0x3Fu, "TV")));
  p.dev->Emit(snd::DeviceEventKind::Changed);
  snd_update(p.sys);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  // A publish without an event is not seen until the next CHANGED.
  SND_CHECK(p.dev->Publish(Facts(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, 0x3u, "USB")));
  snd_update(p.sys);
  snd_update(p.sys);
  SND_CHECK_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(Info(p.sys).kind, SND_DEVICE_KIND_HDMI);
  p.dev->Emit(snd::DeviceEventKind::Changed);
  snd_update(p.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].kind, SND_DEVICE_KIND_SPEAKERS);
  // LOST: on_error, then the callback with LOST and the kind unchanged.
  rec.order.clear();
  p.dev->Emit(snd::DeviceEventKind::Lost);
  snd_update(p.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_REQUIRE_EQ(rec.order.size(), 2u);
  SND_CHECK_EQ(rec.order[0], 1);
  SND_CHECK_EQ(rec.order[1], 2);
  SND_CHECK_EQ(rec.calls[2].flags & SND_DEVICE_INFO_LOST, SND_DEVICE_INFO_LOST);
  SND_CHECK_EQ(rec.calls[2].kind, SND_DEVICE_KIND_SPEAKERS);
  // Latency follows the backend on CHANGED.
  p.dev->SetLatencySeconds(0.07);
  p.dev->Emit(snd::DeviceEventKind::Changed);
  snd_update(p.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 4u);
  SND_CHECK_EQ(rec.calls[3].output_latency_seconds, 0.07);
  SND_CHECK_EQ(rec.calls[3].flags & (SND_DEVICE_INFO_LOST | SND_DEVICE_INFO_LATENCY_REPORTED), 0u);
  // Format change through the backend.
  p.dev->Emit(snd::DeviceEventKind::Changed, 6u, 0u, 0u);
  snd_update(p.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 5u);
  SND_CHECK_EQ(rec.calls[4].channels, 6u);
  SND_CHECK_EQ(setup.made.load(), 1u);
}

SND_TEST(ApiOutputDevice, PlatformPathNeverPublished) {
  apitest::FakeDeviceSetup setup;
  PlatformSystem p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  const snd_output_device_info i = Info(p.sys);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(i.name[0], '\0');
  const snd_output_device_report rep = Report(SND_DEVICE_KIND_HDMI, 0x3u, "Host");
  SND_CHECK_EQ(snd_report_output_device(p.sys, &rep), SND_ERR_UNSUPPORTED);
}

// The Web Audio backend (D-220) is one of Sonus's own backends that never publishes: the browser
// does not name the device, so everything it could say stays unknown.
SND_TEST(ApiOutputDevice, WebAudioBackendIsPlatformAndUnknown) {
  apitest::FakeDeviceSetup setup;
  setup.backend = snd::platform::OutputBackend::WebAudio;
  PlatformSystem p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  const snd_output_device_info i = Info(p.sys);
  SND_CHECK_EQ(i.source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(i.kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(i.transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_layout, SND_SPEAKER_LAYOUT_UNKNOWN);
  SND_CHECK_EQ(i.speaker_mask, 0u);
  SND_CHECK_EQ(i.name[0], '\0');
  SND_CHECK_EQ(i.flags & SND_DEVICE_INFO_LATENCY_REPORTED, 0u);
  const snd_output_device_report rep = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "Host");
  SND_CHECK_EQ(snd_report_output_device(p.sys, &rep), SND_ERR_UNSUPPORTED);
}

// The factory only serves output_kind PLATFORM without a game device; removing it while a system
// made through it is alive does not disturb its destruction.
SND_TEST(ApiOutputDevice, FactoryScopeAndReset) {
  apitest::FakeDeviceSetup setup;
  snd_system* sys = nullptr;
  {
    apitest::ScopedFakeFactory f(&setup);
    snd_config c = SmallConfig();
    c.output_kind = SND_OUTPUT_SILENT;
    SND_REQUIRE_EQ(snd_create(&c, nullptr, nullptr, &sys), SND_OK);
    SND_CHECK_EQ(setup.made.load(), 0u);
    SND_CHECK_EQ(Info(sys).source, SND_DEVICE_INFO_SOURCE_NONE);
    snd_destroy(sys);
    {
      Rig r;  // a game device
      SND_REQUIRE_EQ(r.created, SND_OK);
      SND_CHECK_EQ(setup.made.load(), 0u);
    }
    c.output_kind = SND_OUTPUT_PLATFORM;
    SND_REQUIRE_EQ(snd_create(&c, nullptr, nullptr, &sys), SND_OK);
    SND_CHECK_EQ(setup.made.load(), 1u);
  }
  SND_CHECK_EQ(Info(sys).source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(snd_update(sys), SND_OK);
  snd_destroy(sys);
}

// The PLATFORM path under threads: an "OS thread" publishes and posts while the owner updates and
// a third thread queries (run under TSan).
SND_TEST(ApiOutputDevice, PlatformPathThreads) {
  apitest::FakeDeviceSetup setup;
  PlatformSystem p(&setup);
  SND_REQUIRE_EQ(p.created, SND_OK);
  Recorder rec;
  Install(p.sys, &rec);
  std::atomic<bool> done{false};
  std::atomic<int> bad{0};
  constexpr int kChanges = 2000;
  std::thread os([&] {
    for (int k = 0; k < kChanges; ++k) {
      const std::uint32_t kind = (k & 1) != 0 ? SND_DEVICE_KIND_HDMI : SND_DEVICE_KIND_HEADPHONES;
      const char* name = (k & 1) != 0 ? "TV" : "HP";
      p.dev->Publish(Facts(kind, 0u, 0x3u, name));
      p.dev->Emit((k % 7) == 3 ? snd::DeviceEventKind::Lost : snd::DeviceEventKind::Changed);
    }
    p.dev->Publish(Facts(SND_DEVICE_KIND_SPEAKERS, 0u, 0x3u, "END"));
    p.dev->Emit(snd::DeviceEventKind::Changed);
    done.store(true);
  });
  std::thread q([&] {
    while (!done.load()) {
      snd_output_device_info i = snd::MakeOutputDeviceInfo();
      if (snd_get_output_device_info(p.sys, &i) != SND_OK) bad.fetch_add(1);
      const std::string n(i.name);
      if (!((i.kind == 0u && n.empty()) || (i.kind == SND_DEVICE_KIND_HDMI && n == "TV") ||
            (i.kind == SND_DEVICE_KIND_HEADPHONES && n == "HP") || (i.kind == SND_DEVICE_KIND_SPEAKERS && n == "END"))) {
        bad.fetch_add(1);
      }
    }
  });
  while (!done.load()) snd_update(p.sys);
  os.join();
  q.join();
  snd_update(p.sys);
  SND_CHECK_EQ(bad.load(), 0);
  const snd_output_device_info last = Info(p.sys);
  SND_CHECK_EQ(last.kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(last.flags & SND_DEVICE_INFO_LOST, 0u);
  SND_REQUIRE(!rec.calls.empty());
  SND_CHECK_EQ(rec.calls.back().kind, SND_DEVICE_KIND_SPEAKERS);
  for (std::size_t k = 1; k < rec.calls.size(); ++k) {
    SND_CHECK(rec.calls[k].change_count > rec.calls[k - 1].change_count);
  }
}

// 19. The owner's read of the host report is bounded: a reporter frozen mid-write never stalls
// snd_update; the report is delivered once the write completes.
SND_TEST(ApiOutputDevice, BoundedOwnerRead) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  snd::compose::HostDeviceReportSlot& slot = r.sys->hostReport;
  const std::uint32_t even = slot.seq.load();
  SND_REQUIRE((even & 1u) == 0u && even != 0u);
  slot.seq.store(even + 1u);  // a writer "preempted" between the odd and the even store
  const snd_output_device_info before = Info(r.sys);
  for (int k = 0; k < 3; ++k) {
    const auto t0 = std::chrono::steady_clock::now();
    SND_CHECK_EQ(snd_update(r.sys), SND_OK);
    SND_CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(1));
    SND_CHECK(Same(Info(r.sys), before));
    SND_CHECK_EQ(rec.calls.size(), 0u);
  }
  slot.seq.store(even + 2u);  // the write completes
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_CHECK_EQ(rec.calls.size(), 1u);
}

// A device latency core cannot use at create (NaN, negative, >= 60 s) is fed to core as 0, the
// value the query shows; a later usable 0.0 (device or host) and 0.02 keep both in agreement.
SND_TEST(ApiOutputDevice, UnusableLatencyAtCreate) {
  const snd_config cfg = SmallConfig();
  const float ahead = static_cast<float>(double(cfg.render_ahead_blocks) * cfg.block_size / cfg.sample_rate);
  for (double bad : {std::numeric_limits<double>::quiet_NaN(), -0.5, 70.0}) {
    snd::mock::NullDeviceConfig dc;
    dc.latencySeconds = bad;
    Rig r(SmallConfig(), dc);
    SND_REQUIRE_EQ(r.created, SND_OK);
    Recorder rec;
    Install(r.sys, &rec);
    SND_CHECK_EQ(Info(r.sys).output_latency_seconds, 0.0);
    r.Step(2);
    SND_CHECK(WaitStatsLatency(r, ahead));
    // The device now says 0.0: no change for the query, core still agrees.
    r.device.SetLatencySeconds(0.0);
    r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED));
    r.Step();
    SND_CHECK_EQ(Info(r.sys).output_latency_seconds, 0.0);
    SND_CHECK(WaitStatsLatency(r, ahead));
    // A host report of exactly 0.0: accepted, LATENCY_REPORTED, still 0 in both.
    const snd_output_device_report h0 = Report(0u, 0u, "", 0.0);
    SND_CHECK_EQ(snd_report_output_device(r.sys, &h0), SND_OK);
    r.Step();
    SND_REQUIRE_EQ(rec.calls.size(), 1u);
    SND_CHECK_EQ(rec.calls[0].output_latency_seconds, 0.0);
    SND_CHECK_EQ(rec.calls[0].flags, SND_DEVICE_INFO_LATENCY_REPORTED);
    SND_CHECK(WaitStatsLatency(r, ahead));
    // 0.02 from the host: both follow.
    const snd_output_device_report h2 = Report(0u, 0u, "", 0.02);
    SND_CHECK_EQ(snd_report_output_device(r.sys, &h2), SND_OK);
    r.Step();
    SND_CHECK_EQ(Info(r.sys).output_latency_seconds, 0.02);
    SND_CHECK(WaitStatsLatency(r, ahead + 0.02f));
  }
}

// The slot's sequence wraps after 2^31 reports: it must never publish 0 ("never reported").
SND_TEST(ApiOutputDevice, ReportSequenceWrap) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  r.sys->hostReport.seq.store(0xFFFFFFFCu);  // as after 2^31 - 2 reports
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  const snd_output_device_report b = Report(SND_DEVICE_KIND_HDMI, 0x3Fu, "B");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  SND_CHECK_EQ(r.sys->hostReport.seq.load(), 0xFFFFFFFEu);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &b), SND_OK);
  SND_CHECK_EQ(r.sys->hostReport.seq.load(), 2u);  // 0 skipped
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].source, SND_DEVICE_INFO_SOURCE_HOST);
  SND_CHECK_EQ(rec.calls[0].kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  SND_CHECK_EQ(r.sys->hostReport.seq.load(), 4u);
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].kind, SND_DEVICE_KIND_HEADPHONES);
}

// A report made on the owner thread (inside the device callback) while another reporter holds the
// slot (preempted mid-copy) must not make snd_update wait: it is kept owner-private and applied
// by the next update.
SND_TEST(ApiOutputDevice, OwnerNeverSpinsOnReporter) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  rec.reportInsideOnce = 1;
  Install(r.sys, &rec);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  snd::compose::HostDeviceReportSlot& slot = r.sys->hostReport;
  slot.writer.store(1u);  // a reporter thread holds the slot
  // Watchdog: if the owner spins, the flag is freed after 3 s so the test ends (and fails).
  std::atomic<bool> stop{false};
  std::thread dog([&] {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!stop.load() && std::chrono::steady_clock::now() < until) std::this_thread::yield();
    if (!stop.load()) slot.writer.store(0u);
  });
  const auto t0 = std::chrono::steady_clock::now();
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);  // delivers A; the callback reports "Inside"
  const auto took = std::chrono::steady_clock::now() - t0;
  SND_CHECK(took < std::chrono::seconds(1));
  SND_CHECK_EQ(rec.reportResult, SND_OK);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);  // the slot is still taken: the owner-private copy
  stop.store(true);
  dog.join();
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(std::string(rec.calls[1].name), std::string("Inside"));
  SND_CHECK_EQ(rec.calls[1].change_count, 2u);
  slot.writer.store(0u);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED));  // forces a refresh: the older slot entry loses
  SND_CHECK_EQ(snd_update(r.sys), SND_OK);
  SND_CHECK_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(std::string(Info(r.sys).name), std::string("Inside"));
}

// The newest ticket wins between the owner-private copy and the shared slot, in both orders.
SND_TEST(ApiOutputDevice, OwnerPrivateAndSharedTicketOrder) {
  using Data = snd::compose::HostDeviceReportSlot::Data;
  // Owner-private older, shared newer.
  {
    Rig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    Recorder rec;
    Install(r.sys, &rec);
    snd::compose::HostDeviceReportSlot& slot = r.sys->hostReport;
    slot.writer.store(1u);
    const snd_output_device_report x = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "X");
    SND_CHECK_EQ(snd_report_output_device(r.sys, &x), SND_OK);  // owner thread: kept private
    SND_CHECK_EQ(r.sys->hostNewest.ticket, 1u);
    SND_CHECK_EQ(slot.seq.load(), 0u);
    slot.writer.store(0u);
    const snd_output_device_report y = Report(SND_DEVICE_KIND_HDMI, 0x3Fu, "Y");
    std::thread t([&] { SND_CHECK_EQ(snd_report_output_device(r.sys, &y), SND_OK); });
    t.join();
    SND_CHECK_EQ(snd_update(r.sys), SND_OK);
    SND_REQUIRE_EQ(rec.calls.size(), 1u);
    SND_CHECK_EQ(std::string(rec.calls[0].name), std::string("Y"));
  }
  // Shared older (a reporter that took its ticket before the owner, then finished its write).
  {
    Rig r;
    SND_REQUIRE_EQ(r.created, SND_OK);
    Recorder rec;
    Install(r.sys, &rec);
    snd::compose::HostDeviceReportSlot& slot = r.sys->hostReport;
    const std::uint64_t early = slot.tickets.fetch_add(1u) + 1u;
    slot.writer.store(1u);
    const snd_output_device_report x = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "X");
    SND_CHECK_EQ(snd_report_output_device(r.sys, &x), SND_OK);  // ticket 2, kept private
    slot.writer.store(0u);
    snd_output_device_report y = Report(SND_DEVICE_KIND_HDMI, 0x3Fu, "Y");
    Data d = snd::compose::DeviceReportData(y);
    d.ticket = early;
    SND_CHECK(snd::compose::WriteHostReport(slot, d));
    r.sys->deviceEvents.infoDirty.fetch_add(1u);
    SND_CHECK_EQ(snd_update(r.sys), SND_OK);
    SND_REQUIRE_EQ(rec.calls.size(), 1u);
    SND_CHECK_EQ(std::string(rec.calls[0].name), std::string("X"));
    r.sys->deviceEvents.infoDirty.fetch_add(1u);
    SND_CHECK_EQ(snd_update(r.sys), SND_OK);
    SND_CHECK_EQ(rec.calls.size(), 1u);
    SND_CHECK_EQ(std::string(Info(r.sys).name), std::string("X"));
  }
  // The slot keeps a newer ticket: an older write is dropped.
  {
    snd::compose::HostDeviceReportSlot slot;
    Data n{};
    n.ticket = 5u;
    n.info.kind = SND_DEVICE_KIND_HDMI;
    Data o{};
    o.ticket = 3u;
    o.info.kind = SND_DEVICE_KIND_HEADPHONES;
    SND_CHECK(snd::compose::WriteHostReport(slot, n));
    SND_CHECK(snd::compose::WriteHostReport(slot, o));
    Data got{};
    bool any = false;
    SND_CHECK(snd::compose::ReadHostReport(slot, &got, &any));
    SND_CHECK(any);
    SND_CHECK_EQ(got.ticket, 5u);
    SND_CHECK_EQ(got.info.kind, SND_DEVICE_KIND_HDMI);
    slot.writer.store(1u);
    SND_CHECK(!snd::compose::WriteHostReport(slot, o, 4));  // bounded: gives up
  }
}

// A host latency of exactly 0.0 is a report (LATENCY_REPORTED), unlike "not reported".
SND_TEST(ApiOutputDevice, HostLatencyZeroIsReported) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  const snd_output_device_report z = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "Z", 0.0);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &z), SND_OK);
  snd_update(r.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].output_latency_seconds, 0.0);
  SND_CHECK_EQ(rec.calls[0].flags, SND_DEVICE_INFO_LATENCY_REPORTED);
  const snd_output_device_report n = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "Z", -1.0);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &n), SND_OK);
  snd_update(r.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].output_latency_seconds, 0.010);  // the device's
  SND_CHECK_EQ(rec.calls[1].flags, 0u);
}

// A report does not clear LOST; only the device's CHANGED does.
SND_TEST(ApiOutputDevice, ReportKeepsLost) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  Recorder rec;
  Install(r.sys, &rec);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_LOST));
  snd_update(r.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  snd_update(r.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 2u);
  SND_CHECK_EQ(rec.calls[1].kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(rec.calls[1].flags & SND_DEVICE_INFO_LOST, SND_DEVICE_INFO_LOST);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED));
  snd_update(r.sys);
  SND_REQUIRE_EQ(rec.calls.size(), 3u);
  SND_CHECK_EQ(rec.calls[2].flags & SND_DEVICE_INFO_LOST, 0u);
  SND_CHECK_EQ(rec.calls[2].kind, SND_DEVICE_KIND_HEADPHONES);
}

// A genuinely short report buffer (heap, exactly 164 bytes): refused before anything past it is read.
SND_TEST(ApiOutputDevice, ShortReportBuffer) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_device_report full = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "A");
  std::vector<unsigned char> heap(164);
  std::memcpy(heap.data(), &full, heap.size());
  const std::uint32_t size = 164;
  std::memcpy(heap.data(), &size, sizeof(size));
  auto* p = new unsigned char[164];  // exact allocation: a read past it is a heap overflow under ASan
  std::memcpy(p, heap.data(), 164);
  SND_CHECK_EQ(snd_report_output_device(r.sys, reinterpret_cast<const snd_output_device_report*>(p)),
               SND_ERR_INVALID_ARGUMENT);
  delete[] p;
}

// A -> B -> A without a callback installed: installing one then gives one call, change_count 2,
// every other field as at create.
SND_TEST(ApiOutputDevice, BackAndForthDeliversOnce) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_device_info created = Info(r.sys);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED, 6u));
  r.Step();
  SND_CHECK_EQ(Info(r.sys).channels, 6u);
  r.device.EmitEvent(Ev(SND_DEVICE_EVENT_CHANGED, 2u));
  r.Step();
  Recorder rec;
  Install(r.sys, &rec, false);
  r.Step();
  SND_REQUIRE_EQ(rec.calls.size(), 1u);
  SND_CHECK_EQ(rec.calls[0].change_count, 2u);
  snd_output_device_info want = created;
  want.change_count = 2u;
  SND_CHECK(Same(rec.calls[0], want));
  r.Step(2);
  SND_CHECK_EQ(rec.calls.size(), 1u);
}

// Latency signs are decided on the bits (D-226 "negative = not reported / unusable"), whatever the
// floating-point mode of the reporting, owner and creating threads: a negative subnormal is negative
// (with FTZ/DAZ on it compares equal to 0), -0 and +0 are 0. Checked with DAZ off and on around
// snd_create, snd_report_output_device and snd_update:
//  - a host report of a negative subnormal is "not reported": the device's own latency (0.010) and no
//    LATENCY_REPORTED; a report of -0 is a reported 0;
//  - a device whose own latency is a negative subnormal is unusable at create: 0 (+0 bits).
SND_TEST(ApiOutputDevice, LatencySignDoesNotDependOnDaz) {
  auto bitsOf = [](double d) {
    std::uint64_t b = 0;
    std::memcpy(&b, &d, sizeof(b));
    return b;
  };
  auto fromBits = [](std::uint64_t b) {
    double d = 0;
    std::memcpy(&d, &b, sizeof(d));
    return d;
  };
  for (const bool daz : {false, true}) {
    const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
    if (daz && snd::platform::GetCpuFeatures().denormalControl) SND_CHECK(snd::platform::FlushDenormalsEnabled());
    {
      Rig r;
      SND_REQUIRE_EQ(r.created, SND_OK);
      Recorder rec;
      Install(r.sys, &rec);
      std::size_t calls = 0;
      for (const std::uint64_t neg : {0x8000000000000001ull, 0x800FFFFFFFFFFFFFull}) {
        // A reported 0.02 first, so that "not reported" shows as a change back to the device's value.
        const snd_output_device_report two = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "D", 0.02);
        SND_CHECK_EQ(snd_report_output_device(r.sys, &two), SND_OK);
        snd_update(r.sys);
        SND_REQUIRE_EQ(rec.calls.size(), ++calls);
        SND_CHECK_EQ(rec.calls.back().output_latency_seconds, 0.02);
        const snd_output_device_report n = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "D", fromBits(neg));
        SND_CHECK_EQ(snd_report_output_device(r.sys, &n), SND_OK);
        snd_update(r.sys);
        SND_REQUIRE_EQ(rec.calls.size(), ++calls);
        SND_CHECK_MSG(rec.calls.back().output_latency_seconds == 0.010, "bits %016llx, DAZ %d: latency %g",
                      static_cast<unsigned long long>(neg), daz ? 1 : 0, rec.calls.back().output_latency_seconds);
        SND_CHECK_MSG(rec.calls.back().flags == 0u, "bits %016llx, DAZ %d: flags 0x%x", static_cast<unsigned long long>(neg),
                      daz ? 1 : 0, rec.calls.back().flags);
      }
      const snd_output_device_report mz = Report(SND_DEVICE_KIND_HEADPHONES, 0x3u, "D", -0.0);
      SND_CHECK_EQ(snd_report_output_device(r.sys, &mz), SND_OK);
      snd_update(r.sys);
      SND_REQUIRE_EQ(rec.calls.size(), ++calls);
      SND_CHECK_EQ(rec.calls.back().output_latency_seconds, 0.0);
      SND_CHECK_EQ(rec.calls.back().flags, SND_DEVICE_INFO_LATENCY_REPORTED);
    }
    {
      snd::mock::NullDeviceConfig dc;
      dc.latencySeconds = fromBits(0x8000000000000001ull);
      Rig r(SmallConfig(), dc);
      SND_REQUIRE_EQ(r.created, SND_OK);
      SND_CHECK_MSG(bitsOf(Info(r.sys).output_latency_seconds) == 0u, "DAZ %d: device latency bits %016llx", daz ? 1 : 0,
                    static_cast<unsigned long long>(bitsOf(Info(r.sys).output_latency_seconds)));
    }
    snd::platform::RestoreFpControl(saved);
  }
}

// Final review, api-2: whether a reported latency changed is decided on the bits (equal bits, or both
// zero), not by a floating-point compare, which a thread with DAZ on makes equal for 0 and a positive
// subnormal. With DAZ off and on around snd_report_output_device and snd_update:
//  - 0, then a positive subnormal (the smallest and the largest): one change (change_count + 1), one
//    callback, the published latency and snd_get_output_profile_state's device_latency_seconds hold
//    the reported bits (the second covers the core's latency, set only when the latency changed);
//  - the same together with a kind change;
//  - +0 then -0: no change (+0 and -0 are one value).
SND_TEST(ApiOutputDevice, SubnormalLatencyIsAChangeWhateverDaz) {
  auto bitsOf = [](double d) {
    std::uint64_t b = 0;
    std::memcpy(&b, &d, sizeof(b));
    return b;
  };
  auto fromBits = [](std::uint64_t b) {
    double d = 0;
    std::memcpy(&d, &b, sizeof(d));
    return d;
  };
  auto profileLatencyBits = [&](snd_system* sys) {
    snd_output_profile_state s{};
    s.struct_size = static_cast<std::uint32_t>(sizeof(s));
    SND_CHECK_EQ(snd_get_output_profile_state(sys, &s), SND_OK);
    return bitsOf(s.device_latency_seconds);
  };
  for (const bool daz : {false, true}) {
    for (const bool kindChange : {false, true}) {
      Rig r;
      SND_REQUIRE_EQ(r.created, SND_OK);
      Recorder rec;
      Install(r.sys, &rec);
      std::size_t calls = 0;
      std::uint32_t count = 0u;
      const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
      if (daz && snd::platform::GetCpuFeatures().denormalControl) SND_CHECK(snd::platform::FlushDenormalsEnabled());
      const auto report = [&](std::uint32_t kind, double latency) {
        const snd_output_device_report rep = Report(kind, 0x3u, "D", latency);
        SND_CHECK_EQ(snd_report_output_device(r.sys, &rep), SND_OK);
        snd_update(r.sys);
      };
      for (const std::uint64_t sub : {0x0000000000000001ull, 0x000FFFFFFFFFFFFFull}) {
        report(SND_DEVICE_KIND_HEADPHONES, 0.0);
        SND_REQUIRE_EQ(rec.calls.size(), ++calls);
        count = Info(r.sys).change_count;
        SND_CHECK_EQ(bitsOf(Info(r.sys).output_latency_seconds), 0u);
        report(kindChange ? SND_DEVICE_KIND_SPEAKERS : SND_DEVICE_KIND_HEADPHONES, fromBits(sub));
        SND_CHECK_MSG(rec.calls.size() == calls + 1u, "DAZ %d, kind change %d, bits %016llx: %zu callbacks (expected 1)", daz ? 1 : 0,
                      kindChange ? 1 : 0, static_cast<unsigned long long>(sub), rec.calls.size() - calls);
        if (rec.calls.size() != calls + 1u) break;
        ++calls;
        const snd_output_device_info info = Info(r.sys);
        SND_CHECK_EQ(info.change_count, count + 1u);
        SND_CHECK_EQ(bitsOf(rec.calls.back().output_latency_seconds), sub);
        SND_CHECK_EQ(bitsOf(info.output_latency_seconds), sub);
        SND_CHECK_MSG(profileLatencyBits(r.sys) == sub, "DAZ %d, kind change %d: device_latency_seconds bits %016llx, expected %016llx",
                      daz ? 1 : 0, kindChange ? 1 : 0, static_cast<unsigned long long>(profileLatencyBits(r.sys)),
                      static_cast<unsigned long long>(sub));
      }
      // +0 -> -0: the same latency.
      report(SND_DEVICE_KIND_HEADPHONES, 0.0);
      calls = rec.calls.size();
      count = Info(r.sys).change_count;
      report(SND_DEVICE_KIND_HEADPHONES, -0.0);
      SND_CHECK_EQ(rec.calls.size(), calls);
      SND_CHECK_EQ(Info(r.sys).change_count, count);
      SND_CHECK_EQ(bitsOf(Info(r.sys).output_latency_seconds), 0u);
      snd::platform::RestoreFpControl(saved);
    }
  }
}
