/*
 * Score music: background music synthesised from MIDI data (design.md 8.8).
 *
 * A SCORE is a compressed MIDI song of at most SND_SCORE_MAX_BYTES bytes. It
 * holds no recorded audio: notes, controllers, a tone per part (General MIDI
 * program numbers) and the room the song is played in. A PLAYER synthesises it
 * in real time, places every part in the room (direct sound, first reflections
 * of the walls, late reverberation) and lets the game add, remove and fade the
 * parts while the song runs, on the beat, the bar or the loop point, the way
 * the stems of a recorded song are layered.
 *
 * Pieces:
 *   1. Build (tools, or at load time): snd_score_build_from_midi turns a
 *      Standard MIDI File (format 0 or 1) into score data. Data that does not
 *      fit in SND_SCORE_MAX_BYTES is refused, never cut; auto_reduce first
 *      retries with coarser timing and velocities.
 *   2. Load: snd_score_load unpacks the data into memory the caller provides.
 *      The score is immutable afterwards and may be shared by any number of
 *      players and threads. It must outlive every player that plays its parts.
 *   3. Play: snd_score_player_synth_callback plugs a player into
 *      snd_play_synth (2 channels, SND_SYNTH_BUFFERED), so buses, effects,
 *      volume, fades and pause of the playback work as for any other sound.
 *      snd_score_player_render does the same offline.
 *
 * Time line: 960 ticks per quarter note. The player's own score (the one given
 * to init) owns tempo, bars and the loop. A part may also come from ANOTHER
 * score: it follows the player's tempo from the song position 0 of its own
 * score on and repeats with its own loop, so a set of layers can be split over
 * several 10 KB files.
 *
 * Threads: one control thread at a time calls add / remove / set_part_gain /
 * set_acoustics / find_part / change_song / set_tone (commands go through a lock-free ring); one thread
 * at a time renders. Queries and set_tempo_scale: any thread. Rendering never
 * allocates or locks. Nothing has to be destroyed; free the memory after the
 * playback has ended (on_end) and the last render call has returned.
 *
 * Determinism: the output is a pure function of the scores, the commands and
 * the player frame at which a render call picks them up; it does not depend on
 * how the frames are split into render calls while no command is given.
 */
#ifndef SND_MUSIC_SCORE_H
#define SND_MUSIC_SCORE_H

#include <stddef.h>
#include <stdint.h>

#include "snd/types.h"

SND_EXTERN_C_BEGIN

/* ------------------------------------------------------------------------- */
/* Limits                                                                     */
/* ------------------------------------------------------------------------- */
#define SND_SCORE_MAX_BYTES 10000u          /* one song: under 10 KB, whichever way a KB is counted */
#define SND_SCORE_MAX_PARTS 16u             /* parts of one score */
#define SND_SCORE_MAX_SLOTS 32u             /* parts sounding in one player */
#define SND_SCORE_MAX_VOICES 128u
#define SND_SCORE_MAX_NOTES 65535u
#define SND_SCORE_MAX_CONTROLS 65535u
#define SND_SCORE_MAX_MIDI_BYTES 4194304u   /* input of the builder */
#define SND_SCORE_NAME_BYTES 24u            /* part name, UTF-8 with the terminating 0 */
#define SND_SCORE_TICKS_PER_BEAT 960u       /* per quarter note, as SND_TICKS_PER_BEAT */
#define SND_SCORE_MIN_SAMPLE_RATE 22050u
#define SND_SCORE_MAX_SAMPLE_RATE 192000u

/* ------------------------------------------------------------------------- */
/* Acoustics                                                                  */
/* ------------------------------------------------------------------------- */
/* The room (a box) the song is played in. The listener sits on the centre
 * line, a third of the depth from the back wall; the parts sit in front, at an
 * angle from their MIDI pan and a distance from their family (drums, strings
 * and choirs further back). Reflections and the balance of direct to
 * reverberant sound follow from the geometry (critical distance
 * 0.057 sqrt(volume / rt60)); the two gains scale them (0 = off). */
typedef struct snd_score_acoustics {
  float width_m, depth_m, height_m;   /* 2 .. 60 */
  float rt60_low_s;                   /* 0.1 .. 12: decay time below about 250 Hz */
  float rt60_mid_s;                   /* 0.1 .. 12 */
  float rt60_high_s;                  /* 0.1 .. 12: above about 4 kHz */
  float early_gain;                   /* 0 .. 2 */
  float late_gain;                    /* 0 .. 2 */
} snd_score_acoustics;

