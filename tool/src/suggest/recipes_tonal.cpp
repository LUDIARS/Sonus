// Tonal one-shots: coin, jump, power-up, laser, hurt, click, beep (recipe_parts.hpp).
#include "recipe_parts.hpp"

namespace snd::tool::suggest::parts {
namespace {

// Knobs pitchHz, lengthMs, brightness; a sweep of `stages` steps by `ratio`.
PatchSpec Sweep(const KnobValues& k, float ratio, int stages) {
  const float len = k[1] / 1000.0f;
  PatchBuilder b;
  return b.Finish(b.Sum(Stages(b, Wave(k[2]), k[0], ratio, stages, len)), len);
}

}  // namespace

PatchSpec Coin(const KnobValues& k) { return Sweep(k, 4.0f / 3.0f, 2); }
PatchSpec Jump(const KnobValues& k) { return Sweep(k, 1.3f, 3); }
PatchSpec PowerUp(const KnobValues& k) { return Sweep(k, 1.5f, 3); }
PatchSpec Laser(const KnobValues& k) { return Sweep(k, 0.6f, 3); }
PatchSpec Hurt(const KnobValues& k) { return Sweep(k, 0.75f, 3); }

PatchSpec Click(const KnobValues& k) {
  const float len = k[1] / 1000.0f;
  PatchBuilder b;
  return b.Finish(b.Mul(b.Osc(Wave(k[2]), k[0]), b.Adsr(0.0005f, len, 0.0f, 0.005f)), len);
}

PatchSpec Beep(const KnobValues& k) {
  const float len = k[1] / 1000.0f;
  PatchBuilder b;
  const std::string tone = b.Mul(b.Osc(Wave(k[2]), k[0]), b.Adsr(0.005f, 0.02f, 0.8f, 0.03f));
  return b.Finish(b.Gain(tone, 0.5f), len);
}

}  // namespace snd::tool::suggest::parts
