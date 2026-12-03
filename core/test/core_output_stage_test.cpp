// The runtime-owned output stage (device-adaptive audio WP-07 §5, D-230) and "bit-identical when off".
//
// "Off" is proven against WP-06's baseline goldens (core/test/golden/baseline_*.sndg, captured from the
// core of 979a121 before any core edit): the three baseline scenes are rendered here again with the
// profile system ON (mode AUTO, binaural capacity 16) and an unknown or neutral device, and compared
// read-only and bit-exactly with the same files. The scenes below are copies of
// core_render_baseline_test.cpp (WP-06's; not edited) and must stay identical to them.
//
// Stage expectations come from the design: out = dry + a (wet - dry) with a linear over the transition
// (a ramp per sample), COMPACT_SPEAKER = 150 Hz high-pass (12 dB / octave) + low shelf + compressor,
// TELEVISION milder; a preset change goes through a = 0.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <vector>

#include "../src/core_impl.hpp"
#include "../src/output_stage.hpp"
#include "harness.hpp"
#include "snd/test/golden.hpp"

using namespace coretest;
using snd::HashId;
namespace pf = snd::core::profile;

namespace {

constexpr std::uint32_t kBlocks = 32;
constexpr snd::Id kObstruction = HashId("snd.obstruction");
constexpr double kRate = 48000.0;
constexpr std::uint32_t kN = 256;

// ---- copies of the baseline scenes (core_render_baseline_test.cpp) ---------------------------------
std::vector<float> Noise(std::size_t frames, std::uint32_t channels, std::uint32_t seed, float amp) {
  std::vector<float> d(frames * channels);
  std::uint32_t s = seed;
  for (float& v : d) {
    s = s * 1664525u + 1013904223u;
    v = amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return d;
}

TestBank SceneBank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 2u, 0, 0, 0.0f, {}, {TBus::Send{1u, -9.0f, 0u}}});
  b.buses.push_back(TBus{HashId("Reverb"), 2u, 0, 0, -6.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("mono"), 1, 48000, Noise(12000, 1, 17u, 0.4f), 0, 12000});
  b.assets.push_back(TAsset{HashId("stereo"), 2, 48000, Noise(9000, 2, 91u, 0.3f), 0, 9000});
  b.assets.push_back(TAsset{HashId("tone"), 1, 48000, Sine(48000, 523.25, 48000, 0.25f), 0, 48000});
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

void SceneStereo3d(Harness& h) {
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
}

void SceneSurround6(Harness& h) {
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
}

void SceneSnapshot(Harness& h) {
  SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("scene", SceneBank().Build(HashId("scene")))), SND_BANK_STATE_LOADED);
  SND_REQUIRE(h.sys->Play(HashId("tone2d"), snd_emitter_handle{0}, nullptr).value != 0);
  SND_REQUIRE(h.sys->Play(HashId("stereo2d"), snd_emitter_handle{0}, nullptr).value != 0);
  h.Clear();
  for (std::uint32_t k = 0; k < kBlocks; ++k) {
    if (k == 4) SND_REQUIRE_EQ(h.sys->ApplySnapshot(HashId("Quiet"), 0.5f, 0.05f), SND_OK);
    if (k == 20) SND_REQUIRE_EQ(h.sys->ApplySnapshot(HashId("Quiet"), 0.0f, 0.03f), SND_OK);
    h.Step();
  }
}
// ---- end of the copies -------------------------------------------------------------------------------

bool MatchesGolden(const Harness& h, const char* name) {
  snd::test::GoldenTolerance exact;
  exact.maxAbs = 0.0f;
  exact.maxMismatches = 0;
  const snd::test::AudioBuffer buf =
      snd::test::AudioBuffer::FromInterleaved(h.all.data(), h.Ch(), h.TotalFrames(), h.sys->SampleRate());
  const snd::test::GoldenResult r =
      snd::test::CompareGolden(SND_GOLDEN_DIR, name, buf, exact, snd::test::GoldenMode::Compare);
  if (!r.passed) snd::test::Note("%s: %s", name, r.summary.c_str());
  return r.passed;
}

snd_config Config(std::uint32_t mode = SND_OUTPUT_PROFILE_AUTO) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = mode;
  return c;
}

pf::DeviceInput Dev(std::uint32_t kind, std::uint32_t layout = SND_SPEAKER_LAYOUT_STEREO, std::uint32_t channels = 2) {
  return pf::DeviceInput{kind, 0u, layout, channels};
}

// A bank with one looping asset on Sfx (channels of the asset = channels of Sfx = the render's).
TestBank LoopBank(std::uint32_t channels, std::vector<float> data, std::uint64_t frames) {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 1u, channels, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, channels, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("src"), channels, 48000, std::move(data), 0, frames});
  TEvent e = SimpleEvent("src", 0);
  e.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(e);
  return b;
}

// Stereo asset: the same mono signal in both channels.
std::vector<float> Interleave(const std::vector<float>& mono, std::uint32_t channels) {
  std::vector<float> d(mono.size() * channels);
  for (std::size_t i = 0; i < mono.size(); ++i) {
    for (std::uint32_t c = 0; c < channels; ++c) d[i * channels + c] = mono[i];
  }
  return d;
}

