// Output profiles at run time (device-adaptive audio WP-07 §2-§4, §6; seams S5, S7, S12, S13).
//
// Inputs, all recorded or registered (replay determinism, FINAL F5): the output device (ApplySnapshot
// variant 2), the mode and the manual choice (variant 3), the player latency offset (variant 4), a
// live override of kind OutputDevice, the registered banks' rows (seam S7) and four create-time config
// values. UpdateOutputProfile runs the pure selection (snd/core/output_profile.hpp) at the end of
// ApplyCommands on the audio thread, in command order, and switches without a step:
//   snapshot layer  a profile-private weight per snapshot slot (snapWeight), added to the game's
//                   own request in EvaluateDspParams (min(1, game + profile), O8);
//   output stage    OutputStageSetTarget (output_stage.hpp);
//   spatial mode    BinauralRequest (binaural_host.hpp);
//   latency         policy + offset published in the status (one seqlock write, D-231).
// The status is the one place any thread reads the profile from (GetOutputProfileState, the owner's
// timing in Update).
//
// Known limits (documented, D-227 / D-231):
//  - Unloading the only bank that defines the active profile's snapshot removes the snapshot row at
//    once (its profile weight is reset with the slot), exactly as for a game-applied snapshot today.
//  - The latency policy changes reported timings only. An event rendered before a switch but drained
//    after it gets the policy / offset pair read at drain time (the device latency behaves so too).
//    UNVERIFIED(Bluetooth latency): no accuracy is claimed for the latency a Bluetooth device reports.
//  - Freeze (SelectOutputProfile(0, 0)) keeps a bank profile by id, otherwise the used device kind. A
//    request cannot name "neutral" or "unknown": frozen while mode OFF was active, MANUAL then picks
//    the built-in of that kind; frozen with the kind UNKNOWN, MANUAL follows the device (manual kind 0).
//  - A preset change of the output stage waits for the first block start where its amount is 0, so
//    the change takes up to one block longer than the transition time.
#ifndef SND_CORE_SRC_OUTPUT_PROFILE_HPP
#define SND_CORE_SRC_OUTPUT_PROFILE_HPP

#include <atomic>
#include <cstdint>

#include "snd/core/core.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/internal/commands.hpp"
#include "snd/internal/common.hpp"

namespace snd::core {

using Impl = System::Impl;

struct OutputProfilePriv {
  // Inputs (audio thread: variants, live override; create).
  profile::Request request;      // mode / manualKind / manualProfile (live fields filled per selection)
  profile::DeviceInput device;   // the actual device (variant 2)
  double playerOffsetSeconds = 0.0;
  std::uint32_t dirty = 1;       // inputs changed: select at the next UpdateOutputProfile
  std::uint32_t snapOnce = 0;    // kOutputModeFlagSnap: the next switch uses shortFadeFrames
  // Live override signature (seam S12): the used OutputDevice entry, compared every block.
  std::uint32_t liveUsed = 0, liveValue = 0;
  Id liveId = 0;
  // Selection state (audio thread).
  profile::Resolved active;
  std::uint32_t changeCount = 0;         // switches of the applied profile (UpdateOutputProfile's table)
  std::uint32_t shownMode = 0;           // request.mode at create / the last Switch or Restate
  std::uint32_t activeNeutral = 0;       // active came from the neutral manual choice (Request::neutral)
  std::uint32_t flags = 0;               // active.flags | SNAPSHOT_MISSING | TRANSITIONING
  std::uint32_t snapSlot = 0xFFFFFFFFu;  // snapshot slot the profile layer ramps to 1, or none
  float transitionSeconds = 0.0f;        // of the last switch
  ClockSample transitionEnd = 0;
  double offsetSeconds = 0.0;            // published effective offset
  TimedRamp* snapWeight = nullptr;       // [cfg.snapCap], profile-private weight per snapshot slot
  std::uint64_t bankSerialNext = 1;      // BankRecord::registerSerial of the next registration
  // Tests only (System::SetOutputProfileRowsForTesting): rows offered after seam S7's.
  const profile::Candidate* testRows = nullptr;
  std::uint32_t testRowCount = 0;
  // Status (seqlock: the audio thread writes with base::AtomicCopyIn, readers retry).
  struct alignas(64) Status {
    std::atomic<std::uint32_t> seq{0};
    std::uint32_t reserved = 0;
    snd_output_profile_state s{};
  } status;
  // Owner thread only (Update): the policy / offset pair of the latest successful read.
  std::uint32_t ownerPolicy = SND_LATENCY_POLICY_DEVICE;
  double ownerOffset = 0.0;
};

// Create: validates the 1.3 config values core reads (mode, transition), allocates the snapshot
// layer and the output stage, publishes the status of the state at create.
snd_result InitOutputProfile(Impl& im) noexcept;
// Audio thread, ApplyCommands: ApplySnapshot with reserved > 1 (variants 2..4; anything else dropped).
void ApplyOutputProfileVariant(Impl& im, const cmd::ApplySnapshot& c) noexcept;
// Audio thread, at the very end of ApplyCommands (also while suspended).
void UpdateOutputProfile(Impl& im) noexcept;
// Audio thread, bank_registry.cpp: a snapshot slot is freed (its profile weight is reset).
void OutputProfileSnapshotFreed(Impl& im, std::uint32_t slot) noexcept;
// Audio thread, bank_registry.cpp: a bank was registered / unregistered.
void OutputProfileBankRegistered(Impl& im, std::uint64_t* registerSerial) noexcept;
void OutputProfileBankUnregistered(Impl& im) noexcept;
// Owner thread (Update): the latency term of snd_timing for this update's drain,
// (policy != OFFSET_ONLY ? device : 0) + offset, from one consistent status read (16 tries; on failure
// the pair of the previous update).
double OutputTimingLatency(Impl& im) noexcept;
// Seam S7 (output_profile_bank.cpp, WP-09 takes it over): every bank-authored profile row of every
// registered bank, in any order.
void ForEachOutputProfileRow(const Impl& im, void (*visit)(void* user, const profile::Candidate&),
                             void* user) noexcept;

}  // namespace snd::core

#endif  // SND_CORE_SRC_OUTPUT_PROFILE_HPP
