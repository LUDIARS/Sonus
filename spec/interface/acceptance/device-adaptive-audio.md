# 機器の種類の検知と音の自動調整 受け入れの記録

- 依頼: 2026-12-01「利用者の音響設備を自動検知してゲーム内の設定を自動調整したい」（機器適応オーディオ）
- 対象: ブランチ `claude/review-and-implement-ane3jd`（GitHub の PR #17）。この作業を始めた時点の main は 979a121。2026-12-24 に main の dd91f2f を取り込んだ（3111d94）ので、今の木は dd91f2f を含み、PR の基準は dd91f2f
- 報告したコミット: 12 の報告の時点ではコードは 2cf6b7c。最後の差分全体への反証のあとの直しのコードは e609b2f（ブランチでは 7ad4242 の中）。追加の項目 20 は 19cd499（ブランチでは 11fe712 の中）。2 回目の直し（項目 21〜35）はコードとテストが 693469d（4cef9e6 の中）、文書とコメントが 8924e04、テストだけの dff1aa8、コメントだけの 01baf38。追加の項目 36〜41 はテストの分け方が c5f3596、コメントと文書が 1b99051。3 回目と 4 回目の反証のあとの項目 42〜51 は 2.3 の行。main の取り込みは 3111d94。**最後のコードの先頭は e3b27f3** で、3 節の最初の表と 4 節の最初の結果は、この報告を書いたセッションが e3b27f3 で回した。そのあとのコミットで変わったのは `spec/` の中の文書だけ。それより前のコミットの結果は、コミットを書いて「前の時点の記録」に分けてある
- 日付: 2026-12-05（最後の直しの分は 2026-12-23、e3b27f3 での数え直しは 2026-12-24）
- 確かめた環境: Linux（x86-64、4 コア、コンテナの中で root）、gcc 13.3、clang 18、MinGW-w64 の gcc 13（Windows 向けのコンパイルだけ）。
  サウンドカードは無い。Windows・macOS・iOS・Android の機械と、Web 用の Emscripten の道具立ては無い。32 ビットのビルドと実行はしていない（未確認）。
- 確かめた人: この報告を書いたセッション（12 の実装）が、下のコマンドを自分で回した。ほかのセッションの報告にだけある結果は「確認済み」に入れていない。
- **判定: 受け入れ条件は一部だけ満たしている。** Linux で動かせる部分は確認済み。Windows のコードはコンパイルのみ、Apple のコードは
  ビルドしていない、Web Audio のコードもビルドしていない、実機は 1 台も確かめていない。Praesidium は `error` を返す（PR が 1 回に調べられる 256 単位を超え、Tela の画面の単位もこの環境では解析できない。4 節）。
  どれも下の表に「未確認」と書いてある。

言葉の決まり（この報告のすべての表で使う。条件の中で部分によって違うときは分けて書く）:

| 言葉 | 意味 |
| --- | --- |
| **確認済み** | 名前の言えるテストが、この環境で、報告したコミットで通った。この報告を書いたセッションが自分で回した（テストの名前・構成・コミットを書く） |
| **コンパイルのみ** | この環境でコンパイルが通った。動かしてはいない（MinGW での WASAPI のグルー） |
| **未確認** | それ以外のすべて（Apple のソース、Web Audio のソース、実機、MSVC / clang-cl、聞こえ方、Tela のタブ） |

Linux で動く「OS のグルーの判断のテスト」（`platform_os_glue_logic_test` など）は、OS の型が要らない判断の関数だけを確かめる。
OS のコードそのもの（WASAPI・Core Audio・AVAudioSession の呼び出し）を確かめたことにはならない。

## 1. 受け入れ条件の対応表

受け入れ条件は依頼の 4 節（`spec/handoff/device-adaptive-audio/NEXT-SESSION.md` 5 節に原文）。テストの結果の行とコミットは 3 節。

| 条件 | 部分 | 状態 | 根拠 |
| --- | --- | --- | --- |
| Windows / macOS / iOS / Android で機器の種類を取り、ヘッドホン・スピーカー・HDMI・Bluetooth を見分けられる（取れない機種は「不明」）。Linux は取れる範囲 | OS の値 → Sonus の種類・接続・配置の対応表（4 つの OS と ALSA） | 確認済み | `platform_device_kind_test`、`platform_indep_device_kind_test`、`platform_indep_device_name_test`（gcc Debug・clang 18・サニタイザ 2 種・Release、99e1bf1（コード））。期待値は OS の資料から書いた表。資料で確かめられなかった定数は `UNVERIFIED(` の印（5 節の表） |
| | Linux（ALSA）の取得と公開 | 確認済み（テスト用の null の PCM まで） | `platform_alsa_test`、`platform_indep_alsa_test`、`platform_device_info_publish_test`。実物のサウンドカード（HDA、HDMI、USB、PipeWire）は未確認 |
| | OS の型が要らない判断（WASAPI の読み直しの間隔、Apple の「失った」状態と経路の変化の判断など） | 確認済み（判断の関数だけ） | `platform_os_glue_logic_test`、`platform_indep_os_glue_logic_test`、`platform_indep_os_glue_fix_test`。OS のコードは確かめていない |
| | Windows の取得（WASAPI のプロパティと KSJACK の読み取り、通知） | コンパイルのみ | MinGW-w64 で `sonus_platform` と `sonus` をコンパイル（3 節）。MSVC / clang-cl と実機は未確認 |
| | macOS / iOS の取得（Core Audio、AVAudioSession） | 未確認 | ビルドしていない（Apple の SDK が無い）。読み合わせと、ブランチの外の偽の HAL で動かした結果がほかのセッションの報告にあるが、確認済みには入れない |
| | Android | 未確認（バックエンドは無い） | 作っていない。ホストが `snd_report_output_device` で `AudioDeviceInfo.getType()` と `CHANNEL_OUT_*` を渡したときの写像だけが確認済み（`platform_device_kind_test`、`api_output_device_test`）。整数の値は SDK と照合していない |
| | Web（Emscripten、Web Audio） | 未確認（ビルドしていない） | Emscripten（Web Audio）: ビルドしていない。1.3 のインターフェースでは組み立てていない（配布版の Emscripten 3.1.6 に `<emscripten/webaudio.h>` と `std::atomic_ref` が無い）。ブラウザでも動かしていない。バックエンドは機器の事実を公開しない（D-226）ので、種類・接続・配置・名前は「不明」、遅延は描画の 1 量子だけでブラウザ自身の出力の遅延を含まない。確かめたのは、Web Audio のバックエンドの番号を持つ偽の機器での扱いだけ: 出どころは PLATFORM、種類・接続・配置・名前は不明、ホストの報告は断る（`api_output_device_test` の `ApiOutputDevice.WebAudioBackendIsPlatformAndUnknown`、gcc Debug、e3b27f3。3 節） |
| | 実機での見分け | 未確認 | 1 台も確かめていない。5 節の表 |
| ゲームは公開 API で今の機器を問い合わせられ、機器が変わるとコールバックで知らされる | 照会・通知・ホストの報告・まとめ方・順序 | 確認済み（モックの機器と偽の `PlatformOutputDevice`） | `api_output_device_test`、`api_indep_output_device_test`、`api_device_hook_test`、`integration_device_profile_acceptance_test`（`Acceptance.QueryMatchesCallback`、`Acceptance.DeviceChangeNotifiesAndSwitchesBankProfile`）。実機の抜き差しは未確認 |
| 機器を差し替えると、対応するプロファイルに音切れなく切り替わる。自動を止める・手で選ぶ、ができる | バンクのプロファイルへの切り替え（音切れなし、dB で直線） | 確認済み（モックの機器） | `Acceptance.DeviceChangeNotifiesAndSwitchesBankProfile`: 0 → −12 dB が 202.67 ms（行の 200 ms、1 ブロック 5.33 ms の幅で）、−12 → 0 dB が 250.67 ms（既定の 250 ms）。傾き −0.3200 / 0.2560 dB/ブロック、内側のブロックの直線からのずれは最大 0.0069〜0.0072 / 0.0055〜0.0057 dB（20 回）。サンプルの段差の最大は音そのものの最大の 1.0005 倍、無音のブロック 0（7 節）。`api_output_profile_test`（`SwitchesAreClickFree` ほか）、`core_output_profile_test`、`core_output_stage_test` |
| | 組み込みのプロファイルへの切り替え（偽の `PlatformOutputDevice` から） | 確認済み | `api_output_profile_test`（`PlatformDeviceDrivesTheProfile`、`DeviceChangeSwitchesTheProfile`） |
| | 自動を止める・手で選ぶ | 確認済み | `Acceptance.AutoCanBeStopped`、`Acceptance.ManualChoice`、`api_output_profile_test`（`ModeOffIsNeutralAndAutoComesBack`、`ManualSelectionFreezeAndNotFound`）、`api_indep_output_profile_bank_test` |
| | バンクを外したとき | 確認済み（状態）。音の段差は記録だけ | `Acceptance.BankUnloadFallsBack`: 組み込みのヘッドホンに戻り、バイノーラルのまま（状態を検査）。スナップショットの寄与は切り替えの時間を待たずに消える（ブロックどうしの差の最大 7.69〜8.03 dB、20 回。イベントがブロックのどこで始まるかで変わる。サンプルの段差の最大は音そのものの最大と同じ 0.020370、無音のブロック 0。段差と無音は検査していない、記録だけ） |
| | サラウンド: 手順とフラグ | 確認済み（モック） | 既定の 2 チャンネルの描画では後方へ配置しない（`SURROUND_FALLBACK`）。照会して `output_channels` 6 / 8 で作り直すと `SURROUND_ACTIVE` で後方から鳴る: `Acceptance.SurroundNeedsAWideRender`、`api_output_profile_test`（`SurroundRecipe`） |
| | サラウンド: Linux（ALSA）のバックエンドが配置を公開しないこと | 確認済み | ALSA のバックエンドが公開するマスクは 0（配置は不明）: `platform_alsa_test`（`Alsa.OpenPublishesTheDeviceInfoOnce`）、`platform_indep_device_kind_test`（`IndepDeviceKind.AlsaRows`）。そのためどちらのフラグも立たず、手順は作り直さない。オーナーの決定 O16（6.2） |
| | サラウンド: 後方への配置は描画のチャンネル数だけで決まる（報告された配置には左右されない） | 確認済み（モック） | `tests/integration/indep_device_profile_acceptance_spatial_test.cpp`（`RearPlacementFollowsTheRenderOnly`） |
| | サラウンド: Linux の実物のカード | 未確認 | 実物のカードでは動かしていない。ALSA のバックエンドは描画の WAVE の順（L R C LFE BL BR、8 チャンネルは SL SR を足す）をそのまま書き、チャンネルマップを読みも設定もしない。ALSA の標準の順（FL FR RL RR FC LFE、7.1 は SL SR を足す）を取る PCM（surround51 / surround71、HDA のアナログ出力と HDA の HDMI（既定の対応）、PulseAudio / PipeWire の `default`）では、6 / 8 チャンネルの描画の後ろの音がセンターと LFE に出る。HDMI でもドライバによって順が違う（カーネルのソース v6.6 では、ASoC の HDMI は CEA の順 FL FR LFE FC RL RR で、センターと LFE が入れ替わる。古い NVIDIA の HDA の HDMI は FL FR FC LFE RL RR）。どの PCM がどの順を取るかは実物のカードでは確かめていない。（O17、6.2。5.4 の表） |
| | サラウンド: 実際の 5.1 / 7.1 の機器 | 未確認 | 5 節 |
| | 実機の抜き差し | 未確認 | 5 節 |
| ヘッドホンのときバイノーラルで鳴り、予算内に収まる | 種類がヘッドホン・ヘッドセット・Bluetooth ヘッドホンと分かったとき | 確認済み（モック） | `Acceptance.BinauralOnHeadphones`（ヘッドホン。右の音で右耳が 0.667 ms 先）、`api_indep_output_profile_test`（`BinauralFallbackConditions`、ヘッドセットの場合）、`core_output_profile_select_test`（`BuiltinTableAllKindsAndLayouts`: HEADPHONES・HEADSET・BLUETOOTH_HEADPHONES がバイノーラル）、`api_output_profile_test`（`SwitchesWithoutAnyCallback`: Bluetooth ヘッドホン）、`integration_indep_output_profile_pipeline_test`（接続の条件の付いた行）、`core_binaural_test`、`dsp_test` / `dsp_test_scalar` の `Binaural.*` |
| | 予算 | 確認済み（この機械の Release ビルドで） | `core_binaural_load_test`（定常・入れ替わり・仮想スピーカー。平均・p99・最大は 7 節）。ほかの CPU と MSVC の Release は未確認 |
| | 形が分からない機器: 組み込みの選択 | 確認済み | BLUETOOTH・EXTERNAL_DAC・BLUETOOTH_HEADSET は AUTO で PAN、出力段なし（自動ではバイノーラルにしない。オーナーの決定 O5）: `core_output_profile_select_test`（`BuiltinTableAllKindsAndLayouts`、`AutoWithoutRowsIsBuiltin`）。OS の値からこの種類になること: `platform_device_kind_test`（iOS の A2DP / LE、Android の A2DP、macOS の Bluetooth → BLUETOOTH、macOS / iOS / Linux の USB → EXTERNAL_DAC） |
| | 形が分からない機器: 手で選ぶ | 確認済み | `Acceptance.ManualChoice`（手動の選択でバンクのプロファイルにできる） |
| | 形が分からない機器: 実機 | 未確認 | 5 節 |
| | 聞こえ方 | 未確認 | 人が聞いて決めること |
| 契約・バンク形式の版が上がり、変更履歴と提案 md がある。`contract_test` と全テストが通る | 版 | 確認済み | `contract_test`（`Contract13.VersionIsOnePointThree`、`BankFormat.Format22OutputProfiles`）、`livelink_v12_output_test`（`LivelinkV12.Constants`）、`contract_indep13_test`、`bank_indep_oprf_test`、`livelink_indep_v12_protocol_test` |
| | 変更履歴・`CONTRACTS.md` の冒頭の行・提案の md | 未確認（テストではない。読んで確かめた） | `CONTRACTS.md` の冒頭（1.3 / 2.2 / 1.2）、7 節の 3 行、`## 契約 1.3` の節、提案 `spec/interface/proposals/2026-12-01-device-adaptive-audio.md` |
| | `contract_test` と全テスト | 確認済み（gcc Debug・clang 18・アドレス / 未定義動作・Release・ツール込み。スレッド検査は e3b27f3 で 1 本が落ちた: `livelink_indep_s7_live_test`。単独では通る） | 3 節の表。MSVC / clang-cl は未確認 |
| テスト: 写像の単体、モックの機器で「変化 → 通知 → 切り替え」、バイノーラルの左右差と遅延 | | 確認済み | 写像: `platform_device_kind_test` ほか。一連: `integration_device_profile_acceptance_test`、`api_output_profile_test`。左右差と遅延: `dsp_test` の `Binaural.*`、`Acceptance.BinauralOnHeadphones`、遅延の方針は `Acceptance.BluetoothLatencyPolicy`（拍の `audible_delay_seconds` が状態の遅延の変化 0.21 秒だけ動く） |
| 実機でしか確かめられないもの（各 OS の実機器）は、確かめた機種と結果を報告に書く | | 未確認 | 確かめた機種は無い。確かめる項目の表は 5 節と README の「出力機器の種類の確認（実機）」 |
| （この作業で足した条件）gcc・clang・サニタイザ 2 種・Release・ツール込みの全テストと Praesidium が通る | テスト | 確認済み（3 節） | |
| | Praesidium | **未確認（オーナーの決定待ち）** | `error`（4 節）。原因は 2 つ: PR が 1 回に調べられる 256 単位を超える、Tela の単位をこの環境では解析できない。Tela の単位を除いて分けて回した参考の実行は、passed には数えない |

