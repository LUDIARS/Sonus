// Game side: command recording into the per-thread arenas (2.1,
// commands.hpp "Recording"), thread registration, and the recording API.
#include <bit>
#include <cmath>
#include <cstring>
#include <thread>

#include "core_impl.hpp"
#include "snd/format/modal_program.hpp"
#include "snd/format/patch_program.hpp"
#include "snd/internal/rt_check.hpp"

namespace snd::core {

namespace {

enum class Rec : std::uint8_t { Ok = 0, Rejected = 1, Coalesced = 2, Lost = 3 };

void SetBit(std::uint64_t* words, std::uint32_t slot) noexcept { words[slot >> 6] |= std::uint64_t{1} << (slot & 63u); }

void MarkFallback(ArenaView& av) noexcept { av.header->flags |= cmd::kArenaHasFallback; }

template <class P>
Rec Coalesce(Impl&, ArenaView&, const P&) noexcept {
  return Rec::Lost;  // no compact form (D-11): counted in stats.reserve_overflows
}
template <>
Rec Coalesce<cmd::Stop>(Impl& im, ArenaView& av, const cmd::Stop& c) noexcept {
  if (c.playback.slot >= im.cfg.maxPlaybacks) return Rec::Lost;
  SetBit(av.fallback.stopPlayback, c.playback.slot);
  MarkFallback(av);
  return Rec::Coalesced;
}
template <>
Rec Coalesce<cmd::DestroyEmitter>(Impl& im, ArenaView& av, const cmd::DestroyEmitter& c) noexcept {
  if (c.emitter.slot >= im.cfg.maxEmitters) return Rec::Lost;
  SetBit(av.fallback.destroyEmitter, c.emitter.slot);
  MarkFallback(av);
  return Rec::Coalesced;
}
template <>
Rec Coalesce<cmd::DestroyTransport>(Impl& im, ArenaView& av, const cmd::DestroyTransport& c) noexcept {
  if (c.transport.slot >= im.cfg.maxTransports) return Rec::Lost;
  SetBit(av.fallback.destroyTransport, c.transport.slot);
  MarkFallback(av);
  return Rec::Coalesced;
}
template <>
Rec Coalesce<cmd::DestroyUserBuffer>(Impl& im, ArenaView& av, const cmd::DestroyUserBuffer& c) noexcept {
  if (c.buffer.slot >= im.cfg.maxUserBuffers) return Rec::Lost;
  SetBit(av.fallback.destroyUserBuffer, c.buffer.slot);
  MarkFallback(av);
  return Rec::Coalesced;
}
template <>
Rec Coalesce<cmd::BankUnload>(Impl& im, ArenaView& av, const cmd::BankUnload& c) noexcept {
  if (c.bank.slot >= im.cfg.maxBanks) return Rec::Lost;
  SetBit(av.fallback.unloadBank, c.bank.slot);
  MarkFallback(av);
  return Rec::Coalesced;
}
Rec CoalesceParam(Impl& im, ArenaView& av, std::uint8_t scope, std::uint8_t isSwitch, Id id, HandleRef target,
                  std::uint32_t value) noexcept {
  cmd::OverflowFallback& fb = av.fallback;
  for (std::uint32_t i = 0; i < fb.paramCapacity; ++i) {
    cmd::OverflowParam& p = fb.params[i];
    if (p.used == 0u || (p.scope == scope && p.isSwitch == isSwitch && p.id == id && p.target.slot == target.slot &&
                         p.target.generation == target.generation)) {
      p.scope = scope;
      p.isSwitch = isSwitch;
      p.id = id;
      p.target = target;
      p.value = value;
      p.used = 1u;
      MarkFallback(av);
      return Rec::Coalesced;
    }
  }
  ++fb.lostParams;
  im.reserveOverflows.fetch_add(1u, std::memory_order_relaxed);  // a value lost (stats.reserve_overflows)
  return Rec::Lost;
}
template <>
Rec Coalesce<cmd::SetParam>(Impl& im, ArenaView& av, const cmd::SetParam& c) noexcept {
  return CoalesceParam(im, av, c.scope, 0u, c.param, c.target, std::bit_cast<std::uint32_t>(c.value));
}
template <>
Rec Coalesce<cmd::SetSwitch>(Impl& im, ArenaView& av, const cmd::SetSwitch& c) noexcept {
  return CoalesceParam(im, av, c.scope, 1u, c.group, c.target, c.value);
}

void WriteCommand(std::uint8_t* at, cmd::CommandType type, std::uint32_t size, std::uint32_t seq, const void* payload,
                  std::size_t payloadBytes) noexcept {
  std::memset(at, 0, size);
  cmd::CommandHeader h{static_cast<std::uint16_t>(type), static_cast<std::uint16_t>(size), seq};
  std::memcpy(at, &h, sizeof(h));
  if (payloadBytes != 0u) std::memcpy(at + sizeof(h), payload, payloadBytes);
}

// Appends to the producer's current arena following the delivery class.
// The application order (normal, reserve, fallback) must equal the recording
// order (commands.hpp): once a command went to the reserve, every later
// command of this arena goes to the reserve too (or is coalesced / rejected),
// and once the fallback section is in use the reserve takes nothing more.
Rec RecordRaw(Impl& im, Producer& pr, cmd::CommandType type, std::uint32_t size, const void* payload,
              std::size_t payloadBytes, cmd::Delivery delivery) noexcept {
  ArenaView& av = pr.arenas[pr.cycle.Current()];
  cmd::ArenaHeader& h = *av.header;
  if (h.reserveBytes == 0u && (h.flags & cmd::kArenaHasFallback) == 0u && h.normalBytes + size <= im.cfg.arenaBytes) {
    WriteCommand(av.normal + h.normalBytes, type, size, pr.seq++, payload, payloadBytes);
    h.normalBytes += size;
    ++h.commandCount;
    return Rec::Ok;
  }
  if ((delivery == cmd::Delivery::MustDeliver || delivery == cmd::Delivery::PlayCritical) &&
      (h.flags & cmd::kArenaHasFallback) == 0u && h.reserveBytes + size <= im.cfg.reserveBytes) {
    WriteCommand(av.reserve + h.reserveBytes, type, size, pr.seq++, payload, payloadBytes);
    h.reserveBytes += size;
    ++h.commandCount;
    return Rec::Ok;
  }
  return Rec::Rejected;
}

// Suspend and Resume have no per-command side effects: RenderBlock observes the final
// state after every producer and fallback has been applied. A full arena therefore
// needs one extra ordinary wire header to represent all its overflowing lifecycle calls.
snd_result RecordLifecycle(Impl& im, Producer& pr, cmd::CommandType type) noexcept {
  constexpr auto size = static_cast<std::uint32_t>(sizeof(cmd::CommandHeader));
  static_assert(cmd::kWireSize<cmd::Suspend> == size && cmd::kWireSize<cmd::Resume> == size);
  if (!pr.lifecycleTail && RecordRaw(im, pr, type, size, nullptr, 0, cmd::Delivery::MustDeliver) == Rec::Ok) {
    return SND_OK;
  }
  ArenaView& av = pr.arenas[pr.cycle.Current()];
  auto& h = *av.header;
  if (!pr.lifecycleTail) {
    // Either fallback has closed the reserve, or even its smallest packet did not fit.
    // No later ordinary packet can append; the tail remains the last reserve header.
    h.reserveBytes += size;
    ++h.commandCount;
    pr.lifecycleTail = true;
  }
  WriteCommand(av.reserve + h.reserveBytes - size, type, size, pr.seq++, nullptr, 0);
  im.fallbackCommands.fetch_add(1u, std::memory_order_relaxed);
  return SND_OK;
}

template <class P>
Rec Record(Impl& im, Producer& pr, const P& payload, cmd::Delivery delivery = cmd::CommandTraits<P>::kDelivery) noexcept {
  using T = cmd::CommandTraits<P>;
  const std::size_t bytes = std::is_empty_v<P> ? 0u : sizeof(P);
  const Rec r = RecordRaw(im, pr, T::kType, T::kSize, &payload, bytes, delivery);
  if (r == Rec::Ok) return r;
  ArenaView& av = pr.arenas[pr.cycle.Current()];
  if (delivery == cmd::Delivery::MustDeliver) {
    // D-11: coalesced commands are delivered (not counted); a command the fallback cannot
    // represent is refused synchronously (SND_ERR_COMMAND_BUFFER_FULL, the caller knows);
    // only parameter values beyond the table are lost (counted in CoalesceParam).
    const Rec c = Coalesce<P>(im, av, payload);
    if (c == Rec::Coalesced) im.fallbackCommands.fetch_add(1u, std::memory_order_relaxed);
    return c;
  }
  ++av.header->droppedCount;
  av.header->flags |= cmd::kArenaDroppedCommands;
  im.rejectedCommands.fetch_add(1u, std::memory_order_relaxed);
  return Rec::Rejected;
}

snd_result ResultOf(Rec r) noexcept {
  return (r == Rec::Ok || r == Rec::Coalesced) ? SND_OK : SND_ERR_COMMAND_BUFFER_FULL;
}

Producer* ProducerOf(Impl& im) noexcept {
  const std::uint32_t p = CurrentProducer(im);
  return p == kNoSlot ? nullptr : &im.producers[p];
}

snd_when WhenOf(const snd_when* w) noexcept {
  if (w != nullptr) return *w;
  snd_when z{};
  z.kind = static_cast<std::uint8_t>(SND_WHEN_IMMEDIATE);
  return z;
}
bool ValidWhen(const snd_when* w) noexcept {
  return w == nullptr || (w->kind <= SND_WHEN_DELAY_US && (w->flags & ~SND_WHEN_FLAG_PICKUP_ALIGN) == 0u &&
                          w->offset_ticks <= SND_ENTRY_MAX_OFFSET_TICKS &&
                          w->offset_ticks >= -SND_ENTRY_MAX_OFFSET_TICKS);
}
// 1.4 (D-245): the entry ranges of snd/types.h, the same as livelink/src/command_check.cpp.
bool EntryVolume(float v) noexcept { return std::isfinite(v) && v >= 0.0f && v <= SND_ENTRY_MAX_VOLUME; }
bool EntryPitch(float p) noexcept {
  return std::isfinite(p) && p >= SND_ENTRY_MIN_PITCH && p <= SND_ENTRY_MAX_PITCH;
}
bool EntryBpm(float b) noexcept { return std::isfinite(b) && b >= SND_ENTRY_MIN_BPM && b <= SND_ENTRY_MAX_BPM; }
bool EntrySeconds(float s) noexcept { return !std::isnan(s) && s <= SND_ENTRY_MAX_SECONDS; }
// The functions that took a finite fade before 1.4 keep refusing -Inf.
bool EntryFiniteSeconds(float s) noexcept { return std::isfinite(s) && s <= SND_ENTRY_MAX_SECONDS; }

HandleRef Ref(std::uint64_t v) noexcept { return HandleRef::FromValue(v); }

std::uint32_t PriorityHint(const Impl& im, Id event) noexcept {
  const std::uint32_t mask = im.eventPriorityMask;
  for (std::uint32_t i = base::MixU32(event) & mask, n = 0; n <= mask; i = (i + 1u) & mask, ++n) {
    const std::uint64_t e = im.eventPriority[i].load(std::memory_order_acquire);
    if (e == 0u) return 0u;
    if (static_cast<std::uint32_t>(e >> 32) == event) return static_cast<std::uint32_t>(e);
  }
  return 0u;
}

bool TransportLive(const Impl& im, HandleRef t) noexcept {
  if ((t.slot & SND_TRANSPORT_PLAYBACK_BIT) != 0u) {
    return im.playbackSlots.IsCurrent(HandleRef{t.slot & ~SND_TRANSPORT_PLAYBACK_BIT, t.generation});
  }
  return im.transportSlots.IsCurrent(t);
}

// Records a play-family command; on rejection the handle ends REJECTED at the next Update (D-10).
template <class P>
Rec RecordPlay(Impl& im, Producer& pr, const P& c, Id event, bool oneShot) noexcept {
  im.oneShot[c.playback.slot].store(oneShot ? 1u : 0u, std::memory_order_relaxed);
  cmd::Delivery d = cmd::Delivery::Play;
  if (event != 0u && PriorityHint(im, event) >= im.cfg.criticalPriority) d = cmd::Delivery::PlayCritical;
  const Rec r = Record(im, pr, c, d);
  if (r != Rec::Ok) {
    RejectedPlay rp{c.playback.Value(), oneShot ? 1u : 0u, 0u};
    if (!im.rejected.TryPush(rp)) {
      // Cannot happen: at most maxPlaybacks handles exist. Keep the slot leak-free anyway.
      im.playbackSlots.Release(c.playback);
    }
  }
  return r;
}

}  // namespace

// ---------------------------------------------------------------------------
// Publishing the current arena (Update / Flush / Unregister)
// ---------------------------------------------------------------------------
bool PublishProducer(Impl& im, Producer& pr) noexcept {
  ArenaView& cur = pr.arenas[pr.cycle.Current()];
  if (cur.header->commandCount == 0u && (cur.header->flags & cmd::kArenaHasFallback) == 0u &&
      cur.header->droppedCount == 0u) {
    return true;  // nothing to publish
  }
  cur.header->publishSeq = ++pr.publishSeq;
  if (!pr.cycle.Publish()) return false;  // every other arena is with the audio thread: keep appending
  pr.lifecycleTail = false;  // ownership moved; failed publishes retain the pending control
  ArenaView& next = pr.arenas[pr.cycle.Current()];
  cmd::ArenaHeader& h = *next.header;
  const bool hadFallback = (h.flags & cmd::kArenaHasFallback) != 0u;
  h.normalBytes = 0;
  h.reserveBytes = 0;
  h.commandCount = 0;
  h.flags = 0;
  h.droppedCount = 0;
  if (hadFallback) {
    cmd::OverflowFallback& fb = next.fallback;
    std::memset(fb.stopPlayback, 0, sizeof(std::uint64_t) * base::notify::BitWords(im.cfg.maxPlaybacks));
    std::memset(fb.destroyEmitter, 0, sizeof(std::uint64_t) * base::notify::BitWords(im.cfg.maxEmitters));
    std::memset(fb.destroyTransport, 0, sizeof(std::uint64_t) * base::notify::BitWords(im.cfg.maxTransports));
    std::memset(fb.destroyUserBuffer, 0, sizeof(std::uint64_t) * base::notify::BitWords(im.cfg.maxUserBuffers));
    std::memset(fb.unloadBank, 0, sizeof(std::uint64_t) * base::notify::BitWords(im.cfg.maxBanks));
    for (std::uint32_t i = 0; i < fb.paramCapacity; ++i) fb.params[i].used = 0u;
    fb.lostParams = 0;
  }
  return true;
}

// Records a BankRegister from the owner thread (loader path). false: not recorded.
bool RecordBankRegister(Impl& im, const cmd::BankRegister& c) noexcept {
  return Record(im, im.producers[0], c) == Rec::Ok;
}
// Core-internal unload modes have no fallback form (the bit would mean StopAndUnload).
bool RecordBankUnload(Impl& im, const cmd::BankUnload& c) noexcept {
  return RecordRaw(im, im.producers[0], cmd::CommandType::BankUnload, cmd::CommandTraits<cmd::BankUnload>::kSize, &c,
                   sizeof(c), cmd::Delivery::MustDeliver) == Rec::Ok;
}

// ---------------------------------------------------------------------------
// Threads
// ---------------------------------------------------------------------------
namespace {
// Takes producer p for the calling thread: from `from` (0 free, 2 retiring) to 1.
bool TakeProducer(Impl& im, std::uint32_t p, std::uint32_t from, snd_result& res) noexcept {
  std::uint32_t expected = from;
  if (!im.producers[p].active.compare_exchange_strong(expected, 1u, std::memory_order_acq_rel)) return false;
  if (!TlsRegister(im, p)) {
    im.producers[p].active.store(from, std::memory_order_release);
    res = SND_ERR_LIMIT_REACHED;
    return true;
  }
  im.producers[p].lastThread.store(0u, std::memory_order_relaxed);
  res = SND_OK;
  return true;
}
}  // namespace

snd_result System::RegisterThread() noexcept {
  Impl& im = *impl_;
  if (CurrentProducer(im) != kNoSlot) return SND_OK;
  snd_result res = SND_OK;
  // The same thread registering again takes its producer back: a retiring one keeps
  // its unpublished arena, so the thread's commands stay in order (sonus.h).
  const std::uintptr_t me = ThreadToken();
  for (std::uint32_t p = 1; p < im.cfg.maxThreads; ++p) {
    Producer& pr = im.producers[p];
    if (pr.lastThread.load(std::memory_order_acquire) != me) continue;
    for (;;) {
      const std::uint32_t s = pr.active.load(std::memory_order_acquire);
      if (s == 3u) {  // Update is publishing it: a short wait
        std::this_thread::yield();
        continue;
      }
      if ((s == 2u || s == 0u) && TakeProducer(im, p, s, res)) return res;
      if (s == 2u || s == 0u || s == 3u) continue;  // changed under us: look again
      break;                                         // owned by another thread
    }
    break;
  }
  for (std::uint32_t p = 1; p < im.cfg.maxThreads; ++p) {
    if (TakeProducer(im, p, 0u, res)) return res;
  }
  return SND_ERR_LIMIT_REACHED;
}

snd_result System::UnregisterThread() noexcept {
  Impl& im = *impl_;
  const std::uint32_t p = CurrentProducer(im);
  if (p == kNoSlot) return SND_ERR_THREAD_NOT_REGISTERED;
  if (p == 0u) return SND_ERR_WRONG_THREAD;
  const bool published = PublishProducer(im, im.producers[p]);
  TlsUnregister(im);
  // Not published (every other arena is still with the audio thread): the producer
  // retires; the owner's Update publishes the arena once one came back, then frees
  // the producer. Its number is not reused before that, except by this same thread
  // registering again (RegisterThread), which continues the arena.
  im.producers[p].lastThread.store(ThreadToken(), std::memory_order_relaxed);
  im.producers[p].active.store(published ? 0u : 2u, std::memory_order_release);
  return SND_OK;
}

snd_result System::Flush() noexcept {
  Impl& im = *impl_;
  Producer* pr = ProducerOf(im);
  if (pr == nullptr) return SND_ERR_THREAD_NOT_REGISTERED;
  PublishProducer(im, *pr);
  return SND_OK;
}

// ---------------------------------------------------------------------------
// Recording API
// ---------------------------------------------------------------------------
#define SND_PRODUCER_OR(ret)        \
  Impl& im = *impl_;                \
  Producer* pr = ProducerOf(im);    \
  if (pr == nullptr) return ret;

snd_result System::Suspend() noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  return RecordLifecycle(im, *pr, cmd::CommandType::Suspend);
}
snd_result System::Resume() noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  return RecordLifecycle(im, *pr, cmd::CommandType::Resume);
}

