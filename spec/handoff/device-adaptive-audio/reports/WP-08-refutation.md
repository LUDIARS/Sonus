# WP-08: 反証の結果の原文

対象のコミット: 14a7013（基準 979a121）。観点ごとに 1 人が差分を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語）。

整理したものは `../STATUS.md` 5 節と `../HANDOFF.md` にある。再現に使った小さなプログラムは作業用の場所（`<scratch>` と書いてある所）にあって、残っていない。

## 観点: bridge

### 確かめて問題が無かったこと

Compatibility, base 979a121 against head 14a7013. I built my own base worktree (gcc 13, Debug, Opus off) and one capture harness compiled for each tree (cmp/cmp.cpp, using each tree's own api_rig). I captured 40 periods for every (render, device) pair in {1,2,4,6,8}^2 with two scenes: an N-channel 2D sine synth with a different frequency and DC offset per channel, and a mono synth. Any run with a synth demotion was rerun; none were needed. Results (cmp/compare.py): (a) pre-1.3 struct_size, (b) 1.2-host size and (c) full size with output_downmix 0 are bit-identical to base for all 50 captures each. (d) Full size with output_downmix 1 is bit-identical to base for every pair that is not folded. For the 9 folded pairs (4->1, 4->2, 6->1, 6->2, 6->4, 8->1, 8->2, 8->4, 8->6) it equals a matrix I wrote out myself from the pan.hpp comment and applied in input order in float32. Those gains: C at h into L and R (1.0 into mono); 5.1 SL/SR at h into L/R; quad BL/BR at h into L/R; mono rows 0.5 for quad and 5.1 surrounds and 0.3536 for each 7.1 side and rear; 7.1->2.0 through 5.1, so the rear and side gain is fl(h*h); 7.1->5.1 at h(SL+BL); LFE dropped for mono, stereo and quad. No gain is above the matrix's. The comparisons are not vacuous: base 6->2 and d 6->2 differ, with peaks 0.22 and 0.566. Unknown counts (cmp2: renders 3/5/7/8/2 on devices 3/5/7/8/2, dm1) are identical to base except the known folded pair 8->2, so 3/5/7 keep the D-95 copy/drop as the brief decided.
Bridge code (compose.cpp:141-200, system.hpp:164-168). BridgeDownmix and DownmixChannels run only on the audio thread, inside RenderBridge. The device channel count they receive is the DriverCore writer's channels_, which ApplyFormatRequest updates on the same thread before the render call (driver_core.cpp:178-199, 216). A CHANGED event therefore cannot rewrite the matrix or the counts while a block is being folded. The cache key (bridgeIn, bridgeOut) is recomputed whenever the pair changes. config.output_downmix is constant after create. s.mix holds kMaxChannels*blockFrames (compose.cpp:395). The interleaved destination is the driver scratch of blockFrames*maxChannels. in == out takes the fast path, in < out and in < 4 return false and use MapChannels, and a 0-channel device is rejected by DriverCore::Init or ignored by OnDeviceCallback before the bridge runs. The audio-thread work is pure arithmetic: no allocation, lock or log.
Sanitizers: a TSan build in my scratch directory ran api_downmix_test, api_output_profile_test and api_device_test with exit 0 and 0 ThreadSanitizer warnings. Valgrind memcheck on ApiDownmix.ChannelChange and ApiDownmix.CentreAndSurround: 0 errors.
Implementer's note 4 (cmp/chg.cpp + chg.py; 6-channel render, device 2->1->2 at runtime). Base, head dm0 and head dm1 each play exactly one 256-frame period of exact zeros at each format change (heard positions 7680 and 15360), with the same counters (lost 512, dropped 1536, formatChanges 2), and then fade in. Base and head dm0 are bit-identical over the whole stream. The cut comes from DriverCore::OnDeviceCallback's memset on a layout mismatch (driver_core.cpp, not changed by this package). The bridge produces no output in that period, and the step into the cut with dm1 (-0.102) is no larger than base's (-0.144) for the same signal. The claim holds, and this package did not make the cut worse.

### 確かめていないこと

clang-18, ASan/UBSan and MinGW builds of the api targets (not run). Valgrind on EveryPair and OlderLayouts: too slow, not run. Real devices and OS channel conversion. The PLATFORM backend path through the bridge. Whether a matrix summing to 3.83 for correlated 7.1->mono content should have headroom handling: the brief chose ComputeDownmixMatrix, so I did not count it as a defect. The other WP-08 areas (profile API, hook, binaural query) were outside my lens; only their tests' exposure to the demotion mechanism was checked. No findings were dropped. The base worktree I created has been removed; all harnesses and data are under <scratch>/refute/wp08/review-bridge/.

### 指摘 bridge-1: The intermittent ApiDownmix failures come from the test rig: a LowLatency synth callback that runs past the 5.33 ms wall-clock deadline gets demoted. The bridge is not at fault, and 4 of the 5 downmix cases are exposed

- 場所: `api/test/api_downmix_test.cpp:194`
- 指摘した側の重さ: major
- 反証の判定: confirmed（重さ minor）

**主張**

````text
Two runs of the same scene really do differ in samples, and the cause is not in the bridge. Each Run() plays an SND_SYNTH_LOW_LATENCY synth. source/src/callback_kind.cpp:272-278 times every LowLatency call with NowNs(). If one call takes longer than deadlineNs_ = blockFrames*1e9/rate = 5.33 ms (callback_kind.cpp:84), the voice is muted from the next block and demoted to Buffered. It then stays silent until the Buffered ring fills, and the callback is called 4 blocks further ahead. The Sines callback takes microseconds, so only a stall of the snd-audio thread can push it past 5.33 ms (preemption on a shared 4-core machine, or a page fault). That makes the captured output of that one system depend on timing. Any test that compares one system's capture sample for sample with another system's capture therefore fails whenever either run is demoted. If the demoted run is the reference Run(in,in,1), all 10 got-runs for that `in` fail; this matches the failures that span every device and both output_downmix values. If a got-run is demoted, only that single pair fails. The rig's alignment is not the cause: in every run the play applies at the same block (start frame 769, 3 blocks prerendered, 0 lost, 0 underruns, 0 refill timeouts). Nothing is uninitialised, no state carries over between runs, and the late-chunk path is unused (realtime_workers = 0, so rendering is serial). The same construction also makes CentreAndSurroundFoldIntoStereo (:183, got == Matrix(wide)), OlderLayoutsKeepTheDrop (:222, got == OldRule(ref)) and ChannelChangeAtRunTimeSwitchesTheMatrix (the mute gap counts as an extra 'cut', and the restart step is not followed by silence) fail intermittently. api_output_profile_test is not exposed: its only LowLatency synth (ShortLayoutRun, 6-channel centre-only signal) captures all zeros either way, and its other captures use bank sounds.
````

**根拠**

````text
Failure rate: running the prebuilt test 200 times alone (refute/wp08/review-bridge/loop.sh) gave 7 failures (RUN 30, 105, 116, 143, 158, 162, 169; 3.5%, about 1 in 29). The machine was shared with other agents. RUN 30 failed 'render 6 on device {1,2,4,6,8}, output_downmix {1,0}' (the reference run was hit). RUN 105 failed only 8->8 dm1 and RUN 116 only 6->1 dm0 (a single got-run hit).
Same scene repeated in one process (h/repeat.cpp, 6->2): 1 of 1500 runs differed at dm0 and 1 of 5000 at dm1. The 5000-run batch logged demotions; its differing run was the only run with a demotion: 'run 3665 DIFF: start 769 (first 769) firstDiff frame 8704 ch 0: 0 vs 0.446708143 ... blocks 42 ... sigFrames 11008 ... demotions 1' against run 0 'sigFrames 10240 ... demotions 0'. The earlier dm0 difference had the same signature: an exact 0 where the signal should be, and sigFrames +1024 = 4 extra Buffered blocks.
Injected stall (h/repeat.cpp MODE=2: sleep 7 ms in callback call #3) reproduces it bit for bit every time: 'firstDiff frame 1792 ch 0: 0 vs 0.0778 ... sigFrames 11008 ... demotions 1'.
Copy of the test with one 7 ms call injected (inj/dm_inject.cpp, SLOWCALL=40): EveryPair FAILED ':202 render 1 on device 1', CentreAndSurround FAILED ':183 got.samples == Matrix(wide, 2)', OlderLayouts FAILED ':222 got.samples == OldRule(ref, 2)', ChannelChange FAILED 'step 0.198904 at 11264 is not the driver's format-change silence' and 'cuts <= 2u' (driver cuts 4).
````

**再現**

````text
Loop: <scratch>/refute/wp08/review-bridge/loop.sh 200. Repeat harness: IN=6 OUT=2 DM=1 N=5000 <scratch>/refute/wp08/review-bridge/h/repeat. Deterministic: IN=6 OUT=2 DM=1 N=3 MODE=2 SLOWAT=3 .../h/repeat2, and SLOWCALL=40 .../inj/dm_inject --filter <case>.
````

**直し方の案**

````text
Make the captures independent of wall-clock time. Either check snd::compose::PartsOf(sys).sources->Stats().callbackDemotions == 0 after each Run() and rerun the scene when it is not 0 (my comparison harness does this: 0 retries in 250+50 runs), or drive the scene with a source that has no deadline (for example a STATIC user buffer or bank PCM) instead of a LowLatency synth. Apply the fix in all four synth-based cases, not only EveryPair.
````

**反証を通したあとの主張**

````text
The intermittent ApiDownmix failures come from the test rig. The bridge is not at fault. Each Run() in api/test/api_downmix_test.cpp:57-87 plays an SND_SYNTH_LOW_LATENCY synth (:78, and :243 in ChannelChange). source/src/callback_kind.cpp:272-278 times each LowLatency call against deadlineNs_ = blockFrames*1e9/rate (:84, 5.33 ms at 256/48000). One late call mutes the voice and demotes it to Buffered, so that run's capture depends on wall-clock time. Every case that compares one system's capture sample for sample with another system's capture is exposed: EveryPair (:194/:197), CentreAndSurround (:183), OlderLayouts (:222) and ChannelChange (:297/:302). This is a test-determinism defect. The product follows the 5.2 demotion rule. No bridge/downmix defect is implied.
````

**反証の側の根拠**

````text
1) The code matches the claim. callback_kind.cpp:84 sets deadlineNs_ = blockFrames_*1e9/sampleRate_. At :272-278 a LowLatency Call() timed with NowNs() that exceeds deadlineNs_ sets muted=1 and demote=1. At :269 a muted voice gives silence. The test's Run() uses d.mode = SND_SYNTH_LOW_LATENCY (api_downmix_test.cpp:78). api_rig.hpp:59 sets realtime_workers = 0.
2) My own probe (run). I copied the test unchanged to refute/wp08/verify-bridge/dm_probe.cpp. Its only change prints sources->Stats().callbackDemotions after each Run() whenever it is non-zero. I linked it against the prebuilt build/ libraries and ran it 250 times with --filter EveryPair (verify-bridge/loop.sh 250, output in verify-bridge/loop.txt). Result: 'TOTAL 250 fails 6 demoted-runs 6 both 6'. Each failing run had exactly one demotion, and it was in the pair that failed. Examples: 'PROBE demotion render 6 dev 8 dm 0: 1' with 'FAILED: same render 6 on device 8, output_downmix 0'; 'render 8 dev 4 dm 1' with the matching failure; 'render 6 dev 4 dm 1'; 'render 8 dev 6 dm 1'; 'render 6 dev 6 dm 0'. No run failed without a demotion, and no run with a demotion passed. The failure rate was 2.4%, the same order as the reported 1 in 29-40.
3) Deterministic reproduction (re-run). review-bridge/inj/dm_inject.cpp differs from the test only by a 7 ms sleep in one Sines call (I checked with diff). With SLOWCALL=40 all four cases fail at the lines given in the finding (:202 / :183 / :222 / :297+:302, driver cuts 4). Without SLOWCALL all four pass. 'IN=6 OUT=2 DM=1 N=3 MODE=2 SLOWAT=3 h/repeat2' gives 'firstDiff frame 1792 ch 0: 0 vs 0.0778 ... sigFrames 11008 ... demotions 1'. That is an exact zero where the signal should be, plus 4 extra Buffered blocks.
4) Side claim (read, not run): api_output_profile_test's only LowLatency synth is ShortLayoutRun's 6-channel CentreOnly (api_output_profile_test.cpp:641-649). It uses pre-1.3 struct sizes, so output_downmix is 0 and the centre-only render on a 2-channel device is dropped. This is consistent with the claim that the test is not exposed.
Not reproduced: busy-loop CPU load did not raise the demotion rate (0 of 300 in h/repeat with 6 spinners). The stalls come from scheduling or page faults that a busy loop does not reliably create. This does not weaken points 2 and 3.
Severity: no product defect. The test suite of this package is nondeterministic at about 2-4% per run of EveryPair, and lower but non-zero in the other three cases. That breaks CI reliability and the bit-for-bit evidence the package relies on. I rate it minor rather than major because only the tests need to change.
````

