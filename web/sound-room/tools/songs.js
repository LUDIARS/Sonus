// BGM の元 (songs/*.json) と、ページが読む public/songs.json をつなぐ。
//   node tools/songs.js build            songs/ から public/songs.json を作る (中身が同じなら書き換えない)
//   node tools/songs.js check            songs/ と public/songs.json が合っているかだけを見る
//   node tools/songs.js unpack           public/songs.json から songs/ を作り直す
//   node tools/songs.js midi <id> <out.mid>       曲を MIDI に書き出す (id は songs/ のファイル名、つなぎは <id>:way)
//   node tools/songs.js take <id> <in.score>      sonus-score build で作った楽譜データで、曲の音符を入れ替える
const fs = require('fs'), path = require('path'), zlib = require('zlib'), { isDeepStrictEqual } = require('util'), SCORE = require('./score.js');
const root = path.join(__dirname, '..'), dir = path.join(root, 'songs'), target = path.join(root, 'public', 'songs.json');
const load = f => JSON.parse(fs.readFileSync(path.join(dir, f + '.json'), 'utf8')), b64 = b => b.toString('base64'), from = t => Buffer.from(t, 'base64');

// 1小節ぶんの音符を1行に並べる。差分が読めるように。
function pretty(v, pad = '') {
  const flat = JSON.stringify(v), more = pad + ' ';
  if (Array.isArray(v) && Array.isArray(v[0]) && flat.length > 100) {
    const lines = []; let bar; for (const x of v) { const b = typeof x[0] === 'number' ? Math.floor(x[0] / 3840) : NaN; if (b !== bar || lines.length === 0) lines.push([]); bar = b; lines.at(-1).push(JSON.stringify(x)); }
    return `[\n${lines.map(l => more + l.join(',')).join(',\n')}\n${pad}]`;
  }
  if (Array.isArray(v) && v.every(x => typeof x === 'number')) return `[${v.map(x => Object.is(x, -0) ? '-0' : x).join(',')}]`;   // -0 も残す
  if (flat.length <= 100 || typeof v !== 'object') return flat;
  const [a, z, items] = Array.isArray(v) ? ['[', ']', v.map(x => pretty(x, more))] : ['{', '}', Object.entries(v).map(([k, x]) => `${JSON.stringify(k)}: ${pretty(x, more)}`)];
  return `${a}\n${items.map(x => more + x).join(',\n')}\n${pad}${z}`;
}
const save = (f, v) => fs.writeFileSync(path.join(dir, f + '.json'), pretty(v) + '\n');

// 楽器と声の係数 (snd_score_instrument、1つ 508 バイト) を、名前の付いた数にする。
const FIELDS = [['program', 1, 'u'], ['players', 1, 'u'], ['gain_db', 1], ['width', 1], ['distance_m', 1], ['reverb', 1], ['key', 1], ['harmonic_db', 32], ['per_octave_db', 32], ['body', 30], ['loud_db', 4], ['level_walk', 12], ['pitch_walk', 3], ['vibrato_hz', 1], ['vibrato_cents', 1], ['vibrato_spread', 1], ['noise_db', 1], ['attack_s', 1], ['bloom_db', 1], ['ring_s', 1]];
const WORDS = FIELDS.reduce((n, f) => n + f[1], 0);
const short = x => { for (let p = 1; p < 10; ++p) { const y = +x.toPrecision(p); if (Math.fround(y) === x) return x === 0 ? x : y; } return x; };
function openInstruments(b) {
  const list = []; for (let at = 0; at < b.length;) { const v = {}; for (const [name, n, u] of FIELDS) { const xs = Array.from({ length: n }, () => { const x = u ? b.readUInt32LE(at) : short(b.readFloatLE(at)); at += 4; return x; }); v[name] = n === 1 ? xs[0] : xs; } list.push(v); } return list;
}
function closeInstruments(list) {
  const b = Buffer.alloc(list.length * WORDS * 4); let at = 0;
  for (const v of list) for (const [name, n, u] of FIELDS) { const xs = [v[name]].flat(); if (xs.length !== n || xs.some(x => typeof x !== 'number')) throw new Error(`instruments.json の ${name} は ${n} 個の数です`); for (const x of xs) { u ? b.writeUInt32LE(x, at) : b.writeFloatLE(x, at); at += 4; } }
  return b;
}

// 画面の帯 (16分音符が1)。元の帯は、演奏の揺れを入れる前の位置。音符を変えたら (of が合わなくなったら) 音符から作る。
const mark = notes => zlib.crc32(JSON.stringify(notes.map(n => n.slice(0, 3)))).toString(16);
const roll = ({ notes, roll: old }) => old?.of === mark(notes) ? old.bars : notes.map(([t, n, key]) => [+(t / 240).toFixed(2), +(n / 240).toFixed(2), key]);
const PAGE = ['label', 'role', 'voice', 'roll'];      // パートのうち、画面だけが使う項目
const bare = score => ({ ...score, parts: score.parts.map(p => Object.fromEntries(Object.entries(p).filter(([k]) => !PAGE.includes(k)))) });

