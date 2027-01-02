// node tools/vectors.js … 確かめ用の波形の値 (test/vectors.json) を、今の public/se.js と public/sounds.json から作り直す。
// 式を変えたときだけ使う。se.js の計算を変えたときは、先に tools/officina.js で Officina の道具と合うことを確かめる。
// そうしないと、間違った計算を「正しい値」として覚えてしまう。
const fs = require('fs'), path = require('path'), SE = require('../public/se.js'), file = path.join(__dirname, '..', 'test', 'vectors.json');
const data = JSON.parse(fs.readFileSync(path.join(__dirname, '..', 'public', 'sounds.json'), 'utf8')), old = JSON.parse(fs.readFileSync(file, 'utf8')), extra = old.filter(v => v.text);   // 全部の部品を使う式と、端数を確かめる式
const rows = [...data.sets.flatMap(s => s.sounds), ...data.starts, ...extra].flatMap(({ id, text }) => [0, 77].map(seed => {
  const x = SE.render(SE.parse(text), 48000, seed), at = Array.from({ length: 24 }, (_, i) => Math.floor((i + .5) / 24 * x.length * (id === 'edge' ? .999 : .6)));
  return { id, seed, frames: x.length, peak: +SE.topOf(x).toFixed(5), rms: +Math.sqrt(x.reduce((s, v) => s + v * v, 0) / x.length).toFixed(6), samples: at.map(k => [k, +x[k].toFixed(6)]), ...(!seed && extra.some(e => e.id === id) ? { text } : {}) };
}));
const text = '[\n' + rows.map(r => JSON.stringify(r)).join(',\n') + '\n]\n', was = new Map(old.map(r => [r.id + r.seed, JSON.stringify(r)])), moved = rows.filter(r => was.get(r.id + r.seed) !== JSON.stringify(r)).map(r => `${r.id} (乱数 ${r.seed})`);
fs.writeFileSync(file, text); console.log(moved.length ? '変わったもの: ' + moved.join('、') : '変わったものはありません');
