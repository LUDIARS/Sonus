# Sonus

ゲーム向けの C++ サウンドランタイム。データ指向設計（SoA のテーブルをシステムが順に処理する）で、
オーディオ処理の時間とメモリを固定の上限内に収める。調整はスタンドアロンのオーサリングツールから、
実行中のゲームにライブ接続して行う。

- 設計書（正本）: [`spec/architecture/design.md`](spec/architecture/design.md)
- 契約（凍結済みのインターフェース・スキーマと、その変更手順）: [`spec/interface/CONTRACTS.md`](spec/interface/CONTRACTS.md)
- バンク形式: [`spec/interface/bank-format.md`](spec/interface/bank-format.md)
- ライブリンク: [`spec/interface/livelink-protocol.md`](spec/interface/livelink-protocol.md)

契約は版 1.2。設計書 15.1 の段階0〜6（契約の凍結、基盤、コア、カバレッジ、音楽と物理、ツール、拡張）を実装し、
段階7 の並列セッション（A: physics、B: カバレッジ、C: ツール、D: Source・DSP の拡張）を `main` に統合した。
出力バックエンドは ALSA、WASAPI、Core Audio、Web Audio（Emscripten）。各段階の決定は `CONTRACTS.md`、
受け入れの記録は `spec/interface/acceptance/`、最新の検証結果は `spec/handoff/verify-2026-12-09-windows.md`。

## ビルドとテスト

必要なもの: CMake 3.24 以上、Ninja、C++20 / C11 コンパイラ（gcc 13、clang 18 で確認）。サードパーティ依存は
上流の libopus だけ（`third_party/opus/` の Git サブモジュール、ソースからビルドする。`SND_CODEC_OPUS=OFF` で外せる。下の「サードパーティのライセンス」）。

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

| オプション | 既定 | 内容 |
| --- | --- | --- |
| `SND_BUILD_TESTS` | ON | テスト、モック、テスト枠組みをビルドする |
| `SND_NO_EXCEPTIONS` | ON | `-fno-exceptions -fno-rtti` |
| `SND_WERROR` | ON | 警告をエラーにする（`-Wall -Wextra -Wpedantic` ほか） |
| `SND_SANITIZE` | 空 | `address,undefined` または `thread` |
| `SND_RT_CHECKS` | テスト時 ON | RT 安全性の検出フック。OFF なら完全に消える |
| `SND_LIVELINK` | ON | ライブリンクを含める（リリースでは OFF） |
| `SND_BUILD_TOOL` | OFF | オーサリングツール `sonus-tool`（段階2: ミキサーとプロファイラ）。LUDIARS Tela が要る（下記） |
| `SND_CODEC_OPUS` | ON | Opus コーデック（同梱の libopus 1.5.2 をビルドする）。OFF なら Opus のデコーダ・エンコーダは無い（CONTRACTS.md D-56） |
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
third_party/         同梱のサードパーティ（libopus だけ。SONUS_README.md に版と除いたファイル）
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
