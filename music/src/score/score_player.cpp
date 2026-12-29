// Domain: score music. The player: time line, parts coming and going, mix (score.h).
//
// Everything is counted in ELAPSED ticks: the song's ticks with its loops unrolled. The render
// thread works in chunks of kChunk frames; per chunk it takes commands from the ring, applies
// the changes whose grid point falls into the chunk, starts the notes of the chunk at their
// sample, renders the voices into one stereo pair per part and mixes the parts into the room.
#include <atomic>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

#include "score_model.hpp"
#include "score_patches.hpp"
#include "score_room.hpp"
#include "score_voice.hpp"

namespace snd::music::score {

namespace {

constexpr std::uint32_t kPlayerMagic = 0x50435353u;  // "SSCP"
constexpr std::size_t kAlign = 64;
constexpr std::uint32_t kRing = 64;       // a power of two
constexpr std::uint32_t kSpareVoices = 16;  // stolen voices fade in these
constexpr float kMasterGain = 0.55f;
constexpr float kCeiling = 0.89f;
constexpr double kNever = std::numeric_limits<double>::infinity();
constexpr float kPi = 3.14159265f;
constexpr double kChaseTicks = kBeatTicks / 4.0;  // what a held note must still have to be taken up

enum class CommandKind : std::uint8_t { Add, Remove, Gain, Acoustics };

struct Command {
  CommandKind kind = CommandKind::Gain;
  std::uint32_t slot = 0;
  std::uint32_t generation = 0;
  snd_score_timing timing = SND_SCORE_NOW;
  std::uint32_t count = 1;
  float gain = 1.0f;
  float fadeBeats = 0.0f;
  const snd_score* score = nullptr;
  std::uint32_t part = 0;
  snd_score_acoustics acoustics{};
};

struct PendingChange {
  Command command;
  double at = 0.0;
};

struct BodyFilter {
  float dry = 1.0f;
  float a1[3] = {}, a2[3] = {}, g[3] = {}, level[3] = {};
  float state[2][3][2] = {};
  bool on = false;

  void Set(const Body& b, float fs) noexcept {
    dry = b.dry;
    on = false;
    for (int k = 0; k < 3; ++k) {
      level[k] = b.freq[k] > 0.0f ? b.gain[k] : 0.0f;
      on = on || level[k] > 0.0f;
      const float f = b.freq[k] > 20.0f ? b.freq[k] : 20.0f;
      g[k] = std::tan(kPi * (f < 0.4f * fs ? f : 0.4f * fs) / fs);
      const float damp = 1.0f / b.q[k];
      a1[k] = 1.0f / (1.0f + g[k] * (g[k] + damp));
      a2[k] = g[k] * a1[k];
      level[k] *= damp;
    }
  }
  void Clear() noexcept { std::memset(state, 0, sizeof state); }
  void Run(float* x, int channel) noexcept {
    if (!on) return;
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      float y = dry * x[i];
      for (int k = 0; k < 3; ++k) {
        float* z = state[channel][k];
        const float v3 = x[i] - z[1];
        const float v1 = a1[k] * z[0] + a2[k] * v3;
        const float v2 = z[1] + g[k] * v1;
        z[0] = 2.0f * v1 - z[0] + 1.0e-20f;
        z[1] = 2.0f * v2 - z[1];
        y += level[k] * v1;
      }
      x[i] = y;
    }
  }
};

struct Slot {
  // Written by the control thread when it takes a free slot (Pending), then by the render thread.
  std::atomic<std::uint32_t> state{SND_SCORE_SLOT_NONE};
  // Render thread.
  std::uint32_t generation = 0;
  bool live = false;
  const snd_score* score = nullptr;
  const Part* part = nullptr;
  const Patch* patch = nullptr;  // nullptr: drums
  std::uint32_t note = 0, control = 0;
  double noteBase = 0.0, controlBase = 0.0;  // elapsed tick of song tick 0 in this pass of the loop
  double stopAt = kNever;
  bool leaving = false;
  bool muted = false;
  float gain = 0.0f, gainTarget = 0.0f, gainStep = 0.0f;
  std::uint32_t rampChunks = 0;
  std::uint32_t tailChunks = 0;
  float level = 0.0f;  // of the last chunk: gain x volume x expression
  std::uint32_t volume = 100, expression = 127;
  PartControls controls;
  BodyFilter body;
  EarlyReflections early;
  float panL = 1.0f, panR = 1.0f, send = 0.0f, reflect = 0.0f, distance = 4.0f;
};

// What the control thread remembers of a slot.
struct SlotNote {
  std::uint32_t generation = 0;
  snd_id name = 0;
  bool removed = true;
};

struct Layout {
  std::size_t slots, voices, strings, early, late, total;
  std::uint32_t voiceCount, slotCount, stringFrames, earlyFrames;
};

std::uint32_t StringFrames(float fs) noexcept {
  std::uint32_t n = Players::kLineFrames;  // the same memory holds the waves of a played note
  while (static_cast<float>(n) < fs / kLowestHz + 8.0f) n <<= 1;
  return n;
}

}  // namespace

}  // namespace snd::music::score

using namespace snd::music::score;

static_assert(std::atomic<std::uint32_t>::is_always_lock_free && std::atomic<std::uint64_t>::is_always_lock_free &&
                  std::atomic<double>::is_always_lock_free,
              "the score player must not lock");

struct snd_score_player {
  std::uint32_t magic = 0;
  float fs = 48000.0f;
  std::uint32_t maxVoices = 0, voiceCount = 0, slotCount = 0, stringFrames = 0;
  const snd_score* song = nullptr;
  Slot* slots = nullptr;
  Voice* voices = nullptr;
  float* strings = nullptr;