// Renders `blocks` blocks of the looping source with `kind` reported at block `at` (UNKNOWN: never).
std::vector<float> RenderWith(std::uint32_t channels, const std::vector<float>& mono, std::uint32_t kind,
                              std::uint32_t blocks, snd_config cfg = Config(), std::uint32_t at = 2) {
  cfg.output_channels = channels;
  cfg.max_voice_channels = channels;
  Harness h(cfg);
  SND_CHECK_EQ(h.created, SND_OK);
  if (h.created != SND_OK) return {};
  const std::vector<float> data = Interleave(mono, channels);
  SND_CHECK_EQ(h.sys->GetBankState(h.Load("b", LoopBank(channels, data, mono.size()).Build(HashId("b")))),
               SND_BANK_STATE_LOADED);
  SND_CHECK(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
  h.Clear();
  for (std::uint32_t k = 0; k < blocks; ++k) {
    if (k == at && kind != SND_DEVICE_KIND_UNKNOWN) {
      SND_CHECK_EQ(h.sys->SetOutputDevice(Dev(kind, channels == 6 ? SND_SPEAKER_LAYOUT_SURROUND_5 :
                                                                    SND_SPEAKER_LAYOUT_STEREO, channels)),
                   SND_OK);
    }
    h.Step();
  }
  return h.all;
}

double Rms(const std::vector<float>& x, std::uint32_t stride, std::uint32_t ch, std::size_t from, std::size_t n) {
  double s = 0.0;
  for (std::size_t i = 0; i < n; ++i) s += double(x[(from + i) * stride + ch]) * double(x[(from + i) * stride + ch]);
  return std::sqrt(s / double(n));
}

double Db(double ratio) { return 20.0 * std::log10(ratio); }

// Loud / quiet alternation: 1 kHz at -6 dBFS for 0.5 s, then -30 dBFS for 0.5 s (long against the
// compressors' release, 150 / 200 ms, so the second half of each part is near the static curve).
constexpr std::size_t kHalf = 24000;
std::vector<float> Bursts(std::size_t frames) {
  std::vector<float> d(frames);
  for (std::size_t i = 0; i < frames; ++i) {
    const double amp = ((i / kHalf) % 2u) == 0u ? 0.5 : 0.5 * std::pow(10.0, -24.0 / 20.0);
    d[i] = static_cast<float>(amp * std::sin(6.283185307179586 * 1000.0 * double(i) / kRate));
  }
  return d;
}

// Loud-to-quiet RMS ratio (dB) of the second half of each part of the second-to-last pair, channel 0.
double BurstContrastDb(const std::vector<float>& y, std::uint32_t ch, std::size_t frames) {
  const std::size_t pair = (frames / (2u * kHalf)) - 2u;
  const std::size_t loud = pair * 2u * kHalf + kHalf / 2u, quiet = loud + kHalf;
  return Db(Rms(y, ch, 0, loud, kHalf / 2u) / Rms(y, ch, 0, quiet, kHalf / 2u));
}

}  // namespace

// ---- bit-identical when off ----------------------------------------------------------------------------

SND_TEST(CoreOutputStage, OffIsBitIdentical) {
  // The baseline scenes with profiles ON (AUTO, binaural capacity 16): unknown device, then a
  // neutral device reported before the scene (SPEAKERS: built-in PAN, no stage), then HDMI with a
  // surround layout (neutral too). Bit-exact against the goldens captured before any core edit.
  for (int variant = 0; variant < 3; ++variant) {
    const std::uint32_t kind = variant == 0 ? SND_DEVICE_KIND_UNKNOWN
                                            : (variant == 1 ? SND_DEVICE_KIND_SPEAKERS : SND_DEVICE_KIND_HDMI);
    auto prepare = [&](Harness& h, std::uint32_t render) {
      if (kind != SND_DEVICE_KIND_UNKNOWN) {
        SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(kind, kind == SND_DEVICE_KIND_HDMI ? SND_SPEAKER_LAYOUT_SURROUND_5
                                                                                     : SND_SPEAKER_LAYOUT_STEREO,
                                                  render)),
                       SND_OK);
      }
    };
    {
      snd_config cfg = Config();
      cfg.listener_mode = SND_LISTENER_WEIGHTED;
      cfg.max_listeners = 2;
      Harness h(cfg);
      SND_REQUIRE_EQ(h.created, SND_OK);
      prepare(h, 2);
      SceneStereo3d(h);
      SND_CHECK_MSG(MatchesGolden(h, "baseline_stereo3d"), "variant %d", variant);
    }
    {
      snd_config cfg = Config();
      cfg.output_channels = 6;
      Harness h(cfg);
      SND_REQUIRE_EQ(h.created, SND_OK);
      prepare(h, 6);
      SceneSurround6(h);
      SND_CHECK_MSG(MatchesGolden(h, "baseline_surround6"), "variant %d", variant);
    }
    {
      Harness h(Config());
      SND_REQUIRE_EQ(h.created, SND_OK);
      prepare(h, 2);
      SceneSnapshot(h);
      SND_CHECK_MSG(MatchesGolden(h, "baseline_snapshot"), "variant %d", variant);
      snd_output_profile_state s{};
      SND_REQUIRE_EQ(h.sys->GetOutputProfileState(&s), SND_OK);
      SND_CHECK_EQ(s.stage, SND_OUTPUT_STAGE_OFF);
      SND_CHECK_EQ(s.spatial_effective, SND_SPATIAL_MODE_PAN);
      // Speakers and 5.1 HDMI resolve to the same neutral fields: no switch (HANDOFF 07-4).
      SND_CHECK_EQ(s.change_count, 0u);
      SND_CHECK_EQ(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, 0u);
    }
  }
  // Same build: COMPACT_SPEAKER ramped in and out again gives the floats of OFF once the amount is 0.
  const std::vector<float> src = Noise(48000, 1, 5u, 0.3f);
  snd_config cfg = Config();
  cfg.output_profile_transition_ms = 20.0f;  // 960 frames
  std::vector<float> off, on;
  {
    Harness h(Config(SND_OUTPUT_PROFILE_OFF));
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("b", LoopBank(2, Interleave(src, 2), 48000).Build(HashId("b")))),
                   SND_BANK_STATE_LOADED);
    SND_REQUIRE(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
    h.Clear();
    h.Steps(40);
    off = h.all;
  }
  {
    Harness h(cfg);
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("b", LoopBank(2, Interleave(src, 2), 48000).Build(HashId("b")))),
                   SND_BANK_STATE_LOADED);
    SND_REQUIRE(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
    h.Clear();
    for (std::uint32_t k = 0; k < 40; ++k) {
      if (k == 2) SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
      if (k == 12) SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
      h.Step();
    }
    on = h.all;
  }
  SND_REQUIRE_EQ(off.size(), on.size());
  // On from block 2, off from block 12 over 960 frames (ends inside block 15): blocks 16.. are identical.
  const std::size_t first = std::size_t{16} * kN * 2u;
  SND_CHECK(std::memcmp(off.data(), on.data(), sizeof(float) * kN * 2u * 2u) == 0);  // before the switch
  SND_CHECK(std::memcmp(off.data() + first, on.data() + first, sizeof(float) * (off.size() - first)) == 0);
  bool differed = false;
  for (std::size_t i = std::size_t{4} * kN * 2u; i < std::size_t{12} * kN * 2u; ++i) differed |= off[i] != on[i];
  SND_CHECK(differed);  // and it did process in between
}

// ---- the presets --------------------------------------------------------------------------------------

