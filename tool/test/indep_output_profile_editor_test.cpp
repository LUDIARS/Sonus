// Independent tests of WP-11 (authoring tool, output profiles): the editor model and the document.
//
// Written from the specification, not from tool/src/output_profile_editor.cpp or tool/src/document.cpp:
//  - project-format.md "outputProfile" (members, ranges, defaults, names, the `null` reading), §2 "ツールが
//    書くときの決まり" (folders, member order, shortest numbers, -0, GUID references, rename keeps the old
//    name as an alias and rewrites old-name references, delete refused while referenced), §5 (aliases);
//  - tool/include/snd/tool/output_profile_editor.hpp (setters refuse invalid values before touching the
//    document; "the same value again (by meaning ...) is true and writes nothing"; a null member reads as an
//    absent one; ranges through the bank checker's OutsideRangeNoDaz, "a value the editor takes is one the
//    build takes, whatever the thread's FTZ / DAZ state"; Diagnostics);
//  - tool/include/snd/tool/document.hpp (D-177: a refused or no-op set does not dirty the document; undo /
//    redo; references); bank-format.md §6 OPRF (column defaults, -1 = transition not authored);
//  - STATUS.md §5 (09: a negative subnormal is below 0, -0 is 0, the bytes do not depend on FTZ / DAZ; the
//    `null` reading is the document's), the brief WP-11 ("Attack surface", tests list).
// Expected values come from these sentences and from the build tool run on the same files (the doc build
// must give what sonus-build gives).
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define INDEP_HAVE_MXCSR 1
#endif
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <unistd.h>

