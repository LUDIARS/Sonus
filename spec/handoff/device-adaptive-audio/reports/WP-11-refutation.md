# WP-11: 反証の結果の原文

対象のコミット: bf53967（基準 3044ea4。11 の分は a29e669・c5e1099・82a6f67・991105a・213b8b8・49567ba・5b5edbf・bf53967）。観点ごとに 1 人が差分を読んで小さなプログラムで確かめ、指摘 1 件ごとに別のエージェントが反証を試みた結果（英語）。2026-12-04 14:34 UTC に始め、15:54 UTC ごろ終わった。3 つの観点とも返り、落ちたものと確かめられなかった指摘は 0。指摘 18 件。反証で全部退けられたものは無い（10 件は一部だけ認められ、3 件は重さ「なし」に下げられた）。

整理したものと統括の判断は `../STATUS.md` 5 節「11（オーサリングツール）の反証の結果」にある。再現に使った小さなプログラムは作業用の場所（`/home/user/sonus-refute/scratch/wp11/`）にあって、ブランチには入れていない。Tela の画面（`tool/ui`）はこの環境でビルドできないので、画面についての指摘は読んだだけのもの。

## 観点: editor（文書のモデル、編集の境界と undo、参照、実行時との選択の一致、警告、文書のビルド）

### 確かめて問題が無かったこと

Everything below was run unless marked otherwise.

(1) Resolve against a real core::System:
- 300 random sets (298 built) under 4 caps configurations, 2,102,688 devices. Profile, source, snapshot, spatial requested/effective, stage, amount, latency policy, flags and transition seconds all match. The only differences are the subnormal latency offsets in finding 2.
- Line-by-line comparison of Candidates/TransitionSeconds with core's reader: same field mapping, same seconds conversion; the only difference is the FTZ context.
- Core's reader cannot be called from tool/ (it takes the internal Impl&).
- Serial derivation is correct for a cold load (build order = load order). It breaks only after a reload (finding 1).

(2) Setters with DAZ/FTZ off, bank bytes compared against hand-written files (OPRF chunk and whole bank equal):
- Kinds: 17 accepted, 18 refused; {} refused; {17,0,17} (duplicate, unordered) accepted.
- Transports: 13 accepted, 14 refused; {} accepted. Layouts: 6 accepted, 7 refused.
- Spatial 2/3, latency 3/4, stage 3/4: last valid accepted, next refused.
- Offset: ±1000 accepted, next float refused; NaN and ±inf refused; -0 and ±subnormal accepted.
- Amount: 0 and 1 accepted; next float above 1 refused; -0 accepted; -subnormal refused; +subnormal accepted.
- Transition: 0, -0 and 10000 accepted; next float above 10000, -subnormal, -1, NaN and inf refused; nullopt clears.
- Priority 0 and all-ones accepted.
- Unknown GUIDs refused, and GUIDs of the wrong kind refused, without a step.
- Names come from buildtool/output_profile_names.hpp; no second name table in tool/src.

(3) Document model:
- Kind list, folder 'outputProfiles', member order.
- Save, then reopen: identical text and bank bytes, document not dirty.
- Null and unknown members kept.
- Add, remove and rename profile with undo/redo; OPRF id follows the new name; ProfileOfId works.
- Renaming a snapshot used by two profiles: both references follow.
- Forced delete of that snapshot gives 2 broken references and a build error; undo restores both.
- kRefRules {outputProfile, snapshot, snapshot}; doc_build kU32Live OPRF entries match core's kU32Rules.
- The 3044ea4 tool (worktree built under scratch with -j2, SND_BUILD_TOOL_CORE=ON, OPUS off, now removed) opened projects with 8 profiles: load issues 0, profiles kept as objects. It builds bytes equal to the head's for p40 (no profiles), p0 and p5 (Main/Ma/Mz/Zz .sndb compared with cmp).

(4) Diagnostics against a brute-force reimplementation over all devices: 400 sets, 0 disagreements (313 never-wins, 136 ties). The language-bank case is the exception (finding 5).

(5) Bank bytes:
- DocBuild against the sonus-build CLI: 41 projects, 105 banks, 0 differ, including the project with no profiles.
- The no-profile project's bank bytes at head equal those of the 3044ea4 tool.
- The package diff touches only tool/, praesidium.json and spec/; buildtool, core and livelink are unchanged.

(6) Mutation: 30 mutants, 21 killed, 3 equivalent survivors, 6 real survivors (finding 8).

The project's own tests run: tool_output_profile_editor_test (15 cases) passes, and the runtime_compare output-profile case passes.

### 確かめていないこと

Not run:
- The UI target (tool/ui) was not built or rendered. The UI findings come from reading the source plus Matrix runs with the same arguments.
- No ASan/TSan/clang/MinGW configurations and no Windows run.
- The NAME/alias row bytes and the 64-row OPRF limit were not exercised through the editor.
- Device preview, cached state, event log, replay config and bug-report config are outside this lens and were not reviewed.
- Live reload was checked with one structural edit (AddProfile) only, not with rename or delete.
- DAZ was toggled through MXCSR on x86-64 only.

Dropped: 1 finding. 2 of the 300 random sets failed to build with "alias 'Aa' is the name of banks/Aa.json" after RenameProfile. That comes from the generic document rename/alias rule from before WP-11, not from this package.

The scratch harnesses and logs are under /home/user/sonus-refute/scratch/wp11/review-editor/ (build.sh links against the already built wt/wp11/build). The base worktree was removed, and git status of wt/wp11 is clean.

Memory: no memory notes were used, and nothing new is worth saving.

### 指摘 editor-1: Resolve/Matrix/Diagnostics assume bank build order is registration order; after a live hot reload the editor shows a different winner than the engine

- 重さ（指摘した側）: major
- 場所: `tool/src/output_profile_editor.cpp`:367
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Candidates() gives each OPRF row `c.bankSerial = b + 1u` from its position in DocBuild::banks. Core gives each registration its own serial (bankSerialNext++, core/src/output_profile.cpp:424-425, bank_registry.cpp:575), and a live structural edit unloads and reloads the edited bank (livelink/src/server.cpp:727-770), so that bank registers last. From then on, every tie that the larger-serial rule settles between banks resolves differently in the tool than in the runtime. The header (output_profile_editor.hpp:17-19, 'banks in build order = registration order') and the UI panel ('What the runtime picks') do not mention this limit. Adding any object to one bank during a live session is enough to trigger it.

**Evidence.** Real live flow, scratch live_reload.cpp (PreviewEngine + LiveSync + Connection). Two banks, Main then Zed. Profiles InMain (Main) and InZed (Zed) both have deviceKinds [unknown] and equal specificity and priority. After load: engine profile = InZed, editor = InZed (match). Then ed.AddProfile("HdmiOnly") in Main triggers a structural hot reload, reloads 0 -> 1. Output: 'after the hot reload of Main  engine profile 8a884917 (InMain 8a884917, InZed ee8d28dd), editor Resolve on the live build ee8d28dd; matrix row 'unknown' InZed' and CHECK fails 'the editor's Resolve no longer matches the engine'. The unit form in editor_checks.cpp (ResolveAfterAReloadOfOneBank: core::System load Main,Zed, then UnloadBank(Main)+LoadBank(Main)) gives the same result: core InMain 8a884917, tool InZed ee8d28dd.

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-editor/build.sh /home/user/sonus-refute/scratch/wp11/review-editor/live_reload.cpp /home/user/sonus-refute/scratch/wp11/review-editor/live_reload && /home/user/sonus-refute/scratch/wp11/review-editor/live_reload (links against the already built wt/wp11/build libraries)

**Suggested fix.** Take the serial order from the target rather than from build order. For the preview engine or a live connection, track registration order across LiveSync reloads, for example by having LiveSync record the reload order or by reading the engine's registered bank list, and feed that order into Candidates. Where the order is not known, state the limit in the header and the panel title, and have Diagnostics flag cross-bank ties as order-dependent.