SND_TEST(CoreOutputStage, CompactSpeakerCutsLowsAndCompresses) {
  const std::vector<float> low = Sine(48000, 50.0, kRate, 0.1f);  // -20 dBFS: below the threshold mostly
  const std::vector<float> off = RenderWith(2, low, SND_DEVICE_KIND_UNKNOWN, 120);
  const std::vector<float> on = RenderWith(2, low, SND_DEVICE_KIND_BUILTIN_SPEAKER, 120);
  const std::size_t from = 100u * kN, n = 16u * kN;
  for (std::uint32_t c = 0; c < 2; ++c) {
    const double a = ToneAmplitude(off, 2, c, from, n, 50.0, kRate);
    const double b = ToneAmplitude(on, 2, c, from, n, 50.0, kRate);
    snd::test::Note("COMPACT_SPEAKER, 50 Hz, channel %u: %.2f dB", c, Db(b / a));
    SND_CHECK(Db(b / a) <= -12.0);
  }
  // Dynamics: the loud / quiet contrast of the bursts shrinks.
  const std::vector<float> bursts = Bursts(2u * kHalf);
  const std::vector<float> boff = RenderWith(2, bursts, SND_DEVICE_KIND_UNKNOWN, 600);
  const std::vector<float> bon = RenderWith(2, bursts, SND_DEVICE_KIND_BUILTIN_SPEAKER, 600);
  const double cOff = BurstContrastDb(boff, 2, boff.size() / 2), cOn = BurstContrastDb(bon, 2, bon.size() / 2);
  snd::test::Note("COMPACT_SPEAKER burst contrast: %.2f dB off, %.2f dB on", cOff, cOn);
  SND_CHECK_NEAR(cOff, 24.0, 0.5);
  SND_CHECK(cOn < cOff - 6.0);
  // A 1 kHz tone is passed (high-pass and shelf far below): within the compressor's makeup / reduction.
  const std::vector<float> mid = Sine(48000, 1000.0, kRate, 0.01f);  // -40 dBFS: below threshold and knee
  const std::vector<float> moff = RenderWith(2, mid, SND_DEVICE_KIND_UNKNOWN, 60);
  const std::vector<float> mon = RenderWith(2, mid, SND_DEVICE_KIND_BUILTIN_SPEAKER, 60);
  const double g = Db(ToneAmplitude(mon, 2, 0, 40u * kN, 16u * kN, 1000.0, kRate) /
                      ToneAmplitude(moff, 2, 0, 40u * kN, 16u * kN, 1000.0, kRate));
  snd::test::Note("COMPACT_SPEAKER, 1 kHz at -40 dBFS: %+.2f dB (makeup 0 dB, low shelf below)", g);
  SND_CHECK(g <= 0.0);  // never louder than the input (no makeup)
  SND_CHECK(g > -1.0);  // and passed (high-pass 150 Hz, shelf at 300 Hz)
}

SND_TEST(CoreOutputStage, TelevisionIsMilder) {
  const std::vector<float> low = Sine(48000, 50.0, kRate, 0.1f);
  const std::vector<float> off = RenderWith(2, low, SND_DEVICE_KIND_UNKNOWN, 120);
  const std::vector<float> tv = RenderWith(2, low, SND_DEVICE_KIND_HDMI, 120);
  const std::vector<float> cs = RenderWith(2, low, SND_DEVICE_KIND_BUILTIN_SPEAKER, 120);
  const std::size_t from = 100u * kN, n = 16u * kN;
  const double a = ToneAmplitude(off, 2, 0, from, n, 50.0, kRate);
  const double dTv = Db(ToneAmplitude(tv, 2, 0, from, n, 50.0, kRate) / a);
  const double dCs = Db(ToneAmplitude(cs, 2, 0, from, n, 50.0, kRate) / a);
  snd::test::Note("50 Hz: TELEVISION %.2f dB, COMPACT_SPEAKER %.2f dB", dTv, dCs);
  SND_CHECK(dTv < -1.0);      // it does cut
  SND_CHECK(dTv > dCs + 6.0);  // less than the compact speaker
  const std::vector<float> bursts = Bursts(2u * kHalf);
  const std::vector<float> boff = RenderWith(2, bursts, SND_DEVICE_KIND_UNKNOWN, 600);
  const std::vector<float> btv = RenderWith(2, bursts, SND_DEVICE_KIND_HDMI, 600);
  const std::vector<float> bcs = RenderWith(2, bursts, SND_DEVICE_KIND_BUILTIN_SPEAKER, 600);
  const double cOff = BurstContrastDb(boff, 2, boff.size() / 2);
  const double cTv = BurstContrastDb(btv, 2, btv.size() / 2), cCs = BurstContrastDb(bcs, 2, bcs.size() / 2);
  snd::test::Note("burst contrast: off %.2f, TELEVISION %.2f, COMPACT_SPEAKER %.2f dB", cOff, cTv, cCs);
  SND_CHECK(cTv < cOff - 2.0);
  SND_CHECK(cTv > cCs + 2.0);
}

// ---- switching ------------------------------------------------------------------------------------------

SND_TEST(CoreOutputStage, RampHasNoStep) {
  // a(t) = (out - dry) / (wet - dry): dry from an OFF run, wet from a run whose ramp is the minimum
  // (240 frames) and has ended; the stage's state is reset at the same block in both ON runs.
  const std::vector<float> src = Noise(48000, 1, 77u, 0.3f);
  const std::uint32_t at = 4;
  snd_config slow = Config();
  slow.output_profile_transition_ms = 100.0f;  // F = 4800
  snd_config fast = Config();
  fast.output_profile_transition_ms = 0.0f;  // clamped to 240 frames
  const std::vector<float> dry = RenderWith(2, src, SND_DEVICE_KIND_UNKNOWN, 40);
  const std::vector<float> wet = RenderWith(2, src, SND_DEVICE_KIND_BUILTIN_SPEAKER, 40, fast, at);
  const std::vector<float> out = RenderWith(2, src, SND_DEVICE_KIND_BUILTIN_SPEAKER, 40, slow, at);
  const std::size_t c0 = std::size_t{at} * kN;
  std::uint32_t checked = 0;
  double worst = 0.0;
  for (std::size_t f = c0 + 240; f < c0 + 4800 + 2 * kN; ++f) {
    const double d = double(wet[f * 2]) - double(dry[f * 2]);
    if (std::fabs(d) < 1e-3) continue;
    const double a = (double(out[f * 2]) - double(dry[f * 2])) / d;
    const double model = std::min(1.0, double(f - c0) / 4800.0);
    worst = std::max(worst, std::fabs(a - model));
    ++checked;
  }
  snd::test::Note("amount ramp: %u samples checked, max |a - model| %.2e", checked, worst);
  SND_CHECK(checked > 1000u);
  SND_CHECK(worst < 1e-3);
  // Before the switch the output is the dry signal, bit for bit.
  SND_CHECK(std::memcmp(out.data(), dry.data(), sizeof(float) * c0 * 2u) == 0);
}

