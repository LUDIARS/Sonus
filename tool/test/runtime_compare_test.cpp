// The editors' computations against the runtime itself: curve evaluation against core's
// EvaluateCurve on the built bank, parameter-curve composition and the 3D preview against
// the output of a real core System playing the built bank (DC material: the output is the
// gain times the pan matrix exactly).
#include <bit>
#include <cmath>
#include <cstring>
#include <memory>

#include "doc_fixture.hpp"
#include "harness.hpp"
#include "snd/bank/bank_view.hpp"
#include "snd/bank/validate.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/curve_editor.hpp"
#include "snd/tool/event_editor.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/spatial_preview.hpp"

// core's curve evaluation (core/src/core_impl.hpp; external linkage in sonus_core).
namespace snd::core {
float EvaluateCurve(const snd::bank::BankView& v, std::uint32_t curveRow, float x) noexcept;
}

using namespace snd::tool;
using namespace doctest;
namespace bf = snd::bank_format;

namespace {

constexpr float kDc = 0.25f;

// A parsed copy of a built bank (64-byte aligned).
struct View {
  std::vector<std::uint8_t> storage;
  snd::bank::BankView view;
  bool ok = false;
  explicit View(const std::vector<std::uint8_t>& bytes) {
    storage.assign(bytes.size() + 64, 0);
    const std::uintptr_t a = reinterpret_cast<std::uintptr_t>(storage.data());
    const std::size_t off = static_cast<std::size_t>((64u - (a & 63u)) & 63u);
    std::memcpy(storage.data() + off, bytes.data(), bytes.size());
    snd::bank::ParseOptions po;
    po.platform = bf::kPlatformAny;
    snd::bank::ParseError e{};
    ok = snd::bank::ParseBank(storage.data() + off, bytes.size(), po, &view, &e) == SND_OK;
  }
};

// The base project with a looping DC asset (PCMF, played exactly by the test sample kind).
void LoadDc(ProjectDocument& doc) {
  std::map<std::string, std::string> f = BaseFiles();
  f["assets/dc.json"] = "{\"type\": \"asset\", \"guid\": \"" + G(70) + "\", \"name\": \"dc\", \"file\": \"audio/dc.wav\", "
                        "\"convert\": {\"default\": {\"codec\": \"PCMF\"}}, \"loop\": {\"start\": 0, \"end\": 4800}}";
  f["events/Dc3D.json"] =
      "{\"type\": \"event\", \"guid\": \"" + G(71) + "\", \"name\": \"Dc3D\", \"bank\": \"Main\", \"is3D\": true, "
      "\"cone\": {\"innerDeg\": 90, \"outerDeg\": 270, \"outerDb\": -12},"
      " \"distanceCurves\": {\"volume\": {\"points\": [[1, 0], [10, -6, 2], [40, -30]]},"
      " \"spread\": {\"points\": [[0, 1], [20, 0]]}, \"blend3D\": {\"points\": [[0, 0.2], [8, 1]]}},"
      " \"tracks\": [{\"clips\": [{\"asset\": \"dc\", \"loopCount\": 0}]}]}";
  f["events/DcInv.json"] =
      "{\"type\": \"event\", \"guid\": \"" + G(72) + "\", \"name\": \"DcInv\", \"bank\": \"Main\", \"is3D\": true, \"maxDistance\": 12, "
      " \"tracks\": [{\"clips\": [{\"asset\": \"dc\", \"loopCount\": 0}]}]}";
  f["events/DcParam.json"] =
      "{\"type\": \"event\", \"guid\": \"" + G(73) + "\", \"name\": \"DcParam\", \"bank\": \"Main\", "
      " \"curves\": [{\"parameter\": \"Speed\", \"target\": \"volume\", \"points\": [[0, 0], [10, -24, 0.5]]},"
      "              {\"parameter\": \"Speed\", \"target\": \"volume\", \"points\": [[0, -3], [10, 3]]},"
      "              {\"parameter\": \"Speed\", \"target\": \"pan\", \"points\": [[0, -0.5], [10, 0.5]]}],"
      " \"tracks\": [{\"clips\": [{\"asset\": \"dc\", \"loopCount\": 0}]}]}";
  f["parameters/Speed.json"] = "{\"type\": \"parameter\", \"guid\": \"" + G(6) + "\", \"name\": \"Speed\", \"min\": 0, \"max\": 10, \"default\": 1}";
  LoadBase(doc, f);
  doc.SetBinaryFile("audio/dc.wav", ToneWav(4800, 48000, 1, kDc));
}

// Steady output of the last rendered frame.
void LastFrame(const coretest::Harness& h, float* l, float* r) {
  const std::size_t n = h.TotalFrames();
  *l = h.At(n - 1, 0);
  *r = h.At(n - 1, 1);
}

}  // namespace