記録と再生（受け入れ条件の外。指示書の `Acceptance.Replay`）: 確認済み。`Acceptance.Replay` が、最初の場面（ヘッドホンの報告 → バンクの
プロファイル、スピーカーの報告 → 組み込み）を `snd_create` のシステムのライブリンクで記録し（ループバックのクライアント、記録が始まったのを
確かめてから鳴らす）、`ApplyRecordedOutputConfig` で作った設定の core で再生する。記録したブロックと同じブロック番号の再生のブロックが、
2 つの切り替えを通してビットまで同じ（240〜242 ブロック、20 回）で、`ReproducesRecordedRun()` が真。記録した側は既定でない
`output_profile_transition_ms`（120 ms）で作ってあるので、既定の設定で再生すると音が違って落ちる（7.5 の変異 4〜6）。木の中で `snd_create` の
システムを記録するテストはこれだけ。ほかに記録と再生を確かめているもの（どれもこの環境で通った。3 節）: `livelink_v12_record_test`
（`ReplayDoesNotDependOnTheHostDefaults`、`MidRunRestoresTheProfileInputs`、`StartStateDeviceOverrideIsReplayed`、`EachOfTheFourConfigValuesIsCompared` ほか）、
`livelink_indep_v12_record_test`、`livelink_indep_v12_start_test`、ツール込みの構成の `tool_replay_test`（`ReplayConfigCarriesTheRecordedOutputProfileConfig`、
`MidRunReplaySettlesTheProfileAfterLoadingTheBanks`）。`Acceptance.Replay` の記録は作った直後の既定の入力から始まるので、再生の開始時の状態の
命令（livelink-protocol.md §9.5）の道を通らない。その道を受け持つのはライブリンク 1.2 のテスト `livelink_v12_record_test`・
`livelink_indep_v12_record_test`・`livelink_indep_v12_start_test` で、`Acceptance.Replay` ではない。

## 2. 依頼や指示書と違うところ

依頼（2026-12-01）・設計書・作業パッケージの指示書と違えたところを 1 つの一覧にする。「変えられること」は、オーナーが決めればコードか文書のどこを変えるか。

### 2.1 提案書 2 節の 11 点（決定の番号）

| # | 依頼・指示書 | したこと | 理由 | オーナーが変えられること |
| --- | --- | --- | --- | --- |
| 1 | `snd_device_event` に種類と配置を足す | 足さない。内蔵のバックエンドは platform の内部の口、ホストは `snd_report_output_device` | `struct_size` が無く、ゲームの出力機器もこの構造体を作る（D-243、D-225） | 契約の major を上げれば足せる |
| 2 | `snd_callbacks` の末尾に足す | 足さない。新しい関数 `snd_set_device_callback` | 同じく `struct_size` が無い（D-244） | 同上 |
| 3 | Android でも種類を取る | バックエンドは作らない。写像とホストの報告だけ | リポジトリに Android のバックエンドが無い（D-225） | Android のバックエンドを作る作業を頼む |
| 4 | 機器ごとのプロファイル（スナップショットを含む） | 組み込みはスナップショットを持たない。バンクの行はスナップショットを指せる | スナップショットはプロジェクトのバスを指すバンクの行（D-227） | — |
| 5 | サラウンドの機器では後方へ配置する | 条件つき。4 / 6 / 8 チャンネルで作ったときだけ。照会して作り直す手順（README） | 描画のチャンネル数は `snd_create` で決まる（D-232、O14） | 作る前の照会か自動の作り直しを足す |
| 6 | バイノーラル | `IDspEffect` ではなく core の描画段 | エフェクトの IF は方向を受け取れない（D-237） | — |
| 7 | HRTF | データを使わない。データ不要のモデル | HRTF のデータは持ち込まない（D-236、O10）。耳介の反射の係数の出どころは O18、頭の影の式の 3 つの数（1.05 / 0.95 / 1.2）は O22（どちらも原著は未確認、Structor の審査の記録は無い。オーナーが値を残すと決めた。2026-12-23 と 2026-12-24）。頭の半径（0.0875 m）と音速（343 m/s）は教科書でよく使われる値で、Sonus が選んだ値ではない（論文は読んでいない）。この作業の記録にほかの外の出どころの名は無い（別に確かめてはいない） | Structor を通して HRTF のデータを持ち込む |
| 8 | 外部の値は Lorica で検査する（依頼の 5 節） | Lorica を足していない。境界の小さな純関数で検査 | 依存表は凍結、サードパーティは libopus だけ（D-56、O12） | 依存表と D-56 を変えて Lorica を足す |
| 9 | （コマンド） | コマンド種別を足さず予約欄の variant | 1.2 の core が知らない variant を捨てる（D-229） | — |
| 10 | 機器の種類を見分ける | 形を推測しない。Bluetooth（A2DP / LE）と USB は `BLUETOOTH` / `EXTERNAL_DAC`、自動ではバイノーラルにしない | 推測で決めない（依頼の 5 節、D-241、O5） | 組み込みの表の 1 行（`BLUETOOTH` → バイノーラル）を変える |
| 11 | （広い描画） | `output_downmix`（既定 1）で ITU の畳み込み。短い配置は 0 で D-95 のまま | D-95 は凍結の決定（D-232、O6） | 既定を 0 にする |

### 2.2 `HANDOFF.md` 7 節の「決めてもらうこと」（どれも既定のまま）

| 件 | 依頼・指示書 | 今のコード（既定） | 理由 | オーナーが変えられること |
| --- | --- | --- | --- | --- |
| 契約の版 | 版を上げる | 1.3（段階 7 の未採番の追加のために取ってあった番号） | 提案 4 節の 1（O1） | 先に統合の版上げをして、この変更を 1.4 に付け替える |
| Bluetooth で形が分からない機器 | — | 自動ではバイノーラルにしない | 不明は不明（O5） | 組み込みの表の 1 行 |
| Android の `TYPE_BLE_HEADSET`（26） | — | Bluetooth ヘッドホン（LE）としてバイノーラル | 公式の説明が「再生はヘッドホンと同じ」（`STATUS.md` 5 節） | 対応表の 1 行 |
| Lorica | 依頼の 5 節は Lorica で検査 | 足していない | 依存表が凍結（O12） | 依存表と D-56 を変える |
| 仮想スピーカーの音量 | — | 各スピーカーを等倍で畳む。ステレオへのダウンミックスより大きい（実測、広帯域: フロント +3.4 dB、センター +1.4、5.1 のサラウンド +8.2、7.1 のバック +6.5、7.1 のサイド +12.7。06 の反証の側の測定。この報告では測り直していない） | 聞いて決める調整（D-237） | 畳む係数を変える |
| 出力段の超過 | — | 低音を控えるフィルタの過渡で、入力を最大約 4.3 %（0.37 dB、2 次のハイパスのステップ応答の理論値）超えることがある。実測の最悪は 3.7 %（07 の独立テストの測定、`indep_core_output_stage_test`、`core/src/output_stage.hpp` のコメント）。この報告の 7.2 の +2.83 % は別の入力での値。リミッタもクリップも入れていない | 先読みのないコンプレッサでは持ち上げない（メイクアップ 0 dB、D-230） | リミッタを足す |
| A-1（08） | — | 読み込まれていない id を手で選ぶと「その種類の組み込み + `MANUAL_NOT_FOUND`」。ヘッダの文をこれに合わせた | — | 動きを変える |
| `change_count`（07 の F-1） | 公開ヘッダ「選択の変化の回数」 | 「切り替え」（適用するプロファイルが変わる）だけを数える。言い直し（出どころ・機器・選択のフラグ・モードだけの変化）は数えない（D-228） | 1 つの決まりになり、`transition_seconds` とも合う（`STATUS.md` 5 節、12-03 の判断） | 数え方を変える |
| 履歴 | 依頼は「パッケージごとのコミット」（F20） | 取り込み（merge）のコミットが混ざっている。複数のセッションが同じブランチへ push したため | 書き換えはオーナーが決める | 履歴を 1 列に書き換える |
| CI のサブモジュールの直し（bc5827d） | — | この PR に入れてある（979a121 の main で、Opus を使う構成が Configure で止まっていた） | CI を動かすため | 別の PR に分ける |
| `spec/handoff/device-adaptive-audio/` | — | 残してある（作業の記録） | 消すかはオーナーが決める | 取り込む前に消す |
| 提出の形 | 依頼は「Revisor の local PR で提出」 | GitHub の PR #17 のまま。出し直していない | クラウドのセッションで進めたため | Revisor の local PR に出し直す（基準 979a121、`third_party/opus` の初期化が要る。契約だけ先に取るなら 01 のコミットで切れる） |

### 2.3 作業の中で決めたこと（`STATUS.md` 5 節、2026-12-03 以降）