SND_TEST(CoreOutputStage, PresetSwitchGoesThroughZero) {
  // COMPACT_SPEAKER at 1, then HDMI (TELEVISION) with F = 5120: down to 0 over F / 2 = 2560 frames,
  // the parameters change (and the state resets) at the frame where a = 0, up over the remaining
  // 2560 frames, so the change ends at the switch clock + F. F / 2 is a whole number of blocks here so
  // that a reference run can reset its TELEVISION state at the same clock (switches start at block
  // starts); a change inside a block is covered by PresetChangeEndsWithTheTransition.
  // a(t) = (out - dry) / (wet - dry) with the wet signal of reference runs:
  // COMPACT_SPEAKER kept (down part), TELEVISION switched on at the same block with the minimum ramp
  // (up part; its state resets at the same clock, so its wet signal is the same).
  const std::vector<float> src = Noise(48000, 1, 3u, 0.3f);
  const std::uint32_t switchBlock = 40;
  const std::size_t c = std::size_t{switchBlock} * kN, zero = c + 2560u;
  const std::size_t up = zero;  // the new preset starts at the very frame where a = 0
  const std::uint32_t upBlock = static_cast<std::uint32_t>(up / kN);
  snd_config slow = Config();
  slow.output_profile_transition_ms = 5120.0f / 48.0f;  // F = 5120
  snd_config fast = Config();
  fast.output_profile_transition_ms = 0.0f;
  auto run = [&](const snd_config& cfg, std::uint32_t firstKind, std::uint32_t firstAt, std::uint32_t secondKind,
                 std::uint32_t secondAt) {
    Harness h(cfg);
    SND_CHECK_EQ(h.created, SND_OK);
    SND_CHECK_EQ(h.sys->GetBankState(h.Load("b", LoopBank(2, Interleave(src, 2), 48000).Build(HashId("b")))),
                 SND_BANK_STATE_LOADED);
    SND_CHECK(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
    h.Clear();
    for (std::uint32_t k = 0; k < 80; ++k) {
      if (k == firstAt) SND_CHECK_EQ(h.sys->SetOutputDevice(Dev(firstKind)), SND_OK);
      if (k == secondAt) SND_CHECK_EQ(h.sys->SetOutputDevice(Dev(secondKind)), SND_OK);
      h.Step();
    }
    return h.all;
  };
  const std::uint32_t never = 1000;
  const std::vector<float> dry = run(Config(), SND_DEVICE_KIND_UNKNOWN, never, SND_DEVICE_KIND_UNKNOWN, never);
  const std::vector<float> on = run(slow, SND_DEVICE_KIND_BUILTIN_SPEAKER, 2, SND_DEVICE_KIND_HDMI, switchBlock);
  const std::vector<float> compact = run(slow, SND_DEVICE_KIND_BUILTIN_SPEAKER, 2, SND_DEVICE_KIND_UNKNOWN, never);
  const std::vector<float> tv = run(fast, SND_DEVICE_KIND_HDMI, upBlock, SND_DEVICE_KIND_UNKNOWN, never);
  SND_REQUIRE(dry.size() == on.size() && on.size() == compact.size() && compact.size() == tv.size());
  // a = 0 at the swap frame: the output is the dry signal there, bit for bit.
  bool exact = true;
  for (std::size_t f = zero; f <= up; ++f) exact &= on[f * 2] == dry[f * 2] && on[f * 2 + 1] == dry[f * 2 + 1];
  SND_CHECK(exact);
  // Down part, and up part (after the reference's own 240-frame ramp): a follows the linear model.
  double worstDown = 0.0, worstUp = 0.0;
  std::uint32_t nDown = 0, nUp = 0;
  for (std::size_t f = c; f < zero; ++f) {
    const double d = double(compact[f * 2]) - double(dry[f * 2]);
    if (std::fabs(d) < 1e-3) continue;
    const double a = (double(on[f * 2]) - double(dry[f * 2])) / d;
    worstDown = std::max(worstDown, std::fabs(a - (1.0 - double(f - c) / 2560.0)));
    ++nDown;
  }
  for (std::size_t f = up + 240; f < up + 2560 + 2 * kN; ++f) {
    const double d = double(tv[f * 2]) - double(dry[f * 2]);
    if (std::fabs(d) < 1e-3) continue;
    const double a = (double(on[f * 2]) - double(dry[f * 2])) / d;
    worstUp = std::max(worstUp, std::fabs(a - std::min(1.0, double(f - up) / 2560.0)));
    ++nUp;
  }
  snd::test::Note("preset switch: down %u samples, max |a - model| %.2e; up %u samples, %.2e", nDown, worstDown,
                  nUp, worstUp);
  SND_CHECK(nDown > 500u && nUp > 500u);
  SND_CHECK(worstDown < 1e-3);
  SND_CHECK(worstUp < 1e-3);
}

SND_TEST(CoreOutputStage, SurroundChannels) {
  // 6-channel render, a 50 Hz tone in every channel: every channel is cut.
  const std::vector<float> low = Sine(48000, 50.0, kRate, 0.1f);
  const std::vector<float> off = RenderWith(6, low, SND_DEVICE_KIND_UNKNOWN, 120);
  const std::vector<float> on = RenderWith(6, low, SND_DEVICE_KIND_BUILTIN_SPEAKER, 120);
  for (std::uint32_t c = 0; c < 6; ++c) {
    const double a = ToneAmplitude(off, 6, c, 100u * kN, 16u * kN, 50.0, kRate);
    const double b = ToneAmplitude(on, 6, c, 100u * kN, 16u * kN, 50.0, kRate);
    SND_CHECK_MSG(a > 0.01 && Db(b / a) <= -12.0, "channel %u: %.2f dB (in %.4f)", c, Db(b / a), a);
  }
}

SND_TEST(CoreOutputStage, MetersSeeTheStage) {
  // Output loudness (meter 0) is measured after the output chain: the stage's gain change shows there.
  const std::vector<float> tone = Sine(48000, 1000.0, kRate, 0.5f);
  float lufs[2] = {0.0f, 0.0f};
  double rms[2] = {0.0, 0.0};
  for (int run = 0; run < 2; ++run) {
    snd_config c = Config();
    Harness h(c);
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("b", LoopBank(2, Interleave(tone, 2), 48000).Build(HashId("b")))),
                   SND_BANK_STATE_LOADED);
    SND_REQUIRE(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
    if (run == 1) SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
    h.Clear();
    h.Steps(800);  // > 3 s: short-term loudness of the steady part only
    h.sys->Update();
    snd_meter m{};
    SND_REQUIRE_EQ(h.sys->GetMeter(0u, &m), SND_OK);
    lufs[run] = m.loudness_short;
    rms[run] = Rms(h.all, 2, 0, h.TotalFrames() - 48000u, 48000u);
  }
  const double rmsDb = Db(rms[1] / rms[0]);
  snd::test::Note("stage on: output RMS %+.2f dB, short-term loudness %+.2f LU", rmsDb,
                  static_cast<double>(lufs[1] - lufs[0]));
  SND_CHECK(rmsDb < -3.0);
  SND_CHECK_NEAR(static_cast<double>(lufs[1] - lufs[0]), rmsDb, 0.5);
}

