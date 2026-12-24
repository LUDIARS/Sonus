// Protocol 1.2 (WP-10, D-235): the constants, the OverrideOutput / QueryOutput / OutputState
// messages end to end with a real core System, the command rules of the ApplySnapshot variants 2..4
// and of LiveOverride{OutputDevice} (checked against core's applier and against what the recorder
// writes), live OPRF cells, version compatibility both ways and a frame fuzz of the new messages.
//
// Expected values come from the protocol (livelink_protocol.hpp, livelink-protocol.md §9), the
// command layout (commands.hpp, D-229) and the selection rules (FINAL §1, built-ins: headphones ->
// binaural, built-in speaker -> COMPACT_SPEAKER, HDMI -> TELEVISION), never from the implementation.
#include <algorithm>
#include <functional>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>
#include <thread>

#include "livelink_v12_common.hpp"
#include "snd/livelink/value_applier.hpp"

using namespace v12;

namespace {

using MT = ll::MessageType;

// --- a core System fed raw ApplySnapshot commands (as a replay delivers them) ---------------------
// Counts the warnings core's applier posts (output_profile.cpp Dropped: Warning, a = INVALID_ARGUMENT).
class RawRig {
 public:
  RawRig() {
    kinds_.kinds[static_cast<int>(snd::SourceKind::Sample)] = &sample_;
    cfg_ = Config();
    snd::core::CoreDesc d;
    d.config = &cfg_;
    d.allocator = &snd::base::DefaultAllocator();
    d.sources = &kinds_;
    d.jobs = &jobs_;
    d.bankFileSystem = &fs_;
    d.rtWorkerRealtimePriority = false;
    d.liveTap.user = this;
    d.liveTap.replay = &Replay;
    d.liveTap.event = &OnEvent;
    created = snd::core::System::Create(d, &sys);
    if (sys != nullptr) out_.resize(std::size_t{sys->BlockFrames()} * sys->OutputChannels());
  }
  ~RawRig() { snd::core::System::Destroy(sys); }
  RawRig(const RawRig&) = delete;
  RawRig& operator=(const RawRig&) = delete;
  // Applies `c` alone in the next block; true if core dropped it with a warning.
  bool Dropped(const cmd::ApplySnapshot& c) {
    const cmd::CommandHeader h{static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot),
                               static_cast<std::uint16_t>(cmd::kWireSize<cmd::ApplySnapshot>), seq_++};
    pending_.assign(cmd::kWireSize<cmd::ApplySnapshot>, 0u);
    std::memcpy(pending_.data(), &h, sizeof(h));
    std::memcpy(pending_.data() + sizeof(h), &c, sizeof(c));
    const std::uint32_t before = warnings_;
    sys->Update();
    sys->RenderBlock(out_.data());
    return warnings_ != before;
  }
  snd::core::System* sys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;

 private:
  static bool Replay(void* u, snd::BlockIndex, snd::core::LiveArenaView* next) noexcept {
    RawRig& r = *static_cast<RawRig*>(u);
    if (r.pending_.empty()) return false;
    r.current_.swap(r.pending_);
    r.pending_.clear();
    next->producer = snd::kInvalidSlot;
    next->normal = r.current_.data();
    next->normalBytes = static_cast<std::uint32_t>(r.current_.size());
    return true;
  }
  static void OnEvent(void* u, const snd::notify::EventRecord& e) noexcept {
    RawRig& r = *static_cast<RawRig*>(u);
    if (e.type == static_cast<std::uint16_t>(snd::notify::EventType::Warning) &&
        e.a == static_cast<std::uint32_t>(SND_ERR_INVALID_ARGUMENT)) {
      ++r.warnings_;
    }
  }
  snd_config cfg_{};
  snd::mock::MemoryFileSystem fs_;
  snd::mock::DeterministicJobSystem jobs_;
  coretest::TestSampleKind sample_;
  snd::source::SourceKindSet kinds_{};
  std::vector<std::uint8_t> pending_, current_;
  std::vector<float> out_;
  std::uint32_t seq_ = 0, warnings_ = 0;
};

bool SnapshotApi(const cmd::ApplySnapshot& c) {
  const ll::CommandRule* rule = ll::RuleOf(static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot));
  return rule != nullptr && rule->api(reinterpret_cast<const std::uint8_t*>(&c), ll::CommandLimits{});
}
bool SnapshotReplayable(const cmd::ApplySnapshot& c) {
  const cmd::CommandHeader h{static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot),
                             static_cast<std::uint16_t>(cmd::kWireSize<cmd::ApplySnapshot>), 0u};
  return ll::CheckCommand(h, reinterpret_cast<const std::uint8_t*>(&c), ll::CommandLimits{});
}
bool OverrideReplayable(const cmd::LiveOverride& c) {
  const cmd::CommandHeader h{static_cast<std::uint16_t>(cmd::CommandType::LiveOverride),
                             static_cast<std::uint16_t>(cmd::kWireSize<cmd::LiveOverride>), 0u};
  return ll::CheckCommand(h, reinterpret_cast<const std::uint8_t*>(&c), ll::CommandLimits{});
}
float FloatBits(std::uint32_t b) {
  float f = 0;
  std::memcpy(&f, &b, 4);
  return f;
}

cmd::ApplySnapshot Variant2(std::uint32_t kind, std::uint32_t transport, std::uint32_t layout, std::uint32_t channels) {
  return cmd::ApplySnapshot{kind, 0.0f, 0.0f, cmd::OutputDeviceReserved(transport, layout, channels)};
}
cmd::ApplySnapshot Variant3(std::uint32_t mode, std::uint32_t kind, std::uint32_t flags, snd::Id profile) {
  return cmd::ApplySnapshot{profile, 0.0f, 0.0f, cmd::OutputModeReserved(mode, kind, flags)};
}

constexpr std::uint32_t kSel = cmd::kOutputModeFlagSelect, kFrz = cmd::kOutputModeFlagFreeze,
                        kSnap = cmd::kOutputModeFlagSnap, kNeu = cmd::kOutputModeFlagNeutral;

}  // namespace

// --- constants (livelink_protocol.hpp; livelink-protocol.md §9) ---------------------------------

SND_TEST(LivelinkV12, Constants) {
  SND_CHECK_EQ(ll::kProtocolMajor, 1u);
  SND_CHECK_EQ(ll::kProtocolMinor, 2u);
  SND_CHECK_EQ(static_cast<unsigned>(MT::OverrideOutput), 0x001Du);
  SND_CHECK_EQ(static_cast<unsigned>(MT::QueryOutput), 0x001Eu);
  SND_CHECK_EQ(static_cast<unsigned>(MT::OutputState), 0x010Du);
  SND_CHECK_EQ(ll::FixedPayloadBytes(MT::OverrideOutput), 24u);
  SND_CHECK_EQ(ll::FixedPayloadBytes(MT::QueryOutput), 0u);
  SND_CHECK_EQ(ll::FixedPayloadBytes(MT::OutputState), 96u);
  for (MT t : {MT::OverrideOutput, MT::QueryOutput, MT::OutputState}) {
    SND_CHECK_EQ(ll::MinorOf(t), 2u);
    SND_CHECK(ll::IsKnown(static_cast<std::uint16_t>(t)));
    SND_CHECK(std::strcmp(ll::MessageTypeName(static_cast<std::uint16_t>(t)), "Unknown") != 0);
  }
  SND_CHECK(!ll::IsKnown(0x001Fu));
  SND_CHECK(!ll::IsKnown(0x010Eu));
  SND_CHECK_EQ(sizeof(ll::OverrideOutput), 24u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, enable), 0u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, deviceKind), 4u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, transport), 8u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, layout), 12u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, channels), 16u);
  SND_CHECK_EQ(offsetof(ll::OverrideOutput, profile), 20u);
  SND_CHECK_EQ(sizeof(snd_output_profile_state), 96u);
  SND_CHECK_EQ(ll::kRecordOutput, 9u);
  SND_CHECK_EQ(sizeof(ll::RecordOutput), 40u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, configMode), 4u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, transitionMs), 16u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, modeWord), 20u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, manualProfile), 24u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, device), 28u);
  SND_CHECK_EQ(offsetof(ll::RecordOutput, playerOffsetSeconds), 32u);
  // The 1.1 kinds keep their values; 9 is the next one.
  SND_CHECK_EQ(ll::kRecordOverride + 1u, ll::kRecordOutput);
  SND_CHECK_EQ(static_cast<unsigned>(cmd::LiveOverrideKind::OutputDevice), 3u);
}

// --- wire check (OverrideOutput: enable 0/1, kind / transport < 32, layout <= 6, channels <= 8) ----

SND_TEST(LivelinkV12, OverrideOutputCheckBounds) {
  struct Case {
    ll::OverrideOutput m;
    bool ok;
  };
  const Case cases[] = {
      {Pretend(4, 2, 2, 2, 0, 0), true},  {Pretend(4, 2, 2, 2, 0, 1), true},  {Pretend(4, 2, 2, 2, 0, 2), false},
      {Pretend(31, 2, 2, 2), true},       {Pretend(32, 2, 2, 2), false},      {Pretend(4, 31, 2, 2), true},
      {Pretend(4, 32, 2, 2), false},      {Pretend(4, 2, 6, 2), true},        {Pretend(4, 2, 7, 2), false},
      {Pretend(4, 2, 2, 8), true},        {Pretend(4, 2, 2, 9), false},       {Pretend(4, 2, 2, 0), true},
      {Pretend(4, 2, 2, 2, 0xFFFFFFFFu), true},  // any profile id
      {Pretend(0, 0, 0, 0, 0, 0), true},
  };
  for (const Case& c : cases) {
    SND_CHECK_MSG((ll::CheckOverrideOutput(c.m) == SND_OK) == c.ok, "enable %u kind %u transport %u layout %u channels %u",
                  c.m.enable, c.m.deviceKind, c.m.transport, c.m.layout, c.m.channels);
    if (!c.ok) SND_CHECK_EQ(ll::CheckOverrideOutput(c.m), SND_ERR_INVALID_ARGUMENT);
  }
}

// --- the ApplySnapshot rule: table (accept at the bound, refuse above) -----------------------------

SND_TEST(LivelinkV12, SnapshotRuleTable) {
  struct Case {
    const char* what;
    cmd::ApplySnapshot c;
    bool ok;
  };
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const Case cases[] = {
      // reserved 0 / 1: the 1.2 rule (finite weight; time is the shape rule)
      {"apply", cmd::ApplySnapshot{7u, 0.5f, 0.1f, 0u}, true},
      {"action transition", cmd::ApplySnapshot{7u, 1.0f, 0.0f, 1u}, true},
      {"apply NaN weight", cmd::ApplySnapshot{7u, nan, 0.0f, 0u}, false},
      {"variant 0 with other bits", cmd::ApplySnapshot{7u, 1.0f, 0.0f, 0x100u}, false},
      {"variant 1 with other bits", cmd::ApplySnapshot{7u, 1.0f, 0.0f, 0x101u}, false},
      // variant 2
      {"v2 at the bounds", Variant2(31, 31, 6, 255), true},
      {"v2 zero device", Variant2(0, 0, 0, 0), true},
      {"v2 kind 32", Variant2(32, 0, 0, 0), false},
      {"v2 transport 32", Variant2(4, 32, 0, 0), false},
      {"v2 layout 7", Variant2(4, 0, 7, 0), false},
      {"v2 channels 9 (core takes any byte)", Variant2(4, 2, 2, 9), true},
      {"v2 weight", cmd::ApplySnapshot{4u, 1.0f, 0.0f, cmd::OutputDeviceReserved(2, 2, 2)}, false},
      {"v2 -0 weight", cmd::ApplySnapshot{4u, -0.0f, 0.0f, cmd::OutputDeviceReserved(2, 2, 2)}, false},
      {"v2 time", cmd::ApplySnapshot{4u, 0.0f, 0.5f, cmd::OutputDeviceReserved(2, 2, 2)}, false},
      // variant 3
      {"v3 mode only", Variant3(0, 0, 0, 0), true},
      {"v3 mode OFF", Variant3(2, 0, 0, 0), true},
      {"v3 mode 3", Variant3(3, 0, 0, 0), false},
      {"v3 select kind 31", Variant3(1, 31, kSel, 0), true},
      {"v3 select kind 32", Variant3(1, 32, kSel, 0), false},
      {"v3 select profile", Variant3(1, 0, kSel, 7), true},
      {"v3 select kind + profile", Variant3(1, 4, kSel, 7), true},
      {"v3 select nothing", Variant3(1, 0, kSel, 0), true},  // what SelectOutputProfile(0, 0) would be without Freeze
      {"v3 freeze", Variant3(1, 0, kSel | kFrz, 0), true},
      {"v3 freeze with kind", Variant3(1, 4, kSel | kFrz, 0), false},
      {"v3 freeze with profile", Variant3(1, 0, kSel | kFrz, 7), false},
      {"v3 freeze without select", Variant3(1, 0, kFrz, 0), false},
      {"v3 neutral", Variant3(1, 0, kSel | kNeu, 0), true},
      {"v3 neutral snap", Variant3(1, 0, kSel | kNeu | kSnap, 0), true},
      {"v3 neutral with kind", Variant3(1, 4, kSel | kNeu, 0), false},
      {"v3 neutral without select", Variant3(1, 0, kNeu, 0), false},
      {"v3 freeze + neutral", Variant3(1, 0, kSel | kFrz | kNeu, 0), false},
      {"v3 snap alone", Variant3(0, 0, kSnap, 0), true},
      {"v3 select snap", Variant3(1, 4, kSel | kSnap, 0), true},
      {"v3 kind without select", Variant3(1, 4, 0, 0), false},
      {"v3 profile without select", Variant3(1, 0, 0, 7), false},
      {"v3 flags 15", Variant3(1, 0, 15, 0), false},  // freeze + neutral
      {"v3 flags 16", Variant3(1, 0, 16, 0), false},
      {"v3 weight", cmd::ApplySnapshot{0u, 1.0f, 0.0f, cmd::OutputModeReserved(0, 0, 0)}, false},
      {"v3 time", cmd::ApplySnapshot{0u, 0.0f, 1.0f, cmd::OutputModeReserved(0, 0, 0)}, false},
      // variant 4
      {"v4 0.1", cmd::LatencyOffsetCommand(0.1), true},
      {"v4 -1", cmd::LatencyOffsetCommand(-1.0), true},
      {"v4 1", cmd::LatencyOffsetCommand(1.0), true},
      {"v4 -0", cmd::LatencyOffsetCommand(-0.0), true},
      {"v4 smallest denormal", cmd::LatencyOffsetCommand(std::numeric_limits<double>::denorm_min()), true},
      {"v4 1.0000001", cmd::LatencyOffsetCommand(1.0000001), false},
      {"v4 -1.0000001", cmd::LatencyOffsetCommand(-1.0000001), false},
      {"v4 next above 1", cmd::LatencyOffsetCommand(std::nextafter(1.0, 2.0)), false},
      {"v4 NaN", cmd::LatencyOffsetCommand(std::numeric_limits<double>::quiet_NaN()), false},
      {"v4 inf", cmd::LatencyOffsetCommand(std::numeric_limits<double>::infinity()), false},
      // unknown variants
      {"variant 5", cmd::ApplySnapshot{0u, 0.0f, 0.0f, 5u}, false},
      {"variant 9", cmd::ApplySnapshot{0u, 0.0f, 0.0f, 9u}, false},
      {"variant 255", cmd::ApplySnapshot{0u, 0.0f, 0.0f, 255u}, false},
  };
  for (const Case& k : cases) {
    SND_CHECK_MSG(SnapshotApi(k.c) == k.ok, "api rule: %s", k.what);
    SND_CHECK_MSG(SnapshotReplayable(k.c) == k.ok, "replay check: %s", k.what);
  }
  {  // reserved 0: a negative time passes the api rule (the api clamps it) and fails the shape rule
    const cmd::ApplySnapshot c{7u, 1.0f, -1.0f, 0u};
    SND_CHECK(SnapshotApi(c));
    SND_CHECK(!SnapshotReplayable(c));
  }
  {  // a variant-4 time word refused
    cmd::ApplySnapshot c = cmd::LatencyOffsetCommand(0.1);
    c.timeSeconds = 0.5f;
    SND_CHECK(!SnapshotApi(c));
    c = cmd::LatencyOffsetCommand(0.1);
    c.reserved |= 0x100u;
    SND_CHECK(!SnapshotApi(c));
  }
}

