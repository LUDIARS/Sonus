# Sonus

ゲーム向けの C++ サウンドランタイム。データ指向設計（SoA のテーブルをシステムが順に処理する）で、
オーディオ処理の時間とメモリを固定の上限内に収める。調整はスタンドアロンのオーサリングツールから、
実行中のゲームにライブ接続して行う。

- 設計書（正本）: [`spec/architecture/design.md`](spec/architecture/design.md)
- 契約（凍結済みのインターフェース・スキーマと、その変更手順）: [`spec/interface/CONTRACTS.md`](spec/interface/CONTRACTS.md)
- バンク形式: [`spec/interface/bank-format.md`](spec/interface/bank-format.md)
- ライブリンク: [`spec/interface/livelink-protocol.md`](spec/interface/livelink-protocol.md)

契約は版 1.3。設計書 15.1 の段階0〜6（契約の凍結、基盤、コア、カバレッジ、音楽と物理、ツール、拡張）を実装し、
段階7 の並列セッション（A: physics、B: カバレッジ、C: ツール、D: Source・DSP の拡張）を `main` に統合した。
出力バックエンドは ALSA、WASAPI、Core Audio、Web Audio（Emscripten）。各段階の決定は `CONTRACTS.md`、
受け入れの記録は `spec/interface/acceptance/`、最新の検証結果は `spec/handoff/verify-2026-12-09-windows.md`。

### 出力機器への自動調整（契約 1.3）

- **出力機器の種類の検知**: 機器の種類（ヘッドホン、内蔵スピーカー、HDMI、Bluetooth など）、接続、スピーカー配置、名前、遅延を
  `snd_get_output_device_info` で照会でき、変化は `snd_set_device_callback` で届く。OS が言わないものは「不明」のまま返す。
- **出力プロファイルの自動の切り替え**: 機器に合わせて、バンクの `outputProfile` の行か組み込みの表（ヘッドホン類はバイノーラル、
  内蔵スピーカーと、配置が不明・モノラル・ステレオの HDMI は出力段）に、音切れなく切り替える。自動を止める（`snd_set_output_profile_mode`）、
  手で選ぶ（`snd_select_output_profile`）ができる。
- **バイノーラル**: ヘッドホンでは、データ不要のモデルで 3D の音を両耳の時間差と音量差つきで鳴らす（近い 16 個まで、既定）。

できないこと・確かめていないこと（くわしくは `spec/interface/acceptance/device-adaptive-audio.md`）:

- Linux の既定の機器（PulseAudio / PipeWire 経由）とアナログ出力は「不明」になる（ヘッドホン端子の状態は読まない）。
- Web（Emscripten）では、ブラウザが出力先の機器を教えないので、種類・接続・配置・名前はいつも「不明」になる。遅延
  （`output_latency_seconds`）は描画の 1 量子（周期のフレーム数 / レート。128 / 48000 なら約 2.67 ms）で、ブラウザ自身の出力の遅延を
  含まない。Web Audio のバックエンドが動いている間は、ゲームが機器を報告することもできないので、照会で返る遅延の値は差し替えられない。
  補正は `snd_set_output_latency_offset` か、バンクの `outputProfile` の行の遅延の方針と補正値でする。手動の選択
  `snd_select_output_profile` は使える。未確認（ビルドしていない）。
- Android はバックエンドが無い。ホストが `AudioDeviceInfo` の値を `snd_report_output_device` で渡したときだけ分かる。
- Bluetooth の形（ヘッドホンかスピーカーか）が分からず `BLUETOOTH` になるもの: iOS の A2DP と Bluetooth LE、Android の A2DP、
  macOS の Bluetooth の機器すべて。macOS / iOS / Linux の USB の機器は、何がつながっていても `EXTERNAL_DAC`。
  どちらも自動ではバイノーラルにならない（手動の選択かバンクの行で指定する）。
- Linux（ALSA）ではスピーカーの配置を読まない（マスクはいつも 0、配置は不明）。そのため、照会の状態に `SURROUND_FALLBACK` /
  `SURROUND_ACTIVE` は立たず、下の「サラウンドの機器で後方へ配置するには」の手順は作り直さない。Sonus の OS のバックエンドが
  動いている間は、ゲームが配置を報告することもできない。
