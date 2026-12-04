// Independent tests of the WP-03 review fixes (24418cd: R-1, R-2; ffb5c14: the Apple lost state, R-5,
// the property-only re-read of windows-1), written from the documents and the orchestrator's recorded
// decisions, and from the declarations and comments of the two logic headers only (not from the
// bodies of the logic functions, nor from os_glue_logic_test.cpp, nor from the fixer's decision
// tables in reports/WP-03.md).
//
// Sources of the expected values:
//  [d1]..[d6] spec/handoff/device-adaptive-audio/STATUS.md section 5, "03（WASAPI・macOS・iOS）の反証の
//          結果", the orchestrator's decisions 1 to 6 (the specification of the new behaviour)
//  [r1] [r2] [r5] the same file, "03（WASAPI・macOS・iOS）の独立テストで分かったこと", R-1, R-2, R-5
//  [ch1]   the same file, "子セッションの判断 ... (1) 媒体のサービスを失っている間の理由 7 は Ignore",
//          accepted by the orchestrator
//  [d63]   spec/interface/CONTRACTS.md D-63 (Core Audio / iOS: route change -> CHANGED / LOST by reason,
//          media server reset -> LOST then rebuild and CHANGED; "張り替えに失敗したら LOST";
//          reopenOnLoss: re-open the same device)
//  [d226]  spec/interface/CONTRACTS.md D-226 as extended in ffb5c14 ("infoRefreshMaxNs に数えるのは、
//          動いているストリームでの読み直しだけ")
//  [d221]  spec/interface/CONTRACTS.md D-221 (BLUETOOTH and EXTERNAL_DAC are connection classes; the
//          form is unknown; never filled by a guess)
//  [s2]    FINAL.md section 2, seam S2 (publish only after the open / re-open succeeded, before the
//          CHANGED that announces it; infoRefreshMaxNs = "longest endpoint re-read on a running stream")
//  [wp03]  spec/handoff/device-adaptive-audio/wp/WP-03-platform-os-glue.md
//  [wp02]  spec/handoff/device-adaptive-audio/wp/WP-02-platform-device-core.md, design 4, Windows rows
//  [sp]    platform/src/common/stream_policy.hpp, RouteChangeEvent: the AVAudioSessionRouteChangeReason
//          values the documents name (0 Unknown, 1 NewDeviceAvailable, 2 OldDeviceUnavailable,
//          3 CategoryChange, 4 Override, 6 WakeFromSleep, 7 NoSuitableRouteForCategory,
//          8 RouteConfigurationChange)
// The glue models below are built from the decisions (the order of the steps is the one decision 1
// and the header comment of MacEventPlan give); they are not copies of the glue. Nothing here runs an
// OS API: whether the Apple and Windows glue call the plans this way is reviewed, not tested.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "apple/endpoint_logic.hpp"
#include "common/device_kind.hpp"
#include "snd/platform/device_info.hpp"
#include "snd/test/test.hpp"
#include "snd/types.h"
#include "windows/wasapi_endpoint_logic.hpp"

using namespace snd::platform;
using namespace snd::platform::detail;
namespace wl = snd::platform::detail::wasapi;
namespace al = snd::platform::detail::coreaudio;
using al::AppleLostState;
using al::IosRouteAction;
using al::MacDiedAction;
using al::MacEventPlan;

namespace {

const char* ActionName(IosRouteAction a) noexcept {
  switch (a) {
    case IosRouteAction::Ignore:
      return "Ignore";
    case IosRouteAction::LostOnly:
      return "LostOnly";
    case IosRouteAction::Reinit:
      return "Reinit";
    case IosRouteAction::Refresh:
      return "Refresh";
  }
  return "?";
}

// The three lost states the decisions name: not lost, cause (i) gone, cause (ii) unit failed [d1].
constexpr AppleLostState kNotLost{false, false};
constexpr AppleLostState kGone{true, false};
constexpr AppleLostState kUnitFailed{true, true};
constexpr AppleLostState kStates[] = {kNotLost, kGone, kUnitFailed};

bool SameState(AppleLostState a, AppleLostState b) noexcept { return a.lost == b.lost && a.unitFailed == b.unitFailed; }

// Every reason [sp] names, the one value between them it does not name (5), one above the last named
// one (9), and far above (100, 0xFFFFFFFF).
constexpr std::uint32_t kReasons[] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 100u, 0xFFFFFFFFu};
constexpr std::uint32_t kNoSuitableRoute = 7u;

// ---- item 1: PlanIosRouteChange (R-1, decision 1) ----------------------------------------------

// The expected plan, from the documents only:
//  - media services lost (cause i): "その間の ... 経路の通知は、イベントも公開も出さない" [d1] -> Ignore,
//    also for reason 7 [ch1]; cause (i) replaces cause (ii) [d1], so unitFailed does not matter;
//  - reason 7: "理由 7 では、どちらの枝でも、チャンネルを切り替えず公開せず LOST" [r1] -> LostOnly;
//  - unit failed (cause ii): "理由 7 以外の経路の変化（iOS）で、チャンネル数が同じでもユニットを初期化し
//    直す" [d1] -> Reinit;
//  - otherwise "979a121 と同じ「切り替え / 読み直し」" [r1 直しの経過]: a changed count re-initialises
//    (the channel switch, D-63 "経路が変わったときにクライアント形式を張り替える"), else Refresh.
IosRouteAction ExpectedIosPlan(std::uint32_t reason, bool mediaLost, bool unitFailed, bool channelsDiffer) noexcept {
  if (mediaLost) return IosRouteAction::Ignore;
  if (reason == kNoSuitableRoute) return IosRouteAction::LostOnly;
  if (unitFailed || channelsDiffer) return IosRouteAction::Reinit;
  return IosRouteAction::Refresh;
}

