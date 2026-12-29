// Domain: score music (design.md 8.8). The unpacked score and its time line.
//
// Everything here is immutable after snd_score_load / the builder, so any number of
// players may read it. Ticks are 1/960 quarter note from the start of the song ("song
// ticks"). A player counts ELAPSED ticks (loops unrolled) in double; SongTick maps them.
#ifndef SND_MUSIC_SCORE_MODEL_HPP
#define SND_MUSIC_SCORE_MODEL_HPP

#include <cstddef>
#include <cstdint>

#include "snd/music/score.h"

namespace snd::music::score {

inline constexpr std::uint32_t kBeatTicks = SND_SCORE_TICKS_PER_BEAT;
inline constexpr std::uint32_t kWholeTicks = kBeatTicks * 4u;
inline constexpr std::uint32_t kMaxTick = 0x0FFFFFFFu;   // 280,000 quarter notes
inline constexpr std::uint32_t kMinLoopTicks = kBeatTicks;
inline constexpr std::uint32_t kMaxTempos = 1024;
inline constexpr std::uint32_t kMaxSignatures = 256;
inline constexpr std::uint32_t kMinUsPerBeat = 100000;   // 600 BPM
inline constexpr std::uint32_t kMaxUsPerBeat = 6000000;  // 10 BPM

struct Note {
  std::uint32_t tick = 0;
  std::uint32_t length = 0;  // >= 1
  std::uint8_t key = 0;
  std::uint8_t velocity = 0;  // 1 .. 127
};

enum class ControlKind : std::uint8_t { Modulation = 0, Volume, Expression, Brightness, Bend, Program, kCount };

struct Control {
  std::uint32_t tick = 0;
  ControlKind kind = ControlKind::Modulation;
  std::uint16_t value = 0;  // 0 .. 127; Bend: cents / 4 + kBendCentre
};
inline constexpr std::uint32_t kBendCentre = 1200;  // +-4800 cents
inline constexpr std::uint32_t kMaxBendValue = 2u * kBendCentre;

struct Tempo {
  std::uint32_t tick = 0;
  std::uint32_t usPerBeat = 500000;
};

struct Signature {
  std::uint32_t tick = 0;
  std::uint8_t beats = 4;
  std::uint8_t unit = 4;  // 1, 2, 4, 8, 16, 32
  std::uint32_t firstBar = 0;

  std::uint32_t UnitTicks() const noexcept { return kWholeTicks / unit; }
  std::uint32_t BarTicks() const noexcept { return UnitTicks() * beats; }
};

struct Part {
  char name[SND_SCORE_NAME_BYTES] = {};
  snd_id id = 0;
  std::uint8_t program = 0;
  bool drums = false;
  bool initial = true;
  std::uint8_t volume = 100;   // CC 7 at the start
  std::uint8_t pan = 64;       // CC 10
  std::uint8_t reverb = 40;    // CC 91
  std::uint32_t firstNote = 0, noteCount = 0;
  std::uint32_t firstControl = 0, controlCount = 0;
};

}  // namespace snd::music::score

struct snd_score {
  std::uint32_t magic = 0;
  bool loops = false;
  std::uint32_t partCount = 0;
  std::uint32_t noteCount = 0;
  std::uint32_t controlCount = 0;
  std::uint32_t tempoCount = 0;      // >= 1, the first at tick 0
  std::uint32_t signatureCount = 0;  // >= 1, the first at tick 0
  std::uint32_t loopStart = 0;
  std::uint32_t loopEnd = 0;         // also the length of a song without a loop
  snd_score_acoustics acoustics{};
  snd::music::score::Part parts[SND_SCORE_MAX_PARTS];
  snd::music::score::Note* notes = nullptr;
  snd::music::score::Control* controls = nullptr;
  snd::music::score::Tempo* tempos = nullptr;
  snd::music::score::Signature* signatures = nullptr;
};

namespace snd::music::score {

inline constexpr std::uint32_t kScoreMagic = 0x52435353u;  // "SSCR"

inline bool IsScore(const snd_score* s) noexcept { return s != nullptr && s->magic == kScoreMagic; }

bool ValidAcoustics(const snd_score_acoustics& a) noexcept;

// Song tick of an elapsed tick (the loop folded back).
double SongTick(const snd_score& s, double elapsed) noexcept;
const Signature& SignatureAt(const snd_score& s, double songTick) noexcept;
std::uint32_t UsPerBeatAt(const snd_score& s, double songTick) noexcept;
// First elapsed tick >= `elapsed` on the grid (score.h snd_score_timing).
double NextGrid(const snd_score& s, double elapsed, snd_score_timing timing, std::uint32_t count) noexcept;

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_MODEL_HPP
