// A suggestion as a new Event of the project (project_insert.hpp).
#include "snd/tool/suggest/project_insert.hpp"

namespace snd::tool::suggest {
namespace {

namespace json = buildtool::json;

// GUID of `ref` (name or GUID) of `kind`; "" with `error` if unknown.
std::string Ref(const ProjectDocument& doc, const char* kind, const std::string& ref, std::string* error) {
  const DocObject* o = doc.Resolve(kind, ref);
  if (o == nullptr) {
    *error = std::string("unknown ") + kind + " '" + ref + "'";
    return std::string();
  }
  return o->guid;
}

std::string FreeName(const ProjectDocument& doc, const std::string& base) {
  if (doc.FindByName("event", base) == nullptr) return base;
  for (int n = 2;; ++n) {
    const std::string name = base + "_" + std::to_string(n);
    if (doc.FindByName("event", name) == nullptr) return name;
  }
}

}  // namespace

InsertResult InsertSuggestion(ProjectDocument& doc, const Suggestion& s, const InsertOptions& options) {
  InsertResult r;
  if (s.recipe == nullptr || EncodeProgram(s.patch).empty()) {
    r.error = "the suggestion has no valid patch";
    return r;
  }
  std::string bank;
  if (options.bank.empty()) {
    const auto banks = doc.OfKind("bank");
    if (banks.size() != 1) {
      r.error = banks.empty() ? "the project has no bank" : "the project has several banks: name one";
      return r;
    }
    bank = banks[0]->guid;
  } else if ((bank = Ref(doc, "bank", options.bank, &r.error)).empty()) {
    return r;
  }
  std::string bus, category;
  if (!options.bus.empty() && (bus = Ref(doc, "bus", options.bus, &r.error)).empty()) return r;
  if (!options.category.empty() && (category = Ref(doc, "category", options.category, &r.error)).empty()) return r;

  if (!options.name.empty() && doc.FindByName("event", options.name) != nullptr) {
    r.error = "an event named '" + options.name + "' exists";
    return r;
  }
  r.name = options.name.empty() ? FreeName(doc, std::string("SE/Suggest/") + s.recipe->id) : options.name;

  json::Value init = json::MakeObject();
  json::Add(init, "bank", json::MakeString(bank));
  if (!bus.empty()) json::Add(init, "bus", json::MakeString(bus));
  if (!category.empty()) json::Add(init, "category", json::MakeString(category));
  json::Value clip = json::MakeObject();
  json::Add(clip, "synth", ToSynthJson(s.patch));
  json::Value clips = json::MakeArray();
  clips.items.push_back(std::move(clip));
  json::Value track = json::MakeObject();
  json::Add(track, "clips", std::move(clips));
  json::Value tracks = json::MakeArray();
  tracks.items.push_back(std::move(track));
  json::Add(init, "tracks", std::move(tracks));
  json::Add(init, "notes", json::MakeString("sonus-suggest: " + std::string(s.recipe->id) + " (" +
                                            DescribeKnobs(*s.recipe, s.knobs) + ")"));
  r.guid = doc.Create("event", r.name, &init);
  if (r.guid.empty()) {
    r.error = "the document refused the new event '" + r.name + "'";
    return r;
  }
  r.ok = true;
  return r;
}

}  // namespace snd::tool::suggest
