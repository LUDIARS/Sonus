// Noise-based one-shots: explosion, hit, footstep, whoosh (recipe_parts.hpp).
#include <algorithm>
#include <cmath>

#include "recipe_parts.hpp"

namespace snd::tool::suggest::parts {

const char* Wave(float brightness) {
  if (brightness < 0.34f) return "sine";
  if (brightness < 0.67f) return "triangle";
  return "square";
}

float Cutoff(float brightness, float lo, float hi) {
  return lo * static_cast<float>(std::pow(hi / lo, std::clamp(brightness, 0.0f, 1.0f)));
}

std::vector<std::string> Stages(PatchBuilder& b, const char* wave, float f0, float ratio, int stages,
                                float lengthSeconds) {
  std::vector<std::string> out;
  const float step = lengthSeconds / static_cast<float>(stages);
  float f = f0;
  for (int i = 0; i < stages; ++i) {
    const std::string osc = b.Osc(wave, f);
    const float peak = i == 0 ? 0.002f : step * static_cast<float>(i);
    const std::string env = b.Adsr(peak, step * 1.2f, 0.0f, 0.02f);
    out.push_back(b.Mul(osc, b.Mul(env, env)));
    f *= ratio;
  }
  return out;
}

// Noise through a lowpass, decaying, over a decaying sine thump.
static PatchSpec Boom(const KnobValues& k, float cutLo, float cutHi, float thumpShare) {
  const float len = k[1] / 1000.0f;
  PatchBuilder b;
  const std::string noise = b.Gain(b.Lowpass(b.Noise(), Cutoff(k[2], cutLo, cutHi)), 2.5f);
  const std::string noisy = b.Mul(noise, b.Adsr(0.002f, len, 0.0f, 0.02f));
  const std::string thump = b.Mul(b.Osc("sine", k[0]), b.Adsr(0.001f, len * thumpShare, 0.0f, 0.02f));
  return b.Finish(b.Add(noisy, thump), len);
}

PatchSpec Explosion(const KnobValues& k) { return Boom(k, 150.0f, 4000.0f, 0.4f); }
PatchSpec Hit(const KnobValues& k) { return Boom(k, 400.0f, 8000.0f, 0.6f); }

PatchSpec Footstep(const KnobValues& k) {
  const float len = k[1] / 1000.0f;
  PatchBuilder b;
  const std::string scuff = b.Mul(b.Gain(b.Lowpass(b.Noise(), Cutoff(k[2], 500.0f, 6000.0f)), 2.0f),
                                  b.Adsr(0.001f, len, 0.0f, 0.01f));
  const std::string thud = b.Mul(b.Osc("sine", k[0]), b.Adsr(0.001f, len * 0.5f, 0.0f, 0.01f));
  return b.Finish(b.Add(scuff, thud), len);
}

PatchSpec Whoosh(const KnobValues& k) {
  const float len = k[0] / 1000.0f;
  PatchBuilder b;
  const std::string air = b.Gain(b.Lowpass(b.Noise(), Cutoff(k[1], 300.0f, 6000.0f)), 2.5f);
  return b.Finish(b.Mul(air, b.Adsr(len * 0.5f, len * 0.5f, 0.0f, 0.02f)), len);
}

}  // namespace snd::tool::suggest::parts
