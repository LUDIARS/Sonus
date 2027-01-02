# resonance-ab — 楽器ごとの自然な伸び・響き（A/B比較・検証ツール）

`music/src/score/` の 6 楽器（バイオリン・フルート・ハープ・ギター・オルゴール・ピアノ）について、現行基準版 A（`ffd31e0577b31082c10bfaeae6c241d4782e7929`）と候補 B（本ブランチ `neon/sonus-instrument-resonance-20270102`）の自然な伸び・響き・波形連続性・CPU 負荷を同一条件で再現・比較するためのスクリプトと小容量試聴音源です。

## 音源の来歴とポリシー

- **追加録音データ: 0 バイト**（エンジン本体は数式・物理モデル主体を維持し、録音サンプルは同梱も再生もしていません）。
- **既存曲・歌唱・録音素材の不使用**: すべての試聴音源（`audio/*_{A,B}.wav`）は、`generate_ab.py` 内の 100% オリジナルの短い 4 音列（120 BPM: `C4 -> E4 -> G4(スラー) -> C5`）を `sonus-score` で圧縮楽譜（各 74〜83 バイト、上限 `SND_SCORE_MAX_BYTES = 10,000` バイト以下）に変換し、数式合成のみで書き出した PCM WAV です。
- **音量を揃えた公平な A/B 比較**: 各楽器の A/B ペアは、発音区間（`0.00〜2.05 s`）の実効値（RMS）が 0.00 dB 差で一致し、かつピークがクリップしない上限（`<= 0.89`）に収まるようペア単位で正規化しています。
- **小容量形式**: 22,050 Hz / 16-bit PCM / モノラル / 3.6 秒（1 ファイルあたり **158,804 バイト**、全 12 ファイル合計 **1,905,648 バイト ≈ 1.82 MiB**）。

## 再現手順（実行可能）

リポジトリ直下で基準版 A（`ffd31e05`）と候補 B の `sonus-score` をそれぞれ Release ビルドし、`generate_ab.py`（Python 3 標準ライブラリのみ、追加依存なし）を実行します。

```sh
# 1. 基準版 A（ffd31e05）を別 worktree 等から Release ビルド
git worktree add ../sonus-baseline ffd31e0577b31082c10bfaeae6c241d4782e7929
cmake -S ../sonus-baseline -B build-baseline -G Ninja -DCMAKE_BUILD_TYPE=Release -DSND_BUILD_TOOL_CORE=ON
cmake --build build-baseline --target music_score_test sonus-score -j

# 2. 候補 B（本ブランチ）を Release ビルドしてテスト実行
cmake -S . -B build-candidate -G Ninja -DCMAKE_BUILD_TYPE=Release -DSND_BUILD_TOOL_CORE=ON
cmake --build build-candidate --target music_score_test music_test sonus-score -j
./build-candidate/music/test/music_score_test
./build-candidate/music/test/music_test

# 3. A/B 試聴 WAV（12 本）と metrics.json を生成
python3 music/tools/resonance-ab/generate_ab.py \
  --baseline-cli ./build-baseline/tool/preview/sonus-score \
  --candidate-cli ./build-candidate/tool/preview/sonus-score \
  --out-dir music/tools/resonance-ab
```

## 同梱 A/B 試聴音源一覧（すべて 158,804 バイト / 0 クリップ）

| 楽器 | GM | 基準版 A | 候補 B | 各ファイルサイズ | 正規化ゲイン A / B | 発音区間 RMS A / B | 試聴 WAV ピーク A / B |
| --- | ---: | --- | --- | ---: | ---: | ---: | ---: |
| Violin | 40 | `audio/violin_A.wav` | `audio/violin_B.wav` | 158,804 B | +7.13 / +7.08 dB | -18.00 / -18.00 dBFS | 0.5551 / 0.5521 |
| Flute | 73 | `audio/flute_A.wav` | `audio/flute_B.wav` | 158,804 B | +5.93 / +6.01 dB | -18.00 / -18.00 dBFS | 0.5375 / 0.4878 |
| Harp | 46 | `audio/harp_A.wav` | `audio/harp_B.wav` | 158,804 B | +6.10 / +5.62 dB | -18.00 / -18.00 dBFS | 0.4046 / 0.4044 |
| Guitar (Nylon) | 24 | `audio/guitar_A.wav` | `audio/guitar_B.wav` | 158,804 B | +6.61 / +7.26 dB | -20.68 / -20.68 dBFS | 0.8900 / 0.7072 |
| Music Box | 10 | `audio/musicbox_A.wav` | `audio/musicbox_B.wav` | 158,804 B | +4.86 / +3.84 dB | -18.00 / -18.00 dBFS | 0.4972 / 0.4560 |
| Piano | 0 | `audio/piano_A.wav` | `audio/piano_B.wav` | 158,804 B | +6.28 / +6.46 dB | -18.00 / -18.00 dBFS | 0.5263 / 0.5172 |