// Variant 4 carries a double in two words: a negative offset's weight word is a negative float, and
// the rules only test (the payload is the same after the check).
SND_TEST(LivelinkV12, LatencyOffsetSurvivesTheRules) {
  for (double x : {0.1, -1.0, 1.0, -0.25, 0.0, -0.0, 1e-300, -0.999999999999}) {
    const cmd::ApplySnapshot c = cmd::LatencyOffsetCommand(x);
    cmd::ApplySnapshot copy = c;
    const cmd::CommandHeader h{static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot),
                               static_cast<std::uint16_t>(cmd::kWireSize<cmd::ApplySnapshot>), 0u};
    SND_CHECK(ll::CheckCommand(h, reinterpret_cast<const std::uint8_t*>(&copy), ll::CommandLimits{}));
    SND_CHECK(std::memcmp(&c, &copy, sizeof(c)) == 0);
    const double back = cmd::LatencyOffsetOf(copy);
    SND_CHECK(std::memcmp(&back, &x, sizeof(x)) == 0);
    if (x < 0.0) SND_CHECK(std::signbit(c.weight));
  }
}

// The rule and core's applier (output_profile.cpp) agree on every variant-2 / 3 / 4 command of a
// grid around every bound: the rule accepts exactly what core applies without a warning. Unknown
// variants and reserved 0 / 1 with extra bits are dropped by core without a warning and refused by
// the rule (no 1.3 system records them).
SND_TEST(LivelinkV12, SnapshotRuleAgreesWithCoreApplier) {
  RawRig rig;
  SND_REQUIRE_EQ(rig.created, SND_OK);
  std::uint32_t checked = 0, accepted = 0;
  auto agree = [&](const cmd::ApplySnapshot& c) {
    const bool ok = SnapshotApi(c);
    const bool dropped = rig.Dropped(c);
    SND_CHECK_MSG(ok == !dropped, "rule %d core dropped %d: snapshot 0x%08x weight 0x%08x time 0x%08x reserved 0x%08x",
                  ok ? 1 : 0, dropped ? 1 : 0, c.snapshot, Bits(c.weight), Bits(c.timeSeconds), c.reserved);
    ++checked;
    accepted += ok ? 1u : 0u;
  };
  const float zeros[] = {0.0f, -0.0f, 1.0f};
  for (std::uint32_t kind : {0u, 4u, 31u, 32u, 0x100u})
    for (std::uint32_t transport : {0u, 31u, 32u, 255u})
      for (std::uint32_t layout : {0u, 6u, 7u, 255u})
        for (std::uint32_t channels : {0u, 8u, 9u, 255u})
          for (float w : zeros)
            for (float t : zeros) {
              cmd::ApplySnapshot c = Variant2(kind, transport, layout, channels);
              c.weight = w;
              c.timeSeconds = t;
              agree(c);
            }
  for (std::uint32_t mode : {0u, 1u, 2u, 3u})
    for (std::uint32_t kind : {0u, 1u, 31u, 32u})
      for (std::uint32_t flags = 0; flags < 20u; ++flags)
        for (snd::Id profile : {snd::Id{0}, snd::Id{7}})
          for (float w : {0.0f, -0.0f})
            for (float t : {0.0f, 0.5f}) {
              cmd::ApplySnapshot c = Variant3(mode, kind, flags, profile);
              c.weight = w;
              c.timeSeconds = t;
              agree(c);
            }
  for (std::uint32_t flags : {0x20u, 0x80u, 0xFFu}) agree(Variant3(1, 0, flags, 0));
  const double inf = std::numeric_limits<double>::infinity();
  for (double x : {0.0, -0.0, 0.1, -0.1, 1.0, -1.0, 1.0000001, -1.0000001, std::nextafter(1.0, 2.0), inf, -inf,
                   std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::denorm_min(), 1e300}) {
    for (std::uint32_t high : {0u, 0x100u, 0x80000000u})
      for (float t : {0.0f, -0.0f, 1.0f}) {
        cmd::ApplySnapshot c = cmd::LatencyOffsetCommand(x);
        c.reserved |= high;
        c.timeSeconds = t;
        agree(c);
      }
  }
  std::mt19937 gen(1234u);
  auto R = [&gen] { return static_cast<std::uint32_t>(gen()); };  // arbitrary words for variant 4 (any double bit pattern)
  for (int i = 0; i < 400; ++i) {
    cmd::ApplySnapshot c{R(), FloatBits(R()), 0.0f, cmd::kSnapshotVariantLatencyOffset};
    agree(c);
  }
  SND_CHECK_MSG(accepted > 100u && accepted + 100u < checked, "accepted %u of %u", accepted, checked);
  // Unknown variants / extra bits on 0 and 1: no warning from core, refused by the rule.
  for (std::uint32_t reserved : {5u, 9u, 0x80u, 0xFFu, 0x100u, 0x101u, 0x205u}) {
    const cmd::ApplySnapshot c{0u, 0.0f, 0.0f, reserved};
    SND_CHECK_MSG(!SnapshotApi(c), "reserved 0x%x accepted", reserved);
    SND_CHECK(!rig.Dropped(c));
  }
}

// Everything the public profile functions record passes the replay check: the commands of a real
// recording, over the whole input range of each function.
SND_TEST(LivelinkV12, EveryRecordedVariantPassesTheReplayCheck) {
  snd_config cfg = Config();
  cfg.livelink.record_commands = 1;
  cfg.commands.arena_bytes = 64u << 10;
  std::vector<std::uint8_t> bytes;
  std::uint32_t calls = 0;
  {
    Fixture f(Hooks::Live, cfg);
    ll::ServerDesc sd;
    sd.recordUser = &bytes;
    sd.recordSink = [](void* u, const std::uint8_t* p, std::size_t n) noexcept {
      auto* v = static_cast<std::vector<std::uint8_t>*>(u);
      v->insert(v->end(), p, p + n);
    };
    SND_REQUIRE_EQ(f.StartServer(sd), SND_OK);
    SND_REQUIRE(f.StepUntil([&] { return f.rt->Recording(); }));
    for (std::uint32_t kind = 0; kind < 32u; ++kind) {
      for (std::uint32_t transport : {0u, 1u, 13u, 31u})
        for (std::uint32_t layout = 0; layout <= SND_SPEAKER_LAYOUT_OTHER; ++layout)
          for (std::uint32_t channels : {0u, 1u, 2u, 8u, 9u, 255u, 1000u}) {
            SND_CHECK_EQ(f.sys->SetOutputDevice(Dev(kind, transport, layout, channels)), SND_OK);
            ++calls;
          }
      f.Step();
    }
    for (std::uint32_t mode = 0; mode <= SND_OUTPUT_PROFILE_OFF; ++mode) {
      SND_CHECK_EQ(f.sys->SetOutputProfileMode(mode), SND_OK);
      ++calls;
    }
    for (std::uint32_t kind = 0; kind < 32u; ++kind)
      for (snd::Id profile : {snd::Id{0}, snd::Id{7}, kHpRow, snd::Id{0xFFFFFFFFu}}) {
        SND_CHECK_EQ(f.sys->SelectOutputProfile(kind, profile), SND_OK);
        ++calls;
      }
    f.Step();
    for (double x : {-1.0, -0.5, -0.0, 0.0, 1e-300, 0.1, 0.999, 1.0}) {
      SND_CHECK_EQ(f.sys->SetOutputLatencyOffset(x), SND_OK);
      ++calls;
    }
    f.Steps(4);
    f.StopServer();
  }
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  std::uint32_t variants = 0, refused = 0;
  while (rr.Next(&it)) {
    if (it.kind != ll::RecordKind::Arena) continue;
    cmd::ForEachCommand(it.normal, it.normal + it.sections.normalBytes, [&](const cmd::CommandHeader& h, const std::uint8_t* p) {
      if (h.type != static_cast<std::uint16_t>(cmd::CommandType::ApplySnapshot)) return;
      ++variants;
      if (!ll::CheckCommand(h, p, ll::CommandLimits{})) ++refused;
    });
  }
  SND_CHECK(rr.Error() == ll::RecordError::None);
  SND_CHECK_EQ(variants, calls);
  SND_CHECK_EQ(refused, 0u);
}

// LiveOverride{OutputDevice}: the packed device in range (the OverrideOutput bounds), no target;
// the shape rule takes kinds up to OutputDevice.
SND_TEST(LivelinkV12, LiveOverrideRule) {
  auto make = [](std::uint32_t kind, std::uint32_t value) {
    cmd::LiveOverride o{};
    o.kind = kind;
    o.id = 5u;
    o.value = value;
    o.enable = 1u;
    return o;
  };
  const std::uint32_t dk = static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice);
  SND_CHECK(OverrideReplayable(make(dk, cmd::PackOutputDevice(31, 31, 6, 8))));
  SND_CHECK(OverrideReplayable(make(dk, cmd::PackOutputDevice(0, 0, 0, 0))));
  SND_CHECK(!OverrideReplayable(make(dk, cmd::PackOutputDevice(32, 0, 0, 0))));
  SND_CHECK(!OverrideReplayable(make(dk, cmd::PackOutputDevice(4, 32, 0, 0))));
  SND_CHECK(!OverrideReplayable(make(dk, cmd::PackOutputDevice(4, 2, 7, 0))));
  SND_CHECK(!OverrideReplayable(make(dk, cmd::PackOutputDevice(4, 2, 2, 9))));
  cmd::LiveOverride targeted = make(dk, cmd::PackOutputDevice(4, 2, 2, 2));
  targeted.target = snd::HandleRef{1u, 1u};
  SND_CHECK(!OverrideReplayable(targeted));
  cmd::LiveOverride off = make(dk, cmd::PackOutputDevice(4, 2, 2, 2));
  off.enable = 0u;
  SND_CHECK(OverrideReplayable(off));
  off.enable = 2u;
  SND_CHECK(!OverrideReplayable(off));
  SND_CHECK(!OverrideReplayable(make(dk + 1u, 0u)));  // kind 4: unknown
  // The 1.1 kinds keep their rules.
  float v = 0.5f;
  std::uint32_t bits = 0;
  std::memcpy(&bits, &v, 4);
  SND_CHECK(OverrideReplayable(make(0u, bits)));
  SND_CHECK(OverrideReplayable(make(2u, 0x12345678u)));
}

// --- end to end: OverrideOutput / QueryOutput --------------------------------------------------

