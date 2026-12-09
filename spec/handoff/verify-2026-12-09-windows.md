# main の検証（Windows、2026-12-09）

`origin/main` の `959d6b1`（Web Audio 出力の追加）を Windows で設定・ビルド・テストした記録。
直したのは 1 か所（下の 2.1）で、それ以外は文書だけ。

## 1. 環境と結果

- Windows 11 Pro（10.0.26300）、x64、16 スレッド。CMake 4.4.4、Ninja 1.13.2。
- 開発者モードは無効、管理者でないシェル。
- `git submodule update --init third_party/opus` が要る（新しい worktree では空のまま。configure がそう言って止まる）。

| 構成 | ビルド | CTest（登録 / 実行 / 通過 / Skipped / Disabled / 失敗） |
| --- | --- | --- |
| clang-cl 23.1.3、Debug | 警告 0 | 301 / 300 / 278 / 21 / 1 / **1**（`api_host_fs_test`） |
| clang-cl 23.1.3、Release、`SND_BUILD_TOOL_CORE=ON`（直す前） | 警告 0 | 373 / 364 / 293 / 64 / 9 / **7**（SEGFAULT 6、`api_host_fs_test`） |
| clang-cl 23.1.3、Release、`SND_BUILD_TOOL_CORE=ON`（直した後） | 警告 0 | 373 / 364 / 299 / 64 / 9 / **1**（`api_host_fs_test`） |
| MSVC 14.29（VS 2019）、Debug | ライブラリは通る。テストの 10 ファイルが止まる | 未実行 |

MSVC 14.52（VS 2026）はこの PC に無いので試していない（`979a121` の記録では Debug・Release とも通過）。

## 2. 見つかったこと

### 2.1 clang-cl の Release で Opus と DSP のテストが落ちる（直した）

`codec_indep_opus_layout_test`、`codec_indep_opus_decode_test`、`codec_indep_opus_recheck_test`、`dsp_test`、
`dsp_test_scalar`、`integration_indep_opus_bank_test` が `0xC0000005`（アクセス違反）で落ちる。Debug では落ちない。

- cdb で取ったスタック: `opusref::Encode` の中の `std::make_unique<ce::OpusEncoded>()` で
  `movaps xmmword ptr [rax+40h]` が 16 バイト境界でない番地（`…2938`）に書いている。
- 原因: テスト枠組みが置き換える `operator new`（`tests/framework/src/rt_hooks_new.cpp`）が、Windows では
  `_aligned_malloc(n, alignof(std::max_align_t))` で確保していた。MSVC x64 の `max_align_t` は `double` で 8 バイト。
  clang-cl は `operator new` の戻り値が `__STDCPP_DEFAULT_NEW_ALIGNMENT__`（x64 で 16）に揃うと仮定し、`/O2` で
  新しいオブジェクトの初期化に整列前提の SSE ストアを出す。`cl` はこの仮定をしないので MSVC では表に出なかった。
- 直し: Windows の `SND_RAW_MALLOC` の整列を `__STDCPP_DEFAULT_NEW_ALIGNMENT__` にした。6 件とも通る。
- 影響はテストの実行ファイルだけ（製品のライブラリは `operator new` を置き換えない）。
- **`tests/framework/` は凍結ファイル**（`CONTRACTS.md` 1 節）。`979a121` と同じく、ユーザーの承認が要る変更として扱う。
  既存のアサーションは変えていない。

### 2.2 `api_host_fs_test` は Windows でシンボリックリンクを作れないと落ちる（未対応、文書に記載）

`ApiHostFs.PathsStayInsideTheRoot` がテストの準備でシンボリックリンクを 3 つ作り、作れないと `SND_REQUIRE(d.linksOk)` で
失敗する。Windows では開発者モードか管理者権限が無いと `create_symlink` が失敗する。製品の不具合ではない。
README に前提として書いた。テスト枠組みにはテストの中から Skipped にする仕組みが無いので、テストは変えていない
（直すなら「リンクを作れない環境ではリンクの行だけ飛ばす」が候補。判断は持ち主に任せる）。

### 2.3 Windows では tool のテストの大半が動いていない

POSIX 専用のヘッダを使うテスト 54 本は Windows ではビルドされず Skipped になる（configure の一覧）。
`SND_BUILD_TOOL_CORE=ON` の Release で `tool_*` / `buildtool_*` は **通過 27、Skipped 46、Disabled 9**。
`tool/test/tool_fixture.hpp` と `doc_fixture.hpp` を使うテストが全部外れるため、ツールの核（モデル、ライブ反映、
エディタ、記録と再生）は Windows では検証されていない。`979a121` の「tool_* / buildtool_* の 73 件すべて通過」は
Skipped を含めた数と読める。ほかに `dsp/test/indep_effects_test.cpp`、`io` の既定ファイルシステム、
`codec_opus_test` も Windows では外れる。

### 2.4 MSVC 14.29 ではテストがビルドできない

ライブラリは警告 0 で通る。テストの 10 ファイル（`contract/test/c_api_check.c`、`contract11_test.cpp`、
`indep_contract11_test.cpp`、`tests/selftest/runner_selftest.cpp`、`platform/test/simd_test.cpp`、
`dsp/test/indep_contract11_dsp_test.cpp`、`core/test/indep_g2_config_test.cpp`、`api/test/api_create_test.cpp`、
`api/test/indep_runtime_test.cpp`、`api/test/indep_host_output_test.cpp`）が、古い `cl` の C4127（条件式が定数）などと
`/WX` で止まる。`indep_runtime_test.cpp(134)` は C2101。README に「テストまで回すなら 14.52 以上か clang-cl」と書いた。

### 2.5 README が古かった（直した）

- 冒頭の現況が「段階0 が終わった状態」のままだった。段階0〜6 と段階7 の統合が済んだ現況に直した。
- Windows 節が「MSVC の `cl` / `clang-cl` は使えない」「全テストはビルドできない」のままだった（`979a121` 以前の記述）。
  MSVC / clang-cl での手順、確認済みの版、Skipped の扱い、`api_host_fs_test` の前提に書き直した。

## 3. 再現の手順

```bat
call "<VS>\VC\Auxiliary\Build\vcvars64.bat"
set PATH=C:\Program Files\LLVM\bin;%PATH%
git submodule update --init third_party/opus
cmake -S . -B build-rel -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl -DSND_BUILD_TOOL_CORE=ON
cmake --build build-rel
ctest --test-dir build-rel -j 16 --output-on-failure
```

## 4. 試していないこと

- MSVC 14.52（VS 2026）、MinGW gcc、Linux、macOS、Emscripten（Web Audio）。
- 実デバイスで鳴らすテスト（`SND_DEVICE_TEST=1`）、サニタイザ（`SND_SANITIZE`）、`SND_BUILD_TOOL=ON`（Tela が要る）。
- PR #17（契約 1.3、作業停止中）は対象外。
