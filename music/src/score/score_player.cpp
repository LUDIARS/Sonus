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

enum class CommandKind : std::uint8_t { Add, Remove, Gain, Acoustics, Song, Tone };
constexpr std::uint32_t kMaxTones = 16;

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
  // Song: score = the new song, how = the way there. Add: 1 = begins with the bridge, 2 = with
  // the new song; 0 = at its own grid point.
  std::uint8_t stage = 0;
  snd_score_transition how{};
  // Tone: into place `part`, for the parts named `name`.
  snd_id name = 0;
  snd_score_tone tone{};
};

struct ToneOf {
  snd_id name = 0;
  bool set = false;
  snd_score_tone tone{};
};

// An instrument of the caller's own.
struct OwnInstrument {
  std::uint32_t program = 0;
  PlayedModel model{};
  Patch patch{};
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
  bool Active() const noexcept {
    if (!on) return false;
    for (int c = 0; c < 2; ++c) {
      for (int k = 0; k < 3; ++k) {
        if (std::fabs(state[c][k][0]) + std::fabs(state[c][k][1]) > 1.0e-6f) return true;
      }
    }
    return false;
  }
  void Run(float* x, int channel) noexcept {
    if (!on) return;
    const float d = dry;
    const float a10 = a1[0], a20 = a2[0], g0 = g[0], lv0 = level[0];
    const float a11 = a1[1], a21 = a2[1], g1 = g[1], lv1 = level[1];
    const float a12 = a1[2], a22 = a2[2], g2 = g[2], lv2 = level[2];
    float z00 = state[channel][0][0], z01 = state[channel][0][1];
    float z10 = state[channel][1][0], z11 = state[channel][1][1];
    float z20 = state[channel][2][0], z21 = state[channel][2][1];
    for (std::uint32_t i = 0; i < kChunk; ++i) {
      const float in = x[i];
      const float v30 = in - z01, v10 = a10 * z00 + a20 * v30, v20 = z01 + g0 * v10;
      z00 = 2.0f * v10 - z00 + 1.0e-20f;
      z01 = 2.0f * v20 - z01;
      const float v31 = in - z11, v11 = a11 * z10 + a21 * v31, v21 = z11 + g1 * v11;
      z10 = 2.0f * v11 - z10 + 1.0e-20f;
      z11 = 2.0f * v21 - z11;
      const float v32 = in - z21, v12 = a12 * z20 + a22 * v32, v22 = z21 + g2 * v12;
      z20 = 2.0f * v12 - z20 + 1.0e-20f;
      z21 = 2.0f * v22 - z21;
      x[i] = d * in + lv0 * v10 + lv1 * v11 + lv2 * v12;
    }
    state[channel][0][0] = z00;
    state[channel][0][1] = z01;
    state[channel][1][0] = z10;
    state[channel][1][1] = z11;
    state[channel][2][0] = z20;
    state[channel][2][1] = z21;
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
  const snd_score_tone* tone = nullptr;
  float toneLevel = 1.0f;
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
  double songBase = 0.0;  // elapsed tick of its tick 0
  Slot* slots = nullptr;
  Voice* voices = nullptr;
  float* strings = nullptr;

  // Control thread.
  SlotNote notes[SND_SCORE_MAX_SLOTS];
  alignas(64) std::atomic<std::uint32_t> head{0};
  std::atomic<std::uint64_t> refused{0};
  std::atomic<float> tempoScale{1.0f};
  bool together = false;
  std::uint32_t heldBack = 0;
  snd_id toneNames[kMaxTones] = {};
  std::uint32_t toneCount = 0;
  alignas(64) std::atomic<std::uint32_t> tail{0};
  Command ring[kRing];

  // Render thread.
  PendingChange pending[kRing];
  std::uint32_t pendingCount = 0;
  double elapsed = 0.0;
  Command change;               // the song change under way
  std::uint8_t changeStage = 0;  // see ServeSongChange
  double changeAt = 0.0;
  float tempoFrom = 1.0f;       // the bridge's speed against its own tempo at its beginning
  double bridgeStart = 0.0;
  ToneOf tones[kMaxTones];
  OwnInstrument own[SND_SCORE_MAX_INSTRUMENTS];
  std::uint32_t ownCount = 0;
  std::uint64_t noteOrder = 0;
  snd_score_acoustics room{};
  snd_score_acoustics nextRoom{};
  bool roomChanges = false;
  float wet = 1.0f, wetSeconds = 0.05f;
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
  alignas(64) std::atomic<std::uint32_t> shown{0};  // odd while song and position are written
  std::atomic<double> position{0.0};
  std::atomic<const snd_score*> shownSong{nullptr};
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

// Position in the song that owns the time line.
double SongNow(const snd_score_player& p, double elapsed) noexcept { return SongTick(*p.song, elapsed - p.songBase); }

const Patch& PatchOf(const snd_score_player& p, std::uint32_t program) noexcept {
  for (std::uint32_t i = 0; i < p.ownCount; ++i) {
    if (p.own[i].program == program) return p.own[i].patch;
  }
  return PatchFor(program);
}

double TicksPerSecond(const snd_score_player& p) noexcept {
  double speed = static_cast<double>(p.tempoScale.load(std::memory_order_relaxed));
  if (p.changeStage >= 2u && p.tempoFrom != 1.0f) {  // the bridge moves from the old tempo to its own
    const double x = (p.elapsed - p.bridgeStart) / static_cast<double>(p.song->loopEnd);
    speed *= std::pow(static_cast<double>(p.tempoFrom), x < 1.0 ? 1.0 - x : 0.0);
  }
  return kBeatTicks * 1.0e6 / UsPerBeatAt(*p.song, SongNow(p, p.elapsed)) * speed;
}

// Song seconds of `ticks` at the tempo of now.
float Seconds(const snd_score_player& p, double ticks) noexcept {
  return static_cast<float>(ticks / TicksPerSecond(p));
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
  start.tone = drums ? nullptr : s.tone;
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
  s->patch = s->part->drums ? nullptr : &PatchOf(*p, program);
  s->distance = s->patch != nullptr ? s->patch->distance : kDrumDistance;
  s->body.Set(s->patch != nullptr ? s->patch->body : kNone, p->fs);
  PlaceSlot(p, s);
}

void UseTone(const snd_score_player& p, Slot* s) noexcept {
  s->tone = nullptr;
  for (const ToneOf& t : p.tones) {
    if (t.set && t.name == s->part->id) s->tone = &t.tone;
  }
  s->toneLevel = s->tone != nullptr ? std::exp(s->tone->level_db * 0.115129255f) : 1.0f;
}
// Of the slot's controls: what the tone says is kept through a reset.
void ToneControls(Slot* s) noexcept {
  s->controls.wander = s->tone != nullptr ? s->tone->wander : 1.0f;
  s->controls.vibratoCents = s->tone != nullptr ? s->tone->vibrato_cents : 0.0f;
  s->controls.vibratoHz = s->tone != nullptr ? s->tone->vibrato_hz : 0.0f;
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
  ToneControls(s);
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
  const Patch* now = s->part->drums ? nullptr : &PatchOf(*p, program);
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
  const double song = SongTick(*s.score, elapsed - p->songBase);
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
  UseTone(*p, &s);
  SetProgram(p, &s, s.part->program);
  const double song = SongTick(*c.score, at - p->songBase);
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
  if (at > p->songBase) ChaseNotes(p, c.slot, at);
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

// Drops waiting changes: parts that would come with a song change, or else those made for the
// song that ends.
void Forget(snd_score_player* p, bool ofSongChange) noexcept {
  for (std::uint32_t i = 0; i < p->pendingCount;) {
    const Command c = p->pending[i].command;
    if ((c.stage != 0u) != ofSongChange) {
      ++i;
      continue;
    }
    if (c.kind == CommandKind::Add) FreeSlot(&p->slots[c.slot]);
    DropPending(p, i);
  }
}

// `song` takes the time line over at elapsed tick `at`, from its tick `entry` on.
void BeginSong(snd_score_player* p, const snd_score* song, double at, std::uint32_t entry, std::uint8_t stage,
               double ticksPerChunk) noexcept {
  p->song = song;
  p->songBase = at - static_cast<double>(entry);
  for (std::uint32_t i = 0; i < p->pendingCount;) {
    const Command c = p->pending[i].command;
    if (c.stage != stage) {
      ++i;
      continue;
    }
    DropPending(p, i);
    StartPart(p, c, at, ticksPerChunk);
  }
}

// The old parts go: they fade, or stop and ring out.
void SendAway(snd_score_player* p, float fadeBeats, double at, double ticksPerChunk) noexcept {
  for (std::uint32_t i = 0; i < p->slotCount; ++i) {
    const Slot& s = p->slots[i];
    if (!s.live || s.leaving) continue;
    Command c;
    c.kind = CommandKind::Remove;
    c.slot = i;
    c.generation = s.generation;
    c.fadeBeats = fadeBeats;
    (void)Apply(p, c, at, ticksPerChunk);
  }
}

// changeStage: 1 waits for its grid point, 2 the bridge plays, 3 waits while an earlier bridge
// plays (which keeps its speed until then).
void ServeSongChange(snd_score_player* p, double to, double ticksPerChunk) noexcept {
  if ((p->changeStage == 1u || p->changeStage == 3u) && p->changeAt < to) {
    const Command c = p->change;
    const double at = p->changeAt;
    const double before = TicksPerSecond(*p) / static_cast<double>(p->tempoScale.load(std::memory_order_relaxed));
    Forget(p, false);
    SendAway(p, c.how.fade_out_beats, at, ticksPerChunk);
    if (c.how.bridge != nullptr) {
      BeginSong(p, c.how.bridge, at, 0, 1, ticksPerChunk);
      p->bridgeStart = at;
      p->tempoFrom = c.how.follow_tempo != 0u
                         ? static_cast<float>(before * UsPerBeatAt(*c.how.bridge, 0.0) * 1.0e-6 / kBeatTicks)
                         : 1.0f;
      p->changeAt = at + static_cast<double>(c.how.bridge->loopEnd);
      p->changeStage = 2;
    } else {
      p->changeStage = 0;
      BeginSong(p, c.score, at, c.how.entry_tick, 2, ticksPerChunk);
    }
  }
  if (p->changeStage == 2u && p->changeAt < to) {
    const Command c = p->change;
    const double at = p->changeAt;
    Forget(p, false);
    SendAway(p, 0.0f, at, ticksPerChunk);
    p->changeStage = 0;
    BeginSong(p, c.score, at, c.how.entry_tick, 2, ticksPerChunk);
  } else {
    return;
  }
  if (p->change.how.change_room != 0u) {
    p->nextRoom = p->change.score->acoustics;
    p->roomChanges = true;
    p->wetSeconds = 0.6f;
  }
}

void TakeCommands(snd_score_player* p) noexcept {
  std::uint32_t tail = p->tail.load(std::memory_order_relaxed);
  const std::uint32_t head = p->head.load(std::memory_order_acquire);
  while (tail != head && p->pendingCount < kRing) {
    const Command& c = p->ring[tail & (kRing - 1u)];
    if (c.kind == CommandKind::Acoustics) {
      p->nextRoom = c.acoustics;
      p->roomChanges = true;
      p->wetSeconds = 0.05f;
    } else if (c.kind == CommandKind::Tone) {
      ToneOf& t = p->tones[c.part];
      t.name = c.name;
      t.set = c.count != 0u;
      t.tone = c.tone;
      for (std::uint32_t i = 0; i < p->slotCount; ++i) {
        if (!p->slots[i].live || p->slots[i].part->id != c.name) continue;
        UseTone(*p, &p->slots[i]);
        ToneControls(&p->slots[i]);
      }
    } else if (c.kind == CommandKind::Song) {
      Forget(p, true);  // what an earlier request still had to bring in
      p->change = c;
      p->changeAt = NextGrid(*p->song, p->elapsed - p->songBase, c.timing, c.count) + p->songBase;
      p->changeStage = p->changeStage == 2u ? 3u : 1u;
    } else if (c.stage != 0u) {
      PendingChange& q = p->pending[p->pendingCount++];
      q.command = c;
      q.at = kNever;
    } else {
      PendingChange& q = p->pending[p->pendingCount++];
      q.command = c;
      q.at = NextGrid(*p->song, p->elapsed - p->songBase, c.timing, c.count) + p->songBase;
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
  const float to = s.gain * s.toneLevel * Square(s.volume) * Square(s.expression);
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
    float mono[kChunk] = {};
    if (!s.muted && s.body.Active()) {
      std::memset(l, 0, sizeof(float) * kChunk);
      std::memset(r, 0, sizeof(float) * kChunk);
      s.body.Run(l, 0);
      s.body.Run(r, 1);
      float g = s.level;
      const float step = (to - g) / static_cast<float>(kChunk);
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
    }
    if (p->room.early_gain > 0.0f) s.early.Render(mono, s.reflect * p->wet, s.reflect * p->wet, outL, outR);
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
  const float step = static_cast<float>(kChunk) / (p->wetSeconds * p->fs);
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
  const double from = p->elapsed;
  const double ticksPerFrame = TicksPerSecond(*p) / static_cast<double>(p->fs);
  const double ticksPerChunk = ticksPerFrame * kChunk;
  const double to = from + ticksPerChunk;
  ServeSongChange(p, to, ticksPerChunk);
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
  const std::uint32_t turn = p->shown.load(std::memory_order_relaxed);
  p->shown.store(turn + 1u, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  p->position.store(to - p->songBase, std::memory_order_relaxed);
  p->shownSong.store(p->song, std::memory_order_relaxed);
  p->shown.store(turn + 2u, std::memory_order_release);
  p->activeVoices.store(active, std::memory_order_relaxed);
  p->playingParts.store(playing, std::memory_order_relaxed);
  const snd_score& song = *p->song;
  const bool over = p->changeStage == 0u && !song.loops && to - p->songBase >= static_cast<double>(song.loopEnd) && active == 0u &&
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
  p->ring[(head + p->heldBack) & (kRing - 1u)] = c;
  if (p->together) ++p->heldBack;  // change_song: shown to the render thread all at once
  else p->head.store(head + 1u, std::memory_order_release);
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
bool Between(float v, float lo, float hi) noexcept { return v >= lo && v <= hi; }  // false for NaN

bool ValidTone(const snd_score_tone& t) noexcept {
  bool good = Between(t.level_db, -60.0f, 12.0f) && Between(t.brightness_db, -12.0f, 12.0f) && Between(t.wander, 0.0f, 4.0f) &&
              Between(t.vibrato_cents, 0.0f, 100.0f) && (t.vibrato_hz == 0.0f || Between(t.vibrato_hz, 2.0f, 10.0f)) &&
              Between(t.soften_s, 0.0f, 0.5f) && Between(t.ring, 0.1f, 4.0f) && Between(t.strike, 0.0f, 4.0f) &&
              Between(t.beat_cents, 0.0f, 30.0f) && Between(t.touch, 0.0f, 2.0f);
  for (const float db : t.partial_db) good = good && Between(db, -60.0f, 24.0f);
  return good;
}

// A walk that would run away is refused: the roots of 1 - a1 z - a2 z^2 must lie outside the circle.
bool ValidWalk(const float w[3]) noexcept {
  return Between(w[1], -0.9999f, 0.9999f) && Between(w[0], w[1] - 0.9999f, 0.9999f - w[1]) && Between(w[2], 0.0f, 20.0f);
}

bool ValidInstrument(const snd_score_instrument& in) noexcept {
  bool good = in.program < 128u && in.players >= 1u && in.players <= Players::kMaxPlayers && Between(in.gain_db, -40.0f, 40.0f) &&
              Between(in.width, 0.0f, 1.0f) && Between(in.distance_m, 0.5f, 30.0f) && Between(in.reverb, 0.0f, 2.0f) &&
              Between(in.key, 0.0f, 127.0f) && ValidWalk(in.pitch_walk) && Between(in.vibrato_hz, 0.0f, 12.0f) &&
              Between(in.vibrato_cents, 0.0f, 200.0f) && Between(in.vibrato_spread, 0.0f, 1.0f) &&
              Between(in.noise_db, -90.0f, 0.0f) && Between(in.attack_s, 0.005f, 2.0f) && Between(in.bloom_db, 0.0f, 12.0f) &&
              Between(in.ring_s, 0.02f, 8.0f);
  for (std::uint32_t i = 0; i < kModelHarmonics; ++i) {
    good = good && Between(in.harmonic_db[i], -120.0f, 40.0f) && Between(in.per_octave_db[i], -40.0f, 40.0f);
  }
  for (const auto& b : in.body) good = good && Between(b[0], 20.0f, 20000.0f) && Between(b[1], 0.1f, 40.0f) && Between(b[2], -40.0f, 40.0f);
  for (std::uint32_t g = 0; g < kHarmonicGroups; ++g) good = good && Between(in.loud_db[g], -20.0f, 30.0f) && ValidWalk(in.level_walk[g]);
  return good;
}

void Adopt(const snd_score_instrument& in, OwnInstrument* out) noexcept {
  static_assert(kModelHarmonics == SND_SCORE_INSTRUMENT_HARMONICS && kBodySections == SND_SCORE_INSTRUMENT_BODY);
  static_assert(sizeof(snd_score_instrument) == 4u * (7u + 64u + 30u + 4u + 12u + 3u + 7u));
  out->program = in.program;
  PlayedModel& m = out->model;
  m.key = in.key;
  for (std::uint32_t i = 0; i < kModelHarmonics; ++i) {
    m.harmonics[i] = in.harmonic_db[i];
    m.perOctave[i] = in.per_octave_db[i];
  }
  for (std::uint32_t i = 0; i < kBodySections; ++i) m.body[i] = {in.body[i][0], in.body[i][1], in.body[i][2]};
  for (std::uint32_t g = 0; g < kHarmonicGroups; ++g) {
    m.loudGroups[g] = in.loud_db[g];
    m.level[g] = {in.level_walk[g][0], in.level_walk[g][1], in.level_walk[g][2]};
  }
  m.pitch = {in.pitch_walk[0], in.pitch_walk[1], in.pitch_walk[2]};
  m.vibratoHz = in.vibrato_hz;
  m.vibratoCents = in.vibrato_cents;
  m.vibratoSpread = in.vibrato_spread;
  m.noiseDb = in.noise_db;
  m.attackSeconds = in.attack_s;
  m.bloomDb = in.bloom_db;
  m.ringSeconds = in.ring_s;
  Patch& p = out->patch;
  p.engine = Engine::Played;
  p.gain = std::exp(in.gain_db * 0.115129255f);
  p.players = in.players;
  p.width = in.width;
  p.distance = in.distance_m;
  p.reverb = in.reverb;
  p.zones[0] = {127u, &m, nullptr};
}

bool ValidGain(float gain) noexcept { return gain >= 0.0f && gain <= 8.0f; }

bool LayoutFor(const snd_score_player_desc* d, Layout* l) noexcept {
  if (d == nullptr || d->sample_rate < SND_SCORE_MIN_SAMPLE_RATE || d->sample_rate > SND_SCORE_MAX_SAMPLE_RATE ||
      d->max_voices > SND_SCORE_MAX_VOICES || d->max_slots > SND_SCORE_MAX_SLOTS ||
      d->instrument_count > SND_SCORE_MAX_INSTRUMENTS || (d->instrument_count > 0u && d->instruments == nullptr)) {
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
                   std::uint32_t count, float fade, snd_score_slot* out, std::uint8_t stage = 0) noexcept {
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
  c.stage = stage;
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
  for (std::uint32_t i = 0; i < desc->instrument_count; ++i) {
    if (!ValidInstrument(desc->instruments[i])) return SND_ERR_INVALID_ARGUMENT;
  }

  unsigned char* base = static_cast<unsigned char*>(memory) + skip;
  auto* p = new (base) snd_score_player();
  p->fs = static_cast<float>(desc->sample_rate);
  p->voiceCount = l.voiceCount;
  p->maxVoices = l.voiceCount - kSpareVoices;
  p->slotCount = l.slotCount;
  p->stringFrames = l.stringFrames;
  p->song = score;
  p->shownSong.store(score, std::memory_order_relaxed);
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
  for (std::uint32_t i = 0; i < desc->instrument_count; ++i) Adopt(desc->instruments[i], &p->own[p->ownCount++]);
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

snd_result SND_CALL snd_score_player_change_song(snd_score_player* player, const snd_score* to,
                                                 const snd_score_transition* how) {
  if (!IsPlayer(player) || !IsScore(to) || how == nullptr || !ValidChange(how->timing, how->fade_out_beats) ||
      how->entry_tick >= to->loopEnd || (how->bridge != nullptr && (!IsScore(how->bridge) || how->bridge->loops))) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const snd_score* songs[2] = {how->bridge, to};
  std::uint32_t needed = 0, free = 0;
  for (const snd_score* s : songs) {
    for (std::uint32_t i = 0; s != nullptr && i < s->partCount; ++i) needed += s->parts[i].initial ? 1u : 0u;
  }
  for (std::uint32_t i = 0; i < player->slotCount; ++i) {
    free += player->slots[i].state.load(std::memory_order_acquire) == SND_SCORE_SLOT_NONE ? 1u : 0u;
  }
  const std::uint32_t queued = player->head.load(std::memory_order_relaxed) - player->tail.load(std::memory_order_acquire);
  if (needed > free || queued + needed + 1u > kRing) return SND_ERR_LIMIT_REACHED;
  for (std::uint32_t i = 0; i < player->slotCount; ++i) player->notes[i].removed = true;
  player->together = true;
  Command c;
  c.kind = CommandKind::Song;
  c.score = to;
  c.timing = how->timing;
  c.count = how->count;
  c.how = *how;
  (void)Send(player, c);
  for (std::uint8_t stage = 1; stage <= 2u; ++stage) {
    const snd_score* s = songs[stage - 1u];
    for (std::uint32_t i = 0; s != nullptr && i < s->partCount; ++i) {
      if (s->parts[i].initial) (void)AddPart(player, s, i, 1.0f, SND_SCORE_NOW, 1, 0.0f, nullptr, stage);
    }
  }
  player->head.store(player->head.load(std::memory_order_relaxed) + player->heldBack, std::memory_order_release);
  player->heldBack = 0;
  player->together = false;
  return SND_OK;
}

const snd_score* SND_CALL snd_score_player_get_song(const snd_score_player* player) {
  return IsPlayer(player) ? player->shownSong.load(std::memory_order_acquire) : nullptr;
}

void SND_CALL snd_score_tone_init(snd_score_tone* tone) {
  if (tone == nullptr) return;
  *tone = {};
  tone->wander = tone->ring = tone->strike = tone->touch = 1.0f;
}

snd_result SND_CALL snd_score_player_set_tone(snd_score_player* player, snd_id part, const snd_score_tone* tone) {
  if (!IsPlayer(player) || (tone != nullptr && !ValidTone(*tone))) return SND_ERR_INVALID_ARGUMENT;
  std::uint32_t i = 0;
  while (i < player->toneCount && player->toneNames[i] != part) ++i;
  if (i == kMaxTones) return SND_ERR_LIMIT_REACHED;
  Command c;
  c.kind = CommandKind::Tone;
  c.part = i;
  c.name = part;
  c.count = tone != nullptr ? 1u : 0u;
  if (tone != nullptr) c.tone = *tone;
  if (!Send(player, c)) return SND_ERR_LIMIT_REACHED;
  if (i == player->toneCount) player->toneNames[player->toneCount++] = part;
  return SND_OK;
}

snd_score_slot SND_CALL snd_score_player_find_part(const snd_score_player* player, snd_id name) {
  if (!IsPlayer(player)) return 0;
  for (std::uint32_t i = 0; i < player->slotCount; ++i) {
    const SlotNote& n = player->notes[i];
    if (n.removed || n.name != name) continue;
    const std::uint32_t state = player->slots[i].state.load(std::memory_order_acquire);
    if (state == SND_SCORE_SLOT_PENDING || state == SND_SCORE_SLOT_PLAYING) {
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
  double elapsed = 0.0;
  const snd_score* now = nullptr;
  std::uint32_t turn = 0;
  do {  // the two belong together; the writer is done in a few instructions
    turn = player->shown.load(std::memory_order_acquire);
    elapsed = player->position.load(std::memory_order_relaxed);
    now = player->shownSong.load(std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_acquire);
  } while ((turn & 1u) != 0u || turn != player->shown.load(std::memory_order_relaxed));
  const double song = SongTick(*now, elapsed);
  const Signature& g = SignatureAt(*now, song);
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
