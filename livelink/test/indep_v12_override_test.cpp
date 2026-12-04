// Independent tests, protocol 1.2 (WP-10, indep_v12): the life cycle of the device override
// (livelink-protocol.md §9.2; CONTRACTS.md D-235; FINAL seam S12; STATUS.md §5, the counting rule of
// change_count). The game renders block by block on the test thread; every wait is for an observable.
#include <cstdint>
#include <vector>

#include "indep_v12_common.hpp"

namespace {

using namespace v12;
using indep::Tool;

struct Game {
  Fixture f;
  explicit Game(const snd_config& c = Cfg(), ll::ServerDesc sd = {}) : f(Hooks::Live, c) {
    f.Load(V12Bank(), "a.sndb");
    f.StartServer(sd);
  }
  snd_output_profile_state S() const { return State(f); }
  // Renders until no transition is running (the state of the last block).
  bool Settle() {
    return Until(f, [&] { return !Has(S(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING); });
  }
};

bool Overridden(const snd_output_profile_state& s) { return Has(s, SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE); }

}  // namespace

// §9.2: while enabled the selection is AUTO for the pretended device; the state says LIVE_OVERRIDE, the device
// fields are the pretended device, `mode` stays the game's own; enable = 0 restores the game's own selection.
SND_TEST(IndepV12Override, PretendedDeviceInAutoAndRemoval) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(g.Settle());
  const snd_output_profile_state own = g.S();
  SND_CHECK_EQ(own.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK(!Overridden(own));
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return Overridden(g.S()); }));
  snd_output_profile_state s = g.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_AUTO);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(s.profile, kHp);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_ANALOG);
  SND_CHECK_EQ(s.device_layout, SND_SPEAKER_LAYOUT_STEREO);
  SND_CHECK_EQ(s.device_channels, 2u);
  SND_CHECK_EQ(s.spatial_requested, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(s.latency_policy, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET);
  SND_CHECK_NEAR(s.latency_offset_seconds, 0.020, 1e-6);
  // The query over the link reports the same.
  SND_REQUIRE(g.Settle());
  const std::uint32_t q = t.c->QueryOutput();
  snd_output_profile_state got{};
  SND_REQUIRE(t.c->WaitOutputState(q, 20000, &got));
  SND_CHECK(SameState(got, g.S()));
  SND_CHECK(Overridden(got));
  // enable = 0 removes it.
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(Ov(0, 0, 0, 0, 0, 0), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return !Overridden(g.S()); }));
  SND_REQUIRE(g.Settle());
  s = g.S();
  SND_CHECK_EQ(s.source, own.source);
  SND_CHECK_EQ(s.profile, own.profile);
  SND_CHECK_EQ(s.device_kind, own.device_kind);
  SND_CHECK_EQ(s.spatial_effective, own.spatial_effective);
}

// §9.2: "ゲーム自身のモード（AUTO / MANUAL / OFF）にかかわらず" — in mode OFF and in MANUAL the override selects as
// AUTO for its device while `mode` stays the game's; after removal the game's own mode decides again.
SND_TEST(IndepV12Override, OverrideWinsOverOffAndManual) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(Speaker(g.f) == SND_OK);
  SND_REQUIRE(g.f.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_OFF) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().mode == SND_OUTPUT_PROFILE_OFF; }));
  SND_REQUIRE(g.Settle());
  SND_CHECK_EQ(g.S().source, SND_OUTPUT_PROFILE_SOURCE_NONE);
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return Overridden(g.S()); }));
  snd_output_profile_state s = g.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_OFF);
  SND_CHECK_EQ(s.profile, kHp);
  SND_CHECK_EQ(s.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  // The game changes its own mode while overridden: shown, but the selection stays the override's.
  SND_REQUIRE(g.f.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().mode == SND_OUTPUT_PROFILE_MANUAL; }));
  s = g.S();
  SND_CHECK(Overridden(s));
  SND_CHECK_EQ(s.profile, kHp);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
  SND_REQUIRE(g.f.sys->SetOutputProfileMode(SND_OUTPUT_PROFILE_AUTO) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().mode == SND_OUTPUT_PROFILE_AUTO; }));
  SND_CHECK_EQ(g.S().profile, kHp);
  SND_REQUIRE(g.f.sys->SelectOutputProfile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().mode == SND_OUTPUT_PROFILE_MANUAL; }));
  // Removal: MANUAL with the built-in speaker kind picks SpkRow.
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(Ov(0, 0, 0, 0, 0, 0), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return !Overridden(g.S()); }));
  s = g.S();
  SND_CHECK_EQ(s.mode, SND_OUTPUT_PROFILE_MANUAL);
  SND_CHECK_EQ(s.profile, kSpk);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
}

