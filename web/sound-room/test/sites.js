// node test/sites.js  … Sites 用の保存の入口 (hosts/sites/server.example.js) を、D1 の代わりに SQLite で動かして確かめる
const { DatabaseSync } = require('node:sqlite');
const fs = require('fs');
const path = require('path');
const { open, sleep } = require('./browser.js');
const hosts = path.join(__dirname, '..', 'hosts', 'sites');

function check(name, ok) {
  console.log(ok ? 'ok  ' : 'NG  ', name);
  if (!ok) process.exitCode = 1;
}

async function main() {
  const code = fs.readFileSync(path.join(hosts, 'server.example.js'), 'utf8');
  const { sounds } = await import('data:text/javascript;base64,' + Buffer.from(code).toString('base64'));
  const db = new DatabaseSync(':memory:');
  db.exec(code.match(/CREATE TABLE[^;]*;/)[0]);
  const rows = () => db.prepare('SELECT * FROM sounds').all();
  const DB = {
    prepare: query => ({
      bind: (...args) => ({
        all: async () => ({ results: db.prepare(query).all(...args) }),
        run: async () => db.prepare(query).run(...args),
      }),
    }),
  };
  const as = ({ id, email } = {}) => async (url, options = {}) => {
    if (!url.startsWith('/api/')) return;
    const headers = new Headers(options.headers);
    if (id) headers.set('oai-authenticated-user-id', id);
    if (email) headers.set('oai-authenticated-user-email', email);
    return sounds(new Request('https://page.test' + url, {
      method: options.method, headers, body: options.body,
    }), DB);
  };
  const visit = async identity => {
    const page = await open({ hash: '#se', host: path.join(hosts, 'host.js'), api: as(identity) });
    await page.until(() => page.$('se-list').children.length === 12 && page.$('se-where').textContent);
    await sleep(300);
    return page;
  };
  const save = async page => {
    page.$('se-save').click();
    await page.until(() => page.$('se-state').textContent === '保存しました');
  };
  const mine = page => /自分の音 1/.test(page.$('se-sets').textContent);
  const status = async (identity, url, opts) => (await as(identity)(url, opts)).status;

  const owner = { id: 'User-A', email: 'a@x.test' };
  const renamed = { id: owner.id, email: 'renamed@x.test' };
  const other = { id: 'user-a', email: owner.email };
  const emailOnly = { email: owner.email };
  const a = await visit(owner);
  await save(a);
  check('D1 に保存し、ID の大文字・小文字を保つ', rows().length === 1 && rows()[0].owner === owner.id);
  check('同じ人の別の端末でも出る', mine(await visit(owner)));
  const b = await visit(renamed);
  check('同じ ID ならメールが変わっても出る', mine(b));
  check('別の ID はメールが同じでも分離される', !mine(await visit(other)));

  const none = await visit();
  await save(none);
  check('サインインなしはブラウザだけに保存', rows().length === 1 && !!none.w.localStorage.getItem('se-sounds'));
  const noId = await visit(emailOnly);
  await save(noId);
  check('メールのみの場合もブラウザだけに保存', rows().length === 1 && !!noId.w.localStorage.getItem('se-sounds'));

  a.$('se-del').click();
  a.$('se-del').click();
  await a.until(() => rows().length === 0);
  check('消す', rows().length === 0);
  check('サインインなしは 401', await status(undefined, '/api/sounds') === 401);
  check('メールのみも 401', await status(emailOnly, '/api/sounds') === 401);
  check('ほかのサイトからの保存は 403', await status(owner, '/api/sounds/s1', {
    method: 'PUT', headers: { origin: 'https://evil.test' }, body: '{"label":"x","text":"y"}',
  }) === 403);
  check('壊れた中身は 400', await status(owner, '/api/sounds/s1', { method: 'PUT', body: '{' }) === 400);
}
main().catch(e => { console.log('NG  ', e); process.exitCode = 1; }).finally(() => process.exit());