**反証の側の直し方の助言**

````text
Test-only fix. Smallest option: in api_downmix_test.cpp Run(), after r.Step(kPeriods), read snd::compose::PartsOf(r.sys).sources->Stats().callbackDemotions. If it is non-zero, rebuild the rig and rerun the scene, with a bounded number of retries (for example 5) and a hard failure if retries run out. Add the same check and retry around the ChannelChangeAtRunTimeSwitchesTheMatrix scene (:227ff). The more robust alternative is to drive these scenes with a source that has no wall-clock deadline, such as a STATIC user buffer or bank PCM, instead of an SND_SYNTH_LOW_LATENCY synth. Do not use SND_SYNTH_BUFFERED as the replacement without checking it: its ring fill also depends on a worker's timing. Apply the fix to all four synth-based cases. No change is needed in compose.cpp or the bridge downmix.
````

### 指摘 bridge-2: The 'energy sanity' check the brief asks for (no gain above the ITU matrix) is a no-op, and the matrix oracle reuses the code under test

- 場所: `api/test/api_downmix_test.cpp:197`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed（重さ minor）

**主張**

````text
The brief's attack surface asks for an 'energy sanity (no gain above the ITU matrix)' check. For folded pairs the test only checks `SND_CHECK(Energy(got.samples) > 0.0)`, although its comment says 'no output channel louder than the sum of the gains allows'. That check cannot catch a gain that is too large. Also, Matrix() (:111-127) builds its expected output from the same dsp::ComputeDownmixMatrix the bridge calls. MatrixNumbers (:133-149) pins only some 5.1->2.0 and 5.1->mono entries. So the 8->2, 8->1, 8->4, 8->6, 6->4, 4->2 and 4->1 matrices are only checked against themselves. The code is correct today (see checkedAndFine), but nothing in the tests would catch a regression in those rows of ComputeDownmixMatrix or a change of what the bridge folds with.
````

**根拠**

````text
api_downmix_test.cpp:195-199: `if (folded) { // Energy sanity: no output channel louder than the sum of the gains allows.\n SND_CHECK(Energy(got.samples) > 0.0); }`. Matrix() at :114-115 calls snd::dsp::ComputeDownmixMatrix(Layout(inCh), Layout(outCh), &m), the same call as compose.cpp:150.
````

**再現**

````text
none (by reading)
````

**直し方の案**

````text
Write the expected gain tables for the folded pairs out in the test (as in my compare.py), or at least bound each output channel's peak by sum_i |g_io| * peak_i, with g taken from the documented table rather than from ComputeDownmixMatrix.
````

**反証を通したあとの主張**

````text
Narrower claim that holds: (1) the check in EveryPairFollowsItsRule labelled "Energy sanity" (api/test/api_downmix_test.cpp:195-198, `SND_CHECK(Energy(got.samples) > 0.0)`) only tests that the output is not silent. It cannot catch a gain that is too large, so the line does not do what its comment says. (2) The 6->4 and 8->4 rows (5.1->quad, 7.1->quad) of dsp::ComputeDownmixMatrix are not pinned to written-out numbers anywhere in the repository. For those two pairs the bridge is only compared with the code under test.

Two parts of the finding are wrong. (a) "Nothing in the tests would catch a regression in the 8->2, 8->1, 8->6, 4->2, 4->1 rows" is false. dsp/test/indep_pan_meter_test.cpp:193-250 (PanIndep.DownmixCoefficientsAsDocumented) checks every coefficient of 7.1->5.1, quad->stereo, quad->mono, 5.1->mono and 5.1->stereo, with every other entry required to be zero. It also requires 7.1->stereo to equal 7.1->5.1 times 5.1->stereo. Lines 256-266 pin 7.1->mono, and kernels_test.cpp:150-154 pins some 7.1->stereo entries. Because the api test compares the bridge output bit for bit with ComputeDownmixMatrix, a gain above the documented table in any of those pairs would already fail (dsp test plus api equality). (b) "Nothing would catch a change of what the bridge folds with" is also false. The oracle Matrix() keeps calling ComputeDownmixMatrix, so if BridgeDownmix (api/compose/compose.cpp:145-154) switched to another matrix or another gain, the sample-equality check at :192 would fail.
````

**反証の側の根拠**

````text
I read api/test/api_downmix_test.cpp:111-127 (Matrix() calls snd::dsp::ComputeDownmixMatrix), :133-149 (MatrixNumbers pins only 5.1->2.0 and 5.1->1.0) and :176-201 (the folded branch only checks Energy > 0, which is a no-op as a gain bound). compose.cpp:150 makes the same ComputeDownmixMatrix call.

