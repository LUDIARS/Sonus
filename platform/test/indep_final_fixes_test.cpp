// Independent tests of the fixes made after the final review (device-adaptive audio), platform part:
// how an iOS device resumes after an interruption (platform-4), as pure functions of endpoint_logic.hpp.
//
// Expectations from the acceptance report 2.3 (d) and STATUS.md 5 (platform-4):
//  - "割り込みが ShouldResume で終わったときと、割り込みのあとの Start() で、機器を失っている間はユニットを起こさない
//    （RESUMED は出す。機器が戻ったときに起こす）";
//  - "失っていないときは、ユニットを起こせたときだけ SUSPENDED を終えて RESUMED を出す（起こせなければ何も出さず、
//    Start() は false）";
//  - an app that did not want the unit running gets no start at the end of an interruption (at 979a121 too).
// An interruption that ends without ShouldResume asks none of these functions (the device stays suspended until
// Start()); that branch and the calls are in the Apple glue, which is not compiled here: what is proven is the
// decision, not the glue.
#include <cstdint>

#include "apple/endpoint_logic.hpp"
#include "snd/test/test.hpp"

namespace {

using namespace snd::platform::detail::coreaudio;

// The device as the glue holds it: what one resume does to it.
struct Device {
  bool lost, wantRunning, startWorks;
  bool interrupted = true;
  std::uint32_t starts = 0, resumed = 0;
};
void Resume(Device& d, IosResumePlan plan) {
  bool started = false;
  if (plan.startUnit) {
    ++d.starts;
    started = d.startWorks;
  }
  if (IosResumeCommits(plan, started)) {
    d.interrupted = false;
    ++d.resumed;
  }
}

}  // namespace

SND_TEST(IndepFinalFixesIos, EveryCombinationOfTheInterruptionEnd) {
  for (int bits = 0; bits < 8; ++bits) {
    Device d{(bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0};
    Resume(d, IosInterruptionEndAction(d.lost, d.wantRunning));
    const bool tries = !d.lost && d.wantRunning;
    const bool resumes = !tries || d.startWorks;
    SND_CHECK_MSG(d.starts == (tries ? 1u : 0u), "lost %d want %d: %u starts", d.lost, d.wantRunning, d.starts);
    SND_CHECK_MSG(d.resumed == (resumes ? 1u : 0u) && d.interrupted == !resumes,
                  "lost %d want %d start works %d: RESUMED %u, still interrupted %d", d.lost, d.wantRunning, d.startWorks,
                  d.resumed, d.interrupted);
  }
}

SND_TEST(IndepFinalFixesIos, EveryCombinationOfStartWhileInterrupted) {
  for (int bits = 0; bits < 4; ++bits) {
    Device d{(bits & 1) != 0, true, (bits & 2) != 0};
    Resume(d, IosStartWhileInterruptedAction(d.lost));
    const bool resumes = d.lost || d.startWorks;
    SND_CHECK_MSG(d.starts == (d.lost ? 0u : 1u), "lost %d: %u starts", d.lost, d.starts);
    SND_CHECK_MSG(d.resumed == (resumes ? 1u : 0u) && d.interrupted == !resumes,
                  "lost %d start works %d: RESUMED %u, still interrupted %d", d.lost, d.startWorks, d.resumed, d.interrupted);
  }
}

// A failed restart leaves the device suspended; a later Start() that works resumes it with one RESUMED in all.
SND_TEST(IndepFinalFixesIos, AFailedRestartCanBeRepeatedByStart) {
  Device d{false, true, false};
  Resume(d, IosInterruptionEndAction(d.lost, d.wantRunning));
  SND_CHECK(d.interrupted);
  SND_CHECK_EQ(d.resumed, 0u);
  Resume(d, IosStartWhileInterruptedAction(d.lost));
  SND_CHECK(d.interrupted);
  SND_CHECK_EQ(d.resumed, 0u);
  d.startWorks = true;
  Resume(d, IosStartWhileInterruptedAction(d.lost));
  SND_CHECK(!d.interrupted);
  SND_CHECK_EQ(d.resumed, 1u);
  SND_CHECK_EQ(d.starts, 3u);
}
