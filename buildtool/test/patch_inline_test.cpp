// Inline Patch programs (project-format.md "synth" / D-06) with the contract 1.4 nodes:
// Input and Random (D-246, D-247), the modulation input, and the stage-2 nodes (D-249).
#include <cstdint>
#include <string>
#include <vector>

#include "patch_runtime.hpp"
#include "snd/buildtool/json.hpp"
#include "snd/format/patch_program.hpp"
#include "snd/test/test.hpp"

namespace json = snd::buildtool::json;
namespace pt = snd::bank_format::patch;

namespace {
struct Compiled {
  bool ok = false;
  std::string message;
  std::vector<pt::PatchNode> nodes;
};
Compiled Compile(const std::string& nodes, const std::string& output = "out") {
  Compiled c;
  json::Value synth;
  json::ParseError error{};
  const std::string text = R"({"kind": "patch", "output": ")" + output + R"(", "nodes": [)" + nodes + "]}";
  if (!json::Parse(text, &synth, &error)) {
    c.message = "json";
    return c;
  }
  std::vector<std::uint8_t> bytes;
  const json::Value* at = &synth;
  c.ok = snd::buildtool::patch::CompileInline(synth, bytes, at, c.message);
  if (!c.ok) return c;
  c.nodes.resize(pt::kPatchMaxNodes);
  c.nodes.resize(pt::Decode(bytes.data(), bytes.size(), c.nodes.data()));
  return c;
}
}  // namespace

SND_TEST(BuildtoolPatchInline, StageTwoNodesCompileByName) {
  const auto c = Compile(R"(
    {"id": "n", "op": "whiteNoise"},
    {"id": "env", "op": "ramp", "args": [1, 0, 0.002]},
    {"id": "burst", "op": "multiply", "inputs": ["n", "env"]},
    {"id": "str", "op": "comb", "inputs": ["burst"], "args": [220, 0.995, 0.5]},
    {"id": "bp", "op": "bandpass", "inputs": ["str"], "args": [880, 2]},
    {"id": "hp", "op": "highpass", "inputs": ["bp"], "args": [40]},
    {"id": "sh", "op": "shaper", "inputs": ["hp"], "args": [2]},
    {"id": "dl", "op": "delay", "inputs": ["sh"], "args": [0.05, 0.3, 0.25]},
    {"id": "fm", "op": "phaseMod", "inputs": ["dl"], "args": [110, 0.5]},
    {"id": "out", "op": "output", "inputs": ["fm"]})");
  SND_CHECK_MSG(c.ok, "%s", c.message.c_str());
  SND_REQUIRE(c.ok);
  SND_REQUIRE(c.nodes.size() == 10u);
  const pt::PatchOp ops[] = {pt::PatchOp::WhiteNoise, pt::PatchOp::Ramp,     pt::PatchOp::Multiply, pt::PatchOp::Comb,
                             pt::PatchOp::Bandpass,   pt::PatchOp::Highpass, pt::PatchOp::Shaper,   pt::PatchOp::Delay,
                             pt::PatchOp::PhaseMod,   pt::PatchOp::Output};
  for (unsigned i = 0; i < 10; ++i) SND_CHECK(c.nodes[i].op == ops[i]);
  SND_CHECK_EQ(c.nodes[3].a, 2u);
  SND_CHECK_EQ(c.nodes[3].b, pt::kPatchNoInput);
  SND_CHECK_EQ(c.nodes[3].arg[1], 0.995f);
  SND_CHECK_EQ(c.nodes[7].arg[1], 0.3f);
}

SND_TEST(BuildtoolPatchInline, AModulationInputGoesToB) {
  // An input and a ramp move a comb and a phase modulator by octaves (one input more than the
  // required ones: the last is the modulation).
  const auto c = Compile(R"(
    {"id": "speed", "op": "input", "args": [2, 0.05, 0]},
    {"id": "sweep", "op": "ramp", "args": [1, 0, 0.3]},
    {"id": "n", "op": "whiteNoise"},
    {"id": "str", "op": "comb", "inputs": ["n", "speed"], "args": [110, 0.9, 0]},
    {"id": "fm", "op": "phaseMod", "inputs": ["str", "sweep"], "args": [220, 1]},
    {"id": "osc", "op": "oscillator", "waveform": "saw", "inputs": ["sweep"], "args": [55, 0.5]},
    {"id": "mix", "op": "add", "inputs": ["fm", "osc"]},
    {"id": "out", "op": "output", "inputs": ["mix"]})");
  SND_CHECK_MSG(c.ok, "%s", c.message.c_str());
  SND_REQUIRE(c.ok);
  SND_REQUIRE(c.nodes.size() == 8u);
  const auto index = [&](pt::PatchOp op) {
    for (unsigned i = 0; i < c.nodes.size(); ++i)
      if (c.nodes[i].op == op) return i;
    return 255u;
  };
  const auto& comb = c.nodes[index(pt::PatchOp::Comb)];
  SND_CHECK_EQ(comb.a, index(pt::PatchOp::WhiteNoise));
  SND_CHECK_EQ(comb.b, index(pt::PatchOp::Input));
  const auto& fm = c.nodes[index(pt::PatchOp::PhaseMod)];
  SND_CHECK_EQ(fm.a, index(pt::PatchOp::Comb));
  SND_CHECK_EQ(fm.b, index(pt::PatchOp::Ramp));
  const auto& osc = c.nodes[index(pt::PatchOp::Oscillator)];
  SND_CHECK_EQ(osc.a, pt::kPatchNoInput);
  SND_CHECK_EQ(osc.b, index(pt::PatchOp::Ramp));
}

SND_TEST(BuildtoolPatchInline, StageTwoErrors) {
  // Out of range, a modulation input where there is none, and an input index that is not an integer.
  for (const char* nodes : {
           R"({"id": "c", "op": "constant", "args": [1]}, {"id": "d", "op": "delay", "inputs": ["c"], "args": [2, 0, 1]}, {"id": "out", "op": "output", "inputs": ["d"]})",
           R"({"id": "c", "op": "constant", "args": [1]}, {"id": "s", "op": "shaper", "inputs": ["c", "c"], "args": [1]}, {"id": "out", "op": "output", "inputs": ["s"]})",
           R"({"id": "r", "op": "ramp", "inputs": [], "args": [0, 1]}, {"id": "out", "op": "output", "inputs": ["r"]})",
           R"({"id": "i", "op": "input", "args": [1.5, 0, 0]}, {"id": "out", "op": "output", "inputs": ["i"]})",
           R"({"id": "c", "op": "constant", "args": [1]}, {"id": "b", "op": "bandpass", "inputs": ["c"], "args": [100, 0]}, {"id": "out", "op": "output", "inputs": ["b"]})"}) {
    const auto c = Compile(nodes);
    SND_CHECK_MSG(!c.ok && !c.message.empty(), "accepted: %s", nodes);
  }
}
