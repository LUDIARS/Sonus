// Output profiles, the fifth tab of the mixer structure screen (WP-11; project-format.md "outputProfile",
// bank format 2.2 OPRF): the profile list (new / remove / rename), every member of the selected profile, the
// device-kind matrix (what the runtime chooses for each kind, the winner of the selected profile highlighted),
// the diagnostics (rows that never win, ties by name order or by bank registration order) and the device preview
// ("pretend the device is X" on the connected game or the preview engine) with the destination's state line.
// The matrix states what it assumes: the render channels and binaural path of the system that renders (picked
// here), and the bank registration order (the connected game's, the preview engine's load order, or the build
// order when neither is known).
//
// A thin view: every edit goes through OutputProfileEditor (one undo step, D-177), the matrix and the
// diagnostics come from OutputProfileEditor on the document's current build, the device preview and the state
// from AuditionRouter. No rule of its own.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <optional>

#include "editor_util.hpp"
#include "snd/buildtool/output_profile_names.hpp"
#include "snd/config.h"
#include "snd/format/bank_check.hpp"
#include "snd/tool/doc_build.hpp"
#include "snd/tool/live_sync.hpp"
#include "snd/tool/output_profile_editor.hpp"
#include "snd/tool/preview.hpp"
#include "snd/tool/ui/app.hpp"
#include "snd/tool/ui/kit.hpp"
#include "snd/tool/ui/layout_metrics.hpp"
#include "snd/tool/ui/views.hpp"

