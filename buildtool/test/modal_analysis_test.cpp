// Contract 1.4 stage 3 (D-251, D-252): modal synths in the project ("modes" or "analyze" a WAV)
// and the analysis that turns a recording into modes.
#include <cmath>
#include <string>
#include <vector>

#include "mini_project.hpp"
#include "modal_analysis.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/test/test.hpp"

namespace bt = snd::buildtool;
namespace md = snd::bank_format::modal;
using mini::Project;

namespace {
constexpr double kTau = 6.283185307179586;
struct Truth {
  double hz, decay, amplitude;
};
// A struck sound: decaying sines from frame `onset`, 48 kHz, `seconds` long.
bt::PcmData Struck(const std::vector<Truth>& modes, double seconds, std::size_t onset = 0, unsigned channels = 1) {
  bt::PcmData p;
  p.channels = channels;
  p.sampleRate = 48000;
  p.frames = static_cast<std::uint64_t>(seconds * 48000);
  p.samples.assign(p.frames * channels, 0.0f);
  for (std::size_t n = onset; n < p.frames; ++n) {
    double y = 0;
    const double t = static_cast<double>(n - onset);
    for (const auto& m : modes)
      y += m.amplitude * std::exp(-std::log(1000.0) * t / (m.decay * 48000)) * std::sin(kTau * m.hz * t / 48000);
    for (unsigned c = 0; c < channels; ++c) p.samples[n * channels + c] = static_cast<float>(y);
  }
  return p;
}
const md::Mode* Near(const std::vector<md::Mode>& found, double hz) {
  const md::Mode* best = nullptr;
  for (const auto& m : found)
    if (!best || std::abs(m.hz - hz) < std::abs(best->hz - hz)) best = &m;
  return best;
}
}  // namespace

SND_TEST(ModalAnalysis, RecoversTheModesOfAStruckSound) {
  const std::vector<Truth> truth = {{440, 0.8, 0.5}, {1250, 0.4, 0.3}, {3100, 0.2, 0.15}};
  for (unsigned channels : {1u, 2u}) {
    const auto pcm = Struck(truth, 1.5, 300, channels);
    std::vector<md::Mode> found;
    std::string why;
    bt::ModalAnalysisOptions o;
    o.maxModes = 3;
    SND_REQUIRE(bt::AnalyzeModes(pcm, o, &found, &why));
    SND_REQUIRE_EQ(found.size(), 3u);
    for (const auto& t : truth) {
      const auto* m = Near(found, t.hz);
      SND_REQUIRE(m != nullptr);
      SND_CHECK_NEAR(m->hz, t.hz, t.hz * 0.002);
      SND_CHECK_NEAR(m->decaySeconds, t.decay, t.decay * 0.05);
      SND_CHECK_NEAR(m->amplitude, t.amplitude, t.amplitude * 0.05);
    }
  }
}

SND_TEST(ModalAnalysis, KeepsTheStrongestModesAndRefusesSilence) {
  const auto pcm = Struck({{300, 1, 0.6}, {900, 0.5, 0.05}, {2000, 0.5, 0.3}}, 1.0);
  std::vector<md::Mode> found;
  std::string why;
  bt::ModalAnalysisOptions o;
  o.maxModes = 2;
  SND_REQUIRE(bt::AnalyzeModes(pcm, o, &found, &why));
  SND_REQUIRE_EQ(found.size(), 2u);
  SND_CHECK_NEAR(found[0].hz, 300, 1);
  SND_CHECK_NEAR(found[1].hz, 2000, 4);
  bt::PcmData silent;
  silent.channels = 1;
  silent.sampleRate = 48000;
  silent.frames = 4800;
  silent.samples.assign(4800, 0.0f);
  SND_CHECK(!bt::AnalyzeModes(silent, o, &found, &why));
  SND_CHECK(!why.empty());
  bt::PcmData empty;
  SND_CHECK(!bt::AnalyzeModes(empty, o, &found, &why));
}

SND_TEST(ModalAnalysis, ProjectModalSynths) {
  Project p("modal");
  p.Minimal();
  p.Wav("audio/bell.wav", Struck({{660, 1.2, 0.4}, {1830, 0.6, 0.2}}, 1.0), bt::WavSampleFormat::Float32);
  p.Add("events/Hit.json", "event", "Hit",
        "\"bank\": \"Main\", \"tracks\": [{\"clips\": ["
        "{\"synth\": {\"kind\": \"modal\", \"modes\": [[440, 0.5, 0.3], [1210, 0.2, 0.1]], \"excitation\": \"noise\", "
        "\"burstMs\": 3, \"brightnessHz\": 4000, \"jitterCents\": 8, \"decayScale\": 1.5}},"
        "{\"synth\": {\"kind\": \"modal\", \"analyze\": {\"file\": \"audio/bell.wav\", \"modes\": 4}}}]}]");
  bt::Diagnostics d;
  bt::BuildResult r;
  const bool ok = p.Build(&d, &r);
  SND_CHECK_MSG(ok, "%s", mini::Dump(d).c_str());
  SND_REQUIRE(ok && !r.banks.empty());
  SND_CHECK_EQ(r.banks[0].data.synths, 2u);
  // Two MODL programs: 32 + 2 x 12 and 32 + (up to 4) x 12 bytes, inside the synth bytes.
  SND_CHECK(r.banks[0].data.synthBytes >= 56u + 44u);
  // Every modal member is known to the project schema (no "unknown member" warning).
  for (const bt::Diagnostic& x : d.items()) {
    SND_CHECK_MSG(x.severity != bt::Severity::Warning, "%s", x.message.c_str());
  }
}

SND_TEST(ModalAnalysis, ProjectModalErrors) {
  struct Case {
    const char* synth;
    const char* needle;
  };
  const Case cases[] = {
      {R"({"kind": "modal"})", "exactly one"},
      {R"({"kind": "modal", "modes": [[440, 1, 1]], "analyze": {"file": "audio/a.wav"}})", "exactly one"},
      {R"({"kind": "modal", "modes": []})", "modes"},
      {R"({"kind": "modal", "modes": [[440, 1]]})", "a mode is"},
      {R"({"kind": "modal", "modes": [[440, 100, 1]]})", "outside its range"},
      {R"({"kind": "modal", "modes": [[440, 1, 1]], "burstMs": 500})", "outside its range"},
      {R"({"kind": "modal", "analyze": {"file": "audio/none.wav"}})", "readable"},
      {R"({"kind": "modal", "analyze": {"file": "audio/a.wav", "modes": 40}})", "modes"},
  };
  for (const auto& c : cases) {
    Project p("modal-bad");
    p.Minimal();
    p.Add("events/Hit.json", "event", "Hit",
          std::string("\"bank\": \"Main\", \"tracks\": [{\"clips\": [{\"synth\": ") + c.synth + "}]}]");
    bt::Diagnostics d;
    const bool ok = p.Build(&d);
    SND_CHECK_MSG(!ok && mini::Dump(d).find(c.needle) != std::string::npos, "%s: %s", c.synth, mini::Dump(d).c_str());
  }
}
