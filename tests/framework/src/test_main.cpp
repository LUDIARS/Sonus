#include "snd/test/test.hpp"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>

#include <crtdbg.h>
#include <cstdlib>
#endif

int main(int argc, char** argv) {
#if defined(_WIN32)
  // Tests pace themselves with std::this_thread::sleep_for (100 us to a few ms). The
  // default Windows timer tick is 15.6 ms, which stretches those sleeps and lets
  // time-bounded tests run too few steps. 1 ms for the test process only; the
  // library itself waits on high-resolution timers (platform/src/windows).
  timeBeginPeriod(1);
  // Debug CRT assertions and abort() report to stderr instead of a modal dialog,
  // which would hang an unattended test run.
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
  _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
  const int r = snd::test::RunAll(argc, argv);
  timeEndPeriod(1);
  return r;
#else
  return snd::test::RunAll(argc, argv);
#endif
}
