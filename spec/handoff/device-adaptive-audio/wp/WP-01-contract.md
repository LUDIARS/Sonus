# WP-01 — Praesidium pre-flight; contract 1.3 surface, config normalisation, API stubs, proposal, CONTRACTS.md, mock

Read `FINAL.md` first (§1 is the authoritative text of every declaration; §3 is the bookkeeping checklist). Base: branch at 979a121.
Line numbers below were read at 979a121: re-check before editing.

## Goal

Land the whole public / internal contract surface of the task in one change, so that every later package only implements behaviour
and never edits a frozen header again (exceptions: bank format in WP-09, live link protocol in WP-10). After this package the tree
builds, all existing tests pass, the eight new C functions exist as stubs, and the contract change is documented.

## Scope (exact)

0. Praesidium pre-flight of every pre-existing file the whole task edits (Step 0 below; FINAL §3, F19).
1. Public headers: `types.h`, `config.h`, `sonus.h`, `sonus.hpp`, `version.h` exactly as FINAL §1.1-§1.4.
2. Internal headers: `commands.hpp` variant constants + `LiveOverrideKind::OutputDevice`, `notify.hpp` `EventType::OutputProfile`
   (FINAL §1.5), and the one `case` line in `tool/src/names.cpp` that keeps the tool-core build compiling.
3. `snd_config` normalisation and validation for the new fields and two more accepted layouts (compose).
4. Stub definitions of the eight new functions in three new files.
5. Additive mock extension `NullOutputDevice::SetLatencySeconds`.
6. Contract tests, size-sweep test updates.
7. Proposal md; CONTRACTS.md head, new section, version bookkeeping, the contract-1.3 history row.

Not in scope: any behaviour (device info, profiles, binaural), bank format, live link protocol (their version lines and §7 rows are
written by WP-09 / WP-10), design.md.

## Owned files

New:
- `contract/test/contract13_test.cpp`
- `api/compose/c_api_device.cpp` (hand-over to WP-05), `api/compose/c_api_profile.cpp`, `api/compose/c_api_binaural.cpp` (hand-over to WP-08)
- `spec/interface/proposals/2026-12-01-device-adaptive-audio.md` (the directory does not exist yet)

Modified:
- `contract/public/include/snd/{version.h,types.h,config.h,sonus.h,sonus.hpp}`
- `contract/internal/include/snd/internal/{commands.hpp,notify.hpp}`
- `contract/test/{c_api_check.c,api_types_test.cpp,CMakeLists.txt}`
- `api/compose/{config_check.hpp,config_check.cpp}`, `api/CMakeLists.txt`
- `api/test/{indep_create_test.cpp,api_create_test.cpp}` (accepted-size lists only; + new cases in `api_create_test.cpp`)
- `tests/mocks/include/snd/mocks/null_output_device.hpp`, `tests/mocks/src/null_output_device.cpp`
- `tool/src/names.cpp` — exactly one added line (below); the file is handed over to WP-11
- `spec/interface/CONTRACTS.md`, `praesidium.json` (your units only)

Must NOT touch: `api/compose/c_api.cpp`, `compose.cpp`, `system.hpp`, anything under `core/`, `platform/`, `dsp/`, `bank/`, `buildtool/`,
`livelink/`, the rest of `tool/`, `contract/internal/include/snd/format/*`, `spec/architecture/design.md`, root `CMakeLists.txt`, `cmake/`.

## Design details

### Headers

- `types.h`: append the three blocks of FINAL §1.1 after `snd_callbacks` (types.h:396), device block first (the profile state uses
  `snd_device_kind`). FINAL lists several constant families in compact form ("one #define each"): write one `#define NAME value` per
  constant, values exactly as listed, suffix `u`. `snd_output_device_report_init` body: `if (r == NULL) return;` then
  `struct_size = (uint32_t)sizeof(snd_output_device_report)`, every scalar 0 / `SND_*_UNKNOWN` / `SND_DEVICE_RAW_NONE`,
  `output_latency_seconds = -1.0`, `for (uint32_t i = 0u; i < SND_DEVICE_NAME_BYTES; ++i) r->name[i] = '\0';`.
  It is compiled as C11 and inside C++17 game translation units with `-Wconversion -Wsign-conversion` (embed test,
  tests/embed/host/CMakeLists.txt) — no implicit conversions. Layout rules of the header (types.h:6-11): fixed-width fields, no implicit
  padding. Expected: `sizeof(snd_output_device_info) == 184` (double at 40, `change_count` 48, `source` 52, `name` 56),
  `sizeof(snd_output_device_report) == 168` (double at 32, `name` 40), `sizeof(snd_output_profile_state) == 96` (doubles at 72, 80, 88),
  `sizeof(snd_binaural_info) == 40`.