#include "doc_fixture.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/id.hpp"
#include "snd/test/test.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/document.hpp"
#include "snd/tool/output_profile_editor.hpp"

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace {

namespace P = snd::core::profile;
namespace bf = snd::bank_format;
namespace bt = snd::buildtool;
namespace fs = std::filesystem;
using doctest::G;
using snd::HashId;
using snd::tool::DocBuild;
using snd::tool::OutputProfileEditor;
using snd::tool::OutputProfileValues;
using snd::tool::ProjectDocument;

const std::string kMain = G(1), kAux = G(3), kMaster = G(2), kQuiet = G(9), kLoose = G(10), kOther = G(11), kEvent = G(12);

// Banks Main and Aux; bus Master; snapshots Quiet (Main), Other (Aux), Loose (no bank); an event in Main.
std::map<std::string, std::string> BaseFiles() {
  std::map<std::string, std::string> f;
  f["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(100) + "\", \"name\": \"Doc\", \"formatVersion\": 1}\n";
  f["banks/Main.json"] = "{\"type\": \"bank\", \"guid\": \"" + kMain + "\", \"name\": \"Main\"}\n";
  f["banks/Aux.json"] = "{\"type\": \"bank\", \"guid\": \"" + kAux + "\", \"name\": \"Aux\"}\n";
  f["buses/Master.json"] = "{\"type\": \"bus\", \"guid\": \"" + kMaster + "\", \"name\": \"Master\", \"master\": true}\n";
  f["snapshots/Quiet.json"] = "{\"type\": \"snapshot\", \"guid\": \"" + kQuiet + "\", \"name\": \"Quiet\", \"bank\": \"Main\", "
                              "\"values\": [{\"kind\": \"busVolume\", \"bus\": \"Master\", \"value\": -6}]}\n";
  f["snapshots/Other.json"] = "{\"type\": \"snapshot\", \"guid\": \"" + kOther + "\", \"name\": \"Other\", \"bank\": \"Aux\", "
                              "\"values\": [{\"kind\": \"busVolume\", \"bus\": \"Master\", \"value\": -3}]}\n";
  f["snapshots/Loose.json"] = "{\"type\": \"snapshot\", \"guid\": \"" + kLoose + "\", \"name\": \"Loose\", "
                              "\"values\": [{\"kind\": \"busVolume\", \"bus\": \"Master\", \"value\": -1}]}\n";
  return f;
}

void LoadDoc(ProjectDocument& doc, const std::map<std::string, std::string>& extra = {}) {
  std::map<std::string, std::string> f = BaseFiles();
  for (const auto& [k, v] : extra) f[k] = v;
  doc.LoadFiles(f);
  doc.SetRandom(doctest::Counter{});
}

// What must not move when a set is refused or a no-op (D-177).
struct Mark {
  std::size_t undo = 0, redo = 0;
  std::uint64_t revision = 0;
  bool dirty = false;
  std::string text;
};
Mark MarkOf(const ProjectDocument& doc, const std::string& guid) {
  Mark m;
  m.undo = doc.UndoCount();
  m.redo = doc.RedoCount();
  m.revision = doc.revision();
  m.dirty = doc.IsDirty();
  const snd::tool::DocObject* o = doc.Find(guid);
  m.text = o != nullptr ? doc.TextOf(*o) : std::string();
  return m;
}
bool Unchanged(const Mark& a, const Mark& b) {
  return a.undo == b.undo && a.redo == b.redo && a.revision == b.revision && a.dirty == b.dirty && a.text == b.text;
}

#define EXPECT_REFUSED(doc, guid, call)                                                                    \
  do {                                                                                                     \
    const Mark before_ = MarkOf(doc, guid);                                                                \
    const bool r_ = (call);                                                                                \
    SND_CHECK_MSG(!r_, "%s accepted", #call);                                                              \
    SND_CHECK_MSG(Unchanged(before_, MarkOf(doc, guid)), "%s (refused) changed the document", #call);       \
  } while (0)

#define EXPECT_NOOP(doc, guid, call)                                                                       \
  do {                                                                                                     \
    const Mark before_ = MarkOf(doc, guid);                                                                \
    const bool r_ = (call);                                                                                \
    SND_CHECK_MSG(r_, "%s (same value) returned false", #call);                                            \
    SND_CHECK_MSG(Unchanged(before_, MarkOf(doc, guid)), "%s (same value) changed the document", #call);    \
  } while (0)

#define EXPECT_ONE_STEP(doc, guid, call)                                                                   \
  do {                                                                                                     \
    const Mark before_ = MarkOf(doc, guid);                                                                \
    const bool r_ = (call);                                                                                \
    SND_CHECK_MSG(r_, "%s refused", #call);                                                                \
    const Mark after_ = MarkOf(doc, guid);                                                                 \
    SND_CHECK_MSG(after_.undo == before_.undo + 1u, "%s: %zu undo steps, expected %zu", #call, after_.undo, \
                  before_.undo + 1u);                                                                      \
    SND_CHECK_MSG(after_.text != before_.text, "%s did not change the text", #call);                       \
  } while (0)

float F(std::uint32_t bits) { return std::bit_cast<float>(bits); }
std::uint32_t Bits(float f) { return std::bit_cast<std::uint32_t>(f); }

// Runs f with FTZ+DAZ (MXCSR bits 15 and 6) on the calling thread when `daz`; false when this CPU has no
// MXCSR or DAZ did not take (the DAZ half is then not run).
template <class Fn>
bool WithDaz(bool daz, Fn f) {
#if defined(INDEP_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  if (daz) {
    _mm_setcsr(saved | 0x8040u);
    volatile float sub = F(0x80000001u);
    if (!(sub == 0.0f)) {
      _mm_setcsr(saved);
      return false;
    }
  }
  f();
  _mm_setcsr(saved);
  return true;
#else
  if (daz) return false;
  f();
  return true;
#endif
}

// The OPRF cell of the profile named `name` in bank file `bankFile` (raw bits); false if absent.
bool OprfCell(const DocBuild& b, const std::string& bankName, const std::string& name, std::uint32_t column, std::uint64_t* bits) {
  const snd::tool::BankImage* bank = b.FindBank(bankName);
  if (bank == nullptr || bank->view() == nullptr) return false;
  const std::uint32_t row = bank->view()->FindId(bf::chunk::OPRF, HashId(name));
  if (row == bf::kNone) return false;
  return bank->view()->Cell(bf::chunk::OPRF, column, row, bits);
}

std::string TempPath(const std::string& name) {
  static int n = 0;
  const fs::path p = fs::temp_directory_path() /
                     ("sonus-indep-oprf-" + std::to_string(::getpid()) + "-" + std::to_string(++n) + "-" + name);
  std::error_code ec;
  fs::remove_all(p, ec);
  return p.string();
}
struct TempTree {
  std::string path;
  explicit TempTree(const std::string& name) : path(TempPath(name)) {}
  ~TempTree() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
  TempTree(const TempTree&) = delete;
  TempTree& operator=(const TempTree&) = delete;
};

// sonus-build (the build tool, not the tool's doc build) on a project directory: bank file -> bytes.
bool BuildToolBanks(const std::string& dir, std::map<std::string, std::vector<std::uint8_t>>* out, std::string* why) {
  bt::BuildOptions o;
  o.projectDir = dir;
  o.devBuild = true;
  o.idsHeader.clear();
  std::vector<bt::OutputFile> files;
  o.memoryOutput = &files;
  bt::Diagnostics d;
  bt::BuildResult r;
  if (!bt::Build(o, d, &r)) {
    *why = "the build tool refused the project";
    return false;
  }
  for (const bt::OutputFile& f : files) {
    if (f.path.size() > 5 && f.path.compare(f.path.size() - 5, 5, ".sndb") == 0) (*out)[f.path] = f.bytes;
  }
  return true;
}

std::string MemberAt(const std::string&, const char* key) { return std::string("\"") + key + "\":"; }

}  // namespace

// --- kinds and names -------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileEditor, KindIsKnownWithItsFolderAndFileName) {
  // project-format.md §2 "ツールが書くときの決まり": the folder of outputProfile objects is "outputProfiles".
  SND_CHECK(snd::tool::IsObjectKind("outputProfile"));
  SND_CHECK_EQ(std::string(snd::tool::KindFolder("outputProfile")), std::string("outputProfiles"));
  const std::vector<std::string>& kinds = snd::tool::ObjectKinds();
  SND_CHECK_EQ(std::count(kinds.begin(), kinds.end(), std::string("outputProfile")), 1);
  // "Kinds of project-format.md §2 (plus patch), in that order": outputProfile follows ducking in §2.
  const auto duck = std::find(kinds.begin(), kinds.end(), std::string("ducking"));
  const auto op = std::find(kinds.begin(), kinds.end(), std::string("outputProfile"));
  SND_CHECK(duck != kinds.end() && op == duck + 1);
  ProjectDocument doc;
  LoadDoc(doc);
  SND_CHECK_EQ(doc.FileNameFor("outputProfile", "Phones"), std::string("outputProfiles/Phones.json"));
}

SND_TEST(IndepOutputProfileEditor, NameTablesAreTheProjectFormatNames) {
  // project-format.md lists the names in value order (index = contract value).
  const char* kinds[] = {"unknown",   "builtinSpeaker", "builtinEarpiece", "speakers",          "headphones",       "headset",
                         "lineOut",   "hdmi",           "spdif",           "bluetooth",         "bluetoothHeadphones",
                         "bluetoothHeadset", "bluetoothSpeaker", "externalDac", "network", "carAudio", "hearingAid", "virtual"};
  for (std::uint32_t k = 0; k < 18; ++k) SND_CHECK_EQ(snd::tool::DeviceKindName(k), std::string(kinds[k]));
  SND_CHECK_EQ(snd::tool::DeviceKindName(18), std::string());
  const char* transports[] = {"unknown", "builtin", "analog", "usb", "bluetooth", "bluetoothLe", "hdmi",
                              "displayPort", "spdif", "thunderbolt", "firewire", "pci", "network", "virtual"};
  for (std::uint32_t t = 0; t < 14; ++t) SND_CHECK_EQ(snd::tool::TransportName(t), std::string(transports[t]));
  SND_CHECK_EQ(snd::tool::TransportName(14), std::string());
  const char* layouts[] = {"unknown", "mono", "stereo", "quad", "surround5", "surround7", "other"};
  for (std::uint32_t l = 0; l < 7; ++l) SND_CHECK_EQ(snd::tool::SpeakerLayoutName(l), std::string(layouts[l]));
  SND_CHECK_EQ(snd::tool::SpeakerLayoutName(7), std::string());
  SND_CHECK_EQ(snd::tool::SpatialModeName(SND_SPATIAL_MODE_BINAURAL), std::string("binaural"));
  SND_CHECK_EQ(snd::tool::SpatialModeName(3), std::string());
  SND_CHECK_EQ(snd::tool::LatencyPolicyName(SND_LATENCY_POLICY_OFFSET_ONLY), std::string("offsetOnly"));
  SND_CHECK_EQ(snd::tool::LatencyPolicyName(4), std::string());
  SND_CHECK_EQ(snd::tool::OutputStageName(SND_OUTPUT_STAGE_TELEVISION), std::string("television"));
  SND_CHECK_EQ(snd::tool::OutputStageName(4), std::string());
}

SND_TEST(IndepOutputProfileEditor, AnUnknownKindIsAClearErrorNotACrash) {
  // The kind list is closed (project-format.md §2): a file of a kind this version does not know (as an older
  // tool sees an outputProfile) is reported, never read as something else.
  ProjectDocument doc;
  LoadDoc(doc, {{"outputProfiles/Next.json", "{\"type\": \"outputProfileV2\", \"guid\": \"" + G(50) +
                                                 "\", \"name\": \"Next\", \"bank\": \"Main\", \"deviceKinds\": [\"hdmi\"]}\n"}});
  const DocBuild b = snd::tool::BuildDocument(doc);
  bool named = false;
  for (const snd::tool::DocLoadIssue& i : doc.loadIssues()) named = named || i.message.find("outputProfileV2") != std::string::npos;
  for (const snd::tool::DocIssue& i : b.issues) named = named || (i.error && i.message.find("outputProfileV2") != std::string::npos);
  SND_CHECK_MSG(named, "the unknown kind is not named in a load issue or a build error:\n%s", doctest::Dump(b.issues).c_str());
  SND_CHECK(!b.ok || !doc.loadIssues().empty());
  OutputProfileEditor ed(doc);
  SND_CHECK(ed.Profiles().empty());
}

// --- add / remove / rename ----------------------------------------------------------------------------

SND_TEST(IndepOutputProfileEditor, AddProfileWritesTheFolderTheBankAndOneKind) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::size_t undo0 = doc.UndoCount();
  const std::string p = ed.AddProfile("Phones", kMain);
  INDEP_REQUIRE_MSG(!p.empty(), "AddProfile refused");
  SND_CHECK_EQ(doc.UndoCount(), undo0 + 1u);
  const snd::tool::DocObject* o = doc.Find(p);
  INDEP_REQUIRE_MSG(o != nullptr, "no object");
  SND_CHECK_EQ(o->kind(), std::string("outputProfile"));
  SND_CHECK_EQ(o->file, std::string("outputProfiles/Phones.json"));
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK_EQ(v.name, std::string("Phones"));
  SND_CHECK_EQ(v.bank, kMain);
  // "a new profile starts with {headphones}" (deviceKinds may not be empty).
  SND_CHECK(v.deviceKinds == std::vector<std::uint32_t>{SND_DEVICE_KIND_HEADPHONES});
  SND_CHECK(v.transports.empty() && v.speakerLayouts.empty() && v.snapshot.empty());
  SND_CHECK_EQ(v.spatial, SND_SPATIAL_MODE_INHERIT);
  SND_CHECK_EQ(v.latency, SND_LATENCY_POLICY_INHERIT);
  SND_CHECK_EQ(v.stage, SND_OUTPUT_STAGE_INHERIT);
  SND_CHECK(v.stageAmount == 1.0f && v.latencyOffsetMs == 0.0f && !v.transitionMs.has_value() && v.priority == 0u);
  SND_CHECK_EQ(v.runtimeId, HashId("Phones"));
  // References are written as GUIDs (project-format.md §2).
  const std::string text = doc.TextOf(*o);
  SND_CHECK_MSG(text.find("\"bank\": \"" + kMain + "\"") != std::string::npos, "bank not written as its GUID:\n%s", text.c_str());
  SND_CHECK_MSG(text.find("\"headphones\"") != std::string::npos, "%s", text.c_str());
  // Member order: type, guid, name, bank, deviceKinds.
  std::size_t last = 0;
  for (const char* k : {"type", "guid", "name", "bank", "deviceKinds"}) {
    const std::size_t at = text.find(MemberAt(text, k));
    SND_CHECK_MSG(at != std::string::npos && at >= last, "member %s out of order:\n%s", k, text.c_str());
    if (at != std::string::npos) last = at;
  }
  // It builds into bank Main with the kind mask of headphones and the defaults of bank-format.md §6.
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint64_t bits = 0;
  SND_REQUIRE(OprfCell(b, "Main", "Phones", bf::col::OPRF_kindMask, &bits));
  SND_CHECK_EQ(bits, std::uint64_t{1u << SND_DEVICE_KIND_HEADPHONES});
  SND_REQUIRE(OprfCell(b, "Main", "Phones", bf::col::OPRF_transitionMs, &bits));
  SND_CHECK_EQ(static_cast<std::uint32_t>(bits), Bits(-1.0f));
  SND_CHECK(!OprfCell(b, "Aux", "Phones", bf::col::OPRF_kindMask, &bits));
  // Undo removes it, redo brings the same object back.
  SND_REQUIRE(doc.Undo());
  SND_CHECK(doc.Find(p) == nullptr);
  SND_CHECK(ed.Profiles().empty());
  SND_REQUIRE(doc.Redo());
  SND_CHECK(doc.Find(p) != nullptr);
  SND_CHECK_EQ(doc.TextOf(*doc.Find(p)), text);
}

SND_TEST(IndepOutputProfileEditor, AddProfileRefusals) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("Taken", kMain);
  SND_REQUIRE(!p.empty());
  doc.MarkSaved();
  doc.ClearHistory();
  const Mark m = MarkOf(doc, p);
  SND_CHECK(ed.AddProfile("", kMain).empty());            // a name is required
  SND_CHECK(ed.AddProfile("Ctl\x01", kMain).empty());     // control characters
  SND_CHECK(ed.AddProfile("Taken", kMain).empty());       // same kind, same name
  SND_CHECK(ed.AddProfile("NoBank", kMaster).empty());    // a bus is not a bank
  SND_CHECK(ed.AddProfile("NoBank", G(4242)).empty());    // no such object
  SND_CHECK(ed.AddProfile("NoBank", kQuiet).empty());     // a snapshot is not a bank
  SND_CHECK_MSG(Unchanged(m, MarkOf(doc, p)), "a refused AddProfile changed the document");
  SND_CHECK_EQ(ed.Profiles().size(), std::size_t{1});
  SND_CHECK(doc.OfKind("outputProfile").size() == 1u);
}

SND_TEST(IndepOutputProfileEditor, ProfilesAreInNameOrder) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string c = ed.AddProfile("Charlie", kMain), a = ed.AddProfile("alpha", kAux), b = ed.AddProfile("Bravo", kMain);
  SND_REQUIRE(!a.empty() && !b.empty() && !c.empty());
  const std::vector<std::string> got = ed.Profiles();
  std::vector<std::string> want;
  for (const snd::tool::DocObject* o : doc.OfKind("outputProfile")) want.push_back(o->guid);  // the document's name order
  SND_CHECK(got == want);
  SND_CHECK_EQ(got.size(), std::size_t{3});
}

SND_TEST(IndepOutputProfileEditor, RenameKeepsTheAliasMovesTheFileAndUndoes) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("Old", kMain);
  SND_REQUIRE(!p.empty());
  const std::string before = doc.TextOf(*doc.Find(p));
  EXPECT_ONE_STEP(doc, p, ed.RenameProfile(p, "New"));
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK_EQ(v.name, std::string("New"));
  SND_CHECK_EQ(v.runtimeId, HashId("New"));
  SND_CHECK_EQ(doc.Find(p)->file, std::string("outputProfiles/New.json"));
  const std::string after = doc.TextOf(*doc.Find(p));
  SND_CHECK_MSG(after.find("\"aliases\"") != std::string::npos && after.find("\"Old\"") != std::string::npos,
                "the old name is not kept as an alias:\n%s", after.c_str());
  // The build puts the new id in OPRF and the old name in ALIS (project-format.md §5).
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint64_t bits = 0;
  SND_CHECK(OprfCell(b, "Main", "New", bf::col::OPRF_kindMask, &bits));
  SND_CHECK(!OprfCell(b, "Main", "Old", bf::col::OPRF_kindMask, &bits));
  // Refused renames change nothing.
  const std::string q = ed.AddProfile("Other2", kMain);
  SND_REQUIRE(!q.empty());
  EXPECT_REFUSED(doc, p, ed.RenameProfile(p, "Other2"));
  EXPECT_REFUSED(doc, p, ed.RenameProfile(p, ""));
  EXPECT_REFUSED(doc, p, ed.RenameProfile(kQuiet, "Quieter"));  // not an outputProfile
  SND_REQUIRE(doc.Undo());  // the AddProfile of Other2
  SND_REQUIRE(doc.Undo());  // the rename
  SND_CHECK_EQ(doc.Find(p)->file, std::string("outputProfiles/Old.json"));
  SND_CHECK_EQ(doc.TextOf(*doc.Find(p)), before);
  SND_REQUIRE(doc.Redo());
  SND_CHECK_EQ(doc.TextOf(*doc.Find(p)), after);
  SND_CHECK_EQ(doc.Find(p)->file, std::string("outputProfiles/New.json"));
}

SND_TEST(IndepOutputProfileEditor, RemoveAndUndoRestoreTheSameObject) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("Gone", kMain);
  SND_REQUIRE(!p.empty());
  SND_REQUIRE(ed.SetSnapshot(p, kQuiet));
  SND_REQUIRE(ed.SetPriority(p, 7));
  const std::string text = doc.TextOf(*doc.Find(p));
  SND_CHECK_EQ(doc.ReferencesTo(kQuiet).size(), std::size_t{1});
  const std::size_t undo = doc.UndoCount();
  SND_REQUIRE(ed.RemoveProfile(p));
  SND_CHECK_EQ(doc.UndoCount(), undo + 1u);
  SND_CHECK(doc.Find(p) == nullptr);
  SND_CHECK(ed.Profiles().empty());
  SND_CHECK(doc.ReferencesTo(kQuiet).empty());  // the reference left with the profile
  OutputProfileValues v;
  SND_CHECK(!ed.Get(p, &v));
  EXPECT_REFUSED(doc, p, ed.SetPriority(p, 1));  // an object that is gone
  SND_CHECK(!ed.RemoveProfile(p));
  SND_CHECK(!ed.RemoveProfile(kQuiet));  // not an outputProfile: the editor does not remove other kinds
  SND_CHECK(doc.Find(kQuiet) != nullptr);
  SND_REQUIRE(doc.Undo());
  SND_REQUIRE(doc.Find(p) != nullptr);
  SND_CHECK_EQ(doc.TextOf(*doc.Find(p)), text);
  SND_CHECK_EQ(doc.ReferencesTo(kQuiet).size(), std::size_t{1});
  SND_REQUIRE(doc.Redo());
  SND_CHECK(doc.Find(p) == nullptr);
}

