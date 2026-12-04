// Output profiles: the pure selection model (device-adaptive audio WP-07; FINAL F4-F7, F9-F12, seams
// S5 / S6; decision D-227).
//
// An output profile is (snapshot or none) + spatial mode + latency policy (+ offset) + output-stage
// preset (+ amount) + transition time. Core selects it on the audio thread from recorded inputs only
// (output_profile.cpp); this header is the pure part, also used by the authoring tool (WP-11):
// no core state, no allocation, no global state. Every function is a function of its arguments.
//
// Selection rule (the only place a profile is decided):
//  1. Device used d: live override -> its device; else mode MANUAL with a manual kind ->
//     {manual kind, transport 0 (unknown), actual layout, actual channels}; else the actual device.
//  2. Mode OFF without a live override: source NONE, neutral fields (no snapshot, PAN, DEVICE, OFF).
//     Mode MANUAL with the neutral choice (Request::neutral) without a live override: source BUILTIN,
//     the same neutral fields, whatever the device is.
//  3. Wanted id (live override's profile, else MANUAL's profile) != 0: the best candidate with that
//     id in Precedes order (without Matches); none -> flag MANUAL_NOT_FOUND and go on with 4.
//  4. The first candidate in Precedes order with Matches(c, d).
//  5. Precedes: higher specificity (transportMask != 0 ? 2 : 0) + (layoutMask != 0 ? 1 : 0); then
//     higher priority; then larger bankSerial (the bank registered last wins); then smaller row.
//     (bankSerial, row) names one bank row, so the order is total over distinct rows.
//  6. Winner: source BANK; INHERIT fields and enum values this runtime does not know take the
//     built-in value for d (BuiltinFor); the snapshot never inherits; floats sanitised. No winner:
//     source BUILTIN, BuiltinFor(d).
//  7. BINAURAL is effective only with a binaural path, d.channels != 1 and d.layout != MONO; else
//     PAN + BINAURAL_FALLBACK.
//  8. Flags: d.layout QUAD / SURROUND_5 / SURROUND_7 -> SURROUND_ACTIVE when the render has 4 / 6 / 8
//     channels, else SURROUND_FALLBACK (in every mode: rear placement depends only on the render);
//     live override -> LIVE_OVERRIDE.
#ifndef SND_CORE_OUTPUT_PROFILE_HPP
#define SND_CORE_OUTPUT_PROFILE_HPP

#include <cstdint>

#include "snd/id.hpp"
#include "snd/types.h"

namespace snd::core::profile {

inline constexpr std::uint32_t kMaxRowsPerBank = 64;
// Kinds, transports and layouts are < 32 (D-221): bit numbers of the masks.
inline constexpr std::uint32_t kMaskBits = 32;

// snd_device_kind / snd_device_transport / snd_speaker_layout / device stream channels.
struct DeviceInput {
  std::uint32_t kind = 0, transport = 0, layout = 0, channels = 0;
};

// INHERIT (0) is allowed in bank rows; resolved everywhere else.
struct Fields {
  Id snapshot = 0;
  std::uint32_t spatial = 0;  // SND_SPATIAL_MODE_*
  std::uint32_t latency = 0;  // SND_LATENCY_POLICY_*
  std::uint32_t stage = 0;    // SND_OUTPUT_STAGE_*
  float latencyOffsetSeconds = 0.0f;
  float stageAmount = 1.0f;
  float transitionSeconds = -1.0f;  // < 0: not authored
};

struct Candidate {
  Id id = 0;
  std::uint32_t kindMask = 0, transportMask = 0, layoutMask = 0, priority = 0;
  std::uint64_t bankSerial = 0;
  std::uint32_t row = 0;
  Fields fields;
};

struct Request {
  std::uint32_t mode = SND_OUTPUT_PROFILE_OFF;  // SND_OUTPUT_PROFILE_*
  std::uint32_t manualKind = 0;                 // MANUAL: device kind to select for (0 = the actual device)
  Id manualProfile = 0;                         // MANUAL: bank profile id (0 = none)
  bool neutral = false;                         // MANUAL: the neutral profile whatever the device (a freeze of
                                                // neutral; kOutputModeFlagNeutral), with kind = profile = 0
  bool live = false;                            // live override (device emulation) active
  DeviceInput liveDevice;
  Id liveProfile = 0;
};

struct Caps {
  std::uint32_t renderChannels = 2;
  std::uint32_t binauralPath = 0;  // SND_BINAURAL_PATH_*
};

struct Resolved {
  std::uint32_t source = 0;  // SND_OUTPUT_PROFILE_SOURCE_*
  Id profile = 0;            // bank profile id when source == BANK
  DeviceInput used;
  Fields fields;             // resolved (no INHERIT)
  std::uint32_t spatialEffective = SND_SPATIAL_MODE_PAN;
  std::uint32_t flags = 0;   // SND_OUTPUT_PROFILE_FLAG_* decided by the selection
};

// Neutral fields: no snapshot, PAN, DEVICE, stage OFF, offset 0, amount 1, transition not authored.
Fields NeutralFields() noexcept;
// The built-in profile of a device (no snapshot, latency DEVICE, offset 0, amount 1 in every row):
//   HEADPHONES, HEADSET, BLUETOOTH_HEADPHONES          -> BINAURAL, stage OFF
//   BUILTIN_SPEAKER                                    -> PAN, COMPACT_SPEAKER
//   HDMI with layout UNKNOWN / MONO / STEREO           -> PAN, TELEVISION
//   everything else (kinds that do not state a head-worn or speaker form included) -> PAN, OFF
Fields BuiltinFor(const DeviceInput& d) noexcept;
// Bank row c applies to device d (masks by bit number; an empty transport / layout mask matches all).
bool Matches(const Candidate& c, const DeviceInput& d) noexcept;
// a comes before b in the selection order (rule 5).
bool Precedes(const Candidate& a, const Candidate& b) noexcept;
// The device the selection uses for this request (rule 1).
DeviceInput UsedDevice(const Request& r, const DeviceInput& actual) noexcept;
// Rule 6 for a winning bank row: INHERIT / unknown enums -> BuiltinFor(d), floats sanitised.
Fields ResolveFields(const Fields& row, const DeviceInput& d) noexcept;

// Allocation-free selection; Offer the candidates in any order, then Finish.
class Selector {
 public:
  Selector(const Request& r, const DeviceInput& actual) noexcept;
  void Offer(const Candidate& c) noexcept;
  Resolved Finish(const Caps& caps) const noexcept;

 private:
  Request request_;
  DeviceInput used_;
  Id wanted_ = 0;
  bool haveWanted_ = false, haveMatch_ = false;
  Candidate wantedBest_{}, matchBest_{};
};

// Selector over c[0..n).
Resolved Resolve(const Request& r, const DeviceInput& actual, const Candidate* c, std::uint32_t n,
                 const Caps& caps) noexcept;

}  // namespace snd::core::profile

#endif  // SND_CORE_OUTPUT_PROFILE_HPP
