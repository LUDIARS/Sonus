// Domain: score music. Score data: coding walk, checks, snd_score_load (score.h).
#include "score_format.hpp"

#include <cmath>
#include <cstring>
#include <new>

#include "score_coder.hpp"
#include "snd/id.h"

namespace snd::music::score {

namespace {

constexpr std::uint8_t kTag[4] = {'S', 'S', 'C', 'O'};
constexpr std::size_t kAlign = 16;

std::uint32_t Crc32(std::uint32_t crc, const std::uint8_t* p, std::size_t n) noexcept {
  crc = ~crc;
  for (std::size_t i = 0; i < n; ++i) {
    crc ^= p[i];
    for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
  }
  return ~crc;
}
// The checksum covers the header without its own field, and the stream.
std::uint32_t DataCrc(const std::uint8_t* data, std::size_t bytes) noexcept {
  return Crc32(Crc32(0, data, kHeaderBytes - 4u), data + kHeaderBytes, bytes - kHeaderBytes);
}

void Put32(std::uint8_t* p, std::uint32_t v) noexcept {
  for (int i = 0; i < 4; ++i) p[i] = static_cast<std::uint8_t>(v >> (8 * i));
}
void Put16(std::uint8_t* p, std::uint32_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v);
  p[1] = static_cast<std::uint8_t>(v >> 8);
}
std::uint32_t Get16(const std::uint8_t* p) noexcept { return p[0] | (static_cast<std::uint32_t>(p[1]) << 8); }
std::uint32_t Get32(const std::uint8_t* p) noexcept { return Get16(p) | (Get16(p + 2) << 16); }

struct Counts {
  std::uint32_t parts, notes, controls, tempos, signatures;
};

struct Layout {
  std::size_t notes, controls, tempos, signatures, total;
};
constexpr std::size_t Align(std::size_t n) noexcept { return (n + (kAlign - 1u)) & ~(kAlign - 1u); }
Layout LayoutOf(const Counts& c) noexcept {
  Layout l{};
  l.notes = Align(sizeof(snd_score));
  l.controls = Align(l.notes + sizeof(Note) * c.notes);
  l.tempos = Align(l.controls + sizeof(Control) * c.controls);
  l.signatures = Align(l.tempos + sizeof(Tempo) * c.tempos);
  l.total = Align(l.signatures + sizeof(Signature) * c.signatures);
  return l;
}

// Header fields that size memory; the rest is checked by snd_score_load.
snd_result ReadHeader(const std::uint8_t* d, std::size_t bytes, Counts* c) noexcept {
  if (bytes > SND_SCORE_MAX_BYTES) return SND_ERR_LIMIT_REACHED;
  if (bytes < kHeaderBytes || std::memcmp(d, kTag, 4) != 0) return SND_ERR_CORRUPT;
  if (d[4] != kFormatVersion) return SND_ERR_VERSION_MISMATCH;
  c->parts = d[5];
  c->notes = Get32(d + 8);
  c->controls = Get32(d + 12);
  c->tempos = Get16(d + 16);
  c->signatures = Get16(d + 18);
  if (c->parts == 0u || c->parts > SND_SCORE_MAX_PARTS || c->notes == 0u || c->notes > SND_SCORE_MAX_NOTES ||
      c->controls > SND_SCORE_MAX_CONTROLS || c->tempos == 0u || c->tempos > kMaxTempos || c->signatures == 0u ||
      c->signatures > kMaxSignatures || d[6] > 1u || d[7] >= kDetailLevels) {
    return SND_ERR_CORRUPT;
  }
  return SND_OK;
}

// ---------------------------------------------------------------------------
// The walk
// ---------------------------------------------------------------------------
// Both directions: with an Encoder the values are read, with a Decoder they are written.
template <class Coder>
class Walk {
 public:
  Walk(Coder* c, std::uint32_t step, std::uint32_t velocityStep) noexcept
      : c_(*c), step_(step), velocityStep_(velocityStep) {}

