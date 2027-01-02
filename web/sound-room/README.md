# 音の調整室（Mj BGM 調整室）

ゲームの音をブラウザで調整するページ。BGM の画面では、5曲を途切れずに切り替え、パートの出し入れと音色の調整ができる。
効果音の画面では、数式（`.se`）の部品を並べて音を作り、WAV から数式の下書きを作り、差を測って書き出せる。
楽器の画面（`#inst`）では、ヴァイオリン・ピアノ・鉄琴・木琴・トランペット・リコーダーの6楽器をそれぞれ独立に単音試聴・音色調整できる（すべて数式合成、録音素材なし）。

**はじめて触る人は、先に [`HANDOFF.md`](HANDOFF.md)**（今の状態、直し方、守ること）。

**このフォルダがページの正本。** Cloudflare と Claude の Artifact「Mj BGM 調整室」は、ここから出す写し。
静的ファイルだけで動き、サーバーの処理も D1 も使わない。作った音は開いた人のブラウザにだけ残る。

ここに入っている曲、声と楽器の係数（`songs.json`）、効果音（`sounds.json`、`wav/`）は作品「Mj」のもの。
Sonus のランタイムには作品のデータを入れない決まり（`CONTRACTS.md` D-271）なので、ランタイムのビルドからは参照しない。

## ファイル

| 場所 | 中身 | もと |
| --- | --- | --- |
| `public/index.html`、`se.css`、`se-app.js` | 画面の骨組みと効果音の画面 | 手で書く |
| `public/inst.js`、`inst-app.js`、`inst.css` | 6楽器の独立単音試聴・音色調整画面（`#inst`）と GM 74 リコーダー数式モデル | 手で書く |
| `public/app.js`、`bgm.css` | BGM の画面 | LUDIARS/Ergo `tools/studio/plugins/bgm_lab/page/` と同じ物（030b07e で一致） |
| `public/engine.js` | BGM の再生器。Sonus の `music/src/score` を WebAssembly にした**生成物** | 下の「engine.js を作り直す」 |
| `songs/*.json` | **BGM の元。** 曲ごとの音符、操作、テンポ、つなぎと、楽器・声の係数、開始演出 | 手で直す |
| `public/songs.json` | `songs/` から作る**生成物**。楽譜データは Sonus の形（1曲 10,000 バイトまで） | `node tools/songs.js build`。形は Ergo `spec/feature/tool/bgm_lab.md` |
| `public/se.js`、`fit.js`、`se-worker.js` | 効果音の計算と、WAV からの数式づくり | LUDIARS/Officina `.agents/skills/sonus-se/tools/`（`se.hpp`、`fit.hpp`）を JavaScript に移した物 |
| `public/sounds.json`、`wav/` | 効果音12個の数式と元の WAV、新しく作るときのひな形 | |
| `public/host.js` | 保存先とファイルの渡し方。**置き場所で変わるのはここだけ** | Web サーバー用 |
| `public/_headers` | Cloudflare が付けるヘッダー（CSP ほか） | |
| `hosts/artifact.js` | 公開の Artifact 用の `host.js`。保存はブラウザの中だけ | |
| `hosts/artifact-private.js` | 自分だけの Artifact「Mj 音の調整室」用。保存は持ち主だけが読める場所 | |
| `hosts/sites/` | ChatGPT Sites 用。`host.js`、保存の入口の見本（D1）、指示文のひな形 | |
| `tools/` | 元と生成物をつなぐ道具と、もとの計算との比べ（`HANDOFF.md`） | |
| `wrangler.jsonc` | Cloudflare Workers（静的アセット）の設定 | |
| `test/` | 自動の確認 | |

## 確かめる

Node.js 22.13 以上で、このフォルダから:

```sh
npm ci
npm test       # 音の計算、BGM の元と生成物、画面の操作（jsdom）、Sites の保存の入口、wrangler dev での配信とヘッダー
npm run dev    # 手元で開く（http://localhost:8787）
```

見た目、実際に鳴る音、iPhone での動きは自動では確かめられない。ブラウザで開いて見る。

