/*
 * Sonus public C types: handles, results, enums and POD descriptors.
 *
 * FROZEN CONTRACT (spec/interface/CONTRACTS.md).
 *
 * Rules for every type in this header:
 *  - POD only, fixed-width fields, explicit padding, no bitfields.
 *  - Enumerations are plain integer typedefs plus #define constants so that
 *    their size is fixed in C. The C++ API mirrors them as `enum class` with
 *    identical values (snd/sonus.hpp).
 *  - New enum values may only be appended (minor version bump).
 */
#ifndef SND_TYPES_H
#define SND_TYPES_H

#include <stddef.h>
#include <stdint.h>

#include "snd/id.h"
#include "snd/version.h"

SND_EXTERN_C_BEGIN

/* ------------------------------------------------------------------------- */
/* Limits that are part of the ABI                                            */
/* ------------------------------------------------------------------------- */
#define SND_MAX_CHANNELS 8u        /* max channels of a voice, bus or device */
#define SND_MAX_LISTENERS 4u       /* 3.1: Listener table max 4 */
/* 8.1. Ticks per QUARTER NOTE (PPQ), whatever the time signature: a beat is a note of
 * the signature's beat unit (6/8: an eighth = 480 ticks) and BPM counts quarter notes
 * (CONTRACTS.md D-68; the name is kept for compatibility, 1.2 note). */
#define SND_TICKS_PER_BEAT 960u
#define SND_MAX_LANGUAGE_NAME_BYTES 32u /* 1.1: snd_declare_language, incl. the NUL */
#define SND_MAX_LANGUAGES 32u           /* 1.1: declared language names per system */
/* 1.4 (CONTRACTS.md D-245): the ranges the API entry accepts. A value outside them (or not
 * finite) is SND_ERR_INVALID_ARGUMENT (a handle-returning function returns the invalid
 * handle) instead of being clamped by the runtime as before 1.4 (D-85). The same rules
 * apply to a replayed recording. */
#define SND_ENTRY_MIN_BPM 1.0f            /* snd_set_tempo, snd_transport_desc.bpm */
#define SND_ENTRY_MAX_BPM 1000.0f
#define SND_ENTRY_MIN_PITCH 0.0625f       /* rate ratios: transport and playback pitch (1/16) */
#define SND_ENTRY_MAX_PITCH 16.0f
#define SND_ENTRY_MAX_VOLUME 1000.0f      /* linear gains: bus, category, playback (+60 dB) */
#define SND_ENTRY_MAX_SECONDS 3600.0f     /* fades and transition times (a negative fade where
                                             the function documents it = the default) */
#define SND_ENTRY_MAX_OFFSET_TICKS 3932160 /* |snd_when.offset_ticks|: 1024 bars of 4/4 */

/* ------------------------------------------------------------------------- */
/* Results                                                                    */
/* ------------------------------------------------------------------------- */
typedef int32_t snd_result;
#define SND_OK                         0
#define SND_ERR_INVALID_ARGUMENT      -1  /* null pointer, out-of-range value */
#define SND_ERR_OUT_OF_BUDGET         -2  /* Create: budget cannot hold the configured limits */
#define SND_ERR_NO_DEVICE             -3  /* Create/Resume: no output device could be opened */
#define SND_ERR_WRONG_THREAD          -4  /* owner-thread-only function called elsewhere */
#define SND_ERR_THREAD_NOT_REGISTERED -5  /* recording function from an unregistered thread */
#define SND_ERR_COMMAND_BUFFER_FULL   -6  /* recording rejected: arena (and reserve) full */
#define SND_ERR_INVALID_HANDLE        -7  /* handle is 0 or already known to be stale */
#define SND_ERR_NOT_FOUND             -8  /* unknown id (bus, chunk, ...) */
#define SND_ERR_BANK_IN_USE           -9  /* UnloadBank(IF_UNUSED) while referenced, or a dependant is loaded */
#define SND_ERR_BANK_DEPENDENCY      -10  /* dependency bank not loaded */
#define SND_ERR_IO                   -11
#define SND_ERR_CORRUPT              -12  /* checksum / structure validation failed */
#define SND_ERR_VERSION_MISMATCH     -13  /* bank format / platform / contract mismatch */
#define SND_ERR_LIMIT_REACHED        -14  /* no free slot (emitters, transports, threads, ...) */
#define SND_ERR_UNSUPPORTED          -15
#define SND_ERR_NOT_IMPLEMENTED      -16  /* stage-0 stubs */
#define SND_ERR_NOT_READY            -17  /* no published snapshot yet (before the first Update) */
#define SND_ERR_BANK_ALREADY_LOADED  -18  /* 1.1: the same bank (bankId + language) is loaded or loading from another path */

/* ------------------------------------------------------------------------- */
/* Handles (3.1): 64 bit = generation (high 32) | slot (low 32).              */
/* Generation 0 is never issued, so the all-zero value is "invalid".          */
/*                                                                            */
/* Issue and return (2.1, CONTRACTS.md D-05 / D-46):                          */
/*  - Playback, Emitter, Transport (standalone) and UserBuffer slots are      */
/*    issued by a lock-free slot allocator (base::HandleAllocator) on the     */
/*    calling registered thread; any registered thread may issue at the same  */
/*    time and gets the handle at once. A slot is returned only by the owner  */
/*    thread's snd_update(), when it consumes the audio side's end / release  */
/*    flag of that slot (notify).                                             */
/*  - Bank slots are issued and returned by the bank module under a mutex     */
/*    (the same path returns the existing handle; registered threads are not */
/*    real-time, so they may lock).                                           */
/*  - Generations stay below 2^31 (bit 31 of the generation is never set in   */
/*    an issued handle); after 2^31 - 1 reuses of a slot they wrap to 1.      */
/* ------------------------------------------------------------------------- */
typedef struct snd_playback_handle { uint64_t value; } snd_playback_handle;
typedef struct snd_emitter_handle { uint64_t value; } snd_emitter_handle;
typedef struct snd_transport_handle { uint64_t value; } snd_transport_handle;
typedef struct snd_bank_handle { uint64_t value; } snd_bank_handle;
typedef struct snd_user_buffer_handle { uint64_t value; } snd_user_buffer_handle;

