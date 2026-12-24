# WP-06 — core: binaural hosting (per-voice stage, thinning, output virtualiser, cost measurement)

Read `FINAL.md` first (F7-F11, §2 seams S8-S10, §3 checklist). Entry: WP-01 (config fields `max_binaural_voices`,
`binaural_quality`; `SND_BINAURAL_PATH_*`) and WP-04 (`snd/dsp/binaural.hpp`, `dsp::SpeakerAzimuth`). Core only: no file under
`api/`, `contract/`, `dsp/`. Line numbers were read at 979a121: re-check.

## Goal

What "spatial mode = binaural" does inside core (spec 3.4): (1) per-voice binaural for stereo renders, replacing part of the
direct-path pan; (2) an output virtualiser that folds a 4 / 6 / 8-channel bed to L/R; (3) deterministic thinning (nearest N voices
binaural, the rest panned) with hysteresis, crossfades and LOD scaling; (4) the internal control surface that the profile selection
(WP-07) calls; (5) the Release-enforced CPU measurement. With binaural off the render must be **bit-identical** to today.

The mode is not a recorded command of its own (F7): WP-07's selection, which is driven by recorded commands, calls
`BinauralRequest`. In this package tests drive it through `System::SetSpatialModeForTesting`.

## Owned files

New: `core/src/binaural_host.hpp`, `core/src/binaural_host.cpp`, `core/src/output_chain.cpp` (**handed over to WP-07**),
`core/test/core_binaural_test.cpp`, `core/test/core_binaural_load_test.cpp`, and — created in step 0, before any core source is
edited — `core/test/core_render_baseline_test.cpp` with `core/test/golden/baseline_{stereo3d,surround6,snapshot}.sndg`.
Modified: `core/include/snd/core/core.hpp`, `core/src/core_impl.hpp`, `core/src/sys_3d.cpp`, `core/src/sys_dsp.cpp` (`ListenerMix`
only), `core/src/sys_render.cpp` (five small hooks), `core/src/bus_graph.cpp` (one line), `core/src/create.cpp` (one call),
`core/CMakeLists.txt`, `core/test/CMakeLists.txt`, `praesidium.json` (your units).
(`core.hpp`, `core_impl.hpp`, `create.cpp` and the two CMake files are edited again by WP-07, after you.)
Must NOT touch: `core/src/sys_apply.cpp`, `recorder.cpp`, `update.cpp`, `bank_registry.cpp`, `live_link.cpp`, anything outside `core/`.
Define the new `System::` members in `binaural_host.cpp`. (`core/test/indep_core_binaural_test.cpp` is the independent tester's.)

## Design

### 1. Direction reaches the voice (no schema change)

`Sample()` already computes the listener-local unit vector `local = {dot(dir,right), dot(dir,up), dot(dir,fwd)}` (x right, y up,
z forward; core/src/sys_3d.cpp:79-83) and stores it in `Spatial_direction` (declared reads: EvaluateDspParams and Render), but
voices only receive `atan2(x, z)`.
- `struct SpatialSample` (core_impl.hpp:352-354) gains `Vec3 direction;`; `Sample()` (sys_3d.cpp:60-89) returns `local` in it;
  `SampleFrozenEmitter` (sys_3d.cpp:92-101) therefore delivers it too.
- `struct ListenerContribution` (core_impl.hpp:631-638) gains `Vec3 direction; float distance;`. `ListenerMix` (sys_dsp.cpp, live
  rows near :122-123 and both aggregate initialisers near :128 / :134) fills them from `SND_R(Spatial_direction)` and the sample.
- Binaural uses the **dominant seat** (`VoiceSpatialMix::dominant`, sys_dsp.cpp:153). Other seats keep their pan share. One pair of
  headphones has one head: split-screen voices are heard from the dominant seat (documented limit).

### 2. State (`struct BinauralPriv`, in core_impl.hpp next to `RenderPriv`; `Impl::bin`)

| State | Written by | Read by |
| --- | --- | --- |
| `capacity`, `quality`, `path`, `design` (`dsp::BinauralDesign`), `stateBytes`, `swapFrames`, `kernelCap` | create | all |
| `modeTarget` (0/1), `modeWeight` G, `modeStep`, `limit`, `pinned` | `BinauralRequest` / test setter (audio thread or no audio thread); advanced in Render serial | Render serial |
| `swap[realTotal]` float, `member[realTotal]` u8, `gainPrev[realTotal]` float, `forceReset[realTotal]` u8, `lastAssign[realTotal]` u32 (the `assignSeq` this state belongs to; init 0xFFFFFFFF), `selectActive` | Render serial only | Render serial |
| `voiceStates` (realTotal × stateBytes) | the chunk that owns the item (D-43, like `rd.paths`) | same chunk |
| `virtStates`, `virtParams[kMaxChannels]`, `virtActive` | audio thread in the output stage | same |
| info atomics (capacity, path, requested, modeWeight bits, voiceLimit, voicesBinaural, voicesFull, quality, kernelPeak) | Render serial, end of block (relaxed) | any thread |

`InitBinaural(Impl&) -> snd_result` (binaural_host.cpp; called from create.cpp next to `InitVoiceFx`, create.cpp:135-169; same
bookkeeping: `im.allocations[im.allocationCount++]`, cap 4096; the helper `Arr<T>` is file-local to create.cpp:32, so replicate the
six-line pattern or allocate through `im.alloc->Allocate(bytes, 64, MemTag::DspPool)` directly):
- `config.max_binaural_voices > 65535` or `config.binaural_quality > SND_BINAURAL_QUALITY_PINNA` -> `SND_ERR_INVALID_ARGUMENT`.
- `capacity = min(max_binaural_voices, realTotal)` (`realTotal = max_real + fade_reserve`, create.cpp:85).
- `capacity > 0 && cfg.outChannels == 2`: `path = VOICE`; `voiceStates` = realTotal × `dsp::BinauralStateBytes(cfg.sampleRate)`
  (`MemTag::DspPool`, 64-aligned) + the five serial arrays (`MemTag::Tables`). Sized per real slot, not per binaural voice: a
  demoted voice needs its state until its fade ends, and no slot allocator runs on the audio thread. About 85 KiB at 48 kHz with
  136 real slots. `kernelCap = min(realTotal, capacity + max(1, capacity / 2))` (F18: the most kernels one block may run; 0 for
  the other paths, whose kernel count is fixed).
- `capacity > 0 && cfg.outChannels ∈ {4, 6, 8}`: `path = VIRTUALISER`; `virtStates` = one kernel state per positioned channel
  (at most 7); `virtParams` computed once from `dsp::SpeakerAzimuth` (direction `{sin az, 0, cos az}`, distance 2 m).
- otherwise `path = NONE`, nothing allocated. Allocation failure -> `SND_ERR_OUT_OF_BUDGET`.
- `limit = capacity`; `swapFrames = max(cfg.shortFadeFrames, round(0.020 · rate))`; `BinauralDesignInit(&design, rate, quality)`.

### 3. Control surface (seam S8, `binaural_host.hpp`)

```cpp
std::uint32_t BinauralPathOf(const Impl& im) noexcept;                               // SND_BINAURAL_PATH_*
// Audio thread (ApplyCommands) or a thread that owns the system while no audio thread runs. Sets the crossfade target of the
// global mode weight: on && path != NONE -> 1, else 0; modeStep = 1 / max(cfg.shortFadeFrames, fadeFrames). Idempotent.
// Ignored while bin.pinned (set by the test setter).
void BinauralRequest(Impl& im, bool on, std::uint32_t fadeFrames) noexcept;
```
`core.hpp` (near `SetLodLevelForTesting`, core.hpp:404-407):
```cpp
struct BinauralInfo { std::uint32_t capacity, renderChannels, path, requested; float modeWeight;
                      std::uint32_t voiceLimit, voicesBinaural, voicesFull, quality;
                      std::uint32_t kernelCap, kernelPeak; };   // cap of voicesBinaural; its maximum since create (not public)
BinauralInfo GetBinauralInfo() const noexcept;                          // any thread (atomics; fields may be one block apart)
// Tests only (no audio thread inside RenderBlock): pins the mode against profile selection. voiceLimit 0xFFFFFFFF keeps the
// limit, else it is clamped to the capacity. fadeSeconds clamped to [0, 10]; non-finite = 0.
void SetSpatialModeForTesting(bool binaural, std::uint32_t voiceLimit, float fadeSeconds) noexcept;
float BinauralWeightForTesting(snd_playback_handle playback) const noexcept;   // thinning weight t_v of the playback's first real voice, 0 if none
```
The global weight `G` moves linearly by `frames · modeStep` per block toward `modeTarget` (advanced once per block in
`BinauralSelect`; the block uses `G0`, `G1`).

### 4. Thinning — `BinauralSelect(im, set)`: Render serial part, between `VfxReleaseStale(im)` (sys_render.cpp:690) and the item loop (:693)

Runs only when `path == VOICE`. Scratch from `im.frameArena` (pattern sys_renderlist.cpp:31).
0. **Idle.** `modeTarget == 0 && G0 == 0` (pan mode, the mode weight is back at 0): if `selectActive`, zero `swap`, `member`
   and `gainPrev` of every real slot, publish zeros, clear `selectActive`; return. Nothing is audible (`W_v = G·t_v = 0`), pan
   mode costs one branch per block, and re-enabling starts from a clean state. Otherwise set `selectActive` and continue.
1. **New assignments.** For each item's real slot r: `seq = SND_R(RealVoice_assign)[r].assignSeq`; if `lastAssign[r] != seq`
   (the binaural-owned array — `rd.lastAssign` is only updated later, in the item loop at sys_render.cpp:706-707): store it,
   `swap[r] = 0`, `member[r] = 0`, `gainPrev[r] = 0`, mark r *fresh* (scratch). A voice that takes over a slot inherits neither
   the weight nor the hysteresis bonus of the voice before it.
2. Eligible item: 3D (`mix.count > 0`, dominant seat `blend > 0`), routed bus has 2 channels, voice not held, **and the
   dominant-seat distance is finite** (`std::isfinite`). The API accepts any vector for a position (command_check.cpp:131-137),
   so a NaN / Inf position reaches `Sample()` (sys_3d.cpp:78); a NaN key would break the strict weak ordering below, which is
   undefined behaviour in `std::nth_element`. Key = distance × (`member[r]` ? 0.85 : 1.0) (15 % hysteresis bonus for members).
3. Effective limit `N = min(limit, capacity)` scaled by `rd.lod`: 0 -> N, 1 -> N·3/4, 2 -> N/2, >= 3 -> N/4 (integer floor).
4. Total order `(key, realSlot)`: `std::nth_element` for the first N, then `std::sort` of those N (deterministic promotion
   order, as sys_voices.cpp:131-133). They are the *wanted* set; the total order makes it unique for a given command stream
   (with LOD disabled, as everything else).
5. **Kernel cap (F18).** `active` = real slots with `swap[r] > 0`. A member that is no longer wanted: `member = 0` (it fades and
   stays in `active` until its weight is 0). Wanted slots that are not members, nearest first: promote (`member = 1`; `++active`
   if its `swap` was 0) only while `active < Nmax`, `Nmax = min(kernelCap, N + max(1, N / 2))`; the rest stay panned and are
   tried again next block — the rule the fade reserve applies to demotions (sys_voices.cpp:141). So `active <= kernelCap` in
   every block (N = 16: 24), however fast the nearest set rotates.
6. Per real slot: `target = member ? 1 : 0`; `swap[r]` moves linearly toward it by `frames / swapFrames` per block; the block's
   `t_v0` = old value, `t_v1` = new value. Two cases **jump** to the target (`t_v0 = t_v1 = target`): a *fresh* slot (a new voice
   has no earlier image to cross-fade from: inside the cap it is binaural from its first block, without sliding from pan and
   shifting the onset), and every slot while `G0 == 0` (first block after enabling: inaudible, so the mode crossfade is G alone).
   Not eligible -> `member = 0` (a voice that becomes ineligible while its weight is > 0 still fades out; exception: a bus /
   channel change re-initialises the whole voice anyway, `kItemInitPan`, sys_render.cpp:706-710).
7. Publish `voiceLimit`, `voicesBinaural` (slots with `t_v0 > 0` or `t_v1 > 0` = the kernels this block may run), `voicesFull`
   (weight == 1), `modeWeight`, `requested = modeTarget`; `kernelPeak = max(kernelPeak, voicesBinaural)`.

### 5. Per-voice hosting (stereo render)

Per item, in the serial part after the pan matrix is known (after sys_render.cpp:777) — `BinauralPrepareItem(im, it, in, mix, vs)`:
```
W_v0 = G0·t_v0, W_v1 = G1·t_v1                       (global mode × thinning)
s_d, b_d, w_d = dominant seat spread, blend, weight
g_b  = W_v · w_d · b_d · (1 − s_d)                     (at block start and end)
P3_d = dsp::ComputePanMatrix(vs.channels, Stereo, azimuth_d, s_d)      (the dominant seat's 3D matrix)
in.pan = M_pan − g_b1 · P3_d                           (element-wise >= 0 because g_b <= w_d·b_d)
direct output = ApplyPanMatrix(x, ramp to in.pan) + g_b(t) · Binaural(x)
```
- `g_b == 0` at both ends: `in.pan` is the untouched `M_pan`, `in.binaural = 0`, the kernel is not called — today's code path and
  bits. At `W_v = 1`, one seat: 2D share `(1−b)·P2` + diffuse share `b·s·P3` stay panned, the point share `b·(1−s)` is binaural, so
  the authored blend and spread curves keep their meaning.
- Promotion, demotion and the global switch are all ramps of `g_b`: the matrix and the binaural gain ramp complementarily inside
  one block. That is the pan <-> binaural crossfade; there is no second render path. `RealVoice.panMatrix` keeps its meaning
  ("unscaled matrix applied at the end of the block", written at sys_render.cpp:291), so the existing ramp from the previous
  matrix (sys_render.cpp:277-285) keeps working.
- New `ItemInput` fields (core_impl.hpp:681-721; zero after `in = ItemInput{}`, sys_render.cpp:703):
  ```cpp
  std::uint32_t binaural;              // 1 = run the kernel this block
  std::uint32_t binauralReset;         // 1 = reset the kernel state first
  float binauralGain0, binauralGain1;  // g_b × gain × directGain at the block start / end
  float binauralWeights[kMaxChannels]; // mono-sum weights per source channel
  dsp::BinauralParams binauralTarget;  // block-end target for the dominant seat's direction / distance
  ```
  Gains: start `in.gain0 · history.directGain · g_b0` — the serial part cannot read chunk-owned `history`; pass `g_b0`, `g_b1` and let
  the chunk multiply exactly as it scales the matrix (sys_render.cpp:279-280). Weights: `1/sqrt(positioned channels)` per channel,
  0 for the LFE of a 6 / 8-channel source (index 3), matching `ComputePanMatrix`'s row scaling and LFE rule
  (dsp/include/snd/dsp/pan.hpp:55-60).
- Chunk side, in `PostProcessItem` right after the direct `ApplyPanMatrix` (sys_render.cpp:285) —
  `BinauralPostProcess(im, in, r, voiceOut, outPtr, frames, history.directGain…)`: if `in.binaural`: optional
  `dsp::BinauralReset`, then `dsp::BinauralProcess(state_r, design, voiceOut, in.binauralWeights, in.channels, outPtr, frames,
  in.binauralTarget, gainStart, gainEnd, last)`; add `last[0/1]` to `in.tail[0/1]` (sys_render.cpp:286-290) so the late-chunk fade
  (D-15) fades what was heard. The obstruction gain and the direct low-pass run before the pan step and therefore apply to both shares.
- Sends are unchanged (aux routes use the seat matrices, sys_render.cpp:811-829): reverb / zone sends stay panned.
- Reset rule (decided in the serial part, executed by the chunk): `binauralReset = 1` when `kItemInitPan` is set, or
  `gainPrev[r] == 0` and this block's `g_b1 > 0`, or the voice was released from a hold this block (`forceReset[r]`, set in the
  hold-release code near sys_render.cpp:676). On reset the params jump to the target; for `kItemInitPan` the gain also jumps
  (`g_b0 = g_b1`), as the existing path does (sys_render.cpp:767); on re-entry the gain starts at 0, so the empty delay line is
  inaudible. `gainPrev[r] = g_b1` afterwards. D-43: the serial part never touches `voiceStates`; a held voice is not in the render
  list, so its state and serial arrays are not advanced while held.