// --- setters at and beyond their bounds (project-format.md table; output_profile_editor.hpp) --------

SND_TEST(IndepOutputProfileEditor, ListSettersBounds) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("L", kMain);
  SND_REQUIRE(!p.empty());
  doc.MarkSaved();
  // deviceKinds: not empty, each < 18.
  EXPECT_REFUSED(doc, p, ed.SetDeviceKinds(p, {}));
  EXPECT_REFUSED(doc, p, ed.SetDeviceKinds(p, {18}));
  EXPECT_REFUSED(doc, p, ed.SetDeviceKinds(p, {4, 18}));
  EXPECT_REFUSED(doc, p, ed.SetDeviceKinds(p, {31}));
  EXPECT_REFUSED(doc, p, ed.SetDeviceKinds(p, {32}));
  EXPECT_REFUSED(doc, p, ed.SetDeviceKinds(p, {0xFFFFFFFFu}));
  // Same value (by meaning: the mask) is a no-op, also in another order or with a repeat.
  EXPECT_NOOP(doc, p, ed.SetDeviceKinds(p, {SND_DEVICE_KIND_HEADPHONES}));
  EXPECT_NOOP(doc, p, ed.SetDeviceKinds(p, {SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_HEADPHONES}));
  EXPECT_ONE_STEP(doc, p, ed.SetDeviceKinds(p, {17, 0}));  // both ends
  EXPECT_NOOP(doc, p, ed.SetDeviceKinds(p, {0, 17}));
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK(v.deviceKinds == (std::vector<std::uint32_t>{0, 17}));
  SND_CHECK(doc.TextOf(*doc.Find(p)).find("\"virtual\"") != std::string::npos);
  SND_CHECK(doc.TextOf(*doc.Find(p)).find("\"unknown\"") != std::string::npos);
  // transports: each < 14; [] = any.
  EXPECT_NOOP(doc, p, ed.SetTransports(p, {}));  // absent = [] = any
  EXPECT_REFUSED(doc, p, ed.SetTransports(p, {14}));
  EXPECT_REFUSED(doc, p, ed.SetTransports(p, {0, 14}));
  EXPECT_REFUSED(doc, p, ed.SetTransports(p, {0xFFFFFFFFu}));
  EXPECT_ONE_STEP(doc, p, ed.SetTransports(p, {13, 0}));
  EXPECT_NOOP(doc, p, ed.SetTransports(p, {0, 13, 13}));
  EXPECT_ONE_STEP(doc, p, ed.SetTransports(p, {}));
  // speakerLayouts: each <= 6.
  EXPECT_NOOP(doc, p, ed.SetSpeakerLayouts(p, {}));
  EXPECT_REFUSED(doc, p, ed.SetSpeakerLayouts(p, {7}));
  EXPECT_REFUSED(doc, p, ed.SetSpeakerLayouts(p, {6, 7}));
  EXPECT_ONE_STEP(doc, p, ed.SetSpeakerLayouts(p, {6, 0}));
  EXPECT_NOOP(doc, p, ed.SetSpeakerLayouts(p, {0, 6}));
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK(v.speakerLayouts == (std::vector<std::uint32_t>{0, 6}));
  // An unknown profile GUID.
  EXPECT_REFUSED(doc, G(999), ed.SetDeviceKinds(G(999), {4}));
  EXPECT_REFUSED(doc, kQuiet, ed.SetDeviceKinds(kQuiet, {4}));  // not an outputProfile
}