#define SND_HANDLE_MAKE(slot, gen) ((((uint64_t)(uint32_t)(gen)) << 32) | (uint64_t)(uint32_t)(slot))
#define SND_HANDLE_SLOT(v) ((uint32_t)((v) & 0xFFFFFFFFu))
#define SND_HANDLE_GENERATION(v) ((uint32_t)((v) >> 32))
#define SND_HANDLE_INVALID_VALUE ((uint64_t)0u)

/*
 * Transport owned by a music Playback (8.1). Its handle is derived from the
 * playback handle without a round trip: slot = SND_TRANSPORT_PLAYBACK_BIT |
 * playback slot, generation = playback generation. Created/destroyed together
 * with the playback. Transports from CreateTransport never set this bit.
 */
#define SND_TRANSPORT_PLAYBACK_BIT 0x80000000u

/* ------------------------------------------------------------------------- */
/* Enumerations                                                               */
/* ------------------------------------------------------------------------- */
typedef uint32_t snd_playback_state; /* 4.1 */
#define SND_PLAYBACK_STATE_NONE     0u /* invalid / stale handle / not yet known */
#define SND_PLAYBACK_STATE_PENDING  1u
#define SND_PLAYBACK_STATE_PRIMING  2u
#define SND_PLAYBACK_STATE_PLAYING  3u
#define SND_PLAYBACK_STATE_PAUSED   4u
#define SND_PLAYBACK_STATE_STOPPING 5u
#define SND_PLAYBACK_STATE_ENDED    6u

typedef uint32_t snd_end_reason; /* 4.1, 13.1 */
#define SND_END_COMPLETED  1u
#define SND_END_STOPPED    2u
#define SND_END_STOLEN     3u
#define SND_END_REJECTED   4u
#define SND_END_DISCARDED  5u /* bank unloaded, system destroyed, owner transport destroyed */
#define SND_END_ERROR      6u
#define SND_END_NOT_LOADED 7u /* event id not registered at apply time (13.1) */

typedef uint32_t snd_end_detail; /* refinement of snd_end_reason, 0 = none */
#define SND_END_DETAIL_NONE                0u
#define SND_END_DETAIL_VOICE_LIMIT         1u  /* global real/virtual voice limit, steal mode "never" */
#define SND_END_DETAIL_LIMIT_GROUP         2u  /* voice limit group */
#define SND_END_DETAIL_EVENT_LIMIT         3u  /* per-event instance limit */
#define SND_END_DETAIL_RETRIGGER_INTERVAL  4u
#define SND_END_DETAIL_COMMAND_OVERFLOW    5u  /* arena full at record time */
#define SND_END_DETAIL_NO_STREAM_SLOT      6u
#define SND_END_DETAIL_DECODER_POOL_FULL   7u
#define SND_END_DETAIL_PCM_CACHE_FULL      8u
#define SND_END_DETAIL_PLAYBACK_TABLE_FULL 9u
#define SND_END_DETAIL_BANK_UNLOADED      10u
#define SND_END_DETAIL_STREAM_IO          11u
#define SND_END_DETAIL_DECODE             12u
#define SND_END_DETAIL_RESERVATION_MISSED 13u  /* "間に合わない時" = cancel */
#define SND_END_DETAIL_TRANSPORT_GONE     14u
#define SND_END_DETAIL_CALLBACK_DEADLINE  15u
#define SND_END_DETAIL_SYSTEM_DESTROYED   16u
#define SND_END_DETAIL_WRONG_EVENT_KIND   17u  /* e.g. music API on a non-music playback */
#define SND_END_DETAIL_RESERVATION_FULL   18u
/* Stage 3 (coverage, D-133): warning detail only (SND_ERR_LIMIT_REACHED, object = playback):
 * a voice plays without its heavy voice effects (no free voice-effect slot, or the chain's
 * state does not fit snd_config voice_effect_bytes). */
#define SND_END_DETAIL_VOICE_EFFECT_SLOTS 19u

typedef uint32_t snd_bank_state;
#define SND_BANK_STATE_UNLOADED  0u
#define SND_BANK_STATE_LOADING   1u
#define SND_BANK_STATE_LOADED    2u
#define SND_BANK_STATE_FAILED    3u
#define SND_BANK_STATE_UNLOADING 4u

typedef uint32_t snd_unload_mode; /* 10.3 */
#define SND_UNLOAD_STOP_AND_UNLOAD 0u
#define SND_UNLOAD_IF_UNUSED       1u

typedef uint32_t snd_transport_state; /* 8.1 */
#define SND_TRANSPORT_STOPPED 0u
#define SND_TRANSPORT_PLAYING 1u
#define SND_TRANSPORT_PAUSED  2u

typedef uint32_t snd_synth_mode; /* 5.2 */
#define SND_SYNTH_BUFFERED    0u /* default: normal worker renders ahead into a ring */
#define SND_SYNTH_LOW_LATENCY 1u /* opt-in: called synchronously on an RT worker */

typedef uint32_t snd_user_buffer_mode; /* 5.1 */
#define SND_USER_BUFFER_STREAM 0u /* ring: game keeps writing ahead of the read position */
#define SND_USER_BUFFER_STATIC 1u /* written once (or rewritten while stopped), played like a clip */

typedef uint32_t snd_listener_mode; /* 4.5 */
#define SND_LISTENER_NEAREST  0u
#define SND_LISTENER_WEIGHTED 1u
#define SND_LISTENER_SPLIT    2u /* per-listener outputs (split screen) */

typedef uint32_t snd_focus_mode; /* 2.6 */
#define SND_FOCUS_CONTINUE     0u
#define SND_FOCUS_SILENCE      1u
#define SND_FOCUS_PER_CATEGORY 2u /* categories flagged "mute on focus loss" in the bank */

typedef uint32_t snd_log_level;
#define SND_LOG_DEBUG 0u
#define SND_LOG_INFO  1u
#define SND_LOG_WARN  2u
#define SND_LOG_ERROR 3u

