// Score music (design.md 8.8, snd/music/score.h): MIDI -> score data -> player.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "score/score_model.hpp"
#include "score/score_room.hpp"
#include "snd/id.h"
#include "snd/music/score.hpp"
#include "snd/sonus.h"
#include "snd/test/rt_guard.hpp"
#include "snd/test/test.hpp"

namespace {

namespace score = snd::music::score;
using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kFs = 48000;
constexpr std::uint32_t kPpq = 480;

std::uint32_t Next(std::uint32_t* seed) {
  *seed ^= *seed << 13;
  *seed ^= *seed >> 17;
  *seed ^= *seed << 5;
  return *seed;
}

// ---------------------------------------------------------------------------
// A MIDI file writer of its own: the reader is what is tested.
// ---------------------------------------------------------------------------
struct Event {
  std::uint32_t tick;
  Bytes data;
};
struct Track {
  std::string name;
  std::vector<Event> events;
  void Note(std::uint32_t tick, std::uint32_t length, std::uint8_t ch, std::uint8_t key, std::uint8_t velocity) {
    events.push_back({tick, {static_cast<std::uint8_t>(0x90u | ch), key, velocity}});
    events.push_back({tick + length, {static_cast<std::uint8_t>(0x80u | ch), key, 0}});
  }
  void Send(std::uint32_t tick, Bytes data) { events.push_back({tick, std::move(data)}); }
  void Meta(std::uint32_t tick, std::uint8_t type, const std::string& s) {
    Bytes d = {0xFF, type, static_cast<std::uint8_t>(s.size())};
    d.insert(d.end(), s.begin(), s.end());
    Send(tick, d);
  }
};
void Var(Bytes* out, std::uint32_t v) {
  std::uint8_t b[4];
  int n = 0;
  do b[n++] = static_cast<std::uint8_t>(v & 127u); while ((v >>= 7) != 0u);
  while (n-- > 0) out->push_back(static_cast<std::uint8_t>(b[n] | (n > 0 ? 128u : 0u)));
}
Bytes Midi(std::vector<Track> tracks) {
  Bytes f = {'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, static_cast<std::uint8_t>(tracks.size()), kPpq >> 8, kPpq & 255u};
  for (Track& t : tracks) {
    std::stable_sort(t.events.begin(), t.events.end(), [](const Event& a, const Event& b) {
      if (a.tick != b.tick) return a.tick < b.tick;
      return (a.data[0] & 0xF0u) == 0x80u && (b.data[0] & 0xF0u) != 0x80u;  // ends before starts
    });
    Bytes d = {0, 0xFF, 3, static_cast<std::uint8_t>(t.name.size())};
    d.insert(d.end(), t.name.begin(), t.name.end());
    std::uint32_t at = 0;
    for (const Event& e : t.events) {
      Var(&d, e.tick - at);
      at = e.tick;
      d.insert(d.end(), e.data.begin(), e.data.end());
    }
    d.insert(d.end(), {0, 0xFF, 0x2F, 0});
    f.insert(f.end(), {'M', 'T', 'r', 'k'});
    for (int s = 24; s >= 0; s -= 8) f.push_back(static_cast<std::uint8_t>(d.size() >> s));
    f.insert(f.end(), d.begin(), d.end());
  }
  return f;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
struct Song {
  Bytes data;
  std::vector<unsigned char> memory;
  const snd_score* score = nullptr;
};
snd_result Load(Song* s) {
  s->memory.assign(std::max<std::size_t>(score::Bytes(s->data.data(), s->data.size()), 1u), 0xCD);
  std::vector<unsigned char> scratch(score::ScratchBytes(), 0xCD);
  s->score = nullptr;
  return score::Load(s->data.data(), s->data.size(), s->memory.data(), s->memory.size(), scratch.data(), scratch.size(), &s->score);
}
score::BuildDesc Desc(const Bytes& midi, snd_score_room room = SND_SCORE_ROOM_DRY) {
  score::BuildDesc d;
  score::InitBuildDesc(&d);
  d.midi = midi.data();
  d.midi_bytes = midi.size();
  score::RoomPreset(room, &d.acoustics);
  return d;
}
snd_result Build(const score::BuildDesc& d, Song* s, score::BuildReport* report = nullptr) {
  s->data.assign(SND_SCORE_MAX_BYTES, 0);
  std::size_t bytes = 0;
  const snd_result r = score::BuildFromMidi(d, s->data.data(), s->data.size(), &bytes, report);
  if (r != SND_OK) return r;
  s->data.resize(bytes);
  return Load(s);
}

struct Player {
  std::vector<unsigned char> memory;
  snd_score_player* p = nullptr;
};
snd_result Start(const Song& s, Player* out, std::uint32_t voices = 0, std::uint32_t slots = 0) {
  score::PlayerDesc d{};
  d.sample_rate = kFs;
  d.max_voices = voices;
  d.max_slots = slots;
  out->memory.assign(score::PlayerBytes(d) + 3u, 0xCD);
  return score::InitPlayer(out->memory.data() + 3, out->memory.size() - 3u, d, s.score, &out->p);  // unaligned
}
std::vector<float> Render(snd_score_player* p, std::uint32_t frames, std::uint32_t block = 256) {
  std::vector<float> l(frames), r(frames), out(std::size_t{frames} * 2u);
  for (std::uint32_t at = 0; at < frames; at += block) {
    score::RenderPlayer(p, l.data() + at, r.data() + at, std::min(block, frames - at));
  }
  for (std::uint32_t i = 0; i < frames; ++i) {
    out[2u * i] = l[i];
    out[2u * i + 1u] = r[i];
  }
  return out;
}
float Peak(const std::vector<float>& x, std::size_t from = 0, std::size_t to = SIZE_MAX) {
  float m = 0.0f;
  for (std::size_t i = from * 2u; i < std::min(to == SIZE_MAX ? to : to * 2u, x.size()); ++i) m = std::max(m, std::fabs(x[i]));
  return m;
}
std::size_t FirstSound(const std::vector<float>& x, float level = 1.0e-4f) {
  for (std::size_t i = 0; i < x.size(); ++i) {
    if (std::fabs(x[i]) > level) return i / 2u;
  }
  return SIZE_MAX;
}

// 4 bars at 120 BPM (one bar = 2 s = 96000 frames): "Tick" plays short notes on every beat,
// "Low" one per bar, "Pad" one held organ note over the whole song.
Bytes FourBars() {
  Track tick, low, pad;
  tick.name = "Tick";
  tick.Send(0, {0xC0, 12});
  low.name = "Low";
  low.Send(0, {0xC1, 33});
  pad.name = "Pad";
  pad.Send(0, {0xC2, 16});
  for (std::uint32_t b = 0; b < 16u; ++b) tick.Note(b * kPpq, kPpq / 4u, 0, static_cast<std::uint8_t>(72u + b % 5u), 100);
  for (std::uint32_t b = 0; b < 4u; ++b) low.Note(b * 4u * kPpq, kPpq, 1, 40, 100);
  pad.Note(0, 16u * kPpq, 2, 60, 90);
  return Midi({tick, low, pad});
}
Song Built(const Bytes& midi, std::uint32_t initial = 0, snd_score_room room = SND_SCORE_ROOM_DRY, std::uint32_t loop = 1) {
  score::BuildDesc d = Desc(midi, room);
  d.initial_parts = initial;
  d.loop = loop;
  Song s;
  if (Build(d, &s) != SND_OK) s.score = nullptr;
  return s;
}
snd_score_slot Find(const Player& p, const char* name) { return score::FindSlot(p.p, snd_hash_id(name)); }

}  // namespace

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------
SND_TEST(Score, KeepsEveryNoteExactly) {
  std::uint32_t seed = 12345;
  std::vector<Track> tracks;
  std::vector<std::vector<score::Note>> expected;
  for (std::uint8_t part = 0; part < 5u; ++part) {
    Track t;
    t.name = "Part" + std::to_string(part);
    std::vector<score::Note> notes;
    std::uint32_t tick = Next(&seed) % 700u;
    for (int i = 0; i < 260; ++i) {
      const std::uint32_t length = 1u + Next(&seed) % (i % 50 == 0 ? 30000u : 400u);
      const auto key = static_cast<std::uint8_t>(Next(&seed) % 128u);
      const auto velocity = static_cast<std::uint8_t>(1u + Next(&seed) % 127u);
      t.Note(tick, length, part, key, velocity);
      notes.push_back({tick * 2u, length * 2u, key, velocity});
      tick += length + Next(&seed) % 300u;  // never two of one key at once
    }
    t.Send(notes[3].tick / 2u, {static_cast<std::uint8_t>(0xE0u | part), 0, 96});  // bend up a semitone
    tracks.push_back(t);
    expected.push_back(notes);
  }
  Song s;
  score::BuildReport report{};
  const Bytes midi = Midi(tracks);
  SND_REQUIRE_EQ(Build(Desc(midi), &s, &report), SND_OK);
  SND_CHECK_EQ(report.detail, 0u);
  SND_CHECK_EQ(report.bytes, s.data.size());
  SND_REQUIRE_EQ(s.score->partCount, 5u);
  for (std::uint32_t p = 0; p < 5u; ++p) {
    const score::Part& part = s.score->parts[p];
    SND_CHECK_EQ(std::string(part.name), "Part" + std::to_string(p));
    SND_REQUIRE_EQ(part.noteCount, expected[p].size());
    for (std::uint32_t i = 0; i < part.noteCount; ++i) {
      const score::Note& a = s.score->notes[part.firstNote + i];
      const score::Note& b = expected[p][i];
      SND_REQUIRE(a.tick == b.tick && a.length == b.length && a.key == b.key && a.velocity == b.velocity);
    }
    SND_REQUIRE_EQ(part.controlCount, 1u);
    SND_CHECK_EQ(s.score->controls[part.firstControl].value, score::kBendCentre + 25u);  // 100 cents
  }
}

SND_TEST(Score, ReadsPedalProgramVolumeMarkersAndTempo) {
  Track meta, t;
  meta.Send(0, {0xFF, 0x51, 3, 0x09, 0x27, 0xC0});  // 100 BPM
  meta.Send(0, {0xFF, 0x58, 4, 3, 2, 24, 8});       // 3/4
  meta.Meta(3u * kPpq, 6, "loopStart");
  meta.Meta(12u * kPpq, 6, "loop_end");
  t.name = "Piano";
  t.Send(0, {0xC0, 5});
  t.Send(0, {0xB0, 7, 90});
  t.Send(0, {0xB0, 10, 20});
  t.Send(0, {0xB0, 64, 127});
  t.Note(0, 100, 0, 60, 80);
  t.Send(2u * kPpq, {0xB0, 64, 0});
  t.Note(4u * kPpq, 100, 0, 62, 80);
  t.Note(20u * kPpq, 100, 0, 64, 80);  // after the loop's end: not heard, not kept
  const Song s = Built(Midi({meta, t}));
  SND_REQUIRE(s.score != nullptr);
  SND_REQUIRE_EQ(s.score->noteCount, 2u);
  SND_CHECK_EQ(s.score->notes[0].length, 2u * 960u);  // held by the pedal
  SND_CHECK_EQ(s.score->parts[0].program, 5);
  SND_CHECK_EQ(s.score->parts[0].volume, 90);
  score::Info info{};
  SND_REQUIRE_EQ(score::GetInfo(s.score, &info), SND_OK);
  SND_CHECK_EQ(info.loop_start_tick, 3u * 960u);
  SND_CHECK_EQ(info.loop_end_tick, 12u * 960u);
  SND_CHECK_NEAR(info.seconds, 12.0 * 0.6, 1.0e-3);
  score::PartInfo part{};
  SND_REQUIRE_EQ(score::GetPart(s.score, 0, &part), SND_OK);
  SND_CHECK_NEAR(part.pan, (20.0 - 64.0) / 63.0, 1.0e-6);
}

SND_TEST(Score, NeverGivesDataOverTheLimit) {
  std::uint32_t seed = 99;
  const auto noise = [&](int notes, std::uint32_t grid) {
    Track t;
    t.name = "Noise";
    std::uint32_t tick = 0;
    for (int i = 0; i < notes; ++i) {
      t.Note(tick, grid, 0, static_cast<std::uint8_t>(30u + Next(&seed) % 60u), static_cast<std::uint8_t>(1u + Next(&seed) % 127u));
      tick += grid + Next(&seed) % 97u;
    }
    return Midi({t});
  };
  Song s;
  score::BuildReport report{};
  const Bytes medium = noise(4300, 11);
  score::BuildDesc d = Desc(medium);
  d.auto_reduce = 0;
  s.data.assign(SND_SCORE_MAX_BYTES, 0);
  std::size_t bytes = 777;
  SND_CHECK_EQ(score::BuildFromMidi(d, s.data.data(), s.data.size(), &bytes, &report), SND_ERR_LIMIT_REACHED);
  SND_CHECK_EQ(bytes, std::size_t{777});
  SND_CHECK(report.bytes > SND_SCORE_MAX_BYTES);
  SND_CHECK_EQ(report.notes, 4300u);
  d.auto_reduce = 1;  // coarser steps make it fit
  SND_REQUIRE_EQ(Build(d, &s, &report), SND_OK);
  SND_CHECK(report.detail > 0u && s.data.size() <= SND_SCORE_MAX_BYTES);
  const Bytes large = noise(20000, 11);
  SND_CHECK_EQ(Build(Desc(large), &s, &report), SND_ERR_LIMIT_REACHED);
  SND_CHECK_EQ(report.detail, SND_SCORE_MAX_DETAIL);
  const Bytes over(SND_SCORE_MAX_BYTES + 1u, 0);
  SND_CHECK_EQ(score::Bytes(over.data(), over.size()), std::size_t{0});
  s.data = over;
  SND_CHECK_EQ(Load(&s), SND_ERR_LIMIT_REACHED);
}

SND_TEST(Score, RefusesDamagedData) {
  const Song good = Built(FourBars());
  SND_REQUIRE(good.score != nullptr);
  for (std::size_t i = 0; i < good.data.size(); ++i) {
    Song bad;
    bad.data = good.data;
    bad.data[i] ^= static_cast<std::uint8_t>(1u << (i % 8u));
    SND_CHECK_NE(Load(&bad), SND_OK);
    bad.data.assign(good.data.begin(), good.data.begin() + static_cast<std::ptrdiff_t>(i));
    if (!bad.data.empty()) SND_CHECK_NE(Load(&bad), SND_OK);
  }
}

// With a checksum that fits, whatever is loaded must at least be safe to play.
SND_TEST(Score, SurvivesForgedData) {
  const auto crc = [](const Bytes& d) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < d.size(); ++i) {
      if (i >= 28u && i < 32u) continue;
      c ^= d[i];
      for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
  };
  const Song good = Built(FourBars());
  SND_REQUIRE(good.score != nullptr);
  std::uint32_t seed = 4242, loaded = 0;
  for (int round = 0; round < 400; ++round) {
    Song s;
    s.data = good.data;
    for (std::uint32_t k = 0; k < 1u + Next(&seed) % 4u; ++k) {
      s.data[4u + Next(&seed) % (s.data.size() - 4u)] = static_cast<std::uint8_t>(Next(&seed));
    }
    s.data[4] = 1;
    const std::uint32_t c = crc(s.data);
    for (std::uint32_t k = 0; k < 4u; ++k) s.data[28u + k] = static_cast<std::uint8_t>(c >> (8u * k));
    const std::size_t need = score::Bytes(s.data.data(), s.data.size());
    if (need == 0u || need > 4u << 20) continue;
    if (Load(&s) != SND_OK) continue;
    ++loaded;
    if (loaded % 8u != 0u) continue;
    Player p;
    if (Start(s, &p, 8, 16) != SND_OK) continue;
    for (const float v : Render(p.p, 6000)) SND_REQUIRE(std::isfinite(v) && std::fabs(v) <= 1.0f);
  }
  SND_CHECK(loaded > 20u);
}

SND_TEST(Score, RefusesBadMidi) {
  Song s;
  const Bytes good = FourBars();
  std::uint32_t seed = 7;
  for (int round = 0; round < 1500; ++round) {  // must not crash; the result may be anything
    Bytes bad = good;
    for (int k = 0; k < 3; ++k) bad[Next(&seed) % bad.size()] = static_cast<std::uint8_t>(Next(&seed));
    if (round % 3 == 0) bad.resize(Next(&seed) % bad.size());
    if (round % 100 == 0) (void)Build(Desc(bad), &s);
    else {
      std::size_t bytes = 0;
      std::uint8_t small[8];
      (void)score::BuildFromMidi(Desc(bad), small, sizeof small, &bytes, nullptr);
    }
  }
  Bytes smpte = good;
  smpte[12] = 0xE7;
  SND_CHECK_EQ(Build(Desc(smpte), &s), SND_ERR_UNSUPPORTED);
  Bytes two = good;
  two[9] = 2;
  SND_CHECK_EQ(Build(Desc(two), &s), SND_ERR_UNSUPPORTED);
  Track empty;
  empty.name = "Nothing";
  const Bytes silent = Midi({empty});
  SND_CHECK_EQ(Build(Desc(silent), &s), SND_ERR_NOT_FOUND);
  score::BuildDesc d = Desc(good);
  d.acoustics.width_m = std::nanf("");
  SND_CHECK_EQ(Build(d, &s), SND_ERR_INVALID_ARGUMENT);
}

SND_TEST(Score, ManyTracksFoldIntoChannelsAndNamesStayUnique) {
  std::vector<Track> tracks;
  for (std::uint32_t i = 0; i < 40u; ++i) {
    Track t;
    t.name = "Same";
    t.Note(i * kPpq, kPpq, static_cast<std::uint8_t>(i % 5u), 60, 90);
    tracks.push_back(t);
  }
  const Song folded = Built(Midi(tracks));
  SND_REQUIRE(folded.score != nullptr);
  SND_CHECK_EQ(folded.score->partCount, 5u);
  SND_CHECK_EQ(folded.score->noteCount, 40u);
  tracks.resize(3);
  const Song named = Built(Midi(tracks));
  SND_REQUIRE(named.score != nullptr);
  SND_CHECK_EQ(std::string(named.score->parts[2].name), std::string("Same 3"));
  SND_CHECK_EQ(score::FindPart(named.score, snd_hash_id("Same 2")), 1u);
}

// ---------------------------------------------------------------------------
// Time line
// ---------------------------------------------------------------------------
SND_TEST(Score, GridFollowsSignaturesAndLoops) {
  Track t;
  t.name = "A";
  t.Send(0, {0xFF, 0x58, 4, 4, 2, 24, 8});
  t.Send(8u * kPpq, {0xFF, 0x58, 4, 3, 2, 24, 8});  // two bars of 4/4, then 3/4
  t.Meta(4u * kPpq, 6, "loopStart");
  t.Meta(17u * kPpq, 6, "loopEnd");                 // bars start at beats 0 4 8 11 14
  t.Note(0, 17u * kPpq, 0, 60, 90);
  const Song s = Built(Midi({t}));
  SND_REQUIRE(s.score != nullptr);
  const auto grid = [&](double beat, snd_score_timing timing, std::uint32_t count) {
    return score::NextGrid(*s.score, beat * 960.0, timing, count) / 960.0;
  };
  SND_CHECK_NEAR(grid(1.2, SND_SCORE_NOW, 1), 1.2, 1e-9);
  SND_CHECK_NEAR(grid(1.2, SND_SCORE_BEAT, 1), 2.0, 1e-9);
  SND_CHECK_NEAR(grid(1.2, SND_SCORE_BEAT, 4), 4.0, 1e-9);
  SND_CHECK_NEAR(grid(4.0, SND_SCORE_BAR, 1), 4.0, 1e-9);
  SND_CHECK_NEAR(grid(8.5, SND_SCORE_BAR, 1), 11.0, 1e-9);
  SND_CHECK_NEAR(grid(4.5, SND_SCORE_BAR, 4), 14.0, 1e-9);  // bar 4 begins at beat 14
  SND_CHECK_NEAR(grid(0.5, SND_SCORE_LOOP, 1), 17.0, 1e-9);
  SND_CHECK_NEAR(grid(15.0, SND_SCORE_BAR, 1), 17.0, 1e-9);   // the loop point is a bar line
  SND_CHECK_NEAR(grid(18.0, SND_SCORE_BAR, 1), 21.0, 1e-9);   // = beat 5 of the song -> 8
  SND_CHECK_NEAR(grid(18.0, SND_SCORE_LOOP, 1), 30.0, 1e-9);  // passes of 13 beats
}

SND_TEST(Score, LoopsForeverWithEveryNote) {
  const Song s = Built(FourBars());
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  (void)Render(p.p, 3u * 8u * kFs - 100u);
  score::PlayerStats stats{};
  SND_REQUIRE_EQ(score::GetStats(p.p, &stats), SND_OK);
  SND_CHECK_EQ(stats.notes_started, std::uint64_t{3u * (16u + 4u + 1u)});
  score::Position at{};
  SND_REQUIRE_EQ(score::GetPosition(p.p, &at), SND_OK);
  SND_CHECK_EQ(at.bar, 3u);
  SND_CHECK_NEAR(at.elapsed_beats, 48.0, 0.01);
}

SND_TEST(Score, ASongWithoutLoopFinishes) {
  const Song s = Built(FourBars(), 0, SND_SCORE_ROOM_HALL, 0);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  (void)Render(p.p, 7u * kFs);
  score::PlayerStats stats{};
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.finished, 0u);
  (void)Render(p.p, 12u * kFs);
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.finished, 1u);
  SND_CHECK_EQ(stats.active_voices, 0u);
}

