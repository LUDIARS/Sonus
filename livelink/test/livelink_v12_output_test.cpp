// Protocol 1.2 (WP-10, D-235): the constants, the OverrideOutput / QueryOutput / OutputState
// messages end to end with a real core System, the command rules of the ApplySnapshot variants 2..4
// and of LiveOverride{OutputDevice} (checked against core's applier and against what the recorder
// writes), live OPRF cells, version compatibility both ways and a frame fuzz of the new messages.
//
// Expected values come from the protocol (livelink_protocol.hpp, livelink-protocol.md §9), the
// command layout (commands.hpp, D-229) and the selection rules (FINAL §1, built-ins: headphones ->
// binaural, built-in speaker -> COMPACT_SPEAKER, HDMI -> TELEVISION), never from the implementation.
#include <cmath>
#include <cstddef>
#include <limits>
#include <random>

#include "livelink_v12_common.hpp"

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
    ll::Client::Destroy(c);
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
