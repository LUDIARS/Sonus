'use strict';
{
const $ = id => document.getElementById('se-' + id), el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids); return e; };
const W = 300, H = 96, MINE = 'mine', copy = v => JSON.parse(JSON.stringify(v));
let data = { sets: [], starts: [] }, saved = [], drafts = {}, set = '', now = null;   // now: 開いている音 { key, label, note, wav, model, first, back, ahead, ref }
let sel = 0, dot = 0, solo = false, shown = null, lanes = [];

// ---------------------------------------------------------------- 裏方への頼みごと。quick は鳴らす波形、slow は確認と解析
const INLINE = { render: d => { const pcm = SE.render(d.s, 48000, d.seed); return { pcm, lanes: d.width ? SE.shapes(d.s, 160) : null }; }, check: d => SE.check(d.s, d.bytes) };
class Crew {
  constructor() { this.wait = new Map(); this.n = 0; this.open(); }
  open() {
    try { this.w = new Worker('se-worker.js'); } catch { this.w = null; return; }
    this.w.onmessage = ({ data: m }) => { const j = this.wait.get(m.id); if (!j) return; if (m.progress !== undefined) return j.tell?.(m.progress); this.wait.delete(m.id); m.error ? j.no(new Error(m.error)) : j.yes(m.answer); };
    this.w.onerror = () => { this.w = null; for (const j of this.wait.values()) this.inline(j); this.wait.clear(); };
  }
  inline(j) { setTimeout(() => { try { if (!INLINE[j.op]) throw new Error('このブラウザでは WAV を解析できません'); j.yes(INLINE[j.op](j.data)); } catch (e) { j.no(e); } }); }
  ask(op, data, tell) { return new Promise((yes, no) => { const j = { op, data, yes, no, tell }; if (!this.w) return this.inline(j); const id = ++this.n; this.wait.set(id, j); this.w.postMessage({ id, op, data }); }); }
  quit() { this.w?.terminate(); for (const j of this.wait.values()) j.no(new Error('やめました')); this.wait.clear(); this.open(); }
}
const quick = new Crew(), slow = new Crew();

// ---------------------------------------------------------------- 音を出す
let ctx, hush, playing = [], began = 0, lasts = 0, frame = 0;
function wake() {                                 // 押した操作の中で呼ぶ。iPhone はそうしないと鳴らない
  const Context = window.AudioContext || window.webkitAudioContext; if (!Context) throw new Error('このブラウザは音を出せません');
  if (navigator.audioSession) navigator.audioSession.type = 'playback';
  else if (!hush && /iP(hone|ad|od)/.test(navigator.userAgent)) { hush = new Audio('data:audio/wav;base64,UklGRiwAAABXQVZFZm10IBAAAAABAAEAQB8AAEAfAAABAAgAZGF0YQgAAACAgICAgICAgA=='); hush.loop = true; }
  hush?.play().catch(() => {});
  if (ctx && ctx.state === 'interrupted') { ctx.close().catch(() => {}); ctx = null; }
  ctx ||= new Context(); ctx.resume().catch(() => {});
}
function quiet() { for (const p of playing) try { p.gain.gain.setTargetAtTime(0, ctx.currentTime, .008); p.source.stop(ctx.currentTime + .06); } catch { /* 鳴り終わっている */ } playing = []; cancelAnimationFrame(frame); hush?.pause(); }
function sound(list, mark = false) {              // list: [[波形, 始まる秒]]。Sonus は1チャンネルの音を真ん中で鳴らすとき、左右に 0.707 ずつ出す
  quiet(); const t0 = ctx.currentTime + .03; let end = 0;
  for (const [x, at] of list) {
    const buffer = ctx.createBuffer(1, Math.max(1, x.length), 48000), source = ctx.createBufferSource(), gain = ctx.createGain(); buffer.copyToChannel(x, 0);
    gain.gain.value = Math.SQRT1_2; source.buffer = buffer; source.connect(gain); gain.connect(ctx.destination); source.start(t0 + at); playing.push({ source, gain }); end = Math.max(end, at + x.length / 48000);
  }
  began = t0; lasts = mark ? end : 0; if (mark) run();
  setTimeout(() => { if (ctx.currentTime >= t0 + end) hush?.pause(); }, (end + .5) * 1000);
}
function run() { const t = ctx.currentTime - began; drawWave(t >= 0 && t < lasts ? t : -1); if (t < lasts) frame = requestAnimationFrame(run); }
const pcm = (seed = 0) => quick.ask('render', { s: heard(), seed }).then(a => a.pcm);
async function play() {
  const mine = now; try { wake(); } catch (e) { return tell(e.message); }
  try {
    const times = +$('times').value, own = SE.seconds('sound', now.model.sound).seed, one = [];
    for (let i = 0; i < Math.min(4, times); ++i) one.push(await pcm(i ? own + i : 0));
    if (now !== mine) return;
    const gap = times === 8 ? .115 : one[0].length / 48000 + .25; sound(Array.from({ length: times }, (_, i) => [one[i % 4], i * gap]), times === 1);
    const at = ctx, from = ctx.currentTime; setTimeout(() => { if (ctx === at && at.currentTime === from) tell('端末が音を出させてくれませんでした。もう一度押してください。'); }, 1200);
  } catch (e) { tell('鳴らせませんでした: ' + e.message); }
}
let toldAt = 0;
function tell(text, id = 'tell') { $(id).textContent = text; const t = toldAt = performance.now(); if (text) setTimeout(() => { if (toldAt === t) $(id).textContent = ''; }, 6000); }

