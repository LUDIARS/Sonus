# 子セッションを起動するときの指示文の例

止める前に統括が実際に使った指示文（英語）と、反証の引数。次の統括が、そのまま、または書き足して使う。

| ファイル | 中身 | 使う前に直すこと |
| --- | --- | --- |
| `implementer-WP-10.md` | 10（ライブリンク 1.2）の実装の指示文 | `<orchestrator session id>` を自分のセッションの id にする。「State of the branch」を今の状態にする。`wip/WP-10-livelink-1.2.patch` から続けること、`reports/WP-10.md` と `HANDOFF.md` 3 節の 10 を読むことを足す |
| `tester-WP-09.md` | 09（バンク形式 2.2）の独立テストの指示文 | 同じく id。`wip/WP-09-independent-tests.patch` から続けること、足りないもの（Praesidium の単位、clang、サニタイザ、繰り返し、壊したコードでの確認、core のテストと結合テスト）を足す |
| `refute-args-WP-09.json` | 09 の反証の引数（`tools/wp-refute.workflow.js` に渡す） | `worktree` と `scratch` を自分の作業用の場所にし、`head` を対象のコミットにする。`worktree` は `git worktree add --detach <場所> <コミット>` で作り、反証が読む構成（`builds` に書いてあるもの）を先にビルドしておく |

ほかのパッケージの指示文は、この 2 つと同じ形で書く。必ず入れることは `STATUS.md` 4 節。直しを頼むときは、指摘の原文（`reports/`）をそのまま渡し、直したあとに「その直しが無いと落ちるテスト」を足させる。

起動の設定: リポジトリは `LUDIARS/Sonus`、チェックアウトと push 先はどちらも作業ブランチ。どのモデルで動かすかは起動する人が決める。