// ---------------------------------------------------------------------------
// Parts as stems
// ---------------------------------------------------------------------------
SND_TEST(ScoreParts, JoinOnTheBarLine) {
  const Song s = Built(FourBars(), 1u << 2);  // only the pad plays at first
  Player with, without;
  SND_REQUIRE_EQ(Start(s, &with), SND_OK);
  SND_REQUIRE_EQ(Start(s, &without), SND_OK);
  (void)Render(with.p, 30000);
  (void)Render(without.p, 30000);
  snd_score_slot slot = 0;
  SND_REQUIRE_EQ(score::AddPart(with.p, s.score, 0, 1.0f, SND_SCORE_BAR, 1, 0.0f, &slot), SND_OK);
  SND_CHECK_EQ(score::SlotState(with.p, slot), SND_SCORE_SLOT_PENDING);
  std::vector<float> a = Render(with.p, 96000), b = Render(without.p, 96000);
  SND_CHECK_EQ(score::SlotState(with.p, slot), SND_SCORE_SLOT_PLAYING);
  for (std::size_t i = 0; i < a.size(); ++i) a[i] -= b[i];
  const std::size_t first = FirstSound(a);  // bar 1 is at frame 96000; the limiter looks 32 frames ahead
  SND_CHECK_MSG(first >= 66000u && first < 66000u + 80u, "the part starts at frame %zu", first);
}

