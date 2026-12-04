# WP-10 — Live link 1.2: device emulation, output-state query, live `OPRF` cells, recording start state and replay

Read `FINAL.md` first (F5, F6, F15, F19, F20, §1.5, §1.6, §2 seams S12 / S13, §3 checklist). Entry: WP-07 (core applies
`LiveOverride{OutputDevice}`, `System::GetOutputProfileState`, `System::LiveOutputInputs`, `kOutputModeFlagSnap`,
`im.prof.dirty`) and WP-09 (`OPRF` columns `co::OPRF_*`). Line numbers were read at 979a121: re-check.

## Goal

Spec 3.3 "オーサリングツールで編集・ライブ接続で確認できるようにする", runtime half: (a) `OPRF` cells are live-editable and the running
game re-selects its profile after a live write; (b) the tool can make a running game behave as if another device were connected
("pretend the device is X") and read back the active profile — live link protocol 1.1 -> 1.2, three new messages; (c) recordings
that contain the new command variants are checked and replayed; (d) a recording carries what the profile selection depends on
but the command stream does not contain — four create-time config values and the inputs at its start — in a new record
`Output`, so that a replay reproduces the recorded run (FINAL F5). The tool side is WP-11.

## Owned files

Frozen (contract procedure; covered by WP-01's proposal): `contract/internal/include/snd/format/livelink_protocol.hpp`,
`spec/interface/livelink-protocol.md`.
Modified: `livelink/src/{wire.cpp,server.cpp,client.cpp,command_check.cpp,replayer.cpp,record_format.cpp,runtime.cpp}`,
`livelink/include/snd/livelink/{client.hpp,record_format.hpp,replayer.hpp,runtime.hpp}` (and the wire / server private headers
that declare the checks), `core/src/live_link.cpp` (cell rules + one refresh line), `livelink/test/CMakeLists.txt`, existing
livelink / contract tests that pin the protocol minor, the set of known messages or the record sequence — among them, by name,
`livelink/test/indep_s7_unit_test.cpp`, `livelink/test/indep_s7_fuzz_test.cpp` and `livelink/test/indep_s7_properties.md`
(step 1) —, `spec/interface/CONTRACTS.md` (live link head line, §7 row, D-235 / D-239 details), `praesidium.json`.
New: `livelink/test/livelink_v12_output_test.cpp`.
Must NOT touch: `core/src/output_profile*.cpp`, `sys_apply.cpp` (WP-07 already handles the override), `tool/`, `api/`, bank
format headers, public headers.

## Design

### 1. Protocol (`livelink_protocol.hpp`)

- `kProtocolMinor = 2` (:21), comment "1.2: OverrideOutput, QueryOutput, OutputState (D-235)".
- `MessageType`: `OverrideOutput = 0x001D`, `QueryOutput = 0x001E` (tool -> game, after `ReloadBank = 0x001C`);
  `OutputState = 0x010D` (game -> tool, after `ReloadStatus = 0x010C`).
- Payloads (fixed size, little endian, like `OverrideParam`):
  ```cpp
  struct OverrideOutput {            // 24 bytes
    std::uint32_t enable;            // 0 / 1
    std::uint32_t deviceKind;        // snd_device_kind (< 32)
    std::uint32_t transport;         // snd_device_transport (< 32)
    std::uint32_t layout;            // snd_speaker_layout (<= 6)
    std::uint32_t channels;          // device stream channels, 0..8 (0 = as the render layout)
    std::uint32_t profile;           // OPRF id to force, 0 = select by the device
  };
  // QueryOutput: no payload. OutputState: the 96 bytes of snd_output_profile_state (struct_size = 96).
  ```
- `FixedPayloadBytes` (:465), `IsKnown` (:506), `MinorOf` (:526, = 2 for the three). Keep every existing value. Every `switch`
  over `MessageType` without a `default` needs the new cases or the build stops (`-Wswitch -Werror`): the header (:466, :507,
  :527), `livelink/src/server.cpp:379` / `:422`, `wire.cpp:242`, `client.cpp:241`, `livelink/test/livelink_fuzz_test.cpp:38`,
  `livelink_v11_fuzz_test.cpp:58` (grep again; `tool/` has none at 979a121).
- Record kind (a constant like the 1.1 kinds, not a `RecordKind` enumerator; after `kRecordOverride`, :424):
  ```cpp
  inline constexpr std::uint32_t kRecordOutput = 9;   // 1.2: output-profile state at the start
  struct RecordOutput {                // 40 bytes; at most once, after Begin and before the first Arena
    std::uint32_t kind;                // kRecordOutput
    std::uint32_t configMode;          // create-time snd_config.output_profile_mode (<= 2)
    std::uint32_t maxBinauralVoices;   // create-time snd_config.max_binaural_voices (<= 65535)
    std::uint32_t binauralQuality;     // create-time snd_config.binaural_quality (<= 1)
    float transitionMs;                // create-time output_profile_transition_ms (finite, 0..10000)
    std::uint32_t modeWord;            // inputs at the start: cmd::OutputModeReserved(mode, manual kind, Select or 0)
    std::uint32_t manualProfile;       // manual profile id, 0 = none
    std::uint32_t device;              // cmd::PackOutputDevice(kind, transport, layout, channels) of the device input
    double playerOffsetSeconds;        // finite, [-1, 1]
  };
  static_assert(sizeof(RecordOutput) == 40);
  ```
- `livelink-protocol.md` (Japanese): the three messages in the message tables, their payload tables, the record `Output` in the
  record table and in 「並び」 (Lod, BankMap, Begin, **Output**, Cell / Override, Arena …), 「開始時の状態」 (below), the 1.2 rows
  of the compatibility section — "1.2 のツールは 1.1 のゲームへ 0x001D / 0x001E を送らない" and "1.1 までの読み手は 1.2 の記録の
  `Output` で止まる（未知の種別。1.0 の読み手と 1.1 の種別と同じ）。開始時の `OutputDevice` のオーバーライドも 1.1 までの再生は
  `SND_ERR_CORRUPT`" —, and the session rule below. Do not write that older replayers "drop" anything.

### 2. Server / wire / client

- `wire.cpp`: `snd_result CheckOverrideOutput(const OverrideOutput& m) noexcept` (pattern `CheckOverrideParam`, wire.cpp:95-99):
  `enable <= 1`, `deviceKind < 32`, `transport < 32`, `layout <= 6`, `channels <= 8`, else `SND_ERR_INVALID_ARGUMENT`; message
  names in the name switch (:253ff).
- `server.cpp` (dispatch beside `OverrideParam`, :429-453): `OverrideOutput` -> check -> record
  `cmd::LiveOverride{kind = LiveOverrideKind::OutputDevice, id = m.profile, target = none, value = cmd::PackOutputDevice(m.deviceKind,
  m.transport, m.layout, m.channels), enable = m.enable}` through the same path `OverrideParam` uses -> `Reply(..., "OverrideOutput")`.
  `QueryOutput` -> `snd_output_profile_state st{}; system->GetOutputProfileState(&st);` (seqlock read, legal on the live link thread)
  -> send `OutputState` with the 96 bytes.
- `client.{hpp,cpp}`: `std::uint32_t OverrideOutput(const livelink::OverrideOutput& m, bool wantAck) noexcept;`,
  `std::uint32_t QueryOutput() noexcept;`, delivery of `OutputState` to the client's handler like the other game -> tool messages;
  `Client::Supports(MessageType)` already gates by the peer's minor: the two requests are refused locally against a 1.1 peer.
- Session rule: while the override is active the game's selection behaves as AUTO for the pretended device (and the profile id if
  given), whatever the game's own mode; state flag `LIVE_OVERRIDE`. It is removed like every override: `ClearOverrides`, an
  `OverrideOutput` with `enable = 0`, or on disconnect only when the session asked for `revertOnDisconnect` (existing rule).
  The tool must send `enable = 0` when the user leaves the preview (WP-11).