snd_bank_handle System::LoadBankAsync(const char* path) noexcept {
  SND_PRODUCER_OR(snd_bank_handle{0})
  (void)pr;
  if (path == nullptr || im.banks == nullptr) return snd_bank_handle{0};
  snd_result r = SND_OK;
  const HandleRef h = im.banks->RequestLoad(path, &r);
  return snd_bank_handle{r == SND_OK ? h.Value() : 0u};
}

snd_result System::UnloadBank(snd_bank_handle bank, snd_unload_mode mode) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (im.banks == nullptr) return SND_ERR_INVALID_HANDLE;
  if (mode != SND_UNLOAD_STOP_AND_UNLOAD && mode != SND_UNLOAD_IF_UNUSED) return SND_ERR_INVALID_ARGUMENT;
  const HandleRef h = Ref(bank.value);
  const snd_bank_state before = im.banks->State(h);
  const snd_result r = im.banks->BeginUnload(h, mode, false);
  if (r != SND_OK) return r;
  if (before != SND_BANK_STATE_LOADED && before != SND_BANK_STATE_LOADING) return SND_OK;
  // A bank that core registered (or is about to) is unregistered at a block boundary.
  if (im.banks->State(h) == SND_BANK_STATE_UNLOADING) {
    return ResultOf(Record(im, *pr, cmd::BankUnload{h, mode, 0u}));
  }
  return SND_OK;
}

