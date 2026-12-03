// Seam S4: compose -> core profile input (1.3, D-224, D-227). The device compose detected is
// recorded into core's command stream (cmd::ApplySnapshot variant 2, seam S5); core selects the
// output profile from it on the audio thread, so a replay sees the same input.
//
// Owner thread only: the owner is core's producer 0 (core/src/create.cpp), so the command is
// recorded on the owner's arena and published by the core Update of the same snd_update (or, for
// the call made inside snd_create, by the first snd_update). A full arena leaves
// deviceInputPending set; snd_update retries it right after core's Update (the owner's arena is
// then empty) and again at the next snd_update before anything else of the device step
// (RetryDeviceInput, compose.cpp), so a device is never lost, only delayed by one update. In that
// case the input is recorded after the game's device callback of that update. Only while core
// cannot publish at all (every other arena still with the audio thread) does it wait longer.
// A LOST device changes only the info flags: kind / transport / layout / channels stay the last
// known values, so the profile does not move on a loss.
#include "device_info.hpp"
#include "system.hpp"

namespace snd::compose {

void OnDeviceInfoChanged(snd_system& sys, const snd_output_device_info& info, bool initial) noexcept {
  (void)initial;  // the device at create is recorded like any later one
  if (sys.core == nullptr) return;
  sys.deviceInput = core::profile::DeviceInput{info.kind, info.transport, info.speaker_layout, info.channels};
  sys.deviceInputPending = sys.core->SetOutputDevice(sys.deviceInput) != SND_OK;
}

}  // namespace snd::compose
