// Contract 1.4 (CONTRACTS.md D-245): the API entry refuses the values the runtime used to
// clamp (D-85). For every range of snd/types.h (SND_ENTRY_*): the bound itself is accepted,
// the next value outside it is SND_ERR_INVALID_ARGUMENT (or the invalid handle). Before 1.4
// every refused value here was accepted and clamped.
//
// The handles are stale (not 0): an accepted value then ends in core's staleness check
// (SND_ERR_INVALID_HANDLE), a refused one in SND_ERR_INVALID_ARGUMENT, with no side effect.
#include <cmath>
#include <limits>

#include "api_rig.hpp"

using namespace apitest;

namespace {

constexpr float kInf = std::numeric_limits<float>::infinity();
const snd_playback_handle kStalePb{SND_HANDLE_MAKE(5u, 0x1234u)};
const snd_transport_handle kStaleTr{SND_HANDLE_MAKE(5u, 0x1234u)};

bool Refused(snd_result r) { return r == SND_ERR_INVALID_ARGUMENT; }

float Above(float x) { return std::nextafter(x, kInf); }
float Below(float x) { return std::nextafter(x, -kInf); }

}  // namespace

SND_TEST(ApiEntryRanges, Tempo) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_system* s = r.sys;
  SND_CHECK(!Refused(snd_set_tempo(s, kStaleTr, SND_ENTRY_MIN_BPM, nullptr)));
  SND_CHECK(!Refused(snd_set_tempo(s, kStaleTr, SND_ENTRY_MAX_BPM, nullptr)));
  SND_CHECK(Refused(snd_set_tempo(s, kStaleTr, Below(SND_ENTRY_MIN_BPM), nullptr)));
  SND_CHECK(Refused(snd_set_tempo(s, kStaleTr, Above(SND_ENTRY_MAX_BPM), nullptr)));
  SND_CHECK(Refused(snd_set_tempo(s, kStaleTr, 1.0e5f, nullptr)));  // clamped before 1.4
  snd_transport_desc d{};
  d.bpm = Above(SND_ENTRY_MAX_BPM);
  d.beats_per_bar = 4;
  d.beat_unit = 4;
  SND_CHECK_EQ(snd_create_transport(s, &d).value, SND_HANDLE_INVALID_VALUE);
  d.bpm = 0.5f;
  SND_CHECK_EQ(snd_create_transport(s, &d).value, SND_HANDLE_INVALID_VALUE);
  d.bpm = SND_ENTRY_MAX_BPM;
  const snd_transport_handle t = snd_create_transport(s, &d);
  SND_CHECK(t.value != SND_HANDLE_INVALID_VALUE);
}

SND_TEST(ApiEntryRanges, Pitch) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_system* s = r.sys;
  SND_CHECK(!Refused(snd_set_transport_pitch(s, kStaleTr, SND_ENTRY_MIN_PITCH, nullptr)));
  SND_CHECK(!Refused(snd_set_transport_pitch(s, kStaleTr, SND_ENTRY_MAX_PITCH, nullptr)));
  SND_CHECK(Refused(snd_set_transport_pitch(s, kStaleTr, Below(SND_ENTRY_MIN_PITCH), nullptr)));
  SND_CHECK(Refused(snd_set_transport_pitch(s, kStaleTr, Above(SND_ENTRY_MAX_PITCH), nullptr)));
  SND_CHECK(!Refused(snd_set_playback_pitch(s, kStalePb, SND_ENTRY_MIN_PITCH)));
  SND_CHECK(!Refused(snd_set_playback_pitch(s, kStalePb, SND_ENTRY_MAX_PITCH)));
  SND_CHECK(Refused(snd_set_playback_pitch(s, kStalePb, Below(SND_ENTRY_MIN_PITCH))));
  SND_CHECK(Refused(snd_set_playback_pitch(s, kStalePb, Above(SND_ENTRY_MAX_PITCH))));
}

