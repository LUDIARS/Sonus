'use strict';
{
const $ = id => document.getElementById(id);
const decode = s => Uint8Array.from(atob(s), c => c.charCodeAt(0));
const BLOCK = 2048;

// The numbers of snd_score_tone, in its order; partial_db sits between brightness and wander.
const KNOBS = [
  ['level_db', '強さ', -30, 12, .5, 0, 'dB'], ['brightness_db', '明るさ', -12, 12, .5, 0, 'dB/oct'], ['wander', 'ゆらぎ', 0, 4, .05, 1, '倍'],
  ['vibrato_cents', 'ビブラートの深さ', 0, 100, 1, 0, 'cent'], ['vibrato_hz', 'ビブラートの速さ', 2, 10, .1, 5.2, 'Hz'], ['soften_s', '立ち上がりのやわらかさ', 0, .5, .01, 0, '秒'],
  ['ring', '余韻', .1, 4, .05, 1, '倍'], ['strike', '弾く音・息の音', 0, 4, .05, 1, '倍'], ['beat_cents', 'うなり', 0, 30, .5, 0, 'cent'], ['touch', '強弱のつきかた', 0, 2, .05, 1, '倍']];
const plain = () => ({ ...Object.fromEntries(KNOBS.map(k => [k[0], k[5]])), partial_db: Array(8).fill(0) });
const PRESETS = [
  ['そのまま', {}],
  ['やわらかい', { brightness_db: -4, strike: .4, soften_s: .01, ring: 1.3 }],
  ['古い箱', { wander: 3, beat_cents: 9, vibrato_cents: 9, vibrato_hz: 3.2, brightness_db: -2, strike: 1.8, ring: .7 }],
  ['ガラス', { brightness_db: 4, partial_db: [0, -6, 3, 6, 4, 3, 0, 0], ring: 1.8, strike: .3, beat_cents: 3 }],
  ['遠くの部屋', { level_db: -7, brightness_db: -7, strike: 0, ring: 2.2, soften_s: .03, wander: 1.6 }]];

let data, engine, ctx, hush, out, scope, timer, frame;
let current = 0, target = -1, playing = false, next = 0, marks = [], filming = false;
let on = [], waiting = new Set(), solo = null,                 // solo -1: only the trial phrase
   tones = {};
const song = () => data.songs[current];
const wayIndex = i => data.songs.length + i;          // engine index of the lead-in to song i
const openingIndex = () => 2 * data.songs.length;

// ---------------------------------------------------------------- engine
function give(bytes) {
  const p = engine.mem(bytes.length);
  new Uint8Array(engine.memory.buffer, p, bytes.length).set(bytes);
  return p;
}
async function boot() {
  const answer = await fetch('songs.json');
  if (!answer.ok) throw new Error('曲のデータ (songs.json) がありません');
  data = await answer.json();
  data.tones = { ...data.tones, ...data.saved };       // Ergo Studio puts can_save and saved in
  const module = await WebAssembly.instantiate(decode(BGM_ENGINE), {});
  engine = module.instance.exports;
  engine._initialize();
  if (data.instruments) { const b = decode(data.instruments); engine.instruments(give(b), b.length); }
  const load = (i, s) => { const b = decode(s); if (engine.song(i, give(b), b.length)) throw new Error('曲データを読めません'); };
  data.songs.forEach((s, i) => { load(i, s.score); if (s.way) load(wayIndex(i), s.way); });
  if (data.opening) load(openingIndex(), data.opening.score);
  if (data.audition) load(openingIndex() + 1, data.audition.score);
  on = data.songs.map(s => new Set(s.moods[s.start][1]));
  tones = Object.fromEntries(Object.entries(data.tones || {}).map(([k, v]) => [k, { ...plain(), ...v }]));
  if (!data.can_save) try { Object.assign(tones, JSON.parse(localStorage.getItem('bgm-tones') || '{}')); } catch { /* no storage here */ }
  $('title').textContent = data.title;
  $('notice').textContent = data.notice;
  const names = new Map();
  data.songs.forEach(s => s.parts.forEach(p => { if (!p.drums) names.set(p.name, p.label); }));
  $('who').replaceChildren(...[...names].map(([v, t]) => new Option(t, v)));
  $('who').value = names.has(data.tune) ? data.tune : [...names.keys()][0];
  if (data.opening) film();
  if (data.can_save) $('save').hidden = false;
  show();
  knobs();
  tell('');
  $('play').disabled = $('begin').disabled = $('try').disabled = $('solo').disabled = false;
}
function sendTone(name) {
  const t = tones[name] || plain();
  const f = [t.level_db, t.brightness_db, ...t.partial_db, t.wander, t.vibrato_cents, t.vibrato_cents > 0 ? t.vibrato_hz : 0, t.soften_s, t.ring, t.strike, t.beat_cents, t.touch];
  const s = give(new TextEncoder().encode(name + '\0')), p = give(new Uint8Array(new Float32Array(f.slice(0, 18)).buffer));
  engine.tone(s, p);
  engine.release(s); engine.release(p);
}
const mask = () => [...(solo !== null ? new Set([solo]) : on[current])].reduce((m, i) => m | 1 << i, 0);

// ---------------------------------------------------------------- sound
function pump() {
  while (next < ctx.currentTime + .3) {
    const q = engine.render(BLOCK), b = ctx.createBuffer(2, BLOCK, ctx.sampleRate);
    b.copyToChannel(new Float32Array(engine.memory.buffer, q, BLOCK), 0);
    b.copyToChannel(new Float32Array(engine.memory.buffer, q + 4096 * 4, BLOCK), 1);
    const s = ctx.createBufferSource();
    s.buffer = b; s.connect(out);
    next = Math.max(next, ctx.currentTime + .05);
    s.start(next);
    next += BLOCK / ctx.sampleRate;
    const at = engine.now();
    marks.push({ end: next, song: at, beat: engine.tick() / 960, live: at < data.songs.length ? data.songs[at].parts.map((_, i) => engine.playing(at, i) === 1) : null });
  }
}
// Everything up to resume() has to happen inside the tap itself, or a phone keeps the page silent.
function wake() {
  const Context = window.AudioContext || window.webkitAudioContext;
  if (navigator.audioSession) navigator.audioSession.type = 'playback';   // iPhone: heard also with the ring switch off
  else if (!hush && /iP(hone|ad|od)/.test(navigator.userAgent)) {          // older iPhones: a silent media element does the same
    hush = new Audio('data:audio/wav;base64,UklGRiwAAABXQVZFZm10IBAAAAABAAEAQB8AAEAfAAABAAgAZGF0YQgAAACAgICAgICAgA==');
    hush.loop = true;
  }
  hush?.play().catch(() => {});
  if (ctx && ctx.state !== 'running') { ctx.close().catch(() => {}); ctx = null; }  // one the phone has interrupted never comes back
  if (!ctx) {
    ctx = new Context();
    if (ctx.sampleRate < 22050 || ctx.sampleRate > 192000) { ctx.close(); ctx = new Context({ sampleRate: 48000 }); }
    const mine = ctx;
    mine.onstatechange = () => { if (playing && mine === ctx && mine.state !== 'running') mine.resume().catch(() => {}); };
  }
  ctx.resume().catch(() => {});
}
function tell(text) { $('load').textContent = text; $('load').hidden = !text; }
function play() {
  tell('');
  try { wake(); startSound(); } catch (e) { if (playing) stop(); tell('再生できませんでした: ' + e.message); return; }
  const mine = ctx, from = ctx.currentTime;
  setTimeout(() => { if (playing && ctx === mine && ctx.currentTime === from) { stop(); tell('端末が音を出させてくれませんでした。もう一度 ▶ を押してください。'); } }, 1500);
}
function startSound() {
  out = ctx.createGain(); scope = ctx.createAnalyser(); scope.fftSize = 2048;
  out.connect(scope); scope.connect(ctx.destination);
  marks = []; next = ctx.currentTime + .08;
  const failed = engine.start(current, mask(), Math.round(ctx.sampleRate));
  if (failed) throw new Error(`音源を始められません (${failed}、${ctx.sampleRate} Hz)`);
  if (+$('room').value !== song().room) engine.room(+$('room').value);
  engine.speed($('speed').value / 100);
  Object.keys(tones).forEach(sendTone);
  playing = true;
  pump();
  timer = setInterval(pump, 60);
  icon();
  frame = requestAnimationFrame(tick);
}
function stop() {
  playing = false; filming = false; target = -1;
  clearInterval(timer); cancelAnimationFrame(frame);
  hush?.pause();
  if (out) { const o = out; o.gain.setTargetAtTime(0, ctx.currentTime, .04); setTimeout(() => o.disconnect(), 400); }
  waiting.clear();
  $('cues').lastElementChild.style.width = 0;
  $('head').firstElementChild.style.left = 0;
  icon(); state(); tabs();
}
function tick() {
  if (!playing) return;
  while (marks.length > 1 && marks[0].end < ctx.currentTime) marks.shift();
  const m = marks[0];
  if (m && m.song >= 0 && m.song < data.songs.length) {
    if (m.song !== current) {                          // the next song has begun
      current = m.song; target = -1; filming = false; solo = null;
      on[current] = new Set(song().parts.keys());
      waiting.clear();
      $('cues').lastElementChild.style.width = 0;
      show();
    }
    $('head').firstElementChild.style.left = Math.min(100, m.beat / song().beats * 100) + '%';
    let changed = false;
    const want = solo !== null ? new Set([solo]) : on[current];
    waiting.forEach(i => { if (m.live[i] === want.has(i)) { waiting.delete(i); changed = true; } });
    if (changed) state();
  } else if (m) {
    $('head').firstElementChild.style.left = '0';
    $('info').textContent = target >= 0 ? `${data.songs[target].name} へ` : '';
    if (filming) $('cues').lastElementChild.style.width = Math.min(100, m.beat / 16 * 100) + '%';
  }
  draw();
  frame = requestAnimationFrame(tick);
}
function draw() {
  const c = $('scope'), g = c.getContext('2d'), w = c.clientWidth * devicePixelRatio | 0, h = 120 * devicePixelRatio | 0;
  if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
  g.clearRect(0, 0, w, h);
  const x = new Float32Array(2048); scope.getFloatTimeDomainData(x);
  let at = 0, peak = .05;
  while (at < 900 && !(x[at] <= 0 && x[at + 1] > 0)) ++at;   // a steady picture starts at a rising zero
  x.forEach(v => { peak = Math.max(peak, Math.abs(v)); });
  g.beginPath(); g.lineWidth = 2 * devicePixelRatio; g.strokeStyle = '#fff4ee';
  for (let i = 0; i < 1000; ++i) g.lineTo(i / 999 * w, h / 2 - x[at + i] / peak * h * .42);
  g.stroke();
}

// ---------------------------------------------------------------- from song to song
function go(i) {
  if (i === current && target < 0) return;
  if (!playing) { current = i; solo = null; show(); return; }
  const s = data.songs[i], bridge = +$('way').value && s.way ? wayIndex(i) : -1;
  if (engine.change(i, bridge, +$('when').value, s.entry * 960, 1, bridge < 0 ? 2 : 1)) return say('いまは切り替えられません。少し待ってください。');
  target = i; filming = false; tabs();
}
async function begin() {
  const o = data.opening;
  if (!playing || current !== o.from) { if (playing) stop(); current = o.from; solo = null; show(); play(); await new Promise(r => setTimeout(r, 4000)); if (!playing) return; }
  if (engine.change(o.to, openingIndex(), 0, 0, 0, .8)) return;
  target = o.to; filming = true; tabs();
}
function film() {
  const o = data.opening;
  $('film').hidden = false;
  $('filmnote').textContent = o.note;
  $('cues').prepend(...o.cues.map(([t, label], i) => {
    const e = document.createElement('span'), n = document.createElement('em');
    n.textContent = t.toFixed(2) + ' 秒'; e.append(n, label);
    e.style.left = t / o.seconds * 100 + '%'; e.style.paddingTop = i % 3 * 40 + 'px';
    if (t / o.seconds > .7) { e.style.transform = 'translateX(-100%)'; e.style.borderLeft = '0'; e.style.borderRight = '2px solid'; e.style.padding = `${i % 3 * 40}px 6px 0 0`; e.style.textAlign = 'right'; }
    return e;
  }));
}

// ---------------------------------------------------------------- picture
function icon() {
  $('glyph').setAttribute('d', playing ? 'M5 4h5v16H5zM14 4h5v16h-5z' : 'M6 3l15 9-15 9z');
  $('play').setAttribute('aria-label', playing ? '止める' : '再生');
}
function tabs() {
  [...$('tunes').children].forEach((b, i) => { b.setAttribute('aria-selected', i === current); b.classList.toggle('next', i === target); });
}
function show() {
  const s = song();
  $('tunes').replaceChildren(...data.songs.map((d, i) => { const b = document.createElement('button'); b.role = 'tab'; b.textContent = d.tab; b.onclick = () => go(i); return b; }));
  tabs();
  $('name').textContent = s.name;
  $('info').textContent = `${s.desc} · データ ${s.bytes.toLocaleString()} バイト`;
  $('moods').replaceChildren(...s.moods.map(([n, m]) => { const b = document.createElement('button'); b.textContent = n; b.onclick = () => { if (waiting.size) return; solo = null; s.parts.forEach((_, i) => set(i, m.includes(i))); state(); }; return b; }));
  $('sec').replaceChildren(...s.sections.map(([b, n], i) => { const e = document.createElement('span'), to = (s.sections[i + 1] || [s.beats])[0]; e.textContent = n; e.style.left = b / s.beats * 100 + '%'; e.style.width = (to - b) / s.beats * 100 + '%'; return e; }));
  $('lanes').replaceChildren(...s.parts.map((p, i) => {
    const b = document.createElement('button'), t = document.createElement('span');
    b.className = 'lane' + (p.voice ? ' voice' : '');
    t.append(p.label, document.createElement('i'));
    const ks = p.notes.map(n => n[2]), lo = Math.min(...ks), hi = Math.max(...ks, lo + 6), ns = 'http://www.w3.org/2000/svg';
    const g = document.createElementNS(ns, 'svg'), d = document.createElementNS(ns, 'path');
    g.setAttribute('viewBox', `0 0 ${s.beats * 4} 40`); g.setAttribute('preserveAspectRatio', 'none');
    d.setAttribute('fill', 'currentColor');
    d.setAttribute('d', p.notes.map(n => { const l = Math.max(.8, n[1]); return `M${n[0]} ${(35 - (n[2] - lo) / (hi - lo) * 30).toFixed(1)}h${l}v2.6h-${l}z`; }).join(''));
    g.append(d); b.append(t, g);
    b.onclick = () => { if (solo !== null) unsolo(); if (!waiting.has(i)) set(i, !on[current].has(i)); state(); };
    return b;
  }));
  $('room').value = s.room;
  waiting.clear();
  state();
}
function state() {
  const s = song(), want = solo !== null ? new Set([solo]) : on[current];
  [...$('lanes').children].forEach((e, i) => {
    const v = want.has(i), w = waiting.has(i);
    e.setAttribute('aria-pressed', v); e.classList.toggle('wait', w);
    e.querySelector('i').textContent = w ? (v ? 'まもなく入る' : 'まもなく抜ける') : v ? s.parts[i].role : 'お休み';
  });
  [...$('moods').children].forEach((e, k) => { const m = s.moods[k][1]; e.setAttribute('aria-pressed', solo === null && m.length === on[current].size && m.every(i => on[current].has(i))); });
  $('try').hidden = !data.audition || data.audition.name !== $('who').value;
  $('try').setAttribute('aria-pressed', solo === -1);
  $('solo').setAttribute('aria-pressed', solo !== null && solo !== -1);
  $('solo').disabled = !s.parts.some(p => p.name === $('who').value);
}
function push(i, v, timing) { if (!playing) return; engine.part(current, i, v ? 1 : 0, timing); waiting.add(i); }
function set(i, v) { if (on[current].has(i) === v) return; v ? on[current].add(i) : on[current].delete(i); push(i, v, +$('when').value); }
function unsolo() { const k = solo; solo = null; if (k === -1 && playing) engine.audition(-1); song().parts.forEach((_, i) => { if (on[current].has(i) !== (i === k)) push(i, on[current].has(i), 0); }); }

// ---------------------------------------------------------------- voicing
let toldAt = 0;
function say(text) { $('said').textContent = text; const t = toldAt = Date.now(); setTimeout(() => { if (toldAt === t) $('said').textContent = ''; }, 5000); }
const tone = () => tones[$('who').value] ??= plain();
function keep() {
  sendTone0($('who').value);
  if (!data.can_save) try { localStorage.setItem('bgm-tones', JSON.stringify(tones)); } catch { /* no storage here */ }
}
const sendTone0 = name => { if (playing) sendTone(name); };
function knobs() {
  const t = tone();
  $('partials').replaceChildren(...t.partial_db.map((v, i) => {
    const l = document.createElement('label'), r = document.createElement('input');
    Object.assign(r, { type: 'range', min: -40, max: 24, step: 1, value: v, id: 'p' + i }); r.setAttribute('aria-label', `部分音 ${i + 1}`);
    r.oninput = () => { tone().partial_db[i] = +r.value; keep(); };
    l.append(r, i === 7 ? '8〜' : String(i + 1)); return l;
  }));
  $('knobs').replaceChildren(...KNOBS.map(([k, label, min, max, step, , unit]) => {
    const l = document.createElement('label'), n = document.createElement('span'), r = document.createElement('input');
    Object.assign(r, { type: 'range', min, max, step, value: t[k], id: 'k-' + k });
    const write = () => { n.textContent = ` ${+(+r.value).toFixed(2)} ${unit}`; };
    r.oninput = () => { tone()[k] = +r.value; write(); keep(); };
    write(); l.append(label, n, r); return l;
  }));
  $('presets').replaceChildren(...PRESETS.map(([n, p]) => { const b = document.createElement('button'); b.textContent = n; b.onclick = () => { tones[$('who').value] = { ...plain(), ...p, partial_db: [...(p.partial_db || plain().partial_db)] }; keep(); knobs(); }; return b; }));
  if (data) state();
}
$('who').onchange = () => { if (solo !== null) unsolo(); knobs(); };
$('reset').onclick = () => { const n = $('who').value; tones[n] = { ...plain(), ...((data.tones || {})[n] || {}) }; keep(); knobs(); };
const changed = () => Object.fromEntries(Object.entries(tones).filter(([, t]) => JSON.stringify(t) !== JSON.stringify(plain())));
$('copy').onclick = async () => { try { await navigator.clipboard.writeText(JSON.stringify(changed(), null, 1)); say('コピーしました'); } catch { say('コピーできませんでした'); } };
$('save').onclick = async () => {
  try {
    const r = await fetch('api/tones', { method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(changed()) });
    say(r.ok ? '保存しました' : '保存できませんでした');
  } catch { say('保存できませんでした'); }
};
$('try').onclick = async () => {
  if (solo === -1) { unsolo(); state(); return; }
  if (solo !== null) unsolo();
  const was = on[current];
  solo = -1;
  if (!playing) play();
  else song().parts.forEach((_, i) => { if (was.has(i)) push(i, false, 0); });
  if (playing) engine.audition(openingIndex() + 1);
  else solo = null;
  state();
};
$('solo').onclick = () => {
  if (solo !== null) { const only = solo !== -1; unsolo(); if (only) { state(); return; } }
  const k = song().parts.findIndex(p => p.name === $('who').value);
  if (k < 0) return;
  const was = on[current];
  solo = k;
  song().parts.forEach((_, i) => { if (was.has(i) !== (i === k)) push(i, i === k, 0); });
  state();
};
$('play').onclick = () => playing ? stop() : play();
$('begin').onclick = begin;
$('room').onchange = () => { if (playing) engine.room(+$('room').value); };
$('speed').oninput = () => { $('sp').textContent = $('speed').value + '%'; if (playing) engine.speed($('speed').value / 100); };
boot().catch(e => tell('始められませんでした: ' + e.message));
}
