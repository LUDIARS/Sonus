// A runtime patch as the sound-effect suggester builds it (D-06 inline form, PTCH v1).
//
// The suggester only proposes what the game can play: the 11 PTCH v1 ops of the contract table
// (snd/format/patch_program.hpp), at most 16 nodes, every node feeding the output. PatchBuilder
// appends nodes in dependency order (an input always names an earlier node), clamps every argument
// to the op's range and names the nodes n0, n1, ... so the spec maps one to one onto PTCH.
//
// ToSynthJson gives the clip's "synth" member (project-format.md, kind "patch"); EncodeProgram the
// PTCH bytes the build writes for it (the same encoder, so a spec that encodes also builds).
#ifndef SND_TOOL_SUGGEST_PATCH_SPEC_HPP
#define SND_TOOL_SUGGEST_PATCH_SPEC_HPP

#include <cstdint>
#include <string>
#include <vector>

#include "snd/buildtool/json.hpp"
#include "snd/format/patch_program.hpp"

namespace snd::tool::suggest {

using PatchOp = bank_format::patch::PatchOp;

// The sample rate gateFrames is counted in (the preview's and the default Config.sampleRate).
inline constexpr std::uint32_t kGateRate = 48000;

struct SpecNode {
  std::string id;
  PatchOp op = PatchOp::Constant;
  std::string waveform;             // oscillator only: sine, saw, square, triangle, pulse
  std::vector<std::string> inputs;  // ids of earlier nodes (as many as the op has)
  std::vector<float> args;          // as many as the op has, inside its range
};

struct PatchSpec {
  std::vector<SpecNode> nodes;  // dependency order; the last node is the output
  std::uint64_t gateFrames = 0;  // note length at kGateRate (0 = endless, a loop)
  std::uint32_t channels = 1;
  // How long the sound lasts (gate + longest release), 0 for an endless one.
  double LengthSeconds() const;
  bool endless() const { return gateFrames == 0; }
};

// Builds a PatchSpec node by node. Each function returns the new node's id.
class PatchBuilder {
 public:
  std::string Const(float value);
  std::string Osc(const std::string& waveform, float hz, float duty = 0.5f);
  std::string Noise();
  std::string Add(const std::string& a, const std::string& b);
  std::string Mul(const std::string& a, const std::string& b);
  std::string Lowpass(const std::string& in, float hz);
  // Seconds; the level is 0 at the start, 1 after `attack`, `sustain` after `decay`.
  std::string Adsr(float attack, float decay, float sustain, float release);
  std::string Lfo(float hz);         // sine in [-1, 1]
  std::string Hold(float hz);        // random value in [-1, 1], held for 1 / hz
  std::string Clip(const std::string& in, float threshold);
  // Helpers made of the ops above.
  std::string Gain(const std::string& in, float gain);           // Mul by a constant
  std::string Sum(const std::vector<std::string>& ins);          // chain of Add
  // Ends the patch: the output node and the note length (seconds, 0 = endless).
  PatchSpec Finish(const std::string& in, double gateSeconds);
  std::size_t count() const { return spec_.nodes.size(); }

 private:
  std::string Append(PatchOp op, std::vector<std::string> inputs, std::vector<float> args,
                     std::string waveform = std::string());
  PatchSpec spec_;
};

// The clip's "synth" object (kind "patch", nodes, output, gateFrames, channels).
buildtool::json::Value ToSynthJson(const PatchSpec& spec);
// PTCH v1 bytes; empty if the spec breaks a rule of the contract (then the build refuses it too).
std::vector<std::uint8_t> EncodeProgram(const PatchSpec& spec);

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_PATCH_SPEC_HPP