snd_result System::DeclareLanguage(const char* name) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (im.banks == nullptr) return SND_ERR_UNSUPPORTED;
  const snd_result r = im.banks->DeclareLanguage(name);
  if (r != SND_OK) return r;
  cmd::DeclareLanguage c{};
  const std::size_t n = std::strlen(name);
  c.language = HashId(std::string_view(name, n));
  c.nameBytes = static_cast<std::uint32_t>(n);
  std::memcpy(c.name, name, n);
  return ResultOf(Record(im, *pr, c));
}

snd_result System::SetLanguage(Id language) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (im.banks == nullptr) return SND_ERR_UNSUPPORTED;
  {
    base::LockGuard lock(im.gameMutex);
    // A bank of `language` still draining from an earlier switch: keep it (cancel the
    // drain) and do not load a second copy (BankManager returns the loaded handle).
    for (std::uint32_t i = 0; i < im.drainingCount;) {
      const bk::PreparedBank* pb = im.banks->Prepared(im.draining[i]);
      if (pb != nullptr && pb->languageId == language) {
        const HandleRef h = im.draining[i];
        const cmd::BankUnload cu{h, kCancelUnloadWhenUnused, 0u};
        if (RecordRaw(im, *pr, cmd::CommandType::BankUnload, cmd::CommandTraits<cmd::BankUnload>::kSize, &cu, sizeof(cu),
                      cmd::Delivery::MustDeliver) == Rec::Ok) {
          im.draining[i] = im.draining[--im.drainingCount];
          continue;
        }
      }
      ++i;
    }
    snd_result r = SND_OK;
    const std::uint32_t n = im.banks->SetLanguage(language, im.languagePlan, kMaxLanguageSwitches, &r);
    if (r == SND_ERR_NOT_FOUND) return SND_ERR_NOT_FOUND;
    for (std::uint32_t i = 0; i < n && im.switchCount < kMaxLanguageSwitches; ++i) {
      snd_result lr = SND_OK;
      const HandleRef nh = im.banks->RequestLoad(im.languagePlan[i].newPath, &lr);
      if (lr != SND_OK) continue;
      im.switches[im.switchCount++] = Impl::PendingSwitch{im.languagePlan[i].oldBank, nh};
    }
  }
  return ResultOf(Record(im, *pr, cmd::SetLanguage{language, 0u}));
}

