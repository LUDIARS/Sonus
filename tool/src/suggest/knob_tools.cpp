// Seeded knob variations and knob summaries (suggester.hpp).
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "snd/tool/suggest/suggester.hpp"

namespace snd::tool::suggest {
namespace {

std::uint64_t SplitMix(std::uint64_t& s) {
  std::uint64_t z = (s += 0x9E3779B97F4A7C15ull);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}

// Uniform in [-1, 1].
double Unit(std::uint64_t& s) { return double(SplitMix(s) >> 11) / double(1ull << 53) * 2.0 - 1.0; }

const char* Unit(const char* knob) {
  const std::string k = knob;
  if (k == "pitchHz" || k == "rateHz") return " Hz";
  if (k == "lengthMs") return " ms";
  return "";
}

}  // namespace

KnobValues Vary(const Recipe& r, const KnobValues& knobs, std::uint64_t seed) {
  KnobValues out = knobs;
  out.resize(r.knobs.size());
  std::uint64_t s = seed;
  for (std::size_t i = 0; i < out.size(); ++i) {
    const double u = Unit(s);
    const auto& k = r.knobs[i];
    out[i] = k.logScale ? static_cast<float>(out[i] * std::pow(1.4, u)) : static_cast<float>(out[i] + 0.25 * u);
    out[i] = std::clamp(out[i], k.min, k.max);
  }
  return out;
}

std::string DescribeKnobs(const Recipe& r, const KnobValues& knobs) {
  std::string out;
  for (std::size_t i = 0; i < r.knobs.size() && i < knobs.size(); ++i) {
    char buf[64];
    const float v = knobs[i];
    if (r.knobs[i].logScale) {
      std::snprintf(buf, sizeof buf, "%s %.*f%s", r.knobs[i].name, v < 10.0f ? 2 : 0, double(v), Unit(r.knobs[i].name));
    } else {
      std::snprintf(buf, sizeof buf, "%s %.2f", r.knobs[i].name, double(v));
    }
    if (!out.empty()) out += ", ";
    out += buf;
  }
  return out;
}

}  // namespace snd::tool::suggest
