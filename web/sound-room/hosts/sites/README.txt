音の調整室 Sites 用一式

指示文_Sites版_音の調整室.md  ChatGPT に渡す文。最初にこれを読む
site/                          そのまま置く静的ファイル。host.js だけが Sites 用で、ほかは Artifact 版と同じ
site/server.example.js         保存の入口 /api/sounds の見本。サイトからは読み込ませず、サーバー側に移す
site/test/                     自己検査。site の中で node test/selftest.js。配備しない

保存する式の持ち主は Sites の oai-authenticated-user-id で見分ける。メールは保存のキーに使わない。

中に Mj の効果音の式と WAV、BGM の譜面が入っている。公開範囲を広げるときは、先に持ち主に確かめる。

もとは LUDIARS/Sonus の web/sound-room。node tools/bundle.js sites <出力先> で作り直せる。