SND_TEST(IndepOutputProfileEditor, EnumAndNumberSettersBounds) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("N", kMain);
  SND_REQUIRE(!p.empty());
  doc.MarkSaved();
  const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
  // Explicit defaults equal absent members (D-177b): no-ops on a new profile.
  EXPECT_NOOP(doc, p, ed.SetSpatial(p, SND_SPATIAL_MODE_INHERIT));
  EXPECT_NOOP(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_INHERIT, 0.0f));
  EXPECT_NOOP(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_INHERIT, 1.0f));
  EXPECT_NOOP(doc, p, ed.SetTransitionMs(p, std::nullopt));
  EXPECT_NOOP(doc, p, ed.SetPriority(p, 0));
  EXPECT_NOOP(doc, p, ed.SetSnapshot(p, ""));
  SND_CHECK(!doc.IsDirty());
  // spatial: inherit / pan / binaural.
  EXPECT_REFUSED(doc, p, ed.SetSpatial(p, 3));
  EXPECT_REFUSED(doc, p, ed.SetSpatial(p, 0xFFFFFFFFu));
  EXPECT_ONE_STEP(doc, p, ed.SetSpatial(p, SND_SPATIAL_MODE_BINAURAL));
  EXPECT_NOOP(doc, p, ed.SetSpatial(p, SND_SPATIAL_MODE_BINAURAL));
  SND_CHECK(doc.TextOf(*doc.Find(p)).find("\"binaural\"") != std::string::npos);
  // latency: policy 0..3, offset [-1000, 1000] (ends included), finite.
  EXPECT_REFUSED(doc, p, ed.SetLatency(p, 4, 0.0f));
  EXPECT_REFUSED(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, std::nextafter(1000.0f, inf)));
  EXPECT_REFUSED(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, std::nextafter(-1000.0f, -inf)));
  EXPECT_REFUSED(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, 1001.0f));
  EXPECT_REFUSED(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, nan));
  EXPECT_REFUSED(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, inf));
  EXPECT_REFUSED(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, -inf));
  EXPECT_ONE_STEP(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_OFFSET_ONLY, 1000.0f));
  EXPECT_ONE_STEP(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_OFFSET_ONLY, -1000.0f));
  EXPECT_NOOP(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_OFFSET_ONLY, -1000.0f));
  // stage: preset 0..3, amount [0, 1].
  EXPECT_REFUSED(doc, p, ed.SetStage(p, 4, 1.0f));
  EXPECT_REFUSED(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_OFF, std::nextafter(1.0f, 2.0f)));
  EXPECT_REFUSED(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_OFF, -0.5f));
  EXPECT_REFUSED(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_OFF, nan));
  EXPECT_REFUSED(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_OFF, inf));
  EXPECT_ONE_STEP(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_TELEVISION, 0.0f));
  EXPECT_ONE_STEP(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_TELEVISION, 1.0f));
  // transitionMs: [0, 10000] or not authored.
  EXPECT_REFUSED(doc, p, ed.SetTransitionMs(p, -1.0f));
  EXPECT_REFUSED(doc, p, ed.SetTransitionMs(p, std::nextafter(10000.0f, inf)));
  EXPECT_REFUSED(doc, p, ed.SetTransitionMs(p, 10001.0f));
  EXPECT_REFUSED(doc, p, ed.SetTransitionMs(p, nan));
  EXPECT_REFUSED(doc, p, ed.SetTransitionMs(p, inf));
  EXPECT_ONE_STEP(doc, p, ed.SetTransitionMs(p, 10000.0f));
  EXPECT_ONE_STEP(doc, p, ed.SetTransitionMs(p, 0.0f));
  EXPECT_NOOP(doc, p, ed.SetTransitionMs(p, 0.0f));
  EXPECT_ONE_STEP(doc, p, ed.SetTransitionMs(p, std::nullopt));  // back to "not authored": the member goes
  SND_CHECK(doc.TextOf(*doc.Find(p)).find("\"transitionMs\"") == std::string::npos);
  // priority: any u32.
  EXPECT_ONE_STEP(doc, p, ed.SetPriority(p, 0xFFFFFFFFu));
  EXPECT_NOOP(doc, p, ed.SetPriority(p, 0xFFFFFFFFu));
  SND_CHECK(doc.TextOf(*doc.Find(p)).find("4294967295") != std::string::npos);
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK_EQ(v.spatial, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(v.latency, SND_LATENCY_POLICY_OFFSET_ONLY);
  SND_CHECK(v.latencyOffsetMs == -1000.0f);
  SND_CHECK_EQ(v.stage, SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK(v.stageAmount == 1.0f);
  SND_CHECK(!v.transitionMs.has_value());
  SND_CHECK_EQ(v.priority, 0xFFFFFFFFu);
  // Each value reaches its OPRF column (bank-format.md §6).
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint64_t bits = 0;
  SND_CHECK(OprfCell(b, "Main", "N", bf::col::OPRF_spatialMode, &bits) && bits == SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK(OprfCell(b, "Main", "N", bf::col::OPRF_latencyPolicy, &bits) && bits == SND_LATENCY_POLICY_OFFSET_ONLY);
  SND_CHECK(OprfCell(b, "Main", "N", bf::col::OPRF_latencyOffsetMs, &bits) && static_cast<std::uint32_t>(bits) == Bits(-1000.0f));
  SND_CHECK(OprfCell(b, "Main", "N", bf::col::OPRF_stagePreset, &bits) && bits == SND_OUTPUT_STAGE_TELEVISION);
  SND_CHECK(OprfCell(b, "Main", "N", bf::col::OPRF_transitionMs, &bits) && static_cast<std::uint32_t>(bits) == Bits(-1.0f));
  SND_CHECK(OprfCell(b, "Main", "N", bf::col::OPRF_priority, &bits) && bits == 0xFFFFFFFFu);
}

SND_TEST(IndepOutputProfileEditor, SnapshotAndBankSetters) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("S", kMain);
  SND_REQUIRE(!p.empty());
  doc.MarkSaved();
  // "" removes; else a snapshot object that is in a bank.
  EXPECT_REFUSED(doc, p, ed.SetSnapshot(p, kLoose));   // in no bank (project-format.md: a build error)
  EXPECT_REFUSED(doc, p, ed.SetSnapshot(p, kMaster));  // not a snapshot
  EXPECT_REFUSED(doc, p, ed.SetSnapshot(p, G(4242)));  // no such object
  EXPECT_ONE_STEP(doc, p, ed.SetSnapshot(p, kQuiet));
  EXPECT_NOOP(doc, p, ed.SetSnapshot(p, kQuiet));
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK_EQ(v.snapshot, kQuiet);
  SND_CHECK(doc.TextOf(*doc.Find(p)).find("\"snapshot\": \"" + kQuiet + "\"") != std::string::npos);
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint64_t bits = 0;
  SND_CHECK(OprfCell(b, "Main", "S", bf::col::OPRF_snapshot, &bits) && bits == HashId("Quiet"));
  // Bank: only a bank object.
  EXPECT_REFUSED(doc, p, ed.SetBank(p, kMaster));
  EXPECT_REFUSED(doc, p, ed.SetBank(p, G(4242)));
  EXPECT_NOOP(doc, p, ed.SetBank(p, kMain));
  EXPECT_ONE_STEP(doc, p, ed.SetSnapshot(p, ""));
  EXPECT_ONE_STEP(doc, p, ed.SetBank(p, kAux));
  SND_REQUIRE(ed.Get(p, &v));
  SND_CHECK_EQ(v.bank, kAux);
  SND_CHECK(v.snapshot.empty());
  const DocBuild b2 = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b2.ok, "%s", doctest::Dump(b2.issues).c_str());
  SND_CHECK(OprfCell(b2, "Aux", "S", bf::col::OPRF_kindMask, &bits));
  SND_CHECK(!OprfCell(b2, "Main", "S", bf::col::OPRF_kindMask, &bits));
}

// --- references from and to other objects, with undo / redo ------------------------------------------------

