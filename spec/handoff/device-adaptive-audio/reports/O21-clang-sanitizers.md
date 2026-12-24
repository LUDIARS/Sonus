# O21: the clang 18 sanitizer configurations (2026-12-23/24, account B)

Brief: `prompts/b-sanitizers-O21.md`. Tools: clang 18.1.3 with `libclang-rt-18-dev`, gcc 13.3.0, 4 cores, root container.
No product source changed (`git diff 979a121 -- jobs/src jobs/include tests/framework` is empty).

## 1. The three api tests

Reproduced at 7a5e5ab: all three stop with `stack-use-after-scope`, always in the callback, reading a local that the
test declared after the object that owns the audio system.

| Test | First report | Who calls the callback on the dead object |
| --- | --- | --- |
| `api_synth_test` | `api_synth_test.cpp:36`, `rec` in `NoTransportMeansMinusOne` | the audio thread, still rendering |
| `api_indep_synth_test` | `indep_synth_test.cpp:45`, `log` in `QuarterNotesInSixEightAtNinety` | `snd_destroy`: `PumpServices` runs the render-ahead job inline |
| `api_indep_host_output_test` | `indep_host_output_test.cpp:48`, `g` in `Defect_BoundedWaitThenBackToNormal` | `snd_destroy`, the same way |

What moved, declarations only:

- `Recorder rec` (6 test functions), `Log log` (6) and `Gate g` (1) now stand before `Rig` / `Host`.
- The memory of the user buffers (`ramp`, `ring`, and `mem` in 3 functions of `indep_synth_test.cpp`) moved for the same
  reason: the system holds a pointer to it until `snd_destroy`. The sanitizer had not reported these; this is from
  reading the code.

Checks (lines with `SND_CHECK*` / `SND_REQUIRE*`), 979a121 -> now, compared as sorted lists and identical:
`api_synth_test.cpp` 70 -> 70, `indep_synth_test.cpp` 85 -> 85, `indep_host_output_test.cpp` 60 -> 60.

## 2. `jobs_test`

### Cause: the test, not the job system

- The two accesses: the main thread's plain write at `job_contract_test.cpp:98` (constructing `std::vector<std::thread> ts`
  in `ContractConcurrentSubmitters`), and a worker's earlier `fetch_add(1, relaxed)` in `CountFn` (`:36`).
- The two objects: `ts`, and `Counting c` of `ContractNullCountersAndNestedSubmit`, whose function has returned. They
  share a stack address.
- That function runs four jobs. Three have a done counter: `MarkJobDone` decrements it with `acq_rel` and `WaitCounter`
  loads it with `acquire`, so they are ordered before the function goes on. The fourth has no done counter (the point of
  the test). The test waits for it by polling `c.runs`; the load is `seq_cst`, but the worker's `fetch_add` was
  `relaxed`, so it releases nothing. No happens-before path exists from that access to the end of the lifetime of `c`.
  By the language rules this is a real race in the test, not an artefact of the checker.

Evidence (scratch copies of the test, clang 18 thread sanitizer, `JobContract` tests, 10 runs each):

| Variant | Red runs | Reports |
| --- | --- | --- |
| test as at 979a121 | 10/10 | 33 |
| the job without a done counter uses its own, otherwise identical function | 10/10 | 32, all 32 name that function |
| that job is not submitted | 0/10 | 0 |
| fixed test | 0/10 | 0 |

### Fix

- That one job runs `CountReleaseFn`: `fetch_add(1, release)`. The polling `c.runs.load()` (`seq_cst`, so it acquires)
  that reads 4 synchronizes with it: the worker's last access to `c` happens before the function returns.
- The other jobs keep the relaxed `CountFn`.
- One check was added, `ContractCompletionOrdersTheJob`. A mutation showed why: with `MarkJobDone` changed to `relaxed`
  (scratch copy of the header only), the old test sometimes reported the lost order by accident (7 of 38 reports), and
  the test with only the first change never did (0/10 red). The new function lets 16 jobs write plain memory and reads
  it after the done counter reaches 0. With the mutation it is red in 10/10 runs (90 reports); without it, 0/10.

Checks: 23 -> 25 lines. All 23 old lines are unchanged; the 2 new ones are in the new function.

## 3. `cmake/SonusOptions.cmake`

For compiler ID `Clang`, not Apple, not Android, and `SND_SANITIZE` containing `thread`: `-shared-libsan` and an rpath to
the directory printed by `clang++ -print-runtime-dir`. If that directory does not exist, configuring stops and names the
package. `rt_hooks_new.cpp` and the realtime allocation hooks are untouched.

