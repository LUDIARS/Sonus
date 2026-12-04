// The output-profile project and rig shared by output_profile_editor_test.cpp and output_profile_router_test.cpp
// (WP-11): the live project (live_fixture.hpp) with a snapshot and profiles whose winners are known by hand, and
// the preview engine (an in-process 1.2 game behind the live link) with a connection and LiveSync.
// Kept outside tool/test so that only the two output-profile test units see it (praesidium.json).
#ifndef SND_TOOL_TEST_FIXTURES_OUTPUT_PROFILE_RIG_HPP
#define SND_TOOL_TEST_FIXTURES_OUTPUT_PROFILE_RIG_HPP

#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define OPE_HAVE_MXCSR 1
#endif

#include "doc_fixture.hpp"
#include "live_fixture.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/live_sync.hpp"
#include "snd/tool/preview/preview_engine.hpp"

// A required check that also prints why.
#define OPE_REQUIRE_MSG(cond, ...) \
  do {                              \
    SND_CHECK_MSG(cond, __VA_ARGS__); \
    SND_REQUIRE(cond);              \
  } while (0)

namespace snd::tool::oprftest {

using namespace doctest;


constexpr std::uint32_t kStereo = SND_SPEAKER_LAYOUT_STEREO;
constexpr std::uint32_t kSurround5 = SND_SPEAKER_LAYOUT_SURROUND_5;

// Runs `fn` with the calling thread's FTZ and DAZ set as asked (x86; elsewhere only `off`).
template <class F>
inline void WithDaz(bool on, F&& fn) {
#if defined(OPE_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  _mm_setcsr(on ? (saved | 0x8040u) : (saved & ~0x8040u));
  fn();
  _mm_setcsr(saved);
#else
  if (!on) fn();
#endif
}

// Runs `fn` with exactly these MXCSR denormal bits set on the calling thread (0x40 DAZ, 0x8000 FTZ; x86 only:
// elsewhere `fn` runs only for 0).
template <class F>
inline void WithCsr(unsigned bits, F&& fn) {
#if defined(OPE_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  _mm_setcsr((saved & ~0x8040u) | bits);
  fn();
  _mm_setcsr(saved);
#else
  if (bits == 0u) fn();
#endif
}

inline std::uint32_t Bits(float f) { return std::bit_cast<std::uint32_t>(f); }
inline float FromBits(std::uint32_t b) { return std::bit_cast<float>(b); }

inline std::string File(const std::string& name, const std::string& guid, const std::string& rest) {
  return "{\"type\": \"outputProfile\", \"guid\": \"" + guid + "\", \"name\": \"" + name + "\", \"bank\": \"Main\", " + rest +
         "}";
}

// The live project (live_fixture.hpp) with a snapshot and a set of profiles whose winners are known by hand:
//   Phones     headphones, bluetoothHeadphones; binaural, stage off, snapshot Duck, transition 40 ms,
//              latency devicePlusOffset 12.5 ms
//   PhonesUsb  headphones over usb (specificity 2): pan
//   Speakers5  speakers on surround5 (specificity 1): television stage, amount 0.5
//   TieA/TieB  lineOut, same specificity and priority: TieA wins by name order
//   Hidden     hdmi, priority 0 / HdmiHigh hdmi, priority 5: Hidden never wins
inline std::map<std::string, std::string> ProfileFiles() {
  std::map<std::string, std::string> f = livetest::LiveFiles();
  f["snapshots/Duck.json"] = "{\"type\": \"snapshot\", \"guid\": \"" + G(40) +
                             "\", \"name\": \"Duck\", \"bank\": \"Main\", \"values\": [{\"kind\": \"busVolume\", \"bus\": \"Sfx\", "
                             "\"value\": -6}]}";
  f["outputProfiles/Phones.json"] =
      File("Phones", G(50),
           "\"deviceKinds\": [\"headphones\", \"bluetoothHeadphones\"], \"snapshot\": \"Duck\", \"spatial\": \"binaural\", "
           "\"latency\": \"devicePlusOffset\", \"latencyOffsetMs\": 12.5, \"stage\": \"off\", \"transitionMs\": 40");
  f["outputProfiles/PhonesUsb.json"] =
      File("PhonesUsb", G(51), "\"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"], \"spatial\": \"pan\"");
  f["outputProfiles/Speakers5.json"] = File(
      "Speakers5", G(52),
      "\"deviceKinds\": [\"speakers\"], \"speakerLayouts\": [\"surround5\"], \"stage\": \"television\", \"stageAmount\": 0.5");
  f["outputProfiles/TieA.json"] = File("TieA", G(53), "\"deviceKinds\": [\"lineOut\"]");
  f["outputProfiles/TieB.json"] = File("TieB", G(54), "\"deviceKinds\": [\"lineOut\"]");
  f["outputProfiles/Hidden.json"] = File("Hidden", G(55), "\"deviceKinds\": [\"hdmi\"]");
  f["outputProfiles/HdmiHigh.json"] = File("HdmiHigh", G(56), "\"deviceKinds\": [\"hdmi\"], \"priority\": 5");
  return f;
}