| 件 | 指示書 | したこと | 理由 | オーナーが変えられること |
| --- | --- | --- | --- | --- |
| 03 のテスト | 03 は「新しいテストは無い」 | OS の型が要らない判断を Linux でコンパイルできるヘッダの純関数にし、`platform_os_glue_logic_test` を足した | この環境で確かめられる範囲を広げる | — |
| Apple の「失った」状態（03） | — | 失っている間は CHANGED も公開もしない。開き直し / 初期化し直しに成功したときだけ、公開 → CHANGED → 再開。iOS で媒体のサービスを失っている間の理由 7 は何も出さない。iOS は媒体のサービスを失うたびに LOST（979a121 と同じ。macOS は繰り返さない） | S2、D-62 の決まりを厳しいほうで | — |
| 979a121 から変えた動き（03） | — | iOS で理由 7 とチャンネル数の変化が重なると CHANGED でなく LOST。macOS で選んだ機器のとき、既定の変化とまとめて届いた形式の変化を捨てない（R-5）。macOS は機器を読む前に通知を登録する。(a) macOS: 機器を失っている間、形式の枝は CHANGED を出さない。(b) iOS: 媒体のサービスを失っている間、経路の変化では何も出さず、何も公開しない（979a121 では理由 1・2・4・8 とチャンネルの切り替えで CHANGED、理由 7 で LOST）。(c) macOS（既定に従うとき）と iOS: 初期化し直し（Reconfigure）に失敗したあと、同じチャンネル数の変化でもユニットを初期化し直す（成功: CHANGED と再開。失敗: もう一度 LOST。979a121 では CHANGED を出し、ユニットは止まったまま）。(d) iOS: 割り込みが ShouldResume で終わったときと、割り込みのあとの `Start()` で、機器を失っている間はユニットを起こさない（RESUMED は出す。機器が戻ったときに起こす）。ただし Sonus が管理するセッションでは、どちらの呼び出し元も先にセッションを `Reactivate()` し、それが失敗すると何も出さずに戻る（SUSPENDED のまま。`Start()` は false）。RESUMED を出すのは、セッションを起こし直せたときだけ。失っていないときは、ユニットを起こし、起こせたときだけ SUSPENDED を終えて RESUMED を出す（起こせなければ何も出さず、`Start()` は false）。ただし割り込みの終わりで、アプリが再生を求めていないとき（`Start()` の前、または `Stop()` のあと）は、ユニットを起こさずに RESUMED を出す（979a121 と同じ）。（979a121 では失っていてもユニットを起こし、割り込みの終わりでは起こせなくても RESUMED を出した。最後の差分全体への反証の platform-4） | 決まりの食い違いを厳しいほうに。R-5 は判断を表にするときに直した。(d) はコードの「失った機器は戻ったときに始める」に合わせた | 戻す |
| `UNVERIFIED(` の印（03、最後の直し） | — | 最後の差分全体への反証のあとの直しで 7 つ足した（33 から 40）: `coreaudio_output_device.cpp:293`（読んでいる間の変化が先に足したリスナーに届く）と `:522`（作り直しの道の同じ事実）、`:492`（既定の切り替えで AUHAL の CurrentDevice がもう新しい機器を指す。O20）、`:322`・`:436`（iOS の割り込みの終わりと `Start()` の呼ぶ所）、`wasapi_endpoint_info.cpp:140`（接続先の部品の端子 0 が端点を表す）、`wasapi_notification_client.cpp:64`（「スピーカーの構成」・端子の用途の変更・名前の変更が 4 つの鍵のどれかで、開いた端点の `IMMDevice::GetId` と同じ id で届く）。5 節の表の行に場所を書いた | — | — |
| apple-2 の直し（03）のテスト | 決まり: 直しには、直しが無いと落ちるテストを付ける | macOS で機器を読む前に通知を登録する直し（apple-2）には、直しが無いと落ちるテストが無い。この決まりの例外。Apple のグルーはこの環境ではコンパイルできず、統括がブランチの外の偽の HAL で動かしただけなので、未確認のまま | Apple の SDK が無い | 実機（5.2 の `coreaudio_output_device.cpp:293` の行）で確かめる |
| 最後の差分全体への反証のあとの直し（2026-12-05） | — | パッケージが完了したあとにコードを変えた: core-3（`core/src/output_profile.cpp` の `SameFields`: ±0 の符号だけの書き込みは切り替えにしない。07 のあと）、livelink-1（同じファイルの `RampSnapshot`: 切り替えのたびに、落ち着いていないプロファイルのスナップショットのランプを全部この切り替えの時間で引き直す。07・10 のあと）、api-2（`api/compose/device_info.cpp` の遅延の比べを「ビット列が同じか、両方 0」にする。DAZ に左右されない。05・10 のあと）、livelink-3（`livelink/src/client.cpp` の `AgeOf`: 次に出す seq も出していない seq として一番古い。10 のあと）、tooling-1（ビルドの範囲の検査を `snd/buildtool/float_conversion.hpp` に出し、ツールの `BuildFloat` が同じ範囲で断る。09・11 のあと）、tooling-2（19d の `Refresh` の行のテストを足した。コードは変えない）、platform-4（上の (d)。03 のあと）。どれにも、直しが無いと落ちるテストがある（2026-12-24 に 0b365ba で、直しを 1 つずつ戻して測り直した。表は `spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md` の「Item 48」。tooling-2 は製品のコードを変えていない。livelink-3 は、項目 22 のあとは項目 43 のテストが落とす（その前はどのテストも落ちなかった）。platform-4 では判断の関数まで。2 つの呼び出し元はこの環境のどの構成もコンパイルせず、読んだだけ（未確認）） | 反証の指摘 | — |
| 最後の直しのあとの追加の直し（2026-12-23） | — | 項目 20（07 のあと）: `core/src/output_profile.cpp` の `EffectiveOffset`。プレイヤーの補正が ±0 か非正規数のときは浮動小数の計算をせずビット列で決め、プロファイルの補正（float）はビット列から倍精度にする。直しが無いと clang 18 の Release で `indep_core_output_profile_test`・`core_output_profile_test`・`api_indep_output_profile_test`・`livelink_v12_record_test` が落ち、新しいテスト `CoreOutputProfile.LatencyOffsetSumDoesNotDependOnDaz` は clang 18 の Release で 46 件、gcc Debug でも 32 件落ちる（ゼロか非正規数の float のプロファイルと非正規数のプレイヤーの和を、どのコンパイラでも 0 にしていた）。2 回目の反証の直し: 項目 21（07 と最後の直しのあと）、同じファイルの分類の最後の枝で選択を持ってから `Refresh` する（符号だけの書き込みのあと、公開する `stage_amount` がセルのビット列に従う。テスト `CoreOutputProfile.SignOnlyStageAmountWriteIsPublished` と `LivelinkV12Record.SignOnlyCellWriteBeforeAMidRunRecordingReplaysTheSameState`。直しが無いと後者は 49 ブロックのうち 49 で状態が違う。gcc Debug）。項目 22（10 のあと）: `livelink/src/client.cpp` の `OutputState` と `WaitOutputState`。状態が届いた時点でその seq を出していたかを覚え、出していなかった状態は照会の答えにしない（テスト `LivelinkV12Compat.StateOfASeqNotIssuedAtArrivalNeverAnswersAQuery`、直しが無いと 3 つの場合とも落ちる。gcc Debug）。項目 23（11 のあと、979a121 からの関数）: `tool/src/document.cpp` の `JsonSameMeaning` を倍精度のビット列で比べる（DAZ の下で非正規数を 0 と読まない。`MembersTheBuildRefusesAreRewrittenNotTakenAsTheSame` の DAZ の段と `NumbersOfTheSameMeaningAreDecidedOnTheBits`、ツール込みの gcc Debug）。項目 24（11 のあと）: `tool/ui/src/output_profiles_view.cpp:38` の名前空間の別名（下の行の例外） | 反証の指摘 | — |
| 項目 24 のテスト | 決まり: 直しには、直しが無いと落ちるテストを付ける | Tela の画面の単位（`tool/ui`）は、この環境でも CI でもどの構成もコンパイルしないので、直しが無いと落ちるテストを木に置けない。この決まりの例外（apple-2 と同じ扱い）。証拠は作業用のディレクトリでの構文だけの検査（Tela のヘッダの代わりに中身の空のヘッダを自分で置いた。Tela からは何も写していない。木には入れていない）: 直しの前は gcc 13 と clang 18 の両方で `output_profiles_view.cpp:189`・`:190`（`kMaxLatencyOffsetMs`）と `:223`（`kMaxTransitionMs`）が `snd::bank_format::check` に無いと出て、直しのあとは出ない。`tool/ui/src` のほかのファイルで Tela の名前から来ない診断は無かった（残ったものは、どれも Tela の型を使う行）。Tela のタブは「書いたがビルドしていない」まま（未確認） | Tela のヘッダがこの環境に無い | Tela のヘッダを持ち込む（Structor）か、Tela の単位を検査できる機械で確かめる |
| 3 回目の反証のあとの直し（2026-12-24） | — | 項目 42（11 のあと）: `tool/src/document.cpp` の `JsonSameMeaning` は数をビルドと同じ読み方（`json::Value::AsDouble`）で比べ、ビルドが断る文字列（`1e-400` など）は同じ文字列とだけ同じ。直しが無いと `output_profile_values_test` と `patch_editor_test` が落ちる（gcc Debug、ツール込み）。項目 43: 項目 22 の決まりの句（何も持たないときだけ持つ、seq 0、一周）を押さえるテスト。一周はテスト専用の `Client::SetNextSeqForTesting`（ツールは呼ばない）で。項目 47: 実装側のライブリンクのテストで、失敗した `SND_REQUIRE` のあともクライアントを先に壊す（テストだけ） | 3 回目の反証の指摘 | — |
| 4 回目の反証と、そのあとの直し（2026-12-24） | — | main の取り込みと項目 36〜48 への反証（`reports/FINAL-round3-refutation.md`）は指摘 18 件で、製品の欠陥は無し。項目 49〜51 はテストと文書: `CoreBinaural.InfoIsOneBlocksValues` をスレッドの割り当て方に左右されない形にした（3 節）、一周のあとの seq 0・同じ seq の 2 つ目の状態・`WaitOutputState(0)` のテストを足した。項目 52〜54 は文書。独立テストの側は T8〜T12、取り込みの側は M1〜M4（README・D-226・設計書の Web の遅延、Augur の台帳など）を直した | 4 回目の反証の指摘 | — |
| 選択の入力（07） | — | 手動の選択で種類もプロファイルも 0 のときは「何もしないプロファイル」も持つ。記録のフラグに Neutral（8）を足した | 「今のものを保つ」を記録で表すため | — |
| 出力段の入れ替え（07） | — | 効きが 0 になるちょうどのフレームで入れ替える | 段差を出さない | — |
| 5.1 → 4.0 の畳み込み（08） | 文書に無い | `pan.hpp` の決まりから導いた係数（サラウンドは後ろの組に 1、センターは L / R に 1/√2、LFE は捨てる） | 決まりを写した | 係数を変える |
| `null` の読み方（09） | 文書に無い | 出力プロファイルの任意の項目の `null` は書かないのと同じ。文書を直した | 979a121 からのビルドツールの共通の読み方 | — |
| 名前を変えたプロファイルの別名の行（09） | 文書に無い | 今の id | ほかの種類と同じ | — |
| DAZ / FTZ（09、10、11） | — | 浮動小数の範囲の検査・バンクのバイト・設定の検査を、呼んだスレッドの DAZ / FTZ に左右されないようにした（ビット列で決める）。979a121 からある同じ依存（ビルドツールの古い列、1.3 より前のコマンドの規則）は直していない | 結果がスレッドの設定で変わらないように | 古い依存も直す |
| 完了したパッケージのあとの変更 | — | 01 の `config_check.cpp`、05 の `device_info.cpp`、07 の `output_profile.cpp`・`output_profile_select.cpp`（コメント）、09 のビルドツール（`ToFloat` を公開ヘッダへ）を、あとのパッケージの直しで変えた | 反証の指摘の直し | — |
| 記録と再生（10） | — | `Client` は照会を出した順で最新の答えを持つ。切り替えの途中で始めた記録は「失った状態」に数える（控えめに）。QueryBanks で 3 つ以上のバンクの返事の見込みの不足は 979a121 から残る | 反証の指摘 | — |
| 既存のテストの書き換え（10） | 指示書が名指ししたものだけ | ほかに `tests/integration` の 2 行（1.1 の事実を固定していた行）を直した。検査の性質は変わらない | 1.2 で番号が使われたため | — |
| 06 の独立テストの試験台 | — | `indep_core_binaural_test` が、テスト用のバンクのバイト列を 1 回だけ作って使い回す（スレッド検査で 600 秒の上限に当たっていた） | 原因を測ったうえで、ケースと検査を減らさずに速くする | — |
| ツール（11） | 指示書 4 節「接続時と命令のあと」に照会 | 1.2 のゲームにつながっている間は 500 ms ごとに照会する。画面では、描画のチャンネル数とバイノーラルの経路を作者が選ぶ（core の決まりを写さない）。イベントのログの行には空間のモード・出力段・出どころを出せない（プロトコルに無い） | 反証の指摘 | — |
| ツール（11）: 命令が効いたことの確かめ（W6、項目 19） | 指示書 4 節: 機器のプレビューの命令のあとに状態を問い合わせる | 命令のあとに、どのゲームにも無いセル（OPRF の id の列、実行時の id 0）の `ReadCell` を障壁として 2 回送る。オーディオのスレッドは `ReadCell` を命令の順に読むので、その答えが来れば前の命令は適用済み、2 回目で次のブロックも描画済み。障壁の答えのあとに出した問い合わせの答えだけを「今の状態」として受け取る | 機器の種類だけでは、前の命令の答え（たとえば `MANUAL_NOT_FOUND`）と新しい命令の答えを見分けられなかった。契約・プロトコル・状態の構造体を変えずに順序を確かめるため | 状態の構造体に「求めた id」の欄を足す（契約の変更） |
| ツール（11）: 問い合わせの終わり方（19b、19c、19d） | 指示書: 上限つきで問い合わせを終える | 命令のあとの問い合わせは時間で終える（`kRefreshTimeoutMs` = 20000 ms = core が切り詰める最長の切り替え 10 秒 + 往復の 10 秒。テストのために変えられる）。リンクがオンラインでなくなったとき、新しいセッションを見たときも終える（見ていない再接続のときは古い障壁を捨てる）。新しい命令で置き換えた障壁の答えは、届いたときに受け取る（`kStaleBarriers`、16 件まで）。問い合わせを送れなかったとき（`QueryOutput` が 0 を返した）は、古い答えで終えず、定期の問い合わせも止めない | 回数で数えると実際の時間がホストのフレームの速さで変わり、長い切り替えの途中で終わった。再接続で seq が振り直されると、残した古い seq がほかの部品の答えを取ってしまう。送れなかった問い合わせのあとに古い答えで終えると、適用前の状態を見せる | 上限の時間を変える。終わり方を `refreshing()` の約束として変える（画面は `refreshing()` を使っていない） |
| Praesidium の基準 | 指示書は `--base origin/main` | `--base 979a121` | main が 2026-12-04 に 608b615 へ進み、`origin/main` では関係の無い変更で `error` になった。main を取り込む前の実行（4 節の「前の時点の記録」）はどれも 979a121 が基準。取り込んだあとは PR の基準 dd91f2f（979a121 でも回した） | — |
| Praesidium と Tela | 指示書は passed を提出の条件にしている | `error`（4 節）。単位を外したり偽のパッケージを置いたり、上限を下回らせるために `praesidium.json` を変えたりはしていない | Tela のヘッダがこの環境に無い。main を取り込んだあとは、PR が 1 回の上限の 256 単位も超える（`native analysis unit limit`） | Tela のヘッダを持ち込む（Structor）か、Tela の単位の扱いを決める。上限を超える PR の調べ方 |
| main（dd91f2f）の取り込み | 作業の間は取り込まない | 2026-12-24 に取り込んだ（3111d94。オーナーの 12-24 の指示「おわってCI通ったらマージね」を受けて）。ぶつかった 8 つのファイルは `reports/MERGE-main.md`。`praesidium.json` は main の `tools/augur/sync_ledger.mjs` の形で作り直した。main が別の決定に D-220〜D-224 を使っていたので、この作業の D-220〜D-224 を D-240〜D-244 に付け替えた（O24。統括の既定の案で、オーナーには知らせた）。`.github/workflows/ci.yml` は main が消しているが、CI を回すあいだだけ残し、CI のあとに 1 つのコミットで消す（O25） | PR をマージできるようにするため | — |
| WASAPI のプロパティの読み直しの場所（FINAL 1.8、S2、D-226 の訂正） | 描画スレッドで、バッファを満たした直後だけ | ストリームが動いていないときは、機器のスレッドで、通知を受けた時点か 250 ms の残りを待った時点で読み直す（250 ms に 1 回まで。`infoRefreshMaxNs` に数えるのは動いているストリームでの読み直しだけ）。D-226 を直した | 満たすバッファが無いときにも変化を拾うため（03 の反証の logic-4） | — |
| 09 の前からあること（979a121 から。直していない） | — | ほかの種類で必須の数に `null` を書くと 0 として通る（ducking の `amountDb`、voiceLimitGroup の `maxVoices`）。`effects: null` はエラー、`sends: null` は通る。`sends: "文字列"` と `values: null` は黙って無視される。`bank-format.md` 8.4 は列の配列が重なっているバンクを断ることを書いていない。チャンクと表のヘッダの予約の領域は検査していない | この作業の外（979a121 のビルドツールと文書） | 直すかどうか |
| 書かれた `stageAmount` の −0（09） | — | 検査を通り、−0 のまま公開される（数としては 0 と同じ） | 文書が決めていない | +0 にそろえる |
| 11 の W5（979a121 からの動きを変えた） | — | `ConfigText` が `FLT_MAX` を `3.40282347e+38` と書き、`ParseConfigLine` がその行を断っていた（前からあるメンバーでも）。06ba409 で読めるようにした | 書いた設定の文を読み戻せるようにする | — |
| 10 の記録と再生の細部 | — | 再生のときの設定の比べ方（`SameOutputConfig`）は `transitionMs` をビット列で比べる（−0 と 0 は違う、`kReplayOutputConfig` が立つ）。実装が指示書と違えた 3 点: 知らない形の変数を飛ばす、再生の `transition_seconds`、作成時からの記録にバンクがあるときの `ReproducesRecordedRun` | どれも文書（`livelink-protocol.md`）に照らして実装の側が正しいと独立テスト側が判断した | — |
| R-4（03、979a121 から） | — | `OpenStream()`（`platform/src/windows/wasapi_output_device.cpp:300`）は `CheckedMul` のあふれで `ReleaseStream()` せずに戻る。公開の前なので S2 は守られている | 03 の範囲の外として直していない | 直す |
| 04 の指示書の訂正 | 指示書の数 | 頭の反対側へ飛んだときの移行は約 64 ms ではなく約 33 ms（48 kHz で 1574 フレーム）。`Binaural.IldIsFrequencyDependent` の期待は遅れる側の耳の補間器の応答も掛けたもの。無音にしてから状態が 0 になるまでは `ringFrames + 64` に 2 つの極の減衰分を足した値（48 kHz で 398 フレーム以内、実測 220）。低いサンプルレートでは極を 0.45·fs で抑える。入力の非正規化数はリングでは丸めない | 指示書の数が指示書自身の決めたものと合わなかった（`STATUS.md` 5 節） | — |
| `Acceptance.Replay`（12） | 指示書: 記録の口に統合テストから届くなら書く | 最初の版では「届かない」として書かなかった（誤り）。反証で届くと分かったので書いた（1 節） | — | — |
| 受け入れのテストの数え方 | 指示書は「200 ms ± 1 ブロック」 | 0 dB と −12 dB の間にあるブロックを数え、直線は両端のブロックを除いて当てはめた | 切り替えはブロックの途中で始まり、途中で終わる | — |

## 3. 実行したコマンドと結果

すべて Linux、4 並列（`ctest -j4 --output-on-failure`）。**この報告を書いたセッションが自分で回した。** CI（`.github/workflows/ci.yml` の 5 つのジョブ:
gcc-debug、clang-debug、asan-ubsan、tsan、no-opus）は最後の先頭で統括が起動し、結果は `STATUS.md` 7 節に書く（この報告を書いた時点では、まだ無い）。CI はツール込みの構成を作らないので、ツールのテストは CI では動かない（この表の「ツール込み」の行だけ）。

