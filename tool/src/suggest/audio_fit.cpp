// Suggestions from a recorded sound (suggester.hpp, SuggestFromAudio).
//
// 1. Measure the target (features.hpp).
// 2. Seed every recipe's knobs from the measures (length, pitch, brightness from the centroid),
//    render them all in one batch and rank them by similarity.
// 3. Refine the best few: each round tries every knob one step up and one step down (all trials of
//    the round in one batch), keeps what gets closer, and halves the step.
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "snd/tool/suggest/suggester.hpp"

namespace snd::tool::suggest {
namespace {

struct Candidate {
  const Recipe* recipe = nullptr;
  KnobValues knobs;
  double distance = 1e9;
};

KnobValues Seed(const Recipe& r, const Features& t) {
  KnobValues k = DefaultKnobs(r);
  if (int i = KnobIndex(r, "lengthMs"); i >= 0 && !r.endless) k[i] = static_cast<float>(t.lengthSeconds * 1000.0);
  if (int i = KnobIndex(r, "pitchHz"); i >= 0 && t.pitchHz > 0.0) k[i] = static_cast<float>(t.pitchHz);
  if (int i = KnobIndex(r, "brightness"); i >= 0 && t.centroidHz > 0.0) {
    k[i] = static_cast<float>(std::log(t.centroidHz / 200.0) / std::log(8000.0 / 200.0));
  }
  for (std::size_t i = 0; i < k.size(); ++i) k[i] = std::clamp(k[i], r.knobs[i].min, r.knobs[i].max);
  return k;
}

// Renders and measures a batch; distance per candidate (1e9 where rendering failed).
bool Score(std::vector<Candidate>& batch, const Features& target, IPatchRenderer& renderer, std::string* error) {
  if (batch.empty()) return true;
  std::vector<PatchSpec> specs;
  std::vector<double> seconds;
  const double want = std::clamp(target.lengthSeconds, 0.5, kMaxAnalysisSeconds);
  for (const auto& c : batch) {
    specs.push_back(Build(*c.recipe, c.knobs));
    const double len = specs.back().LengthSeconds();
    seconds.push_back(std::min(kMaxAnalysisSeconds, std::max(want, len) + 0.2));
  }
  std::vector<std::vector<float>> out;
  if (!renderer.Render(specs, seconds, &out, error)) return false;
  for (std::size_t i = 0; i < batch.size() && i < out.size(); ++i) {
    batch[i].distance = Distance(target, Analyze(out[i], renderer.sampleRate()));
  }
  return true;
}

void Refine(std::vector<Candidate>& best, const Features& target, IPatchRenderer& renderer, std::uint32_t rounds,
            std::string* error) {
  double step = 1.0;  // log knobs: x/÷ 2^(step/2); linear knobs: +-step/4
  for (std::uint32_t round = 0; round < rounds; ++round, step *= 0.5) {
    std::vector<Candidate> trials;
    std::vector<std::size_t> owner;
    for (std::size_t b = 0; b < best.size(); ++b) {
      const Recipe& r = *best[b].recipe;
      for (std::size_t i = 0; i < r.knobs.size(); ++i) {
        for (int sign : {-1, 1}) {
          Candidate c = best[b];
          const auto& k = r.knobs[i];
          c.knobs[i] = k.logScale ? static_cast<float>(c.knobs[i] * std::pow(2.0, sign * step * 0.5))
                                  : static_cast<float>(c.knobs[i] + sign * step * 0.25);
          c.knobs[i] = std::clamp(c.knobs[i], k.min, k.max);
          if (c.knobs[i] == best[b].knobs[i]) continue;
          trials.push_back(std::move(c));
          owner.push_back(b);
        }
      }
    }
    if (!Score(trials, target, renderer, error)) return;
    for (std::size_t t = 0; t < trials.size(); ++t) {
      if (trials[t].distance < best[owner[t]].distance) best[owner[t]] = trials[t];
    }
  }
}

std::string Reason(const Features& t, const Features& c, double similarity) {
  char buf[256];
  std::snprintf(buf, sizeof buf, "近さ %.0f%%（長さ %.2f s / 元 %.2f s、明るさの重心 %.0f Hz / 元 %.0f Hz、ノイズ感 %.2f / 元 %.2f）",
                similarity * 100.0, c.lengthSeconds, t.lengthSeconds, c.centroidHz, t.centroidHz, c.flatness,
                t.flatness);
  return buf;
}

}  // namespace

AudioResult SuggestFromAudio(const std::vector<float>& interleaved, std::uint32_t channels, std::uint32_t sampleRate,
                             IPatchRenderer& renderer, const AudioOptions& options) {
  AudioResult result;
  if (channels == 0 || sampleRate == 0) {
    result.error = "no audio (channels or sample rate is 0)";
    return result;
  }
  result.pcmBytes = std::uint64_t(interleaved.size() / channels) * channels * 2u;
  result.target = Analyze(MonoMix(interleaved, channels), sampleRate);
  if (result.target.silent) {
    result.error = "the sound is silent";
    return result;
  }
  std::vector<Candidate> all;
  for (const auto& r : Recipes()) {
    if (!options.only.empty() && std::find(options.only.begin(), options.only.end(), r.id) == options.only.end()) continue;
    // Seeded from the measures, and as the recipe is (the measures can mislead: the pitch of a
    // sweep's loudest stage, a length cut by the noise floor).
    all.push_back({&r, Seed(r, result.target), 1e9});
    all.push_back({&r, DefaultKnobs(r), 1e9});
  }
  if (all.empty()) {
    result.error = "no recipe to try";
    return result;
  }
  if (!Score(all, result.target, renderer, &result.error)) return result;
  std::stable_sort(all.begin(), all.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
  // The better start of each recipe only.
  std::vector<Candidate> unique;
  for (const auto& c : all) {
    if (std::none_of(unique.begin(), unique.end(), [&](const Candidate& u) { return u.recipe == c.recipe; })) {
      unique.push_back(c);
    }
  }
  all = std::move(unique);
  const std::size_t keep = std::min<std::size_t>(all.size(), std::max(options.count, options.refineRecipes));
  all.resize(keep);
  std::vector<Candidate> refined(all.begin(), all.begin() + std::min<std::size_t>(keep, options.refineRecipes));
  Refine(refined, result.target, renderer, options.refineRounds, &result.error);
  if (!result.error.empty()) return result;
  std::copy(refined.begin(), refined.end(), all.begin());
  std::stable_sort(all.begin(), all.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
  all.resize(std::min<std::size_t>(all.size(), options.count));
  // Measure the winners once more for the explanation.
  std::vector<PatchSpec> specs;
  std::vector<double> seconds;
  for (const auto& c : all) {
    specs.push_back(Build(*c.recipe, c.knobs));
    seconds.push_back(std::min(kMaxAnalysisSeconds,
                               std::max(std::clamp(result.target.lengthSeconds, 0.5, kMaxAnalysisSeconds),
                                        specs.back().LengthSeconds()) + 0.2));
  }
  std::vector<std::vector<float>> out;
  if (!renderer.Render(specs, seconds, &out, &result.error)) return result;
  for (std::size_t i = 0; i < all.size(); ++i) {
    const Features f = Analyze(out[i], renderer.sampleRate());
    Suggestion s;
    s.recipe = all[i].recipe;
    s.knobs = all[i].knobs;
    s.patch = std::move(specs[i]);
    s.score = Similarity(result.target, f);
    s.programBytes = EncodeProgram(s.patch).size();
    s.reason = Reason(result.target, f, s.score);
    result.suggestions.push_back(std::move(s));
  }
  result.ok = true;
  return result;
}

}  // namespace snd::tool::suggest