- Linux（ALSA）のバックエンドは、描画の WAVE の順（L R C LFE BL BR、8 チャンネルは SL SR を足す）をそのまま書き、チャンネルマップを
  読みも設定もしない。ALSA の標準の順は FL FR RL RR FC LFE（7.1 は SL SR を足す）で、surround51 / surround71、HDA のアナログ出力と
  HDA の HDMI（既定の対応）、PulseAudio / PipeWire の `default` はこの順を取る。そういう PCM では 6 / 8 チャンネルの描画の後ろの音が
  センターと LFE に出る。HDMI でもドライバによって順が違う（カーネルのソース v6.6 では、ASoC の HDMI は CEA の順 FL FR LFE FC RL RR で、センターと LFE が入れ替わる。古い NVIDIA の HDA の HDMI は FL FR FC LFE RL RR）。どの PCM がどの順を取るかは実物のカードでは確かめていない。6 / 8 チャンネルで作った描画がそのまま正しいスピーカーに出るのは、WAVE の順を取る PCM（たとえば
  USB Audio Class の機器。確かめていない）のときだけ。
- Linux（実物のサウンドカード）・Windows・macOS・iOS・Android の実機では、まだ 1 台も確かめていない（下の「出力機器の種類の確認（実機）」
  の表を埋める）。Windows のコードは MinGW でのコンパイルだけ、macOS / iOS のコードはこの環境ではビルドしていない。

### MIDI からの BGM（設計書 8.8）

1 曲 10,000 バイト以下の楽譜データを、録音なしでその場で演奏する。部屋の響きを計算し、パートを拍や小節に合わせて足したり抜いたりできる。

```cpp
#include "snd/music/score.hpp"   // sonus_music をリンクする
// 読み込み: snd_score_load → snd_score_player_init（メモリは呼び出し側）
snd_synth_desc d{};
d.callback = snd_score_player_synth_callback;
d.user = player;
d.channels = 2;
d.volume = 1.0f;
snd_play_synth(sys, &d, snd_emitter_handle{}, nullptr);
// 戦闘に入った: 次の小節からドラムを足し、ピアノを 2 拍で抜く
snd_score_player_add_part(player, score, snd_score_find_part(score, snd_hash_id("Drums")), 1.0f, SND_SCORE_BAR, 1, 0.0f, nullptr);
snd_score_player_remove_part(player, snd_score_player_find_part(player, snd_hash_id("Piano")), SND_SCORE_BAR, 1, 2.0f);
```

### 音の調整室（Web ページ）

BGM のパートや音色と、効果音の数式（`.se`）をブラウザで調整するページのソースは [`web/sound-room/`](web/sound-room/README.md) にある。
静的ファイルだけで動き、ランタイムのビルドとテストには入らない。

## ビルドとテスト

必要なもの: CMake 3.24 以上、Ninja、C++20 / C11 コンパイラ（gcc 13、clang 18 で確認）。サードパーティ依存は
上流の libopus だけ（`third_party/opus/` の Git サブモジュール、ソースからビルドする。`SND_CODEC_OPUS=OFF` で外せる。下の「サードパーティのライセンス」）。
クローンのあとにサブモジュールを初期化する: `git submodule update --init third_party/opus`（`third_party/opus.md`）。

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure

