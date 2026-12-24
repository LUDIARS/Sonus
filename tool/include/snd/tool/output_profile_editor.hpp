// Output-profile editor model (project-format.md "outputProfile", bank format 2.2 OPRF, D-233 / D-234;
// FINAL F3-F5, seams S6 / S11). Edits the ProjectDocument (undoable, D-177: a refused or no-op set does not
// dirty it); the live values of a running game follow through LiveSync (each member is one OPRF cell,
// doc_build.cpp's member table) and the device preview goes through AuditionRouter (preview.hpp).
//
// One file per profile in "outputProfiles/". Members, in the project format's order: deviceKinds (names of
// snd_device_kind, never empty), transports / speakerLayouts ([] = any), snapshot (a snapshot reference: the
// editor writes its GUID), spatial / latency / stage (names, "inherit" = the device's built-in value),
// latencyOffsetMs [-1000, 1000], stageAmount [0, 1], transitionMs [0, 10000] (absent = the create-time
// config's time), priority (u32). A null member reads as an absent one (the default); the editor never
// writes null.
//
// Names <-> values: snd/buildtool/output_profile_names.hpp (the build tool's tables; no second table here).
// Ranges: the bank checker's OutsideRangeNoDaz with its limits (snd/format/bank_check.hpp); a member's current
// text is read the way the build reads it (json::Value::AsDouble, from_chars; a literal the build refuses is never
// the same value, so a setter rewrites it). So a value the editor takes is one the build takes, whatever the
// thread's FTZ / DAZ state (shown by the DAZ / FTZ tests with gcc 13's libstdc++, which both compilers here use;
// other standard libraries not checked).
//
// Resolve: what the runtime would choose for a device in mode AUTO, from the document's current build:
// the candidates are the build's OPRF rows (banks in build order = registration order, rows in bank order)
// read the way core reads them (core/src/output_profile_bank.cpp: milliseconds to seconds, transitionMs below 0
// = not authored, decided on the bits) in core's floating-point mode (FTZ / DAZ on while the rows are read, as
// in RenderBlock: a subnormal quotient is 0), and snd::core::profile::Resolve picks (the runtime's own selection
// code; no re-implementation of the rule).
//
// Not thread-safe; the UI thread owns it (like the document).
#ifndef SND_TOOL_OUTPUT_PROFILE_EDITOR_HPP
#define SND_TOOL_OUTPUT_PROFILE_EDITOR_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "snd/core/output_profile.hpp"
#include "snd/tool/document.hpp"

namespace snd::tool {

struct DocBuild;  // doc_build.hpp

// The members of one profile as the build reads them (absent / null = the default).
struct OutputProfileValues {
  std::string guid;
  std::string name;
  std::string bank;                         // bank GUID ("" = none / unresolved)
  std::vector<std::uint32_t> deviceKinds;   // ascending, no repeats (snd_device_kind)
  std::vector<std::uint32_t> transports;    // [] = any
  std::vector<std::uint32_t> speakerLayouts;
  std::string snapshot;                     // snapshot GUID ("" = none; the raw text if it does not resolve)
  std::uint32_t spatial = SND_SPATIAL_MODE_INHERIT;
  std::uint32_t latency = SND_LATENCY_POLICY_INHERIT;
  float latencyOffsetMs = 0.0f;
  std::uint32_t stage = SND_OUTPUT_STAGE_INHERIT;
  float stageAmount = 1.0f;
  std::optional<float> transitionMs;        // nullopt = not authored
  std::uint32_t priority = 0;
  Id runtimeId = 0;                         // snd_hash_id(name): OPRF.id and the state's profile_id
};

// One row of the device-kind matrix: what AUTO picks for that kind with the given transport / layout.
struct OutputProfileChoice {
  std::uint32_t kind = 0;
  core::profile::Resolved resolved;
  std::string guid;  // the document profile that won ("" = built-in / none)
};

class OutputProfileEditor {
 public:
  explicit OutputProfileEditor(ProjectDocument& doc) : doc_(doc) {}

  // GUIDs of every outputProfile object, in name order.
  std::vector<std::string> Profiles() const;
  // A new profile in bank `bankGuid` (a bank object) with deviceKinds ["headphones"] (the list may not be
  // empty). "" if the bank is not a bank or the name is refused (document rules).
  std::string AddProfile(const std::string& name, const std::string& bankGuid);
  bool RemoveProfile(const std::string& profile);  // refused while referenced (document rule)
  bool RenameProfile(const std::string& profile, const std::string& name);  // keeps the old name as an alias
  bool SetBank(const std::string& profile, const std::string& bankGuid);

