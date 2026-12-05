// The Web Audio backend outside a browser (CONTRACTS.md D-220): a native build has
// no such backend, the factory gives no device for it, enumeration lists none and the
// unlock helper is a harmless no-op. The browser side is checked by the host's own
// wasm build (it needs a page and a user gesture).
#include <string>

#include "snd/base/allocator.hpp"
#include "snd/platform/device_enum.hpp"
#include "snd/platform/output_device.hpp"
#include "snd/platform/web_audio.hpp"
#include "snd/test/test.hpp"

using snd::platform::OutputBackend;

SND_TEST(WebAudioBackend, AbsentOutsideEmscripten) {
  SND_CHECK(!snd::platform::OutputBackendAvailable(OutputBackend::WebAudio));
  SND_CHECK(snd::platform::ResolveOutputBackend(OutputBackend::Default) != OutputBackend::WebAudio);
  SND_CHECK(snd::platform::CreateOutputDevice(OutputBackend::WebAudio, snd::base::DefaultAllocator()) == nullptr);
  snd::platform::OutputDeviceInfo info[2];
  SND_CHECK_EQ(snd::platform::EnumerateOutputDevices(OutputBackend::WebAudio, info, 2), 0u);
}

SND_TEST(WebAudioBackend, NameAndUnlockHelper) {
  SND_CHECK_EQ(std::string(snd::platform::OutputBackendName(OutputBackend::WebAudio)), std::string("webaudio"));
  SND_CHECK(!snd::platform::ResumeWebAudio());
  SND_CHECK(!snd::platform::WebAudioRunning());
}
