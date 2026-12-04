#if defined(__linux__)

#include "linux/alsa_endpoint_info.hpp"

#include <cstddef>
#include <cstdio>
#include <cstring>

namespace snd::platform::detail {

// The table compares snd_pcm_type() with these (device_kind.hpp needs no ALSA header).
static_assert(static_cast<int>(SND_PCM_TYPE_HW) == kAlsaTypeHw, "SND_PCM_TYPE_HW");
static_assert(static_cast<int>(SND_PCM_TYPE_IOPLUG) == kAlsaTypeIoPlug, "SND_PCM_TYPE_IOPLUG");

namespace {

// Opaque ALSA info structs live in these fixed buffers (no snd_*_alloca: no alloca at all, and no
// heap on the re-open path). Sizes with libasound 1.2.11: pcm info 288, ctl card info 376 bytes.
constexpr std::size_t kInfoBytes = 512;

// Copies an untrusted C string into `dst` (bounded, always NUL-terminated); null -> empty.
// Returns true when the string did not fit; then it is cut at a UTF-8 code point boundary, so the
// sanitiser does not see a broken sequence the OS did not send.
template <std::size_t N>
bool CopyBounded(char (&dst)[N], const char* src) noexcept {
  std::memset(dst, 0, N);
  if (src == nullptr) return false;
  std::size_t n = 0;
  while (n + 1u < N && src[n] != '\0') ++n;
  const bool cut = src[n] != '\0';
  if (cut) {
    while (n > 0u && (static_cast<unsigned char>(src[n]) & 0xC0u) == 0x80u) --n;
  }
  std::memcpy(dst, src, n);
  return cut;
}

void ReadCard(int card, AlsaEndpointRaw* out) noexcept {
  char ctlName[24] = {};
  const int len = std::snprintf(ctlName, sizeof(ctlName), "hw:%d", card);
  if (len <= 0 || static_cast<std::size_t>(len) >= sizeof(ctlName)) return;
  if (snd_ctl_card_info_sizeof() > kInfoBytes) return;
  snd_ctl_t* ctl = nullptr;
  if (snd_ctl_open(&ctl, ctlName, 0) < 0 || ctl == nullptr) return;
  alignas(std::max_align_t) unsigned char buf[kInfoBytes] = {};
  auto* info = reinterpret_cast<snd_ctl_card_info_t*>(buf);
  if (snd_ctl_card_info(ctl, info) >= 0) {
    out->hasCard = true;
    CopyBounded(out->cardDriver, snd_ctl_card_info_get_driver(info));
    out->cardNameCut = CopyBounded(out->cardName, snd_ctl_card_info_get_name(info));
  }
  snd_ctl_close(ctl);
}

}  // namespace

void ReadAlsaEndpointRaw(snd_pcm_t* pcm, const char* pcmName, bool privateConfig,
                         AlsaEndpointRaw* out) noexcept {
  if (out == nullptr) return;
  *out = AlsaEndpointRaw{};
  out->pcmNameCut = CopyBounded(out->pcmName, pcmName);
  out->privateConfig = privateConfig;
  if (pcm == nullptr) return;
  out->pcmType = static_cast<int>(snd_pcm_type(pcm));
  if (snd_pcm_info_sizeof() > kInfoBytes) return;
  alignas(std::max_align_t) unsigned char buf[kInfoBytes] = {};
  auto* info = reinterpret_cast<snd_pcm_info_t*>(buf);
  if (snd_pcm_info(pcm, info) < 0) return;
  CopyBounded(out->pcmId, snd_pcm_info_get_id(info));
  const int card = snd_pcm_info_get_card(info);
  if (card >= 0 && !privateConfig) ReadCard(card, out);
}

}  // namespace snd::platform::detail

#endif  // defined(__linux__)