### 6. Output virtualiser and the output chain (seam S9)

`core/src/output_chain.cpp`: `void RunOutputChain(Impl& im) noexcept { BinauralOutputStage(im); }` — called once in `MixBuses`
immediately before `AnalysisMixOutput(im)` (core/src/bus_graph.cpp:226), so every root bus and bus-less voice is already in
`rd.outBuf` and the output meters measure what is heard. WP-07 appends its output stage to this function.

`BinauralOutputStage` (path VIRTUALISER only): each positioned channel `ch` has its own kernel state with static params; input
`rd.outBuf + ch·frames`, output accumulated into two frame-arena rows `vl`, `vr`; the LFE (index 3) is added to both at 0.70710678
(the `includeLfe` gain of `ComputeDownmixMatrix`, pan.hpp:75-77). Mix with the per-sample mode ramp:
`out0 = (1−G)·out0 + G·vl`, `out1 = (1−G)·out1 + G·vr`, `out_k = (1−G)·out_k` for k >= 2. `G == 0` at both ends: return before
touching anything (bit-identical). On the 0 -> >0 edge reset the states first. Never bypassed by LOD (fixed cost, at most 7
kernels; a bypass would change the image without a crossfade). In this path per-voice binaural stays off, so nothing is processed
twice.

### 7. Failure / fallback