SND_TEST(CoreOutputStage, NanInputDoesNotLatch) {
  // A NaN block reaches the stage; afterwards the output is finite again (the effects reset).
  snd_config cfg = Config();
  Harness h(cfg);
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
  h.Steps(80);
  snd::core::System::Impl& im = *h.sys->impl();
  for (std::uint32_t i = 0; i < 2u * kN; ++i) im.rd.outBuf[i] = std::numeric_limits<float>::quiet_NaN();
  snd::core::OutputStageProcess(im);
  for (std::uint32_t i = 0; i < 2u * kN; ++i) im.rd.outBuf[i] = 0.25f;
  snd::core::OutputStageProcess(im);
  snd::core::OutputStageProcess(im);
  bool finite = true;
  for (std::uint32_t i = 0; i < 2u * kN; ++i) finite &= std::isfinite(im.rd.outBuf[i]);
  SND_CHECK(finite);
  h.Steps(4);
  for (float v : h.out) SND_CHECK(std::isfinite(v));
}

// ---- notes for D-230 ------------------------------------------------------------------------------------

namespace {
class TagCounter final : public snd::IAllocator {
 public:
  void* Allocate(std::size_t bytes, std::size_t align, snd::MemTag tag) override {
    void* p = snd::base::DefaultAllocator().Allocate(bytes, align, tag);
    log.push_back(Entry{p, bytes, tag});
    return p;
  }
  void Free(void* p, snd::MemTag tag) override { snd::base::DefaultAllocator().Free(p, tag); }
  struct Entry {
    void* p;
    std::size_t bytes;
    snd::MemTag tag;
  };
  std::vector<Entry> log;  // every allocator call, in order
};
}  // namespace

