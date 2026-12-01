// The C API (snd/sonus.h), output profiles (1.3, D-227..D-231).
// 1.3 (D-238): stub until WP-05 / WP-08.
#include "snd/sonus.h"

extern "C" {

snd_result snd_set_output_profile_mode(snd_system* sys, snd_output_profile_mode mode) {
  (void)sys;
  (void)mode;
  return SND_ERR_NOT_IMPLEMENTED;
}

snd_result snd_select_output_profile(snd_system* sys, snd_device_kind kind, snd_id profile) {
  (void)sys;
  (void)kind;
  (void)profile;
  return SND_ERR_NOT_IMPLEMENTED;
}

snd_result snd_set_output_latency_offset(snd_system* sys, double seconds) {
  (void)sys;
  (void)seconds;
  return SND_ERR_NOT_IMPLEMENTED;
}

snd_result snd_get_output_profile_state(const snd_system* sys, snd_output_profile_state* out) {
  (void)sys;
  (void)out;
  return SND_ERR_NOT_IMPLEMENTED;
}

}  // extern "C"