gcc unchanged: the same gcc thread-sanitizer build directory configured with the old and the new file gives byte-identical
`build.ninja`, `compile_commands.json` and list of 1281 commands (`cmp`). Link flags of all 359 links:
`-fsanitize=thread -fno-omit-frame-pointer` before and after. With clang the same 359 links also get
`-shared-libsan -Xlinker -rpath -Xlinker /usr/lib/llvm-18/lib/clang/18/lib/linux`.

`README.md`: what a clang user needs, after the sanitizer commands. `praesidium.json`: four units appended for the four
changed tests (agreed with the orchestrator), include directories taken from `compile_commands.json`.

## 4. Results

On cea2886, `ctest -j4`:

| Configuration | Last line of ctest |
| --- | --- |
| clang 18, address + undefined | `100% tests passed, 0 tests failed out of 362` |
| clang 18, thread | `100% tests passed, 0 tests failed out of 362` |
| gcc 13 Debug | `100% tests passed, 0 tests failed out of 362` |
| tool-core (gcc 13 Debug) | `100% tests passed, 0 tests failed out of 445` |
| gcc 13 address + undefined, gcc 13 thread | full build without warnings; the four changed binaries pass |
| clang 18 Release, gcc 13 Release | the four changed binaries built and pass; nothing else built |

Repetitions on cea2886, no failure in any:

| | `api_synth_test` | `api_indep_synth_test` | `api_indep_host_output_test` | `jobs_test` |
| --- | --- | --- | --- | --- |
| gcc Debug | 50 | 50 | 50 | 50 |
| clang address + undefined | 20 | 20 | 20 | 20 |
| clang thread | 20 | 20 | 20 | 20 |
| gcc thread | - | - | - | 20 |
| gcc Debug, CI condition (no CAP_SYS_NICE, one core) | 100 | 100 | 100 | 100 |

The repetitions ran two at a time (CI condition: four at a time, one per core), not strictly alone.

Praesidium (89ebdab, `--base 979a121`) on cea2886:

- Real run: `error`, `inspection incomplete: check repository files, limits and praesidium.json`; no
  `native.configuration-required`.
- Reference run without the Tela units: **not passed here**. Status `error`, 0 findings, 218 units; the four new units
  passed. One unit did not finish: `tool/test/output_profile_editor_test.cpp`, `terminated`, also in the earlier run on
  fbdb46c. This change does not touch that file. Probably the tool's per-process time limit on this container; not
  confirmed.
- Not analysed: `ios_audio_session.mm`, the three `platform/src/windows/wasapi_*.cpp`, `macos_devices.cpp`,
  `macos_device_watch.cpp`, `coreaudio_output_device.cpp`.

## 5. Failures seen in the first round (fbdb46c), none in the changed tests

| Configuration | Test | Line | Afterwards |
| --- | --- | --- | --- |
| clang address + undefined | `dsp_indep_s7d_test` | `indep_convolution_test.cpp:1253`, `middle.slot == a.slot + 1u && end.slot == middle.slot + 1u` | alone 6/6; same assertion as the `_scalar` entry in `STATUS.md` section 5 |
| clang thread | `core_parallel_test` | `core_parallel_test.cpp:149`, `late <= 3u`; no race report | alone 20/20. **Not on the list of load-sensitive tests**; unchanged since 979a121 |
| gcc Debug | `api_indep_final_fixes_test` | `indep_final_fixes_test.cpp:242` | race in the test, fixed by its owner in 794069d |
| gcc Debug | `physics_indep_bank` | `indep_bank_test.cpp:99` | known; alone 5/5 |

The causes of the `dsp_indep_s7d_test` and `core_parallel_test` failures were not investigated.

## 6. Not checked

Other clang versions, AppleClang, clang-cl, Android; tool-core under the sanitizers; the whole suites under gcc's
sanitizers, clang 18 Debug without a sanitizer, and both Releases beyond the four binaries; the four old tests in the
clang thread configuration at 979a121 itself (they were reproduced at 7a5e5ab, where they are unchanged from 979a121).

## 7. After the third narrow review (2026-12-24): S1 to S5

Section 1 above says that the user-buffer memory had to move "until `snd_destroy`". That is wrong for the two tests that
destroy their buffers (S3); it holds for the two functions of `indep_synth_test.cpp` that leave a buffer alive.

Check lines (`SND_CHECK*` / `SND_REQUIRE*`), 11fe712 -> now, compared as sorted lists and identical in every file:
`api_synth_test.cpp` 70, `indep_synth_test.cpp` 85, `indep_host_output_test.cpp` 60, `indep_device_test.cpp` 48,
`indep_output_profile_test.cpp` 527. Only declarations and comments changed.

