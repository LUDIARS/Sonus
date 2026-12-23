// Output profiles in core (device-adaptive audio WP-07 §2-§4, §6): recorded inputs, selection on the
// audio thread, switching, the snapshot layer, the latency policy, the live override and the state.
//
// Expected values come from the design, never from the implementation's output:
//   snapshot layer  w = min(1, game + profile), profile weight linear 0 -> 1 over F frames from the
//                   switch block's start clock; the snapshot offset is linear in dB (-12 dB x w); the
//                   bus fader ramps per block, so the first sample of block k + 1 carries the gain
//                   target of block k, evaluated at the end clock of block k (sys_dsp.cpp, bus_graph.cpp);
//   transition      authored row time, else the snapshot's action transition, else the config time,
//                   clamped to [shortFadeFrames / rate, 10] s; F = round(T rate);
//   latency         timing = (policy != OFFSET_ONLY ? device : 0) + offset, offset = player (DEVICE)
//                   or profile + player.
// Bank rows reach the selection through System::SetOutputProfileRowsForTesting (seam S7 stays empty
// until WP-09), raw variant commands through the replay hook of LiveTap (as a replay delivers them).
#include <atomic>
#include <chrono>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <thread>
#include <vector>

#include "../src/core_impl.hpp"
#include "harness.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/platform/cpu.hpp"

using namespace coretest;
using snd::HashId;
namespace cmd = snd::cmd;
namespace pf = snd::core::profile;

namespace {

constexpr std::uint32_t kN = 256;  // SmallConfig block
constexpr double kRate = 48000.0;
constexpr snd::Id kQuiet = HashId("Quiet");
constexpr std::uint32_t kShortFadeFrames = 240;  // round(5 ms x 48 kHz), config default

// A Harness with a LiveTap: raw commands for the next block (as a replay delivers them) and the
// event records of every block.
class Rig {
 public:
  explicit Rig(const snd_config& cfg) {
    kinds_.kinds[static_cast<int>(snd::SourceKind::Sample)] = &sample;
    kinds_.kinds[static_cast<int>(snd::SourceKind::Oscillator)] = &osc;
    snd::core::CoreDesc d;
    d.config = &cfg;
    d.allocator = &snd::base::DefaultAllocator();
    d.sources = &kinds_;
    d.jobs = &jobs;
    d.bankFileSystem = &fs;
    d.rtWorkerRealtimePriority = false;
    events.reserve(1u << 15);  // the event hook runs on the audio thread: no allocation there
    d.liveTap.user = this;
    d.liveTap.replay = &Replay;
    d.liveTap.event = &OnEvent;
    created = snd::core::System::Create(d, &sys);
    if (sys != nullptr) {
      snd_callbacks cb{};
      cb.user = this;
      cb.on_error = [](void* u, snd_result r, std::uint32_t, std::uint64_t object) {
        static_cast<Rig*>(u)->errors.push_back(Err{r, object});
      };
      cb.on_beat = [](void* u, snd_transport_handle, const snd_musical_time*, const snd_timing* t) {
        static_cast<Rig*>(u)->beats.push_back(*t);
      };
      sys->SetCallbacks(&cb);
      out.resize(std::size_t{sys->BlockFrames()} * sys->OutputChannels());
    }
  }
  ~Rig() { snd::core::System::Destroy(sys); }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;

  void Inject(const cmd::ApplySnapshot& c) {
    const cmd::CommandHeader h{static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot),
                               static_cast<std::uint16_t>(sizeof(cmd::CommandHeader) + sizeof(c)), seq_++};
    const std::size_t at = pending_.size();
    pending_.resize(at + h.sizeBytes, 0u);
    std::memcpy(pending_.data() + at, &h, sizeof(h));
    std::memcpy(pending_.data() + at + sizeof(h), &c, sizeof(c));
  }
  void Step() {
    sys->Update();
    sys->RenderBlock(out.data());
    all.insert(all.end(), out.begin(), out.end());
  }
  void Steps(std::uint32_t n) {
    for (std::uint32_t i = 0; i < n; ++i) Step();
  }
  snd_bank_handle Load(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    fs.AddFile(path, bytes);
    const snd_bank_handle h = sys->LoadBankAsync(path.c_str());
    for (int i = 0; i < 64 && sys->GetBankState(h) != SND_BANK_STATE_LOADED; ++i) Step();
    sys->Update();
    return h;
  }
  snd_output_profile_state State() const {
    snd_output_profile_state s{};
    SND_CHECK_EQ(sys->GetOutputProfileState(&s), SND_OK);
    return s;
  }
  snd::core::LiveOutputInputs Inputs() const {
    snd::core::LiveOutputInputs v{};
    sys->LiveOutputInputs(&v);
    return v;
  }
  std::uint32_t Ch() const { return sys->OutputChannels(); }
  std::size_t Frames() const { return all.size() / Ch(); }  // = clock (never suspended here)
  float At(std::size_t frame, std::uint32_t c) const { return all[frame * Ch() + c]; }
  std::uint32_t CountErrors(snd_result r) const {
    std::uint32_t n = 0;
    for (const Err& e : errors) n += e.code == r ? 1u : 0u;
    return n;
  }
  std::vector<snd::notify::EventRecord> ProfileEvents() const {
    std::vector<snd::notify::EventRecord> v;
    for (const auto& e : events) {
      if (e.type == static_cast<std::uint16_t>(snd::notify::EventType::OutputProfile)) v.push_back(e);
    }
    return v;
  }

  struct Err {
    snd_result code;
    std::uint64_t object;
  };
  snd::mock::MemoryFileSystem fs;
  snd::mock::DeterministicJobSystem jobs;
  TestSampleKind sample;
  TestOscKind osc;
  snd::core::System* sys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
  std::vector<float> out, all;
  std::vector<Err> errors;
  std::vector<snd_timing> beats;
  std::vector<snd::notify::EventRecord> events;

 private:
  static bool Replay(void* u, snd::BlockIndex, snd::core::LiveArenaView* next) noexcept {
    Rig& r = *static_cast<Rig*>(u);
    if (r.pending_.empty()) return false;
    r.current_.swap(r.pending_);
    r.pending_.clear();
    next->producer = snd::kInvalidSlot;
    next->normal = r.current_.data();
    next->normalBytes = static_cast<std::uint32_t>(r.current_.size());
    return true;
  }
  static void OnEvent(void* u, const snd::notify::EventRecord& e) noexcept {
    Rig& r = *static_cast<Rig*>(u);
    if (r.events.size() < r.events.capacity()) r.events.push_back(e);
  }
  snd::source::SourceKindSet kinds_{};
  std::vector<std::uint8_t> pending_, current_;
  std::uint32_t seq_ = 0;
};

snd_config Config(std::uint32_t mode = SND_OUTPUT_PROFILE_AUTO) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = mode;
  return c;
}

// Sfx (row 0) -> Master (row 1); a looping DC voice on Sfx; snapshot Quiet = Sfx -12 dB.
TestBank DcBank() {
  TestBank b = BasicBank();
  b.assets.push_back(TAsset{HashId("dc"), 1, 48000, Constant(48000, 0.5f), 0, 48000});
  TEvent e = SimpleEvent("dc", 0);
  e.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(e);
  b.snapshots.push_back(TSnapshot{kQuiet, {{0u, 0u, 0u, -12.0f}}});
  return b;
}

pf::Candidate Row(snd::Id id, std::uint32_t kind, snd::Id snapshot = 0, float transition = -1.0f) {
  pf::Candidate c;
  c.id = id;
  c.kindMask = 1u << kind;
  c.bankSerial = 1;
  c.row = 0;
  c.fields.snapshot = snapshot;
  c.fields.spatial = SND_SPATIAL_MODE_INHERIT;
  c.fields.latency = SND_LATENCY_POLICY_INHERIT;
  c.fields.stage = SND_OUTPUT_STAGE_INHERIT;
  c.fields.transitionSeconds = transition;
  return c;
}

pf::DeviceInput Dev(std::uint32_t kind, std::uint32_t transport = 0, std::uint32_t layout = SND_SPEAKER_LAYOUT_STEREO,
                    std::uint32_t channels = 2) {
  return pf::DeviceInput{kind, transport, layout, channels};
}

double Clamp01(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }
double Gain(double w) { return std::pow(10.0, -12.0 * w / 20.0); }
bool Transitioning(const snd_output_profile_state& s) { return (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u; }

}  // namespace

SND_TEST(CoreOutputProfile, StateBeforeFirstBlock) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.struct_size, 96u);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.profile, 0u);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(s.device_channels, 0u);
  SND_CHECK_EQ(s.render_channels, 2u);
  SND_CHECK_EQ(s.snapshot, 0u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.flags, 0u);
  SND_CHECK_EQ(s.change_count, 0u);
  SND_CHECK_EQ(s.latency_offset_seconds, 0.0);
  // Mode OFF at create.
  Rig o(Config(SND_OUTPUT_PROFILE_OFF));
  SND_REQUIRE_EQ(o.created, SND_OK);
  SND_CHECK_EQ(o.State().mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(o.State().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  // Nothing changes in the first blocks without input.
  r.Steps(3);
  SND_CHECK_EQ(r.State().change_count, 0u);
  SND_CHECK(r.ProfileEvents().empty());
}

SND_TEST(CoreOutputProfile, HeadphonesRequestBinaural) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG)), SND_OK);
  r.Step();
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(s.device_channels, 2u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK_EQ(s.change_count, 1u);
  SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 1u);
  // The transition ends after F = 0.25 s: TRANSITIONING clears at the first block starting at or after it.
  const std::size_t end = static_cast<std::size_t>(std::llround(0.25 * kRate)) + 0u;
  while (r.Frames() < end) r.Step();
  r.Step();
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  SND_CHECK_EQ(r.State().change_count, 1u);
}

SND_TEST(CoreOutputProfile, MonoDeviceFallsBack) {
  for (int k = 0; k < 2; ++k) {
    Rig r(Config());
    SND_REQUIRE_EQ(r.created, SND_OK);
    const pf::DeviceInput d = k == 0 ? Dev(SND_DEVICE_KIND_HEADPHONES, 0, SND_SPEAKER_LAYOUT_STEREO, 1)
                                     : Dev(SND_DEVICE_KIND_HEADSET, 0, SND_SPEAKER_LAYOUT_MONO, 2);
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(d), SND_OK);
    r.Step();
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK);
    SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 0u);
  }
  // No binaural capacity: path NONE -> fallback.
  snd_config c = Config();
  c.max_binaural_voices = 0;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK(r.State().flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK);
}

SND_TEST(CoreOutputProfile, BuiltinSpeakerEnablesStage) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(r.State().stage_amount, 1.0f);
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 0u);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6)),
                 SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_OFF);
  SND_CHECK(r.State().flags & SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK);  // 2-channel render
  SND_CHECK_EQ(r.State().change_count, 3u);
}

