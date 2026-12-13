// Contract 1.4 (D-246, D-247, D-248): sound as computable waveform data from the game.
// snd_play_patch / snd_play_granular play without an event, snd_set_playback_input and the
// patchInput curve targets drive Patch Input nodes, and the play's seed fixes Random nodes.
// Public C API -> captured 48 kHz device samples.
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "api_rig.hpp"
#include "mini_project.hpp"

namespace {
using apitest::Rig;
using Bytes = std::vector<std::uint8_t>;
constexpr double kTau = 6.283185307179586;

snd_patch_node Node(std::uint8_t op, std::uint8_t a = SND_PATCH_NO_INPUT, std::uint8_t b = SND_PATCH_NO_INPUT,
                    float a0 = 0, float a1 = 0, float a2 = 0, float a3 = 0) {
  snd_patch_node n{};
  n.op = op;
  n.a = a;
  n.b = b;
  n.arg[0] = a0;
  n.arg[1] = a1;
  n.arg[2] = a2;
  n.arg[3] = a3;
  return n;
}
snd_patch_desc Desc(const std::vector<snd_patch_node>& nodes) {
  snd_patch_desc d{};
  d.struct_size = sizeof(d);
  // A list longer than the limit still reaches the API as "too many nodes".
  const std::size_t count = nodes.size();
  d.node_count = count > SND_PATCH_MAX_NODES ? SND_PATCH_MAX_NODES + 1u : static_cast<std::uint32_t>(count);
  d.nodes = nodes.data();
  d.volume = 1.0f;
  return d;
}
// sine(hz) * gain -> output.
std::vector<snd_patch_node> Sine(float hz, float gain) {
  return {Node(SND_PATCH_OSCILLATOR, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, hz, 0.5f),
          Node(SND_PATCH_CONSTANT, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, gain), Node(SND_PATCH_MULTIPLY, 0, 1),
          Node(SND_PATCH_OUTPUT, 2)};
}
double Tail(const Rig& r, double hz, unsigned n = 4096) { return apitest::Level(r, r.Frames() - n, n, hz); }
const apitest::End* EndOf(const Rig& r, snd_playback_handle h) {
  for (const auto& e : r.ev.ends) {
    if (e.handle == h.value) return &e;
  }
  return nullptr;
}

SND_TEST(ApiPlayPatch, PlaysAGraphWithoutAnEvent) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const auto nodes = Sine(937.0f, 0.25f);
  const snd_patch_desc d = Desc(nodes);
  const snd_playback_handle h = snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(40);
  SND_CHECK_EQ(snd_get_playback_state(r.sys, h), SND_PLAYBACK_STATE_PLAYING);
  SND_CHECK_NEAR(Tail(r, 937.0), 0.25, 0.01);
  // The desc's volume multiplies the graph.
  Rig r2;
  snd_patch_desc half = d;
  half.volume = 0.5f;
  SND_REQUIRE(snd_play_patch(r2.sys, &half, snd_emitter_handle{0}, nullptr).value != 0u);
  r2.Step(40);
  SND_CHECK_NEAR(Tail(r2, 937.0), 0.125, 0.006);
  SND_CHECK_EQ(snd_stop(r.sys, h, 0.0f, nullptr), SND_OK);
  r.Step(8);
  const apitest::End* e = EndOf(r, h);
  SND_REQUIRE(e != nullptr);
  SND_CHECK_EQ(e->reason, SND_END_STOPPED);
}

// The nodes are copied by the call: the game may reuse its array at once.
SND_TEST(ApiPlayPatch, TheNodesAreCopied) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  auto nodes = Sine(600.0f, 0.3f);
  const snd_patch_desc d = Desc(nodes);
  SND_REQUIRE(snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr).value != 0u);
  std::memset(nodes.data(), 0xFF, nodes.size() * sizeof(nodes[0]));
  r.Step(40);
  SND_CHECK_NEAR(Tail(r, 600.0), 0.3, 0.01);
}