SND_TEST(LivelinkV12Live, PretendHeadphonesAndQuery) {
  Game g(Config(), false);
  SND_REQUIRE(g.Settled());
  const snd_output_profile_state before = g.State();
  SND_CHECK_EQ(before.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(before.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, 0u);
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                                      SND_SPEAKER_LAYOUT_STEREO, 2, 0))),
               SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
  snd_output_profile_state q{};
  SND_REQUIRE(g.Query(&q));
  const snd_output_profile_state now = g.State();
  SND_CHECK(SameState(q, now));  // byte for byte the state of the last rendered block
  SND_CHECK_EQ(q.struct_size, 96u);
  SND_CHECK_EQ(q.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(q.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(q.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(q.device_transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(q.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(q.device_channels, 2u);
  SND_CHECK_EQ(q.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(q.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK(q.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE);
  SND_CHECK(g.client->Sequences().outputStates >= 1u);
  // enable = 0 restores the game's own state (no device known).
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(0, 0, 0, 0, 0, 0))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return (s.flags & (SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) == 0u;
  }));
  SND_REQUIRE(g.Query(&q));
  SND_CHECK_EQ(q.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(q.spatial_effective, SND_SPATIAL_MODE_PAN);
  // ClearOverrides removes it as well.
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
  SND_CHECK_EQ(g.Ack(g.client->ClearOverrides(true)), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return (s.flags & (SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) == 0u;
  }));
  SND_CHECK_EQ(g.State().device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK_EQ(g.f.server->Stats().protocolErrors, 0u);
}

// While the override is active the selection is AUTO for the pretended device, also with the game's
// mode OFF and with a manual choice; the game's own mode is still reported.
SND_TEST(LivelinkV12Live, OverrideAppliesWhateverTheGameMode) {
  for (std::uint32_t mode : {SND_OUTPUT_PROFILE_OFF, SND_OUTPUT_PROFILE_MANUAL}) {
    snd_config cfg = Config();
    cfg.output_profile_mode = mode;
    Game g(cfg, false);
    if (mode == SND_OUTPUT_PROFILE_MANUAL) {
      SND_REQUIRE_EQ(g.f.sys->SelectOutputProfile(SND_DEVICE_KIND_HDMI, 0), SND_OK);
    }
    SND_REQUIRE(g.Settled());
    SND_CHECK_EQ(g.State().spatial_effective, SND_SPATIAL_MODE_PAN);
    SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES))), SND_OK);
    SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
      return (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
    }));
    snd_output_profile_state q{};
    SND_REQUIRE(g.Query(&q));
    SND_CHECK_EQ(q.mode, mode);
    SND_CHECK_EQ(q.device_kind, SND_DEVICE_KIND_HEADPHONES);
    SND_CHECK_EQ(q.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
    SND_CHECK_EQ(q.stage, SND_OUTPUT_STAGE_OFF);
    SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(0, 0, 0, 0, 0, 0))), SND_OK);
    SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
      return (s.flags & (SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) == 0u;
    }));
    const snd_output_profile_state back = g.State();
    SND_CHECK_EQ(back.spatial_effective, SND_SPATIAL_MODE_PAN);
    if (mode == SND_OUTPUT_PROFILE_MANUAL) {
      SND_CHECK_EQ(back.device_kind, SND_DEVICE_KIND_HDMI);  // the manual kind again
      SND_CHECK_EQ(back.stage, SND_OUTPUT_STAGE_TELEVISION);
    } else {
      SND_CHECK_EQ(back.source, SND_OUTPUT_PROFILE_SOURCE_NONE);
    }
  }
}

// A forced profile id selects that bank row, whatever the pretended device matches; an unknown id
// reports MANUAL_NOT_FOUND and falls back to the device's selection.
SND_TEST(LivelinkV12Live, ForcedProfileSelectsTheBankRow) {
  Game g(Config(), true);
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN,
                                                      SND_SPEAKER_LAYOUT_STEREO, 2, kTvRow))),
               SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return s.profile == kTvRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
  snd_output_profile_state q{};
  SND_REQUIRE(g.Query(&q));
  SND_CHECK_EQ(q.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(q.profile, kTvRow);
  SND_CHECK_EQ(q.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  SND_CHECK_EQ(q.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(q.stage_amount, 1.0f);
  // Pretending headphones with no id: the row matching headphones.
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return s.profile == kHpRow; }));
  SND_CHECK_EQ(g.State().stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  // An id no bank has.
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI,
                                                      SND_SPEAKER_LAYOUT_STEREO, 2, HashId("Nowhere")))),
               SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return (s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u; }));
  SND_CHECK_EQ(g.State().profile, kTvRow);  // the HDMI row
}

// One device override at a time (the last wins); enable = 0 removes it whatever profile id the
// enabling message carried, in core and in the live runtime's start state (no Override record).
SND_TEST(LivelinkV12Live, DisableRemovesWhateverProfileIdWasGiven) {
  Game g(Config(), true);
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2, kTvRow))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return s.profile == kTvRow; }));
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HDMI, 6, 2, 2, kHpRow))), SND_OK);  // last wins
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return s.profile == kHpRow; }));
  SND_CHECK_EQ(g.State().device_kind, SND_DEVICE_KIND_HDMI);
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(0, 0, 0, 0, 0, 0))), SND_OK);  // profile 0
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
  SND_CHECK_EQ(g.State().source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  // The start state of a recording now has no Override record.
  SND_CHECK_EQ(g.Ack(g.client->StartRecording(true)), SND_OK);
  SND_REQUIRE(g.f.StepUntil([&] { return g.f.rt->Recording(); }));
  g.f.Steps(4);
  SND_CHECK_EQ(g.Ack(g.client->StopRecording(true)), SND_OK);
  SND_REQUIRE(g.f.StepUntil([&] { return !g.f.rt->Recording(); }));
  std::uint64_t last = 0;
  g.f.StepUntil([&] {
    const std::uint64_t n = g.client->RecordingBytes();
    const bool stable = n == last && n != 0u && g.f.server->Stats().recordBytes == n;
    last = n;
    return stable;
  });
  std::vector<std::uint8_t> bytes(g.client->RecordingBytes());
  g.client->CopyRecording(bytes.data(), bytes.size());
  ll::RecordReader rr(bytes.data(), bytes.size());
  ll::RecordItem it;
  std::uint32_t overrides = 0, outputs = 0;
  while (rr.Next(&it)) {
    overrides += ll::IsKind(it, ll::kRecordOverride) ? 1u : 0u;
    outputs += ll::IsKind(it, ll::kRecordOutput) ? 1u : 0u;
  }
  SND_CHECK(rr.Error() == ll::RecordError::None);
  SND_CHECK_EQ(overrides, 0u);
  SND_CHECK_EQ(outputs, 1u);
}

// The game's own device input (variant 2, as the api's device report records it) keeps arriving
// during an override: it is kept underneath and is what shows once the override is removed.
SND_TEST(LivelinkV12Live, GameDeviceChangesShowAfterTheOverride) {
  Game g(Config(), false);
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return s.device_kind == SND_DEVICE_KIND_SPEAKERS; }));
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return s.device_kind == SND_DEVICE_KIND_HEADPHONES; }));
  SND_REQUIRE(g.Settled());
  const std::uint32_t changes = g.State().change_count;
  // The game reports two more devices while the override is on.
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  g.f.Steps(8);
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN,
                                              SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  g.f.Steps(8);
  const snd_output_profile_state during = g.State();
  SND_CHECK_EQ(during.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(during.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(during.change_count, changes);
  SND_CHECK(during.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE);
  SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(0, 0, 0, 0, 0, 0))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return (s.flags & (SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE | SND_OUTPUT_PROFILE_FLAG_TRANSITIONING)) == 0u;
  }));
  const snd_output_profile_state after = g.State();
  SND_CHECK_EQ(after.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);  // the game's latest report
  SND_CHECK_EQ(after.device_transport, SND_DEVICE_TRANSPORT_BUILTIN);
  SND_CHECK_EQ(after.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(after.spatial_effective, SND_SPATIAL_MODE_PAN);
}

// Invalid OverrideOutput (bounds, short payload) -> error, no state change; the direction and the
// payload rules of the frame layer (a game -> tool type from the tool, a longer payload).
SND_TEST(LivelinkV12Live, InvalidFramesChangeNothing) {
  Fixture f;
  f.Load(ProfileBank(false));
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  RawPeer p;
  SND_REQUIRE(f.StepUntil([&] { return p.Connect(f.link.connector(), 10); }));
  ll::Hello h{};
  h.protocolMajor = 1;
  h.protocolMinor = 2;
  h.role = static_cast<std::uint32_t>(ll::Role::Tool);
  h.projectBuildHash = kProjectHash;
  SND_REQUIRE(p.Send(MT::Hello, &h, sizeof(h)));
  const RawPeer::Frame* r = nullptr;
  SND_REQUIRE(f.StepUntil([&] { return (r = p.WaitFor(MT::HelloReply, 5)) != nullptr; }));
  SND_CHECK_EQ(ll::ReadFixed<ll::HelloReply>(r->payload.data(), static_cast<std::uint32_t>(r->payload.size())).protocolMinor, 2u);
  f.Steps(4);
  const snd_output_profile_state before = StateOf(*f.sys);
  auto answer = [&](std::uint32_t seq) -> std::int32_t {
    const RawPeer::Frame* a = nullptr;
    if (!f.StepUntil([&] {
          p.Pump(1);
          for (std::size_t i = 0; i < p.frames.size(); ++i) {
            if (p.frames[i].header.type == static_cast<std::uint16_t>(MT::Ack) && p.frames[i].header.seq == seq) {
              a = &p.frames[i];
              return true;
            }
          }
          return false;
        })) {
      return 99;
    }
    return ll::ReadFixed<ll::Ack>(a->payload.data(), static_cast<std::uint32_t>(a->payload.size())).result;
  };
  std::uint32_t seq = 10;
  const ll::OverrideOutput bad[] = {Pretend(4, 2, 2, 2, 0, 2), Pretend(32), Pretend(4, 32), Pretend(4, 2, 7),
                                    Pretend(4, 2, 2, 9)};
  for (const ll::OverrideOutput& m : bad) {
    SND_REQUIRE(p.Send(MT::OverrideOutput, &m, sizeof(m), ll::kFrameWantsAck, ++seq));
    SND_CHECK_EQ(answer(seq), SND_ERR_INVALID_ARGUMENT);
  }
  {  // a short payload would read as a zero-filled removal: refused
    const ll::OverrideOutput m = Pretend(4);
    SND_REQUIRE(p.Send(MT::OverrideOutput, &m, 20u, ll::kFrameWantsAck, ++seq));
    SND_CHECK_EQ(answer(seq), SND_ERR_INVALID_ARGUMENT);
    SND_REQUIRE(p.Send(MT::OverrideOutput, nullptr, 0u, ll::kFrameWantsAck, ++seq));
    SND_CHECK_EQ(answer(seq), SND_ERR_INVALID_ARGUMENT);
  }
  f.Steps(8);
  SND_CHECK(SameState(StateOf(*f.sys), before));
  // OutputState is a game -> tool message: an error, the connection stays.
  const snd_output_profile_state junk{};
  SND_REQUIRE(p.Send(MT::OutputState, &junk, sizeof(junk), ll::kFrameWantsAck, ++seq));
  SND_REQUIRE(f.StepUntil([&] { return p.WaitFor(MT::Error, 5) != nullptr; }));
  // QueryOutput with a payload: the extra bytes are ignored (frame rule); answered.
  const std::uint8_t extra[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  SND_REQUIRE(p.Send(MT::QueryOutput, extra, sizeof(extra), ll::kFrameWantsAck, ++seq));
  const std::uint32_t querySeq = seq;
  const RawPeer::Frame* st = nullptr;
  SND_REQUIRE(f.StepUntil([&] { return (st = p.WaitFor(MT::OutputState, 5)) != nullptr; }));
  SND_CHECK_EQ(st->header.seq, querySeq);
  SND_CHECK_EQ(st->payload.size(), 96u);
  SND_CHECK_EQ(answer(querySeq), SND_OK);
  // A longer OverrideOutput (a later minor's tail) is accepted; the known part applies.
  std::uint8_t longer[32] = {};
  const ll::OverrideOutput m = Pretend(SND_DEVICE_KIND_HEADPHONES);
  std::memcpy(longer, &m, sizeof(m));
  SND_REQUIRE(p.Send(MT::OverrideOutput, longer, sizeof(longer), ll::kFrameWantsAck, ++seq));
  SND_CHECK_EQ(answer(seq), SND_OK);
  SND_CHECK(f.StepUntil([&] { return StateOf(*f.sys).device_kind == SND_DEVICE_KIND_HEADPHONES; }));
  SND_CHECK(f.server->Connected());
}

// revertOnDisconnect removes the device override with the session's other overrides; without it
// the override stays (11.2).
SND_TEST(LivelinkV12Live, DisconnectKeepsOrRevertsTheOverride) {
  for (bool revert : {false, true}) {
    ll::ServerDesc sd;
    sd.revertOnDisconnect = revert;
    Game g(Config(), false, sd);
    SND_CHECK_EQ(g.Ack(g.client->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES))), SND_OK);
    SND_REQUIRE(g.Until([](const snd_output_profile_state& s) { return (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u; }));
    g.client->Stop();
    SND_REQUIRE(g.f.StepUntil([&] { return !g.f.server->Connected(); }));
    g.f.Steps(16);
    const bool on = (g.State().flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u;
    if (revert) {
      SND_CHECK(g.Until([](const snd_output_profile_state& s) { return (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u; }));
    } else {
      SND_CHECK(on);
    }
  }
}

// --- version compatibility ------------------------------------------------------------------------

// A 1.2 client against a game that announced minor 1: the 1.2 requests are refused locally and
// nothing is sent.
SND_TEST(LivelinkV12Compat, NewToolAgainstAnOlderGameSendsNothingNew) {
  for (std::uint16_t peer : {std::uint16_t{0}, std::uint16_t{1}}) {
    ll::MemoryLink link;
    SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 20));
    ll::ClientDesc cd = MemoryClient(link);
    ll::Client* c = nullptr;
    SND_REQUIRE_EQ(ll::Client::Create(cd, &c), SND_OK);
    SND_REQUIRE_EQ(c->Start(), SND_OK);
    RawGame game;
    ClientGuard guard{c};  // item 47: destroyed on every way out
    SND_REQUIRE(game.Accept(link.acceptor()));
    const RawGame::Frame* hello = game.WaitFor(MT::Hello);
    SND_REQUIRE(hello != nullptr);
    SND_CHECK_EQ(ll::ReadFixed<ll::Hello>(hello->payload.data(), static_cast<std::uint32_t>(hello->payload.size())).protocolMinor,
                 2u);
    ll::HelloReply r{};
    r.protocolMajor = 1;
    r.protocolMinor = peer;
    r.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
    r.runtimeBuildHash = kProjectHash;
    SND_REQUIRE(game.Send(MT::HelloReply, &r, sizeof(r)));
    SND_REQUIRE(c->WaitReady(2000));
    SND_CHECK_EQ(c->PeerMinor(), peer);
    SND_CHECK(!c->Supports(MT::OverrideOutput));
    SND_CHECK(!c->Supports(MT::QueryOutput));
    SND_CHECK_EQ(c->OverrideOutput(Pretend(SND_DEVICE_KIND_HEADPHONES)), 0u);
    SND_CHECK_EQ(c->QueryOutput(), 0u);
    SND_CHECK(c->SetValue(BusVolume("Sfx", -6.0f)) != 0u);  // older messages still go out
    SND_CHECK(game.WaitFor(MT::SetValue) != nullptr);
    game.Pump(20);
    for (const RawGame::Frame& fr : game.frames) {
      SND_CHECK(fr.header.type != static_cast<std::uint16_t>(MT::OverrideOutput));
      SND_CHECK(fr.header.type != static_cast<std::uint16_t>(MT::QueryOutput));
    }
    guard.Destroy();
  }
}