SND_TEST(RuntimeCompare, CurveEvaluationIsTheCores) {
  ProjectDocument doc;
  LoadDc(doc);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  View v(b.FindBank("Main")->bytes);
  SND_REQUIRE(v.ok);
  // Dc3D's distance volume curve and DcParam's parameter curves.
  const std::uint32_t evRows = v.view.Rows(bf::chunk::EVNT);
  std::uint32_t dc3d = bf::kNone, dcParam = bf::kNone;
  for (std::uint32_t r = 0; r < evRows; ++r) {
    const std::uint32_t id = v.view.Column<snd::bank::col::EVNT_id>()[r];
    if (id == snd::HashId("Dc3D")) dc3d = r;
    if (id == snd::HashId("DcParam")) dcParam = r;
  }
  SND_REQUIRE(dc3d != bf::kNone && dcParam != bf::kNone);
  struct Pair {
    std::uint32_t row;
    std::vector<CurvePoint> points;
  };
  std::vector<Pair> pairs;
  pairs.push_back({v.view.Column<snd::bank::col::EVNT_curveVolume>()[dc3d], CurveEditor(doc, G(71), "distanceCurves.volume").Points()});
  pairs.push_back({v.view.Column<snd::bank::col::EVNT_curveSpread>()[dc3d], CurveEditor(doc, G(71), "distanceCurves.spread").Points()});
  const std::uint32_t first = v.view.Column<snd::bank::col::EVNT_curveFirst>()[dcParam];
  for (std::uint32_t k = 0; k < 3; ++k) {
    pairs.push_back({first + k, CurveEditor(doc, G(73), "curves[" + std::to_string(k) + "]").Points()});
  }
  std::uint32_t compared = 0;
  for (const Pair& p : pairs) {
    // The same float accumulation as before, as a while loop (no floating-point for-loop counter).
    float x = -5.0f;
    while (x <= 60.0f) {
      const float a = snd::core::EvaluateCurve(v.view, p.row, x);
      const float t = EvaluateCurve(p.points, x);
      SND_CHECK_MSG(std::memcmp(&a, &t, sizeof a) == 0, "row %u x %g: core %.9g tool %.9g", p.row, x, a, t);
      ++compared;
      x += 0.37f;
    }
  }
  SND_CHECK(compared > 500u);
}

