// Independent tests of the contract 1.3 config handling and the 1.3 stubs (WP-01; FINAL.md F13, F14, F16,
// §1.2, §1.3, §1.6). Written from FINAL.md and the WP-01 brief before reading config_check.cpp or the
// implementer's tests; expected values come from FINAL, not from what the code returns.
// Properties:
//  C1 struct_size sweep, every value from 0 to sizeof(snd_config) + 64: accepted are exactly the 1.0, 1.1,
//     first-1.2, 1.2-host (its sizeof) and pre-1.3 (its sizeof) layouts and everything >= sizeof; any other
//     value is SND_ERR_VERSION_MISMATCH (also the bare field ends 380 / 404 and the never-published stage-3
//     layout). On LP64 / LLP64 the numbers of FINAL F13 / §1.2: 384 (end 380), 408 (end 404), sizeof 424.
//  C2 bytes after the last field of a short layout (its tail padding and beyond), 0xFF or random, never reach
//     a field: the normalised tail equals snd_config_init's defaults except mode OFF / binaural voices 0 /
//     downmix 0 (F13); transition 250 and quality PINNA stay the defaults (§1.2).
//  C3 a short layout with output_channels = 6 gets output_downmix 0 (the D-95 drop, F17); a 1.3 layout keeps
//     what the caller set.
//  C4 a frozen copy of the 979a121 snd_config (the pre-1.3 layout, as a game built against those headers
//     sends it) and of the 1.2-host layout: every member at the same offset in the new struct; NormalizeConfig
//     gives OFF / 0 / 0; snd_create accepts both (stereo and 6-channel render) and the system runs.
//  C5 ValidateConfig boundaries of the five 1.3 fields (§1.2), also through snd_create.
//  C6 the five profile / binaural functions (WP-01 stubs, real since WP-08) on a system created from every
//     accepted size: real results through C and C++, the bytes the getters write (F14), the state and the
//     binaural capacity at create (OFF / 0 for a short layout, F13), argument errors, and the setters still
//     working on a short layout (binaural then falls back: capacity 0). See ProfileFunctionsOnEveryAcceptedLayout.
//
// The frozen layout (C4) is a hand copy of contract/public/include/snd/config.h at commit 979a121 (the base of
// the 1.3 change), with pointers to Sonus types written as `const void*` (same size and alignment). It is
// checked in rather than exported from git at configure time because CI clones are shallow.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <random>
#include <vector>

#include "config_check.hpp"
#include "indep_rig.hpp"
#include "snd/sonus.hpp"

using apitest::SmallConfig;
using snd::compose::kConfigEnd12Host;
using snd::compose::kConfigEndPre13;
using snd::compose::kConfigSize10;
using snd::compose::kConfigSize11;
using snd::compose::kConfigSize12;
using snd::compose::kConfigSize12Host;
using snd::compose::kConfigSizePre13;

