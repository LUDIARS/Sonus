// Project kind "outputProfile" -> bank chunk OPRF (bank format 2.2, D-233 / D-234;
// spec/interface/project-format.md "outputProfile").
#ifndef SND_BUILDTOOL_SRC_OUTPUT_PROFILE_EMIT_HPP
#define SND_BUILDTOOL_SRC_OUTPUT_PROFILE_EMIT_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "project.hpp"
#include "snd/buildtool/bank_writer.hpp"
#include "snd/buildtool/diagnostics.hpp"
#include "snd/format/bank_check.hpp"

namespace snd::buildtool::detail {

// Runtime limit of OPRF rows per bank (bank-format.md §8, CheckOutputProfiles).
inline constexpr std::uint32_t kMaxOutputProfilesPerBank = 64;
// The same number as the checker's (and core's reader, output_profile_bank.cpp): the build tool must
// not stop below or above the limit the runtime enforces.
static_assert(kMaxOutputProfilesPerBank == ::snd::bank_format::check::detail::kMaxOutputProfileRows,
              "OPRF row limit: the build tool and the bank checker disagree");

// True when bank `from` may use objects of bank `to` (same bank or a transitive dependency).
using BankReachFn = std::function<bool(const std::string& from, const std::string& to)>;

// One profile as it goes into an OPRF row (values already validated and narrowed).
struct OutputProfileRow {
  const Object* object = nullptr;
  std::uint32_t kindMask = 0, transportMask = 0, layoutMask = 0;
  Id snapshot = 0;
  std::uint32_t spatialMode = 0, latencyPolicy = 0, stagePreset = 0;
  float latencyOffsetMs = 0.0f, stageAmount = 1.0f, transitionMs = -1.0f;
  std::uint32_t priority = 0;
};

// Reads one profile object; reports every problem of its own members at their position.
// Returns false (and leaves `out` partly filled) when an error was reported.
bool ReadOutputProfile(const Project& p, const Object& o, Diagnostics& d, OutputProfileRow* out);

// Project-wide checks, once per build after the bank dependencies are known: the members of every
// profile, a profile without "bank" (warning), its snapshot in no bank or in a bank that the
// profile's bank cannot reach (errors), more than 64 profiles in one bank (error) and two profiles
// of one bank that match the same device with the same specificity and priority (warning).
void CheckOutputProfiles(const Project& p, const BankReachFn& reach, Diagnostics& d);

// Writes the OPRF rows of the profiles assigned to `bank`, in name order. Diagnostics are reported
// by CheckOutputProfiles; problems here are not reported again. Returns the objects written.
std::vector<const Object*> EmitOutputProfiles(const Project& p, const std::string& bank, TableBuilder& oprf);

}  // namespace snd::buildtool::detail

#endif  // SND_BUILDTOOL_SRC_OUTPUT_PROFILE_EMIT_HPP