// ---------------------------------------------------------------- 開いている音
const heard = () => solo && now.model.layers[sel] ? { ...now.model, layers: now.model.layers.map((e, i) => ({ ...e, off: i !== sel })) } : now.model;
const clean = m => ({ ...m, layers: m.layers.map(({ off, ...e }) => e) });
const text = () => SE.format(now.model), same = () => text() === now.first.text && now.label === now.first.label;
const fileName = () => (now.label.trim() || now.model.name).replace(/[\\/:*?"<>|\s]+/g, '-').slice(0, 60);
function keep() {                                 // 途中の形はいつも残す。閉じても、ほかの音へ移っても消えない
  if (same() && !now.fresh) delete drafts[now.key]; else drafts[now.key] = { label: now.label, model: now.model, note: now.note, first: now.first, fresh: now.fresh, saved: now.saved };
  try { localStorage.setItem('se-drafts', JSON.stringify(drafts)); localStorage.setItem('se-open', JSON.stringify([set, now.key])); } catch { /* 保存できない所では開いている間だけ */ }
}
const sounds = id => id === MINE ? [...Object.entries(drafts).filter(([, d]) => d.fresh).map(([key, d]) => ({ id: key, label: d.label, note: d.note, text: d.first.text })), ...saved.map(s => ({ ...s, saved: true }))] : data.sets.find(s => s.id === id)?.sounds || [];
function open(item) {
  if (now) keep();
  const d = drafts[item.id], first = d?.first || { label: item.label, text: item.text };
  let model; try { model = d ? copy(d.model) : SE.parse(item.text); } catch (e) { return tell(`「${item.label}」の式を読めません: ${e.message}`); }
  if (now) now.gone = true;
  now = { key: item.id, label: d?.label ?? item.label, note: item.note || '', wav: item.wav, saved: item.saved || d?.saved, fresh: d?.fresh || item.fresh, model, first, back: [], ahead: [], ref: null };
  sel = 0; dot = 0; solo = false; shown = null; lanes = []; quiet(); $('result').replaceChildren();
  keep(); showAll(); draw(); loadRef();
}
function begin(label, model, note = '') {         // 新しい音。保存するまでは「自分の音」に下書きとして並ぶ
  const id = 'n' + Date.now().toString(36), t = SE.format(model); set = MINE;
  open({ id, label, note, text: t, fresh: true }); list();
}
function remember() { const s = JSON.stringify([now.label, now.model]); if (now.back.at(-1) !== s) now.back.push(s); if (now.back.length > 100) now.back.shift(); now.ahead = []; }
function step(from, to) { if (!from.length) return; to.push(JSON.stringify([now.label, now.model])); [now.label, now.model] = JSON.parse(from.pop()); sel = Math.min(sel, Math.max(0, now.model.layers.length - 1)); dot = 0; showAll(); draw(true); }
// change: 形を変えて描き直す。つまみを動かしている間は途中として呼び、離したら settle で鳴らす
let before = null;
function change(fn, done = true) { before ??= JSON.stringify([now.label, now.model]); fn(now.model); if (done) settle(); else draw(); }
function settle(sing = true) { if (before && before !== JSON.stringify([now.label, now.model])) { now.back.push(before); if (now.back.length > 100) now.back.shift(); now.ahead = []; } before = null; draw(sing); }

let busy = false, again = false, sing = false, checking = 0;
async function draw(loud = false) {
  keep(); list(); info(); sing ||= loud; if (busy) { again = true; return; }
  busy = true;
  do {
    again = false; const mine = now;
    try {
      const a = await quick.ask('render', { s: heard(), seed: 0, width: W, height: H }); if (now !== mine) { again = true; continue; }
      shown = a; lanes = a.lanes || []; drawWave(-1); shapes();
      if (sing && !again && $('auto').getAttribute('aria-pressed') === 'true' && ctx) { sound([[a.pcm, 0]], true); }
      if (!again) sing = false;
    } catch (e) { tell('計算できませんでした: ' + e.message); }
  } while (again);
  busy = false; clearTimeout(checking); checking = setTimeout(rules, 500);
}
async function rules() {
  const mine = now, t = text(); if (slow.wait.size) { checking = setTimeout(rules, 800); return; }
  const wrong = await slow.ask('check', { s: clean(now.model), bytes: new TextEncoder().encode(t).length }).catch(e => [e.message]); if (now !== mine || text() !== t) return;
  $('check').className = wrong.length ? 'bad' : ''; $('check').textContent = wrong.length ? 'ゲームに入れる前に直す所\n' + [...new Set(wrong.map(w => w.replace(/ \(乱数 \d+\)$/, '')))].map(w => '・' + w).join('\n') : 'ゲームに入れる音の決まりに合格（プチッと鳴らない、終わりで切れない、乱数を替えても同じ）';
}

// ---------------------------------------------------------------- 絵
function drawWave(t) {
  const c = $('wave'), g = c.getContext('2d'), r = window.devicePixelRatio || 1, w = c.clientWidth * r | 0, h = c.clientHeight * r | 0; if (!w || !g) return;
  if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
  g.clearRect(0, 0, w, h); if (!shown) return;
  const x = shown.pcm, top = h * .42, peak = Math.max(1e-4, SE.topOf(x)), sec = x.length / 48000;
  if (shown.picture) {
    shown.image ??= (() => { const k = el('canvas', { width: W, height: H }), q = k.getContext('2d'), im = q.createImageData(W, H), low = [26, 4, 10], mid = [255, 122, 77], hi = [255, 244, 238]; shown.picture.forEach((v, i) => { const f = v / 255, [a, b, u] = f < .7 ? [low, mid, (f / .7) ** 1.6] : [mid, hi, (f - .7) / .3]; for (let j = 0; j < 3; ++j) im.data[i * 4 + j] = a[j] + (b[j] - a[j]) * u; im.data[i * 4 + 3] = 255; }); q.putImageData(im, 0, 0); return k; })();
    g.imageSmoothingEnabled = true; g.drawImage(shown.image, 0, top, w, h - top);
  }
  g.fillStyle = '#fff4ee'; const per = x.length / w;
  for (let i = 0; i < w; ++i) { let lo = 0, up = 0; for (let k = i * per | 0; k < (i + 1) * per && k < x.length; ++k) { if (x[k] < lo) lo = x[k]; if (x[k] > up) up = x[k]; } const a = top / 2 - up / peak * top * .44, b = top / 2 - lo / peak * top * .44; g.fillRect(i, a, 1, Math.max(r, b - a)); }
  const tick = [.01, .02, .05, .1, .2, .5, 1, 2, 5].find(v => sec / v <= (w / r < 500 ? 5 : 10)) || 10; g.font = `${13 * r}px sans-serif`; g.fillStyle = '#e3b9b4';
  for (let s = tick; s < sec * .97; s += tick) { const p = s / sec * w; g.globalAlpha = .35; g.fillRect(p, 0, r, h); g.globalAlpha = 1; g.fillText(tick < 1 ? Math.round(s * 1000) + ' ms' : +s.toFixed(1) + ' 秒', p + 4 * r, 13 * r); }
  for (const [hz, n] of [[100, '100 Hz'], [1000, '1 kHz'], [10000, '10 kHz']]) { const y = top + (1 - Math.log(hz / 60) / Math.log(20000 / 60)) * (h - top); g.globalAlpha = .3; g.fillRect(0, y, w, r); g.globalAlpha = 1; g.fillText(n, 6 * r, y - 4 * r); }
  if (t >= 0) { g.fillStyle = '#ff7a4d'; g.fillRect(t / sec * w, 0, 2 * r, h); }
}
const hzText = v => v >= 1000 ? +(v / 1000).toFixed(2) + ' kHz' : Math.round(v) + ' Hz';
function about(e) {
  const v = SE.seconds(e.kind, e), W2 = SE.KINDS[e.kind].words;
  return e.kind === 'tone' ? hzText(v.hz) + (v.hz2 ? ' → ' + hzText(v.hz2) : '') : e.kind === 'thump' ? `${SE.plain(v.swell * 1000, 1)} ms` : e.kind === 'strike' ? `${W2.solid[2][v.solid]}の${W2.body[2][v.body]}${v.count > 1 ? ' ×' + v.count : ''}` : `${hzText(v.lo)}〜${hzText(v.hi)}`;
}
function parts() {
  $('lanes').replaceChildren(...now.model.layers.map((e, i) => {
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg'), path = document.createElementNS('http://www.w3.org/2000/svg', 'path'); svg.setAttribute('viewBox', '0 0 160 40'); svg.setAttribute('preserveAspectRatio', 'none'); svg.setAttribute('aria-hidden', 'true'); path.setAttribute('fill', 'currentColor'); svg.append(path);
    const name = SE.KINDS[e.kind].label, mute = el('button', { className: 'mute', onclick: () => { change(() => { if (e.off) delete e.off; else e.off = true; }); parts(); shapes(); } }), pick = el('button', { className: 'pick', onclick: () => { sel = i; dot = 0; parts(); shapes(); layer(); if (solo) draw(true); } }, el('span', {}, name, el('i', { textContent: about(e) })), svg);
    mute.setAttribute('aria-pressed', !e.off); mute.setAttribute('aria-label', `${i + 1}. ${name} ${about(e)} を鳴らす`); pick.setAttribute('aria-pressed', i === sel);
    return el('div', { className: 'part' + (i === sel ? ' sel' : '') + (e.off ? ' off' : '') }, mute, pick);
  }));
}
function shapes() { [...$('lanes').querySelectorAll('path')].forEach((p, i) => { const t = lanes[i]; if (!t) return; let a = '', b = ''; t.forEach((v, c) => { const y = v / 255 * 18; a += `L${c} ${(20 - y).toFixed(1)}`; b = `L${c} ${(20 + y + .6).toFixed(1)}` + b; }); p.setAttribute('d', 'M0 20' + a + b + 'z'); }); }

// ---------------------------------------------------------------- つまみ
const nice = v => { const p = Math.pow(10, Math.floor(Math.log10(v))), m = v / p; return p * (m < 2 ? 1 : m < 5 ? 2 : 5); };
function knob(id, [first, lo, hi, label, unit, note, how], get, put) {   // put(値, 離したか)。値が undefined なら「なし」
  const log = how === 'log', none = first < lo, len = now.model.sound.length ?? 1000, int = how.int; let max = how.max === 'length' ? len : how.max ?? hi, min = how.min ?? lo; max = Math.max(max, Math.min(hi, (get() ?? 0) * (log ? 1 : 1.5)));
  if (log && hi / lo > 1000 && unit !== 'Hz') max = Math.min(hi, Math.max(lo * 1000, (get() ?? 0) * 2));
  const grain = int ? 1 : log ? 0 : nice((max - min) / 400), tidy = v => int ? Math.round(v) : log ? +v.toPrecision(3) : +(Math.round(v / grain) * grain).toFixed(4);
  const pos = v => v === undefined ? 0 : log ? 1 + 999 * Math.log(SE.clamp(v, lo, max) / lo) / Math.log(max / lo) : (v - min) / (max - min) * 1000, val = p => log ? (none && p < 1 ? undefined : tidy(lo * Math.pow(max / lo, Math.max(0, p - 1) / 999))) : tidy(min + (max - min) * p / 1000);
  const range = el('input', { type: 'range', min: 0, max: 1000, step: log ? 1 : Math.max(.5, grain / (max - min) * 1000), id: id + '-r' }), num = el('input', { type: 'number', id, step: 'any', placeholder: none ? 'なし' : '', inputMode: min < 0 ? 'text' : 'decimal' });
  const write = (slide = true) => { const v = get(); num.value = v === undefined ? '' : SE.plain(v); if (slide) range.value = pos(v); }; write();
  range.setAttribute('aria-label', label);
  range.oninput = () => { put(val(+range.value), false); write(false); }; range.onchange = () => { put(val(+range.value), true); write(false); };
  num.onchange = () => { const v = num.value.trim(); if (v === '' && none) put(undefined, true); else if (v !== '' && isFinite(+v)) put(SE.clamp(int ? Math.round(+v) : +v, lo, hi), true); write(); };
  return el('div', { className: 'knob' }, el('label', { htmlFor: id, textContent: label }), el('span', { className: 'num' }, num, unit), range, ...(note ? [el('small', { textContent: note })] : []));
}
function knobs(kind, e, skip = []) {
  const d = SE.KINDS[kind], at = `se-k-${kind}-`, fix = () => { if (kind === 'noise' && SE.seconds(kind, e).hi <= SE.seconds(kind, e).lo) e.hi = Math.min(23000, (e.lo ?? 100) * 1.1); if (kind === 'grains' && SE.seconds(kind, e).hi < SE.seconds(kind, e).lo) e.hi = e.lo; if (kind === 'strike' && e.count > 1 && !(e.span > 0)) e.span = 300; };
  const set = (k, v, done) => change(() => { if (v === undefined) delete e[k]; else e[k] = v; fix(); }, done);
  const o = Object.entries(d.words || {}).map(([k, [first, label, names]]) => { const s = el('select', { id: at + k, onchange: () => { set(k, s.value, true); parts(); shapes(); layer(); } }, ...Object.entries(names).map(([v, t]) => new Option(t, v))); s.value = e[k] ?? first; return el('div', { className: 'knob' }, el('label', { htmlFor: at + k, textContent: label }), s); });
  if (d.env) o.push(knob(at + 'level', [0, -100, 24, '強さ', 'dB', '形を保ったまま上げ下げする', { min: -60, max: 12 }], () => Math.max(...e.env.map(p => p[1])), (v, done) => { change(() => { const by = v - Math.max(...e.env.map(p => p[1])); e.env.forEach(p => { p[1] = +SE.clamp(p[1] + by, -200, 40).toFixed(1); }); }, done); plot(); }));
  for (const k in d.keys) if (!skip.includes(k)) o.push(knob(at + k, d.keys[k], () => e[k] ?? (d.keys[k][0] < d.keys[k][1] ? undefined : d.keys[k][0]), (v, done) => { set(k, v, done); if (done) { parts(); shapes(); if (['lo', 'hi', 'count', 'span', 'length'].includes(k)) { kind === 'sound' ? whole() : layer(); } } }));
  return o;
}
function layer() {
  const e = now.model.layers[sel]; for (const id of ['solo', 'copy', 'drop']) $(id).disabled = !e;
  $('solo').setAttribute('aria-pressed', solo);
  if (!e) { $('what').textContent = '部品がありません'; $('kindnote').textContent = '左の「足す」から始めてください。'; $('env').hidden = true; $('knobs').replaceChildren(); return; }
  const d = SE.KINDS[e.kind]; $('what').textContent = `${sel + 1}. ${d.label}`; $('kindnote').textContent = d.about + '。'; $('env').hidden = !d.env; $('knobs').replaceChildren(...knobs(e.kind, e)); if (d.env) plot();
}
function whole() { now.model.room ||= {}; $('wknobs').replaceChildren(...knobs('sound', now.model.sound), ...knobs('room', now.model.room)); }

// ---------------------------------------------------------------- 強さの移り変わり。横は頭の方を広げた目盛り
let span = 100; const HI = 12, LO = -90;
const px = t => 24 + Math.sqrt(t / span) * ($('plot').clientWidth - 48), py = db => 14 + (HI - SE.clamp(db, LO, HI)) / (HI - LO) * 158, tx = x => SE.clamp((x - 24) / Math.max(1, $('plot').clientWidth - 48), 0, 1) ** 2 * span, ty = y => HI - (y - 14) / 158 * (HI - LO);
function plot(fixed = false) {
  const e = now.model.layers[sel]; if (!e?.env) return; dot = Math.min(dot, e.env.length - 1); if (!fixed) span = Math.max(50, e.env.at(-1)[0] * 1.1);
  const box = $('plot'), svg = box.querySelector('svg'), ns = 'http://www.w3.org/2000/svg', add = (tag, a, t) => { const n = document.createElementNS(ns, tag); for (const k in a) n.setAttribute(k, a[k]); if (t) n.textContent = t; svg.append(n); }; svg.replaceChildren();
  for (const db of [0, -30, -60]) { add('line', { x1: 0, x2: '100%', y1: py(db), y2: py(db), stroke: 'var(--mid)' }); add('text', { x: 4, y: py(db) - 3 }, db + ' dB'); }
  let last = -99; for (const t of [1, 10, 50, 100, 200, 500, 1000, 2000, 5000]) if (t < span && px(t) - last > 58) { last = px(t); add('line', { x1: px(t), x2: px(t), y1: 0, y2: 178, stroke: 'var(--mid)' }); add('text', { x: px(t) + 3, y: 194 }, t + ' ms'); }
  add('polyline', { points: e.env.map(p => px(p[0]) + ',' + py(p[1])).join(' '), fill: 'none', stroke: 'var(--ink)', 'stroke-width': 2 });
  const dots = [...box.querySelectorAll('.dot')]; while (dots.length > e.env.length) dots.pop().remove(); while (dots.length < e.env.length) { const b = el('button', { className: 'dot' }); grab(b, dots.length); box.append(b); dots.push(b); }
  dots.forEach((b, i) => { b.style.left = px(e.env[i][0]) + 'px'; b.style.top = py(e.env[i][1]) + 'px'; b.setAttribute('aria-pressed', i === dot); b.setAttribute('aria-label', `点 ${i + 1}: ${SE.plain(e.env[i][0], 1)} ms、${SE.plain(e.env[i][1], 1)} dB`); });
  if (document.activeElement !== $('pt')) $('pt').value = SE.plain(e.env[dot][0], 1); if (document.activeElement !== $('pdb')) $('pdb').value = SE.plain(e.env[dot][1], 1); $('pdrop').disabled = e.env.length < 3;
}
function move(i, t, db, done) { change(m => { const v = m.layers[sel].env; v[i] = [+SE.clamp(t, i ? v[i - 1][0] : 0, i + 1 < v.length ? v[i + 1][0] : 20000).toFixed(1), +SE.clamp(db, -200, 40).toFixed(1)]; }, done); plot(!done); }
function grab(b, i) {
  const point = () => now.model.layers[sel].env[i]; let from = null;
  b.onpointerdown = e => { e.preventDefault(); b.focus({ preventScroll: true }); b.setPointerCapture?.(e.pointerId); dot = i; from = [e.clientX, e.clientY, px(point()[0]), py(point()[1]), false]; plot(true); };
  b.onpointermove = e => { if (!from) return; const dx = e.clientX - from[0], dy = e.clientY - from[1]; if (!from[4] && Math.hypot(dx, dy) < 3) return; from[4] = true; move(i, tx(from[2] + dx), ty(from[3] + dy), false); };
  b.onpointerup = b.onpointercancel = () => { if (from?.[4]) { settle(); plot(); layerLevel(); } from = null; };
  b.onfocus = () => { if (dot !== i) { dot = i; plot(true); } };
  b.onkeydown = e => { const k = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, 1], ArrowDown: [0, -1] }[e.key]; if (!k) return; e.preventDefault(); const s = e.shiftKey ? 10 : 1; move(i, point()[0] + k[0] * s, point()[1] + k[1] * s, true); layerLevel(); };
}
function layerLevel() { const n = document.getElementById(`se-k-${now.model.layers[sel].kind}-level`); if (n) { const v = Math.max(...now.model.layers[sel].env.map(p => p[1])); n.value = SE.plain(v, 1); const r = document.getElementById(n.id + '-r'); r.value = SE.clamp((v + 60) / 72, 0, 1) * 1000; } }
$('pt').onchange = () => { const v = +$('pt').value; if ($('pt').value !== '' && isFinite(v)) move(dot, v, now.model.layers[sel].env[dot][1], true); $('pt').blur(); plot(); };
$('pdb').onchange = () => { const v = +$('pdb').value; if ($('pdb').value !== '' && isFinite(v)) move(dot, now.model.layers[sel].env[dot][0], v, true); $('pdb').blur(); plot(); layerLevel(); };
$('padd').onclick = () => { change(m => { const v = m.layers[sel].env, a = v[dot], b = v[dot + 1]; v.splice(dot + 1, 0, b ? [+((a[0] + b[0]) / 2).toFixed(1), +((a[1] + b[1]) / 2).toFixed(1)] : [+(a[0] + 50).toFixed(1), +(a[1] - 10).toFixed(1)]); ++dot; }); plot(); };
$('pdrop').onclick = () => { change(m => { const v = m.layers[sel].env; if (v.length > 2) v.splice(dot, 1); dot = Math.max(0, dot - 1); }); plot(); };

