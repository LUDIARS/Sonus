// 楽譜データ (snd_score) を、編集できる形に開き、同じ中身に戻す。MIDI への書き出しもする。
// Sonus の music/src/score/{score_coder.hpp, score_format.cpp} の計算の写し。あちらを変えたら、ここも合わせる。
// 整数だけの計算なので、開いて戻すと1バイトも変わらない (test/songs.js で確かめている)。
const FIELD = { Header: 0, Text: 1, Delta: 2, DeltaHigh: 3, Key: 4, Velocity: 5, Length: 6, LengthHigh: 7, ControlKind: 8, ControlValue: 9, ControlHigh: 10 };
const STEP = [2, 10, 20, 40], VELOCITY = [1, 2, 4, 8], HEADER = 32, WHOLE = 3840, BEAT = 960, MAX_TICK = 0x0fffffff;
const CONTROLS = ['modulation', 'volume', 'expression', 'brightness', 'bend', 'program'], BEND = 4, BEND_CENTRE = 1200;

const SQUASH = [1, 2, 3, 6, 10, 16, 27, 45, 73, 120, 194, 310, 488, 747, 1101, 1546, 2047, 2549, 2994, 3348, 3607, 3785, 3901, 3975, 4024, 4050, 4068, 4079, 4085, 4089, 4092, 4093, 4094];
const squash = x => { if (x > 2047) return 4095; if (x < -2047) return 1; const w = x & 127, i = (x >> 7) + 16; return (SQUASH[i] * (128 - w) + SQUASH[i + 1] * w + 64) >> 7; };
const STRETCH = new Int16Array(4096); { let next = 0; for (let x = -2047; x <= 2047; ++x) for (const v = squash(x); next <= v;) STRETCH[next++] = x; while (next < 4096) STRETCH[next++] = 2047; }
const TRUST = [0, 14, 20, 24, 27, 29, 31, 32];
const hash = (f, n, a, b) => { let h = Math.imul(f * 16 + n, 0x9e3779b1); h = Math.imul(h ^ a, 0x85ebca6b); h ^= h >>> 15; h = Math.imul(h ^ b, 0xc2b2ae35); return (h ^ (h >>> 13)) >>> 0; };