SND_TEST(IndepOsGlueFixIos, RoutePlanForEveryReasonAndState) {
  int rows = 0;
  for (std::uint32_t reason : kReasons) {
    for (int m = 0; m < 2; ++m) {
      for (int u = 0; u < 2; ++u) {
        for (int c = 0; c < 2; ++c) {
          const bool mediaLost = m != 0, unitFailed = u != 0, differ = c != 0;
          const IosRouteAction got = al::PlanIosRouteChange(reason, mediaLost, unitFailed, differ);
          const IosRouteAction want = ExpectedIosPlan(reason, mediaLost, unitFailed, differ);
          SND_CHECK_MSG(got == want, "reason %u mediaLost %d unitFailed %d differ %d: %s, expected %s",
                        static_cast<unsigned>(reason), m, u, c, ActionName(got), ActionName(want));
          ++rows;
        }
      }
    }
  }
  SND_CHECK_EQ(rows, 12 * 8);
}

SND_TEST(IndepOsGlueFixIos, ReasonSevenNeverSwitchesNorPublishes) {
  // [r1] reason 7: no channel switch, no publish, in both branches; [ch1] while the media services are
  // lost not even the LOST (it was posted when they were lost).
  for (int u = 0; u < 2; ++u) {
    for (int c = 0; c < 2; ++c) {
      const IosRouteAction healthy = al::PlanIosRouteChange(kNoSuitableRoute, false, u != 0, c != 0);
      SND_CHECK_MSG(healthy == IosRouteAction::LostOnly, "unitFailed %d differ %d: %s", u, c, ActionName(healthy));
      const IosRouteAction gone = al::PlanIosRouteChange(kNoSuitableRoute, true, u != 0, c != 0);
      SND_CHECK_MSG(gone == IosRouteAction::Ignore, "gone, unitFailed %d differ %d: %s", u, c, ActionName(gone));
    }
  }
  // The pure "is this reason a LOST" stays exactly reason 7 [sp].
  for (std::uint32_t reason : kReasons) SND_CHECK_EQ(al::IosRouteChangeIsLost(reason), reason == kNoSuitableRoute);
}

// ---- the iOS glue as decision 1 describes it ------------------------------------------------

struct Trace {
  int publishes = 0, changed = 0, lost = 0, reinits = 0, restarts = 0;
  int publishWhileLost = 0, changedWhileLost = 0, changedWithoutPublish = 0;
};

struct IosGlue {
  AppleLostState s = kNotLost;
  Trace t;

  void Publish() noexcept {
    ++t.publishes;
    if (s.lost) ++t.publishWhileLost;
  }
  void Changed(bool afterPublish) noexcept {
    ++t.changed;
    if (s.lost) ++t.changedWhileLost;
    if (!afterPublish) ++t.changedWithoutPublish;
  }
  // [d1] "初期化し直す ... 成功したら失った状態を終えて、公開、CHANGED、再開。失敗したら失ったままで LOST".
  void Reinit(bool ok) noexcept {
    ++t.reinits;
    s = al::LostStateAfterReinit(s, ok);
    if (ok) {
      Publish();
      Changed(true);
      ++t.restarts;
    } else {
      ++t.lost;
    }
  }
  void RouteChange(std::uint32_t reason, bool channelsDiffer, bool reinitOk, bool refreshChanged, bool formatDiffers) {
    switch (al::PlanIosRouteChange(reason, al::LostStateIsGone(s), s.unitFailed, channelsDiffer)) {
      case IosRouteAction::Ignore:
        break;
      case IosRouteAction::LostOnly:
        ++t.lost;
        break;
      case IosRouteAction::Reinit:
        Reinit(reinitOk);
        break;
      case IosRouteAction::Refresh: {
        Publish();
        const std::uint32_t ev = al::IosRouteChangeEvent(reason, refreshChanged, formatDiffers);
        if (ev == SND_DEVICE_EVENT_CHANGED) Changed(true);
        if (ev == SND_DEVICE_EVENT_LOST) ++t.lost;
        break;
      }
    }
  }
  // [d63] media services lost -> LOST; [d1] cause (i).
  void MediaLost() noexcept {
    s = al::LostStateAfterGone();
    ++t.lost;
  }
  // [d63] media server reset -> rebuild, then CHANGED; [d1] success ends the lost state.
  void MediaReset(bool ok) noexcept {
    s = al::LostStateAfterRebuild(s, ok);
    if (ok) {
      Publish();
      Changed(true);
      ++t.restarts;
    }
  }
};