SND_TEST(RuntimeCompare, SpatialPreviewMatchesTheCoreOutput) {
  ProjectDocument doc;
  LoadDc(doc);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  coretest::Harness h;
  SND_REQUIRE(h.created == SND_OK);
  h.Load("Main.sndb", b.FindBank("Main")->bytes);
  snd_listener_desc ld{};
  ld.position = snd_vec3{0, 0, 0};
  ld.forward = snd_vec3{0, 0, 1};
  ld.up = snd_vec3{0, 1, 0};
  ld.enabled = 1;
  SND_REQUIRE(h.sys->SetListener(0, &ld) == SND_OK);
  struct Pose {
    const char* event;
    std::string guid;
    float x, z, yaw;
  };
  const Pose poses[] = {
      {"Dc3D", G(71), 0.0f, 5.0f, 3.14159265f},   // ahead, facing the listener
      {"Dc3D", G(71), 4.0f, 3.0f, 0.4f},          // right-front, cone partly off
      {"Dc3D", G(71), -12.0f, -9.0f, 1.2f},       // left-behind, beyond the blend ramp
      {"Dc3D", G(71), 0.3f, 0.4f, 0.0f},          // inside 1 m
      {"DcInv", G(72), -3.0f, 4.0f, 0.0f},        // inverse distance (5 m)
      {"DcInv", G(72), 9.0f, 12.0f, 0.0f},        // beyond maxDistance (15 m > 12)
  };
  for (const Pose& p : poses) {
    SpatialPreview prev(doc, p.guid);
    prev.MoveEmitter(p.x, p.z);
    prev.SetEmitterYaw(p.yaw);
    const SpatialResult want = prev.Compute(h.Ch(), 1);
    const snd_emitter_handle em = h.sys->CreateEmitter();
    const snd_vec3 pos{p.x, 0.0f, p.z};
    const snd_vec3 fwd{std::sin(p.yaw), 0.0f, std::cos(p.yaw)};
    const snd_vec3 vel{0, 0, 0};
    SND_REQUIRE(h.sys->SetTransform(em, &pos, &fwd, &vel) == SND_OK);
    const snd_playback_handle pb = h.sys->Play(snd::HashId(p.event), em, nullptr);
    h.Clear();
    h.Steps(8);  // ramps settle (gain and pan move once per block)
    float l = 0, r = 0;
    LastFrame(h, &l, &r);
    SND_CHECK_MSG(std::fabs(l - kDc * want.outputGain[0]) < 2e-5f && std::fabs(r - kDc * want.outputGain[1]) < 2e-5f,
                  "%s at (%g, %g): core L %.7f R %.7f, model L %.7f R %.7f (gain %.6f az %.4f spread %.3f blend %.3f)",
                  p.event, p.x, p.z, l, r, kDc * want.outputGain[0], kDc * want.outputGain[1], want.linearGain,
                  want.azimuthRad, want.spread, want.blend3D);
    if (want.linearGain > 1e-3f) SND_CHECK(std::fabs(l) + std::fabs(r) > 1e-4f);  // not vacuous
    h.sys->Stop(pb, 0.0f, nullptr);
    h.sys->DestroyEmitter(em);
    h.Steps(4);
  }
}

SND_TEST(RuntimeCompare, ParameterCompositionMatchesTheCoreOutput) {
  ProjectDocument doc;
  LoadDc(doc);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  coretest::Harness h;
  SND_REQUIRE(h.created == SND_OK);
  h.Load("Main.sndb", b.FindBank("Main")->bytes);
  const snd_playback_handle pb = h.sys->Play(snd::HashId("DcParam"), snd_emitter_handle{}, nullptr);
  for (float speed : {-1.0f, 0.0f, 2.5f, 7.0f, 10.0f, 12.0f}) {
    SND_REQUIRE(h.sys->SetParamGlobal(snd::HashId("Speed"), speed) == SND_OK);
    h.Clear();
    h.Steps(6);
    SpatialPreview prev(doc, G(73));
    ParamScopeValues s;
    s.hasGlobal = true;
    s.global = speed;
    prev.parameters()[G(6)] = s;
    const SpatialResult want = prev.Compute(h.Ch(), 1);
    float l = 0, r = 0;
    LastFrame(h, &l, &r);
    SND_CHECK_MSG(std::fabs(l - kDc * want.outputGain[0]) < 2e-5f && std::fabs(r - kDc * want.outputGain[1]) < 2e-5f,
                  "Speed %g: core L %.7f R %.7f, model L %.7f R %.7f (volume %.4f dB, pan %.4f)", speed, l, r,
                  kDc * want.outputGain[0], kDc * want.outputGain[1], want.gainDb, want.pan);
    SND_CHECK(std::fabs(l) + std::fabs(r) > 1e-3f);
  }
  h.sys->Stop(pb, 0.0f, nullptr);
}

// --- music: the tool's tempo map and rule lookup against the music module's ------------------
#include "rules.hpp"
#include "timeline.hpp"
#include "snd/tool/music_editor.hpp"