function build() {
  const page = load('page');
  const songs = page.songs.map(id => {
    const { info, score, way } = load(id), data = SCORE.close(bare(score));
    return { id, tab: info.tab, name: info.name, desc: info.desc, room: info.room, entry: info.entry, beats: score.loop_end / SCORE.BEAT, bytes: data.length, start: info.start, sections: info.sections, score: b64(data), way: b64(SCORE.close(way)), moods: info.moods, parts: score.parts.map(p => ({ name: p.name, label: p.label, role: p.role, voice: p.voice, drums: p.drums, notes: roll(p) })) };
  });
  const opening = load('opening'), audition = load('audition');
  return { title: page.title, notice: page.notice, tune: page.tune, audition: { ...audition.info, score: b64(SCORE.close(audition.score)) }, songs, instruments: b64(closeInstruments(load('instruments'))), tones: page.tones, opening: { score: b64(SCORE.close(opening.score)), ...opening.info } };
}
function unpack() {
  const d = JSON.parse(fs.readFileSync(target, 'utf8')); fs.mkdirSync(dir, { recursive: true });
  for (const s of d.songs) {
    const score = SCORE.open(from(s.score)), { id, score: _, way, parts, beats, bytes, ...info } = s;
    score.parts = score.parts.map((p, i) => ({ name: p.name, label: parts[i].label, role: parts[i].role, voice: parts[i].voice, ...p, roll: { of: mark(p.notes), bars: parts[i].notes } }));
    save(id, { info, score, way: SCORE.open(from(way)) });
  }
  const { score: o, ...opening } = d.opening, { score: a, ...audition } = d.audition;
  save('opening', { info: opening, score: SCORE.open(from(o)) }); save('audition', { info: audition, score: SCORE.open(from(a)) });
  save('instruments', openInstruments(from(d.instruments))); save('page', { title: d.title, notice: d.notice, tune: d.tune, songs: d.songs.map(s => s.id), tones: d.tones });
}
const current = () => JSON.parse(fs.readFileSync(target, 'utf8')), same = () => isDeepStrictEqual(JSON.parse(JSON.stringify(build())), current());
const pick = id => { const [file, way] = id.split(':'), v = load(file); return { file, v, key: way ? 'way' : 'score' }; };

if (require.main === module) {
  const [what, id, file] = process.argv.slice(2);
  try {
    if (what === 'build') { if (same()) console.log('public/songs.json は最新です'); else { fs.writeFileSync(target, JSON.stringify(build())); console.log('public/songs.json を書きました'); } }
    else if (what === 'check') { const ok = same(); console.log(ok ? 'songs/ と public/songs.json は合っています' : 'songs/ と public/songs.json が違います。build してください'); process.exitCode = ok ? 0 : 1; }
    else if (what === 'unpack') unpack();
    else if (what === 'midi' && file) { const { v, key } = pick(id); fs.writeFileSync(file, SCORE.midi(v[key])); }
    else if (what === 'take' && file) {
      const { file: f, v, key } = pick(id), fresh = SCORE.open(fs.readFileSync(file)), old = v[key].parts, page = key === 'score' && v.info.moods;   // page: 画面に出る曲 (つなぎと開始演出は出ない)
      if (page) fresh.parts = fresh.parts.map(p => { const q = old.find(x => x.name === p.name); if (!q) console.log(`新しいパート ${p.name}: label と role を songs/${f}.json に書いてください`); return { name: p.name, label: q?.label ?? p.name, role: q?.role ?? '', voice: q?.voice ?? false, ...p, ...(q && { roll: q.roll }) }; });
      if (page && fresh.parts.map(p => p.name).join() !== old.map(p => p.name).join()) console.log('パートの並びが変わりました。info.moods の番号を確かめてください');
      for (const p of fresh.parts) p.initial = old.find(x => x.name === p.name)?.initial ?? p.initial;
      fresh.room = v[key].room; v[key] = fresh; save(f, v);   // 部屋の響きと、初めから鳴るかどうかは MIDI に無いので、前の値を残す
      console.log(`songs/${f}.json を入れ替えました。次に build してください`);
    } else { console.log(fs.readFileSync(__filename, 'utf8').split('\n').slice(1, 7).map(l => l.slice(3)).join('\n')); process.exitCode = 2; }
  } catch (e) { console.error(e.message); process.exitCode = 1; }
}
module.exports = { build, current, same, closeInstruments, openInstruments };