**最後のコードの先頭 e3b27f3 での結果**（main の取り込みと、項目 21〜54 のコードの直しのあと。コマンドは下の e609b2f の表と同じで、clang 18 のツール込みは
`-B build-ctool -DSND_BUILD_TOOL_CORE=ON -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18`。結果の行はそのまま。どの構成も最後まで回したのは 1 回ずつ）:

| 構成 | コミット | 結果の行（そのまま） | 数 |
| --- | --- | --- | --- |
| gcc 13 Debug | e3b27f3 | `100% tests passed, 0 tests failed out of 368` | 登録 369（うち無効 1）。ctest の母数 368 = 実行 367 + スキップ 1 |
| clang 18 Debug | e3b27f3 | `100% tests passed, 0 tests failed out of 368` | 同上 |
| clang 18 Release（`-O3`） | e3b27f3 | `100% tests passed, 0 tests failed out of 368` | 同上 |
| gcc Release（`-O3`） | e3b27f3 | `100% tests passed, 0 tests failed out of 368` | 同上 |
| アドレス + 未定義動作 | e3b27f3 | `100% tests passed, 0 tests failed out of 368` | 同上 |
| ツール込み（gcc） | e3b27f3 | `100% tests passed, 0 tests failed out of 456` | 登録 460（うち無効 4）。ctest の母数 456 = 実行 455 + スキップ 1 |
| ツール込み（clang 18） | e3b27f3 | `100% tests passed, 0 tests failed out of 456` | 同上 |
| スレッド検査 | e3b27f3（下の注） | `99% tests passed, 1 tests failed out of 368`。落ちたのは `livelink_indep_s7_live_test`（`IndepS7Audition.StopAllStopsOnlyAuditions`、`livelink/test/indep_s7_live_test.cpp:546` の `VoiceCount(f) == 3u`、値は 2）。下の段落 | 登録 369（うち無効 1） |
| MinGW-w64（コンパイルだけ） | e3b27f3（下の注） | 終了コード 0（全体の組み立て）。警告は 979a121 からある `wasapi_notification_client.hpp:26` の `-Wnon-virtual-dtor` の 2 件だけ。動かしてはいない | — |
| MSVC / clang-cl | — | 未実行（この環境に無い） | — |

注: スレッド検査の 1 回目は、実行の時間の上限（2 時間、9 構成を続けて回した合計）で 369 本のうち 95 本が終わったところで止まった（そこまでに落ちたものは無い）。
上の行は、始めから回し直した結果。回し直したスレッド検査と MinGW の作業ツリーは 1552deb で、e3b27f3 と違うのは `spec/` の中の文書だけ。

スレッド検査で落ちた `StopAllStopsOnlyAuditions`: ログにスレッド検査の報告（データ競合）は無く、落ちたのは値の検査だけ。同じバイナリを単独で 20 回と、ctest で 1 回回すと、どれも通った。
`livelink_indep_s7_live_test` は `STATUS.md` 5 節の「負荷で落ちることがあるテスト」の一覧にあり、このケースも前に全体の実行で落ちたことがある（`STATUS.md` の a3d8ea9 の行）。このケースの中身は 979a121 から変わっていない。
原因は統括が調べた（`STATUS.md` 5 節。この報告を書いたセッションの確かめではない）: サーバーは Ack を送ってから、記録した命令を音声スレッドへ渡す（`livelink/src/server.cpp:1180-1184`）ので、その間で止められると、テストの決まった 4 歩が 2 つ目の試聴より先に終わる。順番は 979a121 から同じで、テストの仮定の問題。
この報告を書いたセッションが e3b27f3 のスレッド検査で全体を最後まで回したのはこの 1 回で、100 % にはなっていない。

この報告の「確認済み」に数えない、ほかのセッションの結果: clang 18 のアドレス + 未定義動作とスレッド検査は、e3b27f3 でどちらも `100% tests passed, 0 tests failed out of 368`（`reports/O21-clang-sanitizers.md` 9 節。上の表のサニタイザの 2 行は gcc 13）。

以下は前の時点の記録（その時点のコミットで回したもの。最後の先頭の結果は上の表）。

main を取り込む前の 8ce9dc1 と 011c3aa の結果（2 回目の直しと、追加の項目 36〜41 のあと）:

| 構成 | コミット | 結果の行（そのまま） | 数 |
| --- | --- | --- | --- |
| gcc 13 Debug | 8ce9dc1 | `100% tests passed, 0 tests failed out of 362` | 登録 363（うち無効 1）。ctest の母数 362 = 実行 361 + スキップ 1 |
| ツール込み（gcc） | 8ce9dc1 | `99% tests passed, 1 tests failed out of 448`。落ちたのは `dsp_indep_s7d_test`（`dsp/test/indep_convolution_test.cpp:1253` の `middle.slot == a.slot + 1u && end.slot == middle.slot + 1u`）。`STATUS.md` 5 節の「負荷で落ちることがあるテスト」の一覧にある。畳み込みはこの作業で変えていない。単独で 20 回、ctest で 1 回、どれも通った | 登録 452（うち無効 4）。ctest の母数 448 = 実行 447 + スキップ 1 |
| ツール込み（clang 18） | 8ce9dc1 | `100% tests passed, 0 tests failed out of 448` | 同上 |
| clang 18 Debug | 011c3aa | `100% tests passed, 0 tests failed out of 362` | 登録 363（うち無効 1） |
| clang 18 Release（`-O3`） | 011c3aa | `100% tests passed, 0 tests failed out of 362` | 同上 |
| gcc Release（`-O3`） | 011c3aa | `100% tests passed, 0 tests failed out of 362` | 同上 |
| アドレス + 未定義動作 | 011c3aa | `100% tests passed, 0 tests failed out of 362` | 同上 |
| スレッド検査 | 011c3aa | `100% tests passed, 0 tests failed out of 362` | 同上 |
| MinGW-w64（コンパイルだけ） | 011c3aa | 終了コード 0（前の版からの差分の組み立て。警告は出なかった。979a121 からある 2 件の `-Wnon-virtual-dtor` は組み立て直さなかったファイルのもの） | — |
| MSVC / clang-cl | — | 未実行（この環境に無い） | — |

011c3aa から 8ce9dc1 で変わったのは、ツールのテストの分け方（項目 36。ツール込みの構成だけが作る）と、コメントと文書（項目 37〜41、`sonus.h`・`types.h`・`binaural.hpp`・`coreaudio_output_device.hpp` のコメントを含む）と、統括の文書だけ。指示書が求めた gcc Debug とツール込みは 8ce9dc1 で回し直した。ほかの 5 構成と MinGW は 011c3aa の結果（コードの違いはコメントだけ）。
011c3aa では、ツール込みの gcc で `physics_indep_recheck`（`physics/test/indep_recheck_test.cpp:274` の `f.loaded`。一覧にあるのはテストの名前で、行は別（`:113`）。今回の行（`:274`）は 2026-12-24 に初めて見た。単独 20 回・CI の条件 20 回で通った）が 1 回落ち、ほかは 100 %。
その前に 01baf38（gcc / clang の 6 構成は faa477e）で回したときは、8 構成すべてが 100 %（362 と 445）だった。どの構成も 1 回ずつ回した。
2 回目の直しで変えたバイナリの繰り返しは、`spec/handoff/device-adaptive-audio/reports/FINAL-fixer.md` の 2 回目の節に書く。

最後の差分全体への反証のあとの直し（2026-12-23）。コードは e609b2f（ブランチでは 7ad4242 = e609b2f + 統括の文書のコミット）:

| 構成 | コマンド | 結果の行（そのまま） | 数 |
| --- | --- | --- | --- |
| gcc 13 Debug | `cmake -S . -B build -G Ninja` → `ctest --test-dir build -j4` | `100% tests passed, 0 tests failed out of 358`（e609b2f） | 登録 359（うち無効 1）。ctest の母数 358 = 実行 357 + スキップ 1 |
| clang 18 Debug | `-B build-clang -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18` | `100% tests passed, 0 tests failed out of 358`（e609b2f） | 同上 |
| アドレス + 未定義動作 | `-B build-asan -DSND_SANITIZE=address,undefined` | `100% tests passed, 0 tests failed out of 358`（7ad4242） | 同上 |
| スレッド検査 | `-B build-tsan -DSND_SANITIZE=thread` | `100% tests passed, 0 tests failed out of 358`（7ad4242） | 同上 |
| gcc Release（`-O3`） | `-B build-rel -DCMAKE_BUILD_TYPE=Release` | `100% tests passed, 0 tests failed out of 358`（e609b2f） | 同上 |
| ツール込み | `-B build-tool -DSND_BUILD_TOOL_CORE=ON` | `100% tests passed, 0 tests failed out of 440`（e609b2f） | 登録 444（うち無効 4）。ctest の母数 440 = 実行 439 + スキップ 1 |
| MinGW-w64（Windows 向け、コンパイルだけ） | `FINAL.md` 4 節の `[mingw]`、`--target sonus_platform sonus` | 終了コード 0（7ad4242）。警告は 979a121 からある `wasapi_notification_client.hpp:26` の `-Wnon-virtual-dtor` の 2 件だけ。動かしてはいない | テストは作らない（`SND_BUILD_TESTS=OFF`） |
| clang 18 Release（`-O3`） | `-B build-crel -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang-18 -DCMAKE_CXX_COMPILER=clang++-18` | e609b2f では回していない（未実行）。統括が 2cf6b7c（同じ形の `EffectiveOffset`）で回すと 6 本が落ちた（`STATUS.md` 5 節「clang 18 の Release で落ちるテスト」）。直しは追加の項目 20（下の表）。最後の先頭 e3b27f3 では `100% tests passed, 0 tests failed out of 368`（最初の表） | 同上 |
| MSVC / clang-cl | — | 未実行（この環境に無い） | — |

追加の項目 20（clang 18 の Release で、公開する遅延の補正が FTZ / DAZ に左右されていた。`core/src/output_profile.cpp` の `EffectiveOffset`、19cd499。
ブランチでは 11fe712 の中）のあとの結果:

| 構成 | 結果の行（そのまま、19cd499 か 11fe712。コードは同じ） |
| --- | --- |
| gcc 13 Debug | `100% tests passed, 0 tests failed out of 358` |
| clang 18 Debug | `100% tests passed, 0 tests failed out of 358` |
| clang 18 Release（`-O3`） | `99% tests passed, 1 tests failed out of 358`。落ちたのは `livelink_indep_v12_record_test`（`IndepV12Record.ApplyRecordedOutputConfigTouchesOnlyItsFields`、`:313`・`:327`）だけ。テストが値の決まっていない詰め物のバイトを含む `snd_config` を丸ごと比べているためで、製品の欠陥ではない（独立テスト側が直す。`STATUS.md` 5 節） |
| アドレス + 未定義動作 | `100% tests passed, 0 tests failed out of 358` |
| スレッド検査 | `99% tests passed, 2 tests failed out of 358`（`dsp_test_scalar` と `bank_struct_fuzz_test` が時間切れ。単独で回し直すとどちらも通った） |
| gcc Release | `99% tests passed, 1 tests failed out of 358`（`livelink_indep_s7_live_test`、既知の一覧。単独で 5 回とも通った） |
| ツール込み（gcc） | `100% tests passed, 0 tests failed out of 440` |
| ツール込み（clang 18） | `99% tests passed, 1 tests failed out of 440`（`api_indep_runtime_test`、既知の一覧。単独で 5 回とも通った） |
| MinGW-w64 | 終了コード 0 |

e609b2f のその前の版（fd38495、同じコードで、新しい api のテストの死んだ代入 1 か所だけ違う）では、gcc Debug で `api_indep_runtime_test`（既知の一覧）が、
gcc Release で `physics_playback_test`（既知の一覧）と `physics_indep_stall`（`indep_stall_test.cpp:361` の `f.Ok()`。単独で 35 回とも通った。physics は 979a121
から変わっていない。負荷で落ちたもので、原因は分からない）が 1 回ずつ落ちた。1762f09（同じコード）のツール込みでは `physics_indep_final`（既知の一覧。979a121 でも落ちる）が落ちた。

Apple のグルー（`platform/src/apple/coreaudio_output_device.cpp`）: Apple の SDK は無い。作業用のディレクトリに自分で書いた型と関数の宣言だけの代わりのヘッダ
（Apple のヘッダの写しではない。木には入れていない）を置いて、gcc 13 と clang 18 の `-fsyntax-only -Wall -Wextra -Wshadow`（clang は `-Werror` も）で、macOS の枝
（`TARGET_OS_IPHONE` 0）と iOS の枝（1）の両方を通した。警告もエラーも無い。リンクも実行もしていないので、判定は「未確認」のまま（型と関数の形は本物の SDK と照合していない）。

12 の報告の時点（2cf6b7c）の結果:

| 構成 | 結果の行（そのまま、2cf6b7c） |
| --- | --- |
| gcc 13 Debug、clang 18 Debug、アドレス + 未定義動作、スレッド検査、gcc Release | どれも `100% tests passed, 0 tests failed out of 358` |
| ツール込み | `100% tests passed, 0 tests failed out of 440` |
| MinGW-w64 | 終了コード 0（`[4/4] Linking CXX static library livelink/libsonus_livelink.a`。警告は上と同じ 2 件） |

失敗したもの: 2cf6b7c の 6 構成では無い。前の版（99e1bf1）では clang 18 で `physics_playback_test`（`PhysicsPlayback.HeldEmitterWaitsForTheSystem`、
`physics/test/physics_playback_test.cpp:391` の `w.ok`。負荷で落ちることがあるテストの一覧にある）が 1 回落ち、単独で 5 回中 5 回通った。

スキップと無効（どの構成も同じ。どれも 979a121 から）:

- `platform_device_play_test`: スキップ。実機の音を出すテストで、`SND_DEVICE_TEST=1` のときだけ動く（README）。
- `buildtool_indep_s7_defects_test`、ツール込みでは `tool_indep_s7_live_defects_test`、`tool_indep_s7_live_hang_test`、`tool_indep_s7_defects_test`: 無効。
  どれも、ケースを 1 つずつ別の CTest のテストとして登録して回しているので、まとめのバイナリを無効にしている（CMake の `# run per defect below`）。
  ケースごとのテストは回って通っている。

受け入れのテストの繰り返し（2cf6b7c のビルド）:

| 条件 | 結果 |
| --- | --- |
| gcc Debug で単独 100 回 | 失敗 0 |
| CI の条件（`setpriv --bounding-set -sys_nice --inh-caps -sys_nice taskset -c 0`）で 100 回 | 失敗 0 |
| gcc Debug で 4 つ同時 × 30 回（120 回） | 失敗 0 |
| スレッド検査で `ctest -R device_profile_acceptance --repeat until-fail:20` | 20 回とも通った（同じ名前に当たる独立テスト側の 5 本も） |

