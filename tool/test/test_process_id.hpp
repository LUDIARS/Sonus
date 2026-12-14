// Test-only process id. Keep the POSIX include visible to the configure scanner.
#ifndef SND_TOOL_TEST_PROCESS_ID_HPP
#define SND_TOOL_TEST_PROCESS_ID_HPP

// sonus: posix-includes-guarded
#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace tooltest {
inline int ProcessId() noexcept {
#if defined(_WIN32)
  return ::_getpid();
#else
  return static_cast<int>(::getpid());
#endif
}
}  // namespace tooltest

#endif  // SND_TOOL_TEST_PROCESS_ID_HPP
