// Render baseline (device-adaptive audio WP-06 step 0): the audio of three fixed
// scenes, captured from the core sources of 979a121 BEFORE any binaural / output
// profile change, and compared bit-exactly ever after. "Bit-identical when off"
// (FINAL §3) is proven against these files, not by comparing two runs of the new
// code (which a regression of the shared pan path would pass).
//
// The configuration switches every new feature off explicitly
// (max_binaural_voices = 0, output_profile_mode = OFF) and LOD off. Do not edit
// the scenes: any change to them needs new goldens captured from 979a121.
// Capture: SND_UPDATE_GOLDEN=1 ctest -R core_render_baseline_test (only with the
// core sources of 979a121).
#include <cstdint>
#include <vector>

#include "harness.hpp"
#include "snd/test/golden.hpp"

using namespace coretest;
using snd::HashId;

namespace {

constexpr std::uint32_t kBlocks = 32;
constexpr snd::Id kObstruction = HashId("snd.obstruction");

// Tolerance: bit-exact in every configuration (fixed in step 0, never loosened).
snd::test::GoldenTolerance Exact() {
  snd::test::GoldenTolerance t;
  t.maxAbs = 0.0f;
  t.maxMismatches = 0;
  return t;
}

// Deterministic white noise (LCG), interleaved for `channels`.
std::vector<float> Noise(std::size_t frames, std::uint32_t channels, std::uint32_t seed, float amp) {
  std::vector<float> d(frames * channels);
  std::uint32_t s = seed;
  for (float& v : d) {
    s = s * 1664525u + 1013904223u;
    v = amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return d;
}

snd_config BaseConfig() {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.max_binaural_voices = 0;
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  return c;
}

snd::test::AudioBuffer Capture(const Harness& h) {
  return snd::test::AudioBuffer::FromInterleaved(h.all.data(), h.Ch(), h.TotalFrames(), h.sys->SampleRate());
}

// Buses: Sfx (row 0, send -> Reverb), Reverb (row 1, -6 dB), Master (row 2). Channels 0 = the output's.
TestBank SceneBank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 2u, 0, 0, 0.0f, {}, {TBus::Send{1u, -9.0f, 0u}}});
  b.buses.push_back(TBus{HashId("Reverb"), 2u, 0, 0, -6.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("mono"), 1, 48000, Noise(12000, 1, 17u, 0.4f), 0, 12000});
  b.assets.push_back(TAsset{HashId("stereo"), 2, 48000, Noise(9000, 2, 91u, 0.3f), 0, 9000});
  b.assets.push_back(TAsset{HashId("tone"), 1, 48000, Sine(48000, 523.25, 48000, 0.25f), 0, 48000});
  // Curves (contiguous per event): spread and reverb send by distance.
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::Spread),
                            static_cast<unsigned>(bf::CurveCompose::Max), {{0, 0.6f}, {8, 0.0f}}});
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::ReverbSend),
                            static_cast<unsigned>(bf::CurveCompose::Max), {{0, 0.1f}, {10, 0.7f}}});
  b.curves.push_back(TCurve{bf::kInputDistance, static_cast<unsigned>(bf::CurveTarget::Blend3D),
                            static_cast<unsigned>(bf::CurveCompose::Min), {{0, 0.3f}, {2, 1.0f}}});
  TEvent mono = SimpleEvent("mono3d", 0);
  mono.flags = bf::kEvent3D;
  mono.tracks[0].clips[0].loopCount = 0;
  mono.curves = {0u, 1u, 2u};
  b.events.push_back(mono);
  TEvent stereo = SimpleEvent("stereo3d", 1);
  stereo.flags = bf::kEvent3D;
  stereo.tracks[0].clips[0].loopCount = 0;
  stereo.curves = {0u, 1u};
  b.events.push_back(stereo);
  TEvent tone = SimpleEvent("tone3d", 2, 0, -3.0f);
  tone.flags = bf::kEvent3D;
  b.events.push_back(tone);
  TEvent flat = SimpleEvent("tone2d", 2, 0, -6.0f);
  flat.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(flat);
  TEvent flatStereo = SimpleEvent("stereo2d", 1, 0, -6.0f);
  flatStereo.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(flatStereo);
  b.snapshots.push_back(TSnapshot{HashId("Quiet"), {{0u, 0u, 0u, -12.0f}, {0u, 1u, 0u, 4.0f}}});
  return b;
}

void SetSeat(Harness& h, std::uint32_t index, snd_vec3 pos, snd_vec3 fwd, float weight) {
  const snd_listener_desc l{pos, fwd, {0, 1, 0}, {0, 0, 0}, weight, 1};
  SND_REQUIRE_EQ(h.sys->SetListener(index, &l), SND_OK);
}

void Place(Harness& h, snd_emitter_handle e, float x, float y, float z) {
  const snd_vec3 p{x, y, z}, f{0, 0, 1}, v{0, 0, 0};
  SND_REQUIRE_EQ(h.sys->SetTransform(e, &p, &f, &v), SND_OK);
}

}  // namespace

