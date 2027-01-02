'use strict';
// 置き場所によって変わるところだけを集めた部分: 保存先と、ファイルの渡し方。
// ここは Claude の Artifact 用。ほかの所に置くときは、同じ名前と形でこのファイルだけを差し替える。
//   HOST.ready            保存先が決まったら済む Promise
//   HOST.where            保存先の説明 (画面に出す)
//   HOST.list()           [{ id, label, text, at }]
//   HOST.put(id, 音)      保存。id が無ければ新しく作り、id を返す
//   HOST.remove(id)
//   HOST.give(名前, [[ファイル名, 中身]])   ファイルを渡す。'saved' か 'declined' を返し、渡せなければ投げる
{
const KEY = 'se-sounds', newId = () => 's' + Date.now().toString(36) + Math.random().toString(36).slice(2, 8);
const box = { read() { try { return JSON.parse(localStorage.getItem(KEY) || '{}'); } catch { return {}; } }, write(v) { localStorage.setItem(KEY, JSON.stringify(v)); } };
let mine = null, downloads = null;               // mine: この人だけが読める保存場所
const within = (p, ms) => Promise.race([p, new Promise((_, no) => setTimeout(() => no(new Error('時間切れ')), ms))]);

const CRC = Uint32Array.from({ length: 256 }, (_, i) => { for (let k = 0; k < 8; ++k) i = i & 1 ? 0xedb88320 ^ (i >>> 1) : i >>> 1; return i >>> 0; });
function zip(files) {                            // 圧縮なしの zip
  const text = new TextEncoder(), parts = [], list = []; let at = 0;
  for (const [name, body] of files) {
    const n = text.encode(name), b = typeof body === 'string' ? text.encode(body) : body; let c = ~0; for (const x of b) c = CRC[(c ^ x) & 255] ^ (c >>> 8); c = ~c >>> 0;
    const head = (sign, more) => { const v = new DataView(new ArrayBuffer(more ? 46 : 30)), o = more ? 2 : 0; v.setUint32(0, sign, true); if (more) v.setUint16(4, 20, true); v.setUint16(4 + o, 20, true); v.setUint16(6 + o, 0x800, true); v.setUint16(12 + o, 0x21, true); v.setUint32(14 + o, c, true); v.setUint32(18 + o, b.length, true); v.setUint32(22 + o, b.length, true); v.setUint16(26 + o, n.length, true); if (more) v.setUint32(42, at, true); return new Uint8Array(v.buffer); };
    list.push(head(0x02014b50, true), n); parts.push(head(0x04034b50), n, b); at += 30 + n.length + b.length;
  }
  const size = list.reduce((s, x) => s + x.length, 0), end = new DataView(new ArrayBuffer(22)); end.setUint32(0, 0x06054b50, true); end.setUint16(8, files.length, true); end.setUint16(10, files.length, true); end.setUint32(12, size, true); end.setUint32(16, at, true);
  return new Blob([...parts, ...list, end.buffer], { type: 'application/zip' });
}

window.HOST = {
  where: 'このブラウザだけに保存します',
  async list() {
    const here = Object.entries(box.read()).map(([id, v]) => ({ id, ...v }));
    if (!mine) return here;
    const snap = await within(mine.get(), 10000), there = snap.docs.map(d => ({ id: d.id, ...d.data() }));
    return [...there, ...here.filter(h => !there.some(t => t.id === h.id))];
  },
  async put(id, { label, text }) {
    id ||= newId(); const v = { label, text, at: Date.now() };
    if (mine) { await within(mine.doc(id).set(v), 15000); const all = box.read(); if (all[id]) { delete all[id]; box.write(all); } } else box.write({ ...box.read(), [id]: v });
    return id;
  },
  async remove(id) { if (mine) await within(mine.doc(id).delete(), 15000); const all = box.read(); if (all[id]) { delete all[id]; box.write(all); } },
  async give(name, files) {
    if (!downloads) throw new Error('この開き方ではファイルを保存できません。「式をコピー」を使ってください');
    try { await downloads.save({ filename: name + '.zip', data: zip(files) }); return 'saved'; }
    catch (e) { if (e.code === 'declined') return 'declined'; throw new Error(e.code === 'host_unavailable' ? 'このアプリではファイルを保存できません。ブラウザで開いてください' : 'ファイルを保存できませんでした'); }
  },
  zip,
  ready: (async () => {
    if (!window.claude?.use) return;
    const [db, user, d] = await Promise.all(['db', 'user', 'downloads'].map(n => within(window.claude.use(n), 12000).catch(() => null)));
    downloads = d;
    const id = db && user ? await within(user.id(), 8000).catch(() => null) : null;
    if (id) { mine = db.collection('data/users/' + id); HOST.where = 'あなただけが読める場所に保存します。ほかの端末でも開けます'; }
  })(),
};
}
