// node test/sites.js  … Sites 用の保存の入口 (hosts/sites/server.example.js) を、D1 の代わりに SQLite で動かして確かめる
const { DatabaseSync } = require('node:sqlite'), fs = require('fs'), path = require('path'), { open, sleep } = require('./browser.js'), hosts = path.join(__dirname, '..', 'hosts', 'sites');
const check = (name, ok) => { console.log(ok ? 'ok  ' : 'NG  ', name); if (!ok) process.exitCode = 1; };
async function main() {
  const code = fs.readFileSync(path.join(hosts, 'server.example.js'), 'utf8'), { sounds } = await import('data:text/javascript;base64,' + Buffer.from(code).toString('base64'));
  const db = new DatabaseSync(':memory:'); db.exec(code.match(/CREATE TABLE[^;]*;/)[0]); const rows = () => db.prepare('SELECT * FROM sounds').all().length;
  const DB = { prepare: q => ({ bind: (...a) => ({ all: async () => ({ results: db.prepare(q).all(...a) }), run: async () => db.prepare(q).run(...a) }) }) };
  const as = mail => async (u, o = {}) => { if (!u.startsWith('/api/')) return; const headers = new Headers(o.headers); if (mail) headers.set('oai-authenticated-user-email', mail); return sounds(new Request('https://page.test' + u, { method: o.method, headers, body: o.body }), DB); };
  const visit = async mail => { const p = await open({ hash: '#se', host: path.join(hosts, 'host.js'), api: as(mail) }); await p.until(() => p.$('se-list').children.length === 12 && p.$('se-where').textContent); await sleep(300); return p; }, save = async p => { p.$('se-save').click(); await p.until(() => p.$('se-state').textContent === '保存しました'); }, mine = p => /自分の音 1/.test(p.$('se-sets').textContent);
  const a = await visit('A@x.test'); await save(a); check('D1 に保存', rows() === 1); check('同じ人の別の端末でも出る', mine(await visit('a@x.test'))); check('別の人には出ない', !mine(await visit('b@x.test')));
  const none = await visit(); await save(none); check('サインインなしはブラウザだけに保存', rows() === 1 && !!none.w.localStorage.getItem('se-sounds'));
  a.$('se-del').click(); a.$('se-del').click(); await sleep(300); check('消す', rows() === 0);
  const status = async (mail, u, o) => (await as(mail)(u, o)).status;
  check('サインインなしは 401', await status(null, '/api/sounds') === 401); check('ほかのサイトからの保存は 403', await status('a@x.test', '/api/sounds/s1', { method: 'PUT', headers: { origin: 'https://evil.test' }, body: '{"label":"x","text":"y"}' }) === 403); check('壊れた中身は 400', await status('a@x.test', '/api/sounds/s1', { method: 'PUT', body: '{' }) === 400);
}
main().catch(e => { console.log('NG  ', e); process.exitCode = 1; }).finally(() => process.exit());