// ---------------------------------------------------------------- 棚と見出し
function list() {
  const ids = [...data.sets.map(s => [s.id, s.label]), [MINE, '自分の音']], here = sounds(set);
  $('sets').replaceChildren(...ids.map(([id, t]) => { const b = el('button', { textContent: t + (id === MINE && sounds(MINE).length ? ` ${sounds(MINE).length}` : ''), onclick: () => { set = id; const s = sounds(id); s.length ? open(s[0]) : list(); } }); b.role = 'tab'; b.setAttribute('role', 'tab'); b.setAttribute('aria-selected', id === set); return b; }));
  $('about').textContent = set === MINE ? (here.length ? '保存した音と、作りかけの音です。' : 'まだありません。下の「作る」から始めるか、ほかの組の音を直して保存してください。') : data.sets.find(s => s.id === set)?.about || '';
  $('list').replaceChildren(...here.map(s => { const b = el('button', { textContent: drafts[s.id]?.label || s.label, onclick: () => open(s) }); b.setAttribute('aria-pressed', s.id === now?.key); if (drafts[s.id]) { b.className = 'edited'; b.title = '直した所があり、まだ保存していません'; } return b; }));
}
function info() {
  const t = text(), edited = !same() || now.fresh; $('info').textContent = [now.note, `${SE.plain((now.model.sound.length ?? 1000) / 1000, 2)} 秒`, `部品 ${now.model.layers.length}`, `式 ${new TextEncoder().encode(t).length.toLocaleString()} バイト`].filter(Boolean).join(' · ');
  if (document.activeElement !== $('label')) $('label').value = now.label; if (document.activeElement !== $('src')) { $('src').value = t; $('err').textContent = ''; }
  $('undo').disabled = !now.back.length; $('redo').disabled = !now.ahead.length; $('state').textContent = !edited ? (now.saved ? '保存済み' : '') : now.saved ? '未保存の変更あり' : '未保存'; $('first').disabled = same(); $('saveas').hidden = !now.saved; $('del').hidden = !(now.saved || now.fresh); $('del').textContent = '消す';
}
function showAll() { list(); info(); parts(); shapes(); layer(); whole(); refs(); $('play').disabled = false; }