// §9.2: one device override at a time, matched by kind only (the later replaces the earlier); enable = 0 removes it
// whatever profile id the enabling message carried; a forced id selects that row whatever the device.
SND_TEST(IndepV12Override, OneEntryLastWinsAndRemovalIgnoresTheId) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(kForced), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kForced; }));
  snd_output_profile_state s = g.S();
  SND_CHECK(Overridden(s));
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);  // the pretended device, the forced row
  SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK_EQ(s.stage_amount, 0.25f);
  SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND));
  // Second enable, other id: replaces the first.
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(0), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
  // Third, other device and id: replaces again.
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(SpkOverride(kForced), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] {
    const auto x = g.S();
    return x.profile == kForced && x.device_kind == SND_DEVICE_KIND_BUILTIN_SPEAKER;
  }));
  // Removal with an id no enable used: nothing of any override is left.
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(Ov(0, 0, 0, 0, 0, 0x12345678u), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return !Overridden(g.S()); }));
  SND_REQUIRE(Barrier(t));
  SND_REQUIRE(g.Settle());
  s = g.S();
  SND_CHECK(!Overridden(s));
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_UNKNOWN);
  SND_CHECK(s.profile != kHp && s.profile != kForced);
}

// §9.2: a profile id that no bank holds sets MANUAL_NOT_FOUND and selects by the pretended device.
SND_TEST(IndepV12Override, UnknownForcedIdFallsBackToTheDevice) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(HashId("NoSuchRow")), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return Overridden(g.S()); }));
  const snd_output_profile_state s = g.S();
  SND_CHECK(Has(s, SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND));
  SND_CHECK_EQ(s.profile, kHp);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_HEADPHONES);
}

// §9.2: the game's own device reports are remembered during the override and used after its removal.
SND_TEST(IndepV12Override, OwnDeviceReportsAreKeptForAfterwards) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(Headphones(g.f) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(SpkOverride(), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kSpk; }));
  // Reports during the override do not show.
  SND_REQUIRE(Dev(g.f, SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2) == SND_OK);
  SND_REQUIRE(Headphones(g.f) == SND_OK);
  SND_REQUIRE(Dev(g.f, SND_DEVICE_KIND_VIRTUAL, SND_DEVICE_TRANSPORT_VIRTUAL, SND_SPEAKER_LAYOUT_STEREO, 2) == SND_OK);
  SND_REQUIRE(Barrier(t));
  snd_output_profile_state s = g.S();
  SND_CHECK(Overridden(s));
  SND_CHECK_EQ(s.profile, kSpk);
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_BUILTIN_SPEAKER);
  // After removal the latest own report (VIRTUAL) decides.
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(Ov(0, 0, 0, 0, 0, 0), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return !Overridden(g.S()); }));
  s = g.S();
  SND_CHECK_EQ(s.device_kind, SND_DEVICE_KIND_VIRTUAL);
  SND_CHECK_EQ(s.device_transport, SND_DEVICE_TRANSPORT_VIRTUAL);
  SND_CHECK_EQ(s.profile, kForced);  // Forced's kindMask is the VIRTUAL bit
}

// §9.2: ClearOverrides removes the device override too, also in the middle of its transition; the transition
// runs like any switch (TRANSITIONING) and the sound stays finite. STATUS.md §5: each switch counts once.
SND_TEST(IndepV12Override, ClearOverridesDuringATransition) {
  // The longest transition the config allows (10 s = 1875 blocks), so that the ClearOverrides lands inside it
  // however slowly the live link thread runs.
  Game g(Cfg(SND_OUTPUT_PROFILE_AUTO, 16, SND_BINAURAL_QUALITY_PINNA, 10000.0f));
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  PlayScene(g.f);
  SND_REQUIRE(Speaker(g.f) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kSpk; }));
  SND_REQUIRE(g.Settle());
  const std::uint32_t count0 = g.S().change_count;
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] {
    const auto s = g.S();
    return Overridden(s) && Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
  }));
  SND_CHECK_NEAR(g.S().transition_seconds, 10.0, 1e-6);  // HpRow does not author a transition: the config's 10 s
  SND_CHECK_EQ(g.S().change_count, count0 + 1u);
  SND_REQUIRE(Has(g.S(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));  // still inside the override's transition
  const std::uint32_t clear = t.c->ClearOverrides(true);
  SND_REQUIRE(Until(g.f, [&] { return !Overridden(g.S()); }));
  snd_output_profile_state s = g.S();
  SND_CHECK_EQ(t.Ack(clear), SND_OK);
  SND_CHECK_EQ(s.profile, kSpk);
  SND_CHECK(Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
  SND_CHECK_EQ(s.change_count, count0 + 2u);
  SND_REQUIRE(g.Settle());
  s = g.S();
  SND_CHECK_EQ(s.profile, kSpk);
  SND_CHECK_EQ(s.change_count, count0 + 2u);
  for (float x : g.f.all) SND_REQUIRE(std::isfinite(x));
}

// STATUS.md §5 (three classes), over the live link: an override that leads to the profile already applied is a
// restatement (state re-published with LIVE_OVERRIDE, no transition, change_count unchanged).
SND_TEST(IndepV12Override, SameProfileThroughTheOverrideIsNotASwitch) {
  Game g;
  Tool t(g.f);
  SND_REQUIRE(t.Ready());
  SND_REQUIRE(Headphones(g.f) == SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return g.S().profile == kHp; }));
  SND_REQUIRE(g.Settle());
  const snd_output_profile_state before = g.S();
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return Overridden(g.S()); }));
  for (int i = 0; i < 3; ++i) {
    g.f.Step();
    const snd_output_profile_state s = g.S();
    SND_CHECK(!Has(s, SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
    SND_CHECK_EQ(s.change_count, before.change_count);
    SND_CHECK_EQ(s.profile, kHp);
    SND_CHECK_EQ(s.transition_seconds, before.transition_seconds);
  }
  // Removal back to the same profile: again no switch.
  SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(Ov(0, 0, 0, 0, 0, 0), true)), SND_OK);
  SND_REQUIRE(Until(g.f, [&] { return !Overridden(g.S()); }));
  SND_CHECK_EQ(g.S().change_count, before.change_count);
  SND_CHECK(!Has(g.S(), SND_OUTPUT_PROFILE_FLAG_TRANSITIONING));
}

