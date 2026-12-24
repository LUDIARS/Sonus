// Output-profile editor model (output_profile_editor.hpp).
#include "snd/tool/output_profile_editor.hpp"

#include <algorithm>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "snd/buildtool/float_conversion.hpp"
#include "snd/buildtool/output_profile_names.hpp"
#include "snd/format/bank_check.hpp"
#include "snd/platform/cpu.hpp"
#include "snd/format/bank_format.hpp"
#include "snd/tool/doc_build.hpp"

namespace snd::tool {
namespace {

namespace names = ::snd::buildtool::output_profile;
namespace bf = ::snd::bank_format;
namespace ch = bf::chunk;
namespace co = bf::col;
namespace chk = bf::check::detail;
namespace prof = ::snd::core::profile;
using json::Value;

constexpr const char* kKind = "outputProfile";

template <std::size_t N>
constexpr std::uint32_t Count(const names::NameValue (&)[N]) {
  return static_cast<std::uint32_t>(N);
}

template <std::size_t N>
std::string NameText(const names::NameValue (&t)[N], std::uint32_t v) {
  return std::string(names::NameOf(t, v));
}

// A member that is absent or null reads as absent (project-format.md, "null の読み方").
const Value* Present(const Value& o, const char* key) {
  const Value* v = o.Find(key);
  return v != nullptr && !v->IsNull() ? v : nullptr;
}

// The mask of a list of names (names the table does not know are left out: the build refuses them).
template <std::size_t N>
std::uint32_t MaskOf(const Value& o, const char* key, const names::NameValue (&t)[N]) {
  const Value* a = Present(o, key);
  std::uint32_t m = 0;
  if (a == nullptr || !a->IsArray()) return 0;
  for (const Value& e : a->items) {
    std::uint32_t v = 0;
    if (e.IsString() && names::FindValue(t, e.text, &v) && v < 32u) m |= 1u << v;
  }
  return m;
}

std::vector<std::uint32_t> ValuesOf(std::uint32_t mask) {
  std::vector<std::uint32_t> out;
  for (std::uint32_t b = 0; b < 32u; ++b) {
    if ((mask >> b) & 1u) out.push_back(b);
  }
  return out;
}

template <std::size_t N>
std::uint32_t EnumOf(const Value& o, const char* key, const names::NameValue (&t)[N], std::uint32_t def) {
  const Value* v = Present(o, key);
  std::uint32_t out = def;
  if (v != nullptr && v->IsString() && names::FindValue(t, v->text, &out)) return out;
  return def;
}

// The float the build writes for a JSON number: the build tool's own ToFloat (independent of FTZ / DAZ).
float AsFloat(double d) { return ::snd::buildtool::ToFloat(d); }

bool SameFloat(float a, float b) { return std::bit_cast<std::uint32_t>(a) == std::bit_cast<std::uint32_t>(b); }

// A float member as the build reads it (ReadNumber: AsDouble, finite, in the member's range on the double, then
// ToFloat); NaN when the build refuses it (not a number, not finite, outside the range, e.g. 1.0000000000000002
// for stageAmount, whose float is 1), so that it never counts as the same value and a setter rewrites it
// (editor-6). The range is the build's own (float_conversion.hpp), not a copy.
float BuildFloat(const Value& v, ::snd::buildtool::NumberRange range) {
  double d = 0.0;
  if (!v.IsNumber() || !v.AsDouble(&d) || !std::isfinite(d) || ::snd::buildtool::OutsideRange(d, range)) {
    return std::nanf("");
  }
  return AsFloat(d);
}

// The JSON number to write for `f`: the shortest decimal whose build conversion gives f back (so the file
// says "0.1", not "0.10000000149011612"); a subnormal is written as its exact value.
double NumberFor(float f) {
  // Decided on the bits: with DAZ on, a subnormal compares equal to 0 and converts to 0.
  const double exact = FloatToNumber(f);
  if ((std::bit_cast<std::uint32_t>(f) & 0x7F800000u) == 0u) return exact;  // +-0 and subnormals: exactly
  char b[48];
  for (int p = 1; p <= 9; ++p) {
    std::snprintf(b, sizeof b, "%.*g", p, exact);
    const double d = std::strtod(b, nullptr);
    if (SameFloat(AsFloat(d), f)) return d;
  }
  return exact;
}

// Ranges as the bank checker decides them (bank_check.hpp; no second copy of a bound).
bool OffsetOk(float ms) {
  return std::isfinite(ms) && !chk::OutsideRangeNoDaz(ms, -chk::kMaxLatencyOffsetMs, chk::kMaxLatencyOffsetMs);
}
bool AmountOk(float a) { return std::isfinite(a) && !chk::OutsideRangeNoDaz(a, 0.0f, 1.0f); }
bool TransitionOk(float ms) { return std::isfinite(ms) && !chk::OutsideRangeNoDaz(ms, 0.0f, chk::kMaxTransitionMs); }

// OPRF.transitionMs as core reads it (core/src/output_profile_bank.cpp TransitionSeconds): below 0 = not
// authored, decided on the bits (+0 / -0 are an authored 0 ms; a sign-set nonzero pattern or a NaN is not).
float TransitionSeconds(float ms) {
  const std::uint32_t b = std::bit_cast<std::uint32_t>(ms);
  const bool negative = b > 0x80000000u;
  const bool nan = (b & 0x7FFFFFFFu) > 0x7F800000u;
  return (negative || nan) ? -1.0f : ms / 1000.0f;
}

std::string Quote(const std::string& s) { return "'" + s + "'"; }

std::string DeviceText(const prof::DeviceInput& d) {
  std::string k = DeviceKindName(d.kind), t = TransportName(d.transport), l = SpeakerLayoutName(d.layout);
  if (k.empty()) k = "kind " + std::to_string(d.kind);
  if (t.empty()) t = "transport " + std::to_string(d.transport);
  if (l.empty()) l = "layout " + std::to_string(d.layout);
  return k + "/" + t + "/" + l;
}

}  // namespace

std::string DeviceKindName(std::uint32_t kind) { return NameText(names::kDeviceKinds, kind); }
std::string TransportName(std::uint32_t transport) { return NameText(names::kTransports, transport); }
std::string SpeakerLayoutName(std::uint32_t layout) { return NameText(names::kSpeakerLayouts, layout); }
std::string SpatialModeName(std::uint32_t mode) { return NameText(names::kSpatialModes, mode); }
std::string LatencyPolicyName(std::uint32_t policy) { return NameText(names::kLatencyPolicies, policy); }
std::string OutputStageName(std::uint32_t stage) { return NameText(names::kOutputStages, stage); }

// --- objects ----------------------------------------------------------------------------------
const DocObject* OutputProfileEditor::Profile(const std::string& guid) const {
  const DocObject* o = doc_.Find(guid);
  return o != nullptr && o->kind() == kKind ? o : nullptr;
}

std::vector<std::string> OutputProfileEditor::Profiles() const {
  std::vector<std::string> out;
  for (const DocObject* o : doc_.OfKind(kKind)) out.push_back(o->guid);
  return out;
}

std::string OutputProfileEditor::AddProfile(const std::string& name, const std::string& bankGuid) {
  const DocObject* bank = doc_.Find(bankGuid);
  if (bank == nullptr || bank->kind() != "bank") return std::string();
  Value init = json::MakeObject();
  json::Add(init, "bank", String(bank->guid));
  Value kinds = json::MakeArray();
  kinds.items.push_back(String(NameText(names::kDeviceKinds, SND_DEVICE_KIND_HEADPHONES)));
  json::Add(init, "deviceKinds", std::move(kinds));
  return doc_.Create(kKind, name, &init);
}

bool OutputProfileEditor::RemoveProfile(const std::string& profile) {
  const DocObject* p = Profile(profile);
  return p != nullptr && doc_.Remove(p->guid);
}

bool OutputProfileEditor::RenameProfile(const std::string& profile, const std::string& name) {
  const DocObject* p = Profile(profile);
  return p != nullptr && doc_.Rename(p->guid, name);
}

bool OutputProfileEditor::SetBank(const std::string& profile, const std::string& bankGuid) {
  const DocObject* p = Profile(profile);
  const DocObject* bank = doc_.Find(bankGuid);
  if (p == nullptr || bank == nullptr || bank->kind() != "bank") return false;
  const DocObject* cur = doc_.Resolve("bank", StringAt(p->doc, "bank"));
  if (cur != nullptr && cur->guid == bank->guid) return true;
  return doc_.Set(p->guid, "bank", String(bank->guid));
}

// --- members -----------------------------------------------------------------------------------
bool OutputProfileEditor::SetList(const std::string& profile, const char* member, const std::vector<std::uint32_t>& values,
                                  std::uint32_t limit, bool mayBeEmpty) {
  const DocObject* p = Profile(profile);
  if (p == nullptr || (values.empty() && !mayBeEmpty)) return false;
  std::uint32_t mask = 0;
  for (std::uint32_t v : values) {
    if (v >= limit) return false;
    mask |= 1u << v;
  }
  const bool kinds = std::string(member) == "deviceKinds";
  const bool transports = std::string(member) == "transports";
  const std::uint32_t cur = kinds ? MaskOf(p->doc, member, names::kDeviceKinds)
                            : transports ? MaskOf(p->doc, member, names::kTransports)
                                         : MaskOf(p->doc, member, names::kSpeakerLayouts);
  // Same meaning: the same set (order and repeats do not matter to the build). A list the build would
  // refuse (an unknown name, a non-string) is replaced even when its known names give the same mask.
  bool clean = true;
  if (const Value* a = Present(p->doc, member)) {
    clean = a->IsArray() && std::all_of(a->items.begin(), a->items.end(), [&](const Value& e) {
      std::uint32_t v = 0;
      return e.IsString() && (kinds        ? names::FindValue(names::kDeviceKinds, e.text, &v)
                              : transports ? names::FindValue(names::kTransports, e.text, &v)
                                           : names::FindValue(names::kSpeakerLayouts, e.text, &v));
    });
  }
  if (clean && cur == mask && (mask != 0u || !kinds)) return true;
  Value a = json::MakeArray();
  for (std::uint32_t v : ValuesOf(mask)) {
    a.items.push_back(String(kinds        ? NameText(names::kDeviceKinds, v)
                             : transports ? NameText(names::kTransports, v)
                                          : NameText(names::kSpeakerLayouts, v)));
  }
  return doc_.SetDefaulted(p->guid, member, std::move(a), json::MakeArray());
}

bool OutputProfileEditor::SetDeviceKinds(const std::string& profile, const std::vector<std::uint32_t>& kinds) {
  return SetList(profile, "deviceKinds", kinds, Count(names::kDeviceKinds), false);
}
bool OutputProfileEditor::SetTransports(const std::string& profile, const std::vector<std::uint32_t>& transports) {
  return SetList(profile, "transports", transports, Count(names::kTransports), true);
}
bool OutputProfileEditor::SetSpeakerLayouts(const std::string& profile, const std::vector<std::uint32_t>& layouts) {
  return SetList(profile, "speakerLayouts", layouts, Count(names::kSpeakerLayouts), true);
}

namespace {
// An enum member written by name with default "inherit" (value 0; absent / null = inherit).
template <std::size_t N>
bool SetEnum(ProjectDocument& doc, const DocObject& p, const char* member, std::uint32_t value,
             const names::NameValue (&t)[N]) {
  std::uint32_t cur = 0;
  const Value* v = Present(p.doc, member);
  const bool known = v == nullptr || (v->IsString() && names::FindValue(t, v->text, &cur));
  if (known && cur == value) return true;  // absent / null = inherit (0): nothing to write
  return doc.SetDefaulted(p.guid, member, String(NameText(t, value)), String(NameText(t, 0)));
}
}  // namespace

bool OutputProfileEditor::SetName(const std::string& profile, const char* member, std::uint32_t value, std::uint32_t limit) {
  const DocObject* p = Profile(profile);
  if (p == nullptr || value >= limit) return false;
  const std::string m = member;
  if (m == "spatial") return SetEnum(doc_, *p, member, value, names::kSpatialModes);
  if (m == "latency") return SetEnum(doc_, *p, member, value, names::kLatencyPolicies);
  return SetEnum(doc_, *p, member, value, names::kOutputStages);
}

bool OutputProfileEditor::SetSpatial(const std::string& profile, std::uint32_t mode) {
  return SetName(profile, "spatial", mode, Count(names::kSpatialModes));
}

namespace {
// Writes a float member with a default (`def`; absent / null = def): nothing when the float the build would
// read is the same bits.
bool SetFloat(ProjectDocument& doc, const DocObject& p, const char* member, float value, float def,
              ::snd::buildtool::NumberRange range) {
  const Value* v = Present(p.doc, member);
  const float cur = v == nullptr ? def : BuildFloat(*v, range);
  if (SameFloat(cur, value)) return true;  // also a null member when value is the default
  return doc.SetDefaulted(p.guid, member, Number(NumberFor(value)), Number(NumberFor(def)));
}
}  // namespace

bool OutputProfileEditor::SetLatency(const std::string& profile, std::uint32_t policy, float offsetMs) {
  const DocObject* p = Profile(profile);
  if (p == nullptr || policy >= Count(names::kLatencyPolicies) || !OffsetOk(offsetMs)) return false;
  const std::string g = p->guid;
  doc_.BeginGroup();
  bool ok = SetName(g, "latency", policy, Count(names::kLatencyPolicies));
  const DocObject* again = Profile(g);
  ok = ok && again != nullptr && SetFloat(doc_, *again, "latencyOffsetMs", offsetMs, 0.0f, ::snd::buildtool::kLatencyOffsetMsRange);
  if (ok) {
    doc_.EndGroup();
  } else {
    doc_.AbortGroup();
  }
  return ok;
}

bool OutputProfileEditor::SetStage(const std::string& profile, std::uint32_t preset, float amount) {
  const DocObject* p = Profile(profile);
  if (p == nullptr || preset >= Count(names::kOutputStages) || !AmountOk(amount)) return false;
  const std::string g = p->guid;
  doc_.BeginGroup();
  bool ok = SetName(g, "stage", preset, Count(names::kOutputStages));
  const DocObject* again = Profile(g);
  ok = ok && again != nullptr && SetFloat(doc_, *again, "stageAmount", amount, 1.0f, ::snd::buildtool::kStageAmountRange);
  if (ok) {
    doc_.EndGroup();
  } else {
    doc_.AbortGroup();
  }
  return ok;
}

bool OutputProfileEditor::SetTransitionMs(const std::string& profile, std::optional<float> ms) {
  const DocObject* p = Profile(profile);
  if (p == nullptr) return false;
  // Not authored: absent or null already means it (D-177: nothing to write).
  if (!ms.has_value()) return Present(p->doc, "transitionMs") == nullptr || doc_.Erase(p->guid, "transitionMs");
  if (!TransitionOk(*ms)) return false;
  const Value* v = Present(p->doc, "transitionMs");
  if (v != nullptr && SameFloat(BuildFloat(*v, ::snd::buildtool::kTransitionMsRange), *ms)) return true;
  return doc_.Set(p->guid, "transitionMs", Number(NumberFor(*ms)));
}

bool OutputProfileEditor::SetPriority(const std::string& profile, std::uint32_t priority) {
  const DocObject* p = Profile(profile);
  if (p == nullptr) return false;
  const Value* v = Present(p->doc, "priority");
  // The value is known only when the build takes it (a non-negative integer literal <= 0xFFFFFFFF): "-0", "1e3",
  // "5.0" or "1e400" are refused by the build however close their value is (editor-6).
  std::uint64_t u = 0;
  const bool known = v == nullptr || (v->AsU64(&u) && u <= 0xFFFFFFFFull);
  if (known && (v == nullptr ? 0u : u) == priority) return true;
  if (!known) {
    // The document keeps a literal of the same value as written (D-177b): replace it in one step.
    doc_.BeginGroup();
    const bool ok = doc_.Erase(p->guid, "priority") && doc_.Set(p->guid, "priority", Number(priority));
    if (ok) {
      doc_.EndGroup();
    } else {
      doc_.AbortGroup();
    }
    return ok;
  }
  return doc_.SetDefaulted(p->guid, "priority", Number(priority), Number(0));
}

bool OutputProfileEditor::SetSnapshot(const std::string& profile, const std::string& snapshotGuid) {
  const DocObject* p = Profile(profile);
  if (p == nullptr) return false;
  // None: absent or null already means it (D-177: nothing to write).
  if (snapshotGuid.empty()) return Present(p->doc, "snapshot") == nullptr || doc_.Erase(p->guid, "snapshot");
  const DocObject* s = doc_.Find(snapshotGuid);
  if (s == nullptr || s->kind() != "snapshot") return false;
  // project-format.md: a snapshot in no bank is in no bank's id space (a build error) - refused here.
  if (doc_.Resolve("bank", StringAt(s->doc, "bank")) == nullptr) return false;
  const Value* cur = Present(p->doc, "snapshot");
  if (cur != nullptr && cur->IsString()) {
    const DocObject* c = doc_.Resolve("snapshot", cur->text);
    if (c != nullptr && c->guid == s->guid) return true;
  }
  return doc_.Set(p->guid, "snapshot", String(s->guid));
}

bool OutputProfileEditor::Get(const std::string& profile, OutputProfileValues* out) const {
  const DocObject* p = Profile(profile);
  if (p == nullptr || out == nullptr) return false;
  OutputProfileValues v;
  v.guid = p->guid;
  v.name = p->name();
  v.runtimeId = HashId(v.name);
  if (const DocObject* b = doc_.Resolve("bank", StringAt(p->doc, "bank"))) v.bank = b->guid;
  v.deviceKinds = ValuesOf(MaskOf(p->doc, "deviceKinds", names::kDeviceKinds));
  v.transports = ValuesOf(MaskOf(p->doc, "transports", names::kTransports));
  v.speakerLayouts = ValuesOf(MaskOf(p->doc, "speakerLayouts", names::kSpeakerLayouts));
  if (const Value* s = Present(p->doc, "snapshot"); s != nullptr && s->IsString()) {
    const DocObject* so = doc_.Resolve("snapshot", s->text);
    v.snapshot = so != nullptr ? so->guid : s->text;
  }
  v.spatial = EnumOf(p->doc, "spatial", names::kSpatialModes, SND_SPATIAL_MODE_INHERIT);
  v.latency = EnumOf(p->doc, "latency", names::kLatencyPolicies, SND_LATENCY_POLICY_INHERIT);
  v.stage = EnumOf(p->doc, "stage", names::kOutputStages, SND_OUTPUT_STAGE_INHERIT);
  if (const Value* o = Present(p->doc, "latencyOffsetMs")) v.latencyOffsetMs = BuildFloat(*o, ::snd::buildtool::kLatencyOffsetMsRange);
  if (const Value* a = Present(p->doc, "stageAmount")) v.stageAmount = BuildFloat(*a, ::snd::buildtool::kStageAmountRange);
  if (const Value* t = Present(p->doc, "transitionMs"); t != nullptr && t->IsNumber()) {
    v.transitionMs = BuildFloat(*t, ::snd::buildtool::kTransitionMsRange);
  }
  v.priority = U32At(p->doc, "priority", 0);
  *out = std::move(v);
  return true;
}

// --- what the runtime would do ---------------------------------------------------------------
std::vector<prof::Candidate> OutputProfileEditor::Candidates(const DocBuild& build, const std::vector<Id>& order) {
  // Core reads the rows inside RenderBlock with FTZ / DAZ on (core/src/frame.cpp): the same mode here, so that the
  // millisecond divisions give core's values (a subnormal quotient is 0 there; editor-2).
  const platform::ScopedFlushDenormals ftz;
  // One image per bank id, first image (editor-5), in registration order (editor-1).
  std::vector<const BankImage*> banks;
  auto imageOf = [&](Id id) -> const BankImage* {
    for (const BankImage& b : build.banks) {
      if (b.bankId == id) return &b;
    }
    return nullptr;
  };
  if (order.empty()) {
    for (const BankImage& b : build.banks) {
      if (imageOf(b.bankId) == &b) banks.push_back(&b);
    }
  } else {
    for (Id id : order) banks.push_back(imageOf(id));  // null: registered but not in this build (offers nothing)
  }
  std::vector<prof::Candidate> out;
  for (std::size_t b = 0; b < banks.size(); ++b) {
    const ParsedBank* v = banks[b] != nullptr ? banks[b]->view() : nullptr;
    if (v == nullptr || !v->ok()) continue;
    std::uint32_t rows = v->Rows(ch::OPRF);
    if (rows > prof::kMaxRowsPerBank) rows = prof::kMaxRowsPerBank;  // core's reader clamp
    for (std::uint32_t r = 0; r < rows; ++r) {
      prof::Candidate c;
      c.id = v->U32(ch::OPRF, co::OPRF_id, r);
      c.kindMask = v->U32(ch::OPRF, co::OPRF_kindMask, r);
      c.transportMask = v->U32(ch::OPRF, co::OPRF_transportMask, r);
      c.layoutMask = v->U32(ch::OPRF, co::OPRF_layoutMask, r);
      c.priority = v->U32(ch::OPRF, co::OPRF_priority, r);
      c.bankSerial = b + 1u;
      c.row = r;
      c.fields.snapshot = v->U32(ch::OPRF, co::OPRF_snapshot, r);
      c.fields.spatial = v->U32(ch::OPRF, co::OPRF_spatialMode, r);
      c.fields.latency = v->U32(ch::OPRF, co::OPRF_latencyPolicy, r);
      c.fields.stage = v->U32(ch::OPRF, co::OPRF_stagePreset, r);
      c.fields.latencyOffsetSeconds = v->F32(ch::OPRF, co::OPRF_latencyOffsetMs, r) / 1000.0f;
      c.fields.stageAmount = v->F32(ch::OPRF, co::OPRF_stageAmount, r);
      c.fields.transitionSeconds = TransitionSeconds(v->F32(ch::OPRF, co::OPRF_transitionMs, r));
      out.push_back(c);
    }
  }
  return out;
}

prof::Resolved OutputProfileEditor::Resolve(const DocBuild& build, const prof::DeviceInput& device,
                                            std::uint32_t renderChannels, std::uint32_t binauralPath,
                                            const std::vector<Id>& order) const {
  const std::vector<prof::Candidate> c = Candidates(build, order);
  const platform::ScopedFlushDenormals ftz;  // the selection's arithmetic in core's mode too
  prof::Request rq;
  rq.mode = SND_OUTPUT_PROFILE_AUTO;
  prof::Caps caps;
  caps.renderChannels = renderChannels;
  caps.binauralPath = binauralPath;
  return prof::Resolve(rq, device, c.data(), static_cast<std::uint32_t>(c.size()), caps);
}

std::string OutputProfileEditor::ProfileOfId(Id runtimeId) const {
  if (runtimeId == 0u) return std::string();
  for (const DocObject* o : doc_.OfKind(kKind)) {
    if (HashId(o->name()) == runtimeId) return o->guid;
  }
  return std::string();
}

std::vector<OutputProfileChoice> OutputProfileEditor::Matrix(const DocBuild& build, std::uint32_t transport,
                                                             std::uint32_t layout, std::uint32_t channels,
                                                             std::uint32_t renderChannels,
                                                             std::uint32_t binauralPath,
                                                             const std::vector<Id>& order) const {
  std::vector<OutputProfileChoice> out;
  for (std::uint32_t k = 0; k < Count(names::kDeviceKinds); ++k) {
    OutputProfileChoice c;
    c.kind = k;
    c.resolved = Resolve(build, prof::DeviceInput{k, transport, layout, channels}, renderChannels, binauralPath, order);
    if (c.resolved.source == SND_OUTPUT_PROFILE_SOURCE_BANK) c.guid = ProfileOfId(c.resolved.profile);
    out.push_back(std::move(c));
  }
  return out;
}

std::vector<std::string> OutputProfileEditor::Diagnostics(const DocBuild& build, const std::vector<Id>& order) const {
  const std::vector<prof::Candidate> c = Candidates(build, order);
  auto nameOf = [&](const prof::Candidate& x) {
    const std::string g = ProfileOfId(x.id);
    const DocObject* o = g.empty() ? nullptr : doc_.Find(g);
    if (o != nullptr) return Quote(o->name());
    char b[24];
    std::snprintf(b, sizeof b, "%08x", static_cast<unsigned>(x.id));
    return Quote(b);
  };
  // lostOtherwise: beaten somewhere for a reason other than the bank registration order (editor-1: a row that
  // loses only to a later registered bank's equal row is not "never wins": another load order can change it).
  std::vector<bool> matches(c.size(), false), wins(c.size(), false), lostOtherwise(c.size(), false);
  std::set<std::pair<std::size_t, std::size_t>> bankTies;
  std::vector<std::pair<std::pair<std::size_t, std::size_t>, prof::DeviceInput>> bankTieAt;
  std::vector<std::set<std::size_t>> beatenBy(c.size());
  std::set<std::pair<std::size_t, std::size_t>> ties;
  std::vector<std::pair<std::pair<std::size_t, std::size_t>, prof::DeviceInput>> tieAt;
  // Every device the masks can name: the selection's own Matches / Precedes decide.
  for (std::uint32_t k = 0; k < Count(names::kDeviceKinds); ++k) {
    for (std::uint32_t t = 0; t < Count(names::kTransports); ++t) {
      for (std::uint32_t l = 0; l < Count(names::kSpeakerLayouts); ++l) {
        const prof::DeviceInput d{k, t, l, 2};
        std::size_t best = c.size();
        for (std::size_t i = 0; i < c.size(); ++i) {
          if (!prof::Matches(c[i], d)) continue;
          matches[i] = true;
          if (best == c.size() || prof::Precedes(c[i], c[best])) best = i;
        }
        if (best == c.size()) continue;
        wins[best] = true;
        for (std::size_t i = 0; i < c.size(); ++i) {
          if (i == best || !prof::Matches(c[i], d)) continue;
          beatenBy[i].insert(best);
          // A tie decided by the row order (name order in a bank): swapping the two rows swaps the winner.
          prof::Candidate a = c[best], b = c[i];
          std::swap(a.row, b.row);
          if (prof::Precedes(b, a) && ties.insert({best, i}).second) tieAt.push_back({{best, i}, d});
          // A tie decided by the bank order (equal rows in two banks): swapping the banks swaps the winner.
          prof::Candidate x = c[best], y = c[i];
          std::swap(x.bankSerial, y.bankSerial);
          const bool byBank = c[best].bankSerial != c[i].bankSerial && prof::Precedes(y, x);
          if (byBank && bankTies.insert({best, i}).second) bankTieAt.push_back({{best, i}, d});
          if (!byBank) lostOtherwise[i] = true;
        }
      }
    }
  }
  std::vector<std::string> out;
  for (std::size_t i = 0; i < c.size(); ++i) {
    if (!matches[i]) {
      out.push_back(nameOf(c[i]) + " matches no device");
    } else if (!wins[i] && lostOtherwise[i]) {
      std::string by;
      std::size_t n = 0;
      for (std::size_t w : beatenBy[i]) {
        if (n++ == 3u) {
          by += ", ...";
          break;
        }
        by += (by.empty() ? "" : ", ") + nameOf(c[w]);
      }
      out.push_back(nameOf(c[i]) + " never wins (every device it matches selects " + by + ")");
    }
  }
  for (const auto& [pair, d] : tieAt) {
    out.push_back(nameOf(c[pair.first]) + " wins over " + nameOf(c[pair.second]) +
                  " by name order (same specificity and priority), e.g. for " + DeviceText(d));
  }
  for (const auto& [pair, d] : bankTieAt) {
    out.push_back(nameOf(c[pair.first]) + " wins over " + nameOf(c[pair.second]) +
                  " by bank registration order (same specificity and priority in two banks; the later registered "
                  "bank wins: " + (order.empty() ? "the build order is assumed" : "the given order") +
                  "; a hot reload or the game's load order can change it), e.g. for " + DeviceText(d));
  }
  return out;
}

std::string OutputStateText(const snd_output_profile_state& s, const OutputProfileEditor* nameOf) {
  std::string who;
  if (s.source == SND_OUTPUT_PROFILE_SOURCE_BANK) {
    const std::string g = nameOf != nullptr ? nameOf->ProfileOfId(s.profile) : std::string();
    OutputProfileValues v;
    if (nameOf != nullptr && !g.empty() && nameOf->Get(g, &v)) {
      who = "profile " + Quote(v.name);
    } else {
      char b[24];
      std::snprintf(b, sizeof b, "%08x", static_cast<unsigned>(s.profile));
      who = std::string("profile ") + b;
    }
  } else if (s.source == SND_OUTPUT_PROFILE_SOURCE_BUILTIN) {
    who = "built-in profile";
  } else {
    who = "no profile (mode off)";
  }
  const prof::DeviceInput d{s.device_kind, s.device_transport, s.device_layout, s.device_channels};
  std::string out = who + " for " + DeviceText(d) + "/" + std::to_string(s.device_channels) + "ch: ";
  const std::string sp = SpatialModeName(s.spatial_effective), st = OutputStageName(s.stage),
                    la = LatencyPolicyName(s.latency_policy);
  out += (sp.empty() ? "spatial " + std::to_string(s.spatial_effective) : sp) + ", stage " +
         (st.empty() ? std::to_string(s.stage) : st) + ", latency " + (la.empty() ? std::to_string(s.latency_policy) : la);
  const char* mode = s.mode == SND_OUTPUT_PROFILE_AUTO ? "auto" : s.mode == SND_OUTPUT_PROFILE_MANUAL ? "manual" : "off";
  out += std::string("; mode ") + mode;
  static const struct {
    std::uint32_t bit;
    const char* text;
  } kFlags[] = {{SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, "device preview"},
                {SND_OUTPUT_PROFILE_FLAG_TRANSITIONING, "transitioning"},
                {SND_OUTPUT_PROFILE_FLAG_SNAPSHOT_MISSING, "snapshot missing"},
                {SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE, "surround"},
                {SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK, "surround fallback"},
                {SND_OUTPUT_PROFILE_FLAG_BINAURAL_FALLBACK, "binaural fallback"},
                {SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND, "manual profile not found"}};
  for (const auto& f : kFlags) {
    if ((s.flags & f.bit) != 0u) out += std::string(", ") + f.text;
  }
  out += "; changes " + std::to_string(s.change_count);
  return out;
}

}  // namespace snd::tool