// gate_seconds > 0: the ADSR releases and the playback completes.
SND_TEST(ApiPlayPatch, GateEndsThePlayback) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const std::vector<snd_patch_node> nodes = {
      Node(SND_PATCH_OSCILLATOR, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 440.0f, 0.5f),
      Node(SND_PATCH_ADSR, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 0.005f, 0.01f, 0.5f, 0.02f),
      Node(SND_PATCH_MULTIPLY, 0, 1), Node(SND_PATCH_OUTPUT, 2)};
  snd_patch_desc d = Desc(nodes);
  d.gate_seconds = 0.05;
  const snd_playback_handle h = snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(40);  // 0.21 s
  const apitest::End* e = EndOf(r, h);
  SND_REQUIRE(e != nullptr);
  SND_CHECK_EQ(e->reason, SND_END_COMPLETED);
}

// D-246: an Input node reads snd_set_playback_input. Here it adds octaves to an oscillator.
SND_TEST(ApiPlayPatch, InputMovesTheOscillator) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const std::vector<snd_patch_node> nodes = {
      Node(SND_PATCH_INPUT, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 3.0f, 0.0f, 0.0f),  // index 3, no glide
      Node(SND_PATCH_OSCILLATOR, SND_PATCH_NO_INPUT, 0, 500.0f, 0.5f),                // b = octaves
      Node(SND_PATCH_CONSTANT, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 0.3f), Node(SND_PATCH_MULTIPLY, 1, 2),
      Node(SND_PATCH_OUTPUT, 3)};
  const snd_patch_desc d = Desc(nodes);
  const snd_playback_handle h = snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(40);
  SND_CHECK_NEAR(Tail(r, 500.0), 0.3, 0.01);  // the node's default (0 octaves)
  SND_CHECK(Tail(r, 1000.0) < 0.01);
  SND_REQUIRE_EQ(snd_set_playback_input(r.sys, h, 3u, 1.0f), SND_OK);
  r.Step(40);
  SND_CHECK_NEAR(Tail(r, 1000.0), 0.3, 0.01);
  SND_CHECK(Tail(r, 500.0) < 0.01);
  // Another index leaves this node alone.
  SND_REQUIRE_EQ(snd_set_playback_input(r.sys, h, 2u, -1.0f), SND_OK);
  r.Step(40);
  SND_CHECK_NEAR(Tail(r, 1000.0), 0.3, 0.01);
}

// The glide: a step of the input reaches 1 - 1/e of the way in arg1 seconds.
SND_TEST(ApiPlayPatch, InputGlides) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const std::vector<snd_patch_node> nodes = {
      Node(SND_PATCH_INPUT, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 0.0f, 0.5f, 0.0f),  // 0.5 s glide
      Node(SND_PATCH_OSCILLATOR, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 1000.0f, 0.5f),
      Node(SND_PATCH_MULTIPLY, 0, 1), Node(SND_PATCH_OUTPUT, 2)};
  const snd_patch_desc d = Desc(nodes);
  const snd_playback_handle h = snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(8);
  SND_REQUIRE_EQ(snd_set_playback_input(r.sys, h, 0u, 0.2f), SND_OK);  // the first value: no glide
  r.Step(8);
  SND_REQUIRE_EQ(snd_set_playback_input(r.sys, h, 0u, 0.8f), SND_OK);
  r.Step(2);
  const double early = Tail(r, 1000.0, 512);
  r.Step(400);  // > 2 s: settled
  const double late = Tail(r, 1000.0);
  SND_CHECK(early > 0.15 && early < 0.4);
  SND_CHECK_NEAR(late, 0.8, 0.02);
}

// D-247: Random is fixed per voice by the seed: the same seed, the same sound; another seed,
// another value, always within [arg0, arg1).
SND_TEST(ApiPlayPatch, SeedFixesRandom) {
  const std::vector<snd_patch_node> nodes = {
      Node(SND_PATCH_RANDOM, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 0.1f, 0.4f),
      Node(SND_PATCH_OSCILLATOR, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 750.0f, 0.5f),
      Node(SND_PATCH_MULTIPLY, 0, 1), Node(SND_PATCH_OUTPUT, 2)};
  auto run = [&](std::uint32_t seed, int extraPlays) -> double {
    Rig r;
    if (r.created != SND_OK) return -1.0;
    // Other playbacks first move the slots the measured voice gets: the seed alone decides.
    snd_patch_desc other = Desc(nodes);
    other.volume = 0.0f;
    for (int i = 0; i < extraPlays; ++i) snd_play_patch(r.sys, &other, snd_emitter_handle{0}, nullptr);
    snd_patch_desc d = Desc(nodes);
    d.seed = seed;
    if (snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr).value == 0u) return -1.0;
    r.Step(40);
    return Tail(r, 750.0);
  };
  const double a = run(7u, 0), b = run(7u, 3), c = run(8u, 0);
  SND_CHECK_MSG(std::fabs(a - b) < 1e-9, "seed 7: %g vs %g", a, b);
  SND_CHECK_MSG(std::fabs(a - c) > 1e-4, "seeds 7 and 8 gave %g and %g", a, c);
  for (double x : {a, c}) SND_CHECK(x >= 0.099 && x < 0.401);
}