/* Memory tags (3.3 区分). Used by IAllocator and by snd_stats. */
typedef uint32_t snd_mem_tag;
#define SND_MEM_TABLES        0u
#define SND_MEM_FRAME_ARENA   1u
#define SND_MEM_THREAD_ARENA  2u
#define SND_MEM_STREAM_POOL   3u
#define SND_MEM_DECODER_POOL  4u
#define SND_MEM_DSP_POOL      5u
#define SND_MEM_PCM_CACHE     6u
#define SND_MEM_BANK          7u
#define SND_MEM_COMMAND_ARENA 8u  /* per-thread command arenas + reserves */
#define SND_MEM_NOTIFY        9u  /* end flags, event ring, triple buffers */
#define SND_MEM_LIVELINK     10u
#define SND_MEM_MISC         11u
#define SND_MEM_TAG_COUNT    12u

/* ------------------------------------------------------------------------- */
/* Time and scheduling (8.1, 8.2)                                             */
/* ------------------------------------------------------------------------- */
/* Musical position. All fields 0-based: bar 0 beat 0 tick 0 is the start. */
typedef struct snd_musical_time {
  int32_t bar;
  int32_t beat;
  int32_t tick; /* 0 .. SND_TICKS_PER_BEAT-1 */
} snd_musical_time;

typedef uint32_t snd_when_kind;
#define SND_WHEN_IMMEDIATE     0u /* at the block in which the command is applied */
#define SND_WHEN_NEXT_BEAT     1u
#define SND_WHEN_NEXT_BAR      2u
#define SND_WHEN_BARS_AFTER    3u /* count = N: bar line N bars after the current bar's start (N>=1) */
#define SND_WHEN_GRID          4u /* count = note division (4 = quarter, 8 = 1/8, 16 = 1/16, 3*k triplets allowed) */
#define SND_WHEN_NEXT_MARKER   5u /* value = marker id (0 = any marker) of the transport's current segment */
#define SND_WHEN_SEGMENT_END   6u
#define SND_WHEN_CLOCK_SAMPLE  7u /* value = absolute common-clock sample (PlayScheduled) */
#define SND_WHEN_DELAY_US      8u /* value = microseconds after the apply block start (PlayDelayed) */

#define SND_WHEN_FLAG_PICKUP_ALIGN 0x01u /* align the material's pickup marker (auftakt) to the target (8.2) */

/*
 * "When" for every reservable request (8.2). 32 bytes, POD.
 * Musical kinds (NEXT_BEAT..SEGMENT_END) need a valid transport. If the
 * transport is invalid/destroyed at apply time the request is treated as
 * IMMEDIATE and an SND_EVENT_WARNING with detail SND_END_DETAIL_TRANSPORT_GONE
 * is posted.
 */
typedef struct snd_when {
  snd_transport_handle transport; /* musical kinds only */
  uint64_t value;                 /* CLOCK_SAMPLE / DELAY_US / NEXT_MARKER */
  int32_t offset_ticks;           /* signed offset after quantisation (negative = earlier) */
  uint32_t count;                 /* BARS_AFTER / GRID */
  uint8_t kind;                   /* snd_when_kind */
  uint8_t flags;                  /* SND_WHEN_FLAG_* */
  uint8_t reserved[6];            /* must be 0 */
} snd_when;
SND_STATIC_ASSERT(sizeof(snd_when) == 32, "snd_when must be 32 bytes");

typedef struct snd_vec3 {
  float x, y, z;
} snd_vec3;

typedef struct snd_listener_desc {
  snd_vec3 position;
  snd_vec3 forward; /* unit */
  snd_vec3 up;      /* unit */
  snd_vec3 velocity;
  float weight;     /* SND_LISTENER_WEIGHTED only */
  uint32_t enabled; /* 0/1 */
} snd_listener_desc;

typedef struct snd_transport_desc {
  float bpm;              /* > 0 */
  uint16_t beats_per_bar; /* time signature numerator, >= 1 */
  uint16_t beat_unit;     /* denominator: 2, 4, 8, 16 */
  uint32_t start_playing; /* 0/1: start immediately (otherwise Stopped) */
  uint32_t reserved;
} snd_transport_desc;

/* Read-only snapshot values (2.1: consistent as of the latest Update()) */
typedef struct snd_position {
  uint64_t frames;           /* playback-local frames rendered since start (internal rate) */
  double seconds;            /* frames / internal sample rate */
  snd_musical_time musical;  /* valid if has_musical */
  uint32_t has_musical;      /* playback owns or follows a transport / query on a transport */
  uint32_t reserved;
  uint64_t clock_sample;     /* common clock at the snapshot */
} snd_position;

typedef struct snd_meter {
  uint32_t channels;
  uint32_t reserved;
  float peak[SND_MAX_CHANNELS]; /* linear, max over the last published period */
  float rms[SND_MAX_CHANNELS];  /* linear */
  float loudness_short;         /* LUFS, short-term (method fixed in stage 3) */
  float loudness_integrated;    /* LUFS */
  uint64_t clock_sample;
} snd_meter;

typedef struct snd_stats {
  uint64_t block_index;      /* number of blocks rendered */
  uint64_t clock_sample;     /* common clock */
  uint32_t playbacks;
  uint32_t real_voices;
  uint32_t virtual_voices;
  uint32_t streams;
  uint32_t lod_level;        /* 0 = full quality (2.4) */
  uint32_t underruns;        /* cumulative (2.2) */
  uint32_t stream_stalls;    /* cumulative (6.3) */
  uint32_t late_chunks;      /* cumulative chunks dropped at the deadline (2.3) */
  uint32_t dropped_events;   /* event ring overflow (2.1) */
  uint32_t rejected_commands;/* recording rejected (2.1) */
  /* must-deliver values lost because the reserve region and the coalescing fallback's
   * parameter table were both full (CONTRACTS.md D-11); coalesced commands are delivered
   * and counted in fallback_commands instead */
  uint32_t reserve_overflows;
  /* 1.2 (D-104 note, was reserved0): must-deliver commands that did not fit the reserve
   * region and were coalesced into the fallback section (delivered), cumulative */
  uint32_t fallback_commands;
  float block_time_avg_us;
  float block_time_max_us;
  float block_budget_us;     /* block duration * target utilisation */
  float output_latency_s;    /* IOutputDevice::OutputLatencySeconds + render ahead */
  uint64_t memory_used[SND_MEM_TAG_COUNT];
  uint64_t memory_budget[SND_MEM_TAG_COUNT];
} snd_stats;

