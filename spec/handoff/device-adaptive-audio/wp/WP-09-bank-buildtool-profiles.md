# WP-09 — Bank format 2.2 (`OPRF`), core reading of bank profiles, buildtool, project format

Read `FINAL.md` first (F3, F4, §1.5 bank summary, §2 seams S6 / S7 / S11, §3 checklist). Entry: WP-07 merged (pure selection,
`core/src/output_profile_bank.cpp` visiting nothing). May run in parallel with WP-08. Line numbers were read at 979a121: re-check.

## Goal

Spec 3.3 "プロファイルとスナップショットの対応はプロジェクト (buildtool の入力) で書けるようにし、バンクに載せる (バンク形式の
minor 変更)": a project object `outputProfile` maps device kinds (optionally transport and speaker layout) to an existing snapshot +
spatial mode + latency policy + output-stage preset; buildtool writes it into a new optional bank chunk `OPRF`; the shared checker
validates it; core offers the rows of every registered bank to the selection. A bank without `OPRF` behaves as today.

## Owned files

Frozen (contract procedure; covered by the proposal of WP-01): `contract/internal/include/snd/format/bank_format.hpp`,
`contract/internal/include/snd/format/bank_check.hpp`, `spec/interface/bank-format.md`.
Taken over from WP-07: `core/src/output_profile_bank.cpp`.
New: `buildtool/include/snd/buildtool/output_profile_names.hpp`, `buildtool/src/output_profile_emit.cpp` (+ private header if needed),
`buildtool/test/output_profile_build_test.cpp`, `buildtool/test/data/sample/outputProfiles/Headphones.json`,
`core/test/core_output_profile_bank_test.cpp`.
Modified: `buildtool/src/project.hpp` (`enum class Kind`, :19), `buildtool/src/project.cpp` (kind names :16-19, schemas :156-163),
`buildtool/src/build.cpp` (one call after the snapshots near :2061-2105, the `AddTable` list near :2316-2320, names / ids near
:2262-2283 and :2350-2364), `buildtool/CMakeLists.txt`, `buildtool/test/CMakeLists.txt`, existing buildtool / bank / integration
tests whose expectations count chunks, kinds or sample objects (`buildtool/test/buildtool_test.cpp`, `bank/test/validate_test.cpp`,
`bank/test/corruption_cases.hpp`, `bank/test/fixture_bank.cpp`, `bank/test/build_readback_test.cpp`, `bank/test/roundtrip_test.cpp`,
`contract/test/format_test.cpp`, `tests/integration/build_pipeline_test.cpp` if it pins tables), `core/CMakeLists.txt` /
`core/test/CMakeLists.txt` (one test), `spec/interface/project-format.md`, `spec/interface/CONTRACTS.md` (bank head line, D-233 / D-234
details), `.anatomia/layers.json` (one glob), `praesidium.json`, and one table entry in `tool/src/doc_build.cpp`
(`MakeFields()`, :181ff — see "Tool classification" below; **the file is handed over to WP-11**).
Must NOT touch: other core sources, `api/`, `livelink/`, the rest of `tool/`, public headers, `livelink_protocol.hpp`.

## Design

### 1. Format (`bank_format.hpp`)

- `kFormatMinor = 2` (:31), comment "2.2: OPRF output profiles (D-233)".
- Chunk list: `K(OPRF, Table, 0, "output profiles: device kind -> snapshot, spatial mode, latency, output stage (D-233)")` appended
  **after `ALIS`** (:174), so existing chunk indices (used by live link cell addresses) and the writer order do not change.
