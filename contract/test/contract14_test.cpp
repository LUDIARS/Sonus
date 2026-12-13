// Contract 1.4 (CONTRACTS.md D-240, D-245 .. D-248): end reasons of a failed source, the entry
// ranges, sound as computable waveform data (Patch Input / Random, direct synth plays). The
// additions are present with their documented values and layouts, and the C and internal
// views agree.
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "snd/format/bank_format.hpp"
#include "snd/format/modal_program.hpp"
#include "snd/format/patch_program.hpp"
#include "snd/internal/commands.hpp"
#include "snd/internal/source_if.hpp"
#include "snd/sonus.hpp"
#include "snd/test/test.hpp"

namespace {
namespace cmd = snd::cmd;
namespace pt = snd::bank_format::patch;
namespace bf = snd::bank_format;
}  // namespace

SND_TEST(Contract14, VersionIsOnePointFour) {
  static_assert(SND_CONTRACT_VERSION_MAJOR == 1 && SND_CONTRACT_VERSION_MINOR == 4);
  SND_CHECK_EQ(snd::kContractVersion, (1u << 16) | 4u);
  // Bank format 2.3 (D-246, D-247).
  SND_CHECK_EQ(bf::kFormatMajor, 2u);
  SND_CHECK_EQ(bf::kFormatMinor, 3u);
}

// D-245: the entry ranges.
SND_TEST(Contract14, EntryRanges) {
  SND_CHECK_EQ(SND_ENTRY_MIN_BPM, 1.0f);
  SND_CHECK_EQ(SND_ENTRY_MAX_BPM, 1000.0f);
  SND_CHECK_EQ(SND_ENTRY_MIN_PITCH, 1.0f / 16.0f);
  SND_CHECK_EQ(SND_ENTRY_MAX_PITCH, 16.0f);
  SND_CHECK_EQ(SND_ENTRY_MAX_VOLUME, 1000.0f);
  SND_CHECK_EQ(SND_ENTRY_MAX_SECONDS, 3600.0f);
  SND_CHECK_EQ(SND_ENTRY_MAX_OFFSET_TICKS, 1024 * 4 * static_cast<int>(SND_TICKS_PER_BEAT));
}

// D-246 .. D-248: the public Patch node is the PTCH node; the opcodes are the wire opcodes.
SND_TEST(Contract14, PatchNodeAndOpcodes) {
  static_assert(sizeof(snd_patch_node) == 20u);
  static_assert(offsetof(snd_patch_node, op) == 0u && offsetof(snd_patch_node, a) == 1u &&
                offsetof(snd_patch_node, b) == 2u && offsetof(snd_patch_node, waveform) == 3u &&
                offsetof(snd_patch_node, arg) == 4u);
  static_assert(SND_PATCH_MAX_NODES == pt::kPatchMaxNodes && SND_PATCH_NO_INPUT == pt::kPatchNoInput);
  static_assert(SND_PATCH_INPUTS == pt::kPatchInputs && SND_PATCH_INPUTS == snd::source::kPatchInputCount);
  const std::uint32_t ops[] = {SND_PATCH_CONSTANT, SND_PATCH_OSCILLATOR, SND_PATCH_WHITE_NOISE, SND_PATCH_ADD,
                               SND_PATCH_MULTIPLY, SND_PATCH_LOWPASS,    SND_PATCH_ADSR,        SND_PATCH_LFO,
                               SND_PATCH_RANDOM_HOLD, SND_PATCH_CLIP,    SND_PATCH_OUTPUT,      SND_PATCH_INPUT,
                               SND_PATCH_RANDOM,
                               // stage 2 (D-249)
                               SND_PATCH_BANDPASS, SND_PATCH_HIGHPASS, SND_PATCH_PHASE_MOD, SND_PATCH_RAMP,
                               SND_PATCH_SHAPER, SND_PATCH_DELAY, SND_PATCH_COMB};
  for (std::uint32_t i = 0; i < std::size(ops); ++i) SND_CHECK_EQ(ops[i], i);
  SND_CHECK_EQ(static_cast<std::uint32_t>(pt::PatchOp::Input), SND_PATCH_INPUT);
  SND_CHECK_EQ(static_cast<std::uint32_t>(pt::PatchOp::Random), SND_PATCH_RANDOM);
  SND_CHECK_EQ(std::size(pt::kOps), std::size(ops));
  static_assert(SND_PATCH_DELAY_FRAMES == pt::kPatchDelayFrames &&
                SND_PATCH_DELAY_VOICES == snd::source::kPatchDelayVoices);
  // The modulation input: oscillator / lowpass (D-246) and the pitched stage-2 nodes (D-249).
  for (std::uint32_t i = 0; i < std::size(pt::kOps); ++i) {
    const bool modulated = i == SND_PATCH_OSCILLATOR || i == SND_PATCH_LOWPASS || i == SND_PATCH_BANDPASS ||
                           i == SND_PATCH_HIGHPASS || i == SND_PATCH_PHASE_MOD || i == SND_PATCH_COMB;
    SND_CHECK_EQ(pt::kOps[i].modulation, modulated);
  }
  // The curve targets of the eight inputs.
  SND_CHECK_EQ(static_cast<std::uint32_t>(bf::CurveTarget::PatchInput0), 16u);
  SND_CHECK_EQ(static_cast<std::uint32_t>(bf::CurveTarget::PatchInput7) -
                   static_cast<std::uint32_t>(bf::CurveTarget::PatchInput0) + 1u,
               SND_PATCH_INPUTS);
}

