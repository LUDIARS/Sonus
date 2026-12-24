// Output profiles in the tool (WP-11): live edits against the in-process 1.2 game.
// Split by theme (each file within the static analysis time limit; shared rig: output_profile_rig.hpp):
// the document kind and the editor model in output_profile_editor_test.cpp, what the runtime would choose and the
// member table in output_profile_resolve_test.cpp, live edits in output_profile_live_test.cpp, every OPRF column of
// a hand-made bank against core's edit rule in output_profile_live_columns_test.cpp, the members' values and the
// thread's FTZ / DAZ in output_profile_values_test.cpp, the device preview, the audition router and the event-log
// line in output_profile_router_test.cpp.
// Expected winners come from the selection rule of project-format.md "outputProfile" (specificity:
// transports 2 + speakerLayouts 1, then priority, then the later bank, then the row = name order).
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <thread>

#include "doc_fixture.hpp"
#include "live_fixture.hpp"
#include "output_profile_rig.hpp"
#include "snd/buildtool/bank_writer.hpp"
#include "snd/buildtool/float_conversion.hpp"
#include "snd/core/core.hpp"
#include "snd/format/bank_check.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/internal/notify.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/session.hpp"

using namespace snd::tool;
using namespace doctest;
namespace bf = snd::bank_format;
namespace ll = snd::livelink;
namespace prof = snd::core::profile;
using namespace snd::tool::oprftest;

// --- live edits --------------------------------------------------------------------------------
// A profile the engine's unknown device matches (the preview engine has no compose layer: its device is the
// unknown one): its cells reach the game as SetValue and the game's selection follows; a new profile is a
// structure change (hot reload), not a SetValue.
SND_TEST(OutputProfileEditor, LiveEditsReachTheGameAndItsSelectionFollows) {
  std::map<std::string, std::string> files = ProfileFiles();
  files["outputProfiles/Room.json"] = File("Room", G(60), "\"deviceKinds\": [\"unknown\"], \"spatial\": \"pan\", \"stage\": \"off\"");
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Settle());
  snd_output_profile_state s = rig.State();
  SND_CHECK_EQ(s.profile, snd::HashId("Room"));
  SND_CHECK_EQ(s.device_kind, static_cast<std::uint32_t>(SND_DEVICE_KIND_UNKNOWN));
  SND_CHECK_EQ(Bits(s.stage_amount), Bits(1.0f));
  OutputProfileEditor ed(rig.doc);
  const std::string room = G(60);
  LiveSyncStats before = rig.sync->stats();
  SND_REQUIRE(ed.SetStage(room, SND_OUTPUT_STAGE_OFF, 0.5f));
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values + 1u);
  SND_CHECK_EQ(rig.sync->stats().reloads, before.reloads);
  SND_CHECK(rig.Run([&] { return Bits(rig.State().stage_amount) == Bits(0.5f); }));
  const LiveItem* it = rig.sync->Find(room, "stageAmount");
  SND_REQUIRE(it != nullptr);
  SND_CHECK(it->state == LiveState::Live);
  before = rig.sync->stats();
  SND_REQUIRE(ed.SetSpatial(room, SND_SPATIAL_MODE_BINAURAL));
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values + 1u);
  SND_CHECK(rig.Run([&] { return rig.State().spatial_requested == SND_SPATIAL_MODE_BINAURAL; }));
  SND_CHECK_EQ(rig.State().spatial_effective, static_cast<std::uint32_t>(SND_SPATIAL_MODE_BINAURAL));
  // Priority alone re-selects too (another row of the same kind wins once it is higher).
  const std::string other = ed.AddProfile("Room2", G(1));
  SND_REQUIRE(!other.empty());
  SND_REQUIRE(ed.SetDeviceKinds(other, {SND_DEVICE_KIND_UNKNOWN}));
  before = rig.sync->stats();
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values);  // a new row: not a value edit
  SND_CHECK(rig.sync->stats().reloads > before.reloads);
  SND_CHECK(rig.Run([&] { return rig.sync->reloads().empty() || !rig.sync->reloading(); }));
  SND_REQUIRE(rig.Settle());
  SND_CHECK_EQ(rig.State().profile, snd::HashId("Room"));  // same specificity and priority: "Room" by name order
  before = rig.sync->stats();
  SND_REQUIRE(ed.SetPriority(other, 9));
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->stats().values, before.values + 1u);
  SND_CHECK(rig.Run([&] { return rig.State().profile == snd::HashId("Room2"); }));
}

