// Independent tests of WP-11 after the review fixes: the editor model (Candidates / Resolve / Matrix / Diagnostics
// with the registration order, language banks, core's float mode while the rows are read; the setters' same-value
// rule by the build's reading of a member) and buildtool's ToFloat.
//
// Written from the documents, not from the implementation or the implementer's / fixer's tests:
//  - tool/include/snd/tool/output_profile_editor.hpp ("`order` (bank ids, first registered first) is the
//    runtime's registration order: bankSerial = position + 1, and a bank not in it is not registered there (no
//    candidates). Empty `order`: the build order is assumed. Ties ... in different banks are decided by that
//    order (the later registered bank wins)"; "one image per bank (a language bank's variants share its id and
//    carry the same rows; the runtime registers one)"; "read the way core reads them ... in core's floating-point
//    mode (FTZ / DAZ on while the rows are read, as in RenderBlock: a subnormal quotient is 0)"; Diagnostics:
//    "ties across banks decided by the registration order ("'A' wins over 'B' by bank registration order"; the
//    loser is not called "never wins" for those)");
//  - STATUS.md §5 "11（オーサリングツール）の反証の結果" items 1, 2, 3, 5, 6, 8 (the tests each names);
//  - buildtool/include/snd/buildtool/float_conversion.hpp (ToFloat: round to nearest even, independent of
//    FTZ / DAZ; 1e-40 -> 0x000116C2);
//  - project-format.md ("priority 整数 0〜4294967295"; numbers "有限でない" are errors; language banks).
// Every comparison with the runtime uses a real core::System (core/test harness) with the built banks
// registered in the order under test.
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
#include <map>
#include <string>
#include <vector>

#include "doc_fixture.hpp"
#include "harness.hpp"
#include "snd/buildtool/float_conversion.hpp"
#include "snd/core/output_profile.hpp"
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
using doctest::G;
using snd::HashId;
using snd::Id;
using snd::tool::DocBuild;
using snd::tool::OutputProfileEditor;
using snd::tool::ProjectDocument;

float F(std::uint32_t bits) { return std::bit_cast<float>(bits); }
std::uint32_t Bits(float f) { return std::bit_cast<std::uint32_t>(f); }

// MXCSR modes: bit 6 DAZ, bit 15 FTZ. false when this CPU has none or the mode did not take.
enum class Fp { Off, Daz, Ftz, Both };
template <class Fn>
bool WithFp(Fp mode, Fn f) {
#if defined(INDEP_HAVE_MXCSR)
  const unsigned saved = _mm_getcsr();
  const unsigned bits = mode == Fp::Daz ? 0x0040u : mode == Fp::Ftz ? 0x8000u : mode == Fp::Both ? 0x8040u : 0u;
  _mm_setcsr(saved | bits);
  if (mode == Fp::Daz || mode == Fp::Both) {
    volatile float sub = F(0x80000001u);
    if (!(sub == 0.0f)) {
      _mm_setcsr(saved);
      return false;
    }
  }
  if (mode == Fp::Ftz) {
    volatile float tiny = 1e-30f;
    volatile float q = tiny * 1e-10f;  // 1e-40: a subnormal result, flushed by FTZ
    if (!(q == 0.0f)) {
      _mm_setcsr(saved);
      return false;
    }
  }
  f();
  _mm_setcsr(saved);
  return true;
#else
  if (mode != Fp::Off) return false;
  f();
  return true;
#endif
}

std::string Prof(std::uint32_t n, const std::string& name, const std::string& bank, const std::string& rest) {
  return "{\"type\": \"outputProfile\", \"guid\": \"" + G(n) + "\", \"name\": \"" + name + "\", \"bank\": \"" + bank +
         "\", " + rest + "}\n";
}

