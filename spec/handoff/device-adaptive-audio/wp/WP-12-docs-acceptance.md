# WP-12 — Design docs, README, acceptance test, acceptance report, final verification

Read `FINAL.md` completely (this package closes every section of it). Entry: WP-01..WP-11 merged. You see only the tree, so
you re-measure every number yourself (§5) and collect the unverified items from the code: implementers mark them with comments
starting `UNVERIFIED(` (FINAL §3) — `grep -rn "UNVERIFIED(" --include=*.cpp --include=*.hpp --include=*.mm --include=*.h .`.
Line numbers were read at 979a121: re-check.

## Goal

Close the task honestly: the design document says what was built, the README tells a person how to check real devices, one
end-to-end acceptance test proves the spec's central chain with a **bank-authored** profile, the acceptance report maps every
acceptance criterion of the task spec to evidence or to "未確認", and the final verification matrix and Praesidium run are recorded.
Nothing unverified is written as done (task spec §5 "未実装・未確認を完了と書かない").

## Owned files

New: `tests/integration/device_profile_acceptance_test.cpp`, `spec/interface/acceptance/device-adaptive-audio.md`.
Modified: `tests/integration/CMakeLists.txt` (one `snd_add_test`), `spec/architecture/design.md`, `README.md`,
`spec/interface/CONTRACTS.md` (measured values in D-230 / D-236, final wording only), `praesidium.json` (the new test; final
consistency pass).
Must NOT touch: any source under `api/`, `core/`, `dsp/`, `platform/`, `bank/`, `buildtool/`, `livelink/`, `tool/`, `contract/`;
any test other than the new one. If the acceptance test exposes a defect, report it to the owning package — do not patch it here.

## 1. Acceptance test — `tests/integration/device_profile_acceptance_test.cpp`

Register it with the link line of the **api tests** (api/test/CMakeLists.txt:10-16), which is the one that has the C API and
the bank builder together:
`snd_add_test(integration_device_profile_acceptance_test SOURCES device_profile_acceptance_test.cpp LINK sonus sonus_core
sonus_music sonus_source sonus_livelink sonus_platform sonus_io sonus_jobs sonus_buildtool sonus_codec sonus_mocks)` +
`target_include_directories(... PRIVATE ${PROJECT_SOURCE_DIR}/api/compose ${PROJECT_SOURCE_DIR}/buildtool/test
${PROJECT_SOURCE_DIR}/api/test)` + `TIMEOUT 600`. Do NOT copy `integration_end_to_end_test` (tests/integration/CMakeLists.txt:17-20):
it links the modules without `sonus`, so `snd_create` / `snd_report_output_device` would not link; `api/compose` on the include
path is needed for `snd::compose::kConfigSizePre13` (config_check.hpp). One scenario per test, mock device
(`snd::mock::NullOutputDevice` through `Config.output.device`), LOD off, default 1.3 config (mode AUTO).

Project built in the test (buildtool in memory, as the existing end-to-end tests do): a master bus, a `Music` bus at 0 dB, a
looping tone event on `Music`, a 3D one-shot event, a snapshot `HeadphoneMix` (Music −12 dB), an `outputProfile` "Headphones"
(`deviceKinds` headphones + headset, `snapshot` HeadphoneMix, `spatial` binaural, `transitionMs` 200), an `outputProfile`
"BtLate" (`deviceKinds` bluetoothHeadphones, `transports` bluetooth, `latency` devicePlusOffset, `latencyOffsetMs` 40).

