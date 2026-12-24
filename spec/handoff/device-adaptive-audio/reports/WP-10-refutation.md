# WP-10: 反証の結果の原文

対象のコミット: 3905e79（コードは 73823c6 と同じ。基準 979a121）。観点ごとに 1 人が差分を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語）。2026-12-04 04:14 UTC に始め、05:41 UTC ごろ終わった。3 つの観点とも返り、落ちたものと確かめられなかった指摘は 0。指摘 16 件（重なりを除くと 12 件）。反証で退けられたものは無い。

整理したものは `../STATUS.md` 5 節「10（ライブリンク 1.2）の反証の結果」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/wp10/`）にあって、ブランチには入れていない。

## 観点: protocol（凍結のプロトコルヘッダ、送受信・サーバ・クライアント、敵対的な相手、両向きの版）

### 確かめて問題が無かったこと

All harnesses are under /home/user/sonus-refute/scratch/wp10/review-protocol/. Each was built with harness/build.sh against build/ (gcc Debug), build-tsan/, and my own ASan+UBSan build in asan/.

(1) Frozen header. `git diff 979a121 3905e79 -- livelink_protocol.hpp | grep '^-[^-]'` shows only the kProtocolMinor line. I generated a probe from the 979a121 header (hdr/gen.py: all 39 structs with sizeof and every member's offsetof/sizeof, 76 enumerators, 11 constants, FixedPayloadBytes/IsKnown/MinorOf for ids 0..0x1FF plus 0x7FFF/0x8000/0xFFFF, ProfilerMaskOf(0..5)). I compiled it against both headers and diffed the outputs. The only differences are kProtocolMinor 1->2 and ids 0x01D (24/known/2), 0x01E (0/known/2) and 0x10D (96/known/2). 0x01F and 0x10E stay unknown. The sizes of all 26 messages in the document's tables equal FixedPayloadBytes. OverrideOutput 24, RecordOutput 40 with playerOffsetSeconds at 32, and OutputState 96 all match the brief.

(2) Hostile peers over real TCP, with no sanitizer report under TSan or ASan+UBSan:
- OverrideOutput of 0..23 bytes: Ack(INVALID_ARGUMENT) with bit0, Error without.
- Each out-of-range field (enable 2 / 0xFFFFFFFF, kind 32, transport 32, layout 7, channels 9, also with enable 0) is refused with and without bit0. The state is unchanged and commandsRecorded rises by 1, the barrier SetValue only.
- The edge case (31,31,6,8,~0) is accepted and shows LIVE_OVERRIDE|MANUAL_NOT_FOUND. Payloads of 25/40/1000/70000 B are read as their first 24 bytes.
- QueryOutput with 1..65536 B of payload is answered, then acked. OutputState sent by the tool (0/4/96/200 B) gets an Error and the connection stays.
- Before Hello and during AwaitSync, 0x1D/0x1E get Error and the connection closes; 0x10D gets an Error without closing, like other game->tool types. No command was recorded and the state did not change.
- 10^5 random frames in small batches: every expected Ack, Error and OutputState arrived with the right result, and the final LIVE_OVERRIDE equals the last valid frame.

(3) Versions:
- A tool announcing minor 3 is accepted (HelloReply minor 2); 0x001F with bit0 is not answered.
- A 1.2 client against a game announcing minor 3: Supports() is true. A game-sent OverrideOutput counts as a protocol error, 0x010E is ignored, and a short OutputState reads as zero-filled. The tester covered minors 0/1/2 in both directions.
- I built the 979a121 reader and replayer (scratch worktree, since removed) and fed it the head's recordings. From creation, mid-run, and mid-run with an OutputDevice start Override, the reader stops at Output ('unknown record kind') and Replayer::Create returns -12. An OutputDevice Override without Output also gives -12. A head from-creation recording with Output removed replays (0). These results match §3 / §7 / §9.7.
- An old tool shows EventLog kind 10 as 'event 10' (979a121 tool/src/names.cpp).

(4) Life cycle over TCP. At 8 steps, QueryOutput's 96 bytes were byte-equal to GetOutputProfileState with no block rendered in between, and LIVE_OVERRIDE was as expected:
- game reports a speaker
- override with an unknown forced id: MANUAL_NOT_FOUND
- a bank with that id loads: that row is selected
- re-enable with kForced: last wins
- game sets mode OFF meanwhile: mode 2 + LIVE_OVERRIDE
- enable=0 with another id: removed
- speaker override
- ClearOverrides: removed
A second TCP client is closed before HelloReply and the first keeps its override.

(5) Thread. GetOutputProfileState is a seqlock (acquire seq + AtomicCopyOut, output_profile.cpp:87-97) and is legal on the live link thread; TSan was clean with rendering running concurrently. The Client handles frames under its mutex. Queues are fixed size (control 16 KiB, bulk 256 KiB), and a peer that never reads is dropped by the timeout. Lost replies are covered in the first finding.

(6) Edited existing tests, none weaker:
- livelink_v11_unit:81, v11_live:18-20/40/87, indep_s7_unit:55, indep_s7_live:66/119: the minor 1->2.
- indep_s7_unit:83 and indep_s7_fuzz:250: sentinels 0x1D/0x10D -> 0x1F/0x10E, which are still unknown per the probe.
- indep_s7_record:226-231: adds a check that Output follows Begin; the rest is unchanged.
- indep_livelink_command_check:195: unknown kind 3 -> 4.
- recheck2:199: now copies the whole record instead of 16 bytes.
- tool live_sync:45 and profiler_streams:73: minor 1->2.
- indep_s7_properties A1/A3/I1/J3 follow these changes.

The ctest subset '^(livelink_|contract|integration_indep_livelink|core_live)' passed 42/42 on build/.

Tester judgments:
- M10 is equivalent by derivation. Variants 2/3/4 write disjoint state (device / request+snapOnce / playerOffset) and only set dirty. Freeze is the only branch that reads p.active, and it cannot occur in a start modeWord. Selection runs afterwards in UpdateOutputProfile (output_profile.cpp:295-361).
- I agree with departures 1-3 (§9.7, §9.5 + the snapOnce branch at output_profile.cpp:112, §7), checked by reading.
- Doc gap 9.4 is the fourth finding.
- 9.6 transitionMs range: not a finding. §9.6 is not false; the shortFade floor is core's general clamp (output_profile.cpp:121) for every transition source, and bank-format.md:570 defines a negative value as not authored.
- -0 vs +0 bitwise compare: negligible. Core treats both the same, a false kReplayOutputConfig needs a host that builds its config by hand instead of calling ApplyRecordedOutputConfig, and memcmp has the advantage of being DAZ-independent.

### 確かめていないこと

- Not run with clang-18.
- No 1.0-era reader was built; only the 979a121 (1.1) reader.
- No real two-machine TCP session.
- WP-11's tool side is not written yet.
- revertOnDisconnect over TCP was not run: the tester covered it over the memory link and the server path is the same.
- The real-Client burst (client_burst) was run only in gcc Debug, not under TSan or ASan.
- The DAZ behaviour of the live OPRF cell rules in core/src/live_link.cpp and of the whole command table belongs to other lenses. I ran only CheckCommand variant 4 and CheckRecordOutput under DAZ.
- No MSVC build.
- No findings were dropped.
- Memory had nothing relevant to this task; nothing in this report comes from memory.

### 指摘 protocol-1: QueryOutput replies overdraw the control queue: Acks and Error replies are silently dropped (D2 broken)

- 場所: `livelink/src/server.cpp:692`
- 指摘した側の重さ: major
- 反証の判定: partially-confirmed（重さ minor）

**Claim.** The server reads frames on the assumption that each 16-byte frame needs at most one reply of kReplyRoom = 80 bytes (ReadBudget, server.cpp:1190-1198: byControl = (free - 160) * 16 / 80). QueryOutput needs more than that: OutputState is 16 + 96 = 112 bytes, plus a 24-byte Ack. OnQueryOutput (server.cpp:692-708) still puts the 112-byte OutputState into the control queue whenever at least 272 bytes are free. A burst of QueryOutput frames that is read in one Feed therefore uses up control room the budget had promised to later replies. Control() then fails (controlDropped), so Acks of QueryOutput and of every other immediately answered request in the same read (OverrideOutput, OverrideParam, ClearOverrides, Error replies, the OUT_OF_BUDGET answer of §9.3) are lost without any signal. This breaks the server's own invariant (server.cpp:215 'Cannot happen for replies', :906 'no Ack is lost and the order is kept'). The 1.1 OnQueryBanks (server.cpp:651) uses the same pattern, so the root cause predates this package. QueryBanks only loses Acks when BankList is over 80 B, i.e. with 3 or more banks. QueryOutput is always over the limit, so the loss happens in every game.

**Evidence.** Ran against the real server over TCP (fixture StartServer(sd, true)) in gcc Debug, and again in build-tsan and in my ASan+UBSan build. All three gave the same numbers and no sanitizer report.
- `./tcp_hostile --filter BurstOfQueries`: 'burst 120 QueryOutput+ack: OutputState 120, Ack 120 ... controlDropped 0', 'burst 200 ...: OutputState 200, Ack 127 ... controlDropped 73', 'burst 400 ...: Ack 254, controlDropped 146', 'burst 1000 ...: Ack 635, controlDropped 365'.
- `./tcp_hostile --filter QueriesStarveLaterAcks`: '150 QueryOutput (no ack) + 60 OverrideOutput (ack): states 150/150, override Acks 49/60, controlDropped 11, commandsRecorded 62'. The overrides were recorded, but 11 of their Acks never arrived.
- Through the real Client API over TCP (`./client_burst`): '200 QueryOutput(wantAck) -> 134 Acks, 66 timed out', '400 ... -> 319 Acks, 81 timed out'.
- Comparison with QueryBanks: 1 bank (BankList 40 B): 400 of 400 Acks. 4 banks (`./qbanks`, BankList 136 B): '400 QueryBanks+ack: BankList 400 (136 B), Ack 200, controlDropped 200'.
- A peer that sends 1.6 MB of QueryOutput without reading (`--filter QueriesWithoutReading`): memory stays bounded (fixed queues), but 'controlDropped 12381' before the timeout disconnect ('timeouts 1').
- Derivation: control = 16 KiB. The budget lets 3244 B (202 frames) be read at once. While free >= 272, each OutputState+Ack takes 136 B, about 119 of them. The remaining ~83 Acks (24 B each) need about 2 KB, but only 136-272 B are left. That gives the observed 73 losses.

**Reproduction.** /home/user/sonus-refute/scratch/wp10/review-protocol/harness/build.sh tcp_hostile_test.cpp tcp_hostile /home/user/sonus-refute/wt/wp10/build && ./tcp_hostile --filter BurstOfQueries (also --filter QueriesStarveLaterAcks). Real client: client_burst_test.cpp. Pre-existing comparison: qbanks_test.cpp (same directory).

**Suggested fix.** Make ReadBudget reserve the largest immediate reply per frame read: 2*kFrameHeaderBytes + sizeof(snd_output_profile_state) + sizeof(Ack) = 136 B, or the largest BankList for QueryBanks, instead of kReplyRoom = 80 B. Alternatively, let OnQueryOutput / OnQueryBanks use the control queue only when the room left after the reply still covers the replies of the rest of the read budget. Add a test: a burst of 200 QueryOutput with bit0 must give 200 Acks and controlDropped == 0.

**Verifier (corrected claim).** The mechanism and the loss are real and introduced again by this package, but the finding overstates how often it happens and gets the QueryBanks threshold wrong.

Confirmed part:
- ReadBudget (livelink/src/server.cpp:1187-1198, unchanged since 83ab0f54) reserves kReplyRoom = 16 + sizeof(Error) = 80 B of control queue per 16 B read.
- The new OnQueryOutput (server.cpp:692-708, added in c5d2e1b) always produces more than that: OutputState is 112 B, plus a 24 B Ack when bit0 is set, so 136 B.
- Its guard (:697, Free >= 16+96+160) only protects 160 B of slack, not the room promised to the rest of the frames in the same read.

Consequences:
- A read dominated by bare QueryOutput frames uses up the control room. Control() then fails (:213-221), and the immediate replies of later frames in that read are silently dropped: QueryOutput Acks, ClearOverrides / OverrideOutput Acks, and Error replies. The only trace is the server-side counter controlDropped.
- This breaks livelink-protocol.md §5 line 99 ("every bit0 seq is answered exactly once by Ack") and the back-pressure rule on line 101.
- Before any Ack is lost, the bulk fallback already breaks §9.1 line 347 ("OutputState, then Ack"): from 120 queries in one read, Acks arrive before their OutputState.
- The package's own §9.3 (lines 386-388) states that the answer does not fit the 80 B reply room. It then chose the BankList pattern without fixing the budget, so §9.3 contradicts §5 and §9.1.

Corrections:
1. Reach. It does not happen "in every game" in normal use. It needs about 128 or more bare QueryOutput+bit0 frames (or a similar query-dominated mix, for example 140 queries without bit0 followed by acked requests) to arrive within one server read window. Below that, nothing is lost.
   - Each QueryOutput overdraws its reservation by 56 B with bit0 (32 B without).
   - Ordinary frames under-use theirs. A 40 B OverrideOutput reserves 200 B and uses 24 B.
   - So interleaved command+query traffic, or polling once per UI frame, never triggers it.
   - The loss is the same for any game content: it does not depend on the banks.
2. The pre-existing QueryBanks case loses Acks from 2 banks, not 3. A 72 B BankList gives 16+72+24 = 112 B, which is over 80 B. Measured: 202 QueryBanks+bit0 with 2 banks gave 151 Acks and controlDropped 51.

What is not affected: game state, the audio thread, and memory. The commands themselves are recorded and applied. Only the tool loses Acks (it waits until timeout) or loses refusal Errors.

**Verifier (evidence).** Code read:
- server.cpp:907 defines kReplyRoom = kFrameHeaderBytes + sizeof(Error) = 16+64 = 80.
- server.cpp:1195 computes byControl = (cf - 160)*16/80. With the default controlBufferBytes of 16 KiB (server.hpp:57), that is 3244 B, or 202 frames, per read.
- server.cpp:697 sends OutputState to the control queue whenever Free >= 272. Otherwise it goes to the bulk queue, and the Ack still goes to the control queue (Reply :226-233).
- Control() :213-221 drops and counts. Its comment says "Cannot happen for replies", and :903-906 says "no Ack is lost".
- Immediate (untracked) Acks: OverrideOutput and ClearOverrides go through Record(), which does not track LiveOverride or LiveClearOverrides (:327-365), so they are answered by Reply right away.
- `git diff 979a121 3905e79 -- livelink/src/server.cpp` has 41 insertions and 0 deletions. ReadBudget, kReplyRoom and OnQueryBanks predate the package (blame 83ab0f54 / 5cc122f5).

Re-derivation for 202 frames of QueryOutput+bit0, starting from 16384 B free:
- The OutputState+Ack pair (136 B) goes to the control queue while free >= 272, which gives 119 pairs and leaves 16384 - 16184 = 200 B free.
- The remaining 83 OutputStates go to the bulk queue. Their Acks take 24 B each, so 8 fit and 75 are lost.
- With 200 frames that is 73 lost. With 130 frames it is 3 lost.

My own harness (written independently; compiled with the reviewer's build.sh flags, which I checked against `ninja -t commands`; linked against /home/user/sonus-refute/wt/wp10/build). Source: /home/user/sonus-refute/scratch/wp10/verify-protocol/burst_test.cpp. Run with `./burst`.
- Over TCP and over the in-memory link, the results are identical:
  - N=100, 119 and 120: 0 lost.
  - N=130: Ack 127, controlDropped 3.
  - N=202: Ack 127, controlDropped 75.
  - N=300: Ack 225, controlDropped 75.
- 140 QueryOutput without bit0, then 40 ClearOverrides+bit0, then 20 OverrideOutput with a 4 B payload, in one write:
  - ClearOverrides Acks 29 of 40.
  - Errors 2 of 20.
  - controlDropped 29, commandsRecorded 41. The commands were applied, but their answers were lost.
  - This matches the derivation: 704 B free after 140 states, 29 Acks fit, 18 of the 80 B Errors are dropped inside the read.
- 1 bank, 400 QueryBanks+bit0: 400 of 400 Acks.
- 400 QueryOutput+bit0 sent as 8 writes of 50: 400 of 400 Acks, controlDropped 0.

Order check: /home/user/sonus-refute/scratch/wp10/verify-protocol/order_test.cpp, run with `./order`.
- N=119: 0 Acks before their OutputState.
- N=120: 1. N=125: 6. controlDropped was 0 in all three runs.

QueryBanks with 2 and 3 banks: /home/user/sonus-refute/scratch/wp10/verify-protocol/qb2_test.cpp, run with `./qb2`.
- 2 banks (BankList 72 B): Ack 151 of 202, controlDropped 51.
- 3 banks (104 B): Ack 122, controlDropped 80.

Reviewer binaries re-run, results match the finding:
- `tcp_hostile --filter BurstOfQueries`: 200 gave Ack 127 / controlDropped 73; 400 gave 254 / 146; 1000 gave 635 / 365.
- `--filter QueriesStarveLaterAcks`: override Acks 49 of 60, controlDropped 11.
- `client_burst` (real Client API): 200 calls gave 132 Acks and 68 timeouts; 400 calls gave 336 Acks and 64 timeouts. The counts vary slightly by timing.
- `qbanks` (4 banks): Ack 200 of 400.

Not re-run: the QueriesWithoutReading 1.6 MB case, and the ASan/TSan runs.

Existing tests miss it. indep_v12_fuzz_test.cpp:208-240 puts a barrier after every 64 frames, about a third of which are QueryOutput, which is far below the threshold. No test in livelink_v12_* or indep_v12_* sends a burst of queries.

**Verifier (severity).** minor

**Verifier (fixAdvice).** The smallest correct fix for this package is in livelink/src/server.cpp. Make the per-frame reply reservation cover the largest immediate answer to a 16 B frame:

```cpp
kReplyRoom = 2*kFrameHeaderBytes + sizeof(snd_output_profile_state) + sizeof(Ack)  // = 136
```

Add static_asserts that it is at least 16+sizeof(Error) and at least the CellValue+Ack pair. Use it in ReadBudget and in the OnQueryOutput guard.

Why this is enough:
- For any frame of a read, at least (frames left)*136 + 272 B of control room remains, so at least 408 B, which is more than 16+96+272.
- So OutputState and its Ack always go to the control queue in order. No reply is dropped, and the §9.1 order holds.
- At an idle queue the read budget only drops from 3244 B to about 1895 B per read.

Also:
- Either remove the bulk fallback in OnQueryOutput, or, if it is kept as a defence, push the Ack into the bulk queue after the OutputState so it cannot overtake it.
- Fix the text of §9.3 (lines 386-388) and the Control() comment (:215).
- Add a regression test:
  - 202 QueryOutput+bit0 in one write gives 202 OutputState frames, 202 Acks each after its state, and controlDropped == 0.
  - 140 QueryOutput without bit0 followed by 40 ClearOverrides+bit0 gives 40 of 40 Acks.

The pre-existing QueryBanks case (2 or more banks; root cause in 83ab0f54) is not this package's change. A fixed reservation cannot cover it, because BankList grows with max_banks: sizing the reservation by max_banks would throttle reads to a few frames. Fix it separately:
- Send BankList to the control queue only when 16+bytes+24 <= kReplyRoom.
- Otherwise push BankList and then its Ack into the bulk queue, which keeps them in order.
- Answer OUT_OF_BUDGET on the control queue only when the bulk queue is full.
- Record it as a follow-up for the 1.1 owner.

Severity: minor rather than major.
- It breaks a real protocol guarantee (§5, exactly-once Ack and back-pressure), the fix is small, and it should be fixed in this package because the package added the always-oversized reply and documented it wrongly.
- But it needs a burst of about 128 or more bare queries within one server read, which a tool polling normally or sending interleaved commands never produces.
- It affects only the dev-build live link; the game state, audio and memory are untouched.
- The tool recovers through its Ack timeout.

### 指摘 protocol-2: OutputState can arrive after its own Ack (and after newer OutputStates), contrary to §9.1 and the header

- 場所: `livelink/src/server.cpp:697`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** §9.1 (livelink-protocol.md:347, 'OutputState（bit0 なら続けて Ack）') and the frozen header comment (livelink_protocol.hpp:485, 'answered with OutputState ..., then Ack when asked') promise that the state comes first. When the control queue has less than 272 bytes free, OnQueryOutput puts the OutputState in the bulk queue (server.cpp:697-702), but Reply() still puts the Ack in the control queue. FrameSender::Pump always sends control before bulk (frame_stream.cpp:163), so the Ack goes out first. An OutputState that went to bulk can also arrive after a newer one sent through control. Client::LatestOutputState ('the latest') then goes back to an older state. A tool that waits for the Ack and then reads LatestOutputState gets the previous answer. This also happens without any Ack loss.

**Evidence.** `./tcp_hostile --filter RandomFrames` (10^5 random frames of the three types in 16-frame batches): 'ackMissing 0 ... ackBeforeState 37' in Debug and 13 under ASan, out of about 16 700 QueryOutput frames with bit0. `--filter BurstOfQueries`: 'burst 120 QueryOutput+ack: OutputState 120, Ack 120, Ack before its OutputState 1, controlDropped 0'. The tester's QueryOutputWithPayloadIsAnsweredThenAcked checks the order only with an empty queue.

**Reproduction.** /home/user/sonus-refute/scratch/wp10/review-protocol/harness/tcp_hostile --filter RandomFrames (and --filter BurstOfQueries)

**Suggested fix.** When the OutputState goes to bulk, queue its Ack (or its Error) in bulk right after it, so the two stay in order. Or keep the OutputState in control by reserving room as in the first finding. Then test the order with the control queue under pressure.

**Verifier (corrected claim).** The claim holds as stated, with two notes. (1) An Ack can overtake its own OutputState on plain loopback with no Ack lost. All it takes is 144 or more QueryOutput frames read before one pump, because the 16 KiB control queue then has less than 16+96+2*80 = 272 bytes free. (2) The stronger part needs a slow or stalled game-to-tool link: an older OutputState arriving after a newer one, so that Client::LatestOutputState goes back and WaitOutputState(seq) times out. I reproduced it only with a throttled transport. On plain loopback, about 460 000 states in bursts arrived in seq order. Context: D-235 (CONTRACTS.md:624) chose the "control or bulk, like BankList" routing. The same routing and the same "BankList, then Ack" promise already existed for QueryBanks at 979a121 (server.cpp:661, livelink-protocol.md QueryBanks row), so that part is older than this package. What this package adds is OnQueryOutput (commit c5d2e1b), its unqualified order promise in §9.1 / livelink_protocol.hpp:485-486, and a Client whose latest OutputState is overwritten whatever its seq (client.cpp:368-373).

**Verifier (evidence).** Code, checked in the worktree:
- server.cpp:697-702: the OutputState goes to control only when control Free() >= kFrameHeaderBytes + 96 + 2*kReplyRoom (272, with kReplyRoom = 16 + sizeof(Error 64) at :907). Otherwise it goes to bulk.
- server.cpp:705 Reply() -> :231-234: the Ack always goes to the control queue.
- frame_stream.cpp:163: Pump picks control over bulk at every frame boundary.
- client.cpp:368-373: an OutputState always overwrites outputState / outputStateSeq.
- client.cpp:736-743: WaitOutputState only checks latest == seq.

Runs (my harness, compiled against /home/user/sonus-refute/wt/wp10/build with the flags of livelink_v12_output_test):
1. /home/user/sonus-refute/scratch/wp10/verify-protocol/order_test --filter LastQueryOfAWrite. Real TCP. One write of k QueryOutput frames without bit0, then one with bit0 (seq 9000). k=0, 100, 140, 143: state first. k=144: "Ack(9000) at 145 OutputState(9000) at 146 -> ACK FIRST controlDropped 0". k=145, 146, 150: ACK FIRST, controlDropped 0. The switch at exactly k=144 matches the derivation 16384 - 112*144 = 256 < 272.
2. order_test --filter StatesOutOfOrder / InversionUnderBackpressure / InversionInterleaved. Loopback, up to 320 000 queries. "arrived after a newer one: 0" in every case. "Ack before its state" 848 / 5079 / 13527 (with controlDropped > 0, the reviewer's separate finding).
3. /home/user/sonus-refute/scratch/wp10/verify-protocol/throttle_test. MemoryLink wrapped in an ITransport whose Send takes only the bytes the test allows, i.e. a slow link.
   - RawStatesInversion: arrival order "... 244 245 500 246 247 248 249". The fresh state, answered through control, comes before older states still in bulk.
   - ClientAckBeforeStateAndLatestGoesBack, through ll::Client: "(a) queries 2..145 then 146 with Ack. Ack taken 1 (result 0); LatestOutputState seq after the Ack: 145 (the PREVIOUS query's)". "(b) old queries ..296, fresh query 297: WaitOutputState(fresh) 0; LatestOutputState seq at the end 296 (OLDER than the fresh query)".
4. Reviewer's binary: tcp_hostile --filter RandomFrames gave "ackMissing 0 ... ackBeforeState 21 controlDropped 0" (37 in the reviewer's run; the count depends on timing). --filter BurstOfQueries gave "burst 120 ...: OutputState 120, Ack 120, Ack before its OutputState 1, controlDropped 0". I read the harness: it uses arrival indices in RawPeer::frames, so the order measure is valid.

Severity: minor, as the reviewer said. Only the tool is affected; nothing is lost on the game side. The state is re-sent on the next query. It needs a nearly full control queue (about 144 pipelined queries, or a slow link with about 16 KiB of replies waiting). The documented WaitOutputState(seq) path is hit only by the state-after-state inversion.

**Verifier (severity).** minor

**Verifier (fixAdvice).** The reviewer's first suggestion (move only the Ack to bulk) is incomplete. It keeps each state ahead of its own Ack, but a newer state sent through control can still overtake older states in bulk. The smallest fix that keeps the D-235 routing:
(a) server.cpp OnQueryOutput: when the state goes to bulk, put its Ack (or its Error) in bulk directly after it. Check bulk Free() >= 112 + kReplyRoom before pushing the state; if that fails, answer SND_ERR_OUT_OF_BUDGET through control.
(b) client.cpp:368: keep the incoming OutputState only when it is not older than the stored one, using a serial-number compare (static_cast<std::int32_t>(h.seq - outputStateSeq) >= 0 once haveOutputState). Then LatestOutputState and WaitOutputState never go back.

The other route is to drop the bulk fallback and answer OUT_OF_BUDGET, which §9.3 already defines, so the tool re-sends. That keeps every state and its Ack in the FIFO control queue. It must go with the ReadBudget reservation from the reviewer's first finding, and it needs D-235 and §9.3 amended.

Whichever fix is chosen, add a test with a throttled ITransport (as in /home/user/sonus-refute/scratch/wp10/verify-protocol/throttle_test.cpp) to pin both orders. QueryBanks/BankList has the same older behaviour (server.cpp:661-667); it is outside this package and should be noted for a follow-up.

### 指摘 protocol-3: The Output record check depends on DAZ; with core's DAZ-dependent create check, a game created under DAZ writes recordings that every non-DAZ reader refuses

- 場所: `livelink/src/record_format.cpp:232`
- 指摘した側の重さ: minor
- 反証の判定: partially-confirmed（重さ minor）

**Claim.** CheckRecordOutput tests transitionMs with `r.transitionMs < 0.0f`. With denormals-are-zero on, a negative subnormal compares as -0, so the check accepts it; without DAZ it refuses it. Core's InitOutputProfile (core/src/output_profile.cpp:269-270, WP-07) has the same comparison. A System created on a thread with FTZ/DAZ therefore accepts output_profile_transition_ms = -1.4e-45. Its 1.2 runtime writes that value into the Output record. Every reader without DAZ (the replay host, the tool) then rejects the whole recording as BadSections, and replay returns SND_ERR_CORRUPT. The task requires this package's float checks to give the same result with and without DAZ; this one does not.

**Evidence.** `./daz` calls CheckRecordOutput directly: 'noDAZ transitionMs 80000001 -> CheckRecordOutput 0', 'noDAZ ... 807fffff -> 0', 'DAZ transitionMs 80000001 -> 1', 'DAZ ... 807fffff -> 1'. The same run shows that playerOffsetSeconds subnormals and CheckCommand variant 4 subnormals give the same result in both modes.
`./daz_create` runs the whole path: 'System created without DAZ with transition_ms bits 80000001: -1' and 'System created under DAZ ...: 0; recording 224 B, reader (no DAZ) read 2 records, error bad arena sections; Replayer::Create (no DAZ) -12'.

**Reproduction.** /home/user/sonus-refute/scratch/wp10/review-protocol/harness/daz_test.cpp and daz_create_test.cpp (build.sh <src> <out> /home/user/sonus-refute/wt/wp10/build)

**Suggested fix.** Refuse a negative transitionMs by its bits: sign bit set and bits != 0x80000000. This is the OutsideRangeNoDaz approach of d0c4898. Report the same comparison in core's InitOutputProfile to WP-07, so that create and read agree on every thread.

**Verifier (corrected claim).** Narrower claim that holds: CheckRecordOutput (livelink/src/record_format.cpp:232-233) tests the low bound of transitionMs with `r.transitionMs < 0.0f`. On a thread with FTZ/DAZ on, a negative subnormal (bits 0x80000001..0x807FFFFF) compares as -0, so the check accepts it. Without DAZ the same check refuses it. livelink-protocol.md §9.4 (line 403, "finite, 0..10000") says it must be refused. So the reader's verdict on a recording depends on the DAZ state of the reading thread: a replay host with DAZ on accepts and replays the recording (Replayer::Create 0), and a host or tool without DAZ refuses it (BadSections, SND_ERR_CORRUPT). This breaks the rule that this package's float checks must give the same result with and without DAZ.

What does not hold as stated: the headline consequence ("a game created under DAZ writes recordings that every non-DAZ reader refuses") is real, but this package's DAZ dependence does not cause it, and the suggested fix does not remove it. A reader without DAZ refuses the value exactly as the spec requires. The value gets into the recording only because core's create check, InitOutputProfile (core/src/output_profile.cpp:268-271, WP-07), accepts it under DAZ. The 1.2 writer (livelink/src/runtime.cpp:956-960) just copies the create-time config, as S13 / D-239 require. After the suggested bit-test fix, readers without DAZ would still refuse such a recording, and readers with DAZ would refuse it too. Also, a replay host without DAZ that follows the protocol (ApplyRecordedOutputConfig, then create) cannot create its System with this config anyway: the create returns SND_ERR_INVALID_ARGUMENT. The only thing that stops such recordings from existing is a DAZ-independent create check in core (WP-07).

**Verifier (evidence).** Code read:
- livelink/src/record_format.cpp:221 makes a failed CheckRecordOutput into BadSections. Lines 232-233 contain `!std::isfinite(r.transitionMs) || r.transitionMs < 0.0f || r.transitionMs > 10000.0f`.
- core/src/output_profile.cpp:268-271 (InitOutputProfile, WP-07) uses the same comparison.
- core/src/output_profile.cpp:462 copies the config value into LiveOutputInputs::transitionMs. livelink/src/runtime.cpp:956-960 writes it into RecordOutput without any comparison, so the writer itself does not depend on DAZ.
- All RecordReader uses in the replayer are in Replayer::Init, on the host's calling thread (livelink/src/replayer.cpp:196, 314, 516). The tool reads recordings in tool/src/recording_report.cpp:201 and tool/src/recording_file.cpp:61.
- The runtime turns DAZ on only inside the frame (core/src/frame.cpp:42), so whether the create thread and the reading threads have DAZ is up to the host.
- The upper bound cannot depend on DAZ, because 10000 is a normal number and a positive subnormal is never above it.
- contract/internal/include/snd/format/bank_check.hpp:307 OutsideRangeNoDaz(v, 0, 10000) refuses 0x80000001 and accepts -0. Derived from its code, not run.

Ran:
1. The reviewer's binaries again: `./daz` and `./daz_create` in /home/user/sonus-refute/scratch/wp10/review-protocol/harness. Both give the same output the reviewer quotes.
2. My own harness, /home/user/sonus-refute/scratch/wp10/verify-protocol/h/v_daz.cpp. Built with `bash build.sh v_daz.cpp v_daz /home/user/sonus-refute/wt/wp10/build` and linked against the fixed build. Output:
```
daz=0 CheckRecordOutput(transitionMs=80000001) = 0
daz=0 CheckRecordOutput(transitionMs=807fffff) = 0
daz=0 CheckRecordOutput(transitionMs=80000000) = 1
daz=0 CheckRecordOutput(transitionMs=80800000) = 0
daz=1 CheckRecordOutput(transitionMs=80000001) = 1
daz=1 CheckRecordOutput(transitionMs=807fffff) = 1
daz=1 CheckRecordOutput(transitionMs=80000000) = 1
daz=1 CheckRecordOutput(transitionMs=80800000) = 0
create under DAZ: 0
recording 72 bytes
reader/replay WITHOUT DAZ: records 2 err 'bad arena sections' Replayer::Create -12
reader/replay WITH DAZ:    records 3 err 'none' Replayer::Create 0
create WITHOUT DAZ (same config): -1
```
- -12 is SND_ERR_CORRUPT and -1 is SND_ERR_INVALID_ARGUMENT (contract/public/include/snd/types.h:41 and :52).
- This shows that the reader's result depends on DAZ. It also shows that a host without DAZ cannot create a System with the recorded config at all, so the recording cannot be replayed there whatever the reader does.

Not run: none of the existing livelink tests runs CheckRecordOutput with DAZ on. A grep for _MM_SET_DENORMALS_ZERO_MODE / SetFlushDenormals in livelink/test finds nothing; the only DAZ-aware livelink tests are about the cells (indep_v12_cells_test.cpp:190-213).

Severity: minor, close to a nit. Two things must both happen:
- the game creates the System on a thread with FTZ/DAZ on (plausible, for example with -ffast-math);
- the game passes a negative subnormal as output_profile_transition_ms (a game bug).
The result is a recording that is refused cleanly (CORRUPT; no crash, no undefined behaviour), or one that only a DAZ host replays. The task's DAZ rule names OPRF floats, and this value is a snd_config float stored in the record. The task does list the replayer's config comparison, though, so the rule's intent covers this check.

**Verifier (severity).** minor

**Verifier (fixAdvice).** In this package, the smallest correct change is at livelink/src/record_format.cpp:232-233: decide the range of transitionMs by its bits instead of comparing a possible subnormal. Write `!std::isfinite(r.transitionMs) || snd::format::OutsideRangeNoDaz(r.transitionMs, 0.0f, 10000.0f)` (bank_check.hpp:307; it is in contract/internal/include/snd/format, which livelink already includes), or an equivalent test that refuses when the sign bit is set and the bits are not 0x80000000. -0 must stay accepted. Add a test that runs CheckRecordOutput and RecordReader with SetFlushDenormals(true) and (false) on 0x80000001 / 0x807FFFFF / 0x80000000 and expects the same result in both modes.

This change makes the reader DAZ-independent, but by itself it does not make a DAZ-created game's recording readable. That needs WP-07 to make the same change in core's InitOutputProfile (core/src/output_profile.cpp:268-271), so that System creation refuses a negative subnormal output_profile_transition_ms on every thread. Without that change, such a game still writes a recording that no reader accepts. Make both changes together so that the create check and the read check stay identical.

### 指摘 protocol-4: §9.4 lists only three misplacements of Output as CORRUPT, but the replayer also refuses Output after a start Cell or Override

- 場所: `spec/interface/livelink-protocol.md:411`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** §9.4 says 'Begin の前、2 つ目、最初の Arena の後にあれば再生は SND_ERR_CORRUPT'. The replayer (replayer.cpp:214) also returns CORRUPT for an Output after the first start Cell or Override (`info_.startCells != 0u || info_.startOverrides != 0u`). The record reader accepts that order. A reader written from the document, such as the WP-11 tool or an outside tool, would accept a recording that the replayer refuses. The tester reported this gap but did not run it.

**Evidence.** `./misplace` on a head recording reordered to [Lod, BankMap, Begin, Override, Output, Arena]: 'reader ok 1 kinds: 2 4 6 8 9 1 -> Replayer::Create -12'. The original order [.., Begin, Output, Override, Arena] gives 0.

**Reproduction.** /home/user/sonus-refute/scratch/wp10/review-protocol/harness/misplace_test.cpp (input /home/user/sonus-refute/scratch/wp10/review-protocol/recs/mid12_ov.rec, written by makerec_test.cpp)

**Suggested fix.** Add 'or after the first Cell / Override' to the list of CORRUPT cases in §9.4, matching replayer.cpp:214.

**Verifier (corrected claim).** The claim holds, but it is narrower than it sounds. livelink-protocol.md §9.4 (spec/interface/livelink-protocol.md:410-411) first says where Output goes: "Begin の後、最初の Cell / Override / Arena の前". That rule is complete and matches the replayer. Only the list of SND_ERR_CORRUPT cases that follows it ("Begin の前、2 つ目、最初の Arena の後") leaves out "after the first start Cell or Override". livelink/src/replayer.cpp:213-215 refuses that case with SND_ERR_CORRUPT. RecordReader accepts it, but the reader checks the order of no record kind at all. CONTRACTS.md:628 (the detail text of D-239) repeats the same three-item list. The brief (WP-10-livelink-output.md:119) has the same three-item list too. The code is stricter than that list, but it agrees with the 並び in the brief and in §7, and with the comments in the frozen header and record_format.hpp. So the documents are wrong, not the code. Two more gaps: no test pins the Cell / Override clause, and no in-tree writer ever produces this order. A tool written only from the error list could accept a recording that the replayer refuses, but only a hand-made or third-party recording would be in that order.

**Verifier (evidence).** Code: replayer.cpp:213-215 is `if (!sawBegin || info_.haveOutput || info_.arenas != 0u || info_.startCells != 0u || info_.startOverrides != 0u) return SND_ERR_CORRUPT;`. record_format.cpp:218-223 checks only size and fields (CheckRecordOutput), never position. The Cell and Override cases at :207-216 do not check position either. Docs: livelink-protocol.md:410-411 gives the full position rule and then only three CORRUPT cases. livelink-protocol.md:148 (並び) puts Output before Cell / Override. CONTRACTS.md:628 (D-239 detail) lists "項目の規則に外れる・2 つ目・Begin の前・最初の Arena の後". Header comments: livelink_protocol.hpp:489-492 and record_format.hpp:41-42 say "before any Cell / Override / Arena". The writer, runtime.cpp:951-975, always pushes Begin, then Output, then the Cells, then the Overrides.

Reproduction 1, the reviewer's binary: /home/user/sonus-refute/scratch/wp10/review-protocol/harness/misplace printed "Begin, Override, Output, Arena: reader ok 1 kinds: 2 4 6 8 9 1 -> Replayer::Create -12" and "original (Begin, Output, Override, Arena) -> 0". The value -12 is SND_ERR_CORRUPT (types.h:52).

Reproduction 2, my own harness /home/user/sonus-refute/scratch/wp10/verify-protocol/order_test.cpp. It makes a fresh mid-run recording from the head build, inserts a start record, then moves Output after it. Output of ./order:
[.., Begin, Output, Arena] (as recorded): reader ok 1 -> 0
[.., Begin, Output, Override(OutputDevice), Arena]: reader ok 1 -> 0
[.., Begin, Override(OutputDevice), Output, Arena]: reader ok 1 -> -12
[.., Begin, Output, Override(kind 0), Arena]: 0
[.., Begin, Override(kind 0), Output, Arena]: -12
[.., Begin, Output, Cell, Arena]: 0
[.., Begin, Cell, Output, Arena]: reader ok 1 -> -12
So the Cell case the reviewer did not run also gives CORRUPT.

Side check, /home/user/sonus-refute/scratch/wp10/verify-protocol/between_test.cpp: [.., Begin, Stall, Output, Arena] -> 0. The replayer's real rule is therefore "after Begin, once, before the first Cell / Override / Arena", which is exactly the placement sentence in §9.4. Only the error list is short.

Tests: grep shows that livelink_v12_record_test.cpp:585-593 and indep_v12_record_test.cpp:494-520 (MisplacedDuplicatedOrTruncatedOutput) try only these cases: a duplicate, Output before Begin, Output after the first Arena, and Output at the end. The tester's report (reports/WP-10.md:402-403) says "I did not test it". The `startCells || startOverrides` clause is not pinned by any test (derived from grep; I did not mutate it).

Severity: minor. It is a gap in the contract's list of replay outcomes, which an outside reader may treat as complete. It does not change behaviour, it does not affect recordings written in-tree, and the placement sentence just before the list already implies the stricter rule.

**Verifier (severity).** minor

**Verifier (fixAdvice).** This is a documents-only fix; leave the code as it is. In livelink-protocol.md:411, change "Begin の前、2 つ目、最初の Arena の後にあれば" to "Begin の前、2 つ目、最初の Cell / Override / Arena の後にあれば". Make the same change in the D-239 detail text at CONTRACTS.md:628: "2 つ目・Begin の前・最初の Cell / Override / Arena の後". Optionally, pin the clause with a test: add one case to IndepV12Record.MisplacedDuplicatedOrTruncatedOutput or to livelink_v12_record_test.cpp:585-593. That case moves Output after a start Override or Cell and expects SND_ERR_CORRUPT.

## 観点: replay（コマンドの規則と core の適用、記録 Output、再生の開始状態、ビット単位の再生）

### 確かめて問題が無かったこと

All runs used the head binaries at 3905e79 (worktree left clean: `git status --short` empty) or scratch harnesses under /home/user/sonus-refute/scratch/wp10/review-replay/.
- Existing v12 tests: 10/10 pass in wt/wp10/build.
- Rules vs the core applier: read command_check.cpp SnapshotOk / PackedDeviceOk against ApplyOutputProfileVariant (core/src/output_profile.cpp:295) for ApplySnapshot variants 0..4 and LiveOverride kinds 0..3. The rules are pure predicates and never rewrite a payload. The tester's 3572-probe agreement test covers the bounds.
- DAZ (h5): 684 command probes, 36 differ under FTZ/DAZ, none with variant 2/3/4 or LiveOverride OutputDevice (the per-probe print for those printed nothing). All 36 are in the pre-existing variant 0/1 time rule. CheckRecordOutput differs on 16 of 108 probes, all a negative-subnormal transitionMs. Not a finding: its only callers are the reader and Replayer::Create on the host thread (grep shows no audio-thread caller).
- Record Output: written once right after Begin for both origins (runtime.cpp:955, inside RecordStartState on the audio thread, using the existing PushRecord). Fuzz under ASan+UBSan: 100000 random 40-byte payloads, 46504 valid by the spec, 0 mismatches between the spec oracle, the reader and Replayer::Create. 648 truncations: 9 accepted (the 9 whole-record boundaries), 639 refused, every cut inside the Output refused. Placements before Begin, duplicated, after a Cell, after the Override, after an Arena and at the end are all -12. 0 sanitizer reports.
- Replayer start state: the three commands in order variant 3 | Snap<<24, variant 2, variant 4, then the start Overrides. leadBlocks = max(existing, 1+ceil(F/B)) over a grid of 24 block-size / short-fade combinations, all bit-identical. applyStartState=false applies nothing. A no-switch start (inputs equal to what creation gives) adds nothing, and a later in-recording switch still matches. Offset-only ±0.25 / ±1 scenes match. The extra mid-run scenes (devices, MANUAL kind / profile, Neutral, caps 0/16) and the from-creation scenes are bit-identical in audio, and in state except the documented tr/cc. kReplayOutputConfig is in kReplayBreaksRecordedRun and not in kReplayBreaksBitExact. ApplyRecordedOutputConfig(nullptr) gives OFF/0.
- Old recordings: recordings made by a 979a121 build (base_rec), mid-run and from creation, replay with head bit-identically to the base's recorded audio (0 of 49 and 0 of 51 blocks differ). Two head replays are equal. Head's own recording of the same scene gives identical recorded audio and identical replay (49/49, 51/51).
- Tester's three departures (reports/WP-10.md:316): (1) an unknown variant is skipped with kReplaySkipped, not CORRUPT, which matches §9.7 and the 1.1 rule; (2) transition_seconds differs after a snapped start, which matches types.h and §9.5; (3) from-creation recordings with an in-recording bank load have ReproducesRecordedRun false, which matches D-175 (my old_creation replay also shows cond 0xa0, reproduces 0). All three are correct.
- M10 and my M4b/M4c (start command order): equivalent. All three commands land in the same arena block before the single per-block UpdateOutputProfile at the end of ApplyCommands (core/src/sys_apply.cpp:1274-1314), so their order is not observable.
- Start-state device overrides: two OutputDevice overrides, kind 4 refused (CORRUPT), variant 5/9 skipped: behaviour matches the tester's pinned tests and §9.4/9.7.

### 確かめていないこと

- TSan, clang-18 and the SND_BUILD_TOOL_CORE configuration: not rerun. Only gcc Debug and gcc ASan+UBSan were used.
- Real TCP sessions with the tool host: not run. The tool's replay_host.cpp:169-179 alignment was mirrored in the harness, not executed.
- An Output record lost to a full record ring: not tested. This is the pre-existing drop class.
- output_channels and max_real_voices are not in the record: decided by F5, not re-argued.
- RT_ABORT / allocation hooks were not exercised on my harnesses.
- The h1 scenes were not rerun on the M8/M9/M13/M16 mutants.
- The patched replayer behind h1fix existed only in the scratch mut worktree, which I removed as the task requires. The patch is the one-flag change described in finding 1.
- Scratch git worktrees base (979a121) and mut (3905e79) were removed with `git worktree remove --force`. Their build directories and the harness files stay in the scratch directory.
- Memory: no memory facts were used, and nothing new is proposed for memory.

### 指摘 replay-1: A mid-run recording with a live-edited OPRF start Cell and default inputs replays with a full-length profile switch: audio differs in every recorded block while ReproducesRecordedRun() is true

- 場所: `livelink/src/replayer.cpp:283`
- 指摘した側の重さ: major
- 反証の判定: confirmed（重さ minor）

**Claim.** The replayer decides whether to add the Snap prologue only from the Output record and a start OutputDevice override (`outputStart = applyStart_ && info_.haveOutput && NonDefaultOutput(info_.output, deviceOverride)`, :283; NonDefaultOutput :73-75). A start Cell on the OPRF chunk (§9.6 live editing, recorded as RecordCell before the first Arena and written by ApplyStartState in lead block 0) is ignored by that decision. Writing an OPRF cell sets `im.prof.dirty` (core/src/live_link.cpp:197, "the next block selects again (and ramps)"), so in lead block 0 the core reselects with the profile's normal transition (no Snap was queued in that block). leadBlocks stays 1 (:508; SnapLeadBlocks is used only when outputStart), so the replay's first recorded block is still inside a 0.3 s ramp that the recorded run finished long before. The documented guarantee (§9.5 "切り替えは最初の記録ブロックの前に終わっている"; audio matches from the first recorded block) fails and nothing flags it.

**Evidence.** Ran `./h1 --filter OprfCell` (head build): `oprf cell, default inputs  out(mode word 0x00000003 prof 00000000 dev 0x00000000 off 0) lead 1 cond 0x4 reproduces 1 | blocks 49 audioDiff 49 (first 0 last 48 max 0.434)`; first state diff: rec `stage 3 amt 1 tr 0.3 fl 0x0 cc 3`, rep `stage 3 amt 1 tr 0.3 fl 0x20 cc 2` (replay TRANSITIONING). Control in the same test with the same OPRF cell plus an HDMI device input (so the Snap prologue is present): `lead 2 ... audioDiff 0`. Same harness linked against a scratch replayer patched to count an OPRF start Cell as non-default (h1fix): `oprf cell, default inputs ... lead 2 cond 0x4 reproduces 1 | blocks 49 audioDiff 0` (state differs only in tr/cc, the documented limit). replayer.orig.cpp in scratch is byte-identical to the head replayer.cpp (diff printed `orig-equals-head`).

**Reproduction.** cd /home/user/sonus-refute/scratch/wp10/review-replay && ./h1 --filter OprfCell (source h1.cpp:3-16 + hcommon.hpp, built with build.sh against /home/user/sonus-refute/wt/wp10/build). Scene: live server, bank with an OPRF row, live SetValue on an OPRF column, let the switch finish, stop voices, start a mid-run recording, play, stop, replay with ApplyRecordedOutputConfig and tool-like block alignment.

**Suggested fix.** In Replayer::Init's kRecordCell branch (:223) remember `it.cell.fourcc == ch::OPRF` and pass `deviceOverride || oprfStartCell` (or a separate flag) into the outputStart decision so the three start commands (with Snap) and `1 + ceil(shortFadeFrames / block)` lead blocks are used whenever a start Cell edits OPRF; add a mid-run OPRF-cell scene to livelink_v12_record_test / indep_v12_record_test; mention it in §9.5 next to the OutputDevice override.

**Verifier (corrected claim).** The defect is real, but the scope and severity need correcting. Take a mid-run recording whose Output inputs are all at their create-time defaults (no device, mode = configMode, no manual choice, offset 0, no OutputDevice override) and whose start state holds a live OPRF cell that changed the applied profile. Its replay re-selects in lead block 0 with the profile's normal transition, because no Snap command is queued. leadBlocks stays 1. The replay is TRANSITIONING, and its audio differs, for that transition length into the recorded blocks: 3 blocks for a 20 ms row, 187 blocks for 1000 ms, up to 10 s in general. It is not "every recorded block" in general; the reviewer's 49-block recording was simply shorter than its 300 ms ramp. Throughout, ReproducesRecordedRun() and BitExactExpected() are true, the conditions hold only kReplayMidRun, and nothing flags the difference. The cause is that replayer.cpp:283 (NonDefaultOutput, :73-75) ignores start Cells on OPRF. The implementation follows the trigger list in the brief and §9.5 to the letter, so the gap is in that list. Its outcome breaks the documented promises: the ReproducesRecordedRun contract in replayer.hpp ("mid-run with its whole starting state in it ... the override cells") and §9.5, which says the audio matches from the first recorded block. Reachability is narrow. A game on the public API always reports its create-time device, and the channel count makes `device` non-zero (api/compose/device_info.cpp:191, device_profile_hook.cpp:20-24), so the Snap prologue is always present and the defect cannot occur. It occurs only on core-level hosts that never report a device: the tool's preview engine (tool/preview/src/runtime_host.cpp, HostHooks::Live, no SetOutputDevice) and test fixtures. Even there it needs no OverrideOutput pretend active, and an edit that changes the profile chosen for an UNKNOWN device.

**Verifier (evidence).** Code (head 3905e79): replayer.cpp:73-75 NonDefaultOutput uses only the Output fields plus `deviceOverride`. In the :223 kRecordCell branch of pass 1, a start Cell only increments startCells. :283 `outputStart = applyStart_ && info_.haveOutput && NonDefaultOutput(info_.output, deviceOverride)`. :508 sets leadBlocks = 1 for start cells, and :509-512 applies SnapLeadBlocks only when outputStart. ApplyStartState (:616-623) writes the cells inside Next() of the first lead block. core/src/live_link.cpp:197-198 handles OPRF with `im.prof.dirty = 1u` ("the next block selects again (and ramps)").

Reviewer binary, re-run: `/home/user/sonus-refute/scratch/wp10/review-replay/h1 --filter OprfCell` printed `oprf cell, default inputs ... lead 1 cond 0x4 reproduces 1 | blocks 49 audioDiff 49 (first 0 last 48 max 0.434)`. Replay state `fl 0x20 cc 2` against recorded `fl 0x0 cc 3`. The HDMI control printed `lead 2 ... audioDiff 0`. replayer.orig.cpp is byte-identical to head (diff empty).

Independent harness: /home/user/sonus-refute/scratch/wp10/verify-replay/v1.cpp, built with build.sh against the prebuilt /home/user/sonus-refute/wt/wp10/build. It adapts RecordMidRun / Replay from livelink_v12_record_test.cpp and uses ProfileBank(true). A client SetValue makes OPRF HpRow.kindMask = 0xFFFFFFFF, plus optionally transitionMs = 1000. The harness then waits for the end of the transition and starts recording. It renders 300 blocks with a closing SetListener so all 301 blocks are recorded, then replays with ApplyRecordedOutputConfig and aligned block numbers. `./v1 --filter NoSoundBefore` (head):
- control, no edit: `lead 0 cond 0x4 reproduces 1 | audioDiffBlocks 0`.
- kindMask edit, 20 ms row: `start cells 1 (OPRF 1) ... dev 0x00000000 ... lead 1 cond 0x4 reproduces 1 bitExact 1 | recorded blocks 301 audioDiffBlocks 3 (first 0 last 2 maxAbs 0.1347) ... replay TRANSITIONING blocks 3`.
- kindMask + transitionMs 1000: `lead 1 cond 0x4 reproduces 1 | audioDiffBlocks 187 (first 0 last 186 maxAbs 0.2102) stateDiff ... (ignoring cc/tr 187) replay TRANSITIONING blocks 187`.
- OPRF edit with headphones reported (non-default inputs): `lead 2 | audioDiffBlocks 0`.

The same harness linked with /home/user/sonus-refute/scratch/wp10/verify-replay/replayer_fix.cpp (head plus one line in the :223 branch: `if (it.cell.fourcc == bf::chunk::OPRF) deviceOverride = true;`) gave `lead 2 ... audioDiffBlocks 0 ... (ignoring cc/tr 0) replay TRANSITIONING blocks 0` for every case. The existing livelink_v12_record_test (9), livelink_indep_v12_record_test (11), livelink_v11_record_test (11) and livelink_indep_s7_record_test (8) were relinked from the prebuilt objects with replayer_fix.o (binaries fix_* in my scratch directory). Result: 0 failed.

Reachability is from reading code, not run: the compose hooks above, and runtime_host.cpp has no device report.

Side observation, not part of this finding: when sound played through an output stage before the recording, even the documented Snap path leaves small differences. Head, headphones + stageAmount edit, Tone played before recording: 111 blocks, max 6.0e-4. These are stage DSP tails and fall under the C-04 limit "記録の前に鳴っていたものは戻らない".

**Verifier (severity).** minor

**Verifier (fixAdvice).** 1. In Replayer::Init pass 1, kRecordCell branch (livelink/src/replayer.cpp:223), record `it.cell.fourcc == bf::chunk::OPRF` in its own flag, e.g. `oprfStartCell`. Pass `deviceOverride || oprfStartCell` into NonDefaultOutput at :283 (or rename that parameter to "start state may switch the profile"). Lead block 0 then carries the three start commands with Snap, and leadBlocks becomes max(1, 1 + ceil(shortFadeFrames / block)). The cells are written in the same lead block (ApplyStartState runs inside the first Next()), so the reselect they cause is snapped. Verified with a one-line patch: bit-exact audio, and the state equal except for cc/tr. Existing record tests still pass.
2. Documents: add "a start Cell on OPRF" to the non-default list in livelink-protocol.md §9.5, to the "入力が作成直後と違うときだけ" sentence of CONTRACTS.md D-239, and to the comment at replayer.hpp:46-50.
3. Test: add a scene to livelink_v12_record_test (and/or indep_v12_record_test). Mid-run, default inputs, a live OPRF edit that changes the profile selected for an UNKNOWN device, no sound before the recording, and a closing command so many blocks are recorded. Expect leadBlocks == 1 + ceil(shortFadeFrames / block), no TRANSITIONING in the recorded blocks, bit-identical audio, and the state equal except change_count / transition_seconds.
Severity is minor rather than major: a public-API game always records a non-zero device, so this is reachable only through core-level hosts such as the tool's preview engine and the tests.

### 指摘 replay-2: A recording started inside a profile transition does not match from the first recorded block, but §9.5 / D-239 say it does and ReproducesRecordedRun() stays true

- 場所: `spec/interface/livelink-protocol.md:432`
- 指摘した側の重さ: major
- 反証の判定: partially-confirmed（重さ minor）

**Claim.** §9.5's limit paragraph (:432-435) says only transition_seconds and change_count differ and "ほかの項目と、最初の記録ブロックからの音は一致する"; D-239 (spec/interface/CONTRACTS.md:628) says the same. When recording starts while the profile is TRANSITIONING, the Output record holds only the inputs, so the replay snaps to the target in the lead blocks while the recorded run is still ramping. Sound and state differ until the recorded ramp ends. RecordStartState (livelink/src/runtime.cpp:946-955) does not count this in `lost`, so no condition is set and ReproducesRecordedRun() reports true. The tester measured the same effect (reports/WP-10.md "Measured: a recording started inside a transition (§9.5 limit)", 65 of 121 blocks), but the specification text was not changed.

**Evidence.** Ran `./h1 --filter StartedInside` (head build), speaker device, 400 ms transition: `recording 2 blocks in ... lead 2 cond 0x4 reproduces 1 | blocks 121 audioDiff 71 (first 0 last 70 max 0.241)`; `10 blocks in ... audioDiff 63 (first 0 last 62 max 0.214)`; `40 blocks in ... audioDiff 33 (first 0 last 32 max 0.111)`. First state diff: rec `stage 2 amt 0.5 tr 0.4 fl 0x20`, rep `tr 0.005 fl 0x0`. Every differing block is a leading run that ends when the recorded transition ends. replayer.hpp:139: kReplayBreaksRecordedRun includes kReplayStateLost, which is set only from RecordBegin::lostState (replayer.cpp:531), and runtime.cpp:946-950 adds only edits and playbacks to it.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp10/review-replay && ./h1 --filter StartedInside (h1.cpp:88-101)

**Suggested fix.** Either (a) report it: in RecordStartState add 1 to `lost` (or set a new bit in kReplayBreaksRecordedRun) when LiveOutputInputs shows the profile TRANSITIONING, so ReproducesRecordedRun() is false; or (b) at minimum correct §9.5 :432-435 and D-239: a recording started during a profile transition differs in sound and state until that transition would have ended (measured up to ~0.24 peak). Add a test that pins whichever is chosen.

**Verifier (corrected claim).** Narrower claim that holds: the last sentence of the §9.5 limit paragraph is wrong. livelink-protocol.md:433-435 says that, apart from transition_seconds and change_count, "ほかの項目と、最初の記録ブロックからの音は一致する", with no condition. That is false for a mid-run recording that starts while the profile is TRANSITIONING. The replay snaps to the target in the lead blocks, while the recorded run is still ramping. So the TRANSITIONING flag (0x20 against 0x0) and the sound differ in every recorded block until the recorded transition ends.

The brief (WP-10:244-245) asked for this case to be "the documented limit". The document neither names it nor agrees with it, so this is a documentation gap against the brief.

The rest of the finding is overstated:
- D-239 (CONTRACTS.md:628) does not claim the sound matches. It says only the inputs are restored (C-04, which is literally correct) and names transition_seconds and change_count as differing. It is at most incomplete, because the flags field also differs.
- ReproducesRecordedRun() does stay true (only kReplayMidRun is set), but that is not a code defect. The code follows D-175's definition of lostState (cells and overrides that did not fit, plus playbacks alive at the start; other core state is assumed, C-04). The brief and FINAL.md:545-546 classify a recording started inside a transition as an accepted limit, not something to flag.
- The requested test already exists: the independent tester's IndepV12Record.RecordingStartedInsideATransition.

**Verifier (evidence).** Reproduced:
1) `cd /home/user/sonus-refute/scratch/wp10/review-replay && ./h1 --filter StartedInside` (h1 is built against the wp10 build at 3905e79, working tree clean). Output:
   - 2 blocks in: `lead 2 cond 0x4 reproduces 1 | blocks 121 audioDiff 71 (first 0 last 70 max 0.241) stateDiff 121 (butSwitch 71)`
   - 10 blocks in: `audioDiff 63 (first 0 last 62 max 0.214)`
   - 40 blocks in: `audioDiff 33 (first 0 last 32 max 0.111)`
   - First state difference: rec `stage 2 amt 0.5 tr 0.4 fl 0x20 cc 1`, rep `tr 0.005 fl 0x0 cc 1`. So the profile, stage and amount are equal, and the flags (TRANSITIONING) and transition_seconds differ.
   - The harness (hcommon.hpp Record2/Replay2/Compare2) aligns recorded block b with replay block startBlock+leadBlocks+(b-first). It reads reproduces directly from rp->ReproducesRecordedRun(), and condition 0x4 is kReplayMidRun (replayer.hpp:119). I read the harness and its comparison is sound.
2) `build/livelink/test/livelink_indep_v12_record_test --filter RecordingStartedInsideATransition`: `recording started 10 blocks into a 400 ms transition: 65 of 121 recorded blocks differ in sound (recorded blocks 0..64), 64 differ in state; the recorded transition ended 64 blocks after the first recorded block`. The test passes. It pins audioDiffBlocks > 0 and lastAudioDiff < end of transition + 2 (indep_v12_record_test.cpp:321-347).

Code read:
- RecordStartState (livelink/src/runtime.cpp:916-971) adds to `lost` only struct edits, edits that did not fit, the effects reserve, edits with no bank, and st.playbacks (:949).
- RecordOutput (:955-960) carries only the inputs from LiveOutputInputs. The S13 struct (core.hpp:125-134) has no transitioning field.
- The replayer sets kReplayStateLost only from lostState (replayer.cpp:531). kReplayBreaksRecordedRun (replayer.hpp:139-140) has no profile-transition term.

Documents:
- livelink-protocol.md:435 makes the unconditional claim.
- CONTRACTS.md:628 (D-239) makes no claim about sound.
- §7 (livelink-protocol.md:174-178) and replayer.hpp:58-66 define ReproducesRecordedRun as lostState = cells, overrides and playbacks, with other C-04 core state assumed. The code matches that definition.
- The brief (WP-10:138-139, :244-245) calls the in-transition case "the documented limit — measure how many blocks differ".
- FINAL.md:545-546 lists the mid-run limit (C-04) among the accepted limits.
- STATUS.md §5 (the WP-10 entry) does not record this text gap.

Severity: minor, not major.
- The code does what the brief decided.
- The difference is limited to the remaining length of the recorded transition (at most 10 s).
- kReplayMidRun is reported.
- Tools only display the predicate (tool/preview/src/replay_host.cpp:194).

**Verifier (severity).** minor

**Verifier (fixAdvice).** Smallest correct fix (documentation only):
- In livelink-protocol.md §9.5, replace the last sentence (:434-435) with the conditional form. A recording that starts while the profile is TRANSITIONING has the replay finish its (Snap) switch in the lead blocks. So until the recorded run's transition ends (at most the transition time, 10 s), the recorded blocks differ in sound and in state: flags TRANSITIONING, and transition_seconds. This is not counted in lostState, and ReproducesRecordedRun() is not affected (only kReplayMidRun). Otherwise the other fields and the sound match from the first recorded block. Cite both livelink_v12_record_test and IndepV12Record.RecordingStartedInsideATransition.
- Add one clause with the same content to D-239 (CONTRACTS.md:628).
- No new test is needed: indep_v12_record_test.cpp:321-347 already pins the effect and its bound.

The reviewer's option (a), counting it in lostState or adding a condition bit, is not the smallest fix:
- It goes beyond the brief's decision.
- It stretches lostState's meaning ("書けなかった開始時の状態の数").
- It needs either a new condition bit in the public ReplayInfo, or a TRANSITIONING read on the audio thread that the S13 seam LiveOutputInputs does not provide.

Choose it only as an owner decision.

### 指摘 replay-3: Four single-line mutations of the replayer survive all 14 related test binaries (output-config compare, offset sign, offset-only start, Output-after-Cell placement)

- 場所: `livelink/test/indep_v12_record_test.cpp:496`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** The tests leave four parts of the replay start state unpinned. M8: SameOutputConfig without the maxBinauralVoices compare (a replay with different voices would not set kReplayOutputConfig). M9: the start variant-4 command with `std::fabs(offset)` (a negative recorded offset would replay positive). M13: NonDefaultOutput ignoring playerOffsetSeconds (an offset-only mid-run recording would get no prologue and replay offset 0). M16: Init accepting an Output record placed after the first start Cell. The behaviour these mutations remove is right in head: my h1 OffsetOnly scenes (-1, -0.25, 0.25, 1) show `lead 2 ... audioDiff 0 ... stateDiff 0`, and fuzz placement (c) refuses an Output after the first Cell with -12. But a regression in any of these would pass CI. Three more mutations are caught by only one side: M27 (start device kind dropped) and M21 (OutputDevice override with a target accepted) only by the indep tests, M8c (config compare without mode) only by livelink_v12_record_test.

**Evidence.** mutate.py (14 test binaries, ninja -j2 in a scratch build of a clean 3905e79 worktree, each mutation reverted) -> mut.log: `M8 config cmp without voices: failing: NONE (survived)`, `M9 start: offset sign lost: failing: NONE (survived)`, `M13 non-default ignores offset: failing: NONE (survived)`, `M16 replayer: Output after a Cell accepted: failing: NONE (survived)`; `M27 ... failing: ['livelink_indep_v12_record_test']`, `M21 ... ['livelink_indep_v12_fuzz_test']`, `M8c ... ['livelink_v12_record_test']`. The other 20 of 26 mutations were caught. M4b/M4c (reordering the start commands, mutate2.py) survived; I judge them equivalent, like the tester's M10. The h1 runs on the mutants themselves: not run.

**Reproduction.** /home/user/sonus-refute/scratch/wp10/review-replay/mutate.py and mut.log (the mutation worktree was removed after the run as the task requires; re-create it with `git worktree add --detach .../mut 3905e79` and the mut-build directory to rerun)

**Suggested fix.** Add to indep_v12_record_test / livelink_v12_record_test: a replay with only max_binaural_voices changed expects kReplayOutputConfig; a mid-run recording with only a negative latency offset (e.g. -0.25) expects lead 1 + ceil(F/B), the replayed offset bit-equal to the recorded one, and the start commands present; a hand-moved Output after the first Cell (and after the Override) expects SND_ERR_CORRUPT in MisplacedDuplicatedOrTruncatedOutput.

**Verifier (corrected claim).** Confirmed as stated, with the M16 part narrowed. M8, M9, M13 and M16 survive more than the reviewer's 14 binaries: they survive all 98 ctest tests whose executable links libsonus_livelink.a. Code at head is correct in all four cases; this is a gap in the tests, not a code defect.

Each mutant changes behaviour you can see:
- M8: a replay where only max_binaural_voices differs loses kReplayOutputConfig, and ReproducesRecordedRun() returns true, although the replay's audio and state differ from the recording in 25 of 25 blocks.
- M9: a negative recorded player offset replays with a positive sign.
- M13: a mid-run recording whose only non-default input is the offset gets no prologue: leadBlocks is 0 and the replayed offset is 0.
- M16: an Output record after a start Cell is accepted.

Why M16 is narrower: the explicit SND_ERR_CORRUPT list in livelink-protocol.md §9.4 and CONTRACTS D-239 covers only "before Begin / second / after the first Arena". The case is covered only by the placement sentence ("Begin の直後", "最初の Cell / Override / Arena の前に置く"). The accepted file also replays exactly like the valid order. So M16 is an unpinned stricter-than-documented check, not a replay-correctness regression. The tester already noted the related document gap for Override at STATUS.md:355.

The side claims also hold over the 98 tests: M27 is caught only by livelink_indep_v12_record_test, M21 only by livelink_indep_v12_fuzz_test, and M8c only by livelink_v12_record_test.

**Verifier (evidence).** All run by me.

**Setup**
- My own worktree at 3905e79: /home/user/sonus-refute/scratch/wp10/verify-replay/mut.
- Build: /home/user/sonus-refute/scratch/wp10/verify-replay/build (gcc 13, Debug, Opus off, ccache). I built the 98 targets whose link line contains libsonus_livelink.a; ctest maps exactly 98 tests to them.
- Baseline (unmutated): `ctest -j3` on those 98 → "100% tests passed, 0 tests failed out of 98" (mine/baseline.log).
- Runner: /home/user/sonus-refute/scratch/wp10/verify-replay/mine/mutrun.py. It applies the reviewer's exact patterns one at a time, rebuilds, runs the 98 tests with ctest -j3, then links and runs my harness mine/vr_m.cpp against the mutant libraries, and reverts each mutation. The worktree's tracked files are clean afterwards. Output is in mine/mut.log.

**Mutation results (98 tests)**
- M8 (replayer.cpp:98): 0 failed of 98.
- M9 (:84): 0 failed.
- M16 (:214): 0 failed.
- M13 (:74-75): 1 failed, livelink_indep_s7_stress_test. That test never calls the Replayer (no Replayer, NonDefault or replayer in indep_s7_stress_test.cpp). Rebuilt on M13, it passed 3/3 standalone, and 2/2 at head. So it was a load flake; M13 survives.
- M8c: only livelink_v12_record_test fails.
- M27: only livelink_indep_v12_record_test fails.
- M21: only livelink_indep_v12_fuzz_test fails.

**Harness at head** (bin/vr_head2: mid-run recordings made with the indep helpers, replayed through ApplyRecordedOutputConfig)
- M8 case: voices-only difference gives conditions 0x804 (kReplayOutputConfig set) and reproduces 0.
- Offset-only recordings (-0.25, 0.25, -1, 1), with and without headphones: lead 2, replayed latency_offset_seconds bit-equal to the recorded one, audioDiff 0, stateDiff 0 of 25.
- M16 case: Begin,Cell,Output → -12; Begin,Override,Output → -12; valid order → 0.

**Harness on the mutants**
- M8: "cond good 0x4 bad 0x4 outputConfigFlag 0 reproduces 1 | audioDiff ... bad 25, stateDiff ... bad 25 of 25", for recorded capacity 0 replayed with 16 and for 16 replayed with 0.
- M9: "only offset -0.25 ... rec lat_off -0.25 replay lat_off +0.25 | stateDiff 25 of 25"; same for -1 and for headphones with -0.25 / -1. Positive offsets are unaffected. Audio does not change.
- M13: "only offset ±0.25/±1: lead 0 (expect 2) ... replay lat_off +0 | stateDiff 25 of 25". With headphones present there is no effect.
- M16: "Cell then Output 0 | Override then Output -12", then "M16 accepted: lead 2/2 cond 0x404/0x404 audio equal 1", i.e. the moved file replays exactly like the valid one.

**Why the existing tests miss them** (by reading)
- M8: indep scenes use Cfg() with transitionMs 40 (indep_v12_common.hpp:162-169), while snd_config_init defaults to 250 (contract/test/indep_contract13_test.cpp:864). So the plain-config replays at indep_v12_record_test.cpp:258-262 always differ in transitionMs. The "only one of the four" block (:272-279) varies only transition and quality. livelink_v12_record_test.cpp:323-331 runs the plain replay only for mode OFF, which is why it catches M8c and not M8.
- M9 / M13: every start-state offset in the tests is +0.1 and always comes with headphones or MANUAL inputs (indep_v12_record_test.cpp:53, :361; livelink_v12_record_test.cpp:381). RandomOutputRecords replays only some valid records and checks only that the samples are finite (indep_v12_fuzz_test.cpp:169-175).
- M16: MisplacedDuplicatedOrTruncatedOutput (indep :496-529) and livelink_v12_record_test.cpp:585-593 test only duplicate, before Begin and after the first Arena. The reader does not check placement (record_format.cpp:208-222).

**Not done**
- Not run in the tool-core, clang or sanitizer configurations. tool/ does not call ApplyRecordedOutputConfig at 3905e79, so the tool-core tests are not expected to reach these code paths.

**Housekeeping**
- Another session also writes into /home/user/sonus-refute/scratch/wp10/verify-replay/. It overwrote my first vr.cpp, so I moved my files to the mine/ subdirectory and rewrote the harness there. It also placed untracked files in my mut/ worktree: replayer_mut.cpp (its own M16-like copy, not one of my mutations), bin/, and logs.
- I therefore did not remove that worktree. Removing it now needs `git -C /home/user/sonus-refute/wt/wp10 worktree remove --force /home/user/sonus-refute/scratch/wp10/verify-replay/mut`, once that session is finished.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Only tests need adding; head code is correct.

1. M8 and M8c, in indep_v12_record_test.cpp HostDefaultsAreReported after :279: add two more single-field cases with the same pattern as the transition and quality ones:
   - `one = HostConfig(rec.bytes, true); one.max_binaural_voices = k.cap ? 0u : 16u;` → expect kReplayOutputConfig and !ReproducesRecordedRun.
   - The same with `one.output_profile_mode` changed → expect kReplayOutputConfig.

2. M9 and M13: turn Scene::offset into a double and add a mid-run scene whose only non-default input is a negative offset (for example AUTO / 16 / device unknown / -0.25). Expect:
   - Output.playerOffsetSeconds == -0.25;
   - leadBlocks == SnapLead (2 at the defaults);
   - latency_offset_seconds at the first recorded block bit-equal to the recorded value;
   - SameStateButSwitch in every recorded block.

   A -1.0 variant also exercises the bound.

3. M16: in MisplacedDuplicatedOrTruncatedOutput, add an Output moved after a start Cell and after a start Override → SND_ERR_CORRUPT. In the same change, add "after the first Cell / Override" to the CORRUPT sentence of livelink-protocol.md §9.4 (:410-411) and CONTRACTS D-239. This closes the document gap at STATUS.md:355. If the owner would rather accept such files, remove the check instead; either way, write the rule down and pin it with a test.

This part is low priority (nit-level): accepting the moved Output does not change the replay.

### 指摘 replay-4: A recorded latency offset of -0.0 counts as default, so the replay's state shows +0 where the recorded run showed -0

- 場所: `livelink/src/replayer.cpp:75`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** NonDefaultOutput tests `o.playerOffsetSeconds != 0.0`, which is false for -0.0. snd_set_output_latency_offset accepts -0.0 (api/compose/c_api_profile.cpp:51-55), and RecordStartState writes it as is, so the recorded run reports latency_offset_seconds = -0 while the replay (no prologue) reports +0 in every block. ReproducesRecordedRun() stays true. Audio is unaffected. The state sequence the brief compares 'bit for bit' differs.

**Evidence.** Ran `./h1 --filter MoreScenes`: `cap 0 offset -0.0 only  out(... off -0) lead 0 cond 0x4 reproduces 1 | blocks 49 audioDiff 0 ... stateDiff 49`; rec `... off -0`, rep `... off 0` (same for cap 16). Offset-only ±0.25 / ±1 scenes: stateDiff 0.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp10/review-replay && ./h1 --filter MoreScenes (h1.cpp:50 scene "offset -0.0 only")

**Suggested fix.** Compare the bits: `std::signbit(o.playerOffsetSeconds) || o.playerOffsetSeconds != 0.0` (or memcmp against +0.0) in NonDefaultOutput, matching how SameOutputConfig already compares transitionMs by bits. Alternatively, canonicalise -0 to +0 in snd_set_output_latency_offset and document that.

**Verifier (corrected claim).** Confirmed, with three limits on when it happens. NonDefaultOutput (livelink/src/replayer.cpp:73-76, line 75 `o.playerOffsetSeconds != 0.0`) compares the recorded player offset by value, so -0.0 counts as "default". It goes wrong only when all three hold:
(a) the recording is mid-run;
(b) -0.0 is its only non-default input, so no prologue is built and leadBlocks stays 0;
(c) the active profile's latency policy is DEVICE. EffectiveOffset (core/src/output_profile.cpp:50-53) returns the player offset unchanged under DEVICE. Under DEVICE_PLUS_OFFSET or OFFSET_ONLY the profile's float is added and both runs show the same value.
When all three hold, snd_output_profile_state.latency_offset_seconds is -0 (0x8000000000000000) in the recorded run and +0 in the replay, in every recorded block. The same difference shows in the 96-byte OutputState reply and in the replay System's LiveOutputInputs. It is the only state difference. The value compares equal, timing_latency_seconds has equal bits, audio is identical and ReproducesRecordedRun() is true.
The start-state commands themselves carry -0 exactly. With -0.0 plus a forced DEVICE-policy profile, the prologue is built and the replay shows -0 too, so only the predicate is wrong.
Related, and outside the reviewer's claim: on a thread with DAZ on, the same value comparison also drops a subnormal offset such as denorm_min. Then the value and timing_latency_seconds differ as well. The reviewer's suggested fix `signbit(x) || x != 0.0` would not cover that case.

**Verifier (evidence).** Code:
- livelink/src/replayer.cpp:75 tests `o.playerOffsetSeconds != 0.0`. `-0.0 != 0.0` is false.
- runtime.cpp:957-961 writes in.playerOffsetSeconds unchanged. output_profile.cpp:471 copies p.playerOffsetSeconds, which the applier (:347-355) stores bit-exactly from LatencyOffsetOf.
- The C API accepts -0.0. c_api_profile.cpp:51-55 checks isfinite and |x| <= 1, then RuleOf(ApplySnapshot).api; command_check.cpp:121-125 checks -1 <= x <= 1. The core setter (recorder.cpp:1026-1029) checks the same range.
- The package elsewhere treats zeros by bits. SameOutputConfig (replayer.cpp:97-100) compares transitionMs with memcmp. livelink_v12_output_test.cpp:271-281 requires -0.0 to round-trip bit-exactly through variant 4. Both SameState helpers compare by bits: livelink_v12_common.hpp:158-159 (whole struct) and indep_v12_common.hpp:242-245.
- The brief (WP-10 §3b) does write the predicate as `playerOffsetSeconds != 0`. But its own goal is inputs "not what a fresh System has" (replayer.hpp:45-46; protocol §9.5), and §9.5 promises that every field except transition_seconds and change_count matches. A fresh System holds +0.0 (output_profile.cpp:277).

Ran (reviewer harness, cd /home/user/sonus-refute/scratch/wp10/review-replay && ./h1 --filter MoreScenes):
`cap 16 offset -0.0 only out(... off -0) lead 0 cond 0x4 reproduces 1 | blocks 49 audioDiff 0 ... stateDiff 49 (butSwitch 49)`
`rec ... lat 1 ... off -0` / `rep ... lat 1 ... off 0`
The difference remains with transition_seconds and change_count excluded.

Ran my own harness (/home/user/sonus-refute/scratch/wp10/verify-replay/vr.cpp, built with build.sh there, ./vr). Mid-run recording, host config = lltest::Config + ApplyRecordedOutputConfig, block numbers kept. Each line: offset recorded / leadBlocks / ReproducesRecordedRun / blocks compared / audio-diff blocks / state-diff blocks (bits, excluding tr/cc) / value-diff blocks / timing-diff blocks / offset bits at the first block, rec vs rep.
- +0.25 only: lead 2, reproduces 1, 41 blocks, audio 0, state 0.
- -0.0 only: lead 0, reproduces 1, 41 blocks, audio 0, state 41 (all offset-only), value 0, timing 0, rec 0x8000000000000000 vs rep 0x0.
- -0.0 + forced (DEVICE policy): lead 2, state 0, rec and rep both 0x8000000000000000.
- -0.0 + headphones (DEVICE_PLUS_OFFSET): state 0, both 0x3f947ae140000000.
- denorm_min only, replayer created without DAZ: lead 2, state 0.
- denorm_min only, replayer created with DAZ: lead 0, state 41, value 41, timing 41, rec 0x1 vs rep 0x0.
- The C API entry rule on LatencyOffsetCommand(-0.0): finite/range 1, RuleOf.api 1, bits 0x8000000000000000.

Replayer::Create is called by tool/preview/src/replay_host.cpp:142 on a tool thread. Core sets FTZ/DAZ only inside RenderBlock (frame.cpp:42), so the DAZ case needs a host that turns DAZ on globally. That part is a hypothesis about hosts, not seen in this repository.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Smallest fix: in livelink/src/replayer.cpp:75, test the bits instead of the value: `std::bit_cast<std::uint64_t>(o.playerOffsetSeconds) != 0u` (add #include <bit>), or memcmp against a +0.0 constant as SameOutputConfig already does.
Do not use the suggested `std::signbit(x) || x != 0.0`. On a thread with DAZ on, a subnormal offset still compares equal to 0 and is dropped (shown above with denorm_min).
After the fix, a -0.0-only start state takes the documented path: the prologue is built and leadBlocks = 1 + ceil(shortFadeFrames / block). The selection is a Refresh: no event, change_count unchanged, the Snap flag consumed (D-228). The same path already runs for denorm_min without DAZ: lead 2, state identical.
Add a test: a mid-run recording whose only input is -0.0 (and one with denorm_min, creating the replayer under DAZ) gives leadBlocks == SnapLead and state bits equal to the recorded run in every recorded block.
In livelink-protocol.md §9.5, change 「0 でない」 for playerOffsetSeconds to a bit test, e.g. 「ビットが +0 でない（−0 も当てる）」.
Do not take the alternative of canonicalising -0 in snd_set_output_latency_offset. api/ is outside WP-10 (brief "Must NOT touch"). It would also leave System::SetOutputLatencyOffset and the preview engine able to pass -0, and it contradicts the package's own round-trip test of -0 through variant 4.

### 指摘 replay-5: §9.4 and D-239 list the CORRUPT placements of Output without 'after a start Cell / Override', which the code refuses

- 場所: `spec/interface/livelink-protocol.md:410`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** §9.4 (:410-411) says Output goes before the first Cell / Override / Arena, but the CORRUPT sentence lists only "Begin の前、2 つ目、最初の Arena の後". D-239 (CONTRACTS.md:628) has the same list. Replayer::Init refuses Output after a start Cell or Override too (`... || info_.startCells != 0u || info_.startOverrides != 0u) return SND_ERR_CORRUPT`, replayer.cpp:213-217). This is the tester's first document gap: I agree it is a real gap, and no test pins it (M16 above). The tester's second gap (a live transitionMs is brought into [shortest fade, 10 s]) is a core rule from WP-07 (core/src/output_profile.cpp:122) that applies the same way in record and replay. So it changes no replay result: at most a one-line note in §9.6, not a defect. The third gap (SameOutputConfig compares transitionMs by bits) is not a defect: ApplyRecordedOutputConfig copies the bits, so only a host that builds the config by hand with +0 against a recorded -0 gets kReplayOutputConfig. That gives a conservative false 'does not reproduce', never a false 'reproduces'.

**Evidence.** Fuzz harness h2asan (ASan+UBSan) placement section, fuzz-asan.log: `(c) Output after the first Cell  reader none create -12`, `(c) Output after the Override (before the first Arena)  reader none create -12`, `(c) Output right after Begin (valid) ... create 0`. Text at livelink-protocol.md:410-411 and CONTRACTS.md:628 read with sed.

**Reproduction.** cat /home/user/sonus-refute/scratch/wp10/review-replay/fuzz-asan.log (rerun: ./h2asan)

**Suggested fix.** Change the sentence to "Begin の前、2 つ目、最初の Cell / Override / Arena の後にあれば SND_ERR_CORRUPT" in §9.4 and D-239. Optionally add to §9.6 that a live transition value is clamped to [shortFadeFrames / rate, 10 s] like every other transition.

**Verifier (corrected claim).** The finding holds, with two small corrections.

1. The documents and the code disagree. livelink-protocol.md:410-411 says where Output goes: after Begin, before the first Cell / Override / Arena. But its CORRUPT sentence lists only three cases: before Begin, a second one, and after the first Arena. CONTRACTS.md:628 (D-239) has the same three-case list, although it also says 「Begin の直後に 1 つだけ」. Replayer::Init (livelink/src/replayer.cpp:214) also returns SND_ERR_CORRUPT when Output comes after a start Cell or after a start Override. The code's rule matches §7 「並び」 (livelink-protocol.md:148), the header comment (livelink_protocol.hpp:490-492) and record_format.hpp:41-42. So the document should change, not the code.
   - No test covers this refusal. I removed both conditions (`startCells != 0u` and `startOverrides != 0u`) and every relevant test still passed. That is stronger than the reviewer's M16, which removed only the Cell condition.

2. Correction to the reviewer's evidence. In the reviewer's harness, the "Output after the Override" case was not isolated: the record has two Cells before the Override, so the refusal there came from the Cell check. I isolated the cases (records with only an Override, or only Cells), and each condition refuses on its own.

3. Correction to the second gap. §9.6 already says 「範囲の外の有限な値は書けて、選択が読むときに範囲へ丸める」, so the clamp is stated in general terms. Only the numbers [shortFadeFrames / rate, 10 s] are missing. Also, a negative transitionMs is not clamped: it means "not authored" (bank-format.md:570). As the reviewer says, it changes no replay result; it is a documentation nit.

4. The third gap is not a defect, as the reviewer says. It only ever reports "does not reproduce" when the run does reproduce, never the other way round.

Severity: minor. It is a gap in the documents plus a missing test, not a code defect. No real recording can contain this placement: the writer always puts Output right after Begin, and livelink_v12_record_test.cpp:242 checks that.

**Verifier (evidence).** Everything below ran on the worktree at 3905e79. My files are in /home/user/sonus-refute/scratch/wp10/verify-replay/. I made no changes in the worktree.

(1) Text and code, read:
- livelink-protocol.md:410-411: 「Begin の後、最初の Cell / Override / Arena の前に置く。Begin の前、2 つ目、最初の Arena の後にあれば再生は SND_ERR_CORRUPT。」
- CONTRACTS.md:628 lists only 「2 つ目・Begin の前・最初の Arena の後」.
- replayer.cpp:214: `if (!sawBegin || info_.haveOutput || info_.arenas != 0u || info_.startCells != 0u || info_.startOverrides != 0u) return SND_ERR_CORRUPT`
- The brief WP-10:119 lists the same three cases. Its line 114 says to write Output right after the RecordBegin push.

(2) Reviewer's harness rerun (`review-replay/h2asan --filter Placement`):
- Output after the first Cell: reader none, create -12
- Output after the Override: create -12
- Output right after Begin: create 0
- The record's kinds were `2 4 6 9 7 7 8 1 1`. The Override comes after both Cells, so the "after the Override" case also fails the Cell check and does not isolate the Override condition.

(3) My isolated harness (`verify-replay/placement`, built with `build.sh placement.cpp placement`), output:
- Override only, Output right after Begin: reader none, create 0
- Override only, Output after the Override: reader none, create -12
- Cells only, Output right after Begin: create 0
- Cells only, Output after the first Cell: create -12
- Output between the Cells and the Override: create -12
- SND_ERR_CORRUPT is -12 (types.h:52).

(4) Not covered by tests:
- I compiled a mutant of replayer.cpp with both conditions removed and linked it ahead of libsonus_livelink.a.
- The placement harness linked against the mutant now creates 0 in all three misplaced cases, so the mutant is in effect.
- I relinked 13 test binaries against it: livelink_v11_record, indep_s7_record, v12_output, v12_record, indep_v12_{protocol,override,cells,record,fuzz}, integration_livelink_record, replay_extremes, indep_livelink_profile_record, indep_livelink_replay_fuzz. All passed, 0 failed (logs in verify-replay/mut/run_*.log).
- The existing placement tests (livelink_v12_record_test.cpp:585-593, indep_v12_record_test.cpp:496-520) cover only a duplicate, before Begin, after the first Arena and at the end.

(5) Gap 2:
- core/src/output_profile.cpp:122 is `t = t < minimum ? minimum : (t > 10.0 ? 10.0 : t);` with minimum = shortFadeFrames / rate. Live cells, bank values and the config all reach this same code in recording and in replay.
- §9.6 (livelink-protocol.md, the f32 row) already says that out-of-range finite values are brought into range.

(6) Gap 3, run with `verify-replay/negzero`:
- Setup: config output_profile_transition_ms = -0, rows with transitionMs -1 (not authored, so the config transition is used), a device switch inside the recording.
- The recorded bits are 0x80000000. A host config built with ApplyRecordedOutputConfig sets no condition.
- With +0 in the host config instead, kReplayOutputConfig is set. On the mid-run recording, ReproducesRecordedRun goes from 1 to 0.
- In both cases there are 0 audio differences and 0 state differences against the recorded run (mid-run, 49 blocks), and the -0 and +0 replays have identical audio.
- So the bitwise comparison (replayer.cpp:100) only ever says "does not reproduce" when the run actually does.
- SameOutputConfig uses memcmp, so its result is the same with or without DAZ.

(7) Side observation, outside this finding, run with `verify-replay/daz`:
- CheckRecordOutput (record_format.cpp:232, `r.transitionMs < 0.0f`) refuses transitionMs bits 0x80000001 and 0x807FFFFF without DAZ, but accepts them with MXCSR FTZ+DAZ (0x9fc0).
- The config checks use the same pattern (api/compose/config_check.cpp:82, core/src/output_profile.cpp:269-270). So a game that creates its System on a DAZ thread with a negative-subnormal transition_ms would write a recording that a replay host without DAZ refuses (the reader reports BadSections). This is an extreme edge case; I mention it only because the task asks about DAZ.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Smallest correct fix, in the documents only:
- livelink-protocol.md:411: change the list to 「Begin の前、2 つ目、最初の Cell / Override / Arena の後にあれば再生は SND_ERR_CORRUPT」.
- CONTRACTS.md:628 (D-239): change it the same way, to 「…2 つ目・Begin の前・最初の Cell / Override / Arena の後は再生が SND_ERR_CORRUPT」.
- Do not change the code. Its stricter rule matches §7 「並び」 and the header comments.

Recommended: pin the rule with a test. In indep_v12_record_test.cpp `MisplacedDuplicatedOrTruncatedOutput`, or in livelink_v12_record_test.cpp near line 593, add:
- Output inserted right after the first Cell: expect SND_ERR_CORRUPT.
- A record without Cells and with Output inserted after its Override: expect SND_ERR_CORRUPT. This case is needed to pin the Override condition by itself, because in a full start state the Cells come first.

Optional nit for §9.6: give the transitionMs range explicitly. A written value of ≥ 0, including -0, is raised to at least the shortest fade (shortFadeFrames / rate) and capped at 10 s. A negative value means "not authored". Nothing needs to change for SameOutputConfig.

## 観点: live（ライブの OPRF のセル、オーディオのスレッドの実行、並行、テストと文書の質）

### 確かめて問題が無かったこと

All runs used worktree /home/user/sonus-refute/wt/wp10 at 3905e79. Its git status stayed clean. I created no worktree of my own; every file I wrote is under /home/user/sonus-refute/scratch/wp10/review-live/.

- **Baseline:** ctest -R '^(livelink_|indep_s7|contract|integration_indep_livelink|integration_livelink|core_live)': 49/49 passed (log in baseline_debug.log).

- **Storm** (h/storm_test.cpp; 20000 RenderBlock calls on the audio thread):
  - Load: 3 threads send SetValue, RevertValue and ReadCell on random OPRF columns, including id and out-of-range values. A fourth thread sends OverrideOutput on/off, QueryOutput, ClearOverrides, Start/StopRecording and ReloadBank. The owner thread unloads and loads a second bank with the same row ids and calls SetOutputDevice, SetOutputProfileMode, SelectOutputProfile and SetOutputLatencyOffset.
  - Debug: passed.
  - Debug with SND_RT_ABORT=1: passed (8.8M commands, 16808 recordings, 2670 bank loads), with no RT violation.
  - TSan: passed (10.8M commands sent, 149381 overrides, 191625 queries, 28657 recordings, 1446 loads and 1420 unloads) with 0 ThreadSanitizer reports. Log: h/storm_tsan_run2.log.

- **Repetitions:**
  - livelink_v12_output_test and livelink_v12_record_test, 50 times each alone: 50/50 and 50/50.
  - 20 rounds of 4 parallel instances (Debug): output test 80/80; record test 79/80. The one failure is a finding.
  - build-tsan, 10 times each: 10/10 and 10/10, 0 TSan warnings.

- **Mutations:** 22 single-line mutations (W1, W2, S1-S6, C1-C3, R1-R5, L1-L6). 20 were killed, S6 is equivalent and L5 survived (logs in mut/mut_all.log and mut/mut_all2.log).

- **Live cells:**
  - The CheckEdit rules match §9.6.
  - Writes to the active and inactive rows re-select on the next block (Refresh sets prof.dirty).
  - The switch / restate / refresh classes each give the expected event count.
  - Writes during unload and hot reload were exercised by the storm with no crash or race.

- **Override bookkeeping:**
  - Matching by kind only is the same in runtime Admit and in core.
  - The start state writes the Override once, and a later change appears as a command (R1 and R3 are killed).
  - The replay applies the prologue and the override exactly once.

- **EventLog:** one OutputProfile entry per core Switch/Restate, and the field mapping matches §9.6.

- **Documents and file scope:**
  - praesidium.json: 160 units, no duplicates; every changed .cpp has a unit.
  - The must-not-touch files were not touched by c5d2e1b, 1c79e6b or the tester commits.
  - indep_s7_properties A1/A3/I1/J3 agree with the tests.
  - The 1.1 reader stops on kind 9, as §9.7 says.
  - The shortFadeFrames formula is the same as core's create.cpp.

- **Tester's points:**
  - M10 order equivalence: agreed. Variants 2, 3 and 4 write disjoint state, and the selection runs once at the end of ApplyCommands.
  - The three departures: agreed.
  - The transitionMs floor is core's rule for bank values too, so it is a nit at most.
  - SameOutputConfig comparing -0 and +0 by bits is a conservative nit: ApplyRecordedOutputConfig copies the bits, so a replay host never hits it.

- **FTZ/DAZ:** CheckEdit's isfinite, memcmp in SameOutputConfig and the variant-4 double comparisons give the same result with or without DAZ.

- **Tests:** they wait with StepUntil/Until/WaitOutputState deadlines (5-20 s), not fixed sleeps. Fixed step counts are used only for negative checks.

### 確かめていないこと

**Not run:**
- The flake in StartStateDeviceOverrideIsReplayed did not reproduce in 80 further runs (8 parallel). Its cause (ack before arena publish) is derived by reading the code.
- Other compilers or platforms: I did not run MinGW, Windows or Clang.
- An ASan build.
- The storm used one fixed random seed. Each configuration ran once (Debug, Debug with SND_RT_ABORT=1, TSan).

**Excluded from the findings as pre-existing or outside WP-10:**
- At core's limit of 32 live overrides (core.hpp:108), an OutputDevice enable is acked OK and recorded by the runtime but dropped by core, the same as OverrideParam.
- CheckRecordOutput's `transitionMs < 0.0f` (reader thread) and InitOutputProfile's check (WP-07) give a DAZ-dependent result for a negative subnormal.
- output_profile_bank.cpp:88 `offsetMs/1000.0f` can produce a subnormal that FTZ flushes (WP-09).
- The forward-compatibility revert problem may also exist for older tables with bounded enums (VLGR stealMode, MPLS mode). I only ran OPRF.

**Worth remembering (learned in this run; for the main session to decide):**
- In livelink/src/server.cpp, the server's Run loop sends a tool command's ack before sys->Flush() publishes the command arena.
- RecordControl start goes straight to the runtime (rt->RequestRecording).
- So an acked command can reach core after a later StartRecording takes effect. Tests should wait for the effect in core state, not for the ack.

Nothing in memory bore on this task.

### 指摘 live-1: A mid-run recording with live OPRF edits and default profile inputs does not reproduce, but ReproducesRecordedRun() returns true

- 場所: `livelink/src/replayer.cpp:73`
- 指摘した側の重さ: major
- 反証の判定: confirmed（重さ major）

**Claim.** NonDefaultOutput (replayer.cpp:73-76) decides whether the replay adds the Snap prologue and the snap lead (replayer.cpp:283, 508-512). It looks only at modeWord, manualProfile, device, playerOffsetSeconds and a device override. It ignores start Cells on OPRF. Take a mid-run recording whose start state holds live OPRF edits while the inputs are the defaults: no device reported, AUTO, no override. The replay gets leadBlocks = 1. The start cells are written in that lead block, and the re-selection they cause runs as a normal, full-length transition into the recorded blocks. The recorded run had already settled. The result contradicts livelink-protocol.md §9.5 line 435 ("ほかの項目と、最初の記録ブロックからの音は一致する") and FINAL F5. The conditions flag nothing, so ReproducesRecordedRun() returns true.

**Evidence.** Harness /home/user/sonus-refute/scratch/wp10/review-live/h/review_rec_test.cpp, ReviewRec.MidRunCellsWithDefaultInputs. The tool sets HpRow transitionMs = 400 and kindMask = 0xFFFFFFFF, waits until the profile settles (recorded flags 0), then calls StartRecording.

Output, default inputs:
[default inputs] lead 1, conditions 00000004, reproduces 1; recorded blocks 121; replay TRANSITIONING in 74 blocks; state differs in 74 blocks; audio differs in 37888 samples, last differing recorded block 73
first recorded block: recorded flags 00000000 | replay flags 00000020
Failing checks: review_rec_test.cpp:143 (audio == 0, lhs 37888) and :144 (state == 0, lhs 74).

Same setup with a device reported (ReviewRec.MidRunCellsWithAReportedDevice): lead 2, 0 state differences, 0 audio differences. So the Snap path handles the cells; it is just not chosen when only the cells differ from a fresh System.

**Reproduction.** Build and run:
cd /home/user/sonus-refute/scratch/wp10/review-live/h && ./build.sh $PWD/review_rec_test.cpp $PWD/review_rec_test
cd /home/user/sonus-refute/wt/wp10/build/livelink/test && /home/user/sonus-refute/scratch/wp10/review-live/h/review_rec_test --filter ReviewRec.MidRunCellsWith

**Suggested fix.** In Init, count the start RecordCells whose fourcc is OPRF. Treat any such cell as a non-default output start: outputStart = ... || oprfStartCells != 0. The Snap prologue and SnapLeadBlocks then apply, as they already do when a device is reported. Add the default-inputs case to livelink_v12_record_test (MidRunWithDefaultInputsKeepsTheLeadBlocks has no cells).

**Verifier (corrected claim).** The claim holds as stated, and it is not tied to the reviewer's 400 ms edit. NonDefaultOutput (livelink/src/replayer.cpp:73-76) is the only thing that decides outputStart (:283), and so the Snap prologue and SnapLeadBlocks (:509-512). It ignores start RecordCells on OPRF. Take a mid-run recording made with default profile inputs (device 0, modeWord == OutputModeReserved(configMode,0,0), no manual choice, offset 0, no OutputDevice override) whose start cells are live OPRF edits that changed the applied profile. Its replay gets leadBlocks 1. The cells are written in that lead block (Next -> ApplyStartState, :688-692), and the re-selection runs an unsnapped transition of the row's full length into the recorded blocks. The recorded run had already settled. Info().conditions holds only kReplayMidRun, so ReproducesRecordedRun() returns true. That contradicts replayer.hpp:60-66, livelink-protocol.md §9.5 line 435 and brief goal (d). The bug needs a game that reports no device at all. With any device reported, the Snap path already covers the cells.

**Verifier (evidence).** Code read: replayer.cpp:73-76 checks modeWord, manualProfile, device, playerOffsetSeconds and deviceOverride only. :283 outputStart = applyStart_ && haveOutput && NonDefaultOutput(...). :508 sets leadBlocks = 1 when there are start cells. :509-512 raises the lead to SnapLeadBlocks only if outputStart. :688-692 writes the start cells in the first lead block. livelink-protocol.md:435 says 「ほかの項目と、最初の記録ブロックからの音は一致する」. replayer.hpp:60-66 says ReproducesRecordedRun() means the replay renders what the recorded run rendered when the start state is complete (lostState 0). No existing test records OPRF start cells: grep OPRF finds nothing in livelink_v12_record_test.cpp or indep_v12_record_test.cpp.

What I ran: I copied the reviewer's harness to /home/user/sonus-refute/scratch/wp10/verify-live/, rebuilt it with its build.sh against the prebuilt /home/user/sonus-refute/wt/wp10/build libraries, and ran `review_rec_test --filter ReviewRec.MidRunCellsWith` from build/livelink/test.
- [default inputs] lead 1, conditions 00000004, reproduces 1; recorded blocks 121; replay TRANSITIONING in 74 blocks; state differs in 74 blocks; audio differs in 37888 samples, last differing recorded block 73. First recorded block: recorded flags 00000000, replay flags 00000020. FAILED audio==0 (lhs 37888) and state==0 (lhs 74), at lines 151/152 of my copy; the reviewer cites 143/144, which does not matter.
- [device reported] lead 2, 0 state and 0 audio differences, OK. The reviewer's numbers are reproduced exactly. The harness aligns blocks the same way as the official Replay() helper (livelink_v12_record_test.cpp:110-157). That this case gives 0 differences rules out an alignment artefact.

My own variant: /home/user/sonus-refute/scratch/wp10/verify-live/verify_rec_test.cpp, VerifyLive.KindMaskOnlyDefaultInputs. Only kindMask is written; HpRow keeps the bank's authored 20 ms transition. Result: lead 1, conditions 00000004, reproduces 1; TRANSITIONING in 3 recorded blocks; state differs in 3 blocks; audio differs in 1408 samples. So the bank's own transition is enough to break reproduction. A live transitionMs edit (up to 10 s) widens the mismatch to as much as the whole transition.

Fix check: replayer_fix.cpp is a copy of replayer.cpp plus 3 lines. Pass 1 sets oprfCells when a start RecordCell has fourcc == bf::chunk::OPRF, and :283 becomes `(NonDefaultOutput(...) || oprfCells)`. I compiled it with the target's flags (-Werror) and linked it ahead of libsonus_livelink.a. Results:
- Default-inputs case: lead 2, 0 TRANSITIONING blocks, 0 state differences, 0 audio differences, OK.
- The existing livelink_v12_record_test (9 tests), livelink_indep_v12_record_test (11), livelink_v11_record_test (11), livelink_indep_s7_record_test (8), livelink_indep_v12_fuzz_test (5) and livelink_v12_output_test (19), relinked with the fix: all 0 failed.

Why the extra commands change nothing else: in core (core/src/output_profile.cpp:300-345), variant 2 with device 0 writes the create-time device {0,0,0,0}, variant 4 writes offset 0, and variant 3 restates configMode and only sets snapOnce. STATUS §5 / D-228 says a start state that causes no switch still consumes Snap.

Not a documented limit: the recorded run had settled (flags 0 at StartRecording, nothing playing, lostState 0). This is not the 'recording started inside a transition' limit the brief and §9.5 name.

Severity: major. A silent wrong answer from the replay's main reproducibility predicate, in a case reachable through this package's own new feature (live OPRF cells recorded as start cells). The trigger is narrow (mid-run, no device input at all, AUTO, no override), but the divergence lasts the whole start transition, which the tool can set to 10 s. The brief's definition of 'non-default' did not consider OPRF start cells, and following it makes the code violate the brief's goal (d) and §9.5.

**Verifier (severity).** major

**Verifier (fixAdvice).** Smallest fix (verified):
- In Replayer::Init pass 1 (replayer.cpp, the kRecordCell branch at :221-223), set `oprfCells = true` when `it.cell.fourcc == bf::chunk::OPRF`.
- Change :283 to `outputStart = applyStart_ && info_.haveOutput && (NonDefaultOutput(info_.output, deviceOverride) || oprfCells)`.

The existing prologue then sends variant 3 with Snap plus variants 2 and 4. Variants 2 and 4 carry the default values and are no-ops in core. SnapLeadBlocks applies (2 at 48 kHz / 256).

Update the documents in the same commit:
- livelink-protocol.md §9.5, the condition list under 開始時の入力: add 「または開始時の Cell に OPRF がある」.
- replayer.hpp:45-51 comment.
- The D-239 row in CONTRACTS.md.

Add a test to livelink_v12_record_test: a mid-run recording with no device reported, AUTO, and a live OPRF cell that changes the applied profile. Check leadBlocks == SnapLead, and that audio and state of every recorded block match (ignoring change_count and transition_seconds). Cover both a kindMask-only edit and a long transitionMs edit.

Pre-1.2 recordings cannot contain OPRF cells, and the no-cell MidRunWithDefaultInputsKeepsTheLeadBlocks keeps its lead.

### 指摘 live-2: A mid-run recording that starts during a profile switch is not counted as lost state; the replay snaps and differs in every transition block

- 場所: `livelink/src/runtime.cpp:946`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** RecordStartState records only the profile inputs. It does not record that a switch is still ramping (TRANSITIONING) when the recording starts, and it does not add that to lostState. The playbacks still alive at the start are counted at runtime.cpp:946-950. The replay snaps to the target profile, while the recorded run is still blending. State and audio differ for the rest of the recorded transition, yet ReproducesRecordedRun() returns true. replayer.hpp:60-66 defines ReproducesRecordedRun as 'mid-run with its whole starting state in it'. §9.5 (livelink-protocol.md:432-435) claims the audio matches from the first recorded block. A realistic trigger: the tool sends OverrideOutput and then StartRecording straight away, within the row's transitionMs.

**Evidence.** ReviewRec.MidRunStartedDuringATransition: a device is reported, HpRow transitionMs is set to 10000, and the recording starts while TRANSITIONING. Output:
recording on at block 222, flags 00000020
lead 2, conditions 00000004, reproduces 1; recorded blocks 121; replay TRANSITIONING in 0 blocks; state differs in 121 blocks; audio differs in 61952 samples
first recorded block: recorded flags 00000020 | replay flags 00000000
The tester's RecordMidRun (livelink_v12_record_test.cpp:385) waits for !TRANSITIONING before recording, so this window is never exercised.

**Reproduction.** Same binary as the previous finding:
/home/user/sonus-refute/scratch/wp10/review-live/h/review_rec_test --filter ReviewRec.MidRunStartedDuringATransition
Run it from /home/user/sonus-refute/wt/wp10/build/livelink/test.

**Suggested fix.** In RecordStartState, read the output-profile state. If SND_OUTPUT_PROFILE_FLAG_TRANSITIONING is set on a mid-run start, do ++lost, like the playbacks alive at the start. ReproducesRecordedRun() then becomes false. Add this case to the §9.5 limit paragraph.

**Verifier (corrected claim).** The main claim holds. LiveRuntime::RecordStartState (livelink/src/runtime.cpp:916-975) records only the profile inputs (LiveOutputInputs, :957). It adds nothing to lostState for a profile switch that is still ramping when the recording starts. It counts only struct edits, cells and playbacks alive (:946-950). The replay's lead block brings the replaying System to the end state of the switch: a snapped switch when the inputs differ from the defaults, or no switch at all when they are the defaults. The recorded run is still blending at that point. Audio and state therefore differ in every recorded block until the recorded switch ends, and agree after it. Info().lostState is 0 and conditions is only kReplayMidRun, so ReproducesRecordedRun() is true. That contradicts its definition: replayer.hpp:60-66 and livelink-protocol.md §7 lines 175-178 say "開始時の状態が全部入っている", and only state that cannot be detected at the start is assumed at its defaults. A ramp in progress is detectable at the start. livelink-protocol.md §9.5 lines 432-435 says that every field except transition_seconds / change_count, and the audio from the first recorded block, match. D-239 and replayer.hpp do not mention the case either. The brief's attack-surface section calls "a recording started in the middle of a profile transition" "the documented limit", but no document states it.

Two corrections to the finding. (1) The window is exercised. The test the reviewer cites, livelink_v12_record_test.cpp:385, is the implementer's, and it does wait for the switch to end. But the independent tester's IndepV12Record.RecordingStartedInsideATransition (livelink/test/indep_v12_record_test.cpp:321-347) records inside a 400 ms switch. It only asserts that the audio differs and stops differing when the switch ends. Neither lostState nor ReproducesRecordedRun is pinned by any test in this window. (2) The trigger is not specific to OverrideOutput or cell writes. Any profile switch within output_profile_transition_ms before the recording starts is enough, including the game's own device report. The default of that setting is 250 ms (config.h:171).

**Verifier (evidence).** 1. Re-ran the reviewer's binary from /home/user/sonus-refute/wt/wp10/build/livelink/test:
/home/user/sonus-refute/scratch/wp10/review-live/h/review_rec_test --filter ReviewRec.MidRunStartedDuringATransition
-> "recording on at block 492, flags 00000020"; "lead 2, conditions 00000004, reproduces 1; recorded blocks 121; replay TRANSITIONING in 0 blocks; state differs ... in 121 blocks; audio differs in 61952 samples"; "first recorded block: recorded flags 00000020 ... | replay flags 00000000". The block number differs from the reviewer's 222 because of timing; the result is the same.

2. Wrote my own harness on the independent tester's helpers rather than the reviewer's or the implementer's: /home/user/sonus-refute/scratch/wp10/verify-live/h/vl_test.cpp. It includes indep_v12_record_test.cpp and uses its Record, ReplayWith, HostConfig and CompareRun, and it is linked like livelink_indep_v12_record_test. Run with `vl_test --filter VerifyLive`:
- Tester's scene (headphones report, 400 ms, record 10 blocks in): origin 2, lostState 0, conditions 00000004, reproduces 1, bitExact 1, leadBlocks 2. TRANSITIONING at the first recorded block. The recorded switch ends 64 blocks in. Audio differs in 65 of 121 blocks (0..64) and state in 64. First block: rec flags 00000020 vs replay 00000000, same profile.
- Default transition 250 ms, record 1 block after the report: reproduces 1, audio differs in 45 of 81 blocks (0..44).
- MANUAL + headphones + offset 0.1, 400 ms, 5 blocks in: reproduces 1, audio differs in 69 of 101 blocks.
- Control (record after the switch ended): lostState 0, reproduces 1, audio differs in 0 of 61 blocks.

3. Code reading:
- runtime.cpp:916-975: lost = struct log + edits beyond the cap + physical effects + cells outside known banks + st.playbacks (:946-950). Nothing reads the profile state.
- replayer.cpp:531: kReplayStateLost only from lostState. replayer.hpp:232: the predicate is conditions & kReplayBreaksRecordedRun.
- RecordStartState runs in OnBlock (runtime.cpp:671), which core calls after Publish at the end of the block (core/src/frame.cpp:94). So the published TRANSITIONING flag of the block before the first recorded one is readable there.
- Documents: livelink-protocol.md:432-435 (the §9.5 limit paragraph), :175-178 (the §7 definition of the predicate), CONTRACTS.md:628 (D-239: "戻るのは入力だけ", no mention of a switch in progress), brief WP-10-livelink-output.md attack surface ("is the documented limit — measure how many blocks differ").

Not run: an OverrideOutput sent immediately before StartRecording as the trigger. The code path is the same, because only the inputs are recorded whatever caused the switch.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Smallest fix, in livelink/src/runtime.cpp RecordStartState right after the D-175 playbacks block (:946-950): `snd_output_profile_state ps{}; sys.GetOutputProfileState(&ps); if ((ps.flags & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) != 0u) ++lost;`. This is real-time safe: it runs in OnBlock on the audio thread, which is the only writer of that seqlock, so the read succeeds on the first try. The 16-bit cap is already applied. Begin.lostState then counts it, kReplayStateLost is set, and ReproducesRecordedRun() becomes false. BitExactExpected stays true, which is correct because two replays still agree.

Documents: add one sentence to the §9.5 limit paragraph (livelink-protocol.md:432-435): a recording started while a switch is still in progress differs in sound and state until the recorded switch ends, and that start counts in lostState. Make the same change to D-239 and to the lostState list in replayer.hpp:60-66 / §7 :175-178.

Test: extend IndepV12Record.RecordingStartedInsideATransition, or add an implementer test, to pin lostState >= 1, kReplayStateLost and ReproducesRecordedRun() == false inside the switch. Pin lostState 0 and true for the control that records after the switch ends, as DeterminismMatrix's mid-run scenes do today (not run).

If the owner prefers not to change the code, the minimum is to document the limit in §9.5 and say that the predicate does not detect it. But the code fix costs one read and matches the definition of the predicate.

### 指摘 live-3: RevertValue and the disconnect revert silently fail to restore an OPRF enum value that the bank checker accepts but the live rule refuses

- 場所: `livelink/src/value_applier.cpp:289`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** The bank checker (CheckOutputProfiles) accepts unknown spatialMode, latencyPolicy and stagePreset values for forward compatibility. Selection reads them as INHERIT (comment at live_link.cpp:155-156). The live rules (live_link.cpp:160-162) bound these columns at BINAURAL, OFFSET_ONLY and TELEVISION. After a tool edits such a cell, RevertCell (value_applier.cpp:289) and RevertAll (value_applier.cpp:250) write the original back through LiveWriteCell. That call runs CheckEdit (core/src/live_link.cpp:517), which refuses the original value. The edit entry is dropped anyway, and the result is SND_OK. The cell keeps the tool's value and the selection keeps the edited profile behaviour. This breaks the revert guarantee and the house rule against silent failure.

**Evidence.** Harness /home/user/sonus-refute/scratch/wp10/review-live/h/review_live_test.cpp. ReviewBank patches the HpRow column.
- spatialMode (column 5) is 3 in the bank. SetValue 1 returns OK. RevertValue returns 0 (OK), but the cell stays 1, and the state's spatial changes from 2 before the edit to 1 after.
- latencyPolicy (column 6) is 4 in the bank; the cell stays 1.
- stagePreset (column 8) is 4 in the bank; the cell stays 3, and the stage changes from 1 to 3.
- Disconnect revert (ReviewLive.DisconnectRevertOfForwardEnumValue): stage is 1 before, 3 live, and still 3 after the revert.
Failing checks: review_live_test.cpp:84 (lhs 1, rhs 3), :86, :88 and :122.

**Reproduction.** Build and run:
cd /home/user/sonus-refute/scratch/wp10/review-live/h && ./build.sh $PWD/review_live_test.cpp $PWD/review_live_test
Run ./review_live_test from /home/user/sonus-refute/wt/wp10/build/livelink/test.

**Suggested fix.** Give LiveWriteCell a restore mode for reverts that skips CheckEdit and writes the bank's own original bits. Alternatively, bound the OPRF enum rules the way the checker does (any value, with selection reading unknown values as INHERIT). In either case, do not report OK and drop the entry when the write was refused. Add a test with an out-of-range enum value in the bank.

**Verifier (corrected claim).** Confirmed as stated, with one correction to where the defect comes from. Suppose a bank holds an OPRF spatialMode, latencyPolicy or stagePreset value above today's known values. CheckOutputProfiles accepts such values (bank_check.hpp:916-918), and the selection reads them as INHERIT (output_profile_select.cpp:106-108). After a tool changes such a cell, neither RevertValue nor the revertOnDisconnect revert can put the original value back. Core's CheckEdit (live_link.cpp:516-517) refuses the value against the new OPRF rules at live_link.cpp:161-163. The applier then ignores the refusal: value_applier.cpp:289-290 for RevertCell, :249-253 for RevertAll. It drops the edit entry anyway and the Ack is SND_OK. Afterwards ReadCell even reports original == current == the tool's value with the overridden flag cleared, so the tool loses the bank value. The profile state also stays on the edited behaviour: spatial_requested stays 1 instead of 2, and stage stays 3 instead of 1. Correction: the mechanism is older than WP-10. value_applier.cpp and LiveWriteCell/CheckEdit were not changed by 979a121..3905e79. The same silent failure already happens for older rule columns that the bank checker does not bound. PARM.scopeMask is one: a bank value of 15 against a live rule maximum of 7 is not restored either (reproduced). Others have the same shape by derivation (not run): EVNT.virtualReturn, SEND.preFader, VLGR.stealMode, MPLS.mode and MSTG.overlap. WP-10 spreads an existing defect to three new columns. It does this by following the bounds the brief prescribed (brief section 4: spatialMode 2u, latencyPolicy 3u, stagePreset 3u), but the result breaks the revert guarantee in livelink-protocol.md 8.2.

**Verifier (evidence).** Code path (read):
- core/src/live_link.cpp:157-165 (added in c5d2e1b) bounds spatialMode at BINAURAL (2), latencyPolicy at OFFSET_ONLY (3) and stagePreset at TELEVISION (3).
- core/src/live_link.cpp:515-517: LiveWriteCell accepts a write without checks only when the value is unchanged; otherwise it runs CheckEdit, which refuses any value above the bound.
- contract/internal/include/snd/format/bank_check.hpp:916-918: the bank checker accepts unknown enum values on purpose (forward compatibility), and bank/test/validate_test.cpp:511-523 pins this (spatialMode 0xFFFFFFFF, latencyPolicy 4, stagePreset 99 accepted).
- core/src/output_profile_select.cpp:106-108: the selection reads values above the bound as INHERIT.
- livelink/src/value_applier.cpp:289-290 (RevertCell) and :249-253 (RevertAll) ignore a failed LiveWriteCell. They clear the entry and return ApplyOutcome{SND_OK} (value_applier.hpp:92-95).
- livelink-protocol.md 8.2 (line 204) promises that RevertValue puts the remembered original back.
- `git diff 979a121 3905e79` leaves value_applier.cpp unchanged. Its only changes to live_link.cpp are the OPRF rules and the Refresh dirty flag.

Reproduced with my own harness, not the reviewer's: /home/user/sonus-refute/scratch/wp10/verify-live/revert_forward_enum_test.cpp. It uses its own bank builder, built with the reviewer's build.sh plus -Werror and run from build/livelink/test. Output:
- Control (bank stage 2, live 3): after RevertValue current 2, state stage back to 2. A working revert is visible to the harness.
- spatial (bank 3, live 1): after SetValue, current 1, original 3, flags 1. After RevertValue (ack 0), current 1, original 1, flags 0. State spatial_req: bank 2, live 1, reverted 1.
- latency (bank 4, live 1): after the revert, current 1, original 1, flags 0, ack 0.
- stage (bank 4, live 3): after the revert, current 3, original 3, flags 0. State stage: bank 1, live 3, reverted 3.
- Disconnect revert (revertOnDisconnect=true): stage 1 when the bank's own row is selected, 3 while edited, 3 after the disconnect revert.
- Older column, PARM.scopeMask (bank 15): after SetValue 3, current 3, original 15, flags 1. After RevertValue (ack 0), current 3, original 3, flags 0.
- All 6 checks of the harness passed; each check asserts the behaviour reported above.

The reviewer's binary (/home/user/sonus-refute/scratch/wp10/review-live/h/review_live_test --filter ForwardEnum) reproduces its stated failures: :84 (lhs 1, rhs 3; lhs 1, rhs 4; lhs 3, rhs 4), :86 (lhs 1, rhs 2), :88 (lhs 3, rhs 1) and :122 (stage before 1, live 3, after 3).

Test gap: no bank in livelink_v12_common.hpp or indep_v12_common.hpp carries an unknown enum value. livelink_v12_output_test.cpp:856-858 and indep_v12_cells_test.cpp:75-81 only test that SetValue refuses such values.

Severity: minor. Reaching it needs a bank with an enum value newer than the runtime knows (a newer build-tool minor, or a hand-made bank) plus a live edit of that cell. Reloading the bank restores the value. The failure is silent, though, and the game and tool values drift apart without either side being told. That is against the 'do not drop silently, do not let game and tool values drift' rationale of CONTRACTS.md D-183 and against livelink-protocol.md 8.2. The applier behaviour is pre-existing; WP-10 adds three OPRF columns to it.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Fix it once in the revert path, not per column:
1. In core, give LiveWriteCell a restore mode: an extra `bool restore` parameter, or a separate System::LiveRestoreCell. In that mode it skips CheckEdit, but keeps the checks that the bank, column and row exist, the 4-byte width check and the EVNT.priority exclusion. It then writes the bits and calls Refresh as usual. This is safe because the restored bits are what the cell held before the first edit (captured through *previous), so the bank checker and registration already accepted them.
2. Use the restore mode in value_applier.cpp RevertCell (:289) and RevertAll (:250).
3. If a restore write is still refused, return the error from RevertCell instead of SND_OK and keep the entry, rather than clearing it silently. The generation-mismatch skip in RevertAll can stay, because the bank is gone in that case.
4. Add tests that load a bank with OPRF spatialMode 3, latencyPolicy 4 and stagePreset 4, plus PARM.scopeMask 15, and check three things after RevertValue and after the revertOnDisconnect revert: the cell value, ReadCell original/flags, and the profile state.
5. In livelink-protocol.md 8.2 / 9.6, say that a revert restores the bank's own value even when it is outside the range SetValue accepts.

Do not take the alternative of widening the three OPRF rules to any value. It departs from the bounds in the brief and in the 9.6 table, and it leaves the same failure in place for PARM.scopeMask and the other enum columns the checker does not bound.

### 指摘 live-4: livelink_v12_record_test StartStateDeviceOverrideIsReplayed is timing-dependent (1 failure in 80 runs with 4 parallel instances)

- 場所: `livelink/test/livelink_v12_record_test.cpp:385`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** RecordMidRun(pretend) waits for the OverrideOutput ack and then for !TRANSITIONING (line 385) before StartRecording. That wait is already true when the override has not reached core yet. The server sends the ack (PumpSend) before sys->Flush() publishes its arena (server.cpp Run loop, about lines 1153-1162). A Flush can also find no free arena and retry on the next loop. RecordControl start sets the runtime flag directly (server.cpp:890, rt->RequestRecording). So an acked override can be applied after the recording has started. It is then recorded as the first command instead of as a start-state Override. The replay still matches, but the test's start-state assertions fail.

**Evidence.** rep_par.sh, 20 rounds of 4 parallel Debug instances: livelink_v12_record_test 79 passed, 1 failed. Log par_livelink_v12_record_test_11_3.log:
livelink_v12_record_test.cpp:509: FAILED: deviceOverrides == 1u (lhs 0)
:513: FAILED: rp.info.startOverrides == 1u (lhs 0)
:514: FAILED: rp.info.leadBlocks == ExpectedSnapLead (lhs 0, rhs 2)
The checks at :516-519 passed: LIVE_OVERRIDE at replay block 0, BINAURAL, 0 state and 0 audio differences. That fits the override arriving as the first recorded command. Rerunning only this test 80 times (8 parallel) did not reproduce it, so the cause is derived by reading the code, not reproduced.

**Reproduction.** /home/user/sonus-refute/scratch/wp10/review-live/rep/rep_par.sh (failure log kept at /home/user/sonus-refute/scratch/wp10/review-live/rep/par_livelink_v12_record_test_11_3.log). The single-test rerun is /home/user/sonus-refute/scratch/wp10/review-live/rep/rep_flake.sh.

**Suggested fix.** In RecordMidRun, when pretend is set, wait until StateOf(*f.sys).flags has SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE (and then !TRANSITIONING) before StartRecording. The same applies to any test that assumes an acked command is in the start state.

**Verifier (corrected claim).** The finding holds, and I reproduced it on purpose. It describes one of two ways the test fails, not the only one. In RecordMidRun(pretend=true), the wait at livelink/test/livelink_v12_record_test.cpp:385 waits for !TRANSITIONING, and that is already true when the OverrideOutput Ack has arrived but the command has not yet reached core. The reason is the order in the server loop: server.cpp:1158 PumpSend sends the Ack, and only then server.cpp:1162 sys->Flush() publishes the arena. OverrideOutput is not a tracked command: Record (server.cpp:328-336) tracks only ReplaceChunk and SetValue, so Reply sends the Ack as soon as the command is accepted. The spec agrees: livelink-protocol.md §5 line 100 and §9.1 say this Ack is the check/accept result, not the applied result. If the server thread stalls between those two lines, the test moves on to StartRecording. The server then calls RequestRecording directly (server.cpp:890). The audio thread reads that request at the END of the block (OnBlock, runtime.cpp:659-672, called from frame.cpp:94), but applies arenas at the START of the block (sys_apply.cpp:1297, before the tap). Depending on where the server resumes, two failures appear. (a) The override is applied in the block after the recording starts. It is then written as a recorded arena command, not as a start-state Override record, so lines :509, :513 and :514 fail; this matches the reviewer's log. (b) The override is applied in the same block in which the recording starts. It is then in the start state, but the recorded run is still in the middle of the 250 ms config transition (flags 48 = LIVE_OVERRIDE|TRANSITIONING, transition_seconds 0.25). The replay snapped the switch (flags 16), so :518 fails with 1 differing block and :519 fails with 512 differing samples. The defect is in the test only. The product behaves as documented, and neither outcome lets the test pass when it should not. The 'no free arena' path (recorder.cpp:234) can also exist by the code, but I did not run it, and it is unlikely here because there are 3 arenas per thread and the test thread renders blocks without pause.

**Verifier (evidence).** Code read: server.cpp:1158 `if (conn != nullptr) PumpSend();` comes before :1162 `if (registered) sys->Flush();`. OnOverrideOutput (server.cpp:673-688) calls Record(LiveOverride, ...); track=false, then Reply. OnRecordControl at server.cpp:890 calls rt->RequestRecording(true). RenderBlock (frame.cpp:46 ApplyCommands ... :94 liveTap.block) and runtime.cpp:661-672 start the recording in OnBlock. Admit (runtime.cpp:341-364) fills overrideOwners_ when the arena is applied, and RecordStartState (runtime.cpp:971-974) writes kRecordOverride only from that table.

Forced reproduction on the prebuilt Debug binary, without editing anything: gdb in non-stop mode holds only the server thread for 50 ms, once, at server.cpp:1162 (after PumpSend, before Flush), armed by OnOverrideOutput (server.cpp:687). Scripts: /home/user/sonus-refute/scratch/wp10/verify-live/{delay_flush.setup.gdb,run_gdb.sh}, log flush_hold_runs.log. Result: 6 of 6 runs FAILED. 3 runs gave exactly the reviewer's signature: ':509 FAILED deviceOverrides == 1u (lhs 0)', ':513 startOverrides (lhs 0)', ':514 leadBlocks (lhs 0, rhs 2)', with :516-519 passing. The other 3 gave ':518 StateDifferences(...) == 0u (lhs 1)' and ':519 AudioDifferences == 0u (lhs 512)'. A second batch with state dumps (dump.setup.gdb, parse_dump.py, dump_1..4.log) gave the same split. dump_1 shows the override applied at recorded block 1287 and firstBlock 1288; at 1288 the recorded run has flags=48, transition_seconds=0.25, while the replay has flags=16, transition_seconds=0.005. rp.info shows startOverrides=1, leadBlocks=2, firstBlock=lastBlock=1288.

Control (delay_send.setup.gdb): the same 50 ms hold placed at server.cpp:1158, before PumpSend, so both the Ack and the Flush come after it, passed 6 of 6. The test also passed under gdb with no breakpoints. So the race window is exactly the gap between sending the Ack and publishing the arena.

Natural reproduction: not reproduced on this machine (load about 1). par.sh, 4 parallel x 50 full binary: 200 passed. 12 parallel x 25: 300 passed. pin.sh, the single test, 4 instances pinned to CPU 0, x 50: 200 passed. The reviewer's log /home/user/sonus-refute/scratch/wp10/review-live/rep/par_livelink_v12_record_test_11_3.log exists and matches signature (a) line for line. So the natural rate is low and depends on load.

Scope: the test is new in c5d2e1b (`git log --diff-filter=A`). The Ack-before-Flush order is older (git blame: 5cc122f5 / 8630d300), and STATUS.md section 5 already lists the same root cause for integration_indep_livelink_d87c_test, but not for this test. The package's other tests wait on something they can observe after each Ack. livelink_v12_output_test.cpp:457/484/507/715 wait for LIVE_OVERRIDE. indep_v12_override_test waits for Overridden() or uses Barrier(). So within the v12 tests, RecordMidRun is the only wait of this kind that can pass before the override is in core.

Severity: minor. It is a test that fails at random under load, never a false pass, and there is no product defect.

**Verifier (severity).** minor

**Verifier (fixAdvice).** The smallest correct fix is to change the predicate at livelink_v12_record_test.cpp:385 so that, when pretend is set, it also waits for core to show the override:

SND_REQUIRE(UntilT(f, t, [&] { const std::uint32_t fl = StateOf(*f.sys).flags; return (!pretend || (fl & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE) != 0u) && (fl & SND_OUTPUT_PROFILE_FLAG_TRANSITIONING) == 0u; }));

Add a comment saying that the OverrideOutput Ack is sent before the arena is published. This is the same pattern as livelink_v12_output_test.cpp:457/507. Once LIVE_OVERRIDE is visible, Admit has already filled overrideOwners_ in that block, so the start state is certain to contain the override, and the !TRANSITIONING wait means something.

I checked this fix: I compiled a patched copy of only this TU (/home/user/sonus-refute/scratch/wp10/verify-live/fix/fixed.cpp) against the prebuilt libraries in build/. It passed 8 of 8 runs under the same forced 50 ms hold before Flush (fixed_flush_hold_runs.log), and the full binary passed 9 of 9 tests.

No change to the server or core is needed for this finding; the Ack semantics are documented. Optionally, an Ack-then-Barrier round trip (as in indep_v12_override_test) would also work. The reviewer's broader statement ('any test that assumes an acked command is in the start state') found no other instance among the WP-10 or independent v12 tests. The d87c test with the same cause is already recorded in STATUS.md.

### 指摘 live-5: No test checks that an OPRF priority edit alone re-selects (mutation L5 survives)

- 場所: `core/src/live_link.cpp:197`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** Changing Refresh so that a write to OPRF priority does not set prof.dirty passes every livelink_*, integration_*livelink* and indep_v12 test. A priority edit decides between two rows that match the same device. Without the dirty flag, the profile stays wrong until some unrelated input changes. The tests check only that the priority column accepts values (indep_v12_cells_test.cpp:73). They never check that a priority edit switches the profile.

**Evidence.** Mutation L5 replaced `if (fourcc == ch::OPRF) {` with `if (fourcc == ch::OPRF && column != co::OPRF_priority) {` and SURVIVED (mut_all2.log).
22 single-line mutations were run in total. 20 were killed; the killing tests are listed in mut_all.log and mut_all2.log. The other survivor, S6 (struct_size not set), is equivalent, because core/src/output_profile.cpp:59 already sets struct_size.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp10/review-live/mut && python3 mut.py L5
(The script compiles into the scratch directory and relinks copies of the libraries; it never writes into the worktree.)

**Suggested fix.** Add a live test with two rows that match the same device. Raise the losing row's priority with SetValue, then check that the profile switches, change_count + 1, and one OutputProfile event.

**Verifier (corrected claim).** Confirmed as a test gap only. The code is correct. At core/src/live_link.cpp:197, every live OPRF write, priority included, sets im.prof.dirty. With that, a priority edit alone re-selects: the profile switches, change_count goes up by 1, and one type-10 EventLog entry appears. No test pins this. If the mutant excludes OPRF_priority from the dirty branch, every test that could see it still passes. Under that mutant the profile stays on the old row until an unrelated input sets dirty.

Two refinements:
(1) Priority only decides between matching rows of equal specificity. Precedes() at core/src/output_profile_select.cpp:87-92 compares specificity first, then priority. So 'two rows that match the same device' must read 'two rows that match with the same specificity'.
(2) The gap is wider than priority. The same per-column exclusion also survives for transportMask, layoutMask, snapshot, stagePreset and latencyPolicy. Re-selection is pinned for only five columns: spatialMode, kindMask, stageAmount, latencyOffsetMs and transitionMs. Removing the whole refresh line is killed (report M6 / M13).

**Verifier (evidence).** Code: live_link.cpp:195-199. Refresh() sets `im.prof.dirty = 1u` for any `fourcc == ch::OPRF` and returns. Nothing else re-selects: UpdateOutputProfile (output_profile.cpp:364-402) calls SelectNow only when p.dirty != 0. dirty is otherwise set only by device / mode / offset variants, live overrides, bank (un)registration and snapshot free (output_profile.cpp:259,308,344,355,417,422,425,479). The selection reads OPRF_priority from the bank view on every call (output_profile_bank.cpp:72,81).

Harness (mine): /home/user/sonus-refute/scratch/wp10/verify-live/prio_test.cpp. It builds V12Bank with two rows RowA and RowB, both kindMask HEADPHONES and transport/layout 0, priority 0. RowA wins by row order. The test sets headphones, waits for RowA to settle, then sends `SetValue(OPRF RowB.priority = 5)`. It is linked once against build/core/libsonus_core.a and once against a scratch copy whose live_link.cpp.o carries mutation L5 (`if (fourcc == ch::OPRF && column != co::OPRF_priority)`). Results:
- original (`./prio_orig`): prof 9c657cae -> 9b657b1b (RowB), cc 1 -> 2, 'events for RowB: 1', [ OK ].
- L5 (`./prio_L5`): 'after priority edit (switched=0) ... prof 9c657cae ... cc 1', [ FAILED ]. Only after an unrelated SetOutputDevice (the same headphones again) does it switch: 'late switch=1, cc 1 -> 2'.
So L5 is not an equivalent mutant, and a test can kill it.

Survival (mine): /home/user/sonus-refute/scratch/wp10/verify-live/run_mut.py relinked 77 ctest entries against the L5 library: livelink_*, integration_*, core_output*, indep_core_output*, api_*output*, contract*. Every one that links core PASSED. Of the 77, 66 link core and ran; the other 11 (contract_*, plus some integration tests) do not link core. See /home/user/sonus-refute/scratch/wp10/verify-live/mut_L5.log, e.g. 'livelink_indep_v12_cells_test: PASS 5 test(s) run, 0 failed' and 'livelink_v12_output_test: PASS 19 test(s) run, 0 failed'. Only livelink_v12_output_test.cpp and indep_v12_cells_test.cpp edit OPRF cells through the link. core/test/*output_profile_bank_test.cpp write OPRF cells too, but not priority. The only priority writes in the tests are indep_v12_cells_test.cpp:73 (accept / read back / revert) and livelink_v12_output_test.cpp:876 (a missing row gives NOT_FOUND, returned before Refresh).

Breadth (mine): the same exclusion for stagePreset, transportMask, layoutMask, snapshot and latencyPolicy PASSED both binaries ('19 test(s) run, 0 failed' / '5 test(s) run, 0 failed' each). latencyPolicy survives because livelink_v12_output_test.cpp:860-864 writes it together with latencyOffsetMs and waits on both. The reviewer's harness (review-live/mut/mut.py) is sound: it compiles into scratch and does an `ar r` into a copy of the library. Its side claim on S6 also holds: PublishStatus sets struct_size at output_profile.cpp:59.

Spec: livelink-protocol.md §9.6 says a write to any listed column, priority included, re-selects in the next block. The brief's test list (WP-10 'Live cell') names only spatialMode, stageAmount and kindMask, so no hard requirement was missed. Severity: minor. This is a regression-protection gap for specified behaviour, not wrong behaviour. The rule is implemented by one column-independent line, and removing that line is already caught.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Change no code; only add a test. The smallest fix is one live test in livelink/test/livelink_v12_output_test.cpp. Use the pattern of /home/user/sonus-refute/scratch/wp10/verify-live/prio_test.cpp: two OPRF rows with identical masks, so equal specificity, and priority 0, where the earlier row wins. Raise the later row's priority with SetValue and wait on Barrier/Ack. Check:
- the profile becomes the later row;
- change_count goes up by exactly 1;
- exactly one type-10 EventLog entry appears with handleSlot equal to that row's id;
- RevertValue switches back.

Better: make it table-driven, one write per column. For each of priority, transportMask, layoutMask, snapshot (needs a registered snapshot to be observable), stagePreset and latencyPolicy, write that column alone and assert that the state changes in the next blocks. That kills all six per-column exclusion mutants, not only L5. The flags column is not read by the selection (output_profile_bank.cpp:64-90), so a flags write needs no re-selection check.

### 指摘 live-6: CONTRACTS.md D-235 says "u32 8 本" are writable; OPRF has 9 writable u32 columns

- 場所: `spec/interface/CONTRACTS.md:624`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** D-235 says "`OPRF` の書ける列は u32 8 本（`id` 以外。列挙は範囲まで）と f32 3 本". OPRF has 10 u32 columns: id, kindMask, transportMask, layoutMask, snapshot, spatialMode, latencyPolicy, stagePreset, priority, flags. Excluding id leaves 9. Both kU32Rules (live_link.cpp:157-165) and livelink-protocol.md §9.6 list 9.

**Evidence.** Count of the u32 rows in kU32Rules, core/src/live_link.cpp:157-165: 9 entries (kindMask, transportMask, layoutMask, snapshot, spatialMode, latencyPolicy, stagePreset, priority, flags). The §9.6 table lists 6 + 3 u32 columns.

**Reproduction.** none (by reading)

**Suggested fix.** Change "u32 8 本" to "u32 9 本".

**Verifier (corrected claim).** I confirmed the finding. CONTRACTS.md D-235 (spec/interface/CONTRACTS.md:624) says "`OPRF` の書ける列は u32 8 本（`id` 以外…）と f32 3 本". The OPRF schema has 10 U32 columns, so 9 remain once `id` is excluded. The code and the protocol document both allow writes to all 9. The sentence was added by this package (blame: c5d2e1b). Only the count in the contract row is wrong. The rest of that sentence is accurate: `id` returns UNSUPPORTED, enumerations are limited to their range, and f32 values are accepted when finite.

**Verifier (evidence).** The schema: contract/internal/include/snd/format/bank_format.hpp:451-463 declares 13 OPRF columns. The U32 ones are id(0), kindMask(1), transportMask(2), layoutMask(3), snapshot(4), spatialMode(5), latencyPolicy(6), stagePreset(8), priority(11) and flags(12). The F32 ones are latencyOffsetMs(7), stageAmount(9) and transitionMs(10). `grep -n "COL(OPRF" bank_format.hpp | grep -c U32` prints 10. bank-format.md §OPRF (spec/interface/bank-format.md:559-571) gives the same types.

The code: core/src/live_link.cpp:157-165 has 9 rules `{ch::OPRF, co::OPRF_*}`: kindMask, transportMask, layoutMask, snapshot, spatialMode(≤2), latencyPolicy(≤3), stagePreset(≤3), priority and flags. `grep -n "ch::OPRF, co::OPRF_" core/src/live_link.cpp` lists lines 157-165, and `id` is not among them. The brief (wp/WP-10-livelink-output.md:142-144) lists the same 9. livelink-protocol.md §9.6 (lines 441-447) also lists 9 u32 columns: one row of 6 plus spatialMode, latencyPolicy and stagePreset.

Behaviour (I ran this): `build/livelink/test/livelink_indep_v12_cells_test --filter WhichCellsAcceptWhichValues` printed "[ OK ] IndepV12Cells.WhichCellsAcceptWhichValues, 1 test(s) run, 0 failed". That test (livelink/test/indep_v12_cells_test.cpp:68-82) writes all 9 u32 columns and gets SND_OK for each, then reads each value back. It gets SND_ERR_UNSUPPORTED for `id`. So 9 u32 columns are writable at runtime, not 8.

Origin: `git blame -L624,624 spec/interface/CONTRACTS.md` gives c5d2e1b, which is this package. D-235 did not exist at 979a121.

Severity: minor. This is a wrong count in a contract register row. Code, tests, the brief and livelink-protocol.md §9.6 all agree with each other, so nothing behaves wrongly. But D-235 is the house register of decisions (CONTRACTS.md), and a reader could conclude that one u32 column is not live-editable.

**Verifier (severity).** minor

**Verifier (fixAdvice).** In spec/interface/CONTRACTS.md:624 (D-235), change "u32 8 本" to "u32 9 本". If the authors want it to be unambiguous, they could also name the columns: kindMask、transportMask、layoutMask、snapshot、spatialMode、latencyPolicy、stagePreset、priority、flags. No code or test change is needed.

### 指摘 live-7: §9.4 list of SND_ERR_CORRUPT placements leaves out "after the first Cell / Override", which the replayer refuses

- 場所: `spec/interface/livelink-protocol.md:411`
- 指摘した側の重さ: minor
- 反証の判定: confirmed（重さ minor）

**Claim.** §9.4 states the placement rule ("Begin の後、最初の Cell / Override / Arena の前"). But the CORRUPT list on line 411 names only "Begin の前、2 つ目、最初の Arena の後". replayer.cpp:213-215 also refuses an Output that follows a start Cell or Override. I agree with the tester's note.

**Evidence.** ReviewRec.OutputAfterACellIsRefused swaps the Output and the first start Cell of a real mid-run recording. The RecordReader accepts the result. Output: original ReplayCreate 0, Output-after-Cell ReplayCreate -12 (SND_ERR_CORRUPT).

**Reproduction.** /home/user/sonus-refute/scratch/wp10/review-live/h/review_rec_test --filter ReviewRec.OutputAfterACellIsRefused
Run it from /home/user/sonus-refute/wt/wp10/build/livelink/test.

**Suggested fix.** Make line 411 read: "Begin の前、2 つ目、最初の Cell / Override / Arena の後にあれば再生は SND_ERR_CORRUPT".

**Verifier (corrected claim).** The claim holds as stated. livelink-protocol.md:410 gives the placement rule: "Begin の後、最初の Cell / Override / Arena の前". The next sentence, line 411, lists the cases where replay returns CORRUPT, and that list names only "Begin の前、2 つ目、最初の Arena の後". The replayer (livelink/src/replayer.cpp:213-215) also refuses an Output that comes after a start Cell or a start Override. The RecordReader accepts such a stream (no RecordError), so only replay rejects it. The reviewer's proposed wording matches what the code does: Lod and BankMap records placed between Begin and Output are still accepted. CONTRACTS.md D-239 (line 628) has the same incomplete list ("項目の規則に外れる・2 つ目・Begin の前・最初の Arena の後"). The brief's own replayer rule (WP-10 brief :119) also names only those three cases. This is the same gap the tester recorded (reports/WP-10.md:402 item (b); STATUS.md:355). It is still open in 3905e79. The gap is in the documents only. The runtime's writer (runtime.cpp RecordStartState) always pushes Output right after Begin on the same thread, so a valid recording never hits the extra refusal.

**Verifier (evidence).** Code: replayer.cpp:213-215 reads `if (k == kRecordOutput) { if (!sawBegin || info_.haveOutput || info_.arenas != 0u || info_.startCells != 0u || info_.startOverrides != 0u) return SND_ERR_CORRUPT;`. startCells and startOverrides are counted only for Cell/Override records that come after Begin and before any Arena (replayer.cpp:219-232). Doc: livelink-protocol.md:410-411. Contract row: CONTRACTS.md:628 (D-239 詳細). Header comment record_format.hpp:41-42 says "after Begin and before any Cell / Override / Arena", which agrees with the code.

The reviewer's harness, run from build/livelink/test with `review_rec_test --filter ReviewRec.OutputAfterACellIsRefused`, printed "original ReplayCreate 0, Output-after-Cell ReplayCreate -12" and passed. Its printed "reader error 0" is a hard-coded literal, but the Items() helper calls SND_CHECK(rr.Error()==None) on the reordered bytes, so the reader acceptance is still checked.

My own harness is /home/user/sonus-refute/scratch/wp10/verify-live/h/verify_order_test.cpp. It is built with the same flags and libraries and reuses the livelink_v12_record_test.cpp helpers. I ran it from build/livelink/test with --filter VerifyOrder and got:
- OutputAfterOverride (RecordMidRun with an OutputDevice pretend): kinds `2 4 6 9 8 1` became `2 4 6 8 9 1`. Reader error 0. Original ReplayCreate 0, moved -12.
- OutputAfterCell (a mid-run recording with one OPRF cell set through SetValue): kinds `2 4 6 9 7 1` became `2 4 6 7 9 1`. Reader error 0. Original 0, moved -12.
- Control: a copy of a BankMap, or of a Lod, inserted between Begin and Output gives ReplayCreate 0. So the exact rule is "after the first Cell / Override / Arena", which is the reviewer's wording.
- Result: 3 tests run, 0 failed. SND_ERR_CORRUPT is -12 (types.h:52).

Test coverage: IndepV12Record.MisplacedDuplicatedOrTruncatedOutput (indep_v12_record_test.cpp:494-530) and LivelinkV12Record.OutputRecordRules (livelink_v12_record_test.cpp:553-594) cover only duplicate, before Begin, after the first Arena, and truncated. No test pins the `startCells`/`startOverrides` part of the condition. I did not run the mutation that removes it.

**Verifier (severity).** minor

**Verifier (fixAdvice).** Change the second sentence of livelink-protocol.md:411 to "Begin の前、2 つ目、最初の Cell / Override / Arena の後にあれば再生は SND_ERR_CORRUPT。" Make the same change to the list in CONTRACTS.md:628 (D-239 詳細), replacing "最初の Arena の後" with "最初の Cell / Override / Arena の後", so the contract row and the protocol document agree with replayer.cpp:214 and record_format.hpp:41-42. Optional, and cheap: add cases to an existing misplacement test (for example IndepV12Record.MisplacedDuplicatedOrTruncatedOutput) that move Output after the first start Cell and after a start Override and expect SND_ERR_CORRUPT with RecordError::None. No code change is needed.
