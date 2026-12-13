// 1.4 stage 2 (D-250): the waveform / synth breakdown of a built bank (build.hpp BankDataSize).
#include <cstring>

#include "snd/buildtool/build.hpp"
#include "snd/format/bank_format.hpp"

namespace snd::buildtool {
namespace {
namespace bf = snd::bank_format;

bool Inside(std::uint64_t offset, std::uint64_t length, std::size_t bytes) noexcept {
  return offset <= bytes && length <= bytes - offset;
}

std::uint32_t Rows(const std::uint8_t* bank, std::size_t bytes, const bf::ChunkEntry& c) noexcept {
  if (!(c.flags & bf::kChunkTable) || c.bytes < sizeof(bf::TableChunkHeader) || !Inside(c.offset, c.bytes, bytes))
    return 0;
  bf::TableChunkHeader h{};
  std::memcpy(&h, bank + c.offset, sizeof(h));
  return h.rowCount;
}
}  // namespace

bool MeasureBankData(std::span<const std::uint8_t> span, BankDataSize* out) {
  if (!out) return false;
  const std::uint8_t* bank = span.data();
  const std::size_t bytes = span.size();
  *out = {};
  bf::FileHeader h{};
  if (!bank || bytes < sizeof(h)) return false;
  std::memcpy(&h, bank, sizeof(h));
  if (h.magic != bf::kMagic || h.chunkCount > bytes / sizeof(bf::ChunkEntry) ||
      !Inside(h.chunkTableOffset, std::uint64_t{h.chunkCount} * sizeof(bf::ChunkEntry), bytes))
    return false;
  std::uint64_t counted = 0;
  for (std::uint32_t i = 0; i < h.chunkCount; ++i) {
    bf::ChunkEntry c{};
    std::memcpy(&c, bank + h.chunkTableOffset + std::size_t{i} * sizeof(c), sizeof(c));
    if (!Inside(c.offset, c.bytes, bytes)) return false;
    if (c.fourcc == bf::chunk::WAVE || c.fourcc == bf::chunk::PREL) {
      out->waveformBytes += c.bytes;
    } else if (c.fourcc == bf::chunk::SYNP || c.fourcc == bf::chunk::PTCH) {
      out->synthBytes += c.bytes;
    } else {
      continue;
    }
    counted += c.bytes;
  }
  for (std::uint32_t i = 0; i < h.chunkCount; ++i) {
    bf::ChunkEntry c{};
    std::memcpy(&c, bank + h.chunkTableOffset + std::size_t{i} * sizeof(c), sizeof(c));
    if (c.fourcc == bf::chunk::ASST) out->assets = Rows(bank, bytes, c);
    if (c.fourcc == bf::chunk::STRM) out->streams = Rows(bank, bytes, c);
    if (c.fourcc == bf::chunk::SYNP) out->synths = Rows(bank, bytes, c);
  }
  out->otherBytes = bytes - counted;
  return true;
}
}  // namespace snd::buildtool
