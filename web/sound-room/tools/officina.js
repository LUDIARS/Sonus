// node tools/officina.js <LUDIARS/Officina のチェックアウト> … public/se.js の音が、もとの C++ (se.hpp) と同じかを比べる。
// C++20 のコンパイラが要る (CXX で変えられる)。差は最大値との比で、-60 dB 以下なら合格。正方形の板だけは、同じ高さの鳴りの並び順で少し違う。
const fs = require('fs'), os = require('os'), path = require('path'), { execFileSync } = require('child_process'), SE = require('../public/se.js');
const RENDER = String.raw`#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>

#include "se.hpp"

int main(int argc, char** argv) {  // <in.se> <seed> <out.f32>
  if (argc != 4) return 2;
  std::ifstream in(argv[1]);
  const std::string text((std::istreambuf_iterator<char>(in)), {});
  std::string why;
  const auto sound = se::parse(text, why);
  if (!why.empty()) {
    std::puts(why.c_str());
    return 1;
  }
  const auto x = se::render(sound, 48000, std::strtoull(argv[2], nullptr, 10));
  std::ofstream(argv[3], std::ios::binary).write(reinterpret_cast<const char*>(x.data()), static_cast<std::streamsize>(x.size() * 4));
  return 0;
}
`;
const from = process.argv[2]; if (!from) { console.error('Officina のチェックアウトの場所を書いてください'); process.exit(2); }
const tools = path.join(path.resolve(from), '.agents/skills/sonus-se/tools'), tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'officina-')), bin = path.join(tmp, 'render');
fs.writeFileSync(bin + '.cpp', RENDER); execFileSync(process.env.CXX || 'c++', ['-std=c++20', '-O2', '-I' + tools, bin + '.cpp', '-o', bin], { stdio: 'inherit' });
const data = JSON.parse(fs.readFileSync(path.join(__dirname, '../public/sounds.json'), 'utf8')), extra = JSON.parse(fs.readFileSync(path.join(__dirname, '../test/vectors.json'), 'utf8')).filter(v => v.text); let bad = 0;
for (const { id, text } of [...data.sets.flatMap(s => s.sounds), ...data.starts, ...extra]) for (const seed of [0, 77]) {
  const se = path.join(tmp, 'x.se'), raw = path.join(tmp, 'x.f32'); fs.writeFileSync(se, text); execFileSync(bin, [se, seed, raw], { stdio: 'inherit' });
  const b = fs.readFileSync(raw), y = new Float32Array(b.buffer.slice(b.byteOffset, b.byteOffset + b.length)), x = SE.render(SE.parse(text), 48000, seed); let most = 0, top = 0; y.forEach((v, i) => { most = Math.max(most, Math.abs(v - x[i])); top = Math.max(top, Math.abs(v)); });
  const db = most ? 20 * Math.log10(most / top) : -Infinity, ok = x.length === y.length && db < -60; if (!ok) ++bad; console.log(ok ? 'ok  ' : 'NG  ', id, seed, db === -Infinity ? '同じ' : db.toFixed(0) + ' dB');
}
fs.rmSync(tmp, { recursive: true }); process.exitCode = bad ? 1 : 0;