SND_TEST(IndepOsGlueFixIos, AfterAFailedReinitASuccessfulOneEndsTheLostStateAndRoutesArePublishedAgain) {
  // The case the review found (STATUS.md section 5, decision 1, the 4th point): after a failed
  // re-initialisation, the lost state must end on the next successful one, so routes are published
  // again.
  IosGlue g;
  g.RouteChange(1u, true, false, true, true);  // new device, other channel count, Reconfigure fails
  SND_CHECK(g.s.lost);
  SND_CHECK(g.s.unitFailed);
  SND_CHECK_EQ(g.t.lost, 1);
  SND_CHECK_EQ(g.t.publishes, 0);
  // Same channel count, reason 2: still re-initialises (cause ii) [d1]; this time it works.
  g.RouteChange(2u, false, true, true, false);
  SND_CHECK_EQ(g.t.reinits, 2);
  SND_CHECK(!g.s.lost);
  SND_CHECK_EQ(g.t.publishes, 1);
  SND_CHECK_EQ(g.t.changed, 1);
  // A later plain route change publishes the route again (Refresh), and announces it.
  g.RouteChange(4u, false, true, true, false);
  SND_CHECK_EQ(g.t.reinits, 2);
  SND_CHECK_EQ(g.t.publishes, 2);
  SND_CHECK_EQ(g.t.changed, 2);
  SND_CHECK_EQ(g.t.publishWhileLost + g.t.changedWhileLost, 0);
}

SND_TEST(IndepOsGlueFixIos, RandomSequencesNeverPublishOrAnnounceWhileLost) {
  // [d1] "失っている間は、Apple のグルーは CHANGED を出さず、何も公開しない"; only a successful
  // re-initialisation or rebuild ends the lost state; while the media services are lost, a route change
  // gives no event and no re-initialisation.
  std::uint64_t x = 0x2545F4914F6CDD1Dull;
  auto next = [&x]() noexcept {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
  };
  int goneRouteChanges = 0, recoveries = 0;
  for (int run = 0; run < 2000; ++run) {
    IosGlue g;
    for (int step = 0; step < 60; ++step) {
      const std::uint64_t r = next();
      const std::uint32_t kind = static_cast<std::uint32_t>(r % 10u);
      if (kind == 0u) {
        g.MediaLost();
      } else if (kind == 1u) {
        g.MediaReset(((r >> 8) & 3u) != 0u);
      } else {
        const std::uint32_t reason = kReasons[(r >> 12) % (sizeof(kReasons) / sizeof(kReasons[0]))];
        const bool differ = ((r >> 20) & 1u) != 0u, ok = ((r >> 21) & 3u) != 0u, refresh = ((r >> 23) & 1u) != 0u,
                   format = ((r >> 24) & 1u) != 0u;
        const AppleLostState before = g.s;
        const Trace tb = g.t;
        g.RouteChange(reason, differ, ok, refresh, format);
        if (al::LostStateIsGone(before)) {
          // No event, no re-initialisation, state unchanged [d1] [ch1].
          ++goneRouteChanges;
          SND_CHECK_EQ(g.t.reinits, tb.reinits);
          SND_CHECK_EQ(g.t.lost, tb.lost);
          SND_CHECK_EQ(g.t.changed, tb.changed);
          SND_CHECK_EQ(g.t.publishes, tb.publishes);
          SND_CHECK(SameState(g.s, before));
        } else if (before.unitFailed && reason != kNoSuitableRoute) {
          // Cause (ii): any route change but reason 7 re-initialises [d1].
          SND_CHECK_EQ(g.t.reinits, tb.reinits + 1);
          if (!g.s.lost) ++recoveries;
        } else if (reason == kNoSuitableRoute) {
          SND_CHECK_EQ(g.t.reinits, tb.reinits);
          SND_CHECK_EQ(g.t.publishes, tb.publishes);
          SND_CHECK_EQ(g.t.lost, tb.lost + 1);
        }
      }
    }
    SND_CHECK_EQ(g.t.publishWhileLost, 0);
    SND_CHECK_EQ(g.t.changedWhileLost, 0);
    SND_CHECK_EQ(g.t.changedWithoutPublish, 0);
  }
  SND_CHECK(goneRouteChanges > 1000);
  SND_CHECK(recoveries > 100);
}

// ---- item 2: the lost state (decision 1) --------------------------------------------------

SND_TEST(IndepOsGlueFixLost, TransitionsFollowDecisionOne) {
  // "gone" is exactly cause (i): lost and not unit-failed.
  for (int l = 0; l < 2; ++l) {
    for (int u = 0; u < 2; ++u) {
      const AppleLostState s{l != 0, u != 0};
      SND_CHECK_EQ(al::LostStateIsGone(s), l != 0 && u == 0);
    }
  }
  // The device / media services are gone: cause (i), whatever came before; it replaces cause (ii).
  SND_CHECK(SameState(al::LostStateAfterGone(), kGone));
  SND_CHECK(al::LostStateIsGone(al::LostStateAfterGone()));
  for (AppleLostState before : kStates) {
    // "成功したら失った状態を終えて" (re-initialisation), "今ある戻り道 ... だけが終わらせる" (rebuild):
    // a success ends the lost state whatever came before.
    SND_CHECK(SameState(al::LostStateAfterReinit(before, true), kNotLost));
    SND_CHECK(SameState(al::LostStateAfterRebuild(before, true), kNotLost));
    // A failed rebuild keeps the state as it was [header comment of LostStateAfterRebuild; d1 "失敗したら
    // 失ったまま"].
    SND_CHECK(SameState(al::LostStateAfterRebuild(before, false), before));
    // A failed re-initialisation leaves the device lost ("失敗したら失ったままで、今と同じく LOST").
    SND_CHECK(al::LostStateAfterReinit(before, false).lost);
  }
  // ... and it is cause (ii) ("(ii) ユニットを初期化し直せなかった（Reconfigure の失敗）"), from a device
  // that played and from cause (ii) itself. (From cause (i) the plans never re-initialise [header];
  // the documents do not say which cause a failed re-initialisation of a gone device would be.)
  SND_CHECK(SameState(al::LostStateAfterReinit(kNotLost, false), kUnitFailed));
  SND_CHECK(SameState(al::LostStateAfterReinit(kUnitFailed, false), kUnitFailed));
}

