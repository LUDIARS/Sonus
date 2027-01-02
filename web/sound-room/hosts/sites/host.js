'use strict';
// 置き場所によって変わるところだけを集めた部分: 保存先と、ファイルの渡し方。これは Sites 用。
// サーバーの約束 (持ち主はサーバーが見分ける。画面からは送らない):
//   GET    /api/sounds        → { "sounds": [{ "id", "label", "text", "at" }] }
//   PUT    /api/sounds/:id    ← { "label", "text" }   → { "id", "at" }
//   DELETE /api/sounds/:id    → 204
// サインインしていなければ 401。そのとき、またはサーバーに /api/sounds が無い (404) ときは、このブラウザに保存する。
{
const KEY = 'se-sounds', newId = () => 's' + Date.now().toString(36) + Math.random().toString(36).slice(2, 8);
const box = { read() { try { return JSON.parse(localStorage.getItem(KEY) || '{}'); } catch { return {}; } }, write(v) { localStorage.setItem(KEY, JSON.stringify(v)); }, drop(id) { const all = box.read(); if (all[id]) { delete all[id]; box.write(all); } } };
let server = false;
async function call(method, id = '', body) {
  const r = await fetch('/api/sounds' + (id && '/' + encodeURIComponent(id)), { method, headers: body ? { 'content-type': 'application/json' } : {}, body: body && JSON.stringify(body), signal: AbortSignal.timeout?.(15000) });
  if (!r.ok) throw Object.assign(new Error('保存先が応答しません'), { status: r.status });
  return r.status === 204 ? null : r.json();
}
window.HOST = {
  where: 'このブラウザだけに保存します',
  async list() { const here = Object.entries(box.read()).map(([id, v]) => ({ id, ...v })); if (!server) return here; const there = (await call('GET')).sounds; return [...there, ...here.filter(h => !there.some(t => t.id === h.id))]; },
  async put(id, { label, text }) { id ||= newId(); if (server) { await call('PUT', id, { label, text }); box.drop(id); } else box.write({ ...box.read(), [id]: { label, text, at: Date.now() } }); return id; },
  async remove(id) { if (server) await call('DELETE', id); box.drop(id); },
  async give(name, files) {                      // 1つずつダウンロードする
    for (const [file, body] of files) { const a = document.createElement('a'), url = URL.createObjectURL(new Blob([body], { type: file.endsWith('.wav') ? 'audio/wav' : 'text/plain;charset=utf-8' })); a.href = url; a.download = file; document.body.append(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(url), 60000); await new Promise(r => setTimeout(r, 250)); }
    return 'saved';
  },
  ready: call('GET').then(() => { server = true; HOST.where = 'サインインしたあなたの場所に保存します。ほかの端末でも開けます'; }).catch(() => {}),
};
}