/* ------------------------------------------------------------------------- */
/* Dynamic generation (5)                                                     */
/* ------------------------------------------------------------------------- */
#define SND_RENDER_FLAG_LOW_LATENCY 0x01u
#define SND_RENDER_FLAG_FIRST_BLOCK 0x02u
#define SND_RENDER_FLAG_RELEASING   0x04u /* playback is Stopping */

/* Passed to synthesis callbacks (5.2) and plugin effects. */
typedef struct snd_render_context {
  uint64_t clock_sample;        /* common clock of the first frame to render */
  snd_playback_handle playback; /* owner playback (0 for bus effects) */
  const float* param_start;     /* parameter values at block start (per SynthDesc/Event param list) */
  const float* param_end;       /* values at block end; interpolate linearly per frame */
  uint32_t param_count;
  uint32_t sample_rate;         /* internal rate */
  uint32_t block_frames;        /* configured block size */
  uint32_t flags;               /* SND_RENDER_FLAG_* */
  /* 1.2 note (D-68, D-90): position of the followed transport at clock_sample in QUARTER
   * NOTES since its origin (PPQ position = ticks / SND_TICKS_PER_BEAT), not beats of the
   * signature's beat unit; -1 if the playback follows no transport. A synth follows the
   * transport named by the `when` it was started with (any kind with a valid transport);
   * bus effects get -1. Buffered callbacks get the value extrapolated at the tempo of the
   * last rendered block (tempo changes inside the render-ahead are not foreseen). */
  double transport_beats;
} snd_render_context;

typedef void (SND_CALL *snd_synth_callback)(void* user, float* const* out, uint32_t channels,
                                            uint32_t frames, const snd_render_context* ctx);
/* Generic function pointer, used to carry a C++ callback through the C ABI. */
typedef void (SND_CALL *snd_fnptr)(void);

typedef struct snd_synth_desc {
  snd_synth_callback callback; /* C callback, or NULL when cpp_callback is set */
  snd_fnptr cpp_callback;      /* reserved for the C++ wrapper (snd::SynthCallback, cast back by api) */
  void* user;
  uint32_t channels;           /* 1..SND_MAX_CHANNELS */
  snd_synth_mode mode;
  uint32_t ahead_blocks;       /* BUFFERED ring depth; 0 = Config.tuning.callbackAheadBlocks */
  uint32_t priority;           /* voice priority (0 = event template / default) */
  snd_id bus;                  /* output bus; SND_ID_NONE = master */
  snd_id event_template;       /* optional event providing routing, 3D and limits; NONE = defaults */
  float volume;                /* linear */
  uint32_t reserved;
} snd_synth_desc;

/* 1.4 (D-248): a sound as computable waveform data, played without an event. A Patch is a
 * graph of at most SND_PATCH_MAX_NODES nodes in dependency order (an input names an earlier
 * node), the last one SND_PATCH_OUTPUT (the PTCH v1 node table, bank-format.md). Values run
 * per sample and are limited to [-16, 16]; the output to [-1, 1]. */
#define SND_PATCH_MAX_NODES 16u
#define SND_PATCH_NO_INPUT 255u /* snd_patch_node.a / b: no input */
#define SND_PATCH_INPUTS 8u     /* game values per playback (snd_set_playback_input) */
/* snd_patch_node.op and its arguments (unused arguments must be 0):
 *   CONSTANT     arg0 value [-16, 16]
 *   OSCILLATOR   arg0 Hz [0, 192000], arg1 duty [0, 1], waveform 0 sine 1 saw 2 square
 *                3 triangle 4 pulse; b (optional, 1.4): octaves added to the frequency
 *   WHITE_NOISE  -
 *   ADD          a + b          MULTIPLY  a * b
 *   LOWPASS      a filtered, arg0 cutoff Hz [0, 192000]; b (optional, 1.4): octaves added
 *   ADSR         arg0..3 attack / decay seconds, sustain [0, 1], release seconds (<= 60)
 *   LFO          sine, arg0 Hz [0, 200]          RANDOM_HOLD  arg0 Hz [0, 200]
 *   CLIP         a limited to +-arg0 [0, 16]     OUTPUT       a, the last node
 *   INPUT        (1.4, D-246) game value arg0 (index 0..7, an integer), glide arg1 seconds
 *                [0, 10], arg2 = the value until the game sets one [-16, 16]
 *   RANDOM       (1.4, D-247) arg0 + (arg1 - arg0) * u, u in [0, 1) fixed per voice by the
 *                play's seed; arg0, arg1 in [-16, 16]
 * 1.4 stage 2 (D-249). b (optional) on BANDPASS, HIGHPASS, PHASE_MOD and COMB adds octaves:
 *   BANDPASS     a filtered, arg0 centre Hz [0, 192000], arg1 Q [0.1, 64]; gain 1 at the centre
 *   HIGHPASS     a filtered, arg0 cutoff Hz [0, 192000] (one pole)
 *   PHASE_MOD    sine at arg0 Hz [0, 192000] whose phase moves by a x arg1 cycles (FM);
 *                arg1 index [0, 16]
 *   RAMP         arg0 to arg1 [-16, 16] in a straight line over arg2 seconds [0, 60], then arg1
 *                (into an oscillator's b: a pitch envelope in octaves)
 *   SHAPER       tanh(arg0 x a) / tanh(arg0), arg0 drive [0, 64]; 0 passes a through
 *   DELAY        a delayed by arg0 seconds [0, 1], feedback arg1 [-0.99, 0.99], wet arg2 [0, 1]
 *   COMB         a plus its past output delayed by 1 / arg0 seconds (arg0 Hz [1, 20000]) times
 *                feedback arg1 [-0.999, 0.999], low-passed by damping arg2 [0, 1] (a plucked
 *                string when a is a short burst of noise)
 *   A voice's DELAY and COMB nodes share SND_PATCH_DELAY_FRAMES frames of delay memory, split
 *   evenly; a longer delay is held at the node's share. At most SND_PATCH_DELAY_VOICES voices
 *   with such nodes play at once; the next one ends with SND_END_REJECTED /
 *   SND_END_DETAIL_VOICE_LIMIT. */
