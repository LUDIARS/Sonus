# instrument-model

BGM の音源（設計書 8.8「楽器モデル」）の係数を、実際の楽器の録音から求めるスクリプト。ビルドにもゲームにも要らない。係数を作り直すときだけ使う。

録音そのものは Sonus に入れない。入るのは、ここで求めた数値（`music/src/score/score_instruments.cpp`）だけ。

- 録音: [VSCO 2 Community Edition](https://github.com/sgossner/VSCO-2-CE)（Versilian Studios、CC0 1.0）
- 要るもの: Python 3、numpy、scipy

```sh
export VSCO2_DIR=/path/to/VSCO-2-CE
python3 sus.py && python3 fit.py        # 弦・管: 倍音、胴の共鳴、揺れの線形予測、立ち上がり、余韻
python3 struck.py && python3 drums.py   # 撥弦・打鍵・打楽器: 部分音ごとの減衰、帯域ごとの減衰
python3 gen.py && sh assemble.sh        # score_instruments.cpp を書き直す
SONUS_SCORE=/path/to/sonus-score python3 check.py        # 同じ音を合成して録音と比べる
SONUS_SCORE=/path/to/sonus-score python3 check.py --fit  # 平均のずれを adj.json に足す（このあと gen.py から）
SONUS_SCORE=/path/to/sonus-score python3 check_struck.py # 撥弦・打鍵の減衰を録音と比べる
```

`adj.json` は `check.py --fit` を2回通した結果。合唱だけは録音が無く、`assemble.sh` の中で設計した値。
