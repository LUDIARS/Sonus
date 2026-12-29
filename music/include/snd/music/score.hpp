// Score music (design.md 8.8), C++ wrapper of snd/music/score.h. Header only: the PODs are the
// C structs.
#ifndef SND_MUSIC_SCORE_HPP
#define SND_MUSIC_SCORE_HPP

#include <cstddef>
#include <cstdint>

#include "snd/music/score.h"

namespace snd::music::score {

using Acoustics = snd_score_acoustics;
using BuildDesc = snd_score_build_desc;
using BuildReport = snd_score_build_report;
using Info = snd_score_info;
using PartInfo = snd_score_part_info;
using PlayerDesc = snd_score_player_desc;
using PlayerStats = snd_score_player_stats;
using Position = snd_score_position;
using Instrument = snd_score_instrument;
using Tone = snd_score_tone;
using Transition = snd_score_transition;

inline constexpr std::uint32_t kMaxBytes = SND_SCORE_MAX_BYTES;
inline constexpr std::uint32_t kMaxParts = SND_SCORE_MAX_PARTS;

inline snd_result RoomPreset(snd_score_room room, Acoustics* out) noexcept { return snd_score_room_preset(room, out); }
inline void InitBuildDesc(BuildDesc* d) noexcept { snd_score_build_desc_init(d); }
inline snd_result BuildFromMidi(const BuildDesc& d, void* out, std::size_t capacity, std::size_t* bytes,
                                BuildReport* report) noexcept {
  return snd_score_build_from_midi(&d, out, capacity, bytes, report);
}

inline std::size_t Bytes(const void* data, std::size_t bytes) noexcept { return snd_score_bytes(data, bytes); }
inline std::size_t ScratchBytes() noexcept { return snd_score_scratch_bytes(); }
inline snd_result Load(const void* data, std::size_t bytes, void* memory, std::size_t memory_bytes, void* scratch,
                       std::size_t scratch_bytes, const snd_score** out) noexcept {
  return snd_score_load(data, bytes, memory, memory_bytes, scratch, scratch_bytes, out);
}
inline snd_result GetInfo(const snd_score* s, Info* out) noexcept { return snd_score_get_info(s, out); }
inline snd_result GetPart(const snd_score* s, std::uint32_t part, PartInfo* out) noexcept {
  return snd_score_get_part(s, part, out);
}
inline std::uint32_t FindPart(const snd_score* s, snd_id name) noexcept { return snd_score_find_part(s, name); }

inline std::size_t PlayerBytes(const PlayerDesc& d) noexcept { return snd_score_player_bytes(&d); }
inline snd_result InitPlayer(void* memory, std::size_t bytes, const PlayerDesc& d, const snd_score* s,
                             snd_score_player** out) noexcept {
  return snd_score_player_init(memory, bytes, &d, s, out);
}
inline snd_result AddPart(snd_score_player* p, const snd_score* s, std::uint32_t part, float gain, snd_score_timing timing,
                          std::uint32_t count, float fade_beats, snd_score_slot* out) noexcept {
  return snd_score_player_add_part(p, s, part, gain, timing, count, fade_beats, out);
}
inline snd_result RemovePart(snd_score_player* p, snd_score_slot slot, snd_score_timing timing, std::uint32_t count,
                             float fade_beats) noexcept {
  return snd_score_player_remove_part(p, slot, timing, count, fade_beats);
}
inline snd_result SetPartGain(snd_score_player* p, snd_score_slot slot, float gain, snd_score_timing timing,
                              std::uint32_t count, float fade_beats) noexcept {
  return snd_score_player_set_part_gain(p, slot, gain, timing, count, fade_beats);
}
inline snd_score_slot FindSlot(const snd_score_player* p, snd_id name) noexcept { return snd_score_player_find_part(p, name); }
inline snd_score_slot_state SlotState(const snd_score_player* p, snd_score_slot slot) noexcept {
  return snd_score_player_get_slot_state(p, slot);
}
inline snd_result SetAcoustics(snd_score_player* p, const Acoustics& a) noexcept {
  return snd_score_player_set_acoustics(p, &a);
}
inline snd_result ChangeSong(snd_score_player* p, const snd_score* to, const Transition& how) noexcept {
  return snd_score_player_change_song(p, to, &how);
}
inline const snd_score* CurrentSong(const snd_score_player* p) noexcept { return snd_score_player_get_song(p); }
inline void InitTone(Tone* tone) noexcept { snd_score_tone_init(tone); }
inline snd_result SetTone(snd_score_player* p, snd_id part, const Tone* tone) noexcept {
  return snd_score_player_set_tone(p, part, tone);
}
inline snd_result SetTempoScale(snd_score_player* p, float scale) noexcept {
  return snd_score_player_set_tempo_scale(p, scale);
}
inline snd_result GetPosition(const snd_score_player* p, Position* out) noexcept {
  return snd_score_player_get_position(p, out);
}
inline snd_result GetStats(const snd_score_player* p, PlayerStats* out) noexcept { return snd_score_player_get_stats(p, out); }
inline void RenderPlayer(snd_score_player* p, float* left, float* right, std::uint32_t frames) noexcept {
  snd_score_player_render(p, left, right, frames);
}
// For snd::SynthDesc / snd_synth_desc.callback with user = the player, channels = 2.
inline constexpr snd_synth_callback kPlayerSynthCallback = &snd_score_player_synth_callback;

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_HPP