#define SND_PATCH_CONSTANT 0u
#define SND_PATCH_OSCILLATOR 1u
#define SND_PATCH_WHITE_NOISE 2u
#define SND_PATCH_ADD 3u
#define SND_PATCH_MULTIPLY 4u
#define SND_PATCH_LOWPASS 5u
#define SND_PATCH_ADSR 6u
#define SND_PATCH_LFO 7u
#define SND_PATCH_RANDOM_HOLD 8u
#define SND_PATCH_CLIP 9u
#define SND_PATCH_OUTPUT 10u
#define SND_PATCH_INPUT 11u
#define SND_PATCH_RANDOM 12u
#define SND_PATCH_BANDPASS 13u   /* 1.4 stage 2 (D-249) */
#define SND_PATCH_HIGHPASS 14u
#define SND_PATCH_PHASE_MOD 15u
#define SND_PATCH_RAMP 16u
#define SND_PATCH_SHAPER 17u
#define SND_PATCH_DELAY 18u
#define SND_PATCH_COMB 19u
#define SND_PATCH_DELAY_FRAMES 4096u
#define SND_PATCH_DELAY_VOICES 32u
typedef struct snd_patch_node {
  uint8_t op;       /* SND_PATCH_* */
  uint8_t a, b;     /* inputs: indices of earlier nodes, or SND_PATCH_NO_INPUT */
  uint8_t waveform; /* OSCILLATOR only, else 0 */
  float arg[4];
} snd_patch_node;
SND_STATIC_ASSERT(sizeof(snd_patch_node) == 20, "snd_patch_node must be 20 bytes");

typedef struct snd_patch_desc {
  uint32_t struct_size;        /* sizeof(snd_patch_desc) */
  uint32_t node_count;         /* 2..SND_PATCH_MAX_NODES */
  const snd_patch_node* nodes; /* copied by the call */
  double gate_seconds;         /* > 0: the ADSR nodes release this long after the start and
                                  the playback ends when they are done; 0 = held until stopped */
  uint32_t seed;               /* RANDOM / noise nodes; the same seed gives the same sound;
                                  0 = a new seed for each play */
  uint32_t priority;           /* voice priority (0 = event template / default) */
  snd_id bus;                  /* output bus; SND_ID_NONE = master */
  snd_id event_template;       /* optional event providing routing, 3D and limits */
  float volume;                /* linear, [0, SND_ENTRY_MAX_VOLUME] */
  uint32_t reserved;           /* 0 */
} snd_patch_desc;

typedef struct snd_granular_desc {
  uint32_t struct_size;     /* sizeof(snd_granular_desc) */
  snd_id asset;             /* snd_hash_id of the name of a resident PCM asset of a loaded bank */
  /* The ranges of a bank granular synth (project-format.md): */
  float density;            /* grains per second, [0, 384000] */
  float length_ms;          /* grain length, [0, 1000] */
  float position;           /* read position in the asset, [0, 1] */
  float position_jitter;    /* half-width around position, [0, 1] */
  float pitch_cents;        /* grain transposition, [-4800, 4800] */
  float pitch_jitter_cents; /* random transposition per grain, [0, 4800] */
  uint32_t window;          /* 0 Hann, 1 triangle, 2 rectangle */
  uint32_t seed;            /* grain randomness; 0 = a new seed for each play */
  uint32_t priority;
  snd_id bus;
  snd_id event_template;
  float volume;             /* linear, [0, SND_ENTRY_MAX_VOLUME] */
} snd_granular_desc;

/* 1.4 stage 3 (D-251): a sound as a set of decaying sinusoids (modal synthesis: a struck or
 * plucked object). Each mode rings at frequency_hz and falls by 60 dB in decay_seconds; the
 * excitation (an impulse, or a burst of noise) starts every mode at once. A bank Patch synth
 * may hold the same data (the MODL program, bank-format.md), up to SND_MODAL_MAX_MODES modes;
 * snd_play_modal takes up to SND_MODAL_PLAY_MAX_MODES (the program travels in the command). */
#define SND_MODAL_MAX_MODES 32u
#define SND_MODAL_PLAY_MAX_MODES 25u
#define SND_MODAL_IMPULSE 0u
#define SND_MODAL_NOISE 1u
typedef struct snd_modal_mode {
  float frequency_hz;  /* [1, 192000]; a mode at or above half the output rate is silent */
  float decay_seconds; /* time to -60 dB, [0.001, 60] */
  float amplitude;     /* [-16, 16]; the output is limited to [-1, 1] */
} snd_modal_mode;
SND_STATIC_ASSERT(sizeof(snd_modal_mode) == 12, "snd_modal_mode must be 12 bytes");
typedef struct snd_modal_desc {
  uint32_t struct_size;        /* sizeof(snd_modal_desc) */
  uint32_t mode_count;         /* 1..SND_MODAL_PLAY_MAX_MODES */
  const snd_modal_mode* modes; /* copied by the call */
  uint32_t excitation;         /* SND_MODAL_IMPULSE or SND_MODAL_NOISE */
  float burst_seconds;         /* noise burst length, [0, 0.1] (impulse: ignored, any value in range) */
  float brightness_hz;         /* one-pole lowpass on the excitation, [0, 192000]; 0 = none (brightest) */
  float jitter_cents;          /* each mode detuned per play by up to +- this, [0, 100] (from the seed) */
  float decay_scale;           /* multiplies every decay time, [0.01, 100] */
  uint32_t seed;               /* jitter and noise; 0 = a new seed for each play */
  uint32_t priority;           /* voice priority (0 = event template / default) */
  snd_id bus;                  /* output bus; SND_ID_NONE = master */
  snd_id event_template;       /* optional event providing routing, 3D and limits */
  float volume;                /* linear, [0, SND_ENTRY_MAX_VOLUME] */
  uint32_t reserved[2];        /* 0 */
} snd_modal_desc;

