# 最後の差分全体への反証: 結果の原文

対象のコミット: 9850c18（コードは 2cf6b7c と同じ）。基準 979a121、範囲は差分全体（`spec/handoff/` を除く）。観点ごとに 1 人が差分と木を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語）。2026-12-05 09:2x UTC に始め、11:1x UTC ごろ終わった。6 つの観点とも返り、落ちたものと確かめられなかった指摘は 0。指摘 20 件（指摘した側が重いとしたもの 5 件。反証の側の判定で重いまま残ったのは core-1 の 1 件）。反証の側が重さ「none」としたものは core-2・platform-3・livelink-2 の 3 件。

整理したものと統括の判断は `../STATUS.md` 5 節「最後の差分全体への反証」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/final/`）にあって、ブランチには入れていない。

## 観点: core（core と dsp: 各パッケージの反証のあとの直し、描画の経路の時間、実時間の決まり、後方への配置、D-231、パッケージをまたぐ順序）

### 確かめて問題が無かったこと

(1) Post-review fixes. Method: the scratch harness /home/user/sonus-refute/scratch/final/review-core/daz/daz_test.cpp, linked against the build-rel libs, plus reading the code.
- InitOutputProfile (output_profile.cpp:267-297), DAZ off and on give the same result:
  - accepts +0, -0, +subnormal and 10000;
  - refuses -subnormal (0x80000001, 0x807FFFFF), -1, nextafter(10000), ±inf, ±qNaN and ±sNaN with -1 (INVALID_ARGUMENT).
  - Tests exist that fail without the fix: indep_v12_bits_test.cpp:175-198 creates core System on a DAZ thread, and livelink_v12_record_test:1172.
- transitionMs read by bits (live cell into a dev bank; the reader runs on the DAZ audio thread):
  - +0, -0, +sub1, +submax and +FLT_MIN -> 5 ms (authored 0, shortest fade);
  - -sub1, -submax, -FLT_MIN, -1 and -FLT_MAX -> the config 0.25 s (not authored, no switch);
  - 10000, 10000+ulp, 1e9 and FLT_MAX -> 10 s;
  - ±inf and every NaN are refused by LiveWriteCell (-1).
  - NegativeSubnormalTransitionIsNotAuthored covers the bank path (STATUS §5 line 372 records that it fails without the fix).
- 09 Clamp/BelowZero: ResolveFields gives identical bits with DAZ off and on for 13 classes:
  - -sub amount -> +0, -sub transition -> -1;
  - ±inf/NaN -> 1 / -1 / 0;
  - 11 -> 10 s; offset subnormals kept.
  - NegativeSubnormalStageAmountIsZero fails without the Clamp branch, because render runs with DAZ.
- -0 consumers:
  - the output stage target treats -0 as 0 (output_stage.cpp:102);
  - there is no division or copysign on stageAmount in core/src or dsp/src;
  - the only differences are SameFields and publication (finding 3).
- 07 Restate event: it is internal (D-229, ignored on game delivery). For existing games (mode OFF) its only effect is one record per device change in the event ring, so at most an extra dropped_events when the ring is already full. Acceptance §6.3 does not list it, but games cannot observe it except through ring overflow, so I did not report it.

(2) Late-chunk comparison under load (two loops of the branch core tests plus alternating runs, load 6.2, 150 alternations, /home/user/sonus-refute/scratch/final/review-core/load/under_load.txt):
- core_fx_test SameScriptSameBits: base 0 late chunks / 13950 parallel blocks, branch 0 / 13950, no failures.
- physics_playback_test: base 1 failure (physics_playback_test.cpp:391 w.ok, a known flaky test), branch 0.
- Earlier, in the CI condition (setpriv/taskset) and standalone: 0 late chunks on both builds.
- Bench with 2 RT workers, default 50 µs spin: late 2413/60822 base, 2498/60671 branch off, 2666/60331 branch default. Paired 12 higher / 8 lower, which is not significant.
- Derivation: a chunk takes about 100 µs against the test's 200 ms spin, so a 6% chunk slowdown cannot cause late chunks there.

(3) RT rules:
- The SND_RT_CHECKS recorder (libc and new hooks, RT scope at frame.cpp:41) passed in 9 binaries / 216 tests: core_binaural, core_output_profile, core_output_profile_bank (including ManyRowsUnderTheRtHooks), core_output_stage, indep_core_binaural_mt, indep_core_output_profile, api_downmix, api_output_profile and api_indep_output_profile.
- By reading, the new audio-thread code has no alloc, lock or log. Loops are bounded by maxBanks*64 rows, realTotal and kMaxChannels. Yields and retry loops exist only in reader functions off the audio thread (GetOutputProfileState/ReadStatus).

(4) In core, rear placement depends only on the render (and bus) channel count: sys_render.cpp:720, PanFor :63-70. design.md:274 and D-232 do not claim more. The README/acceptance Linux advice is finding 1.

(5) D-231: code, CONTRACTS D-231 (line 620), design.md 8.1, types.h:303 and update.cpp:196-203 agree. OutputTimingLatency (output_profile.cpp:431-440) feeds only snd_timing. stats.output_latency_s = device latency + render ahead (sys_publish.cpp:78).

(6) By reading: device input, mode and selection are applied in one ApplyCommands, and UpdateOutputProfile runs at its end before render. Switch sets the snapshot ramp, OutputStageSetTarget and BinauralRequest with the same frame count (output_profile.cpp:158-175). BinauralSelect reads modeTarget in the same block. Bank rows are read at selection time. There is a single audio thread, so I found no ordering race inside core.

### 確かめていないこと

- Praesidium (optional) not run.
- No cross-package harness for (6): the bridge downmix (08) runs in api/, outside my scope (core/dsp). Its timing relative to the core profile switch (api device thread vs the next ApplyCommands) and its RT safety (it is outside the RenderBlock RT scope) were not checked.
- No real hardware, so finding 1 is a derivation from the code plus the stock ALSA conf files. USB or vendor PCMs with WAVE-order channel maps would not show it.
- The bench used only gcc 13 Release on this 4-core Xeon container. No other compiler or CPU, and no Debug or sanitizer timing.
- The rerun of the default-allocator vs malloc-allocator gap was only 8 rounds per pad.
- The build tool's emission of '-0' from a project's JSON was taken from the code comment (output_profile_emit.cpp:92) and STATUS §5, not run.
- No findings were dropped (3 reported).
- Nothing in this report came from memory.

### 指摘 core-1: README tells Linux games to render 6/8 channels for rear placement, but ALSA's standard order sends those channels to the wrong speakers

- 重さ（指摘した側）: major
- 場所: `README.md`:321
- 反証の側の判定: confirmed、重さ major

**Claim.** README.md:34 and :320-321, and the acceptance report spec/interface/acceptance/device-adaptive-audio.md:341-342, tell Linux (ALSA) games that want rear placement to create the system with output_channels 6 or 8. Sonus renders in WAVE/SMPTE order: L R C LFE BL BR, plus SL SR for 8 channels. The ALSA backend writes that buffer unchanged. ALSA's standard 5.1 order is FL FR RL RR FC LFE (7.1 adds SL SR). On such a device the game gets: centre from the rear-left speaker, LFE from rear-right, back-left from the centre speaker, and back-right from the subwoofer. That is the opposite of rear placement. The README's caveat ('コードから読んだこと。実機では動かしていない') covers only the render side. It says nothing about channel order. The advice is therefore stronger than what was verified, and on standard ALSA PCMs it is wrong. This breaks the owner's rule not to present something unconfirmed as working.

**Evidence.** - /home/user/sonus-refute/wt/final/dsp/src/pan.cpp:28: `{6, {-30, 30, 0, kLfe, -110, 110}, ...}`. The 5.1 render order is L R C LFE BL BR. :29 gives the 7.1 order L R C LFE BL BR SL SR. The LFE index is 3 (LayoutLfeChannel, pan.cpp:193). dsp/include/snd/dsp/pan.hpp:3 says 'WAVE / SMPTE order'.
- core/src/sys_render.cpp:720 and PanFor (:63-70) choose the layout from the channel count only.
- /home/user/sonus-refute/wt/final/platform/src/linux/alsa_output_device.cpp:306-309 hands floatBuf_ (interleaved, stream_.channels) to DeliverFrames/ConvertFromFloat without any remap. grep for chmap/reorder in platform/src/linux finds nothing.
- /usr/share/alsa/pcm/surround51.conf:4-9: 'chn0 front left, chn1 front right, chn2 rear left, chn3 rear right, chn4 center, chn5 lfe'. surround71.conf:4-11 is the same plus chn6/7 side.
- Mapping: Sonus ch2 C -> ALSA rear-left; ch3 LFE -> rear-right; ch4 BL -> centre; ch5 BR -> LFE.
- The acceptance report's own row at :45 marks 'Linux の実物のカードと、後方への配置が描画のチャンネル数だけで決まること' as 未確認. README :321 still gives the instruction as advice.

**Reproduction.** none (by reading; not run on hardware). The order comparison is the derivation above.

**Suggested fix.** In README.md:34 and :320-321, and in the acceptance report at :341-342, either remove the advice or make it conditional. State that the ALSA backend writes the render's WAVE order (L R C LFE BL BR [SL SR]) unchanged, that ALSA's standard 5.1/7.1 order is FL FR RL RR FC LFE [SL SR], and that rear placement therefore reaches the rear speakers only on a PCM that maps channels in WAVE order. Add 'ALSA channel order / remap' to the open items next to O16. Reading the channel map or remapping it in the backend is the owner's decision.

**Verifier (correctedClaim).** Confirmed, with two corrections. (1) The problem is in the documentation this task added. The ALSA backend's missing reorder is older: it already existed at 979a121 (`git grep -i chmap 979a121 -- platform` finds nothing, and the diff to alsa_output_device.cpp only adds the endpoint-info publish). (2) The advice is wrong on every ALSA PCM that uses ALSA's standard order. That covers the surround51/surround71 PCMs, HDA analog and HDMI through the kernel's standard channel map, and the PulseAudio/PipeWire ALSA plugin, which is the usual `default` on a desktop. On those PCMs a 6-channel render sends a source placed behind to the centre speaker and the LFE, and sends the game's centre and LFE content to rear-left and rear-right. It is only right on PCMs that already use WAVE order, such as USB Audio Class devices (from the USB descriptor order; not run). The same advice is also in spec/architecture/design.md:274, which the finding did not name.

**Verifier (evidence).** Every statement was checked in /home/user/sonus-refute/wt/final (9850c18).

The advice:
- README.md:34 and README.md:321 both say: 後方へ配置したいゲームは自分で `output_channels` を 6 / 8 にして作る.
- The acceptance report spec/interface/acceptance/device-adaptive-audio.md:341-342 and design.md:274 give the same advice.
- None of these mention channel order. The only caveat is about the render side: コードから読んだこと。実機では動かしていない (README.md:320-321).
- All of this text is new since 979a121 (git diff README.md, lines +25..27 and +231..234). It was added as the fix for WP-12 docs-1 (prompts/b-implementer-WP-12-fixes.md:42).
- O16 (acceptance report :375, STATUS.md:176) is about reading the channel map to detect the speaker layout. It does not cover the order of the output channels.

Render order:
- dsp/src/pan.cpp:28-29 gives 5.1 as {-30, 30, 0, LFE, -110, 110} and 7.1 as {-30, 30, 0, LFE, -150, 150, -90, 90}. That is L R C LFE, then the surround pair, then for 8 channels the side pair.
- LayoutLfeChannel returns 3 (pan.cpp:193-195).
- PanFor picks the layout from the channel count only (core/src/sys_render.cpp:63-75, :720).
- I ran `build/tests/integration/integration_device_profile_acceptance_test --filter SurroundNeedsAWideRender`. It printed "6-channel render, source behind: energy FL 0.0000 FR 0.0000 BL 93.0510 BR 93.0510", then OK. So a source behind comes out only on channels 4 and 5.

Backend:
- alsa_output_device.cpp:306-311 passes floatBuf_ (interleaved, stream_.channels wide) to DeliverFrames, then ConvertFromFloat/WriteFrames, with no change of order.
- alsa_pcm.cpp ConfigureAlsaPcm sets access, format, channels, rate, period and buffer only. It never calls snd_pcm_set_chmap or snd_pcm_get_chmap.
- grep -i 'chmap|reorder|remap' finds nothing related across platform, core, dsp, api and contract.
- driver_core.cpp and audio_driver do not reorder either.

ALSA order:
- On this host, /usr/share/alsa/pcm/surround51.conf:2-9 reads: chn0 front left, chn1 front right, chn2 rear left, chn3 rear right, chn4 center, chn5 lfe.
- surround71.conf is the same, plus chn6/chn7 side.
- I ran /home/user/sonus-refute/scratch/final/verify-core/pa_order.c, which dlopens libpulse.so.0 and prints pa_channel_map_init_auto. Output:
  - 6 ch ALSA: 0=front-left 1=front-right 2=rear-left 3=rear-right 4=front-center 5=lfe
  - 6 ch WAVEEX: 0=front-left 1=front-right 2=front-center 3=lfe 4=rear-left 5=rear-right
  - 8 ch ALSA: the same, then 6=side-left 7=side-right
- Not run (from knowledge of the upstream source): that the pulse ALSA plugin uses PA_CHANNEL_MAP_ALSA, that the PipeWire ALSA plugin's default positions are FL FR RL RR FC LFE SL SR, that HDA and HDMI expose snd_pcm_std_chmaps, and that USB Audio Class devices use descriptor order (L R C LFE Ls Rs).

Resulting mapping on an ALSA-order PCM:
- Sonus ch2 (C) plays on rear-left.
- ch3 (LFE) plays on rear-right.
- ch4 and ch5 (the surrounds, where the rear source is rendered) play on centre and LFE.

So the finding's derivation holds. Nothing was run on real hardware.

Severity: major. Following the documented recipe on the usual Linux path routes centre and rear content to the wrong speakers. The docs also say the advice was derived from the code, and that code reading did not cover the backend's channel order. It is a documentation-only defect with a text-only fix, and the backend behaviour predates this task.

**Verifier (fixAdvice).** Make a text-only fix in README.md:31-34 and :318-322, spec/architecture/design.md:274, and the acceptance report :341-342. Do not change code in this task.

1. State that the ALSA backend writes the render's WAVE order unchanged (L R C LFE + surround pair, plus the second pair for 8 channels) and neither sets nor reads a channel map.
2. State that ALSA's standard order is FL FR RL RR FC LFE [SL SR]. This order is used by the surround51/71 PCMs, by HDA and HDMI through the kernel's standard map, and by the PulseAudio/PipeWire `default`.
3. So a 6/8-channel render reaches the rear speakers only on a PCM that takes WAVE order, for example a USB Audio Class device (not confirmed). Either drop the "make it 6 / 8 yourself" advice, or make it conditional on that.
4. In the §5.4 Linux table, add an unconfirmed row for the channel order.
5. Widen O16, or add a new owner decision, to cover the output channel order: reading snd_pcm_get_chmap and setting snd_pcm_set_chmap, or reordering in the backend. Default: not done.

### 指摘 core-2: The render path is about 5-7% slower per 128-voice block with every new feature off, and acceptance 6.3 does not list it

- 重さ（指摘した側）: minor
- 場所: `core/src/sys_render.cpp`:709
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** Setup: Release -O3 with SND_RT_CHECKS on in both builds, 128 voices. The branch is configured as an old-header game gets it: output_profile_mode OFF and max_binaural_voices 0 (the downmix is api-only and not in this core loop).
- Serial, CPU per RenderBlock: the branch is about 46-59 µs slower than 979a121 (+5.8% to +7.6%).
- With 2 RT workers: about 39 µs more CPU and 18 µs more wall time per block.
- Cause: the instruction count rises only 0.13%. The cost is memory and layout. The per-item and per-voice structs grew: ItemInput 1872 -> 1984 bytes, zeroed per item per block at sys_render.cpp:709 (`in = ItemInput{}`); VoiceSpatialMix 116 -> 180; ListenerContribution 24 -> 40; SpatialSample 20 -> 32. There are also two non-inlined early-return calls per item (BinauralPrepareItem, BinauralPostProcess). D1 misses rise 2.6%.
- The size of the gap depends on heap layout (+0.5 to +70.6 µs over an allocator padding sweep). The branch was never faster.
- Acceptance report §6.3 ('既存のゲームで変わること') lists latency, memory and the 1.2 config only. §7.3 gives one branch-only figure with no base comparison.
- Late chunks: no significant difference (see checkedAndFine).

**Evidence.** Harness: /home/user/sonus-refute/scratch/final/review-core/bench/bench.cpp, the same source linked against base-rel (979a121) and wt/final/build-rel; args off 0 300 128. Summaries via stats.py:
- serial_c3.txt (taskset CPU 3, 30 alternating rounds, load about 1.75): cpu_us median base 790.4, branch/off 835.2, branch/default 826.3. tot_p50 760.9 / 815.2 / 809.7. Paired branch_off - base median +45.7 µs, 26/30 rounds positive.
- pad_c3.txt (25 rounds, load 0.69): base 774.4, base relinked with a 32-byte pad 778.2, branch 830.9. Paired branch - base +59.2 (21/25); branch - basepad +49.4 (19/25).
- par_c13.txt (2 RT workers, CPUs 1-3, 20 rounds): cpu 841.4 / 871.8 / 883.0, paired +38.6 (16/20). tot_p50 459.6 / 486.3, paired +18.0 (14/20).
- Callgrind over 100 blocks (cg_base_off.out / cg_branch_off.out): Ir 904,473,324 vs 905,643,463 (+11.7k per block). Per block: BinauralPostProcess +3888, BinauralPrepareItem +3577, Render +2266, EvaluateDspParams +1838. D1 misses 3,938,672 -> 4,039,507.
- padsweep.txt (PadAlloc, 8 rounds each), branch - base cpu median: pad 0 +0.5, 64 +45.1, 192 +2.2, 448 +70.6, 1024 +11.4, 2560 +68.5.
- Struct sizes from sizes/sizes.cpp.
- Acceptance report §6.3 at spec/interface/acceptance/device-adaptive-audio.md:380-386 and §7.3 at :427-429.

**Reproduction.** /home/user/sonus-refute/scratch/final/review-core/bench/run.sh and run2.sh (alternating base/branch, taskset), build.sh with SRC=bench.cpp or benchpad.cpp; stats.py <file> prints the medians.

**Suggested fix.** Fix the code or the documentation:
- Code: move the binaural per-item fields (binaural, reset, gains, weights[kMaxChannels], BinauralParams target) out of ItemInput into a per-real-slot array that is touched only when im.bin.path != NONE. Compute the listener direction and distance in ListenerContribution/SpatialSample only when binaural is active. Put the `path == VOICE && selectActive` checks inline at the call sites so a disabled feature costs nothing per item.
- Documentation: add the measured base-vs-branch render cost (with its layout sensitivity) to §6.3 as a change for existing games, and give §7.3 a 979a121 comparison.

**Verifier (correctedClaim).** The measurement holds. The cause and the fix in the finding do not. In this benchmark binary (Release, 128 voices, serial, mode OFF, 0 binaural voices), 9850c18 does take about 40 to 60 µs (5 to 8 %) more CPU per block than 979a121. This is not a cost of the new code. A 979a121 build with exactly the branch's ItemInput/VoiceSpatialMix/ListenerContribution/SpatialSample growth, plus the branch's System::Impl growth (9920 bytes, same member offsets), is as fast as 979a121. A 9850c18 build with every new per-block render-path call removed is as slow as 9850c18. Guarding the two per-item calls inline changes nothing. The extra executed work is 0.13 % of instructions per block. The gap depends on where the binary and the heap happen to place things: it moves between about 0 and 70 µs when only the allocator padding changes. No document requires equal CPU when the features are off. §6.3 lists what FINAL §3 and the WP-12 brief tell it to list.

**Verifier (evidence).** All runs are in /home/user/sonus-refute/scratch/final/verify-core/perf-render and /home/user/sonus-refute/scratch/final/verify-core/bench. Benchmark source: the reviewer's bench.cpp and benchpad.cpp, unchanged.

1. Struct sizes, re-derived (sizes.cpp compiled against each tree): ItemInput 1872 -> 1984, VoiceSpatialMix 116 -> 180, ListenerContribution 24 -> 40, SpatialSample 20 -> 32. Confirmed. WP-06 itself names these ItemInput fields: wp/WP-06-core-binaural-hosting.md:142-149 says "New ItemInput fields ... zero after in = ItemInput{}".

2. Callgrind, collecting inside RenderBlock only (--toggle-collect, 100 blocks, cache and branch simulation). Per block:
   - 979a121: 9,044,733 Ir; 39,387 D1 misses.
   - 9850c18: +11,701 Ir (+0.13 %); +1,018 D1 misses.
   - Simulated mispredicts do not rise: 857,438 -> 854,542 in total.
   - About 410 of the extra D1 misses are in unchanged code with no extra Ir (ResamplerProcess +318, MixGainRamp +95). That is placement, not work.
   - So the simulated extra work is at most about 13 µs per block, far below the 45 to 60 µs measured.

3. Variant builds, all compiled with the build-rel flags:
   - Controls: my 979a121 core build links to a binary byte-identical to the reviewer's bench_base (cmp). My 9850c18 core build links to a binary byte-identical to bench_branch.
   - var = 979a121 plus the same struct growth.
   - var2 = var plus a 1456-byte member after `rd`, so Impl is 9920 bytes with tp@9328 and pub@9344, as in the branch.
   - cut = 9850c18 without RunOutputChain, UpdateOutputProfile, the snapWeight term, BinauralSelect, BinauralPrepareItem, BinauralPostProcess and BinauralHoldReleased.
   - fix1 = 9850c18 with the two per-item calls guarded at the call site.
   - Simulated cost per block against 979a121: var +4.7k Ir and +626 D1 misses; cut +3.4k and +712; fix1 +2.8k and +998.

4. Timing, alternating runs, taskset -c 3, 400 blocks, `off 0 400 128`. Run 6 (t6.txt, 30 rounds, load about 0.96), CPU µs per block, min / p10 / median, then the paired difference against 979a121:

   | build | min | p10 | median | paired vs 979a121 (positive rounds) |
   | --- | --- | --- | --- | --- |
   | 979a121 | 743.8 | 747.4 | 773.2 | — |
   | var | 745.1 | 751.0 | 799.9 | +9.3, CI -9.9..+64 (18/30) |
   | var2 | 748.0 | 752.0 | 766.3 | -0.2, CI -6.3..+7.8 (14/30) |
   | 9850c18 | 785.0 | 804.8 | 838.8 | +58.5, CI +44.8..+80.6 (22/30) |
   | cut | 803.1 | 806.4 | 856.4 | +61.9 (23/30) |

   Run 5 (t5.txt, load about 1.4), p25: 979a121 771, var 758, 9850c18 820, cut 812, fix1 820. fix1 minus 9850c18: paired -5.9, 14/30 positive, i.e. no change.

5. Placement sensitivity, PadAlloc (t2.txt, 25 rounds), 9850c18 minus 979a121:
   - default allocator +57.5
   - pad 0 +19.6
   - pad 64 +32.7
   - pad 448 +31.3
   - var minus 979a121 at the same pads: -1.3, -4.1, -1.6.
   - The reviewer's own padsweep.txt, paired medians: pad 0 +16.8 (5/8 positive), pad 1024 +2.4 (4/8), pad 2560 +63.6.
   - Shifting the library code by 16/32/48 bytes (t3.txt) does not close the gap: +30 to +59, 13-14/20 positive.

6. Documents:
   - Acceptance §6.3 is at spec/interface/acceptance/device-adaptive-audio.md:380-386 and §7.3 at :427-429. Both as quoted in the finding.
   - §6.3 follows FINAL.md:338 (§3) and WP-12 item 6, which list latency, memory and the 384-byte layout. The same list is at design.md:276.
   - The only off-path requirements are bit-identity (NEXT-SESSION §6, core_render_baseline_test), "one branch per block" (WP-06:95-97) and "zero cost" for the output stage (WP-07:207). None of them is broken by this.
   - §7 already says one run varies by 20 to 30 %.
   - design.md:782 sets 30 % of the block as the bound for 128 voices. Both builds are at about 15 %.

Not run: the 2-RT-worker case, clang, and other CPUs.

**Verifier (fixAdvice).** Change no code.
- Do not apply the suggested code fix. Guarding the calls inline measured no difference (fix1). Moving the binaural fields out of ItemInput would not help either: the same struct growth added to 979a121 costs nothing measurable (var, var2). It would also go against the ItemInput layout that WP-06 prescribes.
- Do not add a "5-7 % slower" line to §6.3. That figure is a placement artefact of one binary, not a change the new code makes for existing games.

Optional, if the owner wants it: add one sentence to §7.3 of the acceptance report. It would say that no comparison with 979a121 was made, and that the figure moves by several percent between builds with memory placement alone (measured here at about 0 to 9 %, not traceable to the new code).

### 指摘 core-3: Fields are compared by bits, so a live ±0 edit triggers a real profile Switch with no audible change; -0 stageAmount is also published

- 重さ（指摘した側）: minor
- 場所: `core/src/output_profile.cpp`:26
- 反証の側の判定: confirmed、重さ minor

**Claim.** SameFields (output_profile.cpp:23-28) compares latencyOffsetSeconds, stageAmount and transitionSeconds by bits. ResolveFields keeps -0 (Clamp keeps -0, and BelowZero treats -0 as not below zero).
- A live write that only flips the sign of a zero is classified as a Switch, not a Refresh. The fields affected are stageAmount (both are 'amount 0'), transitionMs (both are 'authored 0 ms') and latencyOffsetMs. The Switch increments change_count, sets TRANSITIONING for the configured transition time, and posts an OutputProfile event.
- D-228 says change_count counts changes of the applied resolved fields. These two values are the same number.
- A bank-authored stageAmount -0 (bank_check accepts it, and the build tool writes '-0' from a project) is published through snd_get_output_profile_state as 0x80000000 (1/x = -inf).
- Already recorded: publishing -0 is in STATUS §5 (line 377/721) and open in the acceptance report at :135, which recommends +0.
- New here: the same root cause gives a spurious Switch.

**Evidence.** Scratch harness /home/user/sonus-refute/scratch/final/review-core/daz/daz_test.cpp (linked against wt/final/build-rel libs), output:
- 'bank stageAmount -0: profile ok 1, stage 3, stage_amount bits 80000000, 1/x -inf, signbit 1'
- 'live -0 -> +0: stage_amount bits 00000000, change_count 1 -> 2, TRANSITIONING 1, transition_seconds 0.25'
- 'live transitionMs +0 -> -0: change_count 3 -> 4, TRANSITIONING 1'
Reading: Switch (output_profile.cpp:158-175) re-targets the snapshot, the stage (OutputStageSetTarget clamps -0 to 0 at output_stage.cpp:102) and binaural to the same values. Nothing audible changes; only the state and the count do.

**Reproduction.** cd /home/user/sonus-refute/scratch/final/review-core/daz && ./build.sh && ./daz_test --filter StageAmountMinusZero

**Suggested fix.** Normalise ±0 to +0 in ResolveFields for the three floats; for stageAmount, Clamp could return lo for any zero. Then the resolved state never carries -0, SameFields stays a bit compare, and the open acceptance item (:135, 'make it +0') is settled. The raw OPRF cell bits that recordings use are unaffected. Add a test: a live ±0 flip of each field leaves change_count unchanged and TRANSITIONING clear, and a bank -0 stageAmount publishes 0x00000000.

**Verifier (correctedClaim).** The defect is real, and every factual statement checks out against 9850c18. The cited lines are correct. SameFields (core/src/output_profile.cpp:23-28) compares latencyOffsetSeconds, stageAmount and transitionSeconds by bits. ResolveFields (core/src/output_profile_select.cpp:110-121) keeps -0: in Clamp (:35-43), -0 < lo is false, and BelowZero (:45) is false for 0x80000000. The bank reader keeps it too (-0/1000 = -0, output_profile_bank.cpp TransitionSeconds).

So a live write that only flips the sign of a zero in the OPRF stageAmount, transitionMs or latencyOffsetMs cell goes down the Switch branch (output_profile.cpp:406), not Refresh (:410). Each such write adds 1 to change_count, sets TRANSITIONING for the row's transition time and posts one OutputProfile event. The rendered audio is bit-identical. That contradicts the header's "switches of what is applied" (types.h:597-599) and D-228.

The flip can be reached through LiveLink cell writes and through the authoring tool, whose setters compare by bits (tool/src/output_profile_editor.cpp:79, 257-262). It is dev-only and changes no sound.

Publishing -0 is already recorded (STATUS.md:377, :721; acceptance doc :135, open). The spurious Switch is new: it is not in STATUS.md or any WP-*-refutation.md.

One correction concerns the suggested fix, not the defect. Making ResolveFields return +0 for both zeros breaks three existing independent tests that pin the recorded -0 publication. So that fix needs the owner's pending decision (:135) and changes to those test expectations. It is not the smallest fix for the new part.

**Verifier (evidence).** Everything below is my own run, against wt/final/build-rel unless noted. Scratch directory: /home/user/sonus-refute/scratch/final/verify-core/.

1) Reviewer's binary, re-run (review-core/daz/daz_test --filter StageAmountMinusZero). The output matches the finding: bank -0 published as stage_amount bits 80000000; live -0->+0 gives change_count 1->2, TRANSITIONING 1; live transitionMs +0->-0 gives count 3->4, TRANSITIONING 1.

2) My own harness, zero_flip_test.cpp (built with build.sh). It plays a 440 Hz tone through a TELEVISION-stage OPRF row on a dev bank. Each case runs two identical systems: one writes the other zero, the control writes the bits the cell already holds. It counts OutputProfile events through LiveTap and compares 300 blocks of audio bit for bit.
- stageAmount -0->+0 (and +0->-0): EDIT count 1->2, TRANS 1, events 1->2. Published amount 00000000 (and 80000000 in the reverse case). CTRL count 1->1, TRANS 0, events 1->1. Audio: 51712 samples, 0 differ.
- transitionMs +0->-0 (amount 1): EDIT count 1->2, TRANS 1, trans_s 0.005, events 1->2. CTRL no change. Audio: 0 differ.
- latencyOffsetMs +0->-0, under DEVICE_PLUS_OFFSET and under INHERIT: EDIT count 1->2, TRANS 1, events 1->2. Audio: 0 differ.
- Reference, stageAmount 1->0.5: count 1->2, and 51710 of 51712 samples differ. This shows the harness does detect real changes.

3) Fix variants, compiled from copies in variants/ and linked in place of the archive member (relink.py).
- S: SameFields treats +0 and -0 as one value with an integer test, `x==y || ((x|y)&0x7FFFFFFF)==0`. Every ±0 case gives count 1->1, TRANS 0, events 1->1; the 1->0.5 reference still switches. All 18 relinked existing binaries pass: core output_profile ×5, api output_profile ×3, livelink v12 ×8, integration pipeline, device_profile_acceptance.
- N: the reviewer's fix, ResolveFields returns +0 for both zeros. It also removes the spurious Switch, but three existing tests fail:
  - indep_core_output_profile_bank_test.cpp:1036 (DAZ off and on: "stage_amount bits 0x00000000, expected -0")
  - tests/integration/indep_output_profile_pipeline_test.cpp:295 (same message)
  - tool/test/indep_output_profile_order_test.cpp:406 (Debug build: the tool's Resolve gives latencyOffsetSeconds 0x0, expected 0x80000000; the unmodified binary passes 10/10)
  reports/WP-09.md:645 records the mutation "Clamp turns -0 into +0" as deliberately killed by these tests.

Not run: the tool-to-game path end to end, the Debug build of my harness, sanitizers.

**Verifier (fixAdvice).** Smallest correct fix, which needs no owner decision: in core/src/output_profile.cpp SameFields, compare the three floats with a zero-insensitive bit test, e.g. `bool SameValue(float a, float b) { auto x = bit_cast<u32>(a), y = bit_cast<u32>(b); return x == y || ((x | y) & 0x7FFFFFFFu) == 0u; }`. It is integer-only, so it still does not depend on DAZ, and subnormals are still compared exactly. A ±0 flip then takes the Refresh path: no count, no TRANSITIONING, no event. Verified as variant S: the spurious switch is gone and all 18 relevant existing binaries pass.

Optional: assign `p.active = r` before Refresh in that branch so the published zero sign follows the cell. This is safe because SameResolved holds, and without it the state keeps the old sign until the next real switch.

Add a test: a live ±0 flip of each of the stageAmount, transitionMs and latencyOffsetMs cells leaves change_count unchanged, TRANSITIONING clear and no OutputProfile event.

Do not apply the reviewer's ResolveFields normalisation as the fix for this finding. It also changes the published -0, an open owner decision (acceptance doc :135, STATUS.md:377/:721). It breaks three independent tests that pin the recorded behaviour (core indep :1036, integration :295, tool order :406) and it changes the tool's Resolve output. Take it only if the owner chooses "+0 にそろえる" at :135; in that case those three expectations are changed on that decision, and the SameFields change above is then redundant but harmless.

## 観点: api（公開の API と凍結ヘッダ: 979a121 の行の変更、ABI、引数の検査、O3、08 と 10 の直し、既存のゲームから見た動き）

### 確かめて問題が無かったこと

1) Frozen headers. Every '-' line under contract/ and api/include in `git diff 979a121 9850c18` maps to a brief or a STATUS §5 exception (for example reserved_1_3 -> output_downmix). The ABI was compared with clang record-layout dumps of all public structs at base and final on 6 targets: x86_64, i686, aarch64 and armv7 Linux, x86_64-w64 and i686-w64 Windows (scratch layout*_*.txt, cmp_layout.py). No existing size or offset changed; enums are append-only, nothing was renumbered; the new caller-sized structs are 184 / 168 / 96 / 40 bytes. Versions are consistent: contract 1.3, bank 2.2, livelink 1.2 (version.h, bank_format.hpp, bank_check.hpp, livelink_protocol.hpp). MinGW x86_64-w64-mingw32 g++/gcc -fsyntax-only passes: sonus.h in C11 with -Wpedantic -Werror, and sonus.hpp in C++20 with static_assert sizeof(snd_config)==424 and offsetof(output_profile_mode)==404. C++17 fails, but on consteval / atomic_ref, which the project already needs (C++20 is required at api/CMakeLists.txt:33), so that is not a finding. Layout rules: sizes 408/404 (pre-1.3) and 384/380 (1.2-host) are forced to OFF, binaural 0, downmix 0.
2) C API, by harness h/args.cpp: NULL sys/out, struct_size too small or too large, wrong thread (SND_ERR_WRONG_THREAD), bad enums and reserved fields, and NaN / inf / >= 60 latency all return the documented codes with no state change. O3 (reports refused while the OS backend is active) was confirmed on every report path, both in code and through the test factory. Concurrent reports: h/report_race (4 reporter threads against the owner's snd_update) shows the newest ticket wins, and the TSan build (report_race_tsan) is clean.
3) 08 fixes. The indep_demotion.hpp comparison was reviewed and is correct. The downmix channel-change fix (ApplyFormatRequest sets floor_ before statChannels_; QueuedSamples counts from the floor) held under harsher schedules with 0 failures throughout: gcc Debug 150x3 targeted tests (stress_gccdbg.log), TSan 40x3 (stress_tsan.log), and a scratch-only test ReviewFlip.ManyChannelFlips (flip/flip_test.cpp, a copy of indep_downmix_test.cpp) at 50 gcc runs and 15 TSan runs. Runs were at -j2 or less.
4) DAZ. The 64cd501 paths are correct: the config_check transition-time sign-bit check, LatencyUsable, DeviceReportData, ValidateDeviceReport (isfinite and a compare against the normal value 60) and the RefreshDeviceInfo `>=` (it only sees -1 or a vetted value). The exceptions are in finding 2.
5) Old games, using old-header harnesses (h/oldgame*.cpp compiled against 979a121 headers) linked to the base and final libs. With a game device, audio output is bit-identical for render/device channel counts 2/2, 6/2, 8/2, 8/6, 6/6, 2/1, 4/2, 1/2, 8/8 and 2/6. The manual-device 6-channel hash differences are timing noise seen in both builds (base 10/12, final 11/12 runs on the majority hash). The 24 pre-existing api tests and the 8 contract tests pass on the existing builds.
Dropped as nits (2): a reported latency of -0.0 is published as -0; and snd_get_output_profile_state spins on ReadStatus with no bound (output_profile.cpp:449-450).

### 確かめていないこと

- PLATFORM backend O3 path at runtime: there is no sound card here, so it was covered only through the test factory and by reading the code.
- MSVC and Apple compiles. MinGW was checked only as a header syntax check, not a full build of api/compose.
- Ordering of the test's relaxed DriverStats loads on weak-memory ARM (test-only).
- Praesidium: not run.
- clang and ASan configurations: not built (only gcc Release/Debug and a TSan subset of the downmix, device and profile api tests).
- Full suite: not run; only targeted tests, at -j2 or less.
- Other CPUs.
- The rest of api/ with a -ffast-math build: not checked for further float compares.
No user memory was used; no memory items to report.

### 指摘 api-1: The documented old-game memory increase (2 allocations, 4352 bytes, 'a few KiB') is wrong: the measured increase is +102,848 bytes, and it scales with voice counts

- 重さ（指摘した側）: major
- 場所: `spec/interface/CONTRACTS.md`:619
- 反証の側の判定: confirmed、重さ minor

**Claim.** D-230 says an existing game's snd_create allocates '確保が 2 回・4352 バイト増える' (2 channels, max_snapshots 64). FINAL.md:281 ('a few KiB'), FINAL.md:340 and the proposal spec/interface/proposals/2026-12-01-device-adaptive-audio.md:43 ('数 KiB、実測値は D-230') say the same, and FINAL.md:555 calls the delta 'stated'. Only the 2 new allocations match (1536 Tables + 2816 DspPool = 4352). Existing allocations also grew by 98,496 bytes, even for a game built on the 979a121 header, whose config is forced to OFF / binaural 0 / downmix 0. (a) VoiceSpatialMix x maxVirtual (1024) went from 118,784 to 184,320 bytes (+65,536), because ListenerContribution gained `Vec3 direction; float distance;` (core_impl.hpp:644-645): 16 B x 4 listeners per virtual voice; allocated at create.cpp:483. (b) ItemInput x realTotal (136) x 2 render sets went from 254,592 to 269,824 bytes each (+30,464 in total), from the new binaural fields (core_impl.hpp ~726-733; allocated at create.cpp:288). (c) core::System::Create went from 8512 to 9920 bytes and snd_system from 9024 to 10112. The total is about 24x the documented number. Because (a) and (b) grow with max virtual/real voices, a game with bigger voice pools grows more. The documents present a partial measurement as the full old-game delta (未確認を完了と書かない).

**Evidence.** An old-game harness (h/oldgame_log.cpp) was compiled against the 979a121 public headers. It was linked to the 979a121 Release libs (scratch build-base) as ogl_base and to the final worktree's existing Release libs as ogl_new; its allocator logs every allocation when ALOG=1. Re-run today: `ALOG=1 ./ogl_base 2 2` -> 621 calls, 95,504,092 bytes; `ALOG=1 ./ogl_new 2 2` -> 623 calls, 95,606,940 bytes (+102,848). Diff of the sorted (tag,size) multisets in h/alog_base.txt vs h/alog_new.txt: `-0 118784 / +0 184320`, `-2x 0 254592 / +2x 0 269824`, `-11 8512 / +11 9920`, `-11 9024 / +11 10112`, plus the new `0 1536` and `5 2816`. Arithmetic: 65,536 + 30,464 + 1,408 + 1,088 + 4,352 = 102,848. gdb (h/gdbcmds, breaking on sizes 184320 / 269824 / 9920) gave backtraces into create.cpp:483 and create.cpp:288.

**Reproduction.** cd /home/user/sonus-refute/scratch/final/review-api/h && for b in ogl_base ogl_new; do ALOG=1 ./$b 2 2 2>&1 >/dev/null | awk '/^A /{n++;s+=$3}END{print n,s}'; done ; then diff <(awk '{print $2,$3}' alog_base.txt|sort|uniq -c) <(awk '{print $2,$3}' alog_new.txt|sort|uniq -c). Harness built with h/build.sh h/oldgame_log.cpp <out> <buildtree> <srctree>.

**Suggested fix.** Either correct D-230, FINAL §1.6 item (2), FINAL.md:340 and the proposal §3 item 2 with the measured whole delta and its formula (about 64 B x max virtual voices + 112 B x real voices x 2 render sets + ~2.5 KiB fixed + the output stage), or keep the direction/distance and binaural per-voice fields out of the always-allocated arrays when binaural capacity is 0, as it is forced to be for every shorter layout, so that the documented 4352 bytes becomes true. Add a test that pins the old-layout allocation total.

**Verifier (correctedClaim).** The finding holds, with one narrowing: the documented call count is right. Every number in the claim reproduces exactly.

For a game built on the 979a121 header and relinked to 9850c18 (struct_size 408, so mode OFF, binaural capacity 0, downmix 0), snd_create makes exactly 2 more allocator calls, as documented. The bytes grow by 102,848, not 4,352 / "数 KiB".

- Only 4,352 B of that is new allocations: 1,536 B Tables ramps + 2,816 B DspPool output stage.
- The other 98,496 B comes from existing allocations that grew.
  - The two largest grew because of WP-06's binaural fields. ListenerContribution adds direction and distance (+16 B per seat × 4 listeners = +64 B per VoiceSpatialMix, × max_virtual_voices). ItemInput adds the binaural fields (+112 B × (max_real_voices + fade_reserve_voices) × 2 render sets).
  - Two fixed allocations also grew: System::Impl (+1,408 B) and snd_system (+1,088 B).

Formula, re-derived and checked at three configurations, exact in each: delta = 64·max_virtual_voices + 224·(max_real_voices + fade_reserve_voices) + 2,496 + the output stage and ramps (4,352 at 2 ch / 64 snapshots).

- Defaults (1024 virtual / 128 real): +102,848 B.
- 4096 / 512: +385,472 B, about 89× the documented figure.
- 256 / 32: +32,192 B.

So these documents present WP-07's own delta as the whole delta for an old game:
- D-230 (CONTRACTS.md:619): "snd_create で確保が 2 回・4352 バイト増える".
- FINAL.md §1.6 (2) ("a few KiB"), line 340 and revision-log row 2 ("the memory delta is stated").
- Proposal §3 item 2 ("数 KiB、実測値は D-230").
- Acceptance doc §7.2 line 421 ("snd_create で増える確保 … 4352 バイト").

They also give the output stage as the only cause. The documented delta is short by a term that grows with the voice counts. D-236's "0 ならメモリを取らない" (no memory when max_binaural_voices is 0) is also inaccurate: with capacity 0 no binaural state is allocated, but the always-allocated per-voice arrays still carry the binaural fields.

The cause is two packages interacting. WP-07's AllocationNote test measures only its own two allocations; its comment calls them "the package's whole delta", which is true for WP-07 alone. WP-06 brief §1 and the ItemInput section (WP-06-core-binaural-hosting.md:35-38, :142) mandated the struct growth, and no document ever counted it in the old-game memory statement.

What changes in practice is only the documentation. Sound is unchanged (identical output hash in base and new). No create fails: Tables arrays are sized from the limits and have no budget. The increase is 0.11 % of the create total at defaults.

**Verifier (evidence).** Everything below I ran myself, under /home/user/sonus-refute/scratch/final/verify-api/.

1. Harness. I copied the reviewer's oldgame_log.cpp and wrote my own build.sh. The only include path is <tree>/contract/public/include, so the game sees nothing but the public header. I built three binaries:
   - og_base: base979 headers + the reviewer's build-base libs. Its CMakeCache shows Release, source /home/user/sonus-refute/wt/base979 (979a121), Opus ON.
   - og_new: base979 headers + /home/user/sonus-refute/wt/final/build-rel libs.
   - og_new13: final headers + build-rel libs.

   Command: `ALOG=1 ./og_X 2 2 30`. Output:
   - og_base: `struct_size 408 create 0`, hash e38d8d896b525139, `calls 621 bytes 95504092`.
   - og_new: `struct_size 408 create 0`, the same hash, `calls 623 bytes 95606940`. That is +2 calls and +102,848 B.
   - Per tag (og_base → og_new): Tables 28,175,684 → 28,273,220 (+97,536); DspPool 655,360 → 658,176 (+2,816); Misc 50,556,656 → 50,559,152 (+2,496).

2. Multiset diff: `diff <(awk '/^A /{print $2,$3}' alog_og_base.txt|sort|uniq -c) <(... alog_og_new.txt ...)`.
   - Removed: `0 118784`, `2× 0 254592`, `11 8512`, `11 9024`.
   - Added: `0 184320`, `2× 0 269824`, `11 9920`, `11 10112`, a second `0 1536`, `5 2816`.
   - Sum: 65,536 + 30,464 + 1,408 + 1,088 + 1,536 + 2,816 = 102,848.

3. Attribution by sizeof, instead of the reviewer's gdb (gdb not run by me). I compiled sizes.cpp and sizes2.cpp against each tree's core/src/core_impl.hpp and api/compose/system.hpp.
   - base979: ListenerContribution 24, VoiceSpatialMix 116, ItemInput 1872, System::Impl 8512, snd_system 9024.
   - final: 40, 180, 1984, 9920, 10112.
   - Check: 1024 × 116 = 118,784 and 1024 × 180 = 184,320. 136 × 1,872 = 254,592 and 136 × 1,984 = 269,824. realTotal = maxReal + fadeReserve = 128 + 8, per core/src/create.cpp:85.
   - Allocation sites: create.cpp:483 (`im.dp.mix = Arr<VoiceSpatialMix>(im, g.maxVirtual, ...)`) and create.cpp:288 (`s.inputs = Arr<ItemInput>(im, g.realTotal, ...)`), one per render set.
   - Struct diff: core_impl.hpp:644-645 adds `Vec3 direction; float distance;`; :729-735 add the binaural ItemInput fields.

4. Scaling. oldgame_scale.cpp sets max_virtual_voices and max_real_voices from the environment, 3 periods each.
   - MV=1024 MR=128: delta calls 2, bytes 102,848.
   - MV=4096 MR=512: delta calls 2, bytes 385,472. Predicted 64·4096 + 224·520 + 6,848 = 385,472.
   - MV=256 MR=32: delta calls 2, bytes 32,192. Predicted 16,384 + 8,960 + 6,848 = 32,192.

5. Where the 4,352 comes from. core/test/core_output_stage_test.cpp:579-613 (AllocationNote) only finds the two pointers im.prof.snapWeight and im.outStage.memory in the log. It never compares against 979a121. reports/WP-07.md:44-47 and WP-12-refutation.md:23/:1064/:1103 verified the number, not its scope.

6. Severity. No runtime defect. Tables have no config budget (config.h:145-163 budgets only the stream, PCM, arenas, decoder and DSP spare), so create cannot fail for a host allocator that is not exhausted. Total growth 0.11 %. This matches the earlier calibration in this task: a document stating measured values that do not match the tree is minor. Here the error is in scope, 24× to 89×, and sits in a compatibility statement in CONTRACTS.md that FINAL revision-log row 2 says is "stated".

**Verifier (fixAdvice).** The smallest correct fix is to the documents only.

- CONTRACTS.md D-230 (:619): label 4,352 / 10,496 / 2,840 B as the output stage and ramps. Then add the whole delta for an earlier-header game: still +2 allocator calls, but +64 B × max_virtual_voices (VoiceSpatialMix: per-seat direction/distance) + 2 × 112 B × (max_real_voices + fade_reserve_voices) (ItemInput binaural fields) + 2,496 B fixed (core Impl +1,408, snd_system +1,088) + the output stage. That is 102,848 B at the defaults with 2 ch, LP64 / gcc 13. Give the configuration measured.
- Apply the same correction to:
  - FINAL.md §1.6 item (2) and its copy at :340;
  - the proposal (spec/interface/proposals/2026-12-01-device-adaptive-audio.md:43, "数 KiB");
  - spec/interface/acceptance/device-adaptive-audio.md:421.
- D-236's "0 ならメモリを取らない": narrow it to the binaural state. The per-voice structs still carry the binaural fields.
- Optionally, let a test pin the two struct sizes, sizeof(VoiceSpatialMix) and sizeof(ItemInput), with a note, so that future growth is seen.
- Do not reword AllocationNote's "the package's whole delta" for the old game: it is correct for WP-07 alone.

Moving the binaural fields out of the always-allocated arrays when capacity is 0 would make 4,352 B true. That is a hot-path layout change to the render path guarded by core_render_baseline_test, and it is not needed for correctness. Leave it to an owner decision.

### 指摘 api-2: The latency compares in SameDeviceState and RefreshDeviceInfo still depend on DAZ: a subnormal reported latency is lost on a DAZ owner thread

- 重さ（指摘した側）: minor
- 場所: `api/compose/device_info.cpp`:176
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** SameDeviceState compares `a.output_latency_seconds == b.output_latency_seconds` (line 176), and RefreshDeviceInfo decides on SetOutputLatency with `next.output_latency_seconds != sys.deviceInfo.output_latency_seconds` (line 211). Both are float compares on a game-supplied value, run on the owner thread, and a -ffast-math game can have DAZ on there. Under DAZ a reported positive subnormal latency compares equal to the stored 0. The update then returns early: change_count is not bumped, no device callback is delivered and the published latency stays 0. Without DAZ the same report is a change. A related case is on the query thread: snd_get_output_profile_state computes timing_latency_seconds = device + offset at core/src/output_profile.cpp:452-453, and the result depends on the caller's DAZ (a subnormal offset or device latency becomes 0). Fix 64cd501 aimed to make results independent of DAZ. Its report (478a486) and STATUS.md:435 say 'api/ のうち今回足した浮動小数の検査で、ほかに DAZ に左右されるものは無い', but that statement does not cover these two compares. Practical impact is small: no real device reports a subnormal latency.

**Evidence.** h/daz_report (owner-thread DAZ set with snd::platform::SetFlushDenormals around snd_update), re-run today. Report 2 had latency bits 0x0000000000000001. With owner DAZ 0: 'change_count 2 latency bits 0000000000000001', callbacks 2. With owner DAZ 1: 'change_count 1 latency bits 0000000000000000', callbacks 1. 1e-310 (bits 000012688b70e62b) gave the same split. 1e-300 (a normal value) gave change_count 2 both ways. h/daz_offset: for offset denorm_min, 'timing 0000000000000001 | query under DAZ: timing 0000000000000000'; device latency 1e-310 gave the same. The same split held for device kinds 0, 1, 4, 7 and 10.

**Reproduction.** /home/user/sonus-refute/scratch/final/review-api/h/daz_report and /home/user/sonus-refute/scratch/final/review-api/h/daz_offset (sources daz_report.cpp and daz_offset.cpp, built with h/build.sh against the final worktree's existing build).

**Suggested fix.** Compare the latency by bits, using std::bit_cast<std::uint64_t>, or memcmp it with the rest of the struct, in SameDeviceState and on line 211, as LatencyUsable already does. For timing_latency_seconds, either flush subnormal latency and offset to 0 bit-wise where they are accepted (ValidateDeviceReport, snd_set_output_latency_offset), or document that the query result follows the caller's FP mode. Correct the STATUS.md:435 sentence. Add a DAZ case to api_output_device_test.cpp.

**Verifier (correctedClaim).** Confirmed for the two float compares in api/compose/device_info.cpp (WP-05 code, commits 5437cc7 and 4d484d6, not present at 979a121). SameDeviceState (line 176, `a.output_latency_seconds == b.output_latency_seconds`) and the SetOutputLatency gate in RefreshDeviceInfo (line 211, `!=`) both run on the owner thread inside snd_update, so whether a positive subnormal latency counts as a change depends on the owner thread's DAZ.

(a) Latency is the only field that changes, owner DAZ on: the report is dropped. change_count stays the same, no callback runs, and the published latency and core's latency both stay 0. The report stays lost on later updates with DAZ off, because infoDirty was already consumed. It comes back only with the next report.

(b) Another field changes at the same time, owner DAZ on: line 211 on its own skips SetOutputLatency. snd_get_output_device_info then shows the subnormal latency while snd_get_output_profile_state.device_latency_seconds, the value core uses, stays 0. The header says the info field is the 'estimate fed to core', so the two disagree.

The STATUS.md:435 sentence and the place-by-place list in reports/WP-10.md ('RefreshDeviceInfo: see above', which covers only `hostLatency >= 0.0`) are therefore incomplete. They checked RefreshDeviceInfo but missed lines 176 and 211.

The query-thread part (core/src/output_profile.cpp:452-453) is true as observed behaviour but is not a defect. timing_latency_seconds is defined in types.h:602 as an arithmetic formula evaluated when the query runs. device_latency_seconds and latency_offset_seconds are returned bit-exact. No document or STATUS decision requires query arithmetic to be independent of the FP mode. The STATUS:435 statement covers api/ checks, not core arithmetic. The engine's own timing sum (core/src/update.cpp:199) follows the owner thread's FP mode in the same way.

The reviewer's suggested fix (a plain bit_cast or memcmp compare) is not correct as stated. It turns a +0 -> -0 report into a new change: a callback, a change_count bump, and -0 published.

**Verifier (evidence).** Everything below is under /home/user/sonus-refute/scratch/final/verify-api/. I ran all of it on the worktree at 9850c18.

1. I copied the reviewer's daz_report.cpp and daz_offset.cpp here, rebuilt them against /home/user/sonus-refute/wt/final/build with build.sh and ran them. The output matches the finding.
   - denorm_min, owner DAZ 0: 'change_count 2 latency bits 0000000000000001', callbacks 2.
   - denorm_min, owner DAZ 1: 'change_count 1 latency bits 0000000000000000', callbacks 1.
   - 1e-310: the same split.
   - 1e-300: change_count 2 both ways.
   - daz_offset: 'timing 0000000000000001 | query under DAZ: timing 0000000000000000' for kinds 0, 1, 4, 7 and 10.

2. My own harness, daz_verify.cpp, sets DAZ only around snd_update or the query. I built it against both the Debug and the Release (build-rel, -O2) libraries, and both give identical results.
   - CaseA, owner DAZ 1: 'after the DAZ-mode update: info change_count 1 lat 0000000000000000 | core device_latency 0000000000000000'. After two more updates with DAZ off, the result is unchanged ('change_count 1 lat 0'), with callbacks 1. With DAZ 0: change_count 2, lat 0000000000000001 in both info and core, callbacks 2.
   - CaseB (HEADPHONES with latency 0, then HDMI with denorm_min), owner DAZ 1: 'info change_count 2 lat 0000000000000001 kind 7 | core device_latency 0000000000000000'. With DAZ 0, core's latency is 0000000000000001. So line 211 alone makes the info and core disagree.
   - CaseC (+0, then -0, DAZ off): callbacks 1 and published lat +0. Today ±0 is not a change.
   - CaseD (the timing query): 'off 0000000000000001 ... timing 0000000000000001 | DAZ query timing 0000000000000000'. device_latency_seconds and latency_offset_seconds come back bit-exact.

3. Causality. In device_info_patched.cpp I replaced only lines 176 and 211 with SameLatency(a,b) := bits equal || ((bits_a|bits_b)<<1)==0, which compares bits but treats +0 and -0 as equal. I compiled it with the target's flags (-Werror) and linked it ahead of libsonus.a.
   - CaseA and CaseB become DAZ-independent: DAZ 1 gives change_count 2, lat 0000000000000001 and core 0000000000000001.
   - CaseC is unchanged.
   - The relinked api_output_device_test (object from the build plus the patched device_info.o) gives '[==========] 34 test(s) run, 0 failed', including ApiOutputDevice.LatencySignDoesNotDependOnDaz.

4. The reviewer's plain bit compare (device_info_bitonly.cpp, `return x == y;`): CaseC becomes 'cb: change_count 2 lat 8000000000000000', 'core device_latency 8000000000000000', callbacks 2.

Derivation, which a reader can check:
- On the RefreshDeviceInfo path, the other float tests do not depend on DAZ for a positive subnormal. Line 203 `hostLatency >= 0.0` is true in both modes. LatencyUsable is isfinite, then the NotNegative bits test, then `< 60` against a normal bound.
- The kind, flags (LATENCY_REPORTED) and name are equal, so under DAZ SameDeviceState returns true and line 210 returns early.
- compose.cpp:624 runs RefreshDeviceInfo only when infoDirty was set, which is why the report stays lost (CaseA).
- History: `git log 979a121..9850c18 -- api/compose/device_info.cpp` shows the file is new in this task. The blame puts lines 172-178 in 5437cc78 and line 211 in 4d484d62.
- reports/WP-10.md:654-663, the place-by-place list behind STATUS.md:435, discusses only `hostLatency >= 0.0` for RefreshDeviceInfo.
- STATUS.md:433 and :456 record the owner's rule that a result depending on DAZ gets fixed, so this is within the class the orchestrator fixes.
- Practical impact: a latency of about 1e-308 s, which no real device reports.

Not run: a -ffast-math host binary (I only set the owner thread's DAZ with snd::platform::SetFlushDenormals), clang, ASan/UBSan, TSan, MinGW.

**Verifier (fixAdvice).** Smallest correct fix, in api/compose/device_info.cpp:

1. Add next to NotNegative a helper `bool SameLatency(double a, double b)` that is true when the bits are equal, or when both values are zero (`((bits_a | bits_b) << 1) == 0`).
2. Use `SameLatency(a.output_latency_seconds, b.output_latency_seconds)` in SameDeviceState (line 176).
3. Use `!SameLatency(next.output_latency_seconds, sys.deviceInfo.output_latency_seconds)` on line 211.

Do not use a plain bit_cast or memcmp. That makes a +0 -> -0 report a new change, with a callback and -0 published, which is a behaviour change the current code and the contract do not call for. Canonicalizing -0 to +0 bit-wise where the latency enters (in.latency) and then comparing bits also works.

Tests: in api_output_device_test.cpp, add a case with DAZ off and on around snd_update:
- report latency 0, then 0x0000000000000001 and 0x000FFFFFFFFFFFFF, and check that change_count goes up by 1, one callback runs, the published bits equal what was reported, and snd_get_output_profile_state.device_latency_seconds has the same bits;
- the same with a kind change, to cover line 211;
- +0 -> -0 makes no change.

With the patch above, the existing 34 tests still pass (I ran them).

STATUS.md:435 (and the matching place-by-place list in reports/WP-10.md): correct the sentence so it names SameDeviceState and the line-211 compare as DAZ-dependent and says what was fixed.

No code change is needed for timing_latency_seconds. At most, one line in the header or in CONTRACTS D-228 saying the sum is computed in the querying thread's floating-point mode, as the owner-thread notification timing already is.

### 指摘 api-3: The create-time latency clamp (UsableLatency) changes output_latency_s / snd_timing for old games, and FINAL §1.6 does not list it

- 重さ（指摘した側）: minor
- 場所: `api/compose/compose.cpp`:369
- 反証の側の判定: confirmed、重さ minor

**Claim.** compose.cpp:369 (`d.outputLatencySeconds = UsableLatency(sys.device->OutputLatencySeconds());`) and :419 (`sys.core->SetOutputLatency(UsableLatency(...))`) now replace a game-supplied snd_output_device latency that is negative, NaN or >= 60 with 0 at snd_create. At 979a121 (core/src/create.cpp:670-671) the value was used unchanged. An old binary that makes no new call therefore sees a different output_latency_s / snd_timing. FINAL §1.6 is the list of 'what does change for such a game, stated openly'. Its item (1) only covers latency following a device change, so this create-time change is not stated. The clamp itself is reasonable: NaN timing was worse. The gap is in what is documented as changing for old games.

**Evidence.** h/lat_base and h/lat_new are the same old-header harness (oldgame_lat.cpp; the game device's latency comes from the DEVLAT env var), linked to 979a121 and to final. Re-run today with `./lat_x 2 2`. DEVLAT=-1: base output_latency_s -0.989333332, final 0.0106666666. DEVLAT=nan: base nan, final 0.0106666666. DEVLAT=75: base 75.0106659, final 0.0106666666. The audio output of these runs was bit-identical, so only stats/timing change.

**Reproduction.** cd /home/user/sonus-refute/scratch/final/review-api/h && for v in -1 nan 75; do DEVLAT=$v ./lat_base 2 2 | grep output_latency_s; DEVLAT=$v ./lat_new 2 2 | grep output_latency_s; done

**Suggested fix.** Add an item to FINAL §1.6 (and the proposal §3 / D-220 old-game list): a game device's negative, non-finite or >= 60 s latency is now treated as 0 in snd_timing / output_latency_s from snd_create. Pin the behaviour in an api test that uses a pre-1.3 struct_size.

**Verifier (correctedClaim).** Confirmed, with three corrections. (a) Three code sites from commit 4d484d6 make the clamp, not only compose.cpp:369 and :419. The third is the forced `initial || ...` SetOutputLatency in RefreshDeviceInfo (api/compose/device_info.cpp:207,210-211), which InitDeviceInfo calls during snd_create. (b) The change is visible in snd_stats.output_latency_s and also in snd_timing.audible_delay_seconds of every on_beat / on_marker. That includes the music frame's outputLatencySeconds (core/src/sys_transport.cpp:64). Audio is unchanged. (c) Four documents say exactly three things change for a pre-1.3 game, and none lists this one: FINAL.md §1.6, the committed proposal §3 (spec/interface/proposals/2026-12-01-device-adaptive-audio.md:41-44), design.md:276 (which says "の3つ"), and the acceptance report §6.3 (spec/interface/acceptance/device-adaptive-audio.md:382-387). STATUS.md §5 does not record it as a decision or exception either. The behaviour itself is correct. It matches the 1.3 contract comment (types.h:501 "estimate fed to core (8.1); >= 0") and the range rule in WP-05 brief step 4. Only the list of changes for old games is incomplete.

**Verifier (evidence).** Code at base 979a121: compose.cpp:313 passes the raw device latency into CoreDesc. core/src/create.cpp:670-671 stores it in outputLatency and stats unchanged. SetOutputLatency (create.cpp:765-766) accepts only [0,60), so the create-time SetOutputLatency at compose.cpp:363 cannot replace a bad value. sys_publish.cpp:78 and update.cpp:199 then report raw + render-ahead.
Code at final 9850c18: UsableLatency (device_info.cpp:64 = LatencyUsable ? v : 0) is applied at compose.cpp:369 and :419. InitDeviceInfo then forces SetOutputLatency(0.0) (device_info.cpp:207-211).

Independent run (mine): /home/user/sonus-refute/scratch/final/verify-api/oldlat.cpp, built by link.sh against the 979a121 PUBLIC headers only (struct_size 408 = pre-1.3). It is linked to my own base979 Release build (scratch/final/verify-api/build-base) and to wt/final/build-rel. It uses a game snd_output_device with latency from DEVLAT, a 480 bpm transport with on_beat, and a synth.
Output (run1.txt), base -> final:
- DEVLAT=-1: output_latency_s -0.989333332 -> 0.0106666666; first beat audible_delay -0.994666667 -> 0.00533333333.
- nan: nan -> 0.0106666666; beats nan -> 0.00533.
- 75: 75.0106659 -> 0.0106666666; beats 75.0053 -> 0.00533.
- inf: inf -> 0.0106666666.
- Controls 0.02 and -0.0: identical in both builds.
- Audio hash 604a508793e3395f in every run.

Reviewer's reproduction re-run (review-api/h lat_base / lat_new): -1 gives -0.989333332 vs 0.0106666666, nan gives nan vs 0.0106666666, 75 gives 75.0106659 vs 0.0106666666. Exactly as claimed.

Existing pin: api_output_device_test --filter UnusableLatencyAtCreate passes (build/api/test). It uses SmallConfig (1.3 layout). compose.cpp has no struct_size branch for the clamp, so the behaviour does not depend on the layout.

Documents: grep of the non-handoff diff finds no mention of a create-time clamp of a game device's latency. design.md:276 lists the old-game changes as "の3つ（提案3節）". Acceptance §6.3 lists the same three.

**Verifier (fixAdvice).** The code stays as it is; this is a documentation fix only. Add a fourth item to each old-game list: FINAL.md §1.6, proposal §3 (spec/interface/proposals/2026-12-01-device-adaptive-audio.md:41-44), the acceptance report §6.3 (spec/interface/acceptance/device-adaptive-audio.md:383-387), and design.md:276 (change "の3つ" to "の4つ"). Suggested text: 「ゲームの出力機器が返す遅延が負・NaN・無限・60 秒以上のとき、snd_create の時点から 0 として扱い、snd_stats.output_latency_s と snd_timing.audible_delay_seconds に生の値を出さない（前は生の値。NaN・無限はそのまま出ていた）」. Optionally add a one-line note to D-223 or D-225. A pre-1.3 struct_size variant of ApiOutputDevice.UnusableLatencyAtCreate (struct_size = kConfigSizePre13) would be nice to have but is not required: the clamp ignores struct_size, and the existing test already pins it.

## 観点: platform（OS のバックエンド: 推測で種類を決めないこと、03 の直しとグルー、979a121 からの iOS の動き、UNVERIFIED( の印、MinGW、COM の寿命）

### 確かめて問題が無かったこと

MinGW cross-compile (run): sonus_platform and sonus configured and built in /home/user/sonus-refute/scratch/final/review-platform/build-mingw with -j2. Exit 0, logs mingw-configure.log and mingw-build.log. The only 2 warnings are the pre-existing -Wnon-virtual-dtor at wasapi_notification_client.hpp:26:7. An extra-warning syntax-only pass found only -Wuseless-cast at device_kind.cpp:337. Linux gcc Debug `ctest -R '^platform'`: 26/26 (25 passed, device_play skipped).

ALSA O16 (run, mutation): MapAlsaEndpoint (device_kind.cpp:543-574) always gives mask 0 and layout UNKNOWN, and alsa_output_device.cpp:77-81 publishes it after open. Mutant G1 (nonzero mask on the private-config path) is caught by alsa_device_test.cpp:430/439/441 and indep_device_info_test.cpp:348/356/410/457. G2 (nonzero mask on the system null PCM) survives all Alsa.* tests (15 run, 0 failed) but is caught by IndepDeviceInfoAlsa.SystemNullPcmIsUnknownWithItsName (:410). M1 (mask in the table) is caught by IndepDeviceKind.AlsaRows (:1262), the sweep (:86) and DeviceKindAlsa.Rows (device_kind_test.cpp:975). Conclusion: pinned overall. Alsa.OpenPublishesTheDeviceInfoOnce by itself pins only the private-config path. Mutant sources and binaries are in scratch/final/review-platform/mut/.

Glue vs pure plans (by reading): R-1 PlanIosRouteChange (Ignore/LostOnly/Reinit/Refresh), R-2 NextInfoRefreshMaxNs, R-5 FormatRuns/FormatPublishes/FormatPostsChanged, the Apple lost state (LostStateIsGone/AfterGone/AfterReinit/AfterRebuild), MacEventPlan DefaultRuns/DefaultReinits/ChecksAlive/DiedAction/Rebuilds, and the WASAPI DecideEndpointRefresh/EndpointRefreshWaitMs/MaybeRefreshEndpoint re-read. No glue path bypasses its table. Device kind is never inferred from channel count (MapAlsa/MapWindows/MapMac/MapIos and compose device_info), and unknown stays UNKNOWN except the brief-decided WinWiredTransport jack→ANALOG. Publish seam S2 holds: publish only after a successful open, before CHANGED, at wasapi_output_device.cpp:311-317 and coreaudio Open/ReinitAndAnnounce.

COM lifetime (by reading): Unregister (wasapi_output_device.cpp:546) runs before enumerator_.Reset (:549), and ComPtr releases are balanced in ReadTopology and EndpointIdHash. Lock order: control_ then infoLock_ only, never the reverse.

Mark count: 33 repo-wide `UNVERIFIED(` (31 under platform/ and api/), which matches the report. The marks listed in acceptance §5 match their lines.

### 確かめていないこと

Apple code was not compiled or run (no Apple SDK), and no fake-HAL harness was rebuilt: the earlier reviewers' scratch harnesses no longer exist. All Apple findings are by reading. Windows binaries were cross-compiled but not run, so WASAPI notification and jack behaviour are unchecked. No clang, ASan, UBSan or TSan configurations were built. Praesidium was not run. Noticed but not reported (pre-existing or decided): a possible race between macOS Close and a queued Retarget, IMMNotificationClient callbacks in flight during Unregister, repeated LOST while unitFailed (decided), Alsa.SystemNullPcmIsUnknown not checking the mask (covered by the independent test), and store-before-notify ordering (documented). User memory was not used, and nothing new is worth saving.

### 指摘 platform-1: macOS default switch reads the new kind from AUHAL CurrentDevice on an unmarked, unverified ordering assumption, and no checklist row covers a successful switch

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/coreaudio_output_device.cpp`:474
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** When the default output changes, the glue assumes that kAudioOutputUnitProperty_CurrentDevice on the DefaultOutput unit has already moved to the new device by the time our kAudioHardwarePropertyDefaultOutputDevice listener runs (comment at :474 'DefaultOutput already moved to the new device'). That is an OS ordering behaviour nobody has checked. No UNVERIFIED( mark names it: the marks at :139 and :468 only say 'not built: no Apple SDK here … only reviewed'. If the unit has not moved yet, RefreshRoute (:156-171) takes dev = unit_.CurrentDevice() (the old device), Retargets the listeners back onto the old device (:158), runs MacQueryEndpoint on the old device and publishes its kind, and :486-487 then posts CHANGED. The game is told about a change but reads the previous device's kind (for example HEADPHONES after the switch to the built-in speakers), and later DataSource and layout notifications from the new device are missed. That is a wrong known kind rather than UNKNOWN, which breaks '推測で機器の種類を決めない'. Acceptance 5.2 has no row for a successful macOS default switch. Windows 5.1 has one at :255 ('既定の機器の切り替え'), and 5.2 only has the failing-reinit row (:280) and R-5 (:281). So nothing on the device checklist would catch this.

**Evidence.** coreaudio_output_device.cpp:474-476 `// DefaultOutput already moved to the new device; …` / `const AudioObjectID dev = unit_.CurrentDevice();`; :486-487 `RefreshRoute(); … PostEvent(DeviceEventKind::Changed, …)`; RefreshRoute :156-171 (`const AudioObjectID dev = unit_.CurrentDevice(); if (followDefault_) watch_.Retarget(dev); device_ = dev; … MacQueryEndpoint(device_, &raw); PublishDeviceInfo(MapMacEndpoint(raw))`). The unit is DefaultOutput when following the default (coreaudio_unit.cpp:16). An independent source already exists but is not used here: MacDefaultOutputDevice() (macos_devices.cpp:155) reads kAudioHardwarePropertyDefaultOutputDevice. The comment is pre-existing (979a121 had it near :439); the device-info publish on this path is new in this diff. Acceptance spec/interface/acceptance/device-adaptive-audio.md:270-281 (5.2 rows) vs :255 (5.1 default-switch row). Not run: no Apple SDK or fake HAL here.

**Reproduction.** none (by reading); on a Mac: follow the default, switch default from headphones to built-in speakers in Sound settings, read snd device info after the CHANGED.

**Suggested fix.** Add `UNVERIFIED(AUHAL DefaultOutput CurrentDevice follows the default before the HAL default-device listener runs)` at :474, add a 5.2 checklist row 'default switch → new kind published, then CHANGED'. In the glue, cross-check unit_.CurrentDevice() against MacDefaultOutputDevice(). On a mismatch, publish UNKNOWN (or keep the default bit pending and re-check on the next event) instead of the old device's facts.

**Verifier (correctedClaim).** This narrower claim holds. When the default output changes, the macOS default branch (platform/src/apple/coreaudio_output_device.cpp:473-488) and RefreshRoute (:156-171) take the new device only from unit_.CurrentDevice(). So they rely on an OS ordering that nothing here has verified: the DefaultOutput AUHAL has already switched CurrentDevice by the time ProcessEvents runs on our serial queue. The :474 comment states this as a fact ("DefaultOutput already moved to the new device"). No UNVERIFIED( mark names it; :139 and :468 only say "not built … only reviewed". The acceptance checklist (spec/interface/acceptance/device-adaptive-audio.md 5.2, :266-281) has no row that checks the published kind after a successful macOS default switch. 5.1 has one for Windows at :255. The acceptance report already handles the analogous listen-before-read ordering at :289-292 this way: it has a planned mark (:116) and a 5.2 row (:276). This assumption is in neither place.

If the ordering does not hold, the fake-HAL run shows the following. The platform posts CHANGED, but the published info stays the old device's: the generation does not advance and the kind and name stay those of the old device. The per-device listeners stay on the old device, so later data-source, layout, rate and buffer notifications from the new device are not received. With a different channel count, the old format is also kept.

The assumption itself dates from 979a121 (comment at :439, no CurrentDevice line changed in the diff). New in this diff: the stale device info that gets published (WP-03) and the DataSource and layout listeners that are lost (WP-03).

Corrections to the reviewer's wording:
1. The listeners are not "retargeted back onto the old device". MacDeviceWatch::Retarget returns early when the device is unchanged (macos_device_watch.cpp), so they simply stay where they are.
2. "The game is told about a change" is wrong at the public API. PublishDeviceInfo returns false for identical info (platform_output_device.cpp:51). compose's CHANGED only sets infoDirty (compose.cpp:239-242), and RefreshDeviceInfo then returns at SameDeviceState (device_info.cpp:208). So no snd device callback fires, and the game silently keeps the old kind.
3. This is a stale fact of a real device, not an inferred kind. What it breaks is S2/D-226 (the published info must describe the device that plays) and the FINAL.md section 3 rule that an unverified fact is marked UNVERIFIED and listed. It does not literally break "推測で機器の種類を決めない".
4. "Nothing on the checklist would catch this" is too strong. Row :280 (second default switch, "公開, CHANGED") goes through the same CurrentDevice read. README's hardware procedure (README.md:154-155: switch the default, expect one CHANGED: line) would show a missing line. But no row states "new kind after a successful default switch".

**Verifier (evidence).** Code read at 9850c18:
- coreaudio_output_device.cpp:474-476: the comment, then `const AudioObjectID dev = unit_.CurrentDevice();`.
- :486-487: `RefreshRoute(); PostEvent(Changed…)`.
- :156-160: RefreshRoute takes `dev = unit_.CurrentDevice()` and, when following the default, calls `watch_.Retarget(dev)`.
- :167-170: MacQueryEndpoint(device_) and PublishDeviceInfo.
- The UNVERIFIED marks in platform/src/apple (grep) are at :139, :230, :445 and :468, all "not built". None names the AUHAL ordering.
- `git show 979a121:…` has the same comment at :439 and the same CurrentDevice reads. `git diff 979a121 9850c18` changes no CurrentDevice line.
- macos_devices.cpp:155 MacDefaultOutputDevice exists (it is pre-existing).
- WP-03-refutation.md:241 already listed "AUHAL DefaultOutput lag" under "not checked", but it was never carried into a mark, the 5.2 checklist or STATUS.md.
- Acceptance :255 is the Windows default-switch row. 5.2 (:266-281) has no plain macOS default-switch row. :116 and :276 track the analogous ordering at :289-292 as "mark to be added".

RAN: a fake-HAL harness that compiles the real coreaudio_output_device.cpp unchanged. Mock SDK headers and copies of three Apple headers with only the `#if defined(__APPLE__)` guard changed are in /home/user/sonus-refute/scratch/final/verify-platform/. The fakes (OutputUnit, MacDeviceWatch, macos_devices, dispatch) are in fake.cpp. It links against build/platform/libsonus_platform.a.

`./mac_default_switch` output:
- A (unit moved first): `event kind 1 … | info gen 2 kind 7 "HDMI TV"`, final listeners on 20.
- B (unit moves after ProcessEvents): `event kind 1 ch 2 … | info gen 1 kind 13 transport 3 name "USB DAC"`, then `final: system default 20, unit plays on 20 | info gen 1 kind 13 "USB DAC" | listeners on 10`.
- D (lag, 2ch to 8ch): CHANGED with ch 2 and final channels 2 on the 8ch device.

`./mac_default_switch_fix` is the same harness with :156 and :476 reading MacDefaultOutputDevice() when following the default. A-D all end with the new device's kind, the listeners on the new device, and ch 8 in C and D.

Public-layer consequence by reading (not run): PublishDeviceInfo :51 returns false for identical info, compose.cpp:239-242 only sets infoDirty, and device_info.cpp:208 SameDeviceState returns early, so there is no callback.

Not run:
- Whether AUHAL actually lags. This cannot be checked without macOS: no Apple SDK or hardware here, and the mocks are from knowledge.
- That fix apple-2 now registers our system listener before the AUHAL exists (watch_.Start moved before BuildUnit, :293 vs base after BuildUnit). Whether the HAL's listener order matters is unknown, and our listener only dispatch_async's anyway, so it is a race either way.

**Verifier (fixAdvice).** The smallest fix that satisfies the house rules is documentation only.

1. At coreaudio_output_device.cpp:474, reword the comment so it no longer states the ordering as fact. Add `UNVERIFIED(AUHAL DefaultOutput's kAudioOutputUnitProperty_CurrentDevice already names the new default when ProcessEvents handles kMacDefaultChanged)`. It also covers RefreshRoute :156 when following the default.
2. In acceptance 5.2, add a row like 「既定に従っていて既定の出力を切り替える（成功、再生中） | 新しい機器の種類・名前を公開してから CHANGED。そのあとの新しい機器のデータソース / 配置の変化でも CHANGED」 that names the mark.
3. List the mark next to the :289-292 one in the report row at :116.

Optional code hardening, behaviour-changing and unbuilt here, so it keeps an UNVERIFIED mark: when followDefault_, take the device from MacDefaultOutputDevice() instead of unit_.CurrentDevice(), both at :476 and in RefreshRoute :156. DefaultOutput's documented contract is to follow that property. In the fake-HAL run this gives the new kind, the listeners on the new device and the new channel count under both orderings. The reviewer's alternative also avoids publishing a wrong kind, but it then stays UNKNOWN until the next notification: cross-check the two values and, on a mismatch, publish UNKNOWN. Either code change needs a hardware check before it is called done.

### 指摘 platform-2: The three known missing UNVERIFIED marks are still missing at 9850c18, and the rebuild path relies on the same unmarked HAL behaviour

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/coreaudio_output_device.cpp`:289
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Confirmed that all three known missing marks are still absent in the final commit. The acceptance report itself says '印はまだ無い' (:279) for the first and lists the other two as unverified rows. (1) coreaudio_output_device.cpp:289-292: 'a change during the read is queued … and handled after control_ is released' (fix apple-2) is an unverified HAL listener behaviour with no mark. The same reliance is repeated, unmarked, in the rebuild path at :500-501 ('The listeners move first (fix apple-2): a change during BuildUnit's read is queued and handled afterwards'). Acceptance row :279 names only the 289-292 comment, so the rebuild path has neither a mark nor a row. (2) wasapi_endpoint_info.cpp:138-142 assumes the first jack (GetJackDescription(0)) of the connected topology part describes the endpoint, with no mark. (3) wasapi_endpoint_logic.hpp:55-57 asserts as fact which PROPERTYKEYs arrive at OnPropertyValueChanged while the endpoint stays open (form factor, physical speakers, jack sub type, friendly name), and wasapi_notification_client.cpp:58-64 filters on that. Acceptance row :251 asks '届く PROPERTYKEY は何か' but there is no mark. Under the FINAL §3 rule these OS behaviours must carry UNVERIFIED( marks. The acceptance claim at :327-328 ('上の表の行が全部を覆っている') only goes from marks to rows. It does not cover these unmarked behaviours.

**Evidence.** `grep -n UNVERIFIED platform/src/apple/coreaudio_output_device.cpp` → marks only at :139 :230 :445 :468; lines 289-292 and 500-501 are plain comments (sed -n 284,296p / 466,515p, run). wasapi_endpoint_info.cpp:138-142 `GetJackCount(&count) … GetJackDescription(0, &desc)` with marks only at :98 and :117. wasapi_endpoint_logic.hpp:55-63 `PropertyKeyConcernsEndpointInfo` comment, no mark; wasapi_notification_client.cpp:64 uses it. Acceptance :279 '印はまだ無い'. Repo-wide count of `UNVERIFIED(` is 33, matching the report (grep run earlier; 31 under platform/ + api/).

**Reproduction.** cd /home/user/sonus-refute/wt/final && grep -rn "UNVERIFIED(" platform/src/apple/coreaudio_output_device.cpp platform/src/windows/wasapi_endpoint_info.cpp platform/src/windows/wasapi_endpoint_logic.hpp platform/src/windows/wasapi_notification_client.cpp

**Suggested fix.** Add marks: `UNVERIFIED(HAL queues property-listener calls made during the read and delivers them after)` at coreaudio_output_device.cpp:289 and :500, `UNVERIFIED(jack 0 of the connected part describes this endpoint)` at wasapi_endpoint_info.cpp:139, `UNVERIFIED(OnPropertyValueChanged delivers these keys while the endpoint stays open)` at wasapi_endpoint_logic.hpp:55. Add the rebuild path to acceptance row :279 and update the count at :327.

**Verifier (correctedClaim).** Partly confirmed. The three marks are missing at 9850c18, but that is the recorded plan, so it is not a new defect. Only one narrow point is new.

(a) The marks are absent at 9850c18, as the finding says: coreaudio_output_device.cpp:289-292 (the HAL delivers a change made during the read once AddPropertyListener has returned), wasapi_endpoint_info.cpp:139-142 (jack 0 describes the endpoint), and wasapi_endpoint_logic.hpp:55-57 with wasapi_notification_client.cpp:64 (the four PROPERTYKEYs carry "Configure speakers" and a jack re-task). The owner's documents already decided to add these marks in the fix after this whole-diff review:
- STATUS.md:537 ("最後の差分全体への反証のあとの直しにまとめて足す")
- STATUS.md:747 (WP-12 report-5: "印 2 つは、coreaudio の印と合わせて最後の差分全体への反証のあとの直しで足す")
- STATUS.md:760 ("コードの直し（UNVERIFIED( の印 3 つ）は最後の差分全体への反証のあとの直しに回す")
- acceptance device-adaptive-audio.md:248, :249 and :276, which say so in the rows. Every one of these behaviours has a 未確認 row (:248, :249, :251, :276), so nothing unverified is written as done.
- The WP-12 refutation already reported the two WASAPI marks (report-5, reports/WP-12-refutation.md:264-336).

(b) The only new part holds in a narrower form than claimed. The rebuild-path comment at coreaudio_output_device.cpp:500-501 depends on the same HAL fact as :289-292, and the planned set of three marks does not include it. Acceptance row :276 names only "289〜292 行あたり". The claim that the rebuild path has "neither a mark nor a row" is overstated. The branch (plan.Rebuilds at :497) sits under two existing marks: UNVERIFIED(not built…) at :230 ("the macOS event plan") and :468 ("the macOS event plan … only reviewed"). Rows :278 (unbuilt paths) and :279 (unplug, then re-plug with the same UID) cover it as 未確認. What is missing is that the HAL delivery fact itself is not marked or named at the rebuild site.

(c) The acceptance claim at :328-329 (rows cover all 33 marks) is true as written. It does not claim to cover unmarked behaviours, and those behaviours have rows anyway.

The finding's acceptance line numbers have drifted: '印はまだ無い' is at :276 (not :279), and the count sentence is at :328-329 (not :327-328).

**Verifier (evidence).** Commands I ran, all in /home/user/sonus-refute/wt/final at 9850c18:

1. `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h .` finds 33 marks. None is in coreaudio :284-293 or :497-507, wasapi_endpoint_info.cpp :120-145, wasapi_endpoint_logic.hpp, or wasapi_notification_client.cpp. The marks in coreaudio_output_device.cpp are at :139, :230, :445 and :468 only. The output is saved in /home/user/sonus-refute/scratch/final/verify-platform/unverified-grep.txt.

2. `grep -n "fix apple-2"` gives :289 (Open) and :501 (rebuild). `grep -n GetJackDescription` gives :142, GetJackCount :139 and GetConnector(0 :123. PropertyKeyConcernsEndpointInfo is at logic.hpp:58 (its comment at :55-57) and is used at notification_client.cpp:64.

3. The :230 mark reads "the lost-state handling (AppleLostState, the macOS event plan, the iOS route plan) is only reviewed". The :468 mark reads "the macOS event plan and the endpoint branch are only reviewed". The rebuild branch `if (plan.Rebuilds(...))` at :497 is inside ProcessEvents, after :468.

4. Which part is an OS behaviour, derived from the code: OnOsEvent (:372-377) does pendingBits_.fetch_or. When the old value was 0 it calls dispatch_async_f on queue_, which is DISPATCH_QUEUE_SERIAL (:49). ProcessEvents (:383) takes pendingBits_.exchange(0) before it locks control_. So a listener call made during the rebuild's BuildUnit is queued behind the running block and runs afterwards. That part is the code's own mechanism. The only OS behaviour is that the HAL calls a listener registered by Retarget/AddPropertyListener for a change during the read. That is the same fact row :276 asks about, at both sites.

5. `grep -n` on the acceptance report: :248 and :249 say the marks are added "最後の差分全体への反証のあとの直しで"; :251 asks "届く PROPERTYKEY は何か"; :276 says "289〜292 行あたりのコメント。印はまだ無い"; :278 lists the not-built marks including :468; :279 is the unplug/re-plug-same-UID row; :328-329 is the 33-marks sentence.

6. STATUS.md:537, :747 and :760, and reports/WP-12-refutation.md:264-336, record the three marks as decided for the post-final fix.

I did not run any device behaviour: there is no Apple SDK or Windows machine here.

**Verifier (fixAdvice).** Apply the comment-only fix that is already scheduled for after this pass, with one addition. Nothing else changes and no behaviour changes.

1. Add the three planned marks:
   - at coreaudio_output_device.cpp:289: `UNVERIFIED(the HAL calls a property listener for a change made after AddPropertyListener returned, also during the read)`
   - at wasapi_endpoint_info.cpp:139-142: `UNVERIFIED(jack 0 of the connected part describes the endpoint)`
   - at wasapi_endpoint_logic.hpp:55-57: `UNVERIFIED("Configure speakers" / a jack re-task arrive as OnPropertyValueChanged with one of these four keys on the open endpoint id)`
2. The addition: either put the same coreaudio mark at :500-501, or have the :289 mark name the rebuild path too. In either case, make acceptance row :276 name both sites (:289 and :500).
3. Rows :248 and :249 have no file:line yet. Add the new marks' locations to them (:248 for the jack-0 mark, :249 or :251 for the PROPERTYKEY mark), and to :276. Then update the count at :328 (36, or 35 if one coreaudio mark names both sites).

Do not report the three already-scheduled marks again as a new defect.

### 指摘 platform-3: WASAPI filters property notifications on hash(notification deviceId) == hash(IMMDevice::GetId) without a mark, although the acceptance list calls it unverified

- 重さ（指摘した側）: minor
- 場所: `platform/src/windows/wasapi_notification_client.cpp`:66
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** OnPropertyValueChanged drops every notification whose FNV-1a hash of the deviceId string differs from the hash stored at open (EndpointIdHash(IMMDevice) → HashEndpointId(GetId)). The code therefore assumes the two strings are byte-identical, with the same case and form. Acceptance 5.1 row :250 lists this as an open device check ('通知の端点 id のハッシュが IMMDevice::GetId と同じか … 未確認'), but the code carries no UNVERIFIED( mark. If the strings ever differ, every kind change while open (jack re-task, 'Configure speakers', rename) is dropped silently. The published kind then goes stale until a reopen, with no CHANGED. The gap is the reverse of the one the report's coverage sentence (:327-328) checks: a row with no mark.

**Evidence.** wasapi_notification_client.cpp:65-66 `const std::uint64_t open = endpointIdHash_.load(...); if (!PropertyChangeIsForEndpoint(HashEndpointId(deviceId), open)) return S_OK;`; wasapi_output_device.cpp:315 `notify_.SetEndpointIdHash(EndpointIdHash(device_.Get()));`; wasapi_endpoint_info.cpp:168 `return HashEndpointId(id.Get());` (GetId). No mark in either file (grep run). Acceptance :250. Not run on Windows.

**Reproduction.** none (by reading); on Windows: open a jack endpoint, re-task the jack in the vendor panel, see whether CHANGED arrives.

**Suggested fix.** Add `UNVERIFIED(OnPropertyValueChanged deviceId equals IMMDevice::GetId byte for byte)` at wasapi_notification_client.cpp:66, cross-referenced to row :250. Optionally compare case-insensitively (hash a case-folded id on both sides) so a case-only difference does not drop notifications.

**Verifier (correctedClaim).** The facts are true, but the finding is not a new defect. At 9850c18, OnPropertyValueChanged forwards a change only when the FNV-1a hash of the notification's deviceId equals the hash of IMMDevice::GetId taken at open. The comparison is exact and case-sensitive. No UNVERIFIED( comment states that the two strings match. If they ever differed, a property-only change (form factor, speakers, jack sub type, name) would not be re-read until the next reopen, and no CHANGED would be posted on that path.

This is WP-03 refutation logic-5(a), raised again without saying so. That finding was judged partially-confirmed with severity none, and the verifier wrote that a mark at :66 is optional and not required by FINAL.md section 3. STATUS.md section 5 item 6 (line 506) recorded the decision: add a hardware checklist row for the id match, and no mark. The row exists (acceptance :250, marked 未確認), so the decision was carried out. Nothing in this finding shows the decision is wrong or incomplete.

The new 'reverse gap' argument does not hold:
- The coverage sentence at :327-328 only claims that every mark has a row, and it does: the grep gives 33 marks.
- No document requires every 未確認 row to have a mark. Most rows in section 5.1 (:237-251) have none.
- The owner's rule 「未確認を完了と書かない」 is kept, because row :250 is 未確認.

The suggested case-insensitive comparison is unsupported. Nothing shows that a case difference happens, and the WP-03 brief prescribes the exact hash.

**Verifier (evidence).** What I checked in /home/user/sonus-refute/wt/final at 9850c18.

1. The code matches the claim:
   - wasapi_notification_client.cpp:64-66 filters by key first, then calls `PropertyChangeIsForEndpoint(HashEndpointId(deviceId), open)`.
   - wasapi_output_device.cpp:315 stores `EndpointIdHash(device_.Get())`.
   - wasapi_endpoint_info.cpp:164-168 hashes GetId.
   - wasapi_endpoint_logic.hpp:74-90 is FNV-1a over the UTF-16 units, compared exactly.

2. The comparison is case-sensitive. My harness, /home/user/sonus-refute/scratch/final/verify-platform/idcase.cpp, compiles the pure header with g++ -std=c++20. Output: 'same string forwarded: 1', 'case-only difference forwarded: 0'. The existing test also passes: `platform_indep_os_glue_logic_test --filter Endpoint` gives IndepOsGluePropertyKey.AnotherEndpointNeverSignals OK.

3. The consequence holds by reading. propertyPending_ is set only from TakePropertyChanged (wasapi_output_device.cpp:532), and MaybeRefreshEndpoint (:435-458) returns at once when nothing is pending. CheckDeviceState (:460-467) only handles a device that is no longer ACTIVE, and a reopen does a full read. So a filtered-out property change is not re-read until the next reopen.

4. The mark is missing. `grep -rn "UNVERIFIED("` finds 33 marks. In platform/src/windows they are only at wasapi_endpoint_info.cpp:98 and :117 and wasapi_output_device.cpp:447.

5. The item was already decided:
   - reports/WP-03-refutation.md:755-787 (logic-5) raised the same mark at :66. Its verifier wrote: 'An UNVERIFIED marker at wasapi_notification_client.cpp:66 is optional and not required by FINAL.md §3, because the id match is a documented API contract on a compiled path.'
   - STATUS.md:506 records 'logic-5 は重さ「なし」 … 実機の確認の一覧に … 通知の id の一致 … の行を足す'. That row is at spec/interface/acceptance/device-adaptive-audio.md:250, marked 未確認.

6. The rules do not require this mark. FINAL.md:438 requires marks for 'OS constants not checkable here, unbuilt code paths'. The id match is neither: it is an OS behaviour on a path that compiles with MinGW. The WP-03 brief (wp/WP-03-platform-os-glue.md:70-75) prescribes exactly this hash equality and does not call it unverified, although it does call other items unverified at :40, :109, :122, :146 and :157.

7. The coverage sentence makes no claim about rows without marks. Acceptance :327-328 says the 33 marks are all covered by rows. Rows :237-249 and :251-255 also have no mark.

8. A related mark is already planned. STATUS.md:747 schedules marks from WP-12 refutation report-5 for the comment-only fix after this review. Item 2 of its fix advice (reports/WP-12-refutation.md, fixAdvice) proposes, at wasapi_notification_client.cpp about :61, 'UNVERIFIED(Configure speakers and a jack re-task arrive as OnPropertyValueChanged on the open endpoint id …)'. That mark would already cover the premise that the notification carries the open endpoint's id.

9. Not run: anything on Windows (there is no Windows machine here). The reviewer's scratch directory has no harness for this finding; the finding was made by reading.

**Verifier (fixAdvice).** No code change and no new behaviour are needed. The id match has its hardware row (acceptance :250, 未確認), as STATUS.md:506 decided.

At most, fold it into the comment-only fix already planned after this review (STATUS.md:747, WP-12 refutation report-5 fix advice item 2):
- Place that mark at wasapi_notification_client.cpp:58-66, not in wasapi_endpoint_logic.hpp.
- Word it so it also names the id premise, for example `UNVERIFIED(Configure speakers, a jack re-task and a rename arrive as OnPropertyValueChanged with one of the four keys and a deviceId equal, unit for unit, to IMMDevice::GetId of the open endpoint)`.
- Cite it in rows :249 and :250, and update the mark count at :328.

Do not add case folding. Nothing shows that a case difference occurs, and the brief (WP-03 :70-75) fixes the exact hash. Changing it would be a guess, not a fix.

### 指摘 platform-4: iOS interruption end and Start() while interrupted start the unit and post RESUMED even when the device is lost (and ignore StartUnit failure)

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/coreaudio_output_device.cpp`:428
- 反証の側の判定: confirmed、重さ minor

**Claim.** Deferred item (b) is a real but pre-existing defect. On interruption end with ShouldResume (:422-430) and in Start() while interrupted_ (:314-323), the code calls StartUnit and posts RESUMED without consulting lost_. That contradicts the rule stated two lines later at :325 ('a lost device starts when back') and the lost-state plan, where restart belongs to ReinitAndAnnounce or the rebuild. When lost_.unitFailed, the unit is uninitialised, and OutputUnit::Start (coreaudio_unit.cpp:112-117) calls AudioOutputUnitStart without checking initialized_. Also, at :428 the StartUnit result is ignored, so RESUMED is posted even when the start fails. What the game sees: while lost, compose keeps lostNow=1 because RESUMED only clears suspended (compose.cpp:231 vs 232-236, 239-243), so the flags stay honest. But in the non-lost case a failed StartUnit after an interruption yields RESUMED with no audio and no LOST, which the game cannot tell apart from success. Issue (a) (reason-7 LOST cleared by a later CHANGED) is not a defect: CHANGED is posted only after a successful publish, and lostNow clearing then is correct.

**Evidence.** coreaudio_output_device.cpp:314-323 `if (interrupted_) { … if (!StartUnit()) return false; PostEvent(DeviceEventKind::Resumed, …` (no lost_ check, placed before :325 `if (lost_.lost || running_…) return true;  // a lost device starts when back`); :424-429 `interrupted_ = false; unit_.Stop(); if (wantRunning_) StartUnit(); PostEvent(DeviceEventKind::Resumed, …)`; StartUnit :100-107 returns false on unit_.Start() error; coreaudio_unit.cpp:112-117 no initialized_ check. The same `if (wantRunning_) StartUnit();` existed at 979a121:411, so this is pre-existing. compose.cpp:230-243 event mapping (sed run). Not run: no Apple SDK.

**Reproduction.** none (by reading).

**Suggested fix.** In both interruption paths, when lost_.lost, clear interrupted_, post RESUMED only to clear SUSPENDED (or post nothing), and leave starting to ReinitAndAnnounce or the rebuild. Otherwise, check StartUnit's result and on failure keep SUSPENDED (or post LOST) instead of RESUMED. Optionally make OutputUnit::Start return an error when !initialized_.

**Verifier (correctedClaim).** The finding holds, with three corrections. It is a pre-existing iOS defect, and minor.

(1) Lost case. Both interruption paths call StartUnit while lost_ is set: Start() at coreaudio_output_device.cpp:314-323 and the ended-with-ShouldResume branch at :422-430. That conflicts with the code's own rule at :325 ("a lost device starts when back") and with the lost-state plan in endpoint_logic.hpp:87-90 and coreaudio_output_device.hpp:44-48. With unitFailed, Reconfigure (:217-228) leaves the unit uninitialised, and OutputUnit::Start (coreaudio_unit.cpp:112-117) does not check initialized_. With cause (i) after a failed media reset (:398-410), the unit is disposed or only partly built. The game sees nothing wrong: RESUMED only clears `suspended` (compose.cpp:231), so lostNow stays 1. What AudioOutputUnitStart does on an uninitialised or invalid RemoteIO unit is unknown (not run).

(2) Non-lost case. In the ShouldResume branch the StartUnit result is ignored (:428) and RESUMED is posted anyway (:429). The game ends up with silent output, no LOST and no flag. `suspended` is not part of snd_output_device_info, so the game cannot tell this from success. This problem is wider than the finding says: the other event-path restarts also ignore a failed StartUnit (:248 ReinitAndAnnounce, :407 media-reset rebuild, :511 macOS rebuild), each after a CHANGED. Only the owner call Start() (:320, :326) checks the result.

(3) Small inaccuracy. In Start() while interrupted, RESUMED is posted only after StartUnit succeeds. Ignoring the failure applies to :428 only. Start() does clear interrupted_ (:316) before StartUnit, so a failed Start() returns false and posts no RESUMED. This is harmless: compose ResumeDevice keeps suspended=1, and the next snd_resume goes through the lost or plain path.

All of this is identical at 979a121 (Start :299-307, ended branch :405-413, OutputUnit::Start unchanged), so it is not a regression of the task. The finding's view of issue (a) was not examined.

**Verifier (evidence).** Reading at 9850c18:
- `coreaudio_output_device.cpp:314-322`: `if (interrupted_) { if (manageSession_ && !session_.Reactivate()) return false; interrupted_ = false; unit_.Stop(); if (!StartUnit()) return false; PostEvent(Resumed…); return true; }` runs before `:325 if (lost_.lost || running_…) return true;  // a lost device starts when back`.
- `:422-430`: `interrupted_ = false; unit_.Stop(); if (wantRunning_) StartUnit(); PostEvent(DeviceEventKind::Resumed…)`, with no lost_ check and the result discarded.
- StartUnit `:100-107` returns false on error and resets running_.
- Reconfigure `:220-224`: StopUnit, Uninitialize, then return false if SetClientFormat or Initialize fails, so initialized_ is false.
- `coreaudio_unit.cpp:112-117`: Start does not check initialized_.
- Other discarded restarts: `grep -n "StartUnit()"` gives `:248`, `:407`, `:428`, `:511` (unchecked) and `:320`, `:326` (checked).
- `compose.cpp:230-243`: RESUMED only stores suspended=0, LOST sets lostNow=1, CHANGED clears lostNow.
- `device_info.cpp:201`: only lostNow reaches the info.
- `contract/public/include/snd/types.h:482-487`: there is no suspended flag.
- Base: `git show 979a121:platform/src/apple/coreaudio_output_device.cpp` lines 299-307 and 405-413 are the same code, and `git diff 979a121 9850c18 -- platform/src/apple/coreaudio_unit.cpp` is empty.

Run: a model harness, /home/user/sonus-refute/scratch/final/verify-platform/harness.cpp. It compiles the worktree's own lines, extracted with sed into inc/*.inc: StopUnit/StartUnit :94-107, Reconfigure :217-228, Start :310-331, the interruption block :411-432, OutputUnit::Initialize/Uninitialize/Start/Stop unit.cpp:99-123, and the compose DeviceEvent body compose.cpp:226-245. It uses the real endpoint_logic.hpp and snd/ext.h, with fakes only for the Apple calls.

Command: `g++ -std=c++20 -I. -I$W/platform/src -I$W/contract/public/include … harness.cpp && ./harness`. Output:
- A (unitFailed, began, ended with ShouldResume; assumed -10867 on an uninitialised start): `events: LOST SUSPENDED RESUMED`, `running_=0 … initialized=0 lost=1 unitFailed=1`, `AudioOutputUnitStart calls=1 (on uninitialized unit: 1)`, `compose: suspended=0 lostNow=1`.
- A' (if the OS accepted the start): `running_=1 unit.started_=1 initialized=0 lost=1`, so the unit runs while lost.
- B (not lost, start fails): `events: SUSPENDED RESUMED`, `running_=0`, `compose: suspended=0 lostNow=0`, so silence with no LOST.
- C (gone, ended without ShouldResume, Start() with a failing start): `Start() #1 -> 0`, `compose: suspended=1 lostNow=1`; `Start() #2 -> 1`.
- D (gone, not interrupted): `Start() -> 1, AudioOutputUnitStart calls=0`.

Not run: any real iOS. Whether AudioOutputUnitStart fails after a successful setActive:YES, and what it does on an uninitialised, invalidated or NULL unit, are assumptions in the harness.

Documents: CONTRACTS.md D-63 (Core Audio) gives no failure branch for the ShouldResume restart. D-61's rationale ("黙った切り替えは「音が出ない」原因を隠す") and the glue's own comment at :233-234 ("never silent output without an event") go against a silent failure. ALSA posts LOST when resume or prepare fails (alsa_output_device.cpp:250-268). STATUS.md:538 (b) defers exactly the lost part to this pass.

**Verifier (fixAdvice).** Smallest correct fix, iOS only, in coreaudio_output_device.cpp:

(a) ProcessEvents ShouldResume branch (:422-430), after a successful Reactivate:
- When lost_.lost: set interrupted_ = false and post RESUMED (it only clears SUSPENDED; LOST stays in compose). Do not call unit_.Stop() or StartUnit. wantRunning_ is still true, so ReinitAndAnnounce (restart = wantRunning_ && !interrupted_) or the media-reset rebuild restarts the unit when the lost state ends.
- Otherwise: `unit_.Stop(); if (!wantRunning_ || StartUnit()) { interrupted_ = false; PostEvent(Resumed…); }`. On a failed start, leave interrupted_ true and post nothing. The device then stays SUSPENDED, which is the documented D-63 behaviour without ShouldResume, and snd_resume → AudioDriver::Resume → Start() retries through the interrupted branch.

(b) Start() interrupted branch (:314-323):
- When lost_.lost: after Reactivate, clear interrupted_, post RESUMED and return true, with no StartUnit. This matches :325.
- Otherwise: clear interrupted_ only after StartUnit succeeds.

Optional, following the house pattern: put the decision in a pure function in endpoint_logic.hpp (like PlanIosRouteChange), for example `IosInterruptionEndAction(lost, startOk)`, and test it on Linux. Mark the call sites UNVERIFIED. Optional hardening: OutputUnit::Start returns kAudioUnitErr_Uninitialized when !initialized_.

Separate owner decision (the documents do not decide it): the other discarded restarts at :248, :407 and :511 leave silent output after CHANGED when the start fails. Reporting LOST there would be consistent with the comment at :233-234 and with ALSA. Also noted: the media-reset rebuild at :407 restarts without checking interrupted_, while ReinitAndAnnounce does check it. Not needed for this finding.

## 観点: livelink（ライブリンク 1.2 と記録・再生: 10 の直し、重なった変化の再生、信用できない入力、§9.6、1.1 と 1.2 の組み合わせ）

### 確かめて問題が無かったこと

(1) The 10 fixes after the WP-10 review. I copied wt/final into scratch/final/review-livelink/mut/src (the worktree was not touched) and built livelink_v12_record_test and livelink_v12_output_test there with -j2. With the code unchanged, both pass under the CI condition: 16/16 and 27/27. I then reverted one fix at a time (mut/mutate.py, mut/runmut.sh) and every mutant was caught:
- #1, start OPRF cell no longer sets startMaySwitch: record_test:935/945/948/950 fail (leadBlocks 1, 3 blocks TRANSITIONING, 1408 samples differ).
- #2, TRANSITIONING not counted in lostState: :986-989 fail.
- #3, kFrameReplyRoom back to 80: output_test:1185 (181 vs 210 replies), :1190, :1197 (controlDropped 29).
- #4b, client keeps any OutputState: :1307/:1309/:1550/:1557.
- #5a, CheckRecordOutput compares values instead of bits: record_test:1165-1167 fail with DAZ 1.
- #5b, InitOutputProfile compares values instead of bits: :1194/:1195.
- #6, offset compared by value: :1027/:1031/:1033/:1051.
- #7, restore through the edit rules: output_test:1363/1369/1374/1382.
The line numbers differ from STATUS (for example :1136 is now :1185) because the tests moved after a3d8ea9; that is not a finding. The fixes are correct for the cases they target. #2 is incomplete (finding 1). For #4b, the never-issued rule has an off-by-one (finding 3).
(2) Replay determinism, using my scratch harness replay_harness.cpp.
- OverlapFromCreationIsBitExact: 8 overlapping device / profile / channel-count changes including a mono device, a device override, an OPRF cell and a freeze. 444 blocks, 0 audio and 0 state differences.
- MidRunOverlapSettled: own device HDMI 5.1 with 6 ch, a pretend mono speaker, an OPRF cell, MANUAL frozen, offset -0. 0 differences at wait 0 and at wait 300, lead 2.
- Record edits: duplicating, swapping or moving Output gives CORRUPT; deleting Begin gives CORRUPT; truncation at each of 648 offsets is accepted only at record boundaries (9).
- Starting during a switch is counted in lostState (mutation #2 above), except in the case of finding 1.
(3) Fuzzing under ASan+UBSan (SND_SANITIZE=address,undefined, -fno-sanitize-recover=all):
- Record files: 60684 inputs (648 truncations, 36 record edits, 60000 byte mutations, 289 full replays rendered) in 21.4 s.
- OPRF bank section: 40000 inputs (27176 accepted, 680 loaded and rendered on 10 devices) in 57.9 s, with no non-finite or out-of-range state.
- Live link messages: the existing livelink_indep_v12_fuzz_test with SND_FUZZ_ITERATIONS=50000, that is 3 x 50000 = 150000 random Output records, random frames to the game and OutputState frames to the client, plus the two rule tests, in 29.7 s (log fuzz_msgs.log).
0 sanitizer reports in all three.
(4) §9.6 refused write-back, by reading only: edit entries exist only for live-editable columns, and rows cannot change without a reload, which purges the edits. RevertValue and RevertAll keep the entry and return the error. I found no client path that reaches the refused answer.
(5) Cross-version TCP with real 979a121 code (base libs built in scratch/base/build-x; programs in xver/: srv11/12, cli11/12, rep11/12):
- 1.2 game with 1.1 tool: peer minor 2 is accepted, 4 acks, 0 errors.
- 1.1 game with 1.2 tool: Supports(OverrideOutput/QueryOutput)=0, the send functions return seq 0, 0 errors.
- 1.2 with 1.2: OutputState struct_size 96, 6 acks.
- The 1.1 replayer stops 1.2 recordings with 'unknown record kind at 48' and Create returns -12 (SND_ERR_CORRUPT).
- The 1.2 replayer replays 1.1 recordings (mode OFF / 0) and 1.2 recordings with 0 differing samples.
All of this matches §9.7, D-235 and D-239.

### 確かめていないこと

- Not run: TSan, clang builds, and an ASan run of the TCP cross-version path.
- Not mutated: #4a (server Ack placed behind a bulk OutputState), the 'no silent SND_OK' half of #7, #8 (a change to a test's wait condition) and the document items #9 and #10. For those I relied on the fixer's lines in STATUS.
- The fuzzers use fixed seeds and random mutation; none is coverage-guided.
- Windows and Apple HALs, real devices, and the authoring tool UI are out of scope here.
- §9.6 was checked by reading only.
- No findings were dropped.
- No memory facts were used.

### 指摘 livelink-1: An old profile's snapshot fade can outlast TRANSITIONING, so a recording started then is not counted as lost and replay claims to reproduce the run when it does not (fix #2 is incomplete)

- 重さ（指摘した側）: major
- 場所: `core/src/output_profile.cpp`:129
- 反証の側の判定: confirmed、重さ minor

**Claim.** RampSnapshot (output_profile.cpp:129-141) only ramps the current p.snapSlot to 0 and the new slot to 1. Take profile A, which has a snapshot, then B, which has none and a long transition, then C with a short transition. A's weight is left ramping toward 0 over B's length, up to 10 s, because the B to C switch finds p.snapSlot == none and never touches A's slot. TRANSITIONING clears at C's transitionEnd (output_profile.cpp:175 and :369), after about 5 ms, while sys_dsp.cpp:529 keeps applying A's ramping weight every block. Fix #2 (runtime.cpp:955) counts a running switch in lostState only through the TRANSITIONING flag. So a mid-run recording made in this window has lostState 0, and ReproducesRecordedRun() and BitExactExpected() are both true, yet the replay snaps A's weight in its lead blocks and the audio differs. This goes against livelink-protocol.md:451 (§9.5: 'ほかの項目と、最初の記録ブロックからの音は一致する'), the replayer.hpp:52-56 contract and D-239. The core also reports a settled state while the snapshot layer is still changing.

**Evidence.** cd /home/user/sonus-refute/scratch/final/review-livelink && ./replay_harness --filter OldSnapshot. Output:
[control: wait past the old ramp] A=20ms B=1000ms C=0ms gap=2 wait=300: ... lostState=0 leadBlocks=2 conditions=0x4 ReproducesRecordedRun=1 BitExactExpected=1; recorded blocks=65; audio: 0 samples in 0 blocks differ
[old ramp still running] A=20ms B=1000ms C=0ms gap=2 wait=4: state at start profile=9a657988 flags=0x0; lostState=0 leadBlocks=2 conditions=0x4 ReproducesRecordedRun=1 BitExactExpected=1; recorded blocks=65; audio: 25088 samples in 49 blocks differ (max |d|=0.11122); state blocks differ=0
[old ramp still running, 10 s] A=20ms B=10000ms ...: lostState=0 ... ReproducesRecordedRun=1 ...; audio: 33280 samples in 65 blocks differ (max |d|=0.266851)
Code: output_profile.cpp:131-139 (only p.snapSlot and `slot` are re-ramped); runtime.cpp:955 `if (... (ps.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u) ++lost;`

**Reproduction.** /home/user/sonus-refute/scratch/final/review-livelink/replay_harness.cpp, test ReviewLivelink.OldSnapshotRampOutlastsTransitioning (helpers SnapBank / RecordMidRun / RunMidRun). Build it with /home/user/sonus-refute/scratch/final/review-livelink/build_harness.sh <abs src> <abs out>, which links the prebuilt libs of wt/final/build, and run it with --filter OldSnapshot.

**Suggested fix.** Pick one. (a) In RampSnapshot, ramp every slot with a nonzero or still-running weight to 0 using the new frames, not only p.snapSlot. (b) Keep p.transitionEnd at least as late as the end of every running snapWeight ramp, so TRANSITIONING covers it. (c) In RecordStartState, also count any snapWeight ramp that has not ended as lost state, through a core query. Add a test with A (snapshot) then B (long, no snapshot) then C (short), recorded a few blocks after C settles.

**Verifier (correctedClaim).** The claim holds as written, and the same defect has a second trigger. RampSnapshot (core/src/output_profile.cpp:129-141) re-ramps only the outgoing p.snapSlot and the incoming slot, and returns at once at :131 when the new snapshot equals the current one. Switch overwrites p.transitionEnd with clock + this switch's F (:175), and UpdateOutputProfile clears TRANSITIONING when that time passes (:369). As a result, a profile-snapshot ramp started by an earlier, longer switch keeps changing the mix (sys_dsp.cpp:529) after TRANSITIONING has cleared. Two triggers:
(1) The reviewer's case: A (with snapshot) -> B (no snapshot, long) -> C (short). A's slot keeps fading over B's length.
(2) Not in the finding: X (no snapshot) -> B (snapshot S, long) -> A (same S, short). Because of the `slot == p.snapSlot` early return, S keeps fading in over B's length.
Fix #2 (livelink/src/runtime.cpp:955) counts a running switch in lostState only through TRANSITIONING. So a mid-run recording started in that window gets lostState 0 and ReproducesRecordedRun() = 1, yet the replay differs from the recorded run starting at the first recorded block. That contradicts livelink-protocol.md §9.5 (:451), the replayer.hpp contract ("no output-profile switch running at the start") and D-239. The reviewer's fix (a), as worded, would miss trigger (2) unless the early return at :131 is also removed.

**Verifier (evidence).** The code matches the citations: RampSnapshot is at output_profile.cpp:129-141 with the early return at :131, the transitionEnd assignment is at :175, the clear is at :369, sys_dsp.cpp:529 adds the profile weight every block, and runtime.cpp:955 is the only profile check in RecordStartState. Output profiles do not exist at 979a121, so this is new in the task. No earlier report or STATUS entry records it.

1) The reviewer's binary reproduces. `cd /home/user/sonus-refute/scratch/final/review-livelink && ./replay_harness --filter OldSnapshot` printed: control (wait 300): 0 samples differ. Wait 4: lostState=0, ReproducesRecordedRun=1, BitExactExpected=1, 24576 samples in 48 blocks differ (max 0.109). With B at 10 s: 33280 samples in 65 of 65 blocks differ.

2) My own harness: /home/user/sonus-refute/scratch/final/verify-livelink/vharness.cpp, built with build_harness.sh against wt/final/build. It does not use the reviewer's helpers, and it compares audio by block number.
- Core only, with a DC tone on Sfx and the "Quiet" snapshot at -12 dB:
  - A snap -> B none 1000 ms -> C none: TRANSITIONING cleared 2 blocks after C, and the level still changed in 183 of the next 250 blocks (0.0925 -> 0.3536).
  - Control with A having no snapshot: 0 blocks changed.
  - Trigger (2), C none -> B Quiet 1000 ms -> A Quiet 20 ms: cleared after 5 blocks, then the level changed in 180 more blocks (0.332 -> 0.0888).
- Record and replay (mid-run, recording started 4 blocks after the clear), as differing samples / blocks of 65:
  | case | lostState | ReproducesRecordedRun | differing samples / blocks |
  | reviewer chain | 0 | 1 | 19968 / 39 |
  | wait 300 | 0 | 1 | 0 / 0 |
  | A without snapshot | 0 | 1 | 0 / 0 |
  | trigger (2) | 0 | 1 | 25600 / 50 |
  | trigger (2), wait 300 | 0 | 1 | 0 / 0 |
  | B at 10 s | 0 | 1 | 33280 / 65 |
- Repeated 3 times under `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`: the same pattern every time (39-59 blocks differ for the chain, 42-65 for trigger (2), 65 for 10 s, 0 for every control).

3) A candidate fix, tried on an export of the tree (`git archive 9850c18`, the worktree untouched). The source is at /home/user/sonus-refute/scratch/final/verify-livelink/src/core/src/output_profile.cpp and the build at /home/user/sonus-refute/scratch/final/verify-livelink/build-fix (gcc Debug, Opus ON, same options). The new RampSnapshot loops over every slot: target 1 for the new slot, 0 for every other slot. It skips a slot whose weight already sits at its target with `to == target`, and otherwise sets `TimedRamp{cur, target, clock, F}`. With it:
- every case of my harness has 0 differing samples;
- the core-only level is flat after the clear;
- ctest of core_output_profile_test, indep_core_output_profile_test, core_output_stage_test, indep_core_output_stage_test, api_output_profile_test, api_indep_output_profile_test, livelink_v12_record_test, livelink_indep_v12_record_test, livelink_indep_v12_start_test, integration_indep_output_profile_pipeline_test and tool_indep_output_profile_replay_test (-j2): 11/11 passed.

Severity: minor, not major. The window needs two switches in a row, the earlier one with a snapshot change and a longer transition than the later one, and a mid-run recording started within the rest of the older ramp (at most 10 s). In the live game the older fade just continues smoothly, so nothing is audible. What breaks is the reported predicate and the §9.5 claim. STATUS §5 rated the broader parent issue (fix #2) as 軽い (minor). The fact underneath is still real: the core clears TRANSITIONING while the profile layer is still moving. That goes against the WP-07 brief §4 ("A switch during a transition starts every ramp from its current value") and against the output stage, which re-times a running ramp (output_stage.cpp:116-121).

Not run: clang, the sanitizer builds, Release, and the full suite with the patch.

**Verifier (fixAdvice).** Smallest correct fix, in the core and not in livelink: rewrite RampSnapshot (core/src/output_profile.cpp:129-141) so that a switch re-times every profile snapshot ramp that has not settled, using this switch's F. Remove the `if (slot == p.snapSlot) return;` early return. For each slot s < cfg.snapCap: target = (s == slot) ? 1 : 0; cur = RampValue(w, clock); if cur == target and w.to == target, skip (this keeps a same-snapshot re-selection bit-identical); otherwise set w = TimedRamp{cur, target, clock, F, 0}.

TRANSITIONING then covers every profile ramp, so fix #2 at runtime.cpp:955 becomes complete without a change there. This matches WP-07 §4 ("starts every ramp from its current value") and the stage's handling of a running ramp. Tried here (see evidence): the 11 related test binaries passed, and all variants replay bit-exact.

Option (a) as the reviewer wrote it is incomplete: it misses trigger (2), the same snapshot with a running ramp. Option (b), extending transitionEnd to the latest end of the running snapWeight ramps (e.g. a tracked max end), also works and keeps the audio unchanged, but it makes TRANSITIONING longer than the last switch's transition_seconds. Option (c) should not be used: it needs a new core query for a core inconsistency.

Add tests:
- a core test: A (snapshot) -> B (no snapshot, long) -> C (short). Once TRANSITIONING clears, the level no longer changes.
- the same test for trigger (2): X -> B (S, long) -> A (S, short).
- a livelink_v12_record_test case recorded a few blocks after C settles that checks the replay is bit-exact in every recorded block.
Optionally state in design.md 4.7 that a switch re-times older profile-snapshot fades.

### 指摘 livelink-2: A replay accepts a 1.3 recording with the Output record removed as a pre-1.3 one and still claims to reproduce the run

- 重さ（指摘した側）: minor
- 場所: `livelink/src/replayer.cpp`:291
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** Only a 1.3 runtime can write a start Override of kind OutputDevice or a start Cell in OPRF, and it always writes Output right after Begin (D-239). If that record is missing, the replayer treats the file as pre-1.3. ApplyRecordedOutputConfig(null) gives OFF / 0, outputStart is false because it requires info_.haveOutput (replayer.cpp:291), so no Snap lead commands are added, and kReplayOutputConfig cannot be set (:543). Replayer::Create returns SND_OK with ReproducesRecordedRun() true, but the replay differs from the recorded run. An untrusted recording file can therefore make the replay host claim a match it does not have. A record-level edit is enough, for example a tool that copies records and drops kinds it does not know.

**Evidence.** cd /home/user/sonus-refute/scratch/final/review-livelink && ./strip_output --filter StrippedOutputRecord. Output:
[intact 1.3 recording] lostState=0 startCells=0 startOverrides=1 leadBlocks=2 conditions=0x4 reproduces=1 bitExact=1 recorded blocks=65: audio 0 samples in 0 blocks differ (max 0); state blocks differ (w/o count, transition)=0
stripped: 568 -> 528 bytes
[Output record removed] lostState=0 startCells=0 startOverrides=1 leadBlocks=1 conditions=0x4 reproduces=1 bitExact=1 recorded blocks=65: audio 1536 samples in 3 blocks differ (max 0.183661); state blocks differ (w/o count, transition)=65
The FuzzRecordings record edits show the same: 'record 3 kind 9 op delete -> 0 (conditions 0x4, lead 1, haveOutput 0, startCells 2, startOverrides 1, lostState 0)'.

**Reproduction.** /home/user/sonus-refute/scratch/final/review-livelink/strip_output.cpp, test ReviewLivelink.StrippedOutputRecord (appended to a copy of replay_harness.cpp). Build it with build_harness.sh and run it with --filter StrippedOutputRecord.

**Suggested fix.** In Replayer::Init, return SND_ERR_CORRUPT when there is no Output record but a start Override has kind OutputDevice or a start Cell has fourcc OPRF. Alternatively, set a condition that is part of kReplayBreaksRecordedRun. Write this rule into §9.4 / D-239 and add a test.

**Verifier (correctedClaim).** Narrower claim that holds: Replayer::Init does not check whether start content that only 1.3 can write (a start Override of kind OutputDevice, or a start Cell on OPRF) appears together with an Output record. A file with that content but no Output is accepted as a pre-1.3 recording. No 1.3 runtime writes such a file, except if the record ring drops the Output push (not run). The host's ApplyRecordedOutputConfig(null) sets OFF / 0. No Snap prologue is added, because outputStart needs haveOutput (replayer.cpp:291), and kReplayOutputConfig cannot be set (:543). Create returns SND_OK and ReproducesRecordedRun() is true, but the replay differs from the run (reproduced).

Parts that do not hold:
(1) It is not a departure from the documents. The WP-10 brief §3b, livelink-protocol.md §9.4/§9.5, D-239 and replayer.hpp list exactly which Output placements are CORRUPT, and they define a recording without Output as pre-1.3 with OFF / 0. The code does exactly that.
(2) The security point ("an untrusted file can make the host claim a match") is not new and is not specific to Output. The record stream has no header, no record counts and no integrity check, at 979a121 as well. Deleting a 1.1 start Override record, or a 1.0 Arena record, gives the same false ReproducesRecordedRun()==true. The predicate is worked out from what the file says. It is not a check against tampering.
(3) The suggested fix covers only part of the stripped-Output case. If Output is removed from a mid-run recording whose only non-default input is the game's own device report, there is no OutputDevice override and no OPRF cell, so the proposed check would not fire. All 65 recorded blocks differ and reproduces is still 1.

**Verifier (evidence).** Code (worktree 9850c18):
- replayer.cpp:220-224 rejects only an Output before Begin, a second Output, or one after the first Cell / Override / Arena.
- :227-237 sets startMaySwitch for a start OPRF cell or an OutputDevice override.
- :291 `outputStart = applyStart_ && info_.haveOutput && NonDefaultOutput(...)`.
- :543 `if (info_.haveOutput && !SameOutputConfig(...)) c |= kReplayOutputConfig`.
- :110-115 ApplyRecordedOutputConfig(null) gives OFF / 0.
- runtime.cpp:956-967 always pushes Output right after Begin. PushRecord (:320-325) can drop a record when the ring is full; that drop is counted only in the RecordEnd marker.
- At 979a121, OPRF does not exist in contract/ and LiveOverrideKind is {Param, MusicState, Switch}. So only 1.3 can write that start content.
- Docs: WP-10 brief §3b ("Replayer ... before Begin, after the first arena or a second one -> SND_ERR_CORRUPT"; null = "a recording made before 1.3"), livelink-protocol.md §9.4 (CORRUPT placements), §9.5, D-239. None of them requires Output to be present.
- record_format.hpp:1-3 (both trees): "records one after the other ... no file header". RecordBegin has only origin / lostState / block, and there is no checksum.

Run: I copied the reviewer harness to /home/user/sonus-refute/scratch/final/verify-livelink/verify.cpp, added two tests, and built it with build_harness.sh against /home/user/sonus-refute/wt/final/build.
- `./verify --filter StrippedOutputRecord` reproduces the reviewer's output exactly: intact gives leadBlocks=2, 0 audio diffs; stripped (568->528 bytes) gives leadBlocks=1, reproduces=1, audio 1536 samples in 3 blocks differ, 65 state blocks differ.
- `./verify --filter VerifyLivelink`, StripOutputDeviceOnly (own SetOutputDevice(headphones) only; records 2 4 6 9 1 1): intact gives reproduces=1 and 0 diffs. Output removed gives leadBlocks=0, startOverrides=0, startCells=0, reproduces=1, audio 33280 samples in 65/65 blocks differ (max 0.34), 65 state blocks differ. The proposed check would not catch this case.
- StripOutputWithOverride: removing the 1.1 start Override record instead (Output kept) gives reproduces=1 with 65 state blocks differing. Removing Arena record #0 gives reproduces=1 with audio differing in 65/65 blocks (max 0.114). So other record-level deletions already give the same false claim.
- The ring-drop path that could produce a real Output-less 1.3 file: not run.

**Verifier (fixAdvice).** No change is needed for this task: the code matches the brief, §9.4/§9.5 and D-239. ReproducesRecordedRun() was never a check against tampering, because the format has no header, no counts and no checksum, at 979a121 too.

If the owner wants a hardening step, the smallest correct one goes in Replayer::Init, after pass 1: `if (!info_.haveOutput && startMaySwitch) return SND_ERR_CORRUPT;`. A pre-1.3 file cannot have an OPRF cell or an OutputDevice override, so no valid file is rejected. It touches no contract/ header. Add one sentence to §9.4 and the D-239 row, and one test (an Output-less file with an OutputDevice start override gives -12). Document it as a consistency check that covers only part of the problem. A stripped Output with no such start content, such as the own-device case I ran, or with 1.3-only commands only inside arenas (ApplySnapshot variants 2-4, LiveOverride OutputDevice, OPRF edits), still passes. Detecting every removed record would need a version or integrity field in the format, which is outside this task. Do not use a new kReplay* condition for this: a valid pre-1.3 recording must keep ReproducesRecordedRun() true.

### 指摘 livelink-3: Client treats an OutputState carrying its next, never-issued seq as the newest, against its own documented rule

- 重さ（指摘した側）: minor
- 場所: `livelink/src/client.cpp`:208
- 反証の側の判定: confirmed、重さ minor

**Claim.** NextSeq returns seqOut++, so seqOut is the next seq to be issued. `AgeOf(seq) { return seqOut - seq; }` gives 0, the newest age, for seq == seqOut. The comment at :206-207, client.hpp:251 and livelink-protocol.md:395 (§9.3: 'Client が出していない seq は一番古いとみなす') all say a seq that was never issued counts as the oldest. If the game sends an OutputState whose seq equals the client's next seq, it replaces the stored latest state (:375). The next QueryOutput then gets that same seq, so WaitOutputState (:749) returns at once with that unrelated state, before the game has answered. The existing test OutputStateOfASeqNeverIssuedIsTheOldest (livelink_v12_output_test.cpp, around :1508-1560) uses q1+1000 and so does not hit the off-by-one. Only a buggy or hostile game can trigger this.

**Evidence.** cd /home/user/sonus-refute/scratch/final/review-livelink && ./client_seq. Output:
client_seq.cpp:61: FAILED: got.profile == 1u  (lhs: 2, rhs: 1)
q1=2; after OutputState(seq=q1+1, never issued): stored profile=2 seq=3 (doc: never-issued = oldest -> expect 1)
q2=3; WaitOutputState(q2) before any answer to q2: 1 (profile 2)

**Reproduction.** /home/user/sonus-refute/scratch/final/review-livelink/client_seq.cpp (a RawGame on a MemoryLink answers q1, then sends an OutputState with seq q1+1). Build it with build_harness.sh and run ./client_seq.

**Suggested fix.** Measure age from the last issued seq, e.g. `return (seqOut - 1u) - seq;` (adjusted for the wrap that skips 0). Then the last issued seq has age 0 and seq == seqOut wraps to the oldest. Add the q1+1 case to OutputStateOfASeqNeverIssuedIsTheOldest.

**Verifier (correctedClaim).** Confirmed as stated. NextSeq (livelink/src/client.cpp:202-205) returns seqOut++, so seqOut is always the next seq to be issued. AgeOf (client.cpp:208) is `seqOut - seq`, which makes that next, never-issued seq age 0, newer than the last issued seq (age 1). This contradicts the comment at client.cpp:206-207 ("at or after seqOut ... counts as the oldest"), client.hpp:251-252 and livelink-protocol.md §9.3 line 395 ("Client が出していない seq は一番古いとみなす"). The rule was decided in STATUS.md §5 item 4b and sent to this final pass. AgeOf itself came from the post-review fix a3d8ea9, so the per-package review never saw it. Effects: (1) an OutputState with seq == seqOut replaces the stored real answer (client.cpp:375). (2) The next QueryOutput gets that same seq, so WaitOutputState (client.cpp:749) returns true at once with the unrelated state before the game has answered. Only a game that breaks §9.3 line 350 ("OutputState の seq は QueryOutput の seq") can trigger it. server.cpp:701/707 always echo h.seq, so a correct game never does.

**Verifier (evidence).** Derivation: after the client issues q1, seqOut = q1+1. AgeOf(q1) = 1 and AgeOf(q1+1) = 0. The check `AgeOf(h.seq) <= AgeOf(outputStateSeq)` (client.cpp:375) is 0 <= 1, so the state is stored. After QueryOutput returns q2 = q1+1, seqOut = q1+2. The check at :749 is AgeOf(q1+1) = 1 <= AgeOf(q2) = 1, so it returns true.

Run 1, unpatched, my own rebuild of the reviewer's harness against /home/user/sonus-refute/wt/final/build at 9850c18 (`cd /home/user/sonus-refute/scratch/final/verify-livelink && ./build_harness.sh $PWD/client_seq.cpp $PWD/client_seq && ./client_seq`):
client_seq.cpp:61: FAILED: got.profile == 1u (lhs: 2, rhs: 1)
q1=2; after OutputState(seq=q1+1, never issued): stored profile=2 seq=3
q2=3; WaitOutputState(q2) before any answer to q2: 1 (profile 2)
The harness is sound: q2 == q1+1 shows nothing else took a seq in between, so q1+1 really was the next seq at the time it was sent.

Run 2: the existing test is blind to the bug. `build/livelink/test/livelink_v12_output_test --filter NeverIssued` gives OK, because it only uses q1+1000 and q1+2000 (livelink_v12_output_test.cpp:1540, :1549).

Run 3, the suggested fix, without touching the worktree: I copied client.cpp to scratch/final/verify-livelink/patched/ and changed only line 208 to `return (seqOut - 1u) - seq;`. I compiled it with the exact compile_commands flags (-Werror etc.), replaced client.cpp.o in a copy of libsonus_livelink.a, and relinked the test binaries. Results:
- client_seq: OK (stored profile=1 seq=2; WaitOutputState(q2) = 0)
- livelink_v12_output_test: 27/27 OK
- livelink_indep_v12_fuzz_test: 5/5 OK
- indep_v12_protocol 8/8, reply 3/3, cells 5/5, override 9/9 OK

Wrap check by derivation: after 0xFFFFFFFF is issued, seqOut is 0 and AgeOf(0xFFFFFFFF) = (0-1) - 0xFFFFFFFF = 0. After the next NextSeq (which skips 0 and returns 1), AgeOf(1) = 0 and AgeOf(0xFFFFFFFF) = 2. So ages stay in order with no special case for 0.

Not run: the tool/ tests that use the Client (preview.cpp, output_profile_router tests).

**Verifier (fixAdvice).** Smallest correct fix, verified above: in livelink/src/client.cpp:208 change AgeOf to `return (seqOut - 1u) - seq;`. Then the last issued seq has age 0 and every never-issued seq, including seqOut itself, wraps to a large age. The skip of 0 needs no extra adjustment. Update the comment at :206 from "1 = the last one" to "0 = the last one". In LivelinkV12Compat.OutputStateOfASeqNeverIssuedIsTheOldest, add the q1+1 case: send the real answer for q1, then a state with seq q1+1. Check that LatestOutputState still returns the real answer, and that WaitOutputState(q2) for the next QueryOutput does not return before q2 is answered.

Severity is minor and not higher. A misbehaving or hostile game can already put any content into a correctly-seq'd answer, so there is no security impact. The defect is that the code breaks the documented rule (client.hpp:251, protocol §9.3, the STATUS.md 4b decision) for exactly one seq value, which lets a protocol-violating game hide a real answer and cut WaitOutputState short.

A separate edge case that I did not run, so it is not part of this finding: a never-issued seq stored while nothing else is stored is kept by design ("nothing stored before: kept"). If the client later issues that same seq, WaitOutputState returns early. That needs the seq to be issued much later with no real answer in between.

## 観点: tooling（バンク 2.2・ビルドツール・ツールのコア: 09 の直し、古いバンク、11 の直しと 19d、プロジェクトの形式、Tela の画面）

### 確かめて問題が無かったこと

Everything below was run on gcc Debug against the prebuilt /home/user/sonus-refute/wt/final/build (9850c18), unless a line says otherwise. Harnesses are under /home/user/sonus-refute/scratch/final/review-tooling/.

(1) 09 fixes (b10ff97): build tool and checker do not depend on DAZ/FTZ.
- h1/float_classes.cpp sent 43 literals through bt::Build and bk::ParseBank for each of latencyOffsetMs, stageAmount and transitionMs, with MXCSR as saved and with 0x8040: +-0, +-double subnormals, the DBL_MIN boundaries, +-1e-300, float subnormals, half of FLT_TRUE_MIN on both sides of the tie, the FLT_MIN boundaries, every range bound and its next double, FLT_MAX, 1e39, +-1e400, +-1e-400 and -1. Result: `diffs=0` (h1/out.txt). Errors, accepted values and the bits written are identical with DAZ/FTZ off and on.
- h2 checked bank_check.hpp OutsideRangeNoDaz exhaustively over all 2^32 float bit patterns, for the 3 ranges, with DAZ off and on, against a bit-level reference: 0 mismatches. h2 also checked snd::buildtool::ToFloat against a reference: 90,018,108 doubles, 0 mismatches.

64-row limit before the duplicate scan.
- In a copy, the limit check was moved after the kindMask/duplicate loop of Checker::CheckOutputProfiles. bank_test then fails at bank/test/validate_test.cpp:431 for the case 'OPRF 65 rows, row 0 kindMask 0 and a duplicate id' (bank/test/corruption_cases.hpp:140-155). The checker reports col 1 row 0 where the case expects kNoCol/kNoRow. So such a test now exists. The copy was reverted, and cmp shows it identical to the worktree.

-0 stageAmount (and -0 for the other two members).
- The build and the check accept it and write 0x80000000, the same with DAZ off and on (h1).
- The editor writes "-0" for -0.0f, and the build gives back 0x80000000 (h4 NegZero row).
- Numerically -0 is inside [0,1], as bank-format.md says. Negative double subnormals such as -4.9e-324 and -1e-300 are refused, because the build checks the double.

(2) Old banks (h3/render.cpp, the C API on the null-device rig).
- Banks built by the 979a121 build tool render the same in the 979a121 runtime and in 9850c18: FNV 2ae5da6dcb9ea173 and 9628 nonzero samples over the 76800 frames after the plays start. Before that, the captures hold only zeros, and the silence differs in length by one period.
- A 2.2 bank with OPRF loads in the 979a121 runtime (state LOADED) and renders the same bits. It is not refused. That matches the design: bank-format.md:799 says '2.1 のランタイムは OPRF を未知のチャンクとして読み飛ばす', and so do STATUS.md:306 and FINAL.md:293. So it is not a defect.

(3) Tool core.
- 19d: see finding 2 (the mutation, the full-suite result and the targeted test).

(4) Project format (h4/roundtrip.cpp, run with DAZ off and on).
- Round trip of every new member: deviceKinds, transports, speakerLayouts, snapshot, spatial, latency, latencyOffsetMs, stage, stageAmount, transitionMs, priority. It covers bounds, subnormals, -0 and 0.1.
- Unknown members aaaUnknown and zzzUnknown are kept. Null members and missing members read as the defaults, and no-op setters do not dirty the document.
- load -> save -> load gives the same values, the canonical writer matches the saved text, and an edit followed by undo saves byte-identical files.
- The build of the saved project gives exactly the editor's bits.
- Saves with DAZ off and on are identical, except the random GUIDs of newly added objects.
- A project made at 979a121 (the sample project) loads, saves and builds. The 979a121 build tool refuses projects that contain outputProfile, as expected for a new kind.

(5) Tela UI, read only.
- Read every tool-core call in tool/ui/src/output_profiles_view.cpp, buses_view.cpp, app.cpp, profiler_view.cpp, tool/ui/include/snd/tool/ui/views.hpp, tool/app/main.cpp and tool/test/ui_buses_screen_test.cpp. Each call exists in the tool core with a matching signature: OutputProfileEditor setters and Get, AuditionRouter, DocBuild, LiveSync current()/registrationOrder/currentRevision, and LiveWritableColumn. No missing or mismatched call was found.
- UI paths compiled nowhere: the whole sonus_tool_ui library (tool/CMakeLists.txt:53-74, which find_package(Tela CONFIG REQUIRED) gates), so all of tool/ui/src/*.cpp. That includes the new 414-line output_profiles_view.cpp and the changed buses_view.cpp, app.cpp and profiler_view.cpp. Also tool/ui/include/snd/tool/ui/views.hpp, tool/app/main.cpp, and every ui_* test (tool/test/CMakeLists.txt:145-167), including the changed ui_buses_screen_test.cpp.
- Why: SND_BUILD_TOOL=OFF here (build/CMakeCache.txt:247), there is no Tela package, and CI builds no tool configuration (no SND_BUILD_TOOL in .github/workflows).

The worktree was never modified: `git status --porcelain` prints 0 lines.

### 確かめていないこと

- The Tela UI was not compiled or run, because no Tela package is available. The signature check is by reading only.
- My harnesses ran only on gcc Debug. Not run: clang, ASan/UBSan, TSan and Release.
- The h5 test was not run under the sanitizers.
- Not checked: core's publication of a -0 stageAmount as -0 in snd_output_profile_state (STATUS.md, note after the d0c4898 fix). It is outside the bank/buildtool/tool lens. Bank and build-tool handling were checked.
- Not checked: Apple and Windows sources.
- 1e-400 and -1e-400 give 'must be a finite number' in the build tool. That is old behaviour of the JSON number parser, outside the diff, so it is not reported.
- The 979a121 runtime loading a 2.2 bank is by design (it skips OPRF), so it is not reported.
- 0 findings were dropped; 2 reported.
- No memory notes were used.
- Scratch paths: harnesses h1 to h6 and copy/ (mutation reverted) are under /home/user/sonus-refute/scratch/final/review-tooling/. The mutated build is in copy-build/, and the logs are mutB-build.log and mutB-ctest.log.

### 指摘 tooling-1: editor-6 fix is incomplete: a float member that the build refuses for range, but whose float value is in range, still counts as 'the same', so the setter does nothing and the build stays broken

- 重さ（指摘した側）: minor
- 場所: `tool/src/output_profile_editor.cpp`:84
- 反証の側の判定: confirmed、重さ minor

**Claim.** BuildFloat (tool/src/output_profile_editor.cpp:81-88) returns NaN only for a non-number or a non-finite number, then converts with ToFloat. The build's ReadNumber (buildtool/src/output_profile_emit.cpp:102-117) also checks the range on the double, before narrowing ('checked as a double, before narrowing to float'). The result is a gap. Some JSON numbers are just outside the range as doubles but round to an in-range float: stageAmount 1.0000000000000002 (which 0.1+0.2+0.7 produces), latencyOffsetMs +-1000.0000000000001, transitionMs 10000.000000000002, and stageAmount -1e-300. The build refuses each of them. The editor reads them as 1.0f / +-1000f / 10000f / -0f. SetFloat (:256-261) and SetTransitionMs (:304) then see the same bits and return true. They file no undo step, leave the document clean and keep the refused literal, so the build still fails. Get() also shows the in-range value. This breaks the rule of the editor-6 decision, 「同じ値か」の判断を、ビルドの読みに合わせる (STATUS.md:597), which BuildFloat's own comment claims to follow ('as the build reads it (ReadNumber ...)'). It also breaks the editor-6 test's promise 'After each set the document builds' (tool/test/output_profile_values_test.cpp:242-244). That test covers only +-1e400.

**Evidence.** Ran /home/user/sonus-refute/scratch/final/review-tooling/h6/refused_same_float (output in h6/out.txt), linked against the prebuilt /home/user/sonus-refute/wt/final/build libraries (9850c18). Results:
- stageAmount 1.0000000000000002: editor shows 3f800000; Set(1) -> 1, dirty 0; the file still reads 1.0000000000000002. The build fails before and after with '"stageAmount" must be in [0, 1] (got 1.0000000000000002)'.
- latencyOffsetMs 1000.0000000000001 and -1000.0000000000001: same pattern ('must be in [-1000, 1000]').
- transitionMs 10000.000000000002: same pattern ('must be in [0, 10000]').
- stageAmount -1e-300: editor shows 80000000; Set(-0) -> 1, dirty 0; the build still fails.
- Control, stageAmount 5: Set(1) -> 1, dirty 1, the file is rewritten to 1, and the build succeeds ('(built)').
Summary line: 'setter returned true but the build still fails: 5 case(s)'. The code path is the comparison of output_profile_editor.cpp:259 (cur = BuildFloat) and :260 (SameFloat -> return true), and :304 for transitionMs. The range is checked only at output_profile_emit.cpp:113 (OutsideRange(x, lo, hi) on the double).

**Reproduction.** cd /home/user/sonus-refute/scratch/final/review-tooling/h6 && ./refused_same_float /home/user/sonus-refute/scratch/final/review-tooling/h4/work/off/in /home/user/sonus-refute/scratch/final/review-tooling/h6/work   (source: /home/user/sonus-refute/scratch/final/review-tooling/h6/refused_same_float.cpp; compiled with g++ -std=c++20 against the worktree headers and /home/user/sonus-refute/wt/final/build/*.a, the same link set as h4/roundtrip)

**Suggested fix.** Make BuildFloat take the member's bounds and return NaN when the double is outside them, judged the way ReadNumber judges it: OutsideRange on the double at buildtool/src/output_profile_emit.cpp:93-113. Better still, expose that helper from the build tool and call it, so there is no second copy. The setter then rewrites the member in canonical form. Extend MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame (tool/test/output_profile_values_test.cpp:245) with 1.0000000000000002, +-1000.0000000000001, 10000.000000000002 and -1e-300. Each case sets the in-range float and checks one step and a successful build.

**Verifier (correctedClaim).** The finding holds as stated, with two small corrections to how it is framed.

The defect: BuildFloat (tool/src/output_profile_editor.cpp:84-88) returns NaN only when the member is not a number or not finite. The build's ReadNumber (buildtool/src/output_profile_emit.cpp:103-119) also refuses a finite double outside [lo, hi] at :113, before it narrows the value with ToFloat at :118. So a literal just past a bound reads in the editor as an in-range float when it rounds onto the bound, or onto -0 for a tiny negative. The literal can be up to half a float ulp past the bound, not only one double ulp: 1000.00003 behaves the same as 1000.0000000000001. SetFloat (:257-262, the comparison at :260) and SetTransitionMs (:304) then call the member "the same", return true, file no step, leave the document clean and keep the literal the build refuses. The build stays broken. Get shows the narrowed in-range value, while it shows NaN for the non-finite literals the build also refuses.

This goes against the headline of the editor-6 decision, 「同じ値か」の判断を、ビルドの読みに合わせる (STATUS.md:597). The decision's sub-bullet names only 有限でないもの・読めないもの. That sub-bullet is a list of cases, not a decision that out-of-range literals count as the same, and no report or STATUS entry records such a decision. It also goes against the header's rule (output_profile_editor.hpp:14-15, 'a value the editor takes is one the build takes'). The original editor-6 fix advice said 'a member the build refuses is never "same"'.

Corrections:
(1) The test comment 'After each set the document builds' (tool/test/output_profile_values_test.cpp:242-244) is only about that test's own cases, and those pass. What the finding shows there is a missing test, not a broken test.
(2) For the tiny negatives (-1e-300 reads as -0f), only Set(-0.0f) is a silent no-op. Set(+0) rewrites the member and the build passes. The cases that matter in practice are the bounds: stageAmount 1 (also its default), latencyOffsetMs ±1000 and transitionMs 10000.

**Verifier (evidence).** Code read at 9850c18. libsonus_tool.a (09:16) and libsonus_buildtool.a (09:15) were built after the sources (09:10).
- output_profile_editor.cpp:84-88: `if (!v.IsNumber() || !v.AsDouble(&d) || !std::isfinite(d)) return std::nanf(""); return AsFloat(d);` There is no range test.
- output_profile_emit.cpp:113: `if (OutsideRange(x, lo, hi))` refuses on the double. :118 `*out = ToFloat(x)`.
- The document layer would not block the fix. JsonSameMeaning (tool/src/document.cpp:417-423) compares the strtod doubles and the sign, so "1.0000000000000002" vs "1" and "-1e-300" vs "-0" count as different, and SetDefaulted (:1244-1250) writes.

Ran my own harness, separate from the reviewer's. It uses the in-memory rig of the in-tree editor-6 test (ProfileFiles, LoadProfiles, BuildDocument). Source: /home/user/sonus-refute/scratch/final/verify-tooling/refused_float_test.cpp. It was compiled with the exact flags of tool_output_profile_values_test and linked with that test's link set from /home/user/sonus-refute/wt/final/build. Command: `cd /home/user/sonus-refute/scratch/final/verify-tooling && ./refused_float_test` (output in run1.txt):
- stageAmount 1.0000000000000002: build ERR, Get 3f800000, Set(1)=1, steps +0, dirty 0->0, text kept, build still '"stageAmount" must be in [0, 1] (got 1.0000000000000002)'.
- latencyOffsetMs 1000.0000000000001, -1000.0000000000001 and 1000.00003: Get 447a0000 / c47a0000, Set(±1000)=1, +0 steps, not dirty, still '"latencyOffsetMs" must be in [-1000, 1000]'.
- transitionMs 10000.000000000002: Get 461c4000, Set(10000)=1, +0 steps, still refused.
- transitionMs and stageAmount -1e-300: Set(-0)=1, +0 steps, still refused. Set(+0)=1, +1 step, text '0', build ok.
- Controls:
  - stageAmount 1.0000001 reads 3f800001; Set(1) gives +1 step and the build passes.
  - stageAmount 5: Set(1) gives +1 step and the build passes.
  - stageAmount 0.99999999999999999 parses to exactly 1; the build accepts it and Set(1) is a correct no-op.
- Summary line: 'refused before, setter true, still refused after: 7'.

Also re-ran the reviewer's binary with a work directory in my own scratch: `/home/user/sonus-refute/scratch/final/review-tooling/h6/refused_same_float .../review-tooling/h4/work/off/in /home/user/sonus-refute/scratch/final/verify-tooling/h6work`. Exit 1. The output is byte-identical to the reviewer's h6/out.txt ('setter returned true but the build still fails: 5 case(s)').

Nothing in the tests covers it: grep finds none of these literals in tool/test or buildtool/test. STATUS.md:681/712 and WP-11.md:874 record only mutant N5 (removing isfinite, not visible from outside). Neither records nor decides this range gap.

Not run: the Release build (build-rel), clang, the sanitizers. The logic is a deterministic comparison of doubles and does not depend on FTZ/DAZ for these normal values.

Severity: minor, as the reviewer said. The failure needs a hand-edited or generated file with a literal within half a float ulp past a bound. The build names the error clearly. Setting another value and then the wanted one works around it. No data is corrupted.

**Verifier (fixAdvice).** Smallest correct fix: make the editor's reading refuse exactly what ReadNumber refuses.
- Expose the build's double range test, `OutsideRange(double x, double lo, double hi)` (output_profile_emit.cpp:93-101), from a buildtool public header. It could sit next to ToFloat in snd/buildtool/float_conversion.hpp, the same way ToFloat was exposed under editor-3. Change no behaviour and keep every buildtool test passing.
- Give BuildFloat the member's bounds and return NaN when `OutsideRange(d, lo, hi)`. Take the bounds from the same place as OffsetOk/AmountOk/TransitionOk (chk::kMaxLatencyOffsetMs, 0..1, chk::kMaxTransitionMs), with no second copy of them.
- Pass the bounds at the three call sites: SetFloat :259 (latencyOffsetMs, stageAmount), SetTransitionMs :304, and Get :366-369. Get then shows NaN for a refused member, as it already does for ±1e400.
- No Erase+Set step is needed. JsonSameMeaning compares by double value and sign, so SetDefaulted/Set rewrites the literal in one step.
- Tests: extend MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame (tool/test/output_profile_values_test.cpp:245). Add:
  - stageAmount 1.0000000000000002, set 1
  - latencyOffsetMs ±1000.0000000000001 and 1000.00003, set ±1000
  - transitionMs 10000.000000000002, set 10000
  - stageAmount -1e-300, set -0.0f
  For each, check one undo step, the canonical text, and BuildDocument(doc).ok. Keep a control: 0.99999999999999999 with Set(1) stays a no-op, because the build accepts it as exactly 1.

### 指摘 tooling-2: The 19d line in AuditionRouter::Refresh has no test: reverting it survives the whole tool-core suite, although the change is observable

- 重さ（指摘した側）: minor
- 場所: `tool/src/preview.cpp`:391
- 反証の側の判定: confirmed、重さ minor

**Claim.** The mutation replaces `lastQuery_ = seq;  // 0 (not sent) ... (19d)` at tool/src/preview.cpp:391 with the pre-19d form `if (seq != 0u) lastQuery_ = seq;`. The whole tool-core suite still passes. The change is observable when the send queue has room for the OverrideOutput (40 bytes) but not for the barrier ReadCell (64) or the QueryOutput (16). In that case SendBarrier fails, so barrier_ = 0 (:389) and QueryOutput returns 0. The mutated line keeps the seq of a query sent before the command. Tick then computes answered = true from that stale OutputState, and `shown` holds (:491-494) when the stale state looks applied (LIVE_OVERRIDE, the same device, still). So the refresh ends on an answer that predates the command. preview.hpp and the 19d rule say this must not happen. STATUS.md:703 already records the gap as 'not tested alone' and passes it to this review. The 19d tests (a) and (b) (tool/test/output_profile_router_test.cpp:976, :1015) cover the Tick lines and the case where the barrier is sent and the query is not. Neither covers this line.

**Evidence.** Mutation, in a copy only (/home/user/sonus-refute/scratch/final/review-tooling/copy/tool/src/preview.cpp:391), built in /home/user/sonus-refute/scratch/final/review-tooling/copy-build (1347/1347, -j2). `ctest -R '^tool_' -j2` gives '100% tests passed, 0 tests failed out of 82'. 3 tests are Disabled by CMake in both trees: tool_indep_s7_live_defects_test, tool_indep_s7_live_hang_test, tool_indep_s7_defects_test. The suite took 55.23 s and its log is mutB-ctest.log. So the mutation survives. Targeted test: /home/user/sonus-refute/scratch/final/review-tooling/h5/refresh_line_test.cpp. It handshakes livelink 1.2 over a 16 KiB MemoryLink and has the game answer the first query with s0 (LIVE_OVERRIDE, headphones, still, profile 0x1111). It fills the client's send queue (1048576 bytes measured) so that exactly 40 bytes stay free, then calls router.SetOutputDevice(headphones, 0) and ticks twice. Under the CI condition (setpriv ... taskset -c 0):
- Unmodified 9850c18 libraries (rl-final): PASS 20/20.
- Mutated libraries (rl-mutated): FAIL 10/10 with 'refresh_line_test.cpp:133: FAILED: router.refreshing()  the refresh ended on the answer to a query sent before the command'.
The mutation was reverted afterwards: cmp shows the copy's preview.cpp is identical to the worktree's, and `git status --porcelain` in the worktree prints 0 lines.

**Reproduction.** Run under the CI condition: /home/user/sonus-refute/scratch/final/review-tooling/h5/rl-final passes, /home/user/sonus-refute/scratch/final/review-tooling/h5/rl-mutated fails. Both come from the same refresh_line_test.o, compiled with the flags of tool_output_profile_router_test (build.ninja) and linked with the same library list against wt/final/build and copy-build respectively. The full-suite run is /home/user/sonus-refute/scratch/final/review-tooling/mutB-ctest.log.

**Suggested fix.** Add the h5 case to tool/test/output_profile_router_test.cpp as a third 19d test. It can reuse that file's Handshake12 / RawDesc / Drain / FillSendQueue helpers. Measure the queue, leave exactly sizeof(frame header)+sizeof(OverrideOutput) = 40 bytes free, call SetOutputDevice and check refreshing() after two Ticks, with an older answered state that looks applied. Mark it '19d (c): the Refresh line'. It passes today and fails with `if (seq != 0u)` restored.

**Verifier (correctedClaim).** The finding holds. No test in the tool-core set catches a revert of the 19d line in AuditionRouter::Refresh (tool/src/preview.cpp:391, `lastQuery_ = seq;`) to `if (seq != 0u) lastQuery_ = seq;`.

The two forms only behave differently in one case: the OverrideOutput (40 B on the wire) is queued, but then neither the barrier ReadCell (64 B) nor the QueryOutput (16 B) fits. That means less than 16 B are free after the command. When the barrier is sent, Tick overwrites lastQuery_ after the barrier (:481), so the line has no effect there.

In that case the reverted line keeps the seq of a query that was already answered. WaitOutputState(stale seq) returns that older state (client.cpp:744-751, AgeOf). If that state looks applied, `shown` (:488-491) ends the refresh on an answer that predates the command. That breaks preview.hpp:225-227 ("an older answer is never taken for it").

One small inaccuracy in the finding: in test 19d (b), the query sent by Refresh is sent. The query that cannot be sent is Tick's query after the barrier. This does not change the conclusion.

The suggested fix is right in substance, but the setup as written races the client I/O thread (see fixAdvice).

**Verifier (evidence).** All of this was run independently. Nothing was reused from review-tooling except its two prebuilt binaries, which were run as a cross-check. The worktree is still clean: `git status --porcelain` prints 0 lines at 9850c18.

1. Mutation, made without a full copy build:
   - Copied tool/src/preview.cpp to /home/user/sonus-refute/scratch/final/verify-tooling/{orig,mut}/ and changed line 391 in mut. The comment `lastQuery_ = seq;  // 0 (not sent)` appears 5 times in orig and 4 in mut, so only the Refresh line changed.
   - Compiled both with the exact flags from build.ninja:19738.
   - The disassembly of Refresh in my orig object matches the member in wt/final/build/tool/libsonus_tool.a. The mut object adds `cmpl $0x0,-0x2c(%rbp); je`.
   - Replaced preview.cpp.o in copies of libsonus_tool.a and relinked all 52 executables that link sonus_tool (51 tool_* binaries plus sonus-replay), using their build.ninja link lines (scripts/relink.py).

2. Suite run (scripts/runall.py):
   - Ran every enabled `^tool_` ctest entry from `ctest --show-only=json-v1`, with the same filters, at -j2.
   - Control: 78/82 passed. Mutant: 78/82 passed. The failing entries are the same in both.
   - The 4 that fail are sonus-replay CLI entries reading report directories that do not exist from my scratch cwd. `nm sonus-replay | grep -c AuditionRouter` gives 0, so they cannot see this line.
   - In the mutant, OutputProfileEditor.AFailedFirstQueryOfANewSession… and AQueryLostAfterTheBarrier… report OK, and tool_indep_output_profile_router_test reports '6 test(s) run, 0 failed'. So the mutation survives (logs: verify-tooling/mut-run.log and orig-run.log).

3. Targeted test, my own (h/refresh_line_verify.cpp): same scenario, plus a game-side check of the precondition and a timing of the next query. Under `setpriv … taskset -c 0`:
   - When the precondition held, the control ran 13/13 with refreshing()=1. Game side: the router's OverrideOutput (enable 1) was the last frame (index 16386 of 16387), with 0 barrier ReadCells (runtime id 0) and 0 QueryOutputs after it.
   - When the precondition held, the mutant ran 11/11 with 'FAILED: stillRefreshing … refresh ended on the answer to a query sent before the command'.
   - After the queue drained, the next query reached the game after 0–5 ms with the fix and 378–387 ms with the mutation (it waits for the periodic kPeriodMs = 500).

4. The reviewer's binaries: rl-final passed 15/15 and rl-mutated failed 15/15 (refresh_line_test.cpp:133). gdb shows they differ exactly at line 391.

5. STATUS.md:703 and :710 record that the Refresh line has no test of its own and leave it to this pass.

Race in the proposed setup: the client I/O thread wakes every 5 ms (pollMs = 5, client.hpp:70) and pumps the bulk queue into the 16 KiB MemoryLink (client.cpp:516-517). In 30 runs of my harness:
   - 2 runs measured 1064960 vs 1048576 bytes (the link took 16 KiB during one fill).
   - In 2 runs the barrier and the query went out after the command, so the line was not exercised.

Severity: minor. The code at 9850c18 is correct; what is missing is a regression test for one line of an accepted fix. The product effect of a regression would be small:
   - It needs the send queue to have fewer than 16 B free after the command.
   - refreshing() is only read by tests (preview.hpp:228).
   - The UI shows LatestOutputState, which still catches up at the next periodic query (≤500 ms).

**Verifier (fixAdvice).** Add a third 19d test to tool/test/output_profile_router_test.cpp, '19d (c): the Refresh line'. It reuses Handshake12, RawDesc, Drain and StateFor. The game answers the first query with an applied-looking state (LIVE_OVERRIDE, headphones, still). Fill the queue so that exactly 40 B stay free, call SetOutputDevice(device, 0), Tick twice, and check refreshing().

Do not copy the h5 setup as it is: it races the client I/O thread. Make the precondition deterministic instead:
- Record `conn.client()->Stats().framesOut` before SetOutputDevice. Accept the attempt only if the difference is exactly 1, meaning only the OverrideOutput was queued and the barrier and the query were refused.
- Treat a short refill as "precondition not met" rather than an SND_REQUIRE failure.
- Rerun the whole setup on a fresh MemoryLink, Connection and router (at most 10 tries) until the precondition holds. SND_REQUIRE that one try succeeded, then SND_CHECK refreshing().

I prototyped this in /home/user/sonus-refute/scratch/final/verify-tooling/h/refresh_line_guarded.cpp. Under the CI condition the control passed 15/15 (3 runs needed a 2nd or 3rd try) and the mutant failed 15/15.

No production code change is needed.

## 観点: rules（決まり: テストの削除や弱め、DISABLED と SKIP、CI、外のコードやデータ、モデル名、wip/、praesidium.json、最後の報告の事実）

### 確かめて問題が無かったこと

All by reading, or by running commands in /home/user/sonus-refute/wt/final (9850c18). Scratch files are in /home/user/sonus-refute/scratch/final/review-rules/.

TESTS
- I read every '-' line in test files that existed at 979a121 (`git diff 979a121 9850c18`; numchange.py output in numchange.txt). Each one is a planned update:
  - minor version 1→2 (including live_sync_test.cpp:45 and profiler_streams_test.cpp:73, commit 0a56714);
  - unknown type ids moved to 0x001F/0x010E;
  - LiveOverride kind 3→4;
  - Output record of 40 bytes and the new config sizes;
  - the SNPV inversion named by the WP-11 brief;
  - runtime_compare_test float loops rewritten as equivalent while loops (49567ba, report line 482);
  - the replay_test.cpp:291-292 exceptions doppler_factor and speed_of_sound. These names were not in ConfigText at 979a121 (base recording_report.hpp:102-106), so no existing check was loosened.
- Three test names left the history, and each was replaced by a stronger test: OneThreeFunctionsAreStubs became OneThreeFunctionsRefuseNull; StubsReturnNotImplemented became ProfileFunctionsOnEveryAcceptedLayout; PositiveSubnormalsAreKeptBitForBit was renamed and strengthened.
- Numeric loosenings appear only in the task's own new tests (998e5b2, ea0b26c, 1787cbf), and each is recorded in STATUS.
- New TIMEOUTs are only on new tests.
- DISABLED tests: buildtool_indep_s7_defects_test and the three tool s7 binaries. All exist at 979a121 and are run per case, as the report says.
- SKIP_RETURN_CODE 77 is set on platform_alsa_test, platform_device_play_test and platform_indep_alsa_test (platform/test/CMakeLists.txt:41, 51, 98). Only device_play skips here. CI installs libasound2-dev, so the null PCM is available there.
- core_render_baseline_test, its goldens, and the dsp goldens are unchanged since they were added, and they pass.

CI
- .github/workflows/ci.yml differs from base only by `submodules: true`. It has five jobs (gcc-debug, clang-debug, asan-ubsan, tsan, no-opus) on ubuntu-24.04. Four use gcc-14 and one uses clang. Tests run with `ctest -j4`. The tool core is not built. Report lines 146-148 say this correctly and do not claim CI passed for the final code.

EXTERNAL CODE AND DATA
- No Copyright, License or "adapted from" text.
- The only URL is developer.android.com, for Android constants marked UNVERIFIED.
- Binary files are goldens generated in the tree.
- The output_stage presets are design values.

DEVICE KINDS
- The device-kind mapping does not guess kinds. In device_kind.cpp:263-292, an unknown form factor falls to the jack, handset gives unknown, and Bluetooth without a form gives the generic BLUETOOTH kind. Enumerator names carry UNVERIFIED.

MODEL NAMES
- No model names in code, docs, tools or prompts JSON.
- Commit messages contain only the allowed Co-Authored-By trailers (two kinds, 342 and 18 commits; each is the one its session's instructions set).
- "Opus" in the report means the codec.

HANDOFF AND PRAESIDIUM
- spec/handoff/device-adaptive-audio/ is present. No wip patch is left.
- praesidium.json has 197 units, with no duplicates and no missing files.
- All 155 changed translation units have a unit, except ios_audio_session.mm (Objective-C++, documented). buildtool/test/buildtool_test.cpp is registered but unchanged, which is harmless.
- Praesidium ran and returned status error after 2931 ms (the known Tela case).
- Frozen headers have 10 changed lines, matching the report.

FACTS FOR THE FINAL REPORT
- UNVERIFIED( count with the report's grep: 33 now, 36 after the three marks in finding 3.
- Registered tests (ctest -N, earlier in this review):
  - tool-core Debug build: 444 registered, 4 disabled, denominator 440;
  - Release build without the tool: 359 registered, 1 disabled, denominator 358;
  - both match report section 3.
- Behaviours changed since 979a121 that section 2 must carry: the list in finding 1, plus the tool items in finding 2 (SNPV live support; ConfigText's extra lines refused by an older tool). W5 (row 136) and the DAZ rows are already present.
- Code is identical between 2cf6b7c and 9850c18 (only README.md and spec changed). The report's 315 changed / 177 added files are correct for 2cf6b7c; at 9850c18 the figures are 316 / 178.

### 確かめていないこと

NOT RUN
- The no-opus configuration and any gcc-14 build. Locally only gcc-13 and clang-18 exist.
- CI for the final code. The last recorded CI run is fdcedb8 with 352 tests (STATUS.md:1079-1096). The 11 and 12 changes and the final 358/440 counts have not been through CI yet; that is the pending final step.
- Apple (no SDK), MSVC and clang-cl builds, Tela, and real devices.
- The whole suite. I ran only single test binaries, as allowed. I did not re-run ctest -N in the worktree build directories after compaction, to avoid writing into them; the counts come from the earlier read-only run.

NOT VERIFIED
- The pinna table against the paper. escholarship.org is not in this session's allowed network domains (WebFetch failed with ENOTFOUND). To check it, the user would need to allow that host in the environment's network settings, or the owner checks by hand.

OUT OF THIS LENS
- core_fx and parallel-load timing.

DROPPED OBSERVATIONS
- Nothing was dropped for the 8-finding limit.
- Three low-value observations were left out as findings:
  - the possible exit-77 skip of the ALSA tests (the null PCM is present in CI);
  - the harmless extra praesidium unit buildtool/test/buildtool_test.cpp;
  - the 315/177 file counts being for 2cf6b7c rather than 9850c18.

MEMORY
- No memory notes were used.
- Possibly worth saving (learned in this session): escholarship.org is blocked by this environment's network allowlist.

### 指摘 rules-1: Acceptance report 6.3 and 2.3 leave out 979a121 behaviour changes that old games can see

- 重さ（指摘した側）: major
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:380
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Section 6.3 (「既存のゲームで変わること」, lines 380-387) says pre-1.3 games change in only three ways: latency values, memory, and the 384-byte layout. That list is incomplete. The platform glue now changes which on_error notices a pre-1.3 game receives, and adds new CHANGED sources and a render-thread store read. Section 2.3 row 115 (「979a121 から変えた動き（03）」) lists only three items: iOS reason 7 with a channel change, R-5, and register-before-read. STATUS.md:501 says the fix-1 items at STATUS.md:496-500 are 「どれも 979a121 から変えた動きなので、最後の報告…に入れる」. Row 114 describes the lost-state rule but does not mark it as a change from 979a121. This breaks the owner's rule 未実装・未確認を完了と書かない, because the compatibility statement reads as complete.

**Evidence.** Old games receive every LOST as on_error. compose.cpp:233 `f.lost.fetch_add`, and compose.cpp:594-602 DeliverDeviceErrors (commented "unchanged since 1.2") calls `on_error(SND_ERR_NO_DEVICE, SND_DEVICE_EVENT_LOST)` once per LOST.

At base, `git show 979a121:platform/src/apple/coreaudio_output_device.cpp` line 424 runs `if (want != 0u && want != clientChannels_) ApplyChannelsAndAnnounce(want)` for any reason, which switches channels and posts CHANGED. Otherwise it posts RouteChangeEvent, which gives LOST for reason 7 even while media services are lost.

Now endpoint_logic.hpp:133-138 orders the checks as `if (mediaLost) return Ignore; if (IosRouteChangeIsLost(reason)) return LostOnly; if (channelsDiffer || unitFailed) return Reinit;`. So iOS reason 7 with a channel change now produces an on_error that did not happen before. iOS reason 7 while media services are lost no longer produces the on_error it produced at 979a121.

New CHANGED sources:
- At base, wasapi_notification_client.cpp:57-61 OnPropertyValueChanged was a no-op. Now lines 58-66 set a pending flag, and wasapi_output_device.cpp:445-457 re-reads the property store on the device/render thread and posts CHANGED.
- macOS adds DataSource and PreferredChannelLayout listeners. `git grep DataSource 979a121 -- platform` finds nothing.
- An iOS port change with the same format now gives CHANGED (endpoint_logic.hpp:78-83). At base, `differs` was the format only.

`grep -n "979a121 から変えた" device-adaptive-audio.md` finds only rows 115 and 136.

**Reproduction.** none (by reading). Commands: `git show 979a121:platform/src/apple/coreaudio_output_device.cpp | sed -n 415,435p`; `sed -n 130,140p platform/src/apple/endpoint_logic.hpp`; `sed -n 594,603p api/compose/compose.cpp`; `sed -n 380,388p spec/interface/acceptance/device-adaptive-audio.md`; `sed -n 494,501p spec/handoff/device-adaptive-audio/STATUS.md`

**Suggested fix.** Add these changes from 979a121 to 2.3 (mark them as 979a121 changes, and say what the owner can change) and to 6.3 (pre-1.3 games):
(1) iOS: reason 7 with a channel change gives LOST, so a new on_error(SND_ERR_NO_DEVICE), and the channels are not switched.
(2) iOS: while media services are lost, a route change of any reason posts nothing and publishes nothing. Reason 7 previously gave LOST/on_error; reasons 1/2/4/8 and channel switches previously gave CHANGED.
(3) iOS: after a failed Reconfigure, a same-channel route change re-initialises the unit, where it previously gave CHANGED without re-initialising.
(4) macOS: the format branch posts no CHANGED while lost (STATUS:496); R-5.
(5) macOS: after a failed Reconfigure, a same-channel default change re-initialises (STATUS:497).
(6) macOS: listeners are registered before the read (apple-2).
(7) New CHANGED sources: WASAPI OnPropertyValueChanged on 4 keys, macOS DataSource and PreferredChannelLayout, iOS same-format port change.
(8) The WASAPI property-store re-read runs on the device/render thread for every game (row 133 has it, 6.3 does not).

**Verifier (correctedClaim).** Narrower claim that holds. Two parts of the acceptance report leave out Apple-glue behaviour changes from 979a121. Some of them change what every game sees, including games built before 1.3.

Part 1: 2.3 row 115 is incomplete.
- Row 115 is headed 「979a121 から変えた動き（03）」. It lists three items: reason 7 with a channel change, R-5, and registering the listeners before the read.
- The WP-03 fixer listed more changes from 979a121 (reports/WP-03.md:674-687), and STATUS.md:501 says they all go into the final report. Three of them are not marked as changes from 979a121 anywhere in the report, and the owner is not offered 「戻す」 for them:
  - (a) macOS: the format branch no longer posts CHANGED while the device is lost.
  - (b) iOS: while the media services are lost, a route change posts nothing and publishes nothing. At 979a121 it posted CHANGED for reasons 1, 2, 4 and 8 and for a channel switch, and LOST for reason 7 (and for a failed switch). Each such LOST reaches the game as an on_error.
  - (c) macOS (following the default) and iOS: after a failed Reconfigure, a default or route change with the same channel count now re-initialises the unit. Success gives CHANGED and the sound restarts. Failure gives another LOST, so another on_error. At 979a121 it posted CHANGED and left the unit stopped.
- Row 114 states the new rule, but it marks only 「iOS は媒体のサービスを失うたびに LOST」 as 979a121 と同じ, and its last column is 「—」.

Part 2: 6.3 says nothing about the OS backends.
- compose delivers every LOST to on_error whatever the header version: compose.cpp:232-236 counts it, and DeliverDeviceErrors at :594-603 calls on_error.
- So reason 7 with a channel change, item (b) and item (c) change on_error(SND_ERR_NO_DEVICE) delivery for games built before 1.3 on iOS and macOS. Item (c) also changes whether the sound comes back.
- The 3-item list in 6.3 (「それでも変わること」) therefore reads as more complete than it is.

Not upheld:
- Suggested item (7), the new CHANGED sources. They are the designed feature: WP-03 brief lines 70-80, 117-135 and 158-163. They are not a deviation. A game built before 1.3 sees a CHANGED only through the latency in snd_timing, which 6.3 item 1 already covers: RefreshDeviceInfo sets SetOutputLatency, and OnDeviceInfoChanged → SetOutputDevice has no audible effect in mode OFF. The WASAPI property re-read does not touch the latency at all, so such a game cannot see it.
- Suggested item (8). It is already in row 133 and in 6.1 (line 344, 未確認). Adding it to 6.3 is optional.
- The claim that the omission breaks 未実装・未確認を完了と書かない. Nothing unimplemented or unverified is called complete. This is an incomplete list of changes.
- The grep detail. `grep "979a121 から変えた"` matches only line 115. Line 136 is worded 「979a121 からの動きを変えた」.

**Verifier (evidence).** Everything was checked in /home/user/sonus-refute/wt/final at 9850c18.

1. The code claims hold (read):
- Base iOS route branch (`git show 979a121:platform/src/apple/coreaudio_output_device.cpp`): lines 416-435 ignore lost_. When the wanted channel count differs, the code calls ApplyChannelsAndAnnounce (216-237), which posts CHANGED, or LOST if Reconfigure fails. Otherwise it posts RouteChangeEvent(reason, differs), which is LOST for reason 7 (stream_policy.cpp:132-144).
- Base media-lost handling (374-377): sets lost_ and posts LOST.
- Base Reconfigure (203-214): on failure it leaves the unit stopped and uninitialised.
- Base macOS default branch (446-448): `lost_ = false`, then ApplyChannelsAndAnnounce, which for the same channel count is RefreshRoute + CHANGED with no restart.
- Base format branch (473-477): posts CHANGED on a period or rate change regardless of lost_.
- Head: endpoint_logic.hpp:133-139 orders the checks Ignore (media lost), then LostOnly (reason 7), then Reinit (channels differ or the unit failed), then Refresh. The glue follows it at coreaudio_output_device.cpp:446-464, the macOS plan at :470-529, and the format branch at :518-523 (MacEventPlan::FormatPostsChanged needs !lost).
- PostEvent (platform_output_device.cpp) does not drop duplicate events, at base or at head.
- compose.cpp:232-236 counts every LOST, and DeliverDeviceErrors at :594-603 calls on_error once per LOST for every game that installed on_error. At 979a121 (compose.cpp:186-191) CHANGED was ignored.

2. RAN: /home/user/sonus-refute/scratch/final/verify-rules/ios_route_diff.cpp.
- What it does: compiles the head endpoint_logic.hpp against build/platform/libsonus_platform.a. It compares that with the base iOS route logic, which I rewrote by hand from the lines in point 1 (the base code itself was not compiled). It covers reasons 0-8, the lost states, channel change, port change, format change and whether Reconfigure succeeds.
- Command: `./ios_route_diff | grep -v rows | sed ... | sort | uniq -c`
- Output:

      4 ml=0 uf=0 base=CHANGED head=LOST
      8 ml=0 uf=0 base=none head=CHANGED
     28 ml=0 uf=1 base=CHANGED head=LOST
      8 ml=0 uf=1 base=none head=CHANGED
      8 ml=0 uf=1 base=none head=LOST
     84 ml=1 uf=0 base=CHANGED head=none
     44 ml=1 uf=0 base=LOST head=none

  (ml = media services lost, uf = an earlier Reconfigure failed.)
- Reading the output:
  - The 4 rows CHANGED→LOST are reason 7 with a channel change.
  - The 44 rows LOST→none include reason 7 while the media services are lost.
  - In the 36 rows CHANGED/none→LOST after a failed Reconfigure, the re-initialisation fails, which posts LOST again.
  - Every head LOST that base did not post becomes one more on_error(SND_ERR_NO_DEVICE).

3. Where the report and the documents stand:
- acceptance device-adaptive-audio.md:115 has only the three items.
- :114 marks only the repeated LOST as 979a121 と同じ, and its last column is 「—」.
- :380-387 (6.3) has the three items from FINAL 1.6.
- reports/WP-03.md:674-687 lists the five changes from 979a121.
- STATUS.md:496-501 ends 「どれも 979a121 から変えた動きなので、最後の報告…に入れる」.
- The WP-12 brief (wp/WP-12-docs-acceptance.md:131) defines 6.3 as exactly the three FINAL 1.6 items. It was written before the WP-03 fix, so following it explains 6.3 but does not satisfy STATUS.md:501.

4. Severity: minor, not major.
- Documentation only. The code is correct and follows the orchestrator's decision in STATUS.md section 5.
- The behaviours are already written as rules in 2.3 row 114, in the device-check rows 279-281 and 293-296, in STATUS.md and in reports/WP-03.md.
- No 確認済み label is wrong.
- The comparable WP-12 finding about other items the report left out (reports/WP-12-refutation.md, report-2) was also rated minor.

**Verifier (fixAdvice).** Documents only, in spec/interface/acceptance/device-adaptive-audio.md. No code change.

(1) Row 115: add the three missing changes from 979a121 and keep 「戻す」 in the last column:
- macOS: the format branch posts no CHANGED while the device is lost.
- iOS: while the media services are lost, a route change posts nothing. At 979a121 it posted CHANGED for reasons 1, 2, 4 and 8 and for a channel switch, and LOST for reason 7.
- macOS (following the default) and iOS: after a failed Reconfigure, a change with the same channel count re-initialises the unit. Success gives CHANGED and a restart; failure gives another LOST. At 979a121 it posted CHANGED and left the unit stopped.
Alternatively, mark row 114 as 979a121 から変えた and give it 「戻す」.

(2) 6.3: add item 4, for example: 「Sonus の OS バックエンド（iOS / macOS）では、失った状態と理由 7 の扱いが 979a121 から変わった（2.3 の Apple の 2 行）。`on_error(SND_ERR_NO_DEVICE)` の回数と、初期化し直しに失敗したあとに音が戻るかが変わる。ヘッダの版に関係なく、どのゲームでも同じ。」 Optionally, add a pointer to row 133 for the WASAPI property re-read on the render thread.

The new CHANGED sources (suggested fix item 7) do not need a 6.3 entry. They are designed in the WP-03 brief, and a game built before 1.3 sees them only through the latency in snd_timing, which 6.3 item 1 already covers.

### 指摘 rules-2: Items STATUS requires in the final report are missing: M19, the apple-2 test exception, tool report compatibility

- 重さ（指摘した側）: minor
- 場所: `spec/interface/acceptance/device-adaptive-audio.md`:331
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** STATUS marks several items 「最後の報告に書く」 that the acceptance report does not carry:
(a) M19 (STATUS.md:442): a refused RevertCell on the value-applying side answered SND_OK is caught by no test. This belongs in 6.1 残った穴.
(b) apple-2 (STATUS.md:502): the register-before-read fix has no test that fails without it. STATUS says to write it as an exception to the 「直しが無いと落ちるテスト」 rule.
(c) Tool changes from 979a121 that users of reports and the live link see: ConfigText now writes the stage-3 and 1.3 members (recording_report.hpp:110-115 says an older tool refuses such a report with "bad config line"); LiveSupportOf now reports SNPV as supported (tool/test/live_sync_test.cpp:327 inverted; the WP-11 brief names it).
The other STATUS items marked for the final report are present (427, 429, 430, 461, 471, 536, 628, 672, 721 map to rows 114-136).

**Evidence.** `grep -n "M19\|RevertCell\|apple-2\|直しが無いと\|SNPV\|LiveSupportOf\|bad config line\|古いツール" spec/interface/acceptance/device-adaptive-audio.md` gives no output.

STATUS.md:442: 「M19（値の適用側が断られた `RevertCell` を SND_OK と答える）はどのテストも捕まえない」.
STATUS.md:502: 「…「直しが無いと落ちるテスト」の決まりからの外れとして最後の報告に書く」.

`git show 979a121:tool/include/snd/tool/recording_report.hpp` lines 102-106 have no stage-3 sentence. HEAD lines 110-115 add 「an older tool refuses a report that has them」.

**Reproduction.** none (by reading); the grep above

**Suggested fix.** Add M19 to 6.1. Add an apple-2 row to 2.3 that says the fix has no failing-without-fix test here and was checked only on the coordinator's fake HAL outside the branch. Add the two tool changes to section 2 as changes from 979a121: reports from the new tool are refused by a 979a121 tool, and SNPV is now live-editable.

**Verifier (correctedClaim).** Parts (a) and (b) hold. STATUS.md section 5 says two items must go in the final report, and the acceptance report at 9850c18 has neither of them.
(a) M19. STATUS.md:442 says to write it under 「確かめていないこと」. M19 is the mutation where `ValueApplier::RevertCell` answers SND_OK for a restore that was refused (`livelink/src/value_applier.cpp:298-301`). It still survives every test at 9850c18, and no section of `spec/interface/acceptance/device-adaptive-audio.md` mentions it: not 6.1 and nowhere else.
(b) apple-2. STATUS.md:502 says to write the apple-2 fix as an exception to the 「直しが無いと落ちるテスト」 rule. The fix is the macOS listener registered before the device is read (`platform/src/apple/coreaudio_output_device.cpp:289-293`, and `:505-506` on reopen). The report row 「979a121 から変えた動き（03）」 (line 113) lists the behaviour change, but nowhere says that the fix has no test which fails without it, or that it was checked only on the coordinator's fake HAL outside the branch.
Part (c) is not something STATUS or any brief requires the final report to carry, and half of it is factually wrong:
- ConfigText. It is true that the new tool writes the stage-3 and 1.3 config lines and that a 979a121 tool refuses such a report with "bad config line". But the WP-11 brief §4b asked for this change. It said to note the refusal in the format's header text, which was done at `recording_report.hpp:110-115`, and the WP-11 report notes it too (`reports/WP-11.md:62`). So it is not a deviation for section 2 of the acceptance report. Mentioning it there is optional.
- SNPV / LiveSupportOf. The claim "SNPV is now live-editable" is false. Removing the branch changes nothing a user can see, either at 979a121 or at HEAD.

**Verifier (evidence).** 1. The acceptance report does not contain the items. I ran `grep -n "M19\|RevertCell\|apple-2\|直しが無いと\|SNPV\|LiveSupportOf\|bad config line\|古いツール" spec/interface/acceptance/device-adaptive-audio.md` and it returned rc=1 with no output. Searching for 書き戻し, stage-3 or バグ報告 in that report, README.md and design.md also finds nothing. I read the whole of section 2 (lines 72-142) and section 6 (lines 331-388). Line 113 says only 「macOS は機器を読む前に通知を登録する」. Line 35 says in general that macOS and iOS are 未確認 (fake-HAL results reported elsewhere), but it does not name apple-2 or the rule exception.

2. STATUS makes both items final-report items. STATUS.md:442 ends with 「最後の報告の「確かめていないこと」に書く」, and STATUS.md:502 ends with 「「直しが無いと落ちるテスト」の決まりからの外れとして最後の報告に書く」. The rule itself is at STATUS.md:47 and :572. The coordinator did treat STATUS 「最後の報告に書く」 items as acceptance-report content: the WP-12 refutation's report-2 (STATUS.md:740) had R-4 and the other such items added, and they are now rows. M19 and apple-2 were not in that list, and `reports/WP-12-refutation.md` only has a different, unrelated M19.

3. M19 still survives at HEAD (I ran this). I copied `livelink/src/value_applier.cpp`, removed `if (out.result == SND_OK) out.result = w;` (line 300) and compiled it with the build's exact flags. I relinked all 160 executables whose link line contains `livelink/libsonus_livelink.a`, putting the mutant object first. That object exists only in that archive (`ar t`, and `grep value_applier build.ninja`). gdb shows the disassembly of RevertCell differs (180 vs 186 lines). I ran all 183 non-DISABLED CTest registrations of those binaries at -j2. Every one returned 0 except `tool_replay_cli` and `tool_replay_cli_bad_input`. Those two failed only because my runner did not set the fixture's ENVIRONMENT. With `SND_TOOL_REPLAY_REPORT_DIR` pointing at my scratch directory, the mutant `tool_replay_test` ran 11 tests with 0 failed, `sonus-replay` gave rc=0 and "verdict: OK", and the bad-input case gave rc=2, which is the expected WILL_FAIL. Harness: /home/user/sonus-refute/scratch/final/verify-rules/m19/{relink.py,runall.py,run.log}.

4. apple-2 has no failing-without-fix test. The fix is at `coreaudio_output_device.cpp:289-293` and `:505-506`. The Apple sources are not compiled on Linux. STATUS.md:525 records that it was checked only on the coordinator's fake HAL, scenes V1-V5, outside the branch.

5. ConfigText. `git diff 979a121 9850c18 -- tool/src/recording_report.cpp` adds `SND_CONFIG_TOP_S3_VOICE_FX`, `SND_CONFIG_TOP_S3_SPATIAL` and `SND_CONFIG_TOP_1_3` to both ConfigText and ParseConfigLine. At 979a121, `recording_report.cpp:660` returns "bad config line" for an unknown name. So the factual part holds. But WP-11 brief §4b (`wp/WP-11-tool-output-profiles.md:133-139`) ordered this change and said "note that in the report text of the format, do not work around it". That note is at `recording_report.hpp:110-115` and in `reports/WP-11.md:62`. STATUS does not mark it for the final report, and STATUS.md:652 (replay-1) treats the compatibility as decided.

6. SNPV: no observable change (derived from the code, at both 979a121 and HEAD).
- The old branch never set `blocking`. If it had been reached, the SetValue would still have been sent, with only an entry added to the unsupported() list (979a121 `live_sync.cpp:46-49` and `:671-678`).
- It could not be reached. Two of the three call sites (`live_sync.cpp:510` and `:634`) pass only the fourcc, so column is ~0u and haveBits is false.
- At the third site (`:673`) the cell comes from doc_build. There `values[#].kind` is a structure field (`doc_build.cpp:237`). `SNPV_targetKind` is a U32 column that is not in `kU32Live` (`doc_build.cpp:77-87`, the same at 979a121), so `liveWritable` is false and the whole chunk goes the chunk/reload route (`doc_build.cpp:1076-1081`).
- So the only thing the removal changes is the direct call in `tool/test/live_sync_test.cpp:327`. The WP-11 brief named that edit, and the WP-11 report records it (`reports/WP-11.md:65`, `:99`).

Side effect, corrected: my first run used the build's test directory as the working directory, so `indep_s7_fixture.hpp:254-262` created `build/tool/test/indep_s7_tmp/`. Its birth time, 11:14:09, is after my script was written. I removed that directory. Nothing else in the worktree changed apart from that directory's mtime, and git status is clean.

**Verifier (fixAdvice).** Make two small edits to `spec/interface/acceptance/device-adaptive-audio.md`. Neither changes code.
(1) In 6.1, or in a short 「確かめていないこと」 list under it, add one bullet. It should say:
- M19, the value-applying side answering SND_OK for a refused `RevertCell` (`livelink/src/value_applier.cpp:298-301`), is caught by no test (re-checked at 9850c18).
- Through the protocol, §9.6's refused-restore answer cannot be reached, because a revert record exists only after a successful live write, and reloading or removing the bank clears it first.
- The coordinator decided not to add a test for it (STATUS 5 節).
(2) In the 2.3 row 「979a121 から変えた動き（03）」, or in a row of its own, add a sentence saying:
- The macOS register-before-read fix (apple-2) has no test that fails without it, because the Apple glue cannot be compiled here.
- This is an exception to the 「直しが無いと落ちるテスト」 rule.
- It was run only on a fake HAL outside the branch, so it stays 未確認.
Optional, at nit level: one line saying that the bug-report config text now carries the stage-3 and 1.3 lines and that a 979a121 tool refuses such a report ("bad config line"), as WP-11 §4b decided. Do not add the SNPV/LiveSupportOf item: it changes nothing a user can see.

### 指摘 rules-3: Three planned UNVERIFIED( marks are still absent; the count is 33 and must become 36

- 重さ（指摘した側）: minor
- 場所: `platform/src/apple/coreaudio_output_device.cpp`:289
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The report says these marks will be added in the final fix (lines 116, 248, 249, 276). At 9850c18 they are not in the code:
(1) coreaudio_output_device.cpp:289-293 relies on a change during BuildUnit's read being delivered after AddPropertyListener (listener before read).
(2) wasapi_endpoint_info.cpp:139-142 takes jack 0 (`GetJackDescription(0, …)`) as representing the endpoint.
(3) wasapi_notification_client.cpp:58-66 assumes a speaker-configuration or jack-retask change arrives as OnPropertyValueChanged on one of the four keys in wasapi_endpoint_logic.hpp:58-63 (FormFactor, PhysicalSpeakers, JackSubType, FriendlyName).
The report's own count (line 328, 33) is still correct for this commit.

**Evidence.** `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h . | wc -l` gives 33.

The marks in the three files are only at coreaudio_output_device.cpp:139, 230, 445 and 468, and at wasapi_endpoint_info.cpp:98 and 117. None covers the three assumptions; wasapi_notification_client.cpp has none.

**Reproduction.** cd /home/user/sonus-refute/wt/final && grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h . | wc -l

**Suggested fix.** Add the three marks. Change line 328 to 36. Update rows 116, 248, 249 and 276 from 「足す予定」 to the marks' file:line.

**Verifier (correctedClaim).** The facts in the finding are correct, but 9850c18 has no defect here. The work is a recorded deferral that is still to be done.

At 9850c18 three unverified platform assumptions have no `UNVERIFIED(` mark:
(1) the listen-before-read comment at platform/src/apple/coreaudio_output_device.cpp:289-292, with the `watch_.Start` call at :293;
(2) taking jack 0 (`GetJackDescription(0, …)`) as the endpoint at platform/src/windows/wasapi_endpoint_info.cpp:139-142;
(3) the assumption that a "Configure speakers" change or a jack re-task arrives as OnPropertyValueChanged on one of the four keys, at platform/src/windows/wasapi_notification_client.cpp:58-66 with the key list in wasapi_endpoint_logic.hpp:55-63.

The orchestrator decided to add these marks in the fix that comes after this final whole-diff review. That decision is in STATUS.md:537, :747 and :760, and the prompt b-implementer-WP-12-fixes.md:37 and :54 tells the WP-12 implementer not to add them. The acceptance report says so truthfully: rows 116, 248, 249 and 276 say "planned" or "no mark yet", and line 328 gives the count 33. It does not call anything done, so the rule 未実装・未確認を完了と書かない is kept.

The open part is that the planned post-review fix must still add the three marks. Until it lands, FINAL.md:438 (§3, "Unverified facts ... are marked") is not met for these three facts.

"The count must become 36" is too specific. Line 328 must give whatever the grep finds at the final head. That is 36 only if the post-review fix adds exactly these three marks and no other mark changes.

**Verifier (evidence).** Ran at commit 9850c18f35df4d28451f0d9b43ddd15f8e60b9d1 (output saved in /home/user/sonus-refute/scratch/final/verify-rules/unverified-count.txt):
- `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h . | wc -l` gives 33.
- `grep -c UNVERIFIED platform/src/windows/wasapi_notification_client.cpp` gives 0.

Marks that exist in the three files:
- coreaudio_output_device.cpp: lines 139, 230, 445 and 468. All four are "not built: no Apple SDK here" marks scoped to RefreshRoute, the lost-state handling, one call site and the macOS event plan. None covers the HAL-delivery assumption in the comment at :289-292.
- wasapi_endpoint_info.cpp: lines 98 (EnumeratorName) and 117 (GetDeviceIdConnectedTo). Neither covers jack 0 at :139.
- The four keys are in wasapi_endpoint_logic.hpp:58-63 (PropertyKeyConcernsEndpointInfo), with the comment just above at :55-57. The assumption itself is described in the comment at wasapi_notification_client.cpp:59-63, which has no mark.
- macos_device_watch.cpp:20 covers only "the HAL calls the listener at output scope". It does not cover "a change during the read arrives after AddPropertyListener".

The deferral is recorded:
- STATUS.md:537: 統括の判断: 最後の差分全体への反証のあとの直しにまとめて足す.
- STATUS.md:747: report-5, 印 2 つは、coreaudio の印と合わせて最後の差分全体への反証のあとの直しで足す.
- STATUS.md:760: コードの直し（UNVERIFIED( の印 3 つ）は最後の差分全体への反証のあとの直しに回す.
- prompts/b-implementer-WP-12-fixes.md:37 and :54 tell the WP-12 implementer not to add the marks and to leave the count at the grep value.

The report (spec/interface/acceptance/device-adaptive-audio.md):
- Row 116 says 足す予定.
- Rows 248 and 249 say 対応する UNVERIFIED( の印は…最後の直しで足す.
- Row 276 says 印はまだ無い.
- Line 328 gives 33, which matches the grep.

No test, CI file or script under tests, tools or .github reads or counts UNVERIFIED marks (grep found none), so adding comment-only marks changes no behaviour and no test.

Severity: minor. This is comment-only bookkeeping that is already tracked and truthfully disclosed. It matters only if the post-review fix skips it, which would leave FINAL.md:438 unmet and rows 116, 248, 249 and 276 describing a plan as the final state.

**Verifier (fixAdvice).** In the planned post-review fix, add three comment-only marks. No code changes.
(a) Extend the comment at platform/src/apple/coreaudio_output_device.cpp:289 with `UNVERIFIED(HAL delivers a property change made during BuildUnit's read to a listener added before it): ...`.
(b) Put `UNVERIFIED(jack 0 of the connector's KSJACK list describes the endpoint): ...` just before `GetJackDescription(0, …)` at platform/src/windows/wasapi_endpoint_info.cpp:139.
(c) Extend the comment at platform/src/windows/wasapi_notification_client.cpp:59-63 with `UNVERIFIED("Configure speakers" and a jack re-task arrive as OnPropertyValueChanged on FormFactor / PhysicalSpeakers / JackSubType / FriendlyName): ...`. The comment above PropertyKeyConcernsEndpointInfo in wasapi_endpoint_logic.hpp:55-57 is an equally valid place.

Then re-run the grep at that head and write the number it gives at report line 328. Do not hard-code 36: it is 36 only if nothing else changes. In rows 116, 248, 249 and 276, replace 「足す予定」 / 「印はまだ無い」 with the marks' file:line. Mark the STATUS.md :537, :747 and :760 items as done.

### 指摘 rules-4: Pinna-echo coefficients appear to equal Brown & Duda (1998) Table 1, but the header says no table from a paper (not verified)

- 重さ（指摘した側）: minor
- 場所: `dsp/include/snd/dsp/binaural.hpp`:78
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** kPinnaRho {0.5,-1,0.5,-0.25,0.25}, kPinnaA {1,5,5,5,5}, kPinnaB {2,4,7,11,13} and kPinnaD {0.85,0.35,…}, with time base 44100 (lines 78-82), match from recollection the pinna-model coefficients of Brown & Duda 1998, Table 1. That table is given in samples at 44.1 kHz and was fitted to measured HRIRs. The header (lines 1-14) says 「no table from a library or a paper」 and that the numbers are Sonus-defined with 「no agreement with the paper is claimed」. If the values do match, this is a foreign coefficient table in the tree, and no generator or derivation is in the tree. The WP-04 brief supplied these numbers, and FINAL O10 leaves them as Sonus-defined tuning values. So this is a provenance and honesty question for the owner, not an implementer error.

**Evidence.** binaural.hpp:78-82 values as quoted. A web search confirmed that the paper's 「Table 1: Pinna model coefficients」 is in samples at 44.1 kHz, but did not show the entries. WebFetch of the escholarship.org PDF failed (host not in the allowed network). The match therefore rests on recollection only and is not verified.

**Reproduction.** sed -n 1,14p dsp/include/snd/dsp/binaural.hpp; sed -n 74,82p dsp/include/snd/dsp/binaural.hpp

**Suggested fix.** Have the owner (or a session whose network allows escholarship.org) compare the values with Table 1. If they are equal, either state the provenance in the header and the report, and let the owner decide under O10 whether a published fitted coefficient set is allowed, or replace the values with ones derived in the tree (a documented rule plus a test).

**Verifier (correctedClaim).** The pinna-echo table at dsp/include/snd/dsp/binaural.hpp:75-82 is not a Sonus-derived set. It is the published Brown & Duda (1998) pinna-model coefficient set: the same formula, tau_n = A_n cos(theta/2) sin(D_n(90deg - phi)) + B_n, with A_n and B_n in samples at 44.1 kHz (binaural.cpp:116 uses it). The same rho_n / A_n / B_n values are used, and D_n takes the paper's alternative per-subject values (0.85 / 0.35, printed in the paper's table as "1 (0.85)" and "0.5 (0.35)"). I checked this against a third-party reproduction of the table, not the original paper. Two rows match that reproduction exactly. The other three rows were not visible and are not verified.

So binaural.hpp:3 ("Data free: no HRTF set, no table from a library or a paper") is wrong for the pinna table. Line 5 ("Every constant below is a Sonus-defined value") misstates where the numbers came from. Lines 9-12 already credit Brown & Duda, but only for the structure. The values came in through the WP-04 brief (wp/WP-04-dsp-binaural-kernel.md:100-114, "Sonus-defined values (structure after the same model)"), so the implementer did nothing wrong. The same "nothing external, constants are Sonus's own" wording appears in CONTRACTS.md D-236, FINAL.md section 2 item 7, the proposal (section 2, item 7) and NEXT-SESSION.md:76.

Not supported: the claim that this is "external data" under the owner's rule. It is a set of 20 published model parameters, not an HRTF data set, library or copied code. Whether it counts is the owner's call under O10. Behaviour and tests are unaffected.

**Verifier (evidence).** Code (read): binaural.hpp:3 "no table from a library or a paper"; :5 "Every constant below is a Sonus-defined value"; :9-12 "the pinna-echo structure were taken over from the published structural model of Brown & Duda (1998) only as far as secondary sources describe it; the numbers are Sonus-defined and no agreement with the paper is claimed"; :78-82 rho {0.5,-1,0.5,-0.25,0.25}, A {1,5,5,5,5}, B {2,4,7,11,13}, D {0.85,0.35,0.35,0.35,0.35}, time base 44100; binaural.cpp:116 uses the same tau formula. The brief WP-04:94-95 and :100-114 supplies these exact values and says "Tests check structure ..., not literature values". indep_binaural_test.cpp:1043-1045 pins rho ("the header table equals the brief's").

Web (run 2026-12-05, WebSearch, extended): the result for Google Patents US20120201405A1 reproduces "Table 3: Coefficients values for pinna model" with columns n, rho_n, A_n (samples at 44100 Hz), B_n (samples at 44100 Hz), D_n. The extracted text reads "2 0.5 1 2 1 (0.85) 3 -1 5 4 0.5 (0.35) 5 0.5 ...". Rows n=2 and n=3 therefore equal kPinna*[0] and [1] exactly. Sonus's D values are the parenthesised alternatives, and that "1 (0.85)" pairing is specific to this table, which rules out an independent choice. A second search confirmed that the Brown & Duda paper gives the pinna A_k and tau_k "in samples at a 44.1 kHz sampling rate". Rows n=4..6 (0.5/5/7, -0.25/5/11, 0.25/5/13) were not visible in any snippet: not verified, consistent only with recollection.

The original paper could not be opened: WebFetch of escholarship.org and avanzini.di.unimi.it failed with DNS ENOTFOUND (both hosts are outside this session's allowed network). Notes: /home/user/sonus-refute/scratch/final/verify-rules/pinna-provenance.txt. The reviewer's scratch dir (/home/user/sonus-refute/scratch/final/review-rules/) has no harness for this finding.

Severity: minor. It is a documentation and provenance inaccuracy that conflicts with the owner's honesty rule (a statement presented as fact without being checked). No runtime effect, no test effect, no contract or frozen-header impact. Whether a published model-parameter set counts as "external data" is an owner decision, not a code defect.

**Verifier (fixAdvice).** Smallest correct fix: change comments and docs only. Do not change the values; they are pinned by binaural_test.cpp and indep_binaural_test.cpp:1043-1045, and changing them would mean changing tests.
(1) binaural.hpp:3: replace "no table from a library or a paper" with "no HRTF data set".
(2) binaural.hpp:5 and :9-12: state that the pinna coefficients rho_n, A_n, B_n (samples at 44.1 kHz) and D_n = 0.85 / 0.35 are the Brown & Duda (1998) pinna-model values as reproduced in secondary sources (the paper's per-subject alternative D), not checked against the original. Say they are kept as Sonus's starting tuning values under FINAL O10. The head-shadow 1.05 / 0.95 / 150 deg form is the paper's alpha_min = 0.1, theta_min = 150 deg and is already credited.
(3) Add one sentence with the same provenance to CONTRACTS.md D-236. Qualify "自前で書く" / "外部のデータもコードも持ち込んでいない" in NEXT-SESSION.md:76 and FINAL.md section 2 item 7 (and the proposal's item 7) so they cover the code only, not the pinna constants.
(4) List it for the owner in the final report as an O10 question: is a published 20-number model-parameter set acceptable, or should it be replaced with values derived in the tree (a documented rule plus a test)? If the owner wants certainty first, a session whose network allows escholarship.org should compare rows 3-5 with the original Table 1.

### 指摘 rules-5: wip/README.md still describes three patches that were deleted

- 重さ（指摘した側）: minor
- 場所: `spec/handoff/device-adaptive-audio/wip/README.md`:3
- 反証の側の判定: confirmed、重さ minor

**Claim.** No wip patch is left: the directory holds only README.md. But the README still says the patches are kept here unverified (lines 3-4, 13) and lists WP-08-api-tests.patch, WP-09-independent-tests.patch and WP-10-livelink-1.2.patch (lines 15-19). A reader of the handoff would look for them or think unverified work remains.

**Evidence.** `ls -la spec/handoff/device-adaptive-audio/wip/` shows only README.md. The patches were removed in the commits that used them (f78a52d, 21db74d, c5d2e1b). README.md:25 says 「patch を当てて使い終えたら、このディレクトリから消す」.

**Reproduction.** ls -la /home/user/sonus-refute/wt/final/spec/handoff/device-adaptive-audio/wip/; sed -n 1,25p …/wip/README.md

**Suggested fix.** Replace the README text with one line saying that all three patches were applied (name the commits) and removed, or delete wip/.

**Verifier (correctedClaim).** The finding's facts hold. At 9850c18, spec/handoff/device-adaptive-audio/wip/ contains only README.md. That README still describes three unverified patches as if they were in the directory: lines 3-4 say they are kept as patches and that none is verified, line 13 says all three apply cleanly, and the table at lines 15-19 lists the three files. Each patch was deleted in the commit that used it: WP-08 in f78a52d, WP-09 in 21db74d, WP-10 in c5d2e1b. Their content is in the tree.

The directory index has the same stale text at spec/handoff/device-adaptive-audio/README.md:10, which calls wip/ "作業途中の差分（未検証の patch）". The finding missed this one.

STATUS.md is the only live document here, and it records only the WP-10 patch as used and deleted (line 100). Nothing records that the WP-08 and WP-09 patches were used, or that wip/ is now empty.

Scope is narrower than the wording suggests. This is bookkeeping (spec/handoff), not product. The text is an out-of-date snapshot: line 3 dates it to the 2026-12-02 stop. It understates what is finished rather than claiming unfinished work is done, so it does not break the owner's rule 「未実装・未確認を完了と書かない」.

**Verifier (evidence).** What I ran:

1. `ls -la /home/user/sonus-refute/wt/final/spec/handoff/device-adaptive-audio/wip/` shows only README.md (3946 bytes). `git ls-tree -r --name-only 9850c18 spec/handoff/device-adaptive-audio/wip/` lists only wip/README.md.
2. `cat -n wip/README.md`:
   - Line 3: 「2026-12-02 に作業を止めたとき…patch のまま残したもの」
   - Line 4: 「**どれも検証が済んでいない。**」
   - Line 13: 「3 つとも…そのまま当たることを…確かめてある」
   - Lines 17-19: table rows naming WP-08-api-tests.patch, WP-09-independent-tests.patch and WP-10-livelink-1.2.patch
   - Line 25: 「patch を当てて使い終えたら、このディレクトリから消す。」
3. `git log --oneline --stat 979a121..9850c18 -- spec/handoff/device-adaptive-audio/wip/`:
   - Added: 46e441c, 49aac35 and 32f1731 (the three patches); 40e3712 (README.md, 25 lines). The README has not changed since.
   - Deleted: f78a52d (WP-08-api-tests.patch, 526 lines), 21db74d (WP-09-independent-tests.patch, 1583 lines), c5d2e1b (WP-10-livelink-1.2.patch, 835 lines).
4. The patch content landed in the tree:
   - Present: bank/test/indep_oprf_test.cpp, buildtool/test/indep_output_profile_test.cpp, api/test/api_downmix_test.cpp, api/test/api_output_profile_test.cpp.
   - 21db74d's message says the WP-09 patch was reviewed and taken in.
   - STATUS.md:100 says 「`wip/WP-10-livelink-1.2.patch` は使い終えて消した」.
5. `grep -n "patch\|使い終え" STATUS.md` finds no record that the WP-08 or WP-09 patch was used. The other mentions (HANDOFF.md:16,19,130-138; NEXT-SESSION.md:14,30) are inside documents explicitly dated to the 2026-12-02 stop.
6. Why no one fixed it: the rules let child sessions change only their own report and the used patch (prompts/b-common.md:32,35; STATUS.md:53). So no package was allowed to update wip/README.md.

Severity (my judgement): minor, close to a nit. It affects a bookkeeping document only. There is no product, test, CI or contract effect, and no owner rule is broken, because the stale text says unverified work remains rather than claiming something is done. The cost: a reader of the handoff could look for the patches or think verified work is still pending.

**Verifier (fixAdvice).** Smallest correct fix: an orchestrator documentation edit, not a deletion.

1. Rewrite spec/handoff/device-adaptive-audio/wip/README.md to a short note: the three patches were applied and removed (WP-08-api-tests.patch in f78a52d, WP-09-independent-tests.patch in 21db74d, WP-10-livelink-1.2.patch in c5d2e1b), and no patch is left. The 2026-12-02 description can stay as history if it is clearly marked as past.
2. Change spec/handoff/device-adaptive-audio/README.md:10 the same way, for example: `wip/` は 2026-12-02 の作業途中の patch を置いた場所で、3 つとも使い終えて消した.
3. Optionally record in STATUS.md that the WP-08 and WP-09 patches were used, next to the existing WP-10 note at line 100.

Do not take the finding's alternative "or delete wip/". README.md:8, STATUS.md:70 and prompts/b-common.md:32 say nothing in this directory is deleted until the owner answers, except used wip/ patches. wip/README.md is not a patch.
