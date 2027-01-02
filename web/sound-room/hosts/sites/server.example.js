// 保存の入口の見本。Cloudflare Workers の形 (fetch と D1 の DB) で書いてある。使っている枠組みに合わせて書き直す。
// 持ち主は Sites が付ける oai-authenticated-user-email だけで見分ける。画面から送られた値は信じない。
const HEAD = { 'cache-control': 'no-store' };
export async function sounds(request, DB) {
  const url = new URL(request.url), owner = request.headers.get('oai-authenticated-user-email')?.trim().toLowerCase(), id = decodeURIComponent(url.pathname.split('/')[3] || '');
  if (!owner) return Response.json({ error: 'サインインが必要です' }, { status: 401, headers: HEAD });
  if (request.method === 'GET' && !id) { const r = await DB.prepare('SELECT id, label, text, at FROM sounds WHERE owner = ? ORDER BY at DESC LIMIT 500').bind(owner).all(); return Response.json({ sounds: r.results }, { headers: HEAD }); }
  if (!/^[A-Za-z0-9_-]{1,64}$/.test(id)) return Response.json({ error: 'id が正しくありません' }, { status: 400, headers: HEAD });
  if (request.method === 'DELETE') { await DB.prepare('DELETE FROM sounds WHERE owner = ? AND id = ?').bind(owner, id).run(); return new Response(null, { status: 204, headers: HEAD }); }
  if (request.method !== 'PUT') return Response.json({ error: '使えない操作です' }, { status: 405, headers: HEAD });
  if (request.headers.get('origin') && request.headers.get('origin') !== url.origin) return Response.json({ error: 'ほかのサイトからは保存できません' }, { status: 403, headers: HEAD });
  const body = await request.json().catch(() => null), label = typeof body?.label === 'string' ? body.label.trim().slice(0, 60) : '', text = typeof body?.text === 'string' ? body.text : '';
  if (!label || !text || text.length > 40000) return Response.json({ error: '名前か式が正しくありません' }, { status: 400, headers: HEAD });
  const at = Date.now(); await DB.prepare('INSERT INTO sounds (owner, id, label, text, at) VALUES (?, ?, ?, ?, ?) ON CONFLICT (owner, id) DO UPDATE SET label = excluded.label, text = excluded.text, at = excluded.at').bind(owner, id, label, text, at).run();
  return Response.json({ id, at }, { headers: HEAD });
}
/* D1 の表:
CREATE TABLE IF NOT EXISTS sounds (owner TEXT NOT NULL, id TEXT NOT NULL, label TEXT NOT NULL, text TEXT NOT NULL, at INTEGER NOT NULL, PRIMARY KEY (owner, id));
*/