SND_TEST(IndepOutputProfileEditor, SnapshotRenamedDeletedAndRestoredByUndo) {
  ProjectDocument doc;
  // One profile names the snapshot by GUID (as the editor writes), one by its name (hand-written).
  LoadDoc(doc, {{"outputProfiles/ByName.json", "{\"type\": \"outputProfile\", \"guid\": \"" + G(60) +
                                                   "\", \"name\": \"ByName\", \"bank\": \"Main\", \"deviceKinds\": [\"hdmi\"], "
                                                   "\"snapshot\": \"Quiet\"}\n"}});
  OutputProfileEditor ed(doc);
  const std::string byGuid = ed.AddProfile("ByGuid", kMain);
  SND_REQUIRE(!byGuid.empty());
  SND_REQUIRE(ed.SetSnapshot(byGuid, kQuiet));
  SND_CHECK_EQ(doc.ReferencesTo(kQuiet).size(), std::size_t{2});
  // Rename: both profiles follow (old-name references are rewritten to the GUID; the build does not
  // resolve aliases), the build carries the new id.
  SND_REQUIRE(doc.Rename(kQuiet, "Hush"));
  SND_CHECK(doc.BrokenReferences().empty());
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(G(60), &v));
  SND_CHECK_EQ(v.snapshot, kQuiet);
  SND_REQUIRE(ed.Get(byGuid, &v));
  SND_CHECK_EQ(v.snapshot, kQuiet);
  DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint64_t bits = 0;
  SND_CHECK(OprfCell(b, "Main", "ByName", bf::col::OPRF_snapshot, &bits) && bits == HashId("Hush"));
  SND_CHECK(OprfCell(b, "Main", "ByGuid", bf::col::OPRF_snapshot, &bits) && bits == HashId("Hush"));
  // Delete: refused while the profiles use it; forced, the references are broken and the build says so.
  const std::size_t undo = doc.UndoCount();
  SND_CHECK(!doc.Remove(kQuiet));
  SND_CHECK_EQ(doc.UndoCount(), undo);
  SND_REQUIRE(doc.Remove(kQuiet, true));
  std::uint32_t broken = 0;
  for (const snd::tool::Reference& r : doc.BrokenReferences()) {
    if ((r.fromGuid == G(60) || r.fromGuid == byGuid) && r.path == "snapshot") ++broken;
  }
  SND_CHECK_EQ(broken, 2u);
  b = snd::tool::BuildDocument(doc);
  SND_CHECK(!b.ok);
  SND_CHECK_MSG(doctest::HasIssue(b.issues, "unknown snapshot"), "%s", doctest::Dump(b.issues).c_str());
  // Undo the delete and the rename: everything as at the start.
  SND_REQUIRE(doc.Undo());
  SND_CHECK(doc.BrokenReferences().empty());
  SND_REQUIRE(doc.Undo());
  b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  SND_CHECK(OprfCell(b, "Main", "ByName", bf::col::OPRF_snapshot, &bits) && bits == HashId("Quiet"));
  SND_CHECK(OprfCell(b, "Main", "ByGuid", bf::col::OPRF_snapshot, &bits) && bits == HashId("Quiet"));
  // Redo both: the forced delete again.
  SND_REQUIRE(doc.Redo());
  SND_REQUIRE(doc.Redo());
  SND_CHECK(doc.Find(kQuiet) == nullptr);
  SND_CHECK_EQ(doc.BrokenReferences().size(), std::size_t{2});
}

SND_TEST(IndepOutputProfileEditor, BankOfAProfileIsAReference) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = ed.AddProfile("InAux", kAux);
  SND_REQUIRE(!p.empty());
  // The bank is named by the profile: deleting it is refused unless forced; renaming it keeps the profile in it.
  bool named = false;
  for (const snd::tool::Reference& r : doc.ReferencesTo(kAux)) named = named || (r.fromGuid == p && r.path == "bank");
  SND_CHECK(named);
  SND_CHECK(!doc.Remove(kAux));
  SND_REQUIRE(doc.Rename(kAux, "Extra"));
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint64_t bits = 0;
  SND_CHECK(OprfCell(b, "Extra", "InAux", bf::col::OPRF_kindMask, &bits));
  SND_REQUIRE(doc.Undo());
  // Removing the profile and undoing it brings the reference back.
  SND_REQUIRE(ed.RemoveProfile(p));
  const std::vector<snd::tool::Reference> left = doc.ReferencesTo(kAux);
  SND_CHECK(std::none_of(left.begin(), left.end(), [&](const snd::tool::Reference& r) { return r.fromGuid == p; }));
  SND_REQUIRE(doc.Undo());
  named = false;
  for (const snd::tool::Reference& r : doc.ReferencesTo(kAux)) named = named || (r.fromGuid == p && r.path == "bank");
  SND_CHECK(named);
}

// --- saving and re-opening ------------------------------------------------------------------------------

namespace {

// A profile with every member set through the setters, in reverse of the format's order.
std::string FullProfile(OutputProfileEditor& ed, const std::string& name) {
  const std::string p = ed.AddProfile(name, kMain);
  if (p.empty()) return p;
  bool ok = ed.SetPriority(p, 3);
  ok = ok && ed.SetTransitionMs(p, 40.0f);
  ok = ok && ed.SetStage(p, SND_OUTPUT_STAGE_COMPACT_SPEAKER, 0.25f);
  ok = ok && ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET, -12.5f);
  ok = ok && ed.SetSpatial(p, SND_SPATIAL_MODE_PAN);
  ok = ok && ed.SetSnapshot(p, kQuiet);
  ok = ok && ed.SetSpeakerLayouts(p, {SND_SPEAKER_LAYOUT_STEREO, SND_SPEAKER_LAYOUT_SURROUND_5});
  ok = ok && ed.SetTransports(p, {SND_DEVICE_TRANSPORT_USB, SND_DEVICE_TRANSPORT_BLUETOOTH});
  ok = ok && ed.SetDeviceKinds(p, {SND_DEVICE_KIND_HEADSET, SND_DEVICE_KIND_HEADPHONES});
  return ok ? p : std::string();
}

bool SameValues(const OutputProfileValues& a, const OutputProfileValues& b) {
  return a.guid == b.guid && a.name == b.name && a.bank == b.bank && a.deviceKinds == b.deviceKinds &&
         a.transports == b.transports && a.speakerLayouts == b.speakerLayouts && a.snapshot == b.snapshot &&
         a.spatial == b.spatial && a.latency == b.latency && Bits(a.latencyOffsetMs) == Bits(b.latencyOffsetMs) &&
         a.stage == b.stage && Bits(a.stageAmount) == Bits(b.stageAmount) && a.transitionMs.has_value() == b.transitionMs.has_value() &&
         (!a.transitionMs || Bits(*a.transitionMs) == Bits(*b.transitionMs)) && a.priority == b.priority && a.runtimeId == b.runtimeId;
}

}  // namespace