I grepped the repo for ComputeDownmixMatrix: it is used in api/compose/compose.cpp, api/test/api_downmix_test.cpp, core/src/bus_graph.cpp, core/src/binaural_host.cpp, dsp/src/pan.cpp, dsp/test/kernels_test.cpp and dsp/test/indep_pan_meter_test.cpp. In indep_pan_meter_test.cpp:196-206, `expect` requires every gain[i][o] to equal the listed value, or 0 when none is listed, within 1e-5. Calls at :209-235 cover 5.1->2.0, 7.1->5.1, quad->2.0, 2.0->1.0, quad->1.0 and 5.1->1.0. :243-249 checks 7.1->2.0 against the 7.1->5.1 x 5.1->2.0 product, and :256-266 checks 7.1->1.0.

`grep -rn 'Surround5[1]*, *(L::|SpeakerLayout::)Quad|Surround71, *(...)Quad' dsp/test core/test api/test` found nothing, so 6->4 and 8->4 are pinned nowhere.

I ran the prebuilt dsp test binaries with `--filter Downmix`. The binaries that contain those cases print "[ OK ] PanIndep.Downmix71ToMonoSurroundsAtHalf ... 3 test(s) run, 0 failed", so the tests are built and pass. Brief WP-08 §4 (lines 72-85) explicitly tells the bridge to use dsp::ComputeDownmixMatrix, which makes the dsp table the shared source. The brief's test list (line 171) does ask for "energy sanity (no gain above the ITU matrix)".
````

**反証の側の直し方の助言**

````text
Smallest fix, in tests only: in api/test/api_downmix_test.cpp, replace the vacuous `Energy(got.samples) > 0.0` with a real bound against a hard-coded table, or extend MatrixNumbers. The table should hold the documented 5.1->quad and 7.1->quad gains (and optionally the other folded pairs), with every other entry required to be zero. Alternatively, add those two pairs to `expect` in dsp/test/indep_pan_meter_test.cpp DownmixCoefficientsAsDocumented, where the other rows already live. Either way, fix or delete the comment that promises a per-channel gain bound. No production code change is needed.
````

## 観点: semantics

### 確かめて問題が無かったこと

Everything below was run with my harness h1 (<scratch>/refute/wp08/review-semantics/h1.cpp), built against the prebuilt gcc Debug libraries, on the mock device unless noted.
- Argument checks, one at a time: the offset NaN, +/-inf, +/-1.0000000000000002, 1.5, -2 and 1e308 all give INVALID_ARGUMENT. -0.0, +/-1, denorm_min and 0.30000000000000004 are accepted, and the state returns the same bits (memcmp equal, sign of -0.0 kept). Mode 3 and 0xFFFFFFFF, kind VIRTUAL+1 (with profile 0 and with an id), and NULL sys for each setter give INVALID_ARGUMENT. Nothing is recorded on error: state unchanged, change_count unchanged.
- Threads: from an unregistered thread the three setters return THREAD_NOT_REGISTERED (-5) and the state does not move; with a bad mode there, INVALID_ARGUMENT wins. Both queries return OK from that thread. From a registered non-owner thread followed by snd_flush: select(HEADPHONES, 0) and offset 0.25 land (mode MANUAL, kind 4, binaural, lo 0.25, tl 0.26).
- COMMAND_BUFFER_FULL: each setter records exactly one command, so nothing can be half-applied.
- 'Applied at the next block': 40 of 40 offsets were visible in the first block rendered after the publishing snd_update.
- struct_size (F14), with 0xA5 guard bytes. State: 0/1/95 give INVALID_ARGUMENT with no byte written; 96/97/104/4096 write bytes 4..95 only and keep the caller's struct_size. Binaural info: 0/39 refused; 40/44/48/4096 write up to byte 39.
- Binaural info with headphones. Mono render: path NONE, F9 fallback flag 0x8 (capacity still reports 16 after clamping). Stereo: VOICE, requested 1, weight 1, limit 16. 4/6/8 channels: VIRTUALISER with voice_limit, voices_binaural and voices_full all 0 as documented.
- Device callback: it runs before core->Update, so a query inside it sees the previous rendered state (kind 0). That matches 'State of the latest rendered block'. A select made from inside the callback is recorded after the hook's input and wins (final MANUAL / BUILTIN_SPEAKER).
- Flapping, 20 reports per update for 200 updates: the final kind is the last report and nothing stays pending.
- Shorter config layouts (pre-1.3 and 1.2-host): they start in mode OFF with binaural capacity 0. The header and FINAL 1.6 only fix the normalised defaults; neither refuses snd_set_output_profile_mode(AUTO). In the code, AUTO turns selection on: headphones give binaural requested but PAN plus BINAURAL_FALLBACK (capacity 0), and a built-in speaker gives the COMPACT stage. So the sound does change once such a game calls a 1.3 function, which a 1.2-built game cannot do. I read that as consistent.
- The hook keeps only the newest device input, so an older pending input can never overwrite a newer one. A LOST event does not move the profile.
- Code read: c_api_profile.cpp follows the brief exactly (entry check, then core).
- Noted for core (WP-07), not this package. select(UNKNOWN, 0) with no device known, and in mode OFF, does not stay neutral: a later headphones report switches it to binaural, and in OFF it picks the headphones' built-in. This contradicts the decision made after this code was written (the neutral freeze); this package's code passes the Freeze flag correctly, and its tests do not cover the neutral case. change_count is 1 on a system that never changed (header: 'selection changes since create'). No test in this package asserts a gain above 0 dB, so I found no contradiction with the 0 dB makeup decision.

### 確かめていないこと

