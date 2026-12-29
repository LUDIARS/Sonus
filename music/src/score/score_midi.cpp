// Domain: score music. Standard MIDI File -> score data (score.h snd_score_build_from_midi).
//
// A tool-side path: it allocates from the C++ heap and is never called while rendering.
// Three steps: read the file into parts at full resolution, reduce them to a detail level,
// code them (score_format.cpp); the last two are repeated with coarser levels until it fits.
#include <algorithm>
#include <cmath>
#include <functional>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "score_coder.hpp"
#include "score_format.hpp"

namespace snd::music::score {

namespace {

constexpr std::uint8_t kDrumChannel = 9;
constexpr std::uint32_t kControlGrid[kDetailLevels] = {120, 120, 240, 480};

struct RawNote {
  std::uint32_t start = 0, end = 0;
  std::uint8_t key = 0, velocity = 0;
};

struct RawPart {
  std::uint32_t track = 0;
  std::uint8_t channel = 0;
  std::string name;
  std::vector<RawNote> notes;
  std::vector<Control> controls;
  int volume = -1, pan = -1, reverb = -1;
};

struct Song {
  std::vector<RawPart> parts;
  std::vector<Tempo> tempos;
  std::vector<Signature> signatures;
  std::uint32_t end = 0;
  std::uint32_t loopStart = 0, loopEnd = 0;  // loopEnd 0: none given
  std::uint32_t ignored = 0;
};

class Reader {
 public:
  Reader(const std::uint8_t* p, std::size_t n) noexcept : p_(p), n_(n) {}
  bool ok() const noexcept { return ok_; }
  bool end() const noexcept { return at_ >= n_; }
  std::uint32_t U8() noexcept {
    if (at_ >= n_) {
      ok_ = false;
      return 0;
    }
    return p_[at_++];
  }
  std::uint32_t Peek() noexcept { return at_ < n_ ? p_[at_] : 0u; }
  std::uint32_t U16() noexcept {
    const std::uint32_t h = U8();
    return (h << 8) | U8();
  }
  std::uint32_t U32() noexcept {
    const std::uint32_t h = U16();
    return (h << 16) | U16();
  }
  std::uint32_t Var() noexcept {
    std::uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      const std::uint32_t b = U8();
      v = (v << 7) | (b & 127u);
      if (b < 128u) return v;
    }
    ok_ = false;
    return v;
  }
  const std::uint8_t* Take(std::size_t bytes) noexcept {
    if (bytes > n_ - at_) {
      ok_ = false;
      at_ = n_;
      return nullptr;
    }
    const std::uint8_t* r = p_ + at_;
    at_ += bytes;
    return r;
  }
  std::size_t left() const noexcept { return n_ - at_; }

 private:
  const std::uint8_t* p_;
  std::size_t n_;
  std::size_t at_ = 0;
  bool ok_ = true;
};

// ---------------------------------------------------------------------------
// One MIDI track
// ---------------------------------------------------------------------------
class TrackReader {
 public:
  TrackReader(Song* song, std::uint32_t track, std::uint32_t division) : song_(*song), track_(track), division_(division) {}

  bool Read(const std::uint8_t* data, std::size_t bytes) {
    Reader r(data, bytes);
    std::uint32_t status = 0;
    std::uint64_t midiTick = 0;
    while (!r.end()) {
      midiTick += r.Var();
      const std::uint64_t t = (midiTick * kBeatTicks + division_ / 2u) / division_;
      if (!r.ok() || t > kMaxTick) return false;
      tick_ = static_cast<std::uint32_t>(t);
      if (r.Peek() >= 128u) status = r.U8();
      if (status == 0xFFu) {
        const std::uint32_t type = r.U8();
        const std::uint32_t n = r.Var();
        const std::uint8_t* d = r.Take(n);
        status = 0;
        if (!r.ok()) return false;
        if (type == 0x2Fu) break;
        if (!Meta(type, d, n)) return false;
        continue;
      }
      if (status == 0xF0u || status == 0xF7u) {
        r.Take(r.Var());
        status = 0;
        if (!r.ok()) return false;
        continue;
      }
      if (status < 0x80u || status >= 0xF0u) return false;
      const std::uint32_t kind = status >> 4;
      const auto ch = static_cast<std::uint8_t>(status & 15u);
      const std::uint32_t a = r.U8();
      const std::uint32_t b = kind == 0xCu || kind == 0xDu ? 0u : r.U8();
      if (!r.ok() || a > 127u || b > 127u) return false;
      Channel(kind, ch, a, b);
    }
    for (std::uint8_t ch = 0; ch < 16u; ++ch) {
      ReleasePedal(ch);
      for (std::uint32_t key = 0; key < 128u; ++key) {
        while (!open_[ch][key].empty()) End(ch, key);
      }
    }
    for (RawPart* p : Mine()) p->name = name_;
    song_.end = std::max(song_.end, tick_);
    return true;
  }

