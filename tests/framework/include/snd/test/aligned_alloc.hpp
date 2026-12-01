// Portable aligned heap allocation for tests. Built on the C++17 aligned
// operator new / delete, so it needs no platform API (posix_memalign and
// aligned_alloc are not available on MSVC). Memory from AlignedAlloc must be
// released with AlignedFree.
//
// The alignment is kept in front of the block, so AlignedFree can hand
// operator delete the same alignment the allocation used.
#ifndef SND_TEST_ALIGNED_ALLOC_HPP
#define SND_TEST_ALIGNED_ALLOC_HPP

#include <cstddef>
#include <cstring>
#include <new>

namespace snd::test {

// `align` is a power of two. Returns nullptr on failure. `bytes` may be 0.
inline void* AlignedAlloc(std::size_t bytes, std::size_t align) noexcept {
  if (align < sizeof(std::size_t)) align = sizeof(std::size_t);
  if (bytes == 0) bytes = 1;
  // `align` bytes in front of the block: the last sizeof(size_t) of them hold
  // the alignment, and the block keeps its alignment.
  if (bytes > static_cast<std::size_t>(-1) - align) return nullptr;
  auto* base = static_cast<unsigned char*>(::operator new(bytes + align, std::align_val_t{align}, std::nothrow));
  if (base == nullptr) return nullptr;
  unsigned char* block = base + align;
  std::memcpy(block - sizeof(std::size_t), &align, sizeof(std::size_t));
  return block;
}

// 64-byte aligned (bank images, pools).
inline void* AlignedAlloc64(std::size_t bytes) noexcept { return AlignedAlloc(bytes, 64); }

inline void AlignedFree(void* p) noexcept {
  if (p == nullptr) return;
  auto* block = static_cast<unsigned char*>(p);
  std::size_t align = 0;
  std::memcpy(&align, block - sizeof(std::size_t), sizeof(std::size_t));
  ::operator delete(block - align, std::align_val_t{align});
}

}  // namespace snd::test

#endif  // SND_TEST_ALIGNED_ALLOC_HPP