// Banks Main and Zed (no dependency between them), each with a snapshot on the master bus.
std::map<std::string, std::string> TwoBanks() {
  std::map<std::string, std::string> f;
  f["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(1) + "\", \"name\": \"Order\", \"formatVersion\": 1}\n";
  f["buses/Master.json"] = "{\"type\": \"bus\", \"guid\": \"" + G(2) + "\", \"name\": \"Master\", \"master\": true}\n";
  f["banks/Main.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(3) + "\", \"name\": \"Main\"}\n";
  f["banks/Zed.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(4) + "\", \"name\": \"Zed\"}\n";
  return f;
}

DocBuild BuildOf(ProjectDocument& doc, const std::map<std::string, std::string>& files) {
  doc.LoadFiles(files);
  doc.SetRandom(doctest::Counter{});
  return snd::tool::BuildDocument(doc);
}

snd_config SysConfig() {
  snd_config c = coretest::SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
  c.output_profile_transition_ms = 0.0f;
  c.max_binaural_voices = 8;
  return c;
}

snd_output_profile_state StateOf(snd::core::System* sys) {
  snd_output_profile_state s;
  std::memset(&s, 0, sizeof s);
  s.struct_size = sizeof s;
  sys->GetOutputProfileState(&s);
  return s;
}

// A real core: registers the build's banks named in `names` in that order (the first image of each name);
// `unloadAndReload` (if not empty) is then unloaded and loaded again (registered last).
struct Core {
  coretest::Harness h{SysConfig()};
  bool ok = true;
  std::map<std::string, snd_bank_handle> handles;
  bool Load(const DocBuild& b, const std::string& name, const std::string& path) {
    const snd::tool::BankImage* img = b.FindBank(name);
    if (img == nullptr) return false;
    h.fs.AddFile(path, img->bytes);
    const snd_bank_handle bh = h.sys->LoadBankAsync(path.c_str());
    for (int i = 0; i < 256 && h.sys->GetBankState(bh) != SND_BANK_STATE_LOADED; ++i) h.Step();
    handles[name] = bh;
    return h.sys->GetBankState(bh) == SND_BANK_STATE_LOADED;
  }
  bool Unload(const std::string& name) {
    const snd_bank_handle bh = handles[name];
    if (h.sys->UnloadBank(bh, SND_UNLOAD_STOP_AND_UNLOAD) != SND_OK) return false;
    for (int i = 0; i < 256 && h.sys->GetBankState(bh) != SND_BANK_STATE_UNLOADED; ++i) h.Step();
    return h.sys->GetBankState(bh) == SND_BANK_STATE_UNLOADED;
  }
  // The core's selection for `d` once it is applied and no switch runs (bounded).
  bool Select(const P::DeviceInput& d, snd_output_profile_state* s) {
    if (h.sys->SetOutputDevice(d) != SND_OK) return false;
    for (int i = 0; i < 64; ++i) {
      h.Step();
      *s = StateOf(h.sys);
      if (s->device_kind == d.kind && s->device_transport == d.transport && s->device_layout == d.layout &&
          s->device_channels == d.channels && (s->flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u)
        return true;
    }
    return false;
  }
};

std::vector<Id> Ids(std::initializer_list<const char*> names) {
  std::vector<Id> v;
  for (const char* n : names) v.push_back(HashId(n));
  return v;
}

const P::DeviceInput kHdmi{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2};
const P::DeviceInput kPhones{SND_DEVICE_KIND_HEADPHONES, SND_DEVICE_TRANSPORT_USB, SND_SPEAKER_LAYOUT_STEREO, 2};
const P::DeviceInput kSpeakers{SND_DEVICE_KIND_SPEAKERS, SND_DEVICE_TRANSPORT_ANALOG, SND_SPEAKER_LAYOUT_STEREO, 2};

std::string Join(const std::vector<std::string>& d) {
  std::string s;
  for (const std::string& x : d) s += "  " + x + "\n";
  return s;
}

}  // namespace

// --- registration order -------------------------------------------------------------------------------------

SND_TEST(IndepOutputProfileOrder, CrossBankTieFollowsTheRegistrationOrderLikeCore) {
  // A in Main and B in Zed match HDMI equally (same specificity, same priority): the later registered bank wins.
  // C (Main, headphones) and D (Zed, speakers) have no rival.
  std::map<std::string, std::string> f = TwoBanks();
  f["outputProfiles/A.json"] = Prof(10, "A", "Main", "\"deviceKinds\": [\"hdmi\"], \"stage\": \"television\"");
  f["outputProfiles/B.json"] = Prof(11, "B", "Zed", "\"deviceKinds\": [\"hdmi\"], \"stage\": \"off\"");
  f["outputProfiles/C.json"] = Prof(12, "C", "Main", "\"deviceKinds\": [\"headphones\"]");
  f["outputProfiles/D.json"] = Prof(13, "D", "Zed", "\"deviceKinds\": [\"speakers\"]");
  ProjectDocument doc;
  const DocBuild b = BuildOf(doc, f);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  OutputProfileEditor ed(doc);
  // Registration orders: Main then Zed, Zed then Main, and Main, Zed, then Main reloaded (registered last).
  struct Case {
    const char* what;
    std::vector<const char*> load;
    bool reloadMain;
    Id winner;
  } cases[] = {{"Main, Zed", {"Main", "Zed"}, false, HashId("B")},
               {"Zed, Main", {"Zed", "Main"}, false, HashId("A")},
               {"Main, Zed, Main reloaded", {"Main", "Zed"}, true, HashId("A")}};
  for (const Case& c : cases) {
    Core core;
    INDEP_REQUIRE_MSG(core.h.sys != nullptr, "no system");
    for (std::size_t i = 0; i < c.load.size(); ++i) {
      INDEP_REQUIRE_MSG(core.Load(b, c.load[i], std::string(c.load[i]) + ".sndb"), "%s: load %s", c.what, c.load[i]);
    }
    std::vector<Id> order;
    for (const char* n : c.load) order.push_back(HashId(n));
    if (c.reloadMain) {
      INDEP_REQUIRE_MSG(core.Unload("Main"), "%s: unload", c.what);
      INDEP_REQUIRE_MSG(core.Load(b, "Main", "Main.reload.sndb"), "%s: reload", c.what);
      order = Ids({"Zed", "Main"});  // a reload registers the bank again: it moves to the end
    }
    const snd::core::System::BinauralInfo bi = core.h.sys->GetBinauralInfo();
    for (const P::DeviceInput& d : {kHdmi, kPhones, kSpeakers}) {
      snd_output_profile_state s{};
      INDEP_REQUIRE_MSG(core.Select(d, &s), "%s: core did not take device %u", c.what, d.kind);
      const P::Resolved r = ed.Resolve(b, d, bi.renderChannels, bi.path, order);
      SND_CHECK_MSG(r.source == s.source && r.profile == s.profile && r.fields.stage == s.stage,
                    "%s, device %u: tool profile 0x%08x stage %u, core profile 0x%08x stage %u", c.what, d.kind, r.profile,
                    r.fields.stage, s.profile, s.stage);
    }
    SND_CHECK_EQ(ed.Resolve(b, kHdmi, bi.renderChannels, bi.path, order).profile, c.winner);
    // Matrix and Candidates follow the same order.
    const std::vector<snd::tool::OutputProfileChoice> m = ed.Matrix(b, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2,
                                                                    bi.renderChannels, bi.path, order);
    SND_REQUIRE_EQ(m.size(), std::size_t{18});
    SND_CHECK_EQ(m[SND_DEVICE_KIND_HDMI].resolved.profile, c.winner);
    for (const P::Candidate& x : OutputProfileEditor::Candidates(b, order)) {
      const Id bank = x.id == HashId("A") || x.id == HashId("C") ? HashId("Main") : HashId("Zed");
      const auto at = std::find(order.begin(), order.end(), bank);
      SND_CHECK_MSG(at != order.end() && x.bankSerial == static_cast<std::uint64_t>(at - order.begin()) + 1u,
                    "%s: candidate 0x%08x bankSerial %llu", c.what, x.id, static_cast<unsigned long long>(x.bankSerial));
    }
  }
  // An empty order is the build order: the same as passing the build's banks in build order.
  std::vector<Id> buildOrder;
  for (const snd::tool::BankImage& img : b.banks) buildOrder.push_back(img.bankId);
  SND_CHECK_EQ(ed.Resolve(b, kHdmi, 2, SND_BINAURAL_PATH_VOICE).profile,
               ed.Resolve(b, kHdmi, 2, SND_BINAURAL_PATH_VOICE, buildOrder).profile);
}

SND_TEST(IndepOutputProfileOrder, ABankNotInTheOrderOffersNothing) {
  std::map<std::string, std::string> f = TwoBanks();
  f["outputProfiles/A.json"] = Prof(10, "A", "Main", "\"deviceKinds\": [\"hdmi\"]");
  f["outputProfiles/D.json"] = Prof(13, "D", "Zed", "\"deviceKinds\": [\"speakers\"]");
  ProjectDocument doc;
  const DocBuild b = BuildOf(doc, f);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  OutputProfileEditor ed(doc);
  const std::vector<P::Candidate> c = OutputProfileEditor::Candidates(b, Ids({"Main"}));
  SND_REQUIRE_EQ(c.size(), std::size_t{1});
  SND_CHECK_EQ(c[0].id, HashId("A"));
  SND_CHECK_EQ(c[0].bankSerial, 1u);
  // Only Main registered in core: the speakers get the built-in profile, like the tool says.
  Core core;
  SND_REQUIRE(core.Load(b, "Main", "Main.sndb"));
  snd_output_profile_state s{};
  SND_REQUIRE(core.Select(kSpeakers, &s));
  const snd::core::System::BinauralInfo bi = core.h.sys->GetBinauralInfo();
  const P::Resolved r = ed.Resolve(b, kSpeakers, bi.renderChannels, bi.path, Ids({"Main"}));
  SND_CHECK_EQ(r.source, SND_OUTPUT_PROFILE_SOURCE_BUILTIN);
  SND_CHECK_EQ(r.source, s.source);
  SND_CHECK_EQ(r.profile, s.profile);
  // An order naming no bank of the build: nothing at all.
  SND_CHECK(OutputProfileEditor::Candidates(b, Ids({"Elsewhere"})).empty());
}

SND_TEST(IndepOutputProfileOrder, DiagnosticsNameTheRegistrationOrderForCrossBankTies) {
  std::map<std::string, std::string> f = TwoBanks();
  f["outputProfiles/A.json"] = Prof(10, "A", "Main", "\"deviceKinds\": [\"hdmi\"]");
  f["outputProfiles/B.json"] = Prof(11, "B", "Zed", "\"deviceKinds\": [\"hdmi\"]");
  ProjectDocument doc;
  const DocBuild b = BuildOf(doc, f);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  OutputProfileEditor ed(doc);
  struct Case {
    std::vector<Id> order;
    const char* winner;
    const char* loser;
  } cases[] = {{Ids({"Main", "Zed"}), "B", "A"}, {Ids({"Zed", "Main"}), "A", "B"}};
  for (const Case& c : cases) {
    const std::vector<std::string> d = ed.Diagnostics(b, c.order);
    const std::string want = std::string("'") + c.winner + "' wins over '" + c.loser + "' by bank registration order";
    bool found = false, neverWins = false;
    for (const std::string& s : d) {
      found = found || s.find(want) != std::string::npos;
      if (s.find(std::string("'") + c.loser + "'") != std::string::npos && s.find("never") != std::string::npos) neverWins = true;
    }
    SND_CHECK_MSG(found, "missing \"%s\":\n%s", want.c_str(), Join(d).c_str());
    SND_CHECK_MSG(!neverWins, "the loser of a cross-bank tie is called never winning:\n%s", Join(d).c_str());
    SND_CHECK_MSG(std::none_of(d.begin(), d.end(), [](const std::string& s) { return s.find("name order") != std::string::npos; }),
                  "a cross-bank tie described as a name-order tie:\n%s", Join(d).c_str());
  }
  // The default (empty) order is the build order.
  std::vector<Id> buildOrder;
  for (const snd::tool::BankImage& img : b.banks) buildOrder.push_back(img.bankId);
  // (Only the findings are compared: the text may say whether the order was assumed or given.)
  auto heads = [](const std::vector<std::string>& d) {
    std::vector<std::string> h;
    for (const std::string& x : d) h.push_back(x.substr(0, x.find(" (")));
    return h;
  };
  SND_CHECK_MSG(heads(ed.Diagnostics(b)) == heads(ed.Diagnostics(b, buildOrder)), "default:\n%sbuild order:\n%s",
                Join(ed.Diagnostics(b)).c_str(), Join(ed.Diagnostics(b, buildOrder)).c_str());
}

SND_TEST(IndepOutputProfileOrder, LanguageVariantsOfABankAreOneImage) {
  // project-format.md: a language bank is written once per language with the same bankId; the runtime registers
  // one of them, so its rows are offered once.
  std::map<std::string, std::string> f = TwoBanks();
  f["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(1) +
                      "\", \"name\": \"Order\", \"formatVersion\": 1, \"languages\": [\"ja\", \"en\"]}\n";
  f["banks/Voice.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(5) + "\", \"name\": \"Voice\", \"language\": true}\n";
  f["outputProfiles/V.json"] = Prof(14, "V", "Voice", "\"deviceKinds\": [\"hdmi\"], \"priority\": 3");
  f["outputProfiles/W.json"] = Prof(15, "W", "Voice", "\"deviceKinds\": [\"speakers\"]");
  f["outputProfiles/A.json"] = Prof(10, "A", "Main", "\"deviceKinds\": [\"hdmi\"]");
  ProjectDocument doc;
  const DocBuild b = BuildOf(doc, f);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  std::uint32_t voiceImages = 0;
  for (const snd::tool::BankImage& img : b.banks) voiceImages += img.bankId == HashId("Voice") ? 1u : 0u;
  INDEP_REQUIRE_MSG(voiceImages >= 2u, "the build made %u images of the language bank", voiceImages);
  for (const std::vector<Id>& order : {std::vector<Id>{}, Ids({"Main", "Voice", "Zed"})}) {
    const std::vector<P::Candidate> c = OutputProfileEditor::Candidates(b, order);
    std::uint32_t v = 0, w = 0;
    for (const P::Candidate& x : c) {
      v += x.id == HashId("V") ? 1u : 0u;
      w += x.id == HashId("W") ? 1u : 0u;
    }
    SND_CHECK_MSG(v == 1u && w == 1u, "rows of the language bank offered %u / %u times (order of %zu)", v, w, order.size());
    SND_CHECK_EQ(c.size(), std::size_t{3});
  }
  // No duplicate-row tie is reported for the language variants.
  OutputProfileEditor ed(doc);
  const std::vector<std::string> d = ed.Diagnostics(b, Ids({"Main", "Voice", "Zed"}));
  SND_CHECK_MSG(std::none_of(d.begin(), d.end(), [](const std::string& s) { return s.find("'V' wins over 'V'") != std::string::npos; }),
                "%s", Join(d).c_str());
  // And the runtime with one variant registered agrees.
  Core core;
  SND_REQUIRE(core.Load(b, "Main", "Main.sndb"));
  const snd::tool::BankImage* voice = nullptr;
  for (const snd::tool::BankImage& img : b.banks) {
    if (img.bankId == HashId("Voice") && voice == nullptr) voice = &img;
  }
  SND_REQUIRE(voice != nullptr);
  core.h.fs.AddFile("Voice.sndb", voice->bytes);
  const snd_bank_handle vh = core.h.sys->LoadBankAsync("Voice.sndb");
  for (int i = 0; i < 256 && core.h.sys->GetBankState(vh) != SND_BANK_STATE_LOADED; ++i) core.h.Step();
  SND_REQUIRE(core.h.sys->GetBankState(vh) == SND_BANK_STATE_LOADED);
  const snd::core::System::BinauralInfo bi = core.h.sys->GetBinauralInfo();
  for (const P::DeviceInput& dev : {kHdmi, kSpeakers}) {
    snd_output_profile_state s{};
    SND_REQUIRE(core.Select(dev, &s));
    const P::Resolved r = ed.Resolve(b, dev, bi.renderChannels, bi.path, Ids({"Main", "Voice"}));
    SND_CHECK_MSG(r.profile == s.profile && r.source == s.source, "device %u: tool 0x%08x core 0x%08x", dev.kind, r.profile, s.profile);
  }
}

// --- core's float mode while the rows are read ---------------------------------------------------------------

SND_TEST(IndepOutputProfileOrder, TinyOffsetsAreReadInCoresFloatModeWhateverTheCallerHas) {
  // latencyOffsetMs 1e-36 ms is 1e-39 s: a subnormal quotient, 0 under core's FTZ. -1e-40 ms is a subnormal
  // input: -0 under DAZ. The tool's answer equals core's whatever the calling thread's mode is.
  std::map<std::string, std::string> f = TwoBanks();
  f["outputProfiles/Pos.json"] = Prof(10, "Pos", "Main", "\"deviceKinds\": [\"hdmi\"], \"latency\": \"offsetOnly\", \"latencyOffsetMs\": 1e-36");
  f["outputProfiles/Neg.json"] = Prof(11, "Neg", "Main", "\"deviceKinds\": [\"speakers\"], \"latency\": \"offsetOnly\", \"latencyOffsetMs\": -1e-40");
  f["outputProfiles/Big.json"] = Prof(12, "Big", "Main", "\"deviceKinds\": [\"headphones\"], \"latency\": \"offsetOnly\", \"latencyOffsetMs\": 12.5");
  ProjectDocument doc;
  const DocBuild b = BuildOf(doc, f);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  OutputProfileEditor ed(doc);
  Core core;
  SND_REQUIRE(core.Load(b, "Main", "Main.sndb"));
  const snd::core::System::BinauralInfo bi = core.h.sys->GetBinauralInfo();
  for (const P::DeviceInput& d : {kHdmi, kSpeakers, kPhones}) {
    snd_output_profile_state s{};
    SND_REQUIRE(core.Select(d, &s));
    for (Fp mode : {Fp::Off, Fp::Daz, Fp::Ftz, Fp::Both}) {
      P::Resolved r{};
      if (!WithFp(mode, [&] { r = ed.Resolve(b, d, bi.renderChannels, bi.path); })) continue;
      // The state is "profile offset + player offset" (a double sum: -0 + 0 is +0), so it is compared by value.
      SND_CHECK_MSG(static_cast<double>(r.fields.latencyOffsetSeconds) == s.latency_offset_seconds,
                    "device %u, mode %d: tool offset 0x%08x, core %.9g", d.kind, static_cast<int>(mode), Bits(r.fields.latencyOffsetSeconds),
                    s.latency_offset_seconds);
    }
  }
  // From the documents: the 1e-39 s quotient is 0 (core's FTZ), 12.5 ms is 0.0125 s.
  const P::Resolved pos = ed.Resolve(b, kHdmi, 2, SND_BINAURAL_PATH_VOICE);
  SND_CHECK(pos.fields.latencyOffsetSeconds == 0.0f);
  SND_CHECK_EQ(Bits(ed.Resolve(b, kPhones, 2, SND_BINAURAL_PATH_VOICE).fields.latencyOffsetSeconds), Bits(12.5f / 1000.0f));
  // -1e-40 ms is a subnormal input: DAZ reads it as -0, and -0 / 1000 is -0.
  SND_CHECK_EQ(Bits(ed.Resolve(b, kSpeakers, 2, SND_BINAURAL_PATH_VOICE).fields.latencyOffsetSeconds), 0x80000000u);
}

// --- the setters' same-value rule follows the build's reading ------------------------------------------------

namespace {

std::map<std::string, std::string> OneProfile(const std::string& rest) {
  std::map<std::string, std::string> f = TwoBanks();
  f["outputProfiles/P.json"] = Prof(20, "P", "Main", "\"deviceKinds\": [\"hdmi\"], " + rest);
  return f;
}

struct Steps {
  std::size_t undo = 0;
  std::string text;
};
Steps StepsOf(const ProjectDocument& doc) { return Steps{doc.UndoCount(), doc.TextOf(*doc.Find(G(20)))}; }

}  // namespace

SND_TEST(IndepOutputProfileOrder, PriorityLiteralsTheBuildRefusesAreReplacedInOneStep) {
  // project-format.md: priority is an integer 0..4294967295; "-0", "1e3", "5.0", "1e400" are not what the build
  // takes (STATUS.md §5, 11 item 6). Setting a value replaces such a literal in one undo step and the project
  // builds; setting it again is then a no-op.
  struct Case {
    const char* literal;
    std::uint32_t set;
  } cases[] = {{"-0", 0}, {"1e3", 1000}, {"5.0", 5}, {"1e400", 7}, {"-0", 3}};
  for (const Case& c : cases) {
    ProjectDocument doc;
    const DocBuild before = BuildOf(doc, OneProfile(std::string("\"priority\": ") + c.literal));
    SND_CHECK_MSG(!before.ok, "the build takes priority %s (the test's premise)", c.literal);
    OutputProfileEditor ed(doc);
    const Steps s0 = StepsOf(doc);
    SND_CHECK_MSG(ed.SetPriority(G(20), c.set), "priority %s -> %u refused", c.literal, c.set);
    const Steps s1 = StepsOf(doc);
    SND_CHECK_MSG(s1.undo == s0.undo + 1u, "priority %s -> %u: %zu undo steps", c.literal, c.set, s1.undo - s0.undo);
    SND_CHECK_MSG(s1.text != s0.text, "priority %s -> %u: the literal stayed", c.literal, c.set);
    const DocBuild after = snd::tool::BuildDocument(doc);
    SND_CHECK_MSG(after.ok, "priority %s -> %u: still refused:\n%s", c.literal, c.set, doctest::Dump(after.issues).c_str());
    snd::tool::OutputProfileValues v;
    SND_REQUIRE(ed.Get(G(20), &v));
    SND_CHECK_EQ(v.priority, c.set);
    SND_CHECK(ed.SetPriority(G(20), c.set));
    SND_CHECK_EQ(doc.UndoCount(), s1.undo);
    // One undo brings the literal back.
    SND_REQUIRE(doc.Undo());
    SND_CHECK_EQ(StepsOf(doc).text, s0.text);
  }
  // A literal the build takes is compared by value: "5" and SetPriority(5) are the same.
  ProjectDocument doc;
  const DocBuild ok = BuildOf(doc, OneProfile("\"priority\": 5"));
  SND_REQUIRE(ok.ok);
  OutputProfileEditor ed(doc);
  const Steps s0 = StepsOf(doc);
  SND_CHECK(ed.SetPriority(G(20), 5));
  SND_CHECK_EQ(StepsOf(doc).undo, s0.undo);
  SND_CHECK_EQ(StepsOf(doc).text, s0.text);
}

SND_TEST(IndepOutputProfileOrder, NonFiniteFloatLiteralsAreNeverTheSameValue) {
  // 1e400 / -1e400 read as infinite: not a number the build takes ("有限でない" is an error), so no setter value
  // is "the same" and the setter rewrites it (one step), after which the project builds.
  struct Case {
    const char* member;
    const char* literal;
  } cases[] = {{"stageAmount", "1e400"},     {"stageAmount", "-1e400"},  {"latencyOffsetMs", "1e400"},
               {"latencyOffsetMs", "-1e400"}, {"transitionMs", "1e400"}, {"transitionMs", "-1e400"}};
  for (const Case& c : cases) {
    ProjectDocument doc;
    const DocBuild before = BuildOf(doc, OneProfile(std::string("\"") + c.member + "\": " + c.literal));
    SND_CHECK_MSG(!before.ok, "the build takes %s %s (the test's premise)", c.member, c.literal);
    OutputProfileEditor ed(doc);
    const Steps s0 = StepsOf(doc);
    bool r = false;
    const std::string m = c.member;
    if (m == "stageAmount") r = ed.SetStage(G(20), SND_OUTPUT_STAGE_INHERIT, 1.0f);           // 1 = the default
    if (m == "latencyOffsetMs") r = ed.SetLatency(G(20), SND_LATENCY_POLICY_INHERIT, 0.0f);   // 0 = the default
    if (m == "transitionMs") r = ed.SetTransitionMs(G(20), 10000.0f);                          // the range end
    SND_CHECK_MSG(r, "%s %s: refused", c.member, c.literal);
    const Steps s1 = StepsOf(doc);
    SND_CHECK_MSG(s1.undo == s0.undo + 1u && s1.text != s0.text, "%s %s: not rewritten (%zu steps)", c.member, c.literal,
                  s1.undo - s0.undo);
    const DocBuild after = snd::tool::BuildDocument(doc);
    SND_CHECK_MSG(after.ok, "%s %s: still refused:\n%s", c.member, c.literal, doctest::Dump(after.issues).c_str());
  }
}

// --- DAZ only / FTZ only (STATUS.md §5, 11 item 3) ---------------------------------------------------------------

SND_TEST(IndepOutputProfileOrder, SettersWriteTheBitsWithOnlyDazOrOnlyFtz) {
  for (Fp mode : {Fp::Daz, Fp::Ftz}) {
    for (std::uint32_t bits : {0x00000001u, 0x80000001u, 0x000116C2u}) {
      ProjectDocument doc;
      const DocBuild b0 = BuildOf(doc, OneProfile("\"stage\": \"off\""));
      SND_REQUIRE(b0.ok);
      OutputProfileEditor ed(doc);
      DocBuild b;
      bool set = false;
      // latencyOffsetMs takes the negative one too (-1000 <= x); stageAmount only the positive ones.
      const bool ran = WithFp(mode, [&] {
        set = ed.SetLatency(G(20), SND_LATENCY_POLICY_OFFSET_ONLY, F(bits));
        if ((bits & 0x80000000u) == 0u) set = set && ed.SetStage(G(20), SND_OUTPUT_STAGE_OFF, F(bits));
        b = snd::tool::BuildDocument(doc);
      });
      if (!ran) {
        snd::test::Note("this CPU has no separate DAZ / FTZ: not run");
        continue;
      }
      SND_CHECK_MSG(set, "mode %d bits 0x%08x refused", static_cast<int>(mode), bits);
      INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
      const snd::tool::BankImage* main = b.FindBank("Main");
      SND_REQUIRE(main != nullptr && main->view() != nullptr);
      const std::uint32_t row = main->view()->FindId(bf::chunk::OPRF, HashId("P"));
      std::uint64_t cell = 0;
      SND_CHECK(main->view()->Cell(bf::chunk::OPRF, bf::col::OPRF_latencyOffsetMs, row, &cell));
      SND_CHECK_MSG(static_cast<std::uint32_t>(cell) == bits, "mode %d: latencyOffsetMs 0x%08llx, wanted 0x%08x",
                    static_cast<int>(mode), static_cast<unsigned long long>(cell), bits);
      if ((bits & 0x80000000u) == 0u) {
        SND_CHECK(main->view()->Cell(bf::chunk::OPRF, bf::col::OPRF_stageAmount, row, &cell));
        SND_CHECK_MSG(static_cast<std::uint32_t>(cell) == bits, "mode %d: stageAmount 0x%08llx, wanted 0x%08x", static_cast<int>(mode),
                      static_cast<unsigned long long>(cell), bits);
      }
      snd::tool::OutputProfileValues v;
      bool got = false;
      WithFp(mode, [&] { got = ed.Get(G(20), &v); });
      SND_CHECK(got && Bits(v.latencyOffsetMs) == bits);
    }
  }
}

SND_TEST(IndepOutputProfileOrder, SettingZeroOverASubnormalWithFtzWrites) {
  // A document holding 1e-40 (stageAmount and latencyOffsetMs): setting 0 with only FTZ on is a change (the
  // document's value is the float 0x000116C2, not 0), one step each, and the bank then holds +0.
  ProjectDocument doc;
  const DocBuild b0 = BuildOf(doc, OneProfile("\"stage\": \"off\", \"stageAmount\": 1e-40, \"latency\": \"offsetOnly\", \"latencyOffsetMs\": 1e-40"));
  INDEP_REQUIRE_MSG(b0.ok, "%s", doctest::Dump(b0.issues).c_str());
  OutputProfileEditor ed(doc);
  const Steps s0 = StepsOf(doc);
  DocBuild b;
  bool a = false, l = false;
  if (!WithFp(Fp::Ftz, [&] {
        a = ed.SetStage(G(20), SND_OUTPUT_STAGE_OFF, 0.0f);
        l = ed.SetLatency(G(20), SND_LATENCY_POLICY_OFFSET_ONLY, 0.0f);
        b = snd::tool::BuildDocument(doc);
      })) {
    snd::test::Note("this CPU has no FTZ: not run");
    return;
  }
  SND_CHECK(a && l);
  SND_CHECK_MSG(StepsOf(doc).undo == s0.undo + 2u, "%zu steps, expected 2", StepsOf(doc).undo - s0.undo);
  INDEP_REQUIRE_MSG(b.ok, "%s", doctest::Dump(b.issues).c_str());
  const snd::tool::BankImage* main = b.FindBank("Main");
  SND_REQUIRE(main != nullptr && main->view() != nullptr);
  const std::uint32_t row = main->view()->FindId(bf::chunk::OPRF, HashId("P"));
  std::uint64_t cell = 1;
  SND_CHECK(main->view()->Cell(bf::chunk::OPRF, bf::col::OPRF_stageAmount, row, &cell) && cell == 0u);
  SND_CHECK(main->view()->Cell(bf::chunk::OPRF, bf::col::OPRF_latencyOffsetMs, row, &cell) && cell == 0u);
}

// --- buildtool ToFloat (float_conversion.hpp) ----------------------------------------------------------------------

SND_TEST(IndepOutputProfileOrder, ToFloatRoundsToNearestEvenWhateverTheFloatMode) {
  // Expected bits from the binary32 format (no conversion through libm): the smallest subnormal is 2^-149;
  // x = k * 2^-149 for k = 1e-40 / 2^-149 = 71362.38... -> 71362 = 0x116C2. Ties go to the even neighbour.
  struct Case {
    double x;
    std::uint32_t bits;
  } cases[] = {
      {1e-40, 0x000116C2u},
      {-1e-40, 0x800116C2u},
      {std::ldexp(1.0, -149), 0x00000001u},
      {std::ldexp(1.0, -150), 0x00000000u},                      // half of the smallest: tie to even (0)
      {std::ldexp(3.0, -150), 0x00000002u},                      // 1.5 units: tie to even (2)
      {std::ldexp(5.0, -151), 0x00000001u},                      // 1.25 units: nearest is 1
      {-std::ldexp(1.0, -150), 0x80000000u},                     // -half: -0
      {std::ldexp(1.0, -126), 0x00800000u},                      // FLT_MIN
      {std::ldexp(1.0, -126) - std::ldexp(1.0, -150), 0x00800000u},  // just below FLT_MIN, half a unit: rounds up (even)
      {std::ldexp(1.0, -1074), 0x00000000u},                     // a double subnormal: +0
      {-std::ldexp(1.0, -1074), 0x80000000u},
      {0.0, 0x00000000u},
      {-0.0, 0x80000000u},
      {1.0, 0x3F800000u},
      {10000.0, 0x461C4000u},
  };
  for (Fp mode : {Fp::Off, Fp::Daz, Fp::Ftz, Fp::Both}) {
    for (const Case& c : cases) {
      float f = 1.0f;
      if (!WithFp(mode, [&] { f = snd::buildtool::ToFloat(c.x); })) break;
      SND_CHECK_MSG(Bits(f) == c.bits, "ToFloat(%.17g) mode %d: 0x%08x, expected 0x%08x", c.x, static_cast<int>(mode), Bits(f), c.bits);
    }
  }
}
