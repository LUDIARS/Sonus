// node test/page.js  … 画面の操作を確かめる (音の大きさや見た目は本物のブラウザで見る)
const { open, sleep } = require('./browser.js'), path = require('path');
const check = (name, ok) => { console.log(ok ? 'ok  ' : 'NG  ', name); if (!ok) process.exitCode = 1; };
const effects = async o => { const p = await open({ hash: '#se', ...o }); await p.until(() => p.$('se-list').children.length === 12 && /合格/.test(p.$('se-check').textContent)); return p; };
const save = async p => { p.$('se-save').click(); await p.until(() => p.$('se-state').textContent === '保存しました'); };
const mine = p => /自分の音 \d/.test(p.$('se-sets').textContent);

async function main() {
  const pages = [];
  // この場所 (public/host.js) の効果音
  const a = await effects(); pages.push(a);
  a.$('se-play').click(); await a.until(() => a.played.length); check('鳴る', a.played[0].some(x => Math.abs(x) > .01));
  await save(a); check('自分のブラウザに保存', Object.keys(JSON.parse(a.w.localStorage.getItem('se-sounds'))).length === 1 && mine(a));
  a.$('se-give').click(); await a.until(() => a.files[0]?.name);
  const z = Buffer.from(await a.files[0].blob.arrayBuffer()); check('zip で書き出す: ' + a.files[0].name, z.readUInt32LE(0) === 0x04034b50 && z.includes('.wav') && z.includes('.se') && a.files[0].name.endsWith('.zip'));
  a.$('se-del').click(); a.$('se-del').click(); await sleep(250); check('消す', a.w.localStorage.getItem('se-sounds') === '{}');
  const closed = await effects({ before: w => Object.defineProperty(w, 'localStorage', { get() { throw new Error('denied'); } }) }); pages.push(closed);
  await save(closed); check('保存を許さないブラウザでも動く', /閉じると消えます/.test(closed.$('se-where').textContent) && mine(closed));

  // Artifact 用 (hosts/artifact.js): ファイルを渡せる人にだけ書き出しを出す
  const host = path.join(__dirname, '..', 'hosts', 'artifact.js'); let given;
  const guest = await effects({ host, claude: { use: async () => null } }); pages.push(guest); check('Artifact: 渡せない人には書き出しを出さない', guest.$('se-give').hidden && guest.$('se-giveall').hidden);
  const owner = await effects({ host, claude: { use: async n => n === 'downloads' ? { save: async f => { given = f; } } : null } }); pages.push(owner);
  owner.$('se-give').click(); await owner.until(() => given); check('Artifact: 渡せる人は書き出せる', given.filename.endsWith('.zip'));

  // 自分だけの Artifact 用 (hosts/artifact-private.js): 持ち主だけが読める保存場所
  const kept = new Map(), mineOnly = { doc: id => ({ set: async v => { kept.set(id, v); }, delete: async () => { kept.delete(id); } }), get: async () => ({ docs: [...kept].map(([id, v]) => ({ id, data: () => v })) }) };
  const secret = { host: path.join(__dirname, '..', 'hosts', 'artifact-private.js'), claude: { use: async n => ({ db: { collection: p => { if (p !== 'data/users/u1') throw new Error(p); return mineOnly; } }, user: { id: async () => 'u1' } })[n] ?? null } };
  const one = await effects(secret); pages.push(one); await one.until(() => /ほかの端末/.test(one.$('se-where').textContent)); await save(one);
  const two = await effects(secret); pages.push(two); await two.until(() => mine(two)); check('自分だけの Artifact: 保存がほかの端末でも出る', kept.size === 1);

  // BGM
  const plain = { level_db: 0, brightness_db: 0, wander: 1, vibrato_cents: 0, vibrato_hz: 5.2, soften_s: 0, ring: 2.5, strike: 1, beat_cents: 0, touch: 1, partial_db: [0, 0, 0, 0, 0, 0, 0, 0] };
  const b = await open({ storage: { 'bgm-tones': JSON.stringify({ MusicBox: plain }) } }); pages.push(b); await b.until(() => !b.$('play').disabled); await sleep(200);
  check('最初は BGM で、前の調整値が生きる', !b.$('bgm-view').hidden && b.$('k-ring').value === '2.5');
  b.$('play').click(); await sleep(500); check('BGM が鳴る', b.played.length > 3 && b.played.some(x => x.some(y => Math.abs(y) > .005)));
  const lane = b.$('lanes').children[0], was = lane.getAttribute('aria-pressed'); lane.click(); check('パートの出し入れ', lane.getAttribute('aria-pressed') !== was);
  b.$('tunes').children[1].click(); await sleep(100); check('曲の切り替え', /next/.test(b.$('tunes').children[1].className)); b.$('play').click();

  // 楽器（6種の独立単音試聴・音色調整）
  const instPage = await open({ hash: '#inst' }); pages.push(instPage);
  await instPage.until(() => !instPage.$('inst-play').disabled && instPage.$('inst-list').children.length === 6);
  check('楽器画面: 6楽器が並び最初は楽器ビューが開く', !instPage.$('inst-view').hidden && instPage.$('bgm-view').hidden && instPage.$('se-view').hidden && [...instPage.$('inst-list').children].map(x => x.textContent).join(',') === 'ヴァイオリン,ピアノ,鉄琴,木琴,トランペット,リコーダー');
  instPage.$('inst-list').children[2].click(); // 鉄琴
  check('楽器選択: 鉄琴 (GM 9)', /鉄琴/.test(instPage.$('inst-name').textContent) && /GM 9/.test(instPage.$('inst-gm').textContent));
  instPage.$('inst-play').click(); await sleep(80);
  check('楽器単音再生が鳴り、停止ボタンが有効になり初期音量は80%', instPage.played.length >= 1 && instPage.played.at(-1).some(y => Math.abs(y) > 0.01) && !instPage.$('inst-stop').disabled && instPage.$('inst-vol-val').textContent === '80%' && instPage.$('inst-volume').value === '80');
  const volInput = instPage.$('inst-volume'); volInput.value = '40'; volInput.dispatchEvent(new instPage.w.Event('input'));
  check('楽器音量調整が反映・保存される', instPage.$('inst-vol-val').textContent === '40%' && instPage.w.localStorage.getItem('inst-volume') === '0.4');
  instPage.$('inst-stop').click();
  check('楽器停止ボタンで停止する', instPage.$('inst-stop').disabled && /停止/.test(instPage.$('inst-said').textContent));
  const ringKnob = instPage.$('inst-k-ring'); ringKnob.value = '2.4'; ringKnob.dispatchEvent(new instPage.w.Event('input'));
  instPage.$('inst-list').children[3].click(); // 木琴
  check('楽器ごとの音色が独立 (鉄琴の変更が木琴に混ざらない)', /木琴/.test(instPage.$('inst-name').textContent) && /GM 13/.test(instPage.$('inst-gm').textContent) && instPage.$('inst-k-ring').value === '1');
  instPage.$('inst-list').children[2].click(); // 鉄琴に戻る
  check('鉄琴へ戻すと独立調整値が保たれている', instPage.$('inst-k-ring').value === '2.4');
  instPage.$('v-bgm').click();
  check('画面切り替え: 楽器 → BGM', !instPage.$('bgm-view').hidden && instPage.$('inst-view').hidden);

  const errors = pages.flatMap(p => p.errors); check('ページのエラーなし ' + errors.slice(0, 3).join('\n'), !errors.length);
}
main().catch(e => { console.log('NG  ', e); process.exitCode = 1; }).finally(() => process.exit());