`CoreBinaural.InfoIsOneBlocksValues`（項目 49。`core_binaural_test`）が示すこと: 1 つのプロセッサでは、読みと公開が重なるのは書き手が公開の途中で止められたときだけなので、
公開のあいだの読みがそろっていることは示すが、やり直しの抜け（WP-07 の変異 M13・M14）は捕まえない。2 つ以上のプロセッサでは捕まえる（変異と繰り返しの数は `reports/FINAL-fixer.md` の項目 49）。

負荷で落ちることがあるテストの一覧は `STATUS.md` 5 節にある。2026-12-24 に main を取り込んだ木（22890e4）で新しく見られた行が 2 つある（どちらもほかの子セッションの報告で、この報告を書いたセッションは再現していない。
原因の見立ても報告のもの。上の「確認済み」には数えない）: `physics_indep_recheck` の `SuspendHoldsThenResumeReleases`（`physics/test/indep_recheck_test.cpp:314` の `f.Ok()`、clang 18 Release で 1 回）と、
`api_indep_host_fs_test` の `IndepHostFs.LinkSwapNeverReadsOutside`（`indep_host_fs_test.cpp:319` の `inside > 0`、clang 18 のスレッド検査で 1 回）。

ほかの確かめ（指示書 5 節。どれもこの報告を書いたセッションが e3b27f3 で数えた）:

- 変わったファイル: PR の基準 dd91f2f に対して 350（`git diff --name-only dd91f2f e3b27f3`。`.anatomia`、`.augur`、`.github`、`README.md`、`api`、`bank`、`buildtool`、`cmake`、`contract`、`core`、`dsp`、`jobs`、
  `livelink`、`platform`、`praesidium.json`、`spec`、`tests`、`tool`）。979a121 に対しては 431（main の変更を含む）。取り込む前は 8ce9dc1 で 339、2cf6b7c で 315（どちらも 979a121 に対して）。
  `.github` は dd91f2f に無い `ci.yml` 1 つだけで、CI のあとに消す（O25）。
- 凍結ヘッダで 979a121 から消えた・変わった行は 10 行（`git diff 979a121 -- contract/public contract/internal | grep -E '^-[^-]'`）。dd91f2f に対しても同じ 10 行。`STATUS.md` 5 節の 10 行と同じ。12 は凍結ヘッダを変えていない。
- `praesidium.json`: 単位 254（取り込む前は 8ce9dc1 で 209、2cf6b7c で 197）、重複なし、無いファイルを指す単位なし。
- 新しいパス: dd91f2f から足したファイル 200 本は、`.github/workflows/ci.yml`（上のとおり消す）のほかはどれも `spec/domains/*.domain.json` のどれかに当たる。979a121 からは 253 本
  （main の足したものを含む。取り込む前は 8ce9dc1 で 195、2cf6b7c で 177）。`.anatomia/layers.json` に `buildtool/test/data/sample/outputProfiles/*` がある。
- `grep -rn "NOT_IMPLEMENTED" api/compose/c_api_*.cpp` は空。
- `CONTRACTS.md`: 冒頭の版は 1.3 / 2.2 / 1.2、`## 契約 1.3（出力機器の検知と自動調整）での決定` はファイルの終わりの 2 段目の節、7 節に段階 7 から移した行と 1.3 の
  3 行。段階 7 の節の印はどれも「（§7 へ移した）」。main の衝突音の節に「変更履歴（§7 に移す 1 行）」が 1 つ残っていて（`CONTRACTS.md:621`）、その行は 7 節に無い（main の節なので触っていない）。
- README の実機用のプログラム（`sonus_device_info.cpp`）は、Linux で CMake のプロジェクトとして組み立てて ALSA の既定を null の PCM にして動いた
  （`at start: kind 0 transport 0 layout 0 mask 0x0 speakers 0 channels 2 render 2 rate 48000 flags 0x0 latency 0.0160 s source 1 changes 0 name "default"`）。
  MinGW-w64 では構成とリンクまで（`sonus_device_info.exe`）。実機では動かしていない。

## 4. Praesidium

Revisor 89ebdab の Praesidium を、コミットのきれいな写し（`git worktree add --detach`）に対して回した。基準（`--base`）は、main を取り込む前のコミット
（2cf6b7c・e609b2f・01baf38・011c3aa・8ce9dc1）では 979a121、取り込んだあとの e3b27f3 では PR の基準の dd91f2f。e3b27f3 は 979a121 でも回した。

**最後のコードの先頭 e3b27f3 の本当の実行**（道具は変えていない。終了コードはどちらも 2）。結果の行（そのまま。1 行目が `--base dd91f2f`、2 行目が `--base 979a121`）:

```
{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":5633}
{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":3113}
```

**Praesidium は passed ではない（未確認のまま）。** 原因は 2 つ:

1. 1 回の検査で解析できる数の上限 256 を超える（dd91f2f に対して 267、979a121 に対して 311。数の内訳はこの節の終わりの表）。Revisor の写し（このリポジトリの外）で例外を表示させると、
   どちらの基準でも `native analysis unit limit`。
2. Tela の画面の単位（`"packages": ["tela"]`）は、この環境に Tela のヘッダが無いので解析できない（下の 2cf6b7c の原因と同じ）。上限を超えていなくても、これで `error` になる。

**e3b27f3 の、分けた参考の実行**（passed には数えない）。Tela の画面の部分（`tool/ui`・`tool/app` と `tela` の単位のファイル）を dd91f2f の版に戻した写し（単位 254 → 244）で、
dd91f2f から変わったネイティブのファイル 230 と設定が変わった単位 180 を合わせた 256 のファイルを、100・100・56 の 3 つに分けた。写しと分割用の基準のコミットはこの機械の中だけにあり、push していない。
ほかに何も動かしていないときに回した:

| 分割 | 基準 → 先頭（写しの中のコミット） | 結果 | `nativeUnits` | 指摘 | `durationMs` |
| --- | --- | --- | --- | --- | --- |
| 1（100） | dbf537c → a12c3fc | `passed` | 101 | 0 | 532945 |
| 2（100） | 0f15470 → 96aaa5f | `passed`。`coverage.nativeNotAnalyzed` は Windows と Apple の単位の 7 本（下の 2cf6b7c と同じ 7 本） | 93 | 0 | 343366 |
| 3（56） | 22a6d2b → 0ac62f6 | **`failed`**。55 本が通り、`tool/preview/include/snd/tool/preview/preview_engine.hpp` が `compiler-failed`（`snd/core/output_profile.hpp` が見つからない） | 56 | 0 | 395448 |

分割 3 の失敗は写しの作り方のせい: 変わったヘッダは、`praesidium.json` の順でそのヘッダが見える最初の単位で解析される。本物の台帳ではそれは `tool/app/main.cpp`（Tela の単位。`core/include` を持つ）だが、写しでは
`tool/preview/cli/sonus_suggest.cpp`（`core/include` を持たない）になる。写しから `tool/preview/cli/` の 3 単位も外して、このヘッダと `preview_engine.cpp` だけを回すと（ceb26ca → f00ee4c）`passed`、2 単位、指摘 0。
Tela の画面の単位と、分けないひとまとまりの検査は、どの実行でも確かめていない。

以下は前の時点の記録。

**main を取り込む前の先頭 8ce9dc1 の本当の実行**（きれいな写し）。結果の行（そのまま）:

```
{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":3048}
```

原因は下と同じ（Tela のヘッダがこの環境に無い）。**Praesidium は passed ではない（未確認のまま）。** 解析の前で止まるので、この行には `terminated` も `native.configuration-required` も無い。

**8ce9dc1 の、Tela の単位を除いた参考の実行**（passed には数えない。作り方は下と同じ: 8ce9dc1 のコードに、Tela の画面のファイルを 7ea2f76 に戻し、
`praesidium.json` から 7ea2f76 に無かった Tela の単位 6 本を外した写しを、写しの中でコミットした c782d37、push していない）:
`status` passed、指摘 0、検査 221 本がすべて passed（`terminated` も `native.configuration-required` も無い。分けた 4 つのツールのテストの単位も passed）、`nativeUnits` 221、`nativeScope` changed、
`durationMs` 1024996。`coverage.nativeNotAnalyzed` は下と同じ 7 本（Windows と Apple の単位）。ほかのテストを回していないときに回した。
前の時点の同じ作り方の写し: 011c3aa（36cdf1f）は passed・218 本、01baf38（8e358b2）は passed・214 本。011c3aa の本当の実行は `error`（durationMs 2488）。

**最後の直しの本当の実行**（e609b2f、作業ツリーはきれい）。結果の行（そのまま）:

```
{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":2959}
```

原因は下の 2cf6b7c と同じ（Tela のヘッダの包みがこの環境に無い。Revisor の写しの外で `scan.mjs` の例外を表示させると `header package not installed on inspection host`）。

**最後の直しの、Tela の単位を除いた参考の実行**（passed には数えない。作り方は下と同じで、e609b2f のコードの写しの中でコミットした 086ed37、push していない）:
`status` passed、指摘 0、検査 208 本が通った、`nativeUnits` 208、`nativeScope` changed、`durationMs` 1090547。`coverage.nativeNotAnalyzed` は下と同じ 7 本
（Windows と Apple の単位）。この参考の実行の 1 回目（同じコードの前の版）は、新しい api のテストの死んだ代入（`deadcode.DeadStores`、`api_output_device_test.cpp:1312`）
で `failed` になったので、その行を直した（e609b2f に入っている）。テストを回しながら回した 1 回は、1 つの単位が `terminated`（時間切れ）で `error` になったので、ほかに何も
動かしていないときに回し直した。

**12 の報告の時点の本当の実行**（2cf6b7c）。結果の行（そのまま）:

```
{"tool":"Praesidium","version":1,"status":"error","findings":[],"checks":[],"reason":"inspection incomplete: check repository files, limits and praesidium.json","durationMs":2570}
```

原因: Tela の画面の単位（`"packages": ["tela"]`、`tool/ui` と `tool/app/main.cpp`）が変更の範囲にあり、この環境には Tela のヘッダが無いので解析できない（`STATUS.md` 3 節）。
**Praesidium は passed ではない。** 受け入れ条件の「Praesidium が通る」は未確認（オーナーの決定待ち: Tela のヘッダを Structor で持ち込むか、Tela の単位の扱いを決める）。
単位を外したり偽のパッケージを置いたり、Tela のヘッダを持ち込んだりはしていない。

**Tela の単位を除いた参考の実行**（passed には数えない。`b-common.md` の作り方: 2cf6b7c を別の場所に `git worktree add --detach` し、`tool/ui`、`tool/app/main.cpp`、
`tool/test/ui_buses_screen_test.cpp` を 7ea2f76 に戻し、7ea2f76 のあとに足した画面のファイルを `git rm` し、7ea2f76 に無かった Tela の単位を `praesidium.json` から
外して、その状態を写しの中でコミットした（f9eb61a、push していない））:

- `status` passed、指摘 0、検査 208 本が通った、`nativeUnits` 208、`nativeScope` changed、`durationMs` 922121。
- `coverage.nativeNotAnalyzed`（そのまま）: `["platform/src/apple/ios_audio_session.mm", "platform/src/windows/wasapi_endpoint_info.cpp", "platform/src/windows/wasapi_output_device.cpp", "platform/src/windows/wasapi_notification_client.cpp", "platform/src/apple/macos_devices.cpp", "platform/src/apple/macos_device_watch.cpp", "platform/src/apple/coreaudio_output_device.cpp"]`
  （Windows と Apple の単位。Linux の機械では OS のヘッダが無いので解析しない。`.mm` は Objective-C++ で単位が無い）。

1 回の検査で解析するファイルの数（上限 256、`native.mjs:27` の `UNIT_LIMIT`。上限の検査は「範囲の単位 + 変わったヘッダの仕事 + 断片の仕事」の和）:
Revisor の写し（このリポジトリの外）の上限の検査の直前に、その 3 つの数を表示する 1 行を足して回した（ほかは変えていない）。

| 対象 | 範囲の単位 | ヘッダの仕事 | 断片 | 合計 |
| --- | --- | --- | --- | --- |
| ブランチそのもの（e3b27f3、`--base dd91f2f`） | 199 | 68 | 0 | **267**（上限 256 を超える） |
| ブランチそのもの（e3b27f3、`--base 979a121`） | 221 | 90 | 0 | **311**（上限 256 を超える） |
| ブランチそのもの（2cf6b7c） | 155 | 66 | 0 | **221**（240 より少ない） |
| 参考の写し（Tela の単位を除いたもの） | 149 | 65 | 0 | 214。そのうち解析されたのが `nativeUnits` 208 |

2cf6b7c のブランチの 221 のうち、この環境で解析できないのは Windows / Apple の単位と Tela の単位（Tela の単位がある限り、検査は解析の前に `error` で止まる）。

## 5. 実機で確かめること

どの欄も、人が実機で確かめるまで「未確認」。期待する値は対応表（`platform/src/common/device_kind.cpp`）から書いた。種類・接続・配置の番号は
README の「出力機器の種類の確認（実機）」の表。

### 5.1 Windows