 private:
  struct ChannelState {
    bool pedal = false;
    std::uint32_t rpn = 0x3FFF;
    std::uint32_t bendRangeCents = 200;
  };

  std::vector<RawPart*> Mine() {
    std::vector<RawPart*> v;
    for (RawPart& p : song_.parts) {
      if (p.track == track_) v.push_back(&p);
    }
    return v;
  }
  RawPart& PartOf(std::uint8_t ch) {
    for (RawPart& p : song_.parts) {
      if (p.track == track_ && p.channel == ch) return p;
    }
    song_.parts.emplace_back();
    song_.parts.back().track = track_;
    song_.parts.back().channel = ch;
    return song_.parts.back();
  }

  bool Meta(std::uint32_t type, const std::uint8_t* d, std::uint32_t n) {
    if (type == 0x03u) {
      name_.assign(reinterpret_cast<const char*>(d), n);
    } else if (type == 0x51u && n == 3u) {
      std::uint32_t us = (static_cast<std::uint32_t>(d[0]) << 16) | (static_cast<std::uint32_t>(d[1]) << 8) | d[2];
      us = std::clamp(us, kMinUsPerBeat, kMaxUsPerBeat);
      song_.tempos.push_back({tick_, us});
    } else if (type == 0x58u && n >= 2u) {
      if (d[0] == 0u || d[1] > 5u) return false;
      Signature s;
      s.tick = tick_;
      s.beats = d[0];
      s.unit = static_cast<std::uint8_t>(1u << d[1]);
      song_.signatures.push_back(s);
    } else if (type == 0x06u) {
      std::string m;
      for (std::uint32_t i = 0; i < n; ++i) {
        const char c = static_cast<char>(d[i]);
        if (c == ' ' || c == '_' || c == '\0') continue;
        m.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c);
      }
      if (m == "loopstart") song_.loopStart = tick_;
      if (m == "loopend") song_.loopEnd = tick_;
    }
    return true;
  }

