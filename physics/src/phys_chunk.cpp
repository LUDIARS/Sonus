#include "phys_chunk.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "snd/physics/contact_modal.hpp"

namespace snd::physics_detail {
namespace {

inline bool Finite(float v) noexcept { return std::isfinite(v); }

}  // namespace

PhysCurves PhysTableRef::Curves(std::uint32_t material) const noexcept {
  PhysCurves pc{};
  if (material < table.materialCount) {
    std::memcpy(&pc, base + table.curveOffset + std::uint64_t{material} * sizeof(PhysCurves), sizeof(pc));
  }
  return pc;
}

snd_physics_modal PhysTableRef::Modal(std::uint32_t material) const noexcept {
  snd_physics_modal m{};
  if (ext.modalOffset != 0u && material < table.materialCount) {
    std::memcpy(&m, base + ext.modalOffset + std::uint64_t{material} * sizeof(m), sizeof(m));
  }
  return m;
}

snd_result ParsePhysTable(const void* data, std::uint64_t bytes, snd_id table, PhysTableRef* out) noexcept {
  if (data == nullptr || out == nullptr || bytes < sizeof(PhysChunkHeader)) return SND_ERR_CORRUPT;
  const std::uint8_t* base = static_cast<const std::uint8_t*>(data);
  auto inRange = [&](std::uint64_t off, std::uint64_t len, std::uint64_t align) {
    return off % align == 0u && off <= bytes && len <= bytes - off;
  };
  PhysChunkHeader h;
  std::memcpy(&h, base, sizeof(h));
  if (h.tablesOffset % 8u != 0u || h.tablesOffset > bytes ||
      std::uint64_t{h.tableCount} > (bytes - h.tablesOffset) / sizeof(PhysTable)) {
    return SND_ERR_CORRUPT;
  }
  PhysTable t{};
  bool found = false;
  for (std::uint32_t i = 0; i < h.tableCount && !found; ++i) {
    std::memcpy(&t, base + h.tablesOffset + std::uint64_t{i} * sizeof(PhysTable), sizeof(t));
    found = t.id == table;
  }
  if (!found) return SND_ERR_NOT_FOUND;
  const std::uint64_t n = t.materialCount;
  if (n >= kUnknownMaterial) return SND_ERR_CORRUPT;  // material numbers are u16, 0xFFFF is "unknown"
  if (!inRange(t.singleOffset, n * SND_PHYSICS_CONTACT_KIND_COUNT * 4u, 4u) || !inRange(t.pairOffset, n * n * 4u, 4u) ||
      !inRange(t.footstepOffset, n * 4u, 4u) || !inRange(t.curveOffset, n * sizeof(PhysCurves), 4u)) {
    return SND_ERR_CORRUPT;
  }
  float threshold = 0.0f;
  for (std::uint64_t m = 0; m < n; ++m) {
    PhysCurves pc;
    std::memcpy(&pc, base + t.curveOffset + m * sizeof(PhysCurves), sizeof(pc));
    const float* all = pc.impulseToVelocity;
    for (std::uint32_t i = 0; i < 4u; ++i) {
      if (!Finite(all[i]) || (i > 0u && all[i] < all[i - 1u])) return SND_ERR_CORRUPT;
    }
    // Ranges keep the mapped values finite in float: 2^(4800/1200) = 16, 10^(200/20) = 1e10.
    for (float v : pc.massToPitchCents) {
      if (!Finite(v) || v < -4800.0f || v > 4800.0f) return SND_ERR_CORRUPT;
    }
    for (float v : pc.speedToVolumeDb) {
      if (!Finite(v) || v < -200.0f || v > 200.0f) return SND_ERR_CORRUPT;
    }
    threshold = m == 0u ? pc.impulseToVelocity[0] : std::min(threshold, pc.impulseToVelocity[0]);
  }
  // Extension (bank 2.3, D-253): modal properties of the materials and the modal template.
  PhysTableExt ext{};
  if (t.extOffset != 0u) {
    if (!inRange(t.extOffset, sizeof(std::uint32_t), 8u)) return SND_ERR_CORRUPT;
    std::uint32_t extBytes = 0;
    std::memcpy(&extBytes, base + t.extOffset, sizeof(extBytes));
    if (extBytes < sizeof(PhysTableExt) || extBytes % 8u != 0u || !inRange(t.extOffset, extBytes, 8u)) {
      return SND_ERR_CORRUPT;
    }
    std::memcpy(&ext, base + t.extOffset, sizeof(ext));
    if (ext.flags != 0u || ext.reserved != 0u) return SND_ERR_CORRUPT;
    if (ext.modalOffset != 0u) {
      if (!inRange(ext.modalOffset, n * sizeof(snd_physics_modal), 4u)) return SND_ERR_CORRUPT;
      for (std::uint64_t m = 0; m < n; ++m) {
        snd_physics_modal md;
        std::memcpy(&md, base + ext.modalOffset + m * sizeof(md), sizeof(md));
        if (!snd::phys::ValidModal(md)) return SND_ERR_CORRUPT;
      }
    }
  }
  out->base = base;
  out->bytes = bytes;
  out->table = t;
  out->ext = ext;
  out->threshold = threshold > 0.0f ? threshold : 0.0f;
  return SND_OK;
}

void MapPhysCurves(const PhysCurves& pc, snd_physics_curves* out) noexcept {
  std::memset(out, 0, sizeof(*out));
  static const float kVol[4] = {0.25f, 0.5f, 0.75f, 1.0f};
  static const float kVel[4] = {0.0f, 1.0f / 3.0f, 2.0f / 3.0f, 1.0f};
  out->impulse_to_volume.count = 4u;
  out->impulse_to_velocity.count = 4u;
  for (std::uint32_t i = 0; i < 4u; ++i) {
    out->impulse_to_volume.points[i] = {pc.impulseToVelocity[i], kVol[i]};
    out->impulse_to_velocity.points[i] = {pc.impulseToVelocity[i], kVel[i]};
  }
  out->mass_to_pitch.count = 8u;
  out->speed_to_volume.count = 8u;
  for (std::uint32_t i = 0; i < 8u; ++i) {
    const double f = static_cast<double>(i) / 7.0;
    const double cents = pc.massToPitchCents[0] + (static_cast<double>(pc.massToPitchCents[1]) - pc.massToPitchCents[0]) * f;
    const double db = pc.speedToVolumeDb[0] + (static_cast<double>(pc.speedToVolumeDb[1]) - pc.speedToVolumeDb[0]) * f;
    out->mass_to_pitch.points[i] = {static_cast<float>(std::pow(100.0, f)), static_cast<float>(std::pow(2.0, cents / 1200.0))};
    out->speed_to_volume.points[i] = {static_cast<float>(0.1 * std::pow(100.0, f)),
                                      static_cast<float>(std::pow(10.0, db / 20.0))};
  }
  out->speed_to_pitch.count = 0u;
}

float EvalCurve(const snd_physics_curve& c, float x) noexcept {
  const std::uint32_t n = c.count;
  if (n == 0u) return 1.0f;
  if (!(x > c.points[0].x)) return c.points[0].y;  // NaN too
  if (x >= c.points[n - 1u].x) return c.points[n - 1u].y;
  for (std::uint32_t i = 0; i + 1u < n; ++i) {
    const snd_physics_curve_point& a = c.points[i];
    const snd_physics_curve_point& b = c.points[i + 1u];
    if (x < b.x) {
      const float dx = b.x - a.x;
      if (!(dx > 0.0f)) return b.y;
      return a.y + (b.y - a.y) * ((x - a.x) / dx);
    }
  }
  return c.points[n - 1u].y;
}

}  // namespace snd::physics_detail
