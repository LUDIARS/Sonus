# 契約の変更提案: 出力機器の種類の検知と音の自動調整（契約 1.3、バンク形式 2.2、ライブリンク 1.2）

- 日付: 2026-12-01 / 依頼: neco「利用者の音響設備を自動検知してゲーム内の設定を自動調整したい」
- 種別: **minor（追加のみ）**。既存の構造体・関数・列挙値・コマンド種別・チャンクは変えない。前の版のヘッダで作ったゲームの音も変えない（3 節）
- 決定: D-225〜D-244（CONTRACTS.md「契約 1.3」の節）
- 出し方: 1 つの local PR。契約 1.3 はこの提案と同じコミット、バンク形式 2.2 とライブリンク 1.2 は同じブランチの後のコミットで、それぞれのヘッダを変えるコミットで版を上げて変更履歴に 1 行足す

## 1. 変える凍結ファイル

| ファイル | 追加するもの |
| --- | --- |
| `snd/version.h` | MINOR 2 → 3 |
| `snd/types.h` | 機器の種類・接続・スピーカー配置の型と定数、`snd_output_device_info`、`snd_output_device_report`、`snd_device_changed_fn`、出力プロファイルの列挙と `snd_output_profile_state`、`snd_binaural_quality`、`snd_binaural_info` |
| `snd/config.h` | `snd_config` の末尾に `SND_CONFIG_TOP_1_3`（`output_profile_mode`、`output_profile_transition_ms`、`max_binaural_voices`、`binaural_quality`、`output_downmix`） |
| `snd/sonus.h`、`sonus.hpp` | `snd_get_output_device_info`、`snd_set_device_callback`、`snd_report_output_device`、`snd_set_output_profile_mode`、`snd_select_output_profile`、`snd_set_output_latency_offset`、`snd_get_output_profile_state`、`snd_get_binaural_info` と C++ 版（D-06） |
| `snd/internal/commands.hpp` | `cmd::ApplySnapshot.reserved` の variant 2（出力機器）・3（モードと手動の選択、フラグ Select / Freeze / Snap）・4（遅延の補正値、double を 2 語で）、`LiveOverrideKind::OutputDevice = 3` |
| `snd/internal/notify.hpp` | `EventType::OutputProfile = 10` |
| `snd/format/bank_format.hpp`、`bank_check.hpp`、`bank-format.md` | バンク形式 2.2: チャンク `OPRF`、`NameKind::OutputProfile = 8`、検証規則（後のコミット） |
| `snd/format/livelink_protocol.hpp`、`livelink-protocol.md` | ライブリンク 1.2: `OverrideOutput` 0x001D、`QueryOutput` 0x001E、`OutputState` 0x010D、記録の種別 `Output`（9）（後のコミット） |
| `tests/mocks/` | `NullOutputDevice::SetLatencySeconds(double)`（追加のみ） |

変えないもの: `snd_callbacks`、`snd_device_event`、`snd_output_device`、`snd_device_desc`、コマンド種別の数、スキーマ、依存表、`cmake/`。
凍結の外で同じコミットに入るもの: `tool/src/names.cpp` のイベント名の `switch` に 1 行（列挙値を足すと `-Wswitch` でツールがビルドできなくなるため）。

## 2. 指示書と違うところと理由

