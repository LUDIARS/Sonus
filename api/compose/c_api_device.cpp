// The C API (snd/sonus.h), output device facts (1.3, D-223..D-225).
// 1.3 (D-238): stub until WP-05 / WP-08.
#include "snd/sonus.h"

extern "C" {

snd_result snd_get_output_device_info(const snd_system* sys, snd_output_device_info* out) {
  (void)sys;
  (void)out;
  return SND_ERR_NOT_IMPLEMENTED;
}

snd_result snd_set_device_callback(snd_system* sys, snd_device_changed_fn fn, void* user) {
  (void)sys;
  (void)fn;
  (void)user;
  return SND_ERR_NOT_IMPLEMENTED;
}

snd_result snd_report_output_device(snd_system* sys, const snd_output_device_report* report) {
  (void)sys;
  (void)report;
  return SND_ERR_NOT_IMPLEMENTED;
}

}  // extern "C"
