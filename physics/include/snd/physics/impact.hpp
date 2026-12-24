// Impact synthesis from base waveforms and difference parameters (design.md 9.6), C++
// wrapper of snd/physics/impact.h. Header only: the PODs are the C structs.
#ifndef SND_PHYSICS_IMPACT_HPP
#define SND_PHYSICS_IMPACT_HPP

#include <cstddef>
#include <cstdint>

#include "snd/physics/impact.h"

namespace snd::phys::impact {

using Mode = snd_impact_mode;
using Beam = snd_impact_beam;
using Plate = snd_impact_plate;
using ObjectDesc = snd_impact_object_desc;
using Bank = snd_impact_bank;
using Hit = snd_impact_hit;
using Contact = snd_impact_contact;
using Player = snd_impact_player;
using PlayerStats = snd_impact_player_stats;

inline constexpr std::uint32_t kHitBytes = SND_IMPACT_HIT_BYTES;
inline constexpr std::uint32_t kMaxBases = SND_IMPACT_MAX_BASES;

inline std::uint32_t BeamModes(const Beam& b, std::uint32_t fs, Mode* out, std::uint32_t capacity) noexcept {
  return snd_impact_beam_modes(&b, fs, out, capacity);
}
inline std::uint32_t BeamGains(const Beam& b, std::uint32_t fs, float u, float* out, std::uint32_t capacity) noexcept {
  return snd_impact_beam_gains(&b, fs, u, out, capacity);
}
inline std::uint32_t PlateModes(const Plate& p, std::uint32_t fs, Mode* out, std::uint32_t capacity) noexcept {
  return snd_impact_plate_modes(&p, fs, out, capacity);
}
inline std::uint32_t PlateGains(const Plate& p, std::uint32_t fs, float x, float y, float* out,
                                std::uint32_t capacity) noexcept {
  return snd_impact_plate_gains(&p, fs, x, y, out, capacity);
}

inline std::size_t BankBytes(const ObjectDesc& d) noexcept { return snd_impact_bank_bytes(&d); }
inline snd_result BuildBank(const ObjectDesc& d, void* memory, std::size_t bytes, Bank** out) noexcept {
  return snd_impact_bank_build(&d, memory, bytes, out);
}

inline snd_result Encode(const Hit& h, std::uint8_t (&out)[kHitBytes]) noexcept { return snd_impact_hit_encode(&h, out); }
inline snd_result Decode(const std::uint8_t (&in)[kHitBytes], Hit* out) noexcept { return snd_impact_hit_decode(in, out); }
inline snd_result Hertz(const Contact& c, Hit* hit) noexcept { return snd_impact_hertz(&c, hit); }

inline snd_result Render(const Bank* bank, const Hit* hits, std::uint32_t count, float* out,
                         std::uint32_t frames) noexcept {
  return snd_impact_render(bank, hits, count, out, frames);
}

inline std::size_t PlayerBytes(const Bank* bank, std::uint32_t max_active, std::uint32_t queue_capacity) noexcept {
  return snd_impact_player_bytes(bank, max_active, queue_capacity);
}
inline snd_result InitPlayer(void* memory, std::size_t bytes, const Bank* bank, std::uint32_t max_active,
                             std::uint32_t queue_capacity, Player** out) noexcept {
  return snd_impact_player_init(memory, bytes, bank, max_active, queue_capacity, out);
}
inline snd_result Submit(Player* p, const Hit& h) noexcept { return snd_impact_player_submit(p, &h); }
inline void RenderPlayer(Player* p, float* out, std::uint32_t frames) noexcept {
  snd_impact_player_render(p, out, frames);
}
inline snd_result Stats(const Player* p, PlayerStats* out) noexcept { return snd_impact_player_get_stats(p, out); }
// For snd::SynthDesc / snd_synth_desc.callback with user = the player.
inline constexpr snd_synth_callback kPlayerSynthCallback = &snd_impact_player_synth_callback;

}  // namespace snd::phys::impact

#endif  // SND_PHYSICS_IMPACT_HPP