// ---- item 7: ReinitChannels and ChannelsDiffer (decision 1 / choice 5) ---------------------------

SND_TEST(IndepOsGlueFixLost, ReinitChannelsAndChannelsDiffer) {
  // Header: "the wanted count, or the current one when nothing is wanted (0)"; "differs" only when a
  // count is wanted and differs (the channel switch follows the route only when the app did not fix
  // the count, D-63 "チャンネル数をデバイスに合わせる指定 ... 経路が変わったときにクライアント形式を張り替える").
  const std::uint32_t values[] = {0u, 1u, 2u, 6u, 8u, 64u, 0xFFFFFFFFu};
  for (std::uint32_t want : values) {
    for (std::uint32_t cur : values) {
      SND_CHECK_EQ(al::ReinitChannels(want, cur), want != 0u ? want : cur);
      SND_CHECK_EQ(al::ChannelsDiffer(want, cur), want != 0u && want != cur);
    }
  }
}

// ---- item 3: MacEventPlan (decision 1, R-5) --------------------------------------------------

struct MacEnv {
  bool alive;           // the chosen device is still alive when step 2 asks
  bool reopenOnLoss;    // [d63] OutputDeviceOptions::reopenOnLoss
  bool haveUid;         // the chosen device's UID is back in the device list
  bool reinitOk;        // Reconfigure succeeds
  bool rebuildOk;       // the rebuild of the chosen device succeeds
  bool channelsDiffer;  // the new default wants another client channel count
  bool refreshed;       // RefreshRoute would return true (info or latency changed)
  bool periodChanged, rateChanged;
};

struct MacPassResult {
  Trace t;
  bool defaultRan = false, reinitRan = false, rebuildRan = false, formatRan = false, endpointRan = false;
  bool goneAtDefault = false, lostAtEndpoint = false, goneAtRebuild = false;
  int formatPublishedWhileLost = 0;
};

// One ProcessEvents pass, in the order decision 1 and the header comment of MacEventPlan give, each
// step asked with the lost state of its moment.
struct MacGlue {
  AppleLostState s = kNotLost;
  bool followDefault = true;

  MacPassResult Pass(bool d, bool dc, bool died, bool f, bool e, const MacEnv& env) {
    MacPassResult r;
    auto publish = [&]() {
      ++r.t.publishes;
      if (s.lost) ++r.t.publishWhileLost;
    };
    auto changed = [&](bool afterPublish) {
      ++r.t.changed;
      if (s.lost) ++r.t.changedWhileLost;
      if (!afterPublish) ++r.t.changedWithoutPublish;
    };
    MacEventPlan plan(d, dc, died, f, e, followDefault);
    // 1 default output changed.
    r.goneAtDefault = al::LostStateIsGone(s);
    if (plan.DefaultRuns(al::LostStateIsGone(s))) {
      r.defaultRan = true;
      if (MacEventPlan::DefaultReinits(s.unitFailed, env.channelsDiffer)) {
        r.reinitRan = true;
        s = al::LostStateAfterReinit(s, env.reinitOk);
        if (env.reinitOk) {
          publish();
          changed(true);
          ++r.t.restarts;
        } else {
          ++r.t.lost;
        }
      } else {
        publish();  // RefreshRoute
        changed(true);
      }
    }
    // 2 device died.
    if (plan.ChecksAlive()) {
      const MacDiedAction a = MacEventPlan::DiedAction(env.alive, s.lost);
      if (a != MacDiedAction::None) s = al::LostStateAfterGone();
      if (a == MacDiedAction::MarkGoneAndPostLost) ++r.t.lost;
    }
    // 3 devices changed: rebuild the chosen device.
    r.goneAtRebuild = al::LostStateIsGone(s);
    if (plan.Rebuilds(al::LostStateIsGone(s), env.reopenOnLoss, env.haveUid)) {
      r.rebuildRan = true;
      s = al::LostStateAfterRebuild(s, env.rebuildOk);
      if (env.rebuildOk) {
        publish();
        changed(true);
        ++r.t.restarts;
      }
    }
    // 4 format.
    if (plan.FormatRuns()) {
      r.formatRan = true;
      if (MacEventPlan::FormatPublishes(s.lost)) publish();  // else RefreshRoute(false): period, latency only
      if (MacEventPlan::FormatPostsChanged(s.lost, env.refreshed, env.periodChanged, env.rateChanged)) {
        changed(MacEventPlan::FormatPublishes(s.lost));
      }
    }
    // 5 endpoint.
    r.lostAtEndpoint = s.lost;
    if (plan.EndpointRuns(s.lost)) {
      r.endpointRan = true;
      publish();
      if (env.refreshed) changed(true);
    }
    return r;
  }
};

