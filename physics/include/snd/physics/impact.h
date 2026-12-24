/*
 * Physical-model impact synthesis from base waveforms and difference
 * parameters (design.md 9.6).
 *
 * An impact is the response of an object (a bar, a plate, ...) to a short
 * force. The object's resonances (modes) do not depend on the hit, so the
 * response to a unit impulse at one strike position is computed once: the
 * BASE WAVEFORM. A hit is then only its difference from that base: when it
 * starts, its impulse (strength), its contact time and which base it uses
 * (8 bytes encoded, snd_impact_hit_encode). Playing a hit convolves the base
 * with the hit's contact pulse (a short kernel, contact time x sample rate
 * taps) and scales it by the impulse, which is exact for the linear modal
 * model: the result equals the full modal synthesis of the same hit, down to
 * the tail cut of the base (trim_db).
 *
 * The strike position changes how much each mode is excited, so it is not a
 * difference parameter of one base: an object has one base per strike
 * position it is hit at (base_count rows of mode gains), and a hit names one.
 *
 * Pieces:
 *   1. Modes: snd_impact_beam_modes / snd_impact_plate_modes (built-in
 *      models), or any list of (frequency, decay) the caller computes.
 *   2. Gains: one row per base, the input gain of every mode for a strike at
 *      that position (snd_impact_beam_gains / snd_impact_plate_gains).
 *   3. Bank: snd_impact_bank_build renders the base waveforms into memory the
 *      caller provides (snd_impact_bank_bytes). Not real time: do it at load,
 *      on any thread. The bank is immutable afterwards and may be shared by
 *      any number of players and threads.
 *   4. Hits: snd_impact_hertz turns a collision (masses, radius, materials,
 *      speed, restitution) into the impulse and contact time of a hit
 *      (Hertz contact).
 *   5. Playback: snd_impact_render adds hits into a buffer (offline, tools,
 *      tests); snd_impact_player plays hits submitted while it runs (real
 *      time, a fixed number of active hits, no allocation, no lock), and its
 *      snd_impact_player_synth_callback plugs it into snd_play_synth.
 *
 * Signal model (the same as the physics sound lab demo):
 *   mode k: y[n] = c1 y[n-1] + c2 y[n-2] + x[n] + b1 x[n-1],
 *     R = exp(-decay / fs), w = 2 pi f / fs, c1 = 2 R cos w, c2 = -R^2,
 *     b1 = -R cos w, so the unit-impulse response is R^n cos(n w).
 *   base b: sum over k of gains[b][k] * R_k^n cos(n w_k), n = 0 ..
 *     round(max_seconds * fs) - 1, summed over the modes in double, stored as
 *     float. A mode is left out once R_k^n < 1e-12.
 *   contact pulse: a half-sine force F0 sin(pi t / tau), F0 = pi J / (2 tau),
 *     integrated over each sample period [j / fs, (j + 1) / fs) for J = 1:
 *     kernel[j] = (cos(pi j / (fs tau)) - cos(pi min(j + 1, fs tau) / (fs tau))) / 2,
 *     j = 0 .. ceil(fs tau) - 1, so the kernel sums to 1 (the impulse). tau = 0
 *     (or fs tau <= 1) is a single tap 1: the hit is J times the base.
 *   hit: out[s + n] += J * sum_j kernel[j] * base[n - j] (s = start frame),
 *     n = 0 .. base frames + taps - 2.
 *
 * Determinism: rendering is a pure function of the bank and the hits. The
 * player gives bit-identical output for any block size as long as the same
 * hits are assigned to the same slots (one order of summation per sample).
 *
 * No function here needs a snd_system; the player's synth callback is the only
 * link to one (snd_play_synth, design.md 5.2). The bank's sample rate should
 * be the system's internal rate (the callback does not resample).
 */
#ifndef SND_PHYSICS_IMPACT_H
#define SND_PHYSICS_IMPACT_H

#include <stddef.h>
#include <stdint.h>

#include "snd/types.h"

SND_EXTERN_C_BEGIN

/* ------------------------------------------------------------------------- */
/* Limits                                                                     */
/* ------------------------------------------------------------------------- */
#define SND_IMPACT_HIT_BYTES 8u                    /* one encoded hit */
#define SND_IMPACT_MAX_BASES 256u                  /* a hit names its base in one byte */
#define SND_IMPACT_MAX_MODES 4096u
#define SND_IMPACT_MAX_OFFSET_FRAMES 0xFFFFFFu     /* 24 bits: 349 s at 48 kHz */
#define SND_IMPACT_MAX_CONTACT_SECONDS 0.01f       /* longest contact pulse (10 ms) */
#define SND_IMPACT_MAX_BASE_SECONDS 60.0f
#define SND_IMPACT_MIN_SAMPLE_RATE 8000u
#define SND_IMPACT_MAX_SAMPLE_RATE 192000u
#define SND_IMPACT_MAX_STRENGTH 65504.0f           /* largest binary16 value */

