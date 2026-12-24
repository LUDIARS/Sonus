You are a child session of the Sonus task "機器の種類の検知と音の自動調整" (device-adaptive audio). Your job is narrow: **make the two sanitizer configurations pass with clang 18** (owner decision O21). On 2026-12-23 the owner allowed fixing, in this PR, four tests that exist since 979a121: `api_synth_test`, `api_indep_synth_test`, `api_indep_host_output_test` and `jobs_test`. The checks of these tests must not get weaker. The owner's rules, word for word: **推測で機器の種類を決めない（不明は不明）。未実装・未確認を完了と書かない。**

## Read first
1. `spec/handoff/device-adaptive-audio/prompts/b-common.md` — the rules for every child session (branch, pushes, tests, no external code or data, no model names, reporting). Your orchestrator is the session that started you.
2. `spec/handoff/device-adaptive-audio/STATUS.md` — section 1 (with "2026-12-03 からの決まり"), section 3 (how the configurations are built here), and in section 5: **"clang 18 のサニタイザ"** (what the orchestrator measured) and O21 under "オーナーに決めてもらうこと".

## What is known (measured by the orchestrator at 5233aa2 with clang 18; reproduce it at the branch head before you change anything)
- Tools: `apt-get install -y clang-18 libclang-rt-18-dev` (the sanitizer runtimes are a package of the machine, not of the repository).
- **Address + undefined** (`-DCMAKE_BUILD_TYPE=Debug -DSND_SANITIZE=address,undefined`, clang 18): builds without warnings; three tests fail with `stack-use-after-scope`: `api_synth_test` (`api/test/api_synth_test.cpp:36`), `api_indep_synth_test` (`api/test/indep_synth_test.cpp:45`), `api_indep_host_output_test` (`api/test/indep_host_output_test.cpp:48`). The same three fail at 979a121. Cause as read from the code and the reports: the test declares the local object its callbacks use (`Recorder` / `Log` / `Gate`) after the object that owns the audio system (`Rig`); at the end of the scope the later one dies first, and `snd_destroy` or the audio thread then calls the callback, which reads the dead object. gcc's sanitizer does not report it.
- **Thread** (`-DSND_SANITIZE=thread`, clang 18): does not link as it is. `tests/framework/src/rt_hooks_new.cpp` (since 979a121) replaces `operator new` / `operator delete`, and clang's static thread-sanitizer runtime defines them too. With the shared runtime it links (`-DCMAKE_EXE_LINKER_FLAGS="-shared-libsan -Wl,-rpath,<clang's runtime directory>"` at configure time), builds without warnings, and one test fails: `jobs_test`, four data-race reports at `jobs/test/job_contract_test.cpp:98` — the main thread's write when it builds a `std::vector<std::thread>` on the stack against an earlier `fetch_add` of a worker (`job_contract_test.cpp:36`, `memory_order_relaxed`) at the same address, which is where the previous test function kept its counter. `jobs/` was not changed by this task; 979a121 was not run in this configuration. **The cause is not established**: "a stack slot reused, and a relaxed atomic gives the checker no ordering" is a guess.