namespace frozen979a121 {

// ---- contract/public/include/snd/config.h at 979a121, nested structs ----
struct MemoryConfig {
  std::uint64_t stream_pool_bytes;
  std::uint32_t stream_chunk_bytes;
  std::uint64_t pcm_cache_bytes;
  std::uint32_t pcm_cache_page_bytes;
  std::uint32_t frame_arena_bytes;
  std::uint32_t thread_arena_bytes;
  std::uint32_t max_decoders;
  std::uint32_t decoder_slot_bytes;
  std::uint32_t voice_ring_frames;
  std::uint64_t dsp_pool_spare_bytes;
};
struct CommandsConfig {
  std::uint32_t arena_bytes, arenas_per_thread, reserve_bytes, critical_priority, overflow_param_slots;
};
struct JobsConfig {
  std::uint32_t realtime_workers, normal_workers, voices_per_chunk;
  const void* external;
};
struct TuningConfig {
  std::uint32_t rt_spin_microseconds, load_target_percent, lod_down_blocks, lod_up_blocks, emitter_extrapolate_ms,
      underrun_catchup_blocks, callback_ahead_blocks, stream_preload_ms, stream_target_ahead_ms, io_bytes_per_100ms;
  float steal_hysteresis_db, short_fade_ms;
};
struct DevReserveConfig {
  std::uint32_t buses, effects, events;
  std::uint64_t bytes;
};
struct LiveLinkConfig {
  std::uint32_t enabled, port, meter_hz, send_buffer_bytes, record_commands;
};
struct OutputConfig {
  const void* device;
  std::uint32_t device_index;
  std::uint32_t reserved;
};
struct PluginConfig {
  const void* codecs;
  std::uint32_t codec_count;
  std::uint32_t effect_count;
  const void* effects;
};

#define FROZEN_CONFIG_UP_TO_HOST                                                                                      \
  std::uint32_t struct_size;                                                                                         \
  std::uint32_t contract_version;                                                                                    \
  std::uint32_t sample_rate, block_size, render_ahead_blocks, output_channels, max_real_voices, max_virtual_voices,   \
      fade_reserve_voices, max_playbacks, max_emitters, max_listeners, max_transports, max_reservations, max_streams, \
      max_banks, max_user_buffers, max_global_params, param_overflow_blocks, event_ring_capacity,                     \
      max_registered_threads, listener_mode, focus_mode, seed;                                                        \
  MemoryConfig memory;                                                                                               \
  CommandsConfig commands;                                                                                           \
  JobsConfig jobs;                                                                                                   \
  TuningConfig tuning;                                                                                               \
  DevReserveConfig dev_reserve;                                                                                      \
  LiveLinkConfig livelink;                                                                                           \
  OutputConfig output;                                                                                               \
  PluginConfig plugins;                                                                                              \
  std::uint32_t max_voice_channels;                                                                                  \
  float max_pitch_ratio;                                                                                             \
  std::uint32_t max_buses, max_categories, max_snapshots, max_limit_groups, max_param_defs, max_duck_rules;           \
  const char* file_system_root;                                                                                      \
  std::uint32_t output_kind;

// The 1.2 layout with the host fields (D-102 / D-103), before the stage-3 fields ("1.2-host", request B-3).
struct Config12Host {
  FROZEN_CONFIG_UP_TO_HOST
};
// The layout main published before 1.3 (979a121): 1.2-host + stage-3 voice effects + spatial tuning.
struct ConfigPre13 {
  FROZEN_CONFIG_UP_TO_HOST
  std::uint32_t max_voice_effects, voice_effect_chain, voice_effect_bytes, voice_effect_settings;
  float doppler_factor;
  float speed_of_sound;
};
#undef FROZEN_CONFIG_UP_TO_HOST

// Every member sits where the 1.3 struct has it (no 1.2 / stage-3 member reordered or resized).
#define SAME_OFFSET(m) static_assert(offsetof(ConfigPre13, m) == offsetof(snd_config, m), #m " moved")
SAME_OFFSET(struct_size);
SAME_OFFSET(contract_version);
SAME_OFFSET(sample_rate);
SAME_OFFSET(output_channels);
SAME_OFFSET(seed);
SAME_OFFSET(memory);
SAME_OFFSET(commands);
SAME_OFFSET(jobs);
SAME_OFFSET(tuning);
SAME_OFFSET(dev_reserve);
SAME_OFFSET(livelink);
SAME_OFFSET(output);
SAME_OFFSET(plugins);
SAME_OFFSET(max_voice_channels);
SAME_OFFSET(max_pitch_ratio);
SAME_OFFSET(max_buses);
SAME_OFFSET(max_duck_rules);
SAME_OFFSET(file_system_root);
SAME_OFFSET(output_kind);
SAME_OFFSET(max_voice_effects);
SAME_OFFSET(voice_effect_settings);
SAME_OFFSET(doppler_factor);
SAME_OFFSET(speed_of_sound);
#undef SAME_OFFSET
static_assert(sizeof(MemoryConfig) == sizeof(snd_memory_config) && sizeof(CommandsConfig) == sizeof(snd_commands_config) &&
              sizeof(JobsConfig) == sizeof(snd_jobs_config) && sizeof(TuningConfig) == sizeof(snd_tuning_config) &&
              sizeof(DevReserveConfig) == sizeof(snd_dev_reserve_config) &&
              sizeof(LiveLinkConfig) == sizeof(snd_livelink_config) && sizeof(OutputConfig) == sizeof(snd_output_config) &&
              sizeof(PluginConfig) == sizeof(snd_plugin_config));
static_assert(offsetof(Config12Host, output_kind) == offsetof(snd_config, output_kind));
// What those games send as struct_size is what the runtime recognises (F13).
static_assert(sizeof(ConfigPre13) == kConfigSizePre13, "pre-1.3 sizeof");
static_assert(sizeof(Config12Host) == kConfigSize12Host, "1.2-host sizeof");
static_assert(offsetof(ConfigPre13, speed_of_sound) + 4u == kConfigEndPre13);
static_assert(offsetof(Config12Host, output_kind) + 4u == kConfigEnd12Host);

}  // namespace frozen979a121