class Predictor {
  constructor() {
    this.table = Array.from({ length: 8 }, () => new Uint32Array(1 << 15).fill(0x80000000)); this.repeat = new Uint32Array(32 * 11).fill(0x80000000);
    this.weights = Array.from({ length: 11 }, () => new Int32Array(9).fill(Math.trunc(65536 * 3 / 10)));
    this.history = new Uint8Array(65536); this.heads = new Uint32Array(4096); this.last = Array.from({ length: 11 }, () => [0, 0, 0]);
    this.size = this.match = this.length = 0; this.base = new Uint32Array(8); this.cell = new Array(9); this.input = new Int32Array(9);
  }
  past(n) { return this.size >= n ? this.history[(this.size - n) & 65535] : 0; }
  begin(field, aux) {
    this.field = field; this.partial = 1;
    const f = field + 1, [a, b, c] = this.last[field], h1 = this.past(1), h2 = this.past(2), h3 = this.past(3), h4 = this.past(4);
    this.base.set([hash(f, 0, 0, 0), hash(f, 1, a, 0), hash(f, 2, a | b << 8, 0), hash(f, 3, a | b << 8 | c << 16, 0), hash(f, 4, h1 | h2 << 8, 0), hash(f, 5, h1 | h2 << 8 | h3 << 16 | h4 << 24, 0), hash(f, 6, aux, 0), hash(f, 7, aux, a | h1 << 8)]);
    this.expected = this.length > 0 ? 0x100 | this.history[this.match & 65535] : 0;
  }
  trust(cell) { const n = cell & 1023; return Math.trunc(STRETCH[cell >>> 20] * TRUST[Math.min(n, 7)] / 24); }
  probability() {
    const spread = Math.imul(this.partial, 0x9e3779b1); let sum = 0;
    for (let i = 0; i < 8; ++i) { this.cell[i] = ((this.base[i] + spread) >>> 0) >>> 17; this.input[i] = this.trust(this.table[i][this.cell[i]]); }
    this.cell[8] = -1; this.input[8] = 0;
    if (this.expected) {
      const done = 31 - Math.clz32(this.partial);
      if (this.expected >> (8 - done) === this.partial) { this.bit = this.expected >> (7 - done) & 1; this.cell[8] = Math.min(this.length, 31) * 11 + this.field; const x = this.trust(this.repeat[this.cell[8]]); this.input[8] = this.bit ? x : -x; }
    }
    for (let i = 0; i < 9; ++i) sum += this.input[i] * this.weights[this.field][i];
    this.mixed = squash(Math.floor(sum / 65536)); return Math.min(65488, Math.max(48, this.mixed << 4));
  }
  update(bit) {
    const error = (bit << 12) - this.mixed, w = this.weights[this.field];
    for (let i = 0; i < 9; ++i) { w[i] += Math.floor((this.input[i] * error * 14 + 32768) / 65536); if (this.cell[i] >= 0) this.learn(i < 8 ? this.table[i] : this.repeat, this.cell[i], i < 8 ? bit : +(bit === this.bit)); }
    this.partial = this.partial << 1 | bit;
  }
  learn(t, k, bit) { const n = t[k] & 1023, p = t[k] >>> 10; t[k] = ((p + Math.trunc(((bit ? (1 << 22) - 1 : 0) - p) * 2 / (2 * n + 3))) << 10 | (n < 60 ? n + 1 : n)) >>> 0; }
  end() {
    const byte = this.partial & 255, l = this.last[this.field]; l.pop(); l.unshift(byte);
    if (this.length > 0 && this.history[this.match & 65535] === byte) { ++this.match; if (this.length < 65535) ++this.length; } else this.length = 0;
    this.history[this.size & 65535] = byte; ++this.size;
    if (this.size < 5) return;
    let h = 0; for (let i = 1; i <= 5; ++i) h = Math.imul(h + this.past(i) + 1, 0x2f0b4c47);
    const slot = h >>> 20, head = this.heads[slot];
    if (this.length === 0 && head) { this.match = head; let n = 0; while (n < 31 && n < head && this.past(n + 1) === this.history[(head - 1 - n) & 65535]) ++n; this.length = n; }
    this.heads[slot] = this.size;
  }
}
const split = (low, high, p) => low + Math.floor((high - low) * p / 65536);
class Coder {                                    // input があれば読み、無ければ書く
  constructor(input) { this.p = new Predictor(); this.low = 0; this.high = 0xffffffff; this.out = []; this.in = input; this.at = 0; this.code = 0; if (input) for (let i = 0; i < 4; ++i) this.code = (this.code << 8 | this.next()) >>> 0; }
  next() { return this.in[this.at++] ?? 0; }
  byte(field, aux, value) {
    this.p.begin(field, aux); let v = 0;
    for (let k = 7; k >= 0; --k) {
      const mid = split(this.low, this.high, this.p.probability()), bit = this.in ? +(this.code <= mid) : value >> k & 1;
      if (bit) this.high = mid; else this.low = mid + 1;
      this.p.update(bit); v = v << 1 | bit;
      while (((this.low ^ this.high) >>> 24) === 0) { if (this.in) this.code = (this.code << 8 | this.next()) >>> 0; else this.out.push(this.high >>> 24); this.low = (this.low << 8) >>> 0; this.high = (this.high << 8 | 255) >>> 0; }
    }
    this.p.end(); return v;
  }
  finish() { for (let keep = 0; keep <= 4; ++keep) { const mask = keep === 0 ? 0 : keep === 4 ? 0xffffffff : ~(0xffffffff >>> (8 * keep)) >>> 0, v = (this.high & mask) >>> 0; if (v < this.low) continue; for (let i = 0; i < keep; ++i) this.out.push(v >>> (24 - 8 * i) & 255); return; } }
}

