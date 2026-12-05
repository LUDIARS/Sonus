// ResumeWebAudio / WebAudioRunning outside Emscripten builds (CONTRACTS.md D-220):
// there is no Web Audio backend, so nothing to unlock.
#include "snd/platform/web_audio.hpp"

namespace snd::platform {

bool ResumeWebAudio() noexcept { return false; }
bool WebAudioRunning() noexcept { return false; }

}  // namespace snd::platform
