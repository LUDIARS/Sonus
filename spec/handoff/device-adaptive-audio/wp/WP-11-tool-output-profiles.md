# WP-11 — Authoring tool: output-profile editor, live editing, device preview (tool core; Tela tab written but unbuilt)

Read `FINAL.md` first (F3-F5, §1.1 profile types, §2 seams S5 / S6 / S11, §3 checklist, §6 gaps). Entry: WP-09 (project kind
`outputProfile`, `OPRF`, `snd/buildtool/output_profile_names.hpp`, the provisional "structure" classification in
`tool/src/doc_build.cpp`) and WP-10 (live link 1.2 client calls, live `OPRF` cell rules). Line numbers were read at 979a121: re-check.

## Goal

Spec 3.3 "オーサリングツールで編集・ライブ接続で確認できるようにする", tool half: authors create and edit output profiles in the project
document, see which profile a given device would get (same selection code as the runtime), edit profile values while a game or
the preview engine is running and hear the result, and make the game / preview behave as if another device were connected.

**Verification reality.** The tool core (`sonus_tool`, `Sonus::tool_core`) builds and is tested here with
`-DSND_BUILD_TOOL_CORE=ON`. The Tela UI (`tool/ui`, `sonus-tool`) cannot be built: Tela is not installed
(`find_package(Tela REQUIRED)`, tool/CMakeLists.txt:49-52) and Praesidium cannot analyse `tool/ui` units without the `tela`
package. Put all logic in the tool core; keep the UI file a thin view; report the UI as "書いたがビルドしていない".

## Owned files

New: `tool/include/snd/tool/output_profile_editor.hpp`, `tool/src/output_profile_editor.cpp`,
`tool/test/output_profile_editor_test.cpp`.
Taken over from WP-09: `tool/src/doc_build.cpp` (replace the provisional classification).
Modified (tool core): `tool/src/document.cpp` (`kKinds` :335-337, `KindFolder` :579, `kOrders` :79, the reference table),
`tool/src/live_sync.cpp` (stale SNPV entry :50-53; feature row for device preview), `tool/include/snd/tool/preview.hpp` +
`tool/src/preview.cpp` (`AuditionRouter`, `IPreviewEngine`), `tool/preview/src/preview_engine.cpp` + its header, the event-log
decoding (`tool/src/names.cpp` `LogKindName`, taken over from WP-01, which added the `OutputProfile` case there, +
`tool/src/profiler_streams.cpp` for the decoded line), `tool/src/recording_report.cpp` + `tool/include/snd/tool/recording_report.hpp`
(§4b: replay config and bug-report config — no other package owns this file), `tool/CMakeLists.txt`,
`tool/test/CMakeLists.txt`, existing tool tests whose expectations change (`tool/test/live_sync_test.cpp:327`,
`indep_s7_live_sync_test.cpp` SNPV expectation, `decisions_test.cpp` only if a count moves, `runtime_compare_test.cpp` and
`replay_test.cpp` additions), `praesidium.json`.
UI (unbuilt; **its own, last commit**): new `tool/ui/src/output_profiles_view.cpp` (the tab), a minimal hook in
`tool/ui/src/buses_view.cpp` and `tool/ui/include/snd/tool/ui/views.hpp`, `tool/CMakeLists.txt` UI source list,
`tool/test/ui_buses_screen_test.cpp`.
Must NOT touch: `core/`, `livelink/`, `buildtool/`, `api/`, frozen headers.

## Design

### 1. Document model (`document.cpp`)

- `kKinds` gains `"outputProfile"`; `KindFolder("outputProfile") == "outputProfiles"`; `kOrders` entry with the member order of the
  project format: `type, guid, name, bank, deviceKinds, transports, speakerLayouts, snapshot, spatial, latency, latencyOffsetMs,
  stage, stageAmount, transitionMs, priority`; reference table entry `{"outputProfile", "snapshot", "snapshot"}` so renaming /
  deleting a snapshot updates or flags the profiles that use it.

### 2. Member table and live rules (`doc_build.cpp`)

Replace WP-09's provisional `S("outputProfile", …)` loop by real cells (helpers `C` / `S`, doc_build.cpp:181ff; row found by the
row's `id`, `R::Id`):

| Project member | Cell |
| --- | --- |
| `deviceKinds`, `deviceKinds[#]` | `ch::OPRF`, `co::OPRF_kindMask` |
| `transports`, `transports[#]` | `co::OPRF_transportMask` |
| `speakerLayouts`, `speakerLayouts[#]` | `co::OPRF_layoutMask` |
| `snapshot` | `co::OPRF_snapshot` (also in `kIdColumns`, :84-87: the cell holds a runtime id) |
| `spatial` / `latency` / `stage` | `co::OPRF_spatialMode` / `OPRF_latencyPolicy` / `OPRF_stagePreset` |
| `latencyOffsetMs` / `stageAmount` / `transitionMs` | the F32 columns of the same name |
| `priority` | `co::OPRF_priority` |

