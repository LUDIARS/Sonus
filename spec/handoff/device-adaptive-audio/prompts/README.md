# 子セッションを起動するときの指示文の例

止める前に統括が実際に使った指示文（英語）と、反証の引数。次の統括が、そのまま、または書き足して使う。

| ファイル | 中身 | 使う前に直すこと |
| --- | --- | --- |
| `implementer-WP-10.md` | 10（ライブリンク 1.2）の実装の指示文 | `<orchestrator session id>` を自分のセッションの id にする。「State of the branch」を今の状態にする。`wip/WP-10-livelink-1.2.patch` から続けること、`reports/WP-10.md` と `HANDOFF.md` 3 節の 10 を読むことを足す |
| `tester-WP-09.md` | 09（バンク形式 2.2）の独立テストの指示文 | 同じく id。`wip/WP-09-independent-tests.patch` から続けること、足りないもの（Praesidium の単位、clang、サニタイザ、繰り返し、壊したコードでの確認、core のテストと結合テスト）を足す |
| `refute-args-WP-09.json` | 09 の反証の引数（`tools/wp-refute.workflow.js` に渡す） | 文の中の `<scratch>`・`<worktree>`・`<head>` を全部、自分の作業用の場所と対象のコミットに置き換える（`worktree`・`scratch`・`head` の項目だけでなく、`builds` と観点「format」の文の中にもある）。`worktree` は `git worktree add --detach <場所> <コミット>` で作る。ビルドは反証を始める前に済ませる（`builds` は「ビルドは済んでいる」と書いてある。構成を変えたら `builds` の文も合わせる）。実装側の報告は `<worktree>/spec/handoff/device-adaptive-audio/reports/WP-09.md` を読ませる。2026-12-03 に、前のアカウントの作業場所にしか無かった 2 つのファイル（ビルドのログと実装側の報告の写し）への参照と、観点「format」の中の古いコミット（ea0b26c）を直した |

ほかのパッケージの指示文は、この 2 つと同じ形で書く。`STATUS.md` 1 節の「2026-12-03 からの決まり」のうち子セッションに関わるもの（別のセッションを起動しない、外部のデータやコードを持ち込まない、テストの直しの例外、使い終えた patch を消す、凍結ヘッダ）も入れる。必ず入れることは `STATUS.md` 4 節。直しを頼むときは、指摘の原文（`reports/`）をそのまま渡し、直したあとに「その直しが無いと落ちるテスト」を足させる。

起動の設定: リポジトリは `LUDIARS/Sonus`、チェックアウトと push 先はどちらも作業ブランチ。どのモデルで動かすかは起動する人が決める。

## 2026-12-03 から使っている指示文（アカウント B）

起動するときの指示文は「パッケージごとの文」+「`b-common.md`（全員に共通の決まり）」をつなげたもの。`<orchestrator session id>` は統括のセッションの id に置き換える。

| ファイル | 中身 |
| --- | --- |
| `b-common.md` | 全員に共通の決まり（git、テスト、持ち込み禁止、`wip/` の patch、凍結ヘッダ、道具、報告の形）。`STATUS.md` 1 節の「2026-12-03 からの決まり」のうち子セッションに関わるものを英語で書いたもの |
| `b-implementer-WP-07-fixes.md` | 07 の実装側の直し（`HANDOFF.md` 3 節の 07 の 1〜4 と F-2） |
| `b-implementer-WP-08-fixes.md` | 08 の実装側の直し（同 08 の 1〜5 と A-1） |
| `b-tester-WP-09.md` | 09 の独立テスト（`tester-WP-09.md` に、patch から続けることと足りないものを書き足した） |
| `b-implementer-WP-10.md` | 10 の実装の続き（`implementer-WP-10.md` に、patch から続けることと `HANDOFF.md` 3 節の注意を書き足した） |

子セッションの報告は、子セッションが `reports/WP-nn.md` の末尾に節を足して push する（統括へのメッセージには要点と結果の行だけを書く）。