/* ------------------------------------------------------------------------- */
/* Modes and built-in models                                                  */
/* ------------------------------------------------------------------------- */
typedef struct snd_impact_mode {
  float frequency_hz;      /* (0, sample_rate / 2) */
  float decay_per_second;  /* >= 0: the amplitude falls as exp(-decay t) */
} snd_impact_mode;

/* Free-free bar (Euler-Bernoulli), bent across its thickness. */
typedef struct snd_impact_beam {
  float length_m;           /* > 0 */
  float thickness_m;        /* > 0 */
  float youngs_modulus_pa;  /* > 0 */
  float density_kg_m3;      /* > 0 */
  float loss_factor;        /* >= 0: decay = pi f loss_factor + base_damping */
  float base_damping;       /* >= 0, 1/s */
} snd_impact_beam;

/* Simply supported rectangular plate, with radiation damping. */
typedef struct snd_impact_plate {
  float width_m;            /* > 0 (a) */
  float height_m;           /* > 0 (b) */
  float thickness_m;        /* > 0 */
  float youngs_modulus_pa;  /* > 0 */
  float density_kg_m3;      /* > 0 */
  float poisson_ratio;      /* [0, 0.5) */
  float loss_factor;        /* >= 0 */
  float base_damping;       /* >= 0, 1/s */
  float max_frequency_hz;   /* > 0: modes above are left out */
  uint32_t max_modes;       /* > 0: only the lowest max_modes are kept */
} snd_impact_plate;

/* Bar modes: the first 7 bending modes,
 *   f_n = (beta_n L)^2 / (2 pi L^2) * h * sqrt(E / (12 rho)),
 *   beta_n L = 4.7300408, 7.8532046, 10.9956078, 14.1371655, 17.2787596,
 *              20.4203522, 23.5619449 (ratios 1 : 2.76 : 5.40 : 8.93 ...),
 *   decay_n = pi f_n loss_factor + base_damping.
 * Modes with f <= 20 Hz or f >= 0.45 * sample_rate are left out (order kept).
 * Writes min(count, capacity) modes and returns count (out may be NULL with
 * capacity 0 to count). Returns 0 for an invalid beam or sample rate. */
SND_API uint32_t SND_CALL snd_impact_beam_modes(const snd_impact_beam* beam, uint32_t sample_rate,
                                                snd_impact_mode* out, uint32_t capacity);
/* Input gain of the same modes, in the same order, for a strike at u
 * (0 = one end, 1 = the other; clamped to [0, 1]): the free-free mode shape
 *   phi_n(u) = (cosh z + cos z - s_n (sinh z + sin z)) / 2, z = beta_n L u,
 *   s_n = (cosh beta_n L - cos beta_n L) / (sinh beta_n L - sin beta_n L).
 * Same count and return value as snd_impact_beam_modes. */
SND_API uint32_t SND_CALL snd_impact_beam_gains(const snd_impact_beam* beam, uint32_t sample_rate, float u,
                                                float* out, uint32_t capacity);

/* Plate modes: for m, n = 1 .. 39,
 *   f_mn = (pi / 2) sqrt(D / (rho h)) ((m / a)^2 + (n / b)^2),
 *   D = E h^3 / (12 (1 - nu^2)),
 *   coincidence fc = c^2 / (2 pi) sqrt(rho h / D), c = 343 m/s,
 *   radiation efficiency sigma = clamp(f / fc, 0.03, 1),
 *   decay = pi f loss_factor + (1.2 * 343 / (2 rho h)) sigma + base_damping.
 * Those with f <= max_frequency_hz, sorted by frequency (stable, m-major on
 * ties), the lowest max_modes, then without f <= 20 Hz or f >= 0.45 fs. Same
 * count and return value as snd_impact_beam_modes. */
SND_API uint32_t SND_CALL snd_impact_plate_modes(const snd_impact_plate* plate, uint32_t sample_rate,
                                                 snd_impact_mode* out, uint32_t capacity);
/* Input gain of the same modes for a strike at (x, y) (fractions of width
 * and height, clamped to [0, 1]): 2 sin(m pi x) sin(n pi y) sqrt(sigma) (the
 * square root of the radiation efficiency scales what reaches the air). */
SND_API uint32_t SND_CALL snd_impact_plate_gains(const snd_impact_plate* plate, uint32_t sample_rate, float x,
                                                 float y, float* out, uint32_t capacity);