- I did not build or run ThreadSanitizer, ASan or clang for the any-thread queries during switches; the implementer reports tsan 30/30.
- Not run: the beat/marker audible_delay checks and the snd_get_stats latency check for the offset; the surround recipe re-create; suspend/resume or LOST in the middle of a transition; the fake built-in (PLATFORM) device path (I relied on the implementer's test); the MinGW build.
- How rare the starvation is in practice: it needs the game to fill the must-deliver reserve as well (default arena 64 KiB plus 8 KiB reserve) on every frame. I did not measure a realistic game load.
- No findings were dropped beyond the two reported.

### 指摘 semantics-1: A device input whose recording failed can wait forever: the retry runs before the game's commands are published, so a game that fills its arena every frame starves it while the device callback and device info already show the new device

- 場所: `api/compose/compose.cpp:618`
- 指摘した側の重さ: major
- 反証の判定: confirmed（重さ minor）

**主張**

````text
RetryDeviceInput runs at the top of ServiceDevice, and snd_update calls ServiceDevice BEFORE core->Update() (api/compose/c_api.cpp:134-135). So the retry always meets the arena the game filled since the last update, never the empty one core->Update() just swapped in. A game that runs out of arena (normal and reserve region) once per frame never gets the device input recorded. snd_get_output_device_info and the device callback report HEADPHONES, but the profile state keeps device_kind UNKNOWN and pan for good, and no error is raised. This breaks the claim in device_profile_hook.cpp:8-9 ('a device is never lost, only delayed by one update'). It also breaks the header ordering sentence for snd_set_device_callback ('runs after the automatic profile input of that update was recorded'): when the record fails, the callback runs anyway. The implementer's test FullArenaRetriesTheDeviceInput (api/test/api_output_profile_test.cpp:795-813) passes only because Rig::Step with settle=true calls snd_update a second time (Settle(), api_rig.hpp:143), and that second update finds an empty arena.
````

**根拠**

````text
Harness <scratch>/refute/wp08/review-semantics/h1.cpp, case RS.PendingDeviceInputStarvesUnderSaturatedArena: arena_bytes 4 KiB, reserve 1 KiB, r.settle=false (one snd_update per frame, as in a game), a headphones report, then 300 frames that each call snd_set_output_latency_offset until COMMAND_BUFFER_FULL (212 per frame) followed by one Step. Output: 'frame 0..250 pending-after-step=1 kind=0' ... 'after 300 saturated frames: game recorded 63600 commands, info.kind=4 pending=1'; state 'kind=0 ... seff=1 (PAN)'; FAILED s.device_kind == HEADPHONES (lhs 0, rhs 4). The same harness with settle=true (two snd_update per frame) lands at frame 1, which is why the implementer's test passes.
````

**再現**

````text
bash <scratch>/refute/wp08/review-semantics/compile.sh && (cd <worktree>/build && bash <scratch>/refute/wp08/review-semantics/link.sh) && <scratch>/refute/wp08/review-semantics/h1 --filter Starves
````

**直し方の案**

````text
Retry the pending input right after core->Update() has published (a fresh arena), for example through a compose hook called after the core update in snd_update. Alternatively record the device input before anything else on the owner's arena each update, or give it a slot outside the game's arena (a state word core reads, like LiveOutputInputs). Make the test call snd_update once per frame (settle=false) and saturate the arena on every frame, not once.
````

**反証を通したあとの主張**

````text
Confirmed as stated, with a lower severity. snd_update calls ServiceDevice before core->Update(): see api/compose/c_api.cpp:134-135. ServiceDevice runs RetryDeviceInput at compose.cpp:627, and RefreshDeviceInfo, which records a new device through OnDeviceInfoChanged (device_profile_hook.cpp:20), also runs at compose.cpp:628. So both the first record and every retry write into the arena the game filled since the last update, never into the empty arena that core->Update() swaps in. A game that uses up the normal and reserve regions before every snd_update never gets the device input recorded. During that time snd_get_output_device_info and the device callback report the new kind, while the profile state keeps the old kind and the old spatial path, and no error is raised. Two documented promises are broken. The comment in device_profile_hook.cpp:8-9 says the device is "only delayed by one update". The header sentence for snd_set_device_callback (sonus.h:144, D-224) says the callback runs "after the automatic profile input of that update was recorded", but the callback still runs when the record fails. The implementer's test FullArenaRetriesTheDeviceInput (api_output_profile_test.cpp:795-813) fills the arena only once and steps with settle=true, and Settle() (api_rig.hpp:143) calls snd_update a second time, so the gap is never exercised. The input does land in the first update where the arena has room for one ApplySnapshot variant. It is held back only while the arena is exhausted at every update.
````

**反証の側の根拠**

````text
Code: c_api.cpp:131-138 calls ServiceDevice(*sys) and then sys->core->Update(). In compose.cpp:617-619, RetryDeviceInput is `if (sys.deviceInputPending) sys.deviceInputPending = sys.core->SetOutputDevice(sys.deviceInput) != SND_OK;`. compose.cpp:625-631 runs resume, then RetryDeviceInput, then RefreshDeviceInfo, then DeliverDeviceErrors, then DeliverDeviceChanged, so the callback is not conditioned on the record succeeding. At core/src/recorder.cpp:1003-1012, SetOutputDevice uses the same RecordVariant path as SetOutputLatencyOffset (recorder.cpp:1027-1031). The game's must-deliver variants therefore compete with the device input for the same normal and reserve bytes. Run: I checked that the reviewer's harness h1 (linked 20:37) is newer than the prebuilt libsonus_api.a and libsonus_core.a (20:25 and 20:24), then read h1.cpp:47-72. It uses arena 4 KiB, reserve 1 KiB, settle=false, one Send(HEADPHONES, 0x3), and then 300 frames that each call snd_set_output_latency_offset until it fails, followed by one Step. I ran `h1 --filter Starves`. Output: 'frame 0 n=212 pending-after-step=1 kind=0' through 'frame 250 n=212 pending-after-step=1 kind=0', then 'after 300 saturated frames: game recorded 63600 commands, info.kind=4 pending=1', then 'state ... kind=0 ... seff=1 ...', then 'h1.cpp:71: FAILED: s.device_kind == SND_DEVICE_KIND_HEADPHONES (lhs: 0, rhs: 4)'. I read the implementer's test at 795-813: it fills the arena once and then uses StepUntil with the Rig's default settle, and Settle() calls snd_update again at api_rig.hpp:143.
````

**反証の側の直し方の助言**

````text
The reviewer rated this major. I rate it minor because it needs the game to use up even the reserve region before every snd_update. In that state the game already gets SND_ERR_COMMAND_BUFFER_FULL on its own commands every frame, and the input lands in the first update where one variant fits. Still, the documented promise is false and the result is silent: the device reads headphones while the output stays on pan. Smallest fix: in snd_update, right after sys->core->Update() (c_api.cpp:135), add a call such as snd::compose::RetryDeviceInput(*sys) when deviceInputPending is set; this needs exposing the helper in system.hpp. The owner's arena has just been swapped for an empty one, so the record fits, and it is published by the next update. That makes 'delayed by one update' true. Then do one of two things: correct the sentence in sonus.h:144 / D-224 to say the input is recorded or queued for the next update, or skip or defer DeliverDeviceChanged while deviceInputPending is set. Add a test that uses settle=false (one snd_update per frame), fills the arena on every frame, and checks that the profile state reaches HEADPHONES within two updates.
````

### 指摘 semantics-2: ApiDownmix.EveryPairFollowsItsRule flakes because its test signal is a LOW_LATENCY synth with a wall-clock deadline; the downmix code is not the cause

- 場所: `api/test/api_downmix_test.cpp:79`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**主張**

````text
Run() plays the test signal as an SND_SYNTH_LOW_LATENCY synth. source/src/callback_kind.cpp:272-278 times every low-latency callback against one block of wall-clock time (deadlineNs_, :84). If one call (std::sin per sample on up to 8 channels, Debug build, machine under load) runs over, the voice is muted from the next block and demoted to Buffered. The capture then has silence at a block boundary, and the signal is shifted from there to the end. Comparing sample for sample with another system's capture fails for whichever pair hit the deadline, including output_downmix 0 and equal channel counts (the fast path, no bridge code at all). That explains 'a different pair each time'. CentreAndSurroundFoldIntoStereo (same Run) and ShortConfigLayoutsSoundAsBefore (CentreOnly synth, LOW_LATENCY, api_output_profile_test.cpp:643-649) carry the same risk.
````

**根拠**

````text
Harness <scratch>/refute/wp08/review-semantics/h2.cpp (RS2.Probe repeats Run() and compares each capture with the first). Alone: 0 of 400 (6->6) and 0 of 500 (6->2) differ. Three probes in parallel, 1500 runs each: 'iter 354: 16891 samples differ, frames 1792..10239 (ch 2); at first: 0 vs 0.164', 'iter 457: ... frames 4608..10239', 'iter 447: ... frames 4352..10239 (ch 1)'. Every first differing frame is a multiple of 256, and the bad run has 0 there. Second run with the source runtime's stats: 'iter 893: callbackDemotions 1' / 'iter 893: 26105 samples differ, frames 5888..10239 (ch 6)' for the 6->6 pair; every run that did not differ had 0 demotions. The real test: 1 failure in 80 runs ('render 6 on device 2, output_downmix 0').
````

**再現**

````text
build h2 with c2.sh / l2.sh in <scratch>/refute/wp08/review-semantics, then run three at once: IN=6 OUT=6 N=1500 ./h2 --filter Probe & IN=6 OUT=2 ... & IN=2 OUT=1 ... & wait
````

**直し方の案**

````text
Use a source with no wall-clock dependence for bit-exact comparisons: SND_SYNTH_BUFFERED together with the rig's Settle, a STATIC user buffer, or a bank asset per channel. Or at least assert sources->Stats().callbackDemotions == 0 for both runs and redo the pair when it is not 0, so a deadline miss is never reported as a downmix mismatch.
````

**反証を通したあとの主張**

````text
ApiDownmix.EveryPairFollowsItsRule (api/test/api_downmix_test.cpp:182-202) flakes because Run() (api_downmix_test.cpp:73-79) plays its signal as an SND_SYNTH_LOW_LATENCY synth. source/src/callback_kind.cpp:272-278 measures every low-latency call against a wall-clock budget of one block (deadlineNs_ = blockFrames*1e9/sampleRate, set at :84). If one call goes over that budget, the voice is muted from the next block on and demoted. Its capture is then silent from a 256-frame block boundary to the end, while the reference capture is not, so the sample-for-sample comparison fails. This happens for whichever pair missed the deadline, including output_downmix 0 and equal channel counts. The downmix/bridge code is not the cause. The same risk applies to CentreAndSurroundFoldIntoStereo (it uses the same Run()) and to ShortConfigLayoutsSoundAsBefore (CentreOnly synth with SND_SYNTH_LOW_LATENCY, api/test/api_output_profile_test.cpp:643-649). I did not run those two under load.
````

**反証の側の根拠**

````text
Code check: Run() at api_downmix_test.cpp:73-79 sets d.mode = SND_SYNTH_LOW_LATENCY. The test then compares got.samples == want with ==, where want = Matrix(ref) or OldRule(ref) and ref is another system's capture (:186-196). callback_kind.cpp:272-278 takes t0 = NowNs(), calls the callback, and if NowNs()-t0 > deadlineNs_ stores muted=1 and demote=1. At :269, a muted voice produces silence. deadlineNs_ is computed at :84.
I read the reviewer's harness h2.cpp (review-semantics/h2.cpp). It is a faithful copy of Run(): the same config, WaitRefill, ClearCapture, LOW_LATENCY synth and 40 steps. It also reads sources->Stats().callbackDemotions.
Re-run under parallel load from my dir verify-semantics/ (outputs in a.out, b.out, c.out): `IN=6 OUT=6 N=800 h2 --filter Probe & IN=6 OUT=2 ... & IN=2 OUT=1 ... & wait`. Results:
'iter 386: callbackDemotions 1' / 'iter 386: 29177 samples differ, frames 5376..10239 (ch 6); at first: 0 vs -0.0736249089'
'iter 639: callbackDemotions 1' / 'iter 639: 33784 samples differ, frames 4608..10239 (ch 6); at first: 0 vs -0.190211296'
'2 of 800 runs differ (6->6)', '0 of 800 (6->2)', '0 of 800 (2->1)'.
What this shows:
- Each differing run had exactly one demotion, and no run without a demotion differed.
- The first differing frame is a multiple of 256 (5376 = 21*256, 4608 = 18*256), the bad capture has 0 there, and it stays wrong to the end.
- The 6->6 pair with output_downmix 0 takes the plain copy path with no bridge code, and it still fails.
This matches the reported test failure 'render 6 on device 2, output_downmix 0' (review-semantics/flake.txt).
````

**反証の側の直し方の助言**

````text
This is a test-only fix. The downmix code needs no change. Smallest correct fix: in Run() (api_downmix_test.cpp:79), and in the CentreOnly synth in api_output_profile_test.cpp:647, use a source whose output does not depend on wall-clock time for bit-exact comparisons: SND_SYNTH_BUFFERED combined with the rig's settle/refill wait (other api tests already do this, e.g. api_synth_test.cpp:205), a static user buffer, or a bank asset. A cheaper alternative: return sources->Stats().callbackDemotions from Run() (as indep_fix_test.cpp:128 does) and retry the pair when either capture had a demotion, or fail it with a distinct message. Either way, a missed deadline is never reported as a downmix mismatch.
````

## 観点: tests

### 確かめて問題が無かったこと

Mutation testing (35 mutants). Each mutant compiled with the build's own flags into a copy of libsonus.a, and all 30 api test binaries relinked in scratch (harness <scratch>/mutate.py, results in <scratch>/mut_phase1.jsonl and mut_phase2.jsonl).

Killed by this package's tests:
- c_api_profile.cpp: kind check skipped (P2); wrong mode forwarded (P4: AUTO->MANUAL; P4b: OFF->AUTO); wrong kind (P5); wrong id (P6); offset sign flipped (P7); offset sent as a float (P7b); bytes written past 96 into a 104-byte struct (P8); caller struct_size not kept (P9); state of the previous call returned (P10); size check off by 4 (P11).
- c_api_binaural.cpp: struct_size lost (B2); write past 40 (B3); quality dropped (B5); render_channels dropped (B6).
- device_profile_hook.cpp: SetOutputDevice not called (H1); channels passed as layout (H3); transport dropped (H5).
- compose.cpp: retry dropped (C1); downmix applied with output_downmix 0 (C2); wrong centre row (C3); wrong surround rows (C4); fold when in < out (C5); matrix not recomputed at a format change (C6); transposed matrix (C7); LFE kept (C9).
- config_check.cpp: a shorter layout keeps downmix 1 (K1).

Survivors besides those in the findings, judged equivalent:
- P1 (mode check removed), P3 (offset check removed; the one kill in phase 2 was the unrelated flaky race at indep_output_device_test.cpp:1492) and P3b (NaN-only check): core::System::SetOutputProfileMode and SetOutputLatencyOffset (core/src/recorder.cpp:1013-1029) check the same ranges, so the only observable difference is which error wins when an unregistered thread passes a bad value.
- C8 (retry after the refresh instead of before): a successful refresh clears the pending flag.

Determinism:
- api_output_profile_test: 0 failures in 100 runs alone and 50 under load. Its windows (StepUntil, Step(30/100) before reading captured windows, static click windows 30 blocks before each report) leave room for the 3-block render-ahead. Its only exact cross-run comparison (ShorterConfigLayoutsSoundAsBefore) uses bank PCM for the 2-channel case and silence for the 6-channel case.
- No test asserts wall-clock or CPU time. The only time limits are the rig's 20 s refill timeouts and the refillTimeouts == 0 check.
- The LatencyOffset residual method only counts beats drained with no block rendered in between, which is sound.

Coverage of the brief's tests 1-12 and the downmix list: each one is present, with the weaknesses noted in the findings.

Praesidium, run from outside the worktree (node /home/user/Revisor/src/praesidium/cli.mjs --repo <wt> --base 979a121): status "passed", findings [], nativeUnits 98, nativeScope changed. praesidium.json has units for both new tests (core/test and dsp/include included). The existing units of c_api_profile.cpp, c_api_binaural.cpp and device_profile_hook.cpp already list livelink/include.

The file-local SnapshotEntryOk duplicates three lines of c_api.cpp's EntryOk, as the brief decided. Both call the shared livelink::RuleOf(...).api, so the rule itself cannot drift; only the wrapper is duplicated.

Other checks:
- Comments in the new code are in English.
- The new code has no log calls, so the device name cannot reach a log.
- clang++-18 -Wconversion -Wsign-conversion on api_downmix_test.cpp: 0 warnings.
- api_create_test's OneThreeFunctionsRefuseNull keeps 'nothing written' for a NULL system.

### 確かめていないこと

- MSVC /W4 /WX: no MSVC here. Checked by reading and with clang -Wconversion only. SonusOptions.cmake disables C4324, so the alignas guard structs do not warn.
- No clang-18, ASan/UBSan, TSan or MinGW configuration was built for this lens.
- I made no base worktree (979a121), so the implementer's claim that the driver's format-change silence also exists before 1.3 is unverified, though driver_core.cpp:270-282, which this package does not touch, shows that behaviour.
- The 'return the state of the previous block' mutant was approximated as the previous query's result, not core's previous block, because the snapshot lives in core (WP-07).
- I did not test whether core's freeze semantics make the H2 order difference audible; the finding is about the missing test.
- The flaky indep_output_device_test.cpp:1492 failure seen once during phase 2 belongs to WP-05 and was not investigated.
- No findings were dropped.

### 指摘 tests-1: api_downmix_test's sample-for-sample comparisons across runs depend on wall-clock time: a LOW_LATENCY synth that misses its 5.33 ms deadline is demoted. This is the cause of the known flake

- 場所: `api/test/api_downmix_test.cpp:78`
- 指摘した側の重さ: major
- 反証の判定: partially-confirmed（重さ minor）

**主張**

````text
Run() plays the test signal as a SND_SYNTH_LOW_LATENCY synth (line 78; the same in ChannelChangeAtRunTimeSwitchesTheMatrix, line 243). source/src/callback_kind.cpp:271-278 times each low-latency callback against wall-clock time. If one call takes longer than deadlineNs_ (one block = 256/48000 s = 5.33 ms, callback_kind.cpp:84), for example because the audio thread was preempted, the voice is muted from the next block and demoted to Buffered. Everything after that differs from a run that was not demoted. EveryPairFollowsItsRule (:194), OlderLayoutsKeepTheDrop (:212/:217) and CentreAndSurroundFoldIntoStereo (:175) compare one run's capture exactly with a transform of another run's capture, so any demotion in either run fails them. That is why the failing (render, device, output_downmix) pair is random and why output_downmix 0 fails too. When the reference run of a row is the one demoted, every pair of that row fails at once. ChannelChange is exposed as well: a demotion inserts a block of zeros and then restarts without a fade, which its step check rejects. The bridge code is not at fault. The test measures the scheduler, which breaks the rule of CONTRACTS.md line 338: tests switch off wall-clock-dependent behaviour so a busy machine does not change results.
````

**根拠**

````text
Harness <scratch>/h/flake.cpp is a copy of Run() that also reads PartsOf(sys).sources->Stats().callbackDemotions. 8->2 with 4000 runs: '2 of 4000 runs differ from the first; 3 runs had a LOW_LATENCY demotion, 2 of them differ; ref demotions 0'. Both differing runs had 'demotions in this run: 1'. The first difference is at a block boundary (frames 6400 and 2816), followed by exactly 256 zero frames, max |diff| 0.989244. An earlier 3000-run pass: 2 differing runs, first difference at frames 3584 and 4352. Forced reproduction <scratch>/h/spin.cpp: the callback busy-waits 7 ms once, at call 14, in the second run. Result: 'demotions in this run: 1 ... first diff frame 4608 ... zero in got 256 ... max |diff| 0.989244', the same signature. Test binary loops: api_downmix_test alone 1/100 failed ('api_downmix_test.cpp:217: FAILED: got8.samples == OldRule(ref8, 2)', OlderLayoutsKeepTheDrop). Under load (4 busy loops plus the other binary in parallel) 2/50 failed: run 22 'FAILED: same render 1 on device 1, output_downmix 1' and every other render-1 pair (the reference was demoted); run 46 'FAILED: same render 4 on device 1, output_downmix 0'. api_output_profile_test: 0/100 alone and 0/50 under load. Its only low-latency synth (api_output_profile_test.cpp:647) produces silence in both compared runs, so a demotion cannot show there.
````

**再現**

````text
<scratch> = <scratch>/refute/wp08/review-tests. Natural failure: cd <scratch>/h && N=4000 RC=8 DC=2 ./flake (log in flake82c.log). Forced: N=3 SPIN_AT=14 RC=8 DC=2 ./spin. Loops: <scratch>/loop.sh <worktree>/build/api/test/api_downmix_test 100 tag, and <scratch>/loadloops.sh.
````

**直し方の案**

````text
Do not use SND_SYNTH_LOW_LATENCY in tests that compare runs. Use the default buffered mode with rig.settle = true (Settle waits for the workers, so the ring is always full), or play a PCM asset from a test bank. At minimum, assert parts.sources->Stats().callbackDemotions == 0 in each Run and repeat the run when it is not 0, so a scheduler hiccup cannot pass for a bridge defect. Apply the same change to ChannelChangeAtRunTimeSwitchesTheMatrix.
````

**反証を通したあとの主張**

````text
Confirmed for the comparisons between runs. Run() (api/test/api_downmix_test.cpp:78) plays a SND_SYNTH_LOW_LATENCY synth. source/src/callback_kind.cpp:271-278 compares each call's wall-clock time with deadlineNs_ (256/48000 s, :84). If one call overruns, the voice is muted, demoted and comes back with a different signal. That makes EveryPairFollowsItsRule (:194) fail at random, with any (render, device, output_downmix) pair, including output_downmix 0 and same-width pairs. OlderLayoutsKeepTheDrop (:212/:217) and CentreAndSurroundFoldIntoStereo (:175) rely on the same comparison between runs, so a demotion can break them too. Every EveryPair mismatch I saw occurred together with a demotion.

Not confirmed for ChannelChangeAtRunTimeSwitchesTheMatrix. A forced demotion does break it. But its natural failures (about 1%, more often than EveryPair's) mostly happen with callbackDemotions == 0, after the 1->2 device change. So this test has a second timing-dependent flake whose cause I did not find, and the suggested fix will not cure it.

The citation is also too broad. CONTRACTS.md:338 is specifically about the load LOD (lod_down_blocks = 0), not a general rule against wall-clock behaviour. The spirit applies, but no written rule is broken.
````

**反証の側の根拠**

````text
Code: api_downmix_test.cpp:78 and :243 set d.mode = SND_SYNTH_LOW_LATENCY. callback_kind.cpp:84 sets deadlineNs_ = blockFrames*1e9/sampleRate. callback_kind.cpp:273-277: if NowNs()-t0 > deadlineNs_ then muted=1 and demote=1.

Reviewer's forced reproduction, rerun by me (<rt>/review-tests/h, `N=3 SPIN_AT=14 RC=8 DC=2 ./spin`): 'demotions in this run: 1 ... first diff frame 4608 ... zero in got 256 ... max |diff| 0.989244'. Without SPIN_AT, 0 of 3 runs differ. Reproduced.

My harness <scratch>/refute/wp08/verify-tests/ep.cpp is the test file with only Capture.dem added (read from PartsOf(sys).sources->Stats().callbackDemotions), looping the full EveryPair body. `N=150 ./ep` (log ep150.log): 'it 76 MISMATCH 6->6 dm 0 got.dem 1 ref.dem 0 first frame 6912', 'it 92 MISMATCH 6->8 dm 1 got.dem 1 ref.dem 0 first frame 9216', 'SUMMARY iterations 150 pair-runs 7500 mismatches 2 (demotion involved 2, none 0) demoted runs 3'. Both mismatches had a demotion. One is a same-width pair with output_downmix 0, so the bridge is not involved. The reviewer's flake82c.log agrees: 2 diffs in 4000 runs, both with demotions.

Contrary evidence for ChannelChange: the unmodified api_downmix_test binary, 70 runs: 2 failures, both ChannelChange (':294 cuts <= 2u' and ':289 step 0.094880 at 16384 is not the driver's format-change silence'), no EveryPair failure. My copy of that test with the demotion count added (verify-tests/cc.cpp):
- `N=400 ./cc`: 'fails 4 (with demotion 0, without 4); demoted runs 0'.
- A second N=400: 'fails 4 (with demotion 1, without 3)'.
- The failures without demotion all come after the second device change (s2 = 15360). Example: 'step 0.09488 at 16384 ... zeros-following 0'. Another: 512 zeros at 15872, then a step out of silence at 16640.
- Forcing a 7 ms spin at call 20 gives 'FAIL ... demotions 1' 3 of 3 times.

The ChannelChange part of the claim is therefore true only as an extra exposure, not as the explanation of its observed flake.

Not run: the claim that buffered mode with rig.settle (api_rig.hpp:164, settle defaults to true at :200) makes the runs bit-identical.
````

**反証の側の直し方の助言**

````text
For Run() (EveryPair, OlderLayouts, CentreAndSurround), the smallest fix is to drop `d.mode = SND_SYNTH_LOW_LATENCY` and use the default SND_SYNTH_BUFFERED; Rig.settle is already true. Then check that 1000+ runs are bit-identical. Alternatively, keep the mode, read PartsOf(r.sys).sources->Stats().callbackDemotions in Run(), and repeat the capture (or fail with a clear 'scheduler demotion' message) when it is not 0.

ChannelChangeAtRunTimeSwitchesTheMatrix needs the same change, but it also needs its own investigation. It fails about 1% of the time without any demotion, after the 1->2 device change, either with a step that is not into silence or with silence that ends without a fade. A likely suspect is the timing of EmitEvent / the driver's format switch relative to the stereoEnd/monoEnd split the test assumes, but this is not established. The finding should not claim this flake is fixed by the mode change. The finding should cite CONTRACTS.md:338 as an analogy, not as the rule broken. This is a test-reliability issue only: no product defect was shown.
````

### 指摘 tests-2: The S4 order and timing (device input recorded before the game's device callback of the same update) is not tested: a mutant that delays the input to the next update survives every api suite

- 場所: `api/test/api_output_profile_test.cpp:207`
- 指摘した側の重さ: major
- 反証の判定: partially-confirmed（重さ minor）

**主張**

````text
The brief (section 3) and FINAL seam S4 require the hook to record the device in the update that detects it, before the game's device callback, so a game that calls snd_select_output_profile or snd_set_output_profile_mode from its callback records after it. Mutant H2 replaces the SetOutputDevice call in OnDeviceInfoChanged with 'deviceInputPending = true;'. The device then reaches core one update late, through RetryDeviceInput, after the callback, so a setter called from inside the callback is recorded first. The mutant survives api_output_profile_test, api_downmix_test and all 28 other api / indep api tests. Two reasons. No test calls any profile function from inside the device callback. And DeviceChangeSwitchesTheProfile and the other cases look for the profile switch with StepUntil over 400 blocks (kMaxSteps, 2.1 s), so delays of one update or more cannot be seen. Brief test 1 asks for the switch 'within the following blocks'.
````

**根拠**

````text
<scratch>/mut_phase1.jsonl: {"mutant": "H2_defer_after_callback", "killed_by": []}. <scratch>/mut_phase2.jsonl (28 other api tests): H2_defer_after_callback SURVIVED. Mutant text: device_profile_hook.cpp 'sys.deviceInputPending = sys.core->SetOutputDevice(sys.deviceInput) != SND_OK;' changed to 'sys.deviceInputPending = true;'. Test shape: api_output_profile_test.cpp:207-221 (Send; Step(1); StepUntil(... 400 steps)).
````

**再現**

````text
cd <scratch> && python3 mutate.py api_output_profile_test,api_downmix_test H2_defer_after_callback (mutate.py rebuilds the mutated object into a copy of libsonus.a and relinks the tests in the scratch directory).
````

**直し方の案**

````text
Add a case where the device callback calls snd_select_output_profile(sys, UNKNOWN, 0) (freeze) or snd_set_output_profile_mode(OFF), and assert the result that follows from recording order device -> game call. Also bound the switch latency: after the report and Step(1), the TRANSITIONING flag or device_kind must show within render-ahead + 2 blocks, not 400.
````

**反証を通したあとの主張**

````text
The code is correct. The order is right: ServiceDevice (api/compose/compose.cpp:624-630) runs RetryDeviceInput, then RefreshDeviceInfo, which calls OnDeviceInfoChanged and so SetOutputDevice (device_info.cpp:210, device_profile_hook.cpp:21), then DeliverDeviceChanged. So the device is recorded in the same update as the report and before the game's callback.

What does hold is a gap in the tests. No api test checks the latency or the order of the S4 recording. Mutant H2 makes the device reach core one update late, through RetryDeviceInput, which runs after the callback. It survives api_output_profile_test, api_downmix_test, api_device_hook_test, api_device_test, api_indep_device_test and api_indep_output_device_test. I re-ran those six myself; the reviewer reports the other suites survive too.

Two parts of the finding are narrower than stated:
(a) The mutant is visible. It differs from the real code on exactly two observable points: device_kind is still UNKNOWN one Step after the report (correct code already shows HEADPHONES with TRANSITIONING set), and change_count is +1 higher when the callback sets mode OFF.
(b) The suggested freeze test (snd_select_output_profile(UNKNOWN, 0) from the callback) would not kill this mutant. The final state is the same either way.

The brief puts "the game changing the mode / selecting a profile inside the device callback" under "Attack surface for the independent tester" (WP-08 brief lines 160-175). Its test 1 only says "within the following blocks". So this is a coverage gap, not a breach of the implementer's required test list.
````

**反証の側の根拠**

````text
1. Code order. compose.cpp:624-630 runs ResumeDevice, RetryDeviceInput, RefreshDeviceInfo (which calls OnDeviceInfoChanged, device_info.cpp:210), DeliverDeviceErrors, DeliverDeviceChanged. device_profile_hook.cpp:21 records the device synchronously. This matches brief section 3 and seam S4.

2. Mutant survives (re-run). I copied the reviewer's mutate.py into <scratch>/refute/wp08/verify-tests/ and ran `python3 mutate.py api_output_profile_test,api_device_hook_test H2_defer_after_callback` and then `... api_downmix_test,api_indep_device_test,api_device_test,api_indep_output_device_test H2_defer_after_callback`. Both returned `"killed_by": []` with rc 0 for every suite. The ar member name matches (device_profile_hook.cpp.o in libsonus.a), so the mutant object really replaces the original.

3. Mutant is observable. I wrote my own probe, <scratch>/refute/wp08/verify-tests/order_probe.cpp. It uses the api_output_profile_test compile flags and the same link line, and I linked it once against the original libsonus.a (probe_base) and once against the mutant one (probe_mut). Results:
- After Send(HEADPHONES, 0x3) and Step(1): base gives `kind=4 flags=0x20 spatial=2`; mutant gives `kind=0 flags=0x20 spatial=1`. From step 2 on, the two are identical.
- Callback calls snd_set_output_profile_mode(OFF), then 100 steps: base gives `mode=2 kind=4 spatial=1 stage=1 src=0 cc=2`; mutant gives the same with `cc=3`.
- Callback calls snd_select_output_profile(UNKNOWN, 0): identical in both (`mode=1 kind=4 spatial=2 stage=1 src=1 cc=2`).
- Manual BUILTIN_SPEAKER, then AUTO set from the callback: identical in both.

4. Test shape. api_output_profile_test.cpp:207-221 checks only dc.calls after Step(1), then StepUntil with kMaxSteps=400 (line 32). No api test installs a device callback that calls a profile setter.

5. Scope. WP-08 brief lines 95-110 list the implementer's tests 1-5; test 1 says "within the following blocks". The callback case is under "Attack surface for the independent tester" (line 167).
````

**反証の側の直し方の助言**

````text
No code change is needed. Smallest test change: in api_output_profile_test.cpp, ApiOutputProfile.DeviceChangeSwitchesTheProfile, right after `Send(...HEADPHONES...); r.Step(1);` (around line 208), add `SND_CHECK_EQ(State(r.sys).device_kind, SND_DEVICE_KIND_HEADPHONES);`. Measured: the real code already passes this after one Step, and the mutant fails it.

Optionally, add a case where the device callback calls snd_set_output_profile_mode(OFF). Assert mode OFF, source NONE, and change_count == the value before the report + 2: the real code gives 2, the mutant gives 3. Do not use the suggested freeze variant: it does not tell the two orders apart.
````

### 指摘 tests-3: Arena-full retry is tested with a single report only: a mutant where an older pending device input overwrites a newer one survives

- 場所: `api/test/api_output_profile_test.cpp:795`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed（重さ minor）

**主張**

````text
Brief test 11 and the attack surface ('final state = last report; no leak of pending inputs') need the newest device to win while the input is pending. FullArenaRetriesTheDeviceInput sends one report while the arena is full. Mutant H4 adds 'if (!sys.deviceInputPending)' before the assignment of sys.deviceInput, so the first pending device is kept and later reports are discarded until a recording succeeds. It survives every api suite. The code under review is correct: it always overwrites. Only the test is missing.
````

**根拠**

````text
mut_phase1.jsonl and mut_phase2.jsonl: H4_older_pending_wins SURVIVED in all 30 api test binaries.
````

**再現**

````text
cd <scratch> && python3 mutate.py api_output_profile_test,api_downmix_test H4_older_pending_wins
````

**直し方の案**

````text
In test 11, keep the arena full across two updates. Report HEADPHONES, snd_update, then report BUILTIN_SPEAKER while it is still full. Free the arena and assert the profile ends at COMPACT_SPEAKER with deviceInputPending cleared.
````

**反証を通したあとの主張**

````text
The facts hold: FullArenaRetriesTheDeviceInput (api/test/api_output_profile_test.cpp:795-814) sends only one device report while the owner's arena is full. No api test sends a second, newer report while deviceInputPending is still set. As a result, mutant H4 survives. H4 adds `if (!sys.deviceInputPending)` before the assignment at api/compose/device_profile_hook.cpp:20, so an older pending device is re-recorded and the newer report is lost for good. The code under review is correct: it always overwrites deviceInput, and RetryDeviceInput (compose.cpp:617-619) re-records whatever is current. One correction: this does not break brief test 11 as written. Test 11 (WP-08 brief :127-128) asks for one report, the profile following it, and deviceInputPending being cleared, and the existing test does exactly that. The 'final state = last report; no leak of pending inputs' requirement comes from the brief's 'Attack surface for the independent tester' section (:165-166), not from the implementer's test list. So this is a test-coverage gap for a guarantee the design wants, not a deviation from the brief and not a code defect.
````

**反証の側の根拠**

````text
Code: api/compose/device_profile_hook.cpp:20-21 assigns sys.deviceInput unconditionally, then sets deviceInputPending = SetOutputDevice(...) != SND_OK. compose.cpp:617-619 RetryDeviceInput re-records sys.deviceInput while pending, and ServiceDevice calls it before RefreshDeviceInfo (:627). The only api test that touches deviceInputPending or fills the arena for the device path is api_output_profile_test.cpp:795-814. Its only other COMMAND_BUFFER_FULL hit is :940, a latency setter from another thread. QueriesAndSettersFromOtherThreadsDuringSwitches (:916) does check that the last report wins, but with a normal-size arena, so the pending path is never taken. I re-checked the reviewer's harness: it recompiles the mutated object, `ar r`s it into a copy of libsonus.a and relinks. To check that it really injects mutants, I ran control mutant C1_no_retry alongside H4. I copied mutate.py, lib_compile.txt and links.txt into <scratch>/refute/wp08/verify-tests/ and ran `python3 mutate.py api_output_profile_test H4_older_pending_wins C1_no_retry`. Output: {"mutant": "H4_older_pending_wins", "killed_by": [], ... rc 0}. {"mutant": "C1_no_retry", "killed_by": ["api_output_profile_test"], FAILED ApiOutputProfile.FullArenaRetriesTheDeviceInput at :810}. The control is killed, so the harness works, and H4 really survives. I did not rerun the reviewer's other 29 binaries; their mut_phase2.jsonl reports that H4 survives them all, and I did not check that independently. Derivation of why H4 is a real bug class: arena full, report A, so pending = true and deviceInput = A. Report B arrives while still full: under H4, deviceInput stays A and pending stays true. The arena frees up, the retry records A and pending becomes false. From then on B is never recorded, and the profile stays on A until the next device change.
````

**反証の側の直し方の助言**

````text
Test-only change; the code needs nothing. In FullArenaRetriesTheDeviceInput, add a second report that arrives while the first is still pending. snd_report_output_device only marks the info dirty, and snd_update publishes and frees the arena after the device step. So the arena has to be refilled before the second update. The steps: fill the arena, Send(HEADPHONES), snd_update (check that deviceInputPending is set), refill with snd_set_output_latency_offset until SND_ERR_COMMAND_BUFFER_FULL, Send(BUILTIN_SPEAKER), snd_update (check that deviceInputPending is still set). Then StepUntil device_kind == BUILTIN_SPEAKER and stage == COMPACT_SPEAKER, and check !deviceInputPending. Mutant H4 fails this test, because the profile would end on HEADPHONES.
````

### 指摘 tests-4: snd_binaural_info fields voice_limit, voices_binaural and voices_full are not pinned: filling voice_limit from capacity, or swapping the two voice counts, survives

- 場所: `api/test/api_output_profile_test.cpp:566`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**主張**

````text
Mutant B1 sets full.voice_limit = b.capacity in c_api_binaural.cpp. Mutant B4 swaps voices_binaural and voices_full. Both survive all 30 api test binaries. No case reads voice_limit. The only check on the voice counts (voices_full == 1 at line 233) holds for both mappings with one voice in full binaural. The sonus.h comment (types.h:615-626) says VIRTUALISER gives voice_limit / voices_binaural / voices_full == 0, while capacity stays 16. The SurroundRecipe headphones run is on that path, but it asserts only path, requested and mode_weight.
````

**根拠**

````text
mut_phase1/2.jsonl: B1_voice_limit_capacity SURVIVED, B4_voices_swapped SURVIVED. Mutants of capacity, render_channels, quality, struct_size and the guard bytes were killed (B2, B3, B5, B6).
````

**再現**

````text
cd <scratch> && python3 mutate.py api_output_profile_test,api_downmix_test B1_voice_limit_capacity B4_voices_swapped
````

**直し方の案**

````text
In SurroundRecipe's 6-channel headphones run, assert hp.bin.voice_limit == 0, voices_binaural == 0 and voices_full == 0 with capacity != 0. In test 1, assert voice_limit == capacity (16, LOD off).
````

**反証を通したあとの主張**

````text
No test in the worktree checks what snd_get_binaural_info writes to voice_limit, voices_binaural or voices_full, apart from a single voices_full == 1 check (api/test/api_output_profile_test.cpp:233). That check has one fully binaural voice, so voices_binaural == voices_full == 1 and swapping the two fields cannot be caught. So the mutants voice_limit = capacity (B1) and the voices_binaural/voices_full swap (B4) in api/compose/c_api_binaural.cpp:23-25 go undetected. The VIRTUALISER contract (types.h:615-616: voice_limit, voices_binaural and voices_full are 0) is not asserted either. SurroundRecipe's headphones run (api_output_profile_test.cpp:776-781) asserts only path, spatial_effective, requested, mode_weight and channel energies. The production mapping itself is correct. This is a test gap, not a code defect.
````

**反証の側の根拠**

````text
I did not rebuild the mutants. The result rests on a grep, my own reading of the code, and the reviewer's logs.
(1) Grep over every .cpp/.hpp/.c file in the worktree outside build/ for voice_limit|voices_binaural|voices_full. The fields are written only in c_api_binaural.cpp:23-25. The only runtime read is api_output_profile_test.cpp:233 (`SND_CHECK_EQ(b.voices_full, 1u)`). contract/test/indep_contract13_test.cpp:105-107 has offsetof static_asserts, which check layout, not values. So no case anywhere reads voice_limit, and B1 survives on any input.
(2) Line 233 runs after PlayAt plays a single voice ("noise3d") and mode_weight has reached 1.0, so voicesBinaural and voicesFull are both 1. The swap writes the same two values and passes.
(3) The size/guard case at api_output_profile_test.cpp:559-573 checks struct_size, the guard bytes, capacity (16), render_channels, path and quality, but none of the three voice fields.
(4) SurroundRecipe's headphones run (lines 776-785) checks hp.bin.path == VIRTUALISER, requested and mode_weight. It never checks the three fields that types.h:615-616 says must be 0 on that path.
(5) The reviewer's harness (refute/wp08/review-tests/mutate.py) uses the exact text substitutions B1 and B4 at lines 35 and 38, and rebuilds into a copy of libsonus.a, not the worktree. Its logs mut_phase1.jsonl and mut_phase2.jsonl record both mutants with killed_by [] across api_output_profile_test, api_downmix_test and the other 28 api binaries. That matches the derivation above.
````

**反証の側の直し方の助言**

````text
Change only the tests:
(a) In SurroundRecipe's 6-channel headphones run, add `SND_CHECK(hp.bin.capacity != 0u); SND_CHECK_EQ(hp.bin.voice_limit, 0u); SND_CHECK_EQ(hp.bin.voices_binaural, 0u); SND_CHECK_EQ(hp.bin.voices_full, 0u);`.
(b) Catch B1 by checking voice_limit against a value that differs from capacity. In DeviceChangeSwitchesTheProfile, `voice_limit == capacity (16)` only holds if LOD does not lower the limit, so make sure LOD is off in Config() first.
(c) Catch B4 with a state where the two counts differ. Either sample during the crossfade, when voices_binaural >= 1 and voices_full == 0, or play one voice while voice_limit is low.
````

### 指摘 tests-5: The leftover independent-tester case is still called StubsReturnNotImplemented, under a stale 'C6: ... stubs ... NOT_IMPLEMENTED, nothing written' comment, and now checks only that a system updates

- 場所: `api/test/indep_config13_test.cpp:546`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**主張**

````text
8904ac4 removed the body of IndepConfig13.StubsReturnNotImplemented: the 5 C checks, the 5 C++ wrapper checks, 2 memcmp checks and 4 locals. It left the comment at :546-547 ('stubs until WP-08 (F16): NOT_IMPLEMENTED, nothing written') and the case name. What remains is Rig + 'The system still works after the calls.' + snd_update == OK, and there are no calls left. A reader or a test-name filter takes it as proof that the stubs exist. Nothing of substance was lost, because the real assertions now live in the implementer's api_output_profile_test.cpp:517-603: a refused size writes nothing (memcmp, valid sys, INVALID_ARGUMENT) and the wrappers map Ok / InvalidArgument. But the independent suite (FINAL section 4, line 486: independent testers write indep_* files from FINAL and the attack surface) no longer covers C6 at all. The file is not in the brief's owned list. The change is disclosed as difference 2.
````

**根拠**

````text
git show 8904ac4 -- api/test/indep_config13_test.cpp shows 17 lines removed and none added. Current file lines 546-554 hold the stale comment, the name, the Rig, a comment 'after the calls' with no calls, and snd_update.
````

**再現**

````text
none (by reading)
````

**直し方の案**

````text
Give the case back to the independent tester, renamed for example OneThreeFunctionsRefuseBadArguments, with the converted assertions: on a valid system, struct_size 0 / 92 -> INVALID_ARGUMENT with nothing written (memcmp), and the C++ wrappers mapping InvalidArgument. Or delete the case and its comment. Do not keep a name that states the opposite of the behaviour.
````

**反証を通したあとの主張**

````text
Confirmed, and the staleness goes further than reported. 8904ac4 removed 17 lines from IndepConfig13.StubsReturnNotImplemented and added none: the 5 C NOT_IMPLEMENTED checks, the 5 C++ wrapper checks, 2 memcmp checks and 4 locals. What remains at api/test/indep_config13_test.cpp:546-554 is the comment 'C6: ... stubs until WP-08 (F16): NOT_IMPLEMENTED, nothing written', the case name, a Rig, the comment 'The system still works after the calls.' with no calls left, and snd_update == OK. The case still passes. The file header is also stale. Line 1 still says 'the 1.3 stubs'. Lines 18-20 still describe C6 as stubs returning SND_ERR_NOT_IMPLEMENTED / Result::NotImplemented, and line 20 says 'WP-05 / WP-08 replace this case', which WP-08 did not do: it emptied the case instead. No behaviour coverage was lost overall, because api_output_profile_test.cpp:517-603 (ArgumentsAndStructSizes) checks refused sizes 0/4/92/95 with memcmp (nothing written) and the wrapper mapping to InvalidArgument. What is gone is the independent suite's coverage of C6. The brief's owned list (WP-08 brief :16-22) names api_create_test.cpp but not indep_config13_test.cpp. The implementer disclosed the change as difference 2.
````

**反証の側の根拠**

````text
Commands run in the worktree:
1. `git show 8904ac4 -- api/test/indep_config13_test.cpp` gives the hunk `@@ -549,23 +549,6 @@`, which only removes lines: the 4 locals, 5 `SND_ERR_NOT_IMPLEMENTED` checks, 2 memcmp checks, the 'C++ wrappers map the code' comment and 5 `Result::NotImplemented` checks.
2. `sed -n 546,554p` shows the stale C6 comment, `SND_TEST(IndepConfig13, StubsReturnNotImplemented)`, the Rig, '// The system still works after the calls.' and `SND_CHECK_EQ(snd_update(sys), SND_OK);`.
3. `sed -n 1,25p` shows that the header line 1 ('and the 1.3 stubs') and lines 18-20 (C6 = NOT_IMPLEMENTED, 'WP-05 / WP-08 replace this case') were not updated.
4. `build/api/test/api_indep_config13_test --filter Stubs` prints `[ OK ] IndepConfig13.StubsReturnNotImplemented`, 1 run, 0 failed. So the test passes while asserting nothing about the five functions.
5. api_output_profile_test.cpp:517-528 loops over struct_size {0,4,92,95}, expects INVALID_ARGUMENT, and uses memcmp with guard bytes. :555 and :599 cover the binaural memcmp and the wrapper's InvalidArgument. This supports 'nothing of substance lost'.
6. The WP-08 brief :16-22 lists api_create_test.cpp among the owned files and does not list indep_config13_test.cpp. FINAL.md §4 says 'Independent testers write `indep_*` files only'.
7. The implementer report, line 16 (difference 2), discloses exactly this removal.
````

**反証の側の直し方の助言**

````text
Smallest correct fix: rename the case so its name no longer states the opposite of the behaviour, and update its comment at :546-547 and the header at lines 1 and 18-20. The 'after the calls' comment must also go or be made true. The better fix is to have the independent tester (it is their file, under FINAL §4) restore C6 from FINAL F14/F16 as converted assertions. For example, a case called OneThreeFunctionsRefuseBadArguments on a valid system would check that struct_size 0 and 92 give SND_ERR_INVALID_ARGUMENT with nothing written (memcmp), that null pointers are refused, and that the C++ wrappers return Result::InvalidArgument. Otherwise, delete the case together with the C6 comments. The behaviour itself is already covered by api_output_profile_test, so this is a test-bookkeeping defect and not a product defect.
````

