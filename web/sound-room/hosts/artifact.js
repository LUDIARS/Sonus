'use strict';
// 置き場所によって変わるところだけを集めた部分: 保存先と、ファイルの渡し方。
// ここは、だれでも開ける公開ページ用。作った音は開いた人のブラウザにだけ残り、ほかの人にも持ち主にも届かない。
//   HOST.ready            保存先が決まったら済む Promise
//   HOST.where            保存先の説明 (画面に出す)
//   HOST.list()           [{ id, label, text, at }]
//   HOST.put(id, 音)      保存。id が無ければ新しく作り、id を返す
//   HOST.remove(id)
//   HOST.give(名前, [[ファイル名, 中身]])   ファイルを渡す。'saved' か 'declined' を返し、渡せなければ投げる
{
const KEY = 'se-sounds', newId = () => 's' + Date.now().toString(36) + Math.random().toString(36).slice(2, 8);
let held = {}, lasting = true;                    // ブラウザが保存を許さないときは、開いている間だけ held に持つ
try { localStorage.setItem('se-test', '1'); localStorage.removeItem('se-test'); } catch { lasting = false; }
const box = { read() { if (!lasting) return held; try { return JSON.parse(localStorage.getItem(KEY) || '{}'); } catch { return {}; } }, write(v) { if (lasting) localStorage.setItem(KEY, JSON.stringify(v)); else held = v; } };
let downloads = null;
const buttons = show => { for (const id of ['se-give', 'se-giveall']) document.getElementById(id).hidden = !show; };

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
  where: lasting ? '作った音は、このブラウザだけに保存します。ほかの人には見えません' : 'このブラウザでは保存できないため、作った音は閉じると消えます',
  async list() { return Object.entries(box.read()).map(([id, v]) => ({ id, ...v })); },
  async put(id, { label, text }) { id ||= newId(); box.write({ ...box.read(), [id]: { label, text, at: Date.now() } }); return id; },
  async remove(id) { const { [id]: gone, ...rest } = box.read(); box.write(rest); },
  async give(name, files) {
    if (!downloads) throw new Error('この開き方ではファイルを保存できません。「式をコピー」を使ってください');
    try { await downloads.save({ filename: name + '.zip', data: zip(files) }); return 'saved'; }
    catch (e) { if (e.code === 'declined') return 'declined'; throw new Error(e.code === 'host_unavailable' ? 'このアプリではファイルを保存できません。ブラウザで開いてください' : 'ファイルを保存できませんでした'); }
  },
  zip,
  ready: Promise.resolve(),
};
buttons(false);                                   // ファイルを渡せると分かってから出す。外の人の画面では出ない
window.claude?.use?.('downloads').then(d => { downloads = d; buttons(!!d); }).catch(() => {});
}
