// Modal contacts (D-253): the materials' own modal properties make the sound of an Impact /
// Break. The combination rule as pure functions (snd/physics/contact_modal.hpp), its place in the event
// resolution (pair override -> modal -> singles), the audible result of the two objects (mass,
// hardness), the setters, and the PHYS extension of a bank made by buildtool.
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "snd/physics/contact_modal.hpp"
#include "mini_project.hpp"
#include "phys_rig.hpp"
#include "snd/buildtool/build.hpp"

using namespace phystest;
namespace pd = snd::phys;
namespace bt = snd::buildtool;

namespace {

bool Near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

snd_physics_modal Metal() {
  snd_physics_modal m;
  snd_physics_modal_init(&m);
  m.mode_count = 2;
  m.modes[0] = {1000.0f, 1.0f, 0.5f};
  m.modes[1] = {2700.0f, 0.5f, -0.25f};
  m.hardness_hz = 8000.0f;
  m.reference_mass_kg = 1.0f;
  return m;
}
snd_physics_modal Rubber() {  // does not ring, only softens the strike
  snd_physics_modal m;
  snd_physics_modal_init(&m);
  m.hardness_hz = 300.0f;
  return m;
}

// ---- the rule as pure functions ---------------------------------------------------------
SND_TEST(PhysicsModal, PureRule) {
  const snd_physics_modal metal = Metal();
  const snd_physics_modal rubber = Rubber();
  pd::ContactModal cm;
  // Nobody rings: false, *out untouched.
  cm.count = 77;
  SND_CHECK(!pd::BuildContactModal({&rubber, 1.0f}, {&rubber, 1.0f}, 1.0f, &cm));
  SND_CHECK(!pd::BuildContactModal({nullptr, 1.0f}, {&rubber, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.count == 77);

  // Metal at its reference mass against rubber of the same mass: modes as authored.
  SND_REQUIRE(pd::BuildContactModal({&metal, 1.0f}, {&rubber, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.count == 2);
  SND_CHECK(cm.modes[0].frequency_hz == 1000.0f && cm.modes[0].decay_seconds == 1.0f && cm.modes[0].amplitude == 0.5f);
  SND_CHECK(cm.modes[1].frequency_hz == 2700.0f && cm.modes[1].amplitude == -0.25f);
  // Hardness in series: 1 / sqrt(1/8000^2 + 1/300^2); full velocity = no darkening.
  const double h = 1.0 / std::sqrt(1.0 / (8000.0 * 8000.0) + 1.0 / (300.0 * 300.0));
  SND_CHECK(Near(cm.brightnessHz, h, 0.01));
  SND_CHECK(h < 300.0);  // the softer side dominates
  // Velocity 0: an octave darker. Out-of-range / NaN velocity is clamped.
  SND_REQUIRE(pd::BuildContactModal({&metal, 1.0f}, {&rubber, 1.0f}, 0.0f, &cm));
  SND_CHECK(Near(cm.brightnessHz, h / 2.0, 0.01));
  SND_REQUIRE(pd::BuildContactModal({&metal, 1.0f}, {&rubber, 1.0f}, std::numeric_limits<float>::quiet_NaN(), &cm));
  SND_CHECK(Near(cm.brightnessHz, h / 2.0, 0.01));
  SND_REQUIRE(pd::BuildContactModal({&metal, 1.0f}, {&rubber, 1.0f}, 5.0f, &cm));
  SND_CHECK(Near(cm.brightnessHz, h, 0.01));
  // One side with hardness only, the other unknown: that hardness.
  SND_REQUIRE(pd::BuildContactModal({&metal, 1.0f}, {nullptr, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.brightnessHz == 8000.0f);

  // Size: 8x the reference mass -> f = 1/2: an octave lower, twice as long.
  SND_REQUIRE(pd::BuildContactModal({&metal, 8.0f}, {&rubber, 8.0f}, 1.0f, &cm));
  SND_CHECK(Near(cm.modes[0].frequency_hz, 500.0, 1e-3) && Near(cm.modes[0].decay_seconds, 2.0, 1e-5));
  // Clamp of the factor: 16^3 * 1000 heavier still gives 1/16.
  SND_REQUIRE(pd::BuildContactModal({&metal, 1.0e6f}, {&rubber, 1.0f}, 1.0f, &cm));
  SND_CHECK(Near(cm.modes[0].frequency_hz, 1000.0 / 16.0, 1e-3));
  // No reference mass or no mass: no scaling.
  snd_physics_modal noRef = metal;
  noRef.reference_mass_kg = 0.0f;
  SND_REQUIRE(pd::BuildContactModal({&noRef, 8.0f}, {&rubber, 8.0f}, 1.0f, &cm));
  SND_CHECK(cm.modes[0].frequency_hz == 1000.0f);
  SND_REQUIRE(pd::BuildContactModal({&metal, 0.0f}, {&rubber, 8.0f}, 1.0f, &cm));
  SND_CHECK(cm.modes[0].frequency_hz == 1000.0f && cm.modes[0].amplitude == 0.5f);

  // Share: metal 3 kg against 1 kg -> 2 * 1 / 4 = 0.5; the lighter side keeps 1.
  snd_physics_modal heavyRef = metal;
  heavyRef.reference_mass_kg = 3.0f;
  SND_REQUIRE(pd::BuildContactModal({&heavyRef, 3.0f}, {&rubber, 1.0f}, 1.0f, &cm));
  SND_CHECK(Near(cm.modes[0].amplitude, 0.25, 1e-6));
  SND_REQUIRE(pd::BuildContactModal({&rubber, 3.0f}, {&heavyRef, 3.0f}, 1.0f, &cm));
  SND_CHECK(cm.modes[0].amplitude == 0.5f);  // equal masses: authored

  // Both ring: A's modes first, then B's; at most 24.
  snd_physics_modal full = metal;
  full.mode_count = SND_PHYSICS_MODAL_MAX_MODES;
  for (std::uint32_t i = 0; i < full.mode_count; ++i) full.modes[i] = {100.0f + 10.0f * i, 0.2f, 0.01f};
  SND_REQUIRE(pd::BuildContactModal({&full, 1.0f}, {&metal, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.count == SND_PHYSICS_MODAL_MAX_MODES + 2u);
  SND_CHECK(cm.modes[0].frequency_hz == 100.0f && cm.modes[SND_PHYSICS_MODAL_MAX_MODES].frequency_hz == 1000.0f);
  SND_REQUIRE(pd::BuildContactModal({&full, 1.0f}, {&full, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.count == pd::kContactModalMaxModes);

  // Damping and clamps: decay_scale multiplies, the result stays in [0.001, 60].
  snd_physics_modal damped = metal;
  damped.decay_scale = 100.0f;
  SND_REQUIRE(pd::BuildContactModal({&damped, 1.0f}, {&rubber, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.modes[0].decay_seconds == 60.0f && Near(cm.modes[1].decay_seconds, 50.0, 1e-4));

  // Excitation: NOISE when a side with properties says so; burst and jitter = the largest.
  snd_physics_modal gritty = Rubber();
  gritty.excitation = SND_MODAL_NOISE;
  gritty.burst_seconds = 0.02f;
  gritty.jitter_cents = 7.0f;
  snd_physics_modal m2 = metal;
  m2.jitter_cents = 3.0f;
  SND_REQUIRE(pd::BuildContactModal({&m2, 1.0f}, {&gritty, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.excitation == SND_MODAL_NOISE && cm.burstSeconds == 0.02f && cm.jitterCents == 7.0f);
  SND_REQUIRE(pd::BuildContactModal({&m2, 1.0f}, {&rubber, 1.0f}, 1.0f, &cm));
  SND_CHECK(cm.excitation == SND_MODAL_IMPULSE && cm.jitterCents == 3.0f);

  // ToDesc: a valid snd_modal_desc pointing into the result.
  const snd_modal_desc d = pd::ToDesc(cm, 0x1234u);
  SND_CHECK(d.struct_size == sizeof(snd_modal_desc) && d.mode_count == cm.count && d.modes == cm.modes.data());
  SND_CHECK(d.event_template == 0x1234u && d.decay_scale == 1.0f && d.volume == 1.0f && d.seed == 0u);
  SND_CHECK(d.brightness_hz == cm.brightnessHz && d.reserved[0] == 0u && d.reserved[1] == 0u);
}

SND_TEST(PhysicsModal, ValidModal) {
  snd_physics_modal m;
  snd_physics_modal_init(&m);
  SND_CHECK(pd::ValidModal(m));
  snd_physics_modal zero{};
  SND_CHECK(pd::ValidModal(zero));  // decay_scale 0 = 1
  SND_CHECK(!pd::TakesPart(zero) && !pd::Rings(zero));
  m = Metal();
  SND_CHECK(pd::ValidModal(m) && pd::Rings(m) && pd::TakesPart(m));
  SND_CHECK(pd::TakesPart(Rubber()) && !pd::Rings(Rubber()));
  auto bad = [](void (*mutate)(snd_physics_modal&)) {
    snd_physics_modal x = Metal();
    mutate(x);
    return !pd::ValidModal(x);
  };
  SND_CHECK(bad([](snd_physics_modal& x) { x.mode_count = SND_PHYSICS_MODAL_MAX_MODES + 1u; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.excitation = 2u; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.reserved = 1u; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.hardness_hz = -1.0f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.hardness_hz = 192001.0f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.burst_seconds = 0.2f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.jitter_cents = 101.0f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.decay_scale = 0.005f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.reference_mass_kg = -1.0f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.reference_mass_kg = std::numeric_limits<float>::infinity(); }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.modes[0].frequency_hz = 0.5f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.modes[1].decay_seconds = 61.0f; }));
  SND_CHECK(bad([](snd_physics_modal& x) { x.modes[0].amplitude = std::numeric_limits<float>::quiet_NaN(); }));
  // Modes past mode_count are not read.
  snd_physics_modal past = Metal();
  past.modes[5].frequency_hz = -1.0f;
  SND_CHECK(pd::ValidModal(past));
}

// ---- the runtime ------------------------------------------------------------------------
// Materials: 0 metal (rings), 1 rubber (hardness only), 2 wood (no modal properties).
struct ModalRig {
  explicit ModalRig(bool withModal = true) {
    snd_physics_config c = OpenConfig(&rec);
    created = snd_physics_create(sys.sys, &c, nullptr, &phys);
    desc = SinglesTable(3, &single);
    if (withModal) {
      modal = {Metal(), Rubber(), snd_physics_modal{}};
      desc.modal = modal.data();
      desc.modal_template = kTemplate;
    }
    tableResult = snd_physics_set_table(phys, &desc);
  }
  ~ModalRig() { snd_physics_destroy(phys); }
  ModalRig(const ModalRig&) = delete;
  ModalRig& operator=(const ModalRig&) = delete;

  void Submit(const snd_contact& c) { SND_CHECK(snd_phys_submit_contacts(phys, &c, 1, 0.016f) == SND_OK); }

  static constexpr snd_id kTemplate = 0x7E3A0001u;
  Sys sys;
  Recorder rec;
  snd_phys* phys = nullptr;
  snd_result created = SND_ERR_INVALID_ARGUMENT;
  snd_result tableResult = SND_ERR_INVALID_ARGUMENT;
  std::vector<snd_id> single;
  std::vector<snd_physics_modal> modal;
  snd_physics_table_desc desc{};
};

SND_TEST(PhysicsModal, Resolution) {
  ModalRig r;
  SND_REQUIRE(r.sys.created == SND_OK && r.created == SND_OK && r.tableResult == SND_OK);

  // metal x rubber: modal, one playback, the template as the record's event, no pitch.
  r.Submit(Contact(SND_CONTACT_IMPACT, 1, 2, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  auto plays = r.rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 1u);
  SND_CHECK(plays[0].r.stage == SND_PHYSICS_STAGE_MODAL);
  SND_CHECK(plays[0].r.event == ModalRig::kTemplate);
  SND_CHECK(plays[0].r.playback.value != SND_HANDLE_INVALID_VALUE && plays[0].r.result == SND_OK);
  SND_CHECK(plays[0].r.pitch == 1.0f);
  SND_CHECK(plays[0].r.emitter.value != SND_HANDLE_INVALID_VALUE);
  SND_CHECK(Near(plays[0].r.volume, EvalCurve(Linear({{0.1f, 0.25f}, {1, 0.5f}, {10, 0.75f}, {100, 1}}), 5.0f), 1e-6));
  SND_CHECK(plays[0].Has(P(SND_PHYSICS_PARAM_IMPULSE_NAME)));
  SND_CHECK(r.rec.Count(SND_PHYSICS_RECORD_FALLBACK) == 1u);  // not the first stage
  snd_physics_stats s = Stats(r.phys);
  SND_CHECK(s.resolved_modal == 1u && s.fallback_pair_to_single == 0u && s.requested_impact == 1u);
  SND_CHECK(s.group_requests == 1u);
  // Break goes the same way; the ringing side may be B.
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_BREAK, 3, 4, 2, 0, 1.0f, 0.0f, 0.0f, 5.0f));
  plays = r.rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 1u);
  SND_CHECK(plays[0].r.stage == SND_PHYSICS_STAGE_MODAL && plays[0].r.contact_kind == SND_CONTACT_BREAK);

  // rubber x wood: nobody rings -> the singles of both.
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 5, 6, 1, 2, 1.0f, 0.0f, 0.0f, 5.0f));
  plays = r.rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 2u);
  SND_CHECK(plays[0].r.stage == SND_PHYSICS_STAGE_SINGLE && plays[0].r.event == Ev(1, SND_CONTACT_IMPACT));
  SND_CHECK(plays[1].r.event == Ev(2, SND_CONTACT_IMPACT));

  // metal x unknown material: the known side rings.
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 7, 8, 0, 99, 1.0f, 0.0f, 0.0f, 5.0f));
  plays = r.rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 1u);
  SND_CHECK(plays[0].r.stage == SND_PHYSICS_STAGE_MODAL);
  SND_CHECK((plays[0].r.flags & SND_PHYSICS_RECORD_FLAG_UNKNOWN_MATERIAL) != 0u);

  // A pair override wins over the modal sound.
  SND_REQUIRE(snd_physics_set_pair_event(r.phys, 1, 0, SND_CONTACT_IMPACT, 0x4444u) == SND_OK);
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 9, 10, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  plays = r.rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 1u);
  SND_CHECK(plays[0].r.stage == SND_PHYSICS_STAGE_PAIR && plays[0].r.event == 0x4444u);

  // Slide / Roll keep events (the first report starts the singles).
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_SLIDE, 11, 12, 0, 0, 1.0f, 0.0f, 0.0f, 0.0f, 2.0f));
  const auto starts = r.rec.Of(SND_PHYSICS_RECORD_START);
  SND_REQUIRE(starts.size() == 1u);
  SND_CHECK(starts[0].r.stage == SND_PHYSICS_STAGE_SINGLE && starts[0].r.event == Ev(0, SND_CONTACT_SLIDE));
  r.sys.Advance(4);
}

SND_TEST(PhysicsModal, Setters) {
  ModalRig r(false);
  SND_REQUIRE(r.created == SND_OK && r.tableResult == SND_OK);
  r.Submit(Contact(SND_CONTACT_IMPACT, 1, 2, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  SND_CHECK(r.rec.Of(SND_PHYSICS_RECORD_PLAY).at(0).r.stage == SND_PHYSICS_STAGE_SINGLE);
  // Set one material at run time ("the material has this property").
  const snd_physics_modal metal = Metal();
  SND_CHECK(snd_physics_set_modal(r.phys, 0, &metal) == SND_OK);
  SND_CHECK(snd_physics_set_modal_template(r.phys, 0x55u) == SND_OK);
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 3, 4, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  auto plays = r.rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 1u);
  SND_CHECK(plays[0].r.stage == SND_PHYSICS_STAGE_MODAL && plays[0].r.event == 0x55u);
  // Errors: material out of range, a bad value; the material keeps its properties.
  snd_physics_modal badModal = Metal();
  badModal.modes[0].frequency_hz = 0.0f;
  SND_CHECK(snd_physics_set_modal(r.phys, 3, &metal) == SND_ERR_INVALID_ARGUMENT);
  SND_CHECK(snd_physics_set_modal(r.phys, 0, &badModal) == SND_ERR_INVALID_ARGUMENT);
  SND_CHECK(snd_physics_set_modal(nullptr, 0, &metal) != SND_OK);
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 5, 6, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  SND_CHECK(r.rec.Of(SND_PHYSICS_RECORD_PLAY).at(0).r.stage == SND_PHYSICS_STAGE_MODAL);
  // NULL clears.
  SND_CHECK(snd_physics_set_modal(r.phys, 0, nullptr) == SND_OK);
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 7, 8, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  SND_CHECK(r.rec.Of(SND_PHYSICS_RECORD_PLAY).at(0).r.stage == SND_PHYSICS_STAGE_SINGLE);

  // snd_physics_set_table: a bad modal entry or reserved2 refuses the whole table.
  std::vector<snd_physics_modal> modal = {Metal(), badModal, snd_physics_modal{}};
  snd_physics_table_desc d = r.desc;
  d.modal = modal.data();
  SND_CHECK(snd_physics_set_table(r.phys, &d) == SND_ERR_INVALID_ARGUMENT);
  modal[1] = Rubber();
  d.reserved2 = 1u;
  SND_CHECK(snd_physics_set_table(r.phys, &d) == SND_ERR_INVALID_ARGUMENT);
  d.reserved2 = 0u;
  SND_CHECK(snd_physics_set_table(r.phys, &d) == SND_OK);
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 9, 10, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  SND_CHECK(r.rec.Of(SND_PHYSICS_RECORD_PLAY).at(0).r.stage == SND_PHYSICS_STAGE_MODAL);
  // An older header (struct_size up to `reserved`) has no modal fields: the table has none.
  d.struct_size = static_cast<std::uint32_t>(offsetof(snd_physics_table_desc, modal));
  SND_CHECK(snd_physics_set_table(r.phys, &d) == SND_OK);
  r.rec.Clear();
  r.Submit(Contact(SND_CONTACT_IMPACT, 11, 12, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f));
  SND_CHECK(r.rec.Of(SND_PHYSICS_RECORD_PLAY).at(0).r.stage == SND_PHYSICS_STAGE_SINGLE);
  // Stats of an older size do not see resolved_modal.
  snd_physics_stats old{};
  old.struct_size = static_cast<std::uint32_t>(offsetof(snd_physics_stats, resolved_modal));
  SND_CHECK(snd_physics_get_stats(r.phys, &old) == SND_OK && old.resolved_modal == 0u);
  r.sys.Advance(4);
}

// Zero crossings per frame of the left channel over [from, from + n) (frequency * 2 / rate).
double CrossingRate(const Sys& s, std::uint64_t from, std::uint64_t n) {
  std::uint64_t c = 0;
  for (std::uint64_t f = from + 1; f < from + n && f < s.Frames(); ++f) {
    if ((s.L(f - 1) < 0.0f) != (s.L(f) < 0.0f)) ++c;
  }
  return static_cast<double>(c) / static_cast<double>(n);
}

// What one hears follows the objects: a heavier body of the same material rings lower and
// longer; a soft partner gives a darker strike.
SND_TEST(PhysicsModal, AudibleResult) {
  snd_physics_modal tone;
  snd_physics_modal_init(&tone);
  tone.mode_count = 1;
  tone.modes[0] = {1000.0f, 2.0f, 0.2f};
  tone.reference_mass_kg = 1.0f;
  auto run = [&](float massA, float massB, double* rate, double* rms) {
    Sys s;
    Recorder rec;
    snd_physics_config c = OpenConfig(&rec);
    snd_phys* phys = nullptr;
    SND_REQUIRE(s.created == SND_OK && snd_physics_create(s.sys, &c, nullptr, &phys) == SND_OK);
    std::vector<snd_id> single;
    snd_physics_table_desc d = SinglesTable(2, &single);
    std::vector<snd_physics_modal> modal = {tone, snd_physics_modal{}};
    d.modal = modal.data();
    SND_REQUIRE(snd_physics_set_table(phys, &d) == SND_OK);
    const snd_contact hit = Contact(SND_CONTACT_IMPACT, 1, 2, 0, 1, 0.5f, 0.0f, 0.0f, 100.0f, 1.0f, massA, massB);
    SND_REQUIRE(snd_phys_submit_contacts(phys, &hit, 1, 0.016f) == SND_OK);
    SND_REQUIRE(rec.Count(SND_PHYSICS_RECORD_PLAY) == 1u);
    s.Advance(40);
    const std::uint64_t from = 8u * kBlock;
    *rate = CrossingRate(s, from, 24u * kBlock);
    *rms = s.Rms(0, from, 24u * kBlock);
    SND_CHECK(snd_phys_submit_contacts(phys, nullptr, 0, 0.016f) == SND_OK);
    snd_physics_destroy(phys);
  };
  double light = 0, heavy = 0, rmsLight = 0, rmsHeavy = 0;
  run(1.0f, 1.0f, &light, &rmsLight);
  run(8.0f, 8.0f, &heavy, &rmsHeavy);
  SND_CHECK(rmsLight > 1e-3 && rmsHeavy > 1e-3);
  SND_CHECK(light > 0.0);
  // (1 kg / 8 kg)^(1/3) = 1/2: half the crossings.
  SND_CHECK(Near(heavy / light, 0.5, 0.03));
  snd::test::Note("crossing rate light %.5f heavy %.5f (ratio %.4f)", light, heavy, heavy / light);
}

// ---- the bank ---------------------------------------------------------------------------
const char* kSine = "\"tracks\": [{\"clips\": [{\"synth\": {\"kind\": \"oscillator\", \"waveform\": \"sine\", \"frequencyHz\": 440}}]}]";

std::vector<std::uint8_t> BuildModalBank(const std::string& tableBody, bt::Diagnostics* diag, bool* ok) {
  mini::Project proj("phys-modal-bank");
  proj.Add("banks/Main.json", "bank", "Main");
  proj.Add("buses/Master.json", "bus", "Master", "\"master\": true");
  proj.Add("events/Hit.json", "event", "SE/Hit", std::string("\"bank\": \"Main\", ") + kSine);
  proj.Add("events/Wood.json", "event", "SE/Wood", std::string("\"bank\": \"Main\", ") + kSine);
  proj.Add("physics/Default.json", "materialTable", "Phys/Default", tableBody);
  *ok = proj.Build(diag);
  return *ok ? mini::ReadBytes(proj.out() / "Main.sndb") : std::vector<std::uint8_t>{};
}

SND_TEST(PhysicsModal, Bank) {
  const std::string body =
      "\"bank\": \"Main\", \"materials\": [\"metal\", \"rubber\", \"wood\"], "
      "\"single\": {\"wood\": {\"impact\": \"SE/Wood\"}}, "
      "\"modal\": {\"metal\": {\"modes\": [[880, 0.8, 0.3], [2400, 0.3, -0.1]], \"hardnessHz\": 6000, "
      "\"referenceMassKg\": 1, \"jitterCents\": 2}, "
      "\"rubber\": {\"hardnessHz\": 400, \"excitation\": \"noise\", \"burstMs\": 5}}, "
      "\"modalTemplate\": \"SE/Hit\"";
  bt::Diagnostics diag;
  bool ok = false;
  const std::vector<std::uint8_t> bank = BuildModalBank(body, &diag, &ok);
  if (!ok) snd::test::Note("build failed:\n%s", mini::Dump(diag).c_str());
  SND_REQUIRE(ok && !bank.empty());
  for (const auto& m : diag.items()) SND_CHECK(m.severity != bt::Severity::Warning);  // modal members are known

  Sys s;
  SND_REQUIRE(s.created == SND_OK);
  snd_bank_handle h{};
  SND_REQUIRE(s.LoadBank("Main.sndb", bank, &h));
  Recorder rec;
  snd_physics_config c = OpenConfig(&rec);
  snd_phys* phys = nullptr;
  SND_REQUIRE(snd_physics_create(s.sys, &c, nullptr, &phys) == SND_OK);
  SND_REQUIRE(snd_physics_load_bank_table(phys, h, snd_hash_id("Phys/Default")) == SND_OK);
  const snd_contact hits[] = {Contact(SND_CONTACT_IMPACT, 1, 2, 0, 1, 1.0f, 0.0f, 0.0f, 5.0f),
                              Contact(SND_CONTACT_IMPACT, 3, 4, 1, 2, 9.0f, 0.0f, 0.0f, 5.0f)};
  SND_REQUIRE(snd_phys_submit_contacts(phys, hits, 2, 0.016f) == SND_OK);
  const auto plays = rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 2u);
  // Order: impulse ties -> array order.
  SND_CHECK(plays[0].r.stage == SND_PHYSICS_STAGE_MODAL && plays[0].r.event == snd_hash_id("SE/Hit"));
  SND_CHECK(plays[1].r.stage == SND_PHYSICS_STAGE_SINGLE && plays[1].r.event == snd_hash_id("SE/Wood"));
  s.Advance(8);
  SND_CHECK(s.Rms(0, 0, s.Frames()) > 1e-4);
  SND_CHECK(snd_phys_submit_contacts(phys, nullptr, 0, 0.016f) == SND_OK);
  snd_physics_destroy(phys);
}

// ContactFromPhys (D-255): the tool's preview computes from the bank's PHYS chunk what the runtime
// plays for the table loaded from the same bank: stage, event, volume and velocity as recorded,
// and the modal sound of the rule.
SND_TEST(PhysicsModal, FromPhys) {
  const std::string body =
      "\"bank\": \"Main\", \"materials\": [\"metal\", \"rubber\", \"wood\"], "
      "\"single\": {\"wood\": {\"impact\": \"SE/Wood\"}}, "
      "\"modal\": {\"metal\": {\"modes\": [[880, 0.8, 0.3], [2400, 0.3, -0.1]], \"hardnessHz\": 6000, "
      "\"referenceMassKg\": 1, \"jitterCents\": 2}, "
      "\"rubber\": {\"hardnessHz\": 400, \"excitation\": \"noise\", \"burstMs\": 5}}, "
      "\"modalTemplate\": \"SE/Hit\", "
      "\"curves\": {\"rubber\": {\"impulseToVelocity\": [1, 2, 4, 8]}}";
  bt::Diagnostics diag;
  bool ok = false;
  const std::vector<std::uint8_t> bank = BuildModalBank(body, &diag, &ok);
  SND_REQUIRE(ok && !bank.empty());
  Sys s;
  SND_REQUIRE(s.created == SND_OK);
  snd_bank_handle h{};
  SND_REQUIRE(s.LoadBank("Main.sndb", bank, &h));
  const void* chunk = nullptr;
  std::uint64_t bytes = 0;
  SND_REQUIRE(snd_get_bank_chunk(s.sys, h, SND_FOURCC('P', 'H', 'Y', 'S'), &chunk, &bytes) == SND_OK);
  const snd_id table = snd_hash_id("Phys/Default");

  // The runtime's records of the same contacts.
  Recorder rec;
  snd_physics_config c = OpenConfig(&rec);
  snd_phys* phys = nullptr;
  SND_REQUIRE(snd_physics_create(s.sys, &c, nullptr, &phys) == SND_OK);
  SND_REQUIRE(snd_physics_load_bank_table(phys, h, table) == SND_OK);
  const snd_contact hits[] = {Contact(SND_CONTACT_IMPACT, 1, 2, 0, 1, 0.0f, 0.0f, 0.0f, 7.0f, 1.0f, 2.0f, 0.5f),
                              Contact(SND_CONTACT_IMPACT, 3, 4, 1, 2, 9.0f, 0.0f, 0.0f, 3.0f, 1.0f, 1.0f, 4.0f)};
  SND_REQUIRE(snd_phys_submit_contacts(phys, hits, 2, 0.016f) == SND_OK);
  // An immovable metal (mass 0) hit by a moving rubber, in its own update (plays come strongest first).
  const snd_contact still = Contact(SND_CONTACT_IMPACT, 5, 6, 0, 1, 18.0f, 0.0f, 0.0f, 7.0f, 1.0f, 0.0f, 0.5f);
  SND_REQUIRE(snd_phys_submit_contacts(phys, &still, 1, 0.016f) == SND_OK);
  const auto plays = rec.Of(SND_PHYSICS_RECORD_PLAY);
  SND_REQUIRE(plays.size() == 3u);

  pd::PhysContactSound m;
  SND_REQUIRE(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_IMPACT, 0, 1, 2.0f, 0.5f, 7.0f, &m) == SND_OK);
  SND_CHECK(m.stage == SND_PHYSICS_STAGE_MODAL && plays[0].r.stage == SND_PHYSICS_STAGE_MODAL);
  SND_CHECK(m.modalTemplate == snd_hash_id("SE/Hit") && plays[0].r.event == m.modalTemplate);
  SND_CHECK(Near(m.volume, plays[0].r.volume, 1e-6) && Near(m.velocity, plays[0].r.velocity, 1e-6));
  SND_CHECK(!m.belowThreshold);
  // The rule with the bank's values: metal (2 kg, reference 1 kg) and rubber (0.5 kg, strike only).
  snd_physics_modal metal;
  snd_physics_modal_init(&metal);
  metal.mode_count = 2;
  metal.modes[0] = {880.0f, 0.8f, 0.3f};
  metal.modes[1] = {2400.0f, 0.3f, -0.1f};
  metal.hardness_hz = 6000.0f;
  metal.reference_mass_kg = 1.0f;
  metal.jitter_cents = 2.0f;
  snd_physics_modal rubber;
  snd_physics_modal_init(&rubber);
  rubber.hardness_hz = 400.0f;
  rubber.excitation = SND_MODAL_NOISE;
  rubber.burst_seconds = 0.005f;
  pd::ContactModal want;
  SND_REQUIRE(pd::BuildContactModal({&metal, 2.0f}, {&rubber, 0.5f}, m.velocity, &want));
  SND_REQUIRE(m.modal.count == want.count && want.count == 2u);
  for (std::uint32_t i = 0; i < want.count; ++i) {
    SND_CHECK(Near(m.modal.modes[i].frequency_hz, want.modes[i].frequency_hz, 1e-3));
    SND_CHECK(Near(m.modal.modes[i].decay_seconds, want.modes[i].decay_seconds, 1e-6));
    SND_CHECK(Near(m.modal.modes[i].amplitude, want.modes[i].amplitude, 1e-6));
  }
  SND_CHECK(m.modal.excitation == SND_MODAL_NOISE && Near(m.modal.brightnessHz, want.brightnessHz, 1e-2));

  // Rubber x wood: no side rings -> wood's single (the record's event).
  SND_REQUIRE(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_IMPACT, 1, 2, 1.0f, 4.0f, 3.0f, &m) == SND_OK);
  SND_CHECK(m.stage == SND_PHYSICS_STAGE_SINGLE && m.event[0] == snd_hash_id("SE/Wood"));
  SND_CHECK(plays[1].r.stage == SND_PHYSICS_STAGE_SINGLE && plays[1].r.event == m.event[0]);
  SND_CHECK(Near(m.eventVolume[0], plays[1].r.volume, 1e-6) && Near(m.eventPitch[0], plays[1].r.pitch, 1e-6));
  // An immovable metal (mass 0, D-126) and a moving rubber: the rubber's curves, as recorded.
  SND_REQUIRE(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_IMPACT, 0, 1, 0.0f, 0.5f, 7.0f, &m) == SND_OK);
  SND_CHECK(m.stage == SND_PHYSICS_STAGE_MODAL && plays[2].r.stage == SND_PHYSICS_STAGE_MODAL);
  SND_CHECK(Near(m.volume, plays[2].r.volume, 1e-6) && Near(m.velocity, plays[2].r.velocity, 1e-6));
  pd::PhysContactSound metalSide;
  SND_REQUIRE(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_IMPACT, 0, 1, 0.25f, 0.5f, 7.0f, &metalSide) ==
              SND_OK);
  SND_CHECK(!Near(metalSide.velocity, m.velocity, 1e-3));  // the curves differ, so the side matters
  // Below the table's lowest first layer threshold (0.1 by default): the runtime drops it.
  SND_REQUIRE(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_IMPACT, 0, 1, 1.0f, 1.0f, 0.01f, &m) == SND_OK);
  SND_CHECK(m.belowThreshold);
  // An unknown material number: the known side still rings.
  SND_REQUIRE(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_IMPACT, 0, 900, 1.0f, 1.0f, 5.0f, &m) == SND_OK);
  SND_CHECK(m.stage == SND_PHYSICS_STAGE_MODAL);
  // Errors.
  SND_CHECK(pd::ContactFromPhys(chunk, bytes, snd_hash_id("Phys/None"), SND_CONTACT_IMPACT, 0, 1, 1, 1, 5, &m) ==
            SND_ERR_NOT_FOUND);
  SND_CHECK(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_SLIDE, 0, 1, 1, 1, 5, &m) == SND_ERR_INVALID_ARGUMENT);
  SND_CHECK(pd::ContactFromPhys(chunk, bytes, table, SND_CONTACT_IMPACT, 0, 1, 1, 1, 5, nullptr) ==
            SND_ERR_INVALID_ARGUMENT);
  SND_CHECK(pd::ContactFromPhys(chunk, 8, table, SND_CONTACT_IMPACT, 0, 1, 1, 1, 5, &m) == SND_ERR_CORRUPT);
  SND_CHECK(snd_phys_submit_contacts(phys, nullptr, 0, 0.016f) == SND_OK);
  snd_physics_destroy(phys);
}