typedef struct snd_user_buffer_desc {
  float* const* channels;      /* game-owned memory, non-interleaved, valid until the buffer is released */
  uint32_t channel_count;      /* 1..SND_MAX_CHANNELS */
  uint32_t frames;             /* capacity per channel */
  uint32_t sample_rate;        /* 0 = internal rate */
  snd_user_buffer_mode mode;
  uint32_t loop;               /* STATIC: loop the written region */
  uint32_t reserved;
} snd_user_buffer_desc;

typedef struct snd_input_desc {
  uint32_t device_index;       /* platform input index (0 = default) */
  uint32_t channels;
  snd_id bus;                  /* NONE = master */
  uint32_t reserved;
} snd_input_desc;

/* ------------------------------------------------------------------------- */
/* Notifications delivered inside Update() on the owner thread (2.1, 13.1)    */
/* ------------------------------------------------------------------------- */
typedef struct snd_timing {
  uint64_t clock_sample;        /* when the moment happens on the common clock */
  double audible_delay_seconds; /* estimated time from callback delivery until it leaves the speaker (may be < 0) */
} snd_timing;

typedef struct snd_callbacks {
  void* user;
  /* Playback ended (any reason). Delivered exactly once per playback, never lost (2.1). */
  void (SND_CALL *on_end)(void* user, snd_playback_handle playback, snd_end_reason reason,
                          snd_end_detail detail);
  /* Marker crossed in a playing clip / segment. May be dropped on event ring overflow. */
  void (SND_CALL *on_marker)(void* user, snd_playback_handle playback, snd_id marker,
                             const snd_timing* timing);
  /* Beat of a transport (bar start when position->beat == 0). May be dropped on overflow. */
  void (SND_CALL *on_beat)(void* user, snd_transport_handle transport,
                           const snd_musical_time* position, const snd_timing* timing);
  /* Asynchronous error or warning not tied to a playback end. object = handle value or id. */
  void (SND_CALL *on_error)(void* user, snd_result code, uint32_t detail, uint64_t object);
  /* LoadBankAsync finished (result SND_OK or the failure). Never lost. */
  void (SND_CALL *on_bank_loaded)(void* user, snd_bank_handle bank, snd_result result);
  /* Log record; `format` is a static printf-style string, args are raw 64-bit values. */
  void (SND_CALL *on_log)(void* user, snd_log_level level, const char* format, uint64_t arg0,
                          uint64_t arg1);
} snd_callbacks;

/* ------------------------------------------------------------------------- */
/* Output device facts (1.3, D-221..D-226)                                    */
/* ------------------------------------------------------------------------- */
/* What kind of device Sonus plays on. 0 = unknown: never guessed. Kinds, transports and
 * layouts stay < 32 (D-221). */
typedef uint32_t snd_device_kind;
#define SND_DEVICE_KIND_UNKNOWN              0u
#define SND_DEVICE_KIND_BUILTIN_SPEAKER      1u
#define SND_DEVICE_KIND_BUILTIN_EARPIECE     2u
#define SND_DEVICE_KIND_SPEAKERS             3u  /* external */
#define SND_DEVICE_KIND_HEADPHONES           4u
#define SND_DEVICE_KIND_HEADSET              5u  /* wired, with mic */
#define SND_DEVICE_KIND_LINE_OUT             6u
#define SND_DEVICE_KIND_HDMI                 7u  /* TV / monitor / receiver over HDMI or DisplayPort */
#define SND_DEVICE_KIND_SPDIF                8u
#define SND_DEVICE_KIND_BLUETOOTH            9u  /* form unknown */
#define SND_DEVICE_KIND_BLUETOOTH_HEADPHONES 10u
#define SND_DEVICE_KIND_BLUETOOTH_HEADSET    11u /* hands-free profile */
#define SND_DEVICE_KIND_BLUETOOTH_SPEAKER    12u
/* External audio interface on USB / Thunderbolt / FireWire / PCI; like BLUETOOTH a connection
 * class: what is plugged into it (speakers, headphones, a headset) is NOT reported. */
#define SND_DEVICE_KIND_EXTERNAL_DAC         13u
#define SND_DEVICE_KIND_NETWORK              14u /* AirPlay, AVB, IP, remote session */
#define SND_DEVICE_KIND_CAR_AUDIO            15u
#define SND_DEVICE_KIND_HEARING_AID          16u
#define SND_DEVICE_KIND_VIRTUAL              17u /* aggregate / software */

typedef uint32_t snd_device_transport;
#define SND_DEVICE_TRANSPORT_UNKNOWN      0u
#define SND_DEVICE_TRANSPORT_BUILTIN      1u
#define SND_DEVICE_TRANSPORT_ANALOG       2u
#define SND_DEVICE_TRANSPORT_USB          3u
#define SND_DEVICE_TRANSPORT_BLUETOOTH    4u
#define SND_DEVICE_TRANSPORT_BLUETOOTH_LE 5u
#define SND_DEVICE_TRANSPORT_HDMI         6u
#define SND_DEVICE_TRANSPORT_DISPLAYPORT  7u
#define SND_DEVICE_TRANSPORT_SPDIF        8u
#define SND_DEVICE_TRANSPORT_THUNDERBOLT  9u
#define SND_DEVICE_TRANSPORT_FIREWIRE     10u
#define SND_DEVICE_TRANSPORT_PCI          11u
#define SND_DEVICE_TRANSPORT_NETWORK      12u
#define SND_DEVICE_TRANSPORT_VIRTUAL      13u

