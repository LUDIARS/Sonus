// The snd_system object (snd/sonus.h) and the composition root's lifecycle
// (CONTRACTS.md D-03, D-93). Private to the `sonus` library.
//
// One snd_system owns, for its whole life, every object snd_create() makes:
//   allocator adapter, file system (the game's, or io::DefaultFileSystem),
//   normal workers (the game's IJobSystem, or jobs::WorkerPool), the codec
//   registry (Config.plugins.codecs), the stream pool and IO scheduler, the
//   source kinds (compose::SourceKinds), the music system (one per system; it
//   outlives core::System, CoreDesc::music), core::System, the audio driver
//   (platform::AudioDriver on the game's device or the platform default) and,
//   when Config.livelink.enabled and the build has SND_LIVELINK=1, the live link
//   (LiveRuntime + Server).
// Order (D-93): see Compose() / Decompose() in compose.cpp.
#ifndef SND_API_COMPOSE_SYSTEM_HPP
#define SND_API_COMPOSE_SYSTEM_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>
#include <thread>
#include <utility>

#include "device_info.hpp"
#include "snd/api/compose.hpp"
#include "snd/base/mutex.hpp"
#include "snd/codec/registry.hpp"
#include "snd/core/core.hpp"
#include "snd/core/output_profile.hpp"
#include "snd/internal/common.hpp"
#include "snd/ext/allocator.hpp"
#include "snd/ext/file_system.hpp"
#include "snd/ext/job_system.hpp"
#include "snd/ext/output_device.hpp"
#include "snd/io/default_file_system.hpp"
#include "snd/io/io_scheduler.hpp"
#include "snd/io/stream_pool.hpp"
#include "snd/jobs/worker_pool.hpp"
#include "snd/livelink/command_check.hpp"
#include "snd/livelink/runtime.hpp"
#include "snd/livelink/server.hpp"
#include "snd/music/music_system.hpp"
#include "snd/platform/audio_driver.hpp"
#include "snd/platform/output_device.hpp"
#include "snd/sonus.h"

namespace snd::compose {

// In-place storage for an object built later (constructors with arguments, no exceptions).
template <class T>
class Late {
 public:
  Late() noexcept = default;
  ~Late() { Reset(); }
  Late(const Late&) = delete;
  Late& operator=(const Late&) = delete;
  template <class... A>
  T* Emplace(A&&... a) noexcept {
    Reset();
    T* p = new (buf_) T(std::forward<A>(a)...);
    live_ = true;
    return p;
  }
  void Reset() noexcept {
    if (live_) Get()->~T();
    live_ = false;
  }
  T* Get() noexcept { return live_ ? std::launder(reinterpret_cast<T*>(buf_)) : nullptr; }
  bool Live() const noexcept { return live_; }

 private:
  alignas(T) unsigned char buf_[sizeof(T)];
  bool live_ = false;
};

// Forwards to the system's allocator and remembers a refusal: the output device and the
// audio driver report only "did not start", and snd_create must tell an allocation
// failure (SND_ERR_OUT_OF_BUDGET) from a device that does not open (SND_ERR_NO_DEVICE).
class WatchedAllocator final : public IAllocator {
 public:
  void Bind(IAllocator* inner) noexcept { inner_ = inner; }
  void* Allocate(std::size_t bytes, std::size_t align, MemTag tag) override {
    void* p = inner_->Allocate(bytes, align, tag);
    if (p == nullptr) failed_.store(true, std::memory_order_relaxed);
    return p;
  }
  void Free(void* p, MemTag tag) override { inner_->Free(p, tag); }
  bool Failed() const noexcept { return failed_.load(std::memory_order_relaxed); }
  void Clear() noexcept { failed_.store(false, std::memory_order_relaxed); }

