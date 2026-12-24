// Seam S4 contract (1.3): compose calls snd::compose::OnDeviceInfoChanged once with initial = true
// during snd_create (with the created state) and once with initial = false per change (with the
// state then delivered), always before the game's device callback of the same snd_update.
//
// This executable links its own definition of OnDeviceInfoChanged: the `sonus` archive member
// that defines it (device_profile_hook.cpp, WP-08's) is then not pulled in, so the calls compose
// makes are observed directly, not through a counter next to them.
#include <cstdint>
#include <cstring>
#include <vector>

#include "api_rig.hpp"
#include "device_info.hpp"
#include "fake_platform_device.hpp"

namespace {

struct HookCall {
  bool initial;
  snd_output_device_info info;
  int seq;
};
struct CbCall {
  snd_output_device_info info;
  int seq;
};
int gSeq = 0;
std::vector<HookCall> gHook;
std::vector<CbCall> gCb;

void Reset() {
  gSeq = 0;
  gHook.clear();
  gCb.clear();
}

void SND_CALL OnDevice(void*, const snd_output_device_info* info) { gCb.push_back(CbCall{*info, ++gSeq}); }

snd_output_device_info Info(const snd_system* sys) {
  snd_output_device_info i = snd::MakeOutputDeviceInfo();
  SND_CHECK_EQ(snd_get_output_device_info(sys, &i), SND_OK);
  return i;
}

bool Same(const snd_output_device_info& a, const snd_output_device_info& b) {
  return std::memcmp(&a, &b, sizeof(a)) == 0;
}

snd_output_device_report Report(std::uint32_t kind, const char* name) {
  snd_output_device_report r;
  snd_output_device_report_init(&r);
  r.kind = kind;
  std::memcpy(r.name, name, std::strlen(name));
  return r;
}

}  // namespace

namespace snd::compose {
void OnDeviceInfoChanged(snd_system&, const snd_output_device_info& info, bool initial) noexcept {
  gHook.push_back(HookCall{initial, info, ++gSeq});
}
}  // namespace snd::compose

SND_TEST(ApiDeviceHook, CreateThenOncePerChangeBeforeCallback) {
  Reset();
  apitest::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(gHook.size(), 1u);
  SND_CHECK(gHook[0].initial);
  SND_CHECK(Same(gHook[0].info, Info(r.sys)));
  SND_CHECK_EQ(gHook[0].info.change_count, 0u);
  SND_CHECK_EQ(snd_set_device_callback(r.sys, &OnDevice, nullptr), SND_OK);
  r.Step(2);  // nothing changed: no call
  SND_CHECK_EQ(gHook.size(), 1u);
  // A host report, a format change, an identical report, a LOST.
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HEADPHONES, "A");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  snd_update(r.sys);
  snd::DeviceEvent e{};
  e.kind = SND_DEVICE_EVENT_CHANGED;
  e.channels = 6;
  r.device.EmitEvent(e);
  snd_update(r.sys);
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  snd_update(r.sys);
  e = snd::DeviceEvent{};
  e.kind = SND_DEVICE_EVENT_LOST;
  r.device.EmitEvent(e);
  snd_update(r.sys);
  SND_REQUIRE_EQ(gHook.size(), 4u);
  SND_REQUIRE_EQ(gCb.size(), 3u);
  for (std::size_t k = 0; k < 3; ++k) {
    const HookCall& h = gHook[k + 1u];
    SND_CHECK(!h.initial);
    SND_CHECK(Same(h.info, gCb[k].info));         // the state then delivered
    SND_CHECK_EQ(h.seq + 1, gCb[k].seq);          // right before the callback of the same update
    SND_CHECK_EQ(h.info.change_count, static_cast<std::uint32_t>(k + 1u));
  }
  SND_CHECK_EQ(gCb[1].info.channels, 6u);
  SND_CHECK_EQ(gCb[2].info.flags & SND_DEVICE_INFO_LOST, SND_DEVICE_INFO_LOST);
}

// The hook runs even when no device callback is installed (it feeds the profile selection).
SND_TEST(ApiDeviceHook, CalledWithoutDeviceCallback) {
  Reset();
  apitest::Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_device_report a = Report(SND_DEVICE_KIND_HDMI, "TV");
  SND_CHECK_EQ(snd_report_output_device(r.sys, &a), SND_OK);
  snd_update(r.sys);
  SND_REQUIRE_EQ(gHook.size(), 2u);
  SND_CHECK(!gHook[1].initial);
  SND_CHECK(Same(gHook[1].info, Info(r.sys)));
  SND_CHECK_EQ(gCb.size(), 0u);
}

// The built-in (PLATFORM) path: the created info carries the backend's facts.
SND_TEST(ApiDeviceHook, PlatformPath) {
  Reset();
  apitest::FakeDeviceSetup setup;
  setup.publishAtOpen = true;
  setup.atOpen.kind = SND_DEVICE_KIND_HEADPHONES;
  setup.atOpen.speakerMask = 0x3u;
  snd_system* sys = nullptr;
  {
    apitest::ScopedFakeFactory f(&setup);
    snd_config c = apitest::SmallConfig();
    c.output_kind = SND_OUTPUT_PLATFORM;
    SND_REQUIRE_EQ(snd_create(&c, nullptr, nullptr, &sys), SND_OK);
  }
  SND_REQUIRE_EQ(gHook.size(), 1u);
  SND_CHECK(gHook[0].initial);
  SND_CHECK_EQ(gHook[0].info.kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(gHook[0].info.source, SND_DEVICE_INFO_SOURCE_PLATFORM);
  SND_CHECK_EQ(snd_set_device_callback(sys, &OnDevice, nullptr), SND_OK);
  snd::platform::DeviceInfo tv{};
  tv.kind = SND_DEVICE_KIND_HDMI;
  tv.speakerMask = 0x3Fu;
  apitest::FakePlatformDevice* dev = setup.created.load();
  SND_CHECK(dev->Publish(tv));
  dev->Emit(snd::DeviceEventKind::Changed);
  snd_update(sys);
  SND_REQUIRE_EQ(gHook.size(), 2u);
  SND_REQUIRE_EQ(gCb.size(), 1u);
  SND_CHECK(!gHook[1].initial);
  SND_CHECK(Same(gHook[1].info, gCb[0].info));
  SND_CHECK_EQ(gHook[1].seq + 1, gCb[0].seq);
  snd_destroy(sys);
  SND_CHECK_EQ(gHook.size(), 2u);  // destroy calls nothing
}
