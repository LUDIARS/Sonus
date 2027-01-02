'use strict';
// 効果音の数式 (.se) を読み、音にする部分。Officina の sonus-se にある tools/se.hpp を JavaScript に写したもので、
// 同じ式と同じ乱数なら同じ波形になる。画面 (se-app.js) と裏方 (se-worker.js) の両方が読む。
(function (root) {
const PI = Math.PI, SILENT = -80, MS = 0.001;

// ---------------------------------------------------------------- 項目の表: [初期値, 下限, 上限, 名前, 単位, 説明, つまみの種類]
// つまみの種類: 'log' は対数、{max} はつまみの上限だけ狭める (数字の欄では上限まで入る)
const AT = [0, 0, 20000, '始まり', 'ms', '音の頭から数えた時刻', { max: 'length' }];
const KINDS = {
  sound: { label: '音全体', keys: {
    length: [1000, 5, 20000, '長さ', 'ms', '', { max: 4000 }],
    peak: [0.7, 0.001, 1, '大きさ', '', 'いちばん大きい所の振幅。ゲームの中での音量', {}],
    seed: [1, 1, 4e9, '乱数', '', '替えると同じ音の別の鳴り方になる', { int: true, max: 99 }] } },
  tone: { label: '音', about: '高さのある音を1本', env: true, keys: {
    hz: [440, 10, 23000, '高さ', 'Hz', '', 'log'], at: AT,
    hz2: [0, 10, 23000, '行き先の高さ', 'Hz', '入れると、ここへ向かって高さが動く', 'log'], glide: [0, 0, 20000, '動く時間', 'ms', '', { max: 2000 }],
    wander: [0, 0, 200, '高さのゆらぎ', 'セント', '', { max: 60 }], flutter: [0, 0, 12, '強さのゆらぎ', 'dB', '', {}],
    rate: [8, 0.1, 100, 'ゆらぎの速さ', '回/秒', '', 'log'], phase: [0, 0, 1, '波の始まり', '周', '', {}] } },
  noise: { label: '雑音', about: '高さの範囲を決めた雑音', env: true, keys: {
    lo: [100, 20, 20000, '下の端', 'Hz', '', 'log'], hi: [8000, 30, 23000, '上の端', 'Hz', '', 'log'], at: AT,
    density: [0, 0, 48000, '粒の数', '個/秒', '0 はなめらか。150〜6000 でパチパチになる', { max: 6000, int: true }],
    flutter: [0, 0, 12, '強さのゆらぎ', 'dB', '', {}], rate: [12, 0.1, 200, 'ゆらぎの速さ', '回/秒', '', 'log'],
    group: [0, 0, 1e6, '粒の組', '番', '同じ番号の雑音は同じ粒を使う。0 は単独', { max: 15, int: true }] } },
  grains: { label: '粒', about: '小さな粒をばらばらの時刻に', keys: {
    at: AT, span: [200, 0, 20000, '散らす時間', 'ms', '', { max: 'length' }], count: [20, 1, 5000, '粒の数', '個', '', { max: 400, int: true }],
    lo: [500, 20, 20000, '下の端', 'Hz', '', 'log'], hi: [4000, 20, 20000, '上の端', 'Hz', '', 'log'],
    ring: [4, 1, 200, '粒の響き', '周', '大きいほど粒が長く鳴る', { max: 30 }], db: [-12, -80, 12, '強さ', 'dB', '', { min: -48 }],
    spread: [6, 0, 24, '強さのばらつき', 'dB', '', {}] },
    words: { shape: ['even', '散らばり方', { even: '均等', front: 'はじめに多い', bell: '真ん中に多い', rise: 'あとに多い' }] } },
  thump: { label: '空気の一押し', about: '低い「ボッ」を1回', keys: {
    at: AT, swell: [4, 0.05, 200, 'ふくらむ時間', 'ms', '長いほど低い。4 で 40 Hz、1 で 160 Hz あたり', 'log'], db: [-6, -80, 12, '強さ', 'dB', '', { min: -48 }] } },
  strike: { label: '物を叩く', about: '大きさと材質から鳴り方を計算', keys: {
    at: AT, db: [-6, -80, 12, '強さ', 'dB', '', { min: -48 }],
    length: [100, 1, 10000, '物の長さ', 'mm', '', 'log'], width: [10, 1, 10000, '物の幅', 'mm', '板のときに効く', 'log'], thick: [2, 0.02, 1000, '物の厚み', 'mm', '', 'log'],
    hz: [0, 20, 20000, '高さを合わせる', 'Hz', '入れると、いちばん低い鳴りがこの高さになる', 'log'],
    contact: [0.3, 0.01, 50, '触れる時間', 'ms', '短いほど硬く明るい', 'log'], damp: [0, 0, 1, '手で押さえる', '', '0 は鐘、0.02〜0.1 は手に持った物', { max: 0.2 }],
    hit: [0.2, 0, 1, '叩く場所', '', '端から端を 0〜1 で', {}], ear: [0.35, 0, 1, '聴く場所', '', '', {}],
    modes: [12, 1, 32, '鳴りの数', '本', '', { int: true }], count: [1, 1, 400, '叩く回数', '回', '2回以上は「続ける時間」も要る', { max: 80, int: true }],
    span: [0, 0, 20000, '続ける時間', 'ms', '', { max: 'length' }], uneven: [0.25, 0, 1, '間隔のばらつき', '', '', {}], spread: [2, 0, 24, '強さのばらつき', 'dB', '', {}] },
    words: { body: ['bar', '形', { bar: '棒', plate: '板' }], hold: ['free', '支え方 (棒)', { free: '浮いている', clamp: '片端を固定', pin: '両端で支える' }],
      solid: ['steel', '材質', { steel: '鋼', bronze: '青銅', glass: '硝子', stone: '石', wood: '木', plywood: '合板', plastic: '樹脂', paper: '紙', ice: '氷' }] } },
  room: { label: '部屋の響き', keys: {
    ms: [0, 0, 20000, '響きの長さ', 'ms', '-60 dB まで下がる時間。0 は響きなし', { max: 4000 }], db: [-14, -80, 6, '響きの強さ', 'dB', '', { min: -48 }],
    before: [12, 0, 500, '響くまでの間', 'ms', '', { max: 120 }], bright: [5000, 200, 20000, '響きの明るさ', 'Hz', '', 'log'] } },
};
const LAYERS = ['tone', 'strike', 'noise', 'grains', 'thump'];   // 1つの音は { name, sound:{}, layers:[{kind, ...}], room:{} }。時刻は ms のまま持つ

// ---------------------------------------------------------------- 乱数と小さな計算
const M64 = (1n << 64n) - 1n;
function mulhi(a, b) {
  const a0 = a & 0xffff, a1 = a >>> 16, b0 = b & 0xffff, b1 = b >>> 16, p = a0 * b0, q = a1 * b0 + (p >>> 16), r = a0 * b1 + (q & 0xffff);
  return (a1 * b1 + Math.floor(q / 65536) + Math.floor(r / 65536)) >>> 0;
}
class Random {                                   // splitmix64 を 32 ビット2つで
  constructor(seed) { const s = BigInt(seed) & M64; this.h = Number(s >> 32n); this.l = Number(s & 0xffffffffn); }
  step() {
    let l = this.l + 0x7f4a7c15, h = this.h + 0x9e3779b9; if (l >= 4294967296) { l -= 4294967296; h += 1; }
    this.l = l = l >>> 0; this.h = h = h >>> 0;
    let xl = (l ^ ((l >>> 30) | (h << 2))) >>> 0, xh = (h ^ (h >>> 30)) >>> 0;
    let zl = Math.imul(xl, 0x1ce4e5b9) >>> 0, zh = (mulhi(xl, 0x1ce4e5b9) + Math.imul(xh, 0x1ce4e5b9) + Math.imul(xl, 0xbf58476d)) >>> 0;
    xl = (zl ^ ((zl >>> 27) | (zh << 5))) >>> 0; xh = (zh ^ (zh >>> 27)) >>> 0;
    zl = Math.imul(xl, 0x133111eb) >>> 0; zh = (mulhi(xl, 0x133111eb) + Math.imul(xh, 0x133111eb) + Math.imul(xl, 0x94d049bb)) >>> 0;
    this.zl = (zl ^ ((zl >>> 31) | (zh << 1))) >>> 0; this.zh = (zh ^ (zh >>> 31)) >>> 0;
  }
  next() { this.step(); return (BigInt(this.zh) << 32n) | BigInt(this.zl); }
  unit() { this.step(); return (this.zh * 2097152 + (this.zl >>> 11)) * 1.1102230246251565e-16; }
  normal() { const u = this.unit(), v = this.unit(); return Math.sqrt(-2 * Math.log(1 - u)) * Math.cos(2 * PI * v); }   // u が先
}
const mix = (a, b) => new Random(((BigInt(a) * 0x100000001b3n) & M64) ^ BigInt(b)).next();
const gainOf = db => db <= SILENT ? 0 : Math.pow(10, db / 20);
const clamp = (v, a, b) => Math.min(b, Math.max(a, v));
// env は [秒, dB] の並び
function levelAt(env, t) {
  const n = env.length; if (!n) return 0;
  if (t < env[0][0] || t > env[n - 1][0]) return SILENT;
  for (let i = 1; i < n; ++i) {
    if (t > env[i][0]) continue;
    const a = env[i - 1], b = env[i], span = b[0] - a[0];
    return span <= 0 ? b[1] : a[1] + (b[1] - a[1]) * (t - a[0]) / span;
  }
  return env[n - 1][1];
}
class Walk {                                     // 標準偏差 1 のゆっくりした乱数
  constructor(seed, rate) { this.r = new Random(seed); this.rate = Math.max(0.01, rate); this.a = this.r.normal(); this.b = this.r.normal(); this.n = 0; }
  at(t) { while (t * this.rate >= this.n + 1) { this.a = this.b; this.b = this.r.normal(); ++this.n; } const x = t * this.rate - this.n; return this.a + (this.b - this.a) * x * x * (3 - 2 * x); }
}
class Band {                                     // lo〜hi を通す。端は4次のバターワース
  constructor(lo, hi, rate) {
    const f = (high, hz, q) => { const w = 2 * PI * clamp(hz, 1, rate * 0.49) / rate, c = Math.cos(w), al = Math.sin(w) / (2 * q), a0 = 1 + al; const b1 = high ? -(1 + c) / a0 : (1 - c) / a0, b0 = high ? (1 + c) / 2 / a0 : (1 - c) / 2 / a0; return [b0, b1, b0, -2 * c / a0, (1 - al) / a0]; };
    this.k = new Float64Array([...f(true, lo, 0.541), ...f(true, lo, 1.307), ...f(false, hi, 0.541), ...f(false, hi, 1.307)]); this.z = new Float64Array(8);
  }
  run(x) {
    const k = this.k, z = this.z;
    for (let i = 0, j = 0; i < 8; i += 2, j += 5) { const y = k[j] * x + z[i]; z[i] = k[j + 1] * x - k[j + 3] * y + z[i + 1]; z[i + 1] = k[j + 2] * x - k[j + 4] * y; x = y; }
    return x;
  }
  static rms(lo, hi, rate) { const b = new Band(lo, hi, rate), n = Math.trunc(Math.min(rate, 12 * rate / Math.max(20, lo))); let sum = 0; for (let i = 0; i < n; ++i) { const y = b.run(i ? 0 : 1); sum += y * y; } return Math.sqrt(Math.max(1e-20, sum)); }
}

// ---------------------------------------------------------------- 部品ごとの音。引数の時刻は秒
const SOLIDS = { steel: [200e9, 7850, .29, .0006], bronze: [105e9, 8800, .34, .0005], glass: [70e9, 2500, .22, .002], stone: [50e9, 2600, .25, .008], wood: [10e9, 650, .33, .018],
  plywood: [9e9, 600, .30, .025], plastic: [2.5e9, 1150, .40, .05], paper: [3e9, 750, .30, .08], ice: [9e9, 917, .33, .006] };   // ヤング率、密度、ポアソン比、損失
function tonesOf(s, rate, seed) {                // 棒と板の鳴りを音の並びに直す
  s = { ...s }; const random = new Random(seed), out = [], modes = [];
  s.hit = clamp(s.hit + 0.015 * random.normal(), 0, 1); s.db += 0.5 * random.normal();
  const [young, density, poisson, loss] = SOLIDS[s.solid], c = Math.sqrt(young / density), sin = Math.sin, sq = x => x * x; let first = 0;
  if (s.body === 'plate') {
    const d = Math.sqrt(young * s.thick * s.thick / (12 * density * (1 - poisson * poisson)));
    for (let i = 1; i <= 8; ++i) for (let j = 1; j <= 8; ++j) modes.push({ hz: PI / 2 * d * (i * i / sq(s.length) + j * j / sq(s.width)), w: sin(i * PI * s.hit) * sin(j * PI * (s.hit + .07)) * sin(i * PI * s.ear) * sin(j * PI * (s.ear + .11)) });
    first = PI / 2 * d * (1 / sq(s.length) + 1 / sq(s.width));
  } else for (let n = 1; n <= 10; ++n) {
    const cl = s.hold === 'clamp', pin = s.hold === 'pin'; let k = n * PI, sg = 1;
    if (cl) k = n === 1 ? 1.87510 : n === 2 ? 4.69409 : (n - .5) * PI;
    if (!cl && !pin) k = n === 1 ? 4.73004 : (n + .5) * PI;
    if (cl) sg = (Math.cosh(k) + Math.cos(k)) / (Math.sinh(k) + sin(k));
    if (!cl && !pin) sg = (Math.cosh(k) - Math.cos(k)) / (Math.sinh(k) - sin(k));
    const shape = x => {
      const a = k * x; if (pin) return sin(a);
      if (k > 20) { const far = (Math.cos(k) - sin(k)) * Math.exp(a - k); return cl ? Math.exp(-a) - Math.cos(a) + sin(a) - far : Math.exp(-a) + Math.cos(a) - sin(a) + far; }
      return cl ? Math.cosh(a) - Math.cos(a) - sg * (Math.sinh(a) - sin(a)) : Math.cosh(a) + Math.cos(a) - sg * (Math.sinh(a) + sin(a));
    };
    const hz = k * k / (2 * PI * s.length * s.length) * s.thick / Math.sqrt(12) * c;
    if (n === 1) first = hz;
    modes.push({ hz, w: shape(s.hit) * shape(s.ear) });
  }
  const tune = s.hz > 0 && first > 0 ? s.hz / first : 1; let top = 0;
  modes.sort((a, b) => a.hz - b.hz);
  for (const m of modes) {
    m.hz *= tune; const x = 2 * m.hz * s.contact, below = 1 - x * x;
    m.w *= Math.abs(below) < 1e-3 ? PI / 4 : Math.cos(PI * x / 2) / below;
    if (m.hz < 25 || m.hz > rate * .45) m.w = 0;
    top = Math.max(top, Math.abs(m.w));
  }
  if (top <= 0) return out;
  const rise = clamp(s.contact, .0002, .003); let left = s.modes;
  for (const m of modes) {
    const share = Math.abs(m.w) / top; if (share < .003 || left-- <= 0) continue;
    const sec = 1 / (PI * m.hz * (loss + s.damp)), db = s.db + 20 * Math.log10(share), fall = Math.min(60, db - SILENT);
    out.push({ at: s.at, hz: m.hz * Math.pow(2, random.normal() * 3 / 1200), hz2: 0, glide: 0, wander: 0, flutter: 0, rate: 8, phase: m.w < 0 ? .5 : 0, env: [[0, db - 60], [rise, db], [rise + sec * fall / 8.686, db - fall]] });
  }
  return out;
}
function along(env, at, rate, frames, fn) {      // 包絡の中の標本ごとに fn(位置, 倍率)
  if (!env.length) return;
  const first = Math.ceil(Math.max(0, at + env[0][0]) * rate), last = Math.min(Math.floor((at + env[env.length - 1][0]) * rate), frames - 1), STEP = 32;
  for (let b = first; b <= last; b += STEP) {
    const t0 = b / rate - at, t1 = (b + STEP) / rate - at; let knot = false;
    for (const p of env) if (p[0] > t0 && p[0] <= t1) { knot = true; break; }
    const a = levelAt(env, t0), z = knot ? a : levelAt(env, t1), k = Math.pow(10, (z - a) / 20 / STEP); let g = Math.pow(10, a / 20);
    for (let i = b; i < b + STEP && i <= last; ++i) { fn(i, knot ? Math.pow(10, levelAt(env, i / rate - at) / 20) : g); g *= k; }
  }
}
function addTone(out, t, rate, seed) {
  if (t.hz <= 0 || t.hz >= rate * .5) return;
  const pitch = new Walk(mix(seed, 1), t.rate), level = new Walk(mix(seed, 2), t.rate); let phase = t.phase, step = 0, wobble = 1, n = 0;
  along(t.env, t.at, rate, out.length, (i, g) => {
    if (n % 32 === 0) {
      const s = n / rate; let hz = t.hz;
      if (t.hz2 > 0) hz *= Math.pow(t.hz2 / t.hz, t.glide > 0 ? Math.min(1, s / t.glide) : 1);
      if (t.wander > 0) hz *= Math.pow(2, t.wander * pitch.at(s) / 1200);
      step = hz < rate * .5 ? hz / rate : 0;
      if (t.flutter > 0) wobble = Math.pow(10, t.flutter * level.at(s) / 20);
    }
    if (step > 0) out[i] += g * wobble * Math.sin(2 * PI * phase);
    phase += step; phase -= Math.floor(phase); ++n;
  });
}
function addNoise(out, e, rate, seed, own) {
  const hi = Math.min(e.hi, rate * .47); if (!e.env.length || e.lo >= hi) return;
  const random = new Random(e.group > 0 ? mix(seed, 100 + e.group) : own), level = new Walk(mix(seed, 7 + Math.trunc(e.lo)), e.rate), band = new Band(e.lo, hi, rate), unit = 1 / Band.rms(e.lo, hi, rate);
  const chance = e.density > 0 ? Math.min(1, e.density / rate) : 1, size = chance < 1 ? 1 / Math.sqrt(chance) : Math.sqrt(3);
  const source = () => { const u = random.unit(); return chance >= 1 ? size * (2 * u - 1) : u >= chance ? 0 : u < chance * .5 ? size : -size; };
  if (chance >= 1) for (let i = 0, n = Math.trunc(Math.min(rate * .05, 3 * rate / e.lo)); i < n; ++i) band.run(source());
  let wobble = 1, n = 0;
  along(e.env, e.at, rate, out.length, (i, g) => {
    if (e.flutter > 0 && n % 32 === 0) wobble = Math.pow(10, e.flutter * level.at(n / rate) / 20);
    out[i] += chance < 1 ? band.run(source() * g * wobble) * unit : band.run(source()) * unit * g * wobble; ++n;
  });
}
function addGrains(out, e, rate, seed) {
  const random = new Random(seed);
  for (let k = 0; k < e.count; ++k) {
    let u = random.unit();
    if (e.shape === 'front') u *= u;
    if (e.shape === 'rise') u = 1 - (1 - u) * (1 - u) * .9 - .1 * (1 - u);
    if (e.shape === 'bell') u = .5 * (u + random.unit());
    const hz = e.lo * Math.pow(Math.max(1, e.hi / e.lo), random.unit()); let g = gainOf(e.db + e.spread * random.normal()); g *= random.unit() < .5 ? -1 : 1;
    const fade = Math.max(1, e.ring) / hz, from = Math.trunc(Math.max(0, e.at + e.span * u) * rate), n = Math.trunc(7 * fade * rate);
    for (let i = 0; i < n && from + i < out.length; ++i) { const t = i / rate; out[from + i] += g * Math.exp(-t / fade) * Math.sin(2 * PI * hz * t); }
  }
}
function addThump(out, e, rate) {
  const g = gainOf(e.db), swell = Math.max(.00005, e.swell), from = Math.trunc(Math.max(0, e.at) * rate);
  for (let i = from; i < out.length; ++i) { const x = (i - from) / rate / swell; if (x > 30) break; out[i] += g * Math.min(1, x * swell / .0003) * (1 - x) * Math.exp(-x); }
}
function addRoom(out, r, rate) {                 // 8本の遅れを Householder でつなぐ
  if (r.ms <= 0) return;
  const DELAY = [29.7, 34.1, 37.9, 41.3, 47.9, 53.3, 59.7, 67.1], line = DELAY.map(d => new Float64Array(Math.trunc(d * .001 * rate))), keep = DELAY.map(d => Math.pow(10, -3 * d * .001 / r.ms));
  const at = new Int32Array(8), low = new Float64Array(8), y = new Float64Array(8), soft = 1 - Math.exp(-2 * PI * r.bright / rate), g = gainOf(r.db), before = Math.trunc(r.before * rate), dry = Float64Array.from(out);
  for (let i = before; i < out.length; ++i) {
    let sum = 0;
    for (let k = 0; k < 8; ++k) sum += y[k] = line[k][at[k]];
    for (let k = 0; k < 8; ++k) { low[k] += soft * ((y[k] - .25 * sum) - low[k]); line[k][at[k]] = dry[i - before] + keep[k] * low[k]; at[k] = (at[k] + 1) % line[k].length; }
    out[i] += g * (y[0] - y[1] + y[2] - y[3] + y[4] - y[5] + y[6] - y[7]) * .6;
  }
}

// ---------------------------------------------------------------- 1つの音
const TIMES = { sound: ['length'], tone: ['at', 'glide'], noise: ['at'], grains: ['at', 'span'], thump: ['at', 'swell'], strike: ['at', 'length', 'width', 'thick', 'contact', 'span'], room: ['ms', 'before'] };
function seconds(kind, e) {                      // ms (と mm) を秒 (と m) に。書いていない項目は初期値
  const d = KINDS[kind], o = {};
  for (const k in d.keys) o[k] = e[k] ?? d.keys[k][0];
  for (const k in d.words) o[k] = e[k] ?? d.words[k][0];
  for (const k of TIMES[kind]) o[k] *= MS;
  if (d.env) o.env = (e.env || []).map(p => [p[0] * MS, p[1]]);
  return o;
}
const cache = new Map(); let held = 0;            // 部品ごとの波形。1つ動かしても、ほかの部品は作り直さない
function part(key, frames, make) {
  let x = cache.get(key);
  if (x) { cache.delete(key); cache.set(key, x); return x; }
  x = new Float64Array(frames); make(x); cache.set(key, x); held += frames;
  for (const [k, v] of cache) { if (held <= 5e6 || k === key) break; cache.delete(k); held -= v.length; }
  return x;
}
// 部品の波形を1つずつ fn(波形, 部品) に渡す。番号は off の部品も数えるので、消してもほかの部品の乱数は変わらない。
function eachPart(s, rate, seed, fn) {
  const whole = seconds('sound', s.sound), base = BigInt(Math.trunc(seed || whole.seed)), frames = Math.trunc(Math.max(0, whole.length) * rate), count = { tone: 10000, strike: 20000, noise: 30000, grains: 40000, thump: 0 };
  for (const kind of LAYERS) for (const e of s.layers) {
    if (e.kind !== kind) continue;
    const own = mix(base, count[kind]++), { off, ...bare } = e;
    fn(() => part([rate, frames, base, own, JSON.stringify(bare)].join(), frames, y => {
      const v = seconds(kind, e);
      if (kind === 'tone') addTone(y, v, rate, own);
      if (kind === 'noise') addNoise(y, v, rate, mix(base, 50), own);
      if (kind === 'grains') addGrains(y, v, rate, own);
      if (kind === 'thump') addThump(y, v, rate);
      if (kind === 'strike') {
        const random = new Random(mix(own, 1)), gap = v.span / Math.max(1, v.count);
        for (let i = 0; i < v.count; ++i) {
          const one = { ...v }; if (i > 0) one.at = Math.max(0, v.at + gap * (i + v.uneven * clamp(random.normal(), -2, 2)));
          if (v.count > 1) one.db += v.spread * random.normal();
          const stroke = mix(own, 100 + i); let m = 1;
          for (const t of tonesOf(one, rate, stroke)) addTone(y, t, rate, mix(stroke, m++));
        }
      }
    }), e);
  }
}
// 部品を足しただけの波形。all なら off の部品も足す。
function renderRaw(s, rate = 48000, seed = 0, all = false) {
  const out = new Float64Array(Math.trunc(Math.max(0, seconds('sound', s.sound).length) * rate));
  eachPart(s, rate, seed, (make, e) => { if (e.off && !all) return; const x = make(); for (let i = 0; i < out.length; ++i) out[i] += x[i]; });
  if (s.room && s.room.ms > 0) addRoom(out, seconds('room', s.room), rate);
  return out;
}
// 画面のための部品ごとの大きさ。横 width 列、いちばん大きい部品を 255 として 60 dB の幅。s.layers と同じ順。
function shapes(s, width, rate = 48000) {
  const tops = new Map(); let most = 1e-9;
  eachPart(s, rate, 0, (make, e) => { const x = make(), t = new Float64Array(width), per = x.length / width; for (let c = 0; c < width; ++c) { let m = 0; for (let i = Math.trunc(c * per); i < (c + 1) * per && i < x.length; ++i) { const v = Math.abs(x[i]); if (v > m) m = v; } t[c] = m; if (m > most) most = m; } tops.set(e, t); });
  return s.layers.map(e => Uint8Array.from(tops.get(e), v => 255 * clamp(1 + 20 * Math.log10(v / most + 1e-9) / 60, 0, 1)));
}
const topOf = x => { let t = 0; for (let i = 0; i < x.length; ++i) { const v = Math.abs(x[i]); if (v > t) t = v; } return t; };
// 仕上がりの波形。レシピ自身の乱数で peak に届き、ほかの乱数でも同じ倍率を使う。
function render(s, rate = 48000, seed = 0) {
  const w = seconds('sound', s.sound), muted = s.layers.some(e => e.off), raw = renderRaw(s, rate, seed), full = muted ? renderRaw(s, rate, seed, true) : raw;
  const own = !seed || seed === w.seed ? topOf(full) : topOf(renderRaw(s, rate, 0, true)), top = Math.max(own, topOf(full) * w.peak), fade = Math.min(raw.length, Math.trunc(.003 * rate)), out = new Float32Array(raw.length);
  for (let i = 0; i < fade; ++i) raw[raw.length - 1 - i] *= i / fade;
  if (top > 0 && isFinite(top)) for (let i = 0; i < raw.length; ++i) out[i] = raw[i] * w.peak / top;
  return out;
}

// ---------------------------------------------------------------- 文字と行き来する
function number(t) {                             // 小数だけ。1e3 や 0x は受け取らない
  const minus = t[0] === '-'; if (minus || t[0] === '+') t = t.slice(1);
  if (!/^(\d+\.?\d*|\.\d+)$/.test(t) || t.replace('.', '').length > 18) return NaN;
  return minus ? -t : +t;
}
function parse(text) {                           // 分からない言葉は読み飛ばさず、行の番号を付けて断る
  const s = { name: '', sound: {}, layers: [], room: {} }; let row = 0, named = false, work = 0;
  const stop = why => { throw new Error(`${row}行目: ${why}`); };
  for (const full of text.split('\n')) {
    ++row; const words = full.split('#')[0].split(/[ \t\r]+/).filter(Boolean); if (!words.length) continue;
    const kind = words.shift(), d = KINDS[kind], f = new Map();
    if (kind === 'sound') { if (!words[0] || words[0].includes('=')) stop('sound の後ろに名前が要ります'); if (named) stop('sound は1つだけです'); s.name = words.shift(); named = true; } else if (!named) stop('最初の行は「sound 名前」です');
    for (const w of words) { const i = w.indexOf('='); if (i < 0 || f.has(w.slice(0, i))) stop(`「項目=値」の形でないか、2度書いています: ${w}`); f.set(w.slice(0, i), w.slice(i + 1)); }
    if (!d) stop(`知らない部品です: ${kind}`);
    const e = {};
    for (const [k, v] of f) {
      if (d.keys[k]) { const n = number(v), [, lo, hi, label] = d.keys[k]; if (!(n >= lo && n <= hi)) stop(`${k} (${label}) は ${lo} から ${hi} の数です`); e[k] = d.keys[k][6].int ? Math.trunc(n) : n; }
      else if (d.words?.[k]) { if (!d.words[k][2][v]) stop(`${k} に ${v} は使えません`); e[k] = v; }
      else if (k === 'env' && d.env) { let last = 0; e.env = v.split(',').map(p => { const q = p.split(':'), t = number(q[0] || ''), db = number(q[1] || ''); if (q.length !== 2 || !(t >= last && t <= 20000) || !(db >= -200 && db <= 40)) stop('env は 0:-60,2:0,300:-60 のように、時刻の順に「ms:dB」を並べます'); last = t; return [t, db]; }); }
      else stop(`${kind} に ${k} という項目はありません`);
    }
    if (d.env && !e.env) stop('env が要ります');
    const v = seconds(kind, e);
    if (kind === 'noise' && v.hi <= v.lo) stop('hi は lo より上にします');
    if (kind === 'grains') { if (v.hi < v.lo) stop('hi を lo より下にはできません'); work += v.count * Math.min(20, 7 * v.ring / Math.sqrt(v.lo * v.hi)); }
    if (kind === 'strike') { if (v.count > 1 && v.span <= 0) stop('2回以上叩くときは span (続ける時間) が要ります'); work += v.count * v.modes * seconds('sound', s.sound).length; }
    if (kind === 'room' && e.ms === undefined) stop('room には ms が要ります');
    if (work > 2500) stop('計算が多すぎます。粒か叩く回数、響き、鳴りの数を減らしてください');
    if (kind === 'sound') s.sound = e; else if (kind === 'room') s.room = e; else s.layers.push({ kind, ...e });
  }
  if (!named) { row = Math.max(1, row); stop('音がありません'); }
  return s;
}
const plain = (v, digits = 4) => { const t = (+v).toFixed(digits); return t.includes('.') ? t.replace(/\.?0+$/, '').replace(/^-0$/, '0') : t; };
const line = (kind, e) => {
  const d = KINDS[kind], o = [];
  for (const k in d.words) if (e[k] !== undefined && e[k] !== d.words[k][0]) o.push(`${k}=${e[k]}`);
  for (const k in d.keys) if (e[k] !== undefined && (e[k] !== d.keys[k][0] || (kind === 'room' && k === 'ms'))) o.push(`${k}=${plain(e[k])}`);
  if (d.env) o.push('env=' + e.env.map(p => plain(p[0], 1) + ':' + plain(p[1], 1)).join(','));
  return [kind, ...o].join(' ');
};
const format = s => [[`sound ${s.name}`, ...Object.keys(KINDS.sound.keys).filter(k => s.sound[k] !== undefined).map(k => `${k}=${plain(s.sound[k])}`)].join(' '), ...s.layers.map(e => line(e.kind, e)), ...(s.room?.ms > 0 ? [line('room', s.room)] : [])].join('\n') + '\n';

// ゲームに入れる音の決まり。問題の並びを返し、空なら合格。
function check(s, bytes, rate = 48000) {
  const wrong = [], w = seconds('sound', s.sound), full = { ...s, layers: s.layers.map(({ off, ...e }) => e) };
  for (const seed of [0, w.seed + 1, w.seed + 2, w.seed + 3]) {
    const which = seed ? ` (乱数 ${seed})` : '', raw = renderRaw(full, rate, seed), x = render(full, rate, seed), top = topOf(raw);
    if (!raw.every(isFinite)) wrong.push('計算できない値があります' + which);
    if (top <= 1e-6) { wrong.push('音が出ていません' + which); continue; }
    for (let i = 0, quiet = 48; i < x.length; ++i) {
      if (quiet >= 48 && Math.max(Math.abs(x[i]), i + 1 < x.length ? Math.abs(x[i + 1]) : 0) > .35 * w.peak) { wrong.push(`${Math.trunc(i / 48)} ms で急に鳴り出し、プチッと聞こえます。包絡を -60 dB から 1 ms かけて上げてください` + which); break; }
      quiet = Math.abs(x[i]) < .003 * w.peak ? quiet + 1 : 0;
    }
    let late = 0; for (let i = raw.length - Math.min(480, Math.trunc(raw.length / 8)); i < raw.length; ++i) late = Math.max(late, Math.abs(raw[i]) / top);
    if (late > .03) wrong.push('終わりでまだ鳴っています。長さを延ばすか、早く消してください' + which);
  }
  if (bytes > 10000) wrong.push('式が 10,000 バイトを超えています');
  return wrong;
}

// ---------------------------------------------------------------- WAV
function wav(x, rate = 48000) {                  // 24 ビット、1チャンネル
  const n = x.length * 3, b = new Uint8Array(44 + n + (n & 1)), v = new DataView(b.buffer), put = (at, t) => { for (let i = 0; i < 4; ++i) b[at + i] = t.charCodeAt(i); };
  put(0, 'RIFF'); v.setUint32(4, 36 + n + (n & 1), true); put(8, 'WAVE'); put(12, 'fmt '); v.setUint32(16, 16, true); v.setUint16(20, 1, true); v.setUint16(22, 1, true);
  v.setUint32(24, rate, true); v.setUint32(28, rate * 3, true); v.setUint16(32, 3, true); v.setUint16(34, 24, true); put(36, 'data'); v.setUint32(40, n, true);
  for (let i = 0, p = 44; i < x.length; ++i) { const a = clamp(x[i], -1, 1) * 8388607, s = a < 0 ? -Math.round(-a) : Math.round(a); b[p++] = s & 255; b[p++] = s >> 8 & 255; b[p++] = s >> 16 & 255; }
  return b;
}
function at48k(x, rate) {
  if (rate === 48000) return x;
  const step = rate / 48000, cut = Math.min(1, 1 / step) * .96, out = new Float64Array(Math.trunc(x.length / step)), reach = Math.ceil(24 / cut);
  for (let i = 0; i < out.length; ++i) {
    const at = i * step, mid = Math.trunc(at); let sum = 0;
    for (let k = Math.max(0, mid - reach); k <= Math.min(x.length - 1, mid + reach); ++k) { const d = at - k, a = PI * d * cut, w = .5 + .5 * Math.cos(PI * clamp(d / reach, -1, 1)); sum += x[k] * w * cut * (Math.abs(a) < 1e-9 ? 1 : Math.sin(a) / a); }
    out[i] = sum;
  }
  return out;
}
function readWav(buffer) {                       // 16・24・32 ビットか 32 ビット小数。1チャンネル 48 kHz に直す
  const v = new DataView(buffer), name = at => String.fromCharCode(v.getUint8(at), v.getUint8(at + 1), v.getUint8(at + 2), v.getUint8(at + 3));
  if (v.byteLength < 44 || name(0) !== 'RIFF' || name(8) !== 'WAVE') throw new Error('WAV ファイルではありません');
  let kind = 0, channels = 0, rate = 0, bits = 0;
  for (let at = 12; at + 8 <= v.byteLength;) {
    const size = v.getUint32(at + 4, true), body = at + 8, id = name(at);
    if (id === 'fmt ' && body + 16 <= v.byteLength) { kind = v.getUint16(body, true); channels = v.getUint16(body + 2, true); rate = v.getUint32(body + 4, true); bits = v.getUint16(body + 14, true); if (kind === 0xfffe && body + 26 <= v.byteLength) kind = v.getUint16(body + 24, true); }
    else if (id === 'data') {
      const bytes = bits / 8, frame = bytes * channels;
      if (!((kind === 1 && [16, 24, 32].includes(bits)) || (kind === 3 && bits === 32)) || !frame || rate < 8000) throw new Error('この WAV の形式は読めません。16・24・32 ビットの PCM か、32 ビット小数にしてください');
      const x = new Float64Array(Math.trunc(Math.min(size, v.byteLength - body) / frame));
      for (let i = 0; i < x.length; ++i) for (let c = 0; c < channels; ++c) {
        const p = body + i * frame + c * bytes, a = kind === 3 ? v.getFloat32(p, true) : bits === 16 ? v.getInt16(p, true) / 32768 : bits === 24 ? ((v.getUint8(p) << 8 | v.getUint8(p + 1) << 16 | v.getUint8(p + 2) << 24) / 2147483648) : v.getInt32(p, true) / 2147483648;
        x[i] += (isFinite(a) ? a : 0) / channels;
      }
      if (!x.length) throw new Error('空の WAV です');
      return at48k(x, rate);
    }
    at = body + size + (size & 1);
  }
  throw new Error('WAV の中に音がありません');
}

const SE = { KINDS, LAYERS, Random, Band, mix, gainOf, levelAt, clamp, plain, seconds, renderRaw, render, shapes, parse, format, line, check, wav, readWav, at48k, topOf };
root.SE = SE; if (typeof module !== 'undefined') module.exports = SE;
})(typeof self !== 'undefined' ? self : globalThis);
