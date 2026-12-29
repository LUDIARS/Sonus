// Domain: score music. The score data format: a 28-byte header and one coded stream.
//
// Header, little endian:
//   0  "SSCO"        4  version (1)        5  parts        6  flags (bit 0 = loops)
//   7  detail        8  notes u32         12  controllers u32
//  16  tempo points u16                   18  time signatures u16
//  20  loop start, 24 loop end (u32, in time steps of the detail level)
// followed by 4 bytes CRC-32 of everything else (header and stream), then the stream.
// The stream (score_coder.hpp) holds rooms, parts, tempo, signatures and events in the order
// Walk (score_format.cpp) visits them; the walk is written once for both directions.
#ifndef SND_MUSIC_SCORE_FORMAT_HPP
#define SND_MUSIC_SCORE_FORMAT_HPP

#include <cstddef>
#include <cstdint>

#include "score_model.hpp"

namespace snd::music::score {

class Predictor;

inline constexpr std::size_t kHeaderBytes = 32;
inline constexpr std::uint32_t kFormatVersion = 1;
inline constexpr std::uint32_t kDetailLevels = SND_SCORE_MAX_DETAIL + 1u;
// Ticks per time step, and what a velocity is divided by.
inline constexpr std::uint32_t kStepTicks[kDetailLevels] = {2, 10, 20, 40};
inline constexpr std::uint32_t kVelocityStep[kDetailLevels] = {1, 2, 4, 8};

// Rounds the acoustics to what the data stores.
snd_score_acoustics StoredAcoustics(const snd_score_acoustics& a) noexcept;
// The velocity a level keeps (never 0).
std::uint8_t StoredVelocity(std::uint8_t velocity, std::uint32_t detail) noexcept;

// Size of the score data; written to out when it fits in capacity. Every tick of the score
// must be a multiple of kStepTicks[detail], velocities as StoredVelocity gives them.
std::size_t EncodeScore(const snd_score& score, std::uint32_t detail, Predictor* scratch, std::uint8_t* out,
                        std::size_t capacity) noexcept;

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_FORMAT_HPP