# clang
cmake -S . -B build-clang -G Ninja -DCMAKE_CXX_COMPILER=clang++
# サニタイザ（address,undefined または thread）
cmake -S . -B build-asan -G Ninja -DSND_SANITIZE=address,undefined
cmake -S . -B build-tsan -G Ninja -DSND_SANITIZE=thread
```

clang（Linux）でサニタイザを使うには、コンパイラと同じ版のランタイムのパッケージが要る（Ubuntu の clang 18 なら
`libclang-rt-18-dev`）。スレッド検査は共有ライブラリのランタイムでリンクする（`cmake/SonusOptions.cmake` が
`-shared-libsan` と rpath を付ける。テストの枠組みが `operator new` / `operator delete` を差し替えるため、静的な
ランタイムでは二重定義になる）。gcc では何も要らない。

| オプション | 既定 | 内容 |
| --- | --- | --- |
| `SND_BUILD_TESTS` | ON | テスト、モック、テスト枠組みをビルドする |
| `SND_NO_EXCEPTIONS` | ON | `-fno-exceptions -fno-rtti` |
| `SND_WERROR` | ON | 警告をエラーにする（`-Wall -Wextra -Wpedantic` ほか） |
| `SND_SANITIZE` | 空 | `address,undefined` または `thread` |
| `SND_RT_CHECKS` | テスト時 ON | RT 安全性の検出フック。OFF なら完全に消える |
| `SND_LIVELINK` | ON | ライブリンクを含める（リリースでは OFF） |
| `SND_BUILD_TOOL` | OFF | オーサリングツール `sonus-tool`（段階2: ミキサーとプロファイラ）。LUDIARS Tela が要る（下記） |
| `SND_CODEC_OPUS` | ON | Opus コーデック（サブモジュール `third_party/opus` の libopus 1.5.2 をソースからビルドする）。OFF なら Opus のデコーダ・エンコーダは無い（CONTRACTS.md D-56） |
| `SND_OUTPUT_ALSA` | AUTO | Linux の ALSA 出力。AUTO = 見つかれば使う、ON = 必須、OFF = 外す（無音タイマーだけになる） |

オーサリングツール（`tool/README.md`）は UI に LUDIARS Tela を使う。Tela は同梱も自動取得もしないので、先にビルドして
インストールし、`CMAKE_PREFIX_PATH`（または `Tela_DIR`）で渡す。既定の構成（`SND_BUILD_TOOL=OFF`）は Tela を必要としない。

```sh
cmake -S <tela> -B /tmp/tela-build -G Ninja -DCMAKE_INSTALL_PREFIX=/tmp/tela-prefix
cmake --build /tmp/tela-build && cmake --install /tmp/tela-build
cmake -S . -B build-tool -G Ninja -DSND_BUILD_TOOL=ON -DCMAKE_PREFIX_PATH=/tmp/tela-prefix
cmake --build build-tool && ctest --test-dir build-tool --output-on-failure
./build-tool/tool/sonus-tool --headless --project <dir> --snapshot mixer.ppm   # Linux（ウィンドウは Windows / macOS）
```

Windows / macOS のウィンドウには Tela を `TELA_BUILD_WINDOWS` / `TELA_BUILD_MACOS`（Pictor が要る）でビルドし、
`sonus-tool --font <ttf>` で起動する。

テストの便利な使い方:

```sh
./build/tests/selftest/testkit_selftest --list            # テスト一覧
./build/tests/selftest/testkit_selftest --filter Golden   # 名前で絞る
SND_UPDATE_GOLDEN=1 ctest --test-dir build -R dsp          # ゴールデン音声の基準を更新
SND_RT_ABORT=1 ./build/core/test/core_test                 # 最初の RT 違反で abort（デバッガ用）
```

### プラットフォーム別の手順（出力デバイス）

出力バックエンドは OS ごとにビルド時に選ばれる（`CONTRACTS.md` D-61〜D-66）。どの OS でも、実デバイスで音を出すテスト
`platform_device_play_test` は `SND_DEVICE_TEST=1` のときだけ動く（それ以外は CTest で SKIP）。

| 変数 | 内容 |
| --- | --- |
| `SND_DEVICE_TEST=1` | 既定デバイスで 1 秒ずつ正弦波（440 Hz、-12 dBFS）を 3 形式で鳴らし、駆動部品経由でも 1 秒鳴らす。列挙とワークグループも確かめる |
| `SND_DEVICE_TEST_CHANGE=<秒>` | その秒数だけ鳴らし続ける。その間に既定の出力デバイスを切り替える・ヘッドホンを抜き差しする（iOS は電話・Siri などの割り込み）。イベントが届き、音が戻ることを確かめる |
| `SND_DEVICE_TEST_INDEX=<k>` | 列挙の k 番目（`device_index` = k）と、その id（`deviceName`）でも鳴らす |
| `SND_DEVICE_TEST_EXCLUSIVE=1` | Windows: WASAPI の排他モードでも鳴らす |

**Web（Emscripten）**: AudioWorklet で鳴らす（`CONTRACTS.md` D-220）。全オブジェクトを `-pthread` で作り、ページを COOP `same-origin` + COEP `require-corp` で配る。ブラウザは利用者の操作まで音を止めるので、ゲームは入力処理の中から `snd::platform::ResumeWebAudio()`（`snd/platform/web_audio.hpp`）を呼ぶ。

**Linux（ALSA）**: `libasound2-dev`（Debian / Ubuntu）か `alsa-lib-devel`（Fedora）を入れると ALSA が有効になる。
ALSA のテスト `platform_alsa_test` はサウンドカード無しで動く（テスト内で定義した `null` / `file` PCM を使う）。

```sh
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure
SND_DEVICE_TEST=1 ./build/platform/test/platform_device_play_test        # "default" PCM で鳴らす
```

**Windows（WASAPI）**: MSVC（`cl`）と clang-cl でビルド・テストできる（`cmake/SonusOptions.cmake` が MSVC 形式の
警告を設定する）。リンクするシステムライブラリは `ole32` と `avrt`。開発者コマンドプロンプト（`vcvars64.bat`）で、
clang-cl を使うときは LLVM の `bin` を `PATH` に入れてから:

```bat
git submodule update --init third_party/opus
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl
cmake --build build && ctest --test-dir build --output-on-failure
set SND_DEVICE_TEST=1 && build\platform	est\platform_device_play_test.exe
set SND_DEVICE_TEST_CHANGE=20 && build\platform	est\platform_device_play_test.exe --filter Change
set SND_DEVICE_TEST_EXCLUSIVE=1 && build\platform	est\platform_device_play_test.exe --filter Exclusive
```

- 確認済み: MSVC 14.52（Visual Studio 2026）、clang-cl 22・23。MSVC 14.29（Visual Studio 2019）はライブラリは通るが、
  テストのうち 10 ファイルが古い `cl` の警告（C4127 ほか）と `/WX` で止まる。テストまで回すなら 14.52 以上か clang-cl を使う。
- POSIX 専用のヘッダを使うテスト（`unistd.h`、`pthread.h` など）は Windows では CTest で Skipped になる（configure 時に一覧を出す）。
- `api_host_fs_test` はシンボリックリンクを作る。Windows の「開発者モード」が無効で管理者でもない場合は作れずに失敗する
  （`FAILED: d.linksOk`）。開発者モードを有効にするか、管理者のシェルで実行する。
- 上の MSVC / clang-cl の確認は、契約 1.3（出力機器への自動調整）を取り込む前の `main` のもの。1.3 を含む木は、Windows 向けには
  MinGW-w64 の gcc でのクロスコンパイルだけを確かめた（`-DSND_WERROR=OFF`。ライブラリとコマンドラインの道具はリンクできる。
  テストの実行ファイルは `_set_abort_behavior` が無くてリンクできず、動かしていない）。`cl` / `clang-cl` ではまだビルドしていない。

**macOS（Core Audio）**: Xcode のコマンドラインツールの clang で。フレームワーク `AudioToolbox`、`CoreAudio`、`CoreFoundation`
をリンクする。ワークグループは macOS 11 以降。

```sh
cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build --output-on-failure
SND_DEVICE_TEST=1 ./build/platform/test/platform_device_play_test
SND_DEVICE_TEST=1 SND_DEVICE_TEST_CHANGE=20 ./build/platform/test/platform_device_play_test --filter Change
```

**iOS（Core Audio + AVAudioSession）**: `AVFoundation` もリンクし、`platform/src/apple/ios_audio_session.mm` を
Objective-C++（ARC）でコンパイルする（ルートで `OBJCXX` を有効にする）。ワークグループは iOS 14 以降。テストは
アプリのバンドルとしてビルドされるので、シミュレータで動かす:

```sh
cmake -S . -B build-ios -G Ninja -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphonesimulator \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
cmake --build build-ios --target platform_device_play_test
xcrun simctl boot "iPhone 15"     # 任意のシミュレータ
SIMCTL_CHILD_SND_DEVICE_TEST=1 xcrun simctl spawn booted \
  build-ios/platform/test/platform_device_play_test.app/platform_device_play_test