SND_TEST(Contract14, DescLayouts) {
  static_assert(std::is_trivially_copyable_v<snd_patch_desc> && std::is_trivially_copyable_v<snd_granular_desc>);
#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFu
  static_assert(sizeof(snd_patch_desc) == 48u);
  static_assert(offsetof(snd_patch_desc, nodes) == 8u && offsetof(snd_patch_desc, gate_seconds) == 16u &&
                offsetof(snd_patch_desc, seed) == 24u && offsetof(snd_patch_desc, volume) == 40u);
#endif
  static_assert(sizeof(snd_granular_desc) == 56u);
  static_assert(offsetof(snd_granular_desc, asset) == 4u && offsetof(snd_granular_desc, window) == 32u &&
                offsetof(snd_granular_desc, seed) == 36u && offsetof(snd_granular_desc, volume) == 52u);
  SND_CHECK(true);
}

// D-248: the commands are appended (wire-stable for replay files) and replayable plays.
SND_TEST(Contract14, CommandsAreAppended) {
  SND_CHECK_EQ(static_cast<std::uint16_t>(cmd::CommandType::PlayPatch),
               static_cast<std::uint16_t>(cmd::CommandType::DeclareLanguage) + 1u);
  SND_CHECK_EQ(static_cast<std::uint16_t>(cmd::CommandType::PlayGranular),
               static_cast<std::uint16_t>(cmd::CommandType::PlayPatch) + 1u);
  SND_CHECK_EQ(static_cast<std::uint16_t>(cmd::CommandType::Count),
               static_cast<std::uint16_t>(cmd::CommandType::PlayGranular) + 1u);
  SND_CHECK(cmd::CommandTraits<cmd::PlayPatch>::kDelivery == cmd::Delivery::Play);
  SND_CHECK(cmd::CommandTraits<cmd::PlayGranular>::kDelivery == cmd::Delivery::Play);
  SND_CHECK_EQ(cmd::kPlayPatchProgramBytes, static_cast<std::uint32_t>(pt::PatchProgramBytes(pt::kPatchMaxNodes)));
  SND_CHECK_EQ(cmd::kParamVariantPatchInput, 4u);
}

// 1.4 stage 3 (D-251): the modal desc, and the MODL program that carries it.
SND_TEST(Contract14, ModalDescAndProgram) {
  namespace md = snd::bank_format::modal;
  static_assert(sizeof(snd_modal_mode) == 12u && offsetof(snd_modal_mode, decay_seconds) == 4u &&
                offsetof(snd_modal_mode, amplitude) == 8u);
  static_assert(std::is_trivially_copyable_v<snd_modal_desc>);
#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFu
  static_assert(sizeof(snd_modal_desc) == 64u);
  static_assert(offsetof(snd_modal_desc, modes) == 8u && offsetof(snd_modal_desc, excitation) == 16u &&
                offsetof(snd_modal_desc, seed) == 36u && offsetof(snd_modal_desc, volume) == 52u &&
                offsetof(snd_modal_desc, reserved) == 56u);
#endif
  static_assert(SND_MODAL_MAX_MODES == md::kModalMaxModes);
  static_assert(md::ModalProgramBytes(SND_MODAL_PLAY_MAX_MODES) <= snd::cmd::kPlayPatchProgramBytes);
  static_assert(SND_MODAL_IMPULSE == static_cast<unsigned>(md::Excitation::Impulse) &&
                SND_MODAL_NOISE == static_cast<unsigned>(md::Excitation::Noise));
  // A MODL program is not a PTCH program and the other way round.
  md::Program p;
  p.count = 1;
  p.modes[0] = {440, 1, 0.5f};
  std::uint8_t bytes[md::ModalProgramBytes(1)];
  SND_REQUIRE_EQ(md::Encode(p, bytes, sizeof(bytes)), sizeof(bytes));
  SND_CHECK(md::Decode(bytes, nullptr));
  SND_CHECK(!pt::ValidatePatchProgram(bytes, sizeof(bytes)));
}