SND_TEST(ScoreParts, LeaveOnTheBarLineAndFreeTheirSlot) {
  const Song s = Built(FourBars(), 1u << 0);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  (void)Render(p.p, 10000);
  const snd_score_slot slot = Find(p, "Tick");
  SND_REQUIRE(slot != 0u);
  SND_REQUIRE_EQ(score::RemovePart(p.p, slot, SND_SCORE_BAR, 2, 0.0f), SND_OK);
  SND_CHECK_EQ(Find(p, "Tick"), 0u);
  SND_CHECK_EQ(score::RemovePart(p.p, slot, SND_SCORE_NOW, 1, 0.0f), SND_ERR_INVALID_HANDLE);
  (void)Render(p.p, 2u * 96000u - 10000u - 4000u);
  score::PlayerStats stats{};
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.notes_started, std::uint64_t{8});  // both bars were played to the end
  (void)Render(p.p, 4u * 96000u);
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.notes_started, std::uint64_t{8});
  SND_CHECK_EQ(score::SlotState(p.p, slot), SND_SCORE_SLOT_NONE);
  SND_CHECK_EQ(stats.playing_parts, 0u);
  SND_CHECK(Peak(Render(p.p, 4800)) < 1.0e-9f);
}

SND_TEST(ScoreParts, FadeAndMuteAndComeBack) {
  const Song s = Built(FourBars(), 1u << 2);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  const float full = Peak(Render(p.p, 48000), 24000);
  const snd_score_slot slot = Find(p, "Pad");
  SND_REQUIRE_EQ(score::SetPartGain(p.p, slot, 0.0f, SND_SCORE_NOW, 1, 2.0f), SND_OK);  // over 1 s
  const std::vector<float> fade = Render(p.p, 96000);
  SND_CHECK_NEAR(Peak(fade, 21600, 26400) / full, 0.5, 0.08);
  SND_CHECK(Peak(fade, 52000) < 1.0e-5f);
  SND_CHECK_EQ(score::SlotState(p.p, slot), SND_SCORE_SLOT_PLAYING);
  score::PlayerStats stats{};
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.active_voices, 0u);  // a muted part costs nothing
  SND_REQUIRE_EQ(score::SetPartGain(p.p, slot, 1.0f, SND_SCORE_NOW, 1, 0.0f), SND_OK);
  SND_CHECK_NEAR(Peak(Render(p.p, 24000), 12000) / full, 1.0, 0.05);  // the held note is taken up again
}

