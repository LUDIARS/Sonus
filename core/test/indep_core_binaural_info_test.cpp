// Independent test of snd_get_binaural_info / System::GetBinauralInfo read from other threads (finding F-2 of the
// device-adaptive audio work: the fields of one query must come from one block). Written from the declarations and
// comments only (types.h snd_binaural_info, core.hpp System::BinauralInfo "any thread; one block's values"), not
// from the implementation.
//
// What one block's values satisfy (types.h): voices_full (weight 1) <= voices_binaural (weight > 0);
// voices_binaural <= capacity + max(1, capacity / 2) (= kernelCap, F18); voice_limit <= capacity; mode_weight in
// [0, 1]; capacity, render_channels, path and quality are fixed at create. The writer additionally records the
// quiescent tuple of every block (read on the audio thread between two blocks, when nothing writes); a reader's
// tuple must be one of them (or the one before the first block). Readers that mix two blocks break either a
// relation or the tuple match.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <thread>
#include <vector>

#include "harness.hpp"

using namespace coretest;
using snd::HashId;
using Info = snd::core::System::BinauralInfo;

namespace {

constexpr snd_vec3 kFwd{0, 0, 1};
constexpr snd_vec3 kUp{0, 1, 0};
constexpr std::uint32_t kKeep = 0xFFFFFFFFu;

// Deterministic noise (LCG, no libm).
std::vector<float> Noise(std::size_t frames, std::uint32_t seed, float amp) {
  std::vector<float> d(frames, 0.0f);
  std::uint32_t s = seed;
  for (std::size_t f = 0; f < frames; ++f) {
    s = s * 1664525u + 1013904223u;
    d[f] = amp * (static_cast<float>(s >> 8) / 8388608.0f - 1.0f);
  }
  return d;
}

snd_config Cfg(std::uint32_t binauralVoices) {
  snd_config c = SmallConfig();
  c.tuning.lod_down_blocks = 0;
  c.max_binaural_voices = binauralVoices;
  c.output_profile_mode = SND_OUTPUT_PROFILE_OFF;
  c.output_channels = 2;
  c.max_real_voices = 64;
  c.fade_reserve_voices = 8;
  c.max_virtual_voices = 128;
  c.max_playbacks = 128;
  c.max_emitters = 96;
  c.max_voice_channels = 8;
  c.memory.frame_arena_bytes = 1u << 20;
  return c;
}

TestBank NoiseBank() {
  TestBank b;
  b.buses.push_back(TBus{HashId("Sfx"), 1u, 0, 0, 0.0f, {}, {}});
  b.buses.push_back(TBus{HashId("Master"), kNone, 0, bf::kBusMaster, 0.0f, {}, {}});
  b.assets.push_back(TAsset{HashId("noise"), 1, 48000, Noise(48000, 7u, 0.05f), 0, 48000});
  b.assets.push_back(TAsset{HashId("short"), 1, 48000, Noise(3000, 19u, 0.05f), 0, 0});
  TEvent n = SimpleEvent("n3d", 0);
  n.flags = bf::kEvent3D;
  n.tracks[0].clips[0].loopCount = 0;
  b.events.push_back(n);
  TEvent s = SimpleEvent("short", 1);
  s.flags = bf::kEvent3D;
  s.tracks[0].clips[0].loopCount = 1;
  b.events.push_back(s);
  return b;
}

// The fields of one block (the ones written per block).
struct Tuple {
  std::uint32_t requested, weightBits, voiceLimit, voicesBinaural, voicesFull;
  bool operator<(const Tuple& o) const {
    if (requested != o.requested) return requested < o.requested;
    if (weightBits != o.weightBits) return weightBits < o.weightBits;
    if (voiceLimit != o.voiceLimit) return voiceLimit < o.voiceLimit;
    if (voicesBinaural != o.voicesBinaural) return voicesBinaural < o.voicesBinaural;
    return voicesFull < o.voicesFull;
  }
  bool operator==(const Tuple& o) const { return !(*this < o) && !(o < *this); }
};
Tuple Of(const Info& i) {
  std::uint32_t w;
  std::memcpy(&w, &i.modeWeight, sizeof w);
  return Tuple{i.requested, w, i.voiceLimit, i.voicesBinaural, i.voicesFull};
}

}  // namespace

