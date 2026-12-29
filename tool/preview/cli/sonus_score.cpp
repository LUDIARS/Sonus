// sonus-score: background music from MIDI on the command line (design.md 8.8, tool/README.md).
//
//   sonus-score build <in.mid> <out.score> [--room <name>] [--detail <0..3>] [--fixed-detail]
//                     [--once] [--parts <name,name>]
//   sonus-score info <in.score>
//   sonus-score render <in.score> <out.wav> [--seconds <s>] [--rate <hz>] [--room <name>]
//                      [--gain <g>] [--at <bar>:<+|-><part>[:<fade beats>]] ...
//                      [--instruments <file>] (snd_score_instrument, one after the other)
//                      [--change <second>,<bridge.score|->,<next.score>,<entry beat>,<now|beat|bar>,<follow 0|1>] ...
// Exit status: 0 = done, 1 = the music does not fit in the size limit, 2 = bad usage or a failure.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "snd/id.h"
#include "snd/music/score.hpp"

namespace {

namespace score = snd::music::score;

const char* const kUsage =
    "usage: sonus-score build <in.mid> <out.score> [--room <name>] [--detail <0..3>] [--fixed-detail]\n"
    "                         [--once] [--parts <name,name>]\n"
    "       sonus-score info <in.score>\n"
    "       sonus-score render <in.score> <out.wav> [--seconds <s>] [--rate <hz>] [--room <name>]\n"
    "                          [--gain <g>] [--at <bar>:<+|-><part>[:<fade beats>]] ...\n"
    "                          [--instruments <file>]\n"
    "                          [--change <second>,<bridge.score|->,<next.score>,<entry beat>,<now|beat|bar>,<follow 0|1>] ...\n"
    "rooms: dry studio chamber hall cathedral cave\n"
    "exit status: 0 = done, 1 = does not fit in the size limit, 2 = bad usage or a failure\n";

int Fail(const std::string& message) {
  std::fprintf(stderr, "sonus-score: %s\n", message.c_str());
  return 2;
}
int Usage() {
  std::fprintf(stderr, "%s", kUsage);
  return 2;
}

bool ReadFile(const std::string& path, std::vector<std::uint8_t>* out) {
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if (f == nullptr) return false;
  std::uint8_t block[65536];
  std::size_t n = 0;
  while ((n = std::fread(block, 1, sizeof block, f)) > 0u) out->insert(out->end(), block, block + n);
  const bool ok = std::ferror(f) == 0;
  std::fclose(f);
  return ok;
}
bool WriteFile(const std::string& path, const void* data, std::size_t bytes) {
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (f == nullptr) return false;
  const bool ok = std::fwrite(data, 1, bytes, f) == bytes;
  return std::fclose(f) == 0 && ok;
}

bool Number(const std::string& s, double* out) {
  char* end = nullptr;
  *out = std::strtod(s.c_str(), &end);
  return !s.empty() && *end == '\0' && std::isfinite(*out);
}
bool RoomByName(const std::string& name, score::Acoustics* out) {
  static const char* const kNames[] = {"dry", "studio", "chamber", "hall", "cathedral", "cave"};
  for (std::uint32_t i = 0; i < 6u; ++i) {
    if (name == kNames[i]) return score::RoomPreset(i, out) == SND_OK;
  }
  return false;
}

// Loaded score data with its memory.
struct Loaded {
  std::vector<std::uint8_t> data;
  std::vector<unsigned char> memory;
  const snd_score* score = nullptr;
};
snd_result Load(Loaded* l) {
  const std::size_t bytes = score::Bytes(l->data.data(), l->data.size());
  l->memory.resize(bytes == 0u ? 1u : bytes);
  std::vector<unsigned char> scratch(score::ScratchBytes());
  return score::Load(l->data.data(), l->data.size(), l->memory.data(), l->memory.size(), scratch.data(), scratch.size(), &l->score);
}

void PrintInfo(const Loaded& l) {
  score::Info info{};
  score::GetInfo(l.score, &info);
  std::printf("%zu bytes, %u parts, %u notes, %u controllers, %.1f s%s\n", l.data.size(), info.parts, info.notes, info.controls,
              static_cast<double>(info.seconds), info.loops != 0u ? ", loops" : "");
  for (std::uint32_t i = 0; i < info.parts; ++i) {
    score::PartInfo p{};
    score::GetPart(l.score, i, &p);
    std::printf("  %2u %-23s %s %3u  %5u notes  pan %+.2f  %.0f m%s\n", i, p.name, p.drums != 0u ? "drums  " : "program", p.program,
                p.notes, static_cast<double>(p.pan), static_cast<double>(p.distance_m), p.initial != 0u ? "" : "  (added later)");
  }
}

int Build(const std::vector<std::string>& args) {
  std::vector<std::string> files;
  std::string parts;
  score::BuildDesc desc;
  score::InitBuildDesc(&desc);
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    const bool more = i + 1u < args.size();
    double v = 0.0;
    if (a == "--room" && more) {
      if (!RoomByName(args[++i], &desc.acoustics)) return Usage();
    } else if (a == "--detail" && more) {
      if (!Number(args[++i], &v) || v < 0.0 || v > SND_SCORE_MAX_DETAIL) return Usage();
      desc.detail = static_cast<std::uint32_t>(v);
    } else if (a == "--fixed-detail") {
      desc.auto_reduce = 0;
    } else if (a == "--once") {
      desc.loop = 0;
    } else if (a == "--parts" && more) {
      parts = args[++i];
    } else if (a.rfind("--", 0) == 0) {
      return Usage();
    } else {
      files.push_back(a);
    }
  }
  if (files.size() != 2u) return Usage();
  std::vector<std::uint8_t> midi;
  if (!ReadFile(files[0], &midi)) return Fail("cannot read " + files[0]);
  desc.midi = midi.data();
  desc.midi_bytes = midi.size();
  Loaded l;
  score::BuildReport report{};
  for (int pass = 0; pass < 2; ++pass) {  // the names of the parts are known after the first
    l.data.assign(SND_SCORE_MAX_BYTES, 0);
    std::size_t bytes = 0;
    const snd_result r = score::BuildFromMidi(desc, l.data.data(), l.data.size(), &bytes, &report);
    if (r == SND_ERR_LIMIT_REACHED) {
      std::fprintf(stderr, "sonus-score: %u bytes at detail %u; the limit is %u\n", report.bytes, report.detail, SND_SCORE_MAX_BYTES);
      return 1;
    }
    if (r != SND_OK) return Fail("cannot build from " + files[0] + " (error " + std::to_string(r) + ")");
    l.data.resize(bytes);
    if (Load(&l) != SND_OK) return Fail("internal error: the score does not load");
    if (parts.empty()) break;
    for (std::size_t at = 0; at <= parts.size();) {
      const std::size_t end = std::min(parts.find(',', at), parts.size());
      const std::string name = parts.substr(at, end - at);
      const std::uint32_t k = score::FindPart(l.score, snd_hash_id(name.c_str()));
      if (k >= SND_SCORE_MAX_PARTS) return Fail("no part named '" + name + "'");
      desc.initial_parts |= 1u << k;
      at = end + 1u;
    }
    parts.clear();
  }
  if (!WriteFile(files[1], l.data.data(), l.data.size())) return Fail("cannot write " + files[1]);
  std::printf("%s: detail %u, %u MIDI events ignored\n", files[1].c_str(), report.detail, report.ignored_events);
  PrintInfo(l);
  return 0;
}