typedef uint32_t snd_score_room;
#define SND_SCORE_ROOM_DRY       0u   /* no reflections */
#define SND_SCORE_ROOM_STUDIO    1u
#define SND_SCORE_ROOM_CHAMBER   2u
#define SND_SCORE_ROOM_HALL      3u
#define SND_SCORE_ROOM_CATHEDRAL 4u
#define SND_SCORE_ROOM_CAVE      5u
/* An unknown room leaves *out unchanged and returns INVALID_ARGUMENT. */
SND_API snd_result SND_CALL snd_score_room_preset(snd_score_room room, snd_score_acoustics* out);

/* ------------------------------------------------------------------------- */
/* Build                                                                      */
/* ------------------------------------------------------------------------- */
/* Time step and velocity step kept: 0 = 1/480 beat, all velocities;
 * 1 = 1/96, 64 velocities; 2 = 1/48, 32; 3 = 1/24, 16 (still on every
 * sixteenth, triplet and thirty-second note). */
#define SND_SCORE_MAX_DETAIL 3u

typedef struct snd_score_build_desc {
  const void* midi;             /* a Standard MIDI File, format 0 or 1, PPQ time */
  size_t midi_bytes;            /* <= SND_SCORE_MAX_MIDI_BYTES */
  uint32_t detail;              /* 0 .. SND_SCORE_MAX_DETAIL: the level to start with */
  uint32_t auto_reduce;         /* 1 = go on to coarser levels until the data fits */
  uint32_t loop;                /* 1 = the song repeats, from the marker "loopStart" (or CC 111, or
                                   the beginning) to "loopEnd" (or the end, rounded up to a bar) */
  uint32_t initial_parts;       /* bit k = part k plays from the start; 0 = every part */
  snd_score_acoustics acoustics;
} snd_score_build_desc;

typedef struct snd_score_build_report {
  uint32_t bytes;               /* size of the data at the last level tried (also when it does not fit) */
  uint32_t detail;              /* that level */
  uint32_t parts, notes, controls;
  uint32_t ignored_events;      /* MIDI events with a sound meaning that a score does not keep */
} snd_score_build_report;

/* Defaults: detail 0, auto_reduce 1, loop 1, every part, SND_SCORE_ROOM_HALL. */
SND_API void SND_CALL snd_score_build_desc_init(snd_score_build_desc* desc);

/* Writes the score into out[0 .. capacity) and its size into *out_bytes. A
 * part is one MIDI track + channel (when there are more than
 * SND_SCORE_MAX_PARTS of those: one channel), in the order of the file, named
 * after its track. Kept: notes, program changes, CC 1 / 7 / 11 / 74, pitch
 * bend with its range (RPN 0), the first CC 10 / 91 of a part; CC 64 becomes
 * note lengths. Not real time; allocates temporary memory from the C++ heap.
 * Errors: INVALID_ARGUMENT (NULL, a value out of range), CORRUPT (not a valid
 * MIDI file), UNSUPPORTED (format 2, SMPTE time), LIMIT_REACHED (more notes or
 * controllers than the limits, or does not fit in SND_SCORE_MAX_BYTES),
 * OUT_OF_BUDGET (capacity too small), NOT_FOUND (no notes). *out_bytes is only
 * written on success; report may be NULL and is filled as far as known. */
SND_API snd_result SND_CALL snd_score_build_from_midi(const snd_score_build_desc* desc, void* out, size_t capacity,
                                                      size_t* out_bytes, snd_score_build_report* report);

/* ------------------------------------------------------------------------- */
/* Load                                                                       */
/* ------------------------------------------------------------------------- */
typedef struct snd_score snd_score;

typedef struct snd_score_info {
  uint32_t parts, notes, controls;
  uint32_t loops;               /* 1 = repeats from loop_start_tick at loop_end_tick */
  uint32_t loop_start_tick, loop_end_tick;  /* loop_end_tick is the length of a song without a loop */
  float seconds;                /* length up to loop_end_tick */
  snd_score_acoustics acoustics;
} snd_score_info;

typedef struct snd_score_part_info {
  char name[SND_SCORE_NAME_BYTES];
  snd_id id;                    /* snd_hash_id(name) */
  uint32_t program;             /* General MIDI program 0 .. 127 (at the start) */
  uint32_t drums;               /* 1 = channel 10, the drum kit */
  uint32_t initial;             /* 1 = plays from the start */
  uint32_t notes;
  float pan;                    /* -1 .. 1 */
  float distance_m;
} snd_score_part_info;

