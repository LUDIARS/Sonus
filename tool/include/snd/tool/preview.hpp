// Preview engine abstraction and the audition router (design.md 11.1 試聴, 11.2), group P.
// UI independent (Sonus::tool_core).
//
// The preview engine is "the game inside the tool": a Sonus runtime that runs in the tool's
// process so that the user can listen without a game. Its implementation needs the whole runtime
// (source kinds, music, IO): it lives in the preview library (snd/tool/preview/preview_engine.hpp,
// Sonus::tool_preview, built with SND_BUILD_TOOL_CORE; the tool's core only depends on
// buildtool, dsp, core and livelink, 12.1). The core sees it through IPreviewEngine.
//
// The engine runs the live link server on an in-process transport (livelink MemoryLink): the
// tool connects to connector() with an ordinary Connection / Client, so live edits (LiveSync),
// item reverts, read-backs, the profiler and recordings take the same path as with a real game.
// Auditions that need the runtime's own API (moving emitters, the listener, a music state at an
// exact block) use the engine's functions below.
//
// Threads: every IPreviewEngine function is called from the engine's owner thread (the thread
// that created it, the tool's UI thread), except connector() (any). In Manual output the owner
// renders (Render); in Device / Silent output the platform's audio thread renders and the owner
// calls Pump() once per frame (it publishes the owner's commands: snd_update's job).
//
// The audition router sends one request to either destination: the connected game (live link
// Audition / OverrideParam / OverrideState / StopAuditions) or the preview engine (its API). What a
// destination cannot do is said, with the reason (AuditionResult::unsupported), never dropped
// silently: a game can only start an event at a fixed position (no moving emitter, no listener,
// protocol 1.0 has no stop-all), and its music state switches when the message arrives (not at an
// exact block).
#ifndef SND_TOOL_PREVIEW_HPP
#define SND_TOOL_PREVIEW_HPP

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "snd/core/output_profile.hpp"
#include "snd/id.hpp"
#include "snd/tool/material_editor.hpp"
#include "snd/tool/music_editor.hpp"
#include "snd/types.h"
#include "snd/tool/spatial_preview.hpp"

namespace snd::livelink {
class IConnector;
}

namespace snd::tool {

struct DocBuild;  // doc_build.hpp
class Connection;

enum class PreviewOutput : std::uint8_t {
  Manual = 0,  // the owner renders blocks (Render): tests, offline listening, WAV export
  Device = 1,  // the platform's output device (real time)
  Silent = 2,  // real time without sound (a timer; headless hosts)
};

struct PreviewStatus {
  bool running = false;
  PreviewOutput output = PreviewOutput::Manual;
  std::uint32_t sampleRate = 0, blockFrames = 0, channels = 0;
  std::uint64_t block = 0;               // next block to render (Manual) / blocks rendered so far
  std::uint32_t banks = 0;               // banks loaded
  std::uint64_t buildHash = 0;           // project build hash of the loaded build
  std::uint32_t activePlaybacks = 0;     // auditions started by the engine and not stopped
  std::uint32_t underruns = 0;           // Device / Silent
  std::string error;                     // last error (device, bank loading)
};

// Material contact audition (D-255, the material table screen's preview dialog): what a game's
// physics would play for one Impact / Break of two materials of a table, with these masses and
// impulse. The sound comes from the materials' own parameters in the bank (no event per pair is
// needed): the engine resolves the contact from the loaded bank's PHYS table as the physics module
// does (pair override -> the materials' modal sound -> singles -> default; snd/physics/contact_modal.hpp)
// and plays the result 2D, with the volume and pitch a game's physics records. Physics parameters (Phys/Velocity ...) are not set on the playbacks.
struct ContactAudition {
  Id table = 0;                                // the material table's runtime id (HashId of its name)
  ContactKind kind = ContactKind::Impact;      // Impact or Break
  std::uint32_t materialA = 0, materialB = 0;  // material numbers (position in "materials")
  float massA = 1.0f, massB = 1.0f;            // kg (0 = unknown)
  float impulse = 1.0f;                        // N*s
  // The PHYS chunk to compute from: the tool's latest build of the document (LiveSync::current,
  // unsaved edits included), so the dialog sounds the values on screen. Empty: the PHYS chunk of
  // the engine's loaded banks. Events and the modal template always play from the loaded banks.
  std::vector<std::uint8_t> phys;
};
enum class ContactStage : std::uint8_t { Pair = 0, Modal = 1, Single = 2, Default = 3, Nothing = 4 };
const char* ContactStageName(ContactStage s);
struct ContactOutcome {
  ContactStage stage = ContactStage::Nothing;
  std::vector<Id> events;            // Pair / Single / Default: the events played
  Id modalTemplate = 0;              // Modal: the template it plays with
  std::uint32_t modes = 0;           // Modal: the modes of the sound
  float brightnessHz = 0.0f;         // Modal: the strike's brightness
  float volume = 1.0f;               // the lighter side's impulse_to_volume
  float velocity = 0.0f;             // the lighter side's impulse_to_velocity
  bool belowThreshold = false;       // a game drops it (below the table's first layer threshold)
  std::vector<std::uint64_t> playbacks;
  std::string error;
};

class IPreviewEngine {
 public:
  virtual ~IPreviewEngine() = default;