| 機器・場面 | 期待する種類 | 結果 |
| --- | --- | --- |
| 内蔵スピーカー | BUILTIN_SPEAKER（KSJACK の GenLocation が内部か PortConnection が一体） | 未確認 |
| 3.5 mm のヘッドホン | HEADPHONES | 未確認 |
| USB ヘッドセット | HEADSET か EXTERNAL_DAC、接続 USB（列挙子の名前があるか） | 未確認 |
| HDMI のテレビ | HDMI（JackSubType の GUID の値） | 未確認 |
| DisplayPort のモニタ | HDMI、接続 DISPLAYPORT（JackSubType の GUID の値） | 未確認 |
| S/PDIF | SPDIF | 未確認 |
| Bluetooth A2DP ヘッドホン | BLUETOOTH_HEADPHONES か BLUETOOTH（端点に `PKEY_Device_EnumeratorName` があるか。無ければトポロジの機器 id） | 未確認 |
| Bluetooth ハンズフリー | BLUETOOTH_HEADSET | 未確認 |
| Bluetooth スピーカー | BLUETOOTH_SPEAKER か BLUETOOTH | 未確認 |
| 5.1 に設定した端点 | 配置 SURROUND_5（PhysicalSpeakers のマスク） | 未確認 |
| 再生中に「スピーカーの構成」を変える | CHANGED が 1 つ、情報が新しくなる（`OnPropertyValueChanged` に 4 つの鍵のどれかで届くか。`UNVERIFIED(not run on Windows)`、`wasapi_notification_client.cpp:64`） | 未確認 |
| 1 つの端点に端子が複数ある機器（前面と背面のヘッドホン端子など） | 端子 0 の種類と接続（端子の数と、どれが端子 0 かを書き留める）。`UNVERIFIED(not run on Windows)`、`wasapi_endpoint_info.cpp:140` | 未確認 |
| 再生中に端子の用途を変える（ドライバの設定でライン出力 ↔ ヘッドホン） | CHANGED で新しい種類、または LOST のあと開き直し（どちらの通知が来たかを書き留める）。`UNVERIFIED(not run on Windows)`、`wasapi_notification_client.cpp:64` | 未確認 |
| 開いて止めている間に同じ変更 | 250 ms ほどで変化が出る（通知の端点 id のハッシュが `IMMDevice::GetId` と同じか。`wasapi_notification_client.cpp:64` の印）。「止めている」はプログラムが `snd_suspend` を呼んだ状態（README のプログラムは呼ばないので、足す）。CHANGED の行が答えになる | 未確認 |
| サウンドの設定で端点の名前を変える（止めている間、動いている間） | CHANGED が 1 つ、新しい名前（README のプログラムで分かる）。届く PROPERTYKEY は何か（開発者向けの行: `wasapi_notification_client.cpp` の `OnPropertyValueChanged` に表示かブレークポイントを置く） | 未確認 |
| 読み直しの起き方 | 動いているストリームではバッファを満たしたあとだけ。ストリームが無いときは通知の時点か 250 ms の残りのあと | 未確認 |
| プロパティの読み直しの時間（`Stats().infoRefreshMaxNs`）を周期と比べる。性質がばたつく間の途切れ（1 秒に 4 回まで）。開発者向けの行: `infoRefreshMaxNs` は内部の `PlatformOutputDevice::Stats()` にあり、`snd_stats` には無い（platform のテストのプログラムか、デバッガで読む） | 周期より十分短い | 未確認 |
| 開き直しの失敗 | LOST、前の種類のまま | 未確認 |
| 既定の機器の切り替え | 新しい種類を公開してから CHANGED | 未確認 |
| 読み直しの途中で性質の読み取りが失敗する（R-3） | 残った事実が許す一番ゆるい値（UNKNOWN、バスが USB / Bluetooth なら EXTERNAL_DAC / BLUETOOTH で接続は残る）。CHANGED。次の通知か開き直しまで。どのくらい起きるか | 未確認 |
| HDMI / DisplayPort の JackSubType の GUID（`UNVERIFIED(KSNODETYPE_HDMI_INTERFACE GUID)`、`UNVERIFIED(KSNODETYPE_DISPLAYPORT_INTERFACE GUID)`、`device_kind.cpp:196`・`:199`） | 実機の値と一致 | 未確認 |
| 列挙子の名前 BTHENUM / BTHHFENUM / BTHLEDEVICE / BTHLE / USB / HDAUDIO（`UNVERIFIED(Windows enumerator names)`、`device_kind.cpp:322`。独立テスト `indep_device_kind_test.cpp:597`・`:598` も同じ。GUID は独立テストの `:479` にも印がある） | 実機の値と一致 | 未確認 |
| 端点のストアに `PKEY_Device_EnumeratorName` があるか（`UNVERIFIED(endpoint store exposes PKEY_Device_EnumeratorName)`、`wasapi_endpoint_info.cpp:98`） | ある。無いときはトポロジの機器 id に頼る | 未確認 |
| `GetDeviceIdConnectedTo` が同じ機器のパスを返すか（`UNVERIFIED(GetDeviceIdConnectedTo …)`、`wasapi_endpoint_info.cpp:117`） | 返す | 未確認 |
| 描画スレッドでのプロパティの読み取りの時間（`UNVERIFIED(duration of the registry-backed property-store read …)`、`wasapi_output_device.cpp:447`） | 周期より十分短い | 未確認 |
| MSVC と clang-cl の `/W4 /WX` のビルドと全テスト。`tool_indep_output_profile_editor_test` と `tool_indep_output_profile_replay_test` も、独立テストの側の直し（ec48c60）で Windows でも中身のあるテストになった | 通る | 未確認（この 2 本は、取り込みの側が MinGW でコンパイルしたという報告があるだけ。この作業で足したほかのツールのテストと同じく、`cl` / clang-cl では確かめていない） |

### 5.2 macOS

| 機器・場面 | 期待する種類 | 結果 |
| --- | --- | --- |
| Intel の Mac の内蔵のヘッドホン端子（データソース 'hdpn' / 'ispk' の切り替え、再生中） | HEADPHONES / BUILTIN_SPEAKER、CHANGED | 未確認 |
| Apple シリコンの内蔵スピーカー / ヘッドホン（データソースがあるか。`UNVERIFIED(Apple-silicon built-in devices expose kAudioDevicePropertyDataSource)`、`macos_devices.hpp:47`） | BUILTIN_SPEAKER / HEADPHONES（無ければ UNKNOWN） | 未確認 |
| AirPods | BLUETOOTH（形は不明、バイノーラルにならない） | 未確認 |
| HDMI のディスプレイ | HDMI | 未確認 |
| USB DAC | EXTERNAL_DAC | 未確認 |
| AirPlay | NETWORK | 未確認 |
| Audio MIDI 設定のスピーカー構成の変更 | PreferredChannelLayout の通知 → CHANGED、新しい配置 | 未確認 |
| HAL が DataSource / PreferredChannelLayout の通知を出力のスコープで呼ぶか（`UNVERIFIED(HAL calls the listener …)`、`macos_device_watch.cpp:20`） | 呼ぶ | 未確認 |
| 読んでいる間の変化が `AddPropertyListener` のあとで届くか（`UNVERIFIED(not built, not run on a Mac)`、`coreaudio_output_device.cpp:293`。同じ事実に頼る作り直しの道は `:522` の印） | 届く（開く途中でヘッドホンを挿すと、開いたあとに CHANGED。選んだ機器を抜いて挿し直す途中で変えても同じ） | 未確認 |
| 既定に従っていて既定の出力を切り替える（成功、再生中）。新しい機器は DefaultOutput の AUHAL の `kAudioOutputUnitProperty_CurrentDevice` から読む（`UNVERIFIED(not run on a Mac)`、`coreaudio_output_device.cpp:492`。O20） | 新しい種類と名前を公開してから CHANGED。そのあとの新しい機器のデータソースや配置の変化でも CHANGED | 未確認 |
| FourCC・ラベル・ビットを SDK と照合（`UNVERIFIED(Core Audio transport FourCCs)`・`UNVERIFIED(Core Audio data source FourCCs 'ispk' / 'hdpn')`・`UNVERIFIED(AudioChannelLabel values)`・`UNVERIFIED(kAudioChannelLabel_Mono = 42)`（`device_kind.cpp:354`・`:375`・`:430`・`:466`）、`UNVERIFIED(kAudioChannelBit_* / kAudioChannelLabel_* names and positions)`（`macos_devices.cpp:59`）） | 一致し、ファイルがコンパイルできる | 未確認 |
| ビルドしていない経路（`UNVERIFIED(not built: no Apple SDK here)`: `coreaudio_output_device.cpp:139`・`:230`・`:461`・`:484`、`macos_devices.cpp:103`・`:230`） | コンパイルでき、読み合わせどおりに動く | 未確認 |
| 選んだ機器を抜く（LOST）→ どれかの機器のレートやバッファの大きさを変える → 同じ UID で挿し直す | 失っている間は何も出ない。戻ったら公開、CHANGED、再生 | 未確認 |
| 既定に従っていて、形式を設定できない機器へ既定が替わる（LOST）→ 同じチャンネル数の機器へ既定が替わる | 初期化し直し、公開、CHANGED、再生（無音のまま CHANGED を出さない） | 未確認 |
| 選んだ機器で、既定の変化とレートの変化が同じ通知で届く（R-5） | レートの変化で CHANGED | 未確認 |

### 5.3 iOS

| 機器・場面 | 期待する種類 | 結果 |
| --- | --- | --- |
| スピーカー、受話口 | BUILTIN_SPEAKER、BUILTIN_EARPIECE | 未確認 |
| 有線ヘッドホン（Lightning / USB-C / 端子） | HEADPHONES（接続は不明） | 未確認 |
| A2DP、Bluetooth LE | BLUETOOTH（形は不明） | 未確認 |
| HFP | BLUETOOTH_HEADSET | 未確認 |
| AirPlay、CarPlay | NETWORK、CAR_AUDIO | 未確認 |
| USB オーディオ、HDMI アダプタ | EXTERNAL_DAC、HDMI | 未確認 |
| 形式の変わらない経路の変化（理由 0 / 3 / 6 を含む） | CHANGED | 未確認 |
| 理由 7（合う経路が無い） | LOST、前の種類のまま | 未確認 |
| 媒体のサービスを失う → リセットの前に経路が変わる → リセット | 失っている間は何も出ない。リセットのあと公開、CHANGED | 未確認 |
| 経路の変化でチャンネルの切り替えに失敗（LOST）→ 同じチャンネル数の経路の変化 | 初期化し直し、公開、CHANGED、再生。そのあとの経路の変化もまた公開される | 未確認 |
| 出力が複数 | MULTIPLE_OUTPUTS（5 つ以上なら UNKNOWN） | 未確認 |
| 割り込み（電話など）が ShouldResume で終わる、媒体のサービスを失っている間に終わる、割り込みのあとにアプリが `Start()` を呼ぶ（`UNVERIFIED(not built: no Apple SDK here)`、`coreaudio_output_device.cpp:322`・`:436`。判断は `IosResumePlan`、`platform_os_glue_logic_test` の `IosResumeAfterInterruption`） | Sonus が管理するセッションでは、まずセッションを起こし直す（失敗したら何も出さず SUSPENDED のまま、`Start()` は false）。そのあと、失っていなければユニットを起こし、起きたら RESUMED（起きなければ何も出さず SUSPENDED のまま）。アプリが再生を求めていないときの割り込みの終わりは、起こさずに RESUMED。失っている間はユニットを起こさずに RESUMED、機器が戻ったときに起こす | 未確認 |
| `AVAudioSessionPort*` の名前と使える版（`UNVERIFIED(AVAudioSessionPort* names and availability)`・`UNVERIFIED(not built: no Apple SDK here): FillRoute`、`ios_audio_session.mm:48`・`:77`。`UNVERIFIED(AVAudioSessionPort set)`、`device_kind.cpp:397`） | SDK と一致 | 未確認 |
| `channelLabel` の型（`UNVERIFIED(AVAudioSessionChannelDescription.channelLabel is a Core Audio AudioChannelLabel)`、`ios_audio_session.mm:91`） | Core Audio の AudioChannelLabel | 未確認 |
| `.mm` が `-fobjc-arc -Wall -Wextra -Werror` でコンパイルできる、`@available` の経路 | 通る | 未確認 |

### 5.4 Linux

| 機器・場面 | 期待する種類 | 結果 |
| --- | --- | --- |
| どの機器でも: 配置 | UNKNOWN（マスク 0。ALSA のバックエンドはチャンネルマップを読まない。O16） | 未確認 |
| どの機器でも: 6 / 8 チャンネルの描画のチャンネルの順 | ALSA のバックエンドは描画の WAVE の順（L R C LFE BL BR、8 チャンネルは SL SR を足す）をそのまま書き、チャンネルマップを読みも設定もしない。標準の順（FL FR RL RR FC LFE [SL SR]）の PCM（surround51 / surround71、HDA のアナログ出力と HDA の HDMI（既定の対応）、PulseAudio / PipeWire の `default`）では後ろの音がセンターと LFE に出る。HDMI でもドライバによって順が違う（カーネルのソース v6.6 では、ASoC の HDMI は CEA の順 FL FR LFE FC RL RR で、センターと LFE が入れ替わる。古い NVIDIA の HDA の HDMI は FL FR FC LFE RL RR）。どの PCM がどの順を取るかは実物のカードでは確かめていない。WAVE の順や CEA の順を取る PCM（USB Audio Class、HDA 以外の HDMI など）を書き留める（O17） | 未確認 |
| HDA のアナログ出力（`hw:`） | UNKNOWN（ヘッドホン端子の状態は読まない、O15） | 未確認 |
| `hdmi:` と HDA の HDMI の `hw:` | HDMI（PCM の id が "HDMI n" か。`UNVERIFIED(driver PCM id)`、`device_kind.cpp:567`） | 未確認 |
| USB DAC の `hw:` | EXTERNAL_DAC、接続 USB | 未確認 |
| PulseAudio / PipeWire の既定 | UNKNOWN。シンクの切り替えでイベントは出ない | 未確認 |

### 5.5 サラウンド、Android、聞こえ方、そのほか

| 項目 | 期待 | 結果 |
| --- | --- | --- |
| 5.1 / 7.1 の実機（Windows / macOS / iOS）で既定の作成 | `SURROUND_FALLBACK`、後方へ配置しない | 未確認 |
| 同じ機器で `output_channels` 6 / 8 で作り直す | `SURROUND_ACTIVE`、後ろから鳴る | 未確認 |
| 5.1 の端点に 2 チャンネルのストリームを出したときの OS の変換 | — | 未確認 |
| Android の `AudioDeviceInfo.TYPE_*` の整数と、32〜35 の名前・`TYPE_BLE_HEARING_AID = 33`（`UNVERIFIED(Android AudioDeviceInfo.TYPE_* integers)`・`UNVERIFIED(Android TYPE_* 32..35 names …)`、`device_kind.cpp:43`・`:47`） | SDK と一致 | 未確認 |
| Android の `CHANNEL_OUT_*` のビット（`UNVERIFIED(Android CHANNEL_OUT_* bits)`、`device_kind.cpp:126`） | SDK と一致 | 未確認 |
| バイノーラルのモデルの聞こえ方（定位、頭の内側に定位しないか、PINNA と BASIC の違い） | 人が聞いて承認する（承認する人はオーナーが決める） | 未確認 |
| 出力段の 2 つのプリセット（COMPACT_SPEAKER、TELEVISION）の聞こえ方（`UNVERIFIED(sound quality of the presets)`、`core/src/output_stage.cpp:16`） | 同上 | 未確認 |
| 仮想スピーカーの音量（2.2 の表） | 同上 | 未確認 |
| Bluetooth の機器が報告する遅延と、実際に測った音の遅れ（`UNVERIFIED(Bluetooth latency)`、`core/src/output_profile.hpp:21`） | 方針の値が実際の遅れに近い | 未確認 |
| Web（Emscripten、Web Audio。`UNVERIFIED(not built with this interface …)`、`platform/src/web/web_audio_output_device.hpp:14`）: 1.3 のインターフェースでビルドしてブラウザで鳴らす。照会は種類・接続・配置・名前が不明、出どころ PLATFORM。遅延は描画の 1 量子（128 / 48000 なら約 2.67 ms）で、ブラウザ自身の出力の遅延を含まない（O26） | ビルドでき、そのとおりの照会になる | 未確認（ビルドしていない） |
| Tela の「出力プロファイル」のタブ（`tool/ui/src/output_profiles_view.cpp`） | ビルドでき、表・警告・機器のふりが動く | 未確認（ビルドしていない） |
| Praesidium の Windows / Apple の単位、Tela の単位 | passed | 未確認（4 節） |