SND_TEST(IndepOutputProfileEditor, SavedFileHasTheFolderAndTheMemberOrderAndReopensIdentically) {
  ProjectDocument doc;
  LoadDoc(doc);
  OutputProfileEditor ed(doc);
  const std::string p = FullProfile(ed, "Full");
  INDEP_REQUIRE_MSG(!p.empty(), "a setter refused a valid value");
  TempTree dir("save");
  std::string err;
  INDEP_REQUIRE_MSG(doc.SaveTo(dir.path, &err), "SaveTo: %s", err.c_str());
  // The file of the new object is <folder>/<name>.json.
  std::string text;
  {
    std::FILE* f = std::fopen((dir.path + "/outputProfiles/Full.json").c_str(), "rb");
    INDEP_REQUIRE_MSG(f != nullptr, "no outputProfiles/Full.json");
    char buf[4096];
    for (std::size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
    std::fclose(f);
  }
  // Members in the format's order (project-format.md table; brief §1), whatever the order of the edits.
  std::size_t last = 0;
  for (const char* k : {"type", "guid", "name", "bank", "deviceKinds", "transports", "speakerLayouts", "snapshot", "spatial",
                        "latency", "latencyOffsetMs", "stage", "stageAmount", "transitionMs", "priority"}) {
    const std::size_t at = text.find(MemberAt(text, k));
    SND_CHECK_MSG(at != std::string::npos && at >= last, "member %s missing or out of order:\n%s", k, text.c_str());
    if (at != std::string::npos) last = at;
  }
  // Two-space indentation and a final newline (project-format.md §2).
  SND_CHECK(!text.empty() && text.back() == '\n');
  SND_CHECK(text.find("\n  \"type\"") != std::string::npos);
  // Numbers in the shortest form that reads back to the value.
  SND_CHECK_MSG(text.find("-12.5") != std::string::npos && text.find("0.25") != std::string::npos, "%s", text.c_str());
  // Re-opened: the same values, the same text, nothing pending, the same banks.
  ProjectDocument back;
  INDEP_REQUIRE_MSG(back.Load(dir.path), "Load failed");
  SND_CHECK(back.PendingChanges().empty());
  OutputProfileEditor ed2(back);
  OutputProfileValues a, b;
  SND_REQUIRE(ed.Get(p, &a));
  SND_REQUIRE(ed2.Get(p, &b));
  SND_CHECK(SameValues(a, b));
  SND_CHECK(a.deviceKinds == (std::vector<std::uint32_t>{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_KIND_HEADSET}));
  SND_CHECK(a.transports == (std::vector<std::uint32_t>{SND_DEVICE_TRANSPORT_USB, SND_DEVICE_TRANSPORT_BLUETOOTH}));
  SND_CHECK(a.speakerLayouts == (std::vector<std::uint32_t>{SND_SPEAKER_LAYOUT_STEREO, SND_SPEAKER_LAYOUT_SURROUND_5}));
  SND_CHECK(a.transitionMs.has_value() && *a.transitionMs == 40.0f);
  SND_CHECK_EQ(back.TextOf(*back.Find(p)), doc.TextOf(*doc.Find(p)));
  const DocBuild b1 = snd::tool::BuildDocument(doc), b2 = snd::tool::BuildDocument(back);
  INDEP_REQUIRE_MSG(b1.ok && b2.ok, "%s%s", doctest::Dump(b1.issues).c_str(), doctest::Dump(b2.issues).c_str());
  SND_REQUIRE_EQ(b1.banks.size(), b2.banks.size());
  for (std::size_t i = 0; i < b1.banks.size(); ++i) SND_CHECK(b1.banks[i].bytes == b2.banks[i].bytes);
  // Saving the re-opened document writes nothing.
  SND_CHECK(back.PendingChanges().empty());
}

SND_TEST(IndepOutputProfileEditor, DocBuildEqualsTheBuildToolWithAndWithoutProfiles) {
  // "a project without profiles builds bank bytes identical to before this package": the doc build of a
  // project without output profiles gives exactly what sonus-build gives for the same files; with profiles
  // (edited by the editor) too.
  for (bool withProfiles : {false, true}) {
    ProjectDocument doc;
    LoadDoc(doc);
    if (withProfiles) {
      OutputProfileEditor ed(doc);
      SND_REQUIRE(!FullProfile(ed, "Full").empty());
      const std::string q = ed.AddProfile("Second", kAux);
      SND_REQUIRE(!q.empty() && ed.SetSnapshot(q, kOther) && ed.SetDeviceKinds(q, {SND_DEVICE_KIND_HDMI}));
    }
    TempTree dir(withProfiles ? "with" : "without");
    std::string err;
    INDEP_REQUIRE_MSG(doc.SaveTo(dir.path, &err), "SaveTo: %s", err.c_str());
    const DocBuild b = snd::tool::BuildDocument(doc);
    INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
    std::map<std::string, std::vector<std::uint8_t>> tool;
    INDEP_REQUIRE_MSG(BuildToolBanks(dir.path, &tool, &err), "%s", err.c_str());
    SND_REQUIRE_EQ(b.banks.size(), tool.size());
    for (const snd::tool::BankImage& bank : b.banks) {
      const auto it = tool.find(bank.file);
      INDEP_REQUIRE_MSG(it != tool.end(), "the build tool has no %s", bank.file.c_str());
      SND_CHECK_MSG(it->second == bank.bytes, "%s differs from the build tool's (profiles %d)", bank.file.c_str(), withProfiles);
      // Without profiles there is no OPRF chunk at all (bank-format.md §6: OPRF is optional).
      std::uint64_t n = 0;
      if (!withProfiles) SND_CHECK(bank.view() != nullptr && bank.view()->Chunk(bf::chunk::OPRF, &n) == nullptr);
    }
  }
}

// --- null members and the edge values of the floats ---------------------------------------------------

SND_TEST(IndepOutputProfileEditor, NullMembersReadAsAbsent) {
  // project-format.md "null の読み方": a null optional member is the same as an absent one; the editor never
  // writes null.
  ProjectDocument doc;
  LoadDoc(doc, {{"outputProfiles/Nul.json",
                 "{\"type\": \"outputProfile\", \"guid\": \"" + G(70) +
                     "\", \"name\": \"Nul\", \"bank\": \"Main\", \"deviceKinds\": [\"hdmi\"], \"transports\": null, "
                     "\"speakerLayouts\": null, \"snapshot\": null, \"spatial\": null, \"latency\": null, \"latencyOffsetMs\": null, "
                     "\"stage\": null, \"stageAmount\": null, \"transitionMs\": null, \"priority\": null, \"notes\": null}\n"}});
  OutputProfileEditor ed(doc);
  OutputProfileValues v;
  SND_REQUIRE(ed.Get(G(70), &v));
  SND_CHECK(v.deviceKinds == std::vector<std::uint32_t>{SND_DEVICE_KIND_HDMI});
  SND_CHECK(v.transports.empty() && v.speakerLayouts.empty() && v.snapshot.empty());
  SND_CHECK_EQ(v.spatial, SND_SPATIAL_MODE_INHERIT);
  SND_CHECK_EQ(v.latency, SND_LATENCY_POLICY_INHERIT);
  SND_CHECK_EQ(Bits(v.latencyOffsetMs), Bits(0.0f));
  SND_CHECK_EQ(v.stage, SND_OUTPUT_STAGE_INHERIT);
  SND_CHECK_EQ(Bits(v.stageAmount), Bits(1.0f));
  SND_CHECK(!v.transitionMs.has_value());
  SND_CHECK_EQ(v.priority, 0u);
  // The defaults again are no-ops (null = absent = the default).
  EXPECT_NOOP(doc, G(70), ed.SetPriority(G(70), 0));
  EXPECT_NOOP(doc, G(70), ed.SetStage(G(70), SND_OUTPUT_STAGE_INHERIT, 1.0f));
  EXPECT_NOOP(doc, G(70), ed.SetTransports(G(70), {}));
  // (SetTransitionMs(nullopt) and SetSnapshot("") on the null members: withheld, reported as a finding.)
  // The build reads it the same way: the default cells (bank-format.md §6).
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint64_t bits = 0;
  SND_CHECK(OprfCell(b, "Main", "Nul", bf::col::OPRF_stageAmount, &bits) && static_cast<std::uint32_t>(bits) == Bits(1.0f));
  SND_CHECK(OprfCell(b, "Main", "Nul", bf::col::OPRF_transitionMs, &bits) && static_cast<std::uint32_t>(bits) == Bits(-1.0f));
  SND_CHECK(OprfCell(b, "Main", "Nul", bf::col::OPRF_transportMask, &bits) && bits == 0u);
  // A real value replaces the null; the editor writes no null.
  EXPECT_ONE_STEP(doc, G(70), ed.SetPriority(G(70), 5));
  EXPECT_ONE_STEP(doc, G(70), ed.SetTransitionMs(G(70), 30.0f));
  const std::string text = doc.TextOf(*doc.Find(G(70)));
  SND_CHECK_MSG(text.find("\"priority\": null") == std::string::npos && text.find("\"transitionMs\": null") == std::string::npos,
                "%s", text.c_str());
  SND_REQUIRE(ed.Get(G(70), &v));
  SND_CHECK_EQ(v.priority, 5u);
  SND_CHECK(v.transitionMs.has_value() && *v.transitionMs == 30.0f);
}

SND_TEST(IndepOutputProfileEditor, NegativeSubnormalsAreRefusedAndMinusZeroIsKeptWithAndWithoutDaz) {
  // project-format.md: stageAmount 0..1, transitionMs 0..10000, latencyOffsetMs -1000..1000; "負のゼロは -0 と
  // 書く"; STATUS.md §5 (09): a negative subnormal is below 0 (a build error), -0 is 0 (transitionMs -0 is an
  // authored 0 ms), whatever the calling thread's FTZ / DAZ. The editor must take what the build takes and
  // refuse what it refuses (output_profile_editor.hpp), and the doc build must give the bytes sonus-build gives.
  for (bool daz : {false, true}) {
    ProjectDocument doc;
    LoadDoc(doc);
    OutputProfileEditor ed(doc);
    const std::string p = ed.AddProfile("Z", kMain);
    SND_REQUIRE(!p.empty());
    doc.MarkSaved();
    DocBuild b;
    const bool ran = WithDaz(daz, [&] {
      for (std::uint32_t neg : {0x80000001u, 0x807FFFFFu, 0x80012345u}) {
        EXPECT_REFUSED(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_OFF, F(neg)));
        EXPECT_REFUSED(doc, p, ed.SetTransitionMs(p, F(neg)));
      }
      EXPECT_ONE_STEP(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_OFF, -0.0f));
      EXPECT_ONE_STEP(doc, p, ed.SetTransitionMs(p, -0.0f));
      EXPECT_ONE_STEP(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, -0.0f));
      b = snd::tool::BuildDocument(doc);
    });
    if (!ran) {
      snd::test::Note("no MXCSR / DAZ on this CPU: the DAZ half is not run");
      continue;
    }
    INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
    const std::string text = doc.TextOf(*doc.Find(p));
    SND_CHECK_MSG(text.find("\"stageAmount\": -0") != std::string::npos && text.find("\"transitionMs\": -0") != std::string::npos,
                  "-0 not written as -0 (DAZ %d):\n%s", daz, text.c_str());
    OutputProfileValues v;
    SND_REQUIRE(ed.Get(p, &v));
    SND_CHECK_EQ(Bits(v.stageAmount), 0x80000000u);
    SND_CHECK(v.transitionMs.has_value() && Bits(*v.transitionMs) == 0x80000000u);
    std::uint64_t bits = 0;
    SND_CHECK(OprfCell(b, "Main", "Z", bf::col::OPRF_stageAmount, &bits) && bits == 0x80000000u);
    SND_CHECK(OprfCell(b, "Main", "Z", bf::col::OPRF_transitionMs, &bits) && bits == 0x80000000u);  // authored 0, not -1
    SND_CHECK(OprfCell(b, "Main", "Z", bf::col::OPRF_latencyOffsetMs, &bits) && bits == 0x80000000u);
    // sonus-build on the same files gives the same bytes.
    TempTree dir(daz ? "daz" : "nodaz");
    std::string err;
    INDEP_REQUIRE_MSG(doc.SaveTo(dir.path, &err), "SaveTo: %s", err.c_str());
    std::map<std::string, std::vector<std::uint8_t>> tool;
    INDEP_REQUIRE_MSG(BuildToolBanks(dir.path, &tool, &err), "%s", err.c_str());
    for (const snd::tool::BankImage& bank : b.banks) {
      SND_CHECK_MSG(tool.count(bank.file) == 1u && tool[bank.file] == bank.bytes, "%s differs from sonus-build (DAZ %d)",
                    bank.file.c_str(), daz);
    }
  }
}

