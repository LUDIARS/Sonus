# 作業途中の差分

2026-12-02 に作業を止めたとき、子セッションの手元にあって共有ブランチに入れられる状態ではなかった変更を、patch のまま残したもの。
**どれも検証が済んでいない。** そのままコミットしないで、当ててから、ビルド・全テスト・Praesidium を通して、通ったものだけを共有ブランチへ push する。

当て方（リポジトリの直下で）:

```
git apply --check spec/handoff/device-adaptive-audio/wip/<名前>.patch   # 当たるかだけ見る
git apply --3way  spec/handoff/device-adaptive-audio/wip/<名前>.patch
```

3 つとも、patch を足したコミット（48ffc5c）の時点でそのまま当たることを `git apply --check` で確かめてある。当てたあとのビルドとテストは、統括は確かめていない（下の表の「確かめてあること」は書いた子セッションの報告）。

| patch | 作った時点 | 触るファイル | 確かめてあること | 足りないこと |
| --- | --- | --- | --- | --- |
| `WP-08-api-tests.patch` | 3d4fba6 | `api/test/api_downmix_test.cpp`、`api/test/api_output_profile_test.cpp`、`api/test/CMakeLists.txt`、`praesidium.json` | 最後の編集（チャンネル数が変わる場合の規則の書き直し）の前の版は gcc と clang 18 でコンパイルできた。その版で `EveryPair` は 500 回中 500 回、短い設定の場合は負荷をかけて 100 回中 100 回通った。「保つ」の 2 件は gcc と clang 18 でコンパイルできた | 最後の編集のあとはコンパイルしていない。チャンネル数が変わる場合の新しい規則と「保つ」の 2 件は一度も動かしていない。全体のテスト、サニタイザ、Release、Praesidium |
| `WP-09-independent-tests.patch` | 7adf228 | `bank/test/indep_oprf_test.cpp`（新規、20 件）、`buildtool/test/indep_output_profile_test.cpp`（新規、17 件）、それぞれの `CMakeLists.txt` | gcc でコンパイルでき、20 件中 20 件、17 件中 17 件が通った | `praesidium.json` に単位が無い（新しい `.cpp` を単位なしで push すると Praesidium がエラーを返す）。clang、サニタイザ、繰り返し（単独 100 回、4 並列 × 30 回）、壊したコードで落ちるかの確認。core のテスト（`indep_core_output_profile_bank_test`）と結合テストは書いていない |
| `WP-10-livelink-1.2.patch` | 3d4fba6 | `contract/internal/include/snd/format/livelink_protocol.hpp`、`core/src/live_link.cpp`、`livelink/include/snd/livelink/{client,record_format,replayer,wire}.hpp`、`livelink/src/{client,command_check,record_format,replayer,runtime,server,wire}.cpp` | gcc の Debug でコンパイルできた。`ctest -R '^(livelink_|indep_s7|contract|api_)'` を 1 回: 55 件中 49 件。落ちた 6 件は、プロトコルの minor を固定しているテストと、Begin の直後の記録の並びを固定しているテスト | 新しい動作の全部（3 つのメッセージ、上書きの付け外し、再生の開始状態、ビットまで一致することの確認、`OPRF` のセルのライブ編集、ファズ）。新しいテスト、文書、版を固定しているテストの直しは書いていない。clang、サニタイザ、ツール込みの構成、Release、Praesidium |

注意:

- `WP-10-livelink-1.2.patch` は凍結ヘッダ（`livelink_protocol.hpp`）の minor を 1.1 から 1.2 に上げる。指示書と `FINAL.md` 1.8 節の決まりで、この変更は CONTRACTS.md の冒頭の行と 7 節の行と同じコミットに入れる。
- 独立テストの patch（09）は、実装を読まずに仕様から書いたもの。続きを書く人も、書き終えるまで実装とそのテストを読まない。
- patch を当てて使い終えたら、このディレクトリから消す。