  void Channel(std::uint32_t kind, std::uint8_t ch, std::uint32_t a, std::uint32_t b) {
    ChannelState& st = state_[ch];
    if (kind == 0x9u && b > 0u) {
      // The same key struck again under the pedal, or without a note-off: the old note ends here.
      while (!open_[ch][a].empty()) End(ch, a);
      RawPart& p = PartOf(ch);
      p.notes.push_back({tick_, tick_, static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)});
      open_[ch][a].push_back(p.notes.size() - 1u);
      held_[ch][a] = true;
    } else if (kind == 0x8u || kind == 0x9u) {
      held_[ch][a] = false;
      if (!st.pedal) {
        while (!open_[ch][a].empty()) End(ch, a);
      }
    } else if (kind == 0xBu) {
      ControlChange(ch, a, b);
    } else if (kind == 0xCu) {
      Add(ch, ControlKind::Program, a);
    } else if (kind == 0xEu) {
      const auto bend = static_cast<std::int32_t>(a | (b << 7)) - 8192;
      const std::int32_t cents = bend * static_cast<std::int32_t>(st.bendRangeCents) / 8192;
      const std::int32_t v = static_cast<std::int32_t>(kBendCentre) + (cents >= 0 ? cents + 2 : cents - 2) / 4;
      Add(ch, ControlKind::Bend, static_cast<std::uint32_t>(std::clamp<std::int32_t>(v, 0, kMaxBendValue)));
    } else {
      ++song_.ignored;  // aftertouch
    }
  }

  void ControlChange(std::uint8_t ch, std::uint32_t cc, std::uint32_t v) {
    ChannelState& st = state_[ch];
    switch (cc) {
      case 1: Add(ch, ControlKind::Modulation, v); break;
      case 7: Add(ch, ControlKind::Volume, v); break;
      case 11: Add(ch, ControlKind::Expression, v); break;
      case 74: Add(ch, ControlKind::Brightness, v); break;
      case 10: Once(&PartOf(ch).pan, v); break;
      case 91: Once(&PartOf(ch).reverb, v); break;
      case 64:
        st.pedal = v >= 64u;
        if (!st.pedal) ReleasePedal(ch);
        break;
      case 100: st.rpn = (st.rpn & 0x3F80u) | v; break;
      case 101: st.rpn = (st.rpn & 0x7Fu) | (v << 7); break;
      case 6:
        if (st.rpn == 0u) st.bendRangeCents = std::min(v, 48u) * 100u + st.bendRangeCents % 100u;
        break;
      case 38:
        if (st.rpn == 0u) st.bendRangeCents = st.bendRangeCents / 100u * 100u + std::min(v, 99u);
        break;
      case 111: song_.loopStart = tick_; break;  // the loop start of several game music tools
      case 0: case 32: case 98: case 99: case 120: case 121: case 123: break;  // banks, NRPN, resets
      default: ++song_.ignored; break;
    }
  }
  void Once(int* value, std::uint32_t v) {
    if (*value < 0) *value = static_cast<int>(v);
    else if (*value != static_cast<int>(v)) ++song_.ignored;
  }
  void Add(std::uint8_t ch, ControlKind kind, std::uint32_t v) {
    Control c;
    c.tick = tick_;
    c.kind = kind;
    c.value = static_cast<std::uint16_t>(v);
    PartOf(ch).controls.push_back(c);
  }
  void End(std::uint8_t ch, std::uint32_t key) {
    PartOf(ch).notes[open_[ch][key].back()].end = tick_;
    open_[ch][key].pop_back();
  }
  void ReleasePedal(std::uint8_t ch) {
    state_[ch].pedal = false;
    for (std::uint32_t key = 0; key < 128u; ++key) {
      while (!held_[ch][key] && !open_[ch][key].empty()) End(ch, key);
    }
  }

  Song& song_;
  std::uint32_t track_;
  std::uint32_t division_;
  std::uint32_t tick_ = 0;
  std::string name_;
  ChannelState state_[16];
  bool held_[16][128] = {};
  std::vector<std::size_t> open_[16][128];
};

snd_result ReadMidi(const std::uint8_t* data, std::size_t bytes, Song* song) {
  Reader r(data, bytes);
  const std::uint8_t* tag = r.Take(4);
  if (tag == nullptr || std::memcmp(tag, "MThd", 4) != 0) return SND_ERR_CORRUPT;
  const std::uint32_t headBytes = r.U32();
  const std::uint32_t format = r.U16();
  const std::uint32_t tracks = r.U16();
  const std::uint32_t division = r.U16();
  if (!r.ok() || headBytes < 6u) return SND_ERR_CORRUPT;
  r.Take(headBytes - 6u);
  if (!r.ok()) return SND_ERR_CORRUPT;
  if (format > 1u || (division & 0x8000u) != 0u) return SND_ERR_UNSUPPORTED;
  if (division == 0u) return SND_ERR_CORRUPT;
  std::uint32_t track = 0;
  while (track < tracks && r.left() >= 8u) {
    const std::uint8_t* t = r.Take(4);
    const std::uint32_t n = r.U32();
    const std::uint8_t* d = r.Take(n);
    if (!r.ok()) return SND_ERR_CORRUPT;
    if (std::memcmp(t, "MTrk", 4) != 0) continue;  // other chunks are allowed
    auto reader = std::make_unique<TrackReader>(song, track, division);
    if (!reader->Read(d, n)) return SND_ERR_CORRUPT;
    ++track;
  }
  return track == tracks ? SND_OK : SND_ERR_CORRUPT;
}