// A 1.1 tool against the 1.2 game works as before: accepted, its 1.1 requests answered, and the
// game sends no 1.2 type (OutputState only answers QueryOutput).
SND_TEST(LivelinkV12Compat, OlderToolAgainstTheNewGame) {
  Fixture f;
  f.Load(ProfileBank(true));
  f.sys->Play(HashId("Tone"), snd_emitter_handle{0}, nullptr);
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  RawPeer p;
  SND_REQUIRE(f.StepUntil([&] { return p.Connect(f.link.connector(), 10); }));
  ll::Hello h{};
  h.protocolMajor = 1;
  h.protocolMinor = 1;
  h.role = static_cast<std::uint32_t>(ll::Role::Tool);
  h.projectBuildHash = kProjectHash;
  SND_REQUIRE(p.Send(MT::Hello, &h, sizeof(h)));
  const RawPeer::Frame* r = nullptr;
  SND_REQUIRE(f.StepUntil([&] { return (r = p.WaitFor(MT::HelloReply, 5)) != nullptr; }));
  const auto hr = ll::ReadFixed<ll::HelloReply>(r->payload.data(), static_cast<std::uint32_t>(r->payload.size()));
  SND_CHECK_EQ(hr.status, static_cast<std::uint32_t>(ll::HelloStatus::Accepted));
  const ll::SetProfilerMask all{ll::ProfilerMaskOf(1), 60};
  SND_REQUIRE(p.Send(MT::SetProfilerMask, &all, sizeof(all), ll::kFrameWantsAck, 2));
  const ll::SetValue cell = Cell(HashId("Sfx"), bf::chunk::BUSS, bf::col::BUSS_volumeDb);
  SND_REQUIRE(p.Send(MT::ReadCell, &cell, sizeof(cell), 0, 3));
  SND_REQUIRE(f.StepUntil([&] { return p.WaitFor(MT::CellValue, 5) != nullptr; }));
  // The game changes its profile meanwhile (device report): still nothing of 1.2 goes out.
  SND_REQUIRE_EQ(f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2)), SND_OK);
  for (int i = 0; i < 64; ++i) {
    f.Step();
    p.Pump(1);
  }
  for (const RawPeer::Frame& fr : p.frames) {
    SND_CHECK_MSG(fr.header.type != static_cast<std::uint16_t>(MT::OutputState), "OutputState sent to a 1.1 tool");
    SND_CHECK_MSG(fr.header.type != static_cast<std::uint16_t>(MT::Error), "Error sent");
  }
  SND_CHECK_EQ(f.server->Stats().protocolErrors, 0u);
}

// --- live OPRF cells -------------------------------------------------------------------------------

namespace {
ll::SetValue OprfCell(snd::Id row, std::uint32_t column, std::uint32_t valueType, std::uint32_t bits) {
  ll::SetValue v = Cell(row, bf::chunk::OPRF, column);
  v.valueType = valueType;
  v.value = bits;
  return v;
}
ll::SetValue OprfU32(snd::Id row, std::uint32_t column, std::uint32_t value) {
  return OprfCell(row, column, static_cast<std::uint32_t>(ll::ValueType::U32), value);
}
ll::SetValue OprfF32(snd::Id row, std::uint32_t column, float value) {
  return OprfCell(row, column, static_cast<std::uint32_t>(ll::ValueType::F32), Bits(value));
}
}  // namespace

SND_TEST(LivelinkV12Live, OprfCellsAreLiveEditable) {
  Game g(Config(), true);
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return s.profile == kHpRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
  snd_output_profile_state s = g.State();
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_CHECK_EQ(s.stage_amount, 0.5f);
  const std::uint32_t changes = s.change_count;
  // spatialMode PAN -> BINAURAL on the active row: a switch (TRANSITIONING over the row's 20 ms, more
  // than one block: the first block that shows the switch is transitioning).
  const std::uint32_t edit = g.client->SetValue(OprfU32(kHpRow, co::OPRF_spatialMode, SND_SPATIAL_MODE_BINAURAL));
  SND_REQUIRE(g.Until([&](const snd_output_profile_state& x) { return x.change_count > changes; }));
  s = g.State();
  SND_CHECK_EQ(g.Ack(edit), SND_OK);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  SND_CHECK_EQ(s.transition_seconds, 0.02f);
  SND_REQUIRE(g.Settled());
  // stageAmount: a finite value outside [0, 1] is written and clamped by the selection.
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfF32(kHpRow, co::OPRF_stageAmount, 5.0f))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& x) { return x.stage_amount == 1.0f; }));
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfF32(kHpRow, co::OPRF_stageAmount, -3.0f))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& x) { return x.stage_amount == 0.0f; }));
  // A non-finite f32 and an enum above its range are refused, nothing changes.
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfF32(kHpRow, co::OPRF_stageAmount, std::numeric_limits<float>::quiet_NaN()))),
               SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfF32(kHpRow, co::OPRF_transitionMs, std::numeric_limits<float>::infinity()))),
               SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_spatialMode, 3u))), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_latencyPolicy, 4u))), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_stagePreset, 4u))), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_id, 99u))), SND_ERR_UNSUPPORTED);  // the id is not editable
  g.f.Steps(4);
  SND_CHECK_EQ(g.State().stage_amount, 0.0f);
  // latencyOffsetMs / latencyPolicy: the reported offset follows.
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_latencyPolicy, SND_LATENCY_POLICY_OFFSET_ONLY))), SND_OK);
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfF32(kHpRow, co::OPRF_latencyOffsetMs, 250.0f))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& x) {
    return x.latency_policy == SND_LATENCY_POLICY_OFFSET_ONLY && x.latency_offset_seconds == static_cast<double>(250.0f / 1000.0f);
  }));
  // kindMask = 0: the row matches nothing any more -> the built-in for headphones.
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_kindMask, 0u))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& x) { return x.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN; }));
  SND_CHECK_EQ(g.State().profile, 0u);
  // RevertValue puts the row back: selected again.
  SND_CHECK_EQ(g.Ack(g.client->RevertValue(Cell(kHpRow, bf::chunk::OPRF, co::OPRF_kindMask))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& x) { return x.profile == kHpRow; }));
  // A row add / remove is a structure change (rebuild + hot reload): a cell of a missing row is NOT_FOUND.
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(HashId("NoRow"), co::OPRF_priority, 1u))), SND_ERR_NOT_FOUND);
}

// W3 (§9.6): the id column of OPRF is not editable. A different id is refused with SND_ERR_UNSUPPORTED: no
// cell is written (ReadCell still answers the bank's id, not overridden), the selection does not change, and no
// entry is kept (RevertValue restores nothing). The same id is an unchanged write, accepted as for every
// column (§5: the same value is allowed), and changes nothing either.
SND_TEST(LivelinkV12Live, OprfIdIsNotEditable) {
  Game g(Config(), true);
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return s.profile == kHpRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
  const snd_output_profile_state before = g.State();
  auto read = [&](ll::CellValue* cv) {
    const std::uint32_t seq = g.client->ReadCell(Cell(kHpRow, bf::chunk::OPRF, co::OPRF_id));
    return seq != 0u && g.f.StepUntil([&] { return g.client->TakeCell(seq, cv); });
  };
  for (const std::uint32_t other : {kHpRow ^ 1u, 99u, 0u}) {
    SND_CHECK_MSG(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_id, other))) == SND_ERR_UNSUPPORTED, "id %08x", other);
    g.f.Steps(4);
    ll::CellValue cv{};
    SND_REQUIRE(read(&cv));
    SND_CHECK_EQ(cv.result, static_cast<std::int32_t>(SND_OK));
    SND_CHECK_EQ(cv.cells, 1u);
    SND_CHECK_EQ(cv.current, std::uint64_t{kHpRow});
    SND_CHECK_EQ(cv.original, std::uint64_t{kHpRow});
    SND_CHECK_EQ(cv.flags & ll::kCellOverridden, 0u);
    const snd_output_profile_state s = g.State();
    SND_CHECK_EQ(s.profile, kHpRow);
    SND_CHECK_EQ(s.change_count, before.change_count);
    SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
  }
  // The same id: accepted, nothing written, nothing kept.
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kHpRow, co::OPRF_id, kHpRow))), SND_OK);
  g.f.Steps(4);
  ll::CellValue cv{};
  SND_REQUIRE(read(&cv));
  SND_CHECK_EQ(cv.current, std::uint64_t{kHpRow});
  SND_CHECK_EQ(cv.flags & ll::kCellOverridden, 0u);
  SND_CHECK_EQ(g.State().change_count, before.change_count);
  // RevertValue: nothing to revert (no entry), the cell and the selection stay.
  SND_CHECK_EQ(g.Ack(g.client->RevertValue(Cell(kHpRow, bf::chunk::OPRF, co::OPRF_id))), SND_OK);
  g.f.Steps(4);
  SND_REQUIRE(read(&cv));
  SND_CHECK_EQ(cv.current, std::uint64_t{kHpRow});
  SND_CHECK_EQ(cv.flags & ll::kCellOverridden, 0u);
  SND_CHECK_EQ(g.State().profile, kHpRow);
  SND_CHECK_EQ(g.State().change_count, before.change_count);
}

// EventLog: OutputProfile events go out as entries of type 10; a consumer that only knows the 1.1
// types sees every entry it knows as before (the Play entry is there) and can skip the new one.
SND_TEST(LivelinkV12Live, EventLogCarriesProfileEventsWithoutBreakingOlderConsumers) {
  Game g(Config(), false);
  SND_CHECK_EQ(g.Ack(g.client->SetProfilerMask(ll::kProfEventLog, 0, true)), SND_OK);
  g.f.sys->Play(HashId("Blip"), snd_emitter_handle{0}, nullptr);
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2)), SND_OK);
  std::vector<ll::LogSample> log(4096);
  std::uint32_t profile = 0, play = 0;
  SND_CHECK(g.f.StepUntil([&] {
    const std::uint32_t n = g.client->CopyEventLog(log.data(), static_cast<std::uint32_t>(log.size()));
    profile = 0;
    play = 0;
    for (std::uint32_t i = 0; i < n && i < log.size(); ++i) {
      const ll::LogEntry& e = log[i].entry;
      if (e.kind == static_cast<std::uint32_t>(snd::notify::EventType::OutputProfile)) {
        ++profile;
        SND_CHECK_EQ(e.detail, cmd::PackOutputDevice(SND_DEVICE_KIND_HEADPHONES, 2, 2, 2));  // b = the used device
      }
      if (e.kind == (0x8000u | static_cast<std::uint32_t>(cmd::CommandType::Play)) && e.id == HashId("Blip")) ++play;
    }
    return profile >= 1u && play >= 1u;
  }));
  SND_CHECK_EQ(g.f.server->Stats().protocolErrors, 0u);
}

// --- fuzz: random frames of the three new types never break the server -----------------------------

SND_TEST(LivelinkV12Fuzz, RandomFramesOfTheNewTypes) {
  const char* env = std::getenv("SND_FUZZ_ITERATIONS");
  const int iterations = env != nullptr ? std::max(1, std::atoi(env)) : 600;
  Fixture f;
  f.Load(ProfileBank(true));
  SND_REQUIRE_EQ(f.StartServer(), SND_OK);
  RawPeer p;
  SND_REQUIRE(f.StepUntil([&] { return p.Connect(f.link.connector(), 10); }));
  ll::Hello h{};
  h.protocolMajor = 1;
  h.protocolMinor = 2;
  h.role = static_cast<std::uint32_t>(ll::Role::Tool);
  h.projectBuildHash = kProjectHash;
  SND_REQUIRE(p.Send(MT::Hello, &h, sizeof(h)));
  SND_REQUIRE(f.StepUntil([&] { return p.WaitFor(MT::HelloReply, 5) != nullptr; }));
  std::mt19937 gen(0xC0FFEEu);
  auto R = [&gen] { return static_cast<std::uint32_t>(gen()); };
  const std::uint16_t types[] = {0x001D, 0x001E, 0x010D};
  for (int i = 0; i < iterations; ++i) {
    const std::uint16_t type = types[R() % 3u];
    const std::uint32_t n = R() % 41u;
    std::vector<std::uint8_t> b(ll::kFrameHeaderBytes + n);
    ll::EncodeHeader(b.data(), type, static_cast<std::uint16_t>(R() & 1u), n, static_cast<std::uint32_t>(i + 100));
    for (std::uint32_t k = 0; k < n; ++k) {
      // Mostly small words (so that some frames pass the checks), sometimes anything.
      b[ll::kFrameHeaderBytes + k] = static_cast<std::uint8_t>((k % 4u) == 0u && (R() & 3u) != 0u ? R() % 12u : R());
    }
    SND_REQUIRE(p.SendBytes(b.data(), b.size()));
    if ((i % 16) == 15) {
      f.Step();
      p.Pump(1);
      p.frames.clear();
    }
  }
  ll::Ping ping{7};
  SND_REQUIRE(p.Send(MT::Ping, &ping, sizeof(ping), 0, 5));
  SND_CHECK(f.StepUntil([&] {
    p.Pump(1);
    for (const auto& fr : p.frames)
      if (fr.header.type == static_cast<std::uint16_t>(MT::Pong)) return true;
    return false;
  }));
  SND_CHECK(f.server->Connected());
  const snd_output_profile_state s = StateOf(*f.sys);
  SND_CHECK(s.device_kind < 32u && s.device_transport < 32u && s.device_layout <= SND_SPEAKER_LAYOUT_OTHER &&
            s.device_channels <= 8u);
}