- Columns (`COL(chunk, name, id, type, required, default)`, ids dense):

  | id | column | type | req | default | meaning / rule |
  | --- | --- | --- | --- | --- | --- |
  | 0 | `id` | U32 | 1 | 0 | `snd_hash_id(name)`; unique in the chunk |
  | 1 | `kindMask` | U32 | 1 | 0 | bit k = `snd_device_kind` k; must be non-zero |
  | 2 | `transportMask` | U32 | 0 | 0 | bit k = `snd_device_transport` k; 0 = any |
  | 3 | `layoutMask` | U32 | 0 | 0 | bit k = `snd_speaker_layout` k; 0 = any |
  | 4 | `snapshot` | U32 | 0 | 0 | snapshot runtime id; 0 = none (an id, like `ACTN.target`: no row check) |
  | 5 | `spatialMode` | U32 | 0 | 0 | `SND_SPATIAL_MODE_*`; unknown value = INHERIT |
  | 6 | `latencyPolicy` | U32 | 0 | 0 | `SND_LATENCY_POLICY_*`; unknown = INHERIT |
  | 7 | `latencyOffsetMs` | F32 | 0 | 0 | finite, [-1000, 1000] |
  | 8 | `stagePreset` | U32 | 0 | 0 | `SND_OUTPUT_STAGE_*`; unknown = INHERIT |
  | 9 | `stageAmount` | F32 | 0 | 1 | finite, [0, 1] |
  | 10 | `transitionMs` | F32 | 0 | -1 | finite; < 0 = not authored; <= 10000 |
  | 11 | `priority` | U32 | 0 | 0 | higher wins among equally specific rows |
  | 12 | `flags` | U32 | 0 | 0 | reserved: writers write 0, readers ignore |

  13 columns (below the widest table, so `TableView` does not grow, bank_check.hpp:53-78).
- `enum class NameKind` (:538) gains `OutputProfile = 8`.

### 2. Validation (`bank_check.hpp`; header-only, allocation-free, no exceptions, no new dependency — no Lorica)

- `OptionalChunk` (:282-285) also returns true for `OPRF`.
- New `inline snd_result Checker::CheckOutputProfiles() noexcept`, declared next to `CheckReferences` (:211) and called right after
  it in `Run` (:940). Kept as its own function so no existing function grows. Rules (each failure
  `Fail(SND_ERR_CORRUPT, bf::chunk::OPRF, col, row, "...")`): at most 64 rows; `kindMask != 0`; `id` unique within the chunk
  (O(n²), n <= 64); `latencyOffsetMs`, `stageAmount`, `transitionMs` finite and inside their ranges (bit-cast pattern :825-830).
  Enum columns and mask bits above the known values are **not** rejected (forward compatibility: the runtime reads unknown enum
  values as INHERIT and ignores unknown mask bits), like `ALIS.kind`.

### 3. Core: rows for the selection (`core/src/output_profile_bank.cpp`, seam S7)

```cpp
void ForEachOutputProfileRow(const Impl& im, void (*visit)(void* user, const profile::Candidate& c), void* user) noexcept;
```
Audio thread, allocation-free. For every registered bank record (`im.records`, `RegisteredBank`, core_impl.hpp:866 region) read
the `OPRF` table of `rec->view` (`BankView::Column<...>`; an absent optional column yields its default), at most
`profile::kMaxRowsPerBank` rows, and call `visit` with `Candidate{id, kindMask, transportMask, layoutMask, priority,
rec->registerSerial, row, Fields{snapshot, spatialMode, latencyPolicy, stagePreset, latencyOffsetMs / 1000, stageAmount,
transitionMs < 0 ? -1 : transitionMs / 1000}}`. No caching: a live cell write (WP-10) is visible at the next selection. Work is
bounded by `maxBanks × 64` row reads and happens only when the profile state is dirty (bank registration / unregistration already
sets it, WP-07). Banks are not "shared objects" here: every row of every bank is a candidate and the selection's total order
(specificity, priority, bank registered last, row) decides.

### 4. Project format (`spec/interface/project-format.md`; no `formatVersion` change) and buildtool