SND_TEST(RuntimeCompare, TempoMapIsTheMusicTimeLine) {
  const std::vector<TempoPointDesc> pts = {{0, 120, 4, 4}, {7680, 97.5, 3, 4}, {16320, 60, 6, 8}, {16320 + 2 * 2880, 140, 5, 4}};
  const TempoMap tool(pts);
  snd::music::detail::Timeline tl;
  tl.Reset(48000.0, pts[0].bpm, static_cast<std::uint16_t>(pts[0].beatsPerBar), static_cast<std::uint16_t>(pts[0].beatUnit));
  for (std::size_t i = 1; i < pts.size(); ++i) {
    SND_REQUIRE(tl.AddPoint(pts[i].tick, pts[i].bpm, static_cast<std::uint16_t>(pts[i].beatsPerBar),
                            static_cast<std::uint16_t>(pts[i].beatUnit)));
  }
  tl.StartAt(0, 0.0);
  std::uint32_t n = 0;
  double tick = 0;  // the same accumulation as before, as a while loop (no floating-point for-loop counter)
  while (tick < 40000) {
    double clock = 0;
    SND_REQUIRE(tl.ClockAtTick(tick, &clock));
    SND_CHECK_MSG(std::fabs(clock / 48000.0 - tool.SecondsAtTick(tick)) < 1e-9, "tick %g", tick);
    SND_CHECK_NEAR(tl.TickAtClock(clock), tool.TickAtSeconds(clock / 48000.0), 1e-6);
    SND_CHECK_NEAR(tl.BarPosition(tick), tool.BarPosition(tick), 1e-12);
    const snd_musical_time a = tl.Musical(tick);
    const MusicalPosition b = tool.Musical(tick);
    SND_CHECK_MSG(a.bar == b.bar && a.beat == b.beat && a.tick == b.tick, "tick %g: %d.%d.%d vs %d.%d.%d", tick, a.bar,
                  a.beat, a.tick, b.bar, b.beat, b.tick);
    SND_CHECK_NEAR(tl.TickOfMusical(a), tool.TickOfMusical(b), 1e-9);
    SND_CHECK_NEAR(tl.NextBeat(tick), tool.NextBeat(tick), 1e-9);
    SND_CHECK_NEAR(tl.NextBar(tick), tool.NextBar(tick), 1e-9);
    SND_CHECK_NEAR(tl.BarsAfter(tick, 3), tool.BarsAfter(tick, 3), 1e-9);
    for (std::uint32_t div : {4u, 8u, 12u, 16u}) SND_CHECK_NEAR(tl.NextGrid(tick, div), tool.NextGrid(tick, div), 1e-9);
    ++n;
    tick += 137.25;
  }
  SND_CHECK(n > 200u);
}

SND_TEST(RuntimeCompare, RuleMatchIsTheMusicLookup) {
  std::map<std::string, std::string> f = BaseFiles();
  f["assets/m.json"] = "{\"type\": \"asset\", \"guid\": \"" + G(90) + "\", \"name\": \"m\", \"file\": \"audio/tone.wav\"}";
  f["segments/S.json"] = "{\"type\": \"segment\", \"guid\": \"" + G(91) + "\", \"name\": \"S\", \"asset\": \"m\", \"bars\": 1}";
  f["playlists/P.json"] = "{\"type\": \"playlist\", \"guid\": \"" + G(92) + "\", \"name\": \"P\", \"entries\": [{\"segment\": \"S\"}]}";
  f["events/M.json"] =
      "{\"type\": \"event\", \"guid\": \"" + G(93) + "\", \"name\": \"M\", \"bank\": \"Main\", \"music\": {\"states\": ["
      "{\"name\": \"A\", \"playlist\": \"P\"}, {\"name\": \"B\", \"playlist\": \"P\"}, {\"name\": \"C\", \"playlist\": \"P\"}],"
      "\"transitions\": [{\"from\": \"A\", \"to\": \"B\"}, {\"from\": \"*\", \"to\": \"C\"}, {\"from\": \"B\", \"to\": \"*\"},"
      " {\"from\": \"A\", \"to\": \"C\"}, {\"from\": \"C\", \"to\": \"A\"}]}}";
  ProjectDocument doc;
  LoadBase(doc, f);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  const ParsedBank* v = b.FindBank("Main")->view();
  SND_REQUIRE(v != nullptr);
  snd::music::detail::BankTables tb;
  std::uint64_t bytes = 0;
  const std::uint8_t* mtrn = v->Chunk(bf::chunk::MTRN, &bytes);
  tb.mtrn.Bind(bf::chunk::MTRN, mtrn, bytes);
  const std::uint8_t* mseg = v->Chunk(bf::chunk::MSEG, &bytes);
  tb.mseg.Bind(bf::chunk::MSEG, mseg, bytes);
  const std::uint32_t eventRow = v->FindId(bf::chunk::EVNT, snd::HashId("M"));
  SND_REQUIRE(eventRow != bf::kNone);
  MusicEditor m(doc, G(93));
  for (const char* from : {"A", "B", "C", "X"}) {
    for (const char* to : {"A", "B", "C", "X"}) {
      const snd::music::detail::Rule r = snd::music::detail::FindRule(tb, eventRow, snd::HashId(from), snd::HashId(to));
      const int tool = m.Match(from, to);
      const int runtime = r.row == bf::kNone ? -1 : static_cast<int>(r.row);
      SND_CHECK_MSG(tool == runtime, "%s -> %s: tool %d runtime %d", from, to, tool, runtime);
    }
  }
}