### 3. Command rules and replay (`command_check.cpp`, `replayer.cpp`)

- `ApplySnapshot` rule (command_check.cpp:162-165; one row per command type stays — the `static_assert` at :276-277):
  api check: finite weight, and by variant (`reserved & 0xFF`, with the whole field 0 or 1 for the two original meanings):
  variant 2: `snapshot < 32`, transport `< 32`, layout `<= 6`; variant 3: mode `<= 2`, kind `< 32`, flags `<= 7` (Select,
  Freeze, Snap); variant 4: `x = cmd::LatencyOffsetOf(c)` finite and `|x| <= 1` (the double is carried in `snapshot` + the bits
  of `weight`; `timeSeconds` must be 0). Shape check: `variant <= 4`, plus the existing time rule (`Clamped`, :64 = finite and
  `>= 0`), which every new variant satisfies with `timeSeconds == 0`; the rules only test, they never rewrite a payload (a
  recording with an unknown variant is refused by the replayer's shape rule; a live 1.3 core drops unknown variants). Update
  the rule's doc string.
- `LiveOverride` rule (:246-262): shape `kind <= LiveOverrideKind::OutputDevice`; for kind OutputDevice the api check also
  requires the packed `value` fields in range (kind / transport `< 32`, layout `<= 6`, channels `<= 8`).
- `replayer.cpp:171`: start-state override records accept kind `<= OutputDevice`.

### 3b. Recording start state and replay (seam S13, D-239)

Why: selection depends on `output_profile_mode`, `max_binaural_voices`, `binaural_quality` and
`output_profile_transition_ms`, and none is in a recording (record_format.hpp:5-38); the replay host builds its config from
`snd_config_init` (tool/src/recording_report.cpp:296-310). A game with mode OFF or capacity 0 (every game built against an older
header) that records a headphones input would be replayed as AUTO / 16 and diverge. A mid-run recording also lacks the device
input, the mode / manual choice and the player offset applied before it started (runtime.cpp:910-960 writes cells and overrides only).
- **Write** (`LiveRuntime::RecordStartState`, audio thread): right after the `RecordBegin` push, `sys.LiveOutputInputs(&in)`
  (WP-07) -> one `RecordOutput`. Always written, for both origins.
- **Read** (`RecordReader::Next`, record_format.cpp:186-222): `case kRecordOutput:` size check, copy into the new
  `RecordItem::output`, and field checks (the bounds in the struct comments; `modeWord` variant byte 3, mode `<= 2`, kind
  `< 32`, flags `<= 1`; `device` fields as variant 2) -> else `RecordError::BadSections`.
- **Replayer** (`Prepare`, replayer.cpp:150-180): a `RecordOutput` before Begin, after the first arena or a second one ->
  `SND_ERR_CORRUPT`. Keep it in `ReplayInfo` (`haveOutput`, `output`). New `ReplayCondition`
  `kReplayOutputConfig = 1u << 11`: set when the recording has an `Output` record and one of the four config values of
  `ReplayDesc::config` differs from it; like `kReplayMidRun` it does not break bit-exactness between two replays, but
  `ReproducesRecordedRun()` is false with it.
- **Helper** for hosts (`replayer.hpp`):
  `void ApplyRecordedOutputConfig(const RecordOutput* recorded, snd_config* cfg) noexcept;` — non-null: copy the four values
  into `cfg`; null (a recording made before 1.3: no profile behaviour existed): `output_profile_mode = OFF`,
  `max_binaural_voices = 0`. WP-11 calls it in `ReplayConfigFor`; your tests call it in their replay harness.
- **Start state** (`applyStart_` only): the inputs are *non-default* when `modeWord != cmd::OutputModeReserved(configMode, 0, 0)`
  or `manualProfile != 0` or `device != 0` or `playerOffsetSeconds != 0` or a start `Override` of kind OutputDevice exists.
  A recording from creation has default inputs by definition, so nothing is added and `leadBlocks` stays what it is today
  (the pinned 0 / 1 of the existing tests must not move). With non-default inputs the prologue arena (replayer.cpp:222, where
  the start overrides become `LiveOverride` commands) first gets three `ApplySnapshot` commands: variant 3
  `{manualProfile, 0, 0, modeWord | (cmd::kOutputModeFlagSnap << 24)}`, variant 2 `{device kind, 0, 0,
  cmd::OutputDeviceReserved(transport, layout, channels)}`, variant 4 `cmd::LatencyOffsetCommand(playerOffsetSeconds)`; and
  `leadBlocks = max(existing, 1 + ceil(shortFadeFrames / block_size))` with `shortFadeFrames` from the replay config
  (`tuning.short_fade_ms`, as core/src/create.cpp:117), so the snap transition has ended before the first recorded block.
  Only 0 and 1 lead blocks are exercised today (replayer.cpp:426, :557, :601, :641 compute with the field): verify 2 end to end.
- Limit to document (livelink-protocol.md 「開始時の状態」): as for all core state (C-04), a mid-run recording restores the
  profile *inputs*, not what sounded before it (voices alive at the start are already counted in `lostState`).

### 4. Live cells (`core/src/live_link.cpp`)

- `kU32Rules` (:138-154) gains `{ch::OPRF, co::OPRF_kindMask, bf::kNone}`, `{… transportMask, kNone}`, `{… layoutMask, kNone}`,
  `{… snapshot, kNone}`, `{… spatialMode, 2u}`, `{… latencyPolicy, 3u}`, `{… stagePreset, 3u}`, `{… priority, kNone}`,
  `{… flags, kNone}`. F32 columns (`latencyOffsetMs`, `stageAmount`, `transitionMs`) are writable when finite (existing F32 rule,
  :157-163); the selection clamps on read (WP-07), so a finite out-of-range live value cannot escape the ranges. `kindMask = 0`
  written live simply matches nothing. Row add / remove is a structure change (rebuild + hot reload), as for every table.
- `Refresh` (:183ff): `if (fourcc == ch::OPRF) { im.prof.dirty = 1u; return; }` — core caches nothing from `OPRF` (WP-09 reads the
  view at selection time), so the next block re-selects and ramps.
- Event log: `notify::EventType::OutputProfile` is forwarded by the existing EventLog path (type, a, object, b) with no protocol
  change; verify with a test that a 1.1-style consumer ignoring unknown event types is unaffected.

## Steps

0. Praesidium first (FINAL §3, F19): register the pre-existing files you will edit that have no unit —
   `livelink/src/{wire,server,client,command_check,replayer,record_format}.cpp` (`server.cpp` 1357 lines, `client.cpp` 978),
   `core/src/live_link.cpp`, the existing tests you change (`runtime.cpp` has a unit) — and make them pass before the feature
   edits; splits and fixes are behaviour-preserving commits of their own.
1. Protocol header + md + contract / livelink tests that pin the minor or the known-message set (list every test you edit and why;
   `indep_*` files are independent tests: change only the pinned constant, nothing else). Two of them use exactly the new ids
   as their "unknown message type" probes and fail once the ids exist: `livelink/test/indep_s7_unit_test.cpp:83`
   (`IsKnown(0x001D)` / `IsKnown(0x010D)` must be false) and `livelink/test/indep_s7_fuzz_test.cpp:250` (the server must not
   answer 0x001D / 0x010D). Replace only those sentinels by the next unused ids, **0x001F** and **0x010E**, change nothing else
   in the two tests, update `livelink/test/indep_s7_properties.md` A3 (:17) and J3 (:133) to the new values (A1's
   `kProtocolMinor == 1` becomes 2 where a test pins it), and say in the report that only the sentinel moved, not the property.
2. wire / server / client. 3. Command rules + replayer bounds. 4. Record `Output`: reader, runtime write, replayer, helper (3b).
5. Core cell rules + refresh. 6. New test file. 7. CONTRACTS.md, Praesidium.

## Implementer tests (`livelink/test/livelink_v12_output_test.cpp`; patterns `livelink_v11_live_test.cpp`, `livelink_v11_record_test.cpp`)

- Constants: `kProtocolMinor == 2`; ids 0x001D / 0x001E / 0x010D; `FixedPayloadBytes` 24 / 0 / 96; `MinorOf == 2`;
  `sizeof(OverrideOutput) == 24`; `kRecordOutput == 9`, `sizeof(RecordOutput) == 40`, `offsetof(playerOffsetSeconds) == 32`.
- In-process game + client: `OverrideOutput{1, HEADPHONES, ANALOG, STEREO, 2, 0}` -> Ack; `QueryOutput` -> `OutputState` with
  `LIVE_OVERRIDE`, `device_kind == HEADPHONES`, `spatial_effective == BINAURAL`, equal byte for byte to
  `System::GetOutputProfileState` at that block; with the game's mode OFF the override still applies; `enable = 0` and
  `ClearOverrides` restore the game's own state; a forced `profile` id selects that bank row.
- Invalid `OverrideOutput` (enable 2, kind 32, layout 7, channels 9, wrong size) -> error reply, no state change.
- A 1.2 client against a peer that announced minor 1: `Supports(OverrideOutput) == false`, nothing is sent (pattern of the 1.0-peer
  tests); a 1.1 client against the 1.2 game works unchanged.
- Live cell: `SetValue` on `OPRF.spatialMode` / `stageAmount` / `kindMask` of the active row -> the profile state changes within
  the next blocks (TRANSITIONING, then the new values); a non-finite F32 is refused; an out-of-range finite F32 is clamped.
- Record / replay: record a session containing `snd_set_output_profile_mode`-style variants 2, 3, 4 and a device override in the
  start state; the replayer accepts it and reproduces the profile state sequence and the audio bit for bit; a recording with
  variant 9 or override kind 4 is refused with `SND_ERR_CORRUPT`.
- **Replay does not depend on the host's defaults** (each: record from creation, replay with a config built as the tool does —
  `snd_config_init`, rate, block, caps, then `ApplyRecordedOutputConfig` — and compare audio and the profile state sequence bit
  for bit): (i) mode OFF + a headphones device input (what a game built against an older header records): the replay stays in
  pan; (ii) `max_binaural_voices = 0` with mode AUTO + headphones: `BINAURAL_FALLBACK` in both; (iii) quality BASIC, transition
  40 ms; (iv) the defaults. For (i): replaying WITHOUT the helper (plain `snd_config_init`) sets `kReplayOutputConfig`,
  `ReproducesRecordedRun()` is false, and the audio differs — the failure the record exists to prevent.