`kU32Live` (:77-82) gains the U32 columns `kindMask`, `transportMask`, `layoutMask`, `snapshot`, `spatialMode`, `latencyPolicy`,
`stagePreset`, `priority` — exactly the set core accepts (`kU32Rules` in core/src/live_link.cpp, extended by WP-10; the two tables
must stay mirrors). F32 cells are live through the existing F32 rule. Adding / removing a profile changes the row count: structure
change -> rebuild + hot reload, as for every table. `Decisions.D178b` (tool/test/decisions_test.cpp:193-200) must stay green.

### 3. Editor model — `OutputProfileEditor` (`output_profile_editor.{hpp,cpp}`; pattern of the existing editors, e.g. `mixer_editor.hpp`)

```cpp
class OutputProfileEditor {
 public:
  explicit OutputProfileEditor(ProjectDocument& doc);
  std::vector<Guid> Profiles() const;                                  // name order
  Guid AddProfile(std::string_view name, std::string_view bank);       // deviceKinds may not be empty: a new profile starts with {"headphones"}
  bool RemoveProfile(const Guid& g);
  // Setters refuse invalid values before touching the document (D-177: a refused or no-op set does not dirty it).
  bool SetDeviceKinds(const Guid&, const std::vector<std::uint32_t>& kinds);     // non-empty, each < 18
  bool SetTransports(const Guid&, const std::vector<std::uint32_t>& transports); // each < 14; empty = any
  bool SetSpeakerLayouts(const Guid&, const std::vector<std::uint32_t>& layouts);// each <= 6; empty = any
  bool SetSnapshot(const Guid&, const Guid& snapshotOrNull);
  bool SetSpatial(const Guid&, std::uint32_t mode);          // SND_SPATIAL_MODE_*
  bool SetLatency(const Guid&, std::uint32_t policy, float offsetMs);   // [-1000, 1000]
  bool SetStage(const Guid&, std::uint32_t preset, float amount);       // [0, 1]
  bool SetTransitionMs(const Guid&, std::optional<float> ms);           // nullopt = not authored; [0, 10000]
  bool SetPriority(const Guid&, std::uint32_t priority);
  // What the runtime would choose for a device, from the document's current build (same code as core: profile::Resolve).
  core::profile::Resolved Resolve(const DocBuild& build, const core::profile::DeviceInput& device,
                                  std::uint32_t renderChannels, std::uint32_t binauralPath) const;
  // Rows that can never win or that tie ("'A' wins by name order"): for the UI's warning list.
  std::vector<std::string> Diagnostics(const DocBuild& build) const;
};
```
Names <-> values through `snd/buildtool/output_profile_names.hpp` (seam S11; no second table in the tool). `Resolve` builds the
`profile::Candidate` list from the in-memory build's `OPRF` rows (bank order = build order, `bankSerial` ascending) and calls
`snd::core::profile::Resolve` — no re-implementation of the rule.

### 4. Live checks (`live_sync.cpp`, `preview.{hpp,cpp}`, preview engine)