// F-2: several readers query the binaural info while the voices enter and leave binaural rendering every block (the
// nearest set rotates, voices start and stop, the LOD scales the limit, the mode fades in and out). The writer moves
// on only after each reader has completed a read that started after the previous block was published (bounded,
// named failure), so the reads are spread over every block.
//
// That alone does not make a read overlap a write (the write of the values is a few stores inside a whole block): in an
// optimised build a run could pass without one. So the readers read in bursts and count the hits: two neighbouring
// reads of one burst with different tuples, i.e. a write that came between the start of the one and the end of the
// other. A hit is not yet a read that overlapped the write; the test cannot see those. Each read is constructed in its
// place in the burst: a copy of the returned value between two reads made a torn read of a product without the retry
// many times rarer in an optimised build (measured, reports/FINAL-tester.md, T10). After its blocks the writer goes on
// until every reader has kMinHits (bounded in time, named failure) and the scene has lasted minTime: only a few of the
// hits catch the write half done (its stores go to one cache line), so a machine that is quick with the blocks writes
// more of them, and a slow one is not held to a larger number.
namespace {

struct Scene {
  const char* what;
  std::uint32_t blocks, voices;
  bool limitEveryBlock;  // the voice limit changes every block (members promoted / demoted all the time)
  std::uint32_t blockSize;  // 0: the default
  std::chrono::milliseconds minTime;
};

void RunReaders(const Scene& sc) {
  constexpr std::uint32_t kReaders = 3;
  const std::uint32_t kBlocks = sc.blocks;
  constexpr std::size_t kKeptPerReader = 1u << 20;  // distinct consecutive reads kept for the tuple match
  constexpr std::uint64_t kMaxYieldsPerBlock = 20000000;
  constexpr std::uint32_t kBurst = 64;     // reads in a row, checked afterwards
  constexpr std::uint64_t kMinHits = 100;  // writes that fell on neighbouring reads, per reader
  constexpr std::chrono::seconds kMaxExtra{120};  // for the blocks after kBlocks
  snd_config cfg = Cfg(16);
  if (sc.blockSize != 0u) cfg.block_size = sc.blockSize;
  Harness h(cfg);
  SND_REQUIRE_EQ(h.created, SND_OK);
  const snd_bank_handle bank = h.Load("noise", NoiseBank().Build(HashId("Noise")));
  SND_REQUIRE_EQ(h.sys->GetBankState(bank), SND_BANK_STATE_LOADED);
  const snd_listener_desc l{{0, 0, 0}, kFwd, kUp, {}, 1.0f, 1};
  SND_CHECK_EQ(h.sys->SetListener(0, &l), SND_OK);
  const Info fixed = h.sys->GetBinauralInfo();
  SND_REQUIRE_EQ(fixed.capacity, 16u);
  SND_REQUIRE_EQ(fixed.path, static_cast<std::uint32_t>(SND_BINAURAL_PATH_VOICE));
  const std::uint32_t cap = fixed.kernelCap;
  SND_CHECK(cap <= fixed.capacity + std::max(1u, fixed.capacity / 2u));

  std::vector<snd_emitter_handle> em;
  const std::uint32_t nv = sc.voices;
  for (std::uint32_t i = 0; i < nv; ++i) {
    em.push_back(h.sys->CreateEmitter());
    const snd_vec3 p{0, 0, 1.0f + float(i)}, v{};
    SND_CHECK_EQ(h.sys->SetTransform(em[i], &p, &kFwd, &v), SND_OK);
    SND_CHECK(h.sys->Play(HashId("n3d"), em[i], nullptr).value != 0u);
  }
  std::vector<snd_emitter_handle> extra;
  for (std::uint32_t i = 0; i < 6; ++i) {
    extra.push_back(h.sys->CreateEmitter());
    const snd_vec3 p{0.2f, 0, 0.5f}, v{};
    SND_CHECK_EQ(h.sys->SetTransform(extra[i], &p, &kFwd, &v), SND_OK);
  }
  h.sys->SetSpatialModeForTesting(true, kKeep, 0.0f);
  h.Step();

  std::vector<Tuple> blocks;  // quiescent tuple before the first threaded block and after every block
  blocks.reserve(kBlocks + 1u);
  blocks.push_back(Of(h.sys->GetBinauralInfo()));

  std::atomic<bool> stop{false};
  std::atomic<std::uint64_t> published{0};
  std::atomic<std::uint64_t> seen[kReaders];
  std::atomic<std::uint64_t> reads[kReaders];
  std::atomic<std::uint64_t> hits[kReaders];
  std::atomic<std::uint32_t> badRelation{0}, badFixed{0};
  std::vector<std::vector<Tuple>> kept(kReaders);
  for (std::uint32_t k = 0; k < kReaders; ++k) {
    seen[k].store(0);
    reads[k].store(0);
    hits[k].store(0);
    kept[k].reserve(kKeptPerReader);
  }
  auto reader = [&](std::uint32_t id) {
    std::vector<Tuple>& mine = kept[id];
    std::vector<Info> burst(kBurst);
    while (!stop.load(std::memory_order_acquire)) {
      const std::uint64_t at = published.load(std::memory_order_acquire);
      for (std::uint32_t n = 0; n < kBurst; ++n) {
        ::new (static_cast<void*>(&burst[n])) Info(h.sys->GetBinauralInfo());  // in place: no copy, see above
      }
      std::uint64_t hit = 0;
      for (std::uint32_t n = 0; n < kBurst; ++n) {
        const Info& i = burst[n];
        const bool relations = i.voicesFull <= i.voicesBinaural && i.voicesBinaural <= cap &&
                               i.voiceLimit <= i.capacity && i.modeWeight >= 0.0f && i.modeWeight <= 1.0f;
        if (!relations) badRelation.fetch_add(1, std::memory_order_relaxed);
        if (i.capacity != fixed.capacity || i.renderChannels != fixed.renderChannels || i.path != fixed.path ||
            i.quality != fixed.quality || i.kernelCap != fixed.kernelCap) {
          badFixed.fetch_add(1, std::memory_order_relaxed);
        }
        const Tuple t = Of(i);
        if (n != 0u && !(Of(burst[n - 1u]) == t)) ++hit;
        if (mine.size() < kKeptPerReader && (mine.empty() || !(mine.back() == t))) mine.push_back(t);  // each change
      }
      reads[id].fetch_add(kBurst, std::memory_order_relaxed);
      hits[id].fetch_add(hit, std::memory_order_relaxed);
      seen[id].store(at, std::memory_order_release);
    }
  };
  std::thread th[kReaders] = {std::thread(reader, 0u), std::thread(reader, 1u), std::thread(reader, 2u)};

  std::vector<snd_playback_handle> transient;
  std::uint32_t stuck = 0, writerRelation = 0;
  const auto allHit = [&] {
    for (const std::atomic<std::uint64_t>& n : hits) {
      if (n.load(std::memory_order_relaxed) < kMinHits) return false;
    }
    return true;
  };
  const std::chrono::steady_clock::time_point minEnd = std::chrono::steady_clock::now() + sc.minTime;
  std::chrono::steady_clock::time_point extraEnd{};
  for (std::uint32_t b = 0; stuck == 0u; ++b) {
    if (b >= kBlocks) {
      const auto t = std::chrono::steady_clock::now();
      if (b == kBlocks) extraEnd = std::max(t, minEnd) + kMaxExtra;
      if ((allHit() && t >= minEnd) || t >= extraEnd) break;
    }
    // A different nearest set every block.
    const std::uint32_t base = (b * 11u) % nv;
    for (std::uint32_t i = 0; i < nv; ++i) {
      const std::uint32_t rank = (i + nv - base) % nv;
      const snd_vec3 p{0.3f * float(rank % 3u), 0, 1.0f + float(rank)}, v{};
      SND_CHECK_EQ(h.sys->SetTransform(em[i], &p, &kFwd, &v), SND_OK);
    }
    // Voices start and stop next to the listener.
    if (!transient.empty() && (b % 2u) == 0u) {
      h.sys->Stop(transient.front(), 0.0f, nullptr);
      transient.erase(transient.begin());
    }
    const snd_playback_handle p = h.sys->Play(HashId((b % 3u) == 0u ? "short" : "n3d"), extra[b % 6u], nullptr);
    if (p.value != 0u) transient.push_back(p);
    if (transient.size() > 5u) {
      h.sys->Stop(transient.front(), 0.0f, nullptr);
      transient.erase(transient.begin());
    }
    if ((b % 29u) == 0u) h.sys->SetLodLevelForTesting((b / 29u) % 4u);
    if ((b % 40u) == 39u) {
      h.sys->SetSpatialModeForTesting((b / 40u) % 2u == 1u, kKeep, 0.02f);  // the mode fades out / in
    } else if (sc.limitEveryBlock) {
      h.sys->SetSpatialModeForTesting(true, (b % 2u) == 0u ? 2u : 10u, 0.0f);
    } else if ((b % 6u) == 3u) {
      const std::uint32_t limits[] = {4u, 16u, 9u, 1u, 12u};
      h.sys->SetSpatialModeForTesting(true, limits[(b / 6u) % 5u], 0.0f);  // members are promoted / demoted
    }
    h.Step();
    const Info q = h.sys->GetBinauralInfo();  // quiescent: this thread is the audio thread
    if (!(q.voicesFull <= q.voicesBinaural && q.voicesBinaural <= cap && q.voiceLimit <= q.capacity)) ++writerRelation;
    blocks.push_back(Of(q));
    const std::uint64_t now = published.fetch_add(1, std::memory_order_acq_rel) + 1u;
    for (std::uint32_t k = 0; k < kReaders; ++k) {
      std::uint64_t y = 0;
      while (seen[k].load(std::memory_order_acquire) < now && y < kMaxYieldsPerBlock) {
        std::this_thread::yield();
        ++y;
      }
      if (seen[k].load(std::memory_order_acquire) < now) {
        SND_CHECK_MSG(false, "%s: reader %u completed no read after block %u within %llu yields", sc.what, k, b,
                      static_cast<unsigned long long>(kMaxYieldsPerBlock));
        ++stuck;
      }
    }
  }
  stop.store(true, std::memory_order_release);
  for (std::thread& t : th) t.join();
  SND_CHECK_EQ(stuck, 0u);
  SND_CHECK_EQ(writerRelation, 0u);
  SND_CHECK_EQ(badFixed.load(), 0u);
  if (badRelation.load() != 0u) {
    SND_CHECK_MSG(false, "%s: %u reads broke a relation of one block's values", sc.what, badRelation.load());
  }
  // Every kept read is one block's tuple.
  std::vector<Tuple> sorted = blocks;
  std::sort(sorted.begin(), sorted.end());
  std::uint64_t total = 0, keptTotal = 0, foreign = 0;
  for (std::uint32_t k = 0; k < kReaders; ++k) {
    SND_CHECK_MSG(reads[k].load() >= kBlocks, "%s: reader %u made %llu reads over %u blocks", sc.what, k,
                  static_cast<unsigned long long>(reads[k].load()), kBlocks);
    SND_CHECK_MSG(hits[k].load() >= kMinHits, "%s: only %llu writes fell on neighbouring reads of reader %u", sc.what,
                  static_cast<unsigned long long>(hits[k].load()), k);
    total += reads[k].load();
    keptTotal += kept[k].size();
    for (const Tuple& t : kept[k]) foreign += std::binary_search(sorted.begin(), sorted.end(), t) ? 0u : 1u;
  }
  if (foreign != 0u) {
    SND_CHECK_MSG(false, "%s: %llu reads mixed two blocks (no block has their tuple)", sc.what,
                  static_cast<unsigned long long>(foreign));
  }
  // The scene really moved voices in and out of binaural rendering.
  std::uint32_t changes = 0, fullBelowBinaural = 0;
  for (std::size_t i = 1; i < blocks.size(); ++i) {
    changes += blocks[i] == blocks[i - 1] ? 0u : 1u;
    fullBelowBinaural += blocks[i].voicesFull < blocks[i].voicesBinaural ? 1u : 0u;
  }
  SND_CHECK(changes >= kBlocks / 4u);
  SND_CHECK(fullBelowBinaural >= kBlocks / 4u);
  snd::test::Note("%s: %llu reads by %u readers over %zu blocks (%llu kept and matched; %llu / %llu / %llu writes on "
                  "neighbouring reads); %u blocks changed the tuple, %u had voices in a ramp",
                  sc.what, static_cast<unsigned long long>(total), kReaders, blocks.size() - 1u,
                  static_cast<unsigned long long>(keptTotal), static_cast<unsigned long long>(hits[0].load()),
                  static_cast<unsigned long long>(hits[1].load()), static_cast<unsigned long long>(hits[2].load()),
                  changes, fullBelowBinaural);
}

}  // namespace

// The churn scene: 48 voices whose nearest set rotates every block, voices starting and stopping next to the
// listener, the LOD scaling the limit, the limit changing every 6 blocks and the mode fading out and in.
SND_TEST(IndepBinauralInfo, ReadersSeeOneBlocksValues) {
  RunReaders(Scene{"churn", 240, 48, false, 0, std::chrono::milliseconds{2000}});
}

// A light scene with many blocks (the writer publishes as often as it can) whose tuple changes in every block: the
// limit alternates between 2 and 10 every block, so members are promoted and demoted all the time.
SND_TEST(IndepBinauralInfo, ReadersSeeOneBlocksValuesWithAFastWriter) {
  RunReaders(Scene{"fast writer", 4000, 12, true, 64, std::chrono::milliseconds{10000}});
}