SND_TEST(ScoreParts, AChangeOfMindBeforeTheBarLine) {
  const Song s = Built(FourBars(), 1u << 2);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p, 0, 2), SND_OK);
  (void)Render(p.p, 1000);
  snd_score_slot slot = 0, other = 0;
  SND_REQUIRE_EQ(score::AddPart(p.p, s.score, 0, 1.0f, SND_SCORE_BAR, 1, 0.0f, &slot), SND_OK);
  SND_CHECK_EQ(score::AddPart(p.p, s.score, 1, 1.0f, SND_SCORE_BAR, 1, 0.0f, &other), SND_ERR_LIMIT_REACHED);  // 2 slots
  (void)Render(p.p, 1000);
  SND_REQUIRE_EQ(score::RemovePart(p.p, slot, SND_SCORE_NOW, 1, 0.0f), SND_OK);
  (void)Render(p.p, 1000);
  SND_CHECK_EQ(score::SlotState(p.p, slot), SND_SCORE_SLOT_NONE);
  SND_CHECK_EQ(score::AddPart(p.p, s.score, 1, 1.0f, SND_SCORE_NOW, 1, 0.0f, &other), SND_OK);
  SND_CHECK_NE(other, slot);
  (void)Render(p.p, 96000);
  score::PlayerStats stats{};
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.notes_started, std::uint64_t{2});  // the pad and one bass note, no ticks
}

SND_TEST(ScoreParts, PartsOfAnotherScoreKeepTheirOwnLoop) {
  const Song s = Built(FourBars(), 1u << 2);
  Track t;
  t.name = "Layer";
  t.Send(0, {0xFF, 0x51, 3, 0x03, 0xD0, 0x90});  // its own tempo does not matter here
  for (std::uint32_t b = 0; b < 12u; ++b) t.Note(b * kPpq, kPpq / 2u, 0, 76, 100);  // 3 bars against 4
  const Song layer = Built(Midi({t}));
  SND_REQUIRE(layer.score != nullptr);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  SND_REQUIRE_EQ(score::AddPart(p.p, layer.score, 0, 1.0f, SND_SCORE_NOW, 1, 0.0f, nullptr), SND_OK);
  (void)Render(p.p, 2u * 8u * kFs - 100u);  // 32 beats
  score::PlayerStats stats{};
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.notes_started, std::uint64_t{2u + 32u});
}

SND_TEST(ScoreParts, ManyRandomChangesStayInOrder) {
  const Song s = Built(FourBars(), 0, SND_SCORE_ROOM_CHAMBER);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p, 12, 6), SND_OK);
  std::uint32_t seed = 2024;
  std::vector<snd_score_slot> slots;
  for (int i = 0; i < 1500; ++i) {
    const auto timing = static_cast<snd_score_timing>(Next(&seed) % 4u);
    const float fade = static_cast<float>(Next(&seed) % 3u) * 0.5f;
    const std::uint32_t what = Next(&seed) % 5u;
    snd_score_slot slot = slots.empty() ? 0u : slots[Next(&seed) % slots.size()];
    if (what < 2u && score::AddPart(p.p, s.score, Next(&seed) % 3u, 0.8f, timing, 1, fade, &slot) == SND_OK) slots.push_back(slot);
    if (what == 2u) (void)score::RemovePart(p.p, slot, timing, 1, fade);
    if (what == 3u) (void)score::SetPartGain(p.p, slot, static_cast<float>(Next(&seed) % 2u), timing, 1, fade);
    if (what == 4u && i % 50 == 0) {
      score::Acoustics room{};
      score::RoomPreset(Next(&seed) % 6u, &room);
      SND_CHECK_EQ(score::SetAcoustics(p.p, room), SND_OK);
    }
    for (const float v : Render(p.p, 1u + Next(&seed) % 4000u)) SND_REQUIRE(std::isfinite(v) && std::fabs(v) <= 0.9f);
  }
  for (const snd_score_slot slot : slots) (void)score::RemovePart(p.p, slot, SND_SCORE_NOW, 1, 0.0f);
  for (const char* name : {"Tick", "Low", "Pad"}) {
    for (snd_score_slot slot = Find(p, name); slot != 0u; slot = Find(p, name)) {
      SND_REQUIRE_EQ(score::RemovePart(p.p, slot, SND_SCORE_NOW, 1, 0.0f), SND_OK);
    }
  }
  (void)Render(p.p, 25u * kFs);
  score::PlayerStats stats{};
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.playing_parts, 0u);  // nothing is stuck
  SND_CHECK_EQ(stats.active_voices, 0u);
}

// ---------------------------------------------------------------------------
// Sound
// ---------------------------------------------------------------------------
SND_TEST(ScoreSound, SameForAnyBlockSizeAndSafeForRealTime) {
  const Song s = Built(FourBars(), 0, SND_SCORE_ROOM_HALL);
  Player reference;
  SND_REQUIRE_EQ(Start(s, &reference), SND_OK);
  const std::vector<float> expected = Render(reference.p, 60000, 60000);
  SND_CHECK(Peak(expected) > 0.05f);
  for (const std::uint32_t block : {1u, 7u, 64u, 480u, 1024u}) {
    Player p;
    SND_REQUIRE_EQ(Start(s, &p), SND_OK);
    std::vector<float> l(60000), r(60000);
    {
      SND_RT_SCOPE();
      for (std::uint32_t at = 0; at < 60000u; at += block) {
        score::RenderPlayer(p.p, l.data() + at, r.data() + at, std::min(block, 60000u - at));
      }
    }
    bool same = true;
    for (std::uint32_t i = 0; i < 60000u; ++i) same = same && l[i] == expected[2u * i] && r[i] == expected[2u * i + 1u];
    SND_CHECK_MSG(same, "block size %u", block);
  }
}

SND_TEST(ScoreSound, EveryToneSpeaksAndEnds) {
  for (std::uint32_t program = 0; program <= 128u; ++program) {  // 128: the drum kit
    Track t;
    t.name = "T";
    const std::uint8_t ch = program == 128u ? 9 : 0;
    t.Send(0, {static_cast<std::uint8_t>(0xC0u | ch), static_cast<std::uint8_t>(program & 127u)});
    static constexpr std::uint8_t kKeys[] = {0, 36, 49, 60, 81, 100, 127};
    for (std::uint32_t i = 0; i < 7u; ++i) t.Note(i * kPpq / 2u, kPpq / 3u, ch, kKeys[i], static_cast<std::uint8_t>(30u + 16u * i));
    const Song s = Built(Midi({t}), 0, SND_SCORE_ROOM_DRY, 0);
    SND_REQUIRE(s.score != nullptr);
    Player p;
    SND_REQUIRE_EQ(Start(s, &p), SND_OK);
    const std::vector<float> x = Render(p.p, 2u * kFs);
    for (const float v : x) SND_REQUIRE(std::isfinite(v));
    SND_CHECK_MSG(Peak(x) > 0.02f && Peak(x) <= 0.9f, "program %u: peak %f", program, static_cast<double>(Peak(x)));
    (void)Render(p.p, 14u * kFs);
    score::PlayerStats stats{};
    score::GetStats(p.p, &stats);
    SND_CHECK_MSG(stats.active_voices == 0u, "program %u: %u voices left", program, stats.active_voices);
  }
}