  // --- banks ------------------------------------------------------------------------------
  // Loads every bank of `build` (dev builds: the override layer is writable) in place of the
  // banks loaded before. Returns when they are loaded (Manual: renders the blocks it takes;
  // Device: waits). false + error if one does not load.
  virtual bool LoadBuild(const DocBuild& build, std::string* error) = 0;
  // A file of the engine's file system (the root of ReloadBank paths and stream files).
  virtual bool PutFile(const std::string& path, const std::vector<std::uint8_t>& bytes) = 0;
  // A path not used before for a rebuilt bank ("live/<n>/<file>"), and PutFile of it: the
  // LiveSync hot reload writer of the engine.
  virtual std::string PutRebuiltBank(const std::string& file, const std::vector<std::uint8_t>& bytes) = 0;

  // --- live link (any thread) ---------------------------------------------------------------
  virtual livelink::IConnector* connector() = 0;
  virtual std::uint64_t projectBuildHash() const = 0;  // of the loaded build (Hello)

  // --- auditions (owner) --------------------------------------------------------------------
  // Plays an event (emitter null: 2D, no emitter). Returns the playback handle value, 0 if the
  // request could not be recorded (an unknown event is ended by the runtime: Status() drops it).
  virtual std::uint64_t Play(Id event, const EmitterPose* emitter) = 0;
  // Moves the emitter of a Play started with one (false: unknown handle / no emitter).
  virtual bool MoveEmitter(std::uint64_t playback, const EmitterPose& pose) = 0;
  virtual bool SetListener(const ListenerPose& pose) = 0;
  virtual bool SetParam(Id param, float value) = 0;  // global parameter
  // Requests a music state of a playing music event at block `atBlock` (the transition then
  // follows the rule table from that moment). atBlock <= the next block: now.
  virtual bool SetMusicState(std::uint64_t playback, Id state, std::uint64_t atBlock) = 0;
  virtual bool Stop(std::uint64_t playback) = 0;
  virtual std::uint32_t StopAll() = 0;  // every playback the engine started (not the live link's)

  // --- time and output ----------------------------------------------------------------------
  virtual std::uint64_t NextBlock() const = 0;  // the number of the next block to render
  // Manual: renders `blocks` blocks (applying what is scheduled for them) and appends the
  // interleaved output to `out` (may be null). Returns the blocks rendered (0 in Device / Silent).
  virtual std::uint32_t Render(std::uint32_t blocks, std::vector<float>* out) = 0;
  virtual void Pump() = 0;  // Device / Silent: once per UI frame (owner)
  virtual PreviewStatus Status() const = 0;
  // G11 (D-184): the prime time of a stream started where it has no preload, as this runtime does
  // it (the source module's stream kind: about two IO rounds, rate / 10, plus the codec's pre-roll
  // for the codecs that have one). MusicSettingsOf gives MusicEditor the engine's own values.
  virtual double StreamPrimeMs() const = 0;

