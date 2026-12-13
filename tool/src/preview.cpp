// The audition router (design.md 11.1 試聴), group P.
#include "snd/tool/preview.hpp"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>

#include "snd/format/bank_format.hpp"
#include "snd/livelink/client.hpp"
#include "snd/tool/connection.hpp"

namespace snd::tool {
namespace ll = livelink;

MusicSettings MusicSettingsOf(const IPreviewEngine& engine) {
  MusicSettings m;
  const PreviewStatus st = engine.Status();
  if (st.sampleRate != 0u) m.sampleRate = st.sampleRate;
  if (st.blockFrames != 0u) m.blockFrames = st.blockFrames;
  m.streamPrimeMs = engine.StreamPrimeMs();
  return m;
}

namespace {
constexpr const char* kGameNoMove = "the game: an audition stays at its start position (no live emitter control)";
constexpr const char* kGameNoListener = "the game: the listener is the game's (not set by the tool)";
}  // namespace

bool AuditionRouter::Ready(std::string* why) const {
  std::string w;
  bool ok = false;
  if (target_ == AuditionTarget::Preview) {
    ok = preview_ != nullptr;
    if (!ok) w = "no preview engine";
  } else {
    ok = game_ != nullptr && game_->client() != nullptr && game_->state() == LinkState::Online;
    if (!ok) w = "not connected to a game";
  }
  if (why != nullptr) *why = w;
  return ok;
}

AuditionResult AuditionRouter::Begin() const {
  AuditionResult r;
  r.target = target_;
  std::string why;
  if (!Ready(&why)) r.error = why;
  return r;
}

AuditionResult AuditionRouter::PlayEvent(const AuditionRequest& q) {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (q.eventId == 0u) {
    r.error = "no event";
    return r;
  }
  if (target_ == AuditionTarget::Preview) {
    if (q.atPosition) preview_->SetListener(q.listener);
    EmitterPose e;
    e.position = Vec3f{q.position[0], q.position[1], q.position[2]};
    r.playback = preview_->Play(q.eventId, q.atPosition ? &e : nullptr);
    r.ok = r.playback != 0u;
    if (!r.ok) r.error = "the preview engine refused the event";
    if (r.ok) playing_.push_back(r.playback);
    return r;
  }
  ll::Client* c = game_->client();
  r.seq = c->Audition(q.eventId, q.atPosition ? q.position : nullptr, false, true);
  r.ok = r.seq != 0u;
  if (!r.ok) r.error = "could not send the audition";
  if (q.atPosition) r.unsupported.push_back(kGameNoListener);
  return r;
}

AuditionResult AuditionRouter::Start3D(const AuditionRequest& q) {
  AuditionResult r = PlayEvent(q);
  if (r.ok && target_ == AuditionTarget::Preview) moving_ = r.playback;
  if (r.ok && target_ == AuditionTarget::Game) r.unsupported.push_back(kGameNoMove);
  return r;
}

AuditionResult AuditionRouter::Update3D(const ListenerPose& listener, const EmitterPose& emitter) {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (target_ == AuditionTarget::Game) {
    r.unsupported.push_back(kGameNoMove);
    r.unsupported.push_back(kGameNoListener);
    return r;
  }
  if (moving_ == 0u) {
    r.error = "no 3D audition";
    return r;
  }
  r.playback = moving_;
  r.ok = preview_->SetListener(listener) && preview_->MoveEmitter(moving_, emitter);
  if (!r.ok) r.error = "the audition ended";
  return r;
}

AuditionResult AuditionRouter::PlayTransition(const TransitionAudition& t) {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (t.musicEvent == 0u || t.from == 0u || t.to == 0u) {
    r.error = "no music event or state";
    return r;
  }
  if (target_ == AuditionTarget::Preview) {
    const std::uint64_t start = preview_->NextBlock();
    r.playback = preview_->Play(t.musicEvent, nullptr);
    if (r.playback == 0u) {
      r.error = "the preview engine refused the music event";
      return r;
    }
    playing_.push_back(r.playback);
    const PreviewStatus st = preview_->Status();
    const double rate = st.sampleRate == 0u ? 48000.0 : static_cast<double>(st.sampleRate);
    const double frames = st.blockFrames == 0u ? 256.0 : static_cast<double>(st.blockFrames);
    // D-184: never earlier than asked: the first block start at or after the request, and at least
    // one block after the start (the music starts in From). MusicEditor::Preview uses the same.
    double k = std::ceil(t.requestSeconds * rate / frames - 1e-9);
    if (!(k >= 1.0)) k = 1.0;
    const auto atBlock = start + static_cast<std::uint64_t>(k);
    r.ok = preview_->SetMusicState(r.playback, t.from, start) && preview_->SetMusicState(r.playback, t.to, atBlock);
    if (!r.ok) r.error = "the preview engine refused the state";
    musicPlaybacks_.emplace_back(t.musicEvent, r.playback);
    return r;
  }
  // Game: the audition plays, the state overrides switch when the messages arrive.
  ll::Client* c = game_->client();
  r.seq = c->Audition(t.musicEvent, nullptr, false, true);
  const std::uint32_t s1 = c->OverrideState(t.musicEvent, t.from, true, false);
  r.ok = r.seq != 0u && s1 != 0u;
  if (!r.ok) r.error = "could not send the audition";
  r.unsupported.push_back(
      "the game: the switch to the target state is asked when the tool sends it (SetState), not at an exact "
      "block; the rule's timing applies from there");
  return r;
}

const char* ContactStageName(ContactStage s) {
  switch (s) {
    case ContactStage::Pair: return "pair";
    case ContactStage::Modal: return "modal";
    case ContactStage::Single: return "single";
    case ContactStage::Default: return "default";
    case ContactStage::Nothing: break;
  }
  return "none";
}

AuditionResult AuditionRouter::PlayContact(const ContactAudition& c, ContactOutcome* outcome) {
  ContactOutcome local;
  ContactOutcome* o = outcome != nullptr ? outcome : &local;
  *o = ContactOutcome{};
  AuditionResult r;
  r.target = target_;
  if (target_ == AuditionTarget::Game) {  // whether connected or not
    r.error = "the game plays contacts from its own physics (the live link has no contact request): use the preview";
    return r;
  }
  r = Begin();
  if (!r.error.empty()) return r;
  r.ok = preview_->PlayContact(c, o);
  if (!r.ok) {
    r.error = o->error.empty() ? std::string("the preview engine refused the contact") : o->error;
    return r;
  }
  for (const std::uint64_t h : o->playbacks) playing_.push_back(h);
  r.playback = o->playbacks.empty() ? 0u : o->playbacks.front();
  if (o->belowThreshold) r.unsupported.push_back("a game drops this impulse (below the table's first layer threshold)");
  return r;
}

AuditionResult AuditionRouter::SetParam(Id param, float value) {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (target_ == AuditionTarget::Preview) {
    r.ok = preview_->SetParam(param, value);
    if (!r.ok) r.error = "the preview engine refused the parameter";
    return r;
  }
  r.seq = game_->client()->OverrideParam(param, value, true, true);
  r.ok = r.seq != 0u;
  if (!r.ok) r.error = "could not send the override";
  return r;
}

AuditionResult AuditionRouter::ReleaseParam(Id param) {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (target_ == AuditionTarget::Preview) {
    r.ok = true;  // the engine's own value stays (no override layer for the engine's API)
    r.unsupported.push_back("the preview engine: the parameter keeps the last value set");
    return r;
  }
  r.seq = game_->client()->OverrideParam(param, 0.0f, false, true);
  r.ok = r.seq != 0u;
  if (!r.ok) r.error = "could not send the release";
  return r;
}

AuditionResult AuditionRouter::SetState(Id musicEvent, Id state) {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (target_ == AuditionTarget::Preview) {
    for (const auto& [ev, pb] : musicPlaybacks_) {
      if (ev != musicEvent) continue;
      r.ok = preview_->SetMusicState(pb, state, 0) || r.ok;
      r.playback = pb;
    }
    if (!r.ok) r.error = "no music audition of that event";
    return r;
  }
  r.seq = game_->client()->OverrideState(musicEvent, state, true, true);
  r.ok = r.seq != 0u;
  if (!r.ok) r.error = "could not send the state";
  return r;
}

AuditionResult AuditionRouter::StopAll() {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  moving_ = 0;
  if (target_ == AuditionTarget::Preview) {
    preview_->StopAll();
    playing_.clear();
    musicPlaybacks_.clear();
    r.ok = true;
    return r;
  }
  ll::Client* c = game_->client();
  if (!c->Supports(ll::MessageType::Audition) || c->PeerMinor() < 1u) {
    r.unsupported.push_back("the game speaks protocol 1.0: no stop-all of auditions (1.1)");
    return r;
  }
  r.seq = c->StopAuditions(true);
  r.ok = r.seq != 0u;
  if (!r.ok) r.error = "could not send the stop";
  return r;
}

// --- device preview ------------------------------------------------------------------------------
namespace {
constexpr const char* kNeeds12 = "device preview needs a live link 1.2 game";
}  // namespace

void AuditionRouter::SetTarget(AuditionTarget t) {
  if (t != target_ && outputActive_) {
    // The preview leaves the old destination: release it there. A release that could not be sent (no game, an
    // engine that refuses) keeps the preview marked active, so it can be released later (live-2).
    const AuditionTarget now = target_;
    target_ = outputTarget_;
    const AuditionResult r = ReleaseOutputDevice();
    if (r.ok && outputTarget_ == AuditionTarget::Game) {
      // live-5: the game applies the release at its next block, after the Ack. Wait (bounded) until it answers
      // with the override gone, so that a preview set right after the switch is not cancelled by it (with the
      // in-process game the preview engine is the same core).
      ll::Client* c = game_->client();
      const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(kReleaseWaitMs);
      while (std::chrono::steady_clock::now() < end) {
        const std::uint32_t seq = c->QueryOutput(false);
        if (seq == 0u) break;
        lastQuery_ = seq;
        snd_output_profile_state s{};
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(end - std::chrono::steady_clock::now());
        if (!c->WaitOutputState(seq, static_cast<std::uint32_t>(std::max<std::int64_t>(1, left.count())), &s)) break;
        if ((s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) == 0u) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
    }
    target_ = now;
    if (r.ok) outputActive_ = false;
  }
  target_ = t;
}

bool AuditionRouter::ReleaseAvailable() const {
  if (!DevicePreviewAvailable()) return false;
  if (outputActive_ && outputTarget_ == target_) return true;
  // A preview this router did not set (another tool's connection, a restart, a switch while disconnected): the
  // destination's own state says whether there is one to release (live-2).
  snd_output_profile_state s{};
  return OutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u;
}

bool AuditionRouter::DevicePreviewAvailable(std::string* why) const {
  std::string w;
  bool ok = Ready(&w);
  if (ok && target_ == AuditionTarget::Preview && !preview_->SupportsOutputDevice()) {
    ok = false;
    w = "the preview engine has no device preview";
  }
  if (ok && target_ == AuditionTarget::Game) {
    const ll::Client* c = game_->client();
    ok = c->Supports(ll::MessageType::OverrideOutput) && c->PeerMinor() >= 2u;
    if (!ok) w = kNeeds12;
  }
  if (why != nullptr) *why = ok ? std::string() : w;
  return ok;
}

AuditionResult AuditionRouter::SetOutputDevice(const core::profile::DeviceInput& device, Id profile) {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (target_ == AuditionTarget::Preview) {
    r.ok = preview_->SetOutputDevice(device, profile);
    if (!r.ok) r.error = "the preview engine refused the device";
  } else {
    ll::Client* c = game_->client();
    if (!c->Supports(ll::MessageType::OverrideOutput) || c->PeerMinor() < 2u) {
      r.error = kNeeds12;
      r.unsupported.push_back(kNeeds12);
      return r;
    }
    ll::OverrideOutput m{};
    m.enable = 1;
    m.deviceKind = device.kind;
    m.transport = device.transport;
    m.layout = device.layout;
    m.channels = device.channels;
    m.profile = profile;
    r.seq = c->OverrideOutput(m, true);
    r.ok = r.seq != 0u;
    if (!r.ok) r.error = "could not send the device preview";
    if (r.ok) Refresh(true, device, profile);
  }
  if (r.ok) {
    outputActive_ = true;
    outputTarget_ = target_;
  }
  return r;
}

AuditionResult AuditionRouter::ReleaseOutputDevice() {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (target_ == AuditionTarget::Preview) {
    r.ok = preview_->ReleaseOutputDevice();
    if (!r.ok) r.error = "the preview engine refused the release";
  } else {
    ll::Client* c = game_->client();
    if (!c->Supports(ll::MessageType::OverrideOutput) || c->PeerMinor() < 2u) {
      r.error = kNeeds12;
      r.unsupported.push_back(kNeeds12);
      return r;
    }
    ll::OverrideOutput m{};  // enable = 0 removes the device override whatever profile it forced
    r.seq = c->OverrideOutput(m, true);
    r.ok = r.seq != 0u;
    if (!r.ok) r.error = "could not send the release";
    if (r.ok) Refresh(false, core::profile::DeviceInput{}, 0);
  }
  if (r.ok && outputTarget_ == target_) outputActive_ = false;
  return r;
}

AuditionResult AuditionRouter::ReleaseForDisconnect(std::uint32_t waitMs) {
  AuditionResult r;
  r.target = AuditionTarget::Game;
  if (!outputActive_ || outputTarget_ != AuditionTarget::Game) {
    r.ok = true;
    return r;
  }
  const AuditionTarget now = target_;
  target_ = AuditionTarget::Game;
  r = ReleaseOutputDevice();
  target_ = now;
  std::int32_t result = 0;
  if (r.ok && waitMs != 0u && !game_->client()->WaitAck(r.seq, waitMs, &result)) {
    r.unsupported.push_back("the game did not acknowledge the release before the disconnect");
  }
  outputActive_ = false;
  return r;
}

AuditionResult AuditionRouter::QueryOutputState() {
  AuditionResult r = Begin();
  if (!r.error.empty()) return r;
  if (target_ == AuditionTarget::Preview) {
    snd_output_profile_state s{};
    r.ok = preview_->OutputState(&s);
    if (!r.ok) r.error = "the preview engine has no output-profile state";
    return r;
  }
  ll::Client* c = game_->client();
  if (!c->Supports(ll::MessageType::QueryOutput) || c->PeerMinor() < 2u) {
    r.error = kNeeds12;
    r.unsupported.push_back(kNeeds12);
    return r;
  }
  r.seq = c->QueryOutput(false);
  r.ok = r.seq != 0u;
  if (!r.ok) r.error = "could not send the query";
  if (r.ok) lastQuery_ = r.seq;
  return r;
}

void AuditionRouter::Refresh(bool active, const core::profile::DeviceInput& device, Id profile) {
  expectActive_ = active;
  expectDevice_ = device;
  expectProfile_ = profile;
  refreshing_ = true;
  refreshEnd_ = std::chrono::steady_clock::now() + refreshTimeout_;
  if (game_->sessions() != queriedSessions_ || game_->opens() != queriedOpens_) {
    // 19c-1: a session Tick has not seen yet (the connection reopened since the last Tick): the old barrier and the
    // remembered ReadCells belong to the old session (a new Client numbers its messages from 1 again), so they are
    // dropped here, as Tick's new-session branch would have, before this command's barrier goes out.
    barrier_ = 0;
    staleBarriers_.clear();
  }
  // The command's session (its query below is that session's first one if Tick has not asked yet): only a session
  // that starts after the command ends this refresh (19b).
  queriedSessions_ = game_->sessions();
  queriedOpens_ = game_->opens();
  // 19b: a barrier of an earlier command still out: its answer is taken when it comes (Tick), not left behind.
  if (barrier_ != 0u && barrierSeq_ != 0u) {
    if (staleBarriers_.size() >= kStaleBarriers) staleBarriers_.erase(staleBarriers_.begin());  // left to the client
    staleBarriers_.push_back(barrierSeq_);
  }
  barrier_ = 1;
  if (!SendBarrier()) barrier_ = 0;  // no ReadCell: the answers are taken as they come (best effort)
  const std::uint32_t seq = game_->client()->QueryOutput(false);  // the copy follows meanwhile
  lastQuery_ = seq;  // 0 (not sent): nothing in flight, asked again (19d)
}

// W6: a ReadCell of a cell no game has (runtime id 0) orders the refresh after the command recorded before it.
bool AuditionRouter::SendBarrier() {
  ll::Client* c = game_->client();
  if (!c->Supports(ll::MessageType::ReadCell)) return false;
  ll::SetValue cell{};
  cell.runtimeId = 0;
  cell.chunk = bank_format::chunk::OPRF;
  cell.column = bank_format::col::OPRF_id;
  cell.valueType = static_cast<std::uint32_t>(ll::ValueType::U32);
  barrierSeq_ = c->ReadCell(cell, false);
  return barrierSeq_ != 0u;
}

void AuditionRouter::Tick() {
  if (game_ == nullptr || game_->client() == nullptr || game_->state() != LinkState::Online) {
    // 19c-3: the link is not online: a refresh ends (its ReadCells and queries are not answered in this session);
    // the next session is asked for its state when it is online.
    if (refreshing_) {
      refreshing_ = false;
      barrier_ = 0;
      staleBarriers_.clear();
    }
    return;
  }
  ll::Client* c = game_->client();
  if (!c->Supports(ll::MessageType::QueryOutput) || c->PeerMinor() < 2u) return;
  if (game_->sessions() != queriedSessions_ || game_->opens() != queriedOpens_) {
    queriedSessions_ = game_->sessions();
    queriedOpens_ = game_->opens();
    // 19b: a new session ends a refresh of the old one: the old session's ReadCells are not answered (protocol
    // §8.2) and whether its command reached the game is not known. The new session's first answer (asked here)
    // and the periodic queries follow the game from now on.
    refreshing_ = false;
    barrier_ = 0;
    staleBarriers_.clear();
    lastPeriodic_ = std::chrono::steady_clock::now();
    const std::uint32_t seq = c->QueryOutput(false);
    lastQuery_ = seq;  // 0 (not sent): nothing in flight, asked again (19d)
    return;
  }
  for (std::size_t i = 0; i < staleBarriers_.size();) {  // answers of replaced barriers (19b)
    ll::CellValue old{};
    if (c->TakeCell(staleBarriers_[i], &old)) {
      staleBarriers_.erase(staleBarriers_.begin() + static_cast<std::ptrdiff_t>(i));
    } else {
      ++i;
    }
  }
  snd_output_profile_state s{};
  const bool answered = lastQuery_ == 0u || c->WaitOutputState(lastQuery_, 0, &s);
  if (!refreshing_) {
    // live-3: keep the copy fresh while bound to an online 1.2 game (live edits, hot reloads and the game's own
    // changes switch profiles too): one query every kPeriodMs, one in flight.
    const auto now = std::chrono::steady_clock::now();
    if (answered && now - lastPeriodic_ >= std::chrono::milliseconds(kPeriodMs)) {
      const std::uint32_t seq = c->QueryOutput(false);
      lastQuery_ = seq;  // 0 (not sent): nothing in flight, asked again (19d)
      lastPeriodic_ = now;
    }
    return;
  }
  // 19b / 19c-2: a refresh ends at its time bound whatever it waits for (a ReadCell or a state answer), so a game
  // that does not render (its ReadCells are recorded but not handled) or does not answer ends it too.
  if (std::chrono::steady_clock::now() >= refreshEnd_) {
    refreshing_ = false;
    if (barrier_ != 0u && barrierSeq_ != 0u && staleBarriers_.size() < kStaleBarriers) staleBarriers_.push_back(barrierSeq_);
    barrier_ = 0;
    lastPeriodic_ = std::chrono::steady_clock::now();
    return;  // back to the periodic queries
  }
  if (barrier_ != 0u) {
    // W6: wait for the ordering ReadCells (see the header); answers before them may predate the command.
    ll::CellValue cv{};
    if (!c->TakeCell(barrierSeq_, &cv)) return;
    if (cv.result != SND_OK && cv.result != SND_ERR_NOT_FOUND) {  // not recorded: send it again
      if (!SendBarrier()) barrier_ = 0;
      return;
    }
    if (barrier_ == 1u) {
      barrier_ = 2u;
      if (!SendBarrier()) barrier_ = 0;
      return;
    }
    barrier_ = 0;
    const std::uint32_t seq = c->QueryOutput(false);  // the first query that answers after the command
    lastQuery_ = seq;  // 0 (not sent): nothing in flight, asked again (19d)
    return;
  }
  if (!answered) return;  // the last query is not answered yet
  const bool active = (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u;
  const bool still = (s.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u;
  const bool device = s.device_kind == expectDevice_.kind && s.device_transport == expectDevice_.transport &&
                      s.device_layout == expectDevice_.layout && s.device_channels == expectDevice_.channels;
  const bool notFound = (s.flags & SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND) != 0u;
  const bool shown = lastQuery_ != 0u && still && active == expectActive_ &&
                     (!expectActive_ ||
                      (device && (expectProfile_ == 0u || s.profile == expectProfile_ || notFound)));
  if (shown) {
    refreshing_ = false;
    lastPeriodic_ = std::chrono::steady_clock::now();
    return;
  }
  const std::uint32_t seq = c->QueryOutput(false);
  lastQuery_ = seq;  // 0 (not sent): nothing in flight, asked again (19d)
}

bool AuditionRouter::OutputState(snd_output_profile_state* out) const {
  if (out == nullptr) return false;
  if (target_ == AuditionTarget::Preview) return preview_ != nullptr && preview_->OutputState(out);
  if (game_ == nullptr || game_->client() == nullptr) return false;
  return game_->client()->LatestOutputState(out);
}

}  // namespace snd::tool
