// sonus-suggest: the sound-effect suggester on the command line (tool/README.md "sonus-suggest").
//
//   sonus-suggest recipes
//   sonus-suggest text "<description>" [common options]
//   sonus-suggest wav <file.wav> [--rounds <n>] [--only <id,id>] [common options]
//   sonus-suggest assets --project <dir> [--rounds <n>] [--limit <n>]
// Common options: --count <n>, --seed <n> (text), --json, --wav-dir <dir> (rendered previews),
//   --project <dir> --add <k> [--name <event>] [--bank <b>] [--bus <b>] [--category <c>]
//   (adds suggestion k as a new Event and saves the project).
// Exit status: 0 = suggestions given, 1 = nothing suggested (no recipe matched, a silent sound),
// 2 = bad usage, unreadable input or a failure to render / save.
#include <cstdio>
#include <cstdlib>
#include <type_traits>
#include <string>
#include <vector>

#include "snd/buildtool/wav.hpp"
#include "snd/tool/document.hpp"
#include "snd/tool/preview/patch_renderer.hpp"
#include "snd/tool/suggest/project_insert.hpp"
#include "snd/tool/suggest/suggester.hpp"
#include "suggest_io.hpp"
#include "suggest_report.hpp"

namespace {

namespace sg = snd::tool::suggest;
using namespace sonus_suggest;

const char* const kUsage =
    "usage: sonus-suggest recipes\n"
    "       sonus-suggest text \"<description>\" [options]\n"
    "       sonus-suggest wav <file.wav> [--rounds <n>] [--only <id,id>] [options]\n"
    "       sonus-suggest assets --project <dir> [--rounds <n>] [--limit <n>]\n"
    "options: --count <n>  --seed <n>  --json  --wav-dir <dir>\n"
    "         --project <dir> --add <k> [--name <event>] [--bank <b>] [--bus <b>] [--category <c>]\n"
    "exit status: 0 = suggestions, 1 = nothing suggested, 2 = bad usage or a failure\n";

struct Options {
  std::string command, input, project, wavDir, name, bank, bus, category;
  std::uint32_t count = 0, rounds = 3, limit = 0;
  std::uint64_t seed = 1;
  int add = 0;
  bool json = false;
  std::vector<std::string> only;
};

int Usage() {
  std::fprintf(stderr, "%s", kUsage);
  return 2;
}

bool Number(const std::string& s, std::uint64_t* out) {
  if (s.empty()) return false;
  char* end = nullptr;
  *out = std::strtoull(s.c_str(), &end, 10);
  return end != nullptr && *end == '\0';
}

std::vector<std::string> Split(const std::string& s) {
  std::vector<std::string> out;
  std::size_t at = 0;
  while (at <= s.size()) {
    const std::size_t comma = s.find(',', at);
    const std::string part = s.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
    if (!part.empty()) out.push_back(part);
    if (comma == std::string::npos) break;
    at = comma + 1;
  }
  return out;
}

bool Parse(const std::vector<std::string>& a, Options* o) {
  if (a.size() < 2) return false;
  o->command = a[1];
  for (std::size_t i = 2; i < a.size(); ++i) {
    const std::string& k = a[i];
    auto next = [&](std::string* v) {
      if (i + 1 >= a.size()) return false;
      *v = a[++i];
      return true;
    };
    auto number = [&](auto* v) {
      std::string s;
      std::uint64_t n = 0;
      if (!next(&s) || !Number(s, &n)) return false;
      *v = static_cast<std::remove_pointer_t<decltype(v)>>(n);
      return true;
    };
    std::string s;
    bool ok = true;
    if (k == "--count") ok = number(&o->count);
    else if (k == "--rounds") ok = number(&o->rounds);
    else if (k == "--limit") ok = number(&o->limit);
    else if (k == "--seed") ok = number(&o->seed);
    else if (k == "--add") ok = number(&o->add) && o->add > 0;
    else if (k == "--json") o->json = true;
    else if (k == "--wav-dir") ok = next(&o->wavDir);
    else if (k == "--project") ok = next(&o->project);
    else if (k == "--name") ok = next(&o->name);
    else if (k == "--bank") ok = next(&o->bank);
    else if (k == "--bus") ok = next(&o->bus);
    else if (k == "--category") ok = next(&o->category);
    else if (k == "--only") ok = next(&s), o->only = Split(s);
    else if (!k.empty() && k[0] == '-') ok = false;
    else if (o->input.empty()) o->input = k;
    else ok = false;
    if (!ok) return false;
  }
  return true;
}

int ListRecipes() {
  for (const auto& r : sg::Recipes()) {
    std::printf("%-10s %s / %s%s\n  words:", r.id, r.titleJa, r.titleEn, r.endless ? "  (loop)" : "");
    for (const char* w : r.keywords) std::printf(" %s", w);
    std::printf("\n  knobs: %s\n", sg::DescribeKnobs(r, sg::DefaultKnobs(r)).c_str());
  }
  return 0;
}

// --wav-dir, --json / text, --add: what every command does with its suggestions.
int Deliver(const Options& o, const std::vector<sg::Suggestion>& list, sg::IPatchRenderer& renderer) {
  if (o.json) {
    std::printf("%s\n", ToJson(list).c_str());
  } else {
    PrintText(list);
  }
  std::string error;
  if (!o.wavDir.empty() && !WritePreviews(renderer, list, o.wavDir, 3.0, &error)) {
    std::fprintf(stderr, "error: %s\n", error.c_str());
    return 2;
  }
  if (o.add > 0) {
    if (o.project.empty() || static_cast<std::size_t>(o.add) > list.size()) {
      std::fprintf(stderr, "error: --add needs --project and a number from 1 to %zu\n", list.size());
      return 2;
    }
    snd::tool::ProjectDocument doc;
    if (!doc.Load(o.project)) {
      std::fprintf(stderr, "error: cannot load the project %s\n", o.project.c_str());
      return 2;
    }
    sg::InsertOptions io{o.name, o.bank, o.bus, o.category};
    const auto r = sg::InsertSuggestion(doc, list[static_cast<std::size_t>(o.add - 1)], io);
    if (!r.ok || !doc.Save(&error)) {
      std::fprintf(stderr, "error: %s\n", r.ok ? error.c_str() : r.error.c_str());
      return 2;
    }
    std::printf("added event %s (%s) to %s\n", r.name.c_str(), r.guid.c_str(), o.project.c_str());
  }
  return 0;
}

int FromText(const Options& o, sg::IPatchRenderer& renderer) {
  sg::TextOptions to;
  if (o.count) to.count = o.count;
  to.seed = o.seed;
  const auto result = sg::SuggestFromText(o.input, to);
  if (result.suggestions.empty()) {
    std::fprintf(stderr, "no recipe matches \"%s\". `sonus-suggest recipes` lists the words it knows.\n",
                 o.input.c_str());
    return 1;
  }
  return Deliver(o, result.suggestions, renderer);
}

bool LoadWav(const std::string& path, snd::buildtool::PcmData* pcm, std::string* error) {
  std::vector<std::uint8_t> bytes;
  if (!ReadFile(path, &bytes)) {
    *error = "cannot read " + path;
    return false;
  }
  return snd::buildtool::ReadWav(bytes, pcm, error);
}

sg::AudioOptions AudioOptionsOf(const Options& o) {
  sg::AudioOptions ao;
  if (o.count) ao.count = o.count;
  ao.refineRounds = o.rounds;
  ao.only = o.only;
  return ao;
}

void PrintSaving(const sg::AudioResult& r) {
  if (r.suggestions.empty()) return;
  const auto bytes = r.suggestions[0].programBytes;
  std::printf("PCM (16-bit) %llu bytes -> PTCH %zu bytes (1/%.0f)\n", static_cast<unsigned long long>(r.pcmBytes),
              bytes, bytes ? double(r.pcmBytes) / double(bytes) : 0.0);
}

int FromWav(const Options& o, sg::IPatchRenderer& renderer) {
  snd::buildtool::PcmData pcm;
  std::string error;
  if (!LoadWav(o.input, &pcm, &error)) {
    std::fprintf(stderr, "error: %s\n", error.c_str());
    return 2;
  }
  const auto r = sg::SuggestFromAudio(pcm.samples, pcm.channels, pcm.sampleRate, renderer, AudioOptionsOf(o));
  if (!r.ok) {
    std::fprintf(stderr, "%s: %s\n", r.target.silent ? "nothing to suggest" : "error", r.error.c_str());
    return r.target.silent ? 1 : 2;
  }
  if (!o.json) PrintSaving(r);
  return Deliver(o, r.suggestions, renderer);
}

// Every WAV asset of the project: the closest patch and the bytes it would save.
int FromAssets(const Options& o, sg::IPatchRenderer& renderer) {
  snd::tool::ProjectDocument doc;
  if (o.project.empty() || !doc.Load(o.project)) {
    std::fprintf(stderr, "error: assets needs a readable --project\n");
    return 2;
  }
  Options one = o;
  one.count = 1;
  std::uint32_t done = 0;
  for (const auto* a : doc.OfKind("asset")) {
    if (o.limit && done >= o.limit) break;
    const std::string file = snd::tool::StringAt(a->doc, "file");
    if (file.empty()) continue;
    snd::buildtool::PcmData pcm;
    std::string error;
    std::printf("%s (%s)\n", a->name().c_str(), file.c_str());
    if (!LoadWav(o.project + "/" + file, &pcm, &error)) {
      std::printf("  skipped: %s\n", error.c_str());
      continue;
    }
    ++done;
    const auto r = sg::SuggestFromAudio(pcm.samples, pcm.channels, pcm.sampleRate, renderer, AudioOptionsOf(one));
    if (!r.ok) {
      std::printf("  skipped: %s\n", r.error.c_str());
      continue;
    }
    std::printf("  ");
    PrintSaving(r);
    PrintText(r.suggestions);
  }
  return done ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  const auto args = Utf8Args(argc, argv);
  Options o;
  if (!Parse(args, &o)) return Usage();
  if (o.command == "--help" || o.command == "-h") {
    std::printf("%s", kUsage);
    return 0;
  }
  if (o.command == "recipes") return ListRecipes();
  snd::tool::preview::PatchRenderer renderer;
  if (o.command == "text" && !o.input.empty()) return FromText(o, renderer);
  if (o.command == "wav" && !o.input.empty()) return FromWav(o, renderer);
  if (o.command == "assets") return FromAssets(o, renderer);
  return Usage();
}