struct Change {
  std::uint32_t bar = 0;
  bool add = true;
  std::string part;
  float fade = 0.0f;
};
bool ParseChange(const std::string& s, Change* c) {  // <bar>:<+|-><part>[:<fade>]
  const std::size_t colon = s.find(':');
  double bar = 0.0, fade = 0.0;
  if (colon == std::string::npos || colon + 2u > s.size() || !Number(s.substr(0, colon), &bar) || bar < 0.0 || bar > 1.0e6) return false;
  const char sign = s[colon + 1u];
  if (sign != '+' && sign != '-') return false;
  std::string rest = s.substr(colon + 2u);
  const std::size_t last = rest.rfind(':');
  if (last != std::string::npos) {
    if (!Number(rest.substr(last + 1u), &fade) || fade < 0.0) return false;
    rest.resize(last);
  }
  c->bar = static_cast<std::uint32_t>(bar);
  c->add = sign == '+';
  c->part = rest;
  c->fade = static_cast<float>(fade);
  return !rest.empty();
}

// The song is asked to change at a moment of the output.
struct SongChange {
  double second = 0.0, entry = 0.0;
  std::string bridge, next;
  snd_score_timing timing = SND_SCORE_BAR;
  bool follow = true;
};
bool ParseSongChange(const std::string& s, SongChange* c) {
  std::vector<std::string> f(1);
  for (const char ch : s) {
    if (ch == ',') f.emplace_back();
    else f.back() += ch;
  }
  if (f.size() != 6u || !Number(f[0], &c->second) || c->second < 0.0 || !Number(f[3], &c->entry) || c->entry < 0.0 ||
      c->entry > 1.0e5) {
    return false;
  }
  c->bridge = f[1] == "-" ? "" : f[1];
  c->next = f[2];
  if (f[4] == "now") c->timing = SND_SCORE_NOW;
  else if (f[4] == "beat") c->timing = SND_SCORE_BEAT;
  else if (f[4] != "bar") return false;
  c->follow = f[5] == "1";
  return !c->next.empty() && (f[5] == "0" || f[5] == "1");
}

