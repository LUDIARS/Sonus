// The C API (snd/sonus.h), binaural rendering (1.3, D-236).
// 1.3 (D-238): stub until WP-05 / WP-08.
#include "snd/sonus.h"

extern "C" {

snd_result snd_get_binaural_info(const snd_system* sys, snd_binaural_info* out) {
  (void)sys;
  (void)out;
  return SND_ERR_NOT_IMPLEMENTED;
}

}  // extern "C"