// Refused descs and input values (no playback is taken).
SND_TEST(ApiPlayPatch, BadDescsAreRefused) {
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  const auto good = Sine(440.0f, 0.5f);
  auto refused = [&](snd_patch_desc d) {
    return snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr).value == 0u;
  };
  snd_patch_desc d = Desc(good);
  SND_CHECK(snd_play_patch(r.sys, nullptr, snd_emitter_handle{0}, nullptr).value == 0u);
  d.struct_size = sizeof(d) - 4u;
  SND_CHECK(refused(d));
  d = Desc(good);
  d.node_count = 1u;
  SND_CHECK(refused(d));
  d = Desc(good);
  d.node_count = SND_PATCH_MAX_NODES + 1u;
  SND_CHECK(refused(d));
  d = Desc(good);
  d.nodes = nullptr;
  SND_CHECK(refused(d));
  d = Desc(good);
  d.volume = SND_ENTRY_MAX_VOLUME * 2.0f;
  SND_CHECK(refused(d));
  d = Desc(good);
  d.gate_seconds = std::nan("");
  SND_CHECK(refused(d));
  d = Desc(good);
  d.reserved = 1u;
  SND_CHECK(refused(d));
  // Graph errors: no output last, a forward input, an argument out of range, a bad input index.
  auto bad = good;
  bad[3] = Node(SND_PATCH_ADD, 2, 1);
  SND_CHECK(refused(Desc(bad)));
  bad = good;
  bad[2] = Node(SND_PATCH_MULTIPLY, 0, 3);
  SND_CHECK(refused(Desc(bad)));
  bad = good;
  bad[1].arg[0] = 17.0f;
  SND_CHECK(refused(Desc(bad)));
  for (float index : {8.0f, 1.5f, -1.0f}) {
    std::vector<snd_patch_node> in = {Node(SND_PATCH_INPUT, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, index),
                                      Node(SND_PATCH_OUTPUT, 0)};
    SND_CHECK_MSG(refused(Desc(in)), "input index %g", static_cast<double>(index));
  }
  std::vector<snd_patch_node> modulated = {Node(SND_PATCH_CONSTANT, SND_PATCH_NO_INPUT, SND_PATCH_NO_INPUT, 1.0f),
                                           Node(SND_PATCH_ADD, 0, 0), Node(SND_PATCH_OUTPUT, 1, 0)};
  SND_CHECK(refused(Desc(modulated)));  // OUTPUT takes no modulation input
  SND_CHECK(snd_play_patch(r.sys, &d, snd_emitter_handle{0}, nullptr).value == 0u);
  // snd_set_playback_input.
  const snd_patch_desc ok = Desc(good);
  const snd_playback_handle h = snd_play_patch(r.sys, &ok, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  SND_CHECK_EQ(snd_set_playback_input(r.sys, h, SND_PATCH_INPUTS, 0.0f), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_playback_input(r.sys, h, 0u, std::nanf("")), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_playback_input(r.sys, h, 0u, INFINITY), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_playback_input(r.sys, snd_playback_handle{0}, 0u, 0.0f), SND_ERR_INVALID_HANDLE);
  SND_CHECK_EQ(snd_set_playback_input(nullptr, h, 0u, 0.0f), SND_ERR_INVALID_ARGUMENT);
  SND_CHECK_EQ(snd_set_playback_input(r.sys, h, SND_PATCH_INPUTS - 1u, -1.0e6f), SND_OK);  // any finite value
}

