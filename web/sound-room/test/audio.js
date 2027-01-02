// node test/audio.js  … 音の計算がOfficina の sonus-se の計算と同じかを確かめる
const path = require('path'), fs = require('fs'), root = path.join(__dirname, '..', 'public'), SE = require(path.join(root, 'se.js')), FIT = require(path.join(root, 'fit.js'));
const vectors = JSON.parse(fs.readFileSync(path.join(__dirname, 'vectors.json'), 'utf8')), data = JSON.parse(fs.readFileSync(path.join(root, 'sounds.json'), 'utf8')), texts = Object.fromEntries([...data.sets.flatMap(s => s.sounds), ...data.starts].map(s => [s.id, s.text])); let bad = 0;
for (const v of vectors) {
  if (v.text) texts[v.id] = v.text;
  const x = SE.render(SE.parse(texts[v.id]), 48000, v.seed), worst = Math.max(...v.samples.map(([i, y]) => Math.abs(x[i] - y))), ok = x.length === v.frames && Math.abs(SE.topOf(x) - v.peak) < 1e-3 && worst < 1e-4;
  if (!ok) { ++bad; console.log('NG', v.id, v.seed, x.length, v.frames, worst); }
}
console.log(`波形 ${vectors.length - bad} / ${vectors.length}`);
const b = fs.readFileSync(path.join(root, 'wav/ui-decide.wav')), r = FIT.compare(SE.readWav(b.buffer.slice(b.byteOffset, b.byteOffset + b.length)), SE.parse(texts['mj-ui-decide'])), fine = Math.abs(r.diff - 2.9) < .1 && !r.wrong.length;
console.log(`比べ ${r.diff.toFixed(2)} dB (2.9 になるはず) ${fine ? '合格' : 'NG'}`); process.exit(bad || !fine ? 1 : 0);
