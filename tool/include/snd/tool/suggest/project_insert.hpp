// Putting a suggestion into the project: a new Event whose one clip is the inline patch
// (project-format.md, clip "synth" kind "patch"). One undoable step on the document; references are
// written as GUIDs (the tool's rule). The existing objects are not changed: replacing a WAV asset is
// left to the user (the new Event sits next to the old one, to compare and switch).
#ifndef SND_TOOL_SUGGEST_PROJECT_INSERT_HPP
#define SND_TOOL_SUGGEST_PROJECT_INSERT_HPP

#include <string>

#include "snd/tool/document.hpp"
#include "snd/tool/suggest/suggester.hpp"

namespace snd::tool::suggest {

struct InsertOptions {
  std::string name;      // event name ("" = "SE/Suggest/<recipe id>", then _2, _3 ... if taken)
  std::string bank;      // name or GUID ("" = the only bank, an error if there are several)
  std::string bus;       // name or GUID ("" = none: the master bus)
  std::string category;  // name or GUID ("" = none)
};

struct InsertResult {
  bool ok = false;
  std::string guid;   // the new event
  std::string name;
  std::string error;
};

InsertResult InsertSuggestion(ProjectDocument& doc, const Suggestion& s, const InsertOptions& options = {});

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_PROJECT_INSERT_HPP