1. **`snd_device_event` に種類と配置を足さない。** `struct_size` が無く（`ext.h:242-247`）、ゲームの出力機器もこの構造体を作るので、足すと古い側のイベントを読み越す。内蔵のバックエンドは platform 内部の口（`PlatformOutputDevice::CurrentDeviceInfo`）で運び、ゲームの出力機器・SILENT・MANUAL・Android は新しい関数 `snd_report_output_device` で知らせる。
2. **`snd_callbacks` の末尾に足さない。** こちらも `struct_size` が無く（`types.h:378-396`）、`snd_set_callbacks` は実行側の `sizeof` で写す（`api/compose/compose.cpp:509`）。新しい関数 `snd_set_device_callback` にする。呼ぶスレッドは既存と同じ（所有スレッド、`snd_update` の中）。
3. **Android のバックエンドは作らない**（リポジトリに無い）。`AudioDeviceInfo.getType()` と `CHANNEL_OUT_*` の写像を用意し、ホストが `raw_source = SND_DEVICE_RAW_ANDROID` で渡す。
4. **組み込みの既定プロファイルはスナップショットを持たない。** スナップショットはバンクの行で、プロジェクトごとのバスを指す。組み込みは空間化の方式・遅延の方針・実行側が持つ出力段（低音を控える + 音量差を縮める）だけを決める。バンクのプロファイルは既存のスナップショットも指せる。
5. **サラウンドへの配置は条件つき。** 描画のチャンネル数は `snd_create` で決まる。4 / 6 / 8ch で作られたときだけ後方へ配置され、そうでなければ照会のフラグ `SURROUND_FALLBACK` で知らせる。既定の設定（2ch）で作ったシステムは 5.1 / 7.1 の機器でも後方へ配置しない。機器の情報は `snd_create` の後にしか分からないので、ゲームは作った直後に照会し、配置がサラウンドなら `output_channels` を 6 / 8 にして作り直す（README の手順。作る前の照会や自動の作り直しは足していない）。
6. **バイノーラルは `IDspEffect` ではなく core の描画段。** エフェクトの IF は入出力のチャンネル数が同じで、方向を受け取れない（`ext.h:194-214`）。ステレオの描画ではボイス単位（パンの段）、4 / 6 / 8ch では出力の仮想スピーカー。標準エフェクトの種類は足さない。
7. **HRTF のデータを使わない。** データ不要のモデル（Woodworth の ITD、頭の影の 1 次フィルタ、後方のシェルフ、耳介の反射、近距離の ILD）を自前で書く。外部のコードは無く、HRTF のデータも無いので、依存表と D-56 は変えない（Structor で持ち込んだものは無い）。定数は D-236 に書く。ただし耳介の反射の係数（rho・A・B は 44.1 kHz のサンプル単位、D = 0.85 / 0.35）は、Brown & Duda（1998）の耳介のモデルの値（二次資料に写されたもの）と同じらしい（5 行のうち 2 行を照合、原著は確かめていない）。04 の指示書から入った値で、Structor の審査の記録は無い。オーナーが 2026-12-23 に、出どころを書いたうえでこの値を残すと決めた（O18）。頭の影の式の 3 つの数（1.05 / 0.95 / 1.2）も同じ構造モデルの式の数（二次資料が伝えるもの。原著は未確認、Structor の審査の記録は無い）で、オーナーが 2026-12-24 に O18 と同じ扱いと決めた（O22）。頭の半径（0.0875 m）と音速（343 m/s）は教科書でよく使われる値で、Sonus が選んだ調整の値ではない（極 2c / a と Woodworth の ITD は公開されたモデルの式）。どれについても論文は読んでいない。ほかの定数は Sonus の値。この作業の記録にほかの外の出どころの名は無い（別に確かめてはいない）。
8. **Lorica を足さない。** 依存表は凍結で、サードパーティは libopus だけ（D-56）。OS・ホスト・バンクから来る値は境界の小さな純関数（名前の検査、写像表、`bank_check.hpp` の `CheckOutputProfiles`）で検査する。指示書 5 節（Lorica で検査）と違うので、4 節の確認事項に入れた。
9. **コマンド種別を足さない。** 予約欄の variant にする（D-88 / D-130 / D-165 と同じ）。1.2 の core は知らない variant を捨てる。
10. **機器の形を推測しない。** Bluetooth（A2DP / LE）と USB などの外付けインターフェースは、OS が形（ヘッドホンかスピーカーか）を言わないかぎり `BLUETOOTH` / `EXTERNAL_DAC`（どちらも接続の種類で、先に何がつながっているかは不明）のままにする。組み込みの既定はこの 2 つでは何も変えない（バイノーラルにしない）。iOS・Android の A2DP、macOS の Bluetooth、macOS / iOS / Linux の USB ヘッドセットがこれに当たる。バンクの行か手動の選択で指定できる。
11. **広い描画の畳み込みは設定で入る。** core が機器より広いとき（6ch の描画を 2ch の機器へ）中央と後方を捨てる今の規則（D-95）は、1.3 の配置の `output_downmix`（既定 1）で ITU の行列による畳み込みに変わる。前の配置のゲームは 0 で、今のまま捨てる。

## 3. 互換性