- **S1** `indep_device_test.cpp`: `Gate gate` stands before the rig. The checks at `:297` and `:302`-`:304` are untouched.
- **S2** `indep_output_profile_test.cpp`, `StageEnergy`: `float g` stands before the rig.
- **S3** `ramp` / `ring` of `ApiSynth.UserBuffersPlayTheGameMemory` and `mem` of
  `IndepSynth.Defect_DestroyingAPlayingUserBufferEndsItsPlaybackAndReleasesIt` are back at their place of 11fe712, the
  added comments are gone.
- **S4** One wording: "before the rig: the callback may be called until snd_destroy returns" ("before the host" in
  `indep_host_output_test.cpp`). The two buffers that stay moved say that they are never destroyed.
- `praesidium.json`: one unit appended for `indep_device_test.cpp`, which had none; include directories from
  `compile_commands.json`.

Proofs, clang 18 (scratch copies for the forced and mutated variants):

| Case | Before | After |
| --- | --- | --- |
| S1, the single test, address + undefined, 8 at a time on 4 cores | 65 of 200 fail, all `stack-use-after-scope` on `gate` | 0 of 200 |
| S1, the whole binary, same load | 33 of 100 fail, same report | 0 of 100 |
| S1, the whole binary, thread sanitizer | not run | 0 of 20 |
| S2, one callback forced 12 ms late | 28 of 40 fail, `stack-use-after-scope` on `g` | 0 of 40 |

S3: the mutation makes the product read the first sample of every user buffer it was ever given, at the start of
`DestroyImpl`.

| Test | Sanitizer | Mutated, declaration before the rig | Mutated, declaration back | Not mutated, declaration back |
| --- | --- | --- | --- | --- |
| `UserBuffersPlayTheGameMemory` | address + undefined | 0 of 5 red | 5 of 5, `heap-use-after-free` | 0 of 20 |
| `UserBuffersPlayTheGameMemory` | thread | 0 of 5 red | 5 of 5, `heap-use-after-free` | 0 of 20 |
| `Defect_DestroyingAPlaying...` | address + undefined | 0 of 5 red | 5 of 5, `heap-use-after-free` | 0 of 20 |
| `Defect_DestroyingAPlaying...` | thread | 0 of 5 red | 5 of 5, `heap-use-after-free` | 0 of 20 |

### S5: the same shape in the other test directories (reported, not fixed)

How: a text scan of `core`, `source`, `livelink`, `tool`, `music`, `physics`, `io`, `jobs`, `codec`, `bank`, `dsp`,
`buildtool`, `platform` and `tests/integration` for locals declared after an object that owns threads or callbacks and
whose address is taken, then reading the candidates. A text scan can miss a case (an address that goes through a helper,
`.data()`, a type name the scan does not know), so this is a list of what was found, not a proof that there is no other.

**Can happen in a run that passes (1):**

- `jobs/test/adv_rt_workers_test.cpp:449`, `AdvRtWorkers.RealtimePriorityRequestReportsResult`: `ctx` (`:458`) is declared
  after `pool` (`:450`), the pool's deadline spin is 1 ms, and the test checks only `.chunks == 4`, not that no chunk was
  late. A worker held up inside its chunk for longer than that writes to `ctx` after it was freed. Natural runs under load
  (24 at a time): 0 of 3000, half of them without CAP_SYS_NICE. With a worker forced to stay 20 ms in its chunk (scratch
  copy): 20 of 20, `heap-use-after-free` in `OnceFn`. The file is unchanged since 979a121.

**Only after a check of the test has already failed** (a wait that timed out, an early return of `SND_REQUIRE`); from
reading, no sanitizer run was made for them:

- `jobs/test/adv_worker_pool_test.cpp`: `:84` (`gate`, `log`, `jobs`), `:135` (`c`, `done`, the cancel flags), `:207`
  (`chain`, `slots`, `nodes`), `:254` (`s`, `jobs`, `done`), `:343` (`gate`).
- `jobs/test/worker_pool_test.cpp`: `:56`, `:101`, `:117`, `:166`, `:190`, `:236` (gates, logs, counters after `pool`).
- `jobs/test/job_contract_test.cpp`: the locals of the `Contract*` functions, when a wait times out after 10 s.
- `jobs/test/adv_rt_workers_test.cpp`: `:183`, `:291`, `:336`; `jobs/test/rt_workers_test.cpp:140`;
  `jobs/test/rt_claim_steal_test.cpp:47`; `jobs/test/indep_d43_quiescent_test.cpp:109`.
