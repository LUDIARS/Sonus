# 音の調整室の引き継ぎ

このフォルダだけを見て、確認、修正、出し直しができるようにするための文書。2027-01-02 時点。
ファイルの一覧と出し方は [`README.md`](README.md) にある。

## 今の状態

| 置き場所 | 中身 | 更新のしかた |
| --- | --- | --- |
| GitHub `LUDIARS/Sonus` の `main`、`web/sound-room/` | **正本** | PR |
| Cloudflare Workers `sonus-sound`（workers.dev） | `public/` そのまま。だれでも開ける。配備の作業は別に進んでいる | `main` から（`README.md` の「Cloudflare に出す」） |
| Claude の Artifact「Mj BGM 調整室」（公開） | `tools/bundle.js artifact` の中身と1バイトも違わない | 手で出し直す |
| Claude の Artifact「Mj 音の調整室」（持ち主だけ） | `tools/bundle.js artifact-private` の中身と1バイトも違わない。保存されたデータは無い | 手で出し直す |
| ChatGPT Sites | まだ作っていない。指示文と一式は `tools/bundle.js sites` | ChatGPT に渡す |

## まず確かめてほしいこと

自動の確認は全部通っているが、次は人の目と耳が要る。この文書を書いた時点では未確認。

1. 本物のブラウザ（PC と iPhone の Safari）で、BGM と効果音の両方の画面が崩れず、音が鳴る。iPhone は消音スイッチに注意。
2. CSP（`public/_headers`）が付いた配信で、ブラウザのコンソールにエラーが出ない。
3. 効果音の点を指で引ける。幅 360 px で横にはみ出さない。
4. 書き出した zip を iPhone で開ける。
5. Sites 用の指示文を ChatGPT で実行して、そのとおりにできる。

`public/engine.js` は、楽器の響きを変える PR #30 より前の Sonus から作った物。#30 が `main` に入ったら、作り直すまで、
ページの BGM や楽器調整室の音は #30 反映前の Sonus のまま（`README.md` の「engine.js を作り直す」。`tools/engine.js` の比べは、音が変わるので NG と出る。耳で確かめる）。
楽器調整室（`#inst`）では PR #30 を混合せず、リコーダー（GM 74）のみ楽器調整室専用 WASM インスタンスへ `snd_score_instrument` 数式モデルを登録して全部分音・息音の調整を可能にしている。

分かっている弱い所: `text-write-3` と `page-turn` の数式は、元の WAV との差がそれぞれ 7.6 dB と 6.3 dB で、目安の 6 dB を超えている。

## 直したいとき

| 直したいもの | 直す所 | そのあと |
| --- | --- | --- |
| 効果音の画面の見た目と動き | `public/index.html` の `se-view`、`se.css`、`se-app.js` | `npm test` |
| 楽器の単音試聴・音色調整画面（6楽器） | `public/index.html` の `inst-view`、`inst.css`、`inst.js`、`inst-app.js` | `npm test`（`test/instruments.js` を含む） |
| BGM の画面 | `public/app.js`、`bgm.css`、`index.html` の `bgm-view` | Ergo の `bgm_lab` にも同じ直しを入れる（同じファイルを使っている） |
| 曲の音符、テンポ、パート、楽器と声 | `songs/*.json` | `npm run songs` で `public/songs.json` を作る |
| 曲を MIDI の道具で直す | 下の「曲を MIDI で直す」 | 同上 |
| BGM の最初の音色 | `songs/page.json` の `tones`。画面の「調整値をコピー」で出る JSON をそのまま入れる | `npm run songs` |
| 効果音の数式 | 画面で直して「式をコピー」→ `.se` に保存 → `node tools/sounds.js in <id> <file.se>` | `node tools/vectors.js` |
| 効果音の計算 | `public/se.js`、`fit.js`。Officina の `se.hpp`、`fit.hpp` にも同じ直しを入れる | `node tools/officina.js <Officina>` で一致を見てから `node tools/vectors.js` |
| BGM の再生器 | Sonus の `music/src/score`、Ergo の `engine.cpp` | `README.md` の「engine.js を作り直す」。楽譜データの形を変えたら `tools/score.js` も合わせる |
| 保存先、書き出し方 | `public/host.js` と `hosts/` の同じ所 | `npm test` |
| Sites の指示文 | `hosts/sites/prompt.template.md`。`{{ }}` は `se.js` と `sounds.json` から自動で埋まる | `npm test` |

`songs/*.json` の見方: 時刻と長さは1拍が 960。音符は `[始まり, 長さ, 鍵, 強さ]`、操作は `[時刻, 種類, 値]`（`bend` は 1200 が真ん中で、1 が 4 セント）。
時刻は 2 の倍数で書く（`detail` が 0 のとき）。`info` は画面の言葉、`way` はその曲へのつなぎ、パートの `program` が 52、53、54、85 なら `instruments.json` の声や楽器で鳴る。
`roll` は画面の帯の位置で、演奏の揺れを入れる前の値。音符を変えると `of` が合わなくなり、帯は音符から作られるので、直さなくてよい。

### 曲を MIDI で直す

```sh
node tools/songs.js midi 1_title title.mid                                   # つなぎは 1_title:way
# title.mid を直す
sonus-score build title.mid title.score --fixed-detail --detail 0            # Sonus の tool/preview/cli（使い方は tool/README.md）
node tools/songs.js take 1_title title.score && npm run songs
```

書き出した MIDI をそのまま戻すと、全部の曲とつなぎで同じ音符になる。くり返さない物（つなぎと `opening`）には `--once` を付ける。

## 守ること

- 音は全部、式からその場で計算する。録音、素材集、生成した音声を足さない（聴き比べ用の `wav/` を除く）。
- `public/` の中身は、`host.js` と題名のほかは、どの置き場所でも同じにする。
- インラインのスクリプト、`style` 属性、`eval` を使わない。CSP で止まる。外から読むのは Google Fonts だけ。
- 持ち主の返事なしに、公開の範囲を広げない。まだ公開していない作品の中身を入れない（このリポジトリは公開）。
- クレジット（`songs/page.json` の `notice`）を消さない。
- ほかの部分と同じく、PR で `main` に入れる。この PR に付く CI は無いので、`npm test` の結果を PR に書く。`web/` にフォルダを足したら `tools/augur/README.md` の手順で `.anatomia/layers.json` も直す。

## ここに無いもの

| もの | どこにあるか |
| --- | --- |
| 再生器のソース `engine.cpp`、`build.sh`、`songs.json` の仕様 | LUDIARS/Ergo（公開） |
| 効果音の計算のもと、`.se` の書き方、Sonus を通した確かめ（`sonus_play`） | LUDIARS/Officina `.agents/skills/sonus-se/`（公開） |
| 元の WAV 12個を作ったプログラム | 非公開のゲーム側のコードなので入れていない。音は `wav/` に全部あり、ページと数式の直しには要らない |
| 曲を組み立てたときのスクリプトと、声の解析に使った合成音声 | 見つかっていない。曲は `songs/` に音符まであり、声の係数は `songs/instruments.json` で直せるが、別の声を同じ手順で解析し直すことはできない。楽器の解析の道具は Sonus の `music/tools/instrument-model` にある |
| 各自がページで保存した音と調整値 | それぞれのブラウザの中。残すには、効果音は「WAV と式を書き出す」、BGM は「調整値をコピー」で取り出す |