## What to do
1. **The three api tests.** Reproduce. In every test function of these three files where the order occurs, declare what the callbacks use before the object that owns the audio system, so that it outlives `snd_destroy` and the audio thread. Declarations move; no check, no expected value and no step of a test changes. If a report has another cause than the order, do not work around it: tell me.
2. **The link of the thread sanitizer with clang.** In `cmake/SonusOptions.cmake`: when the compiler is Clang on a platform where the static runtime is the default (not AppleClang, not MSVC / clang-cl) and `SND_SANITIZE` contains `thread`, link the shared sanitizer runtime (`-shared-libsan`) with an rpath to the runtime directory that the compiler itself reports (no hard-coded path). Say in a comment why (the test framework replaces `operator new` / `operator delete`). Nothing may change for gcc: show the compile and link flags of a gcc thread-sanitizer configuration before and after. Do **not** solve it by leaving `rt_hooks_new.cpp` out or by turning the realtime allocation hooks off under the sanitizer: that would weaken every realtime test.
3. **`jobs_test`.** Reproduce with step 2 in place. Establish the cause with evidence: the two accesses, the two objects and their lifetimes, and whether a happens-before path exists between the worker's last access and the return of the test function (how does the test wait for the jobs: which calls, which memory orders).
   - If the test itself is at fault (for example it returns while a worker can still touch its locals, or its own counter is the only thing the checker cannot order), fix the test so that the ordering is real and visible to the checker, without removing or weakening any check.
   - If the product is at fault (the job system's wait / join does not order the job's last access before the caller goes on): **do not change `jobs/src` or `jobs/include`**. Tell me with the evidence and wait on that part; the owner allowed test fixes only.
   - Not allowed in either case: suppression files, `TSAN_OPTIONS` that hide reports, `no_sanitize` attributes, skipping or disabling the test under the sanitizer.
4. **Run and report every failure, also in files that are not yours.** Whole suite, `ctest -j4`:
   - clang 18, address + undefined: must end at 100 %;
   - clang 18, thread: must end at 100 %;
   - gcc 13 Debug, and tool-core (`-DSND_BUILD_TOOL_CORE=ON`): 100 %;
   - gcc 13 with each sanitizer: at least configure, build and the four changed test binaries;
   - clang 18 Release: the four changed test binaries.
   A test of this task that fails under a clang sanitizer is a finding for me: report the test, the line and the report text; do not change it. Tests that are known to fail now and then under load are listed in `b-common.md` and `STATUS.md` section 5: rerun those alone and say so.
5. **Repetitions** of the four changed test binaries: 50 times alone in gcc Debug, 20 times under each clang sanitizer, and `jobs_test` 20 times under gcc's thread sanitizer.
6. **Documents.** If the README (or another product document) says how to run the sanitizer configurations, add what a clang user needs (the thread sanitizer links the shared runtime; the compiler's runtime package must be installed). `.github/workflows/ci.yml` is **not** changed (the owner's default; `main` no longer has `.github`).

## Files
- Yours: `api/test/api_synth_test.cpp`, `api/test/indep_synth_test.cpp`, `api/test/indep_host_output_test.cpp`, the sources of the `jobs_test` target under `jobs/test/`, `cmake/SonusOptions.cmake`, the one place in the README, and your report `spec/handoff/device-adaptive-audio/reports/O21-clang-sanitizers.md`.
- Not yours: every product source (`*/src`, `*/include`, `contract/`), `tests/framework/`, every other test, the rest of `spec/handoff/`.
- `praesidium.json`: additions only. The four changed test files had no unit (they were not changed by this task before), and a changed file without a unit makes Praesidium return `native.configuration-required`: append one unit per changed file at the end of the `native` list, with the `standard`, `includes` and `defines` the build really uses for that file (from `compile_commands.json`). No existing unit changes. (Corrected on 2026-12-23 after the child asked: the first version of this brief listed the file as not yours.)
- Two other sessions work on the branch (a fixer on documents and on `core/test/core_binaural_load_test.cpp`, an independent tester on `*/test/indep_final_fixes_test.cpp`): `git fetch` + `git merge` before every push; never force-push or rebase.

## Report back
Write `reports/O21-clang-sanitizers.md`:
- for each of the four tests: the checks before, the checks after (they must be the same), what moved and why; for `jobs_test` the cause with the evidence;
- the CMake change and the proof that gcc configurations are unchanged;
- the result line of every configuration with the commit hash, and the repetition counts;
- what you did not check (other clang versions, AppleClang, clang-cl, tool-core under the sanitizers) as "not checked".

Then send me a short message with the commits and the head. Keep your build directories: later I will send you the final head of the branch and ask you to rerun both clang sanitizer configurations on it.