## Cloudflare に出す

Workers の静的アセットを使う。Cloudflare は新しいものには Pages より Workers を勧めていて、静的アセットへのリクエストと保存は無料
（[料金](https://developers.cloudflare.com/workers/static-assets/billing-and-limitations/)、2027-01-02 に確認）。
名前は `sonus-sound`、`workers.dev` のアドレスで、だれでも開ける。試験運用の間は検索に出さない（`_headers` の `X-Robots-Tag`）。
外して検索に出すときは、その行を消す。

手で出す: `npx wrangler login` のあと `npm run deploy`。

GitHub とつないで、`main` が変わるたびに自動で出す:

1. Cloudflare の画面で **Workers & Pages** → `sonus-sound` → **Settings** → **Build** を開き、GitHub の `LUDIARS/Sonus` をつなぐ。
2. 監視する枝は `main`。リポジトリの既定の枝は別の物なので、必ず選び直す。
3. Root directory は `web/sound-room`、Build command は空、Deploy command は `npx wrangler deploy`。
4. Build watch paths は `web/sound-room/*` だけにする。C++ の変更では動かない。
5. `main` 以外の枝のビルド（Preview Builds）は切る。切らないと、PR に「Workers Builds: sonus-sound」の失敗が付く。
   プレビュー用の `wrangler preview` は `wrangler.jsonc` に `previews` の設定を求めるが、このページでは使わないので置いていない。
   `main` の配備は別の命令（`npx wrangler deploy`）なので、この失敗とは別に見る。

Worker の名前は `wrangler.jsonc` の `name` と同じでなければならない。

## Artifact と Sites に出す

```sh
node tools/bundle.js artifact <出力先>          # 公開の「Mj BGM 調整室」。使う機能の宣言は downloads だけ
node tools/bundle.js artifact-private <出力先>  # 自分だけの「Mj 音の調整室」。宣言は db、downloads、user
node tools/bundle.js sites <出力先>             # ChatGPT に渡す指示文と一式。zip にして渡す
```

`main` が変わっても、Artifact と Sites は自動では変わらない。出し直すのは持ち主か、持ち主の Claude・ChatGPT。

## engine.js を作り直す

Sonus の `music/src/score` か、Ergo の `tools/studio/plugins/bgm_lab/engine/engine.cpp` を変えたときだけ。
wasm32-wasi 向けの clang が要る。無ければ PyPI の `ziglang` で足りる。

```sh
python3 -m pip install ziglang
printf '#!/bin/sh\nexec python3 -m ziglang c++ "$@"\n' > /tmp/wasm-cxx && chmod +x /tmp/wasm-cxx
SONUS_DIR=<Sonus> WASM_CXX=/tmp/wasm-cxx sh <Ergo>/tools/studio/plugins/bgm_lab/engine/build.sh   # <Ergo> の page/engine.js ができる
node tools/engine.js <Ergo>/tools/studio/plugins/bgm_lab/page/engine.js                          # 今の物と同じ音かを比べる
```

今の `engine.js` は Ergo 030b07e の物と1バイトも違わない。Sonus acf4849 と Ergo 030b07e から `ziglang` 0.17.1 で作り直すと、
コンパイラが違うのでファイルは同じにならないが、5曲の音の差は -75 dB 以下だった（2027-01-02）。

## 保存の注意

- 保存は開いた人のブラウザの `localStorage`。端末をまたがず、ブラウザのデータを消すと無くなる。しばらく開かないと消すブラウザもある。残す音は書き出す。
- アドレスが変わると、前のアドレスで保存した音と調整値は見えない。

## クレジット

- 声: VOICEVOX:ずんだもん、VOICEVOX:東北きりたん（合成した歌声を解析した係数。音声そのものは入っていない）
- 楽器の解析元: VSCO 2 CE（Versilian Studios、CC0）
- 原曲: モーツァルト 交響曲第40番 第1楽章

同じ表示をページの下（`songs.json` の `notice`）にも出している。