// Review test 12: the allocator calls and bytes this package adds at create, measured in the
// allocator's own log: the profile ramps and the output stage are two consecutive calls (nothing else
// of the package is allocated), for 2 and 8 channels, modes OFF / AUTO, and max_snapshots 1 (core
// refuses 0 in InitTables, before any code of this package runs: checked below).
SND_TEST(CoreOutputStage, AllocationNote) {
  struct Case {
    std::uint32_t channels, mode, snapshots;
  };
  const Case cases[] = {{2u, SND_OUTPUT_PROFILE_OFF, 64u}, {2u, SND_OUTPUT_PROFILE_AUTO, 64u},
                        {8u, SND_OUTPUT_PROFILE_OFF, 64u}, {8u, SND_OUTPUT_PROFILE_AUTO, 64u},
                        {2u, SND_OUTPUT_PROFILE_AUTO, 1u}};
  {
    snd::core::CoreLimits none;
    none.maxSnapshots = 0u;
    Harness h(Config(), none);
    SND_CHECK_EQ(h.created, SND_ERR_OUT_OF_BUDGET);  // the snapshot table needs a capacity (create.cpp)
  }
  for (const Case& k : cases) {
    snd_config c = Config(k.mode);
    c.output_channels = k.channels;
    c.max_voice_channels = k.channels;
    snd::core::CoreLimits limits;
    limits.maxSnapshots = k.snapshots;
    TagCounter counter;
    Harness h(c, limits, nullptr, 0, &counter);
    SND_REQUIRE_EQ(h.created, SND_OK);
    const snd::core::System::Impl& im = *h.sys->impl();
    std::size_t ramps = counter.log.size(), stage = counter.log.size();
    for (std::size_t i = 0; i < counter.log.size(); ++i) {
      if (counter.log[i].p == im.prof.snapWeight) ramps = i;
      if (counter.log[i].p == im.outStage.memory) stage = i;
    }
    SND_REQUIRE(ramps < counter.log.size() && stage < counter.log.size());
    SND_CHECK_EQ(stage, ramps + 1u);  // two consecutive calls: the package's whole delta
    const TagCounter::Entry& er = counter.log[ramps];
    const TagCounter::Entry& es = counter.log[stage];
    SND_CHECK(er.tag == snd::MemTag::Tables);
    SND_CHECK(es.tag == snd::MemTag::DspPool);
    SND_CHECK_EQ(er.bytes, std::size_t{k.snapshots} * sizeof(snd::TimedRamp));
    SND_CHECK_EQ(es.bytes, im.outStage.memoryBytes);
    SND_CHECK(es.bytes > 0u);
    snd::test::Note("48 kHz / 256 frames, %u ch, mode %u, max_snapshots %u: +2 allocator calls, +%zu bytes "
                    "(ramps %zu Tables + output stage %zu DspPool); create total %zu calls",
                    k.channels, k.mode, k.snapshots, er.bytes + es.bytes, er.bytes, es.bytes, counter.log.size());
    // One snapshot slot: renders and switches.
    if (k.snapshots == 1u) {
      SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
      h.Steps(4);
      snd_output_profile_state st{};
      SND_REQUIRE_EQ(h.sys->GetOutputProfileState(&st), SND_OK);
      SND_CHECK_EQ(st.stage, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    }
  }
}

// Review test 7a: an authored stage amount of 0.5: out = dry + 0.5 (wet - dry) per sample, against
// the OFF render (dry) and the amount-1 render (wet), the stage state reset at the same block in both.
SND_TEST(CoreOutputStage, AuthoredAmountMixes) {
  const std::vector<float> src = Noise(48000, 1, 41u, 0.3f);
  auto run = [&](float amount, bool on) {
    snd_config cfg = Config();
    cfg.output_profile_transition_ms = 0.0f;  // 240 frames
    Harness h(cfg);
    SND_CHECK_EQ(h.created, SND_OK);
    pf::Candidate row;
    row.id = 0xC7u;
    row.kindMask = 1u << SND_DEVICE_KIND_SPEAKERS;
    row.fields.spatial = SND_SPATIAL_MODE_PAN;
    row.fields.latency = SND_LATENCY_POLICY_DEVICE;
    row.fields.stage = SND_OUTPUT_STAGE_COMPACT_SPEAKER;
    row.fields.stageAmount = amount;
    h.sys->SetOutputProfileRowsForTesting(&row, 1u);
    SND_CHECK_EQ(h.sys->GetBankState(h.Load("b", LoopBank(2, Interleave(src, 2), 48000).Build(HashId("b")))),
                 SND_BANK_STATE_LOADED);
    SND_CHECK(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
    h.Clear();
    for (std::uint32_t k = 0; k < 40; ++k) {
      if (k == 4 && on) SND_CHECK_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
      h.Step();
    }
    snd_output_profile_state st{};
    h.sys->GetOutputProfileState(&st);
    if (on) SND_CHECK_EQ(st.stage_amount, amount);
    h.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
    return h.all;
  };
  const std::vector<float> dry = run(1.0f, false), wet = run(1.0f, true), half = run(0.5f, true);
  SND_REQUIRE(dry.size() == wet.size() && wet.size() == half.size());
  double worst = 0.0;
  for (std::size_t i = (4u * kN + 240u) * 2u; i < half.size(); ++i) {
    const double model = double(dry[i]) + 0.5 * (double(wet[i]) - double(dry[i]));
    worst = std::max(worst, std::fabs(double(half[i]) - model));
  }
  snd::test::Note("amount 0.5: max |out - (dry + 0.5 (wet - dry))| = %.2e", worst);
  SND_CHECK(worst < 1e-6);
  double spread = 0.0;
  for (std::size_t i = (4u * kN + 240u) * 2u; i < half.size(); ++i) spread = std::max(spread, std::fabs(double(wet[i]) - double(dry[i])));
  SND_CHECK(spread > 0.01);  // the stage does change the signal (the check above is not trivial)
}

// Review test 7b: at amount 0 the stage touches no buffer: the wet buffer keeps a guard pattern, the
// output keeps its bits, and the processed-range counter does not move (AUTO, unknown device; and
// after a ramp out).
SND_TEST(CoreOutputStage, OffTouchesNothing) {
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  snd::core::System::Impl& im = *h.sys->impl();
  snd::core::OutputStagePriv& st = im.outStage;
  h.Steps(10);
  SND_CHECK_EQ(st.processedRanges, 0u);
  const std::size_t wetFloats = std::size_t{st.channels} * st.frames;
  const std::uint32_t guard = 0x7FC0DEADu;  // a NaN payload no computation produces
  for (std::size_t i = 0; i < wetFloats; ++i) std::memcpy(&st.wet[i], &guard, sizeof(guard));
  std::vector<std::uint32_t> before(wetFloats);
  for (std::size_t i = 0; i < wetFloats; ++i) {
    im.rd.outBuf[i] = static_cast<float>(i) * 1e-3f;
    std::memcpy(&before[i], &im.rd.outBuf[i], sizeof(float));
  }
  snd::core::OutputStageProcess(im);
  bool wetKept = true, outKept = true;
  for (std::size_t i = 0; i < wetFloats; ++i) {
    std::uint32_t w = 0, o = 0;
    std::memcpy(&w, &st.wet[i], sizeof(w));
    std::memcpy(&o, &im.rd.outBuf[i], sizeof(o));
    wetKept &= w == guard;
    outKept &= o == before[i];
  }
  SND_CHECK(wetKept);
  SND_CHECK(outKept);
  SND_CHECK_EQ(st.processedRanges, 0u);
  // On, then off again: the counter stops once the amount is 0.
  SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
  h.Steps(80);
  SND_CHECK(st.processedRanges > 0u);
  SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_SPEAKERS)), SND_OK);
  h.Steps(80);  // 250 ms = 47 blocks: off
  const std::uint64_t after = st.processedRanges;
  h.Steps(40);
  SND_CHECK_EQ(st.processedRanges, after);
}

