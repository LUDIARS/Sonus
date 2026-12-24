// Independent tests of the fixes made after the final review (device-adaptive audio), tool part.
//
// Written from the decisions and the documents, before the fix or the fixer's tests were read:
//  - tooling-1 (STATUS.md 5): whether a document number "is the same value" is decided as the build reads it. A number
//    the build refuses is no value: setting the value it would round to rewrites it (one undo step, the canonical
//    text, a document that builds). A number the build takes stays as it is written. The ranges are those of
//    project-format.md "outputProfile" (latencyOffsetMs -1000..1000, stageAmount 0..1, transitionMs 0..10000), checked on
//    the double before it is narrowed (snd/buildtool/float_conversion.hpp), whatever the thread's FTZ / DAZ.
//  - tooling-2 (preview.hpp, the comment above AuditionRouter::Tick): "A query that cannot be sent (the client's send
//    queue is full, QueryOutput returns 0) leaves no query in flight, so an older answer is never taken for it". Here
//    the client's send queue has room for the OverrideOutput and for nothing after it, while an answer to an earlier
//    query that already looks like the command waits in the client.
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "indep_s7_live_fixture.hpp"
#include "snd/buildtool/float_conversion.hpp"
#include "snd/livelink/frame_stream.hpp"
#include "snd/platform/cpu.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"

