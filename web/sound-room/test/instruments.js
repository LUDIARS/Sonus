// node test/instruments.js  … 6楽器の単音数式合成、GM対応、鉄琴と木琴の響きの差、独立音色調整を確かめる
const fs = require('fs'), path = require('path');
const INST = require('../public/inst.js'), SCORE = require('../tools/score.js');
const check = (name, ok, detail = '') => {
  console.log(ok ? 'ok  ' : 'NG  ', name + (detail ? '  (' + detail + ')' : ''));
  if (!ok) process.exitCode = 1;
};

const EXPECTED_GM = [
  ['violin', 'ヴァイオリン', 40],
  ['piano', 'ピアノ', 0],
  ['glockenspiel', '鉄琴', 9],
  ['xylophone', '木琴', 13],
  ['trumpet', 'トランペット', 56],
  ['recorder', 'リコーダー', 74]
];

function diffRms(a, b) {
  const n = Math.min(a.length, b.length);
  let s = 0;
  for (let i = 0; i < n; ++i) { const d = a[i] - b[i]; s += d * d; }
  return Math.sqrt(s / n);
}

function endRms(x, frames) {
  const start = Math.max(0, x.length - frames);
  let s = 0;
  for (let i = start; i < x.length; ++i) s += x[i] * x[i];
  return Math.sqrt(s / Math.max(1, x.length - start));
}

function hasRatioNear(peaks, target, tol = 0.08) {
  return peaks.some(p => Math.abs(p.ratio - target) <= tol);
}

