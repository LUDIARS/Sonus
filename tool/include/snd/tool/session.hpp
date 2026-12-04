// The tool's models together (UI independent): project, connection, mixer,
// value sync and profiler. Tick() runs once per UI frame on the UI thread.
//
// Hosts (D-101): the Tela tool is one host; a game engine's editor is another. A host
// polls: it calls Tick() from its own loop (any rate; the network runs on the live link
// client's own thread and only buffers) and reads the models between ticks. Every call
// on one Session must come from one thread at a time -- the host's thread, which need not
// be the thread that created the Session. Nothing here calls back into the host.
// The host needs only this header and Sonus::tool_core: the live link client stays
// behind Connection (StartRecording / StopRecording below wrap the profiler's calls).
#ifndef SND_TOOL_SESSION_HPP
#define SND_TOOL_SESSION_HPP

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "snd/tool/cell_sync.hpp"
#include "snd/tool/connection.hpp"
#include "snd/tool/mixer.hpp"
#include "snd/tool/profiler.hpp"
#include "snd/tool/profiler_streams.hpp"
#include "snd/tool/project.hpp"

namespace snd::tool {

// Group P (live_sync.hpp, which needs the build tool's headers: a host that attaches a document
// includes it; this header stays usable with Sonus::tool_core alone, D-101).
class LiveSync;
struct LiveSyncOptions;
class ProjectDocument;

class Session {
 public:
  Session();
  explicit Session(const Profiler::Desc& profiler);
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  // Loads the project; with `buildDir` also builds it (the build hash for Hello).
  bool LoadProject(const std::string& dir, const std::string& buildDir = std::string());
  // Uses an already loaded project (copied).
  void UseProject(const Project& project);

  // Opens the connection; projectBuildHash 0 takes the project's build hash.
  int Connect(ConnectionDesc desc);
  // Calls the before-disconnect hook (if any) while the connection is still open, then closes it.
  void Disconnect();
  // Runs first in Disconnect, while the game is still connected: e.g. AuditionRouter::ReleaseForDisconnect, so
  // that a device preview the tool set does not stay in the game (the protocol keeps it after a disconnect
  // unless the session asked for the revert). Null: none.
  void SetBeforeDisconnect(std::function<void()> fn) { beforeDisconnect_ = std::move(fn); }
  // Runs last in every Tick, after the connection, the profiler and LiveSync were ticked: e.g. AuditionRouter::Tick,
  // so that its state refreshes (and the periodic state query) run every frame whatever screen is shown. Null: none.
  void SetAfterTick(std::function<void()> fn) { afterTick_ = std::move(fn); }
  // `nowNs` must be on NowNs()'s clock: the profiler compares it with the receive times the
  // live link client stamps (meter staleness, peak hold, recording settle).
  void Tick(std::uint64_t nowNs);
  // Tick(NowNs()): what a host should normally call.
  void Tick() { Tick(NowNs()); }
  // The monotonic clock Tick() uses (nanoseconds, platform::MonotonicNanoseconds).
  static std::uint64_t NowNs();

  Project& project() { return project_; }
  const Project& project() const { return project_; }
  MixerModel& mixer() { return mixer_; }
  const MixerModel& mixer() const { return mixer_; }
  CellSync& sync() { return sync_; }
  const CellSync& sync() const { return sync_; }
  Profiler& profiler() { return profiler_; }
  const Profiler& profiler() const { return profiler_; }
  Connection& connection() { return connection_; }
  const Connection& connection() const { return connection_; }

  // Recording on the connected game (Profiler::StartRecording / StopRecording on this
  // connection's client); follow profiler().recordingState(), then SaveRecording.
  bool StartRecording();
  bool StopRecording();
  RecordingInfo CurrentRecordingInfo() const;
  bool SaveRecording(const std::string& path);
  bool LoadRecording(const std::string& path);

  // 1.1 (group P): item revert. Revert(item) / RevertOnly(target) on the mixer, then the cells
  // the item is sent through go back with RevertValue (a 1.0 game: SetValue of the bank value,
  // as before). One undo step on the mixer; Undo sends the value again.
  bool RevertItem(const OverrideItem& item);
  bool RevertOnly(const Target& target);
  // Reads every mixer cell back from the game (CellSync::RequestReadBack; 1.1 only).
  bool ReadBack();

  // --- group P ------------------------------------------------------------------------------
  // Live reflection of an editable document (live_sync.hpp): Connect prepares the connection
  // with it (Hello hash, deferred decision) and Tick ticks it with the connection's events. The
  // mixer's monitoring values win over the document for the cells the mixer overrides (unless
  // options.heldByMixer is given). nullptr detaches. The document must outlive the Session.
  void AttachDocument(const ProjectDocument* doc);
  void AttachDocument(const ProjectDocument* doc, LiveSyncOptions options);
  LiveSync* live() { return live_.get(); }
  const LiveSync* live() const { return live_.get(); }
  // The detail profiler (profiler_streams.hpp), polled by Tick once enabled. Its subscription
  // keeps the stage-2 views (voices, meters, timing, memory, event log) on.
  void EnableProfilerStreams(std::uint32_t views = kViewAll);
  ProfilerStreams& streams() { return streams_; }
  const ProfilerStreams& streams() const { return streams_; }

  // Status messages for the UI (newest last, at most 64).
  const std::vector<std::string>& messages() const { return messages_; }
  void Message(std::string text);
  std::uint64_t ticks() const { return ticks_; }

 private:
  Project project_;
  MixerModel mixer_;
  CellSync sync_;
  Profiler profiler_;
  Connection connection_;
  std::vector<std::string> messages_;
  std::uint64_t refusedSeen_ = 0;
  std::uint64_t ticks_ = 0;
  std::unique_ptr<LiveSync> live_;
  std::function<void()> beforeDisconnect_;
  std::function<void()> afterTick_;
  ProfilerStreams streams_;
  bool streamsOn_ = false;
  std::size_t problemsSeen_ = 0;
};

}  // namespace snd::tool

#endif  // SND_TOOL_SESSION_HPP
