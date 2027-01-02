// 置き場所ごとの一式を作る。Cloudflare は public/ をそのまま出すので、ここには無い。
//   node tools/bundle.js artifact <出力先>           公開の Artifact「Mj BGM 調整室」(使う機能: downloads)
//   node tools/bundle.js artifact-private <出力先>   自分だけの Artifact「Mj 音の調整室」(使う機能: db, downloads, user)
//   node tools/bundle.js sites <出力先>              ChatGPT Sites に渡す指示文と一式 (site/)
const fs = require('fs'), path = require('path'), root = path.join(__dirname, '..'), pub = path.join(root, 'public'), SE = require('../public/se.js');
const read = f => fs.readFileSync(path.join(root, f), 'utf8'), SITE = { 'artifact': ['hosts/artifact.js'], 'artifact-private': ['hosts/artifact-private.js', 'Mj 音の調整室'], 'sites': ['hosts/sites/host.js', 'Mj 音の調整室'] };

function page(kind, out) {                       // public/ の写しに、host.js と題名だけを入れ替える
  const [host, title] = SITE[kind]; fs.cpSync(pub, out, { recursive: true, filter: f => path.basename(f) !== '_headers' }); fs.copyFileSync(path.join(root, host), path.join(out, 'host.js'));
  if (!title) return; const was = JSON.parse(read('public/songs.json')).title;
  for (const [f, a, b] of [['index.html', `<title>${was}</title>`, `<title>${title}</title>`], ['songs.json', `"title":${JSON.stringify(was)}`, `"title":${JSON.stringify(title)}`]]) { const p = path.join(out, f), t = fs.readFileSync(p, 'utf8'); if (t.split(a).length !== 2) throw new Error(`${f} の題名が見つかりません`); fs.writeFileSync(p, t.replace(a, b)); }
}
function prompt() {                              // 指示文のうち、se.js と sounds.json と test/vectors.json から決まる所を埋める
  const vectors = JSON.parse(read('test/vectors.json')), sounds = JSON.parse(read('public/sounds.json')), code = t => t.trim(), find = (id, all) => vectors.filter(v => v.id === id && (all || !v.seed));
  const fields = kind => { const k = SE.KINDS[kind], rows = []; for (const w in k.words) rows.push(`| \`${w}\` | ${k.words[w][1]} | ${Object.entries(k.words[w][2]).map(([a, b]) => `\`${a}\` ${b}`).join('、')} | \`${k.words[w][0]}\` |`); for (const q in k.keys) { const [value, low, high, label, unit, note] = k.keys[q]; rows.push(`| \`${q}\` | ${label} | ${low}〜${high}${unit ? ' ' + unit : ''}${note ? '。' + note : ''} | ${value < low ? 'なし' : value} |`); } return `| 項目 | 画面の名前 | 範囲と意味 | 書かないとき |\n|---|---|---|---|\n${rows.join('\n')}`; };
  const waves = [...['t-empty', 't-glass', 't-gravel', 'ex-ignite'].flatMap(id => find(id)), ...find('all-kinds', true), ...find('edge', true)].map(v => `| ${v.id} | ${v.seed || '式のまま'} | ${v.frames} | ${v.peak} | ${v.rms} | ${(v.id === 'edge' ? [2, 11, 23] : [1, 6, 12]).map(i => `[${v.samples[i][0]}] ${v.samples[i][1]}`).join('、')} |`).join('\n');
  const recipe = id => code(find(id)[0].text ?? sounds.sets.flatMap(s => s.sounds).find(s => s.id === id).text), starts = sounds.starts.map(s => `**${s.label}**（${s.note}）\n\n\`\`\`text\n${code(s.text)}\n\`\`\``).join('\n\n');
  return read('hosts/sites/prompt.template.md').replace(/\{\{([^ }]+) ?([^}]*)\}\}/g, (_, what, id) => { const v = { 項目の表: () => fields(id), 波形の数: () => vectors.length, 波形の表: () => waves, 式: () => recipe(id), ひな形: () => starts }[what]; if (!v) throw new Error('指示文に知らない印があります: ' + what); return v(); });
}
function bundle(kind, out) {
  if (!SITE[kind]) throw new Error('artifact、artifact-private、sites のどれかを書いてください'); if (fs.existsSync(out) && fs.readdirSync(out).length) throw new Error(out + ' は空ではありません');
  if (kind !== 'sites') return page(kind, out);
  const site = path.join(out, 'site'); page(kind, site); fs.copyFileSync(path.join(root, 'hosts/sites/server.example.js'), path.join(site, 'server.example.js')); fs.mkdirSync(path.join(site, 'test'));
  fs.copyFileSync(path.join(root, 'test/vectors.json'), path.join(site, 'test/vectors.json')); fs.writeFileSync(path.join(site, 'test/selftest.js'), read('test/audio.js').replace("path.join(__dirname, '..', 'public')", "path.join(__dirname, '..')").replace('test/audio.js', 'test/selftest.js'));
  fs.writeFileSync(path.join(out, '指示文_Sites版_音の調整室.md'), prompt()); fs.copyFileSync(path.join(root, 'hosts/sites/README.txt'), path.join(out, 'README.txt'));
}
if (require.main === module) { const [kind, out] = process.argv.slice(2); try { if (!out) throw new Error(read('tools/bundle.js').split('\n').slice(1, 4).map(l => l.slice(3)).join('\n')); bundle(kind, out); console.log(out + ' に作りました'); } catch (e) { console.error(e.message); process.exitCode = 1; } }
module.exports = { bundle, prompt };
