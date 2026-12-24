// The C API (snd/sonus.h), output profiles (1.3, D-227..D-231).
//
// The three setters are recording functions: the payload core would record is checked with the
// shared rule table of the live link first (RuleOf(type).api, as c_api.cpp does, D-84 / D-93), so
// the API refuses exactly what a replay refuses; then core records it (any registered thread,
// applied at the next block; THREAD_NOT_REGISTERED / COMMAND_BUFFER_FULL come from core). The
// query is any-thread (core's seqlock) and writes the caller's size (F14).
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "snd/internal/commands.hpp"
#include "snd/livelink/command_check.hpp"
#include "snd/sonus.h"
#include "system.hpp"

namespace {

// RuleOf(ApplySnapshot).api on the would-be payload (c_api.cpp EntryOk, file-local copy).
bool SnapshotEntryOk(const snd_system& s, const snd::cmd::ApplySnapshot& payload) noexcept {
  const snd::livelink::CommandRule* r =
      snd::livelink::RuleOf(static_cast<std::uint16_t>(snd::cmd::CommandType::ApplySnapshot));
  if (r == nullptr || !r->replayable) return true;
  return r->api(reinterpret_cast<const std::uint8_t*>(&payload), s.limits);
}

// The 1.3 size of a caller-sized struct (F14).
constexpr std::uint32_t kProfileStateSize = static_cast<std::uint32_t>(sizeof(snd_output_profile_state));

}  // namespace

extern "C" {

snd_result snd_set_output_profile_mode(snd_system* sys, snd_output_profile_mode mode) {
  if (sys == nullptr || mode > SND_OUTPUT_PROFILE_OFF) return SND_ERR_INVALID_ARGUMENT;
  const snd::cmd::ApplySnapshot c{0u, 0.0f, 0.0f, snd::cmd::OutputModeReserved(mode, 0u, 0u)};
  if (!SnapshotEntryOk(*sys, c)) return SND_ERR_INVALID_ARGUMENT;
  return sys->core->SetOutputProfileMode(mode);
}

snd_result snd_select_output_profile(snd_system* sys, snd_device_kind kind, snd_id profile) {
  if (sys == nullptr || kind > SND_DEVICE_KIND_VIRTUAL) return SND_ERR_INVALID_ARGUMENT;
  const std::uint32_t flags =
      snd::cmd::kOutputModeFlagSelect | (kind == 0u && profile == 0u ? snd::cmd::kOutputModeFlagFreeze : 0u);
  const snd::cmd::ApplySnapshot c{profile, 0.0f, 0.0f, snd::cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, kind, flags)};
  if (!SnapshotEntryOk(*sys, c)) return SND_ERR_INVALID_ARGUMENT;
  return sys->core->SelectOutputProfile(kind, profile);
}

snd_result snd_set_output_latency_offset(snd_system* sys, double seconds) {
  if (sys == nullptr || !std::isfinite(seconds) || std::fabs(seconds) > 1.0) return SND_ERR_INVALID_ARGUMENT;
  if (!SnapshotEntryOk(*sys, snd::cmd::LatencyOffsetCommand(seconds))) return SND_ERR_INVALID_ARGUMENT;
  return sys->core->SetOutputLatencyOffset(seconds);
}

snd_result snd_get_output_profile_state(const snd_system* sys, snd_output_profile_state* out) {
  if (sys == nullptr || out == nullptr || out->struct_size < kProfileStateSize) return SND_ERR_INVALID_ARGUMENT;
  snd_output_profile_state full{};
  const snd_result r = sys->core->GetOutputProfileState(&full);
  if (r != SND_OK) return r;
  // Only our size is written; the caller's struct_size stays as set (a larger struct keeps its tail).
  const std::uint32_t callerSize = out->struct_size;
  full.struct_size = callerSize;
  std::memcpy(out, &full, sizeof(full));
  return SND_OK;
}

}  // extern "C"