MacEnv EnvFromBits(unsigned v) noexcept {
  MacEnv env{};
  env.alive = (v & 1u) != 0u;
  env.reopenOnLoss = (v & 2u) != 0u;
  env.haveUid = (v & 4u) != 0u;
  env.reinitOk = (v & 8u) != 0u;
  env.rebuildOk = (v & 16u) != 0u;
  env.channelsDiffer = (v & 32u) != 0u;
  env.refreshed = (v & 64u) != 0u;
  env.periodChanged = (v & 128u) != 0u;
  env.rateChanged = (v & 256u) != 0u;
  return env;
}

SND_TEST(IndepOsGlueFixMac, EveryPassBitsFollowAndLostStateCombination) {
  int rows = 0;
  for (unsigned bits = 0; bits < 32u; ++bits) {
    const bool d = (bits & 1u) != 0u, dc = (bits & 2u) != 0u, died = (bits & 4u) != 0u, f = (bits & 8u) != 0u,
               e = (bits & 16u) != 0u;
    for (int follow = 0; follow < 2; ++follow) {
      for (AppleLostState start : kStates) {
        for (unsigned ev = 0; ev < 512u; ++ev) {
          const MacEnv env = EnvFromBits(ev);
          MacGlue g;
          g.s = start;
          g.followDefault = follow != 0;
          const MacPassResult r = g.Pass(d, dc, died, f, e, env);
          ++rows;
          const unsigned st = start.lost ? (start.unitFailed ? 2u : 1u) : 0u;
          // No step publishes or posts CHANGED while lost; every CHANGED follows a publish [d1] [s2].
          SND_CHECK_MSG(r.t.publishWhileLost == 0 && r.t.changedWhileLost == 0 && r.t.changedWithoutPublish == 0,
                        "bits %u follow %d start %u env %u: publish/changed while lost", bits, follow, st, ev);
          // Step 1 runs exactly for a default change while following the default and not gone [d1 (i)]
          // ("既定の出力の変化（macOS、既定の機器に従うとき）").
          SND_CHECK_MSG(r.defaultRan == (d && follow != 0 && !r.goneAtDefault), "bits %u follow %d start %u env %u: default",
                        bits, follow, st, ev);
          // It re-initialises exactly when the count differs or the unit failed before [d1 (ii)].
          if (r.defaultRan) {
            SND_CHECK_MSG(r.reinitRan == (start.unitFailed || env.channelsDiffer),
                          "bits %u follow %d start %u env %u: reinit", bits, follow, st, ev);
          } else {
            SND_CHECK(!r.reinitRan);
          }
          // R-5: the format step is skipped only when step 1 actually ran, not on the raw bit.
          SND_CHECK_MSG(r.formatRan == (f && !r.defaultRan), "bits %u follow %d start %u env %u: format", bits, follow,
                        st, ev);
          // The endpoint step: not after step 1 or 4 ran, not while lost [wp03 macOS, d1].
          SND_CHECK_MSG(r.endpointRan == (e && !r.defaultRan && !r.formatRan && !r.lostAtEndpoint),
                        "bits %u follow %d start %u env %u: endpoint", bits, follow, st, ev);
          // A rebuild only for a chosen device that is gone, when its UID is back and the app asked for
          // re-opening ([d1] "macOS は同じ UID の機器が戻ったときの作り直し"; [d63] reopenOnLoss).
          SND_CHECK_MSG(r.rebuildRan == (dc && follow == 0 && r.goneAtRebuild && env.reopenOnLoss && env.haveUid),
                        "bits %u follow %d start %u env %u: rebuild", bits, follow, st, ev);
          // LOST: one when a playing chosen device dies; none for a device already lost; one for every
          // failed re-initialisation ("失敗したら失ったままで、今と同じく LOST").
          const bool diedNow = died && follow == 0 && !env.alive;
          const bool lostBeforeStep2 = r.reinitRan ? !env.reinitOk : start.lost;
          const int wantLost = (r.reinitRan && !env.reinitOk ? 1 : 0) + (diedNow && !lostBeforeStep2 ? 1 : 0);
          SND_CHECK_MSG(r.t.lost == wantLost, "bits %u follow %d start %u env %u: LOST %d, expected %d", bits, follow,
                        st, ev, r.t.lost, wantLost);
        }
      }
    }
  }
  SND_CHECK_EQ(rows, 32 * 2 * 3 * 512);
}