/* Bytes of memory for snd_score_load (from the header; 0 = not score data, or
 * more than SND_SCORE_MAX_BYTES). */
SND_API size_t SND_CALL snd_score_bytes(const void* data, size_t data_bytes);
/* Temporary memory for snd_score_load; may be freed or reused afterwards. */
SND_API size_t SND_CALL snd_score_scratch_bytes(void);
/* Any alignment of memory and scratch is accepted; data is not referenced
 * afterwards. Errors: INVALID_ARGUMENT (NULL), OUT_OF_BUDGET (memory or
 * scratch too small), LIMIT_REACHED (data_bytes > SND_SCORE_MAX_BYTES),
 * VERSION_MISMATCH, CORRUPT. *out is only written on success. Any thread, not
 * real time. */
SND_API snd_result SND_CALL snd_score_load(const void* data, size_t data_bytes, void* memory, size_t memory_bytes,
                                           void* scratch, size_t scratch_bytes, const snd_score** out);
SND_API snd_result SND_CALL snd_score_get_info(const snd_score* score, snd_score_info* out);
SND_API snd_result SND_CALL snd_score_get_part(const snd_score* score, uint32_t part, snd_score_part_info* out);
/* Index of the first part with that name id; SND_SCORE_MAX_PARTS if none. */
SND_API uint32_t SND_CALL snd_score_find_part(const snd_score* score, snd_id name);

/* ------------------------------------------------------------------------- */
/* Player                                                                     */
/* ------------------------------------------------------------------------- */
typedef struct snd_score_player snd_score_player;

/* An instrument of the caller's own: a held (bowed, blown, sung) sound given as
 * numbers instead of a recording, in place of a General MIDI program. The
 * numbers are those of music/tools/instrument-model: harmonics of the source,
 * the fixed resonances (formants) of the body, and how level and pitch wander
 * (second-order linear prediction in steps of 5 ms). All fields are 4 bytes
 * wide without padding, so an instrument can be stored as it is (little endian). */
#define SND_SCORE_MAX_INSTRUMENTS 8u
#define SND_SCORE_INSTRUMENT_HARMONICS 32u
#define SND_SCORE_INSTRUMENT_BODY 10u
typedef struct snd_score_instrument {
  uint32_t program;             /* 0 .. 127: which program it replaces */
  uint32_t players;             /* 1 .. 7 */
  float gain_db;                /* -40 .. 40 */
  float width;                  /* 0 .. 1: how far the players sit apart */
  float distance_m;             /* 0.5 .. 30 */
  float reverb;                 /* 0 .. 2 */
  float key;                    /* where harmonic_db was measured */
  float harmonic_db[SND_SCORE_INSTRUMENT_HARMONICS];     /* -120 .. 40 */
  float per_octave_db[SND_SCORE_INSTRUMENT_HARMONICS];   /* -40 .. 40 */
  float body[SND_SCORE_INSTRUMENT_BODY][3];              /* hz 20 .. 20000, q 0.1 .. 40, dB -40 .. 40 */
  float loud_db[4];             /* soft to loud, harmonics 1-2, 3-6, 7-14, 15 up; -20 .. 30 */
  float level_walk[4][3];       /* a1, a2, spread (dB); must be stable */
  float pitch_walk[3];          /* a1, a2, spread (cents) */
  float vibrato_hz;             /* 0 .. 12 */
  float vibrato_cents;          /* 0 .. 200 */
  float vibrato_spread;         /* 0 .. 1: between the players */
  float noise_db;               /* -90 .. 0: breath or bow against the tone */
  float attack_s, bloom_db, ring_s;  /* 0.005 .. 2, 0 .. 12, 0.02 .. 8 */
} snd_score_instrument;

typedef struct snd_score_player_desc {
  uint32_t sample_rate;         /* the system's internal rate */
  uint32_t max_voices;          /* 1 .. SND_SCORE_MAX_VOICES; 0 = 64 */
  uint32_t max_slots;           /* 1 .. SND_SCORE_MAX_SLOTS; 0 = 16 */
  uint32_t instrument_count;    /* 0 .. SND_SCORE_MAX_INSTRUMENTS */
  const snd_score_instrument* instruments;  /* copied by init; a bad one: INVALID_ARGUMENT */
} snd_score_player_desc;