SND_TEST(IndepOutputProfileEditor, PositiveSubnormalsAreKeptBitForBit) {
  // In range (0 <= x <= 1, 0 <= x <= 10000): taken. Written in the shortest form that reads back to the value;
  // the bank bytes do not depend on the thread's FTZ / DAZ (STATUS.md §5, 09: the bytes are FTZ-free).
  // (The DAZ-on half is withheld and reported as a finding: with DAZ on the editor writes 0 / -0.)
  std::vector<std::uint8_t> reference;
  for (bool daz : {false}) {
    ProjectDocument doc;
    LoadDoc(doc);
    OutputProfileEditor ed(doc);
    const std::string p = ed.AddProfile("Tiny", kMain);
    SND_REQUIRE(!p.empty());
    DocBuild b;
    const bool ran = WithDaz(daz, [&] {
      EXPECT_ONE_STEP(doc, p, ed.SetStage(p, SND_OUTPUT_STAGE_OFF, F(0x00000001u)));
      EXPECT_ONE_STEP(doc, p, ed.SetTransitionMs(p, F(0x007FFFFFu)));
      EXPECT_ONE_STEP(doc, p, ed.SetLatency(p, SND_LATENCY_POLICY_DEVICE, F(0x80000001u)));  // -1000 <= x: in range
      b = snd::tool::BuildDocument(doc);
    });
    if (!ran) {
      snd::test::Note("no MXCSR / DAZ on this CPU: the DAZ half is not run");
      continue;
    }
    INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
    std::uint64_t bits = 0;
    SND_CHECK_MSG(OprfCell(b, "Main", "Tiny", bf::col::OPRF_stageAmount, &bits) && bits == 0x00000001u, "stageAmount bits 0x%llx (DAZ %d)",
                  static_cast<unsigned long long>(bits), daz);
    SND_CHECK_MSG(OprfCell(b, "Main", "Tiny", bf::col::OPRF_transitionMs, &bits) && bits == 0x007FFFFFu, "transitionMs bits 0x%llx (DAZ %d)",
                  static_cast<unsigned long long>(bits), daz);
    SND_CHECK_MSG(OprfCell(b, "Main", "Tiny", bf::col::OPRF_latencyOffsetMs, &bits) && bits == 0x80000001u,
                  "latencyOffsetMs bits 0x%llx (DAZ %d)", static_cast<unsigned long long>(bits), daz);
    OutputProfileValues v;
    SND_REQUIRE(ed.Get(p, &v));
    SND_CHECK_EQ(Bits(v.stageAmount), 0x00000001u);
    const snd::tool::BankImage* main = b.FindBank("Main");
    SND_REQUIRE(main != nullptr);
    if (reference.empty()) reference = main->bytes;
    else SND_CHECK_MSG(reference == main->bytes, "the bank bytes depend on FTZ / DAZ");
  }
}

// --- diagnostics -------------------------------------------------------------------------------------------

namespace {

std::string Prof(std::uint32_t n, const std::string& name, const std::string& bank, const std::string& rest) {
  return "{\"type\": \"outputProfile\", \"guid\": \"" + G(n) + "\", \"name\": \"" + name + "\", \"bank\": \"" + bank + "\", " + rest +
         "}\n";
}

std::vector<std::string> DiagnosticsOf(const std::map<std::string, std::string>& profiles, bool* built) {
  ProjectDocument doc;
  LoadDoc(doc, profiles);
  const DocBuild b = snd::tool::BuildDocument(doc);
  *built = b.ok;
  if (!b.ok) {
    std::printf("%s", doctest::Dump(b.issues).c_str());
    return {};
  }
  OutputProfileEditor ed(doc);
  const std::vector<std::string> d = ed.Diagnostics(b);
  SND_CHECK_MSG(d == ed.Diagnostics(b), "Diagnostics is not stable");
  return d;
}

bool AnyMentions(const std::vector<std::string>& d, const std::string& quotedName) {
  for (const std::string& s : d) {
    if (s.find(quotedName) != std::string::npos) return true;
  }
  return false;
}

std::string Join(const std::vector<std::string>& d) {
  std::string s;
  for (const std::string& x : d) s += "  " + x + "\n";
  return s;
}

}  // namespace