int Render(const std::vector<std::string>& args) {
  std::vector<std::string> files;
  std::vector<Change> changes;
  std::vector<SongChange> songChanges;
  std::vector<std::uint8_t> instrumentData;
  double seconds = 0.0, rate = 48000.0, gain = 1.0;
  score::Acoustics room{};
  bool otherRoom = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    const bool more = i + 1u < args.size();
    Change c;
    if (a == "--seconds" && more) {
      if (!Number(args[++i], &seconds) || seconds <= 0.0 || seconds > 3600.0) return Usage();
    } else if (a == "--rate" && more) {
      if (!Number(args[++i], &rate) || rate < SND_SCORE_MIN_SAMPLE_RATE || rate > SND_SCORE_MAX_SAMPLE_RATE) return Usage();
    } else if (a == "--gain" && more) {
      if (!Number(args[++i], &gain) || gain < 0.0) return Usage();
    } else if (a == "--room" && more) {
      if (!RoomByName(args[++i], &room)) return Usage();
      otherRoom = true;
    } else if (a == "--at" && more) {
      if (!ParseChange(args[++i], &c)) return Usage();
      changes.push_back(c);
    } else if (a == "--instruments" && more) {
      if (!ReadFile(args[++i], &instrumentData)) return Fail("cannot read " + args[i]);
    } else if (a == "--change" && more) {
      SongChange s;
      if (!ParseSongChange(args[++i], &s)) return Usage();
      songChanges.push_back(s);
    } else if (a.rfind("--", 0) == 0) {
      return Usage();
    } else {
      files.push_back(a);
    }
  }
  if (files.size() != 2u) return Usage();
  Loaded l;
  if (!ReadFile(files[0], &l.data)) return Fail("cannot read " + files[0]);
  if (Load(&l) != SND_OK) return Fail(files[0] + " is not a score");
  std::vector<score::Instrument> instruments(instrumentData.size() / sizeof(score::Instrument));
  if (instruments.size() * sizeof(score::Instrument) != instrumentData.size() || instruments.size() > SND_SCORE_MAX_INSTRUMENTS) {
    return Fail("not instrument data");
  }
  if (!instruments.empty()) std::memcpy(instruments.data(), instrumentData.data(), instrumentData.size());
  std::vector<std::unique_ptr<Loaded>> others;  // two per song change: bridge (or nothing), next
  for (const SongChange& s : songChanges) {
    for (const std::string& name : {s.bridge, s.next}) {
      others.push_back(std::make_unique<Loaded>());
      if (name.empty()) continue;
      if (!ReadFile(name, &others.back()->data)) return Fail("cannot read " + name);
      if (Load(others.back().get()) != SND_OK) return Fail(name + " is not a score");
    }
  }
  std::size_t nextSong = 0;
  score::PlayerDesc desc{};
  desc.instrument_count = static_cast<std::uint32_t>(instruments.size());
  desc.instruments = instruments.data();
  desc.sample_rate = static_cast<std::uint32_t>(rate);
  desc.max_slots = SND_SCORE_MAX_SLOTS;
  std::vector<unsigned char> memory(score::PlayerBytes(desc));
  snd_score_player* player = nullptr;
  if (score::InitPlayer(memory.data(), memory.size(), desc, l.score, &player) != SND_OK) return Fail("cannot start the player");
  if (otherRoom) score::SetAcoustics(player, room);
  score::Info info{};
  score::GetInfo(l.score, &info);
  if (seconds == 0.0) seconds = static_cast<double>(info.seconds) + 4.0;

  const auto frames = static_cast<std::uint32_t>(seconds * rate);
  std::vector<std::uint8_t> wav(44u + std::size_t{frames} * 4u);
  const auto put = [&](std::size_t at, std::uint32_t v, int bytes) {
    for (int k = 0; k < bytes; ++k) wav[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (8 * k));
  };
  std::memcpy(wav.data(), "RIFF", 4);
  put(4, 36u + frames * 4u, 4);
  std::memcpy(wav.data() + 8, "WAVEfmt ", 8);
  put(16, 16, 4);
  put(20, 1, 2);
  put(22, 2, 2);
  put(24, desc.sample_rate, 4);
  put(28, desc.sample_rate * 4u, 4);
  put(32, 4, 2);
  put(34, 16, 2);
  std::memcpy(wav.data() + 36, "data", 4);
  put(40, frames * 4u, 4);
  std::stable_sort(changes.begin(), changes.end(), [](const Change& a, const Change& b) { return a.bar < b.bar; });
  std::size_t next = 0;
  float left[256], right[256];
  double peak = 0.0;
  std::uint32_t bars = 0, lastBar = 0;  // bars counted through the loops
  for (std::uint32_t done = 0; done < frames;) {
    while (nextSong < songChanges.size() && static_cast<double>(done) >= songChanges[nextSong].second * rate) {
      const SongChange& c = songChanges[nextSong];
      score::Transition how{};
      how.bridge = others[2u * nextSong]->score;
      how.timing = c.timing;
      how.count = 1;
      how.fade_out_beats = 1.0f;
      how.follow_tempo = c.follow ? 1u : 0u;
      how.entry_tick = static_cast<std::uint32_t>(c.entry * SND_SCORE_TICKS_PER_BEAT);
      how.change_room = 1;
      const snd_result r = score::ChangeSong(player, others[2u * nextSong + 1u]->score, how);
      if (r != SND_OK) return Fail("cannot change to " + c.next + " (error " + std::to_string(r) + ")");
      ++nextSong;
    }
    // A change is asked for during the bar before it and lands on the bar line.
    while (next < changes.size() && (changes[next].bar == 0u || bars + 1u >= changes[next].bar)) {
      const Change& c = changes[next++];
      const snd_id id = snd_hash_id(c.part.c_str());
      const std::uint32_t part = score::FindPart(l.score, id);
      if (part >= SND_SCORE_MAX_PARTS) return Fail("no part named '" + c.part + "'");
      const snd_score_timing when = c.bar == 0u ? SND_SCORE_NOW : SND_SCORE_BAR;
      const snd_result r = c.add ? score::AddPart(player, l.score, part, 1.0f, when, 1, c.fade, nullptr)
                                 : score::RemovePart(player, score::FindSlot(player, id), when, 1, c.fade);
      if (r != SND_OK) return Fail("cannot change part '" + c.part + "' (error " + std::to_string(r) + ")");
    }
    const std::uint32_t n = std::min(256u, frames - done);
    score::RenderPlayer(player, left, right, n);
    for (std::uint32_t i = 0; i < n; ++i) {
      const float s[2] = {left[i], right[i]};
      for (std::uint32_t k = 0; k < 2u; ++k) {
        const double v = std::clamp(static_cast<double>(s[k]) * gain, -1.0, 1.0);
        peak = std::max(peak, std::fabs(v));
        put(44u + (std::size_t{done} + i) * 4u + k * 2u, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::lrint(v * 32767.0))), 2);
      }
    }
    done += n;
    score::Position at{};
    score::GetPosition(player, &at);
    if (at.bar != lastBar) ++bars;
    lastBar = at.bar;
  }
  if (!WriteFile(files[1], wav.data(), wav.size())) return Fail("cannot write " + files[1]);
  score::PlayerStats stats{};
  score::GetStats(player, &stats);
  std::printf("%s: %.1f s, peak %.3f, %llu notes, %llu stolen\n", files[1].c_str(), seconds, peak,
              static_cast<unsigned long long>(stats.notes_started), static_cast<unsigned long long>(stats.voices_stolen));
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 3) return Usage();
  const std::string command = argv[1];
  const std::vector<std::string> args(argv + 2, argv + argc);
  if (command == "build") return Build(args);
  if (command == "render") return Render(args);
  if (command == "info" && args.size() == 1u) {
    Loaded l;
    if (!ReadFile(args[0], &l.data)) return Fail("cannot read " + args[0]);
    if (Load(&l) != SND_OK) return Fail(args[0] + " is not a score");
    PrintInfo(l);
    return 0;
  }
  return Usage();
}