SND_TEST(IndepOsGlueFixMac, StepFunctionsOneByOne) {
  // Step 2: only a chosen device is checked.
  for (int died = 0; died < 2; ++died) {
    for (int follow = 0; follow < 2; ++follow) {
      const MacEventPlan p(false, false, died != 0, false, false, follow != 0);
      SND_CHECK_EQ(p.ChecksAlive(), died != 0 && follow == 0);
    }
  }
  // A died bit: nothing for a living device; the device is gone in both other cases, and a LOST is
  // posted only when it was not lost already.
  SND_CHECK(MacEventPlan::DiedAction(true, false) == MacDiedAction::None);
  SND_CHECK(MacEventPlan::DiedAction(true, true) == MacDiedAction::None);
  SND_CHECK(MacEventPlan::DiedAction(false, false) == MacDiedAction::MarkGoneAndPostLost);
  SND_CHECK(MacEventPlan::DiedAction(false, true) == MacDiedAction::MarkGone);
  // Step 1 re-initialisation: count differs or the unit failed before (also with the same count).
  for (int u = 0; u < 2; ++u) {
    for (int c = 0; c < 2; ++c) SND_CHECK_EQ(MacEventPlan::DefaultReinits(u != 0, c != 0), u != 0 || c != 0);
  }
  // Step 4: publishes only when not lost; CHANGED only when not lost and something moved.
  SND_CHECK(MacEventPlan::FormatPublishes(false));
  SND_CHECK(!MacEventPlan::FormatPublishes(true));
  for (unsigned v = 0; v < 16u; ++v) {
    const bool lost = (v & 1u) != 0u, refreshed = (v & 2u) != 0u, period = (v & 4u) != 0u, rate = (v & 8u) != 0u;
    SND_CHECK_MSG(MacEventPlan::FormatPostsChanged(lost, refreshed, period, rate) == (!lost && (refreshed || period || rate)),
                  "format changed row %u", v);
  }
  // Step 3: the rebuild needs the bit, a gone chosen device, reopenOnLoss and the UID.
  for (unsigned v = 0; v < 32u; ++v) {
    const bool dc = (v & 1u) != 0u, follow = (v & 2u) != 0u, gone = (v & 4u) != 0u, reopen = (v & 8u) != 0u,
               uid = (v & 16u) != 0u;
    const MacEventPlan p(false, dc, false, false, false, follow);
    SND_CHECK_MSG(p.Rebuilds(gone, reopen, uid) == (dc && !follow && gone && reopen && uid), "rebuild row %u", v);
  }
  // Step 1 while gone does not run; R-5: with a chosen device step 1 never runs, so the format runs.
  {
    MacEventPlan p(true, false, false, true, false, true);
    SND_CHECK(!p.DefaultRuns(true));
    SND_CHECK(p.FormatRuns());
  }
  {
    MacEventPlan p(true, false, false, true, true, false);
    SND_CHECK(!p.DefaultRuns(false));
    SND_CHECK(p.FormatRuns());
    SND_CHECK(!p.EndpointRuns(false));
  }
  {
    MacEventPlan p(true, false, false, true, true, true);
    SND_CHECK(p.DefaultRuns(false));
    SND_CHECK(!p.FormatRuns());
    SND_CHECK(!p.EndpointRuns(false));
  }
  {
    MacEventPlan p(false, false, false, false, true, false);
    SND_CHECK(!p.DefaultRuns(false));
    SND_CHECK(!p.FormatRuns());
    SND_CHECK(p.EndpointRuns(false));
    SND_CHECK(!p.EndpointRuns(true));
  }
}

MacEnv Env() noexcept {
  MacEnv env{};
  env.alive = true;
  env.reopenOnLoss = true;
  env.haveUid = false;
  env.reinitOk = true;
  env.rebuildOk = true;
  env.channelsDiffer = false;
  env.refreshed = true;
  env.periodChanged = true;
  env.rateChanged = false;
  return env;
}

SND_TEST(IndepOsGlueFixMac, ScenariosTheReviewFound) {
  // The ordering trap: died + endpoint in one pass must not refresh (publish / announce) a dead device.
  {
    MacGlue g;
    g.followDefault = false;
    MacEnv env = Env();
    env.alive = false;
    const MacPassResult r = g.Pass(false, false, true, false, true, env);
    SND_CHECK_EQ(r.t.lost, 1);
    SND_CHECK(!r.endpointRan);
    SND_CHECK_EQ(r.t.publishes, 0);
    SND_CHECK_EQ(r.t.changed, 0);
    SND_CHECK(al::LostStateIsGone(g.s));
  }
  // Died + format coalesced (review M5 / scenario B): LOST only, no CHANGED that would cancel it.
  {
    MacGlue g;
    g.followDefault = false;
    MacEnv env = Env();
    env.alive = false;
    const MacPassResult r = g.Pass(false, false, true, true, false, env);
    SND_CHECK_EQ(r.t.lost, 1);
    SND_CHECK_EQ(r.t.changed, 0);
    SND_CHECK_EQ(r.t.publishes, 0);
  }
  // A format notification on a dead chosen device later (scenario A): nothing; a second died bit:
  // no second LOST.
  {
    MacGlue g;
    g.followDefault = false;
    g.s = kGone;
    const MacPassResult r = g.Pass(false, false, true, true, true, [] {
      MacEnv env = Env();
      env.alive = false;
      return env;
    }());
    SND_CHECK_EQ(r.t.lost + r.t.changed + r.t.publishes, 0);
  }
  // The same UID returns: rebuild, publish, CHANGED (the recovery of scenario A).
  {
    MacGlue g;
    g.followDefault = false;
    g.s = kGone;
    MacEnv env = Env();
    env.haveUid = true;
    const MacPassResult r = g.Pass(false, true, false, false, false, env);
    SND_CHECK(r.rebuildRan);
    SND_CHECK(!g.s.lost);
    SND_CHECK_EQ(r.t.publishes, 1);
    SND_CHECK_EQ(r.t.changed, 1);
  }
  // Scenario C0 / E: following the default, a switch to another channel count fails; a later format
  // bit gives nothing; the next default change to a device with the SAME count re-initialises, and
  // only its success publishes and announces.
  {
    MacGlue g;
    MacEnv env = Env();
    env.channelsDiffer = true;
    env.reinitOk = false;
    MacPassResult r = g.Pass(true, false, false, false, false, env);
    SND_CHECK_EQ(r.t.lost, 1);
    SND_CHECK(SameState(g.s, kUnitFailed));
    r = g.Pass(false, false, false, true, true, Env());
    SND_CHECK_EQ(r.t.changed + r.t.publishes + r.t.lost, 0);
    env = Env();
    env.channelsDiffer = false;
    env.reinitOk = false;
    r = g.Pass(true, false, false, false, false, env);
    SND_CHECK(r.reinitRan);
    SND_CHECK_EQ(r.t.lost, 1);
    SND_CHECK_EQ(r.t.changed + r.t.publishes, 0);
    env.reinitOk = true;
    r = g.Pass(true, false, false, false, false, env);
    SND_CHECK(r.reinitRan);
    SND_CHECK(!g.s.lost);
    SND_CHECK_EQ(r.t.publishes, 1);
    SND_CHECK_EQ(r.t.changed, 1);
    SND_CHECK_EQ(r.t.restarts, 1);
  }
  // R-5: a chosen device, default-change and format bits coalesced: the format change is announced.
  {
    MacGlue g;
    g.followDefault = false;
    const MacPassResult r = g.Pass(true, false, false, true, false, Env());
    SND_CHECK(r.formatRan);
    SND_CHECK_EQ(r.t.changed, 1);
  }
  // R-5's counterpart: following the default, the default step covers the format bit.
  {
    MacGlue g;
    const MacPassResult r = g.Pass(true, false, false, true, true, Env());
    SND_CHECK(r.defaultRan);
    SND_CHECK(!r.formatRan);
    SND_CHECK(!r.endpointRan);
    SND_CHECK_EQ(r.t.changed, 1);
  }
}