```

実機で動かすときは `-G Xcode` で生成し、Xcode で署名して実行する（環境変数はスキームの Arguments で渡す）。

### 出力機器の種類の確認（実機）

Sonus が機器をどう報告するかは、この環境（Linux のコンテナ、サウンドカード無し）では確かめていない。実機で確かめるときの手順:

1. 音が出ることを先に確かめる: `SND_DEVICE_TEST=1` で `platform_device_play_test`（上の OS ごとの手順）。
2. 次の小さなプログラムで、Sonus が報告する種類・接続・配置・名前・遅延を表示する。起動したまま、ヘッドホンを抜き差しする・
   既定の出力機器を切り替える・Bluetooth の機器をつなぐ。そのたびに `CHANGED:` の行が 1 つ出るはず。

```cpp
// Prints what Sonus reports for the output device, then every change for N seconds.
// Usage: sonus_device_info [seconds] [device_index]   (device_index 0 = the default device)
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include "snd/sonus.h"

static void Print(const char* what, const snd_output_device_info* i) {
  std::printf("%s: kind %u transport %u layout %u mask 0x%x speakers %u channels %u render %u rate %u "
              "flags 0x%x latency %.4f s source %u changes %u name \"%s\"\n",
              what, i->kind, i->transport, i->speaker_layout, i->speaker_mask, i->speaker_count, i->channels,
              i->render_channels, i->sample_rate, i->flags, i->output_latency_seconds, i->source, i->change_count,
              i->name);
  std::fflush(stdout);
}
static void SND_CALL OnDevice(void*, const snd_output_device_info* info) { Print("CHANGED", info); }