SND_TEST(CoreOutputProfile, ModeOffIsNeutral) {
  Rig r(Config(SND_OUTPUT_PROFILE_OFF));
  SND_REQUIRE_EQ(r.created, SND_OK);
  for (std::uint32_t kind : {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI}) {
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(kind)), SND_OK);
    r.Step();
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
    SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
    SND_CHECK_EQ(s.device_kind, kind);  // the actual device is reported
    SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE);
    SND_CHECK_EQ(s.snapshot, 0u);
    SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 0u);
  }
  // A bank row for the device is not used either.
  pf::Candidate row = Row(0x10u, SND_DEVICE_KIND_HDMI, kQuiet);
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  r.Step();
  SND_CHECK_EQ(r.State().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(r.State().snapshot, 0u);
  // Switching the mode on at run time selects.
  SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(r.State().source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(r.State().profile, 0x10u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, ManualKindAndFreeze) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  // Manual kind: what AUTO picks for a built-in speaker; transport unknown, the actual layout.
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
  r.Step();
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_UNKNOWN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(r.sys->GetBinauralInfo().requested, 0u);
  // The device changes: the manual choice holds.
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  // Back to AUTO: follows the device.
  SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_TELEVISION);
  // Freeze (both 0): keeps the profile active now although the device changes.
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(0u, 0u), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_PAN);
  // Freeze while a bank row is active keeps that row (by id), whatever the device.
  pf::Candidate rows[2] = {Row(0x21u, SND_DEVICE_KIND_HEADPHONES), Row(0x22u, SND_DEVICE_KIND_SPEAKERS)};
  rows[0].fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  rows[1].row = 1;
  r.sys->SetOutputProfileRowsForTesting(rows, 2u);
  SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().profile, 0x21u);
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(0u, 0u), SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);  // same block, after the freeze
  r.Step();
  SND_CHECK_EQ(r.State().source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(r.State().profile, 0x21u);
  SND_CHECK_EQ(r.State().stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(r.Inputs().manualProfile, 0x21u);
  // Manual id not loaded: automatic choice + MANUAL_NOT_FOUND; it appears later -> selected.
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(0u, 0x99u), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().profile, 0x22u);
  SND_CHECK(r.State().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
  pf::Candidate later[3] = {rows[0], rows[1], Row(0x99u, SND_DEVICE_KIND_HDMI)};
  later[2].row = 2;
  r.sys->SetOutputProfileRowsForTesting(later, 3u);
  r.Step();
  SND_CHECK_EQ(r.State().profile, 0x99u);
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, 0u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, GameAndProfileWeightsAdd) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
  const float transition = 0.05f;  // F = 2400 frames = 9.375 blocks
  const std::uint32_t F = 2400;
  pf::Candidate row = Row(0x31u, SND_DEVICE_KIND_SPEAKERS, kQuiet, transition);
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
  r.Steps(8);
  const float ref = r.At(r.Frames() - 1, 0);
  SND_REQUIRE(ref > 0.1f);
  // Game weight 0.5 at once.
  SND_REQUIRE_EQ(r.sys->ApplySnapshot(kQuiet, 0.5f, 0.0f), SND_OK);
  r.Steps(3);
  SND_CHECK_NEAR(r.At(r.Frames() - 1, 0) / ref, Gain(0.5), 1e-5);
  // Profile on: w = min(1, 0.5 + p), p linear over F from the switch block's start.
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  const std::size_t c0 = r.Frames();
  for (std::uint32_t k = 0; k < 14; ++k) {
    const std::size_t blockStart = r.Frames();
    r.Step();
    // The first sample of this block carries the target of the previous block (end clock = blockStart).
    const double p = Clamp01((static_cast<double>(blockStart) - static_cast<double>(c0)) / F);
    const double w = std::min(1.0, 0.5 + p);
    SND_CHECK_NEAR(r.At(blockStart, 0) / ref, Gain(w), 2e-5);
  }
  SND_CHECK_EQ(r.State().snapshot, kQuiet);
  SND_CHECK_EQ(r.State().transition_seconds, transition);
  // Game releases: the profile alone keeps 1.
  SND_REQUIRE_EQ(r.sys->ApplySnapshot(kQuiet, 0.0f, 0.0f), SND_OK);
  r.Steps(3);
  SND_CHECK_NEAR(r.At(r.Frames() - 1, 0) / ref, Gain(1.0), 2e-5);
  // Profile off (unknown device: built-in, no snapshot): back to 0 dB along the ramp.
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_UNKNOWN)), SND_OK);
  const std::size_t c1 = r.Frames();
  const std::uint32_t F1 = 12000;  // config 250 ms (no authored time: the built-in row)
  for (std::uint32_t k = 0; k < 50; ++k) {
    const std::size_t blockStart = r.Frames();
    r.Step();
    const double p = 1.0 - Clamp01((static_cast<double>(blockStart) - static_cast<double>(c1)) / F1);
    SND_CHECK_NEAR(r.At(blockStart, 0) / ref, Gain(p), 2e-5);
  }
  r.Steps(2);
  SND_CHECK_NEAR(r.At(r.Frames() - 1, 0) / ref, 1.0, 1e-6);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, SwitchDuringTransitionIsContinuous) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
  pf::Candidate row = Row(0x41u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 0.1f);  // F = 4800
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
  r.Steps(8);
  const float ref = r.At(r.Frames() - 1, 0);
  const std::size_t from = r.Frames();
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  const std::size_t c0 = r.Frames();
  r.Steps(7);  // p reaches 7 x 256 / 4800 = 0.3733 at the next block start
  // Reverse mid-way: from the current value down to 0 over the config time (12000 frames).
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_UNKNOWN)), SND_OK);
  const std::size_t c1 = r.Frames();
  const double p1 = static_cast<double>(c1 - c0) / 4800.0;
  for (std::uint32_t k = 0; k < 6; ++k) {
    const std::size_t blockStart = r.Frames();
    r.Step();
    const double p = p1 * (1.0 - Clamp01((static_cast<double>(blockStart) - static_cast<double>(c1)) / 12000.0));
    SND_CHECK_NEAR(r.At(blockStart, 0) / ref, Gain(p), 2e-5);
  }
  // And again (switch storm): every reversal starts from the current value.
  for (std::uint32_t k = 0; k < 20; ++k) {
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(k % 2 == 0 ? SND_DEVICE_KIND_SPEAKERS : SND_DEVICE_KIND_UNKNOWN)), SND_OK);
    r.Step();
  }
  r.Steps(60);
  // No step anywhere: the DC output moves by less than the largest per-sample fader change.
  float maxStep = 0.0f;
  for (std::size_t f = from + 1; f < r.Frames(); ++f) {
    maxStep = std::max(maxStep, std::fabs(r.At(f, 0) - r.At(f - 1, 0)));
  }
  SND_CHECK_MSG(maxStep < ref * 1e-3f, "max sample step %g (ref %g)", static_cast<double>(maxStep),
                static_cast<double>(ref));
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, SnapshotMissingWarnsOnce) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  pf::Candidate row = Row(0x51u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 0.02f);
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Steps(2);
  SND_CHECK(r.State().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING);
  SND_CHECK_EQ(r.State().snapshot, kQuiet);
  SND_CHECK_EQ(r.CountErrors(SND_ERR_NOT_FOUND), 1u);
  // Inputs that do not change the selection: no new warning.
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.01), SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Steps(3);
  SND_CHECK_EQ(r.CountErrors(SND_ERR_NOT_FOUND), 1u);
  // The bank arrives: the flag clears and the weight ramps in (no new selection, no event).
  const std::uint32_t changes = r.State().change_count;
  const std::size_t eventsBefore = r.ProfileEvents().size();
  SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, 0u);
  SND_CHECK_EQ(r.State().change_count, changes);
  SND_CHECK_EQ(r.ProfileEvents().size(), eventsBefore);
  SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
  r.Steps(10);
  // Profile weight 1 (ramped in long ago): -12 dB on Sfx. Reference: mode OFF on the same rig.
  const float with = r.At(r.Frames() - 1, 0);
  SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
  r.Steps(60);
  const float without = r.At(r.Frames() - 1, 0);
  SND_CHECK_NEAR(with / without, Gain(1.0), 2e-5);
  SND_CHECK_EQ(r.CountErrors(SND_ERR_NOT_FOUND), 1u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, TransitionTimeOrder) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
  pf::Candidate rows[3] = {Row(0x61u, SND_DEVICE_KIND_SPEAKERS, 0u, 0.5f), Row(0x62u, SND_DEVICE_KIND_LINE_OUT, kQuiet),
                           Row(0x63u, SND_DEVICE_KIND_SPDIF, 0u, 30.0f)};
  rows[1].row = 1;
  rows[2].row = 2;
  r.sys->SetOutputProfileRowsForTesting(rows, 3u);
  auto switchTo = [&](std::uint32_t kind) {
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(kind)), SND_OK);
    r.Step();
  };
  switchTo(SND_DEVICE_KIND_SPEAKERS);  // authored 0.5 s
  SND_CHECK_EQ(r.State().transition_seconds, 0.5f);
  SND_REQUIRE_EQ(r.sys->SetSnapshotActionTransition(kQuiet, 0.3f), SND_OK);
  switchTo(SND_DEVICE_KIND_LINE_OUT);  // the snapshot's action transition
  SND_CHECK_NEAR(r.State().transition_seconds, 0.3, 1e-6);
  switchTo(SND_DEVICE_KIND_HDMI);  // built-in: the config time
  SND_CHECK_EQ(r.State().transition_seconds, 0.25f);
  switchTo(SND_DEVICE_KIND_SPDIF);  // authored 30 s -> sanitised to 10 s
  SND_CHECK_EQ(r.State().transition_seconds, 10.0f);
  // Snap (a replay's start state): this block's switch takes shortFadeFrames, the next one the normal time.
  r.Inject(cmd::ApplySnapshot{0u, 0.0f, 0.0f,
                              cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_HEADPHONES,
                                                      cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagSnap)});
  r.Step();
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_NEAR(r.State().transition_seconds, kShortFadeFrames / kRate, 1e-7);
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().transition_seconds, 0.25f);
  // A Snap that decides nothing does not shorten a later switch.
  r.Inject(cmd::ApplySnapshot{0u, 0.0f, 0.0f,
                              cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_BUILTIN_SPEAKER,
                                                      cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagSnap)});
  r.Step();
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HDMI, 0u), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().transition_seconds, 0.25f);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
  // Config time below the minimum: clamped to shortFadeFrames.
  snd_config c = Config();
  c.output_profile_transition_ms = 1.0f;
  Rig q(c);
  SND_REQUIRE_EQ(q.created, SND_OK);
  SND_REQUIRE_EQ(q.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI)), SND_OK);
  q.Step();
  SND_CHECK_NEAR(q.State().transition_seconds, kShortFadeFrames / kRate, 1e-7);
}

SND_TEST(CoreOutputProfile, LatencyPolicyAffectsTiming) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.sys->SetOutputLatency(0.03);
  pf::Candidate rows[2] = {Row(0x71u, SND_DEVICE_KIND_HDMI), Row(0x72u, SND_DEVICE_KIND_SPEAKERS)};
  rows[0].fields.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  rows[0].fields.latencyOffsetSeconds = 0.2f;
  rows[1].fields.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
  rows[1].fields.latencyOffsetSeconds = 0.125f;
  rows[1].row = 1;
  r.sys->SetOutputProfileRowsForTesting(rows, 2u);
  snd_transport_desc td{};
  td.bpm = 600.0f;  // one beat every 4800 frames
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  SND_REQUIRE(r.sys->CreateTransport(&td).value != 0);
  // delay = (beat clock - published frame clock) / rate + latency term + render ahead. The part that
  // does not depend on the profile is calibrated in the first phase (policy DEVICE, device 0.03, no
  // offset): every beat must give the same constant there.
  double base = 0.0;
  auto latencyOf = [&](const snd_timing& t) {
    return t.audible_delay_seconds - static_cast<double>(t.clock_sample % kN) / kRate - base;
  };
  r.Steps(60);
  SND_REQUIRE(!r.beats.empty());
  base = r.beats[0].audible_delay_seconds - static_cast<double>(r.beats[0].clock_sample % kN) / kRate - 0.03;
  for (const snd_timing& t : r.beats) SND_CHECK_NEAR(latencyOf(t), 0.03, 1e-12);
  snd_stats st{};
  SND_REQUIRE_EQ(r.sys->GetStats(&st), SND_OK);
  const float outputLatency = st.output_latency_s;
  // OFFSET_ONLY 0.2 + player 0.05.
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.05), SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI)), SND_OK);
  r.Steps(2);
  r.beats.clear();
  r.Steps(60);
  SND_REQUIRE(!r.beats.empty());
  for (const snd_timing& t : r.beats) SND_CHECK_NEAR(latencyOf(t), 0.2 + 0.05, 1e-6);
  SND_CHECK_EQ(r.State().latency_policy, SND_LATENCY_POLICY_OFFSET_ONLY);
  SND_CHECK_NEAR(r.State().timing_latency_seconds, static_cast<double>(0.2f) + 0.05, 1e-15);
  // DEVICE_PLUS_OFFSET 0.125 + player 0.05 + device 0.03.
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Steps(2);
  r.beats.clear();
  r.Steps(60);
  for (const snd_timing& t : r.beats) SND_CHECK_NEAR(latencyOf(t), 0.03 + 0.125 + 0.05, 1e-6);
  // snd_stats.output_latency_s keeps its meaning (device + render ahead).
  SND_REQUIRE_EQ(r.sys->GetStats(&st), SND_OK);
  SND_CHECK_EQ(st.output_latency_s, outputLatency);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, LatencyOffsetIsExact) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Step();
  const std::uint32_t changes = r.State().change_count;
  const std::size_t events = r.ProfileEvents().size();
  for (double x : {0.1, -0.1, 1e-9, 1.0, -1.0, 0.0, 0.123456789012345, -0.999999999999}) {
    SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(x), SND_OK);
    r.Step();
    const snd_output_profile_state s = r.State();
    SND_CHECK(std::bit_cast<std::uint64_t>(s.latency_offset_seconds) == std::bit_cast<std::uint64_t>(x));
    SND_CHECK(std::bit_cast<std::uint64_t>(r.Inputs().playerOffsetSeconds) == std::bit_cast<std::uint64_t>(x));
    SND_CHECK_EQ(s.timing_latency_seconds, s.device_latency_seconds + x);
  }
  // Offset-only changes: republished, no switch, no event, no count.
  SND_CHECK_EQ(r.State().change_count, changes);
  SND_CHECK_EQ(r.ProfileEvents().size(), events);
  // Refused values.
  const double inf = std::numeric_limits<double>::infinity();
  for (double x : {std::nextafter(1.0, 2.0), -std::nextafter(1.0, 2.0), 1.5, -2.0, inf, -inf,
                   std::numeric_limits<double>::quiet_NaN()}) {
    SND_CHECK_EQ(r.sys->SetOutputLatencyOffset(x), SND_ERR_INVALID_ARGUMENT);
  }
}

