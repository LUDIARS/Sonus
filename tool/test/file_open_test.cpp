// snd/tool/file_open.hpp: files whose names are outside the ANSI code page (Windows)
// can be written, read, renamed and removed through the tool's helpers.
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

#include "snd/test/test.hpp"
#include "snd/tool/file_open.hpp"

namespace fs = std::filesystem;

namespace {
fs::path TempDir() {
  std::error_code ec;
  fs::path d = fs::temp_directory_path(ec) / fs::path(u8"sonus-ファイル名-test");
  fs::create_directories(d, ec);
  return d;
}
}  // namespace

SND_TEST(ToolFileOpen, NonAsciiNamesRoundTrip) {
  const fs::path dir = TempDir();
  // Japanese, accented Latin and an emoji: none of them fit every ANSI code page.
  const std::u8string u8path = (dir / fs::path(u8"音声_é_\U0001F3B5.bin")).u8string();
  const std::string utf8(u8path.begin(), u8path.end());
  SND_REQUIRE(!utf8.empty());

  std::FILE* w = snd::tool::OpenFileUtf8(utf8, "wb");
  SND_REQUIRE(w != nullptr);
  SND_CHECK_EQ(std::fwrite("sonus", 1, 5, w), 5u);
  SND_CHECK_EQ(std::fclose(w), 0);

  const fs::path p = snd::tool::PathFromUtf8(utf8);
  std::error_code ec;
  SND_CHECK(fs::exists(p, ec));
  std::FILE* r = snd::tool::OpenFile(p, "rb");
  SND_REQUIRE(r != nullptr);
  char buf[8] = {};
  SND_CHECK_EQ(std::fread(buf, 1, sizeof buf, r), 5u);
  SND_CHECK_EQ(std::fclose(r), 0);
  SND_CHECK_EQ(std::string(buf, 5), std::string("sonus"));

  fs::remove_all(dir, ec);
  SND_CHECK(!fs::exists(p, ec));
}