| Test | Steps and assertions |
| --- | --- |
| `Acceptance.DeviceChangeNotifiesAndSwitchesBankProfile` | load the bank, play the tone; state: source BUILTIN, PAN. `snd_report_output_device` (HEADPHONES, mask 0x3, name) -> next update: device callback once (kind HEADPHONES, layout STEREO); following blocks: profile state source BANK, `profile == snd_hash_id("Headphones")`, `snapshot == snd_hash_id("HeadphoneMix")`, `spatial_effective == BINAURAL`; the captured tone level, measured per block **in dB**, falls from 0 to −12 dB as a straight line over 200 ms ± 1 block (Sonus blends a snapshot linearly in dB: the weight scales the dB offset, core/src/sys_dsp.cpp:539 and :554, pinned by core/test/core_mix_test.cpp:300-316 — weight 0.5 = −6 dB; so at half time the level is −6 dB, not the −4.1 dB a linear gain ramp would give) and the capture has no sample step larger than the tone's own maximum slope × 1.5 (no click, no dropout: no block of zeros). Report SPEAKERS -> back to 0 dB over the default transition (250 ms, again linear in dB); state BUILTIN. |
| `Acceptance.QueryMatchesCallback` | after each change `snd_get_output_device_info` equals the struct delivered to the callback |
| `Acceptance.AutoCanBeStopped` | `snd_set_output_profile_mode(OFF)` -> neutral; a headphones report changes the device info but not the mix; back to AUTO -> the bank profile |
| `Acceptance.ManualChoice` | device UNKNOWN; `snd_select_output_profile(0, snd_hash_id("Headphones"))` -> the bank profile; `snd_select_output_profile(SND_DEVICE_KIND_BUILTIN_SPEAKER, 0)` -> built-in compact-speaker stage; AUTO again -> neutral |
| `Acceptance.BinauralOnHeadphones` | headphones reported, 3D one-shot at the listener's right: R leads L (cross-correlation lag > 0.3 ms) and `snd_get_binaural_info`: `path == VOICE`, `voices_binaural >= 1` |
| `Acceptance.BluetoothLatencyPolicy` | report BLUETOOTH_HEADPHONES / transport BLUETOOTH with latency 0.18: state `timing_latency_seconds == 0.18 + 0.04`; a marker / beat callback's `audible_delay_seconds` reflects it |
| `Acceptance.BankUnloadFallsBack` | unload the bank while "Headphones" is active: state returns to BUILTIN (binaural stays: built-in for headphones), no click in the capture apart from the documented immediate removal of the snapshot row (assert the state; record the measured step in the report) |
| `Acceptance.OldConfigIsUntouched` | `struct_size = snd::compose::kConfigSizePre13`: after the same reports the captured audio is identical to a run without any report |
| `Acceptance.SurroundNeedsAWideRender` | the recipe of the README: default create (2-channel render), report mask 0x3F -> device info `speaker_layout == SURROUND_5`, `render_channels == 2`, profile flag `SURROUND_FALLBACK`; destroy, create again with `output_channels = 6` and a 6-channel mock, same report -> `SURROUND_ACTIVE` and the 3D one-shot placed behind the listener is louder in channels 4 / 5 than in 0 / 1 |
| `Acceptance.Replay` (if the recording API is reachable from an integration test; otherwise cite WP-10's and WP-11's tests in the report) | the recorded session of the first test replays to bit-identical audio with the config built by `ApplyRecordedOutputConfig` |

## 2. `spec/architecture/design.md` (Japanese; keep the document's style and numbering)

- 2.6 プラットフォームのライフサイクル (:120-125): add 機器の種類・配置の検知 (内蔵バックエンドは platform 内部で運ぶ、ホストは
  `snd_report_output_device`)、通知の届け方 (所有スレッド、まとめて 1 回)、遅延の読み直し。Correct the sentence at :123 that says a
  device change switches the channel configuration and re-downmixes at the bus final stage: the render layout is fixed at create;
  the bridge downmixes when core is wider than the device and `output_downmix` is 1 (D-232; 0 and older headers: dropped, D-95).
- 4.5 3D と空間 (:240-248): the sentence at :247 ("HRTF は差し込める") becomes: 組み込みのバイノーラルは core の描画段 (ステレオでは
  ボイス単位、4 / 6 / 8ch では出力の仮想スピーカー)、データ不要のモデル、近い N 個だけ・ヒステリシス・クロスフェード・LOD;
  サードパーティの空間化は従来どおり `IDspEffect` として差し込める。
- 4.6 バスグラフとミックス (:249-257): 出力の最終段の順 (バス → 仮想スピーカー → 出力段 → メーター)、出力段 (低音を控える +
  音量差を縮める) は実行側が持ちバンクのエフェクトではないこと。
- New subsection (end of chapter 4 or under 2.6, whichever fits the document): 出力プロファイル — モデル、組み込みの既定の表、
  選択の規則、上書き (自動を止める・手で選ぶ)、スナップショットの重ね方、サラウンドは条件つき (フラグ。既定の 2ch の描画では
  配置されない。照会して `output_channels` 6 / 8 で作り直す手順)、`BLUETOOTH` と `EXTERNAL_DAC` は接続の種類で形は不明なので
  自動ではバイノーラルにしないこと、広い描画の畳み込み (`output_downmix`)、記録と再生 (`Output` レコード)。