- `io/test`: request, buffer and callback log after the scheduler: `io_adv_stress_test.cpp:405`, `:410`,
  `io_scheduler_edge_test.cpp:197`, `:796`, `:885`, `:907`, `:950`, `io_scheduler_test.cpp:440`,
  `default_file_system_test.cpp:199`.
- `livelink/test/indep_v12_reply_test.cpp:311`: `link` after the fixture that stops the server; the test stops the server
  itself at its end.
- `tests/integration/indep_livelink_transport_test.cpp:309`: `qa`, the server's allocator, after the fixture.

**Looked at and not the fault:** locals behind `snd_callbacks` / `SetCallbacks` and the physics observers (called only
inside `Update` or a call of the test, never by `snd_destroy`); `std::thread` lambdas (they capture what was declared
before the thread, and the test joins it); live taps (declared before the system); the hooks of the tool's `Session` (its
destructor does not call them).

### Results of this round (c93a439)

- gcc 13 Debug: `100% tests passed, 0 tests failed out of 362`.
- tool-core: `100% tests passed, 0 tests failed out of 445`.
- clang 18 address + undefined, clang 18 thread, clang 18 Release, gcc 13 Release: the five changed binaries, one run
  each, pass. The whole suites were not run in these four in this round; both clang sanitizer suites follow on the final
  head.
- Praesidium (89ebdab, `--base 979a121`): real run `error`, `inspection incomplete: check repository files, limits and
  praesidium.json`, no `native.configuration-required`; reference run without the Tela units `passed`, 0 findings, 219
  units, not analysed: the same seven files as in section 4.
- Not checked in this round: the CI condition (no CAP_SYS_NICE, one core) for the changed binaries, gcc's sanitizers.

### S6 and S7 (named by the orchestrator from the S5 list)

- **S6** `jobs/test/adv_rt_workers_test.cpp`, `AdvRtWorkers.RealtimePriorityRequestReportsResult`: `ctx` stands before
  `pool`. Nothing else changed. Check lines 84 -> 84, identical and in the same order. The file was unchanged since
  979a121; its unit is appended to `praesidium.json`.
- **S7** `livelink/test/indep_v12_reply_test.cpp`, `IndepV12Reply.StalledLinkLosesNothing`: `link` stands before the
  fixture. Nothing else changed. Check lines (with `V12_REQ`) 58 -> 58, identical and in the same order.

Proofs in scratch copies, clang 18:

| Forced variant | Sanitizer | Before the move | After |
| --- | --- | --- | --- |
| S6: a worker stays 20 ms in its chunk | address + undefined | 9 of 20 red, `heap-use-after-free` | 0 of 20 |
| S6: the same | thread | 14 of 20 red, `heap-use-after-free` | 0 of 20 |
| S7: one `SND_REQUIRE` after the handshake fails | address + undefined | 10 of 10 end in `stack-use-after-scope` | 10 of 10 report only the failed check |
| S7: the same | thread | 8 of 10 with a data race report | 10 of 10 report only the failed check |

The S6 variant keeps the worker busy by spinning. The one of section S5 (20 of 20) slept instead, which the test kit also
reports as a call that is not allowed in a realtime scope; the numbers here replace it.

Results on 189dbd1: gcc 13 Debug `100% tests passed, 0 tests failed out of 362`; tool-core `100% tests passed, 0 tests
failed out of 445`. `jobs_adv_rt_workers_test`, one run at a time: 50 of 50 in gcc Debug, 20 of 20 under each clang
sanitizer. `livelink_indep_v12_reply_test`: 5 of 5 in gcc Debug and under each clang sanitizer. Both binaries pass once in
clang 18 Release and gcc 13 Release.
Praesidium on 189dbd1: real run `error`, `inspection incomplete: ...`, no `native.configuration-required`; reference run
without the Tela units `passed`, 0 findings, 220 units, seven files not analysed as before.

After merging the other sessions' commits (94302fe) I rebuilt both and ran the tests whose names match `livelink`, `tool`,
`jobs` or `indep_final`: gcc Debug `100% tests passed, 0 tests failed out of 70`; tool-core `99% tests passed, 1 tests
failed out of 156`: `physics_indep_final` at `indep_final_test.cpp:474`, the known failure of `STATUS.md` section 5; alone
5 of 5 pass. The commits merged after that change only comments and documents; they were built, not tested again.

## 8. First pass with main merged in (22890e4, 2026-12-24)

Not the run on the final head; that one follows.