/* ------------------------------------------------------------------------- */
/* Bank of base waveforms                                                     */
/* ------------------------------------------------------------------------- */
typedef struct snd_impact_object_desc {
  uint32_t sample_rate;          /* SND_IMPACT_MIN_SAMPLE_RATE .. MAX */
  uint32_t mode_count;           /* 1 .. SND_IMPACT_MAX_MODES */
  const snd_impact_mode* modes;  /* mode_count modes */
  uint32_t base_count;           /* 1 .. SND_IMPACT_MAX_BASES (strike positions) */
  const float* gains;            /* base_count rows of mode_count finite gains */
  float max_seconds;             /* (0, SND_IMPACT_MAX_BASE_SECONDS]: length before the tail cut */
  float trim_db;                 /* <= 0: cut each base after its last sample at or above
                                    peak * 10^(trim_db / 20); 0 = keep max_seconds whole */
} snd_impact_object_desc;

typedef struct snd_impact_bank snd_impact_bank;

/* Bytes snd_impact_bank_build needs for desc (any alignment of the memory is
 * accepted: the size includes the slack to align it). 0 for an invalid desc:
 * a NULL pointer, a count or rate out of range, a non-finite value, a mode
 * frequency outside (0, fs / 2), a negative decay, max_seconds out of range
 * or trim_db > 0. Also 0 when the bank would not fit in size_t (32-bit). */
SND_API size_t SND_CALL snd_impact_bank_bytes(const snd_impact_object_desc* desc);
/* Renders every base waveform into memory and returns the bank there (*out
 * points into memory; nothing to destroy, the caller owns the memory).
 * Errors: INVALID_ARGUMENT (desc as above, out NULL, memory NULL, or a base
 * sample beyond the float range: gains too large; *out is left unchanged),
 * OUT_OF_BUDGET (bytes < snd_impact_bank_bytes(desc)). Any thread, not real
 * time (cost ~ modes x max_seconds x fs per base). */
SND_API snd_result SND_CALL snd_impact_bank_build(const snd_impact_object_desc* desc, void* memory, size_t bytes,
                                                  snd_impact_bank** out);
SND_API uint32_t SND_CALL snd_impact_bank_sample_rate(const snd_impact_bank* bank);
SND_API uint32_t SND_CALL snd_impact_bank_base_count(const snd_impact_bank* bank);
/* Frames of base `base` after the tail cut (0 for a bad bank or index). */
SND_API uint32_t SND_CALL snd_impact_bank_base_frames(const snd_impact_bank* bank, uint32_t base);
/* The samples of base `base` (NULL for a bad bank or index). */
SND_API const float* SND_CALL snd_impact_bank_base(const snd_impact_bank* bank, uint32_t base);

/* ------------------------------------------------------------------------- */
/* Hits (difference parameters)                                               */
/* ------------------------------------------------------------------------- */
typedef struct snd_impact_hit {
  uint32_t offset_frames;   /* 0 .. SND_IMPACT_MAX_OFFSET_FRAMES: start, from the start of the
                               rendered buffer (snd_impact_render) or of the next block
                               (snd_impact_player_submit) */
  uint32_t base;            /* base waveform (strike position), < base count */
  float strength;           /* impulse J [N s], 0 .. SND_IMPACT_MAX_STRENGTH (0 = silent) */
  float contact_seconds;    /* contact time tau, 0 .. SND_IMPACT_MAX_CONTACT_SECONDS
                               (0 = ideal impulse) */
} snd_impact_hit;

/* Encoded hit, little endian: bytes 0..2 offset_frames, byte 3 base,
 * bytes 4..5 strength and 6..7 contact_seconds as IEEE binary16 (round to
 * nearest even; about 3 significant digits). Errors: INVALID_ARGUMENT (NULL,
 * a field out of the ranges above, non-finite). */
SND_API snd_result SND_CALL snd_impact_hit_encode(const snd_impact_hit* hit, uint8_t out[8]);
/* Errors: INVALID_ARGUMENT (NULL; a binary16 field that is negative, NaN,
 * infinite or out of range; *out is left unchanged). A contact time that
 * binary16 rounded just above SND_IMPACT_MAX_CONTACT_SECONDS (within 0.1 %)
 * is clamped to it. */
SND_API snd_result SND_CALL snd_impact_hit_decode(const uint8_t in[8], snd_impact_hit* out);

/* A collision of a ball-like striker with the object. */
typedef struct snd_impact_contact {
  float striker_mass_kg;          /* > 0 */
  float striker_radius_m;         /* > 0: radius of curvature at the contact */
  float striker_youngs_pa;        /* > 0 */
  float striker_poisson;          /* [0, 0.5) */
  float target_youngs_pa;         /* > 0 */
  float target_poisson;           /* [0, 0.5) */
  float target_mass_kg;           /* >= 0; 0 = immovable (reduced mass = striker mass) */
  float speed_m_s;                /* >= 0: normal approach speed */
  float restitution;              /* [0, 1] */
} snd_impact_contact;

