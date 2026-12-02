// The C API (snd/sonus.h), output device facts (1.3, D-223..D-225). The state, the host report
// slot and the refresh are in device_info.cpp; the thread rules in device_info.hpp.
#include <atomic>
#include <cstring>
#include <thread>

#include "device_info.hpp"
#include "snd/base/mutex.hpp"
#include "snd/sonus.h"
#include "system.hpp"

extern "C" {

// Any thread. The state as of the latest snd_update (D-223): never touches the device.
snd_result snd_get_output_device_info(const snd_system* sys, snd_output_device_info* out) {
  if (sys == nullptr || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  const std::uint32_t size = out->struct_size;
  if (size < sizeof(snd_output_device_info)) return SND_ERR_INVALID_ARGUMENT;
  {
    snd::base::LockGuard g(sys->deviceInfoLock);
    std::memcpy(out, &sys->publishedInfo, sizeof(snd_output_device_info));  // min(size, sizeof)
  }
  out->struct_size = size;
  return SND_OK;
}

// Owner thread (D-224).
snd_result snd_set_device_callback(snd_system* sys, snd_device_changed_fn fn, void* user) {
  if (sys == nullptr) return SND_ERR_INVALID_ARGUMENT;
  if (std::this_thread::get_id() != sys->owner) return SND_ERR_WRONG_THREAD;
  sys->deviceCallback = fn;
  sys->deviceCallbackUser = user;
  return SND_OK;
}

// Any thread except the audio thread and a device render callback (D-225). No allocation, no OS
// lock, never waits for the owner thread.
snd_result snd_report_output_device(snd_system* sys, const snd_output_device_report* report) {
  if (sys == nullptr || report == nullptr) return SND_ERR_INVALID_ARGUMENT;
  if (report->struct_size < sizeof(snd_output_device_report)) return SND_ERR_INVALID_ARGUMENT;
  // A longer (newer) struct is read up to our size.
  snd_output_device_report r;
  snd_output_device_report_init(&r);
  std::memcpy(&r, report, sizeof(snd_output_device_report));
  const snd_result v = snd::compose::ValidateDeviceReport(r);
  if (v != SND_OK) return v;
  if (!snd::compose::ReportAllowed(sys->deviceInfoSource)) return SND_ERR_UNSUPPORTED;
  const snd::compose::HostDeviceReportSlot::Data d = snd::compose::DeviceReportData(r);
  snd::compose::WriteHostReport(sys->hostReport, d);
  sys->deviceEvents.infoDirty.fetch_add(1u, std::memory_order_acq_rel);
  return SND_OK;
}

}  // extern "C"
