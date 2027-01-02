# 音の調整室（Mj BGM 調整室）

ゲームの音をブラウザで調整するページ。BGM の画面では、5曲を途切れずに切り替え、パートの出し入れと音色の調整ができる。
効果音の画面では、数式（`.se`）の部品を並べて音を作り、WAV から数式の下書きを作り、差を測って書き出せる。

**このフォルダがページの正本。** Cloudflare と Claude の Artifact「Mj BGM 調整室」は、ここから出す写し。
静的ファイルだけで動き、サーバーの処理も D1 も使わない。作った音は開いた人のブラウザにだけ残る。

ここに入っている曲、声と楽器の係数（`songs.json`）、効果音（`sounds.json`、`wav/`）は作品「Mj」のもの。
Sonus のランタイムには作品のデータを入れない決まり（`CONTRACTS.md` D-271）なので、ランタイムのビルドからは参照しない。

## ファイル

| 場所 | 中身 | もと |
| --- | --- | --- |
| `public/index.html`、`se.css`、`se-app.js` | 画面の骨組みと効果音の画面 | 手で書く |
| `public/app.js`、`bgm.css` | BGM の画面 | LUDIARS/Ergo `tools/studio/plugins/bgm_lab/page/` と同じ物（030b07e で一致） |
| `public/engine.js` | BGM の再生器。Sonus の `music/src/score` を WebAssembly にした**生成物** | 下の「engine.js を作り直す」 |
| `public/songs.json` | 5曲の楽譜データ、つなぎ、楽器と声の係数 | 形は Ergo `spec/feature/tool/bgm_lab.md` |
| `public/se.js`、`fit.js`、`se-worker.js` | 効果音の計算と、WAV からの数式づくり | LUDIARS/Officina `.agents/skills/sonus-se/tools/`（`se.hpp`、`fit.hpp`）を JavaScript に移した物 |
| `public/sounds.json`、`wav/` | 効果音12個の数式と元の WAV、新しく作るときのひな形 | |
| `public/host.js` | 保存先とファイルの渡し方。**置き場所で変わるのはここだけ** | Web サーバー用 |
| `public/_headers` | Cloudflare が付けるヘッダー（CSP ほか） | |
| `hosts/artifact.js` | Artifact 用の `host.js` | |
| `wrangler.jsonc` | Cloudflare Workers（静的アセット）の設定 | |
| `test/` | 自動の確認 | |

## 確かめる

Node.js 22 以上で、このフォルダから:

```sh
npm ci
npm test       # 音の計算、画面の操作（jsdom）、wrangler dev での配信とヘッダー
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
5. `main` 以外の枝のビルドは切る。

Worker の名前は `wrangler.jsonc` の `name` と同じでなければならない。

## Artifact に出す

`public/` から `_headers` を除いた全部を出し、`host.js` だけ `hosts/artifact.js` の中身にする。使う機能の宣言は `downloads` だけ。

## engine.js を作り直す

Sonus の `music/src/score` を変えたときだけ。Ergo の `tools/studio/plugins/bgm_lab/engine/build.sh` に、`wasm32-wasi` 向けの clang と
`SONUS_DIR`（Sonus のチェックアウト）を渡す。出来た `page/engine.js` をここへ写す。

今の `engine.js` は Ergo 030b07e の物と1バイトも違わない。中身に版の記録はなく、作られた日から、もとの Sonus は楽譜データの BGM を入れた
2026-12-29 の版（ffd31e0、PR #28 まで）と考えられる。作り直して一致するかは確かめていない。

## 保存の注意

- 保存は開いた人のブラウザの `localStorage`。端末をまたがず、ブラウザのデータを消すと無くなる。しばらく開かないと消すブラウザもある。残す音は書き出す。
- アドレスが変わると、前のアドレスで保存した音と調整値は見えない。

## クレジット

- 声: VOICEVOX:ずんだもん、VOICEVOX:東北きりたん（合成した歌声を解析した係数。音声そのものは入っていない）
- 楽器の解析元: VSCO 2 CE（Versilian Studios、CC0）
- 原曲: モーツァルト 交響曲第40番 第1楽章

同じ表示をページの下（`songs.json` の `notice`）にも出している。
