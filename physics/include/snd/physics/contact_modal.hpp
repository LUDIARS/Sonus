// The modal sound of a contact between two materials (D-253): the rule of physics.h "Modal
// contacts" as functions, apart from the table and the C API, so that the runtime and the tool's
// preview compute the same sound (D-255): the tool's material preview plays what a game's physics
// would play for the materials, masses and impulse the author picks.
// Thread: any (no state). Header of the physics module (Sonus::physics); C++ only.
#ifndef SND_PHYSICS_CONTACT_MODAL_HPP
#define SND_PHYSICS_CONTACT_MODAL_HPP

#include <array>
#include <cstdint>

#include "snd/ext.h"
#include "snd/physics/physics.h"
#include "snd/types.h"

namespace snd::phys {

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
  float mass = 0.0f;  // finite, >= 0 (0 = unknown)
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

// --- a contact computed from a bank's PHYS chunk ------------------------------------------------
// The bank chunk with the material tables (snd_get_bank_chunk): 'PHYS', first character in the lowest byte.
inline constexpr std::uint32_t kFourccPhysChunk = SND_FOURCC('P', 'H', 'Y', 'S');
// What the runtime would do for one Impact / Break of materials a and b of table `table`, with
// these masses and impulse, when the table is loaded from the bank (snd_physics_load_bank_table):
// the stage the contact resolves to (SND_PHYSICS_STAGE_PAIR / MODAL / SINGLE / DEFAULT / NOTHING,
// the order of physics.h), and for STAGE_MODAL the sound, its volume and the modal template it
// plays with. A material number >= the table's count (or SND_PHYSICS_UNMAPPED) is unknown.
// Impulses below the table's lowest first layer threshold are dropped by the runtime (unless
// its config sets another threshold): belowThreshold.
struct PhysContactSound {
  std::uint32_t stage = SND_PHYSICS_STAGE_NOTHING;
  ContactModal modal;          // STAGE_MODAL
  snd_id modalTemplate = SND_ID_NONE;
  float volume = 1.0f;         // impulse_to_volume of the lighter side's curves
  float velocity = 0.0f;       // impulse_to_velocity of the lighter side's curves
  bool belowThreshold = false;
  snd_id event[2] = {SND_ID_NONE, SND_ID_NONE};  // STAGE_PAIR / SINGLE / DEFAULT: the events
  // Their volume and pitch as the runtime records them (a single: its own side's curves and
  // mass; pair / default: the lighter side's).
  float eventVolume[2] = {1.0f, 1.0f};
  float eventPitch[2] = {1.0f, 1.0f};
};
// SND_ERR_CORRUPT (a chunk the runtime would not load), SND_ERR_NOT_FOUND (no such table),
// SND_ERR_INVALID_ARGUMENT (kind is not Impact or Break, or out is null), or SND_OK.
snd_result ContactFromPhys(const void* phys, std::uint64_t bytes, snd_id table, std::uint32_t kind,
                           std::uint16_t materialA, std::uint16_t materialB, float massA, float massB,
                           float impulse, PhysContactSound* out) noexcept;

}  // namespace snd::phys

#endif  // SND_PHYSICS_CONTACT_MODAL_HPP