// ---------------------------------------------------------------------------
// Whole song
// ---------------------------------------------------------------------------
template <class T>
void SortByTick(std::vector<T>* v) {
  std::stable_sort(v->begin(), v->end(), [](const T& a, const T& b) { return a.tick < b.tick; });
}

// One part per channel, when there are too many track + channel pairs.
void MergeChannels(Song* song) {
  std::vector<RawPart> merged;
  for (RawPart& p : song->parts) {
    auto it = std::find_if(merged.begin(), merged.end(), [&](const RawPart& m) { return m.channel == p.channel; });
    if (it == merged.end()) {
      merged.push_back(std::move(p));
      continue;
    }
    it->notes.insert(it->notes.end(), p.notes.begin(), p.notes.end());
    it->controls.insert(it->controls.end(), p.controls.begin(), p.controls.end());
    if (it->volume < 0) it->volume = p.volume;
    if (it->pan < 0) it->pan = p.pan;
    if (it->reverb < 0) it->reverb = p.reverb;
  }
  song->parts = std::move(merged);
}

// Values set on or before the first note belong to the part, not to its event list.
void TakeStartValues(RawPart* p, Part* out) {
  SortByTick(&p->controls);
  std::uint32_t first = kMaxTick;
  for (const RawNote& n : p->notes) first = std::min(first, n.start);
  std::vector<Control> rest;
  int volume = -1, program = 0;
  for (const Control& c : p->controls) {
    if (c.tick <= first && c.kind == ControlKind::Volume) volume = c.value;
    else if (c.tick <= first && c.kind == ControlKind::Program) program = c.value;
    else rest.push_back(c);
  }
  p->controls = std::move(rest);
  out->volume = static_cast<std::uint8_t>(volume < 0 ? 100 : volume);
  out->program = static_cast<std::uint8_t>(program);
  out->pan = static_cast<std::uint8_t>(p->pan < 0 ? 64 : p->pan);
  out->reverb = static_cast<std::uint8_t>(p->reverb < 0 ? 40 : p->reverb);
  out->drums = p->channel == kDrumChannel;
}

// Track names are bytes of any encoding: keep whole UTF-8 characters, else ASCII only.
std::string CleanName(const std::string& raw) {
  std::string out;
  for (std::size_t i = 0; i < raw.size();) {
    const auto c = static_cast<unsigned char>(raw[i]);
    std::size_t n = c < 0x80u ? 1u : c >= 0xC2u && c < 0xE0u ? 2u : (c & 0xF0u) == 0xE0u ? 3u : (c & 0xF8u) == 0xF0u ? 4u : 0u;
    if (n == 0u || i + n > raw.size()) {
      ++i;
      continue;
    }
    bool whole = c >= 0x20u && c != 0x7Fu;
    for (std::size_t k = 1; k < n; ++k) whole = whole && (static_cast<unsigned char>(raw[i + k]) & 0xC0u) == 0x80u;
    if (!whole) {
      ++i;
      continue;
    }
    if (out.size() + n > SND_SCORE_NAME_BYTES - 1u) break;
    out.append(raw, i, n);
    i += n;
  }
  const std::size_t from = out.find_first_not_of(' ');
  if (from == std::string::npos) return {};
  return out.substr(from, out.find_last_not_of(' ') - from + 1u);
}