/* Speaker positions = WAVEFORMATEXTENSIBLE dwChannelMask bits. */
#define SND_SPEAKER_FRONT_LEFT            0x1u
#define SND_SPEAKER_FRONT_RIGHT           0x2u
#define SND_SPEAKER_FRONT_CENTER          0x4u
#define SND_SPEAKER_LOW_FREQUENCY         0x8u
#define SND_SPEAKER_BACK_LEFT             0x10u
#define SND_SPEAKER_BACK_RIGHT            0x20u
#define SND_SPEAKER_FRONT_LEFT_OF_CENTER  0x40u
#define SND_SPEAKER_FRONT_RIGHT_OF_CENTER 0x80u
#define SND_SPEAKER_BACK_CENTER           0x100u
#define SND_SPEAKER_SIDE_LEFT             0x200u
#define SND_SPEAKER_SIDE_RIGHT            0x400u
#define SND_SPEAKER_TOP_CENTER            0x800u
#define SND_SPEAKER_TOP_FRONT_LEFT        0x1000u
#define SND_SPEAKER_TOP_FRONT_CENTER      0x2000u
#define SND_SPEAKER_TOP_FRONT_RIGHT       0x4000u
#define SND_SPEAKER_TOP_BACK_LEFT         0x8000u
#define SND_SPEAKER_TOP_BACK_CENTER       0x10000u
#define SND_SPEAKER_TOP_BACK_RIGHT        0x20000u
#define SND_SPEAKER_MASK_DEFINED          0x3FFFFu
#define SND_SPEAKER_MASK_TOP              0x3F800u

/* Classified bed of speaker_mask (without the LFE and TOP bits), exact match. */
typedef uint32_t snd_speaker_layout;
#define SND_SPEAKER_LAYOUT_UNKNOWN    0u /* mask 0 */
#define SND_SPEAKER_LAYOUT_MONO       1u /* 0x004 */
#define SND_SPEAKER_LAYOUT_STEREO     2u /* 0x003 */
#define SND_SPEAKER_LAYOUT_QUAD       3u /* 0x033 or 0x603 */
#define SND_SPEAKER_LAYOUT_SURROUND_5 4u /* 0x037 or 0x607 */
#define SND_SPEAKER_LAYOUT_SURROUND_7 5u /* 0x637 */
/* OTHER: any other non-zero mask, and also when the device's own mask named positions outside
 * SND_SPEAKER_MASK_DEFINED (speaker_mask then holds only the representable bits, so a mask such as 0x3 can come
 * with layout OTHER). */
#define SND_SPEAKER_LAYOUT_OTHER      6u

typedef uint32_t snd_device_info_source;
#define SND_DEVICE_INFO_SOURCE_NONE     0u /* no OS backend of Sonus and no host report yet: unknown, name "" */
#define SND_DEVICE_INFO_SOURCE_PLATFORM 1u /* Sonus's OS backend is the device (its facts may all be unknown) */
#define SND_DEVICE_INFO_SOURCE_HOST     2u /* snd_report_output_device */

/* snd_output_device_info.flags */
#define SND_DEVICE_INFO_LOST             0x1u  /* the device is gone; other values = last known */
#define SND_DEVICE_INFO_NAME_TRUNCATED   0x2u
#define SND_DEVICE_INFO_NAME_REPLACED    0x4u  /* invalid UTF-8 / control / bidi replaced or removed */
#define SND_DEVICE_INFO_HEIGHT_SPEAKERS  0x8u  /* TOP_* bits present, not rendered */
#define SND_DEVICE_INFO_MULTIPLE_OUTPUTS 0x10u
#define SND_DEVICE_INFO_LATENCY_REPORTED 0x20u /* latency came from the host's report */
#define SND_DEVICE_NAME_BYTES 128u

typedef struct snd_output_device_info {   /* 184 bytes; offsets 0..36 u32, 40 double, 48, 52, name 56 */
  uint32_t struct_size;
  snd_device_kind kind;
  snd_device_transport transport;
  snd_speaker_layout speaker_layout;
  uint32_t speaker_mask;          /* SND_SPEAKER_*; 0 = unknown */
  uint32_t speaker_count;         /* bits set in speaker_mask */
  uint32_t channels;              /* stream channels Sonus delivers (IOutputDevice::Channels) */
  uint32_t render_channels;       /* Config.output_channels as rendered (0 -> 2); fixed at create */
  uint32_t sample_rate;           /* IOutputDevice::SampleRate */
  uint32_t flags;                 /* SND_DEVICE_INFO_* */
  double output_latency_seconds;  /* estimate fed to core (8.1); >= 0 */
  uint32_t change_count;          /* changes since snd_create (0 = state at create) */
  snd_device_info_source source;
  char name[SND_DEVICE_NAME_BYTES]; /* UTF-8, NUL-terminated, zero-filled, "" = none */
} snd_output_device_info;
typedef void (SND_CALL *snd_device_changed_fn)(void* user, const snd_output_device_info* info);

typedef uint32_t snd_device_raw_source;
#define SND_DEVICE_RAW_NONE 0u
#define SND_DEVICE_RAW_ANDROID 1u /* raw_type = AudioDeviceInfo.getType(); raw_channel_mask = CHANNEL_OUT_* mask or 0 */

typedef struct snd_output_device_report { /* 168 bytes; double at 32, name at 40 */
  uint32_t struct_size;
  snd_device_kind kind;            /* 0 = not reported (raw may fill it) */
  snd_device_transport transport;  /* 0 = not reported */
  uint32_t speaker_mask;           /* SND_SPEAKER_* only; 0 = not reported */
  snd_device_raw_source raw_source;
  int32_t raw_type;
  uint32_t raw_channel_mask;
  uint32_t reserved;               /* 0 */
  double output_latency_seconds;   /* < 0 = not reported; else [0, 60) */
  char name[SND_DEVICE_NAME_BYTES];
} snd_output_device_report;

/* Fill `r` with "nothing reported": struct_size, zeros, latency -1.0, name all 0. Thread: any. */
static inline void snd_output_device_report_init(snd_output_device_report* r) {
  if (r == NULL) return;
  r->struct_size = (uint32_t)sizeof(snd_output_device_report);
  r->kind = SND_DEVICE_KIND_UNKNOWN;
  r->transport = SND_DEVICE_TRANSPORT_UNKNOWN;
  r->speaker_mask = 0u;
  r->raw_source = SND_DEVICE_RAW_NONE;
  r->raw_type = 0;
  r->raw_channel_mask = 0u;
  r->reserved = 0u;
  r->output_latency_seconds = -1.0;
  for (uint32_t i = 0u; i < SND_DEVICE_NAME_BYTES; ++i) r->name[i] = '\0';
}