// editor-5: a language bank is built once per language with the same bank id and the same rows; the runtime
// registers one. Its profiles are one candidate each, not one per language.
SND_TEST(OutputProfileEditor, LanguageBankVariantsAreOneBank) {
  std::map<std::string, std::string> files = livetest::LiveFiles();
  files["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(100) +
                          "\", \"name\": \"Live\", \"formatVersion\": 1, \"languages\": [\"en\", \"ja\"]}";
  files["banks/Voice.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(70) + "\", \"name\": \"Voice\", \"language\": true}";
  auto profile = [&](const char* name, std::uint32_t n) {
    files[std::string("outputProfiles/") + name + ".json"] =
        "{\"type\": \"outputProfile\", \"guid\": \"" + G(n) + "\", \"name\": \"" + name +
        "\", \"bank\": \"Voice\", \"deviceKinds\": [\"headphones\"]}";
  };
  profile("Ears", 71);
  ProjectDocument doc;
  LoadProfiles(doc, files);
  OutputProfileEditor ed(doc);
  DocBuild b = BuildDocument(doc);
  SND_REQUIRE_MSG(b.ok, "%s", Dump(b.issues).c_str());
  std::uint32_t voiceImages = 0;
  for (const BankImage& i : b.banks) voiceImages += i.name == "Voice" ? 1u : 0u;
  SND_CHECK_EQ(voiceImages, 2u);  // en and ja
  SND_CHECK_EQ(OutputProfileEditor::Candidates(b).size(), 1u);
  SND_CHECK(ed.Diagnostics(b).empty());
  SND_CHECK_EQ(ed.Resolve(b, prof::DeviceInput{SND_DEVICE_KIND_HEADPHONES, 0, kStereo, 2}, 2, SND_BINAURAL_PATH_VOICE).profile,
               snd::HashId("Ears"));
  // Two tied profiles in the language bank: the two lines a normal bank gives, no more.
  profile("Ears2", 72);
  ProjectDocument doc2;
  LoadProfiles(doc2, files);
  OutputProfileEditor ed2(doc2);
  b = BuildDocument(doc2);
  SND_REQUIRE(b.ok);
  const std::vector<std::string> d = ed2.Diagnostics(b);
  SND_CHECK_EQ(d.size(), 2u);
}

// editor-1: equal rows in two banks. The warning names the bank order and does not call the loser "never wins";
// after a live hot reload of the first bank (it registers again, last), the editor resolves with LiveSync's
// registration order as the game does, while the build order gives the other row.
SND_TEST(OutputProfileEditor, TiesAcrossBanksFollowTheLiveRegistrationOrder) {
  std::map<std::string, std::string> files = livetest::LiveFiles();
  files["banks/Zed.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(80) + "\", \"name\": \"Zed\"}";
  files["outputProfiles/RoomMain.json"] = File("RoomMain", G(81), "\"deviceKinds\": [\"unknown\"], \"stage\": \"off\"");
  files["outputProfiles/RoomZed.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(82) +
                                         "\", \"name\": \"RoomZed\", \"bank\": \"Zed\", \"deviceKinds\": [\"unknown\"]}";
  ProfileRig rig(files);
  SND_REQUIRE(rig.ok);
  OutputProfileEditor ed(rig.doc);
  // The engine loaded Main then Zed (build order, no dependencies): Zed's equal row wins.
  SND_CHECK(rig.engine->BankOrder() == (std::vector<snd::Id>{snd::HashId("Main"), snd::HashId("Zed")}));
  const std::vector<std::string> d = ed.Diagnostics(rig.gameBuild);
  bool byBank = false, never = false;
  for (const std::string& x : d) {
    byBank = byBank || x.find("'RoomZed' wins over 'RoomMain' by bank registration order") != std::string::npos;
    never = never || x.find("'RoomMain' never wins") != std::string::npos;
  }
  SND_CHECK(byBank);
  SND_CHECK(!never);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Settle());
  const prof::DeviceInput unknown{SND_DEVICE_KIND_UNKNOWN, 0, 0, 0};
  SND_CHECK_EQ(rig.State().profile, snd::HashId("RoomZed"));
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE, rig.sync->registrationOrder()).profile,
               snd::HashId("RoomZed"));
  // A structure change in Main (a new profile): Main is hot reloaded and registers again, after Zed.
  SND_REQUIRE(!ed.AddProfile("Other", G(1)).empty());
  SND_REQUIRE(rig.Live());
  SND_REQUIRE(rig.Run([&] { return !rig.sync->reloading(); }));
  SND_REQUIRE(rig.Settle());
  SND_CHECK(rig.sync->registrationOrder() == (std::vector<snd::Id>{snd::HashId("Zed"), snd::HashId("Main")}));
  SND_CHECK_EQ(rig.State().profile, snd::HashId("RoomMain"));
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE, rig.sync->registrationOrder()).profile,
               snd::HashId("RoomMain"));
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE).profile, snd::HashId("RoomZed"));
  // A bank the order does not name is not registered there: it offers nothing.
  SND_CHECK_EQ(ed.Resolve(rig.sync->current(), unknown, 2, SND_BINAURAL_PATH_VOICE, {snd::HashId("Main")}).profile,
               snd::HashId("RoomMain"));
}

// Item 16: the view uses LiveSync's build. currentRevision() says which document revision current() is: the
// latest after a good build, the last good one after a failed build (current() is kept), the latest again after
// the fix.
SND_TEST(OutputProfileEditor, LiveSyncSaysWhichRevisionItsBuildIs) {
  ProfileRig rig;
  SND_REQUIRE(rig.ok);
  SND_REQUIRE(rig.Connect());
  SND_REQUIRE(rig.Live());
  SND_CHECK_EQ(rig.sync->currentRevision(), rig.doc.revision());
  const std::uint64_t good = rig.doc.revision();
  SND_REQUIRE(rig.doc.SetNumber(G(52), "stageAmount", 5.0));  // outside [0, 1]: the build refuses it
  SND_REQUIRE(rig.Run([&] { return rig.sync->builtRevision() == rig.doc.revision(); }));
  SND_CHECK_EQ(rig.sync->currentRevision(), good);
  SND_CHECK(rig.sync->current().ok);
  SND_REQUIRE(rig.doc.SetNumber(G(52), "stageAmount", 0.5));
  SND_CHECK(rig.Run([&] { return rig.sync->currentRevision() == rig.doc.revision(); }));
  SND_CHECK(rig.sync->current().ok);
}