// --- review findings (WP-10 fixes): reply room, reply order, reverts, re-selection --------------------

namespace {

// The frames a raw tool received, as (type, seq), without the server's Pings.
std::vector<std::pair<std::uint16_t, std::uint32_t>> Replies(const RawPeer& p) {
  std::vector<std::pair<std::uint16_t, std::uint32_t>> v;
  for (const RawPeer::Frame& fr : p.frames) {
    if (fr.header.type == static_cast<std::uint16_t>(MT::Ping)) continue;
    v.emplace_back(fr.header.type, fr.header.seq);
  }
  return v;
}
std::size_t CountType(const RawPeer& p, MT t) {
  std::size_t n = 0;
  for (const RawPeer::Frame& fr : p.frames) n += fr.header.type == static_cast<std::uint16_t>(t) ? 1u : 0u;
  return n;
}
void AppendFrame(std::vector<std::uint8_t>& b, MT type, std::uint16_t flags, std::uint32_t seq, const void* payload,
                 std::uint32_t n) {
  const std::size_t at = b.size();
  b.resize(at + ll::kFrameHeaderBytes + n);
  ll::EncodeHeader(b.data() + at, static_cast<std::uint16_t>(type), flags, n, seq);
  if (n != 0u) std::memcpy(b.data() + at + ll::kFrameHeaderBytes, payload, n);
}
bool Handshake(Fixture& f, RawPeer& p) {
  if (!f.StepUntil([&] { return p.Connect(f.link.connector(), 10); })) return false;
  ll::Hello h{};
  h.protocolMajor = 1;
  h.protocolMinor = 2;
  h.role = static_cast<std::uint32_t>(ll::Role::Tool);
  h.projectBuildHash = kProjectHash;
  if (!p.Send(MT::Hello, &h, sizeof(h))) return false;
  return f.StepUntil([&] { return p.WaitFor(MT::HelloReply, 5) != nullptr; });
}

// The game's side of the link with a throttle on what the server sends (the tool's side reads freely):
// allow < 0 lets everything through, otherwise the server may send that many more bytes and then
// gets WouldBlock (a tool that reads slowly, or a stalled link).
class ThrottledEnd final : public ll::ITransport {
 public:
  ll::IoStatus Send(const void* data, std::size_t bytes, std::size_t* sent) noexcept override {
    *sent = 0;
    const std::int64_t a = allow.load(std::memory_order_acquire);
    if (a == 0) return ll::IoStatus::WouldBlock;
    const std::size_t n = a < 0 ? bytes : (static_cast<std::size_t>(a) < bytes ? static_cast<std::size_t>(a) : bytes);
    const ll::IoStatus st = inner->Send(data, n, sent);
    if (st == ll::IoStatus::Ok && a > 0) allow.fetch_sub(static_cast<std::int64_t>(*sent), std::memory_order_acq_rel);
    return st;
  }
  ll::IoStatus Recv(void* data, std::size_t capacity, std::size_t* received) noexcept override {
    return inner->Recv(data, capacity, received);
  }
  bool Wait(bool wantRead, bool wantWrite, std::uint32_t timeoutMs) noexcept override {
    return inner->Wait(wantRead, wantWrite && allow.load(std::memory_order_acquire) != 0, timeoutMs);
  }
  void Close() noexcept override { inner->Close(); }
  ll::ITransport* inner = nullptr;
  std::atomic<std::int64_t> allow{-1};
};
class ThrottledAcceptor final : public ll::IAcceptor {
 public:
  ll::ITransport* Accept(std::uint32_t timeoutMs) noexcept override {
    ll::ITransport* t = inner->Accept(timeoutMs);
    if (t == nullptr) return nullptr;
    end.inner = t;
    return &end;
  }
  void Release(ll::ITransport*) noexcept override { inner->Release(end.inner); }
  void RejectPending() noexcept override { inner->RejectPending(); }
  ll::IAcceptor* inner = nullptr;
  ThrottledEnd end;
};
// A server over the fixture's memory link behind the throttle; no heartbeat Pings and no silence
// timeout during the test (they would only add frames).
snd_result StartThrottledServer(Fixture& f, ThrottledAcceptor& acc) {
  if (!f.link.Init(snd::base::DefaultAllocator(), 1u << 20)) return SND_ERR_OUT_OF_BUDGET;
  acc.inner = &f.link.acceptor();
  ll::ServerDesc sd;
  sd.system = f.sys;
  sd.runtime = f.rt;
  sd.allocator = &snd::base::DefaultAllocator();
  sd.acceptor = &acc;
  sd.heartbeatMs = 600000;
  sd.timeoutMs = 600000;
  snd_result r = ll::Server::Create(sd, &f.server);
  if (r == SND_OK) r = f.server->Start();
  return r;
}
// Waits (without rendering: the server thread does the work) until pred() or about `ms`.
template <class Pred>
bool WaitFor(Pred&& pred, std::uint32_t ms = 10000) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (!pred()) {
    if (std::chrono::steady_clock::now() > end) return false;
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  return true;
}

}  // namespace

// Finding protocol-1: a burst of QueryOutput frames read at once by the server. The read budget
// reserves the largest immediate answer per frame (OutputState + Ack, 136 B), so every answer of the
// burst fits the control queue: every OutputState and Ack arrives, each Ack after its state, and the
// answers of other requests in the same read (Acks of ClearOverrides / OverrideOutput, an Error) are
// not lost and keep the order of the requests. Each burst is one write, so the server reads it with
// as few reads as its budget allows (one read before the fix: 3244 bytes from an empty queue).
SND_TEST(LivelinkV12Live, QueryOutputBurstLosesNoReply) {
  {  // 202 QueryOutput with bit0 (3232 bytes)
    Fixture f;
    f.Load(ProfileBank(false));
    SND_REQUIRE_EQ(f.StartServer(), SND_OK);
    RawPeer p;
    SND_REQUIRE(Handshake(f, p));
    p.frames.clear();
    std::vector<std::uint8_t> b;
    const std::uint32_t n = 202, first = 1000;
    for (std::uint32_t i = 0; i < n; ++i) AppendFrame(b, MT::QueryOutput, ll::kFrameWantsAck, first + i, nullptr, 0u);
    SND_REQUIRE(p.SendBytes(b.data(), b.size()));
    f.StepUntil([&] {
      p.Pump(1);
      return CountType(p, MT::Ack) >= n;
    });
    p.Pump(5);
    const auto r = Replies(p);
    SND_CHECK_EQ(CountType(p, MT::OutputState), static_cast<std::size_t>(n));
    SND_CHECK_EQ(CountType(p, MT::Ack), static_cast<std::size_t>(n));
    // In the order of the queries: OutputState(seq), then Ack(seq).
    std::size_t bad = 0;
    for (std::uint32_t i = 0; i < n && 2u * i + 1u < r.size(); ++i) {
      bad += r[2u * i] == std::make_pair(static_cast<std::uint16_t>(MT::OutputState), first + i) &&
                     r[2u * i + 1u] == std::make_pair(static_cast<std::uint16_t>(MT::Ack), first + i)
                 ? 0u
                 : 1u;
    }
    SND_CHECK_EQ(r.size(), 2u * n);
    SND_CHECK_EQ(bad, 0u);
    SND_CHECK_EQ(f.server->Stats().controlDropped, 0u);
  }
  {  // 140 QueryOutput without bit0, 40 ClearOverrides with bit0, 20 OverrideOutput of 4 bytes (Error),
     // 10 OverrideOutput with bit0 (Ack OK): one write
    Fixture f;
    f.Load(ProfileBank(false));
    SND_REQUIRE_EQ(f.StartServer(), SND_OK);
    RawPeer p;
    SND_REQUIRE(Handshake(f, p));
    p.frames.clear();
    std::vector<std::uint8_t> b;
    std::vector<std::pair<std::uint16_t, std::uint32_t>> expected;
    std::uint32_t seq = 2000;
    for (int i = 0; i < 140; ++i, ++seq) {
      AppendFrame(b, MT::QueryOutput, 0, seq, nullptr, 0u);
      expected.emplace_back(static_cast<std::uint16_t>(MT::OutputState), seq);
    }
    for (int i = 0; i < 40; ++i, ++seq) {
      AppendFrame(b, MT::ClearOverrides, ll::kFrameWantsAck, seq, nullptr, 0u);
      expected.emplace_back(static_cast<std::uint16_t>(MT::Ack), seq);
    }
    const std::uint32_t four = 1u;
    for (int i = 0; i < 20; ++i, ++seq) {
      AppendFrame(b, MT::OverrideOutput, 0, seq, &four, 4u);
      expected.emplace_back(static_cast<std::uint16_t>(MT::Error), seq);
    }
    for (int i = 0; i < 10; ++i, ++seq) {
      const ll::OverrideOutput m = Pretend(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2,
                                           0, static_cast<std::uint32_t>(i & 1));
      AppendFrame(b, MT::OverrideOutput, ll::kFrameWantsAck, seq, &m, sizeof(m));
      expected.emplace_back(static_cast<std::uint16_t>(MT::Ack), seq);
    }
    SND_REQUIRE(p.SendBytes(b.data(), b.size()));
    f.StepUntil([&] {
      p.Pump(1);
      return Replies(p).size() >= expected.size();
    });
    p.Pump(5);
    const auto r = Replies(p);
    SND_CHECK_EQ(r.size(), expected.size());
    std::size_t firstDiff = r.size();
    for (std::size_t i = 0; i < r.size() && i < expected.size() && firstDiff == r.size(); ++i) {
      if (r[i] != expected[i]) firstDiff = i;
    }
    SND_CHECK_MSG(firstDiff == r.size(), "reply %zu: type 0x%x seq %u", firstDiff,
                  firstDiff < r.size() ? r[firstDiff].first : 0u, firstDiff < r.size() ? r[firstDiff].second : 0u);
    for (const RawPeer::Frame& fr : p.frames) {
      if (fr.header.type == static_cast<std::uint16_t>(MT::Ack)) {
        SND_CHECK_EQ(ll::ReadFixed<ll::Ack>(fr.payload.data(), static_cast<std::uint32_t>(fr.payload.size())).result, SND_OK);
      }
    }
    SND_CHECK_EQ(f.server->Stats().controlDropped, 0u);
  }
}

// Finding protocol-2 (a): a tool that stops reading (the server's sends are throttled to 0). The
// queries keep coming; the control queue fills up and the server answers through its bulk queue.
// Each OutputState is followed by its own Ack in the same queue: no Ack arrives before its state,
// every query is answered (SND_OK), none is lost. 200 pairs of 136 bytes do not fit the 16 KiB control
// queue: that the server read all 200 queries while the link sent nothing shows that the bulk queue
// answered some of them.
SND_TEST(LivelinkV12Live, OutputStateStaysAheadOfItsAckThroughTheBulkQueue) {
  ThrottledAcceptor acc;
  Fixture f;
  f.Load(ProfileBank(false));
  SND_REQUIRE_EQ(StartThrottledServer(f, acc), SND_OK);
  RawPeer p;
  SND_REQUIRE(Handshake(f, p));
  f.Steps(4);
  p.Pump(5);
  p.frames.clear();
  const std::uint64_t framesIn = f.server->Stats().framesIn;
  acc.end.allow.store(0);  // the link takes nothing from now on
  const std::uint32_t n = 200, first = 3000;
  std::vector<std::uint8_t> b;
  for (std::uint32_t i = 0; i < n; ++i) AppendFrame(b, MT::QueryOutput, ll::kFrameWantsAck, first + i, nullptr, 0u);
  SND_REQUIRE(p.SendBytes(b.data(), b.size()));
  const bool allRead = WaitFor([&] { return f.server->Stats().framesIn >= framesIn + n; }, 3000);
  SND_CHECK_MSG(allRead, "the server read %llu of %u queries while the link was stalled",
                static_cast<unsigned long long>(f.server->Stats().framesIn - framesIn), n);
  acc.end.allow.store(-1);
  f.StepUntil([&] {
    p.Pump(1);
    return CountType(p, MT::Ack) >= n;
  });
  p.Pump(5);
  std::map<std::uint32_t, std::size_t> stateAt, ackAt;
  const auto r = Replies(p);
  for (std::size_t i = 0; i < r.size(); ++i) {
    if (r[i].first == static_cast<std::uint16_t>(MT::OutputState)) stateAt.emplace(r[i].second, i);
    if (r[i].first == static_cast<std::uint16_t>(MT::Ack)) ackAt.emplace(r[i].second, i);
  }
  std::size_t missing = 0, ackFirst = 0;
  for (std::uint32_t i = 0; i < n; ++i) {
    const auto s = stateAt.find(first + i), a = ackAt.find(first + i);
    if (s == stateAt.end() || a == ackAt.end()) {
      ++missing;
      continue;
    }
    ackFirst += a->second < s->second ? 1u : 0u;
  }
  SND_CHECK_EQ(missing, 0u);
  SND_CHECK_MSG(ackFirst == 0u, "%zu Acks arrived before their OutputState", ackFirst);
  for (const RawPeer::Frame& fr : p.frames) {
    if (fr.header.type == static_cast<std::uint16_t>(MT::Ack)) {
      SND_CHECK_EQ(ll::ReadFixed<ll::Ack>(fr.payload.data(), static_cast<std::uint32_t>(fr.payload.size())).result, SND_OK);
    }
  }
  SND_CHECK_EQ(f.server->Stats().controlDropped, 0u);
}