/* ------------------------------------------------------------------------- */
/* Output profiles (1.3, D-227..D-232)                                        */
/* ------------------------------------------------------------------------- */
typedef uint32_t snd_output_profile_mode;
#define SND_OUTPUT_PROFILE_AUTO   0u /* follow the device: bank profile, else built-in */
#define SND_OUTPUT_PROFILE_MANUAL 1u /* snd_select_output_profile */
#define SND_OUTPUT_PROFILE_OFF    2u /* neutral: no snapshot, pan, no output stage, device latency */

typedef uint32_t snd_spatial_mode;
#define SND_SPATIAL_MODE_INHERIT  0u /* bank rows only: the built-in value */
#define SND_SPATIAL_MODE_PAN      1u
#define SND_SPATIAL_MODE_BINAURAL 2u

typedef uint32_t snd_latency_policy;
#define SND_LATENCY_POLICY_INHERIT            0u
#define SND_LATENCY_POLICY_DEVICE             1u /* what the device reports */
#define SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET 2u
#define SND_LATENCY_POLICY_OFFSET_ONLY        3u

typedef uint32_t snd_output_stage;
#define SND_OUTPUT_STAGE_INHERIT         0u
#define SND_OUTPUT_STAGE_OFF             1u
#define SND_OUTPUT_STAGE_COMPACT_SPEAKER 2u /* low cut + stronger dynamics */
#define SND_OUTPUT_STAGE_TELEVISION      3u /* mild */

typedef uint32_t snd_output_profile_source;
#define SND_OUTPUT_PROFILE_SOURCE_NONE    0u /* mode OFF */
#define SND_OUTPUT_PROFILE_SOURCE_BUILTIN 1u
#define SND_OUTPUT_PROFILE_SOURCE_BANK    2u

/* snd_output_profile_state.flags */
#define SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING  0x1u
#define SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE   0x2u
#define SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK 0x4u
#define SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK 0x8u
#define SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE     0x10u
#define SND_OUTPUT_PROFILE_FLAG_TRANSITIONING     0x20u
#define SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND  0x40u

typedef struct snd_output_profile_state { /* 96 bytes; u32/float at 0..68, doubles at 72, 80, 88 */
  uint32_t struct_size;
  snd_output_profile_mode mode;
  snd_output_profile_source source;
  snd_id profile;                     /* OPRF id when source == BANK, else 0 */
  snd_device_kind device_kind;        /* device the selection used (manual kind / live override included) */
  snd_device_transport device_transport;
  snd_speaker_layout device_layout;
  uint32_t device_channels;
  uint32_t render_channels;
  snd_id snapshot;                    /* 0 = none */
  snd_spatial_mode spatial_requested;
  snd_spatial_mode spatial_effective; /* PAN or BINAURAL */
  snd_latency_policy latency_policy;
  snd_output_stage stage;
  float stage_amount;                 /* 0..1 */
  float transition_seconds;           /* of the last switch */
  uint32_t flags;                     /* SND_OUTPUT_PROFILE_FLAG_* */
  uint32_t change_count;              /* selection changes since create: switches of what is applied (bank id,
                                         resolved fields, effective spatial mode); a change of mode, source or
                                         device fields alone is not counted */
  double device_latency_seconds;      /* sampled when the query runs (the device value is not part of the status write) */
  double latency_offset_seconds;      /* profile offset + player offset; same status write as latency_policy */
  double timing_latency_seconds;      /* (policy != OFFSET_ONLY ? device_latency_seconds : 0) + latency_offset_seconds */
} snd_output_profile_state;

/* ------------------------------------------------------------------------- */
/* Binaural rendering (1.3, D-236, D-237)                                     */
/* ------------------------------------------------------------------------- */
typedef uint32_t snd_binaural_quality;
#define SND_BINAURAL_QUALITY_BASIC 0u /* ITD + head shadow + rear shelf + near field */
#define SND_BINAURAL_QUALITY_PINNA 1u /* + pinna reflections */

/* snd_binaural_info.path */
#define SND_BINAURAL_PATH_NONE        0u /* capacity 0 or mono render */
#define SND_BINAURAL_PATH_VOICE       1u /* stereo render: per voice */
#define SND_BINAURAL_PATH_VIRTUALISER 2u /* 4 / 6 / 8 channel render: speaker bed folded to L/R */

/* path VIRTUALISER: per-voice binaural is off; voice_limit, voices_binaural and voices_full are 0 (the bed's
 * virtual speakers always run). */
typedef struct snd_binaural_info {   /* 40 bytes */
  uint32_t struct_size;
  uint32_t capacity;        /* max_binaural_voices after clamping; 0 = unavailable */
  uint32_t render_channels;
  uint32_t path;            /* SND_BINAURAL_PATH_* */
  uint32_t requested;       /* 1 = the active profile's effective spatial mode is binaural */
  float mode_weight;        /* 0..1 crossfade position at the last block */
  uint32_t voice_limit;     /* effective limit at the last block (capacity, LOD) */
  uint32_t voices_binaural; /* real voices with binaural weight > 0 (= per-voice kernels run); may exceed
                               voice_limit while voices cross-fade, never above capacity + max(1, capacity / 2) */
  uint32_t voices_full;     /* real voices with binaural weight 1 */
  snd_binaural_quality quality;
} snd_binaural_info;

/* Local axes: line = right, rectangle = right and forward, box = all three. */
typedef uint32_t snd_emitter_shape;
#define SND_EMITTER_SHAPE_POINT     0u
#define SND_EMITTER_SHAPE_LINE      1u
#define SND_EMITTER_SHAPE_RECTANGLE 2u
#define SND_EMITTER_SHAPE_BOX       3u

SND_EXTERN_C_END

#endif /* SND_TYPES_H */