SND_TEST(ScoreSound, VoiceLimitHolds) {
  Track t;
  t.name = "Cluster";
  for (std::uint8_t k = 0; k < 60u; ++k) t.Note(k, 4u * kPpq, 0, static_cast<std::uint8_t>(30u + k), 100);
  const Song s = Built(Midi({t}));
  Player p;
  SND_REQUIRE_EQ(Start(s, &p, 10), SND_OK);
  (void)Render(p.p, 24000);
  score::PlayerStats stats{};
  score::GetStats(p.p, &stats);
  SND_CHECK_EQ(stats.active_voices, 10u);
  SND_CHECK_EQ(stats.voices_stolen, std::uint64_t{50});
}

SND_TEST(ScoreSound, ReverberationDecaysAsTheRoomSays) {
  for (const float rt : {0.1f, 1.0f, 2.0f, 12.0f}) {
    for (const float size : {2.0f, 12.0f, 60.0f}) {
      score::Acoustics room{size, size, size, rt, rt, rt, 1.0f, 1.0f};
      std::vector<float> memory(score::LateReverb::TotalFrames(48000.0f));
      auto late = std::make_unique<score::LateReverb>();
      late->Bind(memory.data(), 48000.0f);
      late->Configure(room);
      std::uint32_t seed = 5;
      const auto run = [&](double seconds, bool sound) {
        const auto chunks = static_cast<std::uint32_t>(seconds * 48000.0 / score::kChunk);
        double energy = 0.0;
        for (std::uint32_t c = 0; c < chunks; ++c) {
          float in[2][score::kChunk] = {}, out[2][score::kChunk] = {};
          for (std::uint32_t i = 0; sound && i < score::kChunk; ++i) {
            in[0][i] = static_cast<float>(static_cast<std::int32_t>(Next(&seed))) / 2147483648.0f;
            in[1][i] = static_cast<float>(static_cast<std::int32_t>(Next(&seed))) / 2147483648.0f;
          }
          late->Render(in[0], in[1], 1.0f, 1.0f, out[0], out[1]);
          for (std::uint32_t i = 0; i < score::kChunk; ++i) {
            SND_CHECK(std::isfinite(out[0][i]) && std::fabs(out[0][i]) < 20.0f);
            energy += static_cast<double>(out[0][i]) * out[0][i];
          }
        }
        return 10.0 * std::log10(energy / (static_cast<double>(chunks) * score::kChunk) + 1e-30);
      };
      (void)run(std::min(2.0 * static_cast<double>(rt), 6.0) + 0.3, true);
      if (rt < 1.0f || rt > 2.0f) continue;
      (void)run(0.1, false);
      const double early = run(0.1, false);
      (void)run(0.4 * static_cast<double>(rt) - 0.1, false);
      const double later = run(0.1, false);
      SND_CHECK_MSG(std::fabs((early - later) - 24.0) < 4.0, "rt60 %f size %f: %f dB", static_cast<double>(rt),
                    static_cast<double>(size), early - later);
    }
  }
}

SND_TEST(ScoreSound, TheRoomChangesTheSound) {
  Player hall, dry;
  // The organ: it stops the moment it is let go.
  const Song a = Built(FourBars(), 4u, SND_SCORE_ROOM_HALL, 0), b = Built(FourBars(), 4u, SND_SCORE_ROOM_DRY, 0);
  SND_REQUIRE_EQ(Start(a, &hall), SND_OK);
  SND_REQUIRE_EQ(Start(b, &dry), SND_OK);
  const std::vector<float> x = Render(hall.p, 9u * kFs), y = Render(dry.p, 9u * kFs);
  SND_CHECK(Peak(x, 8u * kFs + 24000u) > 1.0e-3f);  // the hall rings on
  SND_CHECK(Peak(y, 8u * kFs + 24000u) < 1.0e-4f);
}

