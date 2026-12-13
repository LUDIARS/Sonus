#include "contact_modal.hpp"

#include <algorithm>
#include <cmath>

namespace snd::physics_detail {
namespace {

inline bool In(float v, float lo, float hi) noexcept { return std::isfinite(v) && v >= lo && v <= hi; }

constexpr float kMaxHz = 192000.0f;
constexpr float kMinDecay = 0.001f;
constexpr float kMaxDecay = 60.0f;
constexpr float kMaxMass = 1.0e6f;

inline float DecayScale(const snd_physics_modal& m) noexcept { return m.decay_scale == 0.0f ? 1.0f : m.decay_scale; }

// Frequency factor of a side: (reference / mass)^(1/3) in [1/16, 16]; 1 without both masses.
float SizeFactor(const snd_physics_modal& m, float mass) noexcept {
  if (m.reference_mass_kg <= 0.0f || mass <= 0.0f) return 1.0f;
  const double f = std::cbrt(static_cast<double>(m.reference_mass_kg) / static_cast<double>(mass));
  return static_cast<float>(std::clamp(f, 1.0 / 16.0, 16.0));
}

// Amplitude share of a side: min(1, 2 m_o / (m_s + m_o)); 1 without both masses.
float Share(float self, float other) noexcept {
  if (self <= 0.0f || other <= 0.0f) return 1.0f;
  const double s = 2.0 * static_cast<double>(other) / (static_cast<double>(self) + static_cast<double>(other));
  return static_cast<float>(std::min(1.0, s));
}

void AddSide(const snd_physics_modal& m, float mass, float otherMass, ContactModal* out) noexcept {
  const float f = SizeFactor(m, mass);
  const float share = Share(mass, otherMass);
  const float scale = DecayScale(m);
  const std::uint32_t n = std::min(m.mode_count, SND_PHYSICS_MODAL_MAX_MODES);
  for (std::uint32_t i = 0; i < n && out->count < kContactModalMaxModes; ++i) {
    const snd_modal_mode& src = m.modes[i];
    snd_modal_mode& dst = out->modes[out->count++];
    dst.frequency_hz = std::clamp(src.frequency_hz * f, 1.0f, kMaxHz);
    dst.decay_seconds = std::clamp(src.decay_seconds / f * scale, kMinDecay, kMaxDecay);
    dst.amplitude = src.amplitude * share;  // share <= 1 keeps [-16, 16]
  }
}

}  // namespace

bool ValidModal(const snd_physics_modal& m) noexcept {
  if (m.mode_count > SND_PHYSICS_MODAL_MAX_MODES || m.reserved != 0u) return false;
  if (m.excitation != SND_MODAL_IMPULSE && m.excitation != SND_MODAL_NOISE) return false;
  if (!In(m.hardness_hz, 0.0f, kMaxHz) || !In(m.burst_seconds, 0.0f, 0.1f) || !In(m.jitter_cents, 0.0f, 100.0f) ||
      !In(m.reference_mass_kg, 0.0f, kMaxMass)) {
    return false;
  }
  if (m.decay_scale != 0.0f && !In(m.decay_scale, 0.01f, 100.0f)) return false;
  for (std::uint32_t i = 0; i < m.mode_count; ++i) {
    const snd_modal_mode& x = m.modes[i];
    if (!In(x.frequency_hz, 1.0f, kMaxHz) || !In(x.decay_seconds, kMinDecay, kMaxDecay) || !In(x.amplitude, -16.0f, 16.0f)) {
      return false;
    }
  }
  return true;
}

bool Rings(const snd_physics_modal& m) noexcept { return m.mode_count > 0u; }
bool TakesPart(const snd_physics_modal& m) noexcept { return m.mode_count > 0u || m.hardness_hz > 0.0f; }

bool BuildContactModal(const ModalSide& a, const ModalSide& b, float velocity, ContactModal* out) noexcept {
  const bool pa = a.modal != nullptr && TakesPart(*a.modal);
  const bool pb = b.modal != nullptr && TakesPart(*b.modal);
  const bool ra = pa && Rings(*a.modal);
  const bool rb = pb && Rings(*b.modal);
  if (out == nullptr || (!ra && !rb)) return false;
  ContactModal m;
  if (ra) AddSide(*a.modal, a.mass, b.mass, &m);
  if (rb) AddSide(*b.modal, b.mass, a.mass, &m);
  // Strike: stiffnesses in series (the softer side dominates).
  const float ha = pa ? a.modal->hardness_hz : 0.0f;
  const float hb = pb ? b.modal->hardness_hz : 0.0f;
  double h = 0.0;
  if (ha > 0.0f && hb > 0.0f) {
    const double ia = 1.0 / static_cast<double>(ha);
    const double ib = 1.0 / static_cast<double>(hb);
    h = 1.0 / std::sqrt(ia * ia + ib * ib);
  } else {
    h = static_cast<double>(std::max(ha, hb));
  }
  const double v = std::isfinite(velocity) ? std::clamp(static_cast<double>(velocity), 0.0, 1.0) : 0.0;
  m.brightnessHz = static_cast<float>(std::min(h * std::exp2(v - 1.0), static_cast<double>(kMaxHz)));
  for (const ModalSide* s : {&a, &b}) {
    if (s->modal == nullptr || !TakesPart(*s->modal)) continue;
    if (s->modal->excitation == SND_MODAL_NOISE) m.excitation = SND_MODAL_NOISE;
    m.burstSeconds = std::max(m.burstSeconds, s->modal->burst_seconds);
    m.jitterCents = std::max(m.jitterCents, s->modal->jitter_cents);
  }
  *out = m;
  return true;
}

snd_modal_desc ToDesc(const ContactModal& m, snd_id eventTemplate) noexcept {
  snd_modal_desc d{};
  d.struct_size = static_cast<std::uint32_t>(sizeof(snd_modal_desc));
  d.mode_count = m.count;
  d.modes = m.modes.data();
  d.excitation = m.excitation;
  d.burst_seconds = m.burstSeconds;
  d.brightness_hz = m.brightnessHz;
  d.jitter_cents = m.jitterCents;
  d.decay_scale = 1.0f;
  d.seed = 0u;
  d.priority = 0u;
  d.bus = SND_ID_NONE;
  d.event_template = eventTemplate;
  d.volume = 1.0f;
  return d;
}

}  // namespace snd::physics_detail
