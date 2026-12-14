// UTF-8 arguments, files and console for sonus-suggest (suggest_io.hpp).
#include "suggest_io.hpp"

#include <cstdio>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace sonus_suggest {
namespace {

#ifdef _WIN32
std::wstring Wide(const std::string& s) {
  if (s.empty()) return std::wstring();
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<std::size_t>(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}
std::string Narrow(const wchar_t* w) {
  const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<std::size_t>(n > 0 ? n - 1 : 0), '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  return s;
}
std::FILE* Open(const std::string& path, const wchar_t* mode) { return _wfopen(Wide(path).c_str(), mode); }
std::filesystem::path Path(const std::string& p) { return std::filesystem::path(Wide(p)); }
#else
std::FILE* Open(const std::string& path, const char* mode) { return std::fopen(path.c_str(), mode); }
std::filesystem::path Path(const std::string& p) { return std::filesystem::path(p); }
#endif

}  // namespace

std::vector<std::string> Utf8Args(int argc, char** argv) {
  std::vector<std::string> out;
#ifdef _WIN32
  (void)argc;
  (void)argv;
  SetConsoleOutputCP(CP_UTF8);
  int n = 0;
  wchar_t** w = CommandLineToArgvW(GetCommandLineW(), &n);
  if (w != nullptr) {
    for (int i = 0; i < n; ++i) out.push_back(Narrow(w[i]));
    LocalFree(w);
  }
#else
  for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
#endif
  return out;
}

bool ReadFile(const std::string& path, std::vector<std::uint8_t>* bytes) {
#ifdef _WIN32
  std::FILE* f = Open(path, L"rb");
#else
  std::FILE* f = Open(path, "rb");
#endif
  if (f == nullptr) return false;
  bytes->clear();
  std::uint8_t buf[65536];
  std::size_t n = 0;
  while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) bytes->insert(bytes->end(), buf, buf + n);
  const bool ok = std::ferror(f) == 0;
  std::fclose(f);
  return ok;
}

bool WriteFile(const std::string& path, const std::vector<std::uint8_t>& bytes) {
#ifdef _WIN32
  std::FILE* f = Open(path, L"wb");
#else
  std::FILE* f = Open(path, "wb");
#endif
  if (f == nullptr) return false;
  const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
  return std::fclose(f) == 0 && ok;
}

bool MakeDirectory(const std::string& path) {
  std::error_code ec;
  std::filesystem::create_directories(Path(path), ec);
  return std::filesystem::is_directory(Path(path), ec);
}

}  // namespace sonus_suggest
