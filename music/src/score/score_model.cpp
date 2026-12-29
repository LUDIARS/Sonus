// Domain: score music. Time line of a score, rooms and the read-only queries (score.h).
#include "score_model.hpp"

#include <cmath>
#include <cstring>

namespace snd::music::score {

namespace {
bool InRange(float v, float lo, float hi) noexcept { return v >= lo && v <= hi; }  // false for NaN
}  // namespace

bool ValidAcoustics(const snd_score_acoustics& a) noexcept {
  return InRange(a.width_m, 2.0f, 60.0f) && InRange(a.depth_m, 2.0f, 60.0f) && InRange(a.height_m, 2.0f, 60.0f) &&
         InRange(a.rt60_low_s, 0.1f, 12.0f) && InRange(a.rt60_mid_s, 0.1f, 12.0f) &&
         InRange(a.rt60_high_s, 0.1f, 12.0f) && InRange(a.early_gain, 0.0f, 2.0f) && InRange(a.late_gain, 0.0f, 2.0f);
}

double SongTick(const snd_score& s, double elapsed) noexcept {
  const double end = s.loopEnd;
  if (elapsed < end || !s.loops) return elapsed;
  const double start = s.loopStart;
  return start + std::fmod(elapsed - start, end - start);
}

const Signature& SignatureAt(const snd_score& s, double songTick) noexcept {
  std::uint32_t i = 0;
  while (i + 1u < s.signatureCount && static_cast<double>(s.signatures[i + 1u].tick) <= songTick) ++i;
  return s.signatures[i];
}

std::uint32_t UsPerBeatAt(const snd_score& s, double songTick) noexcept {
  std::uint32_t lo = 0, hi = s.tempoCount;
  while (hi - lo > 1u) {
    const std::uint32_t mid = (lo + hi) / 2u;
    if (static_cast<double>(s.tempos[mid].tick) <= songTick) lo = mid;
    else hi = mid;
  }
  return s.tempos[lo].usPerBeat;
}

double NextGrid(const snd_score& s, double elapsed, snd_score_timing timing, std::uint32_t count) noexcept {
  if (timing == SND_SCORE_NOW) return elapsed;
  if (elapsed == 0.0) return elapsed;
  const double song = SongTick(s, elapsed);
  const double end = s.loopEnd;
  if (s.loops && elapsed >= end && song == static_cast<double>(s.loopStart)) return elapsed;  // on the loop point
  if (!s.loops && song >= end) return elapsed;
  const double toEnd = elapsed + (end - song);
  if (timing == SND_SCORE_LOOP) return toEnd;
  const double n = count == 0u ? 1.0 : static_cast<double>(count);

  const Signature& sig = SignatureAt(s, song);
  const double bar = sig.BarTicks();
  const double inSig = song - sig.tick;
  double next;
  if (timing == SND_SCORE_BEAT) {
    const double barStart = std::floor(inSig / bar) * bar;
    const double step = n * kBeatTicks;
    next = barStart + std::ceil((inSig - barStart) / step) * step;
    if (next > barStart + bar) next = barStart + bar;
  } else {
    // Bars are numbered over the whole song: the next multiple of n at or after this bar line.
    const double number = sig.firstBar + std::ceil(inSig / bar);
    next = (std::ceil(number / n) * n - sig.firstBar) * bar;
  }
  double target = sig.tick + next;
  // A signature change is a bar line of its own; look further from there.
  const Signature* after = &sig + 1;
  if (after < s.signatures + s.signatureCount && target >= static_cast<double>(after->tick)) {
    target = after->tick;
    if (timing == SND_SCORE_BAR && after->tick < s.loopEnd && std::fmod(after->firstBar, n) != 0.0) {
      // One bar at a time through the later signatures; the song is finite.
      const Signature* g = after;
      double number = std::ceil(after->firstBar / n) * n;
      while (g + 1 < s.signatures + s.signatureCount && number >= (g + 1)->firstBar) ++g;
      target = g->tick + (number - g->firstBar) * g->BarTicks();
    }
  }
  return target >= end ? toEnd : elapsed + (target - song);
}

}  // namespace snd::music::score

using namespace snd::music::score;

extern "C" {

snd_result SND_CALL snd_score_room_preset(snd_score_room room, snd_score_acoustics* out) {
  static constexpr snd_score_acoustics kRooms[] = {
      {8.0f, 8.0f, 4.0f, 0.3f, 0.3f, 0.2f, 0.0f, 0.0f},        // dry
      {7.0f, 6.0f, 3.2f, 0.45f, 0.4f, 0.3f, 0.6f, 0.45f},      // studio
      {12.0f, 16.0f, 7.0f, 1.3f, 1.2f, 0.8f, 0.7f, 0.42f},     // chamber
      {24.0f, 36.0f, 15.0f, 2.3f, 2.0f, 1.2f, 0.7f, 0.5f},     // hall
      {28.0f, 58.0f, 26.0f, 6.0f, 5.0f, 2.2f, 0.6f, 0.42f},    // cathedral
      {15.0f, 40.0f, 9.0f, 3.2f, 3.6f, 2.6f, 1.1f, 0.6f},      // cave
  };
  if (out == nullptr || room >= sizeof(kRooms) / sizeof(kRooms[0])) return SND_ERR_INVALID_ARGUMENT;
  *out = kRooms[room];
  return SND_OK;
}

snd_result SND_CALL snd_score_get_info(const snd_score* score, snd_score_info* out) {
  if (!IsScore(score) || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  snd_score_info i{};
  i.parts = score->partCount;
  i.notes = score->noteCount;
  i.controls = score->controlCount;
  i.loops = score->loops ? 1u : 0u;
  i.loop_start_tick = score->loopStart;
  i.loop_end_tick = score->loopEnd;
  double seconds = 0.0;
  for (std::uint32_t t = 0; t < score->tempoCount; ++t) {
    const std::uint32_t from = score->tempos[t].tick;
    std::uint32_t to = t + 1u < score->tempoCount ? score->tempos[t + 1u].tick : score->loopEnd;
    if (to > score->loopEnd) to = score->loopEnd;
    if (to > from) seconds += static_cast<double>(to - from) / kBeatTicks * score->tempos[t].usPerBeat * 1e-6;
  }
  i.seconds = static_cast<float>(seconds);
  i.acoustics = score->acoustics;
  *out = i;
  return SND_OK;
}

uint32_t SND_CALL snd_score_find_part(const snd_score* score, snd_id name) {
  if (!IsScore(score)) return SND_SCORE_MAX_PARTS;
  for (std::uint32_t p = 0; p < score->partCount; ++p) {
    if (score->parts[p].id == name) return p;
  }
  return SND_SCORE_MAX_PARTS;
}

}  // extern "C"
