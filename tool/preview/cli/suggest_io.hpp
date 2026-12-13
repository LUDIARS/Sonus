// sonus-suggest: arguments, files and console as UTF-8 on every platform (Windows gives argv in the
// ANSI code page and fopen takes ANSI paths; Japanese descriptions and paths need the wide API).
#ifndef SND_TOOL_PREVIEW_CLI_SUGGEST_IO_HPP
#define SND_TOOL_PREVIEW_CLI_SUGGEST_IO_HPP

#include <cstdint>
#include <string>
#include <vector>

namespace sonus_suggest {

// The command line as UTF-8 strings (argv[0] included); the console prints UTF-8.
std::vector<std::string> Utf8Args(int argc, char** argv);
bool ReadFile(const std::string& path, std::vector<std::uint8_t>* bytes);
bool WriteFile(const std::string& path, const std::vector<std::uint8_t>& bytes);
bool MakeDirectory(const std::string& path);  // true if it exists afterwards

}  // namespace sonus_suggest

#endif  // SND_TOOL_PREVIEW_CLI_SUGGEST_IO_HPP