// §9.2 / §1: a disconnect keeps the override unless the session asked for revertOnDisconnect.
SND_TEST(IndepV12Override, DisconnectKeepsOrRevertsByTheSessionRule) {
  for (bool revert : {false, true}) {
    ll::ServerDesc sd;
    sd.revertOnDisconnect = revert;
    Game g(Cfg(), sd);
    {
      ll::ClientDesc d = lltest::MemoryClient(g.f.link);
      d.autoReconnect = false;
      Tool t(g.f, d);
      SND_REQUIRE(t.Ready());
      SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(), true)), SND_OK);
      SND_REQUIRE(Until(g.f, [&] { return Overridden(g.S()); }));
      t.c->Disconnect();
      SND_REQUIRE(Until(g.f, [&] { return !g.f.server->Connected(); }));
    }
    if (revert) {
      SND_CHECK_MSG(Until(g.f, [&] { return !Overridden(g.S()); }), "revertOnDisconnect left the device override");
    } else {
      // A new session's barrier: whatever the disconnect recorded has been applied by then.
      Tool t2(g.f);
      SND_REQUIRE(t2.Ready());
      SND_REQUIRE(Barrier(t2));
      SND_CHECK_MSG(Overridden(g.S()), "the device override did not survive the disconnect");
      SND_CHECK_EQ(g.S().profile, kHp);
    }
  }
}

// §9.2 / D-235: "同時に 1 つ … ライブリンクの開始時の状態の記録も同じ". Two enables with different profile ids leave
// one device override in a recording's start state (the later one); enable = 0 with yet another id leaves none.
SND_TEST(IndepV12Override, RecordingStartStateHoldsOneDeviceOverride) {
  for (bool removeFirst : {false, true}) {
    Game g;
    Tool t(g.f);
    SND_REQUIRE(t.Ready());
    SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(HpOverride(kForced), true)), SND_OK);
    SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(SpkOverride(0), true)), SND_OK);
    if (removeFirst) SND_CHECK_EQ(t.Ack(t.c->OverrideOutput(Ov(0, 0, 0, 0, 0, 0x777u), true)), SND_OK);
    SND_REQUIRE(Barrier(t));
    // The record ring has one consumer: stop the server (no revertOnDisconnect: the override stays, §9.2) and read
    // the ring here.
    g.f.StopServer();
    g.f.rt->RequestRecording(true);
    SND_REQUIRE(Until(g.f, [&] { return g.f.rt->Recording(); }));
    g.f.Step();
    std::vector<std::uint8_t> rec;
    Drain(g.f, rec);
    ll::RecordReader rr(rec.data(), rec.size());
    ll::RecordItem it;
    bool begin = false;
    std::vector<ll::RecordOverride> dev;
    while (rr.Next(&it)) {
      if (ll::IsKind(it, ll::kRecordBegin)) begin = true;
      if (ll::IsKind(it, ll::kRecordOverride) &&
          it.override_.overrideKind == static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice))
        dev.push_back(it.override_);
    }
    SND_REQUIRE(begin);
    if (removeFirst) {
      SND_CHECK_MSG(dev.empty(), "%zu OutputDevice overrides after enable = 0", dev.size());
    } else {
      SND_REQUIRE_EQ(dev.size(), 1u);
      SND_CHECK_EQ(dev[0].id, 0u);
      SND_CHECK_EQ(dev[0].value, cmd::PackOutputDevice(SND_DEVICE_KIND_BUILTIN_SPEAKER, SND_DEVICE_TRANSPORT_BUILTIN,
                                                       SND_SPEAKER_LAYOUT_STEREO, 2));
    }
  }
}