SND_TEST(CoreOutputProfile, StateLatencyFieldsAreConsistent) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.sys->SetOutputLatency(0.03);
  pf::Candidate rows[2] = {Row(0x81u, SND_DEVICE_KIND_HDMI), Row(0x82u, SND_DEVICE_KIND_SPEAKERS)};
  rows[0].fields.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  rows[0].fields.latencyOffsetSeconds = 0.2f;
  rows[1].fields.latency = SND_LATENCY_POLICY_DEVICE;
  rows[1].row = 1;
  r.sys->SetOutputProfileRowsForTesting(rows, 2u);
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.05), SND_OK);
  snd_transport_desc td{};
  td.bpm = 3000.0f;  // a beat every 960 frames
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  SND_REQUIRE(r.sys->CreateTransport(&td).value != 0);
  r.Steps(40);
  // Calibration (see LatencyPolicyAffectsTiming): unknown device -> built-in, DEVICE: 0.03 + 0.05.
  SND_REQUIRE(!r.beats.empty());
  const double base = r.beats.back().audible_delay_seconds -
                      static_cast<double>(r.beats.back().clock_sample % kN) / kRate - (0.03 + 0.05);
  r.beats.clear();
  // Legal pairs: DEVICE -> 0.03 + 0.05; OFFSET_ONLY -> 0 + (0.2f + 0.05). Mixtures would give 0.05 or 0.28.
  const double legalDevice = 0.03 + 0.05;
  const double legalOffset = static_cast<double>(0.2f) + 0.05;
  std::atomic<bool> stop{false};
  std::atomic<std::uint64_t> reads{0}, bad{0};
  std::vector<std::thread> readers;
  for (int i = 0; i < 4; ++i) {
    readers.emplace_back([&] {
      while (!stop.load(std::memory_order_relaxed)) {
        snd_output_profile_state s{};
        if (r.sys->GetOutputProfileState(&s) != SND_OK) {
          bad.fetch_add(1);
          continue;
        }
        const double expect =
            (s.latency_policy != SND_LATENCY_POLICY_OFFSET_ONLY ? s.device_latency_seconds : 0.0) + s.latency_offset_seconds;
        const bool pairOk = (s.latency_policy == SND_LATENCY_POLICY_DEVICE && s.latency_offset_seconds == 0.05) ||
                            (s.latency_policy == SND_LATENCY_POLICY_OFFSET_ONLY &&
                             s.latency_offset_seconds == static_cast<double>(0.2f) + 0.05);
        const bool deviceOk = (s.device_kind == SND_DEVICE_KIND_HDMI) ==
                              (s.latency_policy == SND_LATENCY_POLICY_OFFSET_ONLY);
        if (s.timing_latency_seconds != expect || !pairOk || !deviceOk || s.struct_size != 96u) bad.fetch_add(1);
        reads.fetch_add(1, std::memory_order_relaxed);
      }
    });
  }
  for (std::uint32_t k = 0; k < 400; ++k) {
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(k % 2 == 0 ? SND_DEVICE_KIND_HDMI : SND_DEVICE_KIND_SPEAKERS)), SND_OK);
    r.Step();
  }
  stop.store(true);
  for (std::thread& t : readers) t.join();
  SND_CHECK(reads.load() > 0u);
  SND_CHECK_EQ(bad.load(), 0u);
  SND_REQUIRE(r.beats.size() > 50u);
  std::uint32_t sawDevice = 0, sawOffset = 0;
  for (const snd_timing& t : r.beats) {
    const double l = t.audible_delay_seconds - static_cast<double>(t.clock_sample % kN) / kRate - base;
    const bool isDevice = std::fabs(l - legalDevice) < 1e-9, isOffset = std::fabs(l - legalOffset) < 1e-9;
    SND_CHECK_MSG(isDevice || isOffset, "beat latency term %.12f is neither legal value", l);
    sawDevice += isDevice ? 1u : 0u;
    sawOffset += isOffset ? 1u : 0u;
  }
  SND_CHECK(sawDevice > 0u && sawOffset > 0u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, LiveOutputInputsReflectsRequests) {
  snd_config c = Config(SND_OUTPUT_PROFILE_MANUAL);
  c.max_binaural_voices = 7;
  c.binaural_quality = SND_BINAURAL_QUALITY_BASIC;
  c.output_profile_transition_ms = 123.5f;
  Rig r(c);
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd::core::LiveOutputInputs v = r.Inputs();
  SND_CHECK_EQ(v.configMode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(v.maxBinauralVoices, 7u);
  SND_CHECK_EQ(v.binauralQuality, SND_BINAURAL_QUALITY_BASIC);
  SND_CHECK_EQ(v.transitionMs, 123.5f);
  SND_CHECK_EQ(v.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0u, 0u));  // no manual choice
  SND_CHECK_EQ(v.device, 0u);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(pf::DeviceInput{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB,
                                                        SND_SPEAKER_LAYOUT_STEREO, 300u}),
                 SND_OK);  // channels recorded as 255
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0x55u), SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.125), SND_OK);
  r.Step();
  v = r.Inputs();
  SND_CHECK_EQ(v.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_BUILTIN_SPEAKER,
                                                   cmd::kOutputModeFlagSelect));
  SND_CHECK_EQ(v.manualProfile, 0x55u);
  SND_CHECK_EQ(v.device, cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB,
                                               SND_SPEAKER_LAYOUT_STEREO, 255u));
  SND_CHECK_EQ(v.playerOffsetSeconds, 0.125);
  // A freeze is resolved: profile 0x55 is not loaded, so the active profile is the built-in of the
  // manual kind -> manual kind = that kind, profile 0.
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(0u, 0u), SND_OK);
  r.Step();
  v = r.Inputs();
  SND_CHECK_EQ(v.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_BUILTIN_SPEAKER,
                                                   cmd::kOutputModeFlagSelect));
  SND_CHECK_EQ(v.manualProfile, 0u);
  // AUTO: the manual choice is kept for a later MANUAL, so it still travels with Select.
  SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
  r.Step();
  v = r.Inputs();
  SND_CHECK_EQ(v.modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_AUTO, SND_DEVICE_KIND_BUILTIN_SPEAKER,
                                                   cmd::kOutputModeFlagSelect));
  // A live override is not part of the inputs.
  const cmd::LiveOverride lo{static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice), 0u, snd::HandleRef{},
                             cmd::PackOutputDevice(SND_DEVICE_KIND_HDMI, 0u, 2u, 2u), 1u};
  SND_REQUIRE_EQ(r.sys->RecordLive(cmd::CommandType::LiveOverride, &lo, sizeof(lo)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(r.Inputs().device, v.device);
}

SND_TEST(CoreOutputProfile, LiveOverrideWinsAndClears) {
  Rig r(Config(SND_OUTPUT_PROFILE_OFF));
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  const std::uint32_t kOd = static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice);
  // Device emulation wins over mode OFF.
  cmd::LiveOverride lo{kOd, 0u, snd::HandleRef{},
                       cmd::PackOutputDevice(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, 2u, 2u), 1u};
  SND_REQUIRE_EQ(r.sys->RecordLive(cmd::CommandType::LiveOverride, &lo, sizeof(lo)), SND_OK);
  r.Step();
  snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE);
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  // A second override (other id) replaces the first: matched by kind only.
  pf::Candidate row = Row(0x91u, SND_DEVICE_KIND_HDMI);
  row.fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  lo.id = 0x91u;
  lo.value = cmd::PackOutputDevice(SND_DEVICE_KIND_SPEAKERS, 0u, 2u, 2u);
  SND_REQUIRE_EQ(r.sys->RecordLive(cmd::CommandType::LiveOverride, &lo, sizeof(lo)), SND_OK);
  r.Step();
  s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, 0x91u);  // by id, whatever the device
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_SPEAKERS);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
  // Removing with another id removes it too (one device override).
  lo.id = 0x1234u;
  lo.enable = 0u;
  SND_REQUIRE_EQ(r.sys->RecordLive(cmd::CommandType::LiveOverride, &lo, sizeof(lo)), SND_OK);
  r.Step();
  s = r.State();
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, 0u);
  // LiveClearOverrides restores the recorded device too.
  lo.enable = 1u;
  SND_REQUIRE_EQ(r.sys->RecordLive(cmd::CommandType::LiveOverride, &lo, sizeof(lo)), SND_OK);
  r.Step();
  SND_CHECK(r.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE);
  SND_REQUIRE_EQ(r.sys->RecordLive(cmd::CommandType::LiveClearOverrides, nullptr, 0u), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.State().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  // An override whose device is out of range is ignored (the recorded device is used).
  lo.value = cmd::PackOutputDevice(40u, 0u, 2u, 2u);
  SND_REQUIRE_EQ(r.sys->RecordLive(cmd::CommandType::LiveOverride, &lo, sizeof(lo)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(r.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, 0u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, OutputProfileEventPosted) {
  snd_config cfg = Config();
  cfg.commands.arena_bytes = 64u << 10;  // 1000 device commands in one block (24 bytes each)
  Rig r(cfg);
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.sys->SetOutputLatency(0.02);
  pf::Candidate row = Row(0xA1u, SND_DEVICE_KIND_HDMI, kQuiet, 0.75f);
  row.fields.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
  row.fields.latencyOffsetSeconds = 0.25f;
  row.fields.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.5), SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI,
                                            SND_SPEAKER_LAYOUT_SURROUND_5, 6u)),
                 SND_OK);
  const std::size_t clock = r.Frames();
  r.Step();
  const auto ev = r.ProfileEvents();
  SND_REQUIRE_EQ(ev.size(), 1u);
  const snd::notify::EventRecord& e = ev[0];
  SND_CHECK_EQ(e.detail, SND_OUTPUT_PROFILE_SOURCE_BANK);
  const std::uint32_t flags = SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK | SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING |
                              SND_OUTPUT_PROFILE_FLAG_TRANSITIONING;
  SND_CHECK_EQ(e.a, flags);
  SND_CHECK_EQ(e.object, std::uint64_t{0xA1u} | (std::uint64_t{kQuiet} << 32));
  SND_CHECK_EQ(e.b, cmd::PackOutputDevice(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6u));
  SND_CHECK_EQ(e.c, SND_SPATIAL_MODE_PAN | (SND_OUTPUT_STAGE_COMPACT_SPEAKER << 8) |
                        (SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET << 16) | (SND_OUTPUT_PROFILE_AUTO << 24));
  SND_CHECK(std::bit_cast<double>(e.arg0) == static_cast<double>(0.25f) + 0.5);
  SND_CHECK_EQ(std::bit_cast<float>(static_cast<std::uint32_t>(e.arg1)), 0.75f);
  SND_CHECK_EQ(e.clock, clock);
  // The state agrees, and the game's on_error saw the missing snapshot only (the event is not dispatched).
  SND_CHECK_EQ(r.State().flags, flags);
  r.Step();
  SND_CHECK_EQ(r.errors.size(), 1u);
  // Device flapping between two blocks: one selection on the last input, one event.
  for (int i = 0; i < 1000; ++i) {
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(i % 2 == 0 ? SND_DEVICE_KIND_HEADPHONES : SND_DEVICE_KIND_SPEAKERS)),
                   SND_OK);
  }
  r.Step();
  SND_CHECK_EQ(r.ProfileEvents().size(), 2u);
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_SPEAKERS);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

