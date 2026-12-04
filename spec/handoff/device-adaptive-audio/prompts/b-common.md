## Shared rules (every child session of this task; appended to each prompt)

### Who is who
- The orchestrator is the session `<orchestrator session id>` (your parent). It writes no code: it rebuilds what you push, runs the whole suite and Praesidium on the pushed head, reads your diff, and runs the adversarial reviews.
- The sessions of the previous account are stopped and cannot be reached. What they knew is in `spec/handoff/device-adaptive-audio/` (`HANDOFF.md`, `STATUS.md`, `reports/`, `wip/`).
- **Do the work yourself, in this session. Do not start other Claude Code sessions, sub-agents or multi-agent workflows.**
- `spec/handoff/device-adaptive-audio/STATUS.md` section 1, including its part "2026-12-03 からの決まり", binds you. Where two rules differ, the stricter one applies; tell me about the difference.
- In the documents, "指示書" in phrases like "指示書の Owned files" means the work-package brief `wp/WP-nn-*.md`. "依頼の n 節" / "task spec §n" / "指示書 3.1" / "指示書 5 節" mean the owner's original request of 2026-12-01, which is not in the repository: for its §4 (acceptance) read `NEXT-SESSION.md` section 5, for its §5 (rules) `NEXT-SESSION.md` section 6, for its §3 (what to build) `FINAL.md` and `wp/`.