int main(int argc, char** argv) {
  const int seconds = argc > 1 ? std::atoi(argv[1]) : 30;
  snd_config cfg;
  snd_config_init(&cfg);
  if (argc > 2) cfg.output.device_index = static_cast<uint32_t>(std::atoi(argv[2]));
  snd_system* sys = nullptr;
  const snd_result r = snd_create(&cfg, nullptr, nullptr, &sys);
  if (r != SND_OK) {
    std::printf("snd_create failed: %d\n", static_cast<int>(r));
    return 1;
  }
  snd_output_device_info info{};
  info.struct_size = static_cast<uint32_t>(sizeof info);
  snd_update(sys);
  snd_get_output_device_info(sys, &info);
  Print("at start", &info);
  snd_set_device_callback(sys, &OnDevice, nullptr);
  for (int i = 0; i < seconds * 100; ++i) {  // plug / unplug, switch the default device during this time
    snd_update(sys);
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  snd_destroy(sys);
  return 0;
}
```

ビルドは、Sonus を `add_subdirectory` で取り込む小さな CMake のプロジェクトにして、`Sonus::sonus` をリンクするのがよい
（OS のライブラリ（ALSA、Windows の `ole32`・`avrt`・`ws2_32` ほか、macOS のフレームワーク）は CMake が付ける）。
`sonus_device_info.cpp` と同じフォルダに次の `CMakeLists.txt` を置く:

```cmake
cmake_minimum_required(VERSION 3.24)
project(sonus_device_info LANGUAGES C CXX)
set(SND_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${SONUS_DIR} sonus)
add_executable(sonus_device_info sonus_device_info.cpp)
target_link_libraries(sonus_device_info PRIVATE Sonus::sonus)
```

```sh
cmake -S . -B build -G Ninja -DSONUS_DIR=<Sonus のチェックアウト>
cmake --build build
./build/sonus_device_info 30   # 30 秒のあいだ変化を表示する。2 つめの引数で列挙の k 番目の機器（0 = 既定）
```

この手順は、Linux（gcc 13、ビルドして null の PCM で実行）と、MinGW-w64 のクロスコンパイル（`-DCMAKE_SYSTEM_NAME=Windows`、
`-DSND_WERROR=OFF -DSND_CODEC_OPUS=OFF`、上の `[mingw]` と同じ指定。構成とリンクまで、実行はしていない）で確かめた。macOS では
未確認。iOS では、再生のテストと同じく、署名したアプリのターゲットとして Xcode でビルドする必要がある（未確認）。
サウンドカードの無い Linux では、ALSA の既定を null の PCM にすると動きだけは確かめられる（`pcm.!default { type null }` を書いた
ファイルを `ALSA_CONFIG_PATH` で渡す。種類は 0 = 不明、出どころは 1 = OS のバックエンド）。

Linux では、ヘッドホン端子の抜き差し、既定の機器の切り替え、Bluetooth の接続では行が出ない（既定の機器では何も出ない）。
Sonus が直接開いた機器を失ったとき（flags 0x1）と、開き直したとき（flags 0x0）に行が出る。

表示の数字の意味（`snd/types.h`）:

| 項目 | 値 |
| --- | --- |
| kind | 0 不明、1 内蔵スピーカー、2 受話口、3 外付けスピーカー、4 ヘッドホン、5 ヘッドセット、6 ライン出力、7 HDMI、8 S/PDIF、9 Bluetooth（形は不明）、10 Bluetooth ヘッドホン、11 Bluetooth ヘッドセット（ハンズフリー）、12 Bluetooth スピーカー、13 外部インターフェース（USB など。形は不明）、14 ネットワーク、15 車載、16 補聴器、17 仮想 |
| transport | 0 不明、1 内蔵、2 アナログ、3 USB、4 Bluetooth、5 Bluetooth LE、6 HDMI、7 DisplayPort、8 S/PDIF、9 Thunderbolt、10 FireWire、11 PCI、12 ネットワーク、13 仮想 |
| layout | 0 不明、1 モノラル、2 ステレオ、3 4ch、4 5.1（5.0）、5 7.1、6 そのほか |
| flags | 0x1 失った、0x2 名前を切った、0x4 名前を置き換えた、0x8 天井のスピーカーあり、0x10 出力が複数、0x20 遅延はホストの報告 |
| source | 0 だれも言っていない、1 Sonus の OS バックエンド、2 ホストの報告 |

書き留めるもの: 機械と OS の版、機器の製品名、表示された行（`at start` と `CHANGED`）、抜き差しで `CHANGED` が出たか、
期待と違った点。遅延の値が実際の音の遅れと合うか（Bluetooth を含む）は、この表示だけでは分からない（別に測る）。

結果を書く表（どの欄も、人が実機で確かめるまで「未確認」）:

| OS | 機器 | 期待する種類 / 接続 / 配置 | 結果 |
| --- | --- | --- | --- |
| Windows | ノートパソコンの内蔵スピーカー | 1 / 1 / 2 | 未確認 |
| Windows | 3.5 mm のヘッドホン | 4 / 2（端子と言われなければ 0）/ 2 | 未確認 |
| Windows | USB ヘッドセット | 5 か 13 / 3 / 2 | 未確認 |
| Windows | HDMI のテレビ | 7 / 6（HDMI と言われなければ 0）/ 2 か 4 | 未確認 |
| Windows | DisplayPort のモニタ | 7 / 7（言われなければ 0）/ 2 | 未確認 |
| Windows | S/PDIF | 8 / 8 / 2 | 未確認 |
| Windows | Bluetooth A2DP ヘッドホン | 10 か 9 / 4 / 2 | 未確認 |
| Windows | Bluetooth ハンズフリー | 11 / 4 / — | 未確認 |
| Windows | Bluetooth スピーカー | 12 か 9 / 4 / 2 | 未確認 |
| Windows | 5.1 に設定した端点 | — / — / 4 | 未確認 |
| Windows | 再生中に「スピーカーの構成」を変える | `CHANGED` が 1 つ、配置が変わる | 未確認 |
| Windows | 1 つの端点に端子が複数ある機器（前面と背面のヘッドホン端子など） | 端子 0 の種類と接続（端子の数、どれが端子 0 か書き留める） | 未確認 |
| Windows | 再生中に端子の用途を変える（ドライバの設定でライン出力 ↔ ヘッドホン） | `CHANGED` で新しい種類、または LOST のあと開き直し（どちらが来たか書き留める） | 未確認 |
| macOS | Intel の内蔵スピーカー / ヘッドホン端子（挿すと切り替わるか） | 1 / 1 → 4 / 1 | 未確認 |
| macOS | Apple シリコンの内蔵スピーカー / ヘッドホン | 1 / 1、4 / 1 | 未確認 |
| macOS | AirPods | 9 / 4 / 2（形は不明） | 未確認 |
| macOS | HDMI のディスプレイ | 7 / 6 / 2 | 未確認 |
| macOS | USB DAC | 13 / 3 / 2 | 未確認 |
| macOS | AirPlay | 14 / 12 / — | 未確認 |
| macOS | Audio MIDI 設定でスピーカー構成を変える | `CHANGED`、配置が変わる | 未確認 |
| iOS | 内蔵スピーカー / 受話口 | 1 / 1、2 / 1 | 未確認 |
| iOS | 有線ヘッドホン | 4 / 0 | 未確認 |
| iOS | Bluetooth A2DP / LE | 9 / 4 か 5 | 未確認 |
| iOS | Bluetooth HFP | 11 / 4 | 未確認 |
| iOS | AirPlay / CarPlay | 14 / 12、15 / 0 | 未確認 |
| iOS | USB オーディオ / HDMI アダプタ | 13 / 3、7 / 6 | 未確認 |
| Linux | HDA のアナログ出力（`hw:`） | 0（不明） | 未確認 |
| Linux | `hdmi:` と HDA の HDMI の `hw:` | 7（PCM の id が "HDMI n" のとき） | 未確認 |
| Linux | USB DAC の `hw:` | 13 / 3 | 未確認 |
| Linux | PulseAudio / PipeWire の既定 | 0（不明） | 未確認 |

期待する値は、実装した対応表（`platform/src/common/device_kind.cpp`、`platform/test/device_kind_test.cpp`）から書いた。
資料で確かめられなかった OS の定数はソースに `UNVERIFIED(` の印がある。Android はバックエンドが無いので、ホストが
`AudioDeviceInfo.getType()` と `CHANNEL_OUT_*` の値を `snd_report_output_device` の `raw_type` / `raw_channel_mask`
（`raw_source = SND_DEVICE_RAW_ANDROID`）で渡す。全部の確認項目（OS ごとの細かい場面、聞こえ方）は
`spec/interface/acceptance/device-adaptive-audio.md` の「実機で確かめること」にある。

### サラウンドの機器で後方へ配置するには

描画のチャンネル数（`snd_config.output_channels`）は `snd_create` で決まり、あとから変わらない。**既定（2 チャンネル）では、
5.1 / 7.1 の機器でも音を後方へ配置しない**（照会の状態に `SND_OUTPUT_PROFILE_FLAG_SURROUND_FALLBACK` が立つ）。
機器の配置は `snd_create` のあとでしか分からないので、作った直後に照会し、サラウンドなら作り直す。バンクを読む前に行う:

```cpp
snd_config cfg;
snd_config_init(&cfg);
snd_system* sys = nullptr;
snd_create(&cfg, nullptr, nullptr, &sys);
// 自分の出力機器を渡すゲーム（cfg.output.device）は、ここで snd_report_output_device で配置（speaker_mask）を報告する。
// 報告しなければ配置は不明のまま（この手順は作り直さない）。
snd_update(sys);  // 最初の更新で機器の情報がそろう
snd_output_device_info info{};
info.struct_size = sizeof info;
snd_get_output_device_info(sys, &info);
uint32_t wanted = 0;
if (info.speaker_layout == SND_SPEAKER_LAYOUT_SURROUND_7) wanted = 8;
else if (info.speaker_layout == SND_SPEAKER_LAYOUT_SURROUND_5) wanted = 6;
else if (info.speaker_layout == SND_SPEAKER_LAYOUT_QUAD) wanted = 4;
if (wanted != 0 && info.render_channels == 2) {
  snd_destroy(sys);
  cfg.output_channels = wanted;
  snd_create(&cfg, nullptr, nullptr, &sys);  // これで SND_OUTPUT_PROFILE_FLAG_SURROUND_ACTIVE になる
}
// ここからバンクを読む
```

- ゲームの途中でサラウンドの機器に替わったとき（`snd_set_device_callback` の通知）も、後方へ配置するには同じ作り直しが要る。
  自動では作り直さない。
- プロジェクトのバスのチャンネル数をステレオに決め打ちしない（`channels` を書かない = 親と同じ。マスターは描画に従う）。
- 描画が機器より広いとき（6 チャンネルの描画を 2 チャンネルの機器へ）は、`output_downmix` が 1（既定）なら ITU の係数で畳む。
- **Linux（ALSA）ではこの手順は作り直さない。** Sonus の ALSA のバックエンドはスピーカーの配置を読まない（マスクはいつも 0、
  配置は不明）。そのため `SURROUND_FALLBACK` も `SURROUND_ACTIVE` も立たず、Sonus の OS のバックエンドが動いている間はゲームが
  配置を報告することもできない（`SND_ERR_UNSUPPORTED`）。後方への配置は描画のチャンネル数だけで決まる（モックの機器で確かめた。
  実機では動かしていない）。ただし ALSA のバックエンドは描画の WAVE の順（L R C LFE BL BR、8 チャンネルは SL SR を足す）をそのまま
  書き、チャンネルマップを読みも設定もしない。ALSA の標準の順（FL FR RL RR FC LFE、7.1 は SL SR を足す。surround51 / surround71、
  HDA のアナログ出力と HDA の HDMI（既定の対応）、PulseAudio / PipeWire の `default`）の PCM では、6 / 8 チャンネルで作っても後ろの音は
  センターと LFE に出る。HDMI でもドライバによって順が違う（カーネルのソース v6.6 では、ASoC の HDMI は CEA の順 FL FR LFE FC RL RR で、センターと LFE が入れ替わる。古い NVIDIA の HDA の HDMI は FL FR FC LFE RL RR）。どの PCM がどの順を取るかは実物のカードでは確かめていない。`output_channels` を 6 / 8 にして作るのは、WAVE の順を取る PCM（たとえば USB Audio Class の機器。確かめて
  いない）のときだけ意味がある。ALSA のチャンネルマップを読むかどうか（O16）と、チャンネルの順をどうするか（O17）は、オーナーが
  決める（既定はどちらも何もしない）。
- この手順は `integration_device_profile_acceptance_test`（`Acceptance.SurroundNeedsAWideRender`）と `api_output_profile_test`
  （`SurroundRecipe`）がモックの機器で確かめている。実際の 5.1 / 7.1 の機器では未確認。

## ディレクトリ構成

```
contract/            凍結した契約（ヘッダのみ）。誰も直接編集しない
  public/include/snd/      公開 C API（*.h）、C++ API（*.hpp）、拡張 IF（ext/）
  internal/include/snd/    内部 IF（internal/）、バンクとライブリンクの形式（format/）
  test/                    契約の自己検査（ハッシュ、配置、所有者、コンパイル失敗の確認）
base/ platform/ jobs/ io/ codec/ dsp/ bank/ core/ source/ music/ api/ physics/ livelink/ buildtool/
                     モジュール（設計書 12.1）。各自 include/snd/<module>/, src/, test/ を持つ
tool/                オーサリングツール（段階2: ミキサーとプロファイラ、UI は Tela）
tests/
  framework/         テストランナー、ゴールデン音声比較、RT 安全性の記録とフック
  mocks/             無音出力デバイス、メモリ FS、決定論ジョブシステム
  selftest/          枠組みとモックのテスト
  integration/       モジュールをまたぐテスト
cmake/               共通のビルド設定（警告、サニタイザ、モジュール・テストの関数）
third_party/         サードパーティ（libopus だけ。Git サブモジュール、版と取得元は third_party/opus.md）
spec/                設計書と契約の仕様書
```

モジュールの依存はルートの `CMakeLists.txt`（`SND_MODULE_DEPS_*`）に 1 か所だけ書いてあり、各モジュールの
`CMakeLists.txt` は自分のソースを並べるだけでよい。全モジュールを束ねたライブラリは `sonus`（`api/compose/`）。

## 契約の凍結ルール

- `contract/`、モジュール依存表、`spec/interface/` の仕様書は凍結されている。変更は
  「変更提案 → 影響するモジュールの合意 → 版を上げて反映」の手順に限る（設計書 12.4、`CONTRACTS.md` 2 節）。
- 版は 3 系統: 契約（`SND_CONTRACT_VERSION`）、バンク形式、ライブリンク。追加だけなら minor、それ以外は major。
- 設計書で決まっていなかった点の決定（D-xx）と、設計書の矛盾・不足（G-xx）は `CONTRACTS.md` にある。
- テーブル列の所有者はコンパイル時に検査される（`WriteColumn<System, Column>` / `ReadColumn<System, Column>`）。

## サードパーティのライセンス

`SND_CODEC_OPUS=ON`（既定）でビルドした Sonus（ランタイム・`sonus-build`）は libopus を静的にリンクしている。
Sonus を組み込んだゲームやツールを配布するときは、ソース・バイナリのどちらでも、libopus の著作権表示・条件・免責
（`third_party/opus/COPYING` の全文）を配布物の文書（クレジット、ライセンス一覧など）に含めること（BSD 3 条項の第 1・2 項）。
libopus の貢献者の名前を、配布物の宣伝・推奨に許可なく使ってはならない（第 3 項）。

| ライブラリ | 版 | ライセンス | 全文 | 備考 |
| --- | --- | --- | --- | --- |
| libopus | 1.5.2 | BSD 3 条項（"Copyright 2001-2023 Xiph.Org, Skype Limited, Octasic, Jean-Marc Valin, Timothy B. Terriberry, CSIRO, Gregory Maxwell, Mark Borgerding, Erik de Castro Lopo, Mozilla, Amazon"） | `third_party/opus/COPYING` | Opus の特許は IETF に宣言された条件で無償許諾（`third_party/opus/LICENSE_PLEASE_READ.txt`、https://opus-codec.org/license/ ） |

`SND_CODEC_OPUS=OFF` のビルドには libopus のコードは入らない（表示も不要）。