SND_TEST(CoreOutputProfile, InvalidVariantIsDropped) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB)), SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.25), SND_OK);
  r.Step();
  const snd_output_profile_state before = r.State();
  const snd::core::LiveOutputInputs inputs = r.Inputs();
  const auto offsetCommand = [](std::uint64_t bits) {
    return cmd::ApplySnapshot{static_cast<snd::Id>(bits & 0xFFFFFFFFu),
                              std::bit_cast<float>(static_cast<std::uint32_t>(bits >> 32)), 0.0f,
                              cmd::kSnapshotVariantLatencyOffset};
  };
  const std::vector<cmd::ApplySnapshot> hostile = {
      {255u, 0.0f, 0.0f, cmd::OutputDeviceReserved(0u, 2u, 2u)},                 // kind 255
      {32u, 0.0f, 0.0f, cmd::OutputDeviceReserved(0u, 2u, 2u)},                  // kind 32
      {4u, 0.0f, 0.0f, cmd::OutputDeviceReserved(40u, 2u, 2u)},                  // transport 40
      {4u, 0.0f, 0.0f, cmd::OutputDeviceReserved(0u, 200u, 2u)},                 // layout 200
      {4u, 0.0f, 0.0f, cmd::OutputDeviceReserved(0u, 7u, 2u)},                   // layout 7
      {4u, 1.0f, 0.0f, cmd::OutputDeviceReserved(0u, 2u, 2u)},                   // weight set
      {0u, 0.0f, 0.0f, cmd::OutputModeReserved(7u, 0u, 0u)},                     // mode 7
      {0u, 0.0f, 0.0f, cmd::OutputModeReserved(3u, 0u, 0u)},                     // mode 3
      {0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 4u, 8u | cmd::kOutputModeFlagSelect)},  // flags 8
      {0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 32u, cmd::kOutputModeFlagSelect)},      // kind 32
      {0u, 0.0f, 0.0f, cmd::OutputModeReserved(0u, 4u, 0u)},                     // kind without Select
      {9u, 0.0f, 0.0f, cmd::OutputModeReserved(0u, 0u, 0u)},                     // profile without Select
      {0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 0u, cmd::kOutputModeFlagFreeze)},       // Freeze without Select
      {0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 4u, cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagFreeze)},
      {0u, 0.0f, 0.5f, cmd::OutputModeReserved(1u, 4u, cmd::kOutputModeFlagSelect)},       // time set
      offsetCommand(std::bit_cast<std::uint64_t>(std::numeric_limits<double>::quiet_NaN())),
      offsetCommand(std::bit_cast<std::uint64_t>(std::numeric_limits<double>::infinity())),
      offsetCommand(std::bit_cast<std::uint64_t>(-std::numeric_limits<double>::infinity())),
      offsetCommand(std::bit_cast<std::uint64_t>(1.5)),
      offsetCommand(std::bit_cast<std::uint64_t>(-2.0)),
      offsetCommand(std::bit_cast<std::uint64_t>(std::nextafter(1.0, 2.0))),
      offsetCommand(std::uint64_t{std::bit_cast<std::uint32_t>(std::numeric_limits<float>::quiet_NaN())} << 32),
      {0u, 0.0f, 0.0f, cmd::kSnapshotVariantLatencyOffset | 0x100u},             // junk in the reserved bits
  };
  for (const cmd::ApplySnapshot& c : hostile) {
    const std::size_t warnings = r.CountErrors(SND_ERR_INVALID_ARGUMENT);
    r.Inject(c);
    r.Step();
    r.sys->Update();  // the warning of this block reaches on_error at the next Update
    SND_CHECK_EQ(r.CountErrors(SND_ERR_INVALID_ARGUMENT), warnings + 1u);
    const snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.change_count, before.change_count);
    SND_CHECK_EQ(s.device_kind, before.device_kind);
    SND_CHECK_EQ(s.mode, before.mode);
    SND_CHECK_EQ(s.latency_offset_seconds, before.latency_offset_seconds);
    const snd::core::LiveOutputInputs v = r.Inputs();
    SND_CHECK_EQ(v.modeWord, inputs.modeWord);
    SND_CHECK_EQ(v.device, inputs.device);
    SND_CHECK_EQ(v.manualProfile, inputs.manualProfile);
    SND_CHECK_EQ(v.playerOffsetSeconds, inputs.playerOffsetSeconds);
  }
  // Unknown variants are dropped silently (a later minor), like a 1.2 applier does.
  const std::size_t warnings = r.errors.size();
  r.Inject(cmd::ApplySnapshot{4u, 0.0f, 0.0f, 9u});
  r.Inject(cmd::ApplySnapshot{4u, 0.0f, 0.0f, 0x200u});
  r.Step();
  r.sys->Update();
  SND_CHECK_EQ(r.errors.size(), warnings);
  SND_CHECK_EQ(r.State().change_count, before.change_count);
  // Every double in [-1, 1] round-trips through variant 4 (sampled: bounds, subnormals, signed zero).
  std::vector<double> xs = {1.0, -1.0, 0.0, -0.0, std::numeric_limits<double>::denorm_min(),
                            -std::numeric_limits<double>::denorm_min(), std::numeric_limits<double>::min(),
                            std::nextafter(1.0, 0.0), std::nextafter(-1.0, 0.0), 0.1, 1.0 / 3.0};
  std::uint64_t s = 0x9E3779B97F4A7C15ull;
  for (int i = 0; i < 64; ++i) {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    const double u = static_cast<double>(s >> 11) / 9007199254740992.0;  // [0, 1)
    xs.push_back((i % 2 == 0 ? 1.0 : -1.0) * std::ldexp(u, -(i % 40)));
  }
  for (double x : xs) {
    r.Inject(cmd::LatencyOffsetCommand(x));
    r.Step();
    SND_CHECK(std::bit_cast<std::uint64_t>(r.Inputs().playerOffsetSeconds) == std::bit_cast<std::uint64_t>(x));
    SND_CHECK(std::bit_cast<std::uint64_t>(r.State().latency_offset_seconds) == std::bit_cast<std::uint64_t>(x));
  }
}

SND_TEST(CoreOutputProfile, RecordersValidate) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_CHECK_EQ(r.sys->SetOutputDevice(Dev(32u)), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SetOutputDevice(Dev(4u, 32u)), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SetOutputDevice(Dev(4u, 0u, 7u)), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SetOutputDevice(Dev(31u, 31u, 6u, 0xFFFFFFFFu)), SND_OK);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(3u), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
  SND_CHECK_EQ(r.sys->SelectOutputProfile(32u, 0u), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(r.sys->SelectOutputProfile(31u, 0xFFFFFFFFu), SND_OK);
  r.Step();
  // MANUAL kind 31 (profile not loaded): {31, transport unknown, actual layout, actual channels (255)}.
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.device_kind, 31u);
  SND_CHECK_EQ(s.device_transport, 0u);
  SND_CHECK_EQ(s.device_layout, 6u);
  SND_CHECK_EQ(s.device_channels, 255u);
  SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND);
  SND_CHECK_EQ(r.Inputs().device, cmd::PackOutputDevice(31u, 31u, 6u, 255u));
}

SND_TEST(CoreOutputProfile, UnregisteredThreadIsRefused) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_result res[4] = {};
  std::thread t([&] {
    res[0] = r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES));
    res[1] = r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF);
    res[2] = r.sys->SelectOutputProfile(1u, 0u);
    res[3] = r.sys->SetOutputLatencyOffset(0.1);
  });
  t.join();
  for (snd_result x : res) SND_CHECK_EQ(x, SND_ERR_THREAD_NOT_REGISTERED);
  // A registered thread may record.
  std::thread u([&] {
    SND_CHECK_EQ(r.sys->RegisterThread(), SND_OK);
    res[0] = r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES));
    SND_CHECK_EQ(r.sys->Flush(), SND_OK);
    SND_CHECK_EQ(r.sys->UnregisterThread(), SND_OK);
  });
  u.join();
  SND_CHECK_EQ(res[0], SND_OK);
  r.Steps(2);
  SND_CHECK_EQ(r.State().device_kind, SND_DEVICE_KIND_HEADPHONES);
}

SND_TEST(CoreOutputProfile, DeterministicAcrossRuns) {
  auto run = [](std::vector<float>* audio, std::vector<snd_output_profile_state>* states) {
    snd_config c = Config();
    c.max_voice_channels = 2;
    Rig r(c);
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
    pf::Candidate rows[2] = {Row(0xB1u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 0.03f), Row(0xB2u, SND_DEVICE_KIND_HDMI)};
    rows[1].row = 1;
    rows[1].fields.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
    r.sys->SetOutputProfileRowsForTesting(rows, 2u);
    SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
    const snd_emitter_handle e = r.sys->CreateEmitter();
    const snd_vec3 p{2, 0, 1}, f{0, 0, 1}, v{0, 0, 0};
    SND_REQUIRE_EQ(r.sys->SetTransform(e, &p, &f, &v), SND_OK);
    for (std::uint32_t k = 0; k < 120; ++k) {
      if (k % 17 == 3) SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(1u + k % 13u)), SND_OK);
      if (k == 40) SND_REQUIRE_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0u), SND_OK);
      if (k == 60) SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
      if (k == 70) SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(-0.01), SND_OK);
      if (k == 80) SND_REQUIRE_EQ(r.sys->ApplySnapshot(kQuiet, 0.3f, 0.01f), SND_OK);
      r.Step();
      states->push_back(r.State());
    }
    *audio = r.all;
    r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  };
  std::vector<float> a, b;
  std::vector<snd_output_profile_state> sa, sb;
  run(&a, &sa);
  run(&b, &sb);
  SND_REQUIRE_EQ(a.size(), b.size());
  SND_CHECK(std::memcmp(a.data(), b.data(), a.size() * sizeof(float)) == 0);
  SND_REQUIRE_EQ(sa.size(), sb.size());
  SND_CHECK(std::memcmp(sa.data(), sb.data(), sa.size() * sizeof(snd_output_profile_state)) == 0);
  SND_CHECK(sa.back().change_count > 5u);
}

SND_TEST(CoreOutputProfile, ConfigValidation) {
  struct Case {
    std::uint32_t mode;
    float ms;
    snd_result want;
  };
  const Case cases[] = {
      {SND_OUTPUT_PROFILE_AUTO, 0.0f, SND_OK},
      {SND_OUTPUT_PROFILE_OFF, 10000.0f, SND_OK},
      {SND_OUTPUT_PROFILE_MANUAL, 250.0f, SND_OK},
      {3u, 250.0f, SND_ERR_INVALID_ARGUMENT},
      {0xFFFFFFFFu, 250.0f, SND_ERR_INVALID_ARGUMENT},
      {SND_OUTPUT_PROFILE_AUTO, -0.001f, SND_ERR_INVALID_ARGUMENT},
      {SND_OUTPUT_PROFILE_AUTO, 10000.001f, SND_ERR_INVALID_ARGUMENT},
      {SND_OUTPUT_PROFILE_AUTO, std::numeric_limits<float>::quiet_NaN(), SND_ERR_INVALID_ARGUMENT},
      {SND_OUTPUT_PROFILE_AUTO, std::numeric_limits<float>::infinity(), SND_ERR_INVALID_ARGUMENT},
  };
  for (const Case& k : cases) {
    snd_config c = Config(k.mode);
    c.output_profile_transition_ms = k.ms;
    Rig r(c);
    SND_CHECK_EQ(r.created, k.want);
  }
}