// Stereo render: moving 3D mono and stereo voices, a curve send and a bus send, obstruction,
// two weighted seats, a voice starting and one stopping mid-way.
SND_TEST(CoreRenderBaseline, Stereo3d) {
  snd_config cfg = BaseConfig();
  cfg.listener_mode = SND_LISTENER_WEIGHTED;
  cfg.max_listeners = 2;
  Harness h(cfg);
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("scene", SceneBank().Build(HashId("scene")))), SND_BANK_STATE_LOADED);
  SetSeat(h, 0, {0, 0, 0}, {0, 0, 1}, 0.7f);
  SetSeat(h, 1, {1.5f, 0, -1}, {1, 0, 0}, 0.3f);
  const snd_emitter_handle a = h.sys->CreateEmitter(), b = h.sys->CreateEmitter(), c = h.sys->CreateEmitter(),
                           d = h.sys->CreateEmitter();
  Place(h, a, -2, 0, 3);
  Place(h, b, 3, 1, -1);
  Place(h, c, 0.5f, 0, 6);
  Place(h, d, -4, 0, -2);
  SND_REQUIRE_EQ(h.sys->SetParamEmitter(c, kObstruction, 0.6f), SND_OK);
  SND_REQUIRE(h.sys->Play(HashId("mono3d"), a, nullptr).value != 0);
  SND_REQUIRE(h.sys->Play(HashId("stereo3d"), b, nullptr).value != 0);
  SND_REQUIRE(h.sys->Play(HashId("mono3d"), c, nullptr).value != 0);
  const snd_playback_handle stopping = h.sys->Play(HashId("stereo3d"), d, nullptr);
  SND_REQUIRE(stopping.value != 0);
  h.Clear();
  for (std::uint32_t k = 0; k < kBlocks; ++k) {
    const float s = static_cast<float>(k);
    Place(h, a, -2 + 0.2f * s, 0, 3 - 0.1f * s);
    Place(h, b, 3 - 0.25f * s, 1 - 0.05f * s, -1 + 0.15f * s);
    if (k == 9) SND_REQUIRE(h.sys->Play(HashId("tone3d"), d, nullptr).value != 0);
    if (k == 12) SND_REQUIRE_EQ(h.sys->Stop(stopping, 0.02f, nullptr), SND_OK);
    if (k == 18) SND_REQUIRE_EQ(h.sys->SetParamEmitter(c, kObstruction, 0.1f), SND_OK);
    if (k == 20) SetSeat(h, 1, {1.5f, 0, -1}, {0, 0, -1}, 0.5f);
    h.Step();
  }
  SND_REQUIRE_EQ(h.TotalFrames(), std::size_t{kBlocks} * h.Frames());
  SND_CHECK_GOLDEN("baseline_stereo3d", Capture(h), Exact());
}

// 6-channel render: 3D voices around the listener (front, sides, rear, above).
SND_TEST(CoreRenderBaseline, Surround6) {
  snd_config cfg = BaseConfig();
  cfg.output_channels = 6;
  Harness h(cfg);
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.Ch(), 6u);
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("scene", SceneBank().Build(HashId("scene")))), SND_BANK_STATE_LOADED);
  SetSeat(h, 0, {0, 0, 0}, {0, 0, 1}, 1.0f);
  const float pos[5][3] = {{0, 0, 3}, {-3, 0, 0.5f}, {2.5f, 0, -2.5f}, {0, 3, 0.2f}, {-1, 0, -4}};
  snd_emitter_handle e[5];
  for (int i = 0; i < 5; ++i) {
    e[i] = h.sys->CreateEmitter();
    Place(h, e[i], pos[i][0], pos[i][1], pos[i][2]);
    SND_REQUIRE(h.sys->Play(HashId(i % 2 == 0 ? "mono3d" : "stereo3d"), e[i], nullptr).value != 0);
  }
  h.Clear();
  for (std::uint32_t k = 0; k < kBlocks; ++k) {
    const float s = 0.05f * static_cast<float>(k);
    Place(h, e[0], 3 * std::sin(s), 0, 3 * std::cos(s));
    h.Step();
  }
  SND_CHECK_GOLDEN("baseline_surround6", Capture(h), Exact());
}

// 2D voices, a game snapshot at weight 0.5 with a fade, then released.
SND_TEST(CoreRenderBaseline, Snapshot) {
  Harness h(BaseConfig());
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("scene", SceneBank().Build(HashId("scene")))), SND_BANK_STATE_LOADED);
  SND_REQUIRE(h.sys->Play(HashId("tone2d"), snd_emitter_handle{0}, nullptr).value != 0);
  SND_REQUIRE(h.sys->Play(HashId("stereo2d"), snd_emitter_handle{0}, nullptr).value != 0);
  h.Clear();
  for (std::uint32_t k = 0; k < kBlocks; ++k) {
    if (k == 4) SND_REQUIRE_EQ(h.sys->ApplySnapshot(HashId("Quiet"), 0.5f, 0.05f), SND_OK);
    if (k == 20) SND_REQUIRE_EQ(h.sys->ApplySnapshot(HashId("Quiet"), 0.0f, 0.03f), SND_OK);
    h.Step();
  }
  SND_CHECK_GOLDEN("baseline_snapshot", Capture(h), Exact());
}