  // False: the values read cannot be a score.
  bool Run(snd_score& s) noexcept {
    Acoustics(s.acoustics);
    for (std::uint32_t i = 0; i < s.tempoCount; ++i) {
      Tick(s.tempos[i].tick, i == 0u ? 0u : s.tempos[i - 1u].tick, 0);
      Wide(s.tempos[i].usPerBeat, 3);
      const Tempo& t = s.tempos[i];
      if (t.usPerBeat < kMinUsPerBeat || t.usPerBeat > kMaxUsPerBeat) return false;
      if (i == 0u ? t.tick != 0u : t.tick <= s.tempos[i - 1u].tick) return false;
    }
    std::uint32_t bar = 0;
    for (std::uint32_t i = 0; i < s.signatureCount; ++i) {
      Signature& g = s.signatures[i];
      Tick(g.tick, i == 0u ? 0u : s.signatures[i - 1u].tick, 0);
      Byte(Field::Header, 1, g.beats);
      Byte(Field::Header, 2, g.unit);
      if (g.beats == 0u || g.unit == 0u || g.unit > 32u || (g.unit & (g.unit - 1u)) != 0u) return false;
      if (i == 0u) {
        if (g.tick != 0u) return false;
      } else {
        const Signature& before = s.signatures[i - 1u];
        if (g.tick <= before.tick) return false;
        bar += (g.tick - before.tick + before.BarTicks() - 1u) / before.BarTicks();
      }
      g.firstBar = bar;
    }
    std::uint32_t note = 0, control = 0;
    for (std::uint32_t i = 0; i < s.partCount; ++i) {
      Part& p = s.parts[i];
      if (!PartHead(p)) return false;
      if (p.noteCount > s.noteCount - note || p.controlCount > s.controlCount - control) return false;
      p.firstNote = note;
      p.firstControl = control;
      note += p.noteCount;
      control += p.controlCount;
    }
    if (note != s.noteCount || control != s.controlCount) return false;
    for (std::uint32_t i = 0; i < s.partCount; ++i) {
      if (!Notes(s, s.parts[i], s.notes + s.parts[i].firstNote) ||
          !Controls(s, s.parts[i], s.controls + s.parts[i].firstControl)) {
        return false;
      }
    }
    return c_.ok();
  }

 private:
  void Byte(Field f, std::uint32_t aux, std::uint8_t& v) noexcept { c_.Byte(f, aux, v); }
  void Wide(std::uint32_t& v, std::uint32_t bytes) noexcept {
    std::uint32_t r = 0;
    for (std::uint32_t i = 0; i < bytes; ++i) {
      auto b = static_cast<std::uint8_t>(v >> (8u * i));
      Byte(Field::Header, 8u + i, b);
      r |= static_cast<std::uint32_t>(b) << (8u * i);
    }
    v = r;
  }
  // 0 .. 239 in one byte; larger: 240 + the low 4 bits, then groups of 7 bits.
  void Count(std::uint32_t& v, Field first, Field more, std::uint32_t aux) noexcept {
    std::uint8_t b = static_cast<std::uint8_t>(v < 240u ? v : 240u + ((v - 240u) & 15u));
    std::uint32_t rest = v < 240u ? 0u : (v - 240u) >> 4;
    Byte(first, aux, b);
    if (b < 240u) {
      v = b;
      return;
    }
    std::uint32_t high = 0;
    for (std::uint32_t shift = 0; shift < 28u; shift += 7u) {
      auto g = static_cast<std::uint8_t>((rest & 127u) | (rest > 127u ? 128u : 0u));
      Byte(more, shift, g);
      high |= (g & 127u) << shift;
      rest >>= 7;
      if (g < 128u) break;
    }
    v = 240u + (b - 240u) + (high << 4);
  }
  // A tick at or after `before`.
  void Tick(std::uint32_t& tick, std::uint32_t before, std::uint32_t aux) noexcept {
    std::uint32_t d = (tick - before) / step_;
    Count(d, Field::Delta, Field::DeltaHigh, aux);
    // Damaged data only: stop at a value the checks refuse or that stays in range.
    const std::uint64_t t = std::uint64_t{before} + std::uint64_t{d} * step_;
    tick = t > kMaxTick ? kMaxTick : static_cast<std::uint32_t>(t);
  }
  void Scaled(float& v, float steps, std::uint32_t aux) noexcept {
    auto b = static_cast<std::uint8_t>(v * steps + 0.5f);
    Byte(Field::Header, aux, b);
    v = static_cast<float>(b) / steps;
  }
  void Acoustics(snd_score_acoustics& a) noexcept {
    Scaled(a.width_m, 4.0f, 16);
    Scaled(a.depth_m, 4.0f, 17);
    Scaled(a.height_m, 4.0f, 18);
    Scaled(a.rt60_low_s, 20.0f, 19);
    Scaled(a.rt60_mid_s, 20.0f, 20);
    Scaled(a.rt60_high_s, 20.0f, 21);
    Scaled(a.early_gain, 100.0f, 22);
    Scaled(a.late_gain, 100.0f, 23);
  }
  bool PartHead(Part& p) noexcept {
    std::uint32_t n = 0;
    for (; n < SND_SCORE_NAME_BYTES - 1u; ++n) {
      auto ch = static_cast<std::uint8_t>(p.name[n]);
      Byte(Field::Text, n, ch);
      p.name[n] = static_cast<char>(ch);
      if (ch == 0u) break;
    }
    if (p.name[0] == 0) return false;
    p.id = snd_hash_id(p.name);
    std::uint8_t flags = static_cast<std::uint8_t>((p.drums ? 1u : 0u) | (p.initial ? 2u : 0u));
    Byte(Field::Header, 32, flags);
    Byte(Field::Header, 33, p.program);
    Byte(Field::Header, 34, p.volume);
    Byte(Field::Header, 35, p.pan);
    Byte(Field::Header, 36, p.reverb);
    Wide(p.noteCount, 2);
    Wide(p.controlCount, 2);
    p.drums = (flags & 1u) != 0u;
    p.initial = (flags & 2u) != 0u;
    return flags < 4u && p.program < 128u && p.volume < 128u && p.pan < 128u && p.reverb < 128u;
  }