// Every part gets a name of its own: the game finds parts by name.
void NameParts(const std::vector<RawPart>& raw, std::vector<Part>* parts) {
  for (std::size_t i = 0; i < parts->size(); ++i) {
    Part& p = (*parts)[i];
    std::string base = CleanName(raw[i].name);
    if (base.empty()) base = p.drums ? "Drums" : "Part " + std::to_string(i + 1u);
    std::string name = base;
    const auto taken = [&] {
      return std::any_of(parts->begin(), parts->begin() + static_cast<std::ptrdiff_t>(i),
                         [&](const Part& q) { return name == q.name; });
    };
    for (std::uint32_t n = 2; taken(); ++n) {
      const std::string suffix = " " + std::to_string(n);
      std::size_t keep = std::min(base.size(), std::size_t{SND_SCORE_NAME_BYTES - 1u} - suffix.size());
      while (keep > 0u && keep < base.size() && (static_cast<unsigned char>(base[keep]) & 0xC0u) == 0x80u) --keep;
      name = base.substr(0, keep) + suffix;
    }
    std::memset(p.name, 0, sizeof p.name);
    std::memcpy(p.name, name.data(), name.size());
  }
}

std::uint32_t RoundTo(std::uint32_t tick, std::uint32_t step) noexcept { return (tick + step / 2u) / step * step; }

// The song on the time grid of a detail level, ready to be coded.
struct Reduced {
  snd_score score;
  std::vector<Note> notes;
  std::vector<Control> controls;
  std::vector<Tempo> tempos;
  std::vector<Signature> signatures;
};

void ReduceControls(const RawPart& raw, std::uint32_t grid, std::uint32_t end, std::vector<Control>* out) {
  constexpr auto kKinds = static_cast<std::size_t>(ControlKind::kCount);
  std::vector<Control> kept;
  std::int32_t current[kKinds];
  std::fill(std::begin(current), std::end(current), -1);
  current[static_cast<std::size_t>(ControlKind::Modulation)] = 0;
  current[static_cast<std::size_t>(ControlKind::Expression)] = 127;
  current[static_cast<std::size_t>(ControlKind::Brightness)] = 64;
  current[static_cast<std::size_t>(ControlKind::Bend)] = kBendCentre;
  for (std::size_t k = 0; k < kKinds; ++k) {
    const auto kind = static_cast<ControlKind>(k);
    std::vector<Control> line;
    for (const Control& c : raw.controls) {
      if (c.kind != kind) continue;
      Control e = c;
      e.tick = c.tick / grid * grid;  // never later than written: a program change comes before its note
      if (e.tick >= end) continue;
      if (!line.empty() && line.back().tick == e.tick) line.back() = e;
      else line.push_back(e);
    }
    for (const Control& e : line) {
      if (static_cast<std::int32_t>(e.value) == current[k]) continue;
      current[k] = e.value;
      kept.push_back(e);
    }
  }
  SortByTick(&kept);
  out->insert(out->end(), kept.begin(), kept.end());
}