#define INDEP_REQUIRE_MSG(cond, ...)                                       \
  do {                                                                     \
    if (!(cond)) {                                                         \
      ::snd::test::ReportFailureF(__FILE__, __LINE__, #cond, __VA_ARGS__); \
      return;                                                              \
    }                                                                      \
  } while (0)

namespace {

using namespace snd::tool;
using namespace ilive;
namespace P = snd::core::profile;
namespace bt = snd::buildtool;
using snd::HashId;

enum class Member { StageAmount, TransitionMs, LatencyOffsetMs };

struct NumberCase {
  Member member;
  std::string written;    // the number in the document
  float set;              // the value the editor is asked for
  const char* canonical;  // its shortest text
};

const char* NameOf(Member m) {
  return m == Member::StageAmount ? "stageAmount" : m == Member::TransitionMs ? "transitionMs" : "latencyOffsetMs";
}
std::uint32_t ColumnOf(Member m) {
  return m == Member::StageAmount    ? bf::col::OPRF_stageAmount
         : m == Member::TransitionMs ? bf::col::OPRF_transitionMs
                                     : bf::col::OPRF_latencyOffsetMs;
}
bool Set(OutputProfileEditor& ed, const std::string& p, Member m, float v) {
  if (m == Member::StageAmount) return ed.SetStage(p, SND_OUTPUT_STAGE_TELEVISION, v);
  if (m == Member::TransitionMs) return ed.SetTransitionMs(p, v);
  return ed.SetLatency(p, SND_LATENCY_POLICY_OFFSET_ONLY, v);
}

std::string Text(double x) {
  char b[64];
  std::snprintf(b, sizeof b, "%.17g", x);
  return b;
}

// One bank and one profile whose member is written as given.
void Load(ProjectDocument& doc, const NumberCase& c) {
  std::map<std::string, std::string> f;
  f["project.json"] = "{\"type\": \"project\", \"guid\": \"" + G(100) + "\", \"name\": \"Doc\", \"formatVersion\": 1}\n";
  f["banks/Main.json"] = "{\"type\": \"bank\", \"guid\": \"" + G(1) + "\", \"name\": \"Main\"}\n";
  f["buses/Master.json"] = "{\"type\": \"bus\", \"guid\": \"" + G(2) + "\", \"name\": \"Master\", \"master\": true}\n";
  f["outputProfiles/P.json"] = "{\"type\": \"outputProfile\", \"guid\": \"" + G(3) +
                               "\", \"name\": \"P\", \"bank\": \"Main\", \"deviceKinds\": [\"hdmi\"], \"latency\": \"offsetOnly\", "
                               "\"stage\": \"television\", \"" + NameOf(c.member) + "\": " + c.written + "}\n";
  doc.LoadFiles(f);
  doc.SetRandom(doctest::Counter{});
}

bool Cell(const DocBuild& b, Member m, std::uint32_t* bits) {
  const BankImage* bank = b.FindBank("Main");
  if (bank == nullptr || bank->view() == nullptr) return false;
  const std::uint32_t row = bank->view()->FindId(bf::chunk::OPRF, HashId("P"));
  std::uint64_t v = 0;
  if (row == bf::kNone || !bank->view()->Cell(bf::chunk::OPRF, ColumnOf(m), row, &v)) return false;
  *bits = static_cast<std::uint32_t>(v);
  return true;
}

// What OutputProfileEditor::Get shows for the member.
bool Shown(const OutputProfileEditor& ed, const std::string& p, Member m, std::uint32_t* bits) {
  OutputProfileValues v;
  if (!ed.Get(p, &v) || (m == Member::TransitionMs && !v.transitionMs.has_value())) return false;
  *bits = std::bit_cast<std::uint32_t>(m == Member::StageAmount    ? v.stageAmount
                                       : m == Member::TransitionMs ? *v.transitionMs
                                                                   : v.latencyOffsetMs);
  return true;
}
bool IsNanBits(std::uint32_t b) { return (b & 0x7FFFFFFFu) > 0x7F800000u; }

// `refused`: the build refuses the written number (checked), and the editor rewrites it; else it is kept. Get shows
// NaN for a refused number, else the float the build writes into the bank.
void CheckNumber(const NumberCase& c, bool refused, bool daz) {
  ProjectDocument doc;
  const std::string p = G(3);
  const std::string member = std::string("\"") + NameOf(c.member) + "\": ";
  const snd::platform::FpControl saved = snd::platform::SetFlushDenormals(daz);
  Load(doc, c);
  OutputProfileEditor ed(doc);
  const DocBuild first = BuildDocument(doc);
  const bool builtBefore = first.ok;
  std::uint32_t shown = 0, read = 0;
  const bool haveShown = Shown(ed, p, c.member, &shown);
  const bool haveRead = first.ok && Cell(first, c.member, &read);
  const std::size_t undo = doc.UndoCount();
  const std::string before = doc.TextOf(*doc.Find(p));
  const bool taken = Set(ed, p, c.member, c.set);
  const std::string after = doc.TextOf(*doc.Find(p));
  const DocBuild b = BuildDocument(doc);
  const std::size_t steps = doc.UndoCount() - undo;
  // The same set once more writes nothing, whatever stood there.
  const bool again = Set(ed, p, c.member, c.set) && doc.UndoCount() == undo + steps;
  snd::platform::RestoreFpControl(saved);

  const char* const name = NameOf(c.member);
  SND_CHECK_MSG(builtBefore == !refused, "%s %s (DAZ %d): the build %s it", name, c.written.c_str(), daz,
                builtBefore ? "takes" : "refuses");
  SND_CHECK_MSG(haveShown && (refused ? IsNanBits(shown) : haveRead && shown == read),
                "%s %s (DAZ %d): Get shows %08x, expected %s (the build reads %08x)", name, c.written.c_str(), daz, shown,
                refused ? "NaN" : "what the build reads", read);
  SND_CHECK_MSG(taken, "%s %s (DAZ %d): the editor refused %g", name, c.written.c_str(), daz, double(c.set));
  SND_CHECK_MSG(steps == (refused ? 1u : 0u), "%s %s set to %g (DAZ %d): %zu undo steps, expected %u", name,
                c.written.c_str(), double(c.set), daz, steps, refused ? 1u : 0u);
  if (refused) {
    SND_CHECK_MSG(after.find(member + c.canonical + ",") != std::string::npos ||
                      after.find(member + c.canonical + "\n") != std::string::npos ||
                      after.find(member + c.canonical + "}") != std::string::npos,
                  "%s %s (DAZ %d): not rewritten as %s:\n%s", name, c.written.c_str(), daz, c.canonical, after.c_str());
  } else {
    SND_CHECK_MSG(after == before, "%s %s (DAZ %d): the text changed:\n%s", name, c.written.c_str(), daz, after.c_str());
  }
  SND_CHECK_MSG(b.ok, "%s %s (DAZ %d): the document does not build after the set:\n%s", name, c.written.c_str(), daz,
                doctest::Dump(b.issues).c_str());
  std::uint32_t bits = 0;
  SND_CHECK_MSG(b.ok && Cell(b, c.member, &bits) && bits == std::bit_cast<std::uint32_t>(c.set),
                "%s %s (DAZ %d): the bank holds %08x, expected %08x", name, c.written.c_str(), daz, bits,
                std::bit_cast<std::uint32_t>(c.set));
  SND_CHECK_MSG(again, "%s %s (DAZ %d): the second identical set wrote again", name, c.written.c_str(), daz);
}

}  // namespace

SND_TEST(IndepFinalFixesTool, NumbersJustOutsideTheBuildsRangeAreRewritten) {
  // The documented ranges are the ones the build's public header states.
  SND_CHECK(bt::kStageAmountRange.lo == 0.0 && bt::kStageAmountRange.hi == 1.0);
  SND_CHECK(bt::kTransitionMsRange.lo == 0.0 && bt::kTransitionMsRange.hi == 10000.0);
  SND_CHECK(bt::kLatencyOffsetMsRange.lo == -1000.0 && bt::kLatencyOffsetMsRange.hi == 1000.0);
  const NumberCase cases[] = {
      // One double ulp out.
      {Member::StageAmount, Text(std::nextafter(1.0, 2.0)), 1.0f, "1"},
      {Member::TransitionMs, Text(std::nextafter(10000.0, 20000.0)), 10000.0f, "10000"},
      {Member::LatencyOffsetMs, Text(std::nextafter(1000.0, 2000.0)), 1000.0f, "1000"},
      {Member::LatencyOffsetMs, Text(std::nextafter(-1000.0, -2000.0)), -1000.0f, "-1000"},
      // Below 0: they narrow to -0, which equals 0.
      {Member::StageAmount, "-4.9406564584124654e-324", 0.0f, "0"},
      {Member::StageAmount, "-1e-300", -0.0f, "-0"},
      {Member::StageAmount, "-1e-46", 0.0f, "0"},
      {Member::TransitionMs, "-4.9406564584124654e-324", 0.0f, "0"},
      {Member::TransitionMs, "-1e-300", -0.0f, "-0"},
      // Double subnormals: a thread with DAZ on must not take them for the -0 that is set.
      {Member::StageAmount, "-4.9406564584124654e-324", -0.0f, "-0"},
      {Member::StageAmount, "-2.2250738585072009e-308", -0.0f, "-0"},
      {Member::TransitionMs, "-4.9406564584124654e-324", -0.0f, "-0"},
      {Member::StageAmount, "-2.2250738585072009e-308", 0.0f, "0"},
      {Member::TransitionMs, "-2.2250738585072009e-308", 0.0f, "0"},
      // The largest numbers out of range that still narrow to the bound, or nearly.
      {Member::StageAmount, "1.0000000000000002", 1.0f, "1"},
      {Member::StageAmount, "1.00000005", 1.0f, "1"},
      {Member::LatencyOffsetMs, "1000.0000000000001", 1000.0f, "1000"},
      {Member::LatencyOffsetMs, "-1000.0000000000001", -1000.0f, "-1000"},
      {Member::LatencyOffsetMs, "1000.00003", 1000.0f, "1000"},
      {Member::LatencyOffsetMs, "-1000.00003", -1000.0f, "-1000"},
      {Member::TransitionMs, "10000.000000000002", 10000.0f, "10000"},
      {Member::TransitionMs, "10000.0004", 10000.0f, "10000"},
  };
  for (bool daz : {false, true}) {
    if (daz && !snd::platform::GetCpuFeatures().denormalControl) continue;
    for (const NumberCase& c : cases) CheckNumber(c, true, daz);
  }
}

// A literal that underflows a double is refused by the build, so it is never "the same" as the zero it looks like
// (decision editor-6; output_profile_editor.hpp: "a literal the build refuses is never the same value, so a setter
// rewrites it"). 2e-324 is below half of the smallest subnormal.
SND_TEST(IndepFinalFixesTool, LiteralsThatUnderflowADoubleAreRewritten) {
  for (bool daz : {false, true}) {
    if (daz && !snd::platform::GetCpuFeatures().denormalControl) continue;
    for (Member m : {Member::StageAmount, Member::TransitionMs, Member::LatencyOffsetMs}) {
      for (const char* tiny : {"1e-400", "2e-324", "0.1e-399"}) {
        CheckNumber({m, tiny, 0.0f, "0"}, true, daz);
        CheckNumber({m, std::string("-") + tiny, -0.0f, "-0"}, true, daz);
      }
    }
  }
}

SND_TEST(IndepFinalFixesTool, NumbersJustInsideTheBuildsRangeAreKept) {
  const NumberCase cases[] = {
      {Member::StageAmount, Text(std::nextafter(1.0, 0.0)), 1.0f, ""},
      {Member::StageAmount, "0.99999999999999999", 1.0f, ""},  // reads as 1
      {Member::StageAmount, "1.0", 1.0f, ""},
      {Member::StageAmount, "1.0000000000000001", 1.0f, ""},  // reads as 1
      {Member::TransitionMs, Text(std::nextafter(10000.0, 0.0)), 10000.0f, ""},
      {Member::TransitionMs, "1e4", 10000.0f, ""},
      {Member::LatencyOffsetMs, Text(std::nextafter(1000.0, 0.0)), 1000.0f, ""},
      {Member::LatencyOffsetMs, Text(std::nextafter(-1000.0, 0.0)), -1000.0f, ""},
      {Member::LatencyOffsetMs, "-1000.0", -1000.0f, ""},
      {Member::StageAmount, "4.9406564584124654e-324", 0.0f, ""},
      {Member::StageAmount, "0.0", 0.0f, ""},
      {Member::TransitionMs, "4.9406564584124654e-324", 0.0f, ""},
      {Member::StageAmount, "1e-300", 0.0f, ""},
      {Member::LatencyOffsetMs, "-1e-300", -0.0f, ""},  // inside [-1000, 1000]
  };
  for (bool daz : {false, true}) {
    if (daz && !snd::platform::GetCpuFeatures().denormalControl) continue;
    for (const NumberCase& c : cases) CheckNumber(c, false, daz);
  }
}

// ================================================================================================
// 7. The router's refresh when only the command fits into the send queue
// ================================================================================================

namespace {

// Passes the connection through; while closed, nothing the tool sends leaves the client's send queue. Every frame
// that went out is noted by its type.
class Gate final : public ll::IConnector, public ll::ITransport, private ll::FrameReader::Handler {
 public:
  explicit Gate(ll::IConnector* inner) : inner_(inner) { reader_.Init(snd::base::DefaultAllocator(), 1u << 20); }
  void SetClosed(bool closed) {
    std::lock_guard<std::mutex> lock(m_);
    closed_ = closed;
  }
  std::vector<std::uint16_t> Types() {
    std::lock_guard<std::mutex> lock(m_);
    return types_;
  }

  ll::ITransport* Connect(std::uint32_t timeoutMs) noexcept override {
    t_ = inner_->Connect(timeoutMs);
    return t_ != nullptr ? this : nullptr;
  }
  void Release(ll::ITransport*) noexcept override {
    if (t_ != nullptr) inner_->Release(t_);
    t_ = nullptr;
  }
  ll::IoStatus Send(const void* data, std::size_t bytes, std::size_t* sent) noexcept override {
    std::lock_guard<std::mutex> lock(m_);
    *sent = 0;
    if (closed_) return ll::IoStatus::WouldBlock;
    const ll::IoStatus r = t_->Send(data, bytes, sent);
    if (r == ll::IoStatus::Ok) reader_.Feed(static_cast<const std::uint8_t*>(data), *sent, *this);
    return r;
  }
  ll::IoStatus Recv(void* data, std::size_t capacity, std::size_t* received) noexcept override {
    return t_->Recv(data, capacity, received);
  }
  bool Wait(bool wantRead, bool wantWrite, std::uint32_t timeoutMs) noexcept override {
    bool closed = false;
    {
      std::lock_guard<std::mutex> lock(m_);
      closed = closed_;
    }
    return t_->Wait(wantRead, wantWrite && !closed, timeoutMs);
  }
  void Close() noexcept override {
    if (t_ != nullptr) t_->Close();
  }

 private:
  void OnFrame(const ll::FrameHeader& h, const std::uint8_t*) noexcept override { types_.push_back(h.type); }
  void OnOversized(const ll::FrameHeader& h) noexcept override { types_.push_back(h.type); }

  ll::IConnector* inner_;
  ll::ITransport* t_ = nullptr;
  std::mutex m_;
  bool closed_ = false;
  ll::FrameReader reader_;
  std::vector<std::uint16_t> types_;
};

const P::DeviceInput kHdmi{SND_DEVICE_KIND_HDMI, SND_DEVICE_TRANSPORT_HDMI, SND_SPEAKER_LAYOUT_STEREO, 2};

constexpr std::uint16_t T(ll::MessageType t) { return static_cast<std::uint16_t>(t); }

struct GateRig {
  ProjectDocument doc;
  DocBuild build;
  std::unique_ptr<preview::PreviewEngine> engine;
  std::unique_ptr<Gate> gate;
  Connection conn;
  AuditionRouter router;
  std::vector<float> out;
  bool ok = false;

  GateRig() {
    doc.LoadFiles(Files(false));
    doc.SetBinaryFile("audio/dc.wav", doctest::ToneWav(4800, 48000, 1, kDc));
    build = BuildDocument(doc);
    if (!build.ok) return;
    preview::PreviewEngineDesc d;
    d.config.output_profile_mode = SND_OUTPUT_PROFILE_AUTO;
    d.config.output_profile_transition_ms = 20.0f;
    std::string err;
    engine = preview::PreviewEngine::Create(d, &err);
    if (engine == nullptr || !engine->LoadBuild(build, &err)) return;
    gate = std::make_unique<Gate>(engine->connector());
    router.Bind(&conn, nullptr);
    router.SetTarget(AuditionTarget::Game);
    ConnectionDesc c;
    c.connector = gate.get();
    c.profilerMask = 0;
    c.timeoutMs = 60000;
    c.projectBuildHash = engine->projectBuildHash();
    ok = conn.Open(c) == SND_OK;
  }
  ~GateRig() { conn.Close(); }
  GateRig(const GateRig&) = delete;
  GateRig& operator=(const GateRig&) = delete;

  void Frame(bool tick) {
    out.clear();
    engine->Render(1, &out);
    conn.Poll();
    if (tick) router.Tick();
  }
  template <class Pred>
  bool Run(Pred&& pred, bool tick, std::uint32_t timeoutMs = 60000) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!pred()) {
      if (std::chrono::steady_clock::now() > end) return false;
      Frame(tick);
      std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    return true;
  }
  std::uint32_t LatestSeq() {
    snd_output_profile_state s{};
    std::uint32_t seq = 0;
    return conn.client()->LatestOutputState(&s, &seq) ? seq : 0u;
  }
  // Everything queued so far has gone out and is answered.
  bool Drain() {
    std::uint32_t q = 0;
    if (!Run([&] { return (q = conn.client()->QueryOutput(false)) != 0u; }, false)) return false;
    return Run([&] { return LatestSeq() == q; }, false);
  }
};

}  // namespace

