// ContactFromPhys (contact_modal.hpp, D-255): one Impact / Break contact of a PHYS table, resolved
// and computed as the runtime does it for a table loaded from the bank (physics.cpp Resolve,
// SideOf, CurveValue, the modal branch of the group play), without a system.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "phys_chunk.hpp"
#include "snd/physics/contact_modal.hpp"

namespace snd::phys {
namespace {

namespace pd = snd::physics_detail;

inline float SafeMass(float m) noexcept { return (std::isfinite(m) && m > 0.0f) ? m : 0.0f; }
inline float ClampVolume(float v) noexcept {
  if (!(v > 0.0f)) return 0.0f;
  return v > 1000.0f ? 1000.0f : v;
}
inline float ClampPitch(float p) noexcept {
  if (!(p >= 1.0f / 16.0f)) return 1.0f / 16.0f;
  return p > 16.0f ? 16.0f : p;
}

std::uint32_t U32At(const pd::PhysTableRef& t, std::uint64_t offset, std::uint64_t index) noexcept {
  std::uint32_t v = 0;
  std::memcpy(&v, t.base + offset + index * 4u, sizeof(v));
  return v;
}

// The curves of a material as a loaded table has them (an unknown material: the built-in ones,
// the PHYS mapping of the bank format's default PhysCurves; a loaded table has no table default).
snd_physics_curves CurvesOf(const pd::PhysTableRef& t, std::uint16_t mat) noexcept {
  snd_physics_curves c{};
  if (mat != pd::kUnknownMaterial) {
    pd::MapPhysCurves(t.Curves(mat), &c);
  } else {
    pd::MapPhysCurves(pd::PhysCurves{{0.1f, 1.0f, 10.0f, 100.0f}, {0.0f, 0.0f}, {-30.0f, 0.0f}}, &c);
  }
  return c;
}

}  // namespace

snd_result ContactFromPhys(const void* phys, std::uint64_t bytes, snd_id table, std::uint32_t kind,
                           std::uint16_t materialA, std::uint16_t materialB, float massA, float massB,
                           float impulse, PhysContactSound* out) noexcept {
  if (out == nullptr || (kind != SND_CONTACT_IMPACT && kind != SND_CONTACT_BREAK)) return SND_ERR_INVALID_ARGUMENT;
  pd::PhysTableRef t;
  const snd_result r = pd::ParsePhysTable(phys, bytes, table, &t);
  if (r != SND_OK) return r;
  const std::uint32_t n = t.materials();
  const std::uint16_t a = materialA < n ? materialA : pd::kUnknownMaterial;
  const std::uint16_t b = materialB < n ? materialB : pd::kUnknownMaterial;
  const bool ka = a != pd::kUnknownMaterial;
  const bool kb = b != pd::kUnknownMaterial;
  const float ma = SafeMass(massA);
  const float mb = SafeMass(massB);
  const float value = std::isfinite(impulse) && impulse > 0.0f ? impulse : 0.0f;

  PhysContactSound s;
  s.belowThreshold = value < t.threshold;
  // The lighter side's curves (pair override, modal, default); singles use their own side's,
  // which the preview does not play. A mass that is not finite and positive is an immovable
  // object, the heaviest (D-126): the other side is heard; both immovable or equal: A.
  const bool bLighter = ma > 0.0f ? (mb > 0.0f && mb < ma) : mb > 0.0f;
  const snd_physics_curves curves = CurvesOf(t, bLighter ? b : a);
  s.velocity = pd::EvalCurve(curves.impulse_to_velocity, value);
  s.volume = ClampVolume(pd::EvalCurve(curves.impulse_to_volume, value));
  // An event's volume and pitch from one side's curves and mass.
  auto sideOf = [&](std::uint32_t slot, std::uint16_t mat, float mass) {
    const snd_physics_curves sc = CurvesOf(t, mat);
    s.eventVolume[slot] = ClampVolume(pd::EvalCurve(sc.impulse_to_volume, value));
    s.eventPitch[slot] = ClampPitch(pd::EvalCurve(sc.mass_to_pitch, mass));
  };
  sideOf(0, bLighter ? b : a, bLighter ? mb : ma);

  // Resolution (physics.h): pair -> modal -> singles -> default.
  if (ka && kb) {
    const std::uint16_t lo = std::min(a, b);
    const std::uint16_t hi = std::max(a, b);
    const snd_id pe = U32At(t, t.table.pairOffset, std::uint64_t{lo} * n + hi);
    if (pe != SND_ID_NONE) {
      s.stage = SND_PHYSICS_STAGE_PAIR;
      s.event[0] = pe;
      *out = s;
      return SND_OK;
    }
  }
  const snd_physics_modal modalA = ka ? t.Modal(a) : snd_physics_modal{};
  const snd_physics_modal modalB = kb ? t.Modal(b) : snd_physics_modal{};
  if ((ka && Rings(modalA)) || (kb && Rings(modalB))) {
    s.stage = SND_PHYSICS_STAGE_MODAL;
    s.modalTemplate = t.ext.modalTemplate;
    const ModalSide sa{ka ? &modalA : nullptr, ma};
    const ModalSide sb{kb ? &modalB : nullptr, mb};
    (void)BuildContactModal(sa, sb, s.velocity, &s.modal);  // a side rings
    *out = s;
    return SND_OK;
  }
  const snd_id sa = ka ? U32At(t, t.table.singleOffset, std::uint64_t{a} * SND_PHYSICS_CONTACT_KIND_COUNT + kind) : SND_ID_NONE;
  const snd_id sb = (kb && !(ka && a == b))
                        ? U32At(t, t.table.singleOffset, std::uint64_t{b} * SND_PHYSICS_CONTACT_KIND_COUNT + kind)
                        : SND_ID_NONE;
  if (sa != SND_ID_NONE || sb != SND_ID_NONE) {
    s.stage = SND_PHYSICS_STAGE_SINGLE;
    std::uint32_t k = 0;
    if (sa != SND_ID_NONE) {
      sideOf(k, a, ma);
      s.event[k++] = sa;
    }
    if (sb != SND_ID_NONE) {
      sideOf(k, b, mb);
      s.event[k] = sb;
    }
  } else if (t.table.defaultEvent[kind] != SND_ID_NONE) {
    s.stage = SND_PHYSICS_STAGE_DEFAULT;
    s.event[0] = t.table.defaultEvent[kind];
  }
  *out = s;
  return SND_OK;
}

}  // namespace snd::phys