namespace {

#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFu
// FINAL F13 / §1.2 numbers (LP64 / LLP64).
static_assert(kConfigEnd12Host == 380u && kConfigSize12Host == 384u, "1.2-host 380 / 384");
static_assert(kConfigEndPre13 == 404u && kConfigSizePre13 == 408u, "pre-1.3 404 / 408");
static_assert(sizeof(snd_config) == 424u, "1.3 sizeof 424");
#endif
// The stage-3 intermediate layout (voice-effect fields only, never published): its would-be sizeof.
constexpr std::size_t kStage3Intermediate =
    (offsetof(snd_config, doppler_factor) + alignof(snd_config) - 1u) / alignof(snd_config) * alignof(snd_config);

// The accepted layouts below sizeof(snd_config) and where their last field ends.
struct Layout {
  const char* name;
  std::size_t size;  // the struct_size the caller sends
  std::size_t end;   // where its last field ends (bytes the runtime may read)
};
const Layout kShortLayouts[] = {
    {"1.0", kConfigSize10, kConfigSize10},
    {"1.1", kConfigSize11, kConfigSize11},
    {"first 1.2", kConfigSize12, kConfigSize12},
    {"1.2-host", kConfigSize12Host, kConfigEnd12Host},
    {"pre-1.3", kConfigSizePre13, kConfigEndPre13},
};

bool Accepted(std::size_t size) {
  for (const Layout& l : kShortLayouts) {
    if (size == l.size) return true;
  }
  return size >= sizeof(snd_config);
}

// A buffer bigger than snd_config: the caller's config, then `fill` from `from` on (garbage the runtime must not read).
struct Buffer {
  alignas(8) unsigned char bytes[sizeof(snd_config) + 128];
  snd_config* cfg() { return reinterpret_cast<snd_config*>(bytes); }
};
void Make(Buffer* b, const snd_config& c, std::size_t size, std::size_t from, int fill, std::uint32_t seed) {
  std::memset(b->bytes, 0, sizeof(b->bytes));
  std::memcpy(b->bytes, &c, sizeof(c));
  std::mt19937 rng(seed);
  for (std::size_t i = from; i < sizeof(b->bytes); ++i) {
    b->bytes[i] = static_cast<unsigned char>(fill >= 0 ? fill : static_cast<int>(rng() & 0xFFu));
  }
  b->cfg()->struct_size = static_cast<std::uint32_t>(size);
}

// What the normalised config of an accepted short layout must be, from FINAL: the caller's bytes up to `end`,
// snd_config_init after it, then OFF / 0 / 0 for the three fields of F13.
snd_config ExpectedShort(const snd_config& caller, std::size_t end) {
  snd_config e;
  snd_config_init(&e);
  std::memcpy(&e, &caller, end);
  e.struct_size = static_cast<std::uint32_t>(sizeof(snd_config));
  e.contract_version = SND_CONTRACT_VERSION;
  e.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  e.max_binaural_voices = 0u;
  e.output_downmix = 0u;
  return e;
}

// Compares the fields after `end` byte for byte (that part of snd_config has no padding: checked below) and the
// 1.3 fields by name.
void CheckTail(const snd_config& got, const snd_config& want, std::size_t end, const char* what) {
  SND_CHECK_MSG(std::memcmp(reinterpret_cast<const unsigned char*>(&got) + end,
                            reinterpret_cast<const unsigned char*>(&want) + end, sizeof(snd_config) - end) == 0,
                "%s: fields after byte %llu differ from the expected defaults", what,
                static_cast<unsigned long long>(end));
  SND_CHECK_MSG(got.output_profile_mode == SND_OUTPUT_PROFILE_OFF, "%s: mode %u", what, got.output_profile_mode);
  SND_CHECK_MSG(got.max_binaural_voices == 0u, "%s: binaural voices %u", what, got.max_binaural_voices);
  SND_CHECK_MSG(got.output_downmix == 0u, "%s: downmix %u", what, got.output_downmix);
  SND_CHECK_MSG(got.output_profile_transition_ms == 250.0f, "%s: transition %g", what,
                static_cast<double>(got.output_profile_transition_ms));
  SND_CHECK_MSG(got.binaural_quality == SND_BINAURAL_QUALITY_PINNA, "%s: quality %u", what, got.binaural_quality);
  SND_CHECK_MSG(got.struct_size == sizeof(snd_config), "%s: struct_size %u", what, got.struct_size);
}

// Creates through the C API with the null device; runs a few updates; returns snd_create's result.
snd_result CreateAndRun(const void* cfgBytes, snd::mock::NullDeviceConfig dc = {}) {
  snd::mock::NullOutputDevice dev(dc);
  snd::mock::MemoryFileSystem fs;
  snd_file_system ft = snd::ToC(fs);
  indep::CountingAllocator alloc;
  snd_allocator at = alloc.Table();
  snd_system* sys = reinterpret_cast<snd_system*>(&alloc);  // must be overwritten
  const snd_result r = snd_create(static_cast<const snd_config*>(cfgBytes), &at, &ft, &sys);
  if (r != SND_OK) {
    SND_CHECK_MSG(sys == nullptr, "snd_create %d left *out set", r);
    return r;
  }
  for (int i = 0; i < 4; ++i) SND_CHECK_EQ(snd_update(sys), SND_OK);
  snd_destroy(sys);
  SND_CHECK_EQ(alloc.live.load(), 0);
  return r;
}

// SmallConfig with the null device table attached (the table must outlive the call).
snd_config WithDevice(snd_output_device* table) {
  snd_config c = SmallConfig();
  c.output.device = table;
  return c;
}

}  // namespace

// The tail of snd_config from the 1.0 end on has no padding (CheckTail relies on it): the sum of the member sizes.
SND_TEST(IndepConfig13, TailHasNoPadding) {
  std::size_t sum = 0;
  sum += sizeof(snd_config::max_voice_channels) + sizeof(snd_config::max_pitch_ratio);
  sum += 6u * sizeof(std::uint32_t);
  sum += sizeof(snd_config::file_system_root) + sizeof(snd_config::output_kind);
  sum += 4u * sizeof(std::uint32_t) + 2u * sizeof(float);
  sum += 5u * 4u;
  SND_CHECK_EQ(sizeof(snd_config) - kConfigSize10, sum);
}

// C1: every struct_size from 0 to sizeof + 64 (every byte value, not only multiples of 4).
SND_TEST(IndepConfig13, StructSizeSweep) {
  std::size_t accepted = 0, acceptedBelow = 0;
  for (std::size_t size = 0; size <= sizeof(snd_config) + 64; ++size) {
    Buffer b;
    Make(&b, SmallConfig(), size, sizeof(snd_config), 0, 0);
    snd_config norm;
    std::memset(&norm, 0xCD, sizeof(norm));
    const snd_result r = snd::compose::NormalizeConfig(b.cfg(), &norm);
    const bool want = Accepted(size);
    SND_CHECK_MSG((r == SND_OK) == want, "struct_size %llu -> %d", static_cast<unsigned long long>(size), r);
    if (!want) SND_CHECK_MSG(r == SND_ERR_VERSION_MISMATCH, "struct_size %llu -> %d", static_cast<unsigned long long>(size), r);
    if (r == SND_OK) {
      ++accepted;
      if (size < sizeof(snd_config)) ++acceptedBelow;
      SND_CHECK_EQ(norm.struct_size, static_cast<std::uint32_t>(sizeof(snd_config)));
    }
  }
  SND_CHECK_EQ(acceptedBelow, 5u);  // exactly five accepted values below sizeof (WP-01 attack surface)
  SND_CHECK_EQ(accepted, 5u + 65u);
  // The near misses are refused.
  for (const std::size_t size : {kConfigEnd12Host, kConfigEndPre13, kStage3Intermediate, kConfigSize12Host + 4,
                                 kConfigSizePre13 - 4, kConfigSizePre13 + 4, sizeof(snd_config) - 4, sizeof(snd_config) - 1,
                                 kConfigSize10 - 4, kConfigSize12 + 8}) {
    Buffer b;
    Make(&b, SmallConfig(), size, sizeof(snd_config), 0, 0);
    snd_config norm;
    SND_CHECK_MSG(snd::compose::NormalizeConfig(b.cfg(), &norm) == SND_ERR_VERSION_MISMATCH, "size %llu",
                  static_cast<unsigned long long>(size));
  }
}