### Git
- Repo LUDIARS/Sonus, branch `claude/review-and-implement-ane3jd` (PR #17, base `main` = 979a121). Commit on this branch and push to it: `git push -u origin claude/review-and-implement-ane3jd`. If your own session instructions name a different branch: the owner has explicitly authorised pushing to this existing branch instead. Do not create another branch. **Do not open a pull request. Do not comment on, retitle, close or merge PR #17.**
- If a push is rejected: `git fetch origin claude/review-and-implement-ane3jd && git merge --no-edit FETCH_HEAD`. In `praesidium.json`, the CMake lists and `spec/interface/CONTRACTS.md` keep both sides. In a source file keep both changes and tell me which file it was. Rebuild, rerun the affected tests, push again. Never force-push, never rebase the branch, never push to `main`.
- If you cannot push at all (permission refused): stop, do not look for a way around it, and tell me at once.
- Push after every finished step: an account usage limit can stop your session at any moment, and unpushed work can be lost with the container. Never push a state in which a test you can run is red. "Can run" includes the tool-core configuration (`-DSND_BUILD_TOOL_CORE=ON`): it builds about 70 more tests, some of which pin constants of other modules (the live-link minor, message tables). Before the first push of a code change run the whole suite at least in gcc Debug **and** in tool-core; the other configurations may follow after the push. Run Praesidium before **every** push that adds or changes a `.c` / `.cpp` file, test files and files of other modules included: a changed file without a unit in `praesidium.json` makes Praesidium return `error` for the whole branch (it happened on 2026-12-03 with two test files of `tool/` whose only change was one constant each). (On 2026-12-03 a push that had only been run in gcc Debug, clang and Release left tool-core red for an hour.) If you are resumed after a stop (I send "続けて"), first check whether unpushed changes survived (`git status`, `git log origin/claude/review-and-implement-ane3jd..HEAD`) and tell me.
- Commit messages follow the repo's style (`git log`): `type(scope): 日本語の要約`. No model names in commit messages, code or documents. Trailer lines: only the ones your own session instructions give you, nothing else.

### Tests
- Never delete or weaken a test. The only exceptions are the tests that `HANDOFF.md` section 3 or a work-package brief names for a fix. For every existing test you change, report the check before, the check after, and the reason.
- A test that fails now and then on CI is not loosened until its cause is known.
- Every fix comes with a test that fails without the fix. Prove it: undo the fix (or apply the mutation) locally, run the test, keep the failing line for your report, restore the fix. A test that cannot fail is not a test.
- Expected values come from the specification or from a derivation a reader can check, never from pasting what the implementation printed. A bit-for-bit comparison against a literal must not involve a value that went through libm.
- The CI runners are slow (a Debug render can take 1.4 to 3.5 blocks of real time). Wait for the observable you need (a state field, a counter, a reply) in bounded steps with a named failure; never by wall-clock time or a fixed number of updates. Compare audio only between runs you drive block by block. A `SND_SYNTH_LOW_LATENCY` synth is demoted to silence when one callback misses its 5.33 ms real-time deadline (`source/src/callback_kind.cpp`): do not use it as the signal of a sample-for-sample comparison.
- The CI runners do not run as root: there the audio thread does not get realtime priority and runs as an ordinary thread, while in our containers (root) it always gets it. A test that waits on the audio thread can therefore pass here every time and fail on CI (this was the cause of the CI-only failure of `api_indep_output_profile_test`, found 2026-12-04). Reproduce the CI condition with `setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0 <test binary>` (CAP_SYS_NICE dropped, one core). Run every test binary you add or change that way as well (at least 100 times for a binary that renders or waits on the audio thread) and report the counts.
- Tests that fail once in a while under `ctest -j4` load and are known (`STATUS.md` section 5 "負荷がかかると落ちることがあるテスト", `HANDOFF.md` sections 2, 3 and 5): `livelink_v11_record_test` (`TwoReplaysMakeTheSameDecisions`), `livelink_indep_s7_live_test`, `physics_indep_recheck`, `physics_indep_play`, `physics_bank_test`, `physics_playback_test`, `api_indep_runtime_test`, `api_indep_device_test` (`UnderrunsAreCaughtUpOnTheCommonClock`), `api_downmix_test`, `api_indep_downmix_test`, `api_indep_output_profile_test` (`ManualByKindIgnoresLaterDeviceChanges`), `api_indep_output_device_test` (`ReportersQueryAndOwnerRaceWithoutTearing`), `indep_core_output_profile_test` (`StateIsConsistentUnderConcurrentReads`), `platform_indep_audio_driver_test` (`underruns == 0u` at lines 363 and 392, a real-time check that runs only when the load is below the CPU count; it fails about 2 % of single runs at 979a121 too), and under the thread sanitizer `indep_core_binaural_test` (ran into its 600 s timeout on CI twice). If one of these fails, rerun it alone 5 times and report the counts. Do not ignore any other failure.
- "Bit-identical when off" stays proven against `core/test/golden/baseline_*.sndg`: keep `core_render_baseline_test` green and do not edit it or its goldens.
- Nothing new on the audio thread, on RT workers or inside a device callback allocates, locks, logs or does IO.

### What you must not bring in or decide
- **No external data or code**: no HRTF data, no library, no code copied from another repository or from samples. If you think something external is needed, do not bring it in; tell me and wait on that part only (imports go through Structor, and the review record is written by a person, not by an AI).
- Never guess a device kind: unknown stays unknown. Never write "done" for something you did not build or run: write "not checked".
- The owner's open decisions (`HANDOFF.md` section 7, `FINAL.md` section 6) stay at their defaults: no Lorica, the contract stays 1.3, the Bluetooth rows stay, the virtual-speaker level stays, no limiter is added. If you think a default should change, do not change it; report it. For a new question that comes up while you work, pick the default that changes the least, go on, and report the choice and your reason.
- `spec/handoff/device-adaptive-audio/` is not deleted. Inside it you touch only: your report file (below) and a `wip/` patch you have used up (delete it in the push that lands its content).

### `wip/` patches
They are unverified. Apply with `git apply --3way`, then build, run the whole suite and Praesidium, and push only what passes. Do not commit a patch as it is. Delete the used patch file from `wip/` in the same push.

### Frozen headers (`contract/`)
- A line that existed at 979a121 may change only where your brief names it or `STATUS.md` section 5 lists the exception. Check: `git diff 979a121 -- contract/public contract/internal | grep -E '^-[^-]'`.
- A line this task added may change for a fix listed in `HANDOFF.md` section 3 or for a finding of a review or of an independent tester. List every such line in your report.
- If you need to change any other line that existed at 979a121: do not; tell me and wait on that fix only.

### Tools in the container
```
apt-get update && apt-get install -y --no-install-recommends ccache libasound2-dev g++-mingw-w64-x86-64 clang-18
git submodule update --init third_party/opus
git cat-file -e 979a121^{commit} || git fetch --unshallow origin claude/review-and-implement-ane3jd    # Praesidium needs the base commit 979a121
git clone https://github.com/LUDIARS/Revisor /home/user/Revisor-praesidium && git -C /home/user/Revisor-praesidium checkout 89ebdab
(cd /tmp && node /home/user/Revisor-praesidium/src/praesidium/cli.mjs --repo <checkout> --base 979a121)
```
- The base is the commit 979a121, not `origin/main`: main moved past 979a121 on 2026-12-04 (608b615), and `--base origin/main` now returns `error` (native.configuration-required) for changes that are not ours. Do not merge or fetch main into the branch.
- Praesidium writes `logs/` where it is run: run it from outside the checkout and never commit `logs/`. A new or changed `.c/.cpp` without a unit in `praesidium.json` makes it return `error` for everyone on the branch: register a pre-existing file before you modify it and a new file in the commit that adds it (append at the end; copy the shape of a neighbouring unit). It runs the clang static analyzer: own every allocation with RAII (a raw `new` followed by an early-returning check macro is reported as a leak), no floating-point loop counters, no `alloca`, no unbounded string functions. If you cannot run the tool, say so.
- Build configurations: `FINAL.md` section 4 (gcc Debug, clang 18, address+undefined sanitizer, thread sanitizer, Release = gcc `-O3`, tool-core `-DSND_BUILD_TOOL_CORE=ON`; one build directory per configuration, outside or under `build-*`). Build with **clang 18 and gcc Release before every push**, not only gcc Debug: clang's `-Wshadow` and gcc's `-Werror=maybe-uninitialized` at `-O3` have each broken the shared branch once (value-initialise local arrays and structs that a loop fills).
- Code follows the MSVC `/W4 /WX` rules of `FINAL.md` section 3. `spec/**/*.md` outside the handoff directory is written in Japanese, plain and concrete; code comments are in English like the surrounding files.

### Report
1. Before your final message, run on the commit you report (after merging the remote branch): the whole suite `ctest -j4` in gcc Debug, clang 18, address+undefined sanitizer, thread sanitizer, gcc Release and tool-core, and Praesidium.
2. Append your full report as a new section at the end of `spec/handoff/device-adaptive-audio/reports/WP-nn.md` (heading `## <role>: <what> (2026-12-03, account B)`, English is fine), commit it (`docs(handoff): ...`) and push.
3. Then send me a message with the `send_message` tool of the Claude Code Remote MCP server (session id above), at most about 60 lines:
   - the commits you pushed and the head `git ls-remote origin claude/review-and-implement-ane3jd` shows;
   - for each configuration the exact last result line of ctest (`100% tests passed, 0 tests failed out of N`, or the failing tests) **with the commit hash it ran on**, and the Praesidium status line (status, findings, units, not-analysed list); "not run" where you did not run it;
   - for each fix: the test that fails without it and the failing line you saw;
   - every existing test you changed: before, after, reason;
   - every frozen-header line you changed;
   - what in the documents was wrong, ambiguous or impossible, and what you did instead; decisions you took;
   - what you did not check.
4. Stay available after reporting: I or the reviewers will come back with findings. If you are blocked for more than about 30 minutes by something outside your scope, message me instead of waiting.
