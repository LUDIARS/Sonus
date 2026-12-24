// Output device facts (1.3, CONTRACTS.md D-225, D-226, D-243, D-244). See device_info.hpp for the thread rules.
#include "device_info.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "snd/base/atomic.hpp"
#include "snd/base/mutex.hpp"
#include "snd/platform/platform_output_device.hpp"
#include "system.hpp"

namespace snd::compose {

namespace {

constexpr std::uint32_t kPassedFlags =
    SND_DEVICE_INFO_NAME_TRUNCATED | SND_DEVICE_INFO_NAME_REPLACED | SND_DEVICE_INFO_MULTIPLE_OUTPUTS;

// v >= 0 decided on the bits (+0, -0 and every positive value; a sign-set nonzero value is negative):
// a negative subnormal compares equal to 0 on a thread with DAZ on, and the reporting, owner and
// device threads must agree whatever their floating-point mode. The bound 60 is normal (no DAZ effect).
bool NotNegative(double v) noexcept { return std::bit_cast<std::uint64_t>(v) <= 0x8000000000000000ull; }

bool LatencyUsable(double v) noexcept { return std::isfinite(v) && NotNegative(v) && v < 60.0; }

// The same latency: equal bits, or both zero (+0 and -0 are one value, so a +0 -> -0 report is no
// change). Integer-only: on a thread with DAZ on a positive subnormal does not compare equal to 0.
bool SameLatency(double a, double b) noexcept {
  const std::uint64_t x = std::bit_cast<std::uint64_t>(a), y = std::bit_cast<std::uint64_t>(b);
  return x == y || ((x | y) << 1) == 0u;
}

std::uint32_t SourceOf(const snd_system& sys) noexcept {
  if (sys.ownDevice == nullptr) return SND_DEVICE_INFO_SOURCE_NONE;
  const platform::OutputBackend b = sys.ownDevice->Backend();
  if (b == platform::OutputBackend::SilentTimer || b == platform::OutputBackend::Manual) {
    return SND_DEVICE_INFO_SOURCE_NONE;
  }
  return SND_DEVICE_INFO_SOURCE_PLATFORM;
}

// Facts of the current device. false: the host report could not be read this time.
bool ReadFacts(snd_system& sys, DeviceInfoInputs* in, double* hostLatency) noexcept {
  *hostLatency = -1.0;
  if (sys.deviceInfoSource == SND_DEVICE_INFO_SOURCE_PLATFORM) {
    in->source = SND_DEVICE_INFO_SOURCE_PLATFORM;
    sys.ownDevice->CurrentDeviceInfo(&in->facts);  // generation 0: all zero = nothing known
    return true;
  }
  HostDeviceReportSlot::Data d;
  bool any = false;
  if (!ReadHostReport(sys.hostReport, &d, &any)) return false;
  if (any && d.ticket > sys.hostNewest.ticket) sys.hostNewest = d;  // newest ticket wins
  if (sys.hostNewest.ticket != 0u) {
    in->source = SND_DEVICE_INFO_SOURCE_HOST;
    in->facts = sys.hostNewest.info;
    *hostLatency = sys.hostNewest.latency;
  }
  return true;
}

void Publish(snd_system& sys) noexcept {
  base::LockGuard g(sys.deviceInfoLock);
  sys.publishedInfo = sys.deviceInfo;
}

}  // namespace

double UsableLatency(double seconds) noexcept { return LatencyUsable(seconds) ? seconds : 0.0; }

bool ReportAllowed(std::uint32_t source) noexcept { return source != SND_DEVICE_INFO_SOURCE_PLATFORM; }

snd_result ValidateDeviceReport(const snd_output_device_report& r) noexcept {
  if (r.struct_size < sizeof(snd_output_device_report)) return SND_ERR_INVALID_ARGUMENT;
  if (r.kind > SND_DEVICE_KIND_VIRTUAL || r.transport > SND_DEVICE_TRANSPORT_VIRTUAL) return SND_ERR_INVALID_ARGUMENT;
  if (r.raw_source > SND_DEVICE_RAW_ANDROID) return SND_ERR_INVALID_ARGUMENT;
  if ((r.speaker_mask & ~SND_SPEAKER_MASK_DEFINED) != 0u || r.reserved != 0u) return SND_ERR_INVALID_ARGUMENT;
  const double l = r.output_latency_seconds;
  if (!std::isfinite(l) || l >= 60.0) return SND_ERR_INVALID_ARGUMENT;  // negative = not reported
  return SND_OK;
}

HostDeviceReportSlot::Data DeviceReportData(const snd_output_device_report& r) noexcept {
  HostDeviceReportSlot::Data d;
  platform::DeviceInfo& f = d.info;
  f.kind = r.kind;
  f.transport = r.transport;
  f.speakerMask = r.speaker_mask;
  if (r.raw_source == SND_DEVICE_RAW_ANDROID) {
    if (f.kind == SND_DEVICE_KIND_UNKNOWN) f.kind = platform::KindFromAndroidDeviceType(r.raw_type);
    if (f.transport == SND_DEVICE_TRANSPORT_UNKNOWN) f.transport = platform::TransportFromAndroidDeviceType(r.raw_type);
    if (f.speakerMask == 0u) {
      std::uint32_t maskFlags = 0;
      f.speakerMask = platform::SpeakerMaskFromAndroidChannelMask(r.raw_channel_mask, &maskFlags);
      f.flags |= maskFlags & platform::kDeviceInfoMaskUndefined;
    }
  }
  f.flags |= platform::SanitizeDeviceName(r.name, SND_DEVICE_NAME_BYTES, f.name);
  d.latency = NotNegative(r.output_latency_seconds) ? r.output_latency_seconds : -1.0;
  return d;
}

bool WriteHostReport(HostDeviceReportSlot& slot, const HostDeviceReportSlot::Data& d, int attempts) noexcept {
  for (int i = 0; slot.writer.exchange(1u, std::memory_order_acquire) != 0u; ++i) {
    if (attempts >= 0 && i + 1 >= attempts) return false;
    base::CpuRelax();
  }
  // The flag orders every write of `data`: this plain read races with no writer.
  if (slot.data.ticket > d.ticket) {  // a newer report is already there
    slot.writer.store(0u, std::memory_order_release);
    return true;
  }
  const std::uint32_t s = slot.seq.load(std::memory_order_relaxed) | 1u;
  slot.seq.store(s, std::memory_order_release);  // odd: being written
  base::AtomicCopyIn(&slot.data, &d, sizeof(HostDeviceReportSlot::Data));
  // Even; 0 is "never reported", so the count skips it when it wraps (report number 2^31).
  const std::uint32_t next = s + 1u == 0u ? 2u : s + 1u;
  slot.seq.store(next, std::memory_order_release);
  slot.writer.store(0u, std::memory_order_release);
  return true;
}

void SubmitHostReport(snd_system& sys, HostDeviceReportSlot::Data d, bool ownerThread) noexcept {
  HostDeviceReportSlot& slot = sys.hostReport;
  d.ticket = slot.tickets.fetch_add(1u, std::memory_order_acq_rel) + 1u;  // before the write
  if (!WriteHostReport(slot, d, ownerThread ? kOwnerWriteAttempts : -1)) {
    // Owner thread and a reporter holds the slot (maybe preempted): keep it owner-private; the
    // next refresh applies whichever is newer.
    if (d.ticket > sys.hostNewest.ticket) sys.hostNewest = d;
  }
  sys.deviceEvents.infoDirty.fetch_add(1u, std::memory_order_acq_rel);
}

bool ReadHostReport(const HostDeviceReportSlot& slot, HostDeviceReportSlot::Data* out, bool* any) noexcept {
  for (int i = 0; i < kHostReadAttempts; ++i) {
    const std::uint32_t a = slot.seq.load(std::memory_order_acquire);
    if (a == 0u) {
      *any = false;
      return true;
    }
    if ((a & 1u) == 0u) {
      base::AtomicCopyOut(out, &slot.data, sizeof(HostDeviceReportSlot::Data));
      if (slot.seq.load(std::memory_order_acquire) == a) {
        *any = true;
        return true;
      }
    }
    base::CpuRelax();
  }
  return false;
}

snd_output_device_info BuildDeviceInfo(const DeviceInfoInputs& in) noexcept {
  snd_output_device_info o{};
  const platform::DeviceInfo& f = in.facts;
  o.struct_size = static_cast<std::uint32_t>(sizeof(snd_output_device_info));
  o.kind = f.kind;
  o.transport = f.transport;
  o.speaker_mask = f.speakerMask;
  o.speaker_layout = platform::SpeakerLayoutFromMask(f.speakerMask, f.flags);
  o.speaker_count = platform::SpeakerCount(f.speakerMask);
  o.channels = in.channels;
  o.render_channels = in.renderChannels;
  o.sample_rate = in.sampleRate;
  std::uint32_t flags = f.flags & kPassedFlags;
  if ((f.speakerMask & SND_SPEAKER_MASK_TOP) != 0u) flags |= SND_DEVICE_INFO_HEIGHT_SPEAKERS;
  if (in.lost) flags |= SND_DEVICE_INFO_LOST;
  if (in.latencyReported) flags |= SND_DEVICE_INFO_LATENCY_REPORTED;
  o.flags = flags;
  o.output_latency_seconds = in.latency;
  o.change_count = 0;
  o.source = in.source;
  std::memcpy(o.name, f.name, SND_DEVICE_NAME_BYTES);
  return o;
}

bool SameDeviceState(const snd_output_device_info& a, const snd_output_device_info& b) noexcept {
  return a.struct_size == b.struct_size && a.kind == b.kind && a.transport == b.transport &&
         a.speaker_layout == b.speaker_layout && a.speaker_mask == b.speaker_mask &&
         a.speaker_count == b.speaker_count && a.channels == b.channels && a.render_channels == b.render_channels &&
         a.sample_rate == b.sample_rate && a.flags == b.flags && SameLatency(a.output_latency_seconds, b.output_latency_seconds) &&
         a.source == b.source && std::memcmp(a.name, b.name, SND_DEVICE_NAME_BYTES) == 0;
}

void InitDeviceInfo(snd_system& sys) noexcept {
  sys.deviceInfoSource = SourceOf(sys);
  // Events posted while the device opened are covered by this read.
  sys.deviceEvents.infoDirty.store(0u, std::memory_order_release);
  RefreshDeviceInfo(sys, true);
}

void RefreshDeviceInfo(snd_system& sys, bool initial) noexcept {
  DeviceInfoInputs in;
  double hostLatency = -1.0;
  if (!ReadFacts(sys, &in, &hostLatency)) {
    if (!initial) {
      // A reporter was mid-write on every try: keep the state, retry at the next snd_update.
      sys.deviceEvents.infoDirty.fetch_add(1u, std::memory_order_acq_rel);
      return;
    }
    in = DeviceInfoInputs{};  // no reporter can exist before snd_create returns
  }
  in.channels = sys.device->Channels();
  in.sampleRate = sys.device->SampleRate();
  in.renderChannels = sys.coreChannels;
  in.lost = sys.deviceEvents.lostNow.load(std::memory_order_acquire) != 0u;
  double latency = sys.device->OutputLatencySeconds();
  if (hostLatency >= 0.0) {  // -1 or a value DeviceReportData kept (never a negative subnormal)
    latency = hostLatency;
    in.latencyReported = true;
  }
  in.latency = LatencyUsable(latency) ? latency : sys.deviceInfo.output_latency_seconds;

  snd_output_device_info next = BuildDeviceInfo(in);
  if (!initial && SameDeviceState(next, sys.deviceInfo)) return;
  if (initial || !SameLatency(next.output_latency_seconds, sys.deviceInfo.output_latency_seconds)) {
    sys.core->SetOutputLatency(next.output_latency_seconds);  // 8.1: notification timing follows the device
  }
  next.change_count = initial ? 0u : sys.deviceInfo.change_count + 1u;
  sys.deviceInfo = next;
  Publish(sys);
  OnDeviceInfoChanged(sys, next, initial);
}

void DeliverDeviceChanged(snd_system& sys) noexcept {
  const snd_device_changed_fn fn = sys.deviceCallback;
  if (fn == nullptr || sys.deviceInfo.change_count == sys.deliveredChangeCount) return;
  snd_output_device_info copy = sys.deviceInfo;
  copy.struct_size = static_cast<std::uint32_t>(sizeof(copy));
  sys.deliveredChangeCount = copy.change_count;  // before the call: the callback may call the API
  fn(sys.deviceCallbackUser, &copy);
}

}  // namespace snd::compose
