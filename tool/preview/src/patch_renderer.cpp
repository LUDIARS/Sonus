// Rendering suggested patches with the preview engine (patch_renderer.hpp).
#include "snd/tool/preview/patch_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "snd/id.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/document.hpp"
#include "snd/tool/preview/preview_engine.hpp"

namespace snd::tool::preview {
namespace {

namespace json = buildtool::json;

std::string Guid(std::uint32_t n) {
  char buf[40];
  std::snprintf(buf, sizeof buf, "5a9e0000-0000-4000-8000-%012x", n);
  return buf;
}

std::string EventName(std::size_t i) { return "Suggest/" + std::to_string(i); }

// Frames after the stop to let the stop's fade end before the next patch.
constexpr std::uint32_t kFlushBlocks = 16;

}  // namespace

PatchRenderer::PatchRenderer() = default;
PatchRenderer::~PatchRenderer() = default;

std::vector<std::pair<std::string, std::string>> PatchRenderer::BatchFiles(
    const std::vector<suggest::PatchSpec>& specs) {
  std::vector<std::pair<std::string, std::string>> f;
  f.emplace_back("project.json", "{\"type\": \"project\", \"guid\": \"" + Guid(1) +
                                     "\", \"name\": \"Suggest\", \"formatVersion\": 1}");
  f.emplace_back("banks/Suggest.json", "{\"type\": \"bank\", \"guid\": \"" + Guid(2) + "\", \"name\": \"Suggest\"}");
  f.emplace_back("buses/Master.json", "{\"type\": \"bus\", \"guid\": \"" + Guid(3) +
                                          "\", \"name\": \"Master\", \"bank\": \"Suggest\", \"master\": true}");
  for (std::size_t i = 0; i < specs.size(); ++i) {
    json::Value ev = json::MakeObject();
    json::Add(ev, "type", json::MakeString("event"));
    json::Add(ev, "guid", json::MakeString(Guid(0x100u + static_cast<std::uint32_t>(i))));
    json::Add(ev, "name", json::MakeString(EventName(i)));
    json::Add(ev, "bank", json::MakeString("Suggest"));
    json::Value clip = json::MakeObject();
    json::Add(clip, "synth", suggest::ToSynthJson(specs[i]));
    json::Value clips = json::MakeArray();
    clips.items.push_back(std::move(clip));
    json::Value track = json::MakeObject();
    json::Add(track, "clips", std::move(clips));
    json::Value tracks = json::MakeArray();
    tracks.items.push_back(std::move(track));
    json::Add(ev, "tracks", std::move(tracks));
    f.emplace_back("events/Suggest_" + std::to_string(i) + ".json", json::Write(ev));
  }
  return f;
}

bool PatchRenderer::EnsureEngine(std::string* error) {
  if (engine_) return true;
  PreviewEngineDesc desc;
  desc.output = PreviewOutput::Manual;
  desc.liveLink = false;
  engine_ = PreviewEngine::Create(desc, error);
  return engine_ != nullptr;
}

std::uint32_t PatchRenderer::sampleRate() const {
  return engine_ ? engine_->Status().sampleRate : PreviewConfig().sample_rate;
}

bool PatchRenderer::Render(const std::vector<suggest::PatchSpec>& specs, const std::vector<double>& seconds,
                           std::vector<std::vector<float>>* out, std::string* error) {
  std::string scratch;
  if (error == nullptr) error = &scratch;
  if (out == nullptr || seconds.size() != specs.size()) {
    *error = "PatchRenderer::Render: one length per patch and an output are needed";
    return false;
  }
  out->clear();
  if (specs.empty()) return true;
  if (!EnsureEngine(error)) return false;

  ProjectDocument doc;
  std::map<std::string, std::string> files;
  for (auto& [path, text] : BatchFiles(specs)) files[path] = std::move(text);
  if (!doc.LoadFiles(files)) {
    *error = "the suggestion project did not load";
    return false;
  }
  const DocBuild build = BuildDocument(doc);
  if (!build.ok) {
    *error = "the suggested patches did not build";
    for (const auto& issue : build.issues) {
      if (issue.error) {
        *error += ": " + issue.text;
        break;
      }
    }
    return false;
  }
  if (!engine_->LoadBuild(build, error)) return false;

  const PreviewStatus status = engine_->Status();
  const std::uint32_t channels = std::max(1u, status.channels);
  const std::uint32_t blockFrames = std::max(1u, status.blockFrames);
  std::vector<std::vector<float>> result(specs.size());
  std::vector<float> buffer;
  for (std::size_t i = 0; i < specs.size(); ++i) {
    const std::uint64_t playback = engine_->Play(HashId(EventName(i)), nullptr);
    if (playback == 0) {
      *error = "patch " + std::to_string(i) + " did not start: " + engine_->Status().error;
      return false;
    }
    const auto frames = static_cast<std::uint64_t>(std::ceil(std::max(0.0, seconds[i]) * status.sampleRate));
    const auto blocks = static_cast<std::uint32_t>((frames + blockFrames - 1) / blockFrames);
    buffer.clear();
    engine_->Render(blocks, &buffer);
    auto& mono = result[i];
    mono.resize(std::min<std::uint64_t>(frames, buffer.size() / channels));
    for (std::size_t f = 0; f < mono.size(); ++f) {
      float s = 0.0f;
      for (std::uint32_t c = 0; c < channels; ++c) s += buffer[f * channels + c];
      mono[f] = s / static_cast<float>(channels);
    }
    engine_->StopAll();
    engine_->Render(kFlushBlocks, nullptr);
  }
  *out = std::move(result);
  return true;
}

}  // namespace snd::tool::preview