// ---- item 4: NextInfoRefreshMaxNs (R-2, D-226 as extended) ---------------------------------------

SND_TEST(IndepOsGlueFixWasapi, RefreshMaxCountsOnlyReadsOnARunningStream) {
  // [d226] "infoRefreshMaxNs に数えるのは、動いているストリームでの読み直しだけ"; [s2] "longest endpoint
  // re-read on a running stream": the maximum of the running reads, never lowered.
  const std::uint64_t values[] = {0u, 1u, 999u, 1000000u, 250000000u, 0x7FFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull};
  for (std::uint64_t cur : values) {
    for (std::uint64_t read : values) {
      SND_CHECK_EQ(wl::NextInfoRefreshMaxNs(cur, read, false), cur);
      SND_CHECK_EQ(wl::NextInfoRefreshMaxNs(cur, read, true), read > cur ? read : cur);
    }
  }
  // A sequence: the maximum equals the maximum of the running reads alone.
  std::uint64_t x = 0x9E3779B97F4A7C15ull, maxNs = 0u, ref = 0u;
  for (int i = 0; i < 20000; ++i) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    const bool running = (x & 1u) != 0u;
    const std::uint64_t read = (x >> 8) % (running ? 4000000u : 400000000u);  // stopped reads may be longer
    const std::uint64_t before = maxNs;
    maxNs = wl::NextInfoRefreshMaxNs(maxNs, read, running);
    if (running && read > ref) ref = read;
    SND_CHECK(maxNs >= before);
    SND_CHECK_EQ(maxNs, ref);
  }
}

// ---- item 5: a latency decrease is a change ([wp03] macOS: "returns published || latencyChanged
// (compare the latency before / after the existing store)") ------------------------------------

SND_TEST(IndepOsGlueFixApple, RouteRefreshCountsALatencyDecrease) {
  // Increase and decrease, in frames and in seconds; equal values and no publish: no change.
  SND_CHECK(!al::RouteRefreshChanged(false, 512u, 512u, 0.010, 0.010));
  SND_CHECK(al::RouteRefreshChanged(false, 512u, 256u, 0.010, 0.010));
  SND_CHECK(al::RouteRefreshChanged(false, 256u, 512u, 0.010, 0.010));
  SND_CHECK(al::RouteRefreshChanged(false, 512u, 512u, 0.010, 0.005));
  SND_CHECK(al::RouteRefreshChanged(false, 512u, 512u, 0.005, 0.010));
  SND_CHECK(al::RouteRefreshChanged(false, 1u, 0u, 0.0, 0.0));
  SND_CHECK(al::RouteRefreshChanged(false, 0u, 0u, 0.2, 0.0));
  SND_CHECK(al::RouteRefreshChanged(false, 0xFFFFFFFFu, 0u, 0.0, 0.0));
  SND_CHECK(al::RouteRefreshChanged(true, 512u, 256u, 0.010, 0.005));
}

// ---- item 6: the failed property-only re-read on a USB / Bluetooth endpoint (decision 6) -----------

struct WinCase {
  std::uint32_t ff;
  WinJack jack;
  WinBus bus;
  std::uint32_t openKind;  // what the open read gave (to show the case is real)
  std::uint32_t wantKind, wantTransport;
};