// C2: garbage after each short layout's last field (padding included) never reaches a field.
SND_TEST(IndepConfig13, GarbageAfterShortLayoutsIsNotRead) {
  for (const Layout& l : kShortLayouts) {
    for (int pass = 0; pass < 6; ++pass) {
      const int fill = pass == 0 ? 0xFF : pass == 1 ? 0x7F : -1;  // 0xFF, 0x7F, then random
      snd_config caller = SmallConfig();
      caller.seed = 0x13131313u;
      if (l.end > offsetof(snd_config, max_buses)) caller.max_buses = 77u;
      if (l.end > offsetof(snd_config, output_kind)) caller.output_kind = SND_OUTPUT_MANUAL;
      if (l.end > offsetof(snd_config, max_voice_effects)) {
        caller.max_voice_effects = 9u;
        caller.speed_of_sound = 300.0f;
      }
      Buffer b;
      Make(&b, caller, l.size, l.end, fill, 1000u + static_cast<std::uint32_t>(pass));
      snd_config norm;
      SND_REQUIRE_EQ(snd::compose::NormalizeConfig(b.cfg(), &norm), SND_OK);
      std::memcpy(&caller, b.bytes, sizeof(caller));  // what the runtime was handed (garbage after l.end)
      caller.struct_size = static_cast<std::uint32_t>(l.size);
      const snd_config want = ExpectedShort(caller, l.end);
      CheckTail(norm, want, l.end, l.name);
      // The caller's own fields are read.
      SND_CHECK_EQ(norm.seed, 0x13131313u);
      SND_CHECK_EQ(norm.max_real_voices, caller.max_real_voices);
      if (l.end > offsetof(snd_config, max_buses)) SND_CHECK_EQ(norm.max_buses, 77u);
      if (l.end > offsetof(snd_config, output_kind)) SND_CHECK_EQ(norm.output_kind, SND_OUTPUT_MANUAL);
      if (l.end > offsetof(snd_config, max_voice_effects)) {
        SND_CHECK_EQ(norm.max_voice_effects, 9u);
        SND_CHECK(norm.speed_of_sound == 300.0f);
      } else {
        SND_CHECK_MSG(norm.max_voice_effects == 4u, "%s pass %d: max_voice_effects %u (default 4)", l.name, pass,
                      norm.max_voice_effects);
      }
      SND_CHECK_EQ(snd::compose::ValidateConfig(norm, false), SND_OK);
    }
  }
}

// C2 through snd_create: each accepted layout with 0xFF / random bytes after its end creates and runs.
SND_TEST(IndepConfig13, CreateWithEveryAcceptedLayout) {
  for (const Layout& l : kShortLayouts) {
    for (const int fill : {0xFF, -1}) {
      snd::mock::NullOutputDevice d2;
      snd_output_device t = snd::ToC(d2);
      Buffer b;
      Make(&b, WithDevice(&t), l.size, l.end, fill, 7u);
      const snd_result r = CreateAndRun(b.bytes);
      SND_CHECK_MSG(r == SND_OK, "%s fill %d -> %d", l.name, fill, r);
    }
  }
  // The full layout and a longer one (a newer minor's tail of garbage is ignored).
  for (const std::size_t size : {sizeof(snd_config), sizeof(snd_config) + 8, sizeof(snd_config) + 64}) {
    snd::mock::NullOutputDevice d2;
    snd_output_device t = snd::ToC(d2);
    Buffer b;
    Make(&b, WithDevice(&t), size, sizeof(snd_config), 0xFF, 7u);
    SND_CHECK_MSG(CreateAndRun(b.bytes) == SND_OK, "size %llu", static_cast<unsigned long long>(size));
  }
}