SND_TEST(IndepFinalFixesTool, AnOlderAnswerDoesNotEndTheRefreshOfACommandThatOnlyJustFitted) {
  GateRig r;
  SND_REQUIRE(r.ok);
  SND_REQUIRE(r.Run([&] { return r.conn.state() == LinkState::Online && r.conn.peerMinor() >= 2u; }, false));
  ll::Client* const c = r.conn.client();
  // The device is set and shown: from here every answer looks like the command that follows (the same device).
  SND_REQUIRE(r.router.SetOutputDevice(kHdmi, 0).ok);
  SND_REQUIRE(r.Run([&] { return !r.router.refreshing(); }, true));
  // The capacity in 16-byte frames (a QueryOutput is a header without a payload).
  SND_REQUIRE(r.Drain());
  r.gate->SetClosed(true);
  std::uint32_t capacity = 0;
  while (c->QueryOutput(false) != 0u) ++capacity;
  r.gate->SetClosed(false);
  SND_REQUIRE(r.Drain());
  SND_REQUIRE(capacity > 16u);

  bool met = false;
  for (int attempt = 0; attempt < 5 && !met; ++attempt) {
    // An earlier query of the router's, answered, the answer not yet looked at by a Tick.
    SND_REQUIRE(r.router.QueryOutputState().ok);
    SND_REQUIRE(r.Drain());
    const std::size_t sentBefore = r.gate->Types().size();
    r.gate->SetClosed(true);
    // capacity * 16 bytes less 40 (one OverrideOutput: header 16 + 24): one 40-byte frame and capacity - 5 queries.
    ll::OverrideOutput same{};
    same.enable = 1;
    same.deviceKind = kHdmi.kind;
    same.transport = kHdmi.transport;
    same.layout = kHdmi.layout;
    same.channels = kHdmi.channels;
    bool filled = c->OverrideOutput(same, false) != 0u;
    for (std::uint32_t i = 0; i < capacity - 5u && filled; ++i) filled = c->QueryOutput(false) != 0u;
    const bool sent = filled && r.router.SetOutputDevice(kHdmi, 0).ok;
    const bool full = c->QueryOutput(false) == 0u;
    bool ended = !r.router.refreshing();
    for (int i = 0; i < 20; ++i) {
      r.Frame(true);
      ended = ended || !r.router.refreshing();
    }
    r.gate->SetClosed(false);
    // What went out: after the fill, the router's OverrideOutput, and no ReadCell / QueryOutput of the router's
    // before the gate opened (the queue was full right after it).
    SND_REQUIRE(r.Drain());
    const std::vector<std::uint16_t> types = r.gate->Types();
    std::size_t overrides = 0, at = 0;
    for (std::size_t i = sentBefore; i < types.size(); ++i) {
      if (types[i] == T(ll::MessageType::OverrideOutput) && ++overrides == 2u) at = i;
    }
    std::size_t queries = 0, others = 0;
    for (std::size_t i = sentBefore; i < at; ++i) {
      queries += types[i] == T(ll::MessageType::QueryOutput) ? 1u : 0u;
      others += types[i] == T(ll::MessageType::ReadCell) ? 1u : 0u;
    }
    met = sent && full && overrides == 2u && queries == capacity - 5u && others == 0u;
    if (!met) {
      std::printf("attempt %d: filled %d sent %d full %d overrides %zu\n", attempt, filled, sent, full, overrides);
      SND_REQUIRE(r.Run([&] { return !r.router.refreshing(); }, true));
      continue;
    }
    SND_CHECK_MSG(!ended, "the refresh ended although neither the barrier nor a query of this command was sent");
    // Now the barrier and the query can go: the refresh ends on its own answer.
    SND_CHECK(r.Run([&] { return !r.router.refreshing(); }, true));
    snd_output_profile_state s{};
    SND_CHECK(r.router.OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u &&
              s.device_kind == SND_DEVICE_KIND_HDMI);
  }
  SND_CHECK_MSG(met, "the queue was never left with room for the command only");
}