namespace {
// What a replay's start state does with LiveOutputInputs (S13): variant 3 (mode word + Snap), variant 2
// (device), variant 4 (player offset), applied in one block of a fresh system.
void RestoreStartState(Rig& b, const snd::core::LiveOutputInputs& v) {
  b.Inject(cmd::ApplySnapshot{v.manualProfile, 0.0f, 0.0f, v.modeWord | (cmd::kOutputModeFlagSnap << 24)});
  const std::uint32_t d = v.device;
  b.Inject(cmd::ApplySnapshot{d & 0xFFu, 0.0f, 0.0f,
                              cmd::OutputDeviceReserved((d >> 8) & 0xFFu, (d >> 16) & 0xFFu, d >> 24)});
  b.Inject(cmd::LatencyOffsetCommand(v.playerOffsetSeconds));
}

bool SameProfileState(const snd_output_profile_state& a, const snd_output_profile_state& b) {
  const std::uint32_t mask = ~SND_OUTPUT_PROFILE_FLAG_TRANSITIONING;
  return a.mode == b.mode && a.source == b.source && a.profile == b.profile && a.device_kind == b.device_kind &&
         a.device_transport == b.device_transport && a.device_layout == b.device_layout &&
         a.device_channels == b.device_channels && a.snapshot == b.snapshot &&
         a.spatial_requested == b.spatial_requested && a.spatial_effective == b.spatial_effective &&
         a.latency_policy == b.latency_policy && a.stage == b.stage && a.stage_amount == b.stage_amount &&
         (a.flags & mask) == (b.flags & mask) && a.latency_offset_seconds == b.latency_offset_seconds;
}

double MaxDiffLastBlocks(const Rig& a, const Rig& b, std::size_t blocks) {
  const std::size_t n = blocks * kN * 2u;
  double worst = 0.0;
  for (std::size_t i = 0; i < n; ++i) {
    worst = std::max(worst, std::fabs(double(a.all[a.all.size() - n + i]) - double(b.all[b.all.size() - n + i])));
  }
  return worst;
}
}  // namespace

SND_TEST(CoreOutputProfile, StartStateRoundTrip) {
  enum class Choice { kNone, kKind, kProfile, kNeutral };
  pf::Candidate row = Row(0xB1u, SND_DEVICE_KIND_HEADPHONES, kQuiet, 0.05f);
  row.fields.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
  row.fields.spatial = SND_SPATIAL_MODE_PAN;
  for (std::uint32_t mode : {SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_MANUAL, SND_OUTPUT_PROFILE_OFF}) {
    for (Choice choice : {Choice::kNone, Choice::kKind, Choice::kProfile, Choice::kNeutral}) {
      Rig a(Config(SND_OUTPUT_PROFILE_AUTO));
      Rig b(Config(mode == SND_OUTPUT_PROFILE_OFF ? SND_OUTPUT_PROFILE_MANUAL : SND_OUTPUT_PROFILE_OFF));
      SND_REQUIRE(a.created == SND_OK && b.created == SND_OK);
      for (Rig* r : {&a, &b}) {
        SND_REQUIRE_EQ(r->sys->GetBankState(r->Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
        r->sys->SetOutputProfileRowsForTesting(&row, 1u);
        SND_REQUIRE(r->sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
      }
      SND_REQUIRE_EQ(a.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI)), SND_OK);
      SND_REQUIRE_EQ(a.sys->SetOutputLatencyOffset(0.0625), SND_OK);
      if (choice == Choice::kKind) SND_REQUIRE_EQ(a.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
      if (choice == Choice::kProfile) SND_REQUIRE_EQ(a.sys->SelectOutputProfile(0u, 0xB1u), SND_OK);
      if (choice == Choice::kNeutral) {  // a freeze while mode OFF is active: the neutral manual choice
        SND_REQUIRE_EQ(a.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
        a.Step();
        SND_REQUIRE_EQ(a.sys->SelectOutputProfile(0u, 0u), SND_OK);
        a.Step();
      }
      SND_REQUIRE_EQ(a.sys->SetOutputProfileMode(mode), SND_OK);
      a.Steps(4);
      if (choice == Choice::kNeutral) {
        SND_CHECK_EQ(a.Inputs().modeWord,
                     cmd::OutputModeReserved(mode, 0u, cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagNeutral));
      }
      const snd::core::LiveOutputInputs v = a.Inputs();
      if (choice == Choice::kNone) SND_CHECK_EQ(v.modeWord, cmd::OutputModeReserved(mode, 0u, 0u));
      RestoreStartState(b, v);
      a.Steps(150);
      b.Steps(150);
      SND_CHECK_MSG(SameProfileState(a.State(), b.State()), "mode %u choice %d: state differs", mode,
                    static_cast<int>(choice));
      double d = MaxDiffLastBlocks(a, b, 8);
      SND_CHECK_MSG(d < 1e-5, "mode %u choice %d: audio differs by %g", mode, static_cast<int>(choice), d);
      // A later switch to MANUAL uses the same (kept) manual choice in both.
      for (Rig* r : {&a, &b}) SND_REQUIRE_EQ(r->sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_MANUAL), SND_OK);
      a.Steps(150);
      b.Steps(150);
      SND_CHECK_MSG(SameProfileState(a.State(), b.State()), "mode %u choice %d: state differs after MANUAL", mode,
                    static_cast<int>(choice));
      d = MaxDiffLastBlocks(a, b, 8);
      SND_CHECK_MSG(d < 1e-5, "mode %u choice %d: audio differs by %g after MANUAL", mode, static_cast<int>(choice), d);
      SND_CHECK(a.Inputs().modeWord == b.Inputs().modeWord && a.Inputs().manualProfile == b.Inputs().manualProfile);
      for (Rig* r : {&a, &b}) {
        r->sys->SetOutputProfileRowsForTesting(nullptr, 0u);
        r->Step();
      }
    }
  }
}

// Review item 2: a freeze keeps what is active (the bank profile by id; a built-in as its kind; else
// the neutral manual choice) and never changes one output sample at the moment it is applied.
SND_TEST(CoreOutputProfile, FreezeKeepsWhatIsActive) {
  enum class Start { kOffSpeaker, kAutoUnknown, kAutoBank, kAutoHdmi, kNeutralOnHeadphones };
  pf::Candidate row = Row(0xD1u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 0.05f);
  row.fields.stage = SND_OUTPUT_STAGE_TELEVISION;
  row.fields.spatial = SND_SPATIAL_MODE_PAN;  // explicit (an INHERIT field follows the device used)
  row.fields.latency = SND_LATENCY_POLICY_DEVICE;
  for (Start start : {Start::kOffSpeaker, Start::kAutoUnknown, Start::kAutoBank, Start::kAutoHdmi, Start::kNeutralOnHeadphones}) {
    const std::uint32_t mode = start == Start::kOffSpeaker ? SND_OUTPUT_PROFILE_OFF : SND_OUTPUT_PROFILE_AUTO;
    Rig a(Config(mode)), b(Config(mode));
    SND_REQUIRE(a.created == SND_OK && b.created == SND_OK);
    for (Rig* r : {&a, &b}) {
      SND_REQUIRE_EQ(r->sys->GetBankState(r->Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
      r->sys->SetOutputProfileRowsForTesting(&row, 1u);
      SND_REQUIRE(r->sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
      const std::uint32_t kind = start == Start::kOffSpeaker   ? SND_DEVICE_KIND_BUILTIN_SPEAKER
                                 : start == Start::kAutoUnknown ? SND_DEVICE_KIND_UNKNOWN
                                 : start == Start::kAutoBank    ? SND_DEVICE_KIND_SPEAKERS
                                 : start == Start::kAutoHdmi    ? SND_DEVICE_KIND_HDMI
                                                         : SND_DEVICE_KIND_UNKNOWN;
      SND_REQUIRE_EQ(r->sys->SetOutputDevice(Dev(kind)), SND_OK);
      if (start == Start::kNeutralOnHeadphones) {  // frozen neutral first, then headphones arrive
        r->Step();
        SND_REQUIRE_EQ(r->sys->SelectOutputProfile(0u, 0u), SND_OK);
        r->Step();
        SND_REQUIRE_EQ(r->sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES)), SND_OK);
      }
      r->Steps(60);
    }
    const snd_output_profile_state before = a.State();
    const std::uint32_t changes = before.change_count;
    SND_REQUIRE_EQ(a.sys->SelectOutputProfile(0u, 0u), SND_OK);  // freeze in A only
    a.Steps(80);
    b.Steps(80);
    SND_REQUIRE_EQ(a.all.size(), b.all.size());
    SND_CHECK_MSG(std::memcmp(a.all.data(), b.all.data(), a.all.size() * sizeof(float)) == 0,
                  "start %d: the freeze changed the output", static_cast<int>(start));
    snd_output_profile_state after = a.State();
    SND_CHECK_EQ(after.mode, SND_OUTPUT_PROFILE_MANUAL);
    // Source: unchanged, except a freeze in mode OFF (NONE) becomes the neutral manual choice (BUILTIN).
    SND_CHECK_EQ(after.source, start == Start::kOffSpeaker ? SND_OUTPUT_PROFILE_SOURCE_BUILTIN : before.source);
    SND_CHECK_EQ(after.change_count, changes);  // a freeze is never a switch (HANDOFF 07-1 / 07-4)
    SND_CHECK(!Transitioning(after));
    SND_CHECK(after.profile == before.profile && after.snapshot == before.snapshot &&
              after.spatial_effective == before.spatial_effective && after.stage == before.stage &&
              after.latency_policy == before.latency_policy && after.device_kind == before.device_kind);
    // Device changes do not move the kept choice.
    for (std::uint32_t kind : {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_KIND_HDMI}) {
      SND_REQUIRE_EQ(a.sys->SetOutputDevice(Dev(kind)), SND_OK);
      a.Step();
      after = a.State();
      SND_CHECK_MSG(after.profile == before.profile && after.snapshot == before.snapshot &&
                        after.spatial_effective == before.spatial_effective && after.stage == before.stage,
                    "start %d, device %u: profile %u/%u stage %u/%u spatial %u/%u", static_cast<int>(start), kind,
                    after.profile, before.profile, after.stage, before.stage, after.spatial_effective,
                    before.spatial_effective);
      if (start != Start::kAutoHdmi) SND_CHECK_EQ(after.device_kind, kind);  // the kept kind (HDMI) reports HDMI
    }
    // A select by kind replaces it.
    SND_REQUIRE_EQ(a.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
    a.Step();
    SND_CHECK_EQ(a.State().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    SND_CHECK_EQ(a.Inputs().modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, SND_DEVICE_KIND_BUILTIN_SPEAKER,
                                                              cmd::kOutputModeFlagSelect));
    // And a select by id.
    SND_REQUIRE_EQ(a.sys->SelectOutputProfile(0u, 0xD1u), SND_OK);
    a.Step();
    SND_CHECK_EQ(a.State().profile, 0xD1u);
    for (Rig* r : {&a, &b}) {
      r->sys->SetOutputProfileRowsForTesting(nullptr, 0u);
      r->Step();
    }
  }
  // The neutral flag is accepted only with Select and kind = profile = 0 (and not with Freeze).
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.Step();
  const std::uint32_t N = cmd::kOutputModeFlagNeutral, S = cmd::kOutputModeFlagSelect, Z = cmd::kOutputModeFlagFreeze;
  for (const cmd::ApplySnapshot& c : {cmd::ApplySnapshot{0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 0u, N)},
                                      cmd::ApplySnapshot{0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 4u, S | N)},
                                      cmd::ApplySnapshot{7u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 0u, S | N)},
                                      cmd::ApplySnapshot{0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 0u, S | Z | N)}}) {
    const std::size_t warnings = r.CountErrors(SND_ERR_INVALID_ARGUMENT);
    r.Inject(c);
    r.Step();
    r.sys->Update();
    SND_CHECK_EQ(r.CountErrors(SND_ERR_INVALID_ARGUMENT), warnings + 1u);
    SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_AUTO);
  }
  r.Inject(cmd::ApplySnapshot{0u, 0.0f, 0.0f, cmd::OutputModeReserved(1u, 0u, S | N)});
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(r.Inputs().modeWord, cmd::OutputModeReserved(1u, 0u, S | N));
}

