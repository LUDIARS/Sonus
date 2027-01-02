'use strict';
// 楽器単音試聴・音色調整の計算部（ブラウザでは window.INST、Node では module.exports）。
// 録音素材は一切使わず、Sonus の WebAssembly 再生器 (engine.js) と数式モデルだけで単音を合成する。
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.INST = factory();
})(typeof globalThis !== 'undefined' ? globalThis : this, function () {

  const NOTE_NAMES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
  const keyName = key => NOTE_NAMES[((key % 12) + 12) % 12] + (Math.floor(key / 12) - 1);
  const keyHz = key => 440 * Math.pow(2, (key - 69) / 12);

  // 6楽器の定義と GM 対応。既存の BGM 曲データや PR #30 とは独立。
  const INSTRUMENTS = [
    {
      id: 'violin', label: 'ヴァイオリン', gm: 40, gmName: 'Violin', family: '擦弦',
      engine: 'Played (Sonus kViolin)',
      defaultKey: 69, baseOctave: 4, octaves: [3, 4, 5],
      durTicks: 960, tailTicks: 2400, beatActive: false,
      summary: '弓の倍音列と10帯域の木胴フォルマントを持つ擦弦モデル（GM 40）。立ち上がりとビブラートで歌い方を調整できます。'
    },
    {
      id: 'piano', label: 'ピアノ', gm: 0, gmName: 'Acoustic Grand Piano', family: '打弦',
      engine: 'Struck (Sonus kPiano)',
      defaultKey: 60, baseOctave: 4, octaves: [3, 4, 5],
      durTicks: 960, tailTicks: 3840, beatActive: false,
      summary: '剛性を持つ16モードの鋼弦と響板モデル（GM 0）。ハンマー打撃（弾く音）と余韻、明るさで音色を整えられます。'
    },
    {
      id: 'glockenspiel', label: '鉄琴', gm: 9, gmName: 'Glockenspiel', family: '金属体鳴',
      engine: 'Struck (Sonus kGlockenspiel)',
      defaultKey: 79, baseOctave: 5, octaves: [4, 5, 6],
      durTicks: 480, tailTicks: 4800, beatActive: true,
      summary: '自由金属棒の非調和4モード（1 : 2.76 : 5.33 : 8.71、GM 9）。澄んで長く伸びる金属の余韻が特徴です。'
    },
    {
      id: 'xylophone', label: '木琴', gm: 13, gmName: 'Xylophone', family: '木質体鳴',
      engine: 'Struck (Sonus kXylophone)',
      defaultKey: 79, baseOctave: 5, octaves: [4, 5, 6],
      durTicks: 480, tailTicks: 3360, beatActive: true,
      summary: 'アーチ調律木棒の3モード（1 : 2.99 : 6.22、GM 13）。鉄琴より約半分の短い減衰と歯切れのよい木質打撃が特徴です。'
    },
    {
      id: 'trumpet', label: 'トランペット', gm: 56, gmName: 'Trumpet', family: '金管',
      engine: 'Played (Sonus kTrumpet)',
      defaultKey: 69, baseOctave: 4, octaves: [3, 4, 5],
      durTicks: 960, tailTicks: 2400, beatActive: false,
      summary: '鋭い発音とベル共鳴を持つ金管モデル（GM 56）。明るさと強弱で華やかさや柔らかさを調整できます。'
    },
    {
      id: 'recorder', label: 'リコーダー', gm: 74, gmName: 'Recorder', family: '木管',
      engine: 'Played (GM 74 木製縦笛数式モデル)',
      defaultKey: 72, baseOctave: 5, octaves: [4, 5, 6],
      durTicks: 960, tailTicks: 2400, beatActive: false,
      summary: '基音と第3倍音が主体の木製管共鳴とエッジ息音の数式モデル（GM 74）。全部分音と息音を独立に調整できます。'
    }
  ];

  // リコーダー (GM 74) 用の純数式 PlayedModel 係数（snd_score_instrument、508 バイト）。
  // 既存の score_patches.cpp では GM 74 が Engine::Analog で部分音・息音の調整が効かないため、
  // 楽器調整室専用の WASM インスタンスにだけ登録し、C++ や既存曲 (songs/) とは独立に全ノブ調整を可能にする。
  const RECORDER_MODEL = {
    program: 74,
    players: 1,
    gain_db: 4.5,
    width: 0.12,
    distance_m: 4.5,
    reverb: 0.85,
    key: 72,
    harmonic_db: [
      0, -13.5, -11.5, -25, -22.5, -34, -36, -42,
      -45, -48, -51, -53, -55, -57, -59, -61,
      -62, -63, -64, -65, -66, -67, -68, -69,
      -70, -70, -71, -71, -72, -72, -73, -73
    ],
    per_octave_db: [
      1.5, 0.2, -0.4, -0.8, -1.0, -1.2, -1.4, -1.5,
      -1.5, -1.5, -1.5, -1.5, -1.5, -1.5, -1.5, -1.5,
      -1.5, -1.5, -1.5, -1.5, -1.5, -1.5, -1.5, -1.5,
      -1.5, -1.5, -1.5, -1.5, -1.5, -1.5, -1.5, -1.5
    ],
    body: [
      680, 2.2, 3.5,
      1550, 2.5, 4.5,
      2850, 2.8, 2.5,
      4200, 1.8, -3.5,
      7800, 1.2, -8.5,
      340, 2.5, -4.0,
      1000, 1.0, 0,
      2000, 1.0, 0,
      3000, 1.0, 0,
      5000, 1.0, 0
    ],
    loud_db: [0, 2.5, 4.5, 5.5],
    level_walk: [
      1.65, -0.71, 0.14,
      1.45, -0.54, 0.55,
      1.08, -0.24, 1.15,
      0.82, -0.05, 1.60
    ],
    pitch_walk: [1.35, -0.46, 0.42],
    vibrato_hz: 5.0,
    vibrato_cents: 5.0,
    vibrato_spread: 0.2,
    noise_db: -30.5,
    attack_s: 0.022,
    bloom_db: 0.4,
    ring_s: 0.28
  };

  // snd_score_tone の 18 個の float（partial_db 8 個は brightness_db と wander の間）。
  const KNOBS = [
    ['level_db', '強さ', -30, 12, 0.5, 0, 'dB'],
    ['brightness_db', '明るさ', -12, 12, 0.5, 0, 'dB/oct'],
    ['wander', 'ゆらぎ', 0, 4, 0.05, 1, '倍'],
    ['vibrato_cents', 'ビブラートの深さ', 0, 100, 1, 0, 'cent'],
    ['vibrato_hz', 'ビブラートの速さ', 2, 10, 0.1, 5.2, 'Hz'],
    ['soften_s', '立ち上がりのやわらかさ', 0, 0.5, 0.01, 0, '秒'],
    ['ring', '余韻', 0.1, 4, 0.05, 1, '倍'],
    ['strike', '弾く音・息の音', 0, 4, 0.05, 1, '倍'],
    ['beat_cents', 'うなり', 0, 30, 0.5, 0, 'cent'],
    ['touch', '強弱のつきかた', 0, 2, 0.05, 1, '倍']
  ];

  const plainTone = () => ({
    ...Object.fromEntries(KNOBS.map(k => [k[0], k[5]])),
    partial_db: [0, 0, 0, 0, 0, 0, 0, 0]
  });

  const PRESETS = [
    ['そのまま', {}],
    ['やわらかい', { brightness_db: -4, strike: 0.4, soften_s: 0.015, ring: 1.3 }],
    ['明るく澄んだ', { brightness_db: 4, partial_db: [0, 2, 3, 2, 1, 0, 0, 0], ring: 1.25 }],
    ['木の温もり', { brightness_db: -3, partial_db: [2, -2, 3, -4, -6, -8, -10, -12], strike: 1.3, ring: 0.85 }],
    ['金属の響き', { brightness_db: 4.5, partial_db: [0, -4, 4, 5, 3, 2, 0, 0], ring: 1.8, strike: 0.5, beat_cents: 3.5 }],
    ['遠くの部屋', { level_db: -6, brightness_db: -6, strike: 0.1, ring: 2.0, soften_s: 0.03, wander: 1.5 }]
  ];

  const toneToFloat32 = t => new Float32Array([
    t.level_db,
    t.brightness_db,
    ...t.partial_db.slice(0, 8),
    t.wander,
    t.vibrato_cents,
    t.vibrato_cents > 0 ? t.vibrato_hz : 0,
    t.soften_s,
    t.ring,
    t.strike,
    t.beat_cents,
    t.touch
  ]);

  // ---------------------------------------------------------------- snd_score_instrument バイナリ化（Uint8Array、ブラウザ・Node 両用）
  const INST_FIELDS = [
    ['program', 1, true], ['players', 1, true], ['gain_db', 1], ['width', 1], ['distance_m', 1], ['reverb', 1], ['key', 1],
    ['harmonic_db', 32], ['per_octave_db', 32], ['body', 30], ['loud_db', 4], ['level_walk', 12], ['pitch_walk', 3],
    ['vibrato_hz', 1], ['vibrato_cents', 1], ['vibrato_spread', 1], ['noise_db', 1], ['attack_s', 1], ['bloom_db', 1], ['ring_s', 1]
  ];
  const INST_WORDS = INST_FIELDS.reduce((n, f) => n + f[1], 0);

  function encodeCustomInstruments(list) {
    const out = new Uint8Array(list.length * INST_WORDS * 4);
    const view = new DataView(out.buffer);
    let at = 0;
    for (const item of list) {
      for (const [name, count, isUint] of INST_FIELDS) {
        const vals = Array.isArray(item[name]) ? item[name] : [item[name]];
        if (vals.length !== count) throw new Error(`instrument ${name} length ${vals.length} != ${count}`);
        for (let i = 0; i < count; ++i) {
          if (isUint) view.setUint32(at, vals[i] >>> 0, true);
          else view.setFloat32(at, vals[i], true);
          at += 4;
        }
      }
    }
    return out;
  }

  // ---------------------------------------------------------------- SSCO 版1 単音エンコーダ（Uint8Array のみ、tools/score.js と完全互換）
  const FIELD = { Header: 0, Text: 1, Delta: 2, DeltaHigh: 3, Key: 4, Velocity: 5, Length: 6, LengthHigh: 7, ControlKind: 8, ControlValue: 9, ControlHigh: 10 };
  const STEP = 2, WHOLE = 3840, HEADER = 32;
  const SQUASH = [1, 2, 3, 6, 10, 16, 27, 45, 73, 120, 194, 310, 488, 747, 1101, 1546, 2047, 2549, 2994, 3348, 3607, 3785, 3901, 3975, 4024, 4050, 4068, 4079, 4085, 4089, 4092, 4093, 4094];
  const squash = x => { if (x > 2047) return 4095; if (x < -2047) return 1; const w = x & 127, i = (x >> 7) + 16; return (SQUASH[i] * (128 - w) + SQUASH[i + 1] * w + 64) >> 7; };
  const STRETCH = new Int16Array(4096);
  { let next = 0; for (let x = -2047; x <= 2047; ++x) for (const v = squash(x); next <= v;) STRETCH[next++] = x; while (next < 4096) STRETCH[next++] = 2047; }
  const TRUST = [0, 14, 20, 24, 27, 29, 31, 32];
  const hash = (f, n, a, b) => { let h = Math.imul(f * 16 + n, 0x9e3779b1); h = Math.imul(h ^ a, 0x85ebca6b); h ^= h >>> 15; h = Math.imul(h ^ b, 0xc2b2ae35); return (h ^ (h >>> 13)) >>> 0; };
  const CRC = Uint32Array.from({ length: 256 }, (_, i) => { for (let k = 0; k < 8; ++k) i = i & 1 ? 0xedb88320 ^ (i >>> 1) : i >>> 1; return i >>> 0; });
  const crc32 = b => { let c = 0xffffffff; for (let i = 0; i < HEADER - 4; ++i) c = CRC[(c ^ b[i]) & 255] ^ (c >>> 8); for (let i = HEADER; i < b.length; ++i) c = CRC[(c ^ b[i]) & 255] ^ (c >>> 8); return (~c) >>> 0; };

  class Predictor {
    constructor() {
      this.table = Array.from({ length: 8 }, () => new Uint32Array(1 << 15));
      this.repeat = new Uint32Array(32 * 11);
      this.weights = Array.from({ length: 11 }, () => new Int32Array(9));
      this.history = new Uint8Array(65536);
      this.heads = new Uint32Array(4096);
      this.last = Array.from({ length: 11 }, () => [0, 0, 0]);
      this.base = new Uint32Array(8);
      this.cell = new Array(9);
      this.input = new Int32Array(9);
      this.reset();
    }
    reset() {
      for (const t of this.table) t.fill(0x80000000);
      this.repeat.fill(0x80000000);
      const w0 = Math.trunc(65536 * 3 / 10);
      for (const w of this.weights) w.fill(w0);
      this.heads.fill(0);
      for (const l of this.last) { l[0] = l[1] = l[2] = 0; }
      this.size = this.match = this.length = 0;
    }
    past(n) { return this.size >= n ? this.history[(this.size - n) & 65535] : 0; }
    begin(field, aux) {
      this.field = field; this.partial = 1;
      const f = field + 1, [a, b, c] = this.last[field], h1 = this.past(1), h2 = this.past(2), h3 = this.past(3), h4 = this.past(4);
      this.base[0] = hash(f, 0, 0, 0);
      this.base[1] = hash(f, 1, a, 0);
      this.base[2] = hash(f, 2, a | b << 8, 0);
      this.base[3] = hash(f, 3, a | b << 8 | c << 16, 0);
      this.base[4] = hash(f, 4, h1 | h2 << 8, 0);
      this.base[5] = hash(f, 5, h1 | h2 << 8 | h3 << 16 | h4 << 24, 0);
      this.base[6] = hash(f, 6, aux, 0);
      this.base[7] = hash(f, 7, aux, a | h1 << 8);
      this.expected = this.length > 0 ? 0x100 | this.history[this.match & 65535] : 0;
    }
    trust(cell) { const n = cell & 1023; return Math.trunc(STRETCH[cell >>> 20] * TRUST[Math.min(n, 7)] / 24); }
    probability() {
      const spread = Math.imul(this.partial, 0x9e3779b1); let sum = 0;
      for (let i = 0; i < 8; ++i) { this.cell[i] = ((this.base[i] + spread) >>> 0) >>> 17; this.input[i] = this.trust(this.table[i][this.cell[i]]); }
      this.cell[8] = -1; this.input[8] = 0;
      if (this.expected) {
        const done = 31 - Math.clz32(this.partial);
        if (this.expected >> (8 - done) === this.partial) {
          this.bit = this.expected >> (7 - done) & 1;
          this.cell[8] = Math.min(this.length, 31) * 11 + this.field;
          const x = this.trust(this.repeat[this.cell[8]]);
          this.input[8] = this.bit ? x : -x;
        }
      }
      const w = this.weights[this.field];
      for (let i = 0; i < 9; ++i) sum += this.input[i] * w[i];
      this.mixed = squash(Math.floor(sum / 65536));
      return Math.min(65488, Math.max(48, this.mixed << 4));
    }
    update(bit) {
      const error = (bit << 12) - this.mixed, w = this.weights[this.field];
      for (let i = 0; i < 9; ++i) {
        w[i] += Math.floor((this.input[i] * error * 14 + 32768) / 65536);
        if (this.cell[i] >= 0) this.learn(i < 8 ? this.table[i] : this.repeat, this.cell[i], i < 8 ? bit : +(bit === this.bit));
      }
      this.partial = this.partial << 1 | bit;
    }
    learn(t, k, bit) { const n = t[k] & 1023, p = t[k] >>> 10; t[k] = ((p + Math.trunc(((bit ? (1 << 22) - 1 : 0) - p) * 2 / (2 * n + 3))) << 10 | (n < 60 ? n + 1 : n)) >>> 0; }
    end() {
      const byte = this.partial & 255, l = this.last[this.field];
      l[2] = l[1]; l[1] = l[0]; l[0] = byte;
      if (this.length > 0 && this.history[this.match & 65535] === byte) { ++this.match; if (this.length < 65535) ++this.length; } else this.length = 0;
      this.history[this.size & 65535] = byte; ++this.size;
      if (this.size < 5) return;
      let h = 0; for (let i = 1; i <= 5; ++i) h = Math.imul(h + this.past(i) + 1, 0x2f0b4c47);
      const slot = h >>> 20, head = this.heads[slot];
      if (this.length === 0 && head) { this.match = head; let n = 0; while (n < 31 && n < head && this.past(n + 1) === this.history[(head - 1 - n) & 65535]) ++n; this.length = n; }
      this.heads[slot] = this.size;
    }
  }

  let sharedPredictor = null;
  const split = (low, high, p) => low + Math.floor((high - low) * p / 65536);

  function encodeSingleNote({ name, program, key, velocity = 100, durTicks = 960, tailTicks = 2880, usPerBeat = 500000, reverb = 28 }) {
    const dur = Math.max(STEP, Math.round(durTicks / STEP) * STEP);
    const tail = Math.max(STEP, Math.round(tailTicks / STEP) * STEP);
    const loopEnd = dur + tail;
    const k = Math.max(0, Math.min(127, Math.round(key)));
    const vel = Math.max(1, Math.min(127, Math.round(velocity)));
    const prog = Math.max(0, Math.min(127, Math.round(program)));
    const p = (sharedPredictor ??= new Predictor());
    p.reset();
    let low = 0, high = 0xffffffff;
    const out = [];
    const byte = (field, aux, value) => {
      p.begin(field, aux);
      for (let bitIdx = 7; bitIdx >= 0; --bitIdx) {
        const mid = split(low, high, p.probability()), bit = (value >> bitIdx) & 1;
        if (bit) high = mid; else low = mid + 1;
        p.update(bit);
        while (((low ^ high) >>> 24) === 0) { out.push(high >>> 24); low = (low << 8) >>> 0; high = (high << 8 | 255) >>> 0; }
      }
      p.end();
    };
    const wide = (v, n) => { for (let i = 0; i < n; ++i) byte(FIELD.Header, 8 + i, (v >> (8 * i)) & 255); };
    const count = (v, first, more, aux) => {
      byte(first, aux, v < 240 ? v : 240 + ((v - 240) & 15));
      if (v < 240) return;
      let rest = (v - 240) >> 4;
      for (let shift = 0; shift < 28; shift += 7) { byte(more, shift, (rest & 127) | (rest > 127 ? 128 : 0)); rest >>= 7; if (!rest) break; }
    };
    // Room acoustics (valid studio default; room preset 0..5 overrides live via engine.room())
    const room = [12 * 4, 16 * 4, 6 * 4, Math.round(0.6 * 20), Math.round(0.5 * 20), Math.round(0.3 * 20), 50, 30];
    room.forEach((v, i) => byte(FIELD.Header, 16 + i, v));
    // 1 tempo at tick 0
    count(0, FIELD.Delta, FIELD.DeltaHigh, 0);
    wide(usPerBeat, 3);
    // 1 signature 4/4 at tick 0
    count(0, FIELD.Delta, FIELD.DeltaHigh, 0);
    byte(FIELD.Header, 1, 4);
    byte(FIELD.Header, 2, 4);
    // 1 part header
    const nameBytes = new TextEncoder().encode(String(name || 'inst')).slice(0, 31);
    for (let n = 0; n < 31; ++n) { const ch = nameBytes[n] ?? 0; byte(FIELD.Text, n, ch); if (!ch) break; }
    byte(FIELD.Header, 32, 2); // initial = true, drums = false
    byte(FIELD.Header, 33, prog);
    byte(FIELD.Header, 34, 110); // volume CC7
    byte(FIELD.Header, 35, 64);  // pan center
    byte(FIELD.Header, 36, reverb);
    wide(1, 2); // 1 note
    wide(0, 2); // 0 controls
    // 1 note at tick 0
    const at = Math.floor((0 % WHOLE) / 60);
    count(0, FIELD.Delta, FIELD.DeltaHigh, at);
    byte(FIELD.Key, at, k);
    byte(FIELD.Velocity, at, vel);
    count(dur / STEP, FIELD.Length, FIELD.LengthHigh, at);
    // Finish range coder
    for (let keep = 0; keep <= 4; ++keep) {
      const mask = keep === 0 ? 0 : keep === 4 ? 0xffffffff : (~(0xffffffff >>> (8 * keep))) >>> 0;
      const v = (high & mask) >>> 0;
      if (v < low) continue;
      for (let i = 0; i < keep; ++i) out.push((v >>> (24 - 8 * i)) & 255);
      break;
    }
    const bin = new Uint8Array(HEADER + out.length);
    const dv = new DataView(bin.buffer);
    bin[0] = 0x53; bin[1] = 0x53; bin[2] = 0x43; bin[3] = 0x4f; // "SSCO"
    bin[4] = 1; bin[5] = 1; bin[6] = 0; bin[7] = 0; // version 1, 1 part, loops=false, detail=0
    dv.setUint32(8, 1, true);   // note count
    dv.setUint32(12, 0, true);  // control count
    dv.setUint16(16, 1, true);  // tempo count
    dv.setUint16(18, 1, true);  // signature count
    dv.setUint32(20, 0, true);  // loop_start / step
    dv.setUint32(24, loopEnd / STEP, true); // loop_end / step
    bin.set(out, HEADER);
    dv.setUint32(28, crc32(bin), true);
    return bin;
  }

  // ---------------------------------------------------------------- WASM 単音合成・計測
  async function createEngine(wasmBytes, { useCustomRecorder = true } = {}) {
    const mod = await WebAssembly.instantiate(wasmBytes, {});
    const e = mod.instance.exports;
    e._initialize();
    const give = bytes => {
      const ptr = e.mem(bytes.length);
      new Uint8Array(e.memory.buffer, ptr, bytes.length).set(bytes);
      return ptr;
    };
    if (useCustomRecorder) {
      const raw = encodeCustomInstruments([RECORDER_MODEL]);
      const p = give(raw);
      const rc = e.instruments(p, raw.length);
      if (rc) throw new Error(`楽器モデルの登録に失敗しました (${rc})`);
    }
    function renderNote(inst, { key = inst.defaultKey, velocity = 100, durTicks = inst.durTicks, tailTicks = inst.tailTicks, room = 0, sampleRate = 48000, tone = null } = {}) {
      const bin = encodeSingleNote({ name: inst.id, program: inst.gm, key, velocity, durTicks, tailTicks });
      const p = give(bin);
      const rcSong = e.song(0, p, bin.length);
      e.release(p);
      if (rcSong) throw new Error(`単音データを読めません (${rcSong})`);
      const rcStart = e.start(0, 1, Math.round(sampleRate));
      if (rcStart) throw new Error(`音源を始められません (${rcStart})`);
      e.room(room);
      const t = tone || plainTone();
      const namePtr = give(new TextEncoder().encode(inst.id + '\0'));
      const tonePtr = give(new Uint8Array(toneToFloat32(t).buffer));
      e.tone(namePtr, tonePtr);
      e.release(namePtr);
      e.release(tonePtr);
      const sr = Math.round(sampleRate);
      const totalSec = (durTicks + tailTicks) / 960 * 0.5;
      const frames = Math.max(1024, Math.round(totalSec * sr));
      const left = new Float32Array(frames);
      const right = new Float32Array(frames);
      const mono = new Float32Array(frames);
      let pos = 0, peak = 0, sumSq = 0;
      while (pos < frames) {
        const n = Math.min(2048, frames - pos);
        const q = e.render(n);
        const L = new Float32Array(e.memory.buffer, q, n);
        const R = new Float32Array(e.memory.buffer, q + 4096 * 4, n);
        left.set(L, pos);
        right.set(R, pos);
        for (let i = 0; i < n; ++i) {
          const m = 0.5 * (L[i] + R[i]);
          mono[pos + i] = m;
          const a = Math.max(Math.abs(L[i]), Math.abs(R[i]));
          if (a > peak) peak = a;
          sumSq += m * m;
        }
        pos += n;
      }
      return { left, right, mono, sampleRate: sr, frames, seconds: frames / sr, peak, rms: Math.sqrt(sumSq / frames), scoreBytes: bin.length };
    }
    return { exports: e, renderNote };
  }

  function measureWaveform(mono, sampleRate, f0, { spectrum = false } = {}) {
    const sr = sampleRate || 48000;
    const win = Math.max(1, Math.round(sr * 0.01)); // 10 ms RMS window
    const env = [];
    for (let i = 0; i + win <= mono.length; i += win) {
      let s = 0;
      for (let j = 0; j < win; ++j) s += mono[i + j] * mono[i + j];
      env.push(Math.sqrt(s / win));
    }
    let maxEnv = 0, peakIdx = 0;
    for (let i = 0; i < env.length; ++i) if (env[i] > maxEnv) { maxEnv = env[i]; peakIdx = i; }
    let t20ms = -1, t40ms = -1;
    for (let i = peakIdx; i < env.length; ++i) {
      if (t20ms < 0 && env[i] < maxEnv * 0.1) t20ms = (i - peakIdx) * 10;
      if (t40ms < 0 && env[i] < maxEnv * 0.01) t40ms = (i - peakIdx) * 10;
    }
    const out = { t20ms, t40ms, peakAtMs: peakIdx * 10 };
    if (!spectrum || !f0) return out;
    const N = 4096, start = Math.min(Math.max(0, mono.length - N), Math.round(sr * 0.02));
    let num = 0, den = 0;
    const mags = [];
    const maxBin = Math.min(N >> 1, Math.floor(14000 * N / sr));
    for (let k = 1; k < maxBin; ++k) {
      let re = 0, im = 0;
      const w0 = 2 * Math.PI * k / N;
      for (let n = 0; n < N && start + n < mono.length; ++n) {
        const w = 0.5 * (1 - Math.cos(2 * Math.PI * n / (N - 1)));
        const x = mono[start + n] * w;
        re += x * Math.cos(w0 * n);
        im -= x * Math.sin(w0 * n);
      }
      const m = Math.hypot(re, im), hz = k * sr / N;
      num += hz * m; den += m;
      mags.push({ hz, m });
    }
    const peaks = [];
    for (let i = 2; i < mags.length - 2; ++i) {
      const v = mags[i].m;
      if (v > mags[i - 1].m && v > mags[i + 1].m && v > mags[i - 2].m && v > mags[i + 2].m) peaks.push(mags[i]);
    }
    peaks.sort((a, b) => b.m - a.m);
    out.centroidHz = den > 0 ? Math.round(num / den) : 0;
    out.topPeaks = peaks.slice(0, 6).map(p => ({ hz: Math.round(p.hz), ratio: +(p.hz / f0).toFixed(2), mag: p.m }));
    return out;
  }

  return {
    NOTE_NAMES, keyName, keyHz,
    INSTRUMENTS, RECORDER_MODEL,
    KNOBS, PRESETS, plainTone, toneToFloat32,
    encodeCustomInstruments, encodeSingleNote,
    createEngine, measureWaveform
  };
});