snd_playback_handle System::Play(Id event, snd_emitter_handle emitter, const snd_when* when) noexcept {
  SND_PRODUCER_OR(snd_playback_handle{0})
  if (!ValidWhen(when)) return snd_playback_handle{0};
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  cmd::Play c{};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.event = event;
  c.when = WhenOf(when);
  c.priorityHint = PriorityHint(im, event);
  RecordPlay(im, *pr, c, event, false);
  return snd_playback_handle{h.Value()};
}

// Stage 3 (group 4), D-146: Play with a fade-in, in Play.flags bits 16..31 (milliseconds,
// rounded, 1..65535; 0 = none). NaN, infinite or negative: invalid handle.
snd_playback_handle System::PlayFade(Id event, snd_emitter_handle emitter, const snd_when* when,
                                     float fadeInSeconds) noexcept {
  if (!(fadeInSeconds >= 0.0f) || !(fadeInSeconds < 1.0e9f)) return snd_playback_handle{0};
  SND_PRODUCER_OR(snd_playback_handle{0})
  if (!ValidWhen(when)) return snd_playback_handle{0};
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  cmd::Play c{};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.event = event;
  float ms = fadeInSeconds * 1000.0f + 0.5f;
  ms = ms > 65535.0f ? 65535.0f : ms;
  c.flags = static_cast<std::uint32_t>(ms) << cmd::kPlayFadeInMsShift;
  c.when = WhenOf(when);
  c.priorityHint = PriorityHint(im, event);
  RecordPlay(im, *pr, c, event, false);
  return snd_playback_handle{h.Value()};
}

snd_result System::PlayOneShot(Id event, snd_emitter_handle emitter, const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (!ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return SND_ERR_LIMIT_REACHED;
  cmd::Play c{};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.event = event;
  c.flags = cmd::kPlayOneShot;
  c.when = WhenOf(when);
  c.priorityHint = PriorityHint(im, event);
  return ResultOf(RecordPlay(im, *pr, c, event, true));
}

snd_result System::PlayAt(Id event, const snd_vec3* position, const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (position == nullptr || !ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return SND_ERR_LIMIT_REACHED;
  cmd::Play c{};
  c.playback = h;
  c.event = event;
  c.flags = cmd::kPlayOneShot | cmd::kPlayHasPosition;
  c.when = WhenOf(when);
  c.position = *position;
  c.priorityHint = PriorityHint(im, event);
  return ResultOf(RecordPlay(im, *pr, c, event, true));
}

snd_result System::Stop(snd_playback_handle playback, float fadeSeconds, const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!ValidWhen(when) || !EntrySeconds(fadeSeconds)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::Stop{h, fadeSeconds, 0u, WhenOf(when)}));
}

snd_result System::Pause(snd_playback_handle playback, float fadeSeconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!EntrySeconds(fadeSeconds)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::PauseResume{h, fadeSeconds, 1u}));
}
snd_result System::ResumePlayback(snd_playback_handle playback, float fadeSeconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!EntrySeconds(fadeSeconds)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::PauseResume{h, fadeSeconds, 0u}));
}

snd_result System::SetScheduledStop(snd_playback_handle playback, const snd_when* when, float fadeSeconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!ValidWhen(when) || !EntrySeconds(fadeSeconds)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetScheduledStop{h, fadeSeconds, 0u, WhenOf(when)}));
}

snd_emitter_handle System::CreateEmitter() noexcept {
  SND_PRODUCER_OR(snd_emitter_handle{0})
  const HandleRef h = im.emitterSlots.Acquire();
  if (h.generation == 0u) return snd_emitter_handle{0};
  if (ResultOf(Record(im, *pr, cmd::CreateEmitter{h})) != SND_OK) {  // D-11: refused, not lost
    im.emitterSlots.Release(h);
    return snd_emitter_handle{0};
  }
  return snd_emitter_handle{h.Value()};
}
snd_result System::DestroyEmitter(snd_emitter_handle emitter) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(emitter.value);
  if (!im.emitterSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  return ResultOf(Record(im, *pr, cmd::DestroyEmitter{h}));
}
snd_result System::SetTransform(snd_emitter_handle emitter, const snd_vec3* position, const snd_vec3* forward,
                                const snd_vec3* velocity) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(emitter.value);
  if (!im.emitterSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  cmd::SetTransform c{};
  c.emitter = h;
  if (position != nullptr) {
    c.position = *position;
    c.mask |= cmd::kTransformPosition;
  }
  if (forward != nullptr) {
    c.forward = *forward;
    c.mask |= cmd::kTransformForward;
  }
  if (velocity != nullptr) {
    c.velocity = *velocity;
    c.mask |= cmd::kTransformVelocity;
  }
  return ResultOf(Record(im, *pr, c));
}
snd_result System::SetListener(std::uint32_t index, const snd_listener_desc* listener) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (listener == nullptr || index >= im.cfg.maxListeners) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetListener{index, 0u, *listener}));
}

snd_result System::SetParamGlobal(Id param, float value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (!std::isfinite(value)) return SND_ERR_INVALID_ARGUMENT;
  cmd::SetParam c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Global);
  c.param = param;
  c.value = value;
  return ResultOf(Record(im, *pr, c));
}
snd_result System::SetParamEmitter(snd_emitter_handle emitter, Id param, float value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(emitter.value);
  if (!im.emitterSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!std::isfinite(value)) return SND_ERR_INVALID_ARGUMENT;
  cmd::SetParam c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Emitter);
  c.param = param;
  c.target = h;
  c.value = value;
  return ResultOf(Record(im, *pr, c));
}
snd_result System::SetParamPlayback(snd_playback_handle playback, Id param, float value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!std::isfinite(value)) return SND_ERR_INVALID_ARGUMENT;
  cmd::SetParam c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Playback);
  c.param = param;
  c.target = h;
  c.value = value;
  return ResultOf(Record(im, *pr, c));
}
snd_result System::SetSwitchGlobal(Id group, Id value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  cmd::SetSwitch c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Global);
  c.group = group;
  c.value = value;
  return ResultOf(Record(im, *pr, c));
}
snd_result System::SetSwitchEmitter(snd_emitter_handle emitter, Id group, Id value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(emitter.value);
  if (!im.emitterSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  cmd::SetSwitch c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Emitter);
  c.group = group;
  c.target = h;
  c.value = value;
  return ResultOf(Record(im, *pr, c));
}
snd_result System::SetSwitchPlayback(snd_playback_handle playback, Id group, Id value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  cmd::SetSwitch c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Playback);
  c.group = group;
  c.target = h;
  c.value = value;
  return ResultOf(Record(im, *pr, c));
}