/* How a part is voiced, on top of its instrument. The defaults change nothing.
 * Level, vibrato and wander reach notes that already sound; the rest applies
 * to the notes that start afterwards. Drums only follow level_db. */
typedef struct snd_score_tone {
  float level_db;               /* -60 .. 12 */
  float brightness_db;          /* -12 .. 12 per octave above the fundamental */
  float partial_db[8];          /* -60 .. 24: the first 8 partials (loudness is kept) */
  float wander;                 /* 0 .. 4; 1 = as the instrument is */
  float vibrato_cents;          /* 0 .. 100, added */
  float vibrato_hz;             /* 2 .. 10; 0 = the instrument's own */
  float soften_s;               /* 0 .. 0.5: fades every note in */
  float ring;                   /* 0.1 .. 4: how long notes ring */
  float strike;                 /* 0 .. 4: hammer, pluck, breath or bow noise */
  float beat_cents;             /* 0 .. 30: a second, detuned set of partials (struck sounds) */
  float touch;                  /* 0 .. 2: how much velocity matters */
} snd_score_tone;

/* From one song to the next without a gap. At the grid point the parts of the
 * running song leave (fade_out_beats, as in remove_part) and the bridge begins;
 * where the bridge ends, `to` begins at entry_tick with its initial parts. The
 * bridge is a score without a loop, written to lead into `to`. */
typedef struct snd_score_transition {
  const snd_score* bridge;      /* NULL: straight into `to` */
  uint32_t timing;              /* snd_score_timing, on the running song */
  uint32_t count;
  float fade_out_beats;
  uint32_t follow_tempo;        /* 1 = the bridge starts in the tempo it finds and has reached its own at its end;
                                   0 = its own from the start (exact seconds, to match a picture) */
  uint32_t entry_tick;          /* of `to`, before its end */
  uint32_t change_room;         /* 1 = the room of `to` takes over where it begins */
} snd_score_transition;

/* A part in a player; 0 = none. Stale handles are recognised (generations). */
typedef uint32_t snd_score_slot;

/* When a change happens. `count` widens the grid: BAR with count 4 = the next
 * bar whose number (from 0, in the score) is a multiple of 4. 0 counts as 1.
 * The loop point is on every grid. Position exactly on the grid = now. */
typedef uint32_t snd_score_timing;
#define SND_SCORE_NOW  0u
#define SND_SCORE_BEAT 1u               /* quarter notes from the start of the bar */
#define SND_SCORE_BAR  2u
#define SND_SCORE_LOOP 3u               /* the loop point; without a loop: the end of the song */

typedef uint32_t snd_score_slot_state;
#define SND_SCORE_SLOT_NONE    0u       /* free, or a stale handle */
#define SND_SCORE_SLOT_PENDING 1u       /* added, waits for its grid point */
#define SND_SCORE_SLOT_PLAYING 2u       /* also with gain 0 */
#define SND_SCORE_SLOT_LEAVING 3u       /* removed: fading out or ringing out */

typedef struct snd_score_player_stats {
  uint32_t active_voices;
  uint32_t playing_parts;       /* slots PLAYING or LEAVING */
  uint64_t notes_started;
  uint64_t voices_stolen;       /* notes cut off for a newer one */
  uint64_t commands_refused;    /* LIMIT_REACHED because the ring was full */
  uint32_t finished;            /* 1 = a song without a loop has ended and rung out */
  uint32_t reserved;
} snd_score_player_stats;

typedef struct snd_score_position {
  uint32_t bar, beat, tick;     /* from 0, in the score; beat = the signature's unit */
  uint32_t song_tick;           /* the same as ticks from the start of the score */
  double elapsed_beats;         /* quarter notes since the song's own start, loops counted through */
} snd_score_position;

/* 0 for a bad desc. */
SND_API size_t SND_CALL snd_score_player_bytes(const snd_score_player_desc* desc);
/* The player starts at tick 0 with the score's initial parts and acoustics.
 * Errors: INVALID_ARGUMENT, OUT_OF_BUDGET (memory), LIMIT_REACHED (more initial
 * parts than max_slots). */
SND_API snd_result SND_CALL snd_score_player_init(void* memory, size_t bytes, const snd_score_player_desc* desc,
                                                  const snd_score* score, snd_score_player** out);