// Review item 4: the profile's snapshot ramps in when its bank registers after the switch's own
// transition ended; the state reports TRANSITIONING until that ramp ends (transition_seconds stays the
// last switch's, no event, no change count).
SND_TEST(CoreOutputProfile, LateSnapshotRampIsReported) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  pf::Candidate row = Row(0xE1u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 0.05f);  // F = 2400
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Steps(20);
  snd_output_profile_state s = r.State();
  SND_REQUIRE((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u);
  SND_REQUIRE(s.flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING);
  const std::uint32_t changes = s.change_count;
  const std::size_t events = r.ProfileEvents().size();
  r.fs.AddFile("dc", DcBank().Build(HashId("dc")));
  const snd_bank_handle bank = r.sys->LoadBankAsync("dc");
  std::size_t registered = 0;
  for (int i = 0; i < 64 && registered == 0; ++i) {
    const std::size_t start = r.Frames();
    r.Step();
    if ((r.State().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING) == 0u) registered = start;
  }
  SND_REQUIRE(registered != 0u);
  SND_CHECK_EQ(r.sys->GetBankState(bank), SND_BANK_STATE_LOADED);
  s = r.State();
  SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  SND_CHECK_EQ(s.transition_seconds, 0.05f);
  SND_CHECK_EQ(s.change_count, changes);
  std::size_t cleared = 0;
  for (int i = 0; i < 40 && cleared == 0; ++i) {
    const std::size_t start = r.Frames();
    r.Step();
    if ((r.State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u) cleared = start;
  }
  // Cleared at the first block start at or after the ramp's end (registration block + F).
  SND_CHECK(cleared >= registered + 2400u && cleared < registered + 2400u + kN);
  SND_CHECK_EQ(r.State().change_count, changes);
  SND_CHECK_EQ(r.ProfileEvents().size(), events);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

// Review test 6: bank life cycle. A row's snapshot is in bank A; A unloads during a long transition;
// bank B, whose different snapshot takes the freed slot, gets no profile weight (0 in its first block)
// and the state reports SNAPSHOT_MISSING.
SND_TEST(CoreOutputProfile, UnloadDuringTransitionFreesTheSlot) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  const snd_bank_handle a = r.Load("dc", DcBank().Build(HashId("dc")));
  SND_REQUIRE_EQ(r.sys->GetBankState(a), SND_BANK_STATE_LOADED);
  pf::Candidate row = Row(0xF1u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 2.0f);  // a 2 s transition
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Steps(20);  // about 0.1 s into the ramp
  snd::core::System::Impl& im = *r.sys->impl();
  const std::uint32_t slot = im.snapMap.Find(kQuiet);
  SND_REQUIRE(slot != snd::core::IdMap::kNotFound);
  const float mid = snd::core::RampValue(im.prof.snapWeight[slot], im.clock);
  SND_REQUIRE(mid > 0.0f && mid < 1.0f);
  SND_REQUIRE_EQ(r.sys->UnloadBank(a, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  for (int i = 0; i < 64 && r.sys->GetBankState(a) != SND_BANK_STATE_UNLOADED; ++i) r.Step();
  SND_REQUIRE_EQ(r.sys->GetBankState(a), SND_BANK_STATE_UNLOADED);
  SND_CHECK_EQ(im.snapMap.Find(kQuiet), snd::core::IdMap::kNotFound);
  SND_CHECK(r.State().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING);
  // Bank B: another snapshot (Loud, +12 dB on its own bus) that takes the freed slot.
  TestBank b;
  b.buses.push_back(TBus{HashId("SfxB"), 1u, 0, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 2, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("dcB"), 1, 48000, Constant(48000, 0.25f), 0, 48000});
  TEvent e = SimpleEvent("dcB", 0);
  e.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(e);
  b.snapshots.push_back(TSnapshot{HashId("Loud"), {{0u, 0u, 0u, 12.0f}}});
  r.fs.AddFile("b", b.Build(HashId("bankB")));
  const snd_bank_handle hb = r.sys->LoadBankAsync("b");
  std::uint32_t slotB = snd::core::IdMap::kNotFound;
  for (int i = 0; i < 64 && slotB == snd::core::IdMap::kNotFound; ++i) {
    r.Step();
    slotB = im.snapMap.Find(HashId("Loud"));
  }
  SND_REQUIRE(slotB != snd::core::IdMap::kNotFound);
  SND_CHECK_EQ(slotB, slot);  // the freed slot is reused
  // Its profile weight is 0 in its first block and stays 0.
  SND_CHECK_EQ(snd::core::RampValue(im.prof.snapWeight[slotB], im.clock), 0.0f);
  SND_CHECK_EQ(snd::core::RampValue(im.prof.snapWeight[slotB], im.clock + 100000u), 0.0f);
  SND_CHECK(r.State().flags & SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING);
  SND_CHECK_EQ(r.sys->GetBankState(hb), SND_BANK_STATE_LOADED);
  // And B's audio is not raised by it: the DC voice on SfxB plays at its own level.
  SND_REQUIRE(r.sys->Play(HashId("dcB"), snd_emitter_handle{0}, nullptr).value != 0);
  r.Steps(20);
  const float level = r.At(r.Frames() - 1, 0);
  SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF), SND_OK);
  r.Steps(20);
  SND_CHECK_EQ(r.At(r.Frames() - 1, 0), level);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

// Review test 8: the binaural mode weight crosses over F frames: after the k-th block of the switch
// G = min(1, k N / F), the reverse on a speaker device.
SND_TEST(CoreOutputProfile, BinauralSwitchLength) {
  for (float ms : {250.0f, 100.0f}) {
    snd_config c = Config();
    c.output_profile_transition_ms = ms;
    Rig r(c);
    SND_REQUIRE_EQ(r.created, SND_OK);
    const double F = std::llround(static_cast<double>(ms) * 48.0);
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES)), SND_OK);
    for (std::uint32_t k = 1; double(k - 1) * kN < F + kN; ++k) {
      r.Step();
      const double want = std::min(1.0, double(k) * kN / F);
      const float g = r.sys->GetBinauralInfo().modeWeight;
      SND_CHECK_MSG(std::fabs(g - want) < 1e-5, "%.0f ms, block %u: G %.6f, want %.6f", double(ms), k, double(g), want);
      if (double(k) * kN < F) SND_CHECK(g < 1.0f);
    }
    SND_CHECK_EQ(r.sys->GetBinauralInfo().modeWeight, 1.0f);
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
    for (std::uint32_t k = 1; double(k - 1) * kN < F + kN; ++k) {
      r.Step();
      const double want = std::max(0.0, 1.0 - double(k) * kN / F);
      const float g = r.sys->GetBinauralInfo().modeWeight;
      SND_CHECK_MSG(std::fabs(g - want) < 1e-5, "%.0f ms, back, block %u: G %.6f, want %.6f", double(ms), k, double(g),
                    want);
    }
    SND_CHECK_EQ(r.sys->GetBinauralInfo().modeWeight, 0.0f);
  }
}

// Review test 9: LiveOutputInputs carries the player's offset, not the effective sum.
SND_TEST(CoreOutputProfile, LiveOutputInputsCarriesThePlayerOffset) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  pf::Candidate rows[2] = {Row(0x91u, SND_DEVICE_KIND_HDMI), Row(0x92u, SND_DEVICE_KIND_SPEAKERS)};
  rows[0].fields.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
  rows[0].fields.latencyOffsetSeconds = 0.2f;
  rows[1].fields.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  rows[1].fields.latencyOffsetSeconds = 0.3f;
  rows[1].row = 1;
  r.sys->SetOutputProfileRowsForTesting(rows, 2u);
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.05), SND_OK);
  for (std::uint32_t kind : {SND_DEVICE_KIND_HDMI, SND_DEVICE_KIND_SPEAKERS}) {
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(kind)), SND_OK);
    r.Step();
    const double profileOffset = kind == SND_DEVICE_KIND_HDMI ? double(0.2f) : double(0.3f);
    SND_CHECK_EQ(r.State().latency_offset_seconds, profileOffset + 0.05);
    SND_CHECK_EQ(r.Inputs().playerOffsetSeconds, 0.05);
  }
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

// Review test 11: the 10 s upper clamp also applies to the snapshot's action transition.
SND_TEST(CoreOutputProfile, ActionTransitionIsClampedTo10Seconds) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
  pf::Candidate row = Row(0xA9u, SND_DEVICE_KIND_SPEAKERS, kQuiet);  // no authored time
  r.sys->SetOutputProfileRowsForTesting(&row, 1u);
  SND_REQUIRE_EQ(r.sys->SetSnapshotActionTransition(kQuiet, 60.0f), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().snapshot, kQuiet);
  SND_CHECK_EQ(r.State().transition_seconds, 10.0f);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

// Review test 10: policy and offset are never torn, with the render on its own (audio) thread while
// the owner switches devices, updates and collects beat timings; also run under the thread sanitizer.
SND_TEST(CoreOutputProfile, LatencyPairWithRenderThread) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  r.sys->SetOutputLatency(0.03);
  pf::Candidate rows[2] = {Row(0x81u, SND_DEVICE_KIND_HDMI), Row(0x82u, SND_DEVICE_KIND_SPEAKERS)};
  rows[0].fields.latency = SND_LATENCY_POLICY_OFFSET_ONLY;
  rows[0].fields.latencyOffsetSeconds = 0.2f;
  rows[1].fields.latency = SND_LATENCY_POLICY_DEVICE;
  rows[1].row = 1;
  r.sys->SetOutputProfileRowsForTesting(rows, 2u);
  SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(0.05), SND_OK);
  snd_transport_desc td{};
  td.bpm = 3000.0f;  // a beat every 960 frames
  td.beats_per_bar = 4;
  td.beat_unit = 4;
  td.start_playing = 1;
  const snd_transport_handle tr = r.sys->CreateTransport(&td);
  SND_REQUIRE(tr.value != 0);
  r.Steps(2);
  // In on_beat (inside Update) the transport position carries the front frame's clock, the clock the
  // timing is measured from: L = delay - (beat clock - frame clock) / rate - render ahead.
  struct Ctx {
    snd::core::System* sys;
    snd_transport_handle tr;
    std::vector<double> terms;
  } ctx{r.sys, tr, {}};
  ctx.terms.reserve(1u << 16);
  snd_callbacks cb{};
  cb.user = &ctx;
  cb.on_beat = [](void* u, snd_transport_handle, const snd_musical_time*, const snd_timing* t) {
    Ctx& c = *static_cast<Ctx*>(u);
    snd_position pos{};
    if (c.sys->GetTransportPosition(c.tr, &pos) != SND_OK) return;
    const double ahead = 2.0 * kN / kRate;
    c.terms.push_back(t->audible_delay_seconds -
                      (static_cast<double>(t->clock_sample) - static_cast<double>(pos.clock_sample)) / kRate - ahead);
  };
  SND_REQUIRE_EQ(r.sys->SetCallbacks(&cb), SND_OK);
  std::atomic<bool> stop{false};
  std::vector<float> buf(std::size_t{kN} * 2u);
  std::thread audio([&] {
    while (!stop.load(std::memory_order_relaxed)) {
      r.sys->RenderBlock(buf.data());
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
  });
  for (std::uint32_t k = 0; k < 600; ++k) {
    SND_CHECK_EQ(r.sys->SetOutputDevice(Dev(k % 2 == 0 ? SND_DEVICE_KIND_HDMI : SND_DEVICE_KIND_SPEAKERS)), SND_OK);
    r.sys->Update();
    std::this_thread::sleep_for(std::chrono::microseconds(300));
  }
  stop.store(true);
  audio.join();
  r.sys->Update();
  const double legalDevice = 0.03 + 0.05, legalOffset = static_cast<double>(0.2f) + 0.05;
  std::uint32_t device = 0, offset = 0, bad = 0;
  for (double l : ctx.terms) {
    if (std::fabs(l - legalDevice) < 1e-9) {
      ++device;
    } else if (std::fabs(l - legalOffset) < 1e-9) {
      ++offset;
    } else {
      if (bad < 5u) snd::test::Note("beat latency term %.12f is neither legal value", l);
      ++bad;
    }
  }
  snd::test::Note("render thread: %zu beats, %u DEVICE, %u OFFSET_ONLY", ctx.terms.size(), device, offset);
  SND_CHECK_EQ(bad, 0u);
  SND_CHECK(ctx.terms.size() > 20u);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
}