New kind `outputProfile` (folder `outputProfiles`), one JSON file per profile:
```json
{ "type": "outputProfile", "guid": "6f1c0e8a-0000-4000-8000-000000000001", "name": "HeadphonesBluetooth", "bank": "Main",
  "deviceKinds": ["headphones", "bluetoothHeadphones"], "transports": ["bluetooth", "bluetoothLe"], "speakerLayouts": [],
  "snapshot": "HeadphoneMix", "spatial": "binaural", "latency": "devicePlusOffset", "latencyOffsetMs": 40,
  "stage": "off", "stageAmount": 1, "transitionMs": 300, "priority": 0 }
```

| Member | Values | Column | Default |
| --- | --- | --- | --- |
| `deviceKinds` | non-empty array of kind names | `kindMask` | required |
| `transports` | array of transport names | `transportMask` | `[]` = any |
| `speakerLayouts` | array of layout names | `layoutMask` | `[]` = any |
| `snapshot` | snapshot reference (GUID or name) | `snapshot` (runtime id) | none |
| `spatial` | `inherit` / `pan` / `binaural` | `spatialMode` | `inherit` |
| `latency` | `inherit` / `device` / `devicePlusOffset` / `offsetOnly` | `latencyPolicy` | `inherit` |
| `latencyOffsetMs` | number -1000..1000 | `latencyOffsetMs` | 0 |
| `stage` | `inherit` / `off` / `compactSpeaker` / `television` | `stagePreset` | `inherit` |
| `stageAmount` | number 0..1 | `stageAmount` | 1 |
| `transitionMs` | number 0..10000; omitted = not authored | `transitionMs` | -1 |
| `priority` | integer 0..4294967295 | `priority` | 0 |

Name tables — `buildtool/include/snd/buildtool/output_profile_names.hpp` (seam S11; plain `constexpr` arrays of
`{std::string_view name, std::uint32_t value}` plus `Find…(name)` / `…Name(value)` helpers; also used by the tool):
kinds `unknown`, `builtinSpeaker`, `builtinEarpiece`, `speakers`, `headphones`, `headset`, `lineOut`, `hdmi`, `spdif`, `bluetooth`,
`bluetoothHeadphones`, `bluetoothHeadset`, `bluetoothSpeaker`, `externalDac`, `network`, `carAudio`, `hearingAid`, `virtual`
(values 0..17 = `SND_DEVICE_KIND_*`); transports `unknown`, `builtin`, `analog`, `usb`, `bluetooth`, `bluetoothLe`, `hdmi`,
`displayPort`, `spdif`, `thunderbolt`, `firewire`, `pci`, `network`, `virtual` (0..13); layouts `unknown`, `mono`, `stereo`, `quad`,
`surround5`, `surround7`, `other` (0..6). `static_assert` the table sizes against the `SND_*` maxima.

Implementation: `Kind::OutputProfile` appended before `Count` (project.hpp:19); `kKindNames` "outputProfile" and a
`SND_FIELDS(kOutputProfileF, SND_COMMON, {"deviceKinds", nullptr}, …)` row in `kKindSchemas` (project.cpp; both are
`static_assert`ed against `Kind::Count`). Emission in `EmitOutputProfiles(const Project&, const std::string& bank, BankTables&,
Diagnostics&)` (`output_profile_emit.cpp`), called from `BuildBank` after the snapshots; `OPRF` added to the hard-coded `AddTable`
list; names / GUIDs / aliases with `NameKind::OutputProfile` and an ids.json entry like the other kinds. Rows in name order (the
kind lists are sorted), so the output is deterministic. Keep `build.cpp` edits to single calls / list entries (2553-line file).

Diagnostics (checked before narrowing to float / u32):
- error: `deviceKinds` missing, empty or with an unknown name; unknown transport / layout / enum name; number out of range or not finite;
- error: "outputProfile 'X' maps snapshot 'Y', which is in no bank" (a snapshot with an empty `bank` is never emitted and the
  existing access check lets the reference pass — build.cpp:712-713, :2061-2062; this would ship an id no bank defines);