`UNVERIFIED(` の印は、e3b27f3 で 41 か所ある（`git grep -n "UNVERIFIED(" e3b27f3 -- '*.cpp' '*.hpp' '*.mm' '*.h'`）。40 はこの作業のもの、1 つ（`web_audio_output_device.hpp:14`）は main の取り込みで足したもの。
上の表の行が全部を覆っている（`device_kind.cpp:3` はファイルの頭の説明で、ほかの行を指す）。

## 6. 残った穴と、オーナーに決めてほしいこと

### 6.1 残った穴（`FINAL.md` 6 節）

- Android のバックエンドは無い（写像とホストの報告だけ）。
- Web（Emscripten）では種類・接続・配置・名前が「不明」で、照会の遅延は描画の 1 量子だけ（ブラウザ自身の出力の遅延を含まない）。ゲームからの報告も受けないので照会の値は差し替えられず、補正は `snd_set_output_latency_offset` か、バンクの `outputProfile` の行の遅延の方針と補正値でする。手動の選択は使える。ビルドしていない（未確認）。O26。
- Linux の既定の機器（PulseAudio / PipeWire）は UNKNOWN で、シンクの切り替えでイベントは出ない。
- Linux のアナログ出力は UNKNOWN（O15。ヘッドホン端子の状態は読まない）。
- Bluetooth の形は、iOS の A2DP / LE、Android の A2DP、macOS の Bluetooth では分からない。USB / Thunderbolt の機器は macOS / iOS / Linux では何がつながっていても EXTERNAL_DAC。そのため、これらでは自動ではバイノーラルにならない（手動の選択かバンクの行なら効く）。
- サラウンドへの配置は 4 / 6 / 8 チャンネルの描画が要る（O14）。ゲームの途中でサラウンドの機器が現れたときも同じ。
- Linux（ALSA）ではスピーカーの配置を読まない（マスクはいつも 0、配置は不明）。`SURROUND_FALLBACK` / `SURROUND_ACTIVE` は立たず、README の手順は
  作り直さない。OS のバックエンドが動いている間はゲームが配置を報告することもできない（O3）。後方への配置は描画のチャンネル数だけで決まる
  （モックで確かめた）が、ALSA のバックエンドは描画の WAVE の順（L R C LFE BL BR、8 チャンネルは SL SR を足す）をそのまま書き、チャンネル
  マップを読みも設定もしない。ALSA の標準の順（FL FR RL RR FC LFE [SL SR]。surround51 / surround71、HDA のアナログ出力と HDA の HDMI（既定の
  対応）、PulseAudio / PipeWire の `default`）の PCM では、6 / 8 チャンネルで作っても後ろの音がセンターと LFE に出る。HDMI でもドライバによって順が違う（カーネルのソース v6.6 では、ASoC の HDMI は CEA の順 FL FR LFE FC RL RR で、センターと LFE が入れ替わる。古い NVIDIA の HDA の HDMI は FL FR FC LFE RL RR）。どの PCM がどの順を取るかは実物のカードでは確かめていない。6 / 8 チャンネルで作って意味があるのは WAVE の順を取る
  PCM（たとえば USB Audio Class の機器。確かめていない）だけ。チャンネルマップを読むかは O16、チャンネルの順は O17。
- 途中から始めた記録は、プロファイルの入力は戻すが、core のほかの状態と同じく、記録の前に鳴っていたものは戻さない（C-04）。
- Windows / macOS / iOS の実機での動きのすべて（WASAPI のプロパティの読み直しが描画スレッドで掛かる時間を含む）。
- MSVC / clang-cl のビルド。32 ビットのビルドと実行。Tela の画面。聞こえ方。Bluetooth の遅延の正しさ。サラウンドの端点で 2 チャンネルのストリームを OS がどう変換するか。
- Linux の機械での Praesidium による Windows / Apple の単位の解析。

確かめていないこと（テストが無いもの）:

- M19: 値を当てる側が、断られた `RevertCell` に `SND_OK` と答える変異（`livelink/src/value_applier.cpp:298`〜`:301`）は、どのテストも捕まえない。
  livelink-protocol.md §9.6 の「書き戻しを断った」答えは、プロトコルからは届かない（書き戻しの記録はライブの書き込みが成功したあとにしか無く、
  バンクの読み直しや取り外しはその前に記録を消す）。テストは足していない（統括の判断。`STATUS.md` 5 節）。
- macOS で機器を読む前に通知を登録する直し（apple-2）には、直しが無いと落ちるテストが無い（2.3）。
- 新しいツールの書くバグ報告の設定の文には段階 3 と 1.3 の行があり、979a121 のツールはそういう報告を断る（"bad config line"。11 の指示書の
  とおり。`tool/include/snd/tool/recording_report.hpp` の注釈）。

知っておくこと（誤りではなく、決めた作りから出ること。数は `STATUS.md` 5 節の反証の結果から）:

- 遅れる側の耳だけが小数の遅延を持つので、3 次の Lagrange 補間で 16 kHz が方位によって落ちる（最大 4.6 / 3.2 / 0.2 dB、44.1 / 48 / 96 kHz）。
  横をゆっくり動く音源では 16 kHz のレベルが 3 dB ほど揺れる（04 の反証の結果。D-236）。
- パンとバイノーラルを切り替える間、遠い側の耳で中域の持続音が一時的にへこむ（1 kHz・45 度で約 18 dB、500〜1500 Hz あたり。クリックは出ない。06 の反証の結果。D-237）。
- 遅れたチャンクの保留が解けるときの小さな段差は main のパンでも起きるが、バイノーラルでは 1.4 倍ほど大きい（06 の反証の結果。D-237）。
- 仮想スピーカーの経路では `snd_binaural_info` の `voice_limit`・`voices_binaural`・`voices_full` は 0（ボイス単位のバイノーラルは動かない。D-237）。

### 6.2 オーナーに決めてほしいこと（`FINAL.md` 6 節の O1〜O15、12 で足した O16、最後の反証で足した O17〜O20、独立テストの最終報告から足した O22、4 回目の反証から足した O26。どれも既定のまま。O21・O23〜O25 は作業の進め方の件で `STATUS.md` 5 節）

| # | 決めること | 既定（今のコード） |
| --- | --- | --- |
| O1 | 契約の版の番号 | 1.3（段階 7 の未採番の追加のための番号を使った）、決定は D-225〜D-244 |
| O2 | 1.3 のゲームの既定のモード | AUTO。1.2 までのゲームは OFF |
| O3 | Sonus の OS バックエンドが動いているときのホストの報告 | 断る（`SND_ERR_UNSUPPORTED`） |
| O4 | 機器の名前を出すか（人の名前が入ることがある） | ゲームにだけ出す。ログにもライブリンクにも出さない |
| O5 | 組み込みの表 | HDMI のステレオ / 不明 → TELEVISION。SPDIF、BLUETOOTH、BLUETOOTH_SPEAKER、BLUETOOTH_HEADSET、EXTERNAL_DAC → 中立（自動のバイノーラルは無い） |
| O6 | 広い描画を狭い機器へ出すときの畳み込み | 1.3 の配置は `output_downmix = 1` で畳む。短い配置は捨てる（D-95） |
| O7 | ライブリンク 1.2 の機器のふり | 入れた |
| O8 | スナップショットの重ね方 | `min(1, ゲーム + プロファイル)` |
| O9 | プロファイルが変わったときのコールバック | 足していない |
| O10 | バイノーラルの定数 | 04 の指示書の値（あとで聞いて調整）。バスのエフェクト版は無い。耳介の反射の係数の出どころは O18 |
| O11 | 1.2 のホスト用の設定の配置（384 バイト）を受け取るか | 受け取る（384 → 380 まで写す）。B-3 の範囲の検査は残っている |
| O12 | Lorica | 使わない（D-56 と凍結の依存表） |
| O13 | Praesidium のための既存のコードの分割 | 持ち主のパッケージが、動きを変えない分割と最小の直しを別のコミットで（8 節）。大きいものは無かった |
| O14 | 既定の 2 チャンネルの描画でのサラウンド | 自動ではしない。照会して作り直す手順（README） |
| O15 | Linux のヘッドホン端子の状態を読むか | 読まない |
| O16 | Linux で ALSA のチャンネルマップ（`snd_pcm_get_chmap`）を読むか（12 の反証で出た） | 読まない（この作業では作っていない） |
| O17 | Linux（ALSA）の出力のチャンネルの順（描画の WAVE の順をそのまま書く。標準の順の PCM では 6 / 8 チャンネルの後ろの音がセンターと LFE に出る） | 何もしない（チャンネルマップを読まず、設定せず、並べ替えない。979a121 から）。実物のカードで確かめてから決める |
| O18 | バイノーラルの耳介の反射の係数（`dsp/include/snd/dsp/binaural.hpp` の rho・A・B・D と時間の基準 44.1 kHz）が Brown & Duda（1998）の耳介のモデルの値と同じらしいこと（二次資料で 5 行のうち 2 行を照合、原著は未確認） | 値は変えない。出どころ（原著との照合）は **未確認**。オーナーが 2026-12-23 に、出どころを書いたうえでこの値を残すと決めた（Structor の審査の記録は無い） |
| O19 | iOS / macOS で CHANGED のあとにユニットを起こし直す 3 か所（`ReinitAndAnnounce`、iOS の媒体のリセットのあとの作り直し、macOS の作り直し）が `StartUnit` の失敗を捨てる（音が出ないまま LOST も出ない。979a121 から） | 変えない |
| O20 | macOS で既定の出力が変わったとき、新しい機器を DefaultOutput の AUHAL の `CurrentDevice` から読む（OS の順序に頼る。確かめていない） | コードは変えず、`UNVERIFIED(` の印（`coreaudio_output_device.cpp:492`）と 5.2 の行を足した |
| O22 | バイノーラルの頭の影の式の 3 つの数（`dsp/include/snd/dsp/binaural.hpp` の `kShadowAlphaBase` / `kShadowAlphaDepth` / `kShadowAlphaFreq` = 1.05 / 0.95 / 1.2）が Brown & Duda（1998）の構造モデルの式の数であること（二次資料が伝えるもの。原著は未確認） | 値は変えない。オーナーが 2026-12-24 に O18 と同じ扱い（出どころを書いて残す）と決めた（Structor の審査の記録は無い） |
| O26 | Web（Emscripten）で、ゲームから読める遅延が描画の 1 量子（周期のフレーム数 / レート。128 / 48000 なら約 2.67 ms）だけで、ブラウザ自身の出力の遅延を含まないこと。Web Audio のバックエンドが動いている間はホストの報告を受けないので、照会の値は差し替えられない | main の動きのまま（README・D-226・設計書 2.6 に書いた）。ほかの案: Web の出力でもホストからの報告を受ける |

ほかに 2.2 の表（版、Bluetooth、`TYPE_BLE_HEADSET`、Lorica、仮想スピーカーの音量、出力段の超過、A-1、`change_count`、履歴、CI の直し、
このディレクトリ、提出の形）と、Praesidium の扱い（Tela の単位と、1 回の上限の 256 単位。4 節）。

### 6.3 既存のゲームで変わること（`FINAL.md` 1.6）

1.3 より前のヘッダで作ったゲームは、設定がモード OFF・バイノーラル 0・畳み込み 0 になるので、音はビットまで変わらない
（`Acceptance.OldConfigIsUntouched`、`core_render_baseline_test`、`api_output_profile_test` の `ShorterConfigLayoutsSoundAsBefore`）。それでも変わること:

1. 機器が変わったあと、`snd_timing.audible_delay_seconds` と `output_latency_s` が新しい機器の遅延になる（文書どおりの意味）。
2. `snd_create` の確保が 2 回増え、確保するメモリが増える。出力段とランプの分（4352 バイト、2 チャンネル）のほかに、ボイスごとの配列
   （バイノーラルの項目と、リスナーごとの向きと距離）と固定の構造が大きくなった分がある。既定の設定・2 チャンネルで 103,048 バイト（`output_kind` MANUAL のとき。ボイスの数に比例する分を含む）（量と式は 7.2）。
3. 1.2 のホスト用の配置（LP64 で 384 バイト）の `snd_config` を受け取るようになる（前は `SND_ERR_VERSION_MISMATCH`）。
4. ゲームの出力機器が返す遅延が負・NaN・無限・60 秒以上のとき、その値を使わない。`snd_create` では 0 として扱い、そのあとの読み直し（CHANGED）では
   直前の値のままにする。どちらでも `snd_stats.output_latency_s` と `snd_timing.audible_delay_seconds` に生の値を出さない（前は `snd_create` で読んだ
   生の値。NaN・無限はそのまま出ていた）。
5. Sonus の OS のバックエンド（macOS・iOS）: `on_error(SND_ERR_NO_DEVICE)`（LOST）の回数と、初期化し直しに失敗したあとに音が戻るかが、
   ヘッダの版にかかわらずどのゲームでも変わる（2.3 の「979a121 から変えた動き（03）」の (a)〜(d)。実機では確かめていない）。

## 7. 測定値

条件: gcc 13.3 の Release（`-O3`、`NDEBUG`、サニタイザなし）、Intel Xeon 2.1 GHz の 4 コアのコンテナ（root、オーディオのスレッドは実時間の
優先度）、SIMD は SSE2（`dsp_test` の記録 `SIMD path in dsp tests: sse2`）、48 kHz・256 フレームのブロック（5.33 ms）。コード 99e1bf1。
コマンド: `ctest --test-dir build-rel -R 'core_binaural_load_test|core_load_test|core_output_stage_load_test|core_output_stage_test|dsp_test$' -V`
（ほかに何も動かしていないとき、各テストを 1 回）。数字は各テストの `note` の行の写し。時間は 1 回の測定で、回し直すと平均で 2〜3 割ぶれる（12 の反証の側が出力段だけ・2 チャンネルを 50 回回すと平均 24.8〜31.6 µs。下の 19.92 µs はその範囲の外）。CPU の % はブロックの時間に対する割合。ほかの CPU、MSVC の Release、
実機のオーディオのスレッドでは未確認。

### 7.1 バイノーラル（`core_binaural_load_test`、128 ボイス）

| 場面 | CPU（1 ブロック） | 実時間の平均 / p99 / 最大 |
| --- | --- | --- |
| パンだけ | 457.4 µs（8.58 %） | 230.8 / 347.5 / 405.2 µs |
| バイノーラル 16 個（既定の容量、定常） | 729.7 µs（13.68 %） | 418.7 / 514.3 / 766.0 µs |
| バイノーラル 32 個 | 891.8 µs（16.72 %） | 459.1 / 647.0 / 656.3 µs |
| バイノーラル 64 個 | 1418.4 µs（26.60 %） | 774.5 / 1331.5 / 1540.7 µs |
| バイノーラル 128 個 | 2640.8 µs（49.51 %） | 1246.4 / 2309.1 / 2414.7 µs |
| 入れ替わり続ける場面（近い 16 個が毎ブロック入れ替わり、64 ブロックごとにモードを切り替える） | 669.3 µs（12.55 %） | 411.4 / 792.8 / **15185.3** µs（最大は 1 ブロックだけ。同じテストを単独で 2 回回し直すと最大 799.2 µs と 809.0 µs、CPU 573.6 µs と 576.2 µs。実時間の最大はスケジューリングを含む） |
| 8 チャンネルの描画の仮想スピーカー（7 カーネル、PINNA、LOD 3） | 516.2 µs（9.68 %） | 351.7 / 452.8 / 525.0 µs |
| 同じ、LOD 0 | 618.2 µs（11.59 %） | 389.8 / 449.7 / 505.2 µs |

