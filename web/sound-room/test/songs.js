// node test/songs.js  … BGM の元 (songs/) と public/songs.json、楽譜データの読み書き、置き場所ごとの一式を確かめる
const fs = require('fs'), os = require('os'), path = require('path'), SCORE = require('../tools/score.js'), SONGS = require('../tools/songs.js'), { bundle } = require('../tools/bundle.js');
const check = (name, ok) => { console.log(ok ? 'ok  ' : 'NG  ', name); if (!ok) process.exitCode = 1; }, read = (...p) => fs.readFileSync(path.join(...p), 'utf8');
check('songs/ から作ると public/songs.json と同じ', SONGS.same());
const d = SONGS.current(), scores = [...d.songs.flatMap(s => [s.score, s.way]), d.opening.score, d.audition.score].map(t => Buffer.from(t, 'base64'));
check(`楽譜データ ${scores.length} 個を開いて戻すと1バイトも変わらない`, scores.every(b => SCORE.close(SCORE.open(b)).equals(b)));
const s = SCORE.open(scores[0]); s.parts[0].notes[0][2] += 2; const moved = SCORE.open(SCORE.close(s)); check('音符を変えて戻すと、変えた音符だけが変わる', moved.parts[0].notes[0][2] === s.parts[0].notes[0][2] && JSON.stringify(moved) === JSON.stringify(s));
check('MIDI に書き出せる', scores.every(b => SCORE.midi(SCORE.open(b)).toString('latin1', 0, 4) === 'MThd'));
const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'sound-room-')), pub = path.join(__dirname, '..', 'public'), files = d => fs.readdirSync(d, { recursive: true }).filter(f => fs.statSync(path.join(d, f)).isFile()).sort();
try {
  const want = files(pub).filter(f => f !== '_headers').join();
  for (const kind of ['artifact', 'artifact-private']) { const out = path.join(tmp, kind); bundle(kind, out); check(`${kind} の一式`, files(out).join() === want && read(out, 'host.js') === read(__dirname, '../hosts', kind + '.js')); }
  const out = path.join(tmp, 'sites'); bundle('sites', out); const text = read(out, '指示文_Sites版_音の調整室.md'); check('sites の一式と指示文', !text.includes('{{') && text.includes('| `peak` |') && fs.existsSync(path.join(out, 'site/test/selftest.js')));
} finally { fs.rmSync(tmp, { recursive: true }); }