/* Hertz contact: 1 / E* = (1 - nu1^2) / E1 + (1 - nu2^2) / E2,
 * m* = m1 m2 / (m1 + m2) (m1 when the target is immovable),
 * tau = 2.87 (m*^2 / (R E*^2 max(v, 1e-4)))^(1/5), J = m* (1 + e) v.
 * Writes strength = J and contact_seconds = min(tau, SND_IMPACT_MAX_CONTACT_SECONDS)
 * into *hit (the other fields are kept). Errors: INVALID_ARGUMENT (NULL, a
 * value out of range, or J out of range). */
SND_API snd_result SND_CALL snd_impact_hertz(const snd_impact_contact* contact, snd_impact_hit* hit);

/* ------------------------------------------------------------------------- */
/* Rendering                                                                  */
/* ------------------------------------------------------------------------- */
/* Adds every hit into out[0 .. frames) (mono; what falls after `frames` is
 * dropped). All hits are checked first: INVALID_ARGUMENT (NULL bank, out NULL
 * with frames > 0, hits NULL with count > 0, a hit out of range) writes
 * nothing. */
SND_API snd_result SND_CALL snd_impact_render(const snd_impact_bank* bank, const snd_impact_hit* hits,
                                              uint32_t count, float* out, uint32_t frames);

/* Real-time player. Hits are submitted from ONE producer thread at a time and
 * rendered on ONE consumer thread (the audio callback): a lock-free ring of
 * queue_capacity hits between them. At the start of every render call the
 * queued hits are taken in order and each starts offset_frames after the first
 * frame of that call. At most max_active hits sound at once: a hit taken while
 * all slots are busy replaces the one that started earliest (stolen; hits still
 * waiting for their offset are replaced last, the latest start first). Slots
 * are taken lowest index first. */
typedef struct snd_impact_player snd_impact_player;

typedef struct snd_impact_player_stats {
  uint64_t submitted;    /* hits accepted by snd_impact_player_submit */
  uint64_t queue_full;   /* hits refused because the queue was full */
  uint64_t started;      /* hits taken into a slot */
  uint64_t stolen;       /* hits cut off for a newer one */
  uint32_t active;       /* hits in a slot after the last render */
  uint32_t reserved;
} snd_impact_player_stats;

/* Bytes for a player: 0 for a bad bank, max_active 0 or > 4096, or
 * queue_capacity 0 or > 65536 (rounded up to a power of two inside). */
SND_API size_t SND_CALL snd_impact_player_bytes(const snd_impact_bank* bank, uint32_t max_active,
                                                uint32_t queue_capacity);
/* Errors: INVALID_ARGUMENT (as above, memory or out NULL), OUT_OF_BUDGET
 * (bytes too small). The bank must outlive the player. Nothing to destroy. */
SND_API snd_result SND_CALL snd_impact_player_init(void* memory, size_t bytes, const snd_impact_bank* bank,
                                                   uint32_t max_active, uint32_t queue_capacity,
                                                   snd_impact_player** out);
/* Producer thread. Errors: INVALID_ARGUMENT (NULL, hit out of range for the
 * bank), LIMIT_REACHED (queue full; counted). Wait-free. */
SND_API snd_result SND_CALL snd_impact_player_submit(snd_impact_player* player, const snd_impact_hit* hit);
/* Consumer thread: writes frames samples into out (overwrites). No
 * allocation, no lock. */
SND_API void SND_CALL snd_impact_player_render(snd_impact_player* player, float* out, uint32_t frames);
/* Any thread (relaxed counters). Errors: INVALID_ARGUMENT (NULL). */
SND_API snd_result SND_CALL snd_impact_player_get_stats(const snd_impact_player* player,
                                                        snd_impact_player_stats* out);
/* snd_synth_callback for snd_play_synth with user = the player: renders
 * channel 0 and copies it to the other channels. When ctx gives a sample rate
 * other than the bank's, it writes silence and plays nothing (the bank is not
 * resampled; the hits stay queued).
 * Cost on the audio thread: per output sample, one multiply-add per contact
 * kernel tap of every active hit (tau x fs taps), and per started hit, one
 * cosine per tap. Keep max_active and the contact times within the block
 * budget (48 kHz, 32 hits of 10 ms contact: about 2 ms per 256 frames, -O2). */
SND_API void SND_CALL snd_impact_player_synth_callback(void* user, float* const* out, uint32_t channels,
                                                       uint32_t frames, const snd_render_context* ctx);

SND_EXTERN_C_END

#endif /* SND_PHYSICS_IMPACT_H */