  // Control thread.
  SlotNote notes[SND_SCORE_MAX_SLOTS];
  alignas(64) std::atomic<std::uint32_t> head{0};
  std::atomic<std::uint64_t> refused{0};
  std::atomic<float> tempoScale{1.0f};
  alignas(64) std::atomic<std::uint32_t> tail{0};
  Command ring[kRing];

  // Render thread.
  PendingChange pending[kRing];
  std::uint32_t pendingCount = 0;
  double elapsed = 0.0;
  std::uint64_t noteOrder = 0;
  snd_score_acoustics room{};
  snd_score_acoustics nextRoom{};
  bool roomChanges = false;
  float wet = 1.0f;
  LateReverb late;
  float limiter = 1.0f, heldWanted = 1.0f;
  float held[2][kChunk] = {};  // the chunk the limiter looks ahead by
  float dcIn[2] = {}, dcOut[2] = {};
  float mixL[kChunk] = {}, mixR[kChunk] = {};
  std::uint32_t quietChunks = 0;
  float outL[kChunk] = {}, outR[kChunk] = {};
  std::uint32_t outAt = kChunk;
  float busL[SND_SCORE_MAX_SLOTS][kChunk] = {}, busR[SND_SCORE_MAX_SLOTS][kChunk] = {};

  // Published.
  alignas(64) std::atomic<double> position{0.0};
  std::atomic<std::uint32_t> activeVoices{0}, playingParts{0}, finished{0};
  std::atomic<std::uint64_t> started{0}, stolen{0};
};

