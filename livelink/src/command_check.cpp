// The command rule table: the game API's entry rules (core/src/recorder.cpp) and the
// invariants of recorded commands, per command type. See command_check.hpp.
#include "snd/livelink/command_check.hpp"

#include <cmath>
#include <cstring>

#include "snd/core/core.hpp"
#include "snd/format/modal_program.hpp"
#include "snd/format/patch_program.hpp"
#include "snd/id.h"
#include "snd/livelink/wire.hpp"
#include "snd/types.h"

namespace snd::livelink {

namespace {

using CT = cmd::CommandType;
using L = CommandLimits;

template <class P>
P Load(const std::uint8_t* p) noexcept {
  P v;
  std::memcpy(&v, p, sizeof(P));
  return v;
}

bool Fin(float f) noexcept { return std::isfinite(f); }
bool Fin(const Vec3& v) noexcept { return Fin(v.x) && Fin(v.y) && Fin(v.z); }
bool Bool(std::uint32_t v) noexcept { return v <= 1u; }
bool Zero(const Vec3& v) noexcept { return v.x == 0.0f && v.y == 0.0f && v.z == 0.0f; }

// --- recording invariants -----------------------------------------------------------------
bool Handle(HandleRef h, std::uint32_t capacity) noexcept {
  return h.slot < capacity && h.generation != 0u && h.generation < 0x80000000u;
}
bool HandleOrNone(HandleRef h, std::uint32_t capacity) noexcept {
  return (h.slot == 0u && h.generation == 0u) || Handle(h, capacity);
}
bool Transport(HandleRef h, const L& k, bool allowPlaybackForm) noexcept {
  if ((h.slot & SND_TRANSPORT_PLAYBACK_BIT) != 0u) {
    return allowPlaybackForm && Handle(HandleRef{h.slot & ~SND_TRANSPORT_PLAYBACK_BIT, h.generation}, k.playbacks);
  }
  return Handle(h, k.transports);
}
bool Scope(std::uint8_t scope, HandleRef target, const L& k) noexcept {
  switch (static_cast<ParamScope>(scope)) {
    case ParamScope::Global: return target.slot == 0u && target.generation == 0u;
    case ParamScope::Emitter: return Handle(target, k.emitters);
    case ParamScope::Playback: return Handle(target, k.playbacks);
  }
  return false;
}
// SetParam's value rule (D-104): finite; a reserved id only as the per-playback volume
// (>= 0) or pitch (> 0) in the playback scope, what snd_set_playback_* record.
// 1.4 (D-245): the entry ranges of snd/types.h (SND_ENTRY_*). Before 1.4 the runtime clamped
// these values (D-85); now the entry refuses them.
bool Volume(float v) noexcept { return Fin(v) && v >= 0.0f && v <= SND_ENTRY_MAX_VOLUME; }
bool Pitch(float p) noexcept { return Fin(p) && p >= SND_ENTRY_MIN_PITCH && p <= SND_ENTRY_MAX_PITCH; }
bool Bpm(float b) noexcept { return Fin(b) && b >= SND_ENTRY_MIN_BPM && b <= SND_ENTRY_MAX_BPM; }
// A fade or time: not NaN and at most SND_ENTRY_MAX_SECONDS (+Inf refused). A negative value
// keeps its meaning where the function gives one (the event default, or clamped to 0).
bool Seconds(float s) noexcept { return !std::isnan(s) && s <= SND_ENTRY_MAX_SECONDS; }
bool ParamOk(std::uint8_t scope, Id id, float value, std::uint8_t variant = 0u) noexcept {
  if (!Fin(value)) return false;
  // 1.4 (D-246): snd_set_playback_input, `id` = the Patch input index.
  if (variant == cmd::kParamVariantPatchInput) {
    return static_cast<ParamScope>(scope) == ParamScope::Playback && id < SND_PATCH_INPUTS;
  }
  if (!IsReservedId(id)) return true;
  if (static_cast<ParamScope>(scope) != ParamScope::Playback) return false;
  if (id == core::kParamPlaybackVolume) return Volume(value);
  if (id == core::kParamPlaybackPitch) return Pitch(value);
  return false;
}
// Fades / times the API clamps to >= 0 before recording (SetBusVolume ...).
bool Clamped(float s) noexcept { return Fin(s) && s >= 0.0f; }

// --- the game API's entry rules (recorder.cpp) -----------------------------------------------
// ValidWhen: kind <= DELAY_US, flags within PICKUP_ALIGN. Nothing else is checked by the
// API (transport, count, value, offset, reserved): core treats a dead transport as
// IMMEDIATE + warning (D-21).
// 1.4 (D-245): and |offset_ticks| <= SND_ENTRY_MAX_OFFSET_TICKS.
bool When(const snd_when& w) noexcept {
  return w.kind <= SND_WHEN_DELAY_US && (w.flags & ~SND_WHEN_FLAG_PICKUP_ALIGN) == 0u &&
         w.offset_ticks >= -SND_ENTRY_MAX_OFFSET_TICKS && w.offset_ticks <= SND_ENTRY_MAX_OFFSET_TICKS;
}
bool BeatUnit(std::uint32_t u) noexcept { return u == 2u || u == 4u || u == 8u || u == 16u; }

// --- ApplySnapshot (1.3, D-229; commands.hpp) -------------------------------------------------
// The rule accepts exactly what core's applier (core/src/output_profile.cpp
// ApplyOutputProfileVariant, sys_apply.cpp) applies without a warning, which is what a 1.3 system
// records (recorder.cpp, api/compose/c_api_profile.cpp) and what a replay's start state contains:
//   reserved == 0          apply: any snapshot id, finite weight (time finite >= 0: the shape check)
//   reserved == 1          action transition (D-165, the whole field): the same
//   variant 2 output device  snapshot = kind < 32; transport < 32; layout <= SND_SPEAKER_LAYOUT_OTHER;
//                            channels any byte (recorder clamps to 255); weight and time bits 0
//   variant 3 output mode    mode <= SND_OUTPUT_PROFILE_OFF; kind < 32; flags <= 15 (Select 1, Freeze 2,
//                            Snap 4, Neutral 8); weight and time bits 0; and the flag combinations:
//                              no Select         kind = 0, snapshot = 0, no Freeze, no Neutral (Snap allowed)
//                              Select            any kind, any profile id (snapshot)
//                              Select | Freeze   kind = 0, snapshot = 0
//                              Select | Neutral  kind = 0, snapshot = 0
//                              Freeze | Neutral  refused
//   variant 4 latency offset LatencyOffsetOf(c) finite, |x| <= 1; bits 8-31 of reserved 0; time bits 0
//                            (the weight word is the double's high half: any value it takes is kept)
// Anything else (variant 0 / 1 with other bits set, variants 5..255) is refused: a 1.3 applier
// would drop it.
bool BitsZero(float f) noexcept {
  std::uint32_t b = 0;
  std::memcpy(&b, &f, 4);
  return b == 0u;
}
bool SnapshotOk(const cmd::ApplySnapshot& c) noexcept {
  if (c.reserved <= 1u) {  // 1.4 (D-245): weight in [0, 1], time at most SND_ENTRY_MAX_SECONDS
    return Fin(c.weight) && c.weight >= 0.0f && c.weight <= 1.0f && Seconds(c.timeSeconds);
  }
  const std::uint32_t variant = c.reserved & cmd::kSnapshotVariantMask;
  const std::uint32_t b1 = (c.reserved >> 8) & 0xFFu, b2 = (c.reserved >> 16) & 0xFFu, b3 = (c.reserved >> 24) & 0xFFu;
  switch (variant) {
    case cmd::kSnapshotVariantOutputDevice:
      return c.snapshot < 32u && b1 < 32u && b2 <= SND_SPEAKER_LAYOUT_OTHER && BitsZero(c.weight) &&
             BitsZero(c.timeSeconds);
    case cmd::kSnapshotVariantOutputMode: {
      const bool select = (b3 & cmd::kOutputModeFlagSelect) != 0u;
      const bool freeze = (b3 & cmd::kOutputModeFlagFreeze) != 0u;
      const bool neutral = (b3 & cmd::kOutputModeFlagNeutral) != 0u;
      const bool noChoice = b2 == 0u && c.snapshot == 0u;
      if (b1 > SND_OUTPUT_PROFILE_OFF || b2 >= 32u || b3 > 15u || !BitsZero(c.weight) || !BitsZero(c.timeSeconds)) {
        return false;
      }
      if (!select) return noChoice && !freeze && !neutral;
      if (freeze && neutral) return false;
      return (!freeze && !neutral) || noChoice;
    }
    case cmd::kSnapshotVariantLatencyOffset: {
      const double x = cmd::LatencyOffsetOf(c);
      return std::isfinite(x) && x >= -1.0 && x <= 1.0 && (c.reserved & ~cmd::kSnapshotVariantMask) == 0u &&
             BitsZero(c.timeSeconds);
    }
    default:
      return false;
  }
}

// LiveOverride of kind OutputDevice (1.3, S12): value = cmd::PackOutputDevice of a device the live
// link accepts (OverrideOutput: kind / transport < 32, layout <= OTHER, channels <= 8).
bool PackedDeviceOk(std::uint32_t v) noexcept {
  return (v & 0xFFu) < 32u && ((v >> 8) & 0xFFu) < 32u && ((v >> 16) & 0xFFu) <= SND_SPEAKER_LAYOUT_OTHER &&
         ((v >> 24) & 0xFFu) <= 8u;
}

bool True(const std::uint8_t*, const L&) noexcept { return true; }
bool False(const std::uint8_t*, const L&) noexcept { return false; }

constexpr CommandRule kCommandRules[] = {
    {CT::Suspend, true, &True, &True, "no arguments"},
    {CT::Resume, true, &True, &True, "no arguments"},
    {CT::BankRegister, false, &False, &False, "points to the recording process's prepared bank"},
    {CT::BankUnload, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::BankUnload>(p);
       return c.mode == SND_UNLOAD_STOP_AND_UNLOAD || c.mode == SND_UNLOAD_IF_UNUSED;
     },
     [](const std::uint8_t* p, const L& k) noexcept { return Handle(Load<cmd::BankUnload>(p).bank, k.banks); },
     "api: mode STOP_AND_UNLOAD / IF_UNUSED; shape: bank handle"},
    {CT::SetLanguage, true, &True, &True, "any language id (the name table is the game side's)"},
    {CT::Play, true,
     [](const std::uint8_t* p, const L&) noexcept { return When(Load<cmd::Play>(p).when); },
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::Play>(p);
       // Play takes any emitter value as given (core ignores a stale one); only PlayAt
       // writes a position (any value), Play / PlayOneShot leave it zero.
       return Handle(c.playback, k.playbacks) && (c.flags & ~(cmd::kPlayOneShot | cmd::kPlayHasPosition)) == 0u &&
              ((c.flags & cmd::kPlayHasPosition) != 0u || Zero(c.position)) && c.priorityHint <= 255u;
     },
     "api: When kind/flags, any emitter value (core ignores one that is not current); shape: playback handle, "
     "flags, position zero without kPlayHasPosition, priority <= 255"},
    {CT::PlaySynth, false, &False, &False, "callbacks of the recording process"},
    {CT::PlayUserBuffer, false, &False, &False, "game memory of the recording process"},
    {CT::PlayInput, false, &False, &False, "device input"},
    {CT::Stop, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::Stop>(p);
       return Seconds(c.fadeSeconds) && When(c.when);
     },
     [](const std::uint8_t* p, const L& k) noexcept { return Handle(Load<cmd::Stop>(p).playback, k.playbacks); },
     "api: fade not NaN, <= SND_ENTRY_MAX_SECONDS (< 0 event default; 1.4), When kind/flags/offset; shape: playback"},
    {CT::PauseResume, true,
     [](const std::uint8_t* p, const L&) noexcept { return Seconds(Load<cmd::PauseResume>(p).fadeSeconds); },
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::PauseResume>(p);
       return Handle(c.playback, k.playbacks) && Bool(c.pause);
     },
     "api: fade not NaN, <= SND_ENTRY_MAX_SECONDS (1.4); shape: playback, pause 0/1"},
    {CT::SetScheduledStop, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::SetScheduledStop>(p);
       return Seconds(c.fadeSeconds) && When(c.when);
     },
     [](const std::uint8_t* p, const L& k) noexcept {
       return Handle(Load<cmd::SetScheduledStop>(p).playback, k.playbacks);
     },
     "api: When kind/flags/offset, fade not NaN, <= SND_ENTRY_MAX_SECONDS (1.4); shape: playback"},
    {CT::CreateEmitter, true, &True,
     [](const std::uint8_t* p, const L& k) noexcept { return Handle(Load<cmd::CreateEmitter>(p).emitter, k.emitters); },
     "shape: emitter handle"},
    {CT::DestroyEmitter, true, &True,
     [](const std::uint8_t* p, const L& k) noexcept { return Handle(Load<cmd::DestroyEmitter>(p).emitter, k.emitters); },
     "shape: emitter handle"},
    {CT::SetTransform, true, &True,
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::SetTransform>(p);
       return Handle(c.emitter, k.emitters) &&
              (c.mask & ~(cmd::kTransformPosition | cmd::kTransformForward | cmd::kTransformVelocity)) == 0u;
     },
     "api: any vectors; shape: emitter handle, mask"},
    {CT::SetListener, true,
     [](const std::uint8_t* p, const L& k) noexcept { return Load<cmd::SetListener>(p).index < k.listeners; }, &True,
     "api: index < max_listeners, any listener contents"},
    {CT::SetParam, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::SetParam>(p);
       return ParamOk(c.scope, c.param, c.value, c.reserved[0]);
     },
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::SetParam>(p);
       return Scope(c.scope, c.target, k);
     },
     "api: finite value, reserved ids only as the playback volume (>= 0) / pitch (> 0) (D-104); "
     "shape: scope / target"},
    {CT::SetSwitch, true, &True,
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::SetSwitch>(p);
       return Scope(c.scope, c.target, k);
     },
     "api: any ids; shape: scope / target"},
    {CT::SetBusVolume, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::SetBusVolume>(p);
       // reserved != 0 is snd_set_effect_param (D-130): a finite value in the effect's own units.
       return (c.reserved == 0u ? Volume(c.volume) : Fin(c.volume)) && Seconds(c.fadeSeconds);
     },
     [](const std::uint8_t* p, const L&) noexcept { return Clamped(Load<cmd::SetBusVolume>(p).fadeSeconds); },
     "api: volume in [0, SND_ENTRY_MAX_VOLUME] (effect param: finite), fade <= SND_ENTRY_MAX_SECONDS (1.4); "
     "shape: fade clamped to >= 0"},
    {CT::ApplySnapshot, true,
     [](const std::uint8_t* p, const L&) noexcept { return SnapshotOk(Load<cmd::ApplySnapshot>(p)); },
     [](const std::uint8_t* p, const L&) noexcept { return Clamped(Load<cmd::ApplySnapshot>(p).timeSeconds); },
     "api: reserved 0 / 1 (weight in [0, 1], time <= SND_ENTRY_MAX_SECONDS; 1.4) or a valid variant 2 / 3 / 4 (SnapshotOk table); "
     "shape: time clamped to >= 0"},
    {CT::SetCategoryVolume, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::SetCategoryVolume>(p);
       return Volume(c.volume) && Seconds(c.fadeSeconds);
     },
     [](const std::uint8_t* p, const L&) noexcept { return Clamped(Load<cmd::SetCategoryVolume>(p).fadeSeconds); },
     "api: volume in [0, SND_ENTRY_MAX_VOLUME], fade <= SND_ENTRY_MAX_SECONDS (1.4); shape: fade clamped to >= 0"},
    {CT::PauseCategory, true, &True,
     [](const std::uint8_t* p, const L&) noexcept { return Bool(Load<cmd::PauseCategory>(p).paused); },
     "shape: 0/1"},
    {CT::MuteCategory, true, &True,
     [](const std::uint8_t* p, const L&) noexcept { return Bool(Load<cmd::MuteCategory>(p).muted); }, "shape: 0/1"},
    {CT::SetMusicState, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::SetMusicState>(p);  // 1.2: snd_play_stinger refuses stinger id 0
       return When(c.when) && (c.variant != cmd::kMusicStateVariantStinger || c.state != 0u);
     },
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::SetMusicState>(p);
       return Handle(c.playback, k.playbacks) && c.variant <= cmd::kMusicStateVariantStinger;
     },
     "api: When kind/flags, stinger id != 0 (1.2 variant Stinger); shape: playback, variant State / Stinger"},
    {CT::PrepareMusicState, true, &True,
     [](const std::uint8_t* p, const L& k) noexcept {
       return Handle(Load<cmd::PrepareMusicState>(p).playback, k.playbacks);
     },
     "shape: playback"},
    {CT::CreateTransport, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::CreateTransport>(p);
       return Bpm(c.desc.bpm) && c.desc.beats_per_bar != 0u && BeatUnit(c.desc.beat_unit);
     },
     [](const std::uint8_t* p, const L& k) noexcept { return Transport(Load<cmd::CreateTransport>(p).transport, k, false); },
     "api: bpm in [SND_ENTRY_MIN_BPM, SND_ENTRY_MAX_BPM] (1.4), beats_per_bar >= 1, beat_unit 2/4/8/16; shape: standalone transport handle"},
    {CT::DestroyTransport, true, &True,
     [](const std::uint8_t* p, const L& k) noexcept {
       return Transport(Load<cmd::DestroyTransport>(p).transport, k, false);
     },
     "api: not a playback's transport; shape: transport handle"},
    {CT::SetTransportState, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::SetTransportState>(p);
       return c.state <= SND_TRANSPORT_PAUSED && When(c.when);
     },
     [](const std::uint8_t* p, const L& k) noexcept {
       return Transport(Load<cmd::SetTransportState>(p).transport, k, true);
     },
     "api: state STOPPED/PLAYING/PAUSED, When kind/flags; shape: transport handle"},
    {CT::SetTempo, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::SetTempo>(p);  // 1.4: a pitch ratio (1.2 variant Pitch) has its own range
       return (c.variant == cmd::kTempoVariantPitch ? Pitch(c.bpm) : Bpm(c.bpm)) && When(c.when);
     },
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::SetTempo>(p);
       return Transport(c.transport, k, true) && c.variant <= cmd::kTempoVariantPitch;
     },
     "api: bpm in [SND_ENTRY_MIN_BPM, SND_ENTRY_MAX_BPM] or pitch ratio in [SND_ENTRY_MIN_PITCH, SND_ENTRY_MAX_PITCH] "
     "(1.4), When kind/flags/offset; shape: transport handle, variant Bpm / Pitch"},
    {CT::SeekTransport, true,
     [](const std::uint8_t* p, const L&) noexcept { return When(Load<cmd::SeekTransport>(p).when); },
     [](const std::uint8_t* p, const L& k) noexcept { return Transport(Load<cmd::SeekTransport>(p).transport, k, true); },
     "api: When kind/flags, any position; shape: transport handle"},
    {CT::CreateUserBuffer, false, &False, &False, "game memory of the recording process"},
    {CT::DestroyUserBuffer, false, &False, &False, "game memory of the recording process"},
    {CT::LiveSetValue, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::LiveSetValue>(p);
       if (IsMarkerField(c.field)) return c.objectId == 0u;
       std::uint32_t chunk = 0, column = 0;
       return DecodeField(c.field, &chunk, &column) &&
              (c.valueType <= static_cast<std::uint32_t>(cmd::LiveValueType::Id) || c.valueType == kValueTypeRevertCell ||
               c.valueType == kValueTypeReadCell);
     },
     &True, "server: known (chunk, column) field or a live link marker, value type 0..3 or a cell request (1.1)"},
    {CT::LiveReplaceChunk, false, &False, &False, "data of the recording process"},
    {CT::LiveAudition, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::LiveAudition>(p);
       return (c.flags & cmd::kPlayHasPosition) == 0u || Fin(c.position);
     },
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::LiveAudition>(p);
       return Handle(c.playback, k.playbacks) && (c.flags & ~(cmd::kPlayOneShot | cmd::kPlayHasPosition)) == 0u;
     },
     "server: finite position when positioned; shape: playback, flags"},
    {CT::LiveOverride, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::LiveOverride>(p);
       if (!Bool(c.enable)) return false;
       if (c.kind == static_cast<std::uint32_t>(cmd::LiveOverrideKind::Param) && c.enable != 0u) {
         float f = 0;
         std::memcpy(&f, &c.value, 4);
         return Fin(f);
       }
       if (c.kind == static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice)) {
         return PackedDeviceOk(c.value) && c.target.slot == 0u && c.target.generation == 0u;
       }
       return true;
     },
     [](const std::uint8_t* p, const L& k) noexcept {
       const auto c = Load<cmd::LiveOverride>(p);
       return c.kind <= static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice) &&
              HandleOrNone(c.target, k.playbacks);
     },
     "server: enable 0/1, finite parameter value, OutputDevice: packed device in range (kind / transport < 32, "
     "layout <= 6, channels <= 8) and no target; shape: kind <= OutputDevice, target"},
    {CT::LiveClearOverrides, true, &True, &True, "no arguments"},
    {CT::DeclareLanguage, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::DeclareLanguage>(p);  // BankManager::DeclareLanguage's name rule (D-50)
       if (c.nameBytes == 0u || c.nameBytes >= SND_MAX_LANGUAGE_NAME_BYTES || c.name[c.nameBytes] != '\0') return false;
       for (std::uint32_t i = 0; i < c.nameBytes; ++i) {
         const char ch = c.name[i];
         if (ch == '\0' || ch == '/' || ch == '.' || ch == '\\') return false;
       }
       return true;
     },
     &True, "api: 1..31 bytes, no '/', '.', '\\'"},
    // 1.4 (D-248): direct synth plays (recorder.cpp System::PlayPatch / PlayGranular).
    {CT::PlayPatch, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::PlayPatch>(p);
       if (!When(c.when) || !Volume(c.volume) || c.priority > 255u || c.reserved != 0u ||
           !std::isfinite(c.gateSeconds) || c.gateSeconds < 0.0 || c.gateSeconds > SND_ENTRY_MAX_SECONDS ||
           c.programBytes > cmd::kPlayPatchProgramBytes ||
           !(bank_format::patch::ValidatePatchProgram(c.program, c.programBytes) ||
             bank_format::modal::Decode({c.program, c.programBytes}, nullptr))) {
         return false;
       }
       for (std::uint32_t i = c.programBytes; i < cmd::kPlayPatchProgramBytes; ++i) {
         if (c.program[i] != 0u) return false;
       }
       return true;
     },
     [](const std::uint8_t* p, const L& k) noexcept { return Handle(Load<cmd::PlayPatch>(p).playback, k.playbacks); },
     "api: When, volume, gate in [0, SND_ENTRY_MAX_SECONDS], priority <= 255, a valid PTCH or MODL program (zero "
     "after it); "
     "shape: playback handle"},
    {CT::PlayGranular, true,
     [](const std::uint8_t* p, const L&) noexcept {
       const auto c = Load<cmd::PlayGranular>(p);
       auto in = [](float v, float lo, float hi) noexcept { return Fin(v) && v >= lo && v <= hi; };
       return When(c.when) && Volume(c.volume) && c.priority <= 255u && c.reserved == 0u && c.asset != 0u &&
              in(c.density, 0.0f, 384000.0f) && in(c.lengthMs, 0.0f, 1000.0f) && in(c.position, 0.0f, 1.0f) &&
              in(c.positionJitter, 0.0f, 1.0f) && in(c.pitchCents, -4800.0f, 4800.0f) &&
              in(c.pitchJitterCents, 0.0f, 4800.0f) && c.window <= 2u;
     },
     [](const std::uint8_t* p, const L& k) noexcept { return Handle(Load<cmd::PlayGranular>(p).playback, k.playbacks); },
     "api: When, volume, priority <= 255, asset != 0, the granular ranges of a bank synth, window <= 2; "
     "shape: playback handle"},
};
static_assert(sizeof(kCommandRules) / sizeof(kCommandRules[0]) == static_cast<std::size_t>(CT::Count) - 1u,
              "one rule per command type");

}  // namespace

