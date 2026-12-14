// Textures and loops: sparkle, zap (one-shots), alarm, wind, rain, fire, engine (endless)
// (recipe_parts.hpp).
#include "recipe_parts.hpp"

namespace snd::tool::suggest::parts {
namespace {

// A random level in [0, 1], new every 1 / hz: hold^2.
std::string Flicker(PatchBuilder& b, float hz) {
  const std::string h = b.Hold(hz);
  return b.Mul(h, h);
}

// base + (1 - base) * x for x in [0, 1] (or [-1, 1] for a swing around 1 - base).
std::string Mod(PatchBuilder& b, const std::string& x, float depth) {
  return b.Add(b.Gain(x, depth), b.Const(1.0f - depth));
}

}  // namespace

PatchSpec Sparkle(const KnobValues& k) {
  const float len = k[1] / 1000.0f;
  PatchBuilder b;
  const std::string a = b.Mul(b.Osc("sine", k[0]), Flicker(b, k[2]));
  const std::string c = b.Mul(b.Osc("sine", k[0] * 1.5f), Flicker(b, k[2] * 1.37f));
  return b.Finish(b.Mul(b.Add(a, c), b.Adsr(0.01f, len, 0.0f, 0.05f)), len);
}

PatchSpec Zap(const KnobValues& k) {
  const float len = k[1] / 1000.0f;
  PatchBuilder b;
  const std::string buzz = b.Mul(b.Osc(k[3] < 0.5f ? "saw" : "square", k[0]), b.Hold(k[2]));
  const std::string hiss = b.Gain(b.Noise(), 0.4f);
  const std::string raw = b.Clip(b.Add(buzz, hiss), 0.8f);
  return b.Finish(b.Mul(raw, b.Adsr(0.001f, len, 0.0f, 0.01f)), len);
}

PatchSpec Alarm(const KnobValues& k) {
  PatchBuilder b;
  const std::string square = b.Clip(b.Gain(b.Lfo(k[1]), 16.0f), 1.0f);  // +-1 at rateHz
  const std::string gate = b.Add(b.Gain(square, 0.5f), b.Const(0.5f));   // 0 / 1
  return b.Finish(b.Gain(b.Mul(b.Osc(Wave(k[2]), k[0]), gate), 0.5f), 0.0);
}

PatchSpec Wind(const KnobValues& k) {
  PatchBuilder b;
  const std::string air = b.Lowpass(b.Noise(), Cutoff(k[1], 200.0f, 3000.0f));
  return b.Finish(b.Gain(b.Mul(air, Mod(b, b.Lfo(k[0]), 0.5f)), 2.0f), 0.0);
}

PatchSpec Rain(const KnobValues& k) {
  PatchBuilder b;
  const std::string hiss = b.Lowpass(b.Noise(), Cutoff(k[1], 2000.0f, 12000.0f));
  return b.Finish(b.Mul(hiss, Mod(b, Flicker(b, k[0]), 0.6f)), 0.0);
}

PatchSpec Fire(const KnobValues& k) {
  PatchBuilder b;
  const std::string noise = b.Noise();
  const std::string f = Flicker(b, k[0]);
  const std::string crackle = b.Gain(b.Mul(b.Lowpass(noise, Cutoff(k[1], 800.0f, 6000.0f)), b.Mul(f, f)), 3.0f);
  const std::string rumble = b.Gain(b.Lowpass(noise, 150.0f), 1.5f);
  return b.Finish(b.Add(crackle, rumble), 0.0);
}

PatchSpec Engine(const KnobValues& k) {
  PatchBuilder b;
  const std::string body = b.Lowpass(b.Osc("saw", k[0]), Cutoff(k[2], 200.0f, 4000.0f));
  return b.Finish(b.Gain(b.Mul(body, Mod(b, b.Lfo(k[1]), 0.3f)), 0.8f), 0.0);
}

}  // namespace snd::tool::suggest::parts