| Configuration | Build | Last line of ctest (`-j4`) |
| --- | --- | --- |
| clang 18, address + undefined | 0 warnings | `100% tests passed, 0 tests failed out of 368` |
| clang 18, thread | 0 warnings | `99% tests passed, 1 tests failed out of 368` |

- **The thread-sanitizer link**: everything links. main's change to `rt_hooks_new.cpp` is in the Windows branch only, its
  change to `SonusOptions.cmake` in the MSVC warning options only. All 365 links have `-shared-libsan` and the rpath.
- **main's own tests**: `physics_impact_test`, `platform_web_audio_backend_test`, `buildtool_build_locale_posix_test`,
  `buildtool_json_locale_posix_test`, `buildtool_build_edge_posix_test` and `api_host_fs_symlink_test` pass in both.
- **The failure**: `api_indep_host_fs_test`, `IndepHostFs.LinkSwapNeverReadsOutside`, `indep_host_fs_test.cpp:319`,
  `inside > 0` ("inside 0, refused 3000, outside 0"). No sanitizer report. The file is unchanged since 979a121. `STATUS.md`
  section 5 lists this binary for another check (`:354`), not for this one.
  - Cause: a second thread swaps a link between a file inside and one outside the root, while the main thread opens it
    3000 times, a fixed number. If the swapping thread is not scheduled during these opens and the link points outside,
    every open is refused, correctly, and `inside` stays 0. The security check of the test (`secret == 0`) held in every
    run.
  - Measured, this test alone; "load" is 16 at a time on 4 cores:

    | Build | Quiet | Load | One core |
    | --- | --- | --- | --- |
    | clang thread | 0 of 40 fail | 9 of 200 | 5 of 100 |
    | gcc Debug | 0 of 40 | 0 of 200 (`inside` down to 1) | 0 of 100 (down to 1) |

    All 14 failures are "inside 0, refused 3000, outside 0", none with a race report. The whole binary alone: 20 of 20.
  - Not changed.

## 9. The final head (e3b27f3, 2026-12-24)

This is the run that counts. Each suite ran once, in one piece, on commit e3b27f3 with a clean tree.

```
cmake -S . -B build-clang-asan -G Ninja -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 -DCMAKE_BUILD_TYPE=Debug -DSND_SANITIZE=address,undefined
cmake -S . -B build-clang-tsan -G Ninja -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 -DCMAKE_BUILD_TYPE=Debug -DSND_SANITIZE=thread
ctest --test-dir <build directory> -j4 --output-on-failure
```

| Configuration | Build | Last line of ctest | Time |
| --- | --- | --- | --- |
| clang 18, address + undefined | 0 warnings | `100% tests passed, 0 tests failed out of 368` | 1036 s |
| clang 18, thread | 0 warnings | `100% tests passed, 0 tests failed out of 368` | 1753 s |

No test failed, so there are no failure lines and no reruns. The logs of both suites and of all repetitions contain no
sanitizer report. `IndepHostFs.LinkSwapNeverReadsOutside` (section 8) passed in both; its rare failure under load is not
fixed, only not hit.

Repetitions of the five binaries that changed since ce0069b, one process of a binary at a time:

| Binary | Address + undefined | Thread |
| --- | --- | --- |
| `core_binaural_test` | 20 of 20 (1510 s) | 20 of 20 (2807 s) |
| `indep_core_binaural_info_test` | 20 of 20 (291 s) | 20 of 20 (789 s) |
| `livelink_v12_output_test` | 20 of 20 (168 s) | 20 of 20 (198 s) |
| `livelink_indep_final_fixes_test` | 20 of 20 (89 s) | 20 of 20 (158 s) |
| `indep_core_final_fixes_test` | 20 of 20 (834 s) | 20 of 20 (2054 s) |

The address + undefined column ran with nothing beside it. In the thread column two binaries ran at the same time on 4
cores, to save time; only the first 7 runs of `core_binaural_test` were alone. After `core_binaural_test`
had finished, three binaries ran a second set of 20 in the same way, also 20 of 20 each: `indep_core_binaural_info_test`,
`livelink_v12_output_test` and `livelink_indep_final_fixes_test`. A second set of `indep_core_final_fixes_test` was
stopped unfinished, because the first was complete.

Not run:

- `platform_device_play_test` (Skipped) and `buildtool_indep_s7_defects_test` (Disabled), in both configurations; ctest
  counts the skipped one in the 368 (367 passed, 1 skipped) and leaves the disabled one out.
- On this head, by me: gcc, tool-core, clang 18 Release and Praesidium. The tool-core tests under a sanitizer, another
  clang version, and clang with the thread sanitizer on Apple or Android: not checked.
- The commits after e3b27f3 that this document is merged with change only documents; not built.