async function main() {
  const engineSrc = fs.readFileSync(path.join(__dirname, '..', 'public', 'engine.js'), 'utf8');
  const wasmBytes = Buffer.from(engineSrc.match(/"([A-Za-z0-9+/=]{1000,})"/)[1], 'base64');

  // 1. 6楽器の定義と GM 番号
  check(
    '6楽器の定義と GM 番号が一致',
    INST.INSTRUMENTS.length === 6 &&
      EXPECTED_GM.every(([id, label, gm], i) => INST.INSTRUMENTS[i].id === id && INST.INSTRUMENTS[i].label === label && INST.INSTRUMENTS[i].gm === gm)
  );

  // 2. 単音 SSCO エンコーダが tools/score.js と 1 バイト単位で互換
  let sscoOk = true;
  for (const inst of INST.INSTRUMENTS) {
    const bin = INST.encodeSingleNote({ name: inst.id, program: inst.gm, key: inst.defaultKey, velocity: 100, durTicks: inst.durTicks, tailTicks: inst.tailTicks });
    const parsed = SCORE.open(Buffer.from(bin));
    const reencoded = SCORE.close(parsed);
    if (!reencoded.equals(Buffer.from(bin)) || parsed.parts.length !== 1 || parsed.parts[0].program !== inst.gm || parsed.parts[0].notes.length !== 1 || parsed.loops) {
      sscoOk = false;
    }
  }
  check('単音 SSCO エンコーダが Sonus 楽譜仕様と完全一致', sscoOk);

  // 3. 6楽器すべての単音合成・波形特性・減衰・クリッピングなしを検証
  const eng = await INST.createEngine(wasmBytes, { useCustomRecorder: true });
  const results = {};
  for (const inst of INST.INSTRUMENTS) {
    const r = eng.renderNote(inst, { key: inst.defaultKey, velocity: 100, durTicks: inst.durTicks, tailTicks: inst.tailTicks, room: 0, sampleRate: 48000 });
    const m = INST.measureWaveform(r.mono, r.sampleRate, INST.keyHz(inst.defaultKey), { spectrum: true });
    let finite = true;
    for (let i = 0; i < r.mono.length; ++i) {
      if (!Number.isFinite(r.left[i]) || !Number.isFinite(r.right[i])) { finite = false; break; }
    }
    const tail = endRms(r.mono, Math.round(r.sampleRate * 0.05));
    const ok = finite && r.peak >= 0.08 && r.peak < 0.95 && r.rms >= 0.01 && tail < r.peak * 0.12;
    const peakStr = m.topPeaks.slice(0, 4).map(p => `${p.ratio}x`).join(',');
    check(
      `単音合成 ${inst.label} (GM ${inst.gm})`,
      ok,
      `key=${INST.keyName(inst.defaultKey)} peak=${r.peak.toFixed(3)} rms=${r.rms.toFixed(3)} t20=${m.t20ms}ms t40=${m.t40ms}ms cent=${m.centroidHz}Hz ratios=[${peakStr}]`
    );
    results[inst.id] = { r, m };
  }

  // 4. 鉄琴 (GM 9) と木琴 (GM 13) の同一音高比較（C5=72, G5=79）
  const glock = INST.INSTRUMENTS.find(i => i.id === 'glockenspiel');
  const xylo = INST.INSTRUMENTS.find(i => i.id === 'xylophone');
  for (const key of [72, 79]) {
    const rg = eng.renderNote(glock, { key, velocity: 100, durTicks: 480, tailTicks: 4800, room: 0, sampleRate: 48000 });
    const rx = eng.renderNote(xylo, { key, velocity: 100, durTicks: 480, tailTicks: 4800, room: 0, sampleRate: 48000 });
    const mg = INST.measureWaveform(rg.mono, 48000, INST.keyHz(key), { spectrum: true });
    const mx = INST.measureWaveform(rx.mono, 48000, INST.keyHz(key), { spectrum: true });
    const decayDistinct = mg.t20ms > mx.t20ms * 1.4 && mg.t40ms > mx.t40ms * 1.5;
    const brightDistinct = mg.centroidHz > mx.centroidHz + 200;
    const partialDistinct = hasRatioNear(mg.topPeaks, 2.76) && hasRatioNear(mg.topPeaks, 5.33) && hasRatioNear(mx.topPeaks, 2.99) && hasRatioNear(mx.topPeaks, 6.22);
    const waveDiffRatio = diffRms(rg.mono, rx.mono) / Math.max(1e-6, rg.rms, rx.rms);
    check(
      `鉄琴 vs 木琴の別響き検証 (${INST.keyName(key)})`,
      decayDistinct && brightDistinct && partialDistinct && waveDiffRatio > 0.35,
      `鉄琴 t40=${mg.t40ms}ms cent=${mg.centroidHz}Hz [${mg.topPeaks.slice(0, 4).map(p => p.ratio + 'x').join(',')}] vs 木琴 t40=${mx.t40ms}ms cent=${mx.centroidHz}Hz [${mx.topPeaks.slice(0, 3).map(p => p.ratio + 'x').join(',')}] diff=${(waveDiffRatio * 100).toFixed(0)}%`
    );
  }

  // 5. 全6楽器で主要音色調整ノブ（強さ・明るさ・部分音・余韻・立ち上がり・ビブラート・息/打撃音）が独立に効く
  const knobCases = [
    ['level_db', t => { t.level_db = 6; }],
    ['brightness_db', t => { t.brightness_db = 6; }],
    ['partial_db[1]', t => { t.partial_db[1] = 12; }],
    ['ring', t => { t.ring = 2.5; }],
    ['soften_s', t => { t.soften_s = 0.15; }],
    ['vibrato', t => { t.vibrato_cents = 30; t.vibrato_hz = 6; }],
    ['strike', t => { t.strike = 3.0; }]
  ];
  for (const inst of INST.INSTRUMENTS) {
    const base = eng.renderNote(inst, { key: inst.defaultKey, velocity: 100, durTicks: inst.durTicks, tailTicks: 1920, room: 0, sampleRate: 48000, tone: INST.plainTone() });
    const failed = [];
    for (const [kname, mutate] of knobCases) {
      const tv = INST.plainTone();
      mutate(tv);
      const mod = eng.renderNote(inst, { key: inst.defaultKey, velocity: 100, durTicks: inst.durTicks, tailTicks: 1920, room: 0, sampleRate: 48000, tone: tv });
      if (!(diffRms(base.mono, mod.mono) > 1e-4)) failed.push(kname);
    }
    check(`音色調整ノブ応答 ${inst.label}`, failed.length === 0, failed.length ? '無変化: ' + failed.join(',') : '7項目すべて変化確認');
  }

  // 6. 既定エンジン (customRecorder=false) の GM 74 も壊れていないことを確認
  const plainEng = await INST.createEngine(wasmBytes, { useCustomRecorder: false });
  const recInst = INST.INSTRUMENTS.find(i => i.id === 'recorder');
  const recFallback = plainEng.renderNote(recInst, { key: 72, velocity: 100, durTicks: 960, tailTicks: 1920, room: 0, sampleRate: 48000 });
  check('既定 engine.js の GM 74 (Analog) も正常動作', recFallback.peak > 0.05 && recFallback.peak < 0.95);
}

main().catch(e => { console.log('NG  ', e); process.exitCode = 1; });