// Finding protocol-2 (b): an OutputState that answers an older query than the one the Client holds is
// not kept (it came later through the game's bulk queue): LatestOutputState never goes back, and
// WaitOutputState(fresh) returns the fresh state. Old queries are answered through the bulk queue
// while the link is stalled; the link then sends what the control queue held and a few states of the
// bulk queue; a fresh query is answered through the (now empty) control queue and goes out before the
// rest of the old states.
SND_TEST(LivelinkV12Live, LatestOutputStateNeverGoesBack) {
  ThrottledAcceptor acc;
  Fixture f;
  f.Load(ProfileBank(false));
  SND_REQUIRE_EQ(StartThrottledServer(f, acc), SND_OK);
  ll::Client* c = nullptr;
  SND_REQUIRE_EQ(ll::Client::Create(MemoryClient(f.link), &c), SND_OK);
  ClientGuard guard{c};  // item 47: destroyed on every way out
  SND_REQUIRE_EQ(c->Start(), SND_OK);
  SND_REQUIRE(f.StepUntil([&] { return c->State() == ll::ClientState::Ready && f.server->Connected(); }));
  f.Steps(4);
  const std::uint64_t states0 = c->Sequences().outputStates;
  const std::uint64_t framesIn = f.server->Stats().framesIn;
  acc.end.allow.store(0);
  const std::uint32_t k = 296;
  std::uint32_t lastOld = 0;
  for (std::uint32_t i = 0; i < k; ++i) {
    lastOld = c->QueryOutput(false);
    SND_REQUIRE(lastOld != 0u);
  }
  SND_CHECK_MSG(WaitFor([&] { return f.server->Stats().framesIn >= framesIn + k; }, 3000),
                "the server read %llu of %u queries while the link was stalled",
                static_cast<unsigned long long>(f.server->Stats().framesIn - framesIn), k);
  // The control queue holds at most 16384 bytes: let that much and ten states more out.
  acc.end.allow.store(16384 + 10 * (16 + 96));
  SND_REQUIRE(WaitFor([&] { return acc.end.allow.load() == 0; }));
  const std::uint32_t fresh = c->QueryOutput(true);
  SND_REQUIRE(fresh != 0u);
  SND_REQUIRE(WaitFor([&] { return f.server->Stats().framesIn >= framesIn + k + 1u; }));
  acc.end.allow.store(-1);
  std::uint32_t latest = 0, wentBack = 0;
  bool have = false;
  SND_CHECK(WaitFor([&] {
    std::uint32_t seq = 0;
    if (c->LatestOutputState(nullptr, &seq)) {
      if (have && static_cast<std::int32_t>(seq - latest) < 0) ++wentBack;
      latest = seq;
      have = true;
    }
    return c->Sequences().outputStates >= states0 + k + 1u;
  }));
  SND_CHECK_EQ(c->Sequences().outputStates, states0 + k + 1u);
  SND_CHECK_EQ(wentBack, 0u);
  std::uint32_t seq = 0;
  SND_REQUIRE(c->LatestOutputState(nullptr, &seq));
  SND_CHECK_MSG(seq == fresh, "latest answers query %u, the fresh query is %u (the last old one %u)", seq, fresh, lastOld);
  snd_output_profile_state st{};
  SND_CHECK(c->WaitOutputState(fresh, 2000, &st));
  SND_CHECK(c->WaitOutputState(lastOld, 2000, &st));  // a later query's state answers an earlier wait too
  std::int32_t ack = 1;
  SND_CHECK(WaitFor([&] { return c->TakeAck(fresh, &ack); }));
  SND_CHECK_EQ(ack, SND_OK);
  guard.Destroy();
}

// Finding live-3: a bank holds OPRF enum values the bank checker accepts and the live rule refuses
// (spatialMode 3, latencyPolicy 4, stagePreset 4; read as INHERIT) and PARM.scopeMask 15 (the live
// rule allows 7). After an edit, RevertValue and the disconnect revert write the bank's own value back:
// the cell holds it again and the selection is the bank's again.
SND_TEST(LivelinkV12Live, RevertRestoresBankValuesTheEditRuleRefuses) {
  const std::vector<std::uint8_t> bank = ProfileBank(true, 3u, 4u, 4u, 15u);
  auto cellBits = [](snd::core::System& sys, snd::Id row, std::uint32_t chunk, std::uint32_t column) -> std::uint64_t {
    snd::core::LiveCell cells[4];
    const std::uint32_t n = sys.LiveFindCells(row, chunk, 0u, cells, 4u);
    std::uint64_t v = ~0ull;
    if (n == 0u || !ll::ValueApplier::ReadBits(sys, cells[0], chunk, column, &v)) return ~0ull;
    return v;
  };
  struct Case {
    const char* what;
    snd::Id row;
    std::uint32_t chunk, column, original, edited;
  };
  const Case cases[] = {
      {"spatialMode", kHpRow, bf::chunk::OPRF, co::OPRF_spatialMode, 3u, SND_SPATIAL_MODE_PAN},
      {"latencyPolicy", kHpRow, bf::chunk::OPRF, co::OPRF_latencyPolicy, 4u, SND_LATENCY_POLICY_OFFSET_ONLY},
      {"stagePreset", kHpRow, bf::chunk::OPRF, co::OPRF_stagePreset, 4u, SND_OUTPUT_STAGE_TELEVISION},
      {"PARM.scopeMask", HashId("Knob"), bf::chunk::PARM, co::PARM_scopeMask, 15u, 1u},
  };
  for (const bool disconnect : {false, true}) {
    for (const Case& k : cases) {
      ll::ServerDesc sd;
      sd.revertOnDisconnect = disconnect;
      Game g(Config(), true, sd, &bank);
      SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG,
                                                  SND_SPEAKER_LAYOUT_STEREO, 2)),
                     SND_OK);
      SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
        return s.profile == kHpRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
      }));
      const snd_output_profile_state bankState = g.State();
      SND_REQUIRE_EQ(cellBits(*g.f.sys, k.row, k.chunk, k.column), std::uint64_t{k.original});
      ll::SetValue v = Cell(k.row, k.chunk, k.column);
      v.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
      v.value = k.edited;
      SND_CHECK_MSG(g.Ack(g.client->SetValue(v)) == SND_OK, "%s", k.what);
      SND_REQUIRE(g.f.StepUntil([&] { return cellBits(*g.f.sys, k.row, k.chunk, k.column) == k.edited; }));
      if (k.chunk == bf::chunk::OPRF) {
        SND_REQUIRE(g.Until([&](const snd_output_profile_state& s) { return s.change_count > bankState.change_count; }));
      }
      if (!disconnect) {
        SND_CHECK_MSG(g.Ack(g.client->RevertValue(Cell(k.row, k.chunk, k.column))) == SND_OK, "%s", k.what);
      } else {
        g.client->Stop();
        SND_REQUIRE(g.f.StepUntil([&] { return !g.f.server->Connected(); }));
      }
      const bool restored = g.f.StepUntil([&] { return cellBits(*g.f.sys, k.row, k.chunk, k.column) == k.original; });
      SND_CHECK_MSG(restored, "%s, %s: cell %llu after the revert (bank %u)", k.what, disconnect ? "disconnect" : "RevertValue",
                    static_cast<unsigned long long>(cellBits(*g.f.sys, k.row, k.chunk, k.column)), k.original);
      if (k.chunk == bf::chunk::OPRF) {
        SND_REQUIRE(g.Settled());
        const snd_output_profile_state s = g.State();
        SND_CHECK_MSG(s.profile == bankState.profile && s.spatial_requested == bankState.spatial_requested &&
                          s.latency_policy == bankState.latency_policy && s.stage == bankState.stage &&
                          s.stage_amount == bankState.stage_amount,
                      "%s, %s: spatial %u/%u latency %u/%u stage %u/%u", k.what, disconnect ? "disconnect" : "RevertValue",
                      s.spatial_requested, bankState.spatial_requested, s.latency_policy, bankState.latency_policy, s.stage,
                      bankState.stage);
      }
      if (!disconnect) {  // the entry is gone: a second RevertValue restores nothing (the cell stays)
        SND_CHECK_EQ(g.Ack(g.client->RevertValue(Cell(k.row, k.chunk, k.column))), SND_OK);
        g.f.Steps(4);
        SND_CHECK_EQ(cellBits(*g.f.sys, k.row, k.chunk, k.column), std::uint64_t{k.original});
      }
    }
  }
}

