# Augur のテスト台帳と Revisor の部分テスト

Sonus は Revisor ワークフローで審査する。Revisor は Anatomia が決めた変更ドメインごとに、
`augur tests run --bundle domain:<name>` でそのドメインのテストだけを実行する
(Revisor `spec/feature/review-plan.md` SPEC-AUGUR-DOMAIN-TEST-BUNDLES)。

## ファイル

| ファイル | 中身 | 作り方 |
| --- | --- | --- |
| `spec/domains/*.domain.json` | ドメイン = 設計書 12.1 のモジュール (+ test-support / build-system / vendored-third-party / specification) | 手で書く |
| `.anatomia/layers.json` | Anatomia の層 (プログラムドメイン) | `sync_ledger.mjs` |
| `.augur/tests.jsonl` | CTest の各テスト 1 行 (速度・負荷のテストは Release の行も) | `sync_ledger.mjs` |
| `.augur/tests.config.json` | Augur のリポ設定 | 手で書く |
| `praesidium.json` | Revisor の Praesidium が C/C++ を解析する設定 (全 translation unit) | `sync_ledger.mjs` |
| `tools/augur/run_test.cmake` | 台帳の 1 行が呼ぶ実行スクリプト | — |

## テストを足した・消したとき

```
node tools/augur/sync_ledger.mjs          # 台帳・層・praesidium.json を作り直す
node tools/augur/sync_ledger.mjs --check  # 作り直しが要るかだけを見る (差分があれば exit 1)
```

生成したファイルの差分を同じ PR に含める。台帳を手で編集しない。

## ドメインの付け方

- 各テストのドメインは、そのテストが実行するファイル (実行ファイル、fixture の準備をするテストの実行ファイル) が
  リンクする全ターゲットのモジュール。CMake の file API の依存関係から求める。base を変えると base をリンクする
  全モジュールのテストが、physics だけを変えると physics のテストだけが選ばれる。
- `contract` (ヘッダだけの INTERFACE ターゲット) と `build-system` は全テストに付く。
- Windows で POSIX 専用として外したテスト (Skipped) はリンク関係を持たないので、自分のモジュールだけに付く。

## 実行

`run_test.cmake` は `build-augur-debug` (または `build-augur-release`) を初回に configure し、
その行のテストが使うターゲットだけをビルドして `ctest -R ^<名前>$` を実行する。2 件目以降は増分ビルド。

```
cmake -DSND_TEST=physics_api_test -DSND_CONFIG=Debug -DSND_TARGETS=physics_api_test -P tools/augur/run_test.cmake
node <Augur>/bin/augur.mjs tests run --repo . --bundle domain:physics --json
```