// ---------------------------------------------------------------------------
// Interface
// ---------------------------------------------------------------------------
SND_TEST(ScoreApi, RejectsBadArguments) {
  const Song s = Built(FourBars());
  score::PlayerDesc d{};
  SND_CHECK_EQ(score::PlayerBytes(d), std::size_t{0});
  d.sample_rate = kFs;
  std::vector<unsigned char> memory(score::PlayerBytes(d));
  snd_score_player* p = nullptr;
  SND_CHECK_EQ(score::InitPlayer(memory.data(), 100, d, s.score, &p), SND_ERR_OUT_OF_BUDGET);
  SND_CHECK_EQ(score::InitPlayer(memory.data(), memory.size(), d, nullptr, &p), SND_ERR_INVALID_ARGUMENT);
  d.max_slots = 2;
  SND_CHECK_EQ(score::InitPlayer(memory.data(), memory.size(), d, s.score, &p), SND_ERR_LIMIT_REACHED);
  d.max_slots = 0;
  SND_REQUIRE_EQ(score::InitPlayer(memory.data(), memory.size(), d, s.score, &p), SND_OK);
  SND_CHECK_EQ(score::AddPart(p, s.score, 3, 1.0f, SND_SCORE_NOW, 1, 0.0f, nullptr), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(score::AddPart(p, s.score, 0, std::nanf(""), SND_SCORE_NOW, 1, 0.0f, nullptr), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(score::AddPart(p, s.score, 0, 1.0f, 4u, 1, 0.0f, nullptr), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(score::RemovePart(p, 0, SND_SCORE_NOW, 1, 0.0f), SND_ERR_INVALID_HANDLE);
  SND_CHECK_EQ(score::SetTempoScale(p, 0.0f), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(score::SlotState(nullptr, 1), SND_SCORE_SLOT_NONE);
}

SND_TEST(ScoreApi, TempoScaleKeepsThePitchAndChangesTheTime) {
  const Song s = Built(FourBars());
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  SND_REQUIRE_EQ(score::SetTempoScale(p.p, 1.5f), SND_OK);
  (void)Render(p.p, kFs);
  score::Position at{};
  score::GetPosition(p.p, &at);
  SND_CHECK_NEAR(at.elapsed_beats, 3.0, 0.01);
}

SND_TEST(ScoreApi, CallbackChannelsAndRate) {
  const Song s = Built(FourBars());
  Player a, b;
  SND_REQUIRE_EQ(Start(s, &a), SND_OK);
  SND_REQUIRE_EQ(Start(s, &b), SND_OK);
  const std::vector<float> stereo = Render(a.p, 4000);
  std::vector<float> mono(4000, 9.0f);
  float* out[1] = {mono.data()};
  snd_render_context ctx{};
  ctx.sample_rate = 44100;
  score::kPlayerSynthCallback(b.p, out, 1, 4000, &ctx);
  for (const float v : mono) SND_REQUIRE(v == 0.0f);
  ctx.sample_rate = kFs;  // the song has not moved meanwhile
  score::kPlayerSynthCallback(b.p, out, 1, 4000, &ctx);
  for (std::size_t i = 0; i < mono.size(); ++i) SND_REQUIRE(mono[i] == 0.5f * (stereo[2u * i] + stereo[2u * i + 1u]));
}

// The way a game plays it: snd_play_synth on a running system.
SND_TEST(ScoreApi, PlaysThroughTheRuntime) {
  const Song s = Built(FourBars(), 0, SND_SCORE_ROOM_HALL);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  snd_config cfg;
  snd_config_init(&cfg);
  cfg.output_kind = SND_OUTPUT_MANUAL;
  snd_system* sys = nullptr;
  SND_REQUIRE_EQ(snd_create(&cfg, nullptr, nullptr, &sys), SND_OK);
  snd_synth_desc d{};
  d.callback = score::kPlayerSynthCallback;
  d.user = p.p;
  d.channels = 2;
  d.mode = SND_SYNTH_BUFFERED;
  d.volume = 1.0f;
  const snd_playback_handle playback = snd_play_synth(sys, &d, snd_emitter_handle{}, nullptr);
  SND_REQUIRE(playback.value != 0u);
  float peak = 0.0f;
  for (int i = 0; i < 4000 && peak < 0.02f; ++i) {
    snd_update(sys);
    snd_advance_output(sys, 1, nullptr, 0);
    std::this_thread::sleep_for(std::chrono::microseconds(500));  // BUFFERED: another thread draws the sound
    snd_meter meter{};
    if (snd_get_meter(sys, SND_ID_NONE, &meter) == SND_OK) peak = std::max(peak, meter.peak[0]);
  }
  SND_CHECK_MSG(peak >= 0.02f, "peak %f", static_cast<double>(peak));
  SND_CHECK_EQ(score::RemovePart(p.p, Find(p, "Tick"), SND_SCORE_BEAT, 1, 0.0f), SND_OK);
  snd_destroy(sys);
}

// ---------------------------------------------------------------------------
// Modelled instruments
// ---------------------------------------------------------------------------
namespace {
std::vector<float> Line(std::uint8_t program, const std::vector<std::vector<std::uint32_t>>& notes, float seconds) {
  Track t;
  t.name = "Line";
  t.Send(0, {0xC0, program});
  for (const auto& n : notes) t.Note(n[0], n[1], 0, static_cast<std::uint8_t>(n[2]), 100);
  const Song s = Built(Midi({t}), 0, SND_SCORE_ROOM_DRY, 0);
  Player p;
  if (s.score == nullptr || Start(s, &p) != SND_OK) return {};
  return Render(p.p, static_cast<std::uint32_t>(seconds * kFs));
}
float Rms(const std::vector<float>& x, float from, float to) {
  double sum = 0.0;
  std::size_t n = 0;
  for (std::size_t i = static_cast<std::size_t>(from * kFs) * 2u; i < static_cast<std::size_t>(to * kFs) * 2u && i < x.size(); ++i, ++n) {
    sum += static_cast<double>(x[i]) * static_cast<double>(x[i]);
  }
  return n > 0u ? static_cast<float>(std::sqrt(sum / static_cast<double>(n))) : 0.0f;
}
}  // namespace

// 120 BPM: a beat is 0.5 s, 960 ticks a second.
SND_TEST(ScoreInstruments, NoTwoNotesOfAnInstrumentAreTheSame) {
  for (const std::uint8_t program : {std::uint8_t{0}, std::uint8_t{40}, std::uint8_t{48}, std::uint8_t{60}, std::uint8_t{73}}) {
    const auto x = Line(program, {{0, 480, 67}, {3840, 480, 67}}, 8.0f);
    SND_REQUIRE(!x.empty());
    const std::size_t second = std::size_t{4u} * kFs * 2u;
    double apart = 0.0, power = 0.0;
    for (std::size_t i = 0; i < kFs; ++i) {
      const double d = static_cast<double>(x[i]) - static_cast<double>(x[i + second]);
      apart += d * d;
      power += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    }
    SND_CHECK(power > 0.0);
    SND_CHECK(apart > 1.0e-3 * power);
  }
}

SND_TEST(ScoreInstruments, HeldNotesWander) {  // the level of a held note is never still, and never runs away
  for (const std::uint8_t program : {std::uint8_t{40}, std::uint8_t{48}, std::uint8_t{68}}) {
    const auto x = Line(program, {{0, 9600, 69}}, 10.0f);
    float least = 1.0e9f, most = 0.0f;
    for (float t = 1.5f; t < 9.0f; t += 0.1f) {
      const float r = Rms(x, t, t + 0.1f);
      least = std::min(least, r);
      most = std::max(most, r);
    }
    SND_CHECK(most > 1.05f * least);
    SND_CHECK(least > 0.0f && most < 6.0f * least);
  }
}

SND_TEST(ScoreInstruments, StringsSwellAndRingOut) {
  const auto x = Line(48, {{0, 2880, 69}}, 6.0f);  // three seconds
  SND_CHECK(Rms(x, 0.9f, 1.6f) > 1.25f * Rms(x, 0.08f, 0.2f));
  const float held = Rms(x, 2.0f, 2.9f);
  SND_CHECK(Rms(x, 3.1f, 3.2f) > 0.1f * held);  // still there after the bow has left
  SND_CHECK(Rms(x, 5.0f, 6.0f) < 0.003f * held);
}

// CC 11 on a held note: louder, and brighter than volume alone would make it.
SND_TEST(ScoreInstruments, ACrescendoBrightensTheTone) {
  Track t;
  t.name = "Line";
  t.Send(0, {0xC0, 48});
  for (std::uint32_t i = 0; i <= 32u; ++i) t.Send(i * 120u, {0xB0, 11, static_cast<std::uint8_t>(31u + 3u * i)});
  t.Note(0, 5760, 0, 67, 100);
  const Song s = Built(Midi({t}), 0, SND_SCORE_ROOM_DRY, 0);
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  const std::vector<float> x = Render(p.p, 6u * kFs);
  const auto rough = [&](float from, float to) {  // share of the high end: differences against the signal
    std::vector<float> d(x.size(), 0.0f);
    for (std::size_t i = 2; i < x.size(); ++i) d[i] = x[i] - x[i - 2u];
    return Rms(d, from, to) / Rms(x, from, to);
  };
  SND_CHECK(Rms(x, 4.5f, 5.5f) > 3.0f * Rms(x, 0.8f, 1.3f));
  SND_CHECK(rough(4.5f, 5.5f) > 1.05f * rough(0.8f, 1.3f));
}

SND_TEST(ScoreInstruments, SlursHaveNoGap) {
  const auto x = Line(40, {{0, 960, 69}, {960, 960, 71}, {1920, 960, 72}}, 4.0f);
  const float held = Rms(x, 0.6f, 0.95f);
  for (float t = 0.9f; t < 2.6f; t += 0.02f) SND_CHECK(Rms(x, t, t + 0.03f) > 0.25f * held);
  // The same with air between the notes does break off.
  const auto y = Line(40, {{0, 240, 69}, {960, 240, 71}, {1920, 240, 72}}, 4.0f);
  SND_CHECK(Rms(y, 0.8f, 0.95f) < 0.1f * Rms(y, 0.1f, 0.2f));
}

SND_TEST(ScoreInstruments, EveryProgramStaysFiniteAcrossTheKeys) {
  for (std::uint32_t program = 0; program < 128u; ++program) {
    const auto x = Line(static_cast<std::uint8_t>(program), {{0, 200, 12}, {100, 200, 36}, {200, 200, 60}, {300, 200, 84}, {400, 200, 108}, {500, 200, 127}}, 1.0f);
    SND_REQUIRE(!x.empty());
    bool finite = true;
    for (const float v : x) finite = finite && std::isfinite(v) && std::fabs(v) <= 1.0f;
    SND_CHECK(finite);
    SND_CHECK(Peak(x) > 1.0e-3f);
  }
}

// ---------------------------------------------------------------------------
// From song to song
// ---------------------------------------------------------------------------
namespace {
// One held organ note of `bars` bars at `bpm`.
Song Drone(const char* name, std::uint8_t key, std::uint32_t bpm, std::uint32_t bars, std::uint32_t loop) {
  const std::uint32_t us = 60000000u / bpm;
  Track t;
  t.name = name;
  t.Send(0, {0xFF, 0x51, 3, static_cast<std::uint8_t>(us >> 16), static_cast<std::uint8_t>(us >> 8), static_cast<std::uint8_t>(us)});
  t.Send(0, {0xC0, 16});
  for (std::uint32_t b = 0; b < bars * 4u; ++b) t.Note(b * kPpq, kPpq / 2u, 0, key, 100);
  return Built(Midi({t}), 0, SND_SCORE_ROOM_DRY, loop);
}
score::Transition Way(const Song* bridge, snd_score_timing timing, std::uint32_t follow, std::uint32_t entry = 0) {
  score::Transition w{};
  w.bridge = bridge != nullptr ? bridge->score : nullptr;
  w.timing = timing;
  w.count = 1;
  w.follow_tempo = follow;
  w.entry_tick = entry;
  return w;
}
// Frame at which the player's song becomes `s`, rendering on; SIZE_MAX: not within `most`.
std::size_t FramesUntil(const Player& p, const Song& s, std::uint32_t most) {
  for (std::uint32_t at = 0; at < most; at += 32u) {
    if (score::CurrentSong(p.p) == s.score) return at;
    (void)Render(p.p, 32, 32);
  }
  return SIZE_MAX;
}
bool Near(std::size_t a, double b, double within) { return std::fabs(static_cast<double>(a) - b) <= within; }
}  // namespace

SND_TEST(ScoreSongs, ABridgeLeadsOverOnTheBarWithoutAGap) {
  const Song a = Drone("A", 60, 120, 4, 1), way = Drone("Way", 62, 60, 1, 0), b = Drone("B", 64, 60, 4, 1);
  Player p;
  SND_REQUIRE_EQ(Start(a, &p), SND_OK);
  (void)Render(p.p, 24000);  // half a second: a quarter of the bar
  SND_REQUIRE_EQ(score::ChangeSong(p.p, b.score, Way(&way, SND_SCORE_BAR, 0, 960)), SND_OK);
  SND_CHECK_EQ(Find(p, "A"), 0u);
  SND_CHECK(Find(p, "B") != 0u);
  SND_CHECK(Near(FramesUntil(p, way, 5u * kFs), 72000.0, 64.0));      // the bar line at 2 s
  SND_CHECK(Near(FramesUntil(p, b, 8u * kFs), 4.0 * kFs, 64.0));      // four beats at 60 BPM
  score::Position at{};
  SND_REQUIRE_EQ(score::GetPosition(p.p, &at), SND_OK);
  SND_CHECK(at.song_tick >= 960u && at.song_tick < 980u);             // the entry
  SND_CHECK_EQ(score::SlotState(p.p, Find(p, "B")), SND_SCORE_SLOT_PLAYING);
  SND_CHECK(Peak(Render(p.p, 12000)) > 0.01f);
}

SND_TEST(ScoreSongs, ABridgeTakesUpTheTempoItFinds) {
  const Song a = Drone("A", 60, 120, 4, 1), way = Drone("Way", 62, 60, 2, 0), b = Drone("B", 64, 60, 4, 1);
  double seconds[2] = {};
  for (std::uint32_t follow = 0; follow < 2u; ++follow) {
    Player p;
    SND_REQUIRE_EQ(Start(a, &p), SND_OK);
    (void)Render(p.p, 3200);
    SND_REQUIRE_EQ(score::ChangeSong(p.p, b.score, Way(&way, SND_SCORE_NOW, follow)), SND_OK);
    (void)Render(p.p, 64);
    SND_REQUIRE(score::CurrentSong(p.p) == way.score);
    seconds[follow] = static_cast<double>(FramesUntil(p, b, 20u * kFs)) / kFs;
  }
  SND_CHECK_MSG(std::fabs(seconds[0] - 8.0) < 0.01, "%f", seconds[0]);
  // From twice the speed down to its own, geometrically: 8 beats take 8 (1 - 1/2) / ln 2 s.
  SND_CHECK_MSG(std::fabs(seconds[1] - 8.0 * 0.5 / std::log(2.0)) < 0.03, "%f", seconds[1]);
}

SND_TEST(ScoreSongs, TheLastRequestWins) {
  const Song a = Drone("A", 60, 120, 4, 1), way = Drone("Way", 62, 120, 1, 0), b = Drone("B", 64, 120, 4, 1), c = Drone("C", 65, 120, 4, 1);
  Player p;
  SND_REQUIRE_EQ(Start(a, &p), SND_OK);
  (void)Render(p.p, 4800);
  SND_REQUIRE_EQ(score::ChangeSong(p.p, b.score, Way(&way, SND_SCORE_BAR, 0)), SND_OK);
  (void)Render(p.p, 4800);
  SND_REQUIRE_EQ(score::ChangeSong(p.p, c.score, Way(nullptr, SND_SCORE_BAR, 0)), SND_OK);  // before the bar
  SND_CHECK(FramesUntil(p, c, 3u * kFs) != SIZE_MAX);
  SND_CHECK_EQ(Find(p, "B"), 0u);
  SND_REQUIRE_EQ(score::ChangeSong(p.p, b.score, Way(&way, SND_SCORE_NOW, 1)), SND_OK);
  (void)Render(p.p, 4800);
  SND_REQUIRE(score::CurrentSong(p.p) == way.score);
  SND_REQUIRE_EQ(score::ChangeSong(p.p, a.score, Way(nullptr, SND_SCORE_BEAT, 0)), SND_OK);  // out of the bridge
  SND_CHECK(FramesUntil(p, a, 3u * kFs) != SIZE_MAX);
  (void)Render(p.p, 4u * kFs);
  SND_CHECK(score::CurrentSong(p.p) == a.score);
  SND_CHECK_EQ(Find(p, "B"), 0u);
  score::PlayerStats stats{};
  SND_REQUIRE_EQ(score::GetStats(p.p, &stats), SND_OK);
  SND_CHECK_EQ(stats.playing_parts, 1u);  // nothing is left over
}

SND_TEST(ScoreSongs, ManyChangesLeaveNoSlotBehindAndBlocksDoNotMatter) {
  const Song songs[3] = {Drone("A", 60, 90, 4, 1), Drone("B", 64, 150, 4, 1), Drone("C", 67, 200, 3, 1)};
  const Song way = Drone("Way", 62, 120, 1, 0);
  std::vector<float> out[2];
  for (std::uint32_t run = 0; run < 2u; ++run) {
    Player p;
    SND_REQUIRE_EQ(Start(songs[0], &p, 0, 8), SND_OK);
    std::uint32_t seed = 99;
    for (std::uint32_t i = 0; i < 60u; ++i) {
      const Song& to = songs[Next(&seed) % 3u];
      const auto when = static_cast<snd_score_timing>(Next(&seed) % 3u);
      const bool bridge = Next(&seed) % 2u != 0u;
      const snd_result r = score::ChangeSong(p.p, to.score, Way(bridge ? &way : nullptr, when, Next(&seed) % 2u));
      SND_CHECK(r == SND_OK || r == SND_ERR_LIMIT_REACHED);
      const auto x = Render(p.p, 32u * (1u + Next(&seed) % 1500u), run == 0u ? 32u : 480u);
      out[run].insert(out[run].end(), x.begin(), x.end());
    }
    (void)Render(p.p, 12u * kFs);
    score::PlayerStats stats{};
    SND_REQUIRE_EQ(score::GetStats(p.p, &stats), SND_OK);
    SND_CHECK_EQ(stats.playing_parts, 1u);
  }
  SND_CHECK(out[0] == out[1]);
}

SND_TEST(ScoreSongs, RejectsWhatCannotWork) {
  const Song a = Drone("A", 60, 120, 4, 1), way = Drone("Way", 62, 120, 1, 0);
  Player p;
  SND_REQUIRE_EQ(Start(a, &p, 0, 2), SND_OK);
  (void)Render(p.p, 64);
  SND_CHECK_EQ(score::ChangeSong(p.p, a.score, Way(&a, SND_SCORE_BAR, 0)), SND_ERR_INVALID_ARGUMENT);  // a bridge that loops
  SND_CHECK_EQ(score::ChangeSong(p.p, a.score, Way(nullptr, SND_SCORE_BAR, 0, 16u * 960u)), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_score_player_change_song(p.p, nullptr, nullptr), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(score::ChangeSong(p.p, a.score, Way(&way, SND_SCORE_BAR, 0)), SND_ERR_LIMIT_REACHED);  // needs two more slots
  SND_CHECK(Find(p, "A") != 0u);  // and then nothing has changed
}

// ---------------------------------------------------------------------------
// Voicing and instruments of the caller's own
// ---------------------------------------------------------------------------
namespace {
Song OneNote(std::uint8_t program, std::uint32_t ticks = 960) {
  Track t;
  t.name = "Line";
  t.Send(0, {0xC0, program});
  t.Note(0, ticks, 0, 72, 100);
  return Built(Midi({t}), 0, SND_SCORE_ROOM_DRY, 0);
}
std::vector<float> Voiced(const Song& s, const score::Tone* tone, std::uint32_t frames) {
  Player p;
  if (Start(s, &p) != SND_OK || score::SetTone(p.p, snd_hash_id("Line"), tone) != SND_OK) return {};
  return Render(p.p, frames);
}
score::Instrument Own(std::uint32_t program) {
  score::Instrument in{};
  in.program = program;
  in.players = 2;
  in.width = 0.3f;
  in.distance_m = 4.0f;
  in.reverb = 1.0f;
  in.key = 69.0f;
  for (std::uint32_t i = 0; i < SND_SCORE_INSTRUMENT_HARMONICS; ++i) in.harmonic_db[i] = -3.0f * static_cast<float>(i);
  for (auto& b : in.body) b[0] = 1000.0f, b[1] = 1.0f;
  for (auto& w : in.level_walk) w[0] = 1.2f, w[1] = -0.3f, w[2] = 0.4f;
  in.pitch_walk[0] = 0.9f;
  in.vibrato_hz = 5.0f;
  in.vibrato_cents = 20.0f;
  in.noise_db = -40.0f;
  in.attack_s = 0.05f;
  in.ring_s = 0.3f;
  return in;
}
}  // namespace

SND_TEST(ScoreTone, TheDefaultChangesNothing) {
  score::Tone tone;
  score::InitTone(&tone);
  for (const std::uint8_t program : {std::uint8_t{0}, std::uint8_t{4}, std::uint8_t{10}, std::uint8_t{24}, std::uint8_t{48}, std::uint8_t{81}}) {
    const Song s = OneNote(program);
    const auto x = Voiced(s, nullptr, 48000), y = Voiced(s, &tone, 48000);
    SND_REQUIRE(!x.empty() && x.size() == y.size());
    float apart = 0.0f;
    for (std::size_t i = 0; i < x.size(); ++i) apart = std::max(apart, std::fabs(x[i] - y[i]));
    SND_CHECK_MSG(apart < 2.0e-3f * Peak(x), "program %u: %f", static_cast<unsigned>(program), static_cast<double>(apart));
  }
}

SND_TEST(ScoreTone, EveryControlOfAMusicBoxIsHeard) {
  const Song s = OneNote(10);
  const auto plain = Voiced(s, nullptr, 3u * kFs);
  const auto with = [&](auto set) {
    score::Tone t;
    score::InitTone(&t);
    set(&t);
    return Voiced(s, &t, 3u * kFs);
  };
  const float loud = Rms(plain, 0.0f, 0.5f);
  SND_CHECK(Rms(with([](score::Tone* t) { t->level_db = -12.0f; }), 0.0f, 0.5f) < 0.3f * loud);
  SND_CHECK(Rms(with([](score::Tone* t) { t->ring = 3.0f; }), 2.0f, 3.0f) > 2.0f * Rms(plain, 2.0f, 3.0f));
  SND_CHECK(Rms(with([](score::Tone* t) { t->ring = 0.2f; }), 1.0f, 2.0f) < 0.5f * Rms(plain, 1.0f, 2.0f));
  SND_CHECK(Rms(with([](score::Tone* t) { t->soften_s = 0.3f; }), 0.0f, 0.03f) < 0.3f * Rms(plain, 0.0f, 0.03f));
  const auto differs = [&](const std::vector<float>& x) {
    double d = 0.0, e = 0.0;
    for (std::size_t i = 0; i < x.size(); ++i) d += (x[i] - plain[i]) * (x[i] - plain[i]), e += plain[i] * plain[i];
    return d > 1.0e-3 * e;
  };
  SND_CHECK(differs(with([](score::Tone* t) { t->partial_db[1] = 12.0f; })));
  SND_CHECK(differs(with([](score::Tone* t) { t->brightness_db = 6.0f; })));
  SND_CHECK(differs(with([](score::Tone* t) { t->wander = 3.0f; })));
  SND_CHECK(differs(with([](score::Tone* t) { t->vibrato_cents = 40.0f; })));
  SND_CHECK(differs(with([](score::Tone* t) { t->beat_cents = 10.0f; })));
  Track low;
  low.name = "Line";
  low.Send(0, {0xC0, 10});
  low.Note(0, 960, 0, 72, 40);  // a soft note
  const Song soft = Built(Midi({low}), 0, SND_SCORE_ROOM_DRY, 0);
  score::Tone even;
  score::InitTone(&even);
  even.touch = 0.0f;
  SND_CHECK(Rms(Voiced(soft, &even, 24000), 0.0f, 0.4f) > 2.0f * Rms(Voiced(soft, nullptr, 24000), 0.0f, 0.4f));
  // The shape of the wave changes, not the loudness of its beginning.
  const float shaped = Rms(with([](score::Tone* t) { t->brightness_db = -6.0f; }), 0.02f, 0.1f);
  SND_CHECK(shaped > 0.5f * Rms(plain, 0.02f, 0.1f) && shaped < 2.0f * Rms(plain, 0.02f, 0.1f));
  Player p;
  SND_REQUIRE_EQ(Start(s, &p), SND_OK);
  score::Tone bad;
  score::InitTone(&bad);
  bad.ring = std::nanf("");
  SND_CHECK_EQ(score::SetTone(p.p, 1, &bad), SND_ERR_INVALID_ARGUMENT);
  for (std::uint32_t i = 0; i < 16u; ++i) SND_CHECK_EQ(score::SetTone(p.p, 100u + i, nullptr), SND_OK);
  SND_CHECK_EQ(score::SetTone(p.p, 7, nullptr), SND_ERR_LIMIT_REACHED);
}

SND_TEST(ScoreInstruments, OnesOwnTakesThePlaceOfAProgram) {
  const Song s = OneNote(54, 1920);
  score::PlayerDesc d{};
  d.sample_rate = kFs;
  score::Instrument in = Own(54);
  d.instruments = &in;
  d.instrument_count = 1;
  std::vector<unsigned char> memory(score::PlayerBytes(d));
  snd_score_player* p = nullptr;
  SND_REQUIRE_EQ(score::InitPlayer(memory.data(), memory.size(), d, s.score, &p), SND_OK);
  in = {};  // it was copied
  const auto own = Render(p, 2u * kFs), usual = Voiced(s, nullptr, 2u * kFs);
  SND_CHECK(Peak(own) > 0.01f);
  SND_CHECK(own != usual);
  for (const float v : own) SND_REQUIRE(std::isfinite(v));
  in = Own(54);
  in.level_walk[1][0] = 1.9f;  // runs away
  in.level_walk[1][1] = -0.8f;
  SND_CHECK_EQ(score::InitPlayer(memory.data(), memory.size(), d, s.score, &p), SND_ERR_INVALID_ARGUMENT);
  in = Own(200);
  SND_CHECK_EQ(score::InitPlayer(memory.data(), memory.size(), d, s.score, &p), SND_ERR_INVALID_ARGUMENT);
  d.instruments = nullptr;
  SND_CHECK_EQ(score::PlayerBytes(d), 0u);
}

SND_TEST(ScoreInstruments, PianoDampingDependsOnRegisterAndUndampedTreble) {
  const auto tailRatio = [](std::uint8_t key) {
    const auto x = Line(0, {{0, 576, key}}, 2.5f);
    const float held = Rms(x, 0.35f, 0.58f);
    const float after = Rms(x, 0.72f, 0.92f);
    return held > 0.0f ? after / held : 0.0f;
  };
  const float bass = tailRatio(33);    // A1: heavy wound bass string
  const float mid = tailRatio(60);     // C4: mid-register felt damper
  const float high = tailRatio(84);    // C6: lighter upper-mid string
  const float treble = tailRatio(96);  // C7: undamped top treble
  SND_CHECK(bass > high);
  SND_CHECK(mid > 0.03f && mid < 0.45f);
  SND_CHECK(treble > 1.8f * high);
}

SND_TEST(ScoreInstruments, ViolinRingsLongerThanFluteAfterRelease) {
  const auto violin = Line(40, {{0, 576, 69}}, 3.0f);
  const auto flute = Line(73, {{0, 576, 69}}, 3.0f);
  const float vHeld = Rms(violin, 0.35f, 0.58f);
  const float fHeld = Rms(flute, 0.35f, 0.58f);
  const float vTail = Rms(violin, 0.75f, 1.05f) / vHeld;
  const float fTail = Rms(flute, 0.75f, 1.05f) / fHeld;
  SND_CHECK(vTail > 2.0f * fTail);
  SND_CHECK(Rms(violin, 2.7f, 3.0f) < 1.0e-3f * vHeld);
  SND_CHECK(Rms(flute, 1.5f, 1.8f) < 1.0e-3f * fHeld);
}

SND_TEST(ScoreInstruments, PluckedAndStruckTailsStayContinuousAndWithinHeadroom) {
  for (const std::uint8_t program : {std::uint8_t{10}, std::uint8_t{24}, std::uint8_t{46}}) {
    const auto x = Line(program, {{0, 480, 60}, {480, 480, 64}, {960, 480, 67}}, 4.0f);
    SND_REQUIRE(!x.empty());
    for (const float v : x) SND_REQUIRE(std::isfinite(v) && std::fabs(v) <= 0.9f);
    const float pre = Rms(x, 1.38f, 1.50f);
    const float post = Rms(x, 1.52f, 1.64f);
    SND_CHECK_MSG(pre > 1.0e-3f && post > 0.12f * pre, "program %u tail collapsed too early", static_cast<unsigned>(program));
  }
}