snd_result System::SetBusVolume(Id bus, float volume, float fadeSeconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (!EntryVolume(volume) || !EntryFiniteSeconds(fadeSeconds)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetBusVolume{bus, volume, fadeSeconds < 0 ? 0 : fadeSeconds, 0u}));
}
void System::SetFocusLost(bool lost) noexcept {
  impl_->focusLost.store(lost, std::memory_order_relaxed);
}
snd_result System::SetCategorySolo(Id category, bool solo) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  return ResultOf(Record(im, *pr, cmd::SetCategoryVolume{category, solo ? 1.0f : 0.0f, 0.0f, 1u}));
}
snd_result System::SetSnapshotActionTransition(Id snapshot, float seconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (!std::isfinite(seconds) || seconds < 0.0f) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::ApplySnapshot{snapshot, 0.0f, seconds, 1u}));
}
snd_result System::ApplySnapshot(Id snapshot, float weight, float timeSeconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (!std::isfinite(weight) || weight < 0.0f || weight > 1.0f || !EntryFiniteSeconds(timeSeconds)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  return ResultOf(Record(im, *pr, cmd::ApplySnapshot{snapshot, weight, timeSeconds < 0 ? 0 : timeSeconds, 0u}));
}
snd_result System::SetCategoryVolume(Id category, float volume, float fadeSeconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (!EntryVolume(volume) || !EntryFiniteSeconds(fadeSeconds)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetCategoryVolume{category, volume, fadeSeconds < 0 ? 0 : fadeSeconds, 0u}));
}
snd_result System::PauseCategory(Id category, bool paused) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  return ResultOf(Record(im, *pr, cmd::PauseCategory{category, paused ? 1u : 0u}));
}
snd_result System::MuteCategory(Id category, bool muted) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  return ResultOf(Record(im, *pr, cmd::MuteCategory{category, muted ? 1u : 0u}));
}

snd_result System::SetMusicState(snd_playback_handle music, Id state, const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(music.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetMusicState{h, state, 0u, WhenOf(when)}));
}
snd_result System::PrepareMusicState(snd_playback_handle music, Id state) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(music.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  return ResultOf(Record(im, *pr, cmd::PrepareMusicState{h, state, 0u}));
}
snd_transport_handle System::CreateTransport(const snd_transport_desc* desc) noexcept {
  SND_PRODUCER_OR(snd_transport_handle{0})
  if (desc == nullptr || !EntryBpm(desc->bpm) || desc->beats_per_bar == 0u ||
      (desc->beat_unit != 2u && desc->beat_unit != 4u && desc->beat_unit != 8u && desc->beat_unit != 16u)) {
    return snd_transport_handle{0};
  }
  const HandleRef h = im.transportSlots.Acquire();
  if (h.generation == 0u) return snd_transport_handle{0};
  if (ResultOf(Record(im, *pr, cmd::CreateTransport{h, *desc})) != SND_OK) {
    im.transportSlots.Release(h);
    return snd_transport_handle{0};
  }
  return snd_transport_handle{h.Value()};
}
snd_result System::DestroyTransport(snd_transport_handle transport) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(transport.value);
  if ((h.slot & SND_TRANSPORT_PLAYBACK_BIT) != 0u) return SND_ERR_INVALID_ARGUMENT;
  if (!im.transportSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  return ResultOf(Record(im, *pr, cmd::DestroyTransport{h}));
}
snd_result System::SetTransportState(snd_transport_handle transport, snd_transport_state state,
                                     const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(transport.value);
  if (!TransportLive(im, h)) return SND_ERR_INVALID_HANDLE;
  if (state > SND_TRANSPORT_PAUSED || !ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetTransportState{h, state, 0u, WhenOf(when)}));
}
snd_result System::SetTempo(snd_transport_handle transport, float bpm, const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(transport.value);
  if (!TransportLive(im, h)) return SND_ERR_INVALID_HANDLE;
  if (!EntryBpm(bpm) || !ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetTempo{h, bpm, 0u, WhenOf(when)}));
}
snd_result System::SeekTransport(snd_transport_handle transport, const snd_musical_time* position,
                                 const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(transport.value);
  if (!TransportLive(im, h)) return SND_ERR_INVALID_HANDLE;
  if (position == nullptr || !ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SeekTransport{h, *position, 0u, WhenOf(when)}));
}
snd_result System::SetTransportPitch(snd_transport_handle transport, float pitch, const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(transport.value);
  if (!TransportLive(im, h)) return SND_ERR_INVALID_HANDLE;
  if (!EntryPitch(pitch) || !ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetTempo{h, pitch, cmd::kTempoVariantPitch, WhenOf(when)}));
}
snd_result System::PlayStinger(snd_playback_handle music, Id stinger, const snd_when* when) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(music.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (stinger == 0u || !ValidWhen(when)) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(Record(im, *pr, cmd::SetMusicState{h, stinger, cmd::kMusicStateVariantStinger, WhenOf(when)}));
}

snd_playback_handle System::PlaySynth(const snd_synth_desc* desc, snd_emitter_handle emitter,
                                      const snd_when* when) noexcept {
  SND_PRODUCER_OR(snd_playback_handle{0})
  if (desc == nullptr || (desc->callback == nullptr && desc->cpp_callback == nullptr) || desc->channels == 0u ||
      desc->channels > kMaxChannels || !ValidWhen(when)) {
    return snd_playback_handle{0};
  }
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  cmd::PlaySynth c{};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.when = WhenOf(when);
  c.desc = *desc;
  RecordPlay(im, *pr, c, desc->event_template, false);
  return snd_playback_handle{h.Value()};
}

