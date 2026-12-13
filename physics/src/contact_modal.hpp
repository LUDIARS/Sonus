// The modal sound of a contact between two materials (D-253): the rule of physics.h "Modal
// contacts" as pure functions, apart from the table and the C API so it can be tested alone.
// Thread: any (no state).
#ifndef SND_PHYSICS_CONTACT_MODAL_HPP
#define SND_PHYSICS_CONTACT_MODAL_HPP

#include <array>
#include <cstdint>

#include "snd/physics/physics.h"
#include "snd/types.h"

namespace snd::physics_detail {

inline constexpr std::uint32_t kContactModalMaxModes = 2u * SND_PHYSICS_MODAL_MAX_MODES;
static_assert(kContactModalMaxModes <= SND_MODAL_PLAY_MAX_MODES, "two sides must fit one snd_play_modal");

// True when every field is in its range (physics.h snd_physics_modal).
bool ValidModal(const snd_physics_modal& m) noexcept;
// It rings (mode_count > 0) / it takes part at all (rings, or only shapes the strike).
bool Rings(const snd_physics_modal& m) noexcept;
bool TakesPart(const snd_physics_modal& m) noexcept;

// One side of the contact: its modal properties (nullptr = unknown material or none) and mass.
struct ModalSide {
  const snd_physics_modal* modal = nullptr;
  float mass = 0.0f;  // already SafeMass'ed (finite, >= 0)
};

// The computed sound, ready for snd_modal_desc (ToDesc).
struct ContactModal {
  std::array<snd_modal_mode, kContactModalMaxModes> modes{};
  std::uint32_t count = 0;
  std::uint32_t excitation = SND_MODAL_IMPULSE;
  float burstSeconds = 0.0f;
  float brightnessHz = 0.0f;
  float jitterCents = 0.0f;
};

// Builds the sound of a hit with velocity `velocity` (impulse_to_velocity of the lighter side).
// False (and *out untouched) when no side rings.
bool BuildContactModal(const ModalSide& a, const ModalSide& b, float velocity, ContactModal* out) noexcept;

// A snd_modal_desc that points into `m` (keep `m` alive while the desc is used).
snd_modal_desc ToDesc(const ContactModal& m, snd_id eventTemplate) noexcept;

}  // namespace snd::physics_detail

#endif  // SND_PHYSICS_CONTACT_MODAL_HPP