const CommandRule* RuleOf(std::uint16_t type) noexcept {
  if (type == 0u || type >= static_cast<std::uint16_t>(CT::Count)) return nullptr;
  const CommandRule& r = kCommandRules[type - 1u];
  return r.type == static_cast<CT>(type) ? &r : nullptr;
}

CommandLimits LimitsOf(const snd_config& c) noexcept {
  CommandLimits k;
  k.playbacks = c.max_playbacks;
  k.emitters = c.max_emitters;
  k.transports = c.max_transports;
  k.userBuffers = c.max_user_buffers;
  k.banks = c.max_banks;
  k.listeners = c.max_listeners;
  return k;
}

bool IsReservedId(std::uint32_t id) noexcept { return id >= SND_ID_RESERVED_FIRST && id <= SND_ID_RESERVED_LAST; }

bool CheckOverflowParam(const cmd::OverflowParam& p, const CommandLimits& k) noexcept {
  if (p.isSwitch > 1u || !Scope(p.scope, p.target, k)) return false;
  if (p.isSwitch == 0u) {
    float f = 0;
    std::memcpy(&f, &p.value, 4);
    if (!ParamOk(p.scope, p.id, f)) return false;  // SetParam's API rule
  }
  return true;
}

bool CheckCommand(const cmd::CommandHeader& h, const std::uint8_t* payload, const CommandLimits& limits) noexcept {
  const cmd::CommandInfo* info = cmd::FindCommandInfo(h.type);
  const CommandRule* rule = RuleOf(h.type);
  if (info == nullptr || rule == nullptr || h.sizeBytes != info->wireSize || !rule->replayable) return false;
  return rule->api(payload, limits) && rule->shape(payload, limits);
}

}  // namespace snd::livelink