// The restore path keeps every check but the value range of an edit (core's LiveRestoreCell): a
// column that is not live-editable, a row or a bank that does not exist, bits wider than the column.
SND_TEST(LivelinkV12Live, RestoreKeepsTheCellChecks) {
  Fixture f;
  f.Load(ProfileBank(true, 3u, 4u, 4u));
  snd::core::LiveCell cells[4];
  SND_REQUIRE_EQ(f.sys->LiveFindCells(kHpRow, bf::chunk::OPRF, 0u, cells, 4u), 1u);
  const snd::core::LiveCell hp = cells[0];
  // The range of an edit does not apply: an unknown enum value is written back.
  SND_CHECK_EQ(f.sys->LiveWriteCell(hp, bf::chunk::OPRF, co::OPRF_spatialMode, 1u, nullptr, true), SND_OK);
  SND_CHECK_EQ(f.sys->LiveWriteCell(hp, bf::chunk::OPRF, co::OPRF_spatialMode, 3u, nullptr, true), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(f.sys->LiveRestoreCell(hp, bf::chunk::OPRF, co::OPRF_spatialMode, 3u), SND_OK);
  std::uint64_t v = 0;
  SND_CHECK(ll::ValueApplier::ReadBits(*f.sys, hp, bf::chunk::OPRF, co::OPRF_spatialMode, &v));
  SND_CHECK_EQ(v, 3u);
  // Everything else is checked as for an edit.
  SND_CHECK_EQ(f.sys->LiveRestoreCell(hp, bf::chunk::OPRF, co::OPRF_id, 7u), SND_ERR_UNSUPPORTED);  // not live-editable
  SND_CHECK_EQ(f.sys->LiveRestoreCell(hp, bf::chunk::OPRF, co::OPRF_spatialMode, 0x100000003ull), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(f.sys->LiveRestoreCell(snd::core::LiveCell{hp.bankSlot, 99u}, bf::chunk::OPRF, co::OPRF_spatialMode, 3u),
               SND_ERR_NOT_FOUND);
  SND_CHECK_EQ(f.sys->LiveRestoreCell(snd::core::LiveCell{hp.bankSlot + 7u, hp.row}, bf::chunk::OPRF, co::OPRF_spatialMode, 3u),
               SND_ERR_NOT_FOUND);
  SND_CHECK_EQ(f.sys->LiveRestoreCell(hp, bf::chunk::OPRF, 0xFFFFu, 3u), SND_ERR_NOT_FOUND);
}

// Finding live-5: a live write of one OPRF column alone re-selects, for every column the selection
// reads: the applied profile switches (change_count + 1, exactly one OutputProfile event), and
// RevertValue switches back. Headphones are reported; TvRow is first made to match headphones too, so
// HpRow (earlier row, same specificity and priority) is selected and TvRow is the runner-up. The flags
// column is not read by the selection.
SND_TEST(LivelinkV12Live, EveryOprfColumnReselectsAlone) {
  Game g(Config(), true);
  SND_CHECK_EQ(g.Ack(g.client->SetProfilerMask(ll::kProfEventLog, 0, true)), SND_OK);
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  SND_CHECK_EQ(g.Ack(g.client->SetValue(OprfU32(kTvRow, co::OPRF_kindMask, Bit(SND_DEVICE_KIND_HEADPHONES)))), SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return s.profile == kHpRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
  // Profile events in the client's EventLog up to the n-th "Blip" Play entry (a marker: the log is in order).
  std::vector<ll::LogSample> log(8192);
  std::uint32_t markers = 0;
  auto eventsUpToMarker = [&]() -> std::uint32_t {
    SND_CHECK(g.f.sys->Play(HashId("Blip"), snd_emitter_handle{0}, nullptr).value != 0u);
    ++markers;
    std::uint32_t profile = 0;
    const bool seen = g.f.StepUntil([&] {
      const std::uint32_t n = g.client->CopyEventLog(log.data(), static_cast<std::uint32_t>(log.size()));
      std::uint32_t plays = 0;
      profile = 0;
      for (std::uint32_t i = 0; i < n && i < log.size() && plays < markers; ++i) {
        const ll::LogEntry& e = log[i].entry;
        if (e.kind == static_cast<std::uint32_t>(snd::notify::EventType::OutputProfile)) ++profile;
        if (e.kind == (0x8000u | static_cast<std::uint32_t>(cmd::CommandType::Play)) && e.id == HashId("Blip")) ++plays;
      }
      return plays >= markers;
    });
    SND_CHECK(seen);
    return profile;
  };
  struct Case {
    const char* what;
    snd::Id row;
    std::uint32_t column;
    bool f32;
    std::uint32_t bits;
    snd::Id expectProfile;  // the profile selected after the write
  };
  const Case cases[] = {
      {"priority", kTvRow, co::OPRF_priority, false, 5u, kTvRow},
      {"transportMask", kTvRow, co::OPRF_transportMask, false, Bit(SND_DEVICE_TRANSPORT_ANALOG), kTvRow},
      {"layoutMask", kTvRow, co::OPRF_layoutMask, false, Bit(SND_SPEAKER_LAYOUT_STEREO), kTvRow},
      {"kindMask", kHpRow, co::OPRF_kindMask, false, Bit(SND_DEVICE_KIND_HDMI), kTvRow},
      {"snapshot", kHpRow, co::OPRF_snapshot, false, HashId("NoSuchSnapshot"), kHpRow},
      {"spatialMode", kHpRow, co::OPRF_spatialMode, false, SND_SPATIAL_MODE_BINAURAL, kHpRow},
      {"latencyPolicy", kHpRow, co::OPRF_latencyPolicy, false, SND_LATENCY_POLICY_OFFSET_ONLY, kHpRow},
      {"stagePreset", kHpRow, co::OPRF_stagePreset, false, SND_OUTPUT_STAGE_TELEVISION, kHpRow},
      {"stageAmount", kHpRow, co::OPRF_stageAmount, true, Bits(0.25f), kHpRow},
      {"latencyOffsetMs", kHpRow, co::OPRF_latencyOffsetMs, true, Bits(100.0f), kHpRow},
      {"transitionMs", kHpRow, co::OPRF_transitionMs, true, Bits(40.0f), kHpRow},
  };
  for (const Case& k : cases) {
    const std::uint32_t eventsBefore = eventsUpToMarker();
    const snd_output_profile_state before = g.State();
    const ll::SetValue v = k.f32 ? OprfCell(k.row, k.column, static_cast<std::uint32_t>(ll::ValueType::F32), k.bits)
                                 : OprfU32(k.row, k.column, k.bits);
    SND_CHECK_MSG(g.Ack(g.client->SetValue(v)) == SND_OK, "%s", k.what);
    const bool switched = g.Until([&](const snd_output_profile_state& s) {
      return s.change_count == before.change_count + 1u && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
    });
    SND_CHECK_MSG(switched, "%s: no switch (change_count %u, before %u)", k.what, g.State().change_count, before.change_count);
    if (!switched) {  // put the cell back so that the next cases start from the same selection
      g.Ack(g.client->RevertValue(Cell(k.row, bf::chunk::OPRF, k.column)));
      g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2));
      g.Settled();
      continue;
    }
    const snd_output_profile_state after = g.State();
    SND_CHECK_MSG(after.profile == k.expectProfile, "%s: profile %08x", k.what, after.profile);
    SND_CHECK_MSG(eventsUpToMarker() == eventsBefore + 1u, "%s: OutputProfile events", k.what);
    // RevertValue switches back.
    SND_CHECK_MSG(g.Ack(g.client->RevertValue(Cell(k.row, bf::chunk::OPRF, k.column))) == SND_OK, "%s", k.what);
    SND_CHECK_MSG(g.Until([&](const snd_output_profile_state& s) {
      return s.change_count == before.change_count + 2u && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
    }), "%s: no switch back", k.what);
    const snd_output_profile_state back = g.State();
    SND_CHECK_MSG(back.profile == before.profile && back.snapshot == before.snapshot &&
                      back.spatial_requested == before.spatial_requested && back.latency_policy == before.latency_policy &&
                      back.stage == before.stage && back.stage_amount == before.stage_amount &&
                      back.latency_offset_seconds == before.latency_offset_seconds,
                  "%s: not back", k.what);
    SND_CHECK_MSG(eventsUpToMarker() == eventsBefore + 2u, "%s: OutputProfile events after the revert", k.what);
  }
}

// Final review, core-3: +0 and -0 are one value. A live write that only flips the sign of a zero in the
// stageAmount, transitionMs or latencyOffsetMs cell of the active row is no switch: change_count is
// kept, TRANSITIONING stays clear and no OutputProfile event is posted (D-228: change_count counts
// changes of what is applied). Each cell is first set to +0 by a real switch (counted), then flipped
// to -0 and back to +0; the write itself lands (ReadCell answers the written bits).
SND_TEST(LivelinkV12Live, SignOfAZeroCellIsNoSwitch) {
  Game g(Config(), true);
  SND_CHECK_EQ(g.Ack(g.client->SetProfilerMask(ll::kProfEventLog, 0, true)), SND_OK);
  SND_REQUIRE_EQ(g.f.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2)),
                 SND_OK);
  SND_REQUIRE(g.Until([](const snd_output_profile_state& s) {
    return s.profile == kHpRow && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  }));
  std::vector<ll::LogSample> log(8192);
  std::uint32_t markers = 0;
  auto eventsUpToMarker = [&]() -> std::uint32_t {  // OutputProfile entries before the n-th "Blip" Play
    SND_CHECK(g.f.sys->Play(HashId("Blip"), snd_emitter_handle{0}, nullptr).value != 0u);
    ++markers;
    std::uint32_t profile = 0;
    const bool seen = g.f.StepUntil([&] {
      const std::uint32_t n = g.client->CopyEventLog(log.data(), static_cast<std::uint32_t>(log.size()));
      std::uint32_t plays = 0;
      profile = 0;
      for (std::uint32_t i = 0; i < n && i < log.size() && plays < markers; ++i) {
        const ll::LogEntry& e = log[i].entry;
        if (e.kind == static_cast<std::uint32_t>(snd::notify::EventType::OutputProfile)) ++profile;
        if (e.kind == (0x8000u | static_cast<std::uint32_t>(cmd::CommandType::Play)) && e.id == HashId("Blip")) ++plays;
      }
      return plays >= markers;
    });
    SND_CHECK(seen);
    return profile;
  };
  auto cellBits = [&](std::uint32_t column) -> std::uint64_t {
    const std::uint32_t seq = g.client->ReadCell(Cell(kHpRow, bf::chunk::OPRF, column));
    ll::CellValue cv{};
    SND_CHECK(seq != 0u && g.f.StepUntil([&] { return g.client->TakeCell(seq, &cv); }));
    return cv.current;
  };
  struct Case {
    const char* what;
    std::uint32_t column;
  };
  const Case cases[] = {{"stageAmount", co::OPRF_stageAmount},
                        {"transitionMs", co::OPRF_transitionMs},
                        {"latencyOffsetMs", co::OPRF_latencyOffsetMs}};
  for (const Case& k : cases) {
    // +0 (a real switch for stageAmount 0.5 and transitionMs 20; latencyOffsetMs is +0 in the bank).
    const snd_output_profile_state start = g.State();
    SND_CHECK_MSG(g.Ack(g.client->SetValue(OprfCell(kHpRow, k.column, static_cast<std::uint32_t>(ll::ValueType::F32), 0u))) ==
                      SND_OK,
                  "%s", k.what);
    if (k.column != co::OPRF_latencyOffsetMs) {
      SND_CHECK_MSG(g.Until([&](const snd_output_profile_state& s) { return s.change_count == start.change_count + 1u; }),
                    "%s: setting +0 did not switch", k.what);
    }
    SND_REQUIRE(g.Settled());
    for (const std::uint32_t bits : {0x80000000u, 0x00000000u}) {
      const std::uint32_t eventsBefore = eventsUpToMarker();
      const snd_output_profile_state before = g.State();
      SND_CHECK_MSG(g.Ack(g.client->SetValue(OprfCell(kHpRow, k.column, static_cast<std::uint32_t>(ll::ValueType::F32), bits))) ==
                        SND_OK,
                    "%s %08x", k.what, bits);
      SND_CHECK_MSG(cellBits(k.column) == bits, "%s: the cell does not hold %08x", k.what, bits);
      for (int b = 0; b < 8; ++b) {
        g.f.Step();
        const snd_output_profile_state s = g.State();
        SND_CHECK_MSG(s.change_count == before.change_count && (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u,
                      "%s -> %08x, block %d: change_count %u (before %u), flags 0x%x", k.what, bits, b, s.change_count,
                      before.change_count, s.flags);
      }
      SND_CHECK_MSG(eventsUpToMarker() == eventsBefore, "%s -> %08x: an OutputProfile event was posted", k.what, bits);
      SND_CHECK_EQ(g.State().profile, kHpRow);
    }
  }
}

// The order the Client keeps OutputStates in is the order it issued the query seqs: an OutputState
// whose seq this client never issued (a peer's mistake, or a fuzzer) counts as the oldest and does not
// hide the answer to a real query; the answer to a later query replaces the stored one.
SND_TEST(LivelinkV12Compat, OutputStateOfASeqNeverIssuedIsTheOldest) {
  ll::MemoryLink link;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 20));
  ll::Client* c = nullptr;
  SND_REQUIRE_EQ(ll::Client::Create(MemoryClient(link), &c), SND_OK);
  SND_REQUIRE_EQ(c->Start(), SND_OK);
  RawGame game;
  ClientGuard guard{c};  // item 47: destroyed on every way out
  SND_REQUIRE(game.Accept(link.acceptor()));
  const RawGame::Frame* hello = game.WaitFor(MT::Hello);
  SND_REQUIRE(hello != nullptr);
  ll::HelloReply r{};
  r.protocolMajor = 1;
  r.protocolMinor = 2;
  r.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
  r.runtimeBuildHash = kProjectHash;
  SND_REQUIRE(game.Send(MT::HelloReply, &r, sizeof(r), hello->header.seq));
  SND_REQUIRE(c->WaitReady(2000));
  auto stateWith = [](std::uint32_t profile) {
    snd_output_profile_state s{};
    s.struct_size = 96;
    s.profile = profile;
    return s;
  };
  auto latest = [&](std::uint64_t count) -> std::uint32_t {  // the stored profile once `count` states arrived
    SND_CHECK(WaitFor([&] { return c->Sequences().outputStates >= count; }));
    snd_output_profile_state s{};
    return c->LatestOutputState(&s) ? s.profile : 0u;
  };
  const std::uint32_t q1 = c->QueryOutput(false);
  SND_REQUIRE(q1 != 0u);
  // A seq ahead of everything the client issued (serially "newer" than q1), then the real answer.
  snd_output_profile_state s = stateWith(1u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q1 + 1000u));
  SND_CHECK_EQ(latest(1), 1u);  // nothing stored before: kept
  s = stateWith(2u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q1));
  SND_CHECK_EQ(latest(2), 2u);  // the real answer replaces the never-issued one
  snd_output_profile_state got{};
  SND_CHECK(c->WaitOutputState(q1, 2000, &got));
  SND_CHECK_EQ(got.profile, 2u);
  s = stateWith(3u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q1 + 2000u));
  SND_CHECK_EQ(latest(3), 2u);  // and does not hide it afterwards
  const std::uint32_t q2 = c->QueryOutput(false);
  s = stateWith(4u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q2));
  SND_CHECK_EQ(latest(4), 4u);  // a later query's answer replaces it
  s = stateWith(5u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q1));
  SND_CHECK_EQ(latest(5), 4u);  // an older query's answer does not
  guard.Destroy();
}

// Final review, livelink-3: the next seq the client will issue (q1 + 1 right after QueryOutput gave
// q1) is a seq this client never issued as well, so it counts as the oldest (§9.3): after the real
// answer to q1, a state carrying q1 + 1 does not replace it, and the query that then gets q1 + 1 is
// not taken as answered before its own reply comes. No heartbeat Ping takes a seq in between (the
// heartbeat and the timeout are longer than the test), so the next QueryOutput is q1 + 1.
SND_TEST(LivelinkV12Compat, OutputStateOfTheNextSeqIsTheOldest) {
  ll::MemoryLink link;
  SND_REQUIRE(link.Init(snd::base::DefaultAllocator(), 1u << 20));
  ll::ClientDesc cd = MemoryClient(link);
  cd.heartbeatMs = 600000u;
  cd.timeoutMs = 600000u;
  ll::Client* c = nullptr;
  SND_REQUIRE_EQ(ll::Client::Create(cd, &c), SND_OK);
  SND_REQUIRE_EQ(c->Start(), SND_OK);
  RawGame game;
  ClientGuard guard{c};  // item 47: destroyed on every way out
  SND_REQUIRE(game.Accept(link.acceptor()));
  const RawGame::Frame* hello = game.WaitFor(MT::Hello);
  SND_REQUIRE(hello != nullptr);
  ll::HelloReply r{};
  r.protocolMajor = 1;
  r.protocolMinor = 2;
  r.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
  r.runtimeBuildHash = kProjectHash;
  SND_REQUIRE(game.Send(MT::HelloReply, &r, sizeof(r), hello->header.seq));
  SND_REQUIRE(c->WaitReady(2000));
  auto stateWith = [](std::uint32_t profile) {
    snd_output_profile_state s{};
    s.struct_size = 96;
    s.profile = profile;
    return s;
  };
  auto latest = [&](std::uint64_t count) -> std::uint32_t {  // the stored profile once `count` states arrived
    SND_CHECK(WaitFor([&] { return c->Sequences().outputStates >= count; }));
    snd_output_profile_state s{};
    return c->LatestOutputState(&s) ? s.profile : 0u;
  };
  const std::uint32_t q1 = c->QueryOutput(false);
  SND_REQUIRE(q1 != 0u);
  snd_output_profile_state s = stateWith(1u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q1));
  SND_CHECK_EQ(latest(1), 1u);
  s = stateWith(2u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q1 + 1u));
  SND_CHECK_EQ(latest(2), 1u);  // still the real answer
  const std::uint32_t q2 = c->QueryOutput(false);
  SND_REQUIRE_EQ(q2, q1 + 1u);
  snd_output_profile_state got{};
  SND_CHECK(!c->WaitOutputState(q2, 50, &got));  // q2 is not answered yet
  s = stateWith(3u);
  SND_REQUIRE(game.Send(MT::OutputState, &s, sizeof(s), q2));
  SND_CHECK_EQ(latest(3), 3u);
  SND_CHECK(c->WaitOutputState(q2, 2000, &got));
  SND_CHECK_EQ(got.profile, 3u);
  guard.Destroy();
}