  // --- device preview (WP-11; owner) -------------------------------------------------------
  // The engine has no compose layer: it never detects a device kind, so its state shows the unknown
  // device until the author picks one here. SetOutputDevice: the engine's core behaves as if `device`
  // were connected (selection AUTO for it, state flag LIVE_OVERRIDE), with `profile` forced when not 0
  // (an OPRF id), like a game's OverrideOutput (livelink-protocol.md §9). ReleaseOutputDevice removes it.
  // OutputState: the core's snd_output_profile_state. Not pure: an engine without them says false.
  // The bank ids the engine registered, first registered first (LoadBuild's order: dependencies first; language
  // banks are not loaded). Live hot reloads through its live link are tracked by LiveSync::registrationOrder.
  // Empty: unknown (the build order is assumed).
  virtual std::vector<Id> BankOrder() const { return {}; }
  // Whether this engine implements the three functions below (AuditionRouter::DevicePreviewAvailable).
  virtual bool SupportsOutputDevice() const { return false; }
  virtual bool SetOutputDevice(const core::profile::DeviceInput& device, Id profile) {
    (void)device;
    (void)profile;
    return false;
  }
  virtual bool ReleaseOutputDevice() { return false; }
  virtual bool OutputState(snd_output_profile_state* out) const {
    (void)out;
    return false;
  }

  // --- material contacts (D-255; owner) ------------------------------------------------------
  // Resolves and plays a contact (ContactAudition). false + out->error when the engine cannot
  // (no loaded bank has the table, a kind other than Impact / Break) or does not implement it.
  virtual bool SupportsContacts() const { return false; }
  virtual bool PlayContact(const ContactAudition& contact, ContactOutcome* out) {
    (void)contact;
    if (out != nullptr) out->error = "this preview engine does not play material contacts";
    return false;
  }
};

// The settings MusicEditor computes with (MinimumLookahead, Preview) for this engine: its rate,
// block length and stream prime time, so that the transition audition and the editor's forecast
// agree (D-184, G11). A screen can show streamPrimeMs.
MusicSettings MusicSettingsOf(const IPreviewEngine& engine);

// --- the audition router --------------------------------------------------------------------
enum class AuditionTarget : std::uint8_t { Game = 0, Preview = 1 };

struct AuditionResult {
  bool ok = false;
  AuditionTarget target = AuditionTarget::Game;
  std::uint64_t playback = 0;      // Preview: the handle; Game: 0 (the game does not tell it)
  std::uint32_t seq = 0;           // Game: the live link request (Ack with the result)
  std::vector<std::string> unsupported;  // what the destination could not do, with the reason
  std::string error;
};

// Music transition audition (8.7): plays the music event in `from`, asks for `to` at
// `requestSeconds` after the start; the switch follows the rule table (MusicEditor::Preview
// computes where it should happen).
struct TransitionAudition {
  Id musicEvent = 0;
  Id from = 0;
  Id to = 0;
  double requestSeconds = 0.0;
};

class AuditionRouter {
 public:
  void Bind(Connection* game, IPreviewEngine* preview) {
    game_ = game;
    preview_ = preview;
  }
  void SetTarget(AuditionTarget t);
  AuditionTarget target() const { return target_; }
  // The destination can take requests now (connected game / an engine).
  bool Ready(std::string* why = nullptr) const;