- Mid-run: play, send a headphones input, set mode MANUAL with a kind and a latency offset of 0.1, let the transition end, stop
  everything, THEN start recording and play a 3D voice: the `Output` record holds those inputs; the replay has
  `leadBlocks == 1 + ceil(shortFadeFrames / block)`, its profile state at the first recorded block equals the recorded system's
  in every field but `change_count` (BINAURAL, not TRANSITIONING, offset exactly 0.1) and the audio of the recorded blocks
  matches bit for bit (if a difference remains, report its cause; do not loosen the comparison); with
  `applyStartState = false` nothing is applied. A mid-run recording with default inputs keeps today's `leadBlocks`.
- `RecordOutput` reader: truncated, duplicated, placed after the first arena, each field out of range -> error / `SND_ERR_CORRUPT`;
  a recording without it (made before 1.3; hand-strip the record) replays as before and `ApplyRecordedOutputConfig(nullptr, …)`
  gives OFF / 0.
- Command rules: table-driven cases for every bound above (accept at the bound, refuse above); variant 4: 0.1, -1.0, 1.0
  accepted and unchanged by the shape pass (a negative offset must survive: its `weight` word is a negative float), 1.0000001 and
  NaN refused.
- Fuzz (extend the existing fuzz pattern): random `OverrideOutput` / `QueryOutput` frames never crash the server.