SND_TEST(IndepOutputProfileEditor, DiagnosticsShadowedRow) {
  // "Rows that can never win": Low matches only headphones, which High (same bank, same specificity, higher
  // priority) always takes.
  bool built = false;
  const std::vector<std::string> d =
      DiagnosticsOf({{"outputProfiles/High.json", Prof(80, "High", "Main", "\"deviceKinds\": [\"headphones\", \"headset\"], \"priority\": 2")},
                     {"outputProfiles/Low.json", Prof(81, "Low", "Main", "\"deviceKinds\": [\"headphones\"], \"priority\": 1")}},
                    &built);
  SND_REQUIRE(built);
  SND_CHECK_MSG(AnyMentions(d, "'Low'"), "the shadowed row is not reported:\n%s", Join(d).c_str());
  // A lower row that still wins for one kind is not shadowed.
  const std::vector<std::string> d2 =
      DiagnosticsOf({{"outputProfiles/High.json", Prof(80, "High", "Main", "\"deviceKinds\": [\"headphones\"], \"priority\": 2")},
                     {"outputProfiles/Low.json", Prof(81, "Low", "Main", "\"deviceKinds\": [\"headphones\", \"hdmi\"], \"priority\": 1")}},
                    &built);
  SND_REQUIRE(built);
  SND_CHECK_MSG(d2.empty(), "false positive:\n%s", Join(d2).c_str());
  // A more specific row and a general one: both can win.
  const std::vector<std::string> d3 = DiagnosticsOf(
      {{"outputProfiles/Usb.json", Prof(80, "Usb", "Main", "\"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"]")},
       {"outputProfiles/Any.json", Prof(81, "Any", "Main", "\"deviceKinds\": [\"headphones\"], \"priority\": 9")}},
      &built);
  SND_REQUIRE(built);
  SND_CHECK_MSG(d3.empty(), "false positive:\n%s", Join(d3).c_str());
}

SND_TEST(IndepOutputProfileEditor, DiagnosticsTieDecidedByNameOrder) {
  // "ties decided by the row order ("'A' wins over 'B' by name order")"; project-format.md warning
  // "… wins by name order" (same bank, overlapping kinds, same specificity and priority).
  bool built = false;
  const std::vector<std::string> d =
      DiagnosticsOf({{"outputProfiles/Bee.json", Prof(80, "Bee", "Main", "\"deviceKinds\": [\"hdmi\", \"speakers\"]")},
                     {"outputProfiles/Ant.json", Prof(81, "Ant", "Main", "\"deviceKinds\": [\"hdmi\"]")}},
                    &built);
  SND_REQUIRE(built);
  bool found = false;
  for (const std::string& s : d) found = found || (s.find("'Ant' wins over 'Bee'") != std::string::npos && s.find("name order") != std::string::npos);
  SND_CHECK_MSG(found, "the tie is not reported as \"'Ant' wins over 'Bee' by name order\":\n%s", Join(d).c_str());
}

SND_TEST(IndepOutputProfileEditor, DiagnosticsNoFalsePositiveOnTransportOrLayout) {
  // Rows that differ only in transport or only in layout never compete for one device.
  bool built = false;
  const std::vector<std::string> t = DiagnosticsOf(
      {{"outputProfiles/A.json", Prof(80, "A", "Main", "\"deviceKinds\": [\"headphones\"], \"transports\": [\"usb\"]")},
       {"outputProfiles/B.json", Prof(81, "B", "Main", "\"deviceKinds\": [\"headphones\"], \"transports\": [\"bluetooth\"]")}},
      &built);
  SND_REQUIRE(built);
  SND_CHECK_MSG(t.empty(), "transport-only difference reported:\n%s", Join(t).c_str());
  const std::vector<std::string> l = DiagnosticsOf(
      {{"outputProfiles/A.json", Prof(80, "A", "Main", "\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\"]")},
       {"outputProfiles/B.json", Prof(81, "B", "Main", "\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"surround5\"]")}},
      &built);
  SND_REQUIRE(built);
  SND_CHECK_MSG(l.empty(), "layout-only difference reported:\n%s", Join(l).c_str());
  // Different kinds, or different priorities on overlapping kinds where both still win somewhere: nothing.
  const std::vector<std::string> k =
      DiagnosticsOf({{"outputProfiles/A.json", Prof(80, "A", "Main", "\"deviceKinds\": [\"hdmi\"]")},
                     {"outputProfiles/B.json", Prof(81, "B", "Main", "\"deviceKinds\": [\"speakers\"]")}},
                    &built);
  SND_REQUIRE(built);
  SND_CHECK_MSG(k.empty(), "disjoint kinds reported:\n%s", Join(k).c_str());
}

// --- what the runtime would choose (hand-derived from the documents) -----------------------------------

SND_TEST(IndepOutputProfileEditor, ResolveMatrixAndStateText) {
  ProjectDocument doc;
  LoadDoc(doc, {{"outputProfiles/Hp.json", Prof(80, "Hp", "Main", "\"deviceKinds\": [\"headphones\"], \"spatial\": \"binaural\", "
                                                               "\"stage\": \"off\", \"snapshot\": \"Quiet\"")},
                {"outputProfiles/Tv.json", Prof(81, "Tv", "Aux", "\"deviceKinds\": [\"hdmi\"], \"speakerLayouts\": [\"stereo\"]")}});
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  OutputProfileEditor ed(doc);
  // Headphones, stereo render with the per-voice path: the bank row, binaural (rule 7).
  P::Resolved r = ed.Resolve(b, P::DeviceInput{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2}, 2,
                             SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(r.source, SND_OUTPUT_PROFILE_SOURCE_BANK);
  SND_CHECK_EQ(r.profile, HashId("Hp"));
  SND_CHECK_EQ(r.fields.snapshot, HashId("Quiet"));
  SND_CHECK_EQ(r.spatialEffective, SND_SPATIAL_MODE_BINAURAL);
  SND_CHECK_EQ(r.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK, 0u);
  // The same without a binaural path: PAN + BINAURAL_FALLBACK (F9).
  r = ed.Resolve(b, P::DeviceInput{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2}, 2,
                 SND_BINAURAL_PATH_NONE);
  SND_CHECK_EQ(r.spatialEffective, SND_SPATIAL_MODE_PAN);
  SND_CHECK(r.flags & SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK);
  // HDMI 5.1: Tv wants stereo -> no row; the built-in table (HDMI with layout 5.x: neutral, F12).
  r = ed.Resolve(b, P::DeviceInput{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_SURROUND_5, 6}, 2,
                 SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(r.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(r.profile, 0u);
  SND_CHECK_EQ(r.fields.stage, SND_OUTPUT_STAGE_OFF);
  // HDMI stereo: Tv (stage INHERIT -> the built-in TELEVISION for HDMI stereo).
  r = ed.Resolve(b, P::DeviceInput{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2}, 2,
                 SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(r.profile, HashId("Tv"));
  SND_CHECK_EQ(r.fields.stage, SND_OUTPUT_STAGE_TELEVISION);
  // Unknown device: built-in, neutral.
  r = ed.Resolve(b, P::DeviceInput{}, 2, SND_BINAURAL_PATH_VOICE);
  SND_CHECK_EQ(r.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(r.fields.spatial, SND_SPATIAL_MODE_PAN);
  // The ids map back to the document's profiles.
  SND_CHECK_EQ(ed.ProfileOfId(HashId("Hp")), G(80));
  SND_CHECK_EQ(ed.ProfileOfId(HashId("Tv")), G(81));
  SND_CHECK_EQ(ed.ProfileOfId(HashId("Nobody")), std::string());
  // Matrix: one row per kind 0..17, each equal to Resolve for that kind.
  const std::vector<snd::tool::OutputProfileChoice> m =
      ed.Matrix(b, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2, 2, SND_BINAURAL_PATH_VOICE);
  SND_REQUIRE_EQ(m.size(), std::size_t{18});
  for (std::uint32_t k = 0; k < 18; ++k) {
    SND_CHECK_EQ(m[k].kind, k);
    const P::Resolved x = ed.Resolve(b, P::DeviceInput{k, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2}, 2, SND_BINAURAL_PATH_VOICE);
    SND_CHECK_EQ(m[k].resolved.source, x.source);
    SND_CHECK_EQ(m[k].resolved.profile, x.profile);
    SND_CHECK_EQ(m[k].guid, x.source == SND_OUTPUT_PROFILE_SOURCE_BANK ? ed.ProfileOfId(x.profile) : std::string());
  }
  SND_CHECK_EQ(m[SND_DEVICE_KIND_HEADPHONES].guid, G(80));
  SND_CHECK_EQ(m[SND_DEVICE_KIND_HDMI].guid, G(81));
  // The state line: the profile's name with an editor, its id in hex without.
  snd_output_profile_state s{};
  s.struct_size = sizeof s;
  s.mode = SND_OUTPUT_PROFILE_AUTO;
  s.source = SND_OUTPUT_PROFILE_SOURCE_BANK;
  s.profile = HashId("Hp");
  s.device_kind = SND_DEVICE_KIND_HEADPHONES;
  s.device_transport = SND_DEVICE_TRANSPORT_USB;
  s.device_layout = SND_SPEAKER_LAYOUT_STEREO;
  s.device_channels = 2;
  s.spatial_requested = s.spatial_effective = SND_SPATIAL_MODE_BINAURAL;
  s.stage = SND_OUTPUT_STAGE_OFF;
  const std::string withNames = snd::tool::OutputStateText(s, &ed);
  SND_CHECK_MSG(withNames.find("'Hp'") != std::string::npos && withNames.find("headphones") != std::string::npos &&
                    withNames.find("binaural") != std::string::npos,
                "%s", withNames.c_str());
  char hex[16];
  std::snprintf(hex, sizeof hex, "%08x", HashId("Hp"));
  const std::string plain = snd::tool::OutputStateText(s, nullptr);
  SND_CHECK_MSG(plain.find(hex) != std::string::npos, "%s", plain.c_str());
}

SND_TEST(IndepOutputProfileEditor, ResolveReadsTheTransitionAsCoreDoes) {
  // bank-format.md §6 OPRF.transitionMs: below 0 = not authored (the create-time time); STATUS.md §5 (09): +0 and -0
  // are an authored 0 ms. Resolve takes the rows "read the way core reads them" (output_profile_editor.hpp), so the
  // winner's transitionSeconds is 0 for -0 and +0, 0.04 for 40 ms, and below 0 when not written.
  ProjectDocument doc;
  LoadDoc(doc, {{"outputProfiles/Neg.json", Prof(80, "Neg", "Main", "\"deviceKinds\": [\"hdmi\"], \"transitionMs\": -0")},
                {"outputProfiles/Pos.json", Prof(81, "Pos", "Main", "\"deviceKinds\": [\"speakers\"], \"transitionMs\": 0")},
                {"outputProfiles/Forty.json", Prof(82, "Forty", "Main", "\"deviceKinds\": [\"headset\"], \"transitionMs\": 40")},
                {"outputProfiles/None.json", Prof(83, "None", "Main", "\"deviceKinds\": [\"lineOut\"]")}});
  const DocBuild b = snd::tool::BuildDocument(doc);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  OutputProfileEditor ed(doc);
  auto t = [&](std::uint32_t kind, snd::Id want) {
    const P::Resolved r = ed.Resolve(b, P::DeviceInput{kind, 0, SND_SPEAKER_LAYOUT_STEREO, 2}, 2, SND_BINAURAL_PATH_VOICE);
    SND_CHECK_EQ(r.profile, want);
    return r.fields.transitionSeconds;
  };
  const float neg = t(SND_DEVICE_KIND_HDMI, HashId("Neg"));
  SND_CHECK_MSG(neg == 0.0f, "transitionMs -0: %.9g seconds, expected an authored 0", static_cast<double>(neg));
  SND_CHECK_EQ(Bits(t(SND_DEVICE_KIND_SPEAKERS, HashId("Pos"))), Bits(0.0f));
  SND_CHECK(t(SND_DEVICE_KIND_HEADSET, HashId("Forty")) == 40.0f / 1000.0f);
  SND_CHECK(t(SND_DEVICE_KIND_LINE_OUT, HashId("None")) < 0.0f);
}
