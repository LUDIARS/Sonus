// Printing suggestions and writing previews (suggest_report.hpp).
#include "suggest_report.hpp"

#include <cstdio>

#include "snd/buildtool/json.hpp"
#include "snd/buildtool/wav.hpp"
#include "snd/tool/document.hpp"
#include "suggest_io.hpp"

namespace sonus_suggest {
namespace {

namespace json = snd::buildtool::json;
namespace sg = snd::tool::suggest;

std::string Name(std::size_t i, const sg::Suggestion& s) { return std::to_string(i + 1) + "_" + s.recipe->id; }

}  // namespace

void PrintText(const std::vector<sg::Suggestion>& list) {
  for (std::size_t i = 0; i < list.size(); ++i) {
    const auto& s = list[i];
    std::printf("%2zu. %s (%s)  score %.2f  %s\n", i + 1, s.recipe->titleJa, s.recipe->id, s.score, s.reason.c_str());
    std::printf("    %s\n", sg::DescribeKnobs(*s.recipe, s.knobs).c_str());
    if (s.patch.endless()) {
      std::printf("    %zu nodes, PTCH %zu bytes, endless (loop)\n", s.patch.nodes.size(), s.programBytes);
    } else {
      std::printf("    %zu nodes, PTCH %zu bytes, %.2f s\n", s.patch.nodes.size(), s.programBytes,
                  s.patch.LengthSeconds());
    }
  }
}

std::string ToJson(const std::vector<sg::Suggestion>& list) {
  json::Value arr = json::MakeArray();
  for (const auto& s : list) {
    json::Value o = json::MakeObject();
    json::Add(o, "recipe", json::MakeString(s.recipe->id));
    json::Add(o, "title", json::MakeString(s.recipe->titleJa));
    json::Add(o, "score", json::MakeNumber(snd::tool::FormatNumber(s.score)));
    json::Add(o, "variant", json::MakeNumber(std::to_string(s.variant)));
    json::Add(o, "reason", json::MakeString(s.reason));
    json::Value knobs = json::MakeObject();
    for (std::size_t k = 0; k < s.knobs.size() && k < s.recipe->knobs.size(); ++k) {
      json::Add(knobs, s.recipe->knobs[k].name, json::MakeNumber(snd::tool::FormatNumber(s.knobs[k])));
    }
    json::Add(o, "knobs", std::move(knobs));
    json::Add(o, "programBytes", json::MakeNumber(std::to_string(s.programBytes)));
    json::Add(o, "synth", sg::ToSynthJson(s.patch));
    arr.items.push_back(std::move(o));
  }
  return json::Write(arr);
}

bool WritePreviews(sg::IPatchRenderer& renderer, const std::vector<sg::Suggestion>& list, const std::string& dir,
                   double loopSeconds, std::string* error) {
  if (!MakeDirectory(dir)) {
    *error = "cannot create " + dir;
    return false;
  }
  std::vector<sg::PatchSpec> specs;
  std::vector<double> seconds;
  for (const auto& s : list) {
    specs.push_back(s.patch);
    seconds.push_back(s.patch.endless() ? loopSeconds : s.patch.LengthSeconds() + 0.1);
  }
  std::vector<std::vector<float>> out;
  if (!renderer.Render(specs, seconds, &out, error)) return false;
  for (std::size_t i = 0; i < list.size(); ++i) {
    snd::buildtool::PcmData pcm;
    pcm.channels = 1;
    pcm.sampleRate = renderer.sampleRate();
    pcm.frames = out[i].size();
    pcm.samples = out[i];
    const std::string path = dir + "/" + Name(i, list[i]) + ".wav";
    if (!WriteFile(path, snd::buildtool::WriteWav(pcm, snd::buildtool::WavSampleFormat::Int16))) {
      *error = "cannot write " + path;
      return false;
    }
    std::printf("wrote %s\n", path.c_str());
  }
  return true;
}

}  // namespace sonus_suggest