SND_TEST(CoreOutputStage, CostNote) {
  // The stage alone, called directly on the output buffer (amount 1, steady), and the render time of a
  // small scene with and without it. Recorded, not asserted (the load test asserts the budget).
  for (std::uint32_t channels : {2u, 8u}) {
    snd_config c = Config();
    c.output_channels = channels;
    c.max_voice_channels = channels;
    Harness h(c);
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
    h.Steps(80);  // amount 1, ramp ended
    snd::core::System::Impl& im = *h.sys->impl();
    std::uint32_t s = 1u;
    std::vector<double> ns;
    for (int i = 0; i < 2000; ++i) {
      for (std::uint32_t k = 0; k < channels * kN; ++k) im.rd.outBuf[k] = 0.25f * (snd::core::NextRandom(s) - 0.5f);
      const auto t0 = std::chrono::steady_clock::now();
      snd::core::OutputStageProcess(im);
      const auto t1 = std::chrono::steady_clock::now();
      ns.push_back(static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
    }
    std::sort(ns.begin(), ns.end());
    double sum = 0.0;
    for (double v : ns) sum += v;
    snd::test::Note("output stage alone, %u channels, 256 frames: avg %.2f us, p99 %.2f us, max %.2f us", channels,
                    sum / double(ns.size()) / 1000.0, ns[ns.size() * 99 / 100] / 1000.0, ns.back() / 1000.0);
  }
}

// Design decision (review item 5): the stage never raises the level. Onsets after silence at several
// levels and frequencies, and noise bursts, for both presets at amount 0.5 (authored row) and 1:
// max |out| <= max |in| over the whole run, up to the measured overshoot of the low cut's ringing.
namespace {
// Bursts after silence; *starts = the first frame of each burst (its region runs to the next burst).
std::vector<float> OnsetSignal(std::vector<std::size_t>* starts) {
  std::vector<float> d(10u * 48000u, 0.0f);
  std::uint32_t seed = 99u;
  std::size_t at = 9600;  // 0.2 s of silence first
  const double levels[] = {0.99, 0.5, 0.25, 0.1};
  const double freqs[] = {1000.0, 200.0, 60.0};
  for (double phase : {0.0, 1.5707963267948966}) {  // starting at 0 and at the peak (a step)
    for (double hz : freqs) {
      for (double amp : levels) {
        starts->push_back(at);
        for (std::size_t i = 0; i < 4800 && at + i < d.size(); ++i) {
          d[at + i] = static_cast<float>(amp * std::sin(6.283185307179586 * hz * double(i) / kRate + phase));
        }
        at += 4800 + 9600;  // 0.1 s on, 0.2 s silence
      }
    }
  }
  // Tones below the cut-off starting at their peak after silence (a near step into the high-pass) at
  // levels where the compressor acts little (0.1) or not at all (0.03, below its -24 dB threshold).
  const double peakStarts[][2] = {{60.0, 0.1}, {150.0, 0.03}};
  for (const auto& hzAmp : peakStarts) {
    starts->push_back(at);
    for (std::size_t i = 0; i < 4800 && at + i < d.size(); ++i) {
      d[at + i] = static_cast<float>(hzAmp[1] * std::cos(6.283185307179586 * hzAmp[0] * double(i) / kRate));
    }
    at += 4800 + 9600;
  }
  for (double amp : levels) {  // noise bursts
    starts->push_back(at);
    for (std::size_t i = 0; i < 2400 && at + i < d.size(); ++i) {
      seed = seed * 1664525u + 1013904223u;
      d[at + i] = static_cast<float>(amp * (static_cast<double>(seed >> 8) / 8388608.0 - 1.0));
    }
    at += 2400 + 9600;
  }
  return d;
}

std::vector<float> RenderOnsets(const std::vector<float>& mono, std::uint32_t kind, const pf::Candidate* row) {
  snd_config cfg = Config();
  cfg.output_profile_transition_ms = 0.0f;
  Harness h(cfg);
  SND_CHECK_EQ(h.created, SND_OK);
  if (h.created != SND_OK) return {};
  if (row != nullptr) h.sys->SetOutputProfileRowsForTesting(row, 1u);
  SND_CHECK_EQ(h.sys->GetBankState(h.Load("b", LoopBank(2, Interleave(mono, 2), mono.size()).Build(HashId("b")))),
               SND_BANK_STATE_LOADED);
  if (kind != SND_DEVICE_KIND_UNKNOWN) SND_CHECK_EQ(h.sys->SetOutputDevice(Dev(kind)), SND_OK);
  h.Steps(4);  // the stage (if any) is fully on before the source starts
  SND_CHECK(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
  h.Clear();
  h.Steps(static_cast<std::uint32_t>(mono.size() / kN));
  if (row != nullptr) {
    snd_output_profile_state st{};
    h.sys->GetOutputProfileState(&st);
    SND_CHECK_EQ(st.stage_amount, row->fields.stageAmount);
    h.sys->SetOutputProfileRowsForTesting(nullptr, 0u);
  }
  return h.all;
}

float Peak(const std::vector<float>& x) {
  float m = 0.0f;
  for (float v : x) m = std::max(m, std::fabs(v));
  return m;
}
}  // namespace

SND_TEST(CoreOutputStage, PresetsNeverRaiseTheLevel) {
  std::vector<std::size_t> starts;
  const std::vector<float> mono = OnsetSignal(&starts);
  starts.push_back(mono.size());
  const std::vector<float> dry = RenderOnsets(mono, SND_DEVICE_KIND_UNKNOWN, nullptr);
  const float in = Peak(dry);
  SND_REQUIRE(in > 0.9f);
  // Whole run: strict (no tolerance beyond float rounding). Per onset: the EQ's own transient on a hard
  // onset (before the compressor's attack acts) can exceed that onset's input peak. Bound from the
  // filter model: the low cut is a second-order Butterworth high-pass (Q 0.707, zeta = 1 / sqrt(2)); its
  // step response swings past zero by exp(-zeta pi / sqrt(1 - zeta^2)) = exp(-pi) = 0.0432 of the step,
  // and a tone below the cut-off starting at its peak is close to a step of the tone's amplitude. The
  // low shelf only cuts, the compressor only lowers the gain and the makeup is 0 dB, so nothing adds to
  // it: asserted <= 0.05 (exp(-pi) plus rounding margin; +1 dB of makeup, +12 %, would fail).
  // HANDOFF 07-2: the earlier bound 0.025 (from a measurement of onsets that did not include a
  // peak start below the cut-off at a level the compressor leaves alone) was too low.
  const float tolerance = 1e-6f;
  for (std::uint32_t stage : {SND_OUTPUT_STAGE_COMPACT_SPEAKER, SND_OUTPUT_STAGE_TELEVISION}) {
    for (float amount : {0.5f, 1.0f}) {
      pf::Candidate row;
      row.id = 0xC1u;
      row.kindMask = 1u << SND_DEVICE_KIND_SPEAKERS;
      row.fields.spatial = SND_SPATIAL_MODE_PAN;
      row.fields.latency = SND_LATENCY_POLICY_DEVICE;
      row.fields.stage = stage;
      row.fields.stageAmount = amount;
      const std::vector<float> out = RenderOnsets(mono, SND_DEVICE_KIND_SPEAKERS, &row);
      SND_REQUIRE_EQ(out.size(), dry.size());
      const float peak = Peak(out);
      // Per onset: each burst with the silence after it (where a filter would ring), against the same
      // region of the input.
      double worstOver = -1.0;
      for (std::size_t k = 0; k + 1 < starts.size(); ++k) {
        float pin = 0.0f, pout = 0.0f;
        for (std::size_t f = starts[k]; f < starts[k + 1] && f < dry.size() / 2; ++f) {
          for (std::uint32_t c = 0; c < 2; ++c) {
            pin = std::max(pin, std::fabs(dry[f * 2 + c]));
            pout = std::max(pout, std::fabs(out[f * 2 + c]));
          }
        }
        if (pin > 0.01f) worstOver = std::max(worstOver, double(pout) / double(pin) - 1.0);
      }
      snd::test::Note("stage %u, amount %.1f: max |out| %.6f, max |in| %.6f; worst onset region out/in - 1 = %+.5f",
                      stage, static_cast<double>(amount), static_cast<double>(peak), static_cast<double>(in),
                      worstOver);
      SND_CHECK(peak <= in + tolerance);
      SND_CHECK(worstOver <= 0.05);
    }
  }
}

// Review item 3: a preset change ends at the switch clock + F, where TRANSITIONING ends too, for F at
// the minimum (240), odd (601) and not a multiple of the block (1000); a reaches 0 and the change
// happens at the switch clock + F/2 (inside a block for all three).
SND_TEST(CoreOutputStage, PresetChangeEndsWithTheTransition) {
  for (std::uint32_t F : {240u, 601u, 1000u}) {
    snd_config c = Config();
    c.output_profile_transition_ms = static_cast<float>(F) / 48.0f;
    Harness h(c);
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
    h.Steps(20);
    const snd::core::OutputStagePriv& st = h.sys->impl()->outStage;
    SND_REQUIRE_EQ(st.loaded, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
    SND_REQUIRE_EQ(snd::core::RampValue(st.amount, h.TotalFrames()), 1.0f);
    SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_HDMI)), SND_OK);
    const std::size_t c0 = h.TotalFrames();  // the switch block's start clock
    h.Step();
    snd_output_profile_state s{};
    SND_REQUIRE_EQ(h.sys->GetOutputProfileState(&s), SND_OK);
    SND_CHECK_NEAR(s.transition_seconds * kRate, F, 1e-3);
    SND_CHECK(s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING);
    std::size_t cleared = 0;
    for (int k = 0; k < 20 && cleared == 0; ++k) {
      const std::size_t start = h.TotalFrames();
      h.Step();
      SND_REQUIRE_EQ(h.sys->GetOutputProfileState(&s), SND_OK);
      if ((s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u) cleared = start;
    }
    SND_REQUIRE(cleared != 0u);
    // TRANSITIONING clears at the first block start at or after c0 + F ...
    SND_CHECK(cleared >= c0 + F && cleared < c0 + F + kN);
    // ... and the stage is TELEVISION at its target there, its up-ramp running from c0 + F/2 to c0 + F.
    SND_CHECK_EQ(st.pending, 0u);
    SND_CHECK_EQ(st.loaded, SND_OUTPUT_STAGE_TELEVISION);
    SND_CHECK_EQ(st.amount.startClock, c0 + F / 2u);
    SND_CHECK_EQ(st.amount.startClock + st.amount.durationSamples, c0 + F);
    SND_CHECK_EQ(snd::core::RampValue(st.amount, c0 + F), 1.0f);
    SND_CHECK(snd::core::RampValue(st.amount, c0 + F - 1u) < 1.0f);
  }
}

// HANDOFF 07-1 (a freeze / re-selection with the same preset and amount must not change a sample):
// OutputStageSetTarget with the loaded preset, the amount it has reached and nothing pending keeps
// the ramp it has; a fresh target (another amount) still builds a new one.
SND_TEST(CoreOutputStage, SameTargetKeepsTheRamp) {
  Harness h(Config());
  SND_REQUIRE_EQ(h.created, SND_OK);
  SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
  h.Steps(60);  // the 250 ms switch (47 blocks) is over
  snd::core::Impl& im = *h.sys->impl();
  snd::core::OutputStagePriv& st = im.outStage;
  SND_REQUIRE_EQ(st.loaded, SND_OUTPUT_STAGE_COMPACT_SPEAKER);
  SND_REQUIRE_EQ(snd::core::RampValue(st.amount, im.clock), 1.0f);
  const snd::TimedRamp before = st.amount;
  // No audio thread inside RenderBlock: this thread stands in for UpdateOutputProfile.
  snd::core::OutputStageSetTarget(im, SND_OUTPUT_STAGE_COMPACT_SPEAKER, 1.0f, 1000u);
  SND_CHECK_EQ(std::memcmp(&st.amount, &before, sizeof(before)), 0);
  SND_CHECK_EQ(st.pending, 0u);
  snd::core::OutputStageSetTarget(im, SND_OUTPUT_STAGE_COMPACT_SPEAKER, 0.5f, 1000u);
  SND_CHECK_EQ(st.amount.from, 1.0f);
  SND_CHECK_EQ(st.amount.to, 0.5f);
  SND_CHECK_EQ(st.amount.startClock, im.clock);
  SND_CHECK_EQ(st.amount.durationSamples, 1000u);
}

// HANDOFF 07-1: a ramp whose two ends are equal is processed as steady. With a = 1 the output is the
// wet signal bit for bit, as with the settled ramp (y += 1 * (w - y) can be one ulp off w).
SND_TEST(CoreOutputStage, RampWithEqualEndsIsSteady) {
  std::vector<float> mono(48000);
  for (std::size_t i = 0; i < mono.size(); ++i) {  // a 200 Hz triangle + a 3 kHz square
    const std::size_t a = i % 240u, b = i % 16u;
    const float tri = a < 120u ? static_cast<float>(a) / 120.0f - 0.5f : 0.5f - static_cast<float>(a - 120u) / 120.0f;
    mono[i] = 0.4f * tri + 0.1f * (b < 8u ? 1.0f : -1.0f);
  }
  std::vector<float> out[2];
  for (int twin = 0; twin < 2; ++twin) {
    Harness h(Config());
    SND_REQUIRE_EQ(h.created, SND_OK);
    SND_REQUIRE_EQ(h.sys->GetBankState(h.Load("b", LoopBank(2, Interleave(mono, 2), mono.size()).Build(HashId("b")))),
                   SND_BANK_STATE_LOADED);
    SND_REQUIRE_EQ(h.sys->SetOutputDevice(Dev(SND_DEVICE_KIND_BUILTIN_SPEAKER)), SND_OK);
    SND_REQUIRE(h.sys->Play(HashId("src"), snd_emitter_handle{0}, nullptr).value != 0);
    h.Steps(60);  // the 250 ms switch (47 blocks) is over
    snd::core::Impl& im = *h.sys->impl();
    SND_REQUIRE_EQ(snd::core::RampValue(im.outStage.amount, im.clock), 1.0f);
    // Twin 1: the same value 1 as a running ramp {1 -> 1} over the next 20 blocks.
    if (twin == 1) im.outStage.amount = snd::TimedRamp{1.0f, 1.0f, im.clock, 20u * kN, 0u};
    h.Clear();
    h.Steps(20);
    out[twin] = h.all;
  }
  SND_REQUIRE_EQ(out[0].size(), out[1].size());
  std::size_t differ = 0;
  for (std::size_t i = 0; i < out[0].size(); ++i) {
    differ += std::memcmp(&out[0][i], &out[1][i], sizeof(float)) != 0 ? 1u : 0u;
  }
  SND_CHECK_EQ(differ, 0u);
}
