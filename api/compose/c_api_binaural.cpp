// The C API (snd/sonus.h), binaural rendering (1.3, D-236). Any thread: core keeps the figures in
// atomics written at the end of each block (System::GetBinauralInfo). Caller-sized (F14).
#include <cstdint>
#include <cstring>

#include "snd/sonus.h"
#include "system.hpp"

extern "C" {

snd_result snd_get_binaural_info(const snd_system* sys, snd_binaural_info* out) {
  if (sys == nullptr || out == nullptr || out->struct_size < static_cast<std::uint32_t>(sizeof(snd_binaural_info))) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const snd::core::System::BinauralInfo b = sys->core->GetBinauralInfo();
  snd_binaural_info full{};
  full.struct_size = out->struct_size;  // stays as set (F14)
  full.capacity = b.capacity;
  full.render_channels = b.renderChannels;
  full.path = b.path;
  full.requested = b.requested;
  full.mode_weight = b.modeWeight;
  full.voice_limit = b.voiceLimit;
  full.voices_binaural = b.voicesBinaural;
  full.voices_full = b.voicesFull;
  full.quality = b.quality;
  std::memcpy(out, &full, sizeof(full));  // only our size; a larger struct keeps its tail
  return SND_OK;
}

}  // extern "C"