SND_TEST(PhysicsModal, BuildErrors) {
  auto fails = [](const std::string& modal) {
    bt::Diagnostics diag;
    bool ok = true;
    (void)BuildModalBank("\"bank\": \"Main\", \"materials\": [\"metal\"], \"modal\": {\"metal\": " + modal + "}", &diag,
                         &ok);
    return !ok;
  };
  std::string thirteen = "{\"modes\": [";
  for (int i = 0; i < 13; ++i) thirteen += std::string(i ? ", " : "") + "[" + std::to_string(100 + i) + ", 1, 0.1]";
  thirteen += "]}";
  SND_CHECK(fails(thirteen));                                                // more than 12 modes
  SND_CHECK(fails("{\"modes\": [[0.5, 1, 0.1]]}"));                          // frequency out of range
  SND_CHECK(fails("{\"modes\": [[100, 1]]}"));                               // not a triple
  SND_CHECK(fails("{\"modes\": [[100, 1, 0.1]], \"hardnessHz\": -5}"));      // hardness out of range
  SND_CHECK(fails("{\"modes\": [[100, 1, 0.1]], \"analyze\": {\"file\": \"x.wav\"}}"));  // both
  SND_CHECK(fails("{\"analyze\": {\"file\": \"missing.wav\"}}"));            // unreadable WAV
  SND_CHECK(fails("3"));                                                     // not an object
  SND_CHECK(!fails("{\"hardnessHz\": 500}"));                                // hardness only is fine
  bt::Diagnostics diag;
  bool ok = true;
  (void)BuildModalBank("\"bank\": \"Main\", \"materials\": [\"metal\"], \"modal\": {\"steel\": {\"hardnessHz\": 1}}",
                       &diag, &ok);
  SND_CHECK(!ok);  // unknown material
}

}  // namespace