SND_TEST(IndepOsGlueFixWasapi, FailedPropertyReReadGivesTheLeastSpecificKindTheKeptFactsAllow) {
  // [d6]: the property-only re-read resets the store fields; when its reads fail, the kind is the least
  // specific value the kept facts (bus, KSJACK) allow: bus USB -> EXTERNAL_DAC (row 15 "else bus Usb ->
  // EXTERNAL_DAC", transport USB), bus Bluetooth / Bluetooth LE -> BLUETOOTH (row 4, transport by bus);
  // never a shaped kind (headphones, headset, speaker) [d221]. Layout UNKNOWN (speakers read failed).
  const WinCase cases[] = {
      {5u, WinJack::Headset, WinBus::Usb, SND_DEVICE_KIND_HEADSET, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {3u, WinJack::Headphones, WinBus::Usb, SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_EXTERNAL_DAC,
       SND_DEVICE_TRANSPORT_USB},
      {1u, WinJack::Speaker, WinBus::Usb, SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_TRANSPORT_USB},
      {10u, WinJack::None, WinBus::Usb, SND_DEVICE_KIND_EXTERNAL_DAC, SND_DEVICE_KIND_EXTERNAL_DAC,
       SND_DEVICE_TRANSPORT_USB},
      {3u, WinJack::None, WinBus::Bluetooth, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_KIND_BLUETOOTH,
       SND_DEVICE_TRANSPORT_BLUETOOTH},
      {5u, WinJack::None, WinBus::Bluetooth, SND_DEVICE_KIND_BLUETOOTH_HEADSET, SND_DEVICE_KIND_BLUETOOTH,
       SND_DEVICE_TRANSPORT_BLUETOOTH},
      {1u, WinJack::None, WinBus::Bluetooth, SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_KIND_BLUETOOTH,
       SND_DEVICE_TRANSPORT_BLUETOOTH},
      {3u, WinJack::None, WinBus::BluetoothLe, SND_DEVICE_KIND_BLUETOOTH_HEADPHONES, SND_DEVICE_KIND_BLUETOOTH,
       SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
      {1u, WinJack::None, WinBus::BluetoothLe, SND_DEVICE_KIND_BLUETOOTH_SPEAKER, SND_DEVICE_KIND_BLUETOOTH,
       SND_DEVICE_TRANSPORT_BLUETOOTH_LE},
  };
  const std::uint8_t ksjack[][3] = {{0xFFu, 0xFFu, 0xFFu}, {1u, 1u, 0u}, {2u, 0u, 1u}, {3u, 0u, 5u}};
  for (const WinCase& c : cases) {
    for (const auto& k : ksjack) {
      WindowsEndpointRaw raw;
      raw.formFactor = c.ff;
      raw.physicalSpeakers = 0x3u;
      raw.jack = c.jack;
      raw.bus = c.bus;
      raw.genLocation = k[0];
      raw.portConnection = k[1];
      raw.connectionType = k[2];
      std::memcpy(raw.name, "Headset", 8);
      const DeviceInfo open = MapWindowsEndpoint(raw);
      // [wp02] row 9 comes before row 10: a non-Bluetooth Speakers endpoint whose KSJACK says internal /
      // integrated is BUILTIN_SPEAKER at open.
      const bool internalJack = k[0] == 1u || k[1] == 1u;
      const std::uint32_t openKind = c.ff == 1u && c.bus == WinBus::Usb && internalJack
                                         ? static_cast<std::uint32_t>(SND_DEVICE_KIND_BUILTIN_SPEAKER)
                                         : c.openKind;
      SND_CHECK_MSG(open.kind == openKind, "ff %u bus %u: open kind %u", static_cast<unsigned>(c.ff),
                    static_cast<unsigned>(c.bus), static_cast<unsigned>(open.kind));
      // The property-only re-read: reset, then every read fails (nothing is written back).
      wl::ResetPropertyStoreFields(&raw);
      const DeviceInfo after = MapWindowsEndpoint(raw);
      SND_CHECK_MSG(after.kind == c.wantKind && after.transport == c.wantTransport,
                    "ff %u bus %u ksjack %u/%u/%u: kind %u transport %u", static_cast<unsigned>(c.ff),
                    static_cast<unsigned>(c.bus), static_cast<unsigned>(k[0]), static_cast<unsigned>(k[1]),
                    static_cast<unsigned>(k[2]), static_cast<unsigned>(after.kind),
                    static_cast<unsigned>(after.transport));
      SND_CHECK(after.kind != SND_DEVICE_KIND_HEADPHONES && after.kind != SND_DEVICE_KIND_HEADSET &&
                after.kind != SND_DEVICE_KIND_SPEAKERS && after.kind != SND_DEVICE_KIND_BUILTIN_SPEAKER &&
                after.kind != SND_DEVICE_KIND_BLUETOOTH_HEADPHONES && after.kind != SND_DEVICE_KIND_BLUETOOTH_HEADSET &&
                after.kind != SND_DEVICE_KIND_BLUETOOTH_SPEAKER);
      SND_CHECK_EQ(SpeakerLayoutFromMask(after.speakerMask, after.flags), SND_SPEAKER_LAYOUT_UNKNOWN);
      SND_CHECK_EQ(after.name[0], '\0');
      // The change is visible (PublishDeviceInfo would return true and CHANGED follows).
      SND_CHECK(!SameDeviceInfo(open, after));
    }
  }
}

}  // namespace