| Situation | Behaviour |
| --- | --- |
| capacity 0 or mono render | `path = NONE`; `BinauralRequest(on)` leaves the target at 0; info says so (WP-07 reports `BINAURAL_FALLBACK`) |
| more eligible voices than N | the farthest are panned, with a 20 ms crossfade |
| the nearest set changes faster than voices can fade (kernel cap reached) | promotions wait, panned, until a fading voice has reached 0 |
| NaN / Inf emitter or listener position | the voice is not eligible (panned as today); the ordering never sees a NaN key |
| LOD rises | N shrinks; demotions crossfade; the virtualiser keeps running |
| NaN / Inf input | the kernel resets its recursive state at the end of the call; nothing else is repaired (same as `ApplyPanMatrix`) |
| late chunk (D-43) | the voice is held and faded from `in.tail` (binaural share included); state reset on release |

RT: everything runs inside `SND_RT_SCOPE` (core/src/frame.cpp:40): no allocation, lock, log or IO; scratch from the frame arena.
MSVC `/W4`: explicit casts, no GNU builtins.

## Steps

0. **Before any core source edit, two commits.**
   (a) *Render baseline.* No core test compares audio with a stored reference (the only golden outside dsp is
   tests/integration/golden/e2e_bus_mix.sndg), so "bit-identical to before" could only compare two runs of the new code, which
   a regression of the shared pan path passes. Write `core/test/core_render_baseline_test.cpp` (harness core/test/harness.hpp,
   LOD off, `max_binaural_voices = 0`, `output_profile_mode = OFF`; `snd_add_test … GOLDEN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/golden`)
   with three 32-block scenes checked by `SND_CHECK_GOLDEN`: `baseline_stereo3d` (stereo render: moving 3D mono and stereo
   voices, a send, obstruction, two weighted seats, a voice starting and one stopping mid-way), `baseline_surround6`
   (`output_channels = 6`, 3D voices around the listener), `baseline_snapshot` (2D voices, a game snapshot at weight 0.5 with a
   fade, then released). Capture with `SND_UPDATE_GOLDEN=1` in `[gcc]` while `git diff 979a121 -- core/src core/include` is
   empty, and commit test + CMake line + the three files alone. Tolerance bit-exact (`maxAbs = 0`); run it at once in
   `[clang]`, `[asan]`, `[release]` too: a configuration that differs before any edit gets (by `#if`) the smallest tolerance
   that passes, at most 1e-6, reported — fixed now, never loosened. It must stay green in every later package (WP-07, 09, 10).
   (b) *Praesidium* (FINAL §3, F19). Register the pre-existing `core/src/{sys_3d,sys_dsp,sys_render,bus_graph,create}.cpp` and
   make them pass before the feature edits: a 120 s analyzer timeout on `sys_render.cpp` (1017 lines) means splitting its long
   functions into file-local helpers or a second file — behaviour-preserving, own commit, baseline and suite unchanged.
