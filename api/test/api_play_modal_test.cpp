// Contract 1.4 stage 3 (D-251): snd_play_modal plays a set of decaying sinusoids without an
// event and ends by itself. Public C API -> captured 48 kHz device samples.
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#include "api_rig.hpp"

namespace {
using apitest::Rig;

snd_modal_desc Desc(const std::vector<snd_modal_mode>& modes) {
  snd_modal_desc d{};
  d.struct_size = sizeof(d);
  d.mode_count = static_cast<std::uint32_t>(modes.size() <= SND_MODAL_PLAY_MAX_MODES ? modes.size() : SND_MODAL_PLAY_MAX_MODES + 1u);
  d.modes = modes.data();
  d.decay_scale = 1.0f;
  d.volume = 1.0f;
  return d;
}
const apitest::End* EndOf(const Rig& r, snd_playback_handle h) {
  for (const auto& e : r.ev.ends) {
    if (e.handle == h.value) return &e;
  }
  return nullptr;
}
}  // namespace

SND_TEST(ApiPlayModal, RingsAndEndsByItself) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const std::vector<snd_modal_mode> modes = {{750.0f, 0.06f, 0.5f}, {1875.0f, 0.03f, 0.25f}};
  const snd_modal_desc d = Desc(modes);
  const snd_playback_handle h = snd_play_modal(r.sys, &d, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(4);
  SND_CHECK_EQ(snd_get_playback_state(r.sys, h), SND_PLAYBACK_STATE_PLAYING);
  // Both modes sound, the lower one louder.
  const std::uint64_t first = r.Frames() > 1024 ? r.Frames() - 1024 : 0;
  SND_CHECK(apitest::Level(r, first, 1024, 750.0) > apitest::Level(r, first, 1024, 1875.0));
  SND_CHECK(apitest::Level(r, first, 1024, 1875.0) > 1e-4);
  r.Step(40);  // 0.2 s: -100 dB after 0.1 s
  const apitest::End* e = EndOf(r, h);
  SND_REQUIRE(e != nullptr);
  SND_CHECK_EQ(e->reason, SND_END_COMPLETED);
}

SND_TEST(ApiPlayModal, TheModesAreCopiedAndTheSeedRepeats) {
  auto render = [](std::uint32_t seed, bool scribble) {
    Rig r;
    std::vector<snd_modal_mode> modes = {{1000.0f, 0.5f, 0.3f}, {2300.0f, 0.4f, 0.2f}};
    snd_modal_desc d = Desc(modes);
    d.jitter_cents = 30.0f;
    d.seed = seed;
    if (snd_play_modal(r.sys, &d, snd_emitter_handle{0}, nullptr).value == 0u) return std::vector<float>{};
    if (scribble) std::memset(modes.data(), 0xFF, modes.size() * sizeof(modes[0]));
    r.Step(8);
    std::vector<float> out;
    for (std::uint64_t i = 0; i < r.Frames(); ++i) out.push_back(r.At(i));
    return out;
  };
  const auto a = render(11u, false);
  SND_REQUIRE(!a.empty());
  SND_CHECK(render(11u, true) == a);
  SND_CHECK(render(12u, false) != a);
}

SND_TEST(ApiPlayModal, BadDescsAreRefused) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const std::vector<snd_modal_mode> one = {{440.0f, 1.0f, 0.5f}};
  auto refused = [&](const snd_modal_desc& d) { return snd_play_modal(r.sys, &d, snd_emitter_handle{0}, nullptr).value == 0u; };
  snd_modal_desc d = Desc(one);
  SND_CHECK(!refused(d));
  SND_CHECK(snd_play_modal(r.sys, nullptr, snd_emitter_handle{0}, nullptr).value == 0u);
  snd_modal_desc x = d;
  x.struct_size = 8u;
  SND_CHECK(refused(x));
  x = d;
  x.mode_count = 0u;
  SND_CHECK(refused(x));
  x = d;
  x.modes = nullptr;
  SND_CHECK(refused(x));
  x = d;
  x.excitation = 2u;
  SND_CHECK(refused(x));
  x = d;
  x.reserved[1] = 1u;
  SND_CHECK(refused(x));
  x = d;
  x.decay_scale = 0.0f;
  SND_CHECK(refused(x));
  x = d;
  x.burst_seconds = 0.2f;
  SND_CHECK(refused(x));
  x = d;
  x.volume = -1.0f;
  SND_CHECK(refused(x));
  const std::vector<snd_modal_mode> nan = {{std::numeric_limits<float>::quiet_NaN(), 1.0f, 0.5f}};
  SND_CHECK(refused(Desc(nan)));
  const std::vector<snd_modal_mode> slow = {{440.0f, 61.0f, 0.5f}};
  SND_CHECK(refused(Desc(slow)));
  // SND_MODAL_PLAY_MAX_MODES fit in the command; one more does not.
  const std::vector<snd_modal_mode> full(SND_MODAL_PLAY_MAX_MODES, snd_modal_mode{440.0f, 0.1f, 0.01f});
  SND_CHECK(!refused(Desc(full)));
  const std::vector<snd_modal_mode> over(SND_MODAL_PLAY_MAX_MODES + 1u, snd_modal_mode{440.0f, 0.1f, 0.01f});
  SND_CHECK(refused(Desc(over)));
}