namespace {

// Sfx -> Master; a looping 200 Hz triangle + 3 kHz square on Sfx (plain float arithmetic, no libm).
TestBank ToneBank() {
  TestBank b = BasicBank();
  std::vector<float> d(48000);
  for (std::size_t i = 0; i < d.size(); ++i) {
    const std::size_t a = i % 240u, q = i % 16u;
    const float tri = a < 120u ? static_cast<float>(a) / 120.0f - 0.5f : 0.5f - static_cast<float>(a - 120u) / 120.0f;
    d[i] = 0.6f * tri + 0.1f * (q < 8u ? 1.0f : -1.0f);
  }
  b.assets.push_back(TAsset{HashId("tone"), 1, 48000, std::move(d), 0, 48000});
  TEvent e = SimpleEvent("tone", 0);
  e.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(e);
  return b;
}

}  // namespace

// HANDOFF 07-1: a freeze while a built-in profile with an active output stage is selected (built-in
// speaker -> COMPACT_SPEAKER, HDMI stereo -> TELEVISION; both report a transport the freeze drops)
// changes no output sample against a twin without the freeze, is not a switch (no TRANSITIONING, no
// count) and posts exactly one event (the state changed: mode MANUAL, transport unknown).
SND_TEST(CoreOutputProfile, FreezeWithAnActiveStageChangesNoSample) {
  struct Start {
    std::uint32_t kind, transport, stage;
  };
  for (const Start st : {Start{SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN, SND_OUTPUT_STAGE_COMPACT_SPEAKER},
                         Start{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_OUTPUT_STAGE_TELEVISION}}) {
    Rig a(Config()), b(Config());  // b gets the freeze
    SND_REQUIRE(a.created == SND_OK && b.created == SND_OK);
    for (Rig* r : {&a, &b}) {
      SND_REQUIRE_EQ(r->sys->GetBankState(r->Load("tone", ToneBank().Build(HashId("tone")))), SND_BANK_STATE_LOADED);
      SND_REQUIRE(r->sys->Play(HashId("tone"), snd_emitter_handle{0}, nullptr).value != 0);
      SND_REQUIRE_EQ(r->sys->SetOutputDevice(Dev(st.kind, st.transport)), SND_OK);
      r->Steps(80);  // the switch's transition (250 ms = 47 blocks) is over
      r->all.clear();
    }
    const snd_output_profile_state before = b.State();
    SND_REQUIRE_EQ(before.stage, st.stage);
    SND_REQUIRE(!Transitioning(before));
    const std::size_t events = b.ProfileEvents().size();
    SND_REQUIRE_EQ(b.sys->SelectOutputProfile(0u, 0u), SND_OK);
    for (std::uint32_t k = 0; k < 60; ++k) {
      a.Step();
      b.Step();
      const snd_output_profile_state s = b.State();
      SND_CHECK_MSG(!Transitioning(s), "kind %u, block %u after the freeze: TRANSITIONING", st.kind, k);
      SND_CHECK_EQ(s.change_count, before.change_count);
    }
    SND_REQUIRE_EQ(a.all.size(), b.all.size());
    std::size_t first = a.all.size();
    for (std::size_t i = 0; i < a.all.size() && first == a.all.size(); ++i) {
      if (std::memcmp(&a.all[i], &b.all[i], sizeof(float)) != 0) first = i;
    }
    SND_CHECK_MSG(first == a.all.size(), "kind %u: the freeze changed sample %zu (%.9g against %.9g)", st.kind, first,
                  first < a.all.size() ? static_cast<double>(b.all[first]) : 0.0,
                  first < a.all.size() ? static_cast<double>(a.all[first]) : 0.0);
    const snd_output_profile_state s = b.State();
    SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
    SND_CHECK_EQ(s.stage, st.stage);
    SND_CHECK_EQ(s.device_kind, st.kind);
    SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_UNKNOWN);
    SND_CHECK_EQ(s.transition_seconds, before.transition_seconds);
    SND_CHECK_EQ(b.ProfileEvents().size(), events + 1u);
  }
}

// HANDOFF 07-4 / F-1: change_count counts switches of the applied profile, TRANSITIONING marks them.
// Nothing done after create; mode OFF and its device reports; a held neutral or manual choice and a
// device change that resolves to the same fields: no count, no TRANSITIONING, the device fields follow.
SND_TEST(CoreOutputProfile, ChangeCountCountsSelectionChangesOnly) {
  const pf::DeviceInput first = Dev(SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN, SND_SPEAKER_LAYOUT_STEREO, 2);
  const pf::DeviceInput reports[] = {Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB),
                                     Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN),
                                     Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6),
                                     Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_MONO, 1),
                                     Dev(SND_DEVICE_KIND_UNKNOWN, SND_DEVICE_TRANSPORT_UNKNOWN, SND_SPEAKER_LAYOUT_UNKNOWN, 0)};
  // Steps until the device fields show d, at most 4 blocks; then 2 more. Every block: no TRANSITIONING
  // and change_count == count.
  auto Follow = [](Rig& r, const pf::DeviceInput& d, std::uint32_t count, bool usedIsActual, const char* what) {
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(d), SND_OK);
    for (std::uint32_t k = 0; k < 6; ++k) {
      r.Step();
      const snd_output_profile_state s = r.State();
      SND_CHECK_MSG(!Transitioning(s) && s.change_count == count, "%s, device %u/%u/%u/%u, block %u: flags 0x%x count %u",
                    what, d.kind, d.transport, d.layout, d.channels, k, s.flags, s.change_count);
      if (usedIsActual) {
        SND_CHECK(s.device_kind == d.kind && s.device_transport == d.transport && s.device_layout == d.layout &&
                  s.device_channels == d.channels);
      }
    }
  };
  // Right after create, in every mode, with the api's first device input (unknown, stereo, 2 channels).
  for (std::uint32_t mode : {SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_MANUAL, SND_OUTPUT_PROFILE_OFF}) {
    Rig r(Config(mode));
    SND_REQUIRE_EQ(r.created, SND_OK);
    r.Steps(2);
    Follow(r, first, 0u, true, mode == SND_OUTPUT_PROFILE_OFF ? "create OFF" : "create");
    if (mode == SND_OUTPUT_PROFILE_OFF) {  // mode OFF (every system created from an older snd_config)
      for (const pf::DeviceInput& d : reports) Follow(r, d, 0u, true, "mode OFF");
      SND_CHECK_EQ(r.State().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
    }
  }
  // Neutral choice held (a freeze on an unknown device), then device changes.
  {
    Rig r(Config());
    SND_REQUIRE_EQ(r.created, SND_OK);
    Follow(r, first, 0u, true, "auto unknown");
    SND_REQUIRE_EQ(r.sys->SelectOutputProfile(0u, 0u), SND_OK);
    r.Step();
    SND_CHECK_EQ(r.Inputs().modeWord, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, 0u,
                                                              cmd::kOutputModeFlagSelect | cmd::kOutputModeFlagNeutral));
    for (const pf::DeviceInput& d : reports) Follow(r, d, 0u, true, "neutral held");
  }
  // Manual kind held (built-in speaker: COMPACT_SPEAKER and PAN whatever the layout), then device changes.
  {
    Rig r(Config());
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0u), SND_OK);
    r.Steps(60);
    const snd_output_profile_state held = r.State();
    SND_CHECK_EQ(held.change_count, 1u);  // neutral -> COMPACT_SPEAKER
    SND_CHECK_EQ(held.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    for (const pf::DeviceInput& d : reports) {
      Follow(r, d, 1u, false, "manual kind held");
      const snd_output_profile_state s = r.State();
      SND_CHECK(s.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER && s.device_layout == d.layout &&
                s.device_channels == d.channels && s.stage == SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    }
  }
}

// HANDOFF 07-4: a device change that changes what is resolved still switches (counted, TRANSITIONING,
// the spatial mode cross-fades over the transition instead of jumping): manual headphones, then the
// device becomes mono, so BINAURAL falls back to PAN.
SND_TEST(CoreOutputProfile, DeviceChangeThatChangesTheResultStillSwitches) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->SelectOutputProfile(SND_DEVICE_KIND_HEADPHONES, 0u), SND_OK);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG)), SND_OK);
  r.Steps(60);
  SND_REQUIRE_EQ(r.State().spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_REQUIRE_EQ(r.sys->GetBinauralInfo().modeWeight, 1.0f);
  const std::uint32_t count = r.State().change_count;
  const std::size_t events = r.ProfileEvents().size();
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG,
                                            SND_SPEAKER_LAYOUT_MONO, 1)), SND_OK);
  r.Step();
  const snd_output_profile_state s = r.State();
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK);
  SND_CHECK(Transitioning(s));
  SND_CHECK_EQ(s.change_count, count + 1u);
  SND_CHECK_EQ(r.ProfileEvents().size(), events + 1u);
  // G leaves 1 by one block's share of the 250 ms transition (12000 frames), not at once.
  const float g = r.sys->GetBinauralInfo().modeWeight;
  SND_CHECK(g < 1.0f && g > 0.9f);
}

// HANDOFF 07-4 (orchestrator, point 3): a replay's start state that resolves to the applied profile
// create already has (neutral: an unknown device, or mode OFF) is no switch; its Snap flag is consumed
// by that selection all the same, so the next real switch (a device change) uses its normal time (the
// config's 250 ms), not the short fade.
SND_TEST(CoreOutputProfile, SnapOfANeutralStartStateIsConsumed) {
  for (std::uint32_t mode : {SND_OUTPUT_PROFILE_AUTO, SND_OUTPUT_PROFILE_OFF}) {
    Rig r(Config(mode));
    SND_REQUIRE_EQ(r.created, SND_OK);
    snd::core::LiveOutputInputs v{};
    v.modeWord = cmd::OutputModeReserved(mode, 0u, 0u);
    v.device = cmd::PackOutputDevice(SND_DEVICE_KIND_UNKNOWN, 0u, SND_SPEAKER_LAYOUT_STEREO, 2u);
    RestoreStartState(r, v);
    r.Step();
    snd_output_profile_state s = r.State();
    SND_CHECK_EQ(s.device_channels, 2u);
    SND_CHECK_EQ(s.change_count, 0u);
    SND_CHECK_EQ(s.transition_seconds, 0.0f);  // no switch happened
    SND_CHECK(!Transitioning(s));
    // The next block: a switch to the built-in speaker's COMPACT_SPEAKER (in OFF: after AUTO).
    if (mode == SND_OUTPUT_PROFILE_OFF) SND_REQUIRE_EQ(r.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO), SND_OK);
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN)), SND_OK);
    r.Step();
    s = r.State();
    SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    SND_CHECK_EQ(s.change_count, 1u);
    SND_CHECK_EQ(s.transition_seconds, 0.25f);  // config 250 ms, not the 5 ms short fade
    SND_CHECK(Transitioning(s));
  }
}