SND_TEST(ApiEntryRanges, Volume) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_system* s = r.sys;
  const snd_id bus = snd_hash_id("nobus");
  SND_CHECK(!Refused(snd_set_bus_volume(s, bus, SND_ENTRY_MAX_VOLUME, 0.0f)));
  SND_CHECK(Refused(snd_set_bus_volume(s, bus, Above(SND_ENTRY_MAX_VOLUME), 0.0f)));
  SND_CHECK(!Refused(snd_set_category_volume(s, bus, SND_ENTRY_MAX_VOLUME, 0.0f)));
  SND_CHECK(Refused(snd_set_category_volume(s, bus, Above(SND_ENTRY_MAX_VOLUME), 0.0f)));
  SND_CHECK(!Refused(snd_set_playback_volume(s, kStalePb, SND_ENTRY_MAX_VOLUME)));
  SND_CHECK(Refused(snd_set_playback_volume(s, kStalePb, Above(SND_ENTRY_MAX_VOLUME))));
}

SND_TEST(ApiEntryRanges, FadesAndTimes) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_system* s = r.sys;
  const snd_id id = snd_hash_id("none");
  const float over = Above(SND_ENTRY_MAX_SECONDS);
  SND_CHECK(!Refused(snd_stop(s, kStalePb, -1.0f, nullptr)));  // the event's default
  SND_CHECK(!Refused(snd_stop(s, kStalePb, SND_ENTRY_MAX_SECONDS, nullptr)));
  SND_CHECK(Refused(snd_stop(s, kStalePb, over, nullptr)));
  SND_CHECK(Refused(snd_stop(s, kStalePb, kInf, nullptr)));  // allowed (and clamped to a day) before 1.4
  SND_CHECK(!Refused(snd_pause(s, kStalePb, SND_ENTRY_MAX_SECONDS)));
  SND_CHECK(Refused(snd_pause(s, kStalePb, over)));
  SND_CHECK(Refused(snd_pause(s, kStalePb, std::numeric_limits<float>::quiet_NaN())));
  SND_CHECK(Refused(snd_resume_playback(s, kStalePb, over)));
  SND_CHECK(!Refused(snd_set_bus_volume(s, id, 1.0f, SND_ENTRY_MAX_SECONDS)));
  SND_CHECK(Refused(snd_set_bus_volume(s, id, 1.0f, over)));
  SND_CHECK(Refused(snd_set_category_volume(s, id, 1.0f, over)));
  SND_CHECK(!Refused(snd_apply_snapshot(s, id, 1.0f, SND_ENTRY_MAX_SECONDS)));
  SND_CHECK(Refused(snd_apply_snapshot(s, id, 1.0f, over)));
}

SND_TEST(ApiEntryRanges, SnapshotWeight) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_system* s = r.sys;
  const snd_id id = snd_hash_id("none");
  SND_CHECK_EQ(snd_apply_snapshot(s, id, 0.0f, 0.0f), SND_OK);
  SND_CHECK_EQ(snd_apply_snapshot(s, id, 1.0f, 0.0f), SND_OK);
  SND_CHECK(Refused(snd_apply_snapshot(s, id, Above(1.0f), 0.0f)));
  SND_CHECK(Refused(snd_apply_snapshot(s, id, -0.25f, 0.0f)));
}

SND_TEST(ApiEntryRanges, WhenOffset) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_system* s = r.sys;
  snd_when w{};
  w.kind = SND_WHEN_NEXT_BAR;
  w.transport = kStaleTr;
  w.offset_ticks = SND_ENTRY_MAX_OFFSET_TICKS;
  SND_CHECK(!Refused(snd_stop(s, kStalePb, 0.0f, &w)));
  w.offset_ticks = -SND_ENTRY_MAX_OFFSET_TICKS;
  SND_CHECK(!Refused(snd_stop(s, kStalePb, 0.0f, &w)));
  w.offset_ticks = SND_ENTRY_MAX_OFFSET_TICKS + 1;
  SND_CHECK(Refused(snd_stop(s, kStalePb, 0.0f, &w)));
  w.offset_ticks = -SND_ENTRY_MAX_OFFSET_TICKS - 1;
  SND_CHECK(Refused(snd_stop(s, kStalePb, 0.0f, &w)));
  SND_CHECK_EQ(snd_play(s, snd_hash_id("E"), snd_emitter_handle{0}, &w).value, SND_HANDLE_INVALID_VALUE);
}
