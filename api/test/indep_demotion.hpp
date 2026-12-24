// Independent tests of WP-08 (api_indep_output_profile_test, api_indep_downmix_test): audio comparisons that
// are driven by SND_SYNTH_LOW_LATENCY synths.
//
// Such a callback that misses its real-time deadline once (one block, 5.33 ms at 256 frames / 48 kHz: a
// preempted RT worker is enough) is muted from the next block and demoted to a buffered source
// (source/src/callback_kind.cpp, 5.2). That changes the samples of that run whatever the code under test does
// (the cause of a failure of api_indep_downmix_test in a full run). Every check that depends on the samples runs
// inside WithoutDemotion: an attempt in which any rig of the body demoted a callback is discarded together with
// whatever it found (its failures are captured, not reported), and the body runs again from scratch on fresh
// systems, at most kDemotionAttempts times; a body that never runs clean is a named failure. The failures of an
// attempt without a demotion are real: that attempt's failure count and last message are reported, and the body
// runs once more outside the capture so that every failing line is printed. No check is changed or skipped.
//
// The rigs of the two tests add their system's demotion count to gDemotions when they are destroyed.
#ifndef SND_API_TEST_INDEP_DEMOTION_HPP
#define SND_API_TEST_INDEP_DEMOTION_HPP

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "snd/api/compose.hpp"
#include "snd/source/runtime.hpp"
#include "snd/test/test.hpp"

namespace indep {

// Demoted LOW_LATENCY callbacks of every rig destroyed since the last reset.
inline std::atomic<std::uint64_t> gDemotions{0};

// LOW_LATENCY callbacks of `sys` that missed their real-time deadline (muted for a block, then buffered).
inline std::uint64_t DemotionsOf(snd_system* sys) {
  const snd::source::Runtime* src = snd::compose::PartsOf(sys).sources;
  return src != nullptr ? src->Stats().callbackDemotions : 0u;
}

inline constexpr std::uint32_t kDemotionAttempts = 8u;

struct DemotionRun {
  std::uint32_t attempts = 0;
  std::uint64_t discardedDemotions = 0;
  std::uint32_t discardedFailures = 0;
  bool clean = false;
};

template <class F>
DemotionRun WithoutDemotion(const char* what, F&& body) {
  DemotionRun run;
  for (std::uint32_t a = 0; a < kDemotionAttempts; ++a) {
    ++run.attempts;
    gDemotions.store(0u);
    std::uint32_t failures = 0;
    char last[1024] = {};
    {
      snd::test::ExpectFailureScope scope;
      body();
      failures = scope.failures();
      std::snprintf(last, sizeof(last), "%s", scope.lastMessage());
    }
    const std::uint64_t d = gDemotions.load();
    if (d == 0u) {
      run.clean = true;
      if (failures != 0u) {
        SND_CHECK_MSG(failures == 0u, "%s: %u failure(s) in an attempt without a demoted callback, last: %s", what,
                      failures, last);
        gDemotions.store(0u);
        body();  // again outside the capture: prints every failing line
        if (gDemotions.load() != 0u) std::printf("  (%s: the printing run had a demoted callback)\n", what);
      }
      return run;
    }
    run.discardedDemotions += d;
    run.discardedFailures += failures;
    if (std::getenv("SND_INDEP_VERBOSE") != nullptr) {
      std::printf("  %s: attempt %u discarded (%llu demotion(s), %u failure(s))\n", what, run.attempts,
                  static_cast<unsigned long long>(d), failures);
    }
  }
  SND_CHECK_MSG(false, "%s: every one of %u attempts had a demoted LOW_LATENCY callback", what, kDemotionAttempts);
  return run;
}

}  // namespace indep

#endif  // SND_API_TEST_INDEP_DEMOTION_HPP
