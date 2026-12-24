// PatchSpec, PatchBuilder and their JSON / PTCH forms (patch_spec.hpp).
#include "snd/tool/suggest/patch_spec.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "snd/tool/document.hpp"

namespace snd::tool::suggest {
namespace {

namespace pt = bank_format::patch;
namespace json = buildtool::json;

const pt::OpInfo& Info(PatchOp op) { return pt::kOps[static_cast<unsigned>(op)]; }

std::uint8_t WaveformIndex(const std::string& w) {
  static const char* const kNames[] = {"sine", "saw", "square", "triangle", "pulse"};
  for (std::uint8_t i = 0; i < 5; ++i) {
    if (w == kNames[i]) return i;
  }
  return 255;
}

}  // namespace

double PatchSpec::LengthSeconds() const {
  if (gateFrames == 0) return 0.0;
  double release = 0.0;
  for (const auto& n : nodes) {
    if (n.op == PatchOp::Adsr && n.args.size() == 4) release = std::max(release, double(n.args[3]));
  }
  return double(gateFrames) / kGateRate + release;
}

std::string PatchBuilder::Append(PatchOp op, std::vector<std::string> inputs, std::vector<float> args,
                                 std::string waveform) {
  const auto& info = Info(op);
  for (unsigned j = 0; j < args.size() && j < 4; ++j) {
    const float v = std::isfinite(args[j]) ? args[j] : 0.0f;
    args[j] = static_cast<float>(std::clamp(double(v), info.bounds[j].lo, info.bounds[j].hi));
  }
  SpecNode n;
  n.id = "n" + std::to_string(spec_.nodes.size());
  n.op = op;
  n.inputs = std::move(inputs);
  n.args = std::move(args);
  n.waveform = std::move(waveform);
  spec_.nodes.push_back(std::move(n));
  return spec_.nodes.back().id;
}

std::string PatchBuilder::Const(float value) { return Append(PatchOp::Constant, {}, {value}); }
std::string PatchBuilder::Osc(const std::string& waveform, float hz, float duty) {
  return Append(PatchOp::Oscillator, {}, {hz, duty}, waveform);
}
std::string PatchBuilder::Noise() { return Append(PatchOp::WhiteNoise, {}, {}); }
std::string PatchBuilder::Add(const std::string& a, const std::string& b) { return Append(PatchOp::Add, {a, b}, {}); }
std::string PatchBuilder::Mul(const std::string& a, const std::string& b) {
  return Append(PatchOp::Multiply, {a, b}, {});
}
std::string PatchBuilder::Lowpass(const std::string& in, float hz) { return Append(PatchOp::Lowpass, {in}, {hz}); }
std::string PatchBuilder::Adsr(float attack, float decay, float sustain, float release) {
  return Append(PatchOp::Adsr, {}, {attack, decay, sustain, release});
}
std::string PatchBuilder::Lfo(float hz) { return Append(PatchOp::Lfo, {}, {hz}); }
std::string PatchBuilder::Hold(float hz) { return Append(PatchOp::RandomHold, {}, {hz}); }
std::string PatchBuilder::Clip(const std::string& in, float threshold) {
  return Append(PatchOp::Clip, {in}, {threshold});
}
std::string PatchBuilder::Gain(const std::string& in, float gain) { return Mul(in, Const(gain)); }
std::string PatchBuilder::Sum(const std::vector<std::string>& ins) {
  if (ins.empty()) return Const(0.0f);
  std::string acc = ins[0];
  for (std::size_t i = 1; i < ins.size(); ++i) acc = Add(acc, ins[i]);
  return acc;
}

PatchSpec PatchBuilder::Finish(const std::string& in, double gateSeconds) {
  Append(PatchOp::Output, {in}, {});
  PatchSpec out = std::move(spec_);
  out.gateFrames = gateSeconds > 0.0 ? static_cast<std::uint64_t>(std::llround(gateSeconds * kGateRate)) : 0u;
  if (gateSeconds > 0.0 && out.gateFrames == 0) out.gateFrames = 1;
  spec_ = PatchSpec{};
  return out;
}

json::Value ToSynthJson(const PatchSpec& spec) {
  json::Value synth = json::MakeObject();
  json::Add(synth, "kind", json::MakeString("patch"));
  json::Add(synth, "channels", json::MakeNumber(std::to_string(spec.channels)));
  json::Add(synth, "gateFrames", json::MakeNumber(std::to_string(spec.gateFrames)));
  json::Add(synth, "output", json::MakeString(spec.nodes.empty() ? std::string() : spec.nodes.back().id));
  json::Value nodes = json::MakeArray();
  for (const auto& n : spec.nodes) {
    json::Value o = json::MakeObject();
    json::Add(o, "id", json::MakeString(n.id));
    json::Add(o, "op", json::MakeString(Info(n.op).name));
    if (!n.waveform.empty()) json::Add(o, "waveform", json::MakeString(n.waveform));
    if (!n.inputs.empty()) {
      json::Value in = json::MakeArray();
      for (const auto& i : n.inputs) in.items.push_back(json::MakeString(i));
      json::Add(o, "inputs", std::move(in));
    }
    if (!n.args.empty()) {
      json::Value args = json::MakeArray();
      for (float a : n.args) args.items.push_back(json::MakeNumber(FormatNumber(a)));
      json::Add(o, "args", std::move(args));
    }
    nodes.items.push_back(std::move(o));
  }
  json::Add(synth, "nodes", std::move(nodes));
  return synth;
}

std::vector<std::uint8_t> EncodeProgram(const PatchSpec& spec) {
  const auto count = static_cast<unsigned>(spec.nodes.size());
  if (count < 2 || count > pt::kPatchMaxNodes) return {};
  std::map<std::string, std::uint8_t> index;
  std::vector<pt::PatchNode> nodes(count);
  for (unsigned i = 0; i < count; ++i) {
    const auto& s = spec.nodes[i];
    const auto& info = Info(s.op);
    if (s.inputs.size() != info.inputs || s.args.size() != info.args) return {};
    auto& n = nodes[i];
    n.op = s.op;
    if (s.op == PatchOp::Oscillator) {
      n.waveform = WaveformIndex(s.waveform);
      if (n.waveform > 4) return {};
    } else if (!s.waveform.empty()) {
      return {};
    }
    for (unsigned j = 0; j < s.inputs.size(); ++j) {
      auto it = index.find(s.inputs[j]);
      if (it == index.end()) return {};
      (j == 0 ? n.a : n.b) = it->second;
    }
    for (unsigned j = 0; j < s.args.size(); ++j) n.arg[j] = s.args[j];
    if (!index.emplace(s.id, static_cast<std::uint8_t>(i)).second) return {};
  }
  std::vector<std::uint8_t> bytes(pt::PatchProgramBytes(count));
  if (pt::Encode(nodes.data(), count, bytes.data(), bytes.size()) == 0) return {};
  return bytes;
}

}  // namespace snd::tool::suggest