  // The place in a 4/4 bar in steps of 1/64 note: what the rhythm repeats over.
  std::uint32_t Place(std::uint32_t tick, bool drums) const noexcept {
    return tick % kWholeTicks / 60u + (drums ? 64u : 0u);
  }

  bool Notes(const snd_score& s, const Part& p, Note* notes) noexcept {
    std::uint32_t before = 0;
    for (std::uint32_t i = 0; i < p.noteCount; ++i) {
      if (!c_.ok()) return false;
      Note& n = notes[i];
      Tick(n.tick, before, Place(before, p.drums));
      const std::uint32_t place = Place(n.tick, p.drums);
      Byte(Field::Key, place, n.key);
      std::uint8_t v = static_cast<std::uint8_t>(n.velocity / velocityStep_);
      Byte(Field::Velocity, place, v);
      if (Coder::kDecodes) {
        const std::uint32_t full = v * velocityStep_ + velocityStep_ / 2u;
        n.velocity = static_cast<std::uint8_t>(full > 127u ? 0u : full);
      }
      std::uint32_t steps = n.length / step_;
      Count(steps, Field::Length, Field::LengthHigh, p.drums ? n.key + 256u : place);
      if (n.key > 127u || n.velocity == 0u || n.tick >= s.loopEnd || steps == 0u || steps > kMaxTick / step_) return false;
      n.length = steps * step_;
      before = n.tick;
    }
    return true;
  }

  bool Controls(const snd_score& s, const Part& p, Control* controls) noexcept {
    std::uint32_t before = 0;
    for (std::uint32_t i = 0; i < p.controlCount; ++i) {
      if (!c_.ok()) return false;
      Control& e = controls[i];
      Tick(e.tick, before, 128);
      auto kind = static_cast<std::uint8_t>(e.kind);
      Byte(Field::ControlKind, 0, kind);
      if (kind >= static_cast<std::uint8_t>(ControlKind::kCount) || e.tick >= s.loopEnd) return false;
      e.kind = static_cast<ControlKind>(kind);
      auto low = static_cast<std::uint8_t>(e.value);
      auto high = static_cast<std::uint8_t>(e.value >> 8);
      Byte(Field::ControlValue, kind, low);
      if (e.kind == ControlKind::Bend) Byte(Field::ControlHigh, low, high);
      else high = 0;
      e.value = static_cast<std::uint16_t>(low | (static_cast<std::uint32_t>(high) << 8));
      if (e.value > (e.kind == ControlKind::Bend ? kMaxBendValue : 127u)) return false;
      before = e.tick;
    }
    return true;
  }

  Coder& c_;
  std::uint32_t step_;
  std::uint32_t velocityStep_;
};

}  // namespace

snd_score_acoustics StoredAcoustics(const snd_score_acoustics& a) noexcept {
  auto q = [](float v, float steps) noexcept { return static_cast<float>(static_cast<std::uint8_t>(v * steps + 0.5f)) / steps; };
  return {q(a.width_m, 4.0f),       q(a.depth_m, 4.0f),       q(a.height_m, 4.0f),    q(a.rt60_low_s, 20.0f),
          q(a.rt60_mid_s, 20.0f),   q(a.rt60_high_s, 20.0f),  q(a.early_gain, 100.0f), q(a.late_gain, 100.0f)};
}

std::uint8_t StoredVelocity(std::uint8_t velocity, std::uint32_t detail) noexcept {
  const std::uint32_t step = kVelocityStep[detail];
  const std::uint32_t v = velocity / step * step + step / 2u;
  return static_cast<std::uint8_t>(v == 0u ? 1u : v);
}