 private:
  IAllocator* inner_ = nullptr;
  std::atomic<bool> failed_{false};
};

// Device events (any thread: device / OS notification) -> owner thread (snd_update).
struct DeviceEventFlags {
  std::atomic<std::uint32_t> suspended{0};    // SUSPENDED seen, RESUMED not yet
  std::atomic<std::uint32_t> lost{0};         // LOST events not reported yet
  std::atomic<std::uint32_t> focusLost{0};    // FOCUS_LOST without FOCUS_GAINED
  std::atomic<std::uint32_t> rateMismatch{0}; // device rate != internal rate (reported once)
  std::atomic<std::uint32_t> deviceRate{0};
  std::atomic<std::uint32_t> deviceChannels{0};
  std::atomic<std::uint32_t> infoDirty{0};    // 1.3: CHANGED / LOST / host report since the last refresh
  std::atomic<std::uint32_t> lostNow{0};      // 1.3: LOST seen, no CHANGED since (SND_DEVICE_INFO_LOST)
};

}  // namespace snd::compose

struct snd_system {
  // --- configuration -----------------------------------------------------------------
  snd_config config{};     // normalised (D-91): struct_size completed, defaults filled
  snd_config coreConfig{}; // what core / live link get (+1 registered thread for the live link)
  snd::livelink::CommandLimits limits{};  // the shared rule table's limits (D-84, D-93)
  std::thread::id owner{};

  // Copies of the tables the game passed by pointer (snd_create copies every table,
  // snd/sonus.hpp; core keeps pointing at the effect table): the configs point here.
  snd_codec codecTables[32] = {};
  snd_dsp_effect effectTables[32] = {};
  snd_job_system jobTable{};
  snd_output_device deviceTable{};

  // --- services ------------------------------------------------------------------------
  snd_allocator gameAllocator{};  // copy of the game's table (frees the system object itself)
  bool hasGameAllocator = false;
  snd::IAllocator* alloc = nullptr;
  snd::compose::Late<snd::CAllocator> cAllocator;
  snd::IFileSystem* fs = nullptr;
  snd::compose::Late<snd::CFileSystem> cFileSystem;
  snd::io::DefaultFileSystem defaultFs;
  bool ownFs = false;
  snd::IJobSystem* jobs = nullptr;
  snd::compose::Late<snd::CJobSystem> cJobs;
  snd::jobs::WorkerPool workers;
  bool ownWorkers = false;
  snd::codec::CodecRegistry codecs;
  snd::io::StreamPool streamPool;
  snd::io::IoScheduler io;
  bool ioStarted = false;
  snd::compose::SourceKinds kinds;
  snd::music::MusicSystem music;

  // --- runtime -------------------------------------------------------------------------
  snd::core::System* core = nullptr;
  snd::livelink::LiveRuntime* live = nullptr;
  snd::livelink::Server* server = nullptr;

  // --- output --------------------------------------------------------------------------
  snd::IOutputDevice* device = nullptr;
  snd::compose::Late<snd::COutputDevice> cDevice;
  snd::platform::PlatformOutputDevice* ownDevice = nullptr;
  snd::platform::ManualOutputDevice* manual = nullptr;  // ownDevice when Config.output_kind = MANUAL (D-102)
  snd::compose::WatchedAllocator outputAlloc;  // device + driver memory (OUT_OF_BUDGET vs NO_DEVICE)
  snd::platform::AudioDriver driver;
  bool driverStarted = false;
  std::uint32_t coreChannels = 2;
  std::uint32_t blockFrames = 256;
  float* mix = nullptr;               // core-format block when the device format differs
  std::uint64_t lostPending = 0;      // audio thread: device silence not yet caught up (2.2)
  float focusGain = 1.0f;             // audio thread: SND_FOCUS_SILENCE ramp
  snd::compose::DeviceEventFlags deviceEvents;
  std::atomic<std::uint32_t> resumeRequested{0};  // snd_resume from a non-owner thread
  // Audio thread only (1.3, F17): the bridge downmix for the last (core, device) channel pair;
  // bridgeIn == 0 = not computed yet. Used when config.output_downmix != 0.
  snd::PanMatrix bridgeMatrix{};
  std::uint32_t bridgeIn = 0;
  std::uint32_t bridgeOut = 0;