## Definition of done

```
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 && cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 -R '^(livelink_|indep_|contract|core_|api_)' --output-on-failure
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread && cmake --build build-tsan && ctest --test-dir build-tsan -j4 -R '^livelink_' --output-on-failure
cmake -S . -B build-tool -G Ninja -DSND_BUILD_TOOL_CORE=ON && cmake --build build-tool && ctest --test-dir build-tool -j4 --output-on-failure
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
- Whole suite green in every configuration, including the tool-core tests (the tool links the client and mirrors message tables;
  a tool test that pins "last known message" or the protocol minor is edited by WP-11 — report it if you see one fail and say
  exactly which constant it pins).
- `api_entry_rules_test` still passes (the public profile functions pass the tightened `ApplySnapshot` rule).
- Praesidium `passed` for every modified `.cpp` (step 0; `livelink/src/runtime.cpp` is registered already: keep one entry per
  file) and the new test. `core_render_baseline_test` (WP-06) stays green.
- `CONTRACTS.md`, in the same commit as `kProtocolMinor = 2` (FINAL F20): head line ライブリンク **1.2** (WP-01 corrected the
  stale 1.0 to 1.1); the §7 row `| 1.3（ライブリンク 1.2） | <date> | D-235、D-239: … |` (FINAL §1.8); D-235 and D-239 details
  filled in (D-239: the `Output` record, the start-state commands, `kReplayOutputConfig`, what older readers do).

## Report back

Message ids and sizes, every pinned test you edited (file, line, old -> new; for the two sentinel edits the old and new id),
the replay bit-identity results of the four config cases and of the mid-run case, tool-core tests status (a tool test that
hand-parses record streams may meet the new record: name it for WP-11), what Praesidium found and how it was fixed, anything
unverified (a real tool session over TCP between two machines; a real 1.1 reader meeting a 1.2 recording).

## Attack surface for the independent tester

- Malformed frames for the three messages (short, long, wrong direction: `OutputState` sent by the tool, `QueryOutput` with payload).
- Version matrix: 1.0 / 1.1 / 1.2 client × 1.2 game; unknown future message ids still follow the existing unknown-message rule.
- Override life cycle: enable twice with different profiles (one entry, last wins), disconnect with and without
  `revertOnDisconnect`, `ClearOverrides` during a transition, override while the game changes its own mode.
- Live `SetValue` storms on `OPRF` cells while audio runs (TSan, RT hooks): no allocation, no lock on the audio thread.
- Recordings: variants at their bounds, a start state with two OutputDevice overrides, truncated records.
- Old recording (made before this package) replays bit-identically.
- Replay determinism against the host: record with every combination of mode {AUTO, MANUAL, OFF} × capacity {0, 16} × device
  {unknown, headphones, built-in speaker}, from creation and mid-run; replay through `ApplyRecordedOutputConfig`; audio and state
  must match (mid-run: from the first recorded block). A recording started in the middle of a profile transition is the
  documented limit — measure how many blocks differ.
- `RecordOutput` fuzz: random 40-byte payloads never crash the reader or the replayer.
