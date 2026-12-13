// The PHYS chunk as physics reads it (spec/interface/bank-format.md §6.2): the chunk's structs,
// mirrored here because physics cannot see the contract's internal layer
// (snd/format/bank_format.hpp), the check of one table (the runtime's rules: a table that passes
// loads), the PHYS mapping of the strength curves, and the evaluation of a curve.
// Read with memcpy only. Thread: any (no state).
#ifndef SND_PHYSICS_PHYS_CHUNK_HPP
#define SND_PHYSICS_PHYS_CHUNK_HPP

#include <cstddef>
#include <cstdint>

#include "snd/physics/contact_modal.hpp"
#include "snd/physics/physics.h"
#include "snd/types.h"

namespace snd::physics_detail {

struct PhysChunkHeader {
  std::uint32_t tableCount;
  std::uint32_t reserved;
  std::uint64_t tablesOffset;
};
static_assert(sizeof(PhysChunkHeader) == 16);
struct PhysTable {
  std::uint32_t id;
  std::uint32_t materialCount;
  std::uint64_t singleOffset;
  std::uint64_t pairOffset;
  std::uint64_t footstepOffset;
  std::uint32_t defaultEvent[4];
  std::uint64_t curveOffset;
  std::uint64_t extOffset;  // PhysTableExt (bank 2.3, D-253); 0 = none
};
static_assert(sizeof(PhysTable) == 64);
static_assert(offsetof(PhysTable, materialCount) == 4 && offsetof(PhysTable, singleOffset) == 8 &&
              offsetof(PhysTable, pairOffset) == 16 && offsetof(PhysTable, footstepOffset) == 24 &&
              offsetof(PhysTable, defaultEvent) == 32 && offsetof(PhysTable, curveOffset) == 48 &&
              offsetof(PhysTable, extOffset) == 56);
struct PhysTableExt {
  std::uint32_t structBytes;  // >= 24; later fields are added at the end
  std::uint32_t flags;        // 0
  std::uint64_t modalOffset;  // PhysModal[N] (= snd_physics_modal); 0 = none
  std::uint32_t modalTemplate;
  std::uint32_t reserved;
};
static_assert(sizeof(PhysTableExt) == 24);
static_assert(sizeof(snd_physics_modal) == 176);
struct PhysCurves {
  float impulseToVelocity[4];
  float massToPitchCents[2];
  float speedToVolumeDb[2];
};
static_assert(sizeof(PhysCurves) == 32);

inline constexpr std::uint32_t kFourccPhys = snd::phys::kFourccPhysChunk;
inline constexpr std::uint16_t kUnknownMaterial = 0xFFFFu;

// One checked table of a PHYS chunk. The offsets are inside the chunk (ParsePhysTable checked
// them); base stays owned by the caller.
struct PhysTableRef {
  const std::uint8_t* base = nullptr;
  std::uint64_t bytes = 0;
  PhysTable table{};
  PhysTableExt ext{};       // zero when the table has no extension
  float threshold = 0.0f;   // the lowest first layer threshold of the materials (>= 0)
  std::uint32_t materials() const noexcept { return table.materialCount; }
  PhysCurves Curves(std::uint32_t material) const noexcept;  // material < materials()
  // The material's modal properties; all zero when the table has none.
  snd_physics_modal Modal(std::uint32_t material) const noexcept;
};

// Finds table `table` in a PHYS chunk and checks it. SND_ERR_CORRUPT (a bad chunk or table),
// SND_ERR_NOT_FOUND (no such table) or SND_OK.
snd_result ParsePhysTable(const void* data, std::uint64_t bytes, snd_id table, PhysTableRef* out) noexcept;

// The PHYS mapping of one PhysCurves (documented in physics.h).
void MapPhysCurves(const PhysCurves& pc, snd_physics_curves* out) noexcept;

// A curve at x (piecewise linear, held at the ends; no points: 1).
float EvalCurve(const snd_physics_curve& c, float x) noexcept;

}  // namespace snd::physics_detail

#endif  // SND_PHYSICS_PHYS_CHUNK_HPP