- バイノーラル 1 ボイスあたり: 17.02 µs（16 個）/ 17.06 µs（128 個）。合計（CPU µs）: パン 457.4、16 個 729.7、32 個 891.8、64 個 1418.4、128 個 2640.8。
- カーネルの呼び出しの最大 `kernelPeak` 24、上限 `kernelCap` 24（容量 16 + max(1, 16/2)）。入れ替わりの場面で見た `voicesBinaural` の最大 24。
- 状態のバイト数（`BinauralStateBytes`、1 ボイス）: 44.1 kHz と 48 kHz で 640（リング 64 フレーム）、96 kHz で 1152、192 kHz で 2176。
- カーネルの計算の時間（`dsp_test` の `Binaural.Cost`、1 ボイス・1 ブロック、48 kHz・256 フレーム、SSE2、Release）: BASIC のモノラル入力 7.48 µs（最悪 26.89 µs、ブロックの 0.140 %）、BASIC のステレオ入力 7.73 µs（最悪 27.27、0.145 %）、PINNA のモノラル入力 17.37 µs（最悪 41.35、0.326 %）、PINNA のステレオ入力 18.79 µs（最悪 54.65、0.352 %）。
- 予算の判定（`FINAL.md` 4 節: 各場面で平均が 30 % 未満）: 定常 13.68 %、入れ替わり 12.55 %、仮想スピーカー 9.68 % で満たす（この機械で）。

### 7.2 出力段（`core_output_stage_test`、`core_output_stage_load_test`）

- 出力段だけ、256 フレーム: 2 チャンネルで平均 19.92 µs・p99 36.83 µs・最大 137.47 µs、8 チャンネルで平均 45.32 µs・p99 69.60 µs・最大 93.35 µs。
- 128 ボイスの描画: 出力段なし CPU 783.1 µs（14.7 %、実時間の平均 782.3 / p99 1081.2 / 最大 1241.5 µs）、COMPACT_SPEAKER を量 1 で
  CPU 679.8 µs（12.7 %、684.9 / 885.1 / 1169.3 µs）。差（−103.3 µs）は測定のばらつきより小さく、出力段の費用はこの方法では見分けられない。
- `snd_create` で増える確保のうち、出力段とランプの分（どのモードでも同じ）: 2 チャンネル・`max_snapshots` 64 で確保 2 回・4352 バイト（スナップショットのランプ 1536 バイト `Tables`
  + 出力段 2816 バイト `DspPool`）、8 チャンネルで 10496 バイト（出力段 8960）、`max_snapshots` 1 で 2840 バイト。作成の確保の回数の合計は 463 回（2 チャンネル）/ 456 回（8 チャンネル）。
- 1.3 より前のヘッダで作ったゲームから見た増え方の全体（979a121 との比べ）: 確保の回数は 2 回増え（623 → 625 回）、バイト数は既定の設定・2 チャンネル・`output_kind` MANUAL で 103,048 バイト増える（95,506,428 → 95,609,476 バイト）。内訳: ボイスごとの配列 `VoiceSpatialMix`（リスナーごとの向きと距離、1 ボイス 116 → 180 バイト）× `max_virtual_voices` で +65,536、`ItemInput`（バイノーラルの項目、1872 → 1984 バイト）×（`max_real_voices` + `fade_reserve_voices`）× 2 組で +30,464、固定の構造（core の `System::Impl` 8512 → 9920、`snd_system` 9024 → 10112）で +2,496、新しい確保（スナップショットのランプ 1536 + 出力段 2816）で +4,352、MANUAL の機器の物（`ManualOutputDevice`、288 → 488）で +200。式: 64 × `max_virtual_voices` + 224 ×（`max_real_voices` + `fade_reserve_voices`）+ 2,496 + 出力段とランプ（2 チャンネル・`max_snapshots` 64 で 4,352）+ 内蔵の機器の物の増え方（MANUAL で 200）。ほかの大きさでも式どおり: 仮想 4096・実 512 で +385,672、仮想 256・実 32 で +32,392。測り方: 979a121 の公開ヘッダだけでコンパイルした小さなゲーム（`snd_config_init`、`output_kind` = MANUAL、`output_channels` = 2、ほかは既定）が、自分の `snd_allocator` で `snd_create` の確保を数える。同じものを 979a121 と fd38495 の `sonus`（gcc 13 の Release、LP64）にリンクして比べた（2026-12-23。作業用のディレクトリだけで、木には入れていない）。`max_binaural_voices` は短い配置なので 0（バイノーラルの状態は取らない）でも、ボイスごとの配列の項目は確保する。音は変わらない。
- 超過（D-230、2.2 の表）: 量 1 の COMPACT_SPEAKER で、立ち上がりの区間の出力 / 入力 − 1 の最悪が +0.02826、TELEVISION で +0.01828（この試験の入力で）。
- 聞こえ方の目安（数値だけ）: 50 Hz で COMPACT_SPEAKER −22.14 dB、TELEVISION −6.86 dB。1 kHz・−40 dBFS で COMPACT_SPEAKER −0.04 dB。バーストの差 24.00 dB が
  COMPACT_SPEAKER で 13.61 dB、TELEVISION で 18.56 dB。

### 7.3 参考: 既存の描画の負荷（`core_load_test`）

128 ボイス、RT ワーカー 0 本で CPU 669.4 µs（12.6 %、実時間の平均 675.4 / p99 1030.6 / 最大 1081.5 µs）、2 本で CPU 802.7 µs（15.1 %、368.8 / 569.2 / 624.5 µs）。
979a121 との比べはしていない。この数字はビルドごとのメモリの置き場所だけで数 % 動く（最後の差分全体への反証の測定で、新しい機能を全部切ったときの
描画の時間の差がおよそ 0〜9 %。新しいコードのせいとは辿れなかった）。

### 7.4 構造体と設定の大きさ（`contract_test` の静的な検査、LP64）

`snd_output_device_info` 184、`snd_output_device_report` 168、`snd_output_profile_state` 96、`snd_binaural_info` 40 バイト。変えていないもの:
`snd_device_event` 16、`snd_device_desc` 16、`snd_callbacks` = ポインタ 7 個、`snd_output_device` = ポインタ 10 個。`snd_config` は 1.3 の最後の項目
`output_downmix` の終わりが `sizeof(snd_config)` と同じ（`contract/test/contract13_test.cpp:162`〜`:260`）。
`sizeof(snd_config)` は 424（`contract_indep13_test` の `indep_contract13_test.cpp:235` が固定）。受け取る前の配置は、1.3 の直前の配置が `sizeof` 408（最後の項目の終わり 404）、1.2 のホスト用の配置が 384（終わり 380）。どれもこの環境で `api/compose/config_check.hpp` の `kConfigSizePre13`・`kConfigSize12Host` を表示して確かめた（408、384）。

### 7.5 受け入れのテストで測った値（`integration_device_profile_acceptance_test`、gcc Debug、2cf6b7c）

範囲は、同じバイナリを 20 回回したときの最小〜最大（いま push してあるテストが表示する値）。1 つの値だけのものは 20 回とも同じだった。
取り外しのブロックの差とサラウンドのエネルギーは、イベントがブロックのどこで始まるかで回ごとに少し変わる。

| 値 | 測った値 | 期待（導き方） |
| --- | --- | --- |
| 0 → −12 dB の切り替え | 38 ブロック（202.67 ms）、傾き −0.3200 dB/ブロック、内側のブロックの直線からのずれ最大 0.0069〜0.0072 dB、落ち着いたあと −12.0000 dB | 200 ms ± 1 ブロック、−12 / 37.5 = −0.32 dB/ブロック（dB で直線。利得で直線なら 1.36 dB ずれる、下の変異 1） |
| −12 → 0 dB の切り替え | 47 ブロック（250.67 ms）、傾き 0.2560 dB/ブロック、ずれ最大 0.0055〜0.0057 dB、落ち着いたあと 0.0000 dB | 既定の 250 ms ± 1 ブロック、12 / 46.875 = 0.256 dB/ブロック |
| サンプルの段差の最大（2 回の切り替えを通して） | 0.020370（音そのものの最大 0.020360 の 1.0005 倍）、無音のブロック 0 | 音そのものの最大 × 1.5 以下 |
| バイノーラルの時間差（右 90° の音） | 左耳が 32 フレーム（0.667 ms）遅れる | 0.3 ms より大きい |
| 拍の `audible_delay_seconds` の変化 | 0.209999999 秒（状態の遅延 0.010000000 → 0.219999999） | 状態の `timing_latency_seconds` の変化と 1e-9 以内で同じ（0.18 + 40 ms を float で運んだ値 − 前の 0.010） |
| プロファイルのバンクを外したとき | −11.9997 dB → 0.0003 dB。ブロックどうしの差の最大 7.69〜8.03 dB、サンプルの段差の最大 0.020370（音そのものと同じ）、無音のブロック 0 | 状態だけを検査（指示書どおり）。段差と無音は記録だけ |
| サラウンド（6 チャンネル、真後ろの音、40 ブロックのエネルギー） | FL 0.0000、FR 0.0000、BL 93.05〜93.19、BR 93.05〜93.19 | 後ろの 2 本が前の 2 本より大きい |
| 記録と再生（`Acceptance.Replay`） | 記録 352 バイト、Arena 3、コマンド 6、先頭のブロック 2、比べたブロック 240〜242、違うブロック 0、`conditions` 0x4（途中から） | 違うブロック 0、`ReproducesRecordedRun()` が真 |

段差の検査について: バスの音量は 1 ブロックの中で直線に動くので、利得が 1 ブロックで −12 dB 跳んでもサンプルの段差は音そのものの最大を超えない
（下の変異 3）。速すぎる切り替えを捕まえるのは、時間と傾きの検査のほう。バスのフェーダーのブロックの中の傾きそのものは、このテストでは
守っていない（外しても 10 件とも通る。12 の反証の test-2）。守っているのは `core_output_profile_test` と `indep_g3_mix_test`。

テストが落ちうることの確かめ（コードやテストを一時的に壊して gcc Debug で回し、すぐ戻した。どれも push していない）。行番号は今のファイルのもの
（変異 1〜3 は 99e1bf1 で回し、そのときの行は :476〜:482、:786・:787・:805。変異 4〜6 は A.2 の直しの前に回し、そのときの行は 5 つ小さい）:

| 変異 | 結果 |
| --- | --- |
| 1. スナップショットの重みを dB でなく利得に掛ける（`core/src/sys_dsp.cpp` の `offset` を `20 log10(1 − w + w·10^(v/20))` に） | `DeviceChangeNotifiesAndSwitchesBankProfile` が落ちる: `:494`・`:495` 傾き −0.3015 / 0.2385、`:497`・`:498` 直線からのずれ 1.3634 / 1.3682 dB |
| 2. `OldConfigIsUntouched` の設定の大きさを 1.3 の `sizeof(snd_config)` にする | `:804` モードが AUTO、`:805` 容量 16、`:823` 音が違う |
| 3. プロファイルのスナップショットの重みを、ランプが始まったら 1 にする（`sys_dsp.cpp` の `pw`） | `:492`・`:493` 切り替えが 5.33 ms、`:494`・`:495` 傾き 0。サンプルの段差の検査は通る（上の説明） |
| 4. 再生が記録した出力の設定を無視する（`livelink/src/replayer.cpp` の `ApplyRecordedOutputConfig` が何もしない） | `Replay` が落ちる: `:1094` 遷移時間 250（記録は 120）、`:1144` 47 ブロックが違う（最初は記録のブロック 693、最大 0.178）、`:1147` `ReproducesRecordedRun()` が偽（`conditions` 0x804 = `kReplayOutputConfig`） |
| 5. 再生が記録した機器の報告（`ApplySnapshot` の variant 2）を適用しない（`replayer.cpp` でその記録のコマンドを捨てる） | `:1144` 82 ブロックが違う（最初は 635、最大 0.265）、`:1150` 再生の最後の機器の種類が 0（3 のはず） |
| 6. 記録の `Output` が作成時の遷移時間でなく既定の 250 ms を運ぶ（`core/src/output_profile.cpp` の `LiveOutputInputs`） | `:1094` 遷移時間 250、`:1144` 47 ブロックが違う（最初は 696、最大 0.178） |

## 8. Praesidium のために既存のコードに入れた変更

既存のファイルを初めて登録したときに解析が通らなかったもの、解析のために動かしたもの。どれも動きは変えていない（そのパッケージの報告と、全テスト・基準の音声で確かめてある）。
登録だけのコミット（単位を足しただけ）は数えていない（01: 下調べと 191e89d、02: 68fa0c2、04: bbadffc、05: f2d3acb、06: ee7c17f、07: d2ef47f、09: 8f2cc64、10: 1c79e6b、62c9173、11: a29e669）。

| パッケージ | ファイル | したこと | コミット |
| --- | --- | --- | --- |
| 06 | `core/src/sys_render.cpp`（`RenderRun`） | `in.channels` を局所の定数に取り、3 つのループで同じ数を使う（解析器が未初期化の `voiceOut` を報告していた） | c731ee4 |
| 06 | `core/src/bus_graph.cpp`（`MixBuses`） | `chans` を `{}` で初期化する（同じく未初期化の報告） | c731ee4 |
| 03 | `platform/src/apple/macos_device_watch.cpp`、`platform/src/windows/wasapi_notification_client.cpp` | OS のヘッダを直接読む（Linux の Praesidium で、中身が空のまま「通過」しないように。解析できない単位として正しく数えられる） | 540e993 |
| 03 | `platform/src/windows/wasapi_endpoint_info.cpp` | 同じ | c64daae |
| 11 | `tool/src/output_profile_editor.cpp` | `OutputStateText` の null の確かめ（解析の指摘）。単位の include の場所 | 5b5edbf |
| 11 | `tool/test/runtime_compare_test.cpp` | 浮動小数のループ変数を `while` に直す（動きは同じ） | 49567ba |
| 11 | `tool/test/output_profile_editor_test.cpp` | 1 本のコンパイルの時間の上限（120 秒）を超えたので 3 本に分けた（`output_profile_router_test.cpp`、`output_profile_values_test.cpp`、共通の `output_profile_rig.hpp`）。消えたテストは無い | 57b622e |
| 11 | `praesidium.json` | `tool/preview/src/preview_engine.cpp` の単位を Tela の単位より前に動かした（変えたツールのヘッダが Tela の単位で解析されないように。解析されるヘッダの組は変わらない） | 213b8b8 |