snd_user_buffer_handle System::CreateUserBuffer(const snd_user_buffer_desc* desc) noexcept {
  SND_PRODUCER_OR(snd_user_buffer_handle{0})
  if (desc == nullptr || desc->channels == nullptr || desc->channel_count == 0u || desc->channel_count > kMaxChannels ||
      desc->frames == 0u || desc->mode > SND_USER_BUFFER_STATIC) {
    return snd_user_buffer_handle{0};
  }
  for (std::uint32_t c = 0; c < desc->channel_count; ++c) {
    if (desc->channels[c] == nullptr) return snd_user_buffer_handle{0};
  }
  const HandleRef h = im.userBufferSlots.Acquire();
  if (h.generation == 0u) return snd_user_buffer_handle{0};
  source::UserBufferControl& ub = im.userBuffers[h.slot];
  for (std::uint32_t c = 0; c < kMaxChannels; ++c) ub.channels[c] = c < desc->channel_count ? desc->channels[c] : nullptr;
  ub.channelCount = desc->channel_count;
  ub.frames = desc->frames;
  ub.sampleRate = desc->sample_rate == 0u ? im.cfg.sampleRate : desc->sample_rate;
  ub.mode = desc->mode;
  ub.loop = desc->loop;
  ub.writePos.store(desc->mode == SND_USER_BUFFER_STATIC ? desc->frames : 0u, std::memory_order_relaxed);
  ub.readPos.store(0u, std::memory_order_relaxed);
  ub.generation.store(h.generation, std::memory_order_release);
  if (ResultOf(Record(im, *pr, cmd::CreateUserBuffer{h, *desc})) != SND_OK) {
    ub.generation.store(0u, std::memory_order_release);
    im.userBufferSlots.Release(h);
    return snd_user_buffer_handle{0};
  }
  return snd_user_buffer_handle{h.Value()};
}
snd_result System::DestroyUserBuffer(snd_user_buffer_handle buffer) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(buffer.value);
  if (!im.userBufferSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  return ResultOf(Record(im, *pr, cmd::DestroyUserBuffer{h}));
}
snd_playback_handle System::PlayUserBuffer(snd_user_buffer_handle buffer, Id bus, snd_emitter_handle emitter,
                                           const snd_when* when) noexcept {
  SND_PRODUCER_OR(snd_playback_handle{0})
  const HandleRef b = Ref(buffer.value);
  if (!im.userBufferSlots.IsCurrent(b) || !ValidWhen(when)) return snd_playback_handle{0};
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  cmd::PlayUserBuffer c{};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.buffer = b;
  c.bus = bus;
  c.when = WhenOf(when);
  RecordPlay(im, *pr, c, 0u, false);
  return snd_playback_handle{h.Value()};
}
snd_playback_handle System::PlayInput(const snd_input_desc* desc, snd_emitter_handle emitter,
                                      const snd_when* when) noexcept {
  SND_PRODUCER_OR(snd_playback_handle{0})
  if (desc == nullptr || desc->channels == 0u || desc->channels > kMaxChannels || !ValidWhen(when)) {
    return snd_playback_handle{0};
  }
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  cmd::PlayInput c{};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.desc = *desc;
  c.when = WhenOf(when);
  RecordPlay(im, *pr, c, 0u, false);
  return snd_playback_handle{h.Value()};
}

// 1.4 (D-248): direct synth plays. The checks are the shared command table's (command_check.cpp).
snd_playback_handle System::PlayPatch(const snd_patch_desc* desc, snd_emitter_handle emitter,
                                      const snd_when* when) noexcept {
  SND_PRODUCER_OR(snd_playback_handle{0})
  namespace pt = bank_format::patch;
  if (desc == nullptr || desc->struct_size != sizeof(snd_patch_desc) || desc->nodes == nullptr ||
      desc->node_count < 2u || desc->node_count > SND_PATCH_MAX_NODES || desc->reserved != 0u ||
      !EntryVolume(desc->volume) || !std::isfinite(desc->gate_seconds) || desc->gate_seconds < 0.0 ||
      desc->gate_seconds > SND_ENTRY_MAX_SECONDS || desc->priority > 255u || !ValidWhen(when)) {
    return snd_playback_handle{0};
  }
  cmd::PlayPatch c{};
  pt::PatchNode nodes[pt::kPatchMaxNodes];
  for (std::uint32_t i = 0; i < desc->node_count; ++i) {
    const snd_patch_node& n = desc->nodes[i];
    nodes[i].op = static_cast<pt::PatchOp>(n.op);
    nodes[i].a = n.a;
    nodes[i].b = n.b;
    nodes[i].waveform = n.waveform;
    for (unsigned j = 0; j < 4u; ++j) nodes[i].arg[j] = n.arg[j];
  }
  const std::size_t bytes = pt::Encode(nodes, desc->node_count, c.program, sizeof(c.program));
  if (bytes == 0u) return snd_playback_handle{0};
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.when = WhenOf(when);
  c.bus = desc->bus;
  c.eventTemplate = desc->event_template;
  c.volume = desc->volume;
  c.priority = desc->priority;
  c.seed = desc->seed;
  c.programBytes = static_cast<std::uint32_t>(bytes);
  c.gateSeconds = desc->gate_seconds;
  RecordPlay(im, *pr, c, desc->event_template, false);
  return snd_playback_handle{h.Value()};
}
// 1.4 stage 3 (D-251): the modes become a MODL program in a cmd::PlayPatch (no gate).
snd_playback_handle System::PlayModal(const snd_modal_desc* desc, snd_emitter_handle emitter,
                                      const snd_when* when) noexcept {
  SND_PRODUCER_OR(snd_playback_handle{0})
  namespace md = bank_format::modal;
  static_assert(md::ModalProgramBytes(SND_MODAL_PLAY_MAX_MODES) <= cmd::kPlayPatchProgramBytes &&
                md::ModalProgramBytes(SND_MODAL_PLAY_MAX_MODES + 1u) > cmd::kPlayPatchProgramBytes);
  static_assert(SND_MODAL_MAX_MODES == md::kModalMaxModes);
  if (desc == nullptr || desc->struct_size != sizeof(snd_modal_desc) || desc->modes == nullptr ||
      desc->mode_count < 1u || desc->mode_count > SND_MODAL_PLAY_MAX_MODES || desc->excitation > 1u ||
      desc->reserved[0] != 0u || desc->reserved[1] != 0u || !EntryVolume(desc->volume) || desc->priority > 255u ||
      !ValidWhen(when)) {
    return snd_playback_handle{0};
  }
  md::Program program;
  program.count = desc->mode_count;
  program.excitation = static_cast<md::Excitation>(desc->excitation);
  program.burstSeconds = desc->burst_seconds;
  program.brightnessHz = desc->brightness_hz;
  program.jitterCents = desc->jitter_cents;
  program.decayScale = desc->decay_scale;
  for (std::uint32_t i = 0; i < desc->mode_count; ++i)
    program.modes[i] = {desc->modes[i].frequency_hz, desc->modes[i].decay_seconds, desc->modes[i].amplitude};
  cmd::PlayPatch c{};
  const std::size_t bytes = md::Encode(program, c.program, sizeof(c.program));
  if (bytes == 0u) return snd_playback_handle{0};
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.when = WhenOf(when);
  c.bus = desc->bus;
  c.eventTemplate = desc->event_template;
  c.volume = desc->volume;
  c.priority = desc->priority;
  c.seed = desc->seed;
  c.programBytes = static_cast<std::uint32_t>(bytes);
  RecordPlay(im, *pr, c, desc->event_template, false);
  return snd_playback_handle{h.Value()};
}
namespace {
bool InRange(float v, float lo, float hi) noexcept { return std::isfinite(v) && v >= lo && v <= hi; }
template <class P>
Rec RecordVariant(Impl& im, Producer& pr, const P& payload) noexcept;  // defined below (stage 3)
}  // namespace
snd_playback_handle System::PlayGranular(const snd_granular_desc* desc, snd_emitter_handle emitter,
                                         const snd_when* when) noexcept {
  SND_PRODUCER_OR(snd_playback_handle{0})
  if (desc == nullptr || desc->struct_size != sizeof(snd_granular_desc) || desc->asset == 0u ||
      !InRange(desc->density, 0.0f, 384000.0f) || !InRange(desc->length_ms, 0.0f, 1000.0f) ||
      !InRange(desc->position, 0.0f, 1.0f) || !InRange(desc->position_jitter, 0.0f, 1.0f) ||
      !InRange(desc->pitch_cents, -4800.0f, 4800.0f) || !InRange(desc->pitch_jitter_cents, 0.0f, 4800.0f) ||
      desc->window > 2u || !EntryVolume(desc->volume) || desc->priority > 255u || !ValidWhen(when)) {
    return snd_playback_handle{0};
  }
  const HandleRef h = im.playbackSlots.Acquire();
  if (h.generation == 0u) return snd_playback_handle{0};
  cmd::PlayGranular c{};
  c.playback = h;
  c.emitter = Ref(emitter.value);
  c.when = WhenOf(when);
  c.bus = desc->bus;
  c.eventTemplate = desc->event_template;
  c.volume = desc->volume;
  c.priority = desc->priority;
  c.seed = desc->seed;
  c.asset = desc->asset;
  c.density = desc->density;
  c.lengthMs = desc->length_ms;
  c.position = desc->position;
  c.positionJitter = desc->position_jitter;
  c.pitchCents = desc->pitch_cents;
  c.pitchJitterCents = desc->pitch_jitter_cents;
  c.window = desc->window;
  RecordPlay(im, *pr, c, desc->event_template, false);
  return snd_playback_handle{h.Value()};
}
snd_result System::SetPlaybackInput(snd_playback_handle playback, std::uint32_t index, float value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (index >= SND_PATCH_INPUTS || !std::isfinite(value)) return SND_ERR_INVALID_ARGUMENT;
  cmd::SetParam c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Playback);
  c.reserved[0] = cmd::kParamVariantPatchInput;
  c.param = index;
  c.target = h;
  c.value = value;
  return ResultOf(RecordVariant(im, *pr, c));
}