- `config.h`: `SND_CONFIG_TOP_1_3` (FINAL §1.2) defined after `SND_CONFIG_TOP_S3_SPATIAL` (config.h:141-143) with a comment block in the
  style of the neighbours stating every rule of FINAL §1.2; expanded in the struct after config.h:279
  (`/* --- contract 1.3 (D-220): output profiles, binaural, bridge downmix --- */`) and in `snd_config_init` after config.h:302. The
  two enum typedefs it uses live in `types.h`, which `config.h` already includes (config.h:21). The fifth field is
  `output_downmix` (default `1u`), not a reserved field. Also correct the comment at config.h:119 ("contract minor, version not
  bumped yet") to "contract 1.3 (D-220)".
- `sonus.hpp`: the two config enums (`OutputProfileMode`, `BinauralQuality`) must be declared before `struct Config`; expand the list
  at sonus.hpp:287 (`SND_CONFIG_CPP_FIELD`) and :315 (`SND_TO_C_TOP`), same as `SND_CONFIG_TOP_1_2_HOST` / `output_kind`.
  Everything else per FINAL §1.4. The header must stay valid C++17 (header check).
- `sonus.h`: the eight declarations with their comments (FINAL §1.3) in a new section
  `/* ---- Output device, output profiles, binaural (1.3, D-220..D-239) ---- */` after `snd_set_callbacks` (sonus.h:135-136).
- `version.h`: `SND_CONTRACT_VERSION_MINOR 3`. `contract11_test.cpp:13` asserts `MAJOR == 1 && MINOR >= 1`: no edit needed.
- `commands.hpp` (after the stage-3 block, commands.hpp:527-563) — FINAL §1.5 text plus these bodies:
  ```cpp
  constexpr std::uint32_t OutputDeviceReserved(std::uint32_t transport, std::uint32_t layout, std::uint32_t channels) noexcept {
    return kSnapshotVariantOutputDevice | ((transport & 0xFFu) << 8) | ((layout & 0xFFu) << 16) | ((channels & 0xFFu) << 24);
  }
  constexpr std::uint32_t OutputModeReserved(std::uint32_t mode, std::uint32_t kind, std::uint32_t flags) noexcept {
    return kSnapshotVariantOutputMode | ((mode & 0xFFu) << 8) | ((kind & 0xFFu) << 16) | ((flags & 0xFFu) << 24);
  }
  constexpr std::uint32_t PackOutputDevice(std::uint32_t kind, std::uint32_t transport, std::uint32_t layout, std::uint32_t channels) noexcept {
    return (kind & 0xFFu) | ((transport & 0xFFu) << 8) | ((layout & 0xFFu) << 16) | ((channels & 0xFFu) << 24);
  }
  ```
  ```cpp
  inline ApplySnapshot LatencyOffsetCommand(double seconds) noexcept {       // variant 4; #include <bit>
    const std::uint64_t b = std::bit_cast<std::uint64_t>(seconds);
    return ApplySnapshot{static_cast<Id>(b & 0xFFFFFFFFu), std::bit_cast<float>(static_cast<std::uint32_t>(b >> 32)), 0.0f,
                         kSnapshotVariantLatencyOffset};
  }
  inline double LatencyOffsetOf(const ApplySnapshot& c) noexcept {
    return std::bit_cast<double>((std::uint64_t{std::bit_cast<std::uint32_t>(c.weight)} << 32) | std::uint64_t{c.snapshot});
  }
  ```
  (`std::bit_cast` is already used in the frozen headers, e.g. format/patch_program.hpp:105.) `kOutputModeFlagSnap = 4u` next to
  the other two flags. `LiveOverrideKind` (commands.hpp:317) gains `OutputDevice = 3`. No struct changes; `CommandType` is
  untouched (`contract11_internal_test.cpp:22` must stay green without an edit).
- `notify.hpp` (enum at :72-82): `OutputProfile = 10,` with the field comment of FINAL §1.5. **In the same commit** add to the
  `switch` in `tool/src/names.cpp:77-87` (no `default`; `-Wall -Werror` makes a missing enumerator a build error in the `[tool]`
  configuration): `case notify::EventType::OutputProfile: return "output profile";`. Before committing, grep for every other
  `switch` over an enum you extended (`EventType`, `LiveOverrideKind`); at 979a121 the only other one is core/src/update.cpp:201,
  which has `default: break`.

### Config normalisation (`api/compose/config_check.{hpp,cpp}`)

Today (config_check.cpp:11-19) only the 1.0 / 1.1 / first-1.2 ends or `>= sizeof(snd_config)` are accepted and `size` bytes are copied.
The first 1.3 field lands in the tail padding of the layout main publishes today (LP64: fields end at 404, `sizeof` 408).

```cpp
// The layout published before 1.3 (1.2 + host fields + stage-3 fields): where its last field ends ...
inline constexpr std::size_t kConfigEndPre13 = offsetof(snd_config, output_profile_mode);
// ... and the sizeof such a caller sends (tail padding up to the struct's alignment).
inline constexpr std::size_t kConfigSizePre13 =
    (kConfigEndPre13 + alignof(snd_config) - 1u) / alignof(snd_config) * alignof(snd_config);
static_assert(sizeof(snd_config) > kConfigSizePre13, "1.3 must be distinguishable from the layout before it");
// The 1.2 layout with the host fields (D-102 / D-103, before the stage-3 fields): same rule (request B-3; LP64: 380 / 384).
inline constexpr std::size_t kConfigEnd12Host = offsetof(snd_config, max_voice_effects);
inline constexpr std::size_t kConfigSize12Host =
    (kConfigEnd12Host + alignof(snd_config) - 1u) / alignof(snd_config) * alignof(snd_config);
static_assert(kConfigSize12 < kConfigSize12Host && kConfigSize12Host < kConfigSizePre13, "accepted layouts are distinct");
```
`NormalizeConfig`: accept `size == kConfigSize12Host` and `size == kConfigSizePre13` too; bytes to copy = `kConfigEnd12Host` /
`kConfigEndPre13` for those two (never the caller's tail padding: the next field starts inside it), `size` for the three older
ends, `sizeof(snd_config)` when `size >= sizeof(snd_config)`. After the copy,
`if (size < sizeof(snd_config)) { out->output_profile_mode = SND_OUTPUT_PROFILE_OFF; out->max_binaural_voices = 0u; out->output_downmix = 0u; }`
(the other two 1.3 fields keep the `snd_config_init` defaults). Update the header comment (D-220): the accepted list is now 1.0,
1.1, first 1.2, 1.2-host, pre-1.3, current or longer; the stage-3 intermediate layout (voice-effect fields only, 400 on LP64) was
never published and stays `SND_ERR_VERSION_MISMATCH`. Accepting the 1.2-host size is owner decision O11 (default: accept).

`ValidateConfig` (config_check.cpp:36ff) adds: `output_profile_mode > SND_OUTPUT_PROFILE_OFF`,
`!std::isfinite(output_profile_transition_ms) || < 0.0f || > 10000.0f`, `max_binaural_voices > 65535u`,
`binaural_quality > SND_BINAURAL_QUALITY_PINNA`, `output_downmix > 1u` -> `SND_ERR_INVALID_ARGUMENT`.

### Stubs

Each new file: includes `snd/sonus.h`, defines its functions with exactly the header's signatures, returns
`SND_ERR_NOT_IMPLEMENTED` (types.h:56) and ignores its arguments (`(void)x;`). `c_api_device.cpp`: `snd_get_output_device_info`,
`snd_set_device_callback`, `snd_report_output_device`. `c_api_profile.cpp`: `snd_set_output_profile_mode`,
`snd_select_output_profile`, `snd_set_output_latency_offset`, `snd_get_output_profile_state`. `c_api_binaural.cpp`:
`snd_get_binaural_info`. Add the three files to `add_library(sonus STATIC ...)` (api/CMakeLists.txt:13-16). File header comment:
"1.3 (D-238): stub until WP-05 / WP-08".

### Mock (`tests/mocks`, frozen item 6: additive, behaviour of existing members unchanged)

`void SetLatencySeconds(double seconds);` in the "test control (test thread)" group of `NullOutputDevice`
(null_output_device.hpp:53-58): stores into `config_.latencySeconds`, which `OutputLatencySeconds()` already returns
(null_output_device.cpp:51). Comment: "Changes the value OutputLatencySeconds() returns (1.3, D-238); emit CHANGED to make the
runtime re-read it."

### Proposal and CONTRACTS.md

- Create `spec/interface/proposals/2026-12-01-device-adaptive-audio.md` with the exact text of FINAL §1.7.
- `spec/interface/CONTRACTS.md` (all of FINAL §1.8; re-check every line number):
  - Head line (:5) -> 契約の版 **1.3**, add "1.3 の変更は D-220〜D-239（「契約 1.3」の節）と 7 節". Bank line: unchanged (WP-09).
    Live link line (:9): it says 1.0 while the header is 1.1 — correct it to **1.1** (WP-10 makes it 1.2).
  - New **level-2** section appended at the END of the file: `## 契約 1.3（出力機器の検知と自動調整）での決定`. Do NOT insert it
    "before `## 4.`": `## 段階 7-C` (:300) sits between §3 and §4, so the text would become part of 7-C. Lead: "提案:
    proposals/2026-12-01-device-adaptive-audio.md。バンク形式 2.2 とライブリンク 1.2 は同じブランチの後のコミットで反映する".
    Table `| # | 決定 | 理由 |` with D-220..D-239: decision text from FINAL §1.8 expanded to full Japanese sentences, reason
    column from FINAL §0 / the proposal §2. The rows are complete decisions; only D-230 and D-236 carry "測定値は実装後に追記する".
  - Version bookkeeping (and nothing else of the integration): move every pending line marked 「§7 へ移す」/「§7 に移す」 (grep; at
    979a121: :327, :446-450, :476, :548-551, :589-592) into §7 as rows, text unchanged, in stage order, live link 1.1
    (D-170〜D-175) as its own row; leave 「（§7 へ移した）」 where each stood. Rewrite :454 「統合のときに 1.3」 to say that 1.3 was taken
    by D-220. Under the D-91 notes (:287) add the 「D-91 に足す（1.3、D-220）」 line for the two new accepted sizes; under D-95 add
    the 「D-95 に足す（1.3、D-232）」 line (text in FINAL §1.8).
  - §7 (:404): after the moved rows append the **contract-1.3 row only** (FINAL §1.8, first bullet). The bank 2.2 and live link
    1.2 rows are written by WP-09 / WP-10 when they bump those numbers.

## Steps

0. **Praesidium pre-flight** (before any edit; nothing of it is committed). The task spec demands `passed` and says to split long
   functions; none of the large files below has a unit today, so whether they pass is unknown (never run). Configure `[gcc]`
   (for `build/compile_commands.json`), then in the clean tree append a unit for each file below to `praesidium.json` (includes
   = that file's `-I` list, repo-relative; defines as FINAL §3), run `node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base
   origin/main`, keep the JSON, and `git checkout -- praesidium.json`. If the batch is too slow, run it in groups.
   Files: `api/compose/{config_check,compose}.cpp`; `core/src/{sys_3d,sys_dsp,sys_render,bus_graph,create,recorder,sys_apply,update,bank_registry,live_link}.cpp`;
   `dsp/src/pan.cpp`; `platform/src/platform_output_device.cpp`, `platform/src/linux/alsa_output_device.cpp` (`platforms` linux);
   `buildtool/src/{project,build}.cpp`; `livelink/src/{wire,server,client,command_check,replayer,record_format}.cpp`;
   `tool/src/{names,live_sync,preview,recording_report}.cpp`; `tests/mocks/src/null_output_device.cpp`; and the tests
   `api/test/{api_create_test,indep_create_test}.cpp`, `contract/test/{c_api_check.c,format_test.cpp}`,
   `platform/test/alsa_device_test.cpp`, `buildtool/test/buildtool_test.cpp`, `bank/test/{validate_test,fixture_bank}.cpp`,
   `tests/integration/build_pipeline_test.cpp` (it uses the string define `SND_SPEC_DIR` without a fallback at :329, which a
   unit cannot express: expect a failure and note it for WP-09), `livelink/test/{indep_s7_unit_test,indep_s7_fuzz_test}.cpp`,
   `tool/test/{live_sync_test,indep_s7_live_sync_test,replay_test}.cpp`.
   Report per file: passed / failed (rule, line) / timed out (which pass) / not analysed. You fix only your own files
   (`config_check.cpp`, `names.cpp`, the mock, your tests) by the rules of FINAL §3; the table goes to the orchestrator, who hands
   each row to the owning package and raises O13 where a fix looks large.
1. Headers (public, then internal). Build `contract_test` and the header checks early: `cmake --build build --target contract_test`.
2. `config_check`, then run the whole api test set; fix the two size-sweep tests:
   - `api/test/indep_create_test.cpp:92`: `want` also true for `size == snd::compose::kConfigSize12Host` and
     `kConfigSizePre13`; keep the `VERSION_MISMATCH` expectation for every other size (the second loop's `sizeof(snd_config) - 8`
     must still be rejected: on LP64 it is 416).
   - `api/test/api_create_test.cpp:180-232`: same exception where it sweeps or lists sizes. Check
     `api/test/indep_host_output_test.cpp:270-286` (uses layout sizes; adjust only if it fails).
3. Stubs + CMake. 4. Mock. 5. Tests below. 6. Docs. 7. `praesidium.json` units, Praesidium run.

## Implementer tests

`contract/test/contract13_test.cpp` (add to `contract_test` SOURCES, contract/test/CMakeLists.txt:1-12; links `sonus_contract`):
- `static_assert` each C++ enumerator == its C define for all twelve enum classes; UNKNOWN / INHERIT / AUTO == 0 as specified.
- `std::is_same_v<snd::OutputDeviceInfo, snd_output_device_info>` (same for the other aliases); trivially copyable, standard layout;
  sizes and offsets listed above (`offsetof`).
- Frozen structs unchanged: `sizeof(snd_device_event) == 16`, `sizeof(snd_device_desc) == 16`,
  `sizeof(snd_callbacks) == 7 * sizeof(void*)`, `offsetof(snd_callbacks, on_log) == 6 * sizeof(void*)`,
  `sizeof(snd_output_device) == 10 * sizeof(void*)`.
- Function types with unevaluated `decltype(&fn)` (pattern contract11_test.cpp:53-54) for all eight functions.
- `snd_output_device_report_init`: struct_size 168, latency -1, all name bytes 0, NULL is a no-op.
- `SND_CONTRACT_VERSION_MINOR == 3`; `cmd::kSnapshotVariantOutputDevice == 2` .. `LatencyOffset == 4`;
  `OutputDeviceReserved(5, 4, 6) == 0x06040502u`; `PackOutputDevice(10, 4, 2, 2) == 0x0202040Au`;
  `static_cast<std::uint32_t>(cmd::LiveOverrideKind::OutputDevice) == 3`; `notify::EventType::OutputProfile == 10`;
  `sizeof(cmd::ApplySnapshot) == 16` (unchanged); `cmd::kOutputModeFlagSnap == 4`.
- `cmd::LatencyOffsetOf(cmd::LatencyOffsetCommand(x)) == x` bit for bit for x in {0.0, -0.0, 0.1, -0.1, 1.0, -1.0, 1e-9,
  0.04 + 0.1}; for each, `std::isfinite(cmd.weight)`, `cmd.timeSeconds == 0`, `cmd.reserved == 4`.
- On 64-bit targets (`#if UINTPTR_MAX == 0xFFFFFFFFFFFFFFFFu`): `offsetof(snd_config, output_downmix) + 4 == sizeof(snd_config)`.

`contract/test/c_api_check.c` (C11): `_Static_assert` of the four struct sizes, the offsets of the doubles and names, and a sample
of the defines (`SND_DEVICE_KIND_VIRTUAL == 17u`, `SND_SPEAKER_MASK_DEFINED == 0x3FFFFu`, `SND_OUTPUT_PROFILE_OFF == 2u`).
`contract/test/api_types_test.cpp:16-54`: extend the C / C++ default parity to `SND_CONFIG_TOP_1_3`.

`api/test/api_create_test.cpp` (new cases, using `snd::compose::NormalizeConfig` like the existing ones):
- `struct_size = kConfigSizePre13` with bytes `[kConfigEndPre13, kConfigSizePre13)` filled with 0xFF -> `SND_OK`,
  `output_profile_mode == OFF`, `max_binaural_voices == 0`, `output_downmix == 0`, `output_profile_transition_ms == 250`,
  `binaural_quality == PINNA`, and the stage-3 fields equal the caller's.
- `struct_size = kConfigSize12Host` with bytes `[kConfigEnd12Host, kConfigSize12Host)` filled with 0xFF -> `SND_OK`,
  `max_voice_effects == 4` (the default, not the padding), `file_system_root` / `output_kind` equal the caller's, 1.3 fields OFF / 0 / 0.
- 1.0 / 1.1 / first-1.2 sizes -> OFF, 0, 0 as well. Full size with AUTO / 16 / 1 -> preserved. The stage-3 intermediate size
  (`offsetof(snd_config, doppler_factor)` rounded up to the alignment) -> `SND_ERR_VERSION_MISMATCH`.
- `ValidateConfig`: mode 3, transition NaN / -1 / 10001, binaural voices 65536, quality 2, downmix 2 -> `SND_ERR_INVALID_ARGUMENT`.
- Each stub returns `SND_ERR_NOT_IMPLEMENTED` (one test; WP-05 / WP-08 delete their part of it).
- Mock: `SetLatencySeconds(0.03)` then `OutputLatencySeconds() == 0.03` (put it in an existing mocks / api device test file you own,
  or in `api_create_test.cpp`).

## Definition of done

```
git submodule update --init third_party/opus
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build
ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 \
      -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache \
      && cmake --build build-asan && ctest --test-dir build-asan -j4 --output-on-failure
cmake -S . -B build-tool -G Ninja -DSND_BUILD_TOOL_CORE=ON -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache \
      && cmake --build build-tool && ctest --test-dir build-tool -j4 --output-on-failure
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- All four ctest runs pass with no test removed or weakened except the two accepted-size lists named above. The tool-core build
  (`sonus_tool` compiles `names.cpp` with `-Wall -Werror`) passes **because of the `case` line you added**; without it the build
  stops at tool/src/names.cpp with `-Wswitch`. That build is the check that no exhaustive `switch` was left behind.
- `contract_test`, `contract_indep11_test`, the two "must not compile" checks and `embed_subproject` pass.
- MinGW smoke of the public headers and stubs: the `[mingw]` configuration of FINAL §4 builds target `sonus`.
- Praesidium: `passed` (FINAL §3: a finding in one of your files is fixed, not listed). Units to add (take each `-I` list from
  `ninja -C build -t commands <object>` and write them repo-relative): the three stub files, `api/compose/config_check.cpp`,
  `contract/test/contract13_test.cpp`, `contract/test/c_api_check.c` (`"standard": "c11"`), `tests/mocks/src/null_output_device.cpp`,
  `api/test/api_create_test.cpp`, `api/test/indep_create_test.cpp`, `tool/src/names.cpp` (includes as the `tool/src/project.cpp`
  unit) — skip any that already has a unit.

## Report back

The pre-flight table (Step 0) with the Praesidium JSON line of that run; sizes / offsets measured for the four new structs and
`snd_config` (LP64), the values of `kConfigEnd12Host` / `kConfigSize12Host` / `kConfigEndPre13` / `kConfigSizePre13`, which
existing tests were edited and why, the final Praesidium JSON line, anything in FINAL §1 that did not compile as written (with
the fix), and the items you could not check (MSVC `/W4`, 32-bit layouts).

## Attack surface for the independent tester

- `snd_config` with every 4-byte `struct_size` from 0 to `sizeof + 64`: exactly five accepted values below `sizeof` (1.0, 1.1,
  first 1.2, 1.2-host, pre-1.3) plus everything `>= sizeof`; garbage in the tail padding of the 1.2-host and pre-1.3 layouts
  must never reach `max_voice_effects` or a 1.3 field.
- A short layout with `output_channels = 6`: the normalised config has `output_downmix == 0`.
- The moved §7 rows: nothing lost or reworded against the 979a121 text (diff the old pending lines with the new rows).
- A translation unit compiled against the 979a121 headers linked with the new library (if feasible): `snd_create` works, mode is OFF.
- C11 and C++17 compilation of `snd/sonus.h` with `-Wconversion -Wsign-conversion -Wpedantic`; C++ ODR: including `sonus.hpp` in two TUs.
- Every define value against FINAL §1.1 (read the header, not the test); enum mirrors complete (no C constant without a C++ enumerator).
- `ValidateConfig` boundaries: 10000.0f accepted, `nextafter` above rejected; -0.0f accepted.
- The frozen structs' sizes / offsets on the build host; no existing declaration reordered (diff of the headers is additions only).