1. Direction plumbing (1); all existing core tests must stay green and bit-identical (pure addition).
2. `BinauralPriv`, `InitBinaural`, control surface, info. The default config now allocates binaural state in every `System`
   (about 85 KiB at 48 kHz): an existing test that creates a system under a tight allocator budget or asserts allocation totals
   may fail — fix it only by setting `max_binaural_voices = 0` in that test's config and list it in your report; never change the
   default. 3. `BinauralSelect`. 4. `BinauralPrepareItem` / `BinauralPostProcess`.
5. `output_chain.cpp`, virtualiser. 6. Tests. 7. Load test in Release; record the numbers. 8. Praesidium units.

## Implementer tests

`core/test/core_binaural_test.cpp` (harness core/test/harness.hpp; LOD off unless stated; mode through
`SetSpatialModeForTesting`):

| Test | Assertion |
| --- | --- |
| `ModeOffIsBitIdentical` | same scene (3D voices, sends, obstruction, 2 seats) for 200 blocks with `max_binaural_voices = 0` and with 16 in pan mode: bit-identical; also after binaural -> pan, from the first block that starts with G = 0 (the selection state is cleared there). This A/B test complements `core_render_baseline_test`, which compares with the audio captured before the change |
| `SelectionStopsInPanMode` | after binaural -> pan and G = 0: every `BinauralWeightForTesting` is 0 and `voicesBinaural == 0` for the following 100 blocks; re-enable: the nearest N have weight 1 in the first block and only `modeWeight` ramps |
| `KernelCountIsCapped` | 64 voices, limit 16, emitters teleported so that the nearest 16 are a completely different set every block for 300 blocks, the mode toggled every 40 blocks: after every block `voicesBinaural <= 24`; `kernelCap == 24`, `kernelPeak <= 24`; when the churn stops the nearest 16 are full members within `swapFrames` + 4 blocks. Also capacity 1 (cap 2) and capacity = realTotal (cap = realTotal) |
| `NewVoiceStartsAtItsTarget` | a voice started inside the nearest N has weight 1 in its first block; so does one that reuses the real slot of a far, demoted voice (previous weight 0) and one that reuses the slot of a near member (it gets no 15 % bonus: placed just outside the limit it stays at 0); with the cap reached a new voice starts panned and ramps later |
| `NonFinitePositionIsNotSelected` | emitters at NaN, +Inf and -Inf positions, and a listener at NaN: weight 0 for the affected voices, the membership of the others unchanged, no crash under ASan / UBSan |
| `RightEmitterLeadsAndIsLouderRight` | mono noise emitter at (+3, 0, 0): R leads L by about 0.656 ms (cross-correlation); HF ILD > 10 dB |
| `ElevationReachesTheVoice` | emitter at (0, 3, 0): L == R bit-exact and the spectrum differs from (0, 0, 3) (quality PINNA) |
| `FrozenEmitterKeepsDirection` | destroy the emitter of a playing one-shot: binaural continues from the frozen position, no jump |
| `ModeCrossfadeIsLinearAndClickFree` | fade 0.5 s: `GetBinauralInfo().modeWeight` advances by `frames/(0.5·rate)` per block; no output step above the static-reference limit; same in reverse |
| `ThinningKeepsNearestN` | 8 voices at 1..8 m, limit 3: `BinauralWeightForTesting` 1 for the 3 nearest after the swap time, 0 for the rest; `voicesFull == 3` |
| `ThinningTieBreakIsRealSlot` | equal distances: members are the lowest real slots; repeated runs identical |
| `HysteresisPreventsFlapping` | two voices at 4.0 / 4.2 m swapping by 0.1 m every block: membership constant; beyond 15 % the swap happens over 20 ms |
| `PromotionIsClickFree` | a voice already playing that crosses the limit boundary: linear `t_v` ramp of `swapFrames`, no output step |
| `LodLowersTheLimit` | `SetLodLevelForTesting(0..3)`: `voiceLimit` = 16, 12, 8, 4 |
| `OnlyStereoBusAnd3D` | 2D voice, voice on a 1-channel bus: weight 0 and output bit-identical to pan mode |
| `WeightedListenersUseDominantSeat` | two seats: the binaural direction follows the dominant seat; the other seat's pan share stays |
| `SendsStayPanned` | a send bus output is identical in pan and binaural modes |
| `NoCapacityMeansNoBinaural` | capacity 0: `path == NONE`, request ignored, output equals pan |
| `VirtualiserFoldsSurround` | `output_channels = 6`, signal on C only: channels 2..5 are 0 at G = 1 and L == R; signal on SL: L leads R; G = 0 bit-identical to pan; ramp without a step; also 4 and 8 channels |
| `ParallelEqualsSerial` | 2 RT workers vs 0, no late chunks: bit-identical (pattern core_parallel_test.cpp) |
| `LateChunkHoldFadesBinauralTail` | forced late chunk: tail fade from the last binaural frame, reset on release, no NaN |
| `DeterministicAcrossRuns` | the same scene and the same test-setter calls at the same blocks twice: bit-identical output |
| `InvalidConfigIsRefused` | `max_binaural_voices = 65536`, `binaural_quality = 2`: `System::Create` -> `SND_ERR_INVALID_ARGUMENT` |
| `RequestIsIgnoredWhilePinned` | after the test setter, `BinauralRequest(false)` (called through a test-only friend or the next WP's path) does not change the target |

Every core test renders under `SND_RT_SCOPE`; the RT hooks are linked by `snd_add_test`, so any allocation or lock fails the test.

`core/test/core_binaural_load_test.cpp`: structure, guards and registration of `core/test/core_load_test.cpp:84-131` (POSIX
handling, `TIMEOUT 300`); 128 real 3D voices. Three cases, each asserting `cpuAvgUs < 0.30 · blockUs` under NDEBUG without
sanitizers (guard of core_load_test.cpp:123) and noting average, p99 and maximum block time (`Timing` has all three):
- `Real128VoicesWithBinauralWithinBudget` — emitters at rest at 0.5..20 m, limit 16 (steady state: 16 kernels). `Note` the
  totals for limits 16 / 32 / 64 / 128 and for pan, and the incremental µs per binaural voice.
- `ChurnStaysWithinTheKernelCap` — the worst case: every block the emitters are teleported so that the nearest 16 are a new
  set, the mode toggled every 64 blocks. In **every** build type assert after each block `voicesBinaural <= kernelCap` (24),
  the machine-independent bound; the 30 % average under the Release guard.
- `Real128VoicesWithVirtualiserWithinBudget` — `output_channels = 8`, G = 1, quality PINNA: the 7 kernel instances run every
  block and are never bypassed by LOD. (The output stage has its own load case in WP-07.)

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 -R '^(core_|indep_)' --output-on-failure
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread && cmake --build build-tsan && ctest --test-dir build-tsan -R 'core_parallel_test|core_binaural_test' --repeat until-fail:20 --output-on-failure
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-rel && ctest --test-dir build-rel -R 'core_binaural_load_test|core_load_test' -V
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- Whole suite green; no existing golden or expectation changed; `core_render_baseline_test` passes against the goldens of
  step 0(a) in every configuration with the tolerances fixed there; `ModeOffIsBitIdentical` passes.
- The three Release load cases pass and their notes are in the report; the kernel-cap assertion also passes in `[gcc]` and `[asan]`.
- Praesidium `passed`: `core/src/binaural_host.cpp`, `output_chain.cpp`, the three tests, and the five pre-existing core sources
  registered in step 0(b). A file that fails is fixed there (FINAL §3), not listed.

## Report back

Bytes allocated (per rate), the Release numbers (machine, compiler, SIMD path; for each load case average / p99 / max block
time and CPU %; totals with 16 / 32 / 64 / 128 binaural voices, µs per binaural voice; `kernelPeak` of the churn case) for the
D-236 row, the baseline tolerances per configuration, the list of hooks added to `sys_render.cpp` with line numbers, what
Praesidium found in the first-time files and the commits that fixed it, anything not verified (listening quality, other CPUs,
MSVC).

## Attack surface for the independent tester (`core/test/indep_core_binaural_test.cpp`)

- Bit-identity: pan mode vs capacity 0 over long random scenes; workers 0 vs 2.
- Degenerate geometry: emitter at the listener, exactly behind, listener up parallel to forward, dominance switching every block;
  emitter and listener positions NaN / ±Inf / 1e30 (ASan + UBSan): the selection must never sort a NaN key.
- Limit edges: limit > realTotal, limit 0, toggling the mode every block, fade 0 and 10 s.
- Kernel cap: swarms that rotate the nearest set every block, LOD changes during the churn, voices starting and stopping every
  block — `voicesBinaural <= kernelCap` always; slot reuse: steal a near member's slot and check the new voice's first block.
- Rebuild the baseline goldens from the step-0(a) commit (core sources still those of 979a121): they must equal the committed ones.
- Voice life cycle during promotion / demotion: steal, release, pause, devirtualise, sample-accurate stop, loop end; bus removed live.
- 8-channel sources with LFE; stereo sources with spread 0 and 1; obstruction 1.
- Late chunks under load (TSan, `--repeat until-fail:20`); no allocation after create (RT hooks, `SND_RT_ABORT=1`).
- Memory: guard patterns around `voiceStates` / `virtStates`; rates 8..192 kHz; block sizes 1..max; `max_real_voices = 1`.
- Reproduce the cost numbers; check whether the load test still passes at `-O2` without LTO.