  // Setters refuse invalid values before touching the document (false, nothing changes). The same value
  // again (by meaning: masks for the lists, numbers by value) is true and writes nothing.
  bool SetDeviceKinds(const std::string& profile, const std::vector<std::uint32_t>& kinds);  // not empty, each < 18
  bool SetTransports(const std::string& profile, const std::vector<std::uint32_t>& transports);  // each < 14; [] = any
  bool SetSpeakerLayouts(const std::string& profile, const std::vector<std::uint32_t>& layouts);  // each <= 6
  // "" removes the snapshot; else a snapshot object that is in a bank. Whether the profile's bank reaches the
  // snapshot's bank (depends on it, directly or not) is not checked here: the build refuses an unreachable one
  // ("snapshot 'Y' belongs to bank 'Z' but bank 'B' does not depend on it") and the problems list shows it.
  bool SetSnapshot(const std::string& profile, const std::string& snapshotGuid);
  bool SetSpatial(const std::string& profile, std::uint32_t mode);                 // SND_SPATIAL_MODE_*
  bool SetLatency(const std::string& profile, std::uint32_t policy, float offsetMs);  // offset [-1000, 1000]
  bool SetStage(const std::string& profile, std::uint32_t preset, float amount);      // amount [0, 1]
  bool SetTransitionMs(const std::string& profile, std::optional<float> ms);  // nullopt = not authored; [0, 10000]
  bool SetPriority(const std::string& profile, std::uint32_t priority);

  // The profile's members (false: not an outputProfile).
  bool Get(const std::string& profile, OutputProfileValues* out) const;

  // --- what the runtime would do ------------------------------------------------------------
  // The candidates of `build` as core offers them: one image per bank (a language bank's variants share its
  // id and carry the same rows; the runtime registers one), row = the OPRF row. `order` (bank ids, first
  // registered first) is the runtime's registration order: bankSerial = position + 1, and a bank not in it is
  // not registered there (no candidates). Empty `order`: the build order is assumed. Ties of equally specific
  // rows with the same priority in different banks are decided by that order (the later registered bank wins),
  // so a hot reload or the game's own load order can change the winner: pass the order the game has when
  // connected (LiveSync::registrationOrder, IPreviewEngine::BankOrder).
  static std::vector<core::profile::Candidate> Candidates(const DocBuild& build, const std::vector<Id>& order = {});
  // What AUTO picks for `device`. renderChannels and binauralPath are the caps of the system that renders (the
  // game's or the preview engine's render layout and snd_binaural_info.path: the UI lets the author pick them).
  core::profile::Resolved Resolve(const DocBuild& build, const core::profile::DeviceInput& device,
                                  std::uint32_t renderChannels, std::uint32_t binauralPath,
                                  const std::vector<Id>& order = {}) const;
  // The document profile of a runtime id ("" if none).
  std::string ProfileOfId(Id runtimeId) const;
  // Every device kind (0..17) with this transport / layout / channels: the matrix of the UI.
  std::vector<OutputProfileChoice> Matrix(const DocBuild& build, std::uint32_t transport, std::uint32_t layout,
                                          std::uint32_t channels, std::uint32_t renderChannels,
                                          std::uint32_t binauralPath, const std::vector<Id>& order = {}) const;
  // Rows that can never win, ties decided by the row order in a bank ("'A' wins over 'B' by name order") and
  // ties across banks decided by the registration order ("'A' wins over 'B' by bank registration order";
  // the loser is not called "never wins" for those), for the UI's warning list. One line per finding, stable.
  std::vector<std::string> Diagnostics(const DocBuild& build, const std::vector<Id>& order = {}) const;

 private:
  const DocObject* Profile(const std::string& guid) const;
  bool SetList(const std::string& profile, const char* member, const std::vector<std::uint32_t>& values,
               std::uint32_t limit, bool mayBeEmpty);
  bool SetName(const std::string& profile, const char* member, std::uint32_t value, std::uint32_t limit);
  ProjectDocument& doc_;
};

// Text of the names tables (output_profile_names.hpp); "" for a value without a name.
std::string DeviceKindName(std::uint32_t kind);
std::string TransportName(std::uint32_t transport);
std::string SpeakerLayoutName(std::uint32_t layout);
std::string SpatialModeName(std::uint32_t mode);
std::string LatencyPolicyName(std::uint32_t policy);
std::string OutputStageName(std::uint32_t stage);
// The state of a game / the preview in one line: "profile 'X' (bank) for headphones/usb/stereo/2ch: binaural,
// stage off, latency device; flags auto, transitioning". `nameOf` may be null (ids shown in hex).
std::string OutputStateText(const snd_output_profile_state& s, const OutputProfileEditor* nameOf = nullptr);

}  // namespace snd::tool

#endif  // SND_TOOL_OUTPUT_PROFILE_EDITOR_HPP