- error: the snapshot's bank is not reachable from the profile's bank (existing `CheckAccess` rule);
- error: more than 64 profiles in one bank (runtime rule);
- warning: a profile without `bank` (it is in no bank, like a bank-less ducking rule);
- warning: two profiles of one bank with the same specificity and priority sharing a device kind ("'A' wins by name order").
Document in project-format.md that a profile snapshot can only move what the bank already has (bus volumes, parameters of existing
effects, sends): it cannot insert an effect; the runtime output stage exists for that.

### 5. Tool classification (keeps the tool-core build green)

`Decisions.D178b_EverySchemaMemberHasAnEffect` (tool/test/decisions_test.cpp:193-200, built only with `-DSND_BUILD_TOOL_CORE=ON`)
fails for any buildtool schema member the tool does not classify. Add to `MakeFields()` in `tool/src/doc_build.cpp` (after the
ducking rows) the conservative classification "structure" (an edit goes through rebuild + hot reload):
```cpp
// outputProfile (D-233): structure for now; WP-11 makes the cells live-editable.
for (const char* p : {"deviceKinds", "deviceKinds[#]", "transports", "transports[#]", "speakerLayouts", "speakerLayouts[#]",
                      "snapshot", "spatial", "latency", "latencyOffsetMs", "stage", "stageAmount", "transitionMs", "priority"}) {
  S("outputProfile", p);
}
```
(the common members `type`, `guid`, `name`, `aliases`, `bank` are covered by the `"*"` rows). Nothing else in `tool/` changes here.

### 6. Docs

`spec/interface/bank-format.md` (Japanese): title 形式 2.2; header table `formatMinor` (:36, stale "0") -> 2; §6 chunk row and a
`#### OPRF` column table; §6.1 enum values (refer to `snd/types.h`); §7 row "2.2 (D-233)"; §8 the validation rules above.
`project-format.md`: the `outputProfile` section with the table and diagnostics. `CONTRACTS.md` — in the same commit as
`kFormatMinor = 2` (§2 step 3: the version is bumped with the change, FINAL F20): head line バンク形式 **2.2**; the §7 row
`| 1.3（バンク形式 2.2） | <date> | D-233〜D-234: … |` (FINAL §1.8; WP-01 wrote only the contract row); complete the D-233 /
D-234 rows in the 「契約 1.3」 section. `.anatomia/layers.json`: add
`{"glob": "buildtool/test/data/sample/outputProfiles/*", "layer": "application"}` next to the other sample folders.

## Steps

0. Praesidium first (FINAL §3, F19): register the pre-existing files you will edit that have no unit — `buildtool/src/build.cpp`
(2553 lines; `BuildBank` starts at :1184), `buildtool/src/project.cpp`, and each existing test you must change — and make them
pass before the feature edits. `build.cpp` has never been analysed: if the analyzer pass exceeds 120 s, split `BuildBank` into
per-chunk-group functions (move them, do not rewrite them) in a behaviour-preserving commit; two builds of the sample project
must stay byte-identical to the build before the split and every `buildtool_*` / `bank_*` / `BuildPipeline.*` test unchanged.
If that grows beyond the limits of FINAL §3, stop and ask (O13). `tests/integration/build_pipeline_test.cpp` uses the string
define `SND_SPEC_DIR` without a fallback (:329), which a Praesidium unit cannot express (defines are `NAME` or `NAME=token`):
edit that file only if a pin in it really fails, and then add `#ifndef SND_SPEC_DIR` / `#define SND_SPEC_DIR "spec"` /
`#endif` at its top (the CMake define still wins) so that its unit compiles.
1. Format header + checker + `contract/test/format_test.cpp`; fix every test that pins chunk counts or `kFormatMinor`.
2. Bank tests (parse, corruption). 3. Core row reader + core test. 4. Names header, project kind, emitter, diagnostics, sample
object. 5. Buildtool tests, round trips, determinism. 6. Docs, layers, Praesidium units.

