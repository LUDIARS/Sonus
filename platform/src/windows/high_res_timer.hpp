// Per-thread high-resolution waitable timer (Windows 10 1803+).
//
// Sleep(), std::this_thread::sleep_for and the timeouts of WaitForSingleObject /
// WaitOnAddress wait at least one scheduler tick (1 to 15.6 ms). Sonus polls at
// 50 to 100 us (IO scheduler, worker back-off), which those turn into milliseconds.
// A timer created with CREATE_WAITABLE_TIMER_HIGH_RESOLUTION wakes within about
// 0.5 ms without changing the process-wide timer resolution.
#ifndef SND_PLATFORM_WINDOWS_HIGH_RES_TIMER_HPP
#define SND_PLATFORM_WINDOWS_HIGH_RES_TIMER_HPP

#include <cstdint>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace snd::platform::windows {

struct HighResolutionTimer {
  HANDLE handle = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                         TIMER_ALL_ACCESS);
  ~HighResolutionTimer() {
    if (handle != nullptr) CloseHandle(handle);
  }
};

// This thread's timer, armed to fire once `ns` from now. nullptr when the system
// has no high-resolution timers (the caller then falls back to a millisecond wait).
inline HANDLE ArmThreadTimer(std::uint64_t ns) noexcept {
  thread_local HighResolutionTimer timer;
  if (timer.handle == nullptr) return nullptr;
  LARGE_INTEGER due;
  const std::uint64_t ticks = (ns + 99u) / 100u;  // 100 ns units; negative = relative
  due.QuadPart = -static_cast<LONGLONG>(ticks > 0x7FFFFFFFFFFFFFFFull ? 0x7FFFFFFFFFFFFFFFull : ticks);
  if (SetWaitableTimerEx(timer.handle, &due, 0, nullptr, nullptr, nullptr, 0) == 0) return nullptr;
  return timer.handle;
}

}  // namespace snd::platform::windows

#endif  // SND_PLATFORM_WINDOWS_HIGH_RES_TIMER_HPP