namespace {

bool IsPlayer(const snd_score_player* p) noexcept { return p != nullptr && p->magic == kPlayerMagic; }

float Square(std::uint32_t midi) noexcept {
  const float v = static_cast<float>(midi) / 127.0f;
  return v * v;
}

// ---------------------------------------------------------------------------
// Voices
// ---------------------------------------------------------------------------
void KillVoices(snd_score_player* p, std::uint32_t slot) noexcept {
  for (std::uint32_t i = 0; i < p->voiceCount; ++i) {
    if (p->voices[i].active() && p->voices[i].slot == slot) p->voices[i].Kill();
  }
}

// A free voice; past the limit the least audible one goes, released ones first.
std::uint32_t TakeVoice(snd_score_player* p) noexcept {
  std::uint32_t sounding = 0, free = p->voiceCount, victim = p->voiceCount, fading = p->voiceCount;
  float least = 0.0f;
  for (std::uint32_t i = 0; i < p->voiceCount; ++i) {
    const Voice& v = p->voices[i];
    if (!v.active()) {
      if (free == p->voiceCount) free = i;
      continue;
    }
    if (v.killed()) {
      fading = i;
      continue;
    }
    ++sounding;
    const float worth = v.level() * (v.released() ? 0.25f : 1.0f);
    if (victim == p->voiceCount || worth < least) {
      victim = i;
      least = worth;
    }
  }
  if (sounding >= p->maxVoices && victim != p->voiceCount) {
    p->voices[victim].Kill();
    p->stolen.fetch_add(1u, std::memory_order_relaxed);
  }
  if (free != p->voiceCount) return free;
  return fading != p->voiceCount ? fading : victim;
}

// Song seconds of `ticks` at the tempo of now.
float Seconds(const snd_score_player& p, double ticks) noexcept {
  const double us = UsPerBeatAt(*p.song, SongTick(*p.song, p.elapsed));
  return static_cast<float>(ticks / kBeatTicks * us * 1.0e-6 / static_cast<double>(p.tempoScale.load(std::memory_order_relaxed)));
}

// A bowed or blown line goes on without a new attack: looks for the note of the part that ends
// where this one begins and lets it hand over. Among several (a chord) there is no slide.
void FindLegato(snd_score_player* p, std::uint32_t slot, double start, NoteStart* n) noexcept {
  constexpr double kGap = kBeatTicks / 7.0;
  Voice* nearest = nullptr;
  std::uint32_t ending = 0;
  for (std::uint32_t i = 0; i < p->voiceCount; ++i) {
    Voice& v = p->voices[i];
    if (!v.active() || v.killed() || v.slot != slot || !v.played() || v.endTick < start - kGap || v.endTick > start + kGap) continue;
    ++ending;
    const auto far = [&](const Voice& x) noexcept { return x.key() > n->key ? x.key() - n->key : n->key - x.key(); };
    if (nearest == nullptr || far(v) < far(*nearest)) nearest = &v;
  }
  if (nearest == nullptr || nearest->key() == n->key) return;  // the same key is a new stroke
  const float cents = 100.0f * (static_cast<float>(nearest->key()) - static_cast<float>(n->key));
  if (std::fabs(cents) > 1200.0f) return;
  n->legato = true;
  n->glideCents = ending == 1u && std::fabs(cents) <= 500.0f ? 0.6f * cents : 0.0f;
  nearest->HandOver();
}

void StartNote(snd_score_player* p, std::uint32_t slotIndex, const Note& n, std::uint32_t offset, double begin, double end) noexcept {
  Slot& s = p->slots[slotIndex];
  const bool drums = s.patch == nullptr;
  const std::uint32_t choke = drums ? DrumFor(n.key).choke : 0u;
  if (choke != 0u) {
    for (std::uint32_t i = 0; i < p->voiceCount; ++i) {
      Voice& v = p->voices[i];
      if (v.active() && v.slot == slotIndex && v.choke == choke) v.Kill();
    }
  }
  const std::uint32_t at = TakeVoice(p);
  if (at >= p->voiceCount) return;
  Voice& v = p->voices[at];
  v.slot = slotIndex;
  v.choke = choke;
  v.order = p->noteOrder++;
  v.endTick = drums ? kNever : end;
  NoteStart start;
  start.patch = s.patch;
  start.key = n.key;
  start.velocity = static_cast<float>(n.velocity) / 127.0f;
  start.offset = offset;
  start.seed = static_cast<std::uint32_t>(v.order) + 1u;
  start.sampleRate = p->fs;
  start.seconds = Seconds(*p, end - begin);
  if (!drums && s.patch->engine == Engine::Played) FindLegato(p, slotIndex, begin, &start);
  v.Start(start, p->strings + std::size_t{at} * p->stringFrames, p->stringFrames);
  p->started.fetch_add(1u, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Parts
// ---------------------------------------------------------------------------
void PlaceSlot(snd_score_player* p, Slot* s) noexcept {
  const float pan = (static_cast<float>(s->part->pan) - 64.0f) / 63.0f;
  s->early.Place(p->room, pan, s->distance, p->fs);
  const float amount = static_cast<float>(s->part->reverb) / 40.0f * (s->patch != nullptr ? s->patch->reverb : 0.55f);
  s->send = amount * p->room.late_gain * ReverberantRatio(p->room, s->distance);
  s->reflect = (amount < 1.0f ? amount : 1.0f) * p->room.early_gain;
  const float a = (pan < -1.0f ? -1.0f : pan) * 0.25f * kPi * 0.9f + 0.25f * kPi;
  s->panL = std::cos(a) * 1.4142f;
  s->panR = std::sin(a) * 1.4142f;
}

void SetProgram(snd_score_player* p, Slot* s, std::uint32_t program) noexcept {
  static constexpr Body kNone = {1.0f, {0.0f, 0.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}};
  s->patch = s->part->drums ? nullptr : &PatchFor(program);
  s->distance = s->patch != nullptr ? s->patch->distance : kDrumDistance;
  s->body.Set(s->patch != nullptr ? s->patch->body : kNone, p->fs);
  PlaceSlot(p, s);
}

void ApplyControl(snd_score_player* p, Slot* s, const Control& c) noexcept {
  switch (c.kind) {
    case ControlKind::Modulation: s->controls.modulation = static_cast<float>(c.value) / 127.0f; break;
    case ControlKind::Volume: s->volume = c.value; break;
    case ControlKind::Expression:
      s->expression = c.value;
      s->controls.effort = static_cast<float>(c.value) / 127.0f;
      break;
    case ControlKind::Brightness: s->controls.brightOctaves = (static_cast<float>(c.value) - 64.0f) / 24.0f; break;
    case ControlKind::Bend:
      s->controls.bendCents = 4.0f * (static_cast<float>(c.value) - static_cast<float>(kBendCentre));
      break;
    case ControlKind::Program: SetProgram(p, s, c.value); break;
    case ControlKind::kCount: break;
  }
}

template <class T>
std::uint32_t FirstAt(const T* events, std::uint32_t count, double tick) noexcept {
  std::uint32_t lo = 0, hi = count;
  while (lo < hi) {
    const std::uint32_t mid = (lo + hi) / 2u;
    if (static_cast<double>(events[mid].tick) < tick) lo = mid + 1u;
    else hi = mid;
  }
  return lo;
}

// The controllers as they stand just before song tick `tick`.
void ChaseControls(snd_score_player* p, Slot* s, double tick) noexcept {
  s->controls = PartControls();
  s->volume = s->part->volume;
  s->expression = 127;
  s->controls.effort = 1.0f;
  std::uint32_t program = s->part->program;
  const Control* c = s->score->controls + s->part->firstControl;
  s->control = FirstAt(c, s->part->controlCount, tick);
  for (std::uint32_t i = 0; i < s->control; ++i) {
    if (c[i].kind == ControlKind::Program) program = c[i].value;
    else ApplyControl(p, s, c[i]);
  }
  const Patch* now = s->part->drums ? nullptr : &PatchFor(program);
  if (now != s->patch) SetProgram(p, s, program);
}

bool Sustains(const Patch& p) noexcept {
  if (p.engine == Engine::Played) return true;
  return p.engine == Engine::Analog ? p.sustain > 0.0f : p.engine == Engine::Fm ? p.sustain > 0.0f
                                                       : p.engine == Engine::Modal && p.ring <= 0.0f;
}

// Takes up the notes that already sound at `elapsed`.
void ChaseNotes(snd_score_player* p, std::uint32_t slotIndex, double elapsed) noexcept {
  Slot& s = p->slots[slotIndex];
  if (s.patch == nullptr || !Sustains(*s.patch)) return;
  const double song = SongTick(*s.score, elapsed);
  const Note* n = s.score->notes + s.part->firstNote;
  const std::uint32_t before = FirstAt(n, s.part->noteCount, song);
  for (std::uint32_t i = 0; i < before; ++i) {
    const double end = static_cast<double>(n[i].tick) + n[i].length;
    if (end >= song + kChaseTicks) StartNote(p, slotIndex, n[i], 0, elapsed, elapsed + (end - song));
  }
}

void Ramp(snd_score_player* p, Slot* s, float target, float beats, double ticksPerChunk) noexcept {
  double chunks = static_cast<double>(beats) * kBeatTicks / ticksPerChunk;
  const double least = 0.01 * static_cast<double>(p->fs) / kChunk;  // 10 ms: no click
  if (chunks < least) chunks = least;
  s->gainTarget = target;
  s->rampChunks = static_cast<std::uint32_t>(chunks < 1.0e7 ? chunks : 1.0e7);
  s->gainStep = (target - s->gain) / static_cast<float>(s->rampChunks);
}

void StartPart(snd_score_player* p, const Command& c, double at, double ticksPerChunk) noexcept {
  Slot& s = p->slots[c.slot];
  s.generation = c.generation;
  s.live = true;
  s.score = c.score;
  s.part = &c.score->parts[c.part];
  s.stopAt = kNever;
  s.leaving = false;
  s.muted = false;
  s.level = 0.0f;
  s.early.Clear();
  s.body.Clear();
  s.tailChunks = 0;
  SetProgram(p, &s, s.part->program);
  const double song = SongTick(*c.score, at);
  ChaseControls(p, &s, song);
  s.note = FirstAt(c.score->notes + s.part->firstNote, s.part->noteCount, song);
  s.noteBase = s.controlBase = at - song;
  if (c.fadeBeats > 0.0f) {
    s.gain = 0.0f;
    Ramp(p, &s, c.gain, c.fadeBeats, ticksPerChunk);
  } else {
    s.gain = s.gainTarget = c.gain;
    s.rampChunks = 0;
  }
  s.state.store(SND_SCORE_SLOT_PLAYING, std::memory_order_release);
  if (at > 0.0) ChaseNotes(p, c.slot, at);
}

void FreeSlot(Slot* s) noexcept {
  s->live = false;
  s->score = nullptr;
  s->part = nullptr;
  s->state.store(SND_SCORE_SLOT_NONE, std::memory_order_release);
}

PendingChange* WaitingAdd(snd_score_player* p, const Command& c) noexcept {
  for (std::uint32_t i = 0; i < p->pendingCount; ++i) {
    PendingChange& q = p->pending[i];
    if (q.command.kind == CommandKind::Add && q.command.slot == c.slot && q.command.generation == c.generation) return &q;
  }
  return nullptr;
}

void DropPending(snd_score_player* p, std::uint32_t index) noexcept {
  for (std::uint32_t i = index + 1u; i < p->pendingCount; ++i) p->pending[i - 1u] = p->pending[i];
  --p->pendingCount;
}

// Applies a change whose moment has come. False: it dropped another pending change.
bool Apply(snd_score_player* p, const Command& c, double at, double ticksPerChunk) noexcept {
  if (c.kind == CommandKind::Add) {
    StartPart(p, c, at, ticksPerChunk);
    return true;
  }
  Slot& s = p->slots[c.slot];
  if (!s.live || s.generation != c.generation) {
    PendingChange* add = WaitingAdd(p, c);  // the part has not even started
    if (add == nullptr) return true;
    if (c.kind == CommandKind::Gain) {
      add->command.gain = c.gain;
      return true;
    }
    DropPending(p, static_cast<std::uint32_t>(add - p->pending));
    FreeSlot(&s);
    return false;
  }
  if (c.kind == CommandKind::Gain) {
    if (s.muted && c.gain > 0.0f) {
      s.muted = false;
      ChaseNotes(p, c.slot, at);
    }
    Ramp(p, &s, c.gain, c.fadeBeats, ticksPerChunk);
    return true;
  }
  s.leaving = true;
  s.state.store(SND_SCORE_SLOT_LEAVING, std::memory_order_release);
  if (c.fadeBeats > 0.0f) {
    Ramp(p, &s, 0.0f, c.fadeBeats, ticksPerChunk);
  } else {
    s.stopAt = at;
    for (std::uint32_t i = 0; i < p->voiceCount; ++i) {
      Voice& v = p->voices[i];
      if (v.active() && v.slot == c.slot) v.Release();
    }
  }
  return true;
}

void TakeCommands(snd_score_player* p) noexcept {
  std::uint32_t tail = p->tail.load(std::memory_order_relaxed);
  const std::uint32_t head = p->head.load(std::memory_order_acquire);
  while (tail != head && p->pendingCount < kRing) {
    const Command& c = p->ring[tail & (kRing - 1u)];
    if (c.kind == CommandKind::Acoustics) {
      p->nextRoom = c.acoustics;
      p->roomChanges = true;
    } else {
      PendingChange& q = p->pending[p->pendingCount++];
      q.command = c;
      q.at = NextGrid(*p->song, p->elapsed, c.timing, c.count);
    }
    ++tail;
  }
  p->tail.store(tail, std::memory_order_release);
}

// Controllers and notes of one part in [from, to).
void PlayEvents(snd_score_player* p, std::uint32_t index, double from, double to, double ticksPerFrame) noexcept {
  Slot& s = p->slots[index];
  const snd_score& score = *s.score;
  const Part& part = *s.part;
  const double end = to < s.stopAt ? to : s.stopAt;
  const double pass = static_cast<double>(score.loopEnd) - score.loopStart;

  const Control* controls = score.controls + part.firstControl;
  for (;;) {
    if (s.control < part.controlCount) {
      if (s.controlBase + controls[s.control].tick >= end) break;
      ApplyControl(p, &s, controls[s.control++]);
      continue;
    }
    if (!score.loops || part.controlCount == 0u || s.controlBase + pass + score.loopStart >= end) break;
    s.controlBase += pass;
    ChaseControls(p, &s, score.loopStart);
  }

  const Note* notes = score.notes + part.firstNote;
  for (;;) {
    if (s.note < part.noteCount) {
      const Note& n = notes[s.note];
      const double at = s.noteBase + n.tick;
      if (at >= end) break;
      ++s.note;
      if (s.muted) continue;
      const double frame = at > from ? (at - from) / ticksPerFrame : 0.0;
      const auto offset = static_cast<std::uint32_t>(frame < kChunk - 1u ? frame : kChunk - 1u);
      StartNote(p, index, n, offset, at, at + n.length);
      continue;
    }
    if (!score.loops || s.noteBase + pass + score.loopStart >= end) break;
    s.noteBase += pass;
    s.note = FirstAt(notes, part.noteCount, score.loopStart);
  }
}

// ---------------------------------------------------------------------------
// One chunk
// ---------------------------------------------------------------------------
void MixSlot(snd_score_player* p, std::uint32_t index, bool sounding, float* outL, float* outR, float* sendL,
             float* sendR) noexcept {
  Slot& s = p->slots[index];
  float* l = p->busL[index];
  float* r = p->busR[index];
  if (s.rampChunks > 0u) {
    s.gain += s.gainStep;
    if (--s.rampChunks == 0u) s.gain = s.gainTarget;
  }
  const float to = s.gain * Square(s.volume) * Square(s.expression);
  if (sounding) {
    s.body.Run(l, 0);
    s.body.Run(r, 1);
    float g = s.level;
    const float step = (to - g) / static_cast<float>(kChunk);
    float mono[kChunk];
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      g += step;
      l[i] *= g;
      r[i] *= g;
      mono[i] = 0.5f * (l[i] + r[i]);
      const float pl = l[i] * s.panL, pr = r[i] * s.panR;
      outL[i] += pl;
      outR[i] += pr;
      sendL[i] += s.send * pl;
      sendR[i] += s.send * pr;
    }
    if (p->room.early_gain > 0.0f) s.early.Render(mono, s.reflect * p->wet, s.reflect * p->wet, outL, outR);
    s.tailChunks = EarlyReflections::LineFrames(p->fs) / kChunk;
  } else if (s.tailChunks > 0u) {
    const float silence[kChunk] = {};
    if (p->room.early_gain > 0.0f) s.early.Render(silence, s.reflect * p->wet, s.reflect * p->wet, outL, outR);
    --s.tailChunks;
  }
  s.level = to;
  if (s.rampChunks == 0u && s.gain <= 0.0f && s.gainTarget <= 0.0f && !s.muted) {
    KillVoices(p, index);
    s.muted = true;
  }
  if (s.leaving && !sounding && s.tailChunks == 0u && (s.muted || p->elapsed >= s.stopAt)) FreeSlot(&s);
}

// The wet part steps aside while the room is rebuilt.
void UpdateRoom(snd_score_player* p) noexcept {
  const float step = static_cast<float>(kChunk) / (0.05f * p->fs);
  if (!p->roomChanges) {
    p->wet = p->wet + step < 1.0f ? p->wet + step : 1.0f;
    return;
  }
  p->wet -= step;
  if (p->wet > 0.0f) return;
  p->wet = 0.0f;
  p->roomChanges = false;
  p->room = p->nextRoom;
  p->late.Configure(p->room);
  p->late.Clear();
  for (std::uint32_t i = 0; i < p->slotCount; ++i) {
    if (!p->slots[i].live) continue;
    PlaceSlot(p, &p->slots[i]);
    p->slots[i].early.Clear();
  }
}

// Removes what lies below hearing and keeps the peaks under the ceiling. The output runs one
// chunk behind the mix, so the gain is already down when a peak arrives.
void Master(snd_score_player* p) noexcept {
  float peak = 0.0f;
  float next[2][kChunk];
  const float block = 1.0f - 2.0f * kPi * 12.0f / p->fs;
  for (std::uint32_t c = 0; c < 2u; ++c) {
    const float* mix = c == 0u ? p->mixL : p->mixR;
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      const float x = mix[i] * kMasterGain;
      const float y = x - p->dcIn[c] + block * p->dcOut[c] + 1.0e-20f;
      p->dcIn[c] = x;
      p->dcOut[c] = y;
      next[c][i] = y;
      const float a = std::fabs(y);
      peak = a > peak ? a : peak;
    }
  }
  const float wanted = peak > kCeiling ? kCeiling / peak : 1.0f;
  const float before = p->limiter;
  float after = before + (1.0f - before) * (1.0f - std::exp(-static_cast<float>(kChunk) / (0.2f * p->fs)));
  if (p->heldWanted < after) after = p->heldWanted;
  if (wanted < after) after = wanted;
  float g = before;
  const float step = (after - before) / static_cast<float>(kChunk);
  for (std::uint32_t i = 0; i < kChunk; ++i) {
    g += step;
    p->outL[i] = p->held[0][i] * g;
    p->outR[i] = p->held[1][i] * g;
  }
  std::memcpy(p->held, next, sizeof next);
  p->heldWanted = wanted;
  p->limiter = after;
  p->quietChunks = peak < 3.0e-5f ? p->quietChunks + 1u : 0u;
}

void RenderChunk(snd_score_player* p) noexcept {
  TakeCommands(p);
  const snd_score& song = *p->song;
  const double from = p->elapsed;
  const double ticksPerFrame = kBeatTicks * 1.0e6 / UsPerBeatAt(song, SongTick(song, from)) / static_cast<double>(p->fs) *
                               static_cast<double>(p->tempoScale.load(std::memory_order_relaxed));
  const double ticksPerChunk = ticksPerFrame * kChunk;
  const double to = from + ticksPerChunk;
  for (std::uint32_t i = 0; i < p->pendingCount;) {
    if (p->pending[i].at >= to) {
      ++i;
      continue;
    }
    const PendingChange q = p->pending[i];
    DropPending(p, i);
    if (!Apply(p, q.command, q.at, ticksPerChunk)) i = 0;
  }

  for (std::uint32_t i = 0; i < p->slotCount; ++i) {
    if (p->slots[i].live) PlayEvents(p, i, from, to, ticksPerFrame);
  }
  bool sounding[SND_SCORE_MAX_SLOTS] = {};
  std::uint32_t active = 0;
  for (std::uint32_t i = 0; i < p->voiceCount; ++i) {
    Voice& v = p->voices[i];
    if (!v.active()) continue;
    if (v.endTick < to) v.Release();
    if (!sounding[v.slot]) {
      std::memset(p->busL[v.slot], 0, sizeof p->busL[v.slot]);
      std::memset(p->busR[v.slot], 0, sizeof p->busR[v.slot]);
      sounding[v.slot] = true;
    }
    v.Render(p->slots[v.slot].controls, p->busL[v.slot], p->busR[v.slot]);
    ++active;
  }

  UpdateRoom(p);
  std::memset(p->mixL, 0, sizeof p->mixL);
  std::memset(p->mixR, 0, sizeof p->mixR);
  float sendL[kChunk] = {}, sendR[kChunk] = {};
  std::uint32_t playing = 0;
  for (std::uint32_t i = 0; i < p->slotCount; ++i) {
    if (!p->slots[i].live) continue;
    ++playing;
    MixSlot(p, i, sounding[i], p->mixL, p->mixR, sendL, sendR);
  }
  if (p->room.late_gain > 0.0f) p->late.Render(sendL, sendR, p->wet, p->wet, p->mixL, p->mixR);
  Master(p);

  p->elapsed = to;
  p->position.store(to, std::memory_order_relaxed);
  p->activeVoices.store(active, std::memory_order_relaxed);
  p->playingParts.store(playing, std::memory_order_relaxed);
  const bool over = !song.loops && to >= static_cast<double>(song.loopEnd) && active == 0u &&
                    static_cast<float>(p->quietChunks * kChunk) > 0.1f * p->fs;
  p->finished.store(over ? 1u : 0u, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
// Control thread
// ---------------------------------------------------------------------------
constexpr std::uint32_t kIndexBits = 6;
constexpr std::uint32_t kGenerationMask = (1u << (32u - kIndexBits)) - 1u;

bool Send(snd_score_player* p, const Command& c) noexcept {
  const std::uint32_t head = p->head.load(std::memory_order_relaxed);
  if (head - p->tail.load(std::memory_order_acquire) >= kRing) {
    p->refused.fetch_add(1u, std::memory_order_relaxed);
    return false;
  }
  p->ring[head & (kRing - 1u)] = c;
  p->head.store(head + 1u, std::memory_order_release);
  return true;
}

bool Decode(const snd_score_player* p, snd_score_slot handle, std::uint32_t* index) noexcept {
  const std::uint32_t i = handle & ((1u << kIndexBits) - 1u);
  if (handle == 0u || i >= p->slotCount || p->notes[i].generation != handle >> kIndexBits) return false;
  *index = i;
  return true;
}

bool ValidChange(snd_score_timing timing, float fade) noexcept {
  return timing <= SND_SCORE_LOOP && fade >= 0.0f && fade <= 100000.0f;
}
bool ValidGain(float gain) noexcept { return gain >= 0.0f && gain <= 8.0f; }

bool LayoutFor(const snd_score_player_desc* d, Layout* l) noexcept {
  if (d == nullptr || d->sample_rate < SND_SCORE_MIN_SAMPLE_RATE || d->sample_rate > SND_SCORE_MAX_SAMPLE_RATE ||
      d->max_voices > SND_SCORE_MAX_VOICES || d->max_slots > SND_SCORE_MAX_SLOTS) {
    return false;
  }
  const auto fs = static_cast<float>(d->sample_rate);
  const auto align = [](std::size_t n) noexcept { return (n + (kAlign - 1u)) & ~(kAlign - 1u); };
  l->voiceCount = (d->max_voices == 0u ? 64u : d->max_voices) + kSpareVoices;
  l->slotCount = d->max_slots == 0u ? 16u : d->max_slots;
  l->stringFrames = StringFrames(fs);
  l->earlyFrames = EarlyReflections::LineFrames(fs);
  l->slots = align(sizeof(snd_score_player));
  l->voices = align(l->slots + sizeof(Slot) * l->slotCount);
  l->strings = align(l->voices + sizeof(Voice) * l->voiceCount);
  l->early = align(l->strings + sizeof(float) * l->stringFrames * l->voiceCount);
  l->late = align(l->early + sizeof(float) * l->earlyFrames * l->slotCount);
  l->total = align(l->late + sizeof(float) * LateReverb::TotalFrames(fs));
  return true;
}

snd_result AddPart(snd_score_player* p, const snd_score* score, std::uint32_t part, float gain, snd_score_timing timing,
                   std::uint32_t count, float fade, snd_score_slot* out) noexcept {
  std::uint32_t i = 0;
  while (i < p->slotCount && p->slots[i].state.load(std::memory_order_acquire) != SND_SCORE_SLOT_NONE) ++i;
  if (i == p->slotCount) return SND_ERR_LIMIT_REACHED;
  const std::uint32_t before = p->notes[i].generation;
  const std::uint32_t generation = before == kGenerationMask ? 1u : before + 1u;
  Command c;
  c.kind = CommandKind::Add;
  c.slot = i;
  c.generation = generation;
  c.timing = timing;
  c.count = count;
  c.gain = gain;
  c.fadeBeats = fade;
  c.score = score;
  c.part = part;
  p->slots[i].state.store(SND_SCORE_SLOT_PENDING, std::memory_order_relaxed);
  if (!Send(p, c)) {
    p->slots[i].state.store(SND_SCORE_SLOT_NONE, std::memory_order_relaxed);
    return SND_ERR_LIMIT_REACHED;
  }
  p->notes[i] = {generation, score->parts[part].id, false};
  if (out != nullptr) *out = (generation << kIndexBits) | i;
  return SND_OK;
}

snd_result ChangePart(snd_score_player* p, snd_score_slot slot, CommandKind kind, float gain, snd_score_timing timing,
                      std::uint32_t count, float fade) noexcept {
  std::uint32_t i = 0;
  if (!Decode(p, slot, &i) || p->notes[i].removed ||
      p->slots[i].state.load(std::memory_order_acquire) == SND_SCORE_SLOT_NONE) {
    return SND_ERR_INVALID_HANDLE;
  }
  Command c;
  c.kind = kind;
  c.slot = i;
  c.generation = p->notes[i].generation;
  c.timing = timing;
  c.count = count;
  c.gain = gain;
  c.fadeBeats = fade;
  if (!Send(p, c)) return SND_ERR_LIMIT_REACHED;
  if (kind == CommandKind::Remove) p->notes[i].removed = true;
  return SND_OK;
}

}  // namespace

extern "C" {

snd_result SND_CALL snd_score_get_part(const snd_score* score, uint32_t part, snd_score_part_info* out) {
  if (!IsScore(score) || out == nullptr || part >= score->partCount) return SND_ERR_INVALID_ARGUMENT;
  const Part& p = score->parts[part];
  snd_score_part_info i{};
  std::memcpy(i.name, p.name, sizeof i.name);
  i.id = p.id;
  i.program = p.program;
  i.drums = p.drums ? 1u : 0u;
  i.initial = p.initial ? 1u : 0u;
  i.notes = p.noteCount;
  i.pan = p.pan == 0u ? -1.0f : (static_cast<float>(p.pan) - 64.0f) / 63.0f;
  i.distance_m = p.drums ? kDrumDistance : PatchFor(p.program).distance;
  *out = i;
  return SND_OK;
}

size_t SND_CALL snd_score_player_bytes(const snd_score_player_desc* desc) {
  Layout l{};
  return LayoutFor(desc, &l) ? l.total + kAlign - 1u : 0u;
}

snd_result SND_CALL snd_score_player_init(void* memory, size_t bytes, const snd_score_player_desc* desc,
                                          const snd_score* score, snd_score_player** out) {
  Layout l{};
  if (memory == nullptr || out == nullptr || !IsScore(score) || !LayoutFor(desc, &l)) return SND_ERR_INVALID_ARGUMENT;
  const auto raw = reinterpret_cast<std::uintptr_t>(memory);
  const std::size_t skip = ((raw + (kAlign - 1u)) & ~static_cast<std::uintptr_t>(kAlign - 1u)) - raw;
  if (bytes < skip || bytes - skip < l.total) return SND_ERR_OUT_OF_BUDGET;
  std::uint32_t initial = 0;
  for (std::uint32_t i = 0; i < score->partCount; ++i) initial += score->parts[i].initial ? 1u : 0u;
  if (initial > l.slotCount) return SND_ERR_LIMIT_REACHED;

  unsigned char* base = static_cast<unsigned char*>(memory) + skip;
  auto* p = new (base) snd_score_player();
  p->fs = static_cast<float>(desc->sample_rate);
  p->voiceCount = l.voiceCount;
  p->maxVoices = l.voiceCount - kSpareVoices;
  p->slotCount = l.slotCount;
  p->stringFrames = l.stringFrames;
  p->song = score;
  p->slots = reinterpret_cast<Slot*>(base + l.slots);
  p->voices = reinterpret_cast<Voice*>(base + l.voices);
  p->strings = reinterpret_cast<float*>(base + l.strings);
  auto* early = reinterpret_cast<float*>(base + l.early);
  for (std::uint32_t i = 0; i < l.slotCount; ++i) {
    Slot* s = new (p->slots + i) Slot();
    s->early.Bind(early + std::size_t{i} * l.earlyFrames, l.earlyFrames);
  }
  for (std::uint32_t i = 0; i < l.voiceCount; ++i) new (p->voices + i) Voice();
  std::memset(p->strings, 0, sizeof(float) * l.stringFrames * l.voiceCount);
  p->room = score->acoustics;
  p->late.Bind(reinterpret_cast<float*>(base + l.late), p->fs);
  p->late.Configure(p->room);
  (void)PatchFor(0);  // builds the tone table now, not on the render thread
  p->magic = kPlayerMagic;
  for (std::uint32_t i = 0; i < score->partCount; ++i) {
    if (score->parts[i].initial) (void)AddPart(p, score, i, 1.0f, SND_SCORE_NOW, 1, 0.0f, nullptr);
  }
  *out = p;
  return SND_OK;
}

snd_result SND_CALL snd_score_player_add_part(snd_score_player* player, const snd_score* score, uint32_t part, float gain,
                                              snd_score_timing timing, uint32_t count, float fade_beats,
                                              snd_score_slot* out) {
  if (!IsPlayer(player) || !IsScore(score) || part >= score->partCount || !ValidGain(gain) ||
      !ValidChange(timing, fade_beats)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  return AddPart(player, score, part, gain, timing, count, fade_beats, out);
}

snd_result SND_CALL snd_score_player_remove_part(snd_score_player* player, snd_score_slot slot, snd_score_timing timing,
                                                 uint32_t count, float fade_beats) {
  if (!IsPlayer(player) || !ValidChange(timing, fade_beats)) return SND_ERR_INVALID_ARGUMENT;
  return ChangePart(player, slot, CommandKind::Remove, 0.0f, timing, count, fade_beats);
}

snd_result SND_CALL snd_score_player_set_part_gain(snd_score_player* player, snd_score_slot slot, float gain,
                                                   snd_score_timing timing, uint32_t count, float fade_beats) {
  if (!IsPlayer(player) || !ValidGain(gain) || !ValidChange(timing, fade_beats)) return SND_ERR_INVALID_ARGUMENT;
  return ChangePart(player, slot, CommandKind::Gain, gain, timing, count, fade_beats);
}

snd_score_slot SND_CALL snd_score_player_find_part(const snd_score_player* player, snd_id name) {
  if (!IsPlayer(player)) return 0;
  for (std::uint32_t i = 0; i < player->slotCount; ++i) {
    const SlotNote& n = player->notes[i];
    if (!n.removed && n.name == name && player->slots[i].state.load(std::memory_order_acquire) != SND_SCORE_SLOT_NONE) {
      return (n.generation << kIndexBits) | i;
    }
  }
  return 0;
}

snd_score_slot_state SND_CALL snd_score_player_get_slot_state(const snd_score_player* player, snd_score_slot slot) {
  std::uint32_t i = 0;
  if (!IsPlayer(player) || !Decode(player, slot, &i)) return SND_SCORE_SLOT_NONE;
  return player->slots[i].state.load(std::memory_order_acquire);
}

snd_result SND_CALL snd_score_player_set_acoustics(snd_score_player* player, const snd_score_acoustics* acoustics) {
  if (!IsPlayer(player) || acoustics == nullptr || !ValidAcoustics(*acoustics)) return SND_ERR_INVALID_ARGUMENT;
  Command c;
  c.kind = CommandKind::Acoustics;
  c.acoustics = *acoustics;
  return Send(player, c) ? SND_OK : SND_ERR_LIMIT_REACHED;
}

snd_result SND_CALL snd_score_player_set_tempo_scale(snd_score_player* player, float scale) {
  if (!IsPlayer(player) || !(scale >= 0.25f && scale <= 4.0f)) return SND_ERR_INVALID_ARGUMENT;
  player->tempoScale.store(scale, std::memory_order_relaxed);
  return SND_OK;
}

snd_result SND_CALL snd_score_player_get_position(const snd_score_player* player, snd_score_position* out) {
  if (!IsPlayer(player) || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  const double elapsed = player->position.load(std::memory_order_relaxed);
  const double song = SongTick(*player->song, elapsed);
  const Signature& g = SignatureAt(*player->song, song);
  const auto tick = static_cast<std::uint32_t>(song < kMaxTick ? song : kMaxTick);
  const std::uint32_t in = tick - g.tick;
  snd_score_position r{};
  r.bar = g.firstBar + in / g.BarTicks();
  r.beat = in % g.BarTicks() / g.UnitTicks();
  r.tick = in % g.BarTicks() % g.UnitTicks();
  r.song_tick = tick;
  r.elapsed_beats = elapsed / kBeatTicks;
  *out = r;
  return SND_OK;
}

snd_result SND_CALL snd_score_player_get_stats(const snd_score_player* player, snd_score_player_stats* out) {
  if (!IsPlayer(player) || out == nullptr) return SND_ERR_INVALID_ARGUMENT;
  snd_score_player_stats s{};
  s.active_voices = player->activeVoices.load(std::memory_order_relaxed);
  s.playing_parts = player->playingParts.load(std::memory_order_relaxed);
  s.notes_started = player->started.load(std::memory_order_relaxed);
  s.voices_stolen = player->stolen.load(std::memory_order_relaxed);
  s.commands_refused = player->refused.load(std::memory_order_relaxed);
  s.finished = player->finished.load(std::memory_order_relaxed);
  *out = s;
  return SND_OK;
}

void SND_CALL snd_score_player_render(snd_score_player* player, float* left, float* right, uint32_t frames) {
  if (left == nullptr || right == nullptr) return;
  if (!IsPlayer(player)) {
    std::memset(left, 0, sizeof(float) * frames);
    std::memset(right, 0, sizeof(float) * frames);
    return;
  }
  std::uint32_t done = 0;
  while (done < frames) {
    if (player->outAt == kChunk) {
      RenderChunk(player);
      player->outAt = 0;
    }
    const std::uint32_t have = kChunk - player->outAt;
    const std::uint32_t n = have < frames - done ? have : frames - done;
    std::memcpy(left + done, player->outL + player->outAt, sizeof(float) * n);
    std::memcpy(right + done, player->outR + player->outAt, sizeof(float) * n);
    player->outAt += n;
    done += n;
  }
}

void SND_CALL snd_score_player_synth_callback(void* user, float* const* out, uint32_t channels, uint32_t frames,
                                              const snd_render_context* ctx) {
  if (out == nullptr || channels == 0u) return;
  auto* player = static_cast<snd_score_player*>(user);
  const bool other = ctx != nullptr && IsPlayer(player) && static_cast<float>(ctx->sample_rate) != player->fs;
  if (!IsPlayer(player) || other) {
    for (std::uint32_t c = 0; c < channels; ++c) {
      if (out[c] != nullptr) std::memset(out[c], 0, sizeof(float) * frames);
    }
    return;
  }
  if (channels >= 2u && out[0] != nullptr && out[1] != nullptr) {
    snd_score_player_render(player, out[0], out[1], frames);
  } else if (out[0] != nullptr) {
    std::uint32_t done = 0;
    float l[256], r[256];
    while (done < frames) {
      const std::uint32_t n = frames - done < 256u ? frames - done : 256u;
      snd_score_player_render(player, l, r, n);
      for (std::uint32_t i = 0; i < n; ++i) out[0][done + i] = 0.5f * (l[i] + r[i]);
      done += n;
    }
  }
  for (std::uint32_t c = 2; c < channels; ++c) {
    if (out[c] != nullptr) std::memset(out[c], 0, sizeof(float) * frames);
  }
}

}  // extern "C"