namespace snd::tool::ui {
namespace {

constexpr float kRow = 26.0f;
constexpr float kListW = 230.0f;
namespace names = ::snd::buildtool::output_profile;
namespace chk = ::snd::bank_format::check::detail;
// The counts of the build tool's names tables (dense, in value order).
constexpr std::uint32_t kKinds = static_cast<std::uint32_t>(std::size(names::kDeviceKinds));
constexpr std::uint32_t kTransports = static_cast<std::uint32_t>(std::size(names::kTransports));
constexpr std::uint32_t kLayouts = static_cast<std::uint32_t>(std::size(names::kSpeakerLayouts));
constexpr std::uint32_t kSpatialModes = static_cast<std::uint32_t>(std::size(names::kSpatialModes));
constexpr std::uint32_t kLatencyPolicies = static_cast<std::uint32_t>(std::size(names::kLatencyPolicies));
constexpr std::uint32_t kStages = static_cast<std::uint32_t>(std::size(names::kOutputStages));

// The transition time a newly authored transition starts from: the create-time config's default.
float DefaultTransitionMs() {
  snd_config c;
  snd_config_init(&c);
  return c.output_profile_transition_ms;
}

const char* BinauralPathName(std::uint32_t p) {
  switch (p) {
    case SND_BINAURAL_PATH_NONE: return "none";
    case SND_BINAURAL_PATH_VOICE: return "per voice";
    case SND_BINAURAL_PATH_VIRTUALISER: return "virtualiser";
    default: return "?";
  }
}

// The bank registration order of the system that renders, and where it comes from: the connected game's (the
// live link's order, hot reloads included), the preview engine's load order, or none (the build order is
// assumed).
std::vector<Id> BankOrder(App& app, std::string* source) {
  AuditionRouter* router = app.workspace().audition;
  const bool game = router == nullptr || router->target() == AuditionTarget::Game;
  if (game) {
    const LiveSync* live = app.session().live();
    if (live != nullptr && app.session().connection().state() == LinkState::Online &&
        live->phase() == LivePhase::Live && !live->registrationOrder().empty()) {
      *source = "the game's registration order";
      return live->registrationOrder();
    }
  } else if (app.workspace().preview != nullptr) {
    std::vector<Id> o = app.workspace().preview->BankOrder();
    if (!o.empty()) {
      *source = "the preview engine's load order";
      return o;
    }
  }
  *source = "the build order (assumed: not connected)";
  return {};
}

std::vector<PickerItem> NamesOf(std::string (*name)(std::uint32_t), std::uint32_t n) {
  std::vector<PickerItem> v;
  for (std::uint32_t i = 0; i < n; ++i) v.push_back(PickerItem{name(i), std::to_string(i)});
  return v;
}
std::uint32_t ToU32(const std::string& s) {
  return s.empty() ? 0u : static_cast<std::uint32_t>(std::strtoul(s.c_str(), nullptr, 10));
}

// The document's build for the matrix and the warnings: the one LiveSync keeps (it builds the attached document
// at every session tick, thinned, connected or not; the same build the live link and the problems list use).
// `note` says when it is not of the document's current revision. Only when the session has no LiveSync (no
// document attached to it) is the document built here, cached by document revision and rebuilt when it changes.
const DocBuild* CurrentBuild(App& app, ProjectDocument& d, std::string* note) {
  note->clear();
  if (const LiveSync* live = app.session().live(); live != nullptr) {
    if (live->currentRevision() == ~0ull) {
      *note = live->builtRevision() == d.revision() ? "" : "building...";
      return nullptr;
    }
    if (live->currentRevision() != d.revision()) {
      *note = live->builtRevision() == d.revision()
                  ? "the latest edit does not build: showing the last build that did (see the problems list)"
                  : "updating: showing the previous edit's build";
    }
    return &live->current();
  }
  BusesView& bv = app.view().buses;
  if (bv.profileBuild == nullptr || bv.profileBuildRevision != d.revision()) {
    bv.profileBuild = std::make_shared<DocBuild>(BuildDocument(d));
    bv.profileBuildRevision = d.revision();
  }
  return bv.profileBuild.get();
}

// A list member as toggles (one per value), in columns.
void ListToggles(Kit& kit, const std::string& id, const std::vector<std::uint32_t>& on, std::uint32_t n,
                 std::string (*name)(std::uint32_t), std::function<bool(std::vector<std::uint32_t>)> set, App* app,
                 const std::string& refused, float x, float y, float w, std::uint32_t columns) {
  const float cw = w / static_cast<float>(columns);
  for (std::uint32_t v = 0; v < n; ++v) {
    const bool has = std::find(on.begin(), on.end(), v) != on.end();
    std::vector<std::uint32_t> next = on;
    if (has) {
      next.erase(std::remove(next.begin(), next.end(), v), next.end());
    } else {
      next.push_back(v);
    }
    kit.Toggle(id + "." + std::to_string(v), name(v), has, [set, next, app, refused] {
      if (!set(next)) app->Message(refused);
    }, x + cw * static_cast<float>(v % columns), y + kRow * static_cast<float>(v / columns), cw - 4.0f);
  }
}

void Members(Kit& kit, ProjectDocument* d, const std::string& g, float w, float height) {
  App* app = &kit.app();
  OutputProfileEditor ed(*d);
  OutputProfileValues v;
  if (!ed.Get(g, &v)) return;
  float y = 0.0f;
  kit.PickField("op.bank", "Bank", RefName(*d, "bank", v.bank, "(none)"), "Bank", [d] { return DocItems(*d, "bank"); },
                [d, g](const std::string& b) { OutputProfileEditor(*d).SetBank(g, b); }, 0, y, w);
  y += kRow;
  kit.Label("op.kinds.title", "Device kinds", 0, y, w);
  y += 20.0f;
  ListToggles(kit, "op.kind", v.deviceKinds, kKinds, DeviceKindName,
              [d, g](std::vector<std::uint32_t> k) { return OutputProfileEditor(*d).SetDeviceKinds(g, k); }, app,
              "device kinds refused: a profile needs at least one device kind", 0, y, w, 3);
  y += kRow * static_cast<float>((kKinds + 2u) / 3u);
  kit.Label("op.transports.title", "Transports (none = any; a transport-only row never matches an unknown transport)", 0,
            y, w);
  y += 20.0f;
  ListToggles(kit, "op.transport", v.transports, kTransports, TransportName,
              [d, g](std::vector<std::uint32_t> t) { return OutputProfileEditor(*d).SetTransports(g, t); }, app,
              "transports refused: a value the build does not know, or the profile is gone", 0, y, w, 4);
  y += kRow * static_cast<float>((kTransports + 3u) / 4u);
  kit.Label("op.layouts.title", "Speaker layouts (none = any)", 0, y, w);
  y += 20.0f;
  ListToggles(kit, "op.layout", v.speakerLayouts, kLayouts, SpeakerLayoutName,
              [d, g](std::vector<std::uint32_t> l) { return OutputProfileEditor(*d).SetSpeakerLayouts(g, l); }, app,
              "speaker layouts refused: a value the build does not know, or the profile is gone", 0, y, w, 4);
  y += kRow * static_cast<float>((kLayouts + 3u) / 4u);
  kit.PickField("op.snapshot", "Snapshot", v.snapshot.empty() ? "(none)" : RefName(*d, "snapshot", v.snapshot), "Snapshot",
                [d] { return DocItems(*d, "snapshot", "(none)"); },
                [d, g, app](const std::string& s) {
                  if (!OutputProfileEditor(*d).SetSnapshot(g, s)) app->Message("refused: the snapshot is in no bank");
                },
                0, y, w);
  y += kRow;
  kit.PickField("op.spatial", "Spatial", SpatialModeName(v.spatial), "Spatial mode",
                [] { return NamesOf(SpatialModeName, kSpatialModes); },
                [d, g](const std::string& s) { OutputProfileEditor(*d).SetSpatial(g, ToU32(s)); }, 0, y, w);
  y += kRow;
  const std::uint32_t latency = v.latency, stage = v.stage;
  const float offset = v.latencyOffsetMs, amount = v.stageAmount;
  kit.PickField("op.latency", "Latency", LatencyPolicyName(latency), "Latency policy",
                [] { return NamesOf(LatencyPolicyName, kLatencyPolicies); },
                [d, g, offset](const std::string& s) { OutputProfileEditor(*d).SetLatency(g, ToU32(s), offset); }, 0, y,
                w * 0.5f - 4.0f);
  NumberSpec os;
  os.value = offset;
  os.step = 1.0;
  os.minValue = -static_cast<double>(chk::kMaxLatencyOffsetMs);  // the bank checker's range
  os.maxValue = static_cast<double>(chk::kMaxLatencyOffsetMs);
  os.unit = "ms";
  os.decimals = 1;
  kit.NumberField("op.offset", "Offset", os,
                  [d, g, latency](double ms, std::uint32_t) {
                    return OutputProfileEditor(*d).SetLatency(g, latency, static_cast<float>(ms));
                  },
                  w * 0.5f, y, w * 0.5f, 60.0f);
  y += kRow;
  kit.PickField("op.stage", "Stage", OutputStageName(stage), "Output stage",
                [] { return NamesOf(OutputStageName, kStages); },
                [d, g, amount](const std::string& s) { OutputProfileEditor(*d).SetStage(g, ToU32(s), amount); }, 0, y,
                w * 0.5f - 4.0f);
  NumberSpec as;
  as.value = amount;
  as.step = 0.05;
  as.minValue = 0.0;  // the bank checker's range of stageAmount
  as.maxValue = 1.0;
  as.decimals = 2;
  kit.NumberField("op.amount", "Amount", as,
                  [d, g, stage](double a, std::uint32_t) {
                    return OutputProfileEditor(*d).SetStage(g, stage, static_cast<float>(a));
                  },
                  w * 0.5f, y, w * 0.5f, 60.0f);
  y += kRow;
  const bool authored = v.transitionMs.has_value();
  kit.Toggle("op.transition.on", authored ? "transition (authored)" : "transition: the config's", authored, [d, g, authored] {
    OutputProfileEditor(*d).SetTransitionMs(g, authored ? std::nullopt : std::optional<float>(DefaultTransitionMs()));
  }, 0, y, w * 0.5f - 4.0f);
  NumberSpec ts;
  ts.value = authored ? *v.transitionMs : 0.0;
  ts.step = 10.0;
  ts.minValue = 0.0;
  ts.maxValue = static_cast<double>(chk::kMaxTransitionMs);
  ts.unit = "ms";
  ts.decimals = 0;
  ts.enabled = authored;
  kit.NumberField("op.transition", "Time", ts,
                  [d, g](double ms, std::uint32_t) { return OutputProfileEditor(*d).SetTransitionMs(g, static_cast<float>(ms)); },
                  w * 0.5f, y, w * 0.5f, 60.0f);
  y += kRow;
  NumberSpec ps;
  ps.value = v.priority;
  ps.step = 1.0;
  ps.minValue = 0.0;
  ps.maxValue = 4294967295.0;
  ps.integer = true;
  ps.decimals = 0;
  kit.NumberField("op.priority", "Priority", ps,
                  [d, g](double p, std::uint32_t) {
                    std::uint32_t n = 0;
                    return WholeU32(p, &n) && OutputProfileEditor(*d).SetPriority(g, n);
                  },
                  0, std::min(y, height - kRow), w);
}

void MatrixAndDiagnostics(Kit& kit, ProjectDocument* d, const DocBuild* build, const std::string& buildNote,
                          const std::string& selected, float w, float height) {
  BusesView& bv = kit.app().view().buses;
  BusesView* bvp = &bv;
  OutputProfileEditor ed(*d);
  float y = 0.0f;
  kit.Title("op.matrix.title",
            "What the runtime picks (" + TransportName(bv.previewTransport) + ", " + SpeakerLayoutName(bv.previewLayout) +
                ", " + std::to_string(bv.previewChannels) + "ch device)",
            0, y, w);
  y += 24.0f;
  // The caps of the system that renders, as assumed here (the author picks them).
  kit.PickField("op.caps.render", "Render", std::to_string(bv.capsRenderChannels) + "ch", "Render channels",
                [] { return std::vector<PickerItem>{{"2ch", "2"}, {"4ch", "4"}, {"6ch", "6"}, {"8ch", "8"}}; },
                [bvp](const std::string& s) { bvp->capsRenderChannels = ToU32(s); }, 0, y, w * 0.5f - 4.0f);
  kit.PickField("op.caps.binaural", "Binaural path", BinauralPathName(bv.capsBinauralPath), "Binaural path",
                [] {
                  return std::vector<PickerItem>{{"none", std::to_string(SND_BINAURAL_PATH_NONE)},
                                                 {"per voice", std::to_string(SND_BINAURAL_PATH_VOICE)},
                                                 {"virtualiser", std::to_string(SND_BINAURAL_PATH_VIRTUALISER)}};
                },
                [bvp](const std::string& s) { bvp->capsBinauralPath = ToU32(s); }, w * 0.5f, y, w * 0.5f);
  y += kRow;
  std::string orderSource;
  const std::vector<Id> order = BankOrder(kit.app(), &orderSource);
  kit.Label("op.caps.note",
            "Assumes: render " + std::to_string(bv.capsRenderChannels) + "ch, binaural path " +
                BinauralPathName(bv.capsBinauralPath) + "; ties across banks by " + orderSource + ".",
            0, y, w, 18.0f, 0.5f);
  y += 20.0f;
  if (!buildNote.empty()) {
    kit.Label("op.matrix.note", buildNote, 0, y, w, 18.0f, 0.5f);
    y += 20.0f;
  }
  if (build == nullptr || !build->ok) {
    kit.Label("op.matrix.nobuild", "the project does not build: see the problems list", 0, y, w);
    return;
  }
  const std::vector<OutputProfileChoice> m = ed.Matrix(*build, bv.previewTransport, bv.previewLayout, bv.previewChannels,
                                                       bv.capsRenderChannels, bv.capsBinauralPath, order);
  for (const OutputProfileChoice& c : m) {
    OutputProfileValues v;
    const std::string who = c.guid.empty() ? (c.resolved.source == SND_OUTPUT_PROFILE_SOURCE_BANK ? "(another bank's row)"
                                                                                                   : "built-in")
                                           : (ed.Get(c.guid, &v) ? v.name : c.guid);
    const bool mine = !selected.empty() && c.guid == selected;
    kit.Label("op.matrix." + std::to_string(c.kind),
              (mine ? "> " : "  ") + DeviceKindName(c.kind) + ": " + who + " (" + SpatialModeName(c.resolved.spatialEffective) +
                  ", stage " + OutputStageName(c.resolved.fields.stage) + ")",
              0, y, w, 18.0f, mine ? 0.65f : 0.55f);
    y += 18.0f;
  }
  y += 8.0f;
  const std::vector<std::string> diag = ed.Diagnostics(*build, order);
  kit.Title("op.diag.title", "Warnings (" + std::to_string(diag.size()) + ")", 0, y, w);
  y += 24.0f;
  const std::uint32_t per = static_cast<std::uint32_t>(std::max(1.0f, (height - y - 30.0f) / 18.0f));
  const std::uint32_t first = kit.Pager("op.diag.pager", static_cast<std::uint32_t>(diag.size()), per, &bv.profileDiagPage,
                                        0, height - 26.0f, w);
  for (std::uint32_t i = first; i < diag.size() && i < first + per; ++i) {
    kit.Label("op.diag." + std::to_string(i - first), diag[i], 0, y, w, 18.0f, 0.5f);
    y += 18.0f;
  }
}

void DevicePreview(Kit& kit, ProjectDocument* d, float w) {
  App* app = &kit.app();
  BusesView& bv = app->view().buses;
  BusesView* bvp = &bv;
  AuditionRouter* router = app->workspace().audition;
  float y = 0.0f;
  kit.Title("op.dp.title", "Device preview", 0, y, w);
  y += 24.0f;
  kit.PickField("op.dp.kind", "Kind", DeviceKindName(bv.previewKind), "Device kind",
                [] { return NamesOf(DeviceKindName, kKinds); },
                [bvp](const std::string& s) { bvp->previewKind = ToU32(s); }, 0, y, w * 0.5f - 4.0f);
  kit.PickField("op.dp.transport", "Transport", TransportName(bv.previewTransport), "Transport",
                [] { return NamesOf(TransportName, kTransports); },
                [bvp](const std::string& s) { bvp->previewTransport = ToU32(s); }, w * 0.5f, y, w * 0.5f);
  y += kRow;
  kit.PickField("op.dp.layout", "Layout", SpeakerLayoutName(bv.previewLayout), "Speaker layout",
                [] { return NamesOf(SpeakerLayoutName, kLayouts); },
                [bvp](const std::string& s) { bvp->previewLayout = ToU32(s); }, 0, y, w * 0.5f - 4.0f);
  NumberSpec cs;
  cs.value = bv.previewChannels;
  cs.step = 1.0;
  cs.minValue = 0.0;
  cs.maxValue = 8.0;
  cs.integer = true;
  cs.decimals = 0;
  cs.document = false;
  kit.NumberField("op.dp.channels", "Channels", cs,
                  [bvp](double c, std::uint32_t) {
                    std::uint32_t n = 0;
                    if (!WholeU32(c, &n) || n > 8u) return false;
                    bvp->previewChannels = n;
                    return true;
                  },
                  w * 0.5f, y, w * 0.5f);
  y += kRow;
  const std::string forcedName =
      bv.previewProfile.empty() ? "(by the device)" : RefName(*d, "outputProfile", bv.previewProfile);
  kit.PickField("op.dp.profile", "Force", forcedName, "Profile to force",
                [d] { return DocItems(*d, "outputProfile", "(by the device)"); },
                [bvp](const std::string& g) { bvp->previewProfile = g; }, 0, y, w);
  y += kRow;
  std::string why = "no audition destination";
  const bool can = router != nullptr && router->DevicePreviewAvailable(&why);
  OutputProfileValues forced;
  const Id profile =
      !bv.previewProfile.empty() && OutputProfileEditor(*d).Get(bv.previewProfile, &forced) ? forced.runtimeId : 0u;
  const core::profile::DeviceInput device{bv.previewKind, bv.previewTransport, bv.previewLayout, bv.previewChannels};
  kit.Action("op.dp.set", "Preview device", [router, device, profile, app] {
    const AuditionResult r = router->SetOutputDevice(device, profile);
    if (!r.ok) app->Message("device preview: " + r.error);
  }, 0, y, w * 0.5f - 4.0f, 22.0f, can);
  kit.Action("op.dp.release", "Release", [router, app] {
    const AuditionResult r = router->ReleaseOutputDevice();
    if (!r.ok) app->Message("device preview: " + r.error);
  }, w * 0.5f, y, w * 0.5f, 22.0f, router != nullptr && router->ReleaseAvailable());
  y += kRow;
  if (!can) {
    kit.Label("op.dp.why", why, 0, y, w, 20.0f, 0.55f);
    y += 20.0f;
  }
  snd_output_profile_state s{};
  OutputProfileEditor ed(*d);
  const bool known = router != nullptr && router->OutputState(&s);
  kit.Label("op.dp.state", known ? OutputStateText(s, &ed) : "state: not known yet", 0, y, w, 20.0f, 0.55f);
  y += 20.0f;
  kit.Label("op.dp.note",
            router != nullptr && router->target() == AuditionTarget::Preview
                ? "The preview engine detects no device: it shows the unknown device until you pick one here. It "
                  "loads no language banks: the profiles of a language bank are not in its selection."
                : "The game keeps a device preview after a disconnect unless released.",
            0, y, w, 20.0f, 0.5f);
}

}  // namespace

void DeclareOutputProfiles(tela::Document& doc, ViewContext& ctx, float width, float height) {
  Kit kit(doc, ctx);
  App* app = ctx.app;
  ProjectDocument* d = app->document();
  if (d == nullptr) return;
  BusesView& bv = app->view().buses;
  ObjectListSpec ls;
  ls.id = "op.list";
  ls.kind = "outputProfile";
  ls.title = "Output profiles";
  ls.selected = &bv.outputProfile;
  ls.page = &bv.profileListPage;
  ls.create = [d] { return OutputProfileEditor(*d).AddProfile(NewName(*d, "outputProfile", "Profile"), FirstBank(*d)); };
  ls.remove = [d](const std::string& g) { return OutputProfileEditor(*d).RemoveProfile(g); };
  Panel(doc, "op.listpanel", 0, 0, kListW, height, [&] { ObjectList(kit, ls, 0, 0, kListW - 12, height - 12); }, 6.0f);
  const float mx = kListW + 8.0f, mw = std::min(520.0f, (width - mx) * 0.5f);
  if (!bv.outputProfile.empty() && d->Find(bv.outputProfile) != nullptr) {
    const std::string g = bv.outputProfile;
    Panel(doc, "op.members", mx, 0, mw, height, [&] { Members(kit, d, g, mw - 12.0f, height - 12.0f); }, 6.0f);
  }
  const float rx = mx + mw + 8.0f, rw = width - rx, half = height * 0.62f;
  std::string buildNote;
  const DocBuild* build = CurrentBuild(*app, *d, &buildNote);
  Panel(doc, "op.matrix", rx, 0, rw, half,
        [&] { MatrixAndDiagnostics(kit, d, build, buildNote, bv.outputProfile, rw - 12.0f, half - 12.0f); }, 6.0f);
  Panel(doc, "op.preview", rx, half + 8.0f, rw, height - half - 8.0f, [&] { DevicePreview(kit, d, rw - 12.0f); }, 6.0f);
}

}  // namespace snd::tool::ui