std::size_t EncodeScore(const snd_score& score, std::uint32_t detail, Predictor* scratch, std::uint8_t* out,
                        std::size_t capacity) noexcept {
  const std::uint32_t step = kStepTicks[detail];
  snd_score s = score;  // the walk takes a mutable score; an Encoder leaves every value as it is
  Encoder encoder(scratch, capacity > kHeaderBytes ? out + kHeaderBytes : nullptr,
                  capacity > kHeaderBytes ? capacity - kHeaderBytes : 0u);
  Walk<Encoder> walk(&encoder, step, kVelocityStep[detail]);
  if (!walk.Run(s)) return 0;
  encoder.Finish();
  const std::size_t total = kHeaderBytes + encoder.size();
  if (total > capacity) return total;
  std::memset(out, 0, kHeaderBytes);
  std::memcpy(out, kTag, 4);
  out[4] = static_cast<std::uint8_t>(kFormatVersion);
  out[5] = static_cast<std::uint8_t>(s.partCount);
  out[6] = s.loops ? 1u : 0u;
  out[7] = static_cast<std::uint8_t>(detail);
  Put32(out + 8, s.noteCount);
  Put32(out + 12, s.controlCount);
  Put16(out + 16, s.tempoCount);
  Put16(out + 18, s.signatureCount);
  Put32(out + 20, s.loopStart / step);
  Put32(out + 24, s.loopEnd / step);
  Put32(out + 28, DataCrc(out, total));
  return total;
}

}  // namespace snd::music::score

using namespace snd::music::score;

extern "C" {

size_t SND_CALL snd_score_bytes(const void* data, size_t data_bytes) {
  Counts c{};
  if (data == nullptr || ReadHeader(static_cast<const std::uint8_t*>(data), data_bytes, &c) != SND_OK) return 0;
  return LayoutOf(c).total + kAlign - 1u;
}

size_t SND_CALL snd_score_scratch_bytes(void) { return sizeof(Predictor) + alignof(Predictor) - 1u; }

snd_result SND_CALL snd_score_load(const void* data, size_t data_bytes, void* memory, size_t memory_bytes,
                                   void* scratch, size_t scratch_bytes, const snd_score** out) {
  if (data == nullptr || memory == nullptr || scratch == nullptr || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  const auto* d = static_cast<const std::uint8_t*>(data);
  Counts c{};
  if (const snd_result r = ReadHeader(d, data_bytes, &c); r != SND_OK) return r;
  if (Get32(d + 28) != DataCrc(d, data_bytes)) return SND_ERR_CORRUPT;
  const Layout l = LayoutOf(c);
  const auto up = [](std::uintptr_t v, std::size_t a) noexcept { return (v + (a - 1u)) & ~static_cast<std::uintptr_t>(a - 1u); };
  const auto rawMemory = reinterpret_cast<std::uintptr_t>(memory);
  const auto rawScratch = reinterpret_cast<std::uintptr_t>(scratch);
  const std::size_t skip = up(rawMemory, kAlign) - rawMemory;
  const std::size_t skipScratch = up(rawScratch, alignof(Predictor)) - rawScratch;
  if (memory_bytes < skip || memory_bytes - skip < l.total || scratch_bytes < skipScratch ||
      scratch_bytes - skipScratch < sizeof(Predictor)) {
    return SND_ERR_OUT_OF_BUDGET;
  }
  auto* base = static_cast<unsigned char*>(memory) + skip;
  auto* predictor = new (static_cast<unsigned char*>(scratch) + skipScratch) Predictor;
  auto* s = new (base) snd_score();
  s->notes = reinterpret_cast<Note*>(base + l.notes);
  s->controls = reinterpret_cast<Control*>(base + l.controls);
  s->tempos = reinterpret_cast<Tempo*>(base + l.tempos);
  s->signatures = reinterpret_cast<Signature*>(base + l.signatures);
  for (std::uint32_t i = 0; i < c.notes; ++i) new (s->notes + i) Note();
  for (std::uint32_t i = 0; i < c.controls; ++i) new (s->controls + i) Control();
  for (std::uint32_t i = 0; i < c.tempos; ++i) new (s->tempos + i) Tempo();
  for (std::uint32_t i = 0; i < c.signatures; ++i) new (s->signatures + i) Signature();
  s->loops = d[6] != 0u;
  s->partCount = c.parts;
  s->noteCount = c.notes;
  s->controlCount = c.controls;
  s->tempoCount = c.tempos;
  s->signatureCount = c.signatures;
  const std::uint32_t step = kStepTicks[d[7]];
  const std::uint32_t loopStart = Get32(d + 20), loopEnd = Get32(d + 24);
  if (loopEnd > kMaxTick / step || loopStart >= loopEnd || (loopEnd - loopStart) * step < kMinLoopTicks) {
    return SND_ERR_CORRUPT;
  }
  s->loopStart = loopStart * step;
  s->loopEnd = loopEnd * step;
  Decoder decoder(predictor, d + kHeaderBytes, data_bytes - kHeaderBytes);
  Walk<Decoder> walk(&decoder, step, kVelocityStep[d[7]]);
  if (!walk.Run(*s) || !ValidAcoustics(s->acoustics)) return SND_ERR_CORRUPT;
  s->magic = kScoreMagic;
  *out = s;
  return SND_OK;
}

}  // extern "C"
