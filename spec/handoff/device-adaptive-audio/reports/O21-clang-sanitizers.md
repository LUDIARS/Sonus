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
