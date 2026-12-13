// Material table editor model: the materials' modal properties and the modal template
// (material_editor.hpp MaterialModal; project-format.md materialTable "modal", D-253).
#include <cmath>

#include "snd/tool/material_editor.hpp"

namespace snd::tool {
namespace {

using json::Value;

bool In(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }

const Value* ModalOf(const ProjectDocument& doc, const std::string& guid, const std::string& material) {
  const DocObject* o = doc.Find(guid);
  const Value* all = o != nullptr ? o->doc.Find("modal") : nullptr;
  const Value* m = all != nullptr && all->IsObject() ? all->Find(material) : nullptr;
  return m != nullptr && m->IsObject() ? m : nullptr;
}

Value* MemberOf(Value& o, const std::string& k) {
  if (!o.IsObject()) return nullptr;
  for (json::Member& m : o.members) {
    if (m.first == k) return &m.second;
  }
  return nullptr;
}

// The "modal" member of a material as the project writes it: members in the spec's order, the
// build's defaults left out.
Value ModalJson(const MaterialModal& m, const Value* oldAnalyze) {
  Value v = json::MakeObject();
  if (m.analyzeFile.empty()) {
    Value modes = json::MakeArray();
    for (const ModalMode& x : m.modes) {
      Value t = json::MakeArray();
      t.items.push_back(Number(x.hz));
      t.items.push_back(Number(x.decaySeconds));
      t.items.push_back(Number(x.amplitude));
      modes.items.push_back(std::move(t));
    }
    if (!modes.items.empty()) json::Add(v, "modes", std::move(modes));
  } else {
    Value a = oldAnalyze != nullptr && oldAnalyze->IsObject() ? *oldAnalyze : json::MakeObject();
    SetMember(a, "file", String(m.analyzeFile), SpecMemberOrder("materialTable", "modal.*.analyze"));
    json::Add(v, "analyze", std::move(a));
  }
  if (m.noise) json::Add(v, "excitation", String("noise"));
  if (m.burstMs != 0.0f) json::Add(v, "burstMs", Number(m.burstMs));
  if (m.hardnessHz != 0.0f) json::Add(v, "hardnessHz", Number(m.hardnessHz));
  if (m.jitterCents != 0.0f) json::Add(v, "jitterCents", Number(m.jitterCents));
  if (m.decayScale != 1.0f) json::Add(v, "decayScale", Number(m.decayScale));
  if (m.referenceMassKg != 0.0f) json::Add(v, "referenceMassKg", Number(m.referenceMassKg));
  return v;
}

}  // namespace

bool ValidMaterialModal(const MaterialModal& m) {
  if (m.analyzeFile.empty() && m.modes.size() > MaterialModal::kMaxModes) return false;
  for (const ModalMode& x : m.modes) {
    if (!In(x.hz, 1.0f, 192000.0f) || !In(x.decaySeconds, 0.001f, 60.0f) || !In(x.amplitude, -16.0f, 16.0f)) return false;
  }
  return In(m.burstMs, 0.0f, 100.0f) && In(m.hardnessHz, 0.0f, 192000.0f) && In(m.jitterCents, 0.0f, 100.0f) &&
         In(m.decayScale, 0.01f, 100.0f) && In(m.referenceMassKg, 0.0f, 1.0e6f);
}

bool MaterialEditor::HasModal(const std::string& material) const {
  return valid() && ModalOf(doc_, guid_, material) != nullptr;
}

MaterialModal MaterialEditor::Modal(const std::string& material) const {
  MaterialModal m;
  const Value* v = valid() ? ModalOf(doc_, guid_, material) : nullptr;
  if (v == nullptr) return m;
  const Value* modes = v->Find("modes");
  if (modes != nullptr && modes->IsArray()) {
    for (const Value& t : modes->items) {
      ModalMode x;
      x.hz = static_cast<float>(NumberAt(t, "[0]", x.hz));
      x.decaySeconds = static_cast<float>(NumberAt(t, "[1]", x.decaySeconds));
      x.amplitude = static_cast<float>(NumberAt(t, "[2]", x.amplitude));
      m.modes.push_back(x);
    }
  }
  m.analyzeFile = StringAt(*v, "analyze.file");
  m.noise = StringAt(*v, "excitation") == "noise";
  m.burstMs = static_cast<float>(NumberAt(*v, "burstMs", 0.0));
  m.hardnessHz = static_cast<float>(NumberAt(*v, "hardnessHz", 0.0));
  m.jitterCents = static_cast<float>(NumberAt(*v, "jitterCents", 0.0));
  m.decayScale = static_cast<float>(NumberAt(*v, "decayScale", 1.0));
  m.referenceMassKg = static_cast<float>(NumberAt(*v, "referenceMassKg", 0.0));
  return m;
}

bool MaterialEditor::SetModal(const std::string& material, const MaterialModal& m) {
  if (IndexOf(material) < 0 || !ValidMaterialModal(m)) return false;
  const Value* old = ModalOf(doc_, guid_, material);
  const Value v = ModalJson(m, old != nullptr ? old->Find("analyze") : nullptr);
  if (old != nullptr && JsonSameMeaning(*old, v)) return true;  // D-177b
  return doc_.Modify(guid_, [&](Value& d) {
    Value* all = MemberOf(d, "modal");
    if (all == nullptr || !all->IsObject()) {
      SetMember(d, "modal", json::MakeObject(), SpecMemberOrder("materialTable", ""));
      all = MemberOf(d, "modal");
    }
    SetMember(*all, material, v, nullptr);
    return true;
  });
}

bool MaterialEditor::ClearModal(const std::string& material) {
  if (!HasModal(material)) return true;
  return doc_.Modify(guid_, [&](Value& d) {
    Value* all = MemberOf(d, "modal");
    if (all == nullptr) return false;
    for (std::size_t i = 0; i < all->members.size(); ++i) {
      if (all->members[i].first == material) {
        all->members.erase(all->members.begin() + static_cast<std::ptrdiff_t>(i));
        break;
      }
    }
    if (all->members.empty()) {
      for (std::size_t i = 0; i < d.members.size(); ++i) {
        if (d.members[i].first == "modal") {
          d.members.erase(d.members.begin() + static_cast<std::ptrdiff_t>(i));
          break;
        }
      }
    }
    return true;
  });
}

bool MaterialEditor::SetModalTemplate(const std::string& ev) {
  if (!valid()) return false;
  if (!ev.empty() && ModalTemplate() == NormalizeGuid(ev)) return true;  // D-177b
  if (ev.empty()) return FindPath(doc_.Find(guid_)->doc, "modalTemplate") == nullptr || doc_.Erase(guid_, "modalTemplate");
  const DocObject* e = doc_.Find(ev);
  return e != nullptr && e->kind() == "event" && doc_.Set(guid_, "modalTemplate", String(e->guid));
}

std::string MaterialEditor::ModalTemplate() const {
  return valid() ? EventRef(StringAt(doc_.Find(guid_)->doc, "modalTemplate")) : std::string();
}

}  // namespace snd::tool
