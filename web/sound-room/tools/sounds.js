// 効果音の式 (public/sounds.json の中の text) を、.se のファイルとして出し入れする。
//   node tools/sounds.js out <フォルダ>      全部の式を <id>.se に書き出す
//   node tools/sounds.js in <id> <file.se>   式を読み、決まりに合うか確かめてから入れ替える
//   node tools/sounds.js check               全部の式が読めて、ゲームに入れる音の決まりに合うかを見る
const fs = require('fs'), path = require('path'), SE = require('../public/se.js'), target = path.join(__dirname, '..', 'public', 'sounds.json');
const data = JSON.parse(fs.readFileSync(target, 'utf8')), all = [...data.sets.flatMap(s => s.sounds), ...data.starts], [what, a, b] = process.argv.slice(2);
const wrong = text => SE.check(SE.parse(text), text.length);
try {
  if (what === 'out' && a) { fs.mkdirSync(a, { recursive: true }); for (const s of all) fs.writeFileSync(path.join(a, s.id + '.se'), s.text.trimEnd() + '\n'); console.log(all.length + ' 個を書き出しました'); }
  else if (what === 'in' && b) {
    const s = all.find(x => x.id === a); if (!s) throw new Error(`${a} はありません。あるのは: ${all.map(x => x.id).join(' ')}`);
    const text = SE.format(SE.parse(fs.readFileSync(b, 'utf8'))), w = wrong(text); s.text = text; fs.writeFileSync(target, JSON.stringify(data, null, 1)); console.log(w.length ? '入れましたが、決まりに合いません: ' + w.join(' / ') : '入れました。決まりにも合っています');
    console.log('音が変わったら node tools/vectors.js で確かめ用の値も作り直してください');
  } else if (what === 'check') { let bad = 0; for (const s of all) { const w = wrong(s.text); if (w.length) { ++bad; console.log(`${s.id}: ${w.join(' / ')}`); } } console.log(`${all.length - bad} / ${all.length} が合格`); process.exitCode = bad ? 1 : 0; }
  else { console.log(fs.readFileSync(__filename, 'utf8').split('\n').slice(1, 4).map(l => l.slice(3)).join('\n')); process.exitCode = 2; }
} catch (e) { console.error(e.message); process.exitCode = 1; }
