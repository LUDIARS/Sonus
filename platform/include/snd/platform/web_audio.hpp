// Browser audio unlock for the Web Audio backend (CONTRACTS.md D-220).
//
// Browsers create an AudioContext suspended and let it run only after the
// person has interacted with the page (autoplay policy). The Web Audio
// backend (OutputBackend::WebAudio, Emscripten builds) opens its context
// suspended and plays silence-free output only once it runs, so the game
// calls ResumeWebAudio() from its own input handling, inside the handler of a
// user gesture (pointer down / up, key down, touch end). Sonus never installs
// page event handlers itself: the game owns its input.
//
// Thread: the browser main thread (the thread that runs the page's event
// handlers). Everywhere else than an Emscripten build this is a no-op that
// returns false, so callers need no #if.
#ifndef SND_PLATFORM_WEB_AUDIO_HPP
#define SND_PLATFORM_WEB_AUDIO_HPP

namespace snd::platform {

// Asks every open Web Audio output device to resume its AudioContext. Returns
// true if at least one context is running (or was asked to run) afterwards.
bool ResumeWebAudio() noexcept;

// True when at least one Web Audio context is running (the page was unlocked).
bool WebAudioRunning() noexcept;

}  // namespace snd::platform

#endif  // SND_PLATFORM_WEB_AUDIO_HPP