- 7 機能カバレッジ: a row for 空間オーディオ (バイノーラル) and 出力機器への自動調整.
- 8.1 (:375-382): 遅延の方針 (報告する値だけを変える、Bluetooth の正しさは主張しない、プレイヤーの補正値)。
- 10 / 11: one line each for `outputProfile` / `OPRF` and for the tool tab + device preview.
- 15.2 (:775): remove "空間オーディオ（HRTF…）の要否" as an open question for HRTF (decided: D-236 / D-237); keep ambisonics / object
  output open.
Use the decided names and numbers only (FINAL §0, §1); cite D-220..D-239. Do not copy stale statements listed in "Stale text" below.

## 3. `README.md`

- A section "出力機器の種類の確認（実機）": how to run on a real machine and what to write down. Use the existing real-device
  test entry (`platform_device_play_test` with `SND_DEVICE_TEST=1`, README.md:68-123) and add the query: which kind / transport /
  layout / name / latency Sonus reports for each connected device, and whether CHANGED arrives on plug / unplug. Include the
  checklist tables below so a person can fill them in.
- Feature list: output device detection, automatic output profiles, binaural (one line each), with the honest limits: Linux
  の既定の機器とアナログ出力 = 不明 (ヘッドホン端子の状態は読まない); Android = ホストの報告のみ; Bluetooth の形は iOS の A2DP /
  LE、Android の A2DP、macOS では不明 (`BLUETOOTH`)、macOS / iOS / Linux の USB の機器は何がつながっていても `EXTERNAL_DAC` —
  どちらも自動ではバイノーラルにならない (手動の選択かバンクの行で指定する)。
- A section "サラウンドの機器で後方へ配置するには" with the recipe as code: `snd_create` -> `snd_get_output_device_info` -> if
  `speaker_layout` is `SURROUND_5` / `SURROUND_7` (or `QUAD`) and `render_channels` is 2: `snd_destroy`, set
  `output_channels` to 6 / 8 (4) and create again, before loading banks. Say plainly that the default (2 channels) never
  places sounds behind, that a surround device appearing mid-game needs the same re-create, and that the project's buses must
  not be fixed to stereo.
- Stale text (fix only these, they contradict the tree at 979a121): "MSVC cl / clang-cl は使えない" (README.md:88-91;
  `cmake/SonusOptions.cmake:7-20` supports them) and "libopus を同梱" wording (README.md:42, :141; it is a submodule,
  `third_party/opus.md`). Mention `git submodule update --init third_party/opus`.

## 4. Acceptance report — `spec/interface/acceptance/device-adaptive-audio.md` (Japanese)

Header like the existing reports in that folder (branch, base 979a121, date, how it was verified, the meaning of the words
**確認済み** = a named test passed here / **コンパイルのみ** / **未確認**). Then:

1. 受け入れ条件の対応表 — one row per bullet of the task spec §4:

   | 条件 | 状態 | 根拠 |
   | --- | --- | --- |
   | Windows / macOS / iOS / Android で種類を取り、ヘッドホン・スピーカー・HDMI・Bluetooth を見分ける | 写像は確認済み（`platform_device_kind_test`）。Windows の取得はコンパイルのみ（MinGW）。macOS / iOS はビルドしていない。Android はバックエンドが無く、ホストの報告と写像だけ。実機は未確認 | test names, MinGW log, checklist |
   | 公開 API で照会でき、変化がコールバックで届く | 確認済み | `api_output_device_test`, acceptance test |
   | 機器を差し替えると音切れなく切り替わる。自動を止める・手で選ぶ | モックの機器と、作り込みの経路（偽の `PlatformOutputDevice`）で確認済み。実機の抜き差しは未確認。**サラウンドは条件つき**: 既定の 2ch の描画では後方へ配置されず、照会して 6 / 8ch で作り直したときだけ（手順は確認済み） | acceptance test (measured ramp and step), `api_output_profile_test` 10 / 12 |
   | ヘッドホンのときバイノーラルで鳴り、予算内 | 種類が「ヘッドホン」「ヘッドセット」「Bluetooth ヘッドホン」と分かったときは確認済み（この機械の Release ビルド: 定常・入れ替わり・仮想スピーカーの平均 / p99 / 最大）。**形が分からない機器では自動では鳴らない**: iOS の A2DP / LE、Android の A2DP、macOS の Bluetooth、macOS / iOS / Linux の USB ヘッドセット（手動の選択かバンクの行が要る）。聴感と他の CPU は未確認 | `core_binaural_load_test` numbers, mapping tables |
   | 契約・バンク形式の版、変更履歴、提案 md、`contract_test` と全テスト | 確認済み（gcc / clang / サニタイザ）。MSVC / clang-cl は未確認 | commands + results |
   | テスト（写像の単体、モックでの一連、左右差と遅延） | 確認済み | test names |