**Verifier (corrected claim).** OutputProfileEditor::Candidates numbers the banks by their place in the build (`c.bankSerial = b + 1u`, tool/src/output_profile_editor.cpp:367). Core instead numbers each registration (core/src/output_profile.cpp:424-425, bank_registry.cpp:575; Precedes at output_profile_select.cpp:91 lets the larger serial win). LiveSync escalates a structural change to a hot reload: an added, removed or renamed profile, event, snapshot and the like, a reference change, or a data change (tool/src/live_sync.cpp:626-655). The server serves that reload by unloading the bank and loading it again (livelink/src/server.cpp:756-765), so the reloaded bank X now has the largest serial. After that, a tie between X and a bank registered after X (same specificity and same priority) is settled differently by the tool than by the runtime. Resolve, Matrix (the UI's 'What the runtime picks', tool/ui/src/output_profiles_view.cpp:180) and Diagnostics then name the wrong winner. Diagnostics even claims the real winner 'never wins', because its tie check only swaps rows (output_profile_editor.cpp:446-449) and never flags ties between banks. The header (output_profile_editor.hpp:18) states 'build order = registration order' as a fact and gives no limit.

The finding overstates two points:
- Not every tie between banks flips. Ties between X and banks registered before it are unchanged, and so are ties between two other banks.
- Not every added object causes a reload. Bus, effect and send additions within the reserve go through StructEdit with no reload (live_sync.cpp:485-488, 556-560; read, not run).

The trigger needs all three of: a tie between banks, a reload of a bank that is not already the last one registered, and a reload sent by the tool.

**Verifier (evidence).** The code was read in the worktree at bf53967.
- Candidates sets bankSerial = b+1 (tool/src/output_profile_editor.cpp:367; blame 991105a, this package).
- In core, OutputProfileBankRegistered does `*registerSerial = im.prof.bankSerialNext++`, and the bank rows use rec->registerSerial (output_profile_bank.cpp:82).
- Precedes: specificity, then priority, then the larger bankSerial (output_profile_select.cpp:88-93).
- The reload is StopAndUnload followed by LoadBankAsync (server.cpp:756-765).

What I ran (my own harnesses in /home/user/sonus-refute/scratch/wp11/verify-editor/, built with build.sh against wt/wp11/build libs):
1. serial_check.cpp drives a real coretest::Harness core::System. Bank Main holds PA, bank Zed holds PZ, both set to deviceKinds [headphones] with equal priority. Output:
   - build order: Main Zed
   - Diagnostics: 'PA' never wins (every device it matches selects 'PZ')
   - loaded in build order: core PZ(Zed), editor Resolve PZ(Zed), Matrix[headphones] PZ(Zed)
   - after reload of Main: core PA(Main), editor Resolve PZ(Zed), Matrix[headphones] PZ(Zed), and the check FAILED
   - Control, reload Zed (already last): core PZ, editor PZ, OK.
   - Control, PZ priority 1 (no tie): core PZ, editor PZ after the reload of Main, OK.
2. live_check.cpp is the tool's real live flow: PreviewEngine, Connection and LiveSync with the PutRebuiltBank writer, and deviceKinds [unknown]. Output:
   - after load: reloads 0, engine PZ(Zed) stage 3, editor PZ(Zed) stage 3
   - (a) after a value edit of PA (SetValue): reloads 0, engine PZ, editor PZ (match)
   - (b) after ed.AddProfile("HdmiOnly", Main): reloads 1, engine PA(Main) stage 2, editor Resolve on sync.current() PZ(Zed) stage 3, and the check FAILED
   - Diagnostics on the live build still prints "'PA' never wins".
3. The reviewer's prebuilt /home/user/sonus-refute/scratch/wp11/review-editor/live_reload gives the same result: engine 8a884917 (InMain), editor ee8d28dd (InZed), after reloads 0 -> 1.

The two scope overstatements in the finding are based on reading the code only:
- StructOnly includes NAME and GUID when the change touches BUSS, EFFX or SEND, so a bus added within the reserve does not reload. Not run.
- Reloading X flips only ties with banks registered after X, which follows from Precedes; the 'reload Zed' control confirms that side.

Context for severity:
- The brief chose this model explicitly: WP-11 brief lines 92-94, 'bank order = build order, bankSerial ascending'.
- A shipped game's own load order is unknowable to the tool anyway.
- Game audio is unaffected.
- The device-preview panel shows the game's actual state line (output_profiles_view.cpp:279, OutputStateText), so the true winner can be seen there.
- What is wrong is the tool's stated certainty: a header comment that is false, the 'What the runtime picks' title, and a Diagnostics 'never wins' that is false and hides a tie that depends on load order.

Possible extra trigger, not run: PreviewEngine::LoadBuild loads dependencies first (tool/preview/src/preview_engine.cpp:122-151). If a bank depends on a bank later in the build order, the preview engine's registration order already differs from the build order before any reload.

**Verifier (fixAdvice).** The smallest correct fix keeps the brief's build-order model and removes the false certainty. Three parts:

1. Fix Diagnostics, the part that is actually wrong. In the tie loop of output_profile_editor.cpp:446-449, also treat a pair as a tie when specificity and priority are equal and the bankSerial differs (that is, swap bankSerial as well as row). Report it as "'X' wins over 'Y' by bank load order (the bank registered last wins; build order assumed), e.g. for ...", and stop listing the loser as "never wins".

2. Correct the header and the UI. In output_profile_editor.hpp:17-19 and :94, say that ties between banks are settled by registration order. Say the tool assumes build order, and that a hot reload, or a game that loads banks in another order, changes it. Label the matrix "What the runtime picks (bank load order = build order)", or add a note next to the line for any kind where the winner depends on that order.

3. Optional, if the tool should follow the live target exactly:
   - Add an overload Candidates(build, bankOrder) / Resolve(..., bankOrder) that takes the registration order as a list of bankIds.
   - Have LiveSync keep that order: start from the baseline order and move a bank to the end each time its ReloadBank finishes Done (live_sync.cpp:1092-1120). The preview engine can expose its own load order.
   - The UI then passes sync.order() when it is connected, and build order otherwise.

Add a test like the core-level check here: load Main and Zed, reload Main, then compare core::System with the editor.

### 指摘 editor-2: Second copy of core's OPRF row reader; it runs without FTZ, so Resolve's latency offset differs from the runtime state

- 重さ（指摘した側）: minor
- 場所: `tool/src/output_profile_editor.cpp`:353
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** Candidates() (:353-380, with `/ 1000.0f` at :373) and TransitionSeconds (:104-109) re-implement core's ForEachOutputProfileRow / TransitionSeconds (core/src/output_profile_bank.cpp:45-94). This is a second copy of a rule, which the decisions forbid. It also does not behave like core: core reads rows inside RenderBlock, where FTZ/DAZ are set (core/src/frame.cpp:42), so a subnormal quotient becomes 0, while the tool divides with FTZ off. The header comment claims the rows are 'read the way core reads them'. Core's reader takes the internal `const Impl&` and cannot be called from tool/, so the fix needs a core API change and has to go to the orchestrator.

**Evidence.** resolve_random.cpp ran 300 random sets (298 built; 2 failed on a pre-existing rename/alias collision) through a real core::System under 4 caps configurations, 2,102,688 devices in all. Every field matches except latency offset. It differs on 56,244 devices in 116 sets: core 0, tool ±9.9492190967062012e-44 / 1.0000002153053333e-39, from latencyOffsetMs ±1e-40 / 1e-36. Example: set 3 (cfg out 8, binaural 4, path 2), device 17/0/1/1ch, profile 'Fd', latencyOffsetMs 1e-36, devicePlusOffset. Transition was checked on 20,589 devices with 0 mismatches. editor_checks ResolveDependsOnTheCallersFtz with 1e-36: tool with DAZ off 0x000ae398, tool with DAZ on 0, core 0. rr300.log ends 'kind [offset ]: 56244 ... FAILED'.

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-editor/resolve_random (source resolve_random.cpp, log rr300.log)

**Suggested fix.** Add a pure, FTZ-independent function to core/include/snd/core/output_profile.hpp that turns one OPRF row view into a profile::Candidate, using the seconds conversion and offset division with subnormals handled explicitly. Have core's ForEachOutputProfileRow and the tool's Candidates both call it, and delete the tool's TransitionSeconds and inline division. This needs an orchestrator decision because it changes core.

**Verifier (corrected claim).** The behaviour mismatch is real. OutputProfileEditor::Candidates (tool/src/output_profile_editor.cpp:373) and the tool's TransitionSeconds (:104-109) do the ms/1000 division on the caller's thread with FTZ/DAZ off. Core does the same division (core/src/output_profile_bank.cpp:85 and :49), but only inside RenderBlock, after platform::SetFlushDenormals(true) (core/src/frame.cpp:42 -> ApplyCommands -> sys_apply.cpp:1313 UpdateOutputProfile -> SelectNow -> ForEachOutputProfileRow). The only other selection, at create (output_profile.cpp:290), runs before any bank is loaded, so it reads no rows. As a result, when an authored latencyOffsetMs makes the quotient subnormal (|ms| below about 1.1755e-35, for example 1e-36 or 1e-40), OutputProfileEditor::Resolve returns a nonzero subnormal fields.latencyOffsetSeconds while a real core::System publishes latency_offset_seconds = 0. This breaks the brief's property "tool Resolve vs runtime selection: always equal" (brief :162, :212) for that one field. The header comment "read the way core reads them" (tool/include/snd/tool/output_profile_editor.hpp:18-19, also :94) is wrong about the floating-point mode. Resolved.transitionSeconds differs the same way (1e-36 ms gives 0x000ae398 with FTZ off and 0 with FTZ on). That difference cannot be seen in the published state, because core clamps the transition to at least the short fade (core/src/output_profile.cpp:113-126).

Two parts of the claim do not hold.
(1) "A second copy which the decisions forbid": the brief §3 (WP-11 brief :92-94) tells the tool to build the profile::Candidate list from the build's OPRF rows itself and then call profile::Resolve. The decisions' "no second copy" list names three things: names <-> values, which profile wins (Resolve), and the live-cell table. Building the candidates, including the ms -> s conversion, is what the brief prescribes; it does not break a decision.
(2) "The fix needs a core API change and the orchestrator": false. A fix inside tool/ alone gives exactly core's values (see fixAdvice).

Nothing in the tool consumes the mismatching field. Only line 373 assigns it, and no code in tool/src, tool/preview or tool/ui reads Resolved.fields.latencyOffsetSeconds; Diagnostics, Matrix and the UI tab use source, profile and stage. The difference is below 1.2e-38 s, so neither a user nor any tool path can observe it.

**Verifier (evidence).** Reproduced with my own harness, /home/user/sonus-refute/scratch/wp11/verify-editor/oprf-ftz/offset_check.cpp (built with build_oprf.sh against the prebuilt /home/user/sonus-refute/wt/wp11/build libraries; the worktree was not touched). The harness sets up one profile P (deviceKinds [speakers], latency devicePlusOffset or offsetOnly), runs BuildDocument, loads the banks into coretest::Harness and calls SetOutputDevice(speakers/unknown/stereo/2). It steps until the bank profile shows and is no longer TRANSITIONING, then compares with ed.Resolve(b, d, renderChannels, path), called once with MXCSR FTZ|DAZ cleared and once with them set. Output:
- ms 12.5: tool off 3c4ccccd, tool on 3c4ccccd, core 0.0125000002
- ms 1e-36: tool off 000ae398 (1.00000022e-39), tool on 00000000, core state 0
- ms -1e-36: tool off 800ae398, tool on 80000000, core 0
- ms 1e-40: tool off 00000047 (9.9492191e-44), tool on 00000000, core 0
- ms -1e-40 (offsetOnly): tool off 80000047, tool on 80000000, core 0
- ms 1.2e-35: tool off 0082ab1e, tool on 0082ab1e, core 1.19999998e-38 (agree)

A second harness, trans_check.cpp, runs Candidates() with FTZ/DAZ off and on:
- transitionMs 1e-36: 000ae398 vs 00000000
- transitionMs 1e-40: 00000047 vs 00000000
- transitionMs 5: equal

I re-ran the reviewer's binary as RR_SETS=12 /home/user/sonus-refute/scratch/wp11/review-editor/resolve_random (log /home/user/sonus-refute/scratch/wp11/verify-editor/oprf-ftz/rr12.log). It printed 'sets 12 built 12 ... mismatches 2672 in 5 sets; kind [offset ]: 2672', with no profile, amount, spatial or flags mismatch. Set 3, device 17/0/1, shows core 0 and tool 1.0000002153053333e-39, which matches the reviewer's example. That harness compares transitions only when r.fields.transitionSeconds >= 0.02, so its "0 transition mismatches" says nothing about tiny values.

The implementer's RuntimeCompare.OutputProfileResolveMatchesTheCoreSelection (tool/test/runtime_compare_test.cpp:285-339) never compares latency_offset_seconds, which is why the mismatch went unnoticed.

Read but not run:
- The brief (WP-11 brief :92-94) prescribes that the tool builds the candidates, and the decisions (prompts/b-implementer-WP-11.md:28) list what "no second copy" covers.
- profile::Resolve is FTZ-independent by design (core/src/output_profile_select.cpp:21-35, 109).
- platform::ScopedFlushDenormals (platform/include/snd/platform/cpu.hpp:49-56) is public and reachable from tool/ (tool/src/document.cpp and session.cpp already include snd/platform headers).
- The editor's SetLatency range check, OffsetOk (output_profile_editor.cpp:96-98), accepts 1e-36, so an author can enter such a value through the editor.

**Verifier (fixAdvice).** The smallest correct fix is inside tool/ and needs no core change and no orchestrator decision:
1. In OutputProfileEditor::Candidates (tool/src/output_profile_editor.cpp:353), hold `const snd::platform::ScopedFlushDenormals ftz;` (from snd/platform/cpu.hpp) for the row loop, or for the whole of Resolve. This is the same call RenderBlock makes, so the two divisions then flush exactly as core's do on every CPU, including one without denormal control, where core does not flush either. profile::Resolve is FTZ-independent, so nothing else changes. Measured: with FTZ/DAZ on, the tool gives 0 / -0 for every subnormal case and is unchanged for normal values.
   An equivalent alternative: flush a subnormal quotient to a zero of the same sign on the bits.
2. Correct the header comment at output_profile_editor.hpp:18-19 and :94 so it states the FTZ/DAZ mode the rows are read in.
3. Extend RuntimeCompare.OutputProfileResolveMatchesTheCoreSelection to compare latency_offset_seconds against EffectiveOffset of the tool's result, with profiles whose latencyOffsetMs is 1e-36 and -1e-40.

The reviewer's core-side refactor is optional cleanup for the orchestrator, not required for correctness: a public row-to-Candidate converter that both core's ForEachOutputProfileRow and the tool call, which would remove the copied TransitionSeconds. Core's own reader is also FTZ-dependent, contrary to the intent stated in output_profile_select.cpp:21-24, but that belongs to core.

### 指摘 editor-3: Editor setters and Get depend on the caller's FTZ/DAZ state, contrary to the decision and the header claim

- 重さ（指摘した側）: minor
- 場所: `tool/src/output_profile_editor.cpp`:83
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** AsFloat (:77, a static_cast from double), NumberFor (:83-93, `static_cast<double>(f)`), the SetFloat no-op compare (:249-254) and Get (:342-346) all convert through the FPU. With DAZ on, as on a thread that has run audio code or a UI toolkit that sets MXCSR, a subnormal argument is written as ±0. Setting 0 over a stored subnormal is treated as 'same value' and dropped, so the setter returns true and files no step, and the bank keeps the subnormal. Get also shows 0. The range checks use OutsideRangeNoDaz, but the stored value does not. The header (:14-15) promises results 'whatever the thread's FTZ / DAZ state'.

**Evidence.** editor_checks.cpp, with DAZ/FTZ set through MXCSR, compared bank bytes against hand-written files. SetLatency offset -subnormal and 1e-40f, SetStage amount +subnormal, and SetTransitionMs +subnormal are each written as 0 or -0 (the hand-written file has the subnormal). With latencyOffsetMs / stageAmount / transitionMs stored as 1e-40 and DAZ on, setting 0 returns true with UndoCount +0 and the OPRF field stays 0x000116c2. With DAZ off, all of these cases match the hand-written bytes.

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-editor/editor_checks (source editor_checks.cpp; DAZ cases are in the *Daz* tests)

**Suggested fix.** Convert by bits rather than by FPU arithmetic. Format the float's exact decimal from std::bit_cast, or reuse the build tool's ToFloat/ReadNumber path, which reads text. Compare 'same value' on the float's bit pattern (treating -0 and +0 as the build does), and have Get return the build's parse of the member text.

**Verifier (corrected claim).** The defect is real and I reproduced it, but the claim needs three corrections.

1. The two failures have different triggers.
   - **Writing depends on DAZ, not FTZ.** NumberFor (tool/src/output_profile_editor.cpp:83-93) uses `static_cast<double>(f)` and `f == 0.0f`. With DAZ set, a subnormal argument becomes ±0, so SetLatency / SetStage / SetTransitionMs write 0 or -0 and the bank holds 0 instead of the argument's bits.
     - SetLatency with a positive subnormal on a profile that has no latencyOffsetMs is worse. NumberFor(value) == NumberFor(def), so SetDefaulted does nothing: the setter returns true, files no step and writes nothing.
     - FTZ alone does not cause this.
   - **The dropped set and Get depend on FTZ, not DAZ.** AsFloat (:77, a double-to-float cast) is used by the no-op compare in SetFloat (:251-252) and SetTransitionMs (:295), and by Get (:342-346). With FTZ set, a stored value like 1e-40 reads as 0. Setting 0 then returns true, writes nothing, and the bank keeps 0x000116C2, while Get shows 0. DAZ alone does not cause this, because 1e-40 is a normal double.
     - For SetStage the stage name may still file a step in the same group, but the amount is not written.
2. **The header claim holds.** The header (:14-15) only promises that a value the editor accepts is one the build accepts, whatever FTZ/DAZ is set. The range checks go through OutsideRangeNoDaz, so that is true.
3. **What the code does break** is its own comments (:75-76 'as the build tool's ToFloat', :82 'a subnormal is written as its exact value', :247-248 'nothing when the float the build would read is the same bits'). It also breaks the task's cross-cutting rule (STATUS.md section 5, :419 and :443): results and bank bytes of new code must not depend on the calling thread's FTZ/DAZ, and the build tool's ToFloat was written for exactly this. The editor's own tests never write a subnormal or compare bytes with DAZ/FTZ on. The subnormal write at output_profile_editor_test.cpp:322-323 runs only with them off.

**Verifier (evidence).** I wrote my own harness rather than relying on the reviewer's: /home/user/sonus-refute/scratch/wp11/verify-editor/verify.cpp, built with /home/user/sonus-refute/scratch/wp11/verify-editor/build.sh (same flags and libraries as the reviewer's link line). It tests the four MXCSR states separately: off, DAZ only (0x40), FTZ only (0x8000) and both. The doc build always runs with MXCSR clear.

**Test A: a subnormal argument on a fresh profile** (latency devicePlusOffset)
- SetLatency with arg 0x00000001:
  - off: ret 1, steps +1, text 1.401298464324817e-45, OPRF 00000001
  - DAZ only: ret 1, **steps +0, member absent, OPRF 00000000**
  - FTZ only: same as off (00000001)
- SetLatency with arg 0x80000001: DAZ only gives text "-0", OPRF 80000000; FTZ only gives 80000001.
- SetLatency with arg 0x000116C2: DAZ only gives steps +0, absent, 00000000.
- SetStage amount and SetTransitionMs with +0x00000001 or 0x000116C2: DAZ only gives text "0", OPRF 00000000; off and FTZ only keep the argument's bits.

**Test B: hand-written `<member>: 1e-40`** (build reads 000116c2), then Get and set 0
- latencyOffsetMs:
  - off or DAZ only: Get shows 000116c2; set 0 gives steps +1 and bank 00000000.
  - FTZ only or both: **Get shows 00000000; set 0 gives ret 1, steps +0, dirty 0->0, text still 1e-40, bank 000116c2.**
- transitionMs: same as latencyOffsetMs.
- stageAmount with FTZ: a step is filed (the stage name changes inherit -> off), but the text stays 1e-40 and the bank stays 000116c2.

**Reviewer's harness:** I re-ran /home/user/sonus-refute/scratch/wp11/review-editor/editor_checks `--filter StoredSubnormal` and `--filter SetterBounds`. It reproduces their output (e.g. 'latencyOffsetMs: 1e-40 in the file, set 0 with DAZ/FTZ on -> 1, steps +0, bank value bits 000116c2'). It sets DAZ and FTZ together, which is why it puts both failures down to 'DAZ'.

**Reference code:**
- buildtool/src/output_profile_emit.cpp:101-120: ToFloat rounds subnormals from the double's bits so the bytes do not depend on FTZ/DAZ. It sits in buildtool/src and no header exports it.
- No code under tool/ (excluding tests) sets MXCSR. core/src/frame.cpp:42 saves and restores it. The trigger is therefore a caller thread whose FTZ/DAZ was set elsewhere, such as a UI toolkit or host.
- The editor files are entirely new in this package (`git diff 3044ea4 bf53967 --stat`: +520 / +131).

**Severity: minor** (agrees with the reviewer). It only affects values below FLT_MIN (about 1.2e-38 ms or amount), which have no audible effect, and it needs a UI thread with FTZ/DAZ set. It still breaks an explicit task rule that the same kind of finding in WP-09 and WP-10 was fixed under ('軽い', '直す'), and it makes a setter report success without storing the value.

**Verifier (fixAdvice).** Make every float conversion in output_profile_editor.cpp bit-based, and do not touch MXCSR: STATUS.md section 5 :443 rejects MXCSR rewriting.

1. **In NumberFor**, decide zero and subnormal on the bits: `(b & 0x7FFFFFFF) == 0`, and exponent field == 0. Build the exact double of a subnormal from its bits: sign times `static_cast<double>(mantissa) * 0x1p-149`. Here the int-to-double conversion and the multiply by a normal constant have normal inputs and a normal result, so DAZ/FTZ cannot affect them. Normal floats keep the current path; DAZ does not affect a normal input.
2. **For AsFloat** (reading the stored number for the no-op compare in SetFloat :251 and SetTransitionMs :295, and for Get :342-346), use exactly the build tool's ToFloat (buildtool/src/output_profile_emit.cpp:105). That keeps 'same bits as the build reads' true and avoids a second copy of the rounding rule. ToFloat is not exported and buildtool/ is not WP-11's directory, so ask the orchestrator to have the buildtool owner export it, e.g. next to output_profile_names.hpp. If that is refused, a bit-for-bit copy with a test that pins it against the build's output is the fallback.
3. **Add tests** to output_profile_editor_test.cpp that fail today:
   - Write ±0x00000001 and 0x000116C2 through SetLatency, SetStage and SetTransitionMs with DAZ only, and compare the OPRF bits with the argument.
   - Starting from a hand-written 1e-40, run 'set 0' with FTZ only: expect one step and OPRF 0. Get should return 0x000116C2.

### 指摘 editor-4: Device preview hard-codes the caps (2 channels, VOICE binaural), so the matrix is wrong for games without binaural voices; further second copies of counts and bounds in the UI and editor

- 重さ（指摘した側）: minor
- 場所: `tool/ui/src/output_profiles_view.cpp`:189
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The panel always calls `ed.Matrix(*build, ..., 2, SND_BINAURAL_PATH_VOICE)` and labels it 'stereo render'. Core derives the binaural path from the game config (NONE when max_binaural_voices is 0, VIRTUALISER for 4/6/8 output channels). For such games the preview shows binaural where the runtime uses pan with the BINAURAL_FALLBACK flag. The same file keeps second copies of tables that live elsewhere: `kKinds = 18, kTransports = 14, kLayouts = 7` (:30), NamesOf counts 3/4/4 (:106 and nearby), NumberSpec bounds -1000/1000, 0/1, 0/10000 and 4294967295 (:118-119, :151), and a 250.0f transition default (:145). The editor has literal bounds `0.0f, 1.0f` and a transition lower bound of 0.0f (:99-100) instead of bank_check constants.

**Evidence.** resolve_uicaps.cpp ran 10 random sets with max_binaural_voices 0 through core::System and compared against Matrix(...,2,VOICE). spatialEffective and flags differ on 8,877 of 70,560 devices (runtime pan + BINAURAL_FALLBACK, preview binaural). The second copies were found by grep of the diff at the lines quoted.

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-editor/resolve_uicaps (source resolve_uicaps.cpp)

**Suggested fix.** Take the render channels and binaural path from the preview engine (its GetBinauralInfo / config) or from the game's project settings, and show which caps were used. Derive the counts from the names tables (a Count() over snd/buildtool/output_profile_names.hpp) and the bounds and default from bank_check / core constants.

**Verifier (corrected claim).** Narrower claim that holds: the matrix in tool/ui/src/output_profiles_view.cpp:188-189 always uses the caps `2, SND_BINAURAL_PATH_VOICE`, and the title (:179-181) names only "stereo render". These caps are the defaults (snd_config_init: output_channels 2, max_binaural_voices 16), and they are also what the preview engine really has. They are wrong only for a game whose binaural path is NONE: max_binaural_voices = 0, or a render that is not 2/4/6/8 channels. For such a game the matrix's spatial column (:197, spatialEffective) shows "binaural" where the runtime picks pan and sets BINAURAL_FALLBACK.

Parts that do not hold:
(a) The reviewer says VIRTUALISER games (4/6/8 render channels) are also shown wrongly. They are not: their spatialEffective is the same. Only the SURROUND_ACTIVE/FALLBACK flags differ, and the matrix does not show flags.
(b) The winning profile, which is what the brief asks the matrix to highlight, does not depend on the caps. It never differed in any config.
(c) The editor "literal bounds instead of bank_check constants" (output_profile_editor.cpp:99-100) is wrong. bank_check has no constant for stageAmount: it writes the same literal `0.0f, 1.0f` itself (bank_check.hpp:943). Its transitionMs lower bound is `lowest()`, because a negative value means "not authored" in the binary. The editor's 0.0f is the authored range of project-format.md:103 (0 to 10000), which the brief requires (transition -1 refused). The editor does use chk::kMaxLatencyOffsetMs and chk::kMaxTransitionMs.
(d) The UI's second copies are real but currently all correct. kKinds/kTransports/kLayouts = 18/14/7, and the NamesOf counts 3/4/4 equal the names tables (static_asserts at output_profile_names.hpp:101-106). The 250.0f equals the config default (config.h:171). They are maintenance nits, not defects.

**Verifier (evidence).** Code:
- output_profiles_view.cpp:188-189 calls `ed.Matrix(*build, bv.previewTransport, bv.previewLayout, bv.previewChannels, 2, SND_BINAURAL_PATH_VOICE)`.
- :197 shows only spatialEffective and the stage; flags are not shown.
- core/src/binaural_host.cpp:209-220: the path is NONE when capacity is 0 or outChannels is not 2/4/6/8, VOICE for 2, VIRTUALISER for 4/6/8.
- core/src/output_profile_select.cpp:170-178: spatialEffective is BINAURAL whenever the path is not NONE (VOICE or VIRTUALISER alike), otherwise PAN + BINAURAL_FALLBACK.
- :139-143: renderChannels only sets the SURROUND flags.

Ran: I rebuilt the reviewer's harness from source in my scratch directory (/home/user/sonus-refute/scratch/wp11/verify-editor/resolve_uicaps, same build.sh). Results with RR_SETS=10, 70560 devices each:
- RR_CFG=1 (2 channels, binaural voices 0) with the UI caps: "kind [spatialEff flags ]: 8877" (core `spat 2/1 ... flags 8`, tool `spat 2/2 ... flags 0`). With the real caps (GetBinauralInfo) that kind is 0. This reproduces the reviewer's 8,877.
- RR_CFG=2 (6 ch, VIRTUALISER) and RR_CFG=3 (8 ch) with the UI caps: only "flags" and "offset flags" (29124 / 1116), no spatialEff mismatch.
- RR_CFG=0 (2 ch, 16 voices): the UI caps give the same result as the real caps.
- In all eight runs there is no "profile" mismatch, so the winner does not depend on the caps.
- A separate "offset" mismatch class (2336) appears in every run, including with the real caps. It is not part of this finding and I did not investigate it.

Ran: /home/user/sonus-refute/scratch/wp11/verify-editor/pe_caps (PreviewEngine::Create with default PreviewConfig, then core_system()->GetBinauralInfo()) printed "output_channels cfg 2 max_binaural_voices 16 -> renderChannels 2 path 1 capacity 16 (VOICE=1)". So for the preview-engine target the hard-coded caps are correct.

Not run: the Tela view itself (cannot be built here). Everything about it comes from reading the code.

**Verifier (fixAdvice).** The display defect is narrow. The view is unbuilt, the defaults are correct, the preview engine is correct, and the real game state line (QueryOutput) shows the truth.

Smallest correct fix: in output_profiles_view.cpp, say which caps the matrix assumes, for example "stereo render, binaural voices available (default config)". Optionally add a "binaural voices: on/off" toggle and a render-channels choice (2/4/6/8) to BusesView, to be passed to Matrix. Mapping them to a path should use a core helper, not a copy of the binaural_host rule. When the target is the preview engine, its GetBinauralInfo could be passed instead.

Nits only, with no behaviour change:
- Replace kKinds/kTransports/kLayouts and the NamesOf 3/4/4 with Count(names::k...) from output_profile_names.hpp (as the editor's Matrix already does) or with SND_*_VIRTUAL/OTHER/... + 1u.
- Take the 250 ms default from snd_config_init.
- Use chk::kMaxLatencyOffsetMs / chk::kMaxTransitionMs in the NumberSpecs.

Leave the editor's AmountOk/TransitionOk as they are: they are correct and match bank_check and project-format.md.

### 指摘 editor-5: Profiles in language banks are counted once per language variant: Diagnostics reports a profile as never winning against itself

- 重さ（指摘した側）: minor
- 場所: `tool/src/output_profile_editor.cpp`:416
- 反証の側の判定: confirmed、重さ minor

**Claim.** Candidates() iterates over every DocBuild bank image, and a language bank is built once per language, each with the same OPRF rows. Every profile in a language bank therefore appears twice or more with different bankSerial values, while the runtime loads one variant. Diagnostics (:416-476) then reports the first copy as shadowed by the second.

**Evidence.** docmodel.cpp: bank 'Voice' with languages en/ja holds profile 'VoicePhones'. The build has 2 bank images, each with 1 OPRF row. Diagnostics returns "'VoicePhones' never wins (every device it matches selects 'VoicePhones')" (message built at :468). Resolve returns the right profile name, but from the last variant's serial.

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-editor/docmodel (source docmodel.cpp, language-bank case)

**Suggested fix.** In Candidates, take one image per logical bank (the default language, or the language the preview engine has loaded), with one serial per bank. Add a test with a language bank to output_profile_editor_test.cpp.

**Verifier (corrected claim).** The claim holds. The defect sits in OutputProfileEditor::Candidates (tool/src/output_profile_editor.cpp:353-379), not at :416. The loop at :355 turns every DocBuild bank image into candidates with bankSerial = b+1. A language bank is built once per project language (buildtool/src/build.cpp:268, `for (lang : languages_) BuildBank(*b, lang)`). EmitOutputProfiles (buildtool/src/output_profile_emit.cpp:254-275) does not depend on the language, so every variant has the same OPRF rows and the same bankId. Each profile in a language bank therefore becomes N candidates (N = number of languages), each with its own serial. A game loads only one variant, and the preview engine loads none (preview_engine.cpp:127-131 skips language banks). Diagnostics (:416-476) then:
- reports N-1 false "'X' never wins (every device it matches selects 'X')" lines for each such profile;
- in a tie, also says the winner never wins against itself and repeats the loser's line.

Resolve and Matrix still return the right profile id and fields, because the copies are identical and sit next to each other in build order. Resolved does not expose the serial, so that part has no visible effect. One correction to the evidence: the cited reproduction does not exist. The reviewer's docmodel.cpp and binary contain no language-bank case (`./docmodel --list` lists only SaveReopenIdentical, OddMembers, ReferencesUndoSequence and DiagnosticsBruteForce). I reproduced the claim with my own harness instead.

**Verifier (evidence).** Harness: /home/user/sonus-refute/scratch/wp11/verify-editor/langbank.cpp. It compiles against the prebuilt /home/user/sonus-refute/wt/wp11/build libraries, using the same flags and link line as tool_output_profile_editor_test. The fixture is doc_fixture.hpp BaseFiles, with project "languages" and bank "Voice" set to "language": true. Command: `/home/user/sonus-refute/scratch/wp11/verify-editor/langbank`. Output (build warnings from the fixture left out):

- **Language bank Voice (en, ja), one profile VoicePhones (headphones):** 3 images (Main.sndb 0 rows, Voice.en.sndb 1 row, Voice.ja.sndb 1 row, same bankId 27d1a499). Candidates: id 6d3d1ba0 serial 2 row 0, and id 6d3d1ba0 serial 3 row 0. Diagnostics: "'VoicePhones' never wins (every device it matches selects 'VoicePhones')". Resolve(headphones): source 2, profile 6d3d1ba0 (correct).
- **Same with en/ja/de:** 3 candidates, and that line appears twice.
- **Control, same profile in a normal bank:** 1 candidate, Diagnostics 0 lines.
- **Control, language bank present but the profile in Main:** 1 candidate, 0 lines.
- **Two tied profiles VA and VB in the language bank:** 4 candidates. Diagnostics:
  - 'VA' never wins (every device it matches selects 'VA')
  - 'VB' never wins (... 'VA'), twice
  - 'VA' wins over 'VB' by name order
- **Same two profiles in a normal bank:** only the correct 2 lines (VB never wins; VA wins over VB by name order).
- **MainPhones in Main vs VoicePhones in the language bank:** 'MainPhones' never wins (correct), plus the false 'VoicePhones' never wins (every device it matches selects 'VoicePhones').

Code path:
- output_profile_editor.cpp:355 loops over every build.banks entry, and :367 sets `c.bankSerial = b + 1u`.
- Diagnostics :417 calls Candidates; :460-468 then emits "never wins" for any candidate that never wins, including an older copy of the winning profile.
- The core runtime gets its candidates from registered banks only (core/src/output_profile_bank.cpp:54-90). Language variants are swapped by SetLanguage (core/src/recorder.cpp:393-423), so in steady state one variant is registered.
- The list reaches the user through the Tela tab (tool/ui/src/output_profiles_view.cpp:203, `ed.Diagnostics(*build)`).
- Neither tool/test/output_profile_editor_test.cpp nor runtime_compare_test.cpp contains a language bank (grep for "language" finds nothing).
- Profiles in language banks are not forbidden anywhere: project-format.md outputProfile section and :331, bank-format.md OPRF. The build accepts them (build ok 1).

Severity: minor, as the reviewer said. It is a false advisory warning in the UI's diagnostics list. Resolve and Matrix stay correct, and nothing changes in the bank or the runtime.

Not run: the preview-engine target. Because the preview engine loads no language banks, the editor's Resolve/Matrix there also count language-bank profiles that the preview runtime does not have. That is a separate, related gap (derived from preview_engine.cpp:127-131) and is not part of this finding.

**Verifier (fixAdvice).** Smallest correct fix: in OutputProfileEditor::Candidates (tool/src/output_profile_editor.cpp:353-379), take only the first image of each bankId and skip the later images with the same bankId.
- Language variants share the bankId and have identical OPRF rows (output_profile_emit.cpp:254-275 is language-independent), so the choice of variant does not matter.
- Variants are adjacent in build order, so the order relative to other banks, and so the winner, is unchanged. Keep bankSerial monotonic, either b+1 or a running count of the banks actually taken.
- Update the header comment at output_profile_editor.hpp:94-96, which says "the candidates of `build` as core offers them", to say "one image per bank (a language bank's variants carry the same rows; the runtime registers one)".

Add a test to tool/test/output_profile_editor_test.cpp with project languages ["en","ja"], bank "language": true and one headphones profile in it. It should assert that Candidates has 1 row, Diagnostics is empty, and Resolve(headphones) is that profile. Add a second case with two tied profiles in the language bank, expecting exactly the 2 lines a normal bank gives.

Optional, separate: make the UI text say that the preview engine does not load language banks (preview_engine.cpp:127-131), so its runtime will not pick language-bank profiles.

### 指摘 editor-6: No-op detection reads members differently from the build: some broken members cannot be repaired, and some no-ops dirty the document (D-177)

- 重さ（指摘した側）: minor
- 場所: `tool/src/output_profile_editor.cpp`:304
- 反証の側の判定: confirmed、重さ minor

**Claim.** SetPriority compares the member's double value (:304), so priority -0, 1e3 or 5.0, which the build refuses because it requires integer text, count as equal to 0/1000/5. The setter returns true, files no step and leaves the build broken. latencyOffsetMs 1e400 ('must be a finite number' in the build) reads as 0 via SetFloat (:249-254), so SetLatency(...,0) is also a silent no-op. In the other direction, SetTransitionMs(nullopt) (:292) and SetSnapshot("") (:311) on a member that is JSON null call doc_.Erase. That files an undo step and dirties the document although null already means absent (the decision) and the bank bytes do not change.

**Evidence.** editor_checks.cpp. priority '-0' / '1e3' / '5.0': the build error is '"priority" must be an integer in [0, 4294967295]'. SetPriority(0/1000/5) returns true with UndoCount +0 and the build is still ERROR. latencyOffsetMs 1e400: SetLatency(DEVICE,0) returns true, +0 steps, build still ERROR. 'transitionMs': null with SetTransitionMs(nullopt), and 'snapshot': null with SetSnapshot(""): UndoCount +1, dirty, bank bytes identical.

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-editor/editor_checks (OddMembers* and NullMember* tests)

**Suggested fix.** Decide 'same value' with the build tool's reading (ReadOutputProfile / ReadNumber / AsU64 on the member). A member the build refuses is never 'same', so the setter rewrites it in canonical form. Treat a null member as absent in the nullopt/empty branches, using the Present() helper at :40-44, so these are no-ops without a step.

**Verifier (corrected claim).** The finding holds, with one detail and one part of the fix corrected.

Behaviour:
- SetPriority (tool/src/output_profile_editor.cpp:302-304) reads the member with NumberAt as a double. Priority literals the build refuses because they are not integer literals (`-0`, `1e3`, `5.0`, `1e400`) therefore count as equal to 0, 1000, 5 and 0. The setter returns true, files no step, and the build stays broken.
- SetFloat (:249-254) and SetTransitionMs (:295) read a non-finite literal (`±1e400`) as 0.0, because NumberAt falls back to its default when AsDouble fails. Setting 0 on latencyOffsetMs, stageAmount or transitionMs is then a silent no-op and the build stays broken.
- The other direction: SetTransitionMs(nullopt) (:292) and SetSnapshot("") (:311) on a member that is JSON `null` call Erase. That files an undo step and dirties the document, although the bank bytes stay the same. This goes against D-177 (a no-op set changes neither the JSON, the history nor the dirty flag), against the decision that null reads as absent, and against the implementer's own rule at tool/test/output_profile_editor_test.cpp:337. The other setters (spatial, priority, stageAmount, transports) already treat null as a no-op.

Detail to correct: the evidence names SetLatency(DEVICE,0), but the reviewer's harness calls policy 0 (inherit).
- With inherit: +0 steps, build still broken.
- With device: +1 step (only the policy name is written), the 1e400 offset stays, build still broken.

Correction to the suggested fix: reading the member the way the build does is enough for `-0` and `1e400`, but not for `1e3` / `5.0`. The document layer's own same-meaning rule (D-177b) compares numbers by value and keeps the text as written. It is applied in ProjectDocument::SetDefaulted (tool/src/document.cpp:1233), in Modify (:1177) and through JsonSameMeaning (:401). So doc.Set and doc.SetDefaulted both leave `1e3` unchanged.

**Verifier (evidence).** Reproduction: my own harness /home/user/sonus-refute/scratch/wp11/verify-editor/odd.cpp, linked against the prebuilt /home/user/sonus-refute/wt/wp11/build libraries. libsonus_tool.a was built at 14:27, after the 14:17 sources, and HEAD is bf53967. Run with `./odd`:

| Member in the file | Call | Return | Steps | Dirty | Text | Build after |
|---|---|---|---|---|---|---|
| `"priority": -0` | SetPriority(0) | 1 | +0 | 0 | same | still '"priority" must be an integer in [0, 4294967295]' |
| `"priority": 1e3` | SetPriority(1000) | 1 | +0 | 0 | same | same error |
| `"priority": 5.0` | SetPriority(5) | 1 | +0 | 0 | same | same error |
| `"priority": 1e400` | SetPriority(0) | 1 | +0 | 0 | same | same error |
| `"priority": 5.0` | SetPriority(6) (control) | 1 | +1 | 1 | changed | ok |
| `"latencyOffsetMs": 1e400` | SetLatency(inherit,0) | 1 | +0 | 0 | same | still '"latencyOffsetMs" must be a finite number' |
| `"latencyOffsetMs": 1e400` | SetLatency(device,0) | 1 | +1 | 1 | changed | still the same error |
| `"latencyOffsetMs": -1e400` | SetLatency(inherit,0) | 1 | +0 | 0 | same | error |
| `"stageAmount": 1e400` | SetStage(inherit,0) | 1 | +0 | 0 | same | error |
| `"transitionMs": 1e400` | SetTransitionMs(0) | 1 | +0 | 0 | same | error |
| `"transitionMs": null` | SetTransitionMs(nullopt) | 1 | +1 | 0→1 | changed | ok, bank bytes same |
| `"snapshot": null` | SetSnapshot("") | 1 | +1 | 0→1 | changed | ok, bank bytes same |

Controls, all `+0`, not dirty:
- `"spatial": null` with SetSpatial(inherit)
- `"priority": null` with SetPriority(0)
- `"stageAmount": null` with SetStage(inherit,1)
- an absent member with SetTransitionMs(nullopt) or SetSnapshot("")

The reviewer's binaries give the same results:
- `docmodel --filter OddMembers`: -0, 1e3 and 5.0 give 'repair -> 1 steps +0, build after ERROR'; 1e400 gives the same.
- `editor_checks --filter NullMember`: fails for SetTransitionMs(nullopt) and SetSnapshot("") with '+1, dirty 1, bank bytes same 1'.

Why, from the code:
- The build reads priority with AsU64 (buildtool/src/json.cpp:390-401), which accepts digits only, so it refuses '-', '.' and 'e' (buildtool/src/output_profile_emit.cpp:163-170).
- It reads floats with AsDouble (json.cpp:378-388), which refuses non-finite values (output_profile_emit.cpp:126-130).
- The editor reads both through NumberAt (tool/src/document.cpp:504-508), which falls back to the default 0.0 when AsDouble fails and accepts -0, 1e3 and 5.0 by value.

Test of the fix path, in the same harness (VerifyEditor.DocLayerRewrite):

| Member | doc.SetDefaulted / doc.Set | Erase then Set in BeginGroup/EndGroup |
|---|---|---|
| `"priority": 1e3` | true, +0, text stays '1e3', build error | +1, text '1000', build ok |
| `"priority": 5.0` | true, +0, text stays '5.0', build error | +1, text '5', build ok |
| `"priority": -0` | +1, text '0', build ok | — |
| `"latencyOffsetMs": 1e400` | +1, text '0', build ok | — |

Severity: minor.
- A broken member only comes from a hand-edited file, and the doc build reports it loudly.
- No wrong bank bytes are ever written.
- Workarounds exist: set another value and then set it back, or edit the text.
- The null case costs a spurious undo step and a dirty flag, with identical bytes.

**Verifier (fixAdvice).** Smallest correct fix, all in tool/src/output_profile_editor.cpp:

1. Float members (SetFloat :251 and SetTransitionMs :295): read the current value with the build's own reading.
   - Use `double d; v->IsNumber() && v->AsDouble(&d) ? AsFloat(d) : NaN` in place of `NumberAt(..., 0.0)`.
   - A member that is present but non-finite or unparseable then never counts as "same".
   - The existing SetDefaulted / Set call already rewrites it (verified: `1e400` → `0`, build ok).

2. SetPriority (:302-305): treat the current value as known only when the build would accept it, i.e. `v->AsU64(&u) && u <= 0xFFFFFFFF`, and compare `u` with the requested priority.
   - If the member is present (not null) but refused, do not pass it to SetDefaulted alone. The document's D-177b by-value equality (document.cpp:1233 and :1177) keeps `1e3` and `5.0` as they are.
   - Instead, rewrite it as Erase + Set inside BeginGroup/EndGroup, which makes one step (verified: `1000` / `5`, build ok).
   - `-0` is already rewritten by SetDefaulted.

3. SetTransitionMs(nullopt) (:292) and SetSnapshot("") (:311): test `Present(p->doc, member) == nullptr` instead of `p->doc.Find(member) == nullptr`.
   - A null member then returns true with no step and no dirty flag, as SetEnum, SetFloat and SetPriority already do.

4. Add tests to tool/test/output_profile_editor_test.cpp:
   - Same-value repair of refused literals: priority `-0`, `1e3`, `5.0`, `1e400`, and `±1e400` in each float member. Expect one step and a doc build that passes afterwards.
   - `"transitionMs": null` with SetTransitionMs(nullopt), and `"snapshot": null` with SetSnapshot(""). Expect `unchanged()`.

### 指摘 editor-7: SetSnapshot accepts a snapshot from a bank the profile's bank does not depend on, which the build then rejects

- 重さ（指摘した側）: minor
- 場所: `tool/src/output_profile_editor.cpp`:315
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** SetSnapshot refuses only a snapshot that is in no bank (:315). It accepts a snapshot whose bank is not reachable through the profile bank's dependencies, and the next build fails. A refusal exists for one build error but not for this sibling case, so the editor writes something the build does not accept.

**Evidence.** editor_checks.cpp: profile in bank Main, snapshot 'Loud' in bank Other, and Main does not depend on Other. SetSnapshot returns true, and the build error is "snapshot 'Loud' belongs to bank 'Other' but bank 'Main' does not depend on it".

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-editor/editor_checks (SetSnapshotOutsideTheDependencies)

**Suggested fix.** Refuse using the build's reach rule (the same dependency check the build tool applies, exposed so there is no second copy), or document that the refusal covers only the no-bank case and let the panel show the build error.

**Verifier (corrected claim).** The behaviour is real. Out of the two snapshot-bank build errors in project-format.md:128-130, OutputProfileEditor::SetSnapshot refuses only one: "snapshot in no bank" (tool/src/output_profile_editor.cpp:315). It accepts a snapshot whose bank the profile's bank does not reach, and that set makes the next doc build fail with "snapshot 'Loud' belongs to bank 'Other' but bank 'Main' does not depend on it".

The finding's framing goes too far, though. The editor does not write anything the house rules forbid. It behaves like every existing tool editor that sets a cross-bank reference: none of them checks bank reach, and the build reports it.

The narrow contract is documented in two places. The header says `"" removes the snapshot; else a snapshot object that is in a bank.` (tool/include/snd/tool/output_profile_editor.hpp:82). The UI's refusal message says "refused: the snapshot is in no bank" (tool/ui/src/output_profiles_view.cpp:102). When the build fails, the panel sends the author to the problems list ("the project does not build: see the problems list", output_profiles_view.cpp:184-186).

A refusal at set time also cannot guarantee that the next build passes. The bank's dependsOn or the snapshot's bank can change afterwards, and that already applies to the existing no-bank refusal. What is left is a small inconsistency, not a defect against the brief, FINAL.md or D-177 as the tool applies it.

**Verifier (evidence).** Reproduced with my own harness, /home/user/sonus-refute/scratch/wp11/verify-editor/check.cpp. I built it with /home/user/sonus-refute/scratch/wp11/verify-editor/build.sh against the prebuilt libraries in /home/user/sonus-refute/wt/wp11/build. The project is the doc_fixture BaseFiles plus a bank Other, snapshot Loud (bank Other) and profile P (bank Main).

Output of /home/user/sonus-refute/scratch/wp11/verify-editor/check:
[1] SetSnapshot(Loud@Other) on P@Main, Main !dependsOn Other -> 1, undo +1, build ok 0
  outputProfiles/P.json:9:15: error: snapshot 'Loud' belongs to bank 'Other' but bank 'Main' does not depend on it
[2] same, Main dependsOn Other -> 1, build ok 1
[3] SetSnapshot -> 1, then Main.dependsOn=[Other] -> 1, build ok 1
[4] EventEditor::AddAction(ApplySnapshot Loud@Other) on Shot@Main -> 1, build ok 0
  events/Shot.json:57:21: error: snapshot 'Loud' belongs to bank 'Other' but bank 'Main' does not depend on it
[5] SetSnapshot -> 1, then erase Loud.bank -> 1, build ok 0
  outputProfiles/P.json:9:15: error: outputProfile 'P' maps snapshot 'Loud', which is in no bank

The reviewer's prebuilt binary gives the same result: `editor_checks --filter SnapshotInAnUnreachableBank` prints "-> 1; build ok 0" with the same error. The case is named SnapshotInAnUnreachableBank in editor_checks.cpp:252; the name the finding cites, SetSnapshotOutsideTheDependencies, does not exist.

What the results show:
- [1] confirms the fact.
- [2] shows bank reach is the only thing that decides the outcome.
- [3] shows a refusal would force an edit order: set the dependency first, then the snapshot.
- [4] is the house precedent. EventEditor::AddAction / SetAction through MakeAction (tool/src/event_editor.cpp:452-459) accepts the same unreachable snapshot with the same build error. SetRef for bus / category / limitGroup (event_editor.cpp:190-203) does no reach check either.
- [5] shows the existing no-bank refusal is also only checked at set time.

The build tool keeps the reach rule private: Builder::CanReach is at buildtool/src/build.cpp:198/696, and BankReachFn is in buildtool/src/output_profile_emit.hpp:26, a src header. A setter refusal would therefore need a new public buildtool API (cross-package) or a second copy of the rule, and the latter is forbidden by prompts/b-implementer-WP-11.md:28 ("No second copy of a rule").

D-177 (CONTRACTS.md:315) says edits that break the rules are refused before the edit. The tool already applies it to per-object and graph rules (mixer_editor.hpp:7-17), not to cross-bank reach. The brief does not ask SetSnapshot to check reach (WP-11 brief :79, :161).

**Verifier (fixAdvice).** Smallest correct fix: documentation only. Extend the comment at output_profile_editor.hpp:82, and optionally the one at output_profile_editor.cpp:314, to say that bank reach (project-format.md §3, "does not depend on it") is left to the doc build, as for EventEditor references, and that the panel shows it in the problems list. Optionally, the Tela picker (output_profiles_view.cpp:99-100) could list reachable snapshots first, or mark the unreachable ones.

Do not add a reach check to the setter on its own. It would make this the only tool editor that checks reach, force an edit order (case 3), and still not guarantee that the next build passes (case 5). It would also need either a second copy of the dependsOn closure, which the WP-11 prompt forbids, or a new public buildtool API for CanReach, which is cross-package. If the owner wants reach checked when editing, it belongs in one shared helper exposed by buildtool and used by every editor's cross-bank references (EventEditor bus / category / limitGroup / action targets and SetSnapshot), as a separate change.

### 指摘 editor-8: Tests miss next-float bounds, defaults written when absent, SetBank, and most of the runtime comparison; 6 non-equivalent mutants survive

- 重さ（指摘した側）: minor
- 場所: `tool/test/output_profile_editor_test.cpp`:281
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** The bound cases use 1001.0f and 1.1f (:281, :286) rather than the next float past the limit. No test sets a value equal to the default when the member is absent and checks that UndoCount and dirty stay unchanged (D-177). SetBank has no no-op test. runtime_compare_test OutputProfileResolveMatchesTheCoreSelection uses 36 devices, transport unknown, one config, and does not compare offset, transition or flags. That is why the offset/FTZ divergence and the reload ordering above go undetected.

**Evidence.** mutate.py ran 30 single-line mutations of the tests' targets, each rebuilt and run against tool_output_profile_editor_test and tool_runtime_compare_test. Killed: M01-M04, M10, M11, M15-M19, M21-M30 (21). Survived, not equivalent: M07 (offset upper bound one float too high), M08 (offset lower bound one float too low), M09 (amount upper bound one float too high), M12 (SetPriority no-op writes the explicit default and dirties), M13 (SetFloat no-op writes the explicit default and dirties), M14 (SetBank no-op rewrites the name as a GUID and dirties). Survived, equivalent: M05 and M06 (enum bound +1, refused again by the names lookup) and M20 (winner by <=; Precedes is a total order).

**Reproduction.** python3 /home/user/sonus-refute/scratch/wp11/review-editor/mutate.py (log mut.log; mutated copies under mut/, worktree untouched)

**Suggested fix.** Add nextafter(±1000), nextafter(1) and nextafter(10000) refusal cases. Add 'set the default when absent' cases for every setter, checking UndoCount and dirty. Add SetBank same-bank by name and by GUID. Turn the runtime comparison into a property test over random sets and several caps configurations that also compares offset, transition and flags (the scratch resolve_random.cpp is a template).

**Verifier (corrected claim).** The editor code is correct on every case in question; what is missing is tests. Six mutants that change behaviour survive the existing tests: M07, M08, M09, M12, M13 and M14. The claim holds in this narrower form:
(a) Bounds. The case table uses offset 1001 (:281) and amount 1.1 (:286). Nothing tests nextafter(1000,+inf), anything below -1000 (the only lower-side case is the accepted -1000 at :284), or nextafter(1,2). The transition case 10000.001f (:291) already IS nextafter(10000,+inf), so that bound is covered, and the "add nextafter(10000)" part of the suggested fix is redundant.
(b) Defaults. No test sets the default on an absent member for SetPriority(0), SetLatency(inherit, 0) or SetStage(inherit, 1). It is wrong to say no default-when-absent test exists at all: SetTransitionMs(nullopt) on an absent member is checked unchanged at :331-334, and the enum reading path (Present()==nullptr) is covered by the null-spatial case at :338-341.
(c) SetBank. No built test calls SetBank at all: no valid change, no refusal, no same-bank case. The only caller is the unbuilt UI (tool/ui/src/output_profiles_view.cpp:81).
(d) Runtime comparison. RuntimeCompare.OutputProfileResolveMatchesTheCoreSelection (tool/test/runtime_compare_test.cpp:285-347) compares 18 kinds x {stereo, 5.1} with transport UNKNOWN and one caps config. It compares source, profile, snapshot, spatial requested and effective, stage, latency policy and stage_amount. It does not compare latency_offset_seconds, transition_seconds or flags, although snd_output_profile_state carries all three (contract/public/include/snd/types.h:595-601). The 36-device scope is the scope the brief itself asked for (WP-11 brief, "all 18 kinds x {stereo, surround5}"). Leaving those fields out is the real gap against "equals what a real core::System reports".
(e) Consequences. The offset divergence is real and only in the offset field: core reports 0 and the editor reports about 1e-39 s when the offset/1000 result is subnormal. This test cannot see it. I did not verify the "reload ordering" link to the other finding.

**Verifier (evidence).** Read: tool/test/output_profile_editor_test.cpp:270-344 holds the case table and the D-177 checks. Its setter calls are listed at lines 208-215, 271-297, 318-343, 356-364, 388, 487, 594-620. `grep -rn SetBank tool/test` finds nothing; the only caller is tool/ui/src/output_profiles_view.cpp:81. In tool/src/output_profile_editor.cpp, the bounds at :96-100 use chk::OutsideRangeNoDaz, which is inclusive (contract/internal/include/snd/format/bank_check.hpp:307-314). SetPriority's no-op is at :302-305, SetFloat's at :249-254, SetBank's at :167-169. ProjectDocument::Set (tool/src/document.cpp:1194) is a no-op only when JsonEqual. So the mutants differ only for an absent or null member at the default, or for a bank given by name. D-177 (spec/interface/CONTRACTS.md:315) requires that an explicit default and an omitted member are treated as the same value, with no history step and no dirty.

Ran:
(1) My harness /home/user/sonus-refute/scratch/wp11/verify-editor/gap_cases.cpp (built with build_gap.sh against the worktree's build) against the unmutated libs: `gap_orig` gives 8 tests run, 0 failed. It covers next-float offset ±1000 and amount 1, the transition literal check (10000.001f == nextafter(10000.0f, INF) passes), default-when-absent for priority, latency and stage, the other setters as controls, and SetBank with same bank by GUID, same bank by name, a refusal and a valid change.
(2) /home/user/sonus-refute/scratch/wp11/verify-editor/mutate_v.py is the reviewer's runner with OUT moved to my directory and my harness added as test 'gap'. Running `python3 mutate_v.py M00 M05 M06 M07 M08 M09 M12 M13 M14 M20` (log mut_v.log):
- M00 control: survived.
- M05, M06, M20: survived, also against my harness. They are equivalent: SetName refuses value>=limit and the group aborts, and Precedes is total over distinct (bankSerial, row).
- M07, M08, M09, M12, M13, M14: none of the existing tests ope, rc, doc, dec or idoc killed them; only 'gap' did, at gap_cases.cpp:34/35, 48/49, 63/64, 82/83, 96/98 and 136/137. M14 is killed only by the by-name case: "Main" is rewritten to the GUID and one step is added.
(3) The reviewer's /home/user/sonus-refute/scratch/wp11/review-editor/resolve_random with RR_FIRST=291 RR_SETS=5 gives 35280 devices and 2604 mismatches in 3 sets, all of them `kind [offset ]`. Example: core off 0, tool off 1.0000002153053333e-39. Core computes offsetMs/1000 the same way (core/src/output_profile_bank.cpp:88), but on an FTZ thread.

Severity: minor. It is a test gap only, and the shipped code passes every added case.

**Verifier (fixAdvice).** The smallest fix is tests only, with no code change:
1. In the case table of SettersRefuseInvalidValuesAndDoNotDirtyOnTheSameValue, add refused cases for SetLatency(DEVICE, nextafter(1000,+inf)), SetLatency(DEVICE, nextafter(-1000,-inf)) and SetStage(OFF, nextafter(1,2)). The transition case already uses the next float.
2. On a fresh AddProfile, check that SetPriority(p,0), SetLatency(p,INHERIT,0.0f) and SetStage(p,INHERIT,1.0f) return true, leave revision, UndoCount and IsDirty unchanged, and leave the member absent.
3. Add a SetBank test:
- same bank by GUID: no step;
- same bank on a profile file whose "bank" is the name "Main": no step, and the text stays "Main";
- a non-bank GUID: refused, unchanged;
- a second bank: exactly one step.
/home/user/sonus-refute/scratch/wp11/verify-editor/gap_cases.cpp already does all of this and kills M07-M09 and M12-M14.
4. In RuntimeCompare.OutputProfileResolveMatchesTheCoreSelection, also compare:
- latency_offset_seconds: 0 when the policy is DEVICE, else the profile offset;
- transition_seconds after a switch;
- flags, masked of TRANSITIONING and SNAPSHOT_MISSING.
Give one fixture a non-normal offset so the FTZ case is exercised. A randomized multi-config property test (the reviewer's resolve_random.cpp) is optional and goes beyond the brief.

## 観点: live（ライブのセル、機器のプレビュー（振り分け、ゲーム、プレビューエンジン）、状態の写し、イベントのログ、スレッド）

### 確かめて問題が無かったこと

All of the following were run unless marked otherwise. Harness sources are in /home/user/sonus-refute/scratch/wp11/review-live/ (h_live.cpp, h_storm.cpp, h_snpv.cpp); the h_live output is in h_live_final.log.

**Live cells**
- ReviewLive.CellProbe: for every OPRF column 0-12, the tool's classification (LiveWritableColumn) matches core's answer. id gives -15 (UNSUPPORTED). Every other column accepts a valid value (0) and refuses an out-of-range one (-1). Column 13 gives -8. kU32Live (doc_build.cpp:83-86) equals kU32Rules (live_link.cpp:156-165), and all F32 columns are live.
- MemberEdits: each member edit sends exactly 1 SetValue to the right row. SetLatency and SetStage send 2, one per member they change. The Phones row is never touched.
- Rename: hot reload, the game profile becomes hash('Lounge'), and the next edit sends 1 SetValue to the new id.
- Second bank: stageAmount was not in that bank, so the edit went as a chunk replacement (chunks +1) and the value was correct.
- Rapid edits during a 3000 ms transition: 33 values, 0 failed. The game's cells and state equal the document.
- Adding a profile: rebuild plus hot reload (reloads +1, values +0).
- No value the build accepts is refused live. A value the build refuses (stageAmount 1.5) gives a build error and no SetValue; the game is unchanged and 1 problem is shown. The editor setters refuse out-of-range values.
- CountingRule: switch, restatement and no-change behave as STATUS §5 says (preview of the same profile gives one event and change_count +0; another profile gives +1 and TRANSITIONING).

**SNPV**
- Core applies snapshot effect-parameter and send-level values live, 1 SetValue each. Level ratio 0.0631 for the effect parameter and 0.7546 for the send. Removing the old limit in live_sync.cpp is correct.

**Router**
- Set twice, set a forced profile, Release, Release with nothing active (sends enable = 0), reconnect, drop with auto-reconnect: the cached state matches the game each time.
- Minor 0 and 1 peers: 'device preview needs a live link 1.2 game', and no frame is sent after hello for set, release or query.
- Preview engine: RecordLive path, Release, hot reload during a forced preview (the preview is kept on both targets), unknown device shown as unknown. Pan versus binaural is covered by the passing repo test DevicePreviewOnThePreviewEngineChangesStateAndSound.

**Threads**
- TSan, all exit 0 with no warnings: tool_output_profile_editor_test, live_sync, live_preview, replay, runtime_compare, profiler_streams, live_concurrency, indep_s7_live_threads and indep_s7_live_sync.
- Storm harness under TSan (renderer thread plus UI-thread poll, sync, set, release, query, edits, target switches and log decode): 0 races, both normally and pinned to one core (2 runs).
- By reading: no new WP-11 code runs on the audio thread. The replay_host settle loop allocates on the replay host thread.

**Event log**
- Field order matches §9.6 (id = flags, handleSlot = profile, detail = PackOutputDevice).
- All 7 SND_OUTPUT_PROFILE_FLAG_* bits are named, and unknown bits are shown in hex.
- Unknown kinds are kept as numbers ('event N'); LogFilter does not drop them.
- The names.cpp switch covers all 10 EventType values.

**Feature row and Tela view (by reading)**
- live_sync.cpp:1274 is gated on peerMinor_ >= 2.
- output_profiles_view.cpp only calls OutputProfileEditor and AuditionRouter (plus the cached state). Every kit, editor_util, layout, session and app call matches its declared signature (compiles by inspection).
- The ids in ui_buses_screen_test.cpp (mx.tab.4, op.list.new/remove, op.kind.N, op.spatial, op.snapshot, op.stage, op.transition.on, op.priority.inc, op.matrix.N, op.dp.why, op.dp.state) match the view.

**Mutations**
- 19 mutants, 12 killed. The survivors are listed in finding 6.

### 確かめていないこと

- The Tela UI was not built or run; the view was checked by reading only.
- Clang and ASan configurations were not run (gcc Debug and gcc TSan only).
- In a non-TSan Debug storm run and in one pinned run, LiveSync never reached Live (0 sync values, 0 log entries). The races were still exercised in the other runs; I did not investigate why.
- The 2000-query loop for a forced profile missing from the game is a derivation only (not run).
- Replay and recording_report changes (§4b) are outside this lens and were not reviewed.
- Mutation runs used only 5 test binaries (output_profile_editor, live_sync, profiler_streams, decisions, indep_s7_live_sync). A survivor might be killed by another suite, such as live_preview or replay; that was not run for the survivors.
- Memory had no notes and none was used. Nothing new to save.
- All files are under /home/user/sonus-refute/scratch/wp11/review-live/; the worktree was not modified.

### 指摘 live-1: Disconnecting in the tool leaves the device preview active in the game, although the brief requires a release

- 重さ（指摘した側）: major
- 場所: `tool/ui/src/app.cpp`:593
- 反証の側の判定: confirmed、重さ major

**Claim.** The brief (WP-11 lines 112-113) says the router also releases on an orderly disconnect, and commit 991105a says it does. AuditionRouter::ReleaseForDisconnect exists (tool/src/preview.cpp:292), but nothing in the product calls it. App::OnConnectToggle calls session_.Disconnect(), which is connection_.Close() (tool/src/session.cpp:43). The app exit path calls only session.Disconnect() (tool/app/main.cpp:115). An author who previews 'headphones' and then disconnects, or quits the tool, leaves the game forced to that device and profile. The UI text at output_profiles_view.cpp:286 only warns about this.

**Evidence.** Searching for ReleaseForDisconnect outside tool/test finds only the definition at tool/src/preview.cpp:292. preview.hpp:189-190 tells callers to call it before closing. Run: scratch harness ReviewLive.RouterSequences (h_live.cpp) printed 'after Close (no ReleaseForDisconnect): game live override 1, router active 1'. Release only works after a reconnect with the same router ('release after reconnect ... live 0'). The repo test DevicePreviewOnTheGameOverridesAndReleases (output_profile_editor_test.cpp:763) calls ReleaseForDisconnect itself, so it does not cover the app path.

**Reproduction.** Run /home/user/sonus-refute/scratch/wp11/review-live/bin/h_live from build/tool/test; see the ReviewLive.RouterSequences block. Full output is in /home/user/sonus-refute/scratch/wp11/review-live/h_live_final.log.

**Suggested fix.** In App::OnConnectToggle, and before session.Disconnect() in main.cpp, call desc_.workspace.audition->ReleaseForDisconnect() when an audition router is present. Alternatively, give Session::Disconnect a pre-close hook that the router registers. Add a test that runs the App/Session disconnect path, not the router directly.

**Verifier (corrected claim).** Confirmed as stated, with one line-number correction: the UI note is at tool/ui/src/output_profiles_view.cpp:284, not 286. Nothing in the product calls AuditionRouter::ReleaseForDisconnect (tool/src/preview.cpp:292). There are two orderly-disconnect paths. One is App::OnConnectToggle (tool/ui/src/app.cpp:591-597, Disconnect at :593). The other is the end of main (tool/app/main.cpp:115). Both call only Session::Disconnect, which is Connection::Close (tool/src/session.cpp:43). Connection::Close only stops and destroys the client (tool/src/connection.cpp:59-67). So after an orderly disconnect, a game with the default revertOnDisconnect = false (livelink/include/snd/livelink/server.hpp:68) stays forced to the previewed device and profile. That breaks the brief's requirement (WP-11 brief :112-113: "the router also releases on target change and on orderly disconnect"). It also contradicts the 991105a commit message, which says the release happens before an orderly disconnect. The package did not touch app.cpp, main.cpp, session.cpp or connection.cpp (git diff 3044ea4 bf53967 --stat on those paths is empty). Those files are also not in the brief's owned-file list, but they are under tool/, which the prompt does not forbid. A related consequence the reviewer did not mention: a newly started tool's router has devicePreviewActive() == false, so the tab's Release button is disabled (output_profiles_view.cpp:270, `can && router->devicePreviewActive()`). The author must set a new device preview before Release is enabled to clear the leftover override.

**Verifier (evidence).** 1) Code check. `grep -rn ReleaseForDisconnect` over tool/ (excluding build dirs) finds only the definition (tool/src/preview.cpp:292), the header comment and declaration (tool/include/snd/tool/preview.hpp:189, :208) and the test (tool/test/output_profile_editor_test.cpp:767). The only callers of session Disconnect in tool/ui and tool/app are app.cpp:593 and main.cpp:115. The router is the object at main.cpp:84-90, bound to &session.connection() and reachable in App as desc_.workspace.audition. Neither path touches it. Client::Stop (livelink/src/client.cpp:578-584) only joins the thread and sends nothing. The tool never sends ClearOverrides (no caller in tool/src, tool/ui or tool/app).
2) My own run, independent of the reviewer's harness. It uses the product class Session rather than a bare Connection. Harness: /home/user/sonus-refute/scratch/wp11/verify-live/h_disc.cpp, built against the prebuilt build/ libraries and run from build/tool/test with `h_disc --filter VerifyLive`. Log: /home/user/sonus-refute/scratch/wp11/verify-live/h_disc.log. Setup: Session::Connect to the repo's in-process 1.2 game (ProfileRig's PreviewEngine). The router is bound as in main.cpp:85 with target Game, and SetOutputDevice(HEADPHONES) is called. Output:
"before disconnect: game live override 1 device_kind 4 profile 73795a74 (Phones 73795a74)"
"after session.Disconnect() + 2000 blocks: game live override 1 device_kind 4 profile 73795a74; router.devicePreviewActive 1; link state offline" -> FAILED: the game keeps the device preview.
Control (the suggested fix, router.ReleaseForDisconnect() before session.Disconnect()): "with ReleaseForDisconnect: ok 1 unsupported 0; after disconnect game live override 0 device_kind 0". Fix variants over 20 runs each: ReleaseForDisconnect(0) cleared the override in 20/20, and ReleaseForDisconnect(250) with nobody rendering during the wait also cleared it in 20/20. Both runs used the in-memory link only; a TCP link was not run.
3) The reviewer's harness (review-live/h_live.cpp:370-428) calls rig.conn.Close() directly. That is the same thing Session::Disconnect does, so its line "after Close (no ReleaseForDisconnect): game live override 1, router active 1" is valid. My Session-based run reproduces it.
4) The repo test (output_profile_editor_test.cpp:763-770) calls router.ReleaseForDisconnect itself before rig.conn.Close(), so it does not cover the app or main path. The UI paths (app.cpp, main.cpp, output_profiles_view.cpp) cannot be built here (no Tela). That conclusion comes from reading the code; the Session-level behaviour was run.
Severity, my judgement: major, at the lower end. It breaks an explicit requirement of the brief, the commit message claims the opposite, and the wrong state stays in the game: it keeps rendering the forced headphones or other profile on the real device after the author leaves. The impact is limited to development sessions with a game connected to the tool. It can be recovered by reconnecting and doing Set + Release (in a fresh tool Release is disabled until a new preview is set) or by restarting the game, and the tab text warns about it.

**Verifier (fixAdvice).** Smallest correct fix:
- In App::OnConnectToggle (tool/ui/src/app.cpp:592-594), call `if (AuditionRouter* a = desc_.workspace.audition) a->ReleaseForDisconnect();` before `session_.Disconnect()`.
- In tool/app/main.cpp, call `audition.ReleaseForDisconnect();` before `session.Disconnect()` at :115.
- Keep the default 250 ms wait. ReleaseForDisconnect already returns ok and does nothing when no game preview is active.

Both lines sit in code that cannot be built here. So put the behaviour in the tool core as well, where it can be tested:
- Give Session a pre-close hook, for example `void SetBeforeDisconnect(std::function<void()>)`, called at the start of Session::Disconnect. main.cpp registers the router's ReleaseForDisconnect on it.
- Add a tool-core test that drives Session::Disconnect, not the router: set a device preview on the in-process 1.2 game, call Session::Disconnect, render, and expect LIVE_OVERRIDE to be cleared. The inverse of VerifyLive.SessionDisconnectLeavesDevicePreview in /home/user/sonus-refute/scratch/wp11/verify-live/h_disc.cpp shows the shape.

Optional, same area: enable the tab's Release button when the cached game state shows SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE, not only when devicePreviewActive(). Then a freshly started tool can release an override left by a previous session.

The fix needs app.cpp, main.cpp and session.cpp, which are outside the brief's owned-file list. They are under tool/, so they are not forbidden, but the report should name them. The commit message or report claim should be corrected if the fix is not made.

### 指摘 live-2: Release is disabled for a preview that the current router did not set (after a tool restart or crash, or after a target switch while disconnected)

- 重さ（指摘した側）: major
- 場所: `tool/ui/src/output_profiles_view.cpp`:269
- 反証の側の判定: confirmed、重さ minor

**Claim.** The Release button is enabled only when router->devicePreviewActive(). That flag (preview.hpp:206, outputActive_) is set only by this router's own SetOutputDevice. After the tool restarts or crashes and reconnects, the state line shows the game's LIVE_OVERRIDE, but Release is greyed out. The brief's attack surface (WP-11 lines 216-217) asks for the opposite: 'reconnect shows it in the state and Release clears it'. The same happens if the user switches target while disconnected: SetTarget's release fails and outputActive_ is still cleared (preview.cpp:212-221). The only way out is to press 'Preview device' and then Release.

**Evidence.** Run: ReviewLive.FreshRouterSeesGameOverride printed 'fresh router: cached state live override 1; DevicePreviewAvailable 1; devicePreviewActive 0 -> Release button DISABLED'. The release itself is harmless when nothing is active: RouterSequences 'release without active: ok 1 seq 15 err ''' (it sends enable = 0).

**Reproduction.** Run /home/user/sonus-refute/scratch/wp11/review-live/bin/h_live (ReviewLive.FreshRouterSeesGameOverride). Output is in /home/user/sonus-refute/scratch/wp11/review-live/h_live_final.log.

**Suggested fix.** Enable Release when devicePreviewActive() is true or when OutputState(&s) shows SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE. Alternatively, have Tick adopt a game-side LIVE_OVERRIDE (outputActive_ = true, outputTarget_ = Game) when a state answer shows one. Add a test with a fresh router against a game that already holds an override.

**Verifier (corrected claim).** Confirmed. The Release button in the Output profiles tab is enabled only by `can && router->devicePreviewActive()` (tool/ui/src/output_profiles_view.cpp:266-269). `devicePreviewActive()` returns `outputActive_` (tool/include/snd/tool/preview.hpp:206). Only this router's own successful SetOutputDevice sets that flag (tool/src/preview.cpp:262-265), and nothing ever sets it from the game's state.

So when the game already holds a device override that this router instance did not set, the state line shows LIVE_OVERRIDE but Release is greyed out. Two cases produce this:
- **(a) A new tool process connects.** This happens after a crash. It also happens after an ordinary quit: nothing in production calls AuditionRouter::ReleaseForDisconnect. tool/app/main.cpp only calls session.Disconnect() on exit, and App::OnConnectToggle at tool/ui/src/app.cpp:593 only calls session_.Disconnect(). The only caller is a test.
- **(b) A target switch while disconnected.** SetTarget clears `outputActive_` even when its release failed (tool/src/preview.cpp:212-221, line 220). The comment there assumes the game keeps nothing. That is wrong: livelink-protocol.md §9.2 says the override survives a disconnect unless the game uses revertOnDisconnect.

The router itself is fine: ReleaseOutputDevice from a fresh router sends enable = 0 and clears the game's override. Only the UI enable condition fails the brief's attack-surface item "reconnect shows it in the state and Release clears it" (WP-11 brief lines 216-217). A reconnect inside the same tool process is not affected; there Release stays enabled. No test covers either failing case.

**Verifier (evidence).** **Code read**
- output_profiles_view.cpp:256 sets `can = router != nullptr && router->DevicePreviewAvailable(&why)`. Line 269 enables Release with `can && router->devicePreviewActive()`.
- preview.hpp:206 has `devicePreviewActive() { return outputActive_; }`.
- preview.cpp:262-265 is the only place that sets `outputActive_ = true` (after its own successful SetOutputDevice). Tick (342-367) and OutputState (369-374) never adopt a LIVE_OVERRIDE from the game.
- preview.cpp:212-221: SetTarget calls ReleaseOutputDevice on the old target, ignores the result, and then sets `outputActive_ = false` unconditionally.
- `grep -rn ReleaseForDisconnect` finds only preview.cpp:292, preview.hpp:189/208 and tool/test/output_profile_editor_test.cpp:767. No production caller.
- The protocol keeps the override after a disconnect (livelink-protocol.md §9.2: removed only by enable = 0, ClearOverrides, or a revertOnDisconnect session's disconnect). revertOnDisconnect defaults to false (preview_engine.hpp:54).
- The tool has no ClearOverrides path (grep finds nothing in tool/src, tool/include or tool/ui). The only way out in the UI is to press "Preview device" (which applies some device) and then Release.

**Reviewer's harness re-run**
`/home/user/sonus-refute/scratch/wp11/review-live/bin/h_live --filter FreshRouterSeesGameOverride` printed: "fresh router: cached state live override 1; DevicePreviewAvailable 1; devicePreviewActive 0 -> Release button DISABLED", followed by FAILED.

**My own harness**
/home/user/sonus-refute/scratch/wp11/verify-live/v_release.cpp, built against /home/user/sonus-refute/wt/wp11/build libs; log in /home/user/sonus-refute/scratch/wp11/verify-live/v_release.log. The reviewer reused one Connection and called Drop(). My harness uses two separate tool instances, each with its own Connection, LiveSync and AuditionRouter wired as in main.cpp, against one in-process 1.2 game. Output:
- **RestartedToolCannotRelease:**
  - "tool A: set HDMI, release enabled 1"
  - "game after tool A left: live override 1 kind 7"
  - "tool B (fresh): state line live override 1 kind 7; devicePreviewActive 0; Release enabled 0" (FAILED)
  - "tool B: ReleaseOutputDevice ok 1 seq 4 err ''"
  - "after the router's release, game live override 0 (cleared 1) kind 0"
- **TargetSwitchWhileDisconnected:**
  - "after close: devicePreviewActive 1"
  - "after SetTarget(Preview) while disconnected: devicePreviewActive 0"
  - "game meanwhile: live override 1"
  - "reconnected, target Game: state live override 1; devicePreviewActive 0; Release enabled 0" (FAILED)
- **Control, SameProcessReconnectKeepsRelease:** "devicePreviewActive 1; Release enabled 1" (OK).

**Severity**
I rate this minor, not major:
- The tool-core API does release correctly from a fresh router.
- The state line shows the override, so nothing is silently wrong.
- A two-click workaround exists (Preview device, then Release).
- The view is unbuilt and goes through the owner's manual check.

It does fail an explicit attack-surface item of the brief. Because ReleaseForDisconnect is never called, it also happens after every normal quit with a game preview active, not only after a crash. If the parent counts that missing call as part of this finding, major is defensible.

**Verifier (fixAdvice).** Put the rule in the tool core, because the brief requires a thin view. Smallest fix: add `bool AuditionRouter::ReleaseAvailable(std::string* why = nullptr) const` returning `DevicePreviewAvailable(why) && (outputActive_ || (target_ == AuditionTarget::Game && game_->client()->LatestOutputState(&s) && (s.flags & SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE)))`. Then use it as the enable condition at output_profiles_view.cpp:269.

Simpler alternative: gate Release on `can` alone. A release with nothing active is harmless (enable = 0, Ack OK).

Optional: in SetTarget, keep `outputActive_` when the release failed, instead of clearing it unconditionally at preview.cpp:220. The state-based gate covers that case anyway.

Add a test like my harness: tool A sets a game preview and closes its Connection; a fresh router on a new Connection sees LIVE_OVERRIDE, reports Release available, and its ReleaseOutputDevice clears the override. Also test the target-switch-while-disconnected case.

Related but separate: call ReleaseForDisconnect before session.Disconnect() in App::OnConnectToggle (tool/ui/src/app.cpp:593) and in main.cpp's exit path. The brief requires the router to release on orderly disconnect, and today nothing in production calls it.

### 指摘 live-3: The cached game state goes stale after live edits, hot reloads and game-side changes

- 重さ（指摘した側）: minor
- 場所: `tool/src/preview.cpp`:342
- 反証の側の判定: confirmed、重さ minor

**Claim.** AuditionRouter::Tick queries the game only when the session or open count changes, and Refresh runs only after the router's own SetOutputDevice and Release. A live OPRF edit makes a running 1.2 game re-select (brief §4), but the tab's state line keeps the old answer indefinitely. Example: after the author switches the active profile to binaural, the line still says pan. The brief's query triggers are 'on connect and after each device-preview command', but the brief also calls the line 'the game's current state', and live edits are the tab's main workflow. Separately, by derivation (not run): when a forced profile is missing from the game, s.profile never equals expectProfile_, so Tick sends up to kMaxRefreshes = 2000 back-to-back QueryOutput round trips.

**Evidence.** Run: ReviewLive.CachedStateAfterLiveEdit printed 'game now: spatial 2; cached after 500 Ticks: spatial 1, outputStates received 1'. The harness check at h_live.cpp:365 failed. Code: preview.cpp:346-351 (session-change query), 353 (stops when refreshLeft_ == 0), 333-340 (Refresh is called only from SetOutputDevice and Release).

**Reproduction.** Run /home/user/sonus-refute/scratch/wp11/review-live/bin/h_live (ReviewLive.CachedStateAfterLiveEdit).

**Suggested fix.** Re-query after LiveSync sends an OPRF or SNPV value or finishes a reload, when an OutputProfile event-log entry arrives, or on a slow timer (for example 1 s) while the tab is shown. For a forced profile, stop refreshing once the answer carries MANUAL_NOT_FOUND.

**Verifier (corrected claim).** Every statement holds when the audition target is the game. On the Preview target, AuditionRouter::OutputState reads the engine's core directly (preview.cpp:369-370), so that state is always current. On the Game target the cached state (Client::LatestOutputState) is refreshed in only three cases: a new session or open (preview.cpp:346-351), the router's own SetOutputDevice (:260) and its own ReleaseOutputDevice (:286), which SetTarget and ReleaseForDisconnect also reach. Three kinds of change leave the tab's state line (output_profiles_view.cpp:275-279) showing the old answer until the next reconnect or device-preview command: a live OPRF edit, a hot reload that changes the winning profile, and a device change on the game side. Nothing in tool/ calls the public AuditionRouter::QueryOutputState. This follows the brief's own query triggers exactly (§4: "on connect and after each device-preview command"). So the code did not drift from the brief. The gap is in the brief: §4's trigger list does not match §5 ("the game's current state line") or the Goal (edit live and see the result). The line has no "as of" marker, so after the tab's main workflow it shows wrong information. Second part: if the forced profile id is not in any bank of the game, the game falls back to selecting by device and sets MANUAL_NOT_FOUND (core/src/output_profile_select.cpp:151-161). Then s.profile never equals expectProfile_, so `shown` (preview.cpp:356-358) never becomes true. The router then sends exactly kMaxRefreshes more queries, one at a time and at most one per Tick: 2001 answers in total. That is about 33 s at 60 fps and about 250 KB. The traffic is bounded and the final display is correct ("manual profile not found"), so this part is a nit.

**Verifier (evidence).** I re-ran the reviewer's binary: `/home/user/sonus-refute/scratch/wp11/review-live/bin/h_live --filter CachedStateAfterLiveEdit` failed at h_live.cpp:365 and printed "game now: spatial 2; cached after 500 Ticks: spatial 1, outputStates received 1", as the reviewer reported. I also wrote my own harness, /home/user/sonus-refute/scratch/wp11/verify-live/v_live.cpp. It is built against /home/user/sonus-refute/wt/wp11/build, and its log is /home/user/sonus-refute/scratch/wp11/verify-live/v_live.log. In-process 1.2 game (preview engine behind the live link), router on the Game target, each UI frame = router.Tick() followed by one render and one poll:
(A) Live edit of the active row Room, spatial pan to binaural, via OutputProfileEditor and LiveSync. Game spatial_eff 2, changes 2. Cached state after 1000 frames: spatial_eff 1, changes 1. OutputState answers during those frames: 0. One explicit router.QueryOutputState() brought the cached state to spatial_eff 2.
(B) Hot reload: AddProfile Room2 (unknown, priority 9). The game switched to profile 91526278. sessions 1->1, opens 1->1, answers 0. Cached state still b8297e9a (Room).
(C) Game-side device change: core_system()->SetOutputDevice(headphones). The game switched to Phones 73795a74, answers 0, cached state still Room.
(D) Forced profile that exists (TieA): 3 answers, then the queries stop. Forced HashId("Nope"): cached flags 0x50 (LIVE_OVERRIDE | MANUAL_NOT_FOUND, not TRANSITIONING), and the queries keep going. D2: "2001 answers in 11736 frames (14.1 s) before the answers stopped".
Code read: preview.cpp:333-367 (Refresh and Tick), preview.hpp:197-205, and output_profiles_view.cpp:275-279 (the tab only calls Tick and OutputState). The protocol says OutputState is sent only as a reply to QueryOutput (livelink-protocol.md §9.1/§9.3). Profile switches appear only in the EventLog, as type 10 (§9.6). Brief WP-11 §4 gives the triggers, §5 says "current state line".

**Verifier (fixAdvice).** Smallest change, all in AuditionRouter::Tick (tool/src/preview.cpp):
(1) While the router is bound to a 1.2 game that is online and no refresh is pending, send another QueryOutput when the last one has been answered and at least about 500 ms to 1 s have passed since it was sent. Keep one query in flight; take the time from steady_clock or a now-ms parameter. This covers live edits, hot reloads and device changes on the game side alike. Triggers based on the event log or LiveSync would miss device changes on the game side, and the event-log trigger would also depend on the profiler event-log mask.
(2) In the `shown` test, when expectProfile_ != 0 and the answer has SND_OUTPUT_PROFILE_FLAG_MANUAL_NOT_FOUND set (active and kind matching, not TRANSITIONING), treat the command as applied and set refreshLeft_ = 0.
Then update the comments at preview.hpp:197-201 and output_profiles_view.cpp:275, and add two tests to output_profile_editor_test.cpp:
- On the Game target, a live spatial edit of the active profile reaches router.OutputState within the poll interval. Optionally add the same check for a hot reload.
- Forcing an id that is not in the game stops querying after the first answer that carries MANUAL_NOT_FOUND.
Also record in the report that the brief §4 trigger list was widened, and why.

### 指摘 live-4: The decoded OutputProfile event line never appears in the UI, truncates at 159 characters, and labels mode-off profile 0 as 'built-in'

- 重さ（指摘した側）: minor
- 場所: `tool/src/profiler_streams.cpp`:49
- 反証の側の判定: confirmed、重さ minor

**Claim.** Brief §4 asks for a decoded line in the event log. LogEntryText is called only from tests. Both UI event-log panels still print the raw 'id / slot / detail' row with LogKindName or LogEntryKindName (tool/ui/src/profiler_view.cpp:106-108 and 325-329), so an author never sees the decoded line. LogEntryText also uses a fixed 160-byte buffer: a long device name plus several flags cuts the text mid-word. handleSlot 0 always shows 'built-in', but types.h:583 defines profile 0 for both SOURCE_NONE (mode off) and BUILTIN, and the event does not carry the source. The brief's 'spatial mode, stage' fields are not on the wire (livelink-protocol.md §9.6, runtime.cpp:529), and commit 991105a drops them without saying so.

**Evidence.** Searching for LogEntryText outside tool/test finds only profiler_streams.cpp:48 and the header. Run: ReviewLive.EventLogLongLine printed 'len 159: output profile  profile 0a1b2c3d  device bluetoothHeadphones/bluetooth/stereo/2ch  flags device preview, transitioning, binaural fallback, manual profile not f' and 'profile 0 line: output profile  profile built-in ...'. Unknown kinds are kept: LogFilter::Matches (profiler_streams.cpp:32-41) passes any non-command kind as an event, and the repo test covers 'event 999'.

**Reproduction.** Run /home/user/sonus-refute/scratch/wp11/review-live/bin/h_live (ReviewLive.EventLogLongLine).

**Suggested fix.** Use LogEntryText (prefixed with clockSample) in both profiler_view.cpp log rows. Build the line with std::string instead of char[160]. Print 'profile 0' or 'none/built-in' instead of 'built-in'. Note in the report or brief that spatial and stage cannot be decoded from the protocol.

**Verifier (corrected claim).** Every part of the claim holds. Three details need tightening.

1. **Not in the UI.** `LogEntryText` (tool/src/profiler_streams.cpp:48) is called only from tool/test/output_profile_editor_test.cpp:917-929. Both Tela event-log panels print the raw row "clock kind id slot detail": tool/ui/src/profiler_view.cpp:106-108 (`LogKindName`) and :326-329 (`LogEntryKindName`). WP-11 did not change profiler_view.cpp, so an author never sees the decoded line. The commit message of 991105a still says the event log now decodes the switch. One caveat on blame: the brief's owned-file list names only profiler_streams.cpp "for the decoded line" and does not list profiler_view.cpp. The gap therefore partly comes from the brief's file allocation, but brief §4's goal of a decoded line in the event log is not delivered and the gap is not reported.

2. **Cut at 159 characters.** The fixed `char b[160]` (profiler_streams.cpp:49) cuts the line safely through snprintf. This only happens when 4 or more flags are set at once. No combination with 3 or fewer flags is cut. The reviewer's case can occur in a running game: device preview (LIVE_OVERRIDE), TRANSITIONING, a forced profile id the bank lacks (MANUAL_NOT_FOUND, via `wanted_ = liveProfile` at output_profile_select.cpp:119), and a built-in binaural selection on a game with no binaural path (BINAURAL_FALLBACK, :172-177).

3. **Mode-off profile 0 shown as "built-in".** handleSlot 0 always prints "profile built-in" (profiler_streams.cpp:74). Under mode OFF (source NONE, profile 0, types.h:566/583), core posts one OutputProfile event per Switch and per Restate, and in mode OFF every device report triggers a Restate (core/src/output_profile.cpp:384-409, :207-214). Those events reach the tool as "profile built-in". Correction: the core's notify record does carry the source (`detail` = r.source, output_profile.cpp:147-148). The livelink wire entry drops it, because LiveRuntime::OnEvent forwards only a / object / b (livelink/src/runtime.cpp:529).

4. **Spatial mode and stage are missing.** They sit in the record's `c` (output_profile.cpp:153-154), which is not forwarded either, so the line cannot show the brief's spatial mode and stage. The package may not touch livelink/, so this omission is forced. The 991105a commit message lists only "profile id, device, flags" and does not say why. reports/WP-11.md does not exist yet, so "without saying so" applies to the commit message only.

Unknown kinds are kept: `LogFilter::Matches` treats any non-command, non-end kind as an event, and the test checks the raw "event 999" line.

**Verifier (evidence).** **Code reads (worktree bf53967):**
- `grep -rn LogEntryText` over .cpp/.hpp finds only profiler_streams.cpp:48/73/79, the header profiler_streams.hpp:103 and output_profile_editor_test.cpp:917/923/929.
- profiler_view.cpp:106-108 and :326-329 format `id %s slot %u detail %u` with `LogKindName` / `LogEntryKindName`.
- `git diff 3044ea4 bf53967 --stat -- tool/ui/src/profiler_view.cpp` is empty.
- runtime.cpp:529: `PushLog(rec.type, rec.a, static_cast<std::uint32_t>(rec.object), problem ? rec.detail : rec.b);`
- core_util.cpp:10 `PostEvent(..., std::uint16_t detail, std::uint32_t b)`, and output_profile.cpp:147-148 passes source as detail and PackOutputDevice as b.

**Reviewer's binary, re-run** (`/home/user/sonus-refute/scratch/wp11/review-live/bin/h_live --filter EventLogLongLine`):
```
len 159: output profile  profile 0a1b2c3d  device bluetoothHeadphones/bluetooth/stereo/2ch  flags device preview, transitioning, binaural fallback, manual profile not f
profile 0 line: output profile  profile built-in ...
```

**My own harness** (/home/user/sonus-refute/scratch/wp11/verify-live/h_verify.cpp, compiled with the test's flags and linked against build/ libs). It uses a real in-process game (tooltest::LiveRig plus a tool Session) and calls core System::SetOutputDevice / SetOutputProfileMode:
```
state after AUTO+headphones: mode 0 source 1 profile 00000000
state after mode OFF: mode 2 source 0 profile 00000000
state after OFF+hdmi: mode 2 source 0 profile 00000000
wire: id(flags)=00000020 slot=00000000 detail=02020004  -> output profile  profile built-in  device headphones/unknown/stereo/2ch  flags transitioning
wire: id(flags)=00000020 slot=00000000 detail=02020004  -> output profile  profile built-in  device headphones/unknown/stereo/2ch  flags transitioning
wire: id(flags)=00000000 slot=00000000 detail=02020007  -> output profile  profile built-in  device hdmi/unknown/stereo/2ch  flags -
```
The built-in switch and the mode-OFF switch produce byte-identical lines, and the mode-OFF device report is also labelled "built-in". With all 7 flags set the line is cut at 159 characters, ending "... surround, surround fa".

**Enumeration** (/home/user/sonus-refute/scratch/wp11/verify-live/enum.cpp) over all 18 kinds × 14 transports × 7 layouts × 128 flag sets, excluding both surround flags together:
```
combos 169344, at the 159 cap 24459; with <=3 flags: 0 of 102312
```

Not run: tool/ui, which cannot be built here (no Tela).

**Verifier (fixAdvice).** Smallest correct fix:

1. **profiler_streams.cpp `LogEntryText`:** build the line in a `std::string` (appending with `+=`) instead of `char b[160]` with `snprintf`. Print handleSlot 0 as something like "profile none/built-in" or "profile 0 (no bank profile)", because the wire entry cannot tell mode OFF from BUILTIN. Update the expectation at output_profile_editor_test.cpp:923 and add a case with 4 or more flags.

2. **The UI rows:** in tool/ui/src/profiler_view.cpp:104-108 and :325-329, replace the raw `id/slot/detail` format with the clock sample followed by `LogEntryText(e)`, built in a `std::string`, since those rows are also 160-byte buffers. This is a two-line thin-view change, but profiler_view.cpp is outside WP-11's owned files. Either get the owner's OK to add it to the unbuilt UI commit, or state in reports/WP-11.md that the decoded line is not yet shown in the UI.

3. **The report:** note in reports/WP-11.md (or the brief) that spatial mode, stage and source cannot be decoded. LiveRuntime::OnEvent (runtime.cpp:529) forwards only a / object low 32 bits / b, and livelink/ is a must-not-touch area for this package. If they are wanted, that is a livelink change for another package.

### 指摘 live-5: With the app's wiring, a target switch from Game to Preview can let the delayed game release cancel the new preview

- 重さ（指摘した側）: minor
- 場所: `tool/src/preview.cpp`:212
- 反証の側の判定: confirmed、重さ minor

**Claim.** In the app, both destinations are the same core: the session connects to engine->connector() (main.cpp:67) and the router binds the same engine (main.cpp:84-86). SetTarget releases the old Game preview through the asynchronous live link and does not wait for the Ack. PreviewEngine::SetOutputDevice records its override at once from the UI thread. If the new preview is set before core has applied the game's release, the release lands afterwards and removes it, while the router reports devicePreviewActive() = true. ReleaseForDisconnect waits for the Ack; SetTarget does not.

**Evidence.** Run: ReviewLive.TargetSwitchRace. With gaps 0, 1 (50 ms without rendering) and 2 (50 quick frames), the output was 'router active 1; engine kind 0 live 0 profile b8297e9a', so the preview was lost. With gaps 3 (50 ms plus 50 frames) and 4, the output was 'kind 7 live 1 profile 020ad013', so it was kept. The window is a few milliseconds plus one block, so it is reachable from code and hard to hit by hand.

**Reproduction.** Run /home/user/sonus-refute/scratch/wp11/review-live/bin/h_live (ReviewLive.TargetSwitchRace).

**Suggested fix.** In SetTarget, when the old target is Game, wait briefly for the release Ack (as ReleaseForDisconnect does). Alternatively, re-check the Preview state after the set and re-issue it.

**Verifier (corrected claim).** The race is real, but the finding needs three corrections. (1) In the tool core, with the app's wiring, AuditionRouter::SetTarget(Game -> Preview) followed within about 10 ms (or in the same UI frame) by SetOutputDevice on the Preview target loses the new preview, and devicePreviewActive() stays true. Why: tool/app/main.cpp:67 connects the session to engine->connector(), and main.cpp:84-86 binds the same engine, so Game and Preview are one core. Core applies the producers' arenas in index order in each block (core/src/sys_apply.cpp:1294-1310): the owner thread is producer 0, so the UI's set is applied before the live-link server's arena. A release with enable = 0 is matched by kind only and clears the single OutputDevice slot (sys_apply.cpp:1015-1027; LiveRuntime::Admit at livelink/src/runtime.cpp:341-366 lets it through because the session is current). So the asynchronous release from SetTarget (preview.cpp:212-223 -> 282-288) removes the set whenever it is applied in the same block as the set or a later one. (2) The missing step is not the Ack. The server acks OverrideOutput as soon as it has recorded the command (server.cpp:684-687; OverrideOutput is not a tracked command), and its loop sends (PumpSend) before it calls Flush (server.cpp:1180-1184). Waiting for the Ack, as ReleaseForDisconnect does, therefore does not close the race. (3) The shipped UI cannot hit it: the target toggle is on the Spatial screen (spatial_view.cpp:254-257) and "Preview device" is on the Buses screen, tab 4 (output_profiles_view.cpp:262). At least two navigation clicks lie between them, which takes far longer than the 3-10 ms window. The tab's state line reads the engine's core directly (preview.cpp:371), so it shows the truth; only the Release button stays enabled. The defect therefore sits in the public router API: a caller that switches and then sets at once loses the preview.

**Verifier (evidence).** The statements were checked against the code. main.cpp:67 and 84-86 are as described. SetTarget (preview.cpp:212-223) calls ReleaseOutputDevice, which sends c->OverrideOutput(enable=0) and does not wait. PreviewEngine::SetOutputDevice (preview_engine.cpp:233-248) calls RecordLive on the owner producer. The order of application (sys_apply.cpp:1294) and the slot matched by kind only (sys_apply.cpp:1015-1027) are as derived in the corrected claim.

Runs:
- Reviewer's binary, 3 times: `/home/user/sonus-refute/scratch/wp11/review-live/bin/h_live --filter TargetSwitchRace`. Gaps 0 and 1 lost the preview every time ('router active 1; engine kind 0 live 0'). Gap 2 lost it in 2 of 3 runs. Gaps 3 and 4 kept it ('kind 7 live 1').
- My own harness, independent of the reviewer's: /home/user/sonus-refute/scratch/wp11/verify-live/v_race.cpp, binary bin/v_race, built with the same libraries, log in run_all.log.
  - Manual mode, SetTarget as written: preview lost, router active 1.
  - Manual mode, release on Game + Ack received (res 0) + switch + set: still lost ('acked 1 res 0; router active 1; core kind 0 live 0').
  - Manual mode, the same plus one rendered block before the set: kept.
  - Silent mode (real time, like the app's --preview), with the app's frame loop (Pump, Poll, Tick, 16 ms frames):
    - Set in the same frame as the switch: lost 6/6.
    - 1, 2 or 4 frames in between: lost 0/6 each.
  - Silent mode, delay in wall-clock ms with no frame in between:
    - 0 ms: 8/8 lost (two runs).
    - 1 ms: 8/8 lost (two runs).
    - 3 ms: 8/8 and 7/8 lost.
    - 6 ms: 2/8 and 4/8 lost.
    - 10 ms: 0/8 and 1/8 lost.
    - 16 ms: 0/8 lost.
  - Silent mode, the reviewer's fix (WaitAck, then switch and set): lost 10/12 and 12/12, mean wait 2-3 ms.
  - Silent mode, waiting until a QueryOutput/WaitOutputState answer shows no LIVE_OVERRIDE, then switch and set: lost 0/12 (twice), mean wait 7-9 ms.

**Verifier (fixAdvice).** Do not rely on the Ack: it is sent once the server has recorded the release, not once core has applied it, and it does not fix the race (12/12 lost in my runs). The smallest correct fix is in AuditionRouter::SetTarget (preview.cpp:212). When the old output target is Game and the release was sent, wait (bounded, e.g. 250 ms like ReleaseForDisconnect) until the game confirms it: loop c->QueryOutput(false) + c->WaitOutputState(seq, ...) until SND_OUTPUT_PROFILE_FLAG_LIVE_OVERRIDE is clear. Only then return or allow the Preview set. Alternatively, SetOutputDevice on the Preview target can refuse or delay while a Game release is still unconfirmed (refreshLeft_ != 0 && !expectActive_). Add a router test: switch Game -> Preview and set at once, against the engine's own connector in Silent mode. The test should check that the core keeps LIVE_OVERRIDE with the new kind and that devicePreviewActive() matches the core. Re-issuing the set after a check, the reviewer's other idea, also works but is weaker: it needs a later check of the engine's state, which the router's Tick does not do for the Preview target. No change to the shipped UI is needed, because it cannot hit the window.

### 指摘 live-6: 7 of 19 single-line mutants survive the WP-11 tests (OPRF flags drift on both sides, state refresh after Release, feature row, TRANSITIONING)

- 重さ（指摘した側）: minor
- 場所: `tool/test/output_profile_editor_test.cpp`:552
- 反証の側の判定: partially-confirmed、重さ minor

**Claim.** LiveColumnsMirrorCoresEditRules skips every column the built bank lacks (`!v.HasColumn`). OPRF flags is always omitted (all rows hold 0), so tool/core drift on flags is never compared; the test even asserts oprf == 12. No member writes flags today, so there is no user effect now, but the 'test that fails on drift' does not cover that column. Other survivors show behaviour no test pins down: no refresh of the cached state after Release, the 1.2 feature-table row, and Tick's TRANSITIONING condition.

**Evidence.** Run with mutate.py (each mutant compiled from the worktree source with the library's flags, linked ahead of the prebuilt archives into the 5 tool test binaries). Results are in mut_results_1.txt and mut_results_2.txt. SURVIVED: M2 (OPRF_flags removed from the tool's kU32Live), M16 (OPRF_flags removed from core kU32Rules), M5 (no Refresh after Release; passes only because the earlier set's refresh was still running at preview.cpp:353-366), M9 (feature row peerMinor_ >= 1u, live_sync.cpp:1274), M10 (Tick ignores TRANSITIONING, preview.cpp:360), M4 (equivalent: Supports() already needs minor 2, client.cpp:685), M11 (equivalent while the release succeeds, because ReleaseOutputDevice clears outputActive_). KILLED: M1, M3, M6, M7, M8, M12, M13, M14, M15 (core drops priority, caught by the mirror test), M17, M18, M19.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp11/review-live && python3 mutate.py M2 M5 M9 M10 M16

**Suggested fix.** In the mirror test, add one profile with a non-zero flags value (or probe the column through a bank that has it), or compare the two tables directly. Add tests that: check the cached state right after Release when the earlier refresh has finished; check LiveSync's feature table with a minor 1 peer; check that the state line does not settle while TRANSITIONING is set; and switch target while the game is gone.

**Verifier (corrected claim).** The WP-11 tests leave five behaviours unpinned. None of them is a code defect. (1) LiveColumnsMirrorCoresEditRules (tool/test/output_profile_editor_test.cpp:553) skips every column the built bank lacks. The build tool never writes OPRF.flags, so the tool's kU32Live entry for flags (tool/src/doc_build.cpp:86) is never compared with core's rule. Dropping it from the tool (M2) passes every test. The test is also narrower than the finding says: of the 23 U32 entries in kU32Live, only the 8 OPRF ones bar flags are compared as live. flags and all 14 entries from before WP-11 are absent from the test bank. The finding says the drift goes unseen "on both sides", which is wrong for core: dropping flags from core's kU32Rules (M16) passes the tool tests but fails livelink_indep_v12_columns_test and livelink_indep_v12_cells_test. Only drift on the tool's side escapes the suite, and it has no effect today, because no member maps to flags and doc_build.cpp:194 also requires the column. (2) Nothing pins the refresh after Release (preview.cpp:286). The existing test passes without it only because, at release, the earlier set's refresh is still running. (3) The device-preview row of the feature table (live_sync.cpp:1274) is only checked on an offline LiveSync (peer minor 0), never with a minor-1 peer. (4) Nothing pins Tick's TRANSITIONING condition (preview.cpp:359), although preview.hpp:198-201 documents "until the answer shows the command applied and no transition". (5) SetTarget's `outputActive_ = false` matters only when the game is gone, and no test switches target in that case. M4 is equivalent: Supports(OverrideOutput) already needs minor 2.

**Verifier (evidence).** The file paths below are under /home/user/sonus-refute/scratch/wp11/verify-live/. My own driver (mut.py) compiles each mutant with the exact command from compile_commands.json and links it ahead of the prebuilt archives with ninja's own link command. The tests run from a scratch cwd, and the worktree is untouched (git status is clean).
- Control mutant C1 (drops OPRF_kindMask from the tool) fails EveryMemberIsALiveCellOfTheProfileRow and LiveColumnsMirrorCoresEditRules. This shows the mutated object really replaces the archive member.
- Results on tool_output_profile_editor_test (res_oprf.txt): BASE passes, M1 is killed, M2 survives, M16 survives.
- res_all.txt (all 39 tool test binaries, defect and hang binaries excluded): BASE passes all 39, and M5 survives all 39.
- The same all-binaries run of M9, M10, M2, M16 and M11 had not finished when I had to report. For those mutants, survival rests on the reviewer's 5-binary run and on my editor-test run (M2, M16): not run against all 39 binaries.
- M16 against the core tests (link_ll.py): livelink_indep_v12_columns_test fails IndepV12Columns.EveryColumnAloneReselects, and livelink_indep_v12_cells_test fails IndepV12Cells.WhichCellsAcceptWhichValues. BASE passes both.
- Harness h_verify.cpp is the test file plus VerifyLive tests, linked with BASE and with each mutant:
  - MirrorLoopColumns prints `OPRF col 12 OPRF.flags hasColumn 0 toolLive 1`. It also lists the U32 columns the tool calls live that the loop never compares: EVNT maxInstances and virtualReturn, TRAK layerParam, CLIP switchValue, ACTN target, SEND preFader, PARM scopeMask, CURV input, VLGR maxVoices and stealMode, MPLS mode and loopCount, MPLE repeat, MSTG overlap, OPRF flags.
  - output_profile_emit.cpp:260-271 never writes flags.
  - ExistingSequenceRefreshStillRunningAtRelease: at the moment the existing test releases, the cached state has TRANSITIONING=1 in 5 of 5 repetitions, so Tick is still asking.
  - ReleaseAfterTheSetsRefreshFinished: BASE gives `after release: cached live 0`. M5 gives `cached live 1; game core live 0` and the test fails.
  - StateLineDoesNotSettleWhileTransitioning (a profile with a 1000 ms transition): BASE ends with transitioning 0. M10 ends with `final cached ... transitioning 1; game core transitioning 0` and the test fails.
  - FeatureRowWithAMinor1Peer: BASE gives `available 0`. M9 gives `available 1 reason 'device preview needs a live link 1.2 game'` and the test fails.
  - TargetSwitchWhileTheGameIsGone: BASE gives devicePreviewActive 0. M11 gives 1 and the test fails.
  - BASE passed the harness 3 of 3 times under setpriv -sys_nice and taskset -c 0.
- M4 is equivalent by derivation: client.cpp:685 has Supports = MinorOf(type) <= PeerMinor(), and livelink_protocol.hpp:581-582 sets MinorOf(OverrideOutput) = 2.
- Small corrections to the reviewer's line numbers: the HasColumn skip is at :553 (not :552), the oprf==12 check is at :572, and TRANSITIONING is at preview.cpp:359 (not :360).
- The finding's results files have no M1 line. M1 is killed in my run.

**Verifier (fixAdvice).** Only tests need to change.
(a) Mirror test: compare the OPRF columns on a hand-made bank that holds every OPRF column, flags included. The livelink v12 fixture builders already write flags (livelink/test/livelink_v12_common.hpp:123), and tool tests already include livelink/test headers. Load that bank into the engine and run the same loop over OPRF. Optionally do the same for the other live U32 columns, or remove the claim of a full mirror from the test's comment.
(b) In DevicePreviewOnTheGameOverridesAndReleases, before calling Release, wait until the router stops asking: no new OutputState for N frames (Sequences().outputStates stays the same). Then check that the cached LIVE_OVERRIDE clears.
(c) In DevicePreviewNeedsALiveLink12Game, open the Connection through sync.Prepare(d) and Tick the LiveSync, then check the device-preview row against the minor-1 peer instead of an offline LiveSync.
(d) Add a profile with a long transitionMs. Once the router stops asking, the cached state must not have TRANSITIONING set.
(e) Set a device on the game, call conn.Close(), then SetTarget(Preview). devicePreviewActive() must be false.
The harness tests in /home/user/sonus-refute/scratch/wp11/verify-live/h_verify.cpp (VerifyLive.*) already implement (b) to (e); each one passes on the unchanged code and fails on its mutant.

## 観点: replay（再生の設定、バグ報告の設定の文、記録の説明、再生ホストの落ち着き、既存テストの変更、Praesidium の単位）

### 確かめて問題が無かったこと

All checks were run unless marked otherwise. Worktree /home/user/sonus-refute/wt/wp11 is unchanged: HEAD bf5396774da4eb6bf71af4a34446c9023ab40df8, git status clean. The scratch base worktree (3044ea4) has been removed.

(1) Replay config
- ReplayConfigFor calls ApplyRecordedOutputConfig (recording_report.cpp:344). A recording with no Output record gets OFF/0.
- Mid-run matrix, mode {AUTO, MANUAL kind, MANUAL profile, OFF} × voices {0, 3} × device {none, headphones, 5.1 HDMI}, with OPRF rows (h/matrix_test.cpp ReplayMatrix): all 24 reproduce the recorded audio with the derived config. With the plain config, 48/48 replays are flagged kReplayOutputConfig.
- From creation, replays differ from the recorded audio only through kReplayBankChanges (banks register during the recording), which is by design.
- -0 and subnormal transitions keep their bits end to end (SignedZeroTransitionThroughTool). MXCSR is unchanged after a replay.
- Text() decodes modeWord and device fields correctly against commands.hpp (OutputModeReserved, PackOutputDevice).

(2) Settle step
- It waits for the published state to leave TRANSITIONING, bounded at 11 s worth of blocks.
- Transitions of 10 s, 9999.99 ms and 0 settle and reproduce. A project with no row for the device produces no transition and no extra blocks.
- 3044ea4 vs head on saved recordings: projects without profiles and old recordings (no Output record) replay bit-identically (h/base.txt vs h/head.txt). p2_mid_none_old differs on purpose: OFF at head vs AUTO at 3044ea4.

(3) Config text
- ConfigText and ParseConfigLine cover every X-macro list, including S3_VOICE_FX, S3_SPATIAL and TOP_1_3 (cfg_test.cpp).
- 10^4 seeded random configs round-trip with 0 failures, every tenth also through MakeBugReport → WriteBugReport → ReadBugReport.
- Special floats keep their bits: -0, subnormals, FLT_MIN, 0.1f, 1/3, 16777218.
- The new names refuse exactly what the old names refuse: signs, spaces, hex overflow, nan/inf, 1e39.
- A report written by 3044ea4 reads at head with defaults for the missing lines; an older tool refuses a head report with 'bad config line: config.max_voice_effects = 4'. The plan decided both (WP-11 §4b), and the header notes it (recording_report.hpp:111-112).

(4) Changed tests
- The runtime_compare_test for→while loop rewrite gives identical values: 176 float / 292 double values under gcc -O0/-O2 and clang -O2 (h/loops.cpp).
- live_sync_test:327-328 now expects device preview to be supported, matching live_sync.cpp. indep_s7_live_sync_test has no SNPV check left.
- The replay_test refused-value whitelist was extended correctly with doppler_factor and speed_of_sound.

(5) Bookkeeping
- No Must-NOT-touch paths in the package.
- praesidium.json: no duplicate or dropped units; 213b8b8 only reorders; the Tela packages are right (checked with praes.py).

(6) Mutations: 21 of 25 killed (see finding 3).

Dropped as not defects (4):
- ±FLT_MAX ('3.40282347e+38') is refused by ParseF32 (line 66). This is pre-existing, and create.cpp:55/67-68 refuses such values anyway.
- Subnormals parse as 0 when the parsing thread has FTZ/DAZ set. This depends on thread state and is niche.
- An older tool refusing a new report was decided by the plan.
- ReproducesRecordedRun cannot hold from creation because of kReplayBankChanges, which is by design.

### 確かめていないこと

- Not run: Praesidium itself (only the units were checked, with praes.py); Tela UI (not built); my harnesses under ASan, TSan or clang.
- Mutations were run only against the tests whose binaries link the mutated library (ctest subsets of 16-36 tests), not the full suite.
- A bug report written by a real 3044ea4 UI session was simulated with the linked 3044ea4 tool libraries (cmp_base), not taken from a real session.
- The settle timeout path (SND_ERR_NOT_READY) cannot be reached with the real core, which caps transitions at 10 s. It was not exercised except by mutation.
- Findings: 4 reported, 4 candidates dropped (listed under checkedAndFine).
- Memory: nothing new worth saving; the memory index had no notes bearing on this task.

### 指摘 replay-1: Bug reports written by the 3044ea4 tool replay at head with the default profile config, not the four values their recording carries, and the result is either silent or an unexplained digest mismatch

- 重さ（指摘した側）: minor
- 場所: `tool/src/recording_report.cpp`:673
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** ReadBugReport starts from snd_config_init (line 673) and only overrides members that have a config line. The 3044ea4 ConfigText wrote no 1.3 lines, so at head an old report's config holds AUTO / 16 / PINNA / 250 even when its recording.snrec has an Output record with other values. ReplayBugReport (replay_host.cpp:293-296) then replays with rep.config as it is. Two things follow. (a) The replay does not reproduce the recorded run (FINAL F5), although the right values are in the report. (b) The user is not told: kReplayOutputConfig is set, but CompareRuns lists ConditionReasons only when bit identity is not expected (recording_report.cpp:392-395). The reason line this WP added at 362-364 therefore never appears in ReplayComparison::Text, and CheckExpectation reports only 'output digest X, expected Y' (line 589). The plan (WP-11 §4b, line 138) accepts 'defaults, as today' for reports from older tools. That is right for pre-1.3 recordings, but it contradicts F5 when the report's own recording holds the recorded values.

**Evidence.** Harness /home/user/sonus-refute/scratch/wp11/review-replay/h/cmp.cpp. cmp_base is linked against the 3044ea4 tool libraries and cmp_head against head. Recordings were made at head with output_profile_mode OFF, 3 voices, BASIC, 40 ms. Production path (callers pass config=nullptr, replay_service.cpp:20 and sonus_replay.cpp:144), report written by cmp_base and read and replayed by cmp_head:
- nd_p1_mid_hp: 'read: 1 known=0 | mode=0(def 0) tr=250 voices=16' / 'replay: ok=1 cond=0x804 expectation ok=1' / 'bit identity: expected and holds' / 'verdict: OK'. kReplayOutputConfig is set and the text says nothing.
- nd_p2_mid_none: cond=0x804, 'expectation ok=0', 'exp: output digest 86b3d33047e370b1, expected 46d8e9fa849cf1ed', and still 'verdict: OK', with no reason given.
The same recordings in head-written reports read back as 'mode=2 tr=40 voices=3 q=0', 'cond=0x4' and 'expectation ok=1'. With config known (cmp_base writereport ... nd) the result is the same: cond=0x804, and for nd_p2_mid_none the expectation fails.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp11/review-replay/h; ./cmp_head record2 recs; ./cmp_base writereport recs nd_p2_mid_none reps/bd_x derived; ./cmp_head readreport recs nd_p2_mid_none reps/bd_x (the binaries are already built; rebuilding cmp_base needs a 3044ea4 checkout, see build_cmp.sh)

**Suggested fix.** In ReadBugReport, after LoadRecording: when none of the four config.output_profile_* / max_binaural_voices / binaural_quality lines was present and the recording has an Output record, call ll::ApplyRecordedOutputConfig(&output, &r.config). Keep the defaults for pre-1.3 recordings, as the plan says. Independently, have CompareRuns (or ReplayBugReport) add a note for conditions & kReplayBreaksRecordedRun & ~kReplayBreaksBitExact, and have CheckExpectation name kReplayOutputConfig when the digest differs, so the reason added at 362-364 is visible.

**Verifier (corrected claim).** Narrower claim that holds: take a bug report whose report.txt has no output_profile_mode / max_binaural_voices / binaural_quality / output_profile_transition_ms lines but whose recording.snrec has an Output record with non-default values. At head, ReadBugReport (tool/src/recording_report.cpp:673) keeps the snd_config_init values (AUTO/16/PINNA/250), and ReplayBugReport (tool/preview/src/replay_host.cpp:293-296) replays with them. kReplayOutputConfig is set (cond 0x804). The replay can render different audio from a replay that uses the recorded values: for nd_p2_mid_none, digest 86b3d33047e370b1 at the defaults against 43ae4432232908b9 with the recorded OFF/3/BASIC/40. Even so, ReplayComparison::Text reports "bit identity: expected and holds ... verdict: OK", and neither it, CheckExpectation nor the UI's "Open and replay" output (replay_view.cpp:209-214) names the condition.

Parts that do not hold:
(1) Released tools cannot produce such a report. Only unreleased intermediate builds of this feature branch, between WP-10 and WP-11 (such as 3044ea4), or hand-edited reports can. The brief (§4b) explicitly decided "defaults, as today" for reports from older tools.
(2) The config does not cause the "unexplained digest mismatch" in nd_p2_mid_none. The 3044ea4 replay host is non-deterministic for that recording, so the expectation stored in the report is a random value. The suggested fix still fails that expectation.
(3) In nd_p1_mid_hp the default-config replay is bit-identical to the replay with the recorded values. Nothing sounds wrong there; only a condition goes unflagged.
(4) "The reason line never appears in ReplayComparison::Text" is overstated. CompareRuns lists every condition whenever bit identity is not expected, and CompareWithRecordedRun and CheckExpectation also list it. The reproduce-only conditions are absent from ReplayComparison by a design that predates this package (kReplayNoBegin and kReplayStateLost behave the same way).

**Verifier (evidence).** Code checked: recording_report.cpp:673 `snd_config_init(&r.config)`; :362-364 is the new reason; :392-395 lists ConditionReasons only when !bitExactExpected; :589 is the digest message; :458-461 is CompareWithRecordedRun, which does list kReplayBreaksRecordedRun reasons. replay_host.cpp:296 sets `o.config = rep.config`. The diff shows 3044ea4's ConfigText lacked SND_CONFIG_TOP_1_3. `git diff --stat 3044ea4 bf53967 -- core livelink contract buildtool` is empty, so the reviewer's cmp_base (the 3044ea4 tool and preview built against head's core and livelink) is a faithful 3044ea4 tool.

Reproduced in /home/user/sonus-refute/scratch/wp11/verify-replay with the reviewer's binaries:
- `cmp_head record2 recs`, then `cmp_base writereport recs nd_p2_mid_none reps/bd_nd_p2_mid_none derived`, then `cmp_head readreport ...` gives: read mode=0 tr=250 voices=16, `replay: ok=1 cond=0x804 expectation ok=0`, 'bit identity: expected and holds', 'verdict: OK', `exp: output digest 86b3d33047e370b1, expected 51ca224c1c7f388d`.
- nd_p1_mid_hp gives cond=0x804, expectation ok=1, verdict OK.

Cause of the mismatch: `cmp_base readreport` on its own report, run 3 times, gives `ok=0 ... bit identity: expected but DIFFERS`, and the digests are 67eb04ef.., 4dbb834d.., 08856e06... The 3044ea4 host does not reproduce its own expectation. Head returns 86b3d33047e370b1 on every run, including against the reviewer's report with expected 46d8e9fa... This fits the settle step that WP-11 added in replay_host.cpp:171-187.

Simulated fix: in a copy of each report I appended `config.output_profile_mode = 2`, `config.output_profile_transition_ms = 40`, `config.max_binaural_voices = 3` and `config.binaural_quality = 0`.
- nd_p2_mid_none: cond=0x4, expectation ok=0, `output digest 43ae4432232908b9, expected 51ca224c1c7f388d`. The mismatch remains.
- nd_p1_mid_hp: cond=0x4, ok=1.

Default config against recorded config (`cmp_head x recs nd_p1_mid_hp nd_p2_mid_none`):
- nd_p1: derived digest 43ae4432232908b9, and plain (defaults) also 43ae4432232908b9 (cond 0x804, identical output, lead=2; the start prologue applies the recorded mode).
- nd_p2: derived 43ae4432232908b9, plain 86b3d33047e370b1 (lead=0, different audio).

Reachability, read from the code, not run: main (979a121) is livelink protocol 1.1. Its RecordReader fails on kind 9 (979a121:livelink/src/record_format.cpp:220 UnknownKind), and DecodeRecording then refuses it (979a121:tool/src/recording_file.cpp:128 "unreadable records"). Every report-writing path at main loads the recording through LoadRecording:
- UI: replay_view.cpp:194 writes from profiler().loaded(), which is set only at profiler.cpp:247 after LoadRecording.
- CLI: sonus_replay.cpp:98.

So no released tool writes a report that holds an Output-carrying recording. At head, production MakeBugReport callers pass config=nullptr, so ReplayConfigFor copies the recorded values and ConfigText writes them. kReplayOutputConfig therefore cannot arise from any head-written report.

**Verifier (fixAdvice).** Nothing needs to change for WP-11. No released tool can write the affected kind of report, and the brief explicitly chose "defaults, as today" for reports from older tools.

If hardening is wanted, the smallest correct change is in ReplayBugReport (replay_host.cpp:293). When `a.info.conditions & ll::kReplayBreaksRecordedRun & ~ll::kReplayBreaksBitExact` is non-zero, append the ConditionReasons as "the replay may not reproduce the recorded run: ..." to the comparison's reasons, the way CompareWithRecordedRun does at :458-461. That surfaces kReplayOutputConfig, and the existing kReplayNoBegin and kReplayStateLost too, without changing the config the stored expectation was computed with.

Do not make CheckExpectation blame kReplayOutputConfig for a digest mismatch. In the reproduced case the mismatch comes from the 3044ea4 host's non-deterministic replay, and it persists with the recorded config.

Applying ll::ApplyRecordedOutputConfig in ReadBugReport when the 1.3 lines are absent is acceptable only if the report's digest expectation is then reported as computed under another config, rather than compared as if the config were the same.

### 指摘 replay-2: Settle step not documented in the replay host header; blocks lost to it are blamed on 'bank loading took longer'

- 重さ（指摘した側）: minor
- 場所: `tool/preview/include/snd/tool/preview/replay_host.hpp`:9
- 反証の側の判定: confirmed、重さ minor

**Claim.** replay_host.cpp:171-187 adds a step for mid-run recordings: after the banks load, render blocks until the output profile is not TRANSITIONING (bound 11 s, else SND_ERR_NOT_READY 'the output profile did not settle after loading the banks'). The header that describes the Replay sequence (replay_host.hpp:9-12) still reads 'the banks load first; then blocks are rendered until ... (the recorded block numbers are kept when bank loading took fewer blocks ...)'. It names neither the settle step nor the new failure. When the settle blocks push the replay past the recorded first block, blockNumbersKept becomes false, and CompareRuns (recording_report.cpp:400) reports 'the replay could not keep the recorded block numbers (bank loading took longer)', which names the wrong cause.

**Evidence.** p2_mid_hp (bank row 'Room' for the unknown device, 1000 ms) replayed with the derived config: kept=1 at 3044ea4 and kept=0 at head; digest and decisions are unchanged (/home/user/sonus-refute/scratch/wp11/review-replay/h/base.txt vs head.txt). The head comparison text of that report reads 'bit identity: expected and holds / - the replay could not keep the recorded block numbers (bank loading took longer) / verdict: OK'. The settle itself is what the brief asks for (b-implementer-WP-11.md:24). Only the documentation and the reason text are wrong.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp11/review-replay/h; ./cmp_head replay recs p2_mid_hp (and ./cmp_base for 3044ea4); ./cmp_head readreport recs p2_mid_hp reps/base_p2_mid_hp

**Suggested fix.** Add the settle step, its 11 s bound and the SND_ERR_NOT_READY failure to the header comment. Make the reason say 'bank loading or settling the output profile took longer'. Better: record whether settle blocks were rendered and name that cause when they were.

**Verifier (corrected claim).** The claim holds as stated. One addition: the reason text at tool/src/recording_report.cpp:400 was already partly wrong before this package. Since 0912e53e it also names "bank loading" when blockNumbersKept is false only because the gap to the first block is larger than maxAlignBlocks, and this package's own test, MidRunReplaySettlesTheProfileAfterLoadingTheBanks, takes that path with maxAlignBlocks=1. WP-11 (commit 991105a) added a third cause, the settle loop at tool/preview/src/replay_host.cpp:177-187. It did not update the header sequence at replay_host.hpp:9-13, did not document the new SND_ERR_NOT_READY failure (the ReplayRun::result comment at recording_report.hpp:122 is also stale: it says "Replayer::Create, bank loading"), and did not update the reason text. When the settle blocks push the replay past the recorded first block, the report blames bank loading. The verdict, digest and decisions are not affected.

**Verifier (evidence).** Code. `git diff 3044ea4 bf53967 -- tool/preview` shows that 991105a adds only replay_host.cpp:171-187: on a MidRun recording it steps until the published state is no longer TRANSITIONING, bounded by 11*rate/block+1 blocks, and otherwise fails with SND_ERR_NOT_READY "the output profile did not settle after loading the banks". `git blame` puts the header lines 9-13 and recording_report.cpp:399-400 in 0912e53e/d600b666, both before the package. Neither file was touched by WP-11. `grep -rni settle tool/preview/include tool/include/snd/tool/recording_report.hpp` and `grep NOT_READY` on the same headers find nothing.

Run (my own harness, /home/user/sonus-refute/scratch/wp11/verify-replay/split.cpp, built as split_head against /home/user/sonus-refute/wt/wp11/build head libs). It calls preview::ReplayTwice with the derived config, then copies the host's steps (RuntimeHost Replay hooks, LoadBank, the settle loop) and counts the blocks each step renders. On the reviewer's recording review-replay/h/recs/p2_mid_hp:
"Replay: ok=1 kept=0 repro=1 first=56 lead=2 digest=43ae4432232908b9"
"bit identity: expected and holds / - the replay could not keep the recorded block numbers (bank loading took longer) / verdict: OK"
"blocks: create=0 afterLoad=9 ... transitioning=1"
"settle blocks=188 afterSettle=197 firstBlock=56 lead=2 => keptWithoutSettle=1 keptWithSettle=0"
So bank loading took 9 blocks, which fits within the 54-block gap. The 188 settle blocks (1000 ms Room transition at 48 kHz / 256) are what lose the block numbers. Control recordings with no matching row (p1_mid_hp, np_mid_hp, p2_mid_none_old, nd_p2_mid_none) settle in 0 blocks and keep kept=1.

The reviewer's binaries reproduce the same result: `./cmp_head replay recs p2_mid_hp` prints kept=0 and `./cmp_base` (base tool code linked with head core) prints kept=1, with the same digest 43ae4432232908b9. `./cmp_head readreport recs p2_mid_hp reps/base_p2_mid_hp` prints the same misattributed reason under "verdict: OK".

The settle itself is required by b-implementer-WP-11.md:24, so it is not a defect. Severity is minor: this is documentation and diagnostic text only, and verdict, digest and decisions do not change.

**Verifier (fixAdvice).** Smallest correct fix, with no behaviour change:
(1) In tool/preview/include/snd/tool/preview/replay_host.hpp:9-13, add the step "for a mid-run recording, after the banks load, blocks are rendered until the published output-profile state is not TRANSITIONING (at most 11 s of blocks; otherwise the replay fails with SND_ERR_NOT_READY)". Say that these blocks count against keeping the block numbers. Update the ReplayRun::result comment at recording_report.hpp:122 to list the settle step as well.
(2) Make the reason at tool/src/recording_report.cpp:400 neutral and correct for all three causes, for example "the replay could not keep the recorded block numbers (loading the banks and settling the output profile took more blocks than the recording's start allows, or the start is beyond maxAlignBlocks)".
Optional: add a ReplayRun field, such as settleBlocks, so the reason can name the actual cause, and add a CompareRuns test that checks the text.

### 指摘 replay-3: Tests leave the settle bound, the timeout, the mid-run-only condition and the description's transition precision unchecked (4 of 25 mutations survive)

- 重さ（指摘した側）: minor
- 場所: `tool/preview/src/replay_host.cpp`:184
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** 25 single-line mutations were run against the built tests (the affected binaries relinked in scratch, ctest mirrored). 21 were killed: M01-M11, P01-P05, R01, R04, R05 and R07. Four survived the whole affected suite: R02b (the settle loop has no bound), R03 (the timeout breaks silently and the replay starts anyway), R06 (settle for every origin, from-creation included, which would change the start state of a from-creation replay), and M12 (Text() prints the transition with %.3g, so 9999.99 shows as 1e+04 and the bits are lost). The new from-creation test ReplayConfigCarriesTheRecordedOutputProfileConfig (OFF, headphones) is also weak: the replay with the plain default config produces the same audio, so only its conditions check shows that the derived config is used.

**Evidence.** /home/user/sonus-refute/scratch/wp11/review-replay/mut/results.txt: '[R03_silentTimeout] ... 100% tests passed, 0 tests failed out of 16', '[R06_settleAlways] ... 100% tests passed', '[M12_textTransitionPrecision] ... 100% tests passed, 0 tests failed out of 34'. For R02b (a (void)maxSettle version, because the first R02 did not compile under -Werror) see m/R02b_noBound/ctest.log: '100% tests passed, 0 tests failed out of 16'. The killing tests were tool_replay_test, tool_indep_s7_live_replay_test, tool_indep_s7_live_recheck_test and tool_output_profile_editor_test. The specs are in mut/specs/*.json.

**Reproduction.** cd /home/user/sonus-refute/scratch/wp11/review-replay/mut; python3 run_mutation.py R03_silentTimeout tool/preview/src/replay_host.cpp specs/R03_silentTimeout.json (likewise R02b_noBound, R06_settleAlways, M12_textTransitionPrecision)

**Suggested fix.** Add a from-creation replay whose bank row matches the replaying device, and check that its block numbers and audio match a replay without the settle step (kills R06). Add a Text() check with output_profile_transition_ms = 9999.99f (kills M12). With the real core the timeout cannot be reached, because transitions are capped at 10 s. Either reach it through a test seam (an injected profile-state query), or state in a comment that the bound is defensive and unreachable (R02b, R03).

**Verifier (corrected claim).** The four mutants do survive the affected suite (I reproduced this), but none of them shows wrong code or an untested behaviour that the brief requires.

- R02b and R03 are equivalent mutants. The timeout at tool/preview/src/replay_host.cpp:184 cannot be reached with the real core.
- M12 only changes the human-readable summary line (description.txt). The code prints the transition with %.9g, which is correct. The config text a replay actually uses is checked to the bit.
- R06 does change behaviour, but only for from-creation replays whose bank row matches the device. Those recordings always load their banks inside the recording (kReplayBankChanges), which puts them outside 2.5. Neither variant reproduces the recorded run there, and the spec defines no output for this case. The test the brief requires, a mid-run replay with a matching row (MidRunReplaySettlesTheProfileAfterLoadingTheBanks), exists and kills R01, R04, R05 and R07.
- The sub-claim that ReplayConfigCarriesTheRecordedOutputProfileConfig is weak is false. A replay with the plain config produces different audio, and the test's `recorded == a.output` check (replay_test.cpp:508) fails when the derived config is not used.

**Verifier (evidence).** I copied the reviewer's harness to /home/user/sonus-refute/scratch/wp11/verify-replay/mut. Its compile and link commands match `ninja -t commands`. Results are in mut/results.txt:
- base_rh: 100% of 16 pass.
- R01_noSettle: tool_replay_test fails (88%), so the harness works.
- R02b_noBound, R03_silentTimeout, R06_settleAlways: 100% of 16 pass.
- M12_textTransitionPrecision: 100% of 34 pass.
- M01_noHelper (ApplyRecordedOutputConfig removed): killed.

**R02b and R03 cannot be reached.** Derivation:
- core/src/output_profile.cpp:122 clamps every transition to at most 10 s.
- Lines 175 and 194 set transitionEnd = clock + frames.
- Lines 369-371 clear TRANSITIONING once clock >= transitionEnd.
- core/src/create.cpp:44-45 limits sample_rate to [8000, 384000] and block_size to [64, 1024]. So maxSettle (replay_host.cpp:179) = floor(11*sr/bf)+1, which is at least ceil(10*sr/bf)+7 blocks. The flag clears within ceil(10*sr/bf)+1 blocks.
- Nothing re-triggers the selection during the loop: the replayer is not started, output is Manual with no device change, and the banks are already loaded.
- The reviewer agrees ("With the real core the timeout cannot be reached"). Lines 175-176 already explain the bound.

**R06 changes reachable behaviour, but only where nothing is promised.** My probe is /home/user/sonus-refute/scratch/wp11/verify-replay/vr2/probe_test.cpp. It is built against the original preview archive and against the R06 archive, and both replay the same saved recording.
- From-creation, mode AUTO, Room row matching: derived-config digest ee7f84e5cb5f77f1 (original) vs a8f3c60ce55316e9 (R06).
- Plain-config replay of the OFF recording: 47551886642c6365 vs f172eaa3b98596e9.
- Derived-config replay of the OFF recording: unchanged (5412aa75442a3eb9 in both).
- In both variants the AUTO replay differs from the recorded audio in the tone block (block 50; maxAbs 0.054 original, 0.203 R06). Conditions are 0xa0 (kReplayBankChanges), reproduces=0, kept=0 and firstBlock=1 in both, so block numbers do not change.
- livelink-protocol.md section 7 table: a BankMap during the recording is not reloaded, which is outside 2.5.

**M12 is display only.** Text() goes into rep.summary, which is written to description.txt and read back as text (recording_report.cpp:644-653, 745); nothing parses it. In python, '%.9g' of 9999.99f gives 9999.99023 and '%.3g' gives 1e+04. The config that replays actually use is printed by EmitField with %.9g (line 103), and BugReportConfigKeepsTheStage3And13Members checks its bits (speed_of_sound 300.25).

**The weak-test sub-claim is false.** In one process, the derived vs plain replay of the OFF recording gave digests de1b3675585cbeb9 vs 037a035873f32855, with 512 differing samples (the tone block), maxAbs 0.0646. Running my M01 mutant `tool_replay_test --filter ReplayConfigCarries` fails replay_test.cpp:508 "recorded == a.output" as well as lines 488-491, 499, 503, 545 and 546.

**Verifier (fixAdvice).** No change is needed for correctness.

- **R02b and R03:** nothing to do. The bound is defensive, and replay_host.cpp:175-176 already states it is "the longest transition core makes (10 s) and one more second". Adding a test seam only to reach dead code is not justified.
- **M12 (optional, one line):** in ReplayConfigCarriesTheRecordedOutputProfileConfig, record with output_profile_transition_ms = 0.1f and check that Text() contains "transition 0.100000001 ms". This pins %.9g.
- **R06 (optional):** a comment next to the `if` saying that from-creation replays are deliberately not settled, because their banks load inside the recording (outside 2.5). Do not add the reviewer's suggested test that compares against a replay without the settle step. It would only test the code against itself, and its block-number part would not detect anything, since block numbers are the same under both variants.
- **Weak-test sub-claim:** nothing to fix.

For the main session: my scratch dir holds about 1.6 GB of relinked mutant binaries under /home/user/sonus-refute/scratch/wp11/verify-replay/mut/m. They are safe to delete; the safety check blocked my own cleanup. Files in /home/user/sonus-refute/scratch/wp11/verify-replay/ that are not under mut/ or vr2/ (build.sh, h, h.cpp, recs, reps, split*) were written by someone else using the same label. I did not touch them. I used no memory.

### 指摘 replay-4: DescribeRecording accepts a misplaced or duplicate Output record; the description and the derived bug-report config use the last one, while the replay refuses the recording

- 重さ（指摘した側）: minor
- 場所: `tool/src/recording_report.cpp`:246
- 反証の側の判定: partially-confirmed、重さ none

**Claim.** §9.4: Output appears once, after Begin and before the first Cell, Override or Arena; anywhere else the recording is SND_ERR_CORRUPT. The replayer enforces this (livelink/src/replayer.cpp:220-223). DescribeRecording (246-248) takes every Output record with no placement check, and the last one wins. A malformed recording therefore gets a normal 'output profiles: ...' line, and ReplayConfigFor or MakeBugReport derives its config from the second Output. The replay then fails with the generic 'the recording is malformed' (replay_host.cpp:144), which does not name the rule. The brief asks that 'the recording report and the replay host show and use these as the documents say'. The description does not validate Begin placement either, so this follows a pre-existing pattern and the impact is low.

**Evidence.** Harness /home/user/sonus-refute/scratch/wp11/review-replay/h/matrix_test.cpp, test MisplacedOutputRecord. A second Output (mode 0, voices 7) was inserted after an Arena. Result: the description shows the Output line normally with mode 0 and voices 7, ReplayConfigFor gives max_binaural_voices = 7, and Replay returns error -12 with 'the recording is malformed'.

**Reproduction.** /home/user/sonus-refute/scratch/wp11/review-replay/h/matrix_test --filter MisplacedOutputRecord (built by h/build.sh)

**Suggested fix.** In DescribeRecording, track sawBegin, the arena, cell and override counts and a second Output, as the replayer does. Mark the description malformed, with a note such as 'Output record out of place (§9.4)', and keep the first well-placed Output for ReplayConfigFor. Optionally map SND_ERR_CORRUPT from Replayer::Create to a message that names the rule that failed.

**Verifier (corrected claim).** The behaviour is real, but it is not a defect against the documents or the brief. DescribeRecording (tool/src/recording_report.cpp:246-248) reads every Output record and does not check where it sits. For a hand-made or corrupt recording with a duplicate Output, or an Output before Begin or after an Override or Arena, the description prints a normal "output profiles: ..." line, and when there are two the last one wins. ReplayConfigFor and MakeBugReport then build the config from that Output. Replay still refuses the recording with SND_ERR_CORRUPT ("the recording is malformed", replay_host.cpp:144). No replay produces a wrong result and no comparison says OK (the bug report gets replayed=0 and verdict MISMATCH).

Two parts of the finding are wrong or overstated:
(1) It says §9.4 makes such a recording SND_ERR_CORRUPT. §9.4 puts the rule on the replay only. It says explicitly that readers do not check the position of any kind and can read these orderings ("読み手はどの種別の位置も調べないので、これらの並びも読める", livelink-protocol.md:417-418). livelink/test/indep_v12_bits_test.cpp:236 MisplacedOutputIsCorruptButReadable tests exactly that.
(2) The brief §4b (WP-11-tool-output-profiles.md:126) prescribes this exact code: "handle kind == ll::kRecordOutput — d.hasOutput = true; d.output = item.output;". The sentence the finding quotes comes from the implementer prompt (b-implementer-WP-11.md:24), not from the brief. There the placement is "checked on replay", and the replay host does refuse as the documents say.

The evidence is also misdescribed. In the reviewer's harness the second Output (AUTO, 7 voices) was inserted right after the first Output, not after an Arena. The "after the first Arena" variant moves the original single Output.

**Verifier (evidence).** What I ran:
1. The reviewer's harness, `/home/user/sonus-refute/scratch/wp11/review-replay/h/matrix_test --filter MisplacedOutputRecord`. It reproduces as claimed. "Output twice (second differs)" gives hasOutput=1, cfgMode=0, voices=7, replay result=-12 'the recording is malformed', desc "config mode auto, binaural voices 7", and bug report replayed=0 with verdict MISMATCH. The Before-Begin, after-Override and after-first-Arena variants all describe normally and replay -12.
2. My own harness with hand-made streams and no game: /home/user/sonus-refute/scratch/wp11/verify-replay/h.cpp, built with /home/user/sonus-refute/scratch/wp11/verify-replay/build.sh against the prebuilt build/ libraries. Output:
   - Begin,Output(OFF,3): desc.voices=3, cfg.voices=3, Replayer::Create=0
   - Begin,Output(OFF,3),Output(AUTO,7): desc.voices=7, cfg.mode=0, cfg.voices=7, Create=-12
   - Output(AUTO,7),Begin: desc.voices=7, Create=-12
   - Begin,Override,Output(AUTO,7): desc.voices=7, Create=-12
   So the last Output wins in the description and in the config, and the replayer refuses.

Code checked:
- replayer.cpp:220-225 refuses when !sawBegin, haveOutput, arenas, startCells or startOverrides. It runs in pass 1 whatever applyStartState is, so every misplacement makes Replay fail and no wrong config can drive a successful replay.
- The same unchecked pattern for Begin, Cell and Override predates this package (git show 3044ea4:tool/src/recording_report.cpp). The replayer checks those (replayer.cpp:214, 229), the description does not.
- No document (FINAL.md F5/S13, brief §4b, livelink-protocol §9.4/9.5, implementer prompt :23-24) asks the tool's description to validate placement or to name the failed rule.
- The impact is diagnostic only, on input that a conforming runtime never writes (RecordStartState writes Output once, right after Begin).

**Verifier (fixAdvice).** No fix is needed for conformance: the documents and the brief are met. If better diagnostics are wanted, they are an optional nit. Re-implementing the replayer's placement checks in DescribeRecording, as the finding suggests, would put a second copy of the §9.4 rule in the tool (the implementer prompt says "No second copy of a rule"). The smallest acceptable improvement:
(a) In DescribeRecording, take only the first Output (`if (!d.hasOutput) { ... }`) and count any further ones. Text() then adds "N extra Output records (a replay refuses this recording, §9.4)". This needs no position logic.
(b) Optionally, add a note to the replay host's CORRUPT message pointing to the description. The Replayer does not expose which rule failed, so naming the rule there would need a new livelink API, which is out of this package's scope.