snd_result System::RecordLive(cmd::CommandType type, const void* payload, std::uint32_t payloadBytes) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const cmd::CommandInfo* info = cmd::FindCommandInfo(static_cast<std::uint16_t>(type));
  if (info == nullptr || info->origin != cmd::Origin::LiveLink) return SND_ERR_INVALID_ARGUMENT;
  if (payloadBytes + sizeof(cmd::CommandHeader) > info->wireSize || (payloadBytes != 0u && payload == nullptr)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  if (type == cmd::CommandType::LiveAudition) {
    // Audition plays get a game-side playback slot like any play (one-shot).
    cmd::LiveAudition c{};
    std::memcpy(&c, payload, payloadBytes < sizeof(c) ? payloadBytes : sizeof(c));
    const HandleRef h = im.playbackSlots.Acquire();
    if (h.generation == 0u) return SND_ERR_LIMIT_REACHED;
    c.playback = h;
    c.flags |= cmd::kPlayOneShot;
    im.oneShot[h.slot].store(1u, std::memory_order_relaxed);
    const Rec r = Record(im, *pr, c);
    if (r != Rec::Ok) {
      im.playbackSlots.Release(h);
      return SND_ERR_COMMAND_BUFFER_FULL;
    }
    return SND_OK;
  }
  const Rec r = RecordRaw(im, *pr, type, info->wireSize, payload, payloadBytes, info->delivery);
  return r == Rec::Ok ? SND_OK : SND_ERR_COMMAND_BUFFER_FULL;
}

// ---------------------------------------------------------------------------
// Stage 3 (coverage, group 2): effects at run time (D-130, D-132). Variant commands
// (fx_control.hpp) are must-deliver but never go to the coalescing fallback, which
// keeps no variant: when the reserve is full too they are refused (counted as
// reserve overflows) and the call returns SND_ERR_COMMAND_BUFFER_FULL.
// ---------------------------------------------------------------------------
namespace {
template <class P>
Rec RecordVariant(Impl& im, Producer& pr, const P& payload) noexcept {
  using T = cmd::CommandTraits<P>;
  const Rec r = RecordRaw(im, pr, T::kType, T::kSize, &payload, sizeof(P), cmd::Delivery::MustDeliver);
  if (r != Rec::Ok) im.reserveOverflows.fetch_add(1u, std::memory_order_relaxed);
  return r;
}
// True when `bytes` more must-deliver bytes fit the producer's current arena, all in the
// normal region or all in the reserve (RecordRaw then writes every one of them). Only the
// owning thread appends to its producer's current arena, so the answer holds until it
// records (other threads record into their own arenas).
bool ArenaFits(const Impl& im, Producer& pr, std::uint32_t bytes) noexcept {
  const ArenaView& av = pr.arenas[pr.cycle.Current()];
  const cmd::ArenaHeader& h = *av.header;
  if ((h.flags & cmd::kArenaHasFallback) != 0u) return false;
  if (h.reserveBytes == 0u && h.normalBytes + bytes <= im.cfg.arenaBytes) return true;
  return h.reserveBytes + bytes <= im.cfg.reserveBytes;
}
bool EffectKindKnown(const Impl& im, Id kind) noexcept {
  for (std::uint32_t p = 0; p < im.config.plugins.effect_count; ++p) {
    if (im.config.plugins.effects[p].effect_type == kind) return true;
  }
  return dsp::FindEffect(kind) != nullptr;
}
}  // namespace

snd_result System::SetEffectParam(Id bus, std::uint32_t effectIndex, std::uint32_t paramIndex, float value,
                                  float fadeSeconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (effectIndex >= kMaxBusEffects || paramIndex >= dsp::kMaxEffectParams || !std::isfinite(value) ||
      !EntryFiniteSeconds(fadeSeconds)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const cmd::SetBusVolume c{bus, value, fadeSeconds < 0 ? 0 : fadeSeconds, BusEffectParamReserved(effectIndex, paramIndex)};
  return ResultOf(RecordVariant(im, *pr, c));
}

snd_result System::SetEventVoiceEffect(Id event, std::uint32_t slot, Id effectKind, const float* params,
                                       std::uint32_t paramCount) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (event == 0u || slot >= im.vfx.chain || paramCount > dsp::kMaxEffectParams ||
      (paramCount != 0u && params == nullptr)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  for (std::uint32_t i = 0; i < paramCount; ++i) {
    if (!std::isfinite(params[i])) return SND_ERR_INVALID_ARGUMENT;
  }
  if (effectKind != 0u && !EffectKindKnown(im, effectKind)) return SND_ERR_NOT_FOUND;
  // All or nothing (the SetSwitch and its values): check the room for every command first.
  const std::uint32_t values = effectKind != 0u ? paramCount : 0u;
  const std::uint32_t bytes =
      cmd::CommandTraits<cmd::SetSwitch>::kSize + values * cmd::CommandTraits<cmd::SetParam>::kSize;
  if (!ArenaFits(im, *pr, bytes)) {
    im.reserveOverflows.fetch_add(1u, std::memory_order_relaxed);
    return SND_ERR_COMMAND_BUFFER_FULL;
  }
  cmd::SetSwitch sw{};
  sw.scope = static_cast<std::uint8_t>(ParamScope::Global);
  sw.reserved[0] = kSwitchVariantVoiceEffect;
  sw.reserved[1] = static_cast<std::uint8_t>(slot);
  sw.reserved[2] = static_cast<std::uint8_t>(effectKind != 0u ? paramCount : 0u);
  sw.group = event;
  sw.value = effectKind;
  if (RecordVariant(im, *pr, sw) != Rec::Ok) return SND_ERR_COMMAND_BUFFER_FULL;
  if (effectKind == 0u) return SND_OK;
  for (std::uint32_t i = 0; i < paramCount; ++i) {
    cmd::SetParam c{};
    c.scope = static_cast<std::uint8_t>(ParamScope::Global);
    c.reserved[0] = kParamVariantVoiceEffect;
    c.reserved[1] = static_cast<std::uint8_t>(slot);
    c.reserved[2] = static_cast<std::uint8_t>(i);
    c.param = event;
    c.value = params[i];
    if (RecordVariant(im, *pr, c) != Rec::Ok) return SND_ERR_COMMAND_BUFFER_FULL;
  }
  return SND_OK;
}

snd_result System::SetPlaybackEffectParam(snd_playback_handle playback, std::uint32_t slot, std::uint32_t paramIndex,
                                          float value) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(playback.value);
  if (!im.playbackSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (slot >= im.vfx.chain || paramIndex >= dsp::kMaxEffectParams || !std::isfinite(value)) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  cmd::SetParam c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Playback);
  c.reserved[0] = kParamVariantVoiceEffect;
  c.reserved[1] = static_cast<std::uint8_t>(slot);
  c.reserved[2] = static_cast<std::uint8_t>(paramIndex);
  c.target = h;
  c.value = value;
  return ResultOf(RecordVariant(im, *pr, c));
}