- 前の版（1.0、1.1、1.2、この変更より前の main）のヘッダで作ったゲーム: 新しい関数を呼ばない。`snd_config` は短い配置として受け取り、`output_profile_mode = OFF`、`max_binaural_voices = 0`、`output_downmix = 0` にするので、**音は今とビットまで同じ**（広い描画を狭い機器へ出すときも今のまま）。それでも変わること:
  1. 機器が変わったあと `audible_delay_seconds` と `output_latency_s` が新しい機器の遅延になる（文書どおりの意味）。
  2. `snd_create` の確保が 2 回増え、確保するメモリが増える。出力段（ParamEq と Compressor の状態、1 ブロック分のバッファ）とスナップショット数ぶんのランプのほかに、ボイスごとの配列（バイノーラルの項目と、リスナーごとの向きと距離）と固定の構造が大きくなった分があり、ボイスの数に比例する。既定の設定・2 チャンネルで 103,048 バイト（`output_kind` MANUAL のとき。ボイスの数に比例する分を含む）（式と実測値は D-230）。ツールの「機器のふり」がどのゲームでもプロファイルを動かせるように、短い配置でも確保する。段階 3 のボイスエフェクトのプールも短い配置に既定値で入っている（前例）。
  3. 1.2 のホスト用の項目まで入ったヘッダ（2026-11-19、LP64 で `sizeof` 384）の `snd_config` を受け取るようになる（今は `SND_ERR_VERSION_MISMATCH`）。
  4. ゲームの出力機器が返す遅延が負・NaN・無限・60 秒以上のとき、その値を使わない。`snd_create` では 0 として扱い、そのあとの読み直し（CHANGED）では直前の値のままにする。どちらでも `snd_stats.output_latency_s` と `snd_timing.audible_delay_seconds` に生の値を出さない（前は `snd_create` で読んだ生の値。NaN・無限はそのまま出ていた）。
- 1.3 のヘッダで作ったゲーム: 既定は自動（ヘッドホン類でバイノーラル、内蔵スピーカーと HDMI のステレオで出力段）、広い描画は畳む。止めるには `output_profile_mode = SND_OUTPUT_PROFILE_OFF`、`output_downmix = 0`。
- `snd_config` の受け取れる大きさに 2 つ足す: 直前の配置（LP64 で 408、最後の項目の終わりは 404）と 1.2 のホスト用の配置（384、終わりは 380）。どちらも次の項目が末尾の詰め物の位置から始まるので、`sizeof` で見分けて最後の項目の終わりまでだけ写す（依頼 B-3 の `struct_size` の部分。範囲の検査とテストの依頼は残る）。段階 3 の途中の配置（ボイスエフェクトだけ、400）は公開されていないので受け取らない。
- 記録: 1.3 の実行側が書く記録は先頭にライブリンク 1.2 の種別 `Output` を持つ。ライブリンク 1.1 までの読み手は未知の種別として止まる（1.0 の読み手と 1.1 の種別と同じ扱い）。開始時の状態に `OutputDevice` のオーバーライドがある記録も 1.1 までの再生は拒否する（`SND_ERR_CORRUPT`）。1.3 より前の記録は今までどおり再生できる（プロファイルは OFF、バイノーラルなしとして）。
- バンク 2.1 の実行側は `OPRF` を読み飛ばす。ライブリンク 1.1 のゲームへ 1.2 のツールは新しいメッセージを送らない。

## 4. 版について（確認してほしいこと）

1. 契約 1.3 は、main に入っていて版を上げていない段階 7 の追加（`config.h:119`、D-130〜D-135、D-150 ほか）のために取ってあった番号である。ここで上げると 1.3 は「段階 7 の追加 + この変更」を表す。先に統合の版上げをするなら、この変更は 1.4 にする。D-220 以降も統合の決定用に取ってあった（`spec/handoff/parallel/HQ-integration.md:64`）。付け替えが要るなら指示してほしい。その後 main が D-220〜D-224（Web Audio の出力、衝突音）を使ったので、この変更の決定は D-225〜D-244 にある（表の最初の 5 行は main の取り込みのときに D-240〜D-244 へ付け替えた）。
2. 1.3 に上げるのに合わせて、版に関わる帳簿だけを直した: 各段階の節にあった「統合のときに §7 へ移す」行を §7 に移す（ライブリンク 1.1 は独立の行）、冒頭のライブリンクの版（1.0 と書いてあった）、`config.h:119` の「まだ上げていない」という注記、1.2 のホスト用の配置の受け取り（3 節）。統合の残り（`spec/handoff/` の削除、受け入れ記録、依頼の片付け）はしていない。
3. Lorica を使わない（2 節の 8）。使うなら依存表（凍結）と D-56 の変更が要る。

## 5. 影響するモジュール

contract、platform、dsp、core、api、bank、buildtool、livelink、tool、tests（モック）、spec。依存表は変えない。

## 6. 確かめたこと、確かめられないこと

Linux（gcc 13 / clang 18、サニタイザ）で全テスト。Windows のソースは MinGW-w64 でコンパイルだけ。MSVC / clang-cl のビルド、macOS / iOS、Windows の実機、Android、Tela の UI、聴感、Bluetooth の遅延の正しさは確かめられないので、報告に「未確認」と書く。
