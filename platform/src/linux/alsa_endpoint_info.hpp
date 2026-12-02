// What ALSA tells about an open PCM (CONTRACTS.md D-226; WP-02 design 6), read into the raw struct of
// the pure ALSA table (common/device_kind.hpp, MapAlsaEndpoint). Linux only, non-RT (Open and the
// re-open on the device thread, outside the RT scope).
#ifndef SND_PLATFORM_SRC_LINUX_ALSA_ENDPOINT_INFO_HPP
#define SND_PLATFORM_SRC_LINUX_ALSA_ENDPOINT_INFO_HPP

#if defined(__linux__)

#include <alsa/asoundlib.h>

#include "common/device_kind.hpp"

namespace snd::platform::detail {

// Fills *out from the open `pcm`: its name (`pcmName`, copied bounded), snd_pcm_type, the PCM id
// (snd_pcm_info_get_id) and, for a PCM on a card, the card's driver and name (snd_ctl_card_info).
// Any failing call leaves its field absent. With `privateConfig` (OutputDeviceOptions::alsaConfig)
// the card's control device is not opened: that would read the system configuration the private one
// replaces, and the table reports such a PCM as UNKNOWN anyway.
void ReadAlsaEndpointRaw(snd_pcm_t* pcm, const char* pcmName, bool privateConfig,
                         AlsaEndpointRaw* out) noexcept;

}  // namespace snd::platform::detail

#endif  // defined(__linux__)

#endif  // SND_PLATFORM_SRC_LINUX_ALSA_ENDPOINT_INFO_HPP