  // Event audition (AuditionRequest of the 3D preview / Event editor): at the request's
  // position (atPosition) with the request's listener.
  AuditionResult PlayEvent(const AuditionRequest& request);
  // 3D preview: starts like PlayEvent, then Update3D moves the emitter and the listener while it
  // plays (the preview engine only; the game keeps the start position).
  AuditionResult Start3D(const AuditionRequest& request);
  AuditionResult Update3D(const ListenerPose& listener, const EmitterPose& emitter);
  // Music transition audition.
  AuditionResult PlayTransition(const TransitionAudition& t);
  // Material contact audition (D-255): the preview engine only. A game plays contacts from its own
  // physics (the live link has no contact request): ok = false with that reason. `outcome` (may be
  // null) says what the contact resolved to.
  AuditionResult PlayContact(const ContactAudition& c, ContactOutcome* outcome = nullptr);
  // Parameter and state while auditioning (global parameter override / music state override).
  AuditionResult SetParam(Id param, float value);
  AuditionResult ReleaseParam(Id param);
  AuditionResult SetState(Id musicEvent, Id state);
  // Stops every audition this router started on its destination.
  AuditionResult StopAll();

  // Device preview ("pretend the device is X", WP-11): the game (live link 1.2 OverrideOutput; a 1.1 game
  // cannot: ok = false, "device preview needs a live link 1.2 game", nothing sent) or the preview engine
  // (IPreviewEngine::SetOutputDevice). `profile` != 0 forces that OPRF profile. After each command the game is
  // asked for its state (QueryOutput); OutputState gives the latest answer. Release sends enable = 0 / clears
  // the engine's override. SetTarget releases an active device preview on the old destination first; call
  // ReleaseForDisconnect before closing the connection in order (the protocol keeps a device override after a
  // disconnect unless the session asked for the revert).
  AuditionResult SetOutputDevice(const core::profile::DeviceInput& device, Id profile);
  AuditionResult ReleaseOutputDevice();
  // Asks the destination for its output-profile state now (game: QueryOutput; the engine answers at once).
  AuditionResult QueryOutputState();
  // Whether the destination can take a device preview (false + why: no 1.2 game, an engine without it).
  bool DevicePreviewAvailable(std::string* why = nullptr) const;
  // UI thread, once per frame: asks a newly connected 1.2 game for its state (once per session) and, after a
  // device-preview command (set or release) to the game, refreshes the copied state. The game answers QueryOutput
  // at once on its live link thread with the state of the last block it rendered, so an answer can predate a
  // command sent just before it, and the state alone cannot tell (a forced profile the game does not have can
  // leave every field as it was). The refresh therefore first orders itself after the command: it sends a
  // ReadCell of a cell no game has (OPRF id column, runtime id 0; answered when the audio thread handles it,
  // after the command recorded before it) and, once that is answered, a second one (handled in a later block,
  // so the block that applied the command has been rendered); a ReadCell answered with anything but SND_OK or
  // SND_ERR_NOT_FOUND was not recorded and is sent again. Then it asks for the state and keeps asking (one query
  // in flight, at most one per Tick) until an answer to a query sent after the second ReadCell's answer shows
  // the command: a set with LIVE_OVERRIDE, the command's device kind, transport, layout and channels, and the
  // forced profile (or MANUAL_NOT_FOUND when the game has no row with that id; with profile 0, any); a release
  // without LIVE_OVERRIDE; in both cases without TRANSITIONING. refreshing() is true until then. Bounds: the refresh
  // ends at the latest refreshTimeout() after the command (steady_clock; default kRefreshTimeoutMs, whatever the
  // host's frame rate), and at once when the link is not online at a Tick (its ReadCells and queries are not
  // answered; e.g. after ReleaseForDisconnect and the disconnect) or when a session that started after the command is
  // seen (sessions() / opens() changed; the old session's ReadCells are not answered, §8.2); in that case the new
  // session's first answer is asked for. A command that finds a session Tick has not seen yet drops the old
  // session's barrier and remembered ReadCells (a new Client numbers its messages from 1 again). The answer of a
  // ReadCell that a newer command replaced in the same session is still taken when it comes (at most
  // kStaleBarriers are remembered; older ones are left to the client's limit). Otherwise, and as soon as a refresh
  // ends, Tick asks every kPeriodMs while bound to an online 1.2 game (one query in flight), so the state follows
  // live edits, hot reloads and the game's own changes. A query that cannot be sent (the client's send queue is full,
  // QueryOutput returns 0) leaves no query in flight, so an older answer is never taken for it: Tick asks again (the
  // periodic one at its next period, during a refresh at the next Tick). refreshing() is for callers that wait for
  // the copied state (tests); the UI shows OutputState() as it is.
  void Tick();
  // The default time bound of a refresh: the longest transition core applies (10 s, output_profile.cpp
  // TransitionFrames clamps a switch to [short fade, 10 s]) plus 10 s for the ordering ReadCells and the query
  // round trips of a slow or busy game.
  static constexpr std::uint32_t kRefreshTimeoutMs = 20000;
  void SetRefreshTimeout(std::uint32_t ms) { refreshTimeout_ = std::chrono::milliseconds(ms); }
  std::uint32_t refreshTimeout() const { return static_cast<std::uint32_t>(refreshTimeout_.count()); }
  static constexpr std::size_t kStaleBarriers = 16;
  // The latest output-profile state of the destination (game: the last OutputState received, false before
  // the first; engine: its core now).
  bool OutputState(snd_output_profile_state* out) const;
  bool devicePreviewActive() const { return outputActive_; }
  // Whether a Release makes sense now: this router's preview on the current destination, or the destination's
  // state shows a device override that someone else set (another connection, before a restart). The UI enables
  // its Release button with it.
  bool ReleaseAvailable() const;
  // A device-preview command is not yet shown in the game's answered state (Tick keeps asking).
  bool refreshing() const { return refreshing_; }
  static constexpr std::uint32_t kPeriodMs = 500;      // periodic state query while bound to an online 1.2 game
  static constexpr std::uint32_t kReleaseWaitMs = 250;  // SetTarget: wait for the game to drop a released override
  // Orderly disconnect: releases the game's device preview and waits up to `waitMs` for its Ack.
  AuditionResult ReleaseForDisconnect(std::uint32_t waitMs = 250);