$('label').onchange = () => { change(m => { now.label = $('label').value.trim() || '名前のない音'; if (/^[\x21-\x7e]+$/.test(now.label) && !/[#=]/.test(now.label)) m.name = now.label; }, false); settle(false); };
$('play').onclick = $('play2').onclick = play;
$('auto').onclick = () => $('auto').setAttribute('aria-pressed', $('auto').getAttribute('aria-pressed') !== 'true');
const bgm = () => document.getElementById('play'), bgmOn = () => $('bgm').setAttribute('aria-pressed', bgm().getAttribute('aria-label') === '止める');
$('bgm').onclick = () => { if (bgm().disabled) return tell('BGM を読み込んでいます。少し待ってください。'); bgm().click(); bgmOn(); }; new MutationObserver(bgmOn).observe(bgm(), { attributes: true, attributeFilter: ['aria-label'] });
$('undo').onclick = () => step(now.back, now.ahead); $('redo').onclick = () => step(now.ahead, now.back);
$('first').onclick = () => { change(() => { now.label = now.first.label; now.model = SE.parse(now.first.text); }); sel = dot = 0; showAll(); };
$('all').onclick = () => { solo = false; change(m => m.layers.forEach(e => delete e.off)); parts(); layer(); };
$('solo').onclick = () => { solo = !solo; layer(); draw(true); };
$('copy').onclick = () => { change(m => m.layers.splice(sel + 1, 0, copy(m.layers[sel]))); ++sel; parts(); layer(); };
$('drop').onclick = () => { solo = false; change(m => m.layers.splice(sel, 1)); sel = Math.max(0, Math.min(sel, now.model.layers.length - 1)); dot = 0; parts(); layer(); };
const FRESH = { tone: { hz: 880, env: [[0, -60], [3, -12], [300, -60]] }, noise: { lo: 1000, hi: 6000, env: [[0, -60], [5, -20], [200, -60]] }, grains: {}, thump: {}, strike: { at: 2, solid: 'wood', damp: 0.02 } };
$('kind').replaceChildren(...SE.LAYERS.map(k => new Option(`${SE.KINDS[k].label}（${SE.KINDS[k].about}）`, k)));
$('add').onclick = () => { const kind = $('kind').value; change(m => m.layers.push({ kind, ...copy(FRESH[kind]) })); sel = now.model.layers.length - 1; dot = 0; parts(); layer(); $('lanes').scrollTop = 1e6; };
$('new').onclick = () => { const s = data.starts.find(x => x.id === $('start').value); begin(s.label, SE.parse(s.text), s.note); draw(true); };
$('src').oninput = () => { try { const m = SE.parse($('src').value); $('err').textContent = ''; change(() => { now.model = m; }, false); sel = Math.min(sel, Math.max(0, m.layers.length - 1)); dot = 0; parts(); layer(); whole(); } catch (e) { $('err').textContent = e.message; } };
$('src').onchange = () => settle();

// ---------------------------------------------------------------- 保存と書き出し
async function reload() { try { saved = (await HOST.list()).sort((a, b) => (b.at || 0) - (a.at || 0)); } catch { tell('保存した音を読み込めませんでした。開き直してください。'); } $('where').textContent = HOST.where + '。'; }
async function save(asNew) {
  const t = text(), label = now.label + (asNew ? ' 2' : ''), old = now.key, was = now; $('save').disabled = $('saveas').disabled = true; $('state').textContent = '保存しています';
  try {
    await HOST.ready; const id = await HOST.put(now.saved && !asNew ? now.key : undefined, { label, text: t }); await reload(); if (!saved.some(s => s.id === id)) saved.unshift({ id, label, text: t, at: Date.now() });
    const ref = was.ref, wav = was.wav; delete drafts[old]; if (now === was) { now = null; set = MINE; open({ ...saved.find(s => s.id === id), saved: true }); now.ref = ref; now.wav = wav; refs(); $('state').textContent = '保存しました'; } else { keep(); list(); }
  } catch (e) { info(); tell('保存できませんでした。直した形はこのブラウザに残っています。'); } finally { $('save').disabled = $('saveas').disabled = false; }
}
$('save').onclick = () => save(false); $('saveas').onclick = () => save(true);
$('del').onclick = async () => {
  if ($('del').textContent === '消す') { $('del').textContent = '本当に消す'; setTimeout(() => { $('del').textContent = '消す'; }, 4000); return; }
  const key = now.key; try { if (now.saved) await HOST.remove(key); } catch { return tell('消せませんでした。'); }
  delete drafts[key]; saved = saved.filter(s => s.id !== key); now = null; const s = sounds(MINE)[0] || sounds(set = data.sets[0].id)[0]; open(s);
};
$('clip').onclick = async () => { try { await navigator.clipboard.writeText(text()); tell('式をコピーしました', 'err'); } catch { tell('コピーできませんでした。式を選んでコピーしてください', 'err'); } };
const files = async (model, name) => [[name + '.wav', SE.wav((await quick.ask('render', { s: clean(model), seed: 0 })).pcm)], [name + '.se', SE.format(model)]];
async function give(b, name, make) { const t = b.textContent; b.disabled = true; b.textContent = '用意しています'; try { const r = await HOST.give(name, await make()); tell(r === 'saved' ? '書き出しました' : '書き出しをやめました', 'err'); } catch (e) { tell(e.message, 'err'); } b.disabled = false; b.textContent = t; }
$('give').onclick = () => give($('give'), fileName(), () => files(now.model, fileName()));
$('giveall').onclick = () => give($('giveall'), 'se-' + (data.sets.find(s => s.id === set)?.label || '自分の音').replace(/\s+/g, '-'), async () => { const o = [], used = new Set(); for (const s of sounds(set)) { const d = drafts[s.id], m = d ? d.model : SE.parse(s.text); let n = (d?.label || s.label).replace(/[\\/:*?"<>|\s]+/g, '-'), k = n, i = 2; while (used.has(k)) k = n + '-' + i++; used.add(k); o.push(...await files(m, k)); } return o; });

// ---------------------------------------------------------------- WAV と比べる
async function loadRef() { const mine = now; if (!mine.wav) return refs(); try { const r = await fetch(mine.wav); if (!r.ok) throw 0; mine.ref = { name: mine.wav.split('/').pop(), x: SE.readWav(await r.arrayBuffer()) }; } catch { /* WAV が無くても調整はできる */ } if (now === mine) refs(); }
function refs() { const r = now.ref; $('ref').textContent = r ? `元の WAV: ${r.name}（${(r.x.length / 48000).toFixed(2)} 秒）` : now.wav ? '元の WAV を読み込んでいます' : '元の WAV はまだありません。'; for (const id of ['fit', 'ha', 'hc', 'diff', 'hb']) $(id).disabled = !r; }
async function take(file) {
  const b = await file.arrayBuffer(), head = new Uint8Array(b, 0, Math.min(4, b.byteLength)), name = file.name.replace(/\.[^.]+$/, '');
  if (String.fromCharCode(...head) === 'RIFF') { const ref = { name: file.name, x: SE.readWav(b) }; if (ref.x.length > 12 * 48000) throw new Error('12 秒より長い WAV です。1つの音だけを切り出してください'); return { ref, name }; }
  return { model: SE.parse(new TextDecoder().decode(b).replace(/^\ufeff/, '')), name };
}
let asRef = false; $('open').onclick = () => { asRef = false; $('file').click(); }; $('wav').onclick = () => { asRef = true; $('file').click(); };
$('file').onchange = async () => {
  const f = $('file').files[0]; $('file').value = ''; if (!f) return;
  try { const got = await take(f); if (got.model) { begin(got.name, got.model); draw(); } else { if (!asRef) { begin(got.name, SE.parse('sound new length=400 peak=0.5\ntone hz=880 env=0:-60,3:-6,300:-60\n'), 'WAV から作る音'); tell('WAV を開きました。下の「数式の下書きを作る」で式にできます。'); } now.ref = got.ref; $('result').replaceChildren(); refs(); } }
  catch (e) { tell(`「${f.name}」を開けませんでした: ${e.message}`); }
};
const level = x => { const t = SE.topOf(x) || 1; return Float32Array.from(x, v => v * .7 / t); };
$('ha').onclick = () => { wake(); sound([[Float32Array.from(now.ref.x), 0]]); }; $('hb').onclick = async () => { wake(); sound([[await pcm(), 0]], true); };
$('hc').onclick = async () => { wake(); const a = level(now.ref.x), b = level(await pcm()), c = level(await pcm(SE.seconds('sound', now.model.sound).seed + 1)), g = .6; sound([[a, 0], [b, a.length / 48000 + g], [c, (a.length + b.length) / 48000 + 2 * g]]); tell('WAV、数式、乱数を替えた数式の順です。大きさはそろえています。'); };
async function compare() {
  const mine = now, t = text(); $('result').textContent = '測っています'; $('diff').disabled = true;
  try { const r = await slow.ask('compare', { wav: mine.ref.x, s: clean(mine.model) }); if (now !== mine) return;
    $('result').replaceChildren(el('b', { textContent: `平均の差 ${r.diff.toFixed(1)} dB` }), el('div', { textContent: r.wrong.length ? `目安は ${r.limit.toFixed(1)} dB 以下です。直す所があります。` : `目安の ${r.limit.toFixed(1)} dB 以下で、合格です。` }), el('ul', {}, ...[...r.wrong, `鳴っている長さ: ${Math.round(r.fall[0] * 1000)} → ${Math.round(r.fall[1] * 1000)} ms`, `高さの重心: ${hzText(r.centre[0])} → ${hzText(r.centre[1])}`, `乱数を替えただけの差: ${r.own.toFixed(1)} dB`].map(x => el('li', { textContent: x }))), el('p', { className: 'soft', textContent: '数字は目安です。最後は耳で決めてください。' })); if (text() !== t) $('result').append(el('p', { textContent: '測った後に式が変わっています。' }));
  } catch (e) { if (now === mine) $('result').textContent = '測れませんでした: ' + e.message; } finally { refs(); }
}
$('diff').onclick = compare;
$('fit').onclick = async () => {
  const mine = now; $('fit').disabled = true; $('stop').hidden = $('prog').hidden = false; $('prog').value = 0; $('result').textContent = '下書きを作っています。長い音や紙のような音は1分ほどかかることがあります。';
  try { const r = await slow.ask('fit', { wav: mine.ref.x, name: mine.model.name || 'sound', most: +$('most').value }, v => { $('prog').value = v; }); if (now !== mine) return;
    change(() => { now.model = r.sound; }); sel = dot = 0; solo = false; showAll(); await compare();
  } catch (e) { if (now === mine) $('result').textContent = e.message; } finally { $('stop').hidden = $('prog').hidden = true; refs(); }
};
$('stop').onclick = () => slow.quit();

// ---------------------------------------------------------------- 画面の行き来と始まり
const LEAD = { bgm: document.getElementById('lead').textContent, se: '部品を足して効果音を作ります。つまみを動かすと、その場で音が変わります。', inst: '6つの楽器をそれぞれ独立に単音試聴・音色調整できます。すべて数式だけで合成しています。' };
function view(id, push) {
  const active = id === 'se' || id === 'inst' ? id : 'bgm';
  document.getElementById('bgm-view').hidden = active !== 'bgm';
  document.getElementById('se-view').hidden = active !== 'se';
  const instEl = document.getElementById('inst-view'); if (instEl) instEl.hidden = active !== 'inst';
  document.getElementById('lead').textContent = LEAD[active];
  document.getElementById('v-bgm').setAttribute('aria-pressed', active === 'bgm');
  document.getElementById('v-se').setAttribute('aria-pressed', active === 'se');
  const vInst = document.getElementById('v-inst'); if (vInst) vInst.setAttribute('aria-pressed', active === 'inst');
  if (push) location.hash = active;
  if (active === 'se' && now) { drawWave(-1); plot(); }
  if (active !== 'se') quiet();
  dispatchEvent(new CustomEvent('sound-room:view', { detail: { id: active } }));
}
document.getElementById('v-bgm').onclick = () => view('bgm', true); document.getElementById('v-se').onclick = () => view('se', true);
{ const b = document.getElementById('v-inst'); if (b) b.onclick = () => view('inst', true); }
addEventListener('hashchange', () => view(location.hash.slice(1)));
addEventListener('resize', () => { if (now && !document.getElementById('se-view').hidden) { drawWave(-1); plot(true); } });
addEventListener('keydown', e => { if (document.getElementById('se-view').hidden || e.defaultPrevented || /INPUT|TEXTAREA|SELECT|BUTTON/.test(e.target.tagName)) return; if (e.key === ' ') { e.preventDefault(); play(); } if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'z') { e.preventDefault(); (e.shiftKey ? $('redo') : $('undo')).click(); } });
async function start(hot) {
  view(location.hash.slice(1));
  let last = null; try { drafts = JSON.parse(localStorage.getItem('se-drafts') || '{}'); last = JSON.parse(localStorage.getItem('se-open') || 'null'); } catch { drafts = {}; }
  if (hot?.drafts) { drafts = hot.drafts; last = hot.last; }
  const r = await fetch('sounds.json'); if (!r.ok) throw new Error('効果音のデータ (sounds.json) がありません'); data = await r.json();
  $('start').replaceChildren(...data.starts.map(s => new Option(s.label, s.id))); set = data.sets[0].id;
  await reload();
  const go = () => { if (last) { const s = sounds(last[0]).find(x => x.id === last[1]); if (s) { set = last[0]; open(s); return true; } } return false; };
  const found = go(); if (!found) open(sounds(set)[0]);
  HOST.ready.then(async () => { await reload(); if (!found && last) go(); else if (now) list(); });
  window.claude?.hot?.snapshot?.(() => ({ drafts, last: [set, now?.key] }));
}
const go = d => start(d).catch(e => { view(location.hash.slice(1)); $('tell').textContent = '効果音の画面を始められませんでした: ' + e.message; });
if (window.claude?.hot?.ready) window.claude.hot.ready(go); else go(window.claude?.hot?.data ?? {});
}