// 読むときも書くときも同じ順に通る。読むときは s に値が入っていく。
function walk(c, s, counts, step, loud) {
  const H = FIELD.Header, fail = why => { throw new Error('楽譜データが正しくありません: ' + why); };
  const wide = (v, n) => { let r = 0; for (let i = 0; i < n; ++i) r |= c.byte(H, 8 + i, v >> 8 * i & 255) << 8 * i; return r; };
  const count = (v, first, more, aux) => {
    const b = c.byte(first, aux, v < 240 ? v : 240 + (v - 240 & 15)); if (b < 240) return b;
    let rest = v < 240 ? 0 : v - 240 >> 4, high = 0;
    for (let shift = 0; shift < 28; shift += 7) { const g = c.byte(more, shift, rest & 127 | (rest > 127 ? 128 : 0)); high |= (g & 127) << shift; rest >>= 7; if (g < 128) break; }
    return b + high * 16;
  };
  const tick = (t, before, aux) => before + count((t - before) / step, FIELD.Delta, FIELD.DeltaHigh, aux) * step;
  const list = (name, n) => s[name] ??= Array.from({ length: n }, () => ({}));
  s.room ??= {};
  [['width_m', 4], ['depth_m', 4], ['height_m', 4], ['rt60_low_s', 20], ['rt60_mid_s', 20], ['rt60_high_s', 20], ['early_gain', 100], ['late_gain', 100]].forEach(([k, n], i) => { s.room[k] = c.byte(H, 16 + i, Math.round((s.room[k] ?? 0) * n)) / n; });
  let before = 0; for (const t of list('tempos', counts.tempos)) { t.tick = before = tick(t.tick, before, 0); t.us_per_beat = wide(t.us_per_beat, 3); }
  before = 0; for (const g of list('signatures', counts.signatures)) { g.tick = before = tick(g.tick, before, 0); g.beats = c.byte(H, 1, g.beats); g.unit = c.byte(H, 2, g.unit); }
  for (const p of list('parts', counts.parts)) {
    const name = Buffer.from(p.name ?? '', 'utf8'), read = []; if (name.length > 31) fail('パートの名前が長すぎます');
    for (let n = 0; n < 31; ++n) { const ch = c.byte(FIELD.Text, n, name[n] ?? 0); if (!ch) break; read.push(ch); }
    p.name = Buffer.from(read).toString('utf8'); const flags = c.byte(H, 32, (p.drums ? 1 : 0) | (p.initial ? 2 : 0)); p.drums = !!(flags & 1); p.initial = !!(flags & 2);
    ['program', 'volume', 'pan', 'reverb'].forEach((k, i) => { p[k] = c.byte(H, 33 + i, p[k]); });
    const notes = wide(p.notes?.length, 2), controls = wide(p.controls?.length, 2); p.notes ??= Array.from({ length: notes }, () => []); p.controls ??= Array.from({ length: controls }, () => []);
  }
  for (const p of s.parts) {
    const place = t => Math.floor(t % WHOLE / 60) + (p.drums ? 64 : 0); before = 0;
    for (const n of p.notes) {                   // [始まり, 長さ, 鍵, 強さ]
      const t = tick(n[0], before, place(before)), at = place(t), key = c.byte(FIELD.Key, at, n[2]), v = c.byte(FIELD.Velocity, at, Math.floor(n[3] / loud)), length = count(n[1] / step, FIELD.Length, FIELD.LengthHigh, p.drums ? key + 256 : at) * step;
      n.splice(0, 4, t, length, key, v * loud + (loud >> 1)); before = t; if (key > 127 || !length || t > MAX_TICK || !n[3]) fail('音符');
    }
    before = 0;
    for (const e of p.controls) {                // [時刻, 種類, 値]
      const t = tick(e[0], before, 128), kind = c.byte(FIELD.ControlKind, 0, CONTROLS.indexOf(e[1])), low = c.byte(FIELD.ControlValue, kind, e[2] & 255), high = kind === BEND ? c.byte(FIELD.ControlHigh, low, e[2] >> 8) : 0;
      e.splice(0, 3, t, CONTROLS[kind] ?? fail('操作の種類'), low | high << 8); before = t;
    }
  }
}

const CRC = Uint32Array.from({ length: 256 }, (_, i) => { for (let k = 0; k < 8; ++k) i = i & 1 ? 0xedb88320 ^ i >>> 1 : i >>> 1; return i >>> 0; });
const crc = b => { let c = 0xffffffff; for (const part of [b.subarray(0, HEADER - 4), b.subarray(HEADER)]) for (const x of part) c = CRC[(c ^ x) & 255] ^ c >>> 8; return ~c >>> 0; };