snd_result Reduce(const Song& song, const std::vector<Part>& parts, const snd_score_build_desc& desc,
                  std::uint32_t detail, Reduced* out) {
  const std::uint32_t step = kStepTicks[detail];
  snd_score& s = out->score;
  s = snd_score();
  out->notes.clear();
  out->controls.clear();
  out->tempos.clear();
  out->signatures.clear();
  s.loops = desc.loop != 0u;
  s.acoustics = StoredAcoustics(desc.acoustics);

  for (const Tempo& t : song.tempos) {
    const std::uint32_t tick = RoundTo(t.tick, step);
    if (!out->tempos.empty() && out->tempos.back().tick == tick) out->tempos.back().usPerBeat = t.usPerBeat;
    else if (out->tempos.empty() || out->tempos.back().usPerBeat != t.usPerBeat) out->tempos.push_back({tick, t.usPerBeat});
  }
  for (const Signature& g : song.signatures) {
    Signature n = g;
    n.tick = RoundTo(g.tick, step);
    if (!out->signatures.empty()) {
      Signature& last = out->signatures.back();
      if (last.beats == n.beats && last.unit == n.unit) continue;
      if (last.tick == n.tick) {
        last = n;
        continue;
      }
    }
    out->signatures.push_back(n);
  }
  if (out->tempos.size() > kMaxTempos || out->signatures.size() > kMaxSignatures) return SND_ERR_LIMIT_REACHED;

  // The end of the song: the marker, else the last note rounded up to a bar.
  std::uint32_t lastEnd = 0;
  for (const RawPart& p : song.parts) {
    for (const RawNote& n : p.notes) lastEnd = std::max(lastEnd, n.end);
  }
  std::uint32_t end = song.loopEnd;
  if (end == 0u) {
    const Signature* g = &out->signatures.front();
    for (const Signature& c : out->signatures) {
      if (c.tick < lastEnd) g = &c;
    }
    const std::uint32_t bar = g->BarTicks();
    // A release a hair past the bar line does not make another bar.
    const std::uint32_t slack = std::min(bar / 16u, kBeatTicks / 8u);
    const std::uint32_t in = lastEnd - g->tick;
    end = g->tick + (in > slack ? (in - slack + bar - 1u) / bar : 1u) * bar;
  }
  std::uint32_t start = desc.loop != 0u ? song.loopStart : 0u;
  s.loopStart = RoundTo(start, step);
  s.loopEnd = RoundTo(end, step);
  if (s.loopEnd > kMaxTick || s.loopStart >= s.loopEnd || s.loopEnd - s.loopStart < kMinLoopTicks) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  while (out->tempos.size() > 1u && out->tempos.back().tick >= s.loopEnd) out->tempos.pop_back();
  while (out->signatures.size() > 1u && out->signatures.back().tick >= s.loopEnd) out->signatures.pop_back();

  s.partCount = static_cast<std::uint32_t>(parts.size());
  for (std::size_t i = 0; i < parts.size(); ++i) {
    Part p = parts[i];
    p.firstNote = static_cast<std::uint32_t>(out->notes.size());
    p.firstControl = static_cast<std::uint32_t>(out->controls.size());
    std::vector<Note> line;
    for (const RawNote& r : song.parts[i].notes) {
      Note n;
      n.tick = RoundTo(r.start, step);
      if (n.tick >= s.loopEnd) continue;
      // A drum hit has no length of its own; the shortest one costs least.
      n.length = p.drums ? step : std::max(step, RoundTo(r.end - r.start, step));
      n.key = r.key;
      n.velocity = StoredVelocity(r.velocity, detail);
      line.push_back(n);
    }
    std::stable_sort(line.begin(), line.end(),
                     [](const Note& a, const Note& b) { return a.tick != b.tick ? a.tick < b.tick : a.key < b.key; });
    // Two of one key on one step would only be louder: keep the stronger one.
    for (const Note& n : line) {
      if (out->notes.size() > p.firstNote && out->notes.back().tick == n.tick && out->notes.back().key == n.key) {
        Note& last = out->notes.back();
        last.velocity = std::max(last.velocity, n.velocity);
        last.length = std::max(last.length, n.length);
      } else {
        out->notes.push_back(n);
      }
    }
    ReduceControls(song.parts[i], kControlGrid[detail], s.loopEnd, &out->controls);
    p.noteCount = static_cast<std::uint32_t>(out->notes.size()) - p.firstNote;
    p.controlCount = static_cast<std::uint32_t>(out->controls.size()) - p.firstControl;
    s.parts[i] = p;
  }
  if (out->notes.empty()) return SND_ERR_NOT_FOUND;
  if (out->notes.size() > SND_SCORE_MAX_NOTES || out->controls.size() > SND_SCORE_MAX_CONTROLS) {
    return SND_ERR_LIMIT_REACHED;
  }
  s.noteCount = static_cast<std::uint32_t>(out->notes.size());
  s.controlCount = static_cast<std::uint32_t>(out->controls.size());
  s.tempoCount = static_cast<std::uint32_t>(out->tempos.size());
  s.signatureCount = static_cast<std::uint32_t>(out->signatures.size());
  s.notes = out->notes.data();
  s.controls = out->controls.data();
  s.tempos = out->tempos.data();
  s.signatures = out->signatures.data();
  s.magic = kScoreMagic;
  return SND_OK;
}

