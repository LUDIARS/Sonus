// Seam S4: compose -> core profile input (1.3). WP-05 creates it empty; WP-08 takes the file over.
#include "device_info.hpp"

namespace snd::compose {

// Owner thread: once with initial = true during snd_create, then once per change, before the
// game's device callback of the same snd_update.
void OnDeviceInfoChanged(snd_system& sys, const snd_output_device_info& info, bool initial) noexcept {
  // WP-08 feeds core::System::SetOutputDevice here.
  (void)sys;
  (void)info;
  (void)initial;
}

}  // namespace snd::compose