// Final review, livelink-1: a switch re-times every profile-snapshot ramp that has not settled with
// its own frames, so no fade of an earlier, longer switch outlasts the TRANSITIONING of the last one.
// Once TRANSITIONING clears, the DC level on Sfx no longer changes (bit for bit), in both chains:
//   (1) A (snapshot Quiet, 20 ms) -> B (no snapshot, 1000 ms) -> C (no snapshot, authored 0 ms);
//   (2) X (no snapshot) -> B (Quiet, 1000 ms) -> A (the same Quiet, 20 ms).
// The rows match kinds whose built-in is neutral (SPEAKERS, LINE_OUT, EXTERNAL_DAC, CAR_AUDIO), so
// the snapshot layer is the only thing that moves the level. B is left after 2 blocks, so without
// the re-timing its ramp (188 blocks) would still run for about 185 blocks.
SND_TEST(CoreOutputProfile, OlderSnapshotFadesEndWithTheLastSwitch) {
  for (int chain = 0; chain < 2; ++chain) {
    Rig r(Config());
    SND_REQUIRE_EQ(r.created, SND_OK);
    SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
    pf::Candidate rows[4] = {Row(0x71u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 0.02f),
                             Row(0x72u, SND_DEVICE_KIND_LINE_OUT, chain == 0 ? 0u : kQuiet, 1.0f),
                             Row(0x73u, SND_DEVICE_KIND_EXTERNAL_DAC, 0u, 0.0f),
                             Row(0x74u, SND_DEVICE_KIND_CAR_AUDIO, 0u, 0.02f)};
    for (std::uint32_t i = 0; i < 4; ++i) rows[i].row = i;
    r.sys->SetOutputProfileRowsForTesting(rows, 4u);
    SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
    r.Steps(8);
    const float ref = r.At(r.Frames() - 1, 0);  // no device reported: neutral, no snapshot
    SND_REQUIRE(ref > 0.1f);
    // The first profile, settled: A in chain 1, X in chain 2.
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(chain == 0 ? SND_DEVICE_KIND_SPEAKERS : SND_DEVICE_KIND_CAR_AUDIO)), SND_OK);
    r.Step();
    for (std::uint32_t k = 0; k < 400 && Transitioning(r.State()); ++k) r.Step();
    SND_REQUIRE(!Transitioning(r.State()));
    r.Steps(4);
    // B for 2 blocks, then the short last switch (C in chain 1, A in chain 2).
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_LINE_OUT)), SND_OK);
    r.Steps(2);
    SND_REQUIRE_EQ(r.State().profile, 0x72u);
    const std::uint32_t count = r.State().change_count;
    SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(chain == 0 ? SND_DEVICE_KIND_EXTERNAL_DAC : SND_DEVICE_KIND_SPEAKERS)), SND_OK);
    r.Step();
    SND_REQUIRE_EQ(r.State().change_count, count + 1u);
    std::uint32_t waited = 0;
    while (Transitioning(r.State()) && waited < 400) {
      r.Step();
      ++waited;
    }
    SND_REQUIRE(!Transitioning(r.State()));
    // The level of the next block's start is the target evaluated at the end of this block: one more
    // block, then every sample of the following 250 blocks equals it.
    r.Step();
    const std::size_t from = r.Frames();
    r.Steps(250);
    std::size_t changed = 0;
    for (std::size_t f = from; f < r.Frames(); ++f) {
      changed += std::bit_cast<std::uint32_t>(r.At(f, 0)) != std::bit_cast<std::uint32_t>(r.At(from - 1, 0)) ? 1u : 0u;
    }
    SND_CHECK_MSG(changed == 0u, "chain %d: %zu samples of 250 blocks changed after TRANSITIONING cleared (%u blocks after the last switch)",
                  chain + 1, changed, waited + 1u);
    // And the level is the one the last profile asks for: no snapshot (0 dB) in chain 1, Quiet in chain 2.
    SND_CHECK_NEAR(r.At(from, 0) / ref, Gain(chain == 0 ? 0.0 : 1.0), 2e-5);
    r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
    r.Step();
  }
}

// Re-selecting the same, settled snapshot (a switch whose only change is the transition time) changes
// no sample: the slot is at its target and its ramp ends there, so the switch leaves it alone.
SND_TEST(CoreOutputProfile, SettledSnapshotIsLeftAloneBySwitches) {
  Rig r(Config());
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("dc", DcBank().Build(HashId("dc")))), SND_BANK_STATE_LOADED);
  pf::Candidate rows[2] = {Row(0x81u, SND_DEVICE_KIND_SPEAKERS, kQuiet, 0.02f), Row(0x82u, SND_DEVICE_KIND_LINE_OUT, kQuiet, 1.0f)};
  rows[1].row = 1;
  r.sys->SetOutputProfileRowsForTesting(rows, 2u);
  SND_REQUIRE(r.sys->Play(HashId("dc"), snd_emitter_handle{0}, nullptr).value != 0);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Step();
  for (std::uint32_t k = 0; k < 400 && Transitioning(r.State()); ++k) r.Step();
  r.Steps(2);
  const std::size_t from = r.Frames();
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_LINE_OUT)), SND_OK);
  r.Step();
  SND_CHECK_EQ(r.State().profile, 0x82u);
  SND_CHECK(Transitioning(r.State()));  // a switch all the same (another row)
  r.Steps(20);
  std::size_t changed = 0;
  for (std::size_t f = from; f < r.Frames(); ++f) {
    changed += std::bit_cast<std::uint32_t>(r.At(f, 0)) != std::bit_cast<std::uint32_t>(r.At(from - 1, 0)) ? 1u : 0u;
  }
  SND_CHECK_MSG(changed == 0u, "%zu samples changed", changed);
  r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  r.Step();
}

// Final review item 20: the published latency offset of DEVICE_PLUS_OFFSET and OFFSET_ONLY is the sum
// profile + player as computed without FTZ/DAZ, whatever the compiler makes of EffectiveOffset (the
// audio thread runs with FTZ/DAZ on). Expected: the IEEE double sum of the profile's float value and
// the player offset, computed here on the test thread with DAZ off (checked); DEVICE gives the player's
// bits. The cases a DAZ thread would get wrong: a subnormal player with a zero profile (the sum is the
// player), a subnormal float profile (a normal double, the CPU's conversion reads it as 0 under DAZ),
// signed zeros (-0 only when both are -0).
SND_TEST(CoreOutputProfile, LatencyOffsetSumDoesNotDependOnDaz) {
  if (snd::platform::GetCpuFeatures().denormalControl) SND_REQUIRE(!snd::platform::FlushDenormalsEnabled());
  const float fsub = std::numeric_limits<float>::denorm_min();
  const double dsub = std::numeric_limits<double>::denorm_min();
  const float profiles[] = {0.0f, -0.0f, 0.25f, -0.125f, fsub, -fsub, std::numeric_limits<float>::min()};
  const double players[] = {0.0, -0.0, dsub, -dsub, std::numeric_limits<double>::min(), 1e-9, -0.5,
                            0x1.0000000000001p-149};
  for (const std::uint32_t policy : {SND_LATENCY_POLICY_DEVICE, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET,
                                     SND_LATENCY_POLICY_OFFSET_ONLY}) {
    for (const float profile : profiles) {
      Rig r(Config());
      SND_REQUIRE_EQ(r.created, SND_OK);
      pf::Candidate row = Row(0x91u, SND_DEVICE_KIND_SPEAKERS);
      row.fields.latency = policy;
      row.fields.latencyOffsetSeconds = profile;
      r.sys->SetOutputProfileRowsForTesting(&row, 1u);
      SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
      r.Step();
      SND_REQUIRE_EQ(r.State().profile, 0x91u);
      for (const double player : players) {
        SND_REQUIRE_EQ(r.sys->SetOutputLatencyOffset(player), SND_OK);
        r.Step();
        const double expect = policy == SND_LATENCY_POLICY_DEVICE ? player : static_cast<double>(profile) + player;
        const double got = r.State().latency_offset_seconds;
        SND_CHECK_MSG(std::bit_cast<std::uint64_t>(got) == std::bit_cast<std::uint64_t>(expect),
                      "policy %u, profile %08x, player %016llx: offset %016llx, expected %016llx", policy,
                      std::bit_cast<std::uint32_t>(profile), static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(player)),
                      static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(got)),
                      static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(expect)));
      }
      r.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
      r.Step();
    }
  }
}

// Round 2, item 21 (review core-1): a live write that only flips the sign of a zero in the active row's
// stageAmount cell is no switch (change_count, TRANSITIONING and the OutputProfile events stay, item 1),
// and the published stage_amount carries the cell's bits at once (the applied selection is stored).
// Both directions: +0 -> -0 and -0 -> +0. A dev bank with one OPRF row (live link on: the cell layer).
SND_TEST(CoreOutputProfile, SignOnlyStageAmountWriteIsPublished) {
  snd::buildtool::TableBuilder oprf(bf::chunk::OPRF);
  const std::uint32_t row = oprf.AddRow();
  oprf.U32(bf::col::OPRF_id, row, HashId("Zero"));
  oprf.U32(bf::col::OPRF_kindMask, row, 1u << SND_DEVICE_KIND_SPEAKERS);
  oprf.U32(bf::col::OPRF_stagePreset, row, SND_OUTPUT_STAGE_TELEVISION);
  oprf.F32(bf::col::OPRF_stageAmount, row, 0.5f);
  oprf.F32(bf::col::OPRF_transitionMs, row, 20.0f);
  snd::buildtool::BankWriter w;
  w.AddTable(oprf);
  snd::buildtool::BankHeaderInfo info;
  info.bankId = HashId("Zero");
  info.flags = bf::kFileDevBuild;
  snd_config cfg = Config();
  cfg.livelink.enabled = 1;
  Rig r(cfg);
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE_EQ(r.sys->GetBankState(r.Load("Zero.sndb", w.Finish(info))), SND_BANK_STATE_LOADED);
  SND_REQUIRE_EQ(r.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  r.Step();
  SND_REQUIRE_EQ(r.State().profile, HashId("Zero"));
  snd::core::LiveCell cell{};
  SND_REQUIRE_EQ(r.sys->LiveFindCells(HashId("Zero"), bf::chunk::OPRF, 0, &cell, 1), 1u);
  const auto write = [&](std::uint32_t bits) {
    SND_REQUIRE_EQ(r.sys->LiveWriteCell(cell, bf::chunk::OPRF, bf::col::OPRF_stageAmount, bits, nullptr, true), SND_OK);
  };
  const auto settle = [&] {
    for (std::uint32_t k = 0; k < 400 && Transitioning(r.State()); ++k) r.Step();
    SND_REQUIRE(!Transitioning(r.State()));
  };
  for (const std::uint32_t first : {0x00000000u, 0x80000000u}) {
    write(0x3F000000u);  // back to 0.5 (a real switch when it was a zero)
    r.Step();
    settle();
    write(first);  // 0.5 -> a zero: a real switch
    r.Step();
    settle();
    SND_REQUIRE_EQ(std::bit_cast<std::uint32_t>(r.State().stage_amount), first);
    const std::uint32_t other = first ^ 0x80000000u;
    const std::uint32_t count = r.State().change_count;
    const std::size_t events = r.ProfileEvents().size();
    write(other);  // the sign only
    for (std::uint32_t k = 0; k < 4; ++k) {
      r.Step();
      const snd_output_profile_state s = r.State();
      SND_CHECK_MSG(std::bit_cast<std::uint32_t>(s.stage_amount) == other,
                    "%08x -> %08x, block %u: stage_amount bits %08x", first, other, k,
                    std::bit_cast<std::uint32_t>(s.stage_amount));
      SND_CHECK_EQ(s.change_count, count);
      SND_CHECK(!Transitioning(s));
    }
    SND_CHECK_EQ(r.ProfileEvents().size(), events);
  }
}