// --- banks: patchInput curves (bank 2.3) and snd_play_granular ------------------------------------
Bytes Build(const std::string& tag) {
  mini::Project p("d248-" + tag);
  p.Add("banks/Main.json", "bank", "Main");
  p.Add("buses/Master.json", "bus", "Master", R"("master":true,"channels":2)");
  p.Add("parameters/Control.json", "parameter", "Control", R"("min":0,"max":1,"default":0)");
  // gain = input 2 (default 0) * 500 Hz sine; the curve maps Control 0..1 to patchInput2 0..0.5.
  p.Add("events/Driven.json", "event", "Driven",
        R"("bank":"Main","curves":[{"parameter":"Control","target":"patchInput2","points":[[0,0],[1,0.5]]}],)"
        R"("tracks":[{"clips":[{"synth":{"kind":"patch","output":"out","nodes":[)"
        R"({"id":"in","op":"input","args":[2,0,0]},{"id":"osc","op":"oscillator","waveform":"sine","args":[500,0.5]},)"
        R"({"id":"amp","op":"multiply","inputs":["osc","in"]},{"id":"out","op":"output","inputs":["amp"]}]}}]}])");
  // A lowpass with a modulation input (octaves from a constant) and a random gain.
  p.Add("events/Shaped.json", "event", "Shaped",
        R"("bank":"Main","tracks":[{"clips":[{"synth":{"kind":"patch","output":"out","nodes":[)"
        R"({"id":"osc","op":"oscillator","waveform":"sine","args":[2000,0.5]},)"
        R"({"id":"oct","op":"constant","args":[-3]},)"
        R"({"id":"lp","op":"lowpass","inputs":["osc","oct"],"args":[4000]},)"
        R"({"id":"rnd","op":"random","args":[0.2,0.3]},)"
        R"({"id":"amp","op":"multiply","inputs":["lp","rnd"]},{"id":"out","op":"output","inputs":["amp"]}]}}]}])");
  const unsigned materialRate = 24000;
  auto pcm = mini::Tone(1, materialRate, materialRate * 2);
  for (unsigned i = 0; i < pcm.frames; ++i) pcm.samples[i] = static_cast<float>(0.4 * std::sin(kTau * 600 * i / materialRate));
  p.Wav("grain.wav", pcm, snd::buildtool::WavSampleFormat::Float32);
  p.Add("assets/PCM.json", "asset", "PCM",
        R"("file":"grain.wav","loadForm":"pcm","convert":{"default":{"codec":"PC16","sampleRate":24000}})");
  // The asset needs a user to be written into the bank.
  p.Add("events/Grains.json", "event", "Grains",
        R"("bank":"Main","tracks":[{"clips":[{"synth":{"kind":"granular","asset":"PCM","window":"rectangle",)"
        R"("density":1,"lengthMs":1000}}]}])");
  snd::buildtool::Diagnostics diag;
  const bool ok = p.Build(&diag);
  SND_CHECK_MSG(ok, "%s", mini::Dump(diag).c_str());
  return ok ? mini::ReadBytes(p.out() / "Main.sndb") : Bytes{};
}