  std::uint64_t moving() const { return moving_; }  // the 3D audition being moved (Preview)
  const std::vector<std::uint64_t>& playing() const { return playing_; }  // Preview handles

 private:
  AuditionResult Begin() const;
  Connection* game_ = nullptr;
  IPreviewEngine* preview_ = nullptr;
  AuditionTarget target_ = AuditionTarget::Preview;
  std::uint64_t moving_ = 0;
  std::vector<std::uint64_t> playing_;
  std::vector<std::pair<Id, std::uint64_t>> musicPlaybacks_;  // music event -> playback (Preview)
  bool outputActive_ = false;             // a device preview is set on outputTarget_
  AuditionTarget outputTarget_ = AuditionTarget::Preview;
  std::uint32_t queriedSessions_ = 0;     // Connection::sessions() / opens() of the last state query
  std::uint32_t queriedOpens_ = 0;
  std::uint32_t lastQuery_ = 0;           // the last QueryOutput seq (game); 0 = none in flight (or not sent)
  std::chrono::steady_clock::time_point lastPeriodic_{};  // the last periodic query
  bool refreshing_ = false;               // the state does not yet show the last device command
  std::chrono::steady_clock::time_point refreshEnd_{};  // its time bound
  std::chrono::milliseconds refreshTimeout_{kRefreshTimeoutMs};
  bool expectActive_ = false;             // ... with the override on (expectDevice_) or off
  core::profile::DeviceInput expectDevice_{};  // the device of a set
  Id expectProfile_ = 0;                  // a forced profile (0: any)
  std::uint32_t barrier_ = 0;             // 1 / 2: waiting for the first / second ordering ReadCell
  std::uint32_t barrierSeq_ = 0;          // its seq
  std::vector<std::uint32_t> staleBarriers_;  // ReadCells of replaced barriers, taken when answered
  void Refresh(bool active, const core::profile::DeviceInput& device, Id profile);
  bool SendBarrier();
};

}  // namespace snd::tool

#endif  // SND_TOOL_PREVIEW_HPP
