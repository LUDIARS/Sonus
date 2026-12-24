// Output device facts of one snd_system (1.3, CONTRACTS.md D-225, D-226, D-243, D-244): the host report slot,
// the owner-thread refresh, the device-changed delivery and the pure merge into the public
// snd_output_device_info. Private to the `sonus` library.
//
// Threads:
//   - OS / device threads only post (compose.cpp DeviceEvent sets DeviceEventFlags::infoDirty /
//     lostNow) or publish (PlatformOutputDevice::PublishDeviceInfo).
//   - Any thread except the audio thread and a device render callback may write the host report
//     (snd_report_output_device): it never waits for the owner thread. A non-owner reporter spins
//     only against another reporter; the owner thread (a report from inside the device callback)
//     tries the slot a bounded number of times and otherwise keeps the report owner-private
//     (snd_system::hostNewest), so the owner never waits for a preempted reporter either.
//   - Every report takes a ticket before it is written; the newest ticket wins wherever it lands.
//   - The owner thread refreshes, records (OnDeviceInfoChanged) and calls back, inside
//     snd_update; its read of the host report is bounded (ReadHostReport).
//   - snd_get_output_device_info reads the published copy under snd_system::deviceInfoLock.
// The device name may contain a person's name: it reaches the game through the query and the
// callback only, never a log line, an error message or the live link.
#ifndef SND_API_COMPOSE_DEVICE_INFO_HPP
#define SND_API_COMPOSE_DEVICE_INFO_HPP

#include <atomic>
#include <cstdint>

#include "snd/platform/device_info.hpp"
#include "snd/sonus.h"

struct snd_system;

namespace snd::compose {

// Newest host report (snd_report_output_device). Writers: any thread; reader: the owner.
struct HostDeviceReportSlot {
  std::atomic<std::uint64_t> tickets{0};  // last ticket handed out (report order)
  std::atomic<std::uint32_t> writer{0};  // 0 free, 1 taken (writer-writer exclusion only)
  std::atomic<std::uint32_t> seq{0};     // seqlock count; odd = being written; 0 = never reported (skipped on wrap)
  struct alignas(8) Data {
    platform::DeviceInfo info;  // validated + sanitised
    double latency = -1.0;      // < 0 = not reported
    std::uint64_t ticket = 0;   // order of the report; 0 = none
  } data;  // copied with base::AtomicCopyIn / AtomicCopyOut
};
static_assert(sizeof(HostDeviceReportSlot::Data) == 160 && sizeof(HostDeviceReportSlot::Data) % 8 == 0,
              "host report data: whole 8-byte words");

// Everything the merge reads (no snd_system, no device).
struct DeviceInfoInputs {
  platform::DeviceInfo facts;  // from the backend (PLATFORM) or the host report; all zero = nothing known
  std::uint32_t source = SND_DEVICE_INFO_SOURCE_NONE;
  std::uint32_t channels = 0;
  std::uint32_t sampleRate = 0;
  std::uint32_t renderChannels = 0;
  double latency = 0.0;  // already chosen (host value or device value) and range-checked
  bool latencyReported = false;
  bool lost = false;
};

// Owner thread, in Compose after the driver started: fixes the source, reads the initial state
// (not delivered to the game's callback) and calls OnDeviceInfoChanged(initial = true).
void InitDeviceInfo(snd_system& sys) noexcept;
// Owner thread: re-reads the facts, the format and the latency; on a change records it
// (change_count + 1), publishes it for the query, feeds core's latency and calls the hook.
void RefreshDeviceInfo(snd_system& sys, bool initial) noexcept;
// Owner thread, inside snd_update: the game's device callback when a change is not delivered yet.
void DeliverDeviceChanged(snd_system& sys) noexcept;

// A device / host latency core and the query accept: finite and in [0, 60); anything else -> 0.
// Used for the value at create (CoreDesc, SetOutputLatency), so core and the query agree from the start.
double UsableLatency(double seconds) noexcept;

// snd_report_output_device is refused (UNSUPPORTED) when Sonus's own OS backend is the device.
bool ReportAllowed(std::uint32_t source) noexcept;
// Pure: the error list of snd_report_output_device for a struct already completed to our size.
snd_result ValidateDeviceReport(const snd_output_device_report& r) noexcept;
// Pure: a validated report -> the stored facts (host values win, Android raw values fill the
// fields left 0, name sanitised).
HostDeviceReportSlot::Data DeviceReportData(const snd_output_device_report& r) noexcept;
// Any thread: publishes `d` into the slot unless the slot already holds a newer ticket. Spins
// only against another reporter, for at most `attempts` tries of the writer flag (< 0 = until it
// is free). false: the flag stayed taken (nothing written).
bool WriteHostReport(HostDeviceReportSlot& slot, const HostDeviceReportSlot::Data& d, int attempts = -1) noexcept;
// Tries of the writer flag for a report made on the owner thread.
inline constexpr int kOwnerWriteAttempts = 64;
// Any thread: the whole report path after validation (ticket, slot or owner-private copy, dirty).
void SubmitHostReport(snd_system& sys, HostDeviceReportSlot::Data d, bool ownerThread) noexcept;
// Owner thread, bounded (at most kHostReadAttempts tries, never waits for a writer). true: *any
// says whether a report exists, *out holds it when it does. false: a writer was busy every time.
inline constexpr int kHostReadAttempts = 8;
bool ReadHostReport(const HostDeviceReportSlot& slot, HostDeviceReportSlot::Data* out, bool* any) noexcept;

// Pure: the complete public struct except change_count (0).
snd_output_device_info BuildDeviceInfo(const DeviceInfoInputs& in) noexcept;
// Every field but change_count equal (name: all 128 bytes).
bool SameDeviceState(const snd_output_device_info& a, const snd_output_device_info& b) noexcept;

// device_profile_hook.cpp (S4; WP-08 fills it). Owner thread, once with initial = true during
// snd_create and once per change, always before the device callback of the same update.
void OnDeviceInfoChanged(snd_system& sys, const snd_output_device_info& info, bool initial) noexcept;

}  // namespace snd::compose

#endif  // SND_API_COMPOSE_DEVICE_INFO_HPP
