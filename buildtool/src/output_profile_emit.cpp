// Project kind "outputProfile" -> bank chunk OPRF (bank format 2.2, D-233 / D-234).
#include "output_profile_emit.hpp"

#include <bit>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string_view>

#include "snd/buildtool/output_profile_names.hpp"
#include "snd/format/bank_format.hpp"

namespace snd::buildtool::detail {
namespace {

namespace bf = bank_format;
namespace col = bf::col;
namespace names = output_profile;
using json::Value;

template <std::size_t N>
std::string NameList(const names::NameValue (&t)[N]) {
  std::string out;
  for (const names::NameValue& e : t) {
    if (!out.empty()) out += ", ";
    out += std::string(e.name);
  }
  return out;
}

// Array of names -> mask (bit = value). Absent / null / [] = 0. Unknown names and non-arrays are errors.
template <std::size_t N>
bool ReadMask(const Project& p, const Object& o, const char* key, const names::NameValue (&t)[N], bool required,
              Diagnostics& d, std::uint32_t* mask) {
  *mask = 0;
  const Value* v = o.doc.Find(key);
  if (v == nullptr || v->IsNull()) {
    if (!required) return true;
    p.ErrorAt(o, o.doc, std::string("outputProfile needs \"") + key + "\" (a non-empty array of names)", d);
    return false;
  }
  if (!v->IsArray()) {
    p.ErrorAt(o, *v, std::string("\"") + key + "\" must be an array of names", d);
    return false;
  }
  if (required && v->items.empty()) {
    p.ErrorAt(o, *v, std::string("\"") + key + "\" must not be empty", d);
    return false;
  }
  bool ok = true;
  for (const Value& item : v->items) {
    std::uint32_t value = 0;
    if (!item.IsString() || !names::FindValue(t, item.text, &value)) {
      p.ErrorAt(o, item,
                std::string("unknown ") + key + " name " + (item.IsString() ? "'" + item.text + "'" : "(non-string)") +
                    "; expected one of: " + NameList(t),
                d);
      ok = false;
      continue;
    }
    *mask |= 1u << value;
  }
  return ok;
}

template <std::size_t N>
bool ReadName(const Project& p, const Object& o, const char* key, const names::NameValue (&t)[N], Diagnostics& d,
              std::uint32_t* value) {
  *value = 0;  // INHERIT
  const Value* v = o.doc.Find(key);
  if (v == nullptr || v->IsNull()) return true;
  if (v->IsString() && names::FindValue(t, v->text, value)) return true;
  p.ErrorAt(o, *v, std::string("\"") + key + "\" must be one of: " + NameList(t), d);
  *value = 0;
  return false;
}

std::string Num(double x) {
  char b[32];
  std::snprintf(b, sizeof(b), "%g", x);
  return b;
}

// The reader also runs with FTZ/DAZ on (a job, or a caller that set them), so neither the range check nor
// the narrowing below may use a floating-point operation whose result FTZ/DAZ change (STATUS.md 5, 09:
// results do not depend on the calling thread's FTZ/DAZ).

// True when the finite x lies outside [lo, hi] (lo and hi are 0 or of magnitude >= FLT_MIN), as
// without DAZ. A double subnormal compares equal to 0 under DAZ; it lies strictly between -DBL_MIN and
// +DBL_MIN, so it is on the same side of every such bound as a float subnormal of its sign, and the
// checker's helper places it (bank_check.hpp OutsideRangeNoDaz). -0 is 0.
bool OutsideRange(double x, double lo, double hi) noexcept {
  const std::uint64_t b = std::bit_cast<std::uint64_t>(x);
  if ((b & 0x7FF0000000000000ull) == 0u && (b & 0x000FFFFFFFFFFFFFull) != 0u) {
    const float sameSide = std::bit_cast<float>((b >> 63) != 0u ? 0x80000001u : 0x00000001u);
    return bank_format::check::detail::OutsideRangeNoDaz(sameSide, static_cast<float>(lo), static_cast<float>(hi));
  }
  return !(x >= lo && x <= hi);
}

// x narrowed to float with IEEE round-to-nearest-even, as without FTZ/DAZ, so the bank bytes do not
// depend on the calling thread (1e-40 -> 0x000116C2 with FTZ on as off). Results of magnitude >= FLT_MIN
// are normal and FTZ does not change them; below that the float subnormal is rounded in integers
// (the double's bits; a double subnormal is below half of the smallest float subnormal: +-0).
float ToFloat(double x) noexcept {
  const std::uint64_t b = std::bit_cast<std::uint64_t>(x);
  const std::uint32_t e = static_cast<std::uint32_t>((b >> 52) & 0x7FFu);
  if (e >= 1023u - 126u) return static_cast<float>(x);  // |x| >= FLT_MIN (or inf / NaN): FTZ does not apply
  const std::uint32_t sign = (b >> 63) != 0u ? 0x80000000u : 0u;
  if (e == 0u) return std::bit_cast<float>(sign);  // 0 or a double subnormal (< 2^-1022): rounds to +-0
  // |x| = m * 2^(e - 1075) = m * 2^(e - 926) units of the smallest float subnormal (2^-149).
  const std::uint64_t m = (b & 0x000FFFFFFFFFFFFFull) | (1ull << 52);
  const std::uint32_t s = 926u - e;                      // > 29, since e < 897
  if (s > 54u) return std::bit_cast<float>(sign);        // m < 2^53 <= half a unit: rounds to +-0
  std::uint64_t q = m >> s;
  const std::uint64_t rem = m & ((1ull << s) - 1u), half = 1ull << (s - 1u);
  if (rem > half || (rem == half && (q & 1u) != 0u)) ++q;  // nearest, ties to even (q = 2^23 is FLT_MIN)
  return std::bit_cast<float>(sign | static_cast<std::uint32_t>(q));
}

// Number in [lo, hi] (checked as a double, before narrowing to float).
bool ReadNumber(const Project& p, const Object& o, const char* key, double lo, double hi, double def, Diagnostics& d,
                float* out) {
  *out = static_cast<float>(def);
  const Value* v = o.doc.Find(key);
  if (v == nullptr || v->IsNull()) return true;
  double x = 0;
  if (!v->AsDouble(&x)) {
    p.ErrorAt(o, *v, std::string("\"") + key + "\" must be a finite number", d);
    return false;
  }
  if (OutsideRange(x, lo, hi)) {
    p.ErrorAt(o, *v, std::string("\"") + key + "\" must be in [" + Num(lo) + ", " + Num(hi) + "] (got " + v->text + ")",
              d);
    return false;
  }
  *out = ToFloat(x);
  return true;
}

}  // namespace

bool ReadOutputProfile(const Project& p, const Object& o, Diagnostics& d, OutputProfileRow* out) {
  OutputProfileRow r;
  r.object = &o;
  bool ok = ReadMask(p, o, "deviceKinds", names::kDeviceKinds, true, d, &r.kindMask);
  ok = ReadMask(p, o, "transports", names::kTransports, false, d, &r.transportMask) && ok;
  ok = ReadMask(p, o, "speakerLayouts", names::kSpeakerLayouts, false, d, &r.layoutMask) && ok;
  if (const Value* sv = o.doc.Find("snapshot"); sv != nullptr && !sv->IsNull()) {
    const Object* s = p.Resolve(o, *sv, Kind::Snapshot, d);
    if (s == nullptr) {
      ok = false;
    } else {
      r.snapshot = s->id;
    }
  }
  ok = ReadName(p, o, "spatial", names::kSpatialModes, d, &r.spatialMode) && ok;
  ok = ReadName(p, o, "latency", names::kLatencyPolicies, d, &r.latencyPolicy) && ok;
  ok = ReadName(p, o, "stage", names::kOutputStages, d, &r.stagePreset) && ok;
  ok = ReadNumber(p, o, "latencyOffsetMs", -1000.0, 1000.0, 0.0, d, &r.latencyOffsetMs) && ok;
  ok = ReadNumber(p, o, "stageAmount", 0.0, 1.0, 1.0, d, &r.stageAmount) && ok;
  ok = ReadNumber(p, o, "transitionMs", 0.0, 10000.0, -1.0, d, &r.transitionMs) && ok;
  if (const Value* pv = o.doc.Find("priority"); pv != nullptr && !pv->IsNull()) {
    std::uint64_t pr = 0;
    if (!pv->AsU64(&pr) || pr > 0xFFFFFFFFull) {
      p.ErrorAt(o, *pv, "\"priority\" must be an integer in [0, 4294967295]", d);
      ok = false;
    } else {
      r.priority = static_cast<std::uint32_t>(pr);
    }
  }
  *out = r;
  return ok;
}

namespace {

// Rows a and b of one bank can both match one device: the kinds intersect, and so do the
// transports and the layouts (an empty mask matches every value).
bool Overlap(std::uint32_t a, std::uint32_t b) { return a == 0u || b == 0u || (a & b) != 0u; }
std::uint32_t Specificity(const OutputProfileRow& r) {
  return (r.transportMask != 0u ? 2u : 0u) + (r.layoutMask != 0u ? 1u : 0u);
}
std::string FirstSharedKind(std::uint32_t mask) {
  for (const names::NameValue& e : names::kDeviceKinds) {
    if ((mask & (1u << e.value)) != 0u) return std::string(e.name);
  }
  return std::string();
}

void CheckSnapshotBank(const Project& p, const Object& o, const BankReachFn& reach, Diagnostics& d) {
  const Value* sv = o.doc.Find("snapshot");
  if (sv == nullptr || sv->IsNull()) return;
  Diagnostics quiet;  // an unresolved reference was reported by ReadOutputProfile
  const Object* s = p.Resolve(o, *sv, Kind::Snapshot, quiet);
  if (s == nullptr) return;
  if (s->bank.empty()) {
    // A snapshot without "bank" is never emitted: the row would carry an id no bank defines.
    p.ErrorAt(o, *sv, "outputProfile '" + o.name + "' maps snapshot '" + s->name + "', which is in no bank", d);
    return;
  }
  if (o.bank.empty() || reach(o.bank, s->bank)) return;
  p.ErrorAt(o, *sv,
            "snapshot '" + s->name + "' belongs to bank '" + s->bank + "' but bank '" + o.bank +
                "' does not depend on it",
            d);
}

}  // namespace

void CheckOutputProfiles(const Project& p, const BankReachFn& reach, Diagnostics& d) {
  std::map<std::string, std::vector<OutputProfileRow>> byBank;  // rows that read without error
  std::map<std::string, std::uint32_t> counts;
  for (const Object* o : p.OfKind(Kind::OutputProfile)) {
    OutputProfileRow r;
    const bool ok = ReadOutputProfile(p, *o, d, &r);
    CheckSnapshotBank(p, *o, reach, d);
    if (o->bank.empty()) {
      p.WarnAt(*o, o->doc, "outputProfile without \"bank\" is not built into any bank", d);
      continue;
    }
    if (++counts[o->bank] == kMaxOutputProfilesPerBank + 1u) {
      p.ErrorAt(*o, o->doc,
                "bank '" + o->bank + "' has more than " + std::to_string(kMaxOutputProfilesPerBank) +
                    " output profiles (the runtime reads at most " + std::to_string(kMaxOutputProfilesPerBank) + ")",
                d);
    }
    if (ok) byBank[o->bank].push_back(r);
  }
  // Rows are in name order (OfKind), so the earlier name wins a tie at run time (smaller row).
  for (const auto& [bank, rows] : byBank) {
    for (std::size_t j = 1; j < rows.size(); ++j) {
      const OutputProfileRow& b = rows[j];
      for (std::size_t i = 0; i < j; ++i) {
        const OutputProfileRow& a = rows[i];
        if (Specificity(a) != Specificity(b) || a.priority != b.priority) continue;
        if ((a.kindMask & b.kindMask) == 0u || !Overlap(a.transportMask, b.transportMask) ||
            !Overlap(a.layoutMask, b.layoutMask)) {
          continue;
        }
        p.WarnAt(*b.object, b.object->doc,
                 "outputProfile '" + b.object->name + "' and '" + a.object->name + "' of bank '" + bank +
                     "' match the same device (kind '" + FirstSharedKind(a.kindMask & b.kindMask) +
                     "') with the same specificity and priority: '" + a.object->name + "' wins by name order",
                 d);
        break;
      }
    }
  }
}

std::vector<const Object*> EmitOutputProfiles(const Project& p, const std::string& bank, TableBuilder& oprf) {
  std::vector<const Object*> written;
  Diagnostics quiet;  // reported once by CheckOutputProfiles
  for (const Object* o : p.OfKind(Kind::OutputProfile)) {
    if (o->bank != bank || written.size() >= kMaxOutputProfilesPerBank) continue;
    OutputProfileRow r;
    if (!ReadOutputProfile(p, *o, quiet, &r)) continue;
    const std::uint32_t row = oprf.AddRow();
    oprf.U32(col::OPRF_id, row, o->id);
    oprf.U32(col::OPRF_kindMask, row, r.kindMask);
    oprf.U32(col::OPRF_transportMask, row, r.transportMask);
    oprf.U32(col::OPRF_layoutMask, row, r.layoutMask);
    oprf.U32(col::OPRF_snapshot, row, r.snapshot);
    oprf.U32(col::OPRF_spatialMode, row, r.spatialMode);
    oprf.U32(col::OPRF_latencyPolicy, row, r.latencyPolicy);
    oprf.F32(col::OPRF_latencyOffsetMs, row, r.latencyOffsetMs);
    oprf.U32(col::OPRF_stagePreset, row, r.stagePreset);
    oprf.F32(col::OPRF_stageAmount, row, r.stageAmount);
    oprf.F32(col::OPRF_transitionMs, row, r.transitionMs);
    oprf.U32(col::OPRF_priority, row, r.priority);
    written.push_back(o);
  }
  return written;
}

}  // namespace snd::buildtool::detail