inline void LoadProfiles(ProjectDocument& doc, std::map<std::string, std::string> files = ProfileFiles()) {
  doc.LoadFiles(files);
  doc.SetBinaryFile("audio/dc.wav", ToneWav(4800, 48000, 1, livetest::kDc));
  doc.SetRandom(Counter{});
}

// The preview engine (an in-process 1.2 game behind the live link) running `doc`'s build, a connection and
// LiveSync (live_fixture.hpp's Rig, with the profile project).
struct ProfileRig {
  ProjectDocument doc;
  DocBuild gameBuild;
  std::unique_ptr<preview::PreviewEngine> engine;
  Connection conn;
  std::unique_ptr<LiveSync> sync;
  std::vector<float> out;
  bool ok = false;

  explicit ProfileRig(std::map<std::string, std::string> files = ProfileFiles(),
                      preview::PreviewEngineDesc ed = preview::PreviewEngineDesc{}) {
    LoadProfiles(doc, std::move(files));
    gameBuild = BuildDocument(doc);
    if (!gameBuild.ok) {
      for (const auto& i : gameBuild.issues) std::printf("build: %s\n", i.text.c_str());
      return;
    }
    std::string err;
    engine = preview::PreviewEngine::Create(ed, &err);
    if (engine == nullptr || !engine->LoadBuild(gameBuild, &err)) {
      std::printf("engine: %s\n", err.c_str());
      return;
    }
    LiveSyncOptions so = livetest::MakeOptions();
    preview::PreviewEngine* e = engine.get();
    so.writer = [e](const BankImage& b, std::string* path, std::string*) {
      *path = e->PutRebuiltBank(b.file, b.bytes);
      return true;
    };
    sync = std::make_unique<LiveSync>(doc, so);
    sync->SetBaseline(gameBuild);
    ok = true;
  }
  bool Connect() {
    ConnectionDesc d;
    d.connector = engine->connector();
    d.reconnectDelayMs = 20;
    d.name = "profile-test";
    d.profilerMask = 0;
    return conn.Open(sync->Prepare(d)) == SND_OK;
  }
  void Frame() {
    out.clear();
    engine->Render(1, &out);
    const ConnectionEvents ev = conn.Poll();
    sync->Tick(conn, ev, livetest::Now());
  }
  template <class Pred>
  bool Run(Pred&& pred, std::uint32_t timeoutMs = 60000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!pred()) {
      if (std::chrono::steady_clock::now() > end) return false;
      Frame();
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return true;
  }
  bool Live() {
    Frame();
    return Run([&] { return sync->phase() == LivePhase::Live && sync->queued() == 0u && sync->inFlight() == 0u; });
  }
  snd_output_profile_state State() {
    snd_output_profile_state s{};
    engine->OutputState(&s);
    return s;
  }
  // Renders until the engine's core state is no longer transitioning (bounded).
  bool Settle() {
    return Run([&] { return (State().flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u; });
  }
};

}  // namespace snd::tool::oprftest

#endif  // SND_TOOL_TEST_FIXTURES_OUTPUT_PROFILE_RIG_HPP