- Live edits: profile cell edits flow through the existing SetValue path (member table of §2). A running 1.2 game re-selects after
  the write (WP-10's refresh); the preview engine does the same because selection lives in core.
- `LiveSupportOf` (live_sync.cpp:25-56): delete the stale SNPV entry (:50-53) — core applies snapshot effect-parameter and send
  offsets (core/src/sys_dsp.cpp:540-545), and the member is "structure" anyway, so the branch was unreachable; update
  `tool/test/live_sync_test.cpp:327` and the SNPV expectation in `indep_s7_live_sync_test.cpp` (say so in the report: an
  independent test's expectation changes because the described limitation no longer exists).
- Device preview ("pretend the device is X"): `AuditionRouter` (preview.hpp:138ff) gains
  `AuditionResult SetOutputDevice(const core::profile::DeviceInput& device, Id profile);` and `AuditionResult ReleaseOutputDevice();`
  routed by the current target: game -> `Client::OverrideOutput` (1.2 games only; for a 1.1 game return a result with
  `ok = false` and the reason "device preview needs a live link 1.2 game", and add the matching row to the live-feature table so
  the UI greys the control); preview engine -> `IPreviewEngine::SetOutputDevice(const core::profile::DeviceInput&, Id profile)`
  (new **non-pure** virtual returning false by default so other implementers keep compiling; `PreviewEngine` implements it by
  recording `cmd::LiveOverride{OutputDevice, …}` through `core_system()->RecordLive(...)`, or `core_system()->SetOutputDevice(...)`
  when no profile id is forced — like `SetParam`, tool/preview/src/preview_engine.cpp:225). `ReleaseOutputDevice` sends
  `enable = 0` / clears the override; the router also releases on target change and on orderly disconnect (the protocol keeps
  overrides after a disconnect unless the session asked for revert).
- State display: on connect and after each device-preview command the tool sends `QueryOutput` and keeps the last
  `snd_output_profile_state`; `notify::EventType::OutputProfile` (value 10) already has its name (`"output profile"`, the
  `case` WP-01 added to the `switch` in tool/src/names.cpp:77-87 — keep that `switch` exhaustive) and now gets a decoded line
  in the event log (profile id, device kind, spatial mode, stage) — unknown event types must still be shown as numbers, never
  dropped.
- The preview engine's own device: it opens Manual / Device / Silent outputs itself (tool/preview/src/runtime_host.cpp:55-94) and
  has no compose layer, so no device kind is detected there; the preview shows "unknown device" until the author picks one in the
  device preview. State this in the UI text.

### 4b. Replay config and bug-report config (`tool/src/recording_report.cpp`; seam S13)

A replay must run with the output-profile config of the recorded game, or its profile selection differs (FINAL F5).
- `DescribeRecording` (:196-255): handle `kind == ll::kRecordOutput` — `d.hasOutput = true; d.output = item.output;` (new
  fields of `RecordingDescription`, recording_report.hpp:88), and a line in `Text()` (mode, binaural voices, quality,
  transition, device kind, manual choice, offset).
- `ReplayConfigFor` (:296-310): after the existing overrides call
  `ll::ApplyRecordedOutputConfig(d.hasOutput ? &d.output : nullptr, &c);` (WP-10's helper: the four recorded values, or OFF / 0
  for a recording made before 1.3). The replay host needs no change (tool/preview/src/replay_host.cpp:130 uses this function or
  the bug report's config).
- Bug-report config text: `ConfigText` (:131-160) and `ParseConfigLine` (:162-194) emit / parse only `SND_CONFIG_TOP`,
  `_TOP_1_1`, `_TOP_1_2` and `output_kind`, so the five 1.3 fields are lost in a bug report and its replay runs with the
  defaults. Add `SND_CONFIG_TOP_1_3(SND_EMIT_TOP)` / `(SND_PARSE_TOP)`. The two stage-3 lists (`SND_CONFIG_TOP_S3_VOICE_FX`,
  `SND_CONFIG_TOP_S3_SPATIAL`; e.g. `doppler_factor`) are missing in the same two places — an omission that predates this
  task and breaks the same replays: add them in the same edit and say so in the report. A report written by an older tool
  simply lacks the lines (defaults, as today); an older tool refuses a report with lines it does not know ("bad config line",
  :660) — note that in the report text of the format, do not work around it.

### 5. UI (Tela; written, not built)

A fifth tab "Output profiles" in the Buses screen (tool/ui/src/buses_view.cpp:610-630): profile list (add / remove / rename), a
device-kind matrix (kinds × profiles with the winner highlighted from `OutputProfileEditor::Resolve`), per-profile fields
(snapshot picker, spatial, latency + offset, stage + amount, transition, priority), the diagnostics list, and a "Device preview"
selector (kind, transport, layout, channels, optional forced profile) with a Release button and the game's current state line.
The view calls only `OutputProfileEditor`, `AuditionRouter` and the cached state; no logic of its own.

## Steps

1. `document.cpp` kind + order + references. 2. Member table + live rules; run `tool_*`. 3. Editor model + tests. 4. Router /
preview engine / state query + tests. 5. SNPV cleanup with the two test updates. 6. UI tab (self-review against the neighbouring
tabs). 7. Praesidium units.

## Implementer tests (tool core, `-DSND_BUILD_TOOL_CORE=ON`)

`tool/test/output_profile_editor_test.cpp` (register like the other tool tests):
- add / remove / rename a profile; file lands in `outputProfiles/`; member order as specified; undo / redo through the edit history.
- every setter: valid value changes the document once; invalid value (empty kinds, kind 18, offset 1001, amount 1.1, transition
  -1) returns false and does not dirty; setting the same value again does not dirty (D-177).
- snapshot reference: rename the snapshot -> the profile follows; delete it -> the profile is flagged by the document's reference check.
- `Resolve` on the sample project: equals `snd::core::profile::Resolve` on candidates read from the built bank for all 18 kinds ×
  {stereo, surround5} (and equals what a real `core::System` reports after `SetOutputDevice`, in `runtime_compare_test.cpp`).
- `Diagnostics`: shadowed profile, name-order tie.
- member table: `ClassifyMember("outputProfile", m)` is `Column` for every data member; `Decisions.D178b` green.
- live: editing `stageAmount` / `spatial` of a profile while connected to an in-process game produces one SetValue and the game's
  profile state follows (pattern tool/test/live_sync_test.cpp); adding a profile triggers a hot reload, not a SetValue.
- device preview: against the in-process 1.2 game the router sends `OverrideOutput`, the cached state shows `LIVE_OVERRIDE`;
  `ReleaseOutputDevice` and a target switch clear it; against a peer announcing minor 1 the call returns the "needs 1.2" result and
  sends nothing; against the preview engine the core state changes and audio output differs between pan and binaural for a
  lateral 3D source (pattern tool/test/live_preview_test.cpp / spatial_preview_test.cpp).
- event log: an `OutputProfile` event is decoded; an unknown type 999 is shown raw.
- config round trip (`tool/test/replay_test.cpp`, next to the existing one at :245-294): a config with every 1.3 field and
  every stage-3 field at a non-default value (mode OFF, transition 40, binaural voices 3, quality BASIC, downmix 0, doppler
  factor 0.5, …) survives `ConfigText` -> `ParseConfigLine` line by line and `MakeBugReport` -> write -> read
  (`ConfigText` equal); out-of-range and malformed values of the new names are refused like the existing ones.
- replay from the tool: record (in-process game, from creation) with mode OFF and a headphones device input; `ReplayConfigFor`
  yields mode OFF / the recorded capacity; `Replay(...)` reproduces the recorded run (`ReproducesRecordedRun`, output digest
  equal to a second replay and to the recorded audio). The same recording replayed with a plain `snd_config_init` config
  reports `kReplayOutputConfig` in `ConditionReasons`. A pre-1.3 recording (no `Output` record) gets OFF / 0.

## Definition of done

```
cmake -S . -B build-tool -G Ninja -DSND_BUILD_TOOL_CORE=ON -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build-tool && ctest --test-dir build-tool -j4 --output-on-failure
cmake -S . -B build-tool-clang -G Ninja -DSND_BUILD_TOOL_CORE=ON -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-tool-clang && ctest --test-dir build-tool-clang -j4 --output-on-failure
cmake -S . -B build-tool-asan -G Ninja -DSND_BUILD_TOOL_CORE=ON -DSND_SANITIZE=address,undefined && cmake --build build-tool-asan && ctest --test-dir build-tool-asan -j4 -R '^tool_' --output-on-failure
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache && cmake --build build && ctest --test-dir build -j4 --output-on-failure
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- Every `tool_*` test and the default suite are green; `embed_subproject` (which builds the tool core) passes.
- Praesidium (FINAL §3, F19): as step 0 register the pre-existing tool-core files you will edit that have no unit
  (`tool/src/live_sync.cpp` — 1476 lines —, `preview.cpp`, `recording_report.cpp`, `profiler_streams.cpp`, the tests you
  change; `names.cpp`, `doc_build.cpp`, `document.cpp`, `preview_engine.cpp` have units) and make them pass before the feature
  edits, with behaviour-preserving split / fix commits. Then units for every new tool-core `.cpp` and test; run Praesidium
  **before the UI commit**: it must be
  `passed`. Then commit the UI separately with units carrying `"packages": ["tela"]` (as the existing `tool/ui/src/kit.cpp` unit)
  and run Praesidium again: with no `tela` package on this host those units cannot be analysed — report the exact outcome for
  them, do not drop the units to get a green result, and do not claim the UI was checked. The owner's review host needs the
  `tela` package configured (or the UI commit is submitted separately).
- UI: `tool/ui` files and `ui_buses_screen_test.cpp` are updated but **not built**; say so.

## Report back

Tool-core test results (three configurations); the two SNPV expectation edits; the Praesidium outcome including the `tool/ui` unit;
a short manual-check list for the owner on a machine with Tela (open the tab, edit each field live, device preview against a game
and the preview engine); unverified: everything in `tool/ui`.

## Attack surface for the independent tester

- Tool `Resolve` vs runtime selection on randomly generated profile sets (property test: always equal).
- Live edit races: rapid edits of several cells while the game transitions; hot reload during an active device preview.
- Documents written by this version opened by code that does not know the kind (kind list is closed: expect a clear error, not a crash);
  projects without any profile behave exactly as before (bank bytes identical to WP-09's output).
- Device preview left active at disconnect / tool crash: the game keeps the override only as the protocol says; reconnect shows it
  in the state and Release clears it.
- Undo / redo across profile add / remove with references from other objects.
