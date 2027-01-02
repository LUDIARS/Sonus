// node tools/engine.js <作り直した engine.js> … 今の public/engine.js と同じ音が出るかを、5曲の頭の20秒ずつで比べる。差は最大値との比で、-60 dB 以下なら合格。
const fs = require('fs'), path = require('path'), root = path.join(__dirname, '..', 'public'), songs = JSON.parse(fs.readFileSync(path.join(root, 'songs.json'), 'utf8')), fresh = process.argv[2];
if (!fresh) { console.error('比べる engine.js を書いてください'); process.exit(2); }
async function load(file) {
  const module = await WebAssembly.compile(Buffer.from(fs.readFileSync(file, 'utf8').match(/"([A-Za-z0-9+/=]{1000,})"/)[1], 'base64')), { exports: e } = await WebAssembly.instantiate(module, {}); e._initialize();
  const give = b => { const p = e.mem(b.length); new Uint8Array(e.memory.buffer).set(b, p); return p; }, voices = Buffer.from(songs.instruments, 'base64'); if (e.instruments(give(voices), voices.length)) throw new Error('楽器を渡せません: ' + file);
  return i => { const b = Buffer.from(songs.songs[i].score, 'base64'), out = []; if (e.song(i, give(b), b.length) || e.start(i, 0xffff, 48000)) throw new Error('曲を始められません: ' + file); for (let n = 0; n < 48000 * 20; n += 1024) { const at = e.render(1024); out.push(...new Float32Array(e.memory.buffer, at, 1024)); } return out; };
}
(async () => {
  const [now, next] = await Promise.all([path.join(root, 'engine.js'), fresh].map(load));
  songs.songs.forEach((s, i) => { const a = now(i), b = next(i); let most = 0, top = 0; a.forEach((v, k) => { most = Math.max(most, Math.abs(v - b[k])); top = Math.max(top, Math.abs(v)); }); const ok = top > .01 && most / top < .001; if (!ok) process.exitCode = 1; console.log(ok ? 'ok  ' : 'NG  ', s.id, most ? (20 * Math.log10(most / top)).toFixed(0) + ' dB' : '同じ'); });
})().catch(e => { console.error(e.message); process.exitCode = 1; });