function open(data) {
  const b = Buffer.from(data); if (b.toString('latin1', 0, 4) !== 'SSCO' || b[4] !== 1) throw new Error('楽譜データ (SSCO、版1) ではありません');
  if (b.readUInt32LE(28) !== crc(b)) throw new Error('楽譜データが壊れています');
  const detail = b[7], step = STEP[detail], s = { detail, loops: !!(b[6] & 1), loop_start: b.readUInt32LE(20) * step, loop_end: b.readUInt32LE(24) * step };
  walk(new Coder(b.subarray(HEADER)), s, { parts: b[5], tempos: b.readUInt16LE(16), signatures: b.readUInt16LE(18) }, step, VELOCITY[detail]); return s;
}
function close(score) {
  const s = structuredClone(score), step = STEP[s.detail], sum = k => s.parts.reduce((n, p) => n + p[k].length, 0), c = new Coder();
  const even = (t, what) => { if (!Number.isInteger(t / step) || t < 0) throw new Error(`${what} (${t}) は ${step} の倍数にしてください (1拍 = ${BEAT})`); };
  for (const x of [...s.tempos, ...s.signatures]) even(x.tick, 'テンポと拍子の時刻'); even(s.loop_start, 'loop_start'); even(s.loop_end, 'loop_end');
  for (const p of s.parts) {
    p.notes.sort((a, b) => a[0] - b[0] || a[2] - b[2]); p.controls.sort((a, b) => a[0] - b[0]);
    for (const [t, n, key, v] of p.notes) { even(t, p.name + ' の音符の時刻'); even(n, p.name + ' の音符の長さ'); if (!(n > 0 && key >= 0 && key < 128 && v > 0 && v < 128) || t >= s.loop_end) throw new Error(`${p.name} の音符 [${[t, n, key, v]}] が範囲の外です`); }
    for (const [t, kind, v] of p.controls) { even(t, p.name + ' の操作の時刻'); if (!CONTROLS.includes(kind) || v < 0 || v > (kind === 'bend' ? 2 * BEND_CENTRE : 127)) throw new Error(`${p.name} の操作 [${[t, kind, v]}] が正しくありません`); }
  }
  walk(c, s, {}, step, VELOCITY[s.detail]); c.finish();
  const b = Buffer.concat([Buffer.alloc(HEADER), Buffer.from(c.out)]); b.write('SSCO', 'latin1'); b[4] = 1; b[5] = s.parts.length; b[6] = +s.loops; b[7] = s.detail;
  b.writeUInt32LE(sum('notes'), 8); b.writeUInt32LE(sum('controls'), 12); b.writeUInt16LE(s.tempos.length, 16); b.writeUInt16LE(s.signatures.length, 18); b.writeUInt32LE(s.loop_start / step, 20); b.writeUInt32LE(s.loop_end / step, 24); b.writeUInt32LE(crc(b), 28);
  if (b.length > 10000) throw new Error(`${b.length} バイトになりました。1曲は 10,000 バイトまでです`); return b;
}

// Standard MIDI File (形式1、1拍 960)。sonus-score build に渡すと、同じ音符の楽譜データになる。
function midi(s) {
  const u = (n, v) => Array.from({ length: n }, (_, i) => v >>> 8 * (n - 1 - i) & 255), gap = v => { const r = [v & 127]; while (v >>= 7) r.unshift(v & 127 | 128); return r; };
  const track = events => { let at = 0; const body = []; events.sort((a, b) => a[0] - b[0] || a[1] - b[1]).forEach(([t, , ...e]) => { body.push(...gap(t - at), ...e); at = t; }); body.push(0, 255, 47, 0); return [...Buffer.from('MTrk'), ...u(4, body.length), ...body]; };
  const text = (type, t) => { const b = Buffer.from(t); return [255, type, ...gap(b.length), ...b]; }, head = [[0, 0, ...text(3, 'Sonus')], [s.loop_start, 1, ...text(6, 'loopStart')], [s.loop_end, 1, ...text(6, 'loopEnd')]];
  for (const t of s.tempos) head.push([t.tick, 1, 255, 81, 3, ...u(3, t.us_per_beat)]); for (const g of s.signatures) head.push([g.tick, 1, 255, 88, 4, g.beats, Math.log2(g.unit), 24, 8]);
  let free = 0;
  const parts = s.parts.map(p => {
    const ch = p.drums ? 9 : free++ % 15, real = ch >= 9 && !p.drums ? ch + 1 : ch, cc = (k, v) => [176 | real, k, v];
    const e = [[0, 0, ...text(3, p.name)], [0, 1, 192 | real, p.program], [0, 1, ...cc(7, p.volume)], [0, 1, ...cc(10, p.pan)], [0, 1, ...cc(91, p.reverb)], [0, 1, ...cc(101, 0)], [0, 1, ...cc(100, 0)], [0, 1, ...cc(6, 48)]];
    for (const [t, n, key, v] of p.notes) e.push([t, 3, 144 | real, key, v], [t + n, 2, 128 | real, key, 0]);
    for (const [t, kind, v] of p.controls) { const k = { modulation: 1, volume: 7, expression: 11, brightness: 74 }[kind]; if (k) e.push([t, 1, ...cc(k, v)]); else if (kind === 'program') e.push([t, 1, 192 | real, v]); else { const w = Math.min(16383, Math.round((v - BEND_CENTRE) * 4 / 4800 * 8192) + 8192); e.push([t, 1, 224 | real, w & 127, w >> 7]); } }
    return track(e);
  });
  return Buffer.from([...Buffer.from('MThd'), ...u(4, 6), ...u(2, 1), ...u(2, parts.length + 1), ...u(2, BEAT), ...track(head), ...parts.flat()]);
}
module.exports = { open, close, midi, BEAT };
