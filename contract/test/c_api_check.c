/* Compiled as C11: the public C headers work from C and agree with C++. */
#include <stddef.h>
#include <string.h>

#include "snd/physics.h"
#include "snd/sonus.h"

/* 1.3 (D-223, D-236): the new structs have the same layout in C. */
_Static_assert(sizeof(snd_output_device_info) == 184, "snd_output_device_info");
_Static_assert(offsetof(snd_output_device_info, output_latency_seconds) == 40, "info latency");
_Static_assert(offsetof(snd_output_device_info, change_count) == 48, "info change_count");
_Static_assert(offsetof(snd_output_device_info, source) == 52, "info source");
_Static_assert(offsetof(snd_output_device_info, name) == 56, "info name");
_Static_assert(sizeof(snd_output_device_report) == 168, "snd_output_device_report");
_Static_assert(offsetof(snd_output_device_report, output_latency_seconds) == 32, "report latency");
_Static_assert(offsetof(snd_output_device_report, name) == 40, "report name");
_Static_assert(sizeof(snd_output_profile_state) == 96, "snd_output_profile_state");
_Static_assert(offsetof(snd_output_profile_state, device_latency_seconds) == 72, "state device latency");
_Static_assert(offsetof(snd_output_profile_state, latency_offset_seconds) == 80, "state offset");
_Static_assert(offsetof(snd_output_profile_state, timing_latency_seconds) == 88, "state timing latency");
_Static_assert(sizeof(snd_binaural_info) == 40, "snd_binaural_info");
_Static_assert(SND_DEVICE_KIND_VIRTUAL == 17u, "kind VIRTUAL");
_Static_assert(SND_DEVICE_TRANSPORT_VIRTUAL == 13u, "transport VIRTUAL");
_Static_assert(SND_SPEAKER_MASK_DEFINED == 0x3FFFFu, "speaker mask");
_Static_assert(SND_SPEAKER_LAYOUT_OTHER == 6u, "layout OTHER");
_Static_assert(SND_OUTPUT_PROFILE_OFF == 2u, "profile OFF");
_Static_assert(SND_BINAURAL_QUALITY_PINNA == 1u, "quality PINNA");

int snd_contract_c_check(void);

int snd_contract_c_check(void) {
  snd_config cfg;
  snd_when w;
  snd_phys_desc pd;
  snd_playback_handle h;
  snd_config_init(&cfg);
  if (cfg.struct_size != sizeof(snd_config)) return 1;
  if (cfg.sample_rate != 48000u || cfg.block_size != 256u) return 2;
  if (cfg.memory.stream_pool_bytes != (8ull << 20)) return 3;
  if (cfg.commands.arenas_per_thread != 3u) return 4;
  if (cfg.jobs.external != NULL || cfg.output.device != NULL) return 5;
  if (snd_hash_id("foobar") != 0xBF9CF968u) return 6;
  memset(&w, 0, sizeof(w));
  if (w.kind != SND_WHEN_IMMEDIATE || sizeof(w) != 32) return 7;
  h.value = SND_HANDLE_MAKE(3u, 4u);
  if (SND_HANDLE_SLOT(h.value) != 3u || SND_HANDLE_GENERATION(h.value) != 4u) return 8;
  snd_phys_desc_init(&pd);
  if (pd.budget_per_second != 300.0f) return 9;
  if (SND_FOURCC('O', 'P', 'U', 'S') != SND_CODEC_OPUS) return 10;
  if (offsetof(snd_contact, impulse) != 48) return 11;
  /* 1.3: report init and the config's 1.3 defaults from C. */
  {
    snd_output_device_report r;
    uint32_t i;
    memset(&r, 0x5A, sizeof(r));
    snd_output_device_report_init(&r);
    if (r.struct_size != 168u || r.kind != 0u || r.reserved != 0u || r.output_latency_seconds != -1.0) return 12;
    for (i = 0u; i < SND_DEVICE_NAME_BYTES; ++i) {
      if (r.name[i] != '\0') return 13;
    }
  }
  if (cfg.output_profile_mode != SND_OUTPUT_PROFILE_AUTO || cfg.max_binaural_voices != 16u ||
      cfg.binaural_quality != SND_BINAURAL_QUALITY_PINNA || cfg.output_downmix != 1u ||
      cfg.output_profile_transition_ms != 250.0f) {
    return 14;
  }
  return 0;
}
