// What the suggester measures in a sound to compare it with another (WAV -> patch fitting).
//
// From a mono signal (analysis stops after kMaxAnalysisSeconds):
//   lengthSeconds  until the level stays 50 dB under the peak (RMS of 10 ms frames)
//   attackSeconds  time of the loudest frame
//   envelope       kEnvelopePoints levels over the length, dB under the peak / 60, in [0, 1]
//   centroidHz     spectral centroid (1024-point frames, energy weighted)
//   flatness       spectral flatness in [0, 1] (0 = a tone, 1 = white noise)
//   sweep          log2(centroid of the last third / of the first third): > 0 rises, < 0 falls
//   pitchHz        autocorrelation pitch of the loudest part (0 = none), clarity in [0, 1]
// Distance compares two Features; Similarity = exp(-Distance) in (0, 1].
#ifndef SND_TOOL_SUGGEST_FEATURES_HPP
#define SND_TOOL_SUGGEST_FEATURES_HPP

#include <array>
#include <cstdint>
#include <vector>

namespace snd::tool::suggest {

inline constexpr std::uint32_t kEnvelopePoints = 24;
inline constexpr double kMaxAnalysisSeconds = 10.0;

struct Features {
  bool silent = true;
  double lengthSeconds = 0.0;
  double attackSeconds = 0.0;
  std::array<float, kEnvelopePoints> envelope{};
  double centroidHz = 0.0;
  double flatness = 0.0;
  double sweep = 0.0;
  double pitchHz = 0.0;
  double clarity = 0.0;
};

// Mono mix of interleaved samples.
std::vector<float> MonoMix(const std::vector<float>& interleaved, std::uint32_t channels);
Features Analyze(const std::vector<float>& mono, std::uint32_t sampleRate);
double Distance(const Features& target, const Features& candidate);
double Similarity(const Features& target, const Features& candidate);

}  // namespace snd::tool::suggest

#endif  // SND_TOOL_SUGGEST_FEATURES_HPP