snd_result Build(const snd_score_build_desc& desc, void* out, std::size_t capacity, std::size_t* outBytes,
                 snd_score_build_report* report) {
  Song song;
  if (const snd_result r = ReadMidi(static_cast<const std::uint8_t*>(desc.midi), desc.midi_bytes, &song); r != SND_OK) {
    return r;
  }
  report->ignored_events = song.ignored;
  // Tracks of controllers only (tempo tracks, conductors) are no parts.
  const auto silent = [](const RawPart& p) { return p.notes.empty(); };
  if (static_cast<std::size_t>(std::count_if(song.parts.begin(), song.parts.end(), std::not_fn(silent))) >
      SND_SCORE_MAX_PARTS) {
    MergeChannels(&song);
  }
  song.parts.erase(std::remove_if(song.parts.begin(), song.parts.end(), silent), song.parts.end());
  if (song.parts.empty()) return SND_ERR_NOT_FOUND;
  std::stable_sort(song.parts.begin(), song.parts.end(),
                   [](const RawPart& a, const RawPart& b) { return a.track < b.track; });
  SortByTick(&song.tempos);
  SortByTick(&song.signatures);
  if (song.tempos.empty() || song.tempos.front().tick != 0u) song.tempos.insert(song.tempos.begin(), Tempo{});
  if (song.signatures.empty() || song.signatures.front().tick != 0u) {
    song.signatures.insert(song.signatures.begin(), Signature{});
  }

  std::vector<Part> parts(song.parts.size());
  for (std::size_t i = 0; i < parts.size(); ++i) {
    TakeStartValues(&song.parts[i], &parts[i]);
    parts[i].initial = desc.initial_parts == 0u || ((desc.initial_parts >> i) & 1u) != 0u;
  }
  NameParts(song.parts, &parts);

  auto predictor = std::make_unique<Predictor>();
  auto reduced = std::make_unique<Reduced>();
  std::vector<std::uint8_t> data(SND_SCORE_MAX_BYTES);
  for (std::uint32_t detail = desc.detail;; ++detail) {
    if (const snd_result r = Reduce(song, parts, desc, detail, reduced.get()); r != SND_OK) return r;
    const std::size_t bytes = EncodeScore(reduced->score, detail, predictor.get(), data.data(), data.size());
    if (bytes == 0u) return SND_ERR_INVALID_ARGUMENT;
    report->bytes = static_cast<std::uint32_t>(bytes);
    report->detail = detail;
    report->parts = reduced->score.partCount;
    report->notes = reduced->score.noteCount;
    report->controls = reduced->score.controlCount;
    if (bytes <= SND_SCORE_MAX_BYTES) {
      if (bytes > capacity) return SND_ERR_OUT_OF_BUDGET;
      std::memcpy(out, data.data(), bytes);
      *outBytes = bytes;
      return SND_OK;
    }
    if (desc.auto_reduce == 0u || detail == SND_SCORE_MAX_DETAIL) return SND_ERR_LIMIT_REACHED;
  }
}

}  // namespace

}  // namespace snd::music::score

extern "C" {

void SND_CALL snd_score_build_desc_init(snd_score_build_desc* desc) {
  if (desc == nullptr) return;
  *desc = snd_score_build_desc{};
  desc->auto_reduce = 1;
  desc->loop = 1;
  snd_score_room_preset(SND_SCORE_ROOM_HALL, &desc->acoustics);
}

snd_result SND_CALL snd_score_build_from_midi(const snd_score_build_desc* desc, void* out, size_t capacity,
                                              size_t* out_bytes, snd_score_build_report* report) {
  snd_score_build_report local{};
  snd_result r = SND_ERR_INVALID_ARGUMENT;
  if (desc != nullptr && out != nullptr && out_bytes != nullptr && desc->midi != nullptr &&
      desc->midi_bytes <= SND_SCORE_MAX_MIDI_BYTES && desc->detail <= SND_SCORE_MAX_DETAIL &&
      desc->auto_reduce <= 1u && desc->loop <= 1u && snd::music::score::ValidAcoustics(desc->acoustics)) {
    r = snd::music::score::Build(*desc, out, capacity, out_bytes, &local);
  }
  if (report != nullptr) *report = local;
  return r;
}

}  // extern "C"