## Implementer tests

- contract: `kFormatMinor == 2`; `OPRF` is the last chunk; column ids dense; `NameKind::OutputProfile == 8`.
- bank: a bank with `OPRF` parses and reads back every column; a 2.1 bank without `OPRF` -> zero rows; `OPRF` with an unknown
  extra column parses; corruption cases in `corruption_cases.hpp` (shared by runtime and buildtool self-check): `kindMask` 0,
  65 rows, duplicate id, NaN / ±inf / out-of-range `latencyOffsetMs` / `stageAmount` / `transitionMs` -> `SND_ERR_CORRUPT` with the
  right chunk / column / row; unknown enum values and unknown mask bits are accepted;
  `EveryDocumentedFieldComesBack` (build_readback_test) gains an `outputProfile` with every member non-default.
- core (`core_output_profile_bank_test`, harness + buildtool-built banks): a bank row beats the built-in for its kind and ramps its
  snapshot linearly over the authored transition (pattern core/test/core_mix_test.cpp:300-317); INHERIT fields take the built-in
  value; transport- and layout-specific rows beat generic ones; priority; `LastRegisteredBankWins`; `UnloadFallsBack` (ramps to the
  next candidate or the built-in); `LateBankLoadRampsIn` (snapshot's bank arrives later: `SNAPSHOT_MISSING` then ramp);
  manual selection by profile id; 64 rows × several banks under the RT hooks (no allocation).
- buildtool: the sample project builds one `OPRF` row with the documented values; every error and warning above (message text and
  object named); two builds of the sample are byte-identical; ids.json contains the profile.

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 -R '^(bank_|buildtool_|core_|contract)' --output-on-failure
cmake -S . -B build-tool -G Ninja -DSND_BUILD_TOOL_CORE=ON && cmake --build build-tool && ctest --test-dir build-tool -j4 --output-on-failure
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- Whole suite green in every configuration, including every `tool_*` test of the tool-core build (the classification of §5 is
  what keeps `Decisions.D178b` green). If another tool test fails because of the new kind, report its name and the reason; do
  not widen your edits in `tool/` beyond the one table entry.
- `BuildPipeline.*` integration tests pass (they compare bank-format.md tables with the headers).
- Praesidium `passed`: `core/src/output_profile_bank.cpp` (entry exists: keep one), `buildtool/src/output_profile_emit.cpp`,
  `project.cpp` and `build.cpp` (step 0), the new tests and every modified test file. `bank_check.hpp` / `bank_format.hpp` are
  headers: make sure a registered unit's `includes` covers `contract/internal/include`. `tool/src/doc_build.cpp` already has a
  unit (praesidium.json): it is re-analysed because you changed it. `core_render_baseline_test` (WP-06) stays green.

## Report back

Chunk index of `OPRF`, the byte size of the sample bank before / after, every existing test edited (why), any tool test that
needed attention, what Praesidium found in `build.cpp` / `project.cpp` and the commits that fixed it (with the proof that the
sample bank bytes did not change), docs changed.

## Attack surface for the independent tester (`bank/test/indep_*`, `buildtool/test/indep_*`)

- Hand-built `OPRF` chunks: every column missing / extra / wrong type; row counts 0, 64, 65; duplicate ids; masks 0xFFFFFFFF;
  enum values 0xFFFFFFFF; F32 edge values (±0, subnormal, ±1000.0001, NaN payloads).
- A 2.2 bank on the 2.1 reader path (strip nothing: the chunk must be skipped as unknown) and a 2.1 bank on the new runtime.
- Project errors: profile -> snapshot of an unreachable bank, of no bank, of a bank that depends back; profile renamed (alias),
  duplicated names, non-ASCII names.
- Runtime precedence across three banks loaded and unloaded in every order; the same profile id in two banks.
- Determinism: object order in the project folder shuffled -> identical bank bytes.