## 音響・波形・CPU・楽譜サイズ比較（48 kHz 実測）

単音計測（48 kHz / Dry / 0.60 秒保持 + 3.90 秒減衰尾部）と、高密度 16 分音符パッセージ CPU ベンチマーク（48 kHz / Hall / 18 秒レンダリング・5 回中央値）の結果です。詳細生データは `metrics.json` を参照してください。

| 楽器 (計測音高) | 減衰時定数 τ A→B | RT60 相当 A→B | 尾部重心 A→B | ピーク A→B (クリップ) | 立ち上がり最大段差 A→B | 尾部終端段差 B | CPU 時間 A→B (増減) | 楽譜サイズ (試聴/高密度) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Violin (A4) | 127.6 → 165.1 ms | 881 → 1140 ms | 653 → 722 Hz | 0.284 → 0.284 (0) | 0.00021 → 0.00021 | 0.000000 | 250.4 → 265.4 ms (+6.0%) | 75 B / 77 B |
| Flute (A4) | 84.9 → 58.3 ms | 586 → 403 ms | 606 → 601 Hz | 0.225 → 0.225 (0) | 0.00052 → 0.00052 | 0.000000 | 249.6 → 210.6 ms (-15.6%) | 75 B / 77 B |
| Harp (C4) | 516.7 → 516.9 ms | 3569 → 3571 ms | 272 → 270 Hz | 0.115 → 0.135 (0) | 0.00598 → 0.00252 | 0.000031 | **571.2 → 386.0 ms (-32.4%)** | 74 B / 81 B |
| Guitar (C4) | 28.1 → 50.5 ms | 194 → 349 ms | 397 → 323 Hz | 0.399 → 0.329 (0) | 0.12047 → 0.07864 | 0.000000 | 109.7 → 123.2 ms (+12.3%) | 83 B / 85 B |
| Music Box (C5) | 226.0 → 292.5 ms | 1561 → 2021 ms | 523 → 523 Hz | 0.213 → 0.199 (0) | 0.02426 → 0.02710 | 0.000000 | 186.2 → 211.3 ms (+13.5%) | 79 B / 82 B |
| Piano (C4) | 97.0 → 70.9 ms | 670 → 490 ms | 332 → 263 Hz | 0.204 → 0.198 (0) | 0.01347 → 0.01303 | 0.000000 | **242.1 → 125.1 ms (-48.3%)** | 74 B / 78 B |

- **Music Box 固有振動（片持ち梁 2 次モード `6.267 * f0`）**: 発音初期（`0.01〜0.22 s`）の基音比が A `-124.8 dB` → B `-27.2 dB` に復元され、金属歯特有の澄んだ初期倍音から純粋な基音尾部へ滑らかに遷移します。
- **全 6 楽器合計 CPU**: 1,609.2 ms (A) → 1,321.6 ms (B)（**-17.9% 高速化**）。特に課題だったハープは、3 帯域スプルース共鳴胴のパート単位処理（`Slot::body`）と `Voice::Modal` の SIMD 維持＋減衰済み部分音 swap-pop 削減により **-32.4%** の高速化を達成しました。

### ピアノ鍵域別ダンパー実測（48 kHz / Dry）

| 音域 (MIDI Key) | 基準版 A τ / RT60 | 候補 B τ / RT60 | 物理特性 |
| --- | ---: | ---: | --- |
| A1 (33) | 103.3 ms / 714 ms | 94.1 ms / 650 ms | 低音巻線の慣性を保ち、過度に切れず自然減衰 |
| C3 (48) | 100.6 ms / 695 ms | 71.9 ms / 496 ms | 中低音の明瞭なフェルト消音 |
| C4 (60) | 97.0 ms / 670 ms | 70.9 ms / 490 ms | 中音域の輪郭ある消音（高次倍音が先にフェルト吸収） |
| C5 (72) | 93.2 ms / 644 ms | 61.4 ms / 424 ms | 中高音の軽快な消音 |
| C6 (84) | 90.4 ms / 625 ms | 52.7 ms / 364 ms | ダンパー終端域の短い消音 |
| C7 (96) | 86.0 ms / 594 ms | **230.9 ms / 1595 ms** | 実機同様 F#6 以上の無ダンパー帯域として自然共鳴 |

## 未検収環境

本環境は Linux x86_64（Ubuntu 24.04、GCC 13.3 / Clang 18.1）のみでの検証です。以下は未検収です:
- Windows（MSVC / clang-cl、`scripts/verify.cmd`）
- macOS（Apple Clang / Core Audio）
- iOS / Android 実機ビルドおよび実機オーディオ出力聴感確認