  // --- output device facts (1.3, D-225, D-226, D-243, D-244; device_info.hpp; owner thread unless noted) ---
  snd::compose::HostDeviceReportSlot hostReport;  // any thread writes, the owner reads (bounded)
  // Owner thread: the newest host report seen (from the slot, or made on the owner thread while
  // the slot was taken); ticket 0 = none.
  snd::compose::HostDeviceReportSlot::Data hostNewest{};
  // PLATFORM iff ownDevice != nullptr and its backend is not SilentTimer / Manual; fixed at create.
  std::uint32_t deviceInfoSource = SND_DEVICE_INFO_SOURCE_NONE;
  snd_output_device_info deviceInfo{};      // current state
  std::uint32_t deliveredChangeCount = 0;   // change_count last given to the device callback
  snd_device_changed_fn deviceCallback = nullptr;
  void* deviceCallbackUser = nullptr;
  mutable snd::base::Mutex deviceInfoLock;  // guards publishedInfo (owner writes, any thread reads)
  snd_output_device_info publishedInfo{};
  // Owner thread (S4 / S5, device_profile_hook.cpp): the device last given to core's profile
  // selection, and whether recording it failed (full arena): retried at the next snd_update.
  snd::core::profile::DeviceInput deviceInput{};
  bool deviceInputPending = false;

  // --- callbacks (owner thread) ----------------------------------------------------------
  // The game's callbacks. Core gets trampolines (user = this system): on_end of a synth
  // playback waits in `heldEnds` while a render-ahead job may still call it (D-97).
  snd_callbacks callbacks{};
  bool hasCallbacks = false;
  struct HeldEnd {
    std::uint64_t handle;
    snd_end_reason reason;
    snd_end_detail detail;
  };
  HeldEnd* heldEnds = nullptr;  // [config.max_playbacks]
  std::uint32_t heldCount = 0;
};

namespace snd::compose {

// Builds every object of `sys` (zero-initialised storage already constructed) in
// the D-93 order. On failure everything built so far is taken down (Decompose)
// and the error is returned.
snd_result Compose(snd_system& sys, const snd_allocator* allocator, const snd_file_system* fileSystem) noexcept;
// Takes everything down in the reverse order. Idempotent.
void Decompose(snd_system& sys) noexcept;
// Owner thread, inside snd_update before core's Update: pending device work.
void ServiceDevice(snd_system& sys) noexcept;
// Owner thread: records the device input again when its last recording failed (deviceInputPending).
// snd_update calls it in ServiceDevice and again right after core's Update, whose publish leaves the
// owner an empty arena: a game that fills its arena before every snd_update still gets the device input
// recorded (published by the next snd_update). It can stay pending only while core cannot publish.
void RetryDeviceInput(snd_system& sys) noexcept;
// Owner thread: AudioDriver::Resume for a device the OS left SUSPENDED (D-66). false if
// there was nothing to resume or the device refused.
bool ResumeDevice(snd_system& sys) noexcept;

// Owner thread: snd_advance_output on the manual device (D-102). Periods advanced.
std::uint32_t AdvanceManualDevice(snd_system& sys, std::uint32_t periods, float* out) noexcept;

// Owner thread. Installs the game's callbacks (nullptr clears them) through core.
snd_result SetCallbacks(snd_system& sys, const snd_callbacks* callbacks) noexcept;
// Owner thread, after core's Update: on_end records whose callback has finished since.
void DeliverHeldEnds(snd_system& sys) noexcept;

// Lifecycle steps reported to the observer (tests).
void Note(const char* step) noexcept;

}  // namespace snd::compose

#endif  // SND_API_COMPOSE_SYSTEM_HPP