// A Parameter curve aimed at patchInput2 sets the value; snd_set_playback_input adds to it.
SND_TEST(ApiPlayPatch, CurveTargetDrivesAnInput) {
  const Bytes bank = Build("curve");
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(!bank.empty() && r.LoadBank("Main.sndb", bank));
  const snd_playback_handle h = snd_play(r.sys, snd_hash_id("Driven"), {}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(40);
  SND_CHECK(Tail(r, 500.0) < 0.01);  // Control 0 -> 0
  SND_REQUIRE_EQ(snd_set_param_playback(r.sys, h, snd_hash_id("Control"), 1.0f), SND_OK);
  r.Step(60);
  SND_CHECK_NEAR(Tail(r, 500.0), 0.5, 0.01);
  SND_REQUIRE_EQ(snd_set_playback_input(r.sys, h, 2u, 0.25f), SND_OK);
  r.Step(40);
  SND_CHECK_NEAR(Tail(r, 500.0), 0.75, 0.015);
}

// Lowpass modulation: -3 octaves puts the 4 kHz cutoff at 500 Hz, well below the 2 kHz tone.
SND_TEST(ApiPlayPatch, LowpassModulationAndRandomFromABank) {
  const Bytes bank = Build("shaped");
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(!bank.empty() && r.LoadBank("Main.sndb", bank));
  SND_REQUIRE(snd_play(r.sys, snd_hash_id("Shaped"), {}, nullptr).value != 0u);
  r.Step(40);
  // One pole at 500 Hz: |H(2 kHz)| = 1 / sqrt(1 + 16) ~ 0.24 of the random gain in [0.2, 0.3).
  const double level = Tail(r, 2000.0);
  SND_CHECK_MSG(level > 0.2 * 0.2 && level < 0.3 * 0.3, "2 kHz through the modulated lowpass: %g", level);
}

// snd_play_granular finds the asset of a loaded bank by its name id.
SND_TEST(ApiPlayPatch, GranularPlaysAnAssetByName) {
  const Bytes bank = Build("granular");
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  SND_REQUIRE(!bank.empty() && r.LoadBank("Main.sndb", bank));
  snd_granular_desc g{};
  g.struct_size = sizeof(g);
  g.asset = snd_hash_id("PCM");
  g.density = 1.0f;
  g.length_ms = 1000.0f;
  g.window = 2u;  // rectangle
  g.volume = 1.0f;
  const snd_playback_handle h = snd_play_granular(r.sys, &g, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(32);
  SND_CHECK_EQ(snd_get_playback_state(r.sys, h), SND_PLAYBACK_STATE_PLAYING);
  SND_CHECK_NEAR(Tail(r, 600.0), 0.4, 0.02);
  // An asset no loaded bank has: the playback ends NOT_LOADED.
  snd_granular_desc missing = g;
  missing.asset = snd_hash_id("NoSuchAsset");
  const snd_playback_handle m = snd_play_granular(r.sys, &missing, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(m.value != 0u);
  r.Step(4);
  const apitest::End* e = EndOf(r, m);
  SND_REQUIRE(e != nullptr);
  SND_CHECK_EQ(e->reason, SND_END_NOT_LOADED);
  // Refused descs.
  snd_granular_desc bad = g;
  bad.struct_size = 0u;
  SND_CHECK(snd_play_granular(r.sys, &bad, snd_emitter_handle{0}, nullptr).value == 0u);
  bad = g;
  bad.asset = 0u;
  SND_CHECK(snd_play_granular(r.sys, &bad, snd_emitter_handle{0}, nullptr).value == 0u);
  bad = g;
  bad.position = 1.5f;
  SND_CHECK(snd_play_granular(r.sys, &bad, snd_emitter_handle{0}, nullptr).value == 0u);
  bad = g;
  bad.window = 3u;
  SND_CHECK(snd_play_granular(r.sys, &bad, snd_emitter_handle{0}, nullptr).value == 0u);
  bad = g;
  bad.pitch_cents = std::nanf("");
  SND_CHECK(snd_play_granular(r.sys, &bad, snd_emitter_handle{0}, nullptr).value == 0u);
}

// While a granular playback plays, the asset's bank waits to unload (IF_UNUSED is refused).
SND_TEST(ApiPlayPatch, GranularKeepsItsBank) {
  const Bytes bank = Build("unload");
  Rig r;
  SND_REQUIRE_EQ(r.created, SND_OK);
  snd_bank_handle b{};
  SND_REQUIRE(!bank.empty() && r.LoadBank("Main.sndb", bank, &b));
  snd_granular_desc g{};
  g.struct_size = sizeof(g);
  g.asset = snd_hash_id("PCM");
  g.density = 1.0f;
  g.length_ms = 1000.0f;
  g.volume = 1.0f;
  const snd_playback_handle h = snd_play_granular(r.sys, &g, snd_emitter_handle{0}, nullptr);
  SND_REQUIRE(h.value != 0u);
  r.Step(8);
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, b, SND_UNLOAD_IF_UNUSED), SND_OK);
  r.Step(8);
  SND_CHECK_EQ(snd_get_bank_state(r.sys, b), SND_BANK_STATE_LOADED);  // refused: still in use
  SND_CHECK_EQ(snd_get_playback_state(r.sys, h), SND_PLAYBACK_STATE_PLAYING);
  SND_REQUIRE_EQ(snd_unload_bank(r.sys, b, SND_UNLOAD_STOP_AND_UNLOAD), SND_OK);
  r.Step(40);
  const apitest::End* e = EndOf(r, h);
  SND_REQUIRE(e != nullptr);
  SND_CHECK(snd_get_bank_state(r.sys, b) != SND_BANK_STATE_LOADED);
}
}  // namespace