snd_result System::SetEmitterShape(snd_emitter_handle emitter, snd_emitter_shape kind, const snd_vec3* extent) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(emitter.value);
  if (!im.emitterSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (kind > SND_EMITTER_SHAPE_BOX || (kind != SND_EMITTER_SHAPE_POINT && !extent)) return SND_ERR_INVALID_ARGUMENT;
  const Vec3 e = extent ? *extent : Vec3{};
  if (!std::isfinite(e.x) || !std::isfinite(e.y) || !std::isfinite(e.z) || e.x < 0 || e.y < 0 || e.z < 0)
    return SND_ERR_INVALID_ARGUMENT;
  cmd::SetParam c{};
  c.scope = static_cast<std::uint8_t>(ParamScope::Emitter);
  c.target = h;
  c.reserved[0] = cmd::kParamVariantShape;
  c.reserved[1] = static_cast<std::uint8_t>(kind);
  c.param = std::bit_cast<Id>(e.y);
  c.value = e.x;
  c.reserved2 = std::bit_cast<std::uint32_t>(e.z);
  return ResultOf(RecordVariant(im, *pr, c));
}

snd_result System::SetReverbZone(snd_emitter_handle emitter, Id bus, float amount, float fadeDistance) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  const HandleRef h = Ref(emitter.value);
  if (!im.emitterSlots.IsCurrent(h)) return SND_ERR_INVALID_HANDLE;
  if (!std::isfinite(amount) || amount < 0 || amount > 1 || !std::isfinite(fadeDistance) || fadeDistance < 0)
    return SND_ERR_INVALID_ARGUMENT;
  const unsigned bytes = cmd::CommandTraits<cmd::SetSwitch>::kSize +
                         (bus == SND_ID_NONE ? 0u : cmd::CommandTraits<cmd::SetParam>::kSize);
  if (!ArenaFits(im, *pr, bytes)) {
    im.reserveOverflows.fetch_add(1u, std::memory_order_relaxed);
    return SND_ERR_COMMAND_BUFFER_FULL;
  }
  cmd::SetSwitch sw{};
  sw.scope = static_cast<std::uint8_t>(ParamScope::Emitter);
  sw.target = h;
  sw.reserved[0] = cmd::kSwitchVariantZone;
  sw.value = bus;
  if (RecordVariant(im, *pr, sw) != Rec::Ok) return SND_ERR_COMMAND_BUFFER_FULL;
  if (bus == SND_ID_NONE) return SND_OK;
  cmd::SetParam c{};
  c.scope = sw.scope;
  c.target = h;
  c.reserved[0] = cmd::kParamVariantZone;
  c.value = amount;
  c.reserved2 = std::bit_cast<std::uint32_t>(fadeDistance);
  return ResultOf(RecordVariant(im, *pr, c));
}

// ---------------------------------------------------------------------------
// WP-07: output profiles (D-228 / D-229). ApplySnapshot variants 2..4, must-deliver, never
// coalesced (the fallback keeps no variant): refused like the other variant commands.
// ---------------------------------------------------------------------------
snd_result System::SetOutputDevice(const profile::DeviceInput& device) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (device.kind >= profile::kMaskBits || device.transport >= profile::kMaskBits ||
      device.layout > SND_SPEAKER_LAYOUT_OTHER) {
    return SND_ERR_INVALID_ARGUMENT;
  }
  const std::uint32_t channels = device.channels > 0xFFu ? 0xFFu : device.channels;
  const cmd::ApplySnapshot c{device.kind, 0.0f, 0.0f, cmd::OutputDeviceReserved(device.transport, device.layout, channels)};
  return ResultOf(RecordVariant(im, *pr, c));
}
snd_result System::SetOutputProfileMode(std::uint32_t mode) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (mode > SND_OUTPUT_PROFILE_OFF) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(RecordVariant(im, *pr, cmd::ApplySnapshot{0u, 0.0f, 0.0f, cmd::OutputModeReserved(mode, 0u, 0u)}));
}
snd_result System::SelectOutputProfile(std::uint32_t kind, Id profileId) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (kind >= profile::kMaskBits) return SND_ERR_INVALID_ARGUMENT;
  const std::uint32_t flags =
      cmd::kOutputModeFlagSelect | (kind == 0u && profileId == 0u ? cmd::kOutputModeFlagFreeze : 0u);
  const cmd::ApplySnapshot c{profileId, 0.0f, 0.0f, cmd::OutputModeReserved(SND_OUTPUT_PROFILE_MANUAL, kind, flags)};
  return ResultOf(RecordVariant(im, *pr, c));
}
snd_result System::SetOutputLatencyOffset(double seconds) noexcept {
  SND_PRODUCER_OR(SND_ERR_THREAD_NOT_REGISTERED)
  if (!std::isfinite(seconds) || seconds < -1.0 || seconds > 1.0) return SND_ERR_INVALID_ARGUMENT;
  return ResultOf(RecordVariant(im, *pr, cmd::LatencyOffsetCommand(seconds)));
}

System::VoiceFxStats System::GetVoiceFxStats() const noexcept {
  const Impl& im = *impl_;
  VoiceFxStats s;
  s.acquired = im.vfx.acquired;
  s.dry = im.vfx.dry;
  s.dryTooLarge = im.vfx.dryTooLarge;
  s.slots = im.vfx.slotCount;
  for (std::uint32_t i = 0; i < im.vfx.slotCount; ++i) s.slotsInUse += im.vfx.slots[i].used != 0u ? 1u : 0u;
  return s;
}

void System::SetLodLevelForTesting(std::uint32_t level) noexcept { impl_->rd.lod = level > 3u ? 3u : level; }

#undef SND_PRODUCER_OR

}  // namespace snd::core
