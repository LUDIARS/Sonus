// Opening files by path in the tool (not part of the runtime).
//
// Paths in the tool are std::filesystem::path or UTF-8 std::string. On Windows,
// std::fopen takes the ANSI code page and path::string() converts to it, so names
// with characters outside that code page (Japanese on a non-Japanese locale, emoji,
// ...) cannot be opened. These helpers go through the wide native path there.
#ifndef SND_TOOL_FILE_OPEN_HPP
#define SND_TOOL_FILE_OPEN_HPP

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>

namespace snd::tool {

// UTF-8 text -> path (char8_t keeps the bytes as UTF-8 on every platform).
inline std::filesystem::path PathFromUtf8(const std::string& utf8) {
  return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

// fopen for a path. `mode` is ASCII ("rb", "wb", ...).
inline std::FILE* OpenFile(const std::filesystem::path& p, const char* mode) {
#ifdef _WIN32
  wchar_t wmode[8] = {};
  for (std::size_t i = 0; i + 1 < sizeof(wmode) / sizeof(wmode[0]) && mode[i] != '\0'; ++i) {
    wmode[i] = static_cast<wchar_t>(mode[i]);
  }
  return ::_wfopen(p.c_str(), wmode);
#else
  return std::fopen(p.c_str(), mode);
#endif
}

// fopen for a UTF-8 path string.
inline std::FILE* OpenFileUtf8(const std::string& utf8, const char* mode) {
  return OpenFile(PathFromUtf8(utf8), mode);
}

}  // namespace snd::tool

#endif  // SND_TOOL_FILE_OPEN_HPP