/* Changes to another song. The player's time line becomes that of the bridge and
 * then of `to`: position, grid and tempo follow. Slot handles taken before are
 * stale from this call on; find_part finds the parts of the new songs (state
 * PENDING until they begin). Changes of parts that still wait when the song
 * changes are dropped. Another call before `to` has begun replaces what has not
 * begun yet, so the last request wins. Control thread. Errors: INVALID_ARGUMENT
 * (also a bridge that loops), LIMIT_REACHED (not enough free slots for the old
 * and new parts together, or ring full); then nothing changes. */
SND_API snd_result SND_CALL snd_score_player_change_song(snd_score_player* player, const snd_score* to,
                                                         const snd_score_transition* how);
/* The song that owns the time line now (the bridge while it plays). Any thread. */
SND_API const snd_score* SND_CALL snd_score_player_get_song(const snd_score_player* player);
/* Voices every part of that name, now and in later songs, with `tone` (NULL:
 * back to the default). At most 16 names. Control thread. Errors:
 * INVALID_ARGUMENT (a value out of range), LIMIT_REACHED. */
SND_API void SND_CALL snd_score_tone_init(snd_score_tone* tone);
SND_API snd_result SND_CALL snd_score_player_set_tone(snd_score_player* player, snd_id part, const snd_score_tone* tone);

/* Adds a part. It joins the running song at the grid point (a long note that
 * should already sound there is taken up; drums only play new hits), fading in
 * over fade_beats. The same part may be added more than once. gain: linear,
 * 0 .. 8. Control thread. Errors: INVALID_ARGUMENT, LIMIT_REACHED (no free slot,
 * or the command ring is full). *out (may be NULL) = the part's handle. */
SND_API snd_result SND_CALL snd_score_player_add_part(snd_score_player* player, const snd_score* score,
                                                      uint32_t part, float gain, snd_score_timing timing,
                                                      uint32_t count, float fade_beats, snd_score_slot* out);
/* Removes a part at the grid point. fade_beats 0: no new notes, the sounding
 * ones are released and ring out; > 0: it plays on while it fades out. The slot
 * is free afterwards (state NONE); a score whose parts were added may be freed
 * once all its slots are. Control thread. Errors: INVALID_ARGUMENT,
 * INVALID_HANDLE (stale, or removed already), LIMIT_REACHED (ring full). */
SND_API snd_result SND_CALL snd_score_player_remove_part(snd_score_player* player, snd_score_slot slot,
                                                         snd_score_timing timing, uint32_t count, float fade_beats);
/* Moves a part's gain. 0 mutes: the part keeps its place in the song and costs
 * nothing until it is raised again. Same rules as above. */
SND_API snd_result SND_CALL snd_score_player_set_part_gain(snd_score_player* player, snd_score_slot slot, float gain,
                                                           snd_score_timing timing, uint32_t count, float fade_beats);
/* The live (not removed) slot of the part with that name id, 0 if none.
 * Control thread. */
SND_API snd_score_slot SND_CALL snd_score_player_find_part(const snd_score_player* player, snd_id name);
SND_API snd_score_slot_state SND_CALL snd_score_player_get_slot_state(const snd_score_player* player,
                                                                      snd_score_slot slot);
/* Moves the song to another room: the reflections fade out, the room changes,
 * they fade in again (about 0.1 s; the direct sound goes on). Control thread. */
SND_API snd_result SND_CALL snd_score_player_set_acoustics(snd_score_player* player,
                                                           const snd_score_acoustics* acoustics);
/* Speed of the song without changing its pitch, 0.25 .. 4 (1 at the start). */
SND_API snd_result SND_CALL snd_score_player_set_tempo_scale(snd_score_player* player, float scale);

/* Position of the last rendered frame (a playback in BUFFERED mode is heard a
 * few blocks later). */
SND_API snd_result SND_CALL snd_score_player_get_position(const snd_score_player* player, snd_score_position* out);
SND_API snd_result SND_CALL snd_score_player_get_stats(const snd_score_player* player, snd_score_player_stats* out);

/* Render thread: writes frames samples into left and right (overwrites). */
SND_API void SND_CALL snd_score_player_render(snd_score_player* player, float* left, float* right, uint32_t frames);
/* snd_synth_callback for snd_play_synth with user = the player. 1 channel: the
 * mean of both; more than 2: the others are silent. A system at another rate
 * than the player's gets silence and the song does not move. */
SND_API void SND_CALL snd_score_player_synth_callback(void* user, float* const* out, uint32_t channels,
                                                      uint32_t frames, const snd_render_context* ctx);

SND_EXTERN_C_END

#endif /* SND_MUSIC_SCORE_H */