// C3: a short layout rendering 6 channels keeps the D-95 drop (output_downmix 0); a 1.3 layout keeps its value.
SND_TEST(IndepConfig13, SixChannelShortLayoutHasNoDownmix) {
  for (const Layout& l : kShortLayouts) {
    snd_config c = SmallConfig();
    c.output_channels = 6;
    c.output_downmix = 1u;           // beyond the short layout: must not be read
    c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
    c.max_binaural_voices = 16u;
    Buffer b;
    Make(&b, c, l.size, sizeof(snd_config), 0, 0);  // the 1.3 fields hold "on" values right after the layout
    snd_config norm;
    SND_REQUIRE_EQ(snd::compose::NormalizeConfig(b.cfg(), &norm), SND_OK);
    SND_CHECK_EQ(norm.output_channels, 6u);
    SND_CHECK_MSG(norm.output_downmix == 0u, "%s: downmix %u", l.name, norm.output_downmix);
    SND_CHECK_MSG(norm.output_profile_mode == SND_OUTPUT_PROFILE_OFF, "%s: mode %u", l.name, norm.output_profile_mode);
    SND_CHECK_MSG(norm.max_binaural_voices == 0u, "%s: voices %u", l.name, norm.max_binaural_voices);
  }
  for (const std::uint32_t dm : {0u, 1u}) {
    snd_config c = SmallConfig();
    c.output_channels = 6;
    c.output_downmix = dm;
    snd_config norm;
    SND_REQUIRE_EQ(snd::compose::NormalizeConfig(&c, &norm), SND_OK);
    SND_CHECK_EQ(norm.output_downmix, dm);
    SND_CHECK_EQ(norm.output_profile_mode, SND_OUTPUT_PROFILE_AUTO);
    SND_CHECK_EQ(norm.max_binaural_voices, 16u);
  }
  // Full layout: every 1.3 value is preserved, the defaults included.
  snd_config c = SmallConfig();
  c.output_profile_mode = SND_OUTPUT_PROFILE_MANUAL;
  c.output_profile_transition_ms = 10000.0f;
  c.max_binaural_voices = 65535u;
  c.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  c.output_downmix = 0u;
  snd_config norm;
  SND_REQUIRE_EQ(snd::compose::NormalizeConfig(&c, &norm), SND_OK);
  SND_CHECK_EQ(norm.output_profile_mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK(norm.output_profile_transition_ms == 10000.0f);
  SND_CHECK_EQ(norm.max_binaural_voices, 65535u);
  SND_CHECK_EQ(norm.binaural_quality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(norm.output_downmix, 0u);
}

// C4: a game built against the 979a121 headers (pre-1.3 layout) and one built against the 1.2-host header, relinked.
SND_TEST(IndepConfig13, FrozenOldLayoutsCreate) {
  for (const std::uint32_t channels : {2u, 6u}) {
    snd::mock::NullDeviceConfig dc;
    dc.channels = 2;
    dc.honorRequest = false;  // a stereo device under a 6-channel render
    snd::mock::NullOutputDevice d1(dc);
    snd_output_device t1 = snd::ToC(d1);
    const snd_config small = WithDevice(&t1);
    {
      frozen979a121::ConfigPre13 old;
      std::memset(&old, 0xFF, sizeof(old));  // tail padding: garbage, as an uninitialised old struct may have
      std::memcpy(&old, &small, offsetof(frozen979a121::ConfigPre13, speed_of_sound) + sizeof(float));
      old.struct_size = static_cast<std::uint32_t>(sizeof(old));  // what the old snd_config_init wrote
      old.contract_version = (1u << 16) | 2u;                    // 1.2, the version of the 979a121 header
      old.output_channels = channels;
      snd_config norm;
      SND_REQUIRE_EQ(snd::compose::NormalizeConfig(reinterpret_cast<const snd_config*>(&old), &norm), SND_OK);
      SND_CHECK_EQ(norm.output_profile_mode, SND_OUTPUT_PROFILE_OFF);
      SND_CHECK_EQ(norm.max_binaural_voices, 0u);
      SND_CHECK_EQ(norm.output_downmix, 0u);
      SND_CHECK_EQ(norm.output_channels, channels);
      SND_CHECK(norm.speed_of_sound == small.speed_of_sound);
      SND_CHECK_EQ(snd::compose::ValidateConfig(norm, false), SND_OK);
      const snd_result r = CreateAndRun(&old, dc);
      SND_CHECK_MSG(r == SND_OK, "979a121 layout, %u channels -> %d", channels, r);
    }
    {
      frozen979a121::Config12Host old;
      std::memset(&old, 0xFF, sizeof(old));
      std::memcpy(&old, &small, offsetof(frozen979a121::Config12Host, output_kind) + sizeof(std::uint32_t));
      old.struct_size = static_cast<std::uint32_t>(sizeof(old));
      old.contract_version = (1u << 16) | 2u;
      old.output_channels = channels;
      snd_config norm;
      SND_REQUIRE_EQ(snd::compose::NormalizeConfig(reinterpret_cast<const snd_config*>(&old), &norm), SND_OK);
      SND_CHECK_EQ(norm.output_profile_mode, SND_OUTPUT_PROFILE_OFF);
      SND_CHECK_EQ(norm.max_binaural_voices, 0u);
      SND_CHECK_EQ(norm.output_downmix, 0u);
      SND_CHECK_EQ(norm.max_voice_effects, 4u);  // the default, not the 0xFF padding
      SND_CHECK_EQ(norm.voice_effect_chain, 2u);
      SND_CHECK_EQ(snd::compose::ValidateConfig(norm, false), SND_OK);
      const snd_result r = CreateAndRun(&old, dc);
      SND_CHECK_MSG(r == SND_OK, "1.2-host layout, %u channels -> %d", channels, r);
    }
  }
}

// C5: ValidateConfig boundaries of the five 1.3 fields, each changed alone on a valid config.
SND_TEST(IndepConfig13, ValidateBoundaries) {
  const auto check = [](void (*set)(snd_config*), snd_result want, const char* what) {
    snd_config c = SmallConfig();
    set(&c);
    const snd_result r = snd::compose::ValidateConfig(c, false);
    SND_CHECK_MSG(r == want, "%s -> %d, want %d", what, r, want);
  };
  check([](snd_config*) {}, SND_OK, "defaults");
  check([](snd_config* c) { c->output_profile_mode = SND_OUTPUT_PROFILE_AUTO; }, SND_OK, "mode AUTO");
  check([](snd_config* c) { c->output_profile_mode = SND_OUTPUT_PROFILE_MANUAL; }, SND_OK, "mode MANUAL");
  check([](snd_config* c) { c->output_profile_mode = SND_OUTPUT_PROFILE_OFF; }, SND_OK, "mode OFF");
  check([](snd_config* c) { c->output_profile_mode = 3u; }, SND_ERR_INVALID_ARGUMENT, "mode 3");
  check([](snd_config* c) { c->output_profile_mode = 0xFFFFFFFFu; }, SND_ERR_INVALID_ARGUMENT, "mode ~0");
  check([](snd_config* c) { c->output_profile_transition_ms = 0.0f; }, SND_OK, "transition 0");
  check([](snd_config* c) { c->output_profile_transition_ms = -0.0f; }, SND_OK, "transition -0");
  check([](snd_config* c) { c->output_profile_transition_ms = std::numeric_limits<float>::denorm_min(); }, SND_OK,
        "transition denorm_min");
  check([](snd_config* c) { c->output_profile_transition_ms = 10000.0f; }, SND_OK, "transition 10000");
  check([](snd_config* c) { c->output_profile_transition_ms = std::nextafter(10000.0f, 20000.0f); },
        SND_ERR_INVALID_ARGUMENT, "transition next above 10000");
  check([](snd_config* c) { c->output_profile_transition_ms = std::nextafter(10000.0f, 0.0f); }, SND_OK,
        "transition next below 10000");
  check([](snd_config* c) { c->output_profile_transition_ms = 10001.0f; }, SND_ERR_INVALID_ARGUMENT, "transition 10001");
  check([](snd_config* c) { c->output_profile_transition_ms = -1.0f; }, SND_ERR_INVALID_ARGUMENT, "transition -1");
  check([](snd_config* c) { c->output_profile_transition_ms = -std::numeric_limits<float>::denorm_min(); },
        SND_ERR_INVALID_ARGUMENT, "transition -denorm_min");
  check([](snd_config* c) { c->output_profile_transition_ms = std::numeric_limits<float>::quiet_NaN(); },
        SND_ERR_INVALID_ARGUMENT, "transition NaN");
  check([](snd_config* c) { c->output_profile_transition_ms = -std::numeric_limits<float>::quiet_NaN(); },
        SND_ERR_INVALID_ARGUMENT, "transition -NaN");
  check([](snd_config* c) { c->output_profile_transition_ms = std::numeric_limits<float>::signaling_NaN(); },
        SND_ERR_INVALID_ARGUMENT, "transition sNaN");
  check([](snd_config* c) { c->output_profile_transition_ms = std::numeric_limits<float>::infinity(); },
        SND_ERR_INVALID_ARGUMENT, "transition +inf");
  check([](snd_config* c) { c->output_profile_transition_ms = -std::numeric_limits<float>::infinity(); },
        SND_ERR_INVALID_ARGUMENT, "transition -inf");
  check([](snd_config* c) { c->output_profile_transition_ms = std::numeric_limits<float>::max(); },
        SND_ERR_INVALID_ARGUMENT, "transition FLT_MAX");
  check([](snd_config* c) { c->max_binaural_voices = 0u; }, SND_OK, "voices 0");
  check([](snd_config* c) { c->max_binaural_voices = 65535u; }, SND_OK, "voices 65535");
  check([](snd_config* c) { c->max_binaural_voices = 65536u; }, SND_ERR_INVALID_ARGUMENT, "voices 65536");
  check([](snd_config* c) { c->max_binaural_voices = 0xFFFFFFFFu; }, SND_ERR_INVALID_ARGUMENT, "voices ~0");
  check([](snd_config* c) { c->binaural_quality = SND_BINAURAL_QUALITY_BASIC; }, SND_OK, "quality BASIC");
  check([](snd_config* c) { c->binaural_quality = SND_BINAURAL_QUALITY_PINNA; }, SND_OK, "quality PINNA");
  check([](snd_config* c) { c->binaural_quality = 2u; }, SND_ERR_INVALID_ARGUMENT, "quality 2");
  check([](snd_config* c) { c->binaural_quality = 0x80000000u; }, SND_ERR_INVALID_ARGUMENT, "quality 2^31");
  check([](snd_config* c) { c->output_downmix = 0u; }, SND_OK, "downmix 0");
  check([](snd_config* c) { c->output_downmix = 1u; }, SND_OK, "downmix 1");
  check([](snd_config* c) { c->output_downmix = 2u; }, SND_ERR_INVALID_ARGUMENT, "downmix 2");
  check([](snd_config* c) { c->output_downmix = 0x80000001u; }, SND_ERR_INVALID_ARGUMENT, "downmix 2^31+1");
  // max_binaural_voices above max_real_voices + fade_reserve_voices is clamped, not refused (§1.2).
  check([](snd_config* c) { c->max_binaural_voices = c->max_real_voices + c->fade_reserve_voices + 1000u; }, SND_OK,
        "voices above the real-voice slots");
  // The same through snd_create: refused before anything is allocated, *out NULL, nothing leaked.
  for (int k = 0; k < 5; ++k) {
    snd::mock::NullOutputDevice d;
    snd_output_device t = snd::ToC(d);
    snd_config c = WithDevice(&t);
    if (k == 0) c.output_profile_mode = 3u;
    if (k == 1) c.output_profile_transition_ms = std::numeric_limits<float>::quiet_NaN();
    if (k == 2) c.max_binaural_voices = 65536u;
    if (k == 3) c.binaural_quality = 2u;
    if (k == 4) c.output_downmix = 2u;
    const snd_result r = CreateAndRun(&c);
    SND_CHECK_MSG(r == SND_ERR_INVALID_ARGUMENT, "case %d -> %d", k, r);
  }
  // A short layout's 1.3 fields are not validated: garbage there is never read (C2), so creation succeeds.
  {
    snd::mock::NullOutputDevice d;
    snd_output_device t = snd::ToC(d);
    snd_config c = WithDevice(&t);
    c.output_profile_mode = 3u;
    c.output_downmix = 2u;
    c.struct_size = static_cast<std::uint32_t>(kConfigSizePre13);
    SND_CHECK_EQ(CreateAndRun(&c), SND_OK);
  }
}

// C6: the five profile / binaural functions on a system created from every accepted snd_config size (they were
// WP-01 stubs; WP-08 made them real, so this case replaces the stub check). From FINAL §1.2, §1.3, §1.6, F13,
// F14 and the types.h comments. What api_indep_output_profile_test ShorterLayoutsAreOffAndReportsChangeNoSample
// already covers for the short layouts is not repeated here (mode OFF / source NONE / PAN / stage OFF at every
// tick while devices are reported, sound unchanged by the reports, binaural capacity 0 / path NONE / requested
// 0). This case checks the rest:
//  - the functions are real for every layout (no NOT_IMPLEMENTED), C and C++ wrappers (D-06) alike;
//  - the getters write exactly 96 / 40 bytes and keep the caller's struct_size (F14); the C++ wrapper returns
//    the same state;
//  - the state at create: mode OFF for a short layout, AUTO for the 1.3 one; nothing switched yet
//    (change_count 0, not TRANSITIONING); render_channels = the render; binaural capacity = 0 for a short layout,
//    min(16, max_real_voices + fade_reserve_voices) for the 1.3 one; quality PINNA in both (§1.2: "keep the
//    defaults");
//  - argument errors are INVALID_ARGUMENT through C and C++ and change nothing;
//  - the setters work on a short layout too (only the config's defaults are OFF / 0 / 0): AUTO + a headphones
//    report requests binaural, which a short layout cannot give (capacity 0: path NONE, F9 / types.h) so it
//    falls back to pan with BINAURAL_FALLBACK, where the 1.3 layout renders binaural; the latency offset is
//    returned exactly; a manual kind applies; OFF goes back to neutral.
SND_TEST(IndepConfig13, ProfileFunctionsOnEveryAcceptedLayout) {
  struct Size {
    const char* name;
    std::size_t size;
    bool shortLayout;
  };
  const Size sizes[] = {{"1.0", kConfigSize10, true},          {"1.1", kConfigSize11, true},
                        {"first 1.2", kConfigSize12, true},     {"1.2-host", kConfigSize12Host, true},
                        {"pre-1.3", kConfigSizePre13, true},    {"1.3", sizeof(snd_config), false}};
  constexpr std::uint32_t kStateBytes = 96u;
  constexpr std::uint32_t kBinauralBytes = 40u;
  for (const Size& z : sizes) {
    snd_config cfg = SmallConfig();
    cfg.struct_size = static_cast<std::uint32_t>(z.size);
    snd::mock::NullDeviceConfig dc;
    dc.channels = cfg.output_channels;
    dc.honorRequest = false;
    indep::Rig rig(cfg, dc, false);
    SND_CHECK_MSG(rig.created == SND_OK, "%s: snd_create %d", z.name, rig.created);
    SND_REQUIRE_EQ(rig.created, SND_OK);
    snd_system* sys = rig.sys;
    // indep::Rig::Step pumps last; the queries below are made only once the audio thread has refilled its ring
    // (idle), so the state and the binaural info both describe the same, latest block.
    const auto quiet = [&rig] {
      if (!rig.WaitRefill()) ++rig.refillTimeouts;
    };
    rig.Step(4);
    quiet();
    // State query: exactly 96 bytes written into a larger buffer, struct_size kept (F14).
    struct alignas(8) StateBuf {
      snd_output_profile_state s;
      unsigned char guard[24];
    } sb;
    std::memset(&sb, 0xA5, sizeof(sb));
    sb.s.struct_size = static_cast<std::uint32_t>(sizeof(sb));
    SND_CHECK_MSG(snd_get_output_profile_state(sys, &sb.s) == SND_OK, "%s: state query", z.name);
    SND_CHECK_MSG(sb.s.struct_size == sizeof(sb), "%s: struct_size %u not kept", z.name, sb.s.struct_size);
    for (const unsigned char g : sb.guard) SND_CHECK_MSG(g == 0xA5u, "%s: state query wrote past 96 bytes", z.name);
    snd_output_profile_state s = sb.s;
    s.struct_size = kStateBytes;
    snd::OutputProfileState cs = snd::MakeOutputProfileState();
    SND_CHECK_MSG(snd::GetOutputProfileState(sys, &cs) == snd::Result::Ok, "%s: C++ state query", z.name);
    SND_CHECK_MSG(std::memcmp(&cs, &s, kStateBytes) == 0, "%s: C++ and C state differ", z.name);
    SND_CHECK_MSG(s.mode == (z.shortLayout ? SND_OUTPUT_PROFILE_OFF : SND_OUTPUT_PROFILE_AUTO), "%s: mode %u at create",
                  z.name, s.mode);
    SND_CHECK_MSG(s.change_count == 0u, "%s: change_count %u at create", z.name, s.change_count);
    SND_CHECK_MSG((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u, "%s: TRANSITIONING at create", z.name);
    SND_CHECK_MSG(s.render_channels == cfg.output_channels, "%s: render_channels %u", z.name, s.render_channels);
    SND_CHECK_MSG(s.spatial_effective == SND_SPATIAL_MODE_PAN, "%s: spatial %u at create", z.name, s.spatial_effective);
    // Binaural info: exactly 40 bytes written, struct_size kept.
    struct alignas(8) BinBuf {
      snd_binaural_info b;
      unsigned char guard[24];
    } bb;
    std::memset(&bb, 0x5A, sizeof(bb));
    bb.b.struct_size = static_cast<std::uint32_t>(sizeof(bb));
    SND_CHECK_MSG(snd_get_binaural_info(sys, &bb.b) == SND_OK, "%s: binaural query", z.name);
    SND_CHECK_MSG(bb.b.struct_size == sizeof(bb), "%s: struct_size %u not kept", z.name, bb.b.struct_size);
    for (const unsigned char g : bb.guard) SND_CHECK_MSG(g == 0x5Au, "%s: binaural query wrote past 40 bytes", z.name);
    snd_binaural_info b = bb.b;
    b.struct_size = kBinauralBytes;
    snd::BinauralInfo cb = snd::MakeBinauralInfo();
    SND_CHECK_MSG(snd::GetBinauralInfo(sys, &cb) == snd::Result::Ok, "%s: C++ binaural query", z.name);
    SND_CHECK_MSG(cb.capacity == b.capacity && cb.path == b.path && cb.quality == b.quality &&
                      cb.render_channels == b.render_channels,
                  "%s: C++ and C binaural info differ", z.name);
    const std::uint32_t pool = cfg.max_real_voices + cfg.fade_reserve_voices;
    const std::uint32_t capacity = z.shortLayout ? 0u : (pool < 16u ? pool : 16u);
    SND_CHECK_MSG(b.capacity == capacity, "%s: capacity %u, expected %u", z.name, b.capacity, capacity);
    SND_CHECK_MSG(b.quality == SND_BINAURAL_QUALITY_PINNA, "%s: quality %u", z.name, b.quality);
    SND_CHECK_MSG(b.render_channels == cfg.output_channels, "%s: binaural render_channels %u", z.name,
                  b.render_channels);
    const std::uint32_t path = capacity == 0u ? SND_BINAURAL_PATH_NONE : SND_BINAURAL_PATH_VOICE;  // stereo render
    SND_CHECK_MSG(b.path == path, "%s: path %u, expected %u", z.name, b.path, path);
    // Argument errors: INVALID_ARGUMENT through C and C++, nothing changes.
    SND_CHECK_EQ(snd_set_output_profile_mode(sys, 3u), SND_ERR_INVALID_ARGUMENT);
    SND_CHECK_EQ(snd_select_output_profile(sys, SND_DEVICE_KIND_VIRTUAL + 1u, 0u), SND_ERR_INVALID_ARGUMENT);
    SND_CHECK_EQ(snd_set_output_latency_offset(sys, 1.5), SND_ERR_INVALID_ARGUMENT);
    SND_CHECK_EQ(snd_set_output_latency_offset(sys, std::numeric_limits<double>::quiet_NaN()),
                 SND_ERR_INVALID_ARGUMENT);
    SND_CHECK(snd::SetOutputLatencyOffset(sys, -1.5) == snd::Result::InvalidArgument);
    SND_CHECK(snd::GetOutputProfileState(sys, nullptr) == snd::Result::InvalidArgument);
    SND_CHECK(snd::GetBinauralInfo(sys, nullptr) == snd::Result::InvalidArgument);
    rig.Step(4);
    quiet();
    snd::OutputProfileState after = snd::MakeOutputProfileState();
    SND_REQUIRE(snd::GetOutputProfileState(sys, &after) == snd::Result::Ok);
    SND_CHECK_MSG(after.mode == s.mode && after.change_count == 0u && after.latency_offset_seconds == 0.0,
                  "%s: an argument error changed the state", z.name);
    // The setters on this layout: AUTO + headphones requests binaural.
    const auto stepUntil = [&](const std::function<bool(const snd_output_profile_state&)>& done, const char* what) {
      for (std::uint32_t i = 0; i < 400u; ++i) {
        snd::OutputProfileState q = snd::MakeOutputProfileState();
        if (snd::GetOutputProfileState(sys, &q) == snd::Result::Ok && done(q)) return true;
        rig.Step(1);
        quiet();
      }
      SND_CHECK_MSG(false, "%s: %s not observed within 400 periods", z.name, what);
      return false;
    };
    snd_output_device_report rep;
    snd_output_device_report_init(&rep);
    rep.kind = SND_DEVICE_KIND_HEADPHONES;
    rep.speaker_mask = 0x3u;
    SND_CHECK_EQ(snd_report_output_device(sys, &rep), SND_OK);
    SND_CHECK(snd::SetOutputProfileMode(sys, snd::OutputProfileMode::Auto) == snd::Result::Ok);
    stepUntil([](const snd_output_profile_state& q) {
      return q.mode == SND_OUTPUT_PROFILE_AUTO && q.device_kind == SND_DEVICE_KIND_HEADPHONES;
    }, "AUTO on headphones");
    snd::OutputProfileState hp = snd::MakeOutputProfileState();
    SND_REQUIRE(snd::GetOutputProfileState(sys, &hp) == snd::Result::Ok);
    SND_CHECK_MSG(hp.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN, "%s: source %u", z.name, hp.source);
    SND_CHECK_MSG(hp.spatial_requested == SND_SPATIAL_MODE_BINAURAL, "%s: requested %u", z.name, hp.spatial_requested);
    if (capacity == 0u) {
      SND_CHECK_MSG(hp.spatial_effective == SND_SPATIAL_MODE_PAN, "%s: effective %u", z.name, hp.spatial_effective);
      SND_CHECK_MSG((hp.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK) != 0u, "%s: no BINAURAL_FALLBACK", z.name);
    } else {
      SND_CHECK_MSG(hp.spatial_effective == SND_SPATIAL_MODE_BINAURAL, "%s: effective %u", z.name,
                    hp.spatial_effective);
      SND_CHECK_MSG((hp.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK) == 0u, "%s: BINAURAL_FALLBACK", z.name);
    }
    snd::BinauralInfo hb = snd::MakeBinauralInfo();
    SND_REQUIRE(snd::GetBinauralInfo(sys, &hb) == snd::Result::Ok);
    SND_CHECK_MSG(hb.requested == (capacity != 0u ? 1u : 0u), "%s: binaural requested %u", z.name, hb.requested);
    SND_CHECK_MSG(hb.capacity == capacity, "%s: capacity changed to %u", z.name, hb.capacity);
    // The player offset comes back exactly (built-in profiles add 0).
    SND_CHECK(snd::SetOutputLatencyOffset(sys, 0.25) == snd::Result::Ok);
    stepUntil([](const snd_output_profile_state& q) { return q.latency_offset_seconds == 0.25; }, "offset 0.25");
    // A manual kind.
    SND_CHECK(snd::SelectOutputProfile(sys, snd::DeviceKind::BuiltinSpeaker) == snd::Result::Ok);
    stepUntil([](const snd_output_profile_state& q) {
      return q.mode == SND_OUTPUT_PROFILE_MANUAL && q.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER;
    }, "manual built-in speaker");
    snd::OutputProfileState sp = snd::MakeOutputProfileState();
    SND_REQUIRE(snd::GetOutputProfileState(sys, &sp) == snd::Result::Ok);
    SND_CHECK_MSG(sp.stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER && sp.spatial_effective == SND_SPATIAL_MODE_PAN,
                  "%s: manual speaker stage %u spatial %u", z.name, sp.stage, sp.spatial_effective);
    // OFF: neutral again.
    SND_CHECK_EQ(snd_set_output_profile_mode(sys, SND_OUTPUT_PROFILE_OFF), SND_OK);
    stepUntil([](const snd_output_profile_state& q) {
      return q.mode == SND_OUTPUT_PROFILE_OFF && q.source == SND_OUTPUT_PROFILE_SOURCE_NONE &&
             q.stage == SND_OUTPUT_STAGE_OFF && q.spatial_effective == SND_SPATIAL_MODE_PAN;
    }, "OFF");
    SND_CHECK_EQ(rig.refillTimeouts, 0u);
    // The system still works after the calls.
    SND_CHECK_EQ(snd_update(sys), SND_OK);
  }
}