// Round 2, item 22 (review livelink-tool-2): whether a state's seq was issued is decided when the state
// arrives. A state carrying a seq the client had not issued then is kept only while nothing is stored, is
// replaced by any state whose seq was issued at its arrival (whatever the ages) and never answers
// WaitOutputState; LatestOutputState still reads it. (a) the next seq, sent before the first QueryOutput;
// (b) a seq three ahead, then QueryOutput and three ReadCells (so that the early seq is issued by then),
// then the real answer to the query; (c) as (a) with the state arriving during the handshake. The
// heartbeat and the timeout are longer than the test, so no Ping takes a seq.
namespace {
struct SeqRig {
  ll::MemoryLink link;
  ll::Client* c = nullptr;
  RawGame game;
  std::uint32_t lastSeq = 0;  // the largest seq the client sent so far
  ~SeqRig() { ll::Client::Destroy(c); }
  bool Open(const std::function<void(RawGame&, std::uint32_t)>& beforeReply = {}) {
    if (!link.Init(snd::base::DefaultAllocator(), 1u << 20)) return false;
    ll::ClientDesc cd = MemoryClient(link);
    cd.heartbeatMs = 600000u;
    cd.timeoutMs = 600000u;
    if (ll::Client::Create(cd, &c) != SND_OK || c->Start() != SND_OK) return false;
    if (!game.Accept(link.acceptor())) return false;
    const RawGame::Frame* hello = game.WaitFor(MT::Hello);
    if (hello == nullptr) return false;
    lastSeq = hello->header.seq;
    if (beforeReply) beforeReply(game, lastSeq);
    ll::HelloReply r{};
    r.protocolMajor = 1;
    r.protocolMinor = 2;
    r.status = static_cast<std::uint32_t>(ll::HelloStatus::Accepted);
    r.runtimeBuildHash = kProjectHash;
    if (!game.Send(MT::HelloReply, &r, sizeof(r), hello->header.seq) || !c->WaitReady(2000)) return false;
    game.Pump(100);  // whatever the client sends on Ready
    for (const RawGame::Frame& f : game.frames) lastSeq = std::max(lastSeq, f.header.seq);
    game.frames.clear();
    return true;
  }
  bool SendState(std::uint32_t profile, std::uint32_t seq) {
    snd_output_profile_state s{};
    s.struct_size = 96;
    s.profile = profile;
    return game.Send(MT::OutputState, &s, sizeof(s), seq);
  }
  std::uint32_t Latest(std::uint64_t count, std::uint32_t* replySeq = nullptr) {
    SND_CHECK(WaitFor([&] { return c->Sequences().outputStates >= count; }));
    snd_output_profile_state s{};
    return c->LatestOutputState(&s, replySeq) ? s.profile : 0u;
  }
};
}  // namespace

SND_TEST(LivelinkV12Compat, StateOfASeqNotIssuedAtArrivalNeverAnswersAQuery) {
  {  // (a)
    SeqRig r;
    SND_REQUIRE(r.Open());
    const std::uint32_t next = r.lastSeq + 1u;
    SND_REQUIRE(r.SendState(1u, next));
    SND_CHECK_EQ(r.Latest(1), 1u);  // nothing stored before: kept, readable
    const std::uint32_t q1 = r.c->QueryOutput(false);
    SND_REQUIRE_EQ(q1, next);
    snd_output_profile_state got{};
    SND_CHECK_MSG(!r.c->WaitOutputState(q1, 50, &got), "(a) the early state answered q1");
    SND_REQUIRE(r.SendState(2u, q1));
    SND_CHECK_EQ(r.Latest(2), 2u);
    SND_CHECK(r.c->WaitOutputState(q1, 2000, &got));
    SND_CHECK_EQ(got.profile, 2u);
  }
  {  // (b)
    SeqRig r;
    SND_REQUIRE(r.Open());
    const std::uint32_t ahead = r.lastSeq + 3u;
    SND_REQUIRE(r.SendState(1u, ahead));
    SND_CHECK_EQ(r.Latest(1), 1u);
    const std::uint32_t q1 = r.c->QueryOutput(false);
    SND_REQUIRE_EQ(q1, r.lastSeq + 1u);
    ll::SetValue cell{};
    cell.chunk = bf::chunk::OPRF;
    cell.column = bf::col::OPRF_id;
    cell.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
    for (int i = 0; i < 3; ++i) SND_REQUIRE(r.c->ReadCell(cell, false) != 0u);  // `ahead` is issued now
    SND_REQUIRE(r.SendState(2u, q1));
    std::uint32_t replySeq = 0;
    SND_CHECK_EQ(r.Latest(2, &replySeq), 2u);  // the real answer, although q1 is older than `ahead`
    SND_CHECK_EQ(replySeq, q1);
    snd_output_profile_state got{};
    SND_CHECK(r.c->WaitOutputState(q1, 2000, &got));
    SND_CHECK_EQ(got.profile, 2u);
  }
  {  // (c)
    SeqRig r;
    std::uint32_t early = 0;
    SND_REQUIRE(r.Open([&](RawGame& g, std::uint32_t helloSeq) {
      early = helloSeq + 1u;
      snd_output_profile_state s{};
      s.struct_size = 96;
      s.profile = 1u;
      SND_REQUIRE(g.Send(MT::OutputState, &s, sizeof(s), early));
    }));
    SND_REQUIRE(WaitFor([&] { return r.c->Sequences().outputStates >= 1u; }));
    const std::uint32_t q1 = r.c->QueryOutput(false);
    SND_REQUIRE_EQ(q1, early);
    snd_output_profile_state got{};
    SND_CHECK_MSG(!r.c->WaitOutputState(q1, 50, &got), "(c) the state of the handshake answered q1");
    SND_REQUIRE(r.SendState(2u, q1));
    SND_CHECK_EQ(r.Latest(2), 2u);
    SND_CHECK(r.c->WaitOutputState(q1, 2000, &got));
    SND_CHECK_EQ(got.profile, 2u);
  }
}

// Round 2, item 43 (review code-2, code-3, indep-5): the clauses of the rule of item 22 that the test above does
// not pin. (a) A state of a seq not issued is kept only while nothing is stored: a second one is not kept.
// (b) seq 0 is never issued: a state of seq 0 is not kept while a not-issued state is stored; while nothing is
// stored it is kept, never answers a query, a second one is not kept, and the real answer replaces it and
// answers the wait.
SND_TEST(LivelinkV12Compat, StatesOfSeqsNotIssuedAndOfSeqZeroAreTheOldest) {
  {  // (a)
    SeqRig r;
    SND_REQUIRE(r.Open());
    const std::uint32_t far = r.lastSeq + 5u;
    SND_REQUIRE(r.SendState(1u, far));
    std::uint32_t replySeq = 0;
    SND_CHECK_EQ(r.Latest(1, &replySeq), 1u);
    SND_CHECK_EQ(replySeq, far);
    SND_REQUIRE(r.SendState(2u, far + 1u));
    SND_CHECK_MSG(r.Latest(2, &replySeq) == 1u, "(a) a second state of a seq not issued replaced the first");
    SND_CHECK_EQ(replySeq, far);
  }
  {  // (b) seq 0 while a not-issued state is stored
    SeqRig r;
    SND_REQUIRE(r.Open());
    const std::uint32_t far = r.lastSeq + 5u;
    SND_REQUIRE(r.SendState(1u, far));
    SND_CHECK_EQ(r.Latest(1), 1u);
    SND_REQUIRE(r.SendState(2u, 0u));
    std::uint32_t replySeq = 0;
    SND_CHECK_MSG(r.Latest(2, &replySeq) == 1u, "(b) a state of seq 0 replaced a stored one");
    SND_CHECK_EQ(replySeq, far);
  }
  {  // (b) seq 0 while nothing is stored
    SeqRig r;
    SND_REQUIRE(r.Open());
    SND_REQUIRE(r.SendState(1u, 0u));
    std::uint32_t replySeq = 7u;
    SND_CHECK_EQ(r.Latest(1, &replySeq), 1u);  // kept, readable
    SND_CHECK_EQ(replySeq, 0u);
    const std::uint32_t q1 = r.c->QueryOutput(false);
    SND_REQUIRE(q1 != 0u);
    snd_output_profile_state got{};
    SND_CHECK_MSG(!r.c->WaitOutputState(q1, 50, &got), "(b) the state of seq 0 answered q1");
    SND_REQUIRE(r.SendState(3u, 0u));
    SND_CHECK_MSG(r.Latest(2, &replySeq) == 1u, "(b) a second state of seq 0 replaced the first");
    SND_REQUIRE(r.SendState(4u, q1));
    SND_CHECK_EQ(r.Latest(3, &replySeq), 4u);
    SND_CHECK_EQ(replySeq, q1);
    SND_CHECK(r.c->WaitOutputState(q1, 2000, &got));
    SND_CHECK_EQ(got.profile, 4u);
  }
}

// Round 2, item 43 (c): the wrap of the 32-bit seq, reached with Client::SetNextSeqForTesting. (c1) A query
// issued just before the counter wraps and answered after it wrapped answers WaitOutputState. (c2) After the
// wrap, with a real answer stored, a state that carries the seq the client would issue next is not kept (it is
// the oldest). (c3) seq 0 is skipped at the wrap: the frame after 0xFFFFFFFF takes seq 1.
SND_TEST(LivelinkV12Compat, OutputStateOrderAcrossTheWrapOfTheSeq) {
  SeqRig r;
  SND_REQUIRE(r.Open());
  ll::SetValue cell{};
  cell.chunk = bf::chunk::OPRF;
  cell.column = bf::col::OPRF_id;
  cell.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
  r.c->SetNextSeqForTesting(0xFFFFFFFFu);
  const std::uint32_t q1 = r.c->QueryOutput(false);
  SND_REQUIRE_EQ(q1, 0xFFFFFFFFu);
  const std::uint32_t after = r.c->ReadCell(cell, false);
  SND_CHECK_MSG(after == 1u, "(c3) the frame after 0xFFFFFFFF took seq %u", after);  // 0 is skipped
  const RawGame::Frame* qf = r.game.WaitFor(MT::QueryOutput);
  SND_REQUIRE(qf != nullptr);
  SND_CHECK_EQ(qf->header.seq, 0xFFFFFFFFu);
  const RawGame::Frame* rf = r.game.WaitFor(MT::ReadCell);
  SND_REQUIRE(rf != nullptr);
  SND_CHECK_MSG(rf->header.seq == 1u, "(c3) the game received the next frame with seq %u", rf->header.seq);
  // (c1) the answer to q1 arrives after the wrap.
  SND_REQUIRE(r.SendState(1u, q1));
  snd_output_profile_state got{};
  SND_CHECK_MSG(r.c->WaitOutputState(q1, 2000, &got), "(c1) the answer to the query issued before the wrap did not answer it");
  SND_CHECK_EQ(got.profile, 1u);
  // (c2) a real answer to a query issued after the wrap, then a state with the next seq.
  const std::uint32_t q2 = r.c->QueryOutput(false);
  SND_REQUIRE_EQ(q2, 2u);
  SND_REQUIRE(r.SendState(2u, q2));
  std::uint32_t replySeq = 0;
  SND_CHECK_EQ(r.Latest(2, &replySeq), 2u);
  SND_CHECK_EQ(replySeq, q2);
  SND_REQUIRE(r.SendState(3u, q2 + 1u));  // the seq the client would issue next
  SND_CHECK_MSG(r.Latest(3, &replySeq) == 2u, "(c2) the state of the next seq replaced the real answer");
  SND_CHECK_EQ(replySeq, q2);
  SND_CHECK(r.c->WaitOutputState(q2, 2000, &got));
  SND_CHECK_EQ(got.profile, 2u);
}

// Round 2, item 50: after the wrap, seq 0 is still never issued. A state of seq 0 that arrives right after the
// wrap does not replace the stored answer to the query issued just before it (with `wrapped ||` taken in front of
// `seq != 0u` it would: AgeOf(0) is younger than that answer's age).
SND_TEST(LivelinkV12Compat, StateOfSeqZeroAfterTheWrapIsNotIssued) {
  SeqRig r;
  SND_REQUIRE(r.Open());
  ll::SetValue cell{};
  cell.chunk = bf::chunk::OPRF;
  cell.column = bf::col::OPRF_id;
  cell.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
  r.c->SetNextSeqForTesting(0xFFFFFFFFu);
  const std::uint32_t q1 = r.c->QueryOutput(false);
  SND_REQUIRE_EQ(q1, 0xFFFFFFFFu);
  SND_REQUIRE_EQ(r.c->ReadCell(cell, false), 1u);  // after the wrap
  SND_REQUIRE(r.SendState(1u, q1));
  snd_output_profile_state got{};
  SND_REQUIRE(r.c->WaitOutputState(q1, 2000, &got));
  SND_REQUIRE_EQ(got.profile, 1u);
  SND_REQUIRE(r.SendState(2u, 0u));
  std::uint32_t replySeq = 0;
  SND_CHECK_MSG(r.Latest(2, &replySeq) == 1u, "a state of seq 0 after the wrap replaced the answer to q1");
  SND_CHECK_EQ(replySeq, q1);
}

// Round 2, item 51: (e) a state that carries the stored, issued seq again replaces the stored one (with `<` in
// place of `<=` it would be dropped); (f) WaitOutputState(0) is no query: false after the timeout even with an
// issued state stored (without `if (seq != 0u)` it would be true).
SND_TEST(LivelinkV12Compat, TheSameSeqAgainReplacesAndSeqZeroIsNoQuery) {
  SeqRig r;
  SND_REQUIRE(r.Open());
  const std::uint32_t q = r.c->QueryOutput(false);
  SND_REQUIRE(q != 0u);
  SND_REQUIRE(r.SendState(1u, q));
  std::uint32_t replySeq = 0;
  SND_CHECK_EQ(r.Latest(1, &replySeq), 1u);
  SND_CHECK_EQ(replySeq, q);
  SND_REQUIRE(r.SendState(2u, q));  // the same seq, another payload
  SND_CHECK_MSG(r.Latest(2, &replySeq) == 2u, "(e) a second state of the stored seq was dropped");
  SND_CHECK_EQ(replySeq, q);
  snd_output_profile_state got{};
  SND_CHECK(r.c->WaitOutputState(q, 2000, &got));
  SND_CHECK_EQ(got.profile, 2u);
  SND_CHECK_MSG(!r.c->WaitOutputState(0u, 50, &got), "(f) WaitOutputState(0) answered");
}