2. 指示書と違うところ (the eleven points of the proposal §2, one line each, with the decision number).
3. 実行したコマンドと結果 (the matrix of §5 below, with counts of tests run / passed / skipped per configuration; list every
   SKIP with its reason, e.g. ALSA tests without a device).
4. Praesidium: the final JSON line, `coverage.nativeNotAnalyzed` verbatim, and per unit whether it was analysed on this host.
5. 実機で確かめること (owner's checklist as tables "機器 / 期待する種類 / 結果"; every cell "未確認" until a person fills it):
   - Windows: 内蔵スピーカー (BUILTIN_SPEAKER)、3.5 mm ヘッドホン、USB ヘッドセット、HDMI のテレビ、S/PDIF、Bluetooth の
     A2DP ヘッドホンとハンズフリー、Bluetooth スピーカー、5.1 に設定した端点、再生中の「スピーカーの構成」変更 (CHANGED が来るか)、
     プロパティ再読込の時間、HDMI / DisplayPort の JackSubType の GUID。MSVC と clang-cl の `/W4 /WX` ビルドと全テスト。
   - macOS: Intel のヘッドホン端子 (データソース)、Apple シリコンの内蔵スピーカー / ヘッドホン、AirPods、HDMI、USB DAC、AirPlay、
     Audio MIDI 設定のスピーカー構成。FourCC とラベルの値を SDK と照合。
   - iOS: スピーカー、レシーバー、有線ヘッドホン、A2DP、HFP、AirPlay、CarPlay、USB、HDMI アダプタ、形式が変わらない経路変更。
   - Linux: HDA のアナログ (不明)、`hdmi:` と HDA の HDMI の `hw:` (HDMI、PCM の id が "HDMI n" か)、USB DAC の `hw:`
     (EXTERNAL_DAC)、PulseAudio / PipeWire の既定 (不明)。
   - サラウンド: 5.1 / 7.1 の実機で、既定の作成 (`SURROUND_FALLBACK`) と 6 / 8ch で作り直したとき (後方から鳴るか)。
   - Android: ホスト実装が無いので写像の値を SDK と照合するだけ。
   - 聴感: バイノーラルのモデルと出力段の 2 つのプリセット (誰が承認するか)、Bluetooth の遅延と実測の音響遅延、5.1 の端点に
     2ch のストリームを出したときの OS の変換、Tela のタブ。
   Add every `UNVERIFIED(` item found by the grep as its own row.
6. 残った穴 (FINAL §6 gaps, verbatim in Japanese) and 持ち主に決めてほしいこと (FINAL §6 O1..O15 with the default taken —
   among them O11 the 1.2-host layout, O12 Lorica を使わないこと, O13 Praesidium のための既存コードの分割, O14 サラウンドの手順,
   O15 Linux のヘッドホン端子). 既存のゲームで変わること (FINAL §1.6: 遅延の値、`snd_create` のメモリ、384 バイトの配置) も
   ここに書く。
7. 測定値 (measured by you in the Release build of §5: `ctest --test-dir build-rel -R 'core_binaural_load_test|core_load_test|core_output_stage_load_test|core_output_stage_test|dsp_test$' -V`
   and copy the `Note` lines): for each load case (static, churn, virtualiser, output stage) average / p99 / max block time
   and CPU %, `kernelPeak` against `kernelCap`, binaural CPU per voice and totals for 16 / 32 / 64 / 128 voices, kernel cost
   and state bytes, output-stage cost, bytes and allocator calls added at `snd_create`; struct / config sizes from
   `contract13_test.cpp`. Each with machine, compiler, build type, SIMD path. Write the same numbers into the D-230 and D-236
   rows of CONTRACTS.md.
8. Praesidium のために既存のコードに入れた変更 (per package: file, what was split or fixed, the commit) — from the packages'
   reports and `git log --grep 'for Praesidium'`.

## 5. Final verification (run everything; paste the summaries into the report)

```
git submodule update --init third_party/opus
cmake -S . -B build -G Ninja -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build && ctest --test-dir build -j4 --output-on-failure
cmake -S . -B build-clang -G Ninja -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18 -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_C_COMPILER_LAUNCHER=ccache
cmake --build build-clang && ctest --test-dir build-clang -j4 --output-on-failure
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined && cmake --build build-asan && ctest --test-dir build-asan -j4 --output-on-failure
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread && cmake --build build-tsan && ctest --test-dir build-tsan -j4 --output-on-failure
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build-rel && ctest --test-dir build-rel -j4 --output-on-failure
cmake -S . -B build-tool -G Ninja -DSND_BUILD_TOOL_CORE=ON && cmake --build build-tool && ctest --test-dir build-tool -j4 --output-on-failure
cmake -S . -B build-mingw -G Ninja -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc-posix \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DCMAKE_FIND_ROOT_PATH=/usr/x86_64-w64-mingw32 \
  -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
  -DSND_BUILD_TESTS=OFF -DSND_WERROR=OFF -DSND_CODEC_OPUS=OFF && cmake --build build-mingw --target sonus_platform sonus
node /home/user/Revisor/src/praesidium/cli.mjs --repo . --base origin/main
```
Also: `git diff --stat origin/main` reviewed against the ownership lists (no file outside the plan); `praesidium.json` has one unit
per changed translation unit, no duplicate, no entry for a missing file; count the files one Praesidium inspection analyses
(changed units + changed headers; limit 256, Revisor `native.mjs:27`) and report the number — above 240 propose the split
"contract first" (FINAL §3); every new path matches a `spec/domains/*.domain.json` pattern and `.anatomia/layers.json` has the
`outputProfiles` sample glob; `grep -rn "NOT_IMPLEMENTED" api/compose/c_api_*.cpp` is empty; CONTRACTS.md: the 「契約 1.3」
section is a level-2 section at the end, §7 has the moved stage-7 rows and the three 1.3 rows, no 「§7 へ移す」 marker is left,
and the head lines say 1.3 / 2.2 / 1.2.

## Definition of done

- The acceptance test passes in `[gcc]`, `[clang]`, `[asan]`, `[tsan]`; the full matrix above is green or every failure is listed
  in the report with its owner package (a red result is reported, never hidden).
- design.md, README.md and the acceptance report are written in Japanese, cite only decided names, and contain no claim of a
  verification that was not run here.
- Praesidium `"status":"passed"` on this host — the task spec makes it a condition of submission. The only accepted gaps are
  the units this Linux host cannot analyse (`coverage.nativeNotAnalyzed`: Windows / Apple `platforms`) and the `tool/ui` units
  that need the `tela` package; list both verbatim. A `failed` or `error` for an analysable file is a defect of the package that
  owns the file: send it back, do not submit with it and do not describe it as "reported".
- The branch is ready to be handed to the owner as **one** Revisor local PR (FINAL F20): state the base (979a121), the commit
  list per package (the `refactor … for Praesidium` commits separately), and that `third_party/opus` must be initialised in
  the review worktree. Mention that the branch can be cut after WP-01 if the owner wants the contract change first.

## Report back

The acceptance report path, the measured ramp / step values of the acceptance test, the matrix summary, every "未確認" item, and
defects found (with the package that owns the fix).

## Attack surface for the independent tester

- Read the acceptance report against the tree: every "確認済み" must name a test that exists and passes; every OS claim must match
  what was really built.
- Re-run the acceptance test with device flapping, bank reload and mode changes interleaved; under TSan with `--repeat until-fail:20`.
- design.md vs code: the output-chain order, the built-in table and the selection rule as written must match
  `core_output_profile_select_test` expectations.
- README checklist usable by a person without reading the code (dry run the commands).