// WP-11: what the editor says the runtime chooses (OutputProfileEditor::Resolve, the selection code of core on the
// build's OPRF rows) is what a real core::System publishes after SetOutputDevice, for every device kind on a stereo
// and a 5.1 layout, with two banks (the later registered bank wins among equals).
SND_TEST(RuntimeCompare, OutputProfileResolveMatchesTheCoreSelection) {
  std::map<std::string, std::string> f = BaseFiles();
  f["banks/Extra.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(80) + "\", \"name\": \"Extra\"}";
  auto profile = [&](const char* name, std::uint32_t n, const char* bank, const std::string& rest) {
    f[std::string("outputProfiles/") + name + ".json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(n) + "\", \"name\": \"" +
                                                       name + "\", \"bank\": \"" + bank + "\", " + rest + "}";
  };
  profile("Phones", 81, "Main",
          "\"deviceKinds\": [\"headphones\", \"bluetoothHeadphones\"], \"snapshot\": \"Quiet\", \"spatial\": \"binaural\", "
          "\"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 12.5, \"stage\": \"off\", \"transitionMs\": 20");
  profile("Speakers5", 82, "Main",
          "\"deviceKinds\": [\"speakers\", \"builtinSpeaker\"], \"speakerLayouts\": [\"surround5\"], \"stage\": \"television\", "
          "\"stageAmount\": 0.5, \"transitionMs\": 20, \"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 1e-36");
  profile("TieA", 83, "Main",
          "\"deviceKinds\": [\"lineOut\", \"spdif\"], \"spatial\": \"pan\", \"transitionMs\": 20, \"latency\": \"offsetOnly\", "
          "\"latencyOffsetMs\": -1e-40");
  profile("TieB", 84, "Main", "\"deviceKinds\": [\"lineOut\"], \"stage\": \"compactSpeaker\", \"transitionMs\": 20");
  profile("HdmiHigh", 85, "Main", "\"deviceKinds\": [\"hdmi\"], \"priority\": 5, \"transitionMs\": 20");
  profile("PhonesExtra", 86, "Extra", "\"deviceKinds\": [\"headphones\", \"headset\"], \"stage\": \"compactSpeaker\", \"transitionMs\": 20");
  profile("SpdifExtra", 87, "Extra", "\"deviceKinds\": [\"spdif\"], \"priority\": 1, \"transitionMs\": 20");
  ProjectDocument doc;
  LoadBase(doc, f);
  const DocBuild b = BuildDocument(doc);
  SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  OutputProfileEditor ed(doc);
  coretest::Harness h;
  SND_REQUIRE(h.created == SND_OK);
  // The banks in build order (the editor's bank serials follow it).
  for (const BankImage& bank : b.banks) h.Load(bank.file, bank.bytes);
  const snd::core::System::BinauralInfo bi = h.sys->GetBinauralInfo();
  std::uint32_t bankWins = 0, compared = 0, transitions = 0, changes = 0;
  {
    snd_output_profile_state st0{};
    SND_REQUIRE(h.sys->GetOutputProfileState(&st0) == SND_OK);
    changes = st0.change_count;
  }
  for (std::uint32_t layout : {static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_STEREO), static_cast<std::uint32_t>(SND_SPEAKER_LAYOUT_SURROUND_5)}) {
    for (std::uint32_t k = 0; k < 18u; ++k) {
      const snd::core::profile::DeviceInput d{k, SND_DEVICE_TRANSPORT_UNKNOWN, layout, layout == SND_SPEAKER_LAYOUT_STEREO ? 2u : 6u};
      SND_REQUIRE(h.sys->SetOutputDevice(d) == SND_OK);
      snd_output_profile_state st{};
      bool shown = false;
      for (int i = 0; i < 2000 && !shown; ++i) {
        h.Step();
        SND_REQUIRE(h.sys->GetOutputProfileState(&st) == SND_OK);
        shown = st.device_kind == k && st.device_layout == layout && (st.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
      }
      SND_REQUIRE_MSG(shown, "kind %u layout %u: the state never showed the device", k, layout);
      const snd::core::profile::Resolved r = ed.Resolve(b, d, bi.renderChannels, bi.path);
      SND_CHECK_MSG(st.source == r.source && st.profile == r.profile, "kind %u layout %u: core %u/%08x, editor %u/%08x", k, layout,
                    st.source, static_cast<unsigned>(st.profile), r.source, static_cast<unsigned>(r.profile));
      SND_CHECK_EQ(st.snapshot, r.fields.snapshot);
      SND_CHECK_EQ(st.spatial_requested, r.fields.spatial);
      SND_CHECK_EQ(st.spatial_effective, r.spatialEffective);
      SND_CHECK_EQ(st.stage, r.fields.stage);
      SND_CHECK_EQ(st.latency_policy, r.fields.latency);
      SND_CHECK_EQ(std::bit_cast<std::uint32_t>(st.stage_amount), std::bit_cast<std::uint32_t>(r.fields.stageAmount));
      // The offset core publishes (output_profile.cpp EffectiveOffset, no player offset): 0 for policy DEVICE, else
      // the profile's; a subnormal quotient (1e-36 ms, -1e-40 ms) is 0 in core's mode, and the editor's too.
      const double player = 0.0;
      const double offset =
          r.fields.latency == SND_LATENCY_POLICY_DEVICE ? player : static_cast<double>(r.fields.latencyOffsetSeconds) + player;
      SND_CHECK_MSG(std::bit_cast<std::uint64_t>(st.latency_offset_seconds) == std::bit_cast<std::uint64_t>(offset),
                    "kind %u layout %u: core offset %.17g, editor %.17g", k, layout, st.latency_offset_seconds, offset);
      // Flags decided by the selection (TRANSITIONING and SNAPSHOT_MISSING come from the switch and the banks).
      const std::uint32_t mask = ~(SND_OUTPUT_PROFILE_FLAG_TRANSITIONING | SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING);
      SND_CHECK_MSG((st.flags & mask) == (r.flags & mask), "kind %u layout %u: core flags %x, editor %x", k, layout, st.flags,
                    r.flags);
      // After a switch to a bank row, the transition is the row's authored 20 ms (inside core's clamp).
      if (st.change_count != changes && r.source == SND_OUTPUT_PROFILE_SOURCE_BANK) {
        SND_CHECK_EQ(std::bit_cast<std::uint32_t>(st.transition_seconds), std::bit_cast<std::uint32_t>(r.fields.transitionSeconds));
        ++transitions;
      }
      changes = st.change_count;
      bankWins += r.source == SND_OUTPUT_PROFILE_SOURCE_BANK ? 1u : 0u;
      ++compared;
    }
  }
  SND_CHECK_EQ(compared, 36u);
  SND_CHECK(transitions >= 8u);
  SND_CHECK(bankWins >= 14u);  // the rows above win for most kinds named in them
  // The later registered bank wins among equals: headphones -> PhonesExtra if Extra registered after Main.
  const snd::core::profile::Resolved hp =
      ed.Resolve(b, snd::core::profile::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, SND_SPEAKER_LAYOUT_STEREO, 2}, 2, SND_BINAURAL_PATH_VOICE);
  const bool extraLater = b.banks.size() == 2u && b.banks[1].name == "Extra";
  SND_CHECK_EQ(hp.profile, snd::HashId(extraLater ? "PhonesExtra" : "Phones"));
}
