'use strict';
// 楽器の単音試聴・音色調整の画面（#inst）。
// 既存の app.js (Ergo 共用) や songs.json に触れず、独立した WASM インスタンスで 6 楽器を合成・試聴する。
{
  const $ = id => document.getElementById('inst-' + id);
  const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids); return e; };
  const decode = s => Uint8Array.from(atob(s), c => c.charCodeAt(0));
  const STORAGE_TONES = 'inst-tones', STORAGE_VOL = 'inst-volume';

  const byId = id => INST.INSTRUMENTS.find(x => x.id === id) || INST.INSTRUMENTS[0];
  let engine = null, ctx = null, masterGain = null, hush = null, activeSource = null, activeGain = null;
  let playing = false, beganAt = 0, lasts = 0, raf = 0, lastRender = null, toldAt = 0, saidAt = 0;

  let currentId = INST.INSTRUMENTS[0].id;
  let volume = 0.8;
  const tones = Object.fromEntries(INST.INSTRUMENTS.map(i => [i.id, INST.plainTone()]));
  const keys = Object.fromEntries(INST.INSTRUMENTS.map(i => [i.id, i.defaultKey]));
  const lens = Object.fromEntries(INST.INSTRUMENTS.map(i => [i.id, i.durTicks]));
  let velocity = 100, roomMode = 0;

  function loadSaved() {
    try {
      const raw = JSON.parse(localStorage.getItem(STORAGE_TONES) || '{}');
      for (const inst of INST.INSTRUMENTS) {
        if (raw && raw[inst.id] && typeof raw[inst.id] === 'object') {
          const base = INST.plainTone(), saved = raw[inst.id];
          const partials = Array.isArray(saved.partial_db) && saved.partial_db.length === 8 ? saved.partial_db.map(Number) : base.partial_db;
          tones[inst.id] = { ...base, ...saved, partial_db: partials };
        }
      }
      const savedVol = localStorage.getItem(STORAGE_VOL);
      if (savedVol !== null && savedVol !== '') {
        const v = Number(savedVol);
        if (isFinite(v) && v >= 0 && v <= 1) volume = v;
      }
    } catch { /* 保存を許さないブラウザではメモリ内だけ */ }
  }
  function saveTones() {
    try { localStorage.setItem(STORAGE_TONES, JSON.stringify(tones)); } catch { /* noop */ }
  }
  function saveVolume() {
    try { localStorage.setItem(STORAGE_VOL, String(volume)); } catch { /* noop */ }
  }

  function tell(msg) {
    const n = $('tell'); if (!n) return;
    n.textContent = msg;
    const t = toldAt = Date.now();
    if (msg) setTimeout(() => { if (toldAt === t) n.textContent = ''; }, 5000);
  }
  function say(msg) {
    const n = $('said'); if (!n) return;
    n.textContent = msg;
    const t = saidAt = Date.now();
    if (msg) setTimeout(() => { if (saidAt === t) n.textContent = ''; }, 4000);
  }

  // ---------------------------------------------------------------- 音声出力（iPhone 消音スイッチ対策は app.js / se-app.js と同じ）
  function wake() {
    const Context = window.AudioContext || window.webkitAudioContext;
    if (!Context) throw new Error('このブラウザは音を出せません');
    if (navigator.audioSession) navigator.audioSession.type = 'playback';
    else if (!hush && /iP(hone|ad|od)/.test(navigator.userAgent)) {
      hush = new Audio('data:audio/wav;base64,UklGRiwAAABXQVZFZm10IBAAAAABAAEAQB8AAEAfAAABAAgAZGF0YQgAAACAgICAgICAgA==');
      hush.loop = true;
    }
    hush?.play().catch(() => {});
    if (ctx && ctx.state === 'interrupted') { ctx.close().catch(() => {}); ctx = null; masterGain = null; }
    if (!ctx) {
      ctx = new Context();
      if (ctx.sampleRate < 22050 || ctx.sampleRate > 192000) { ctx.close().catch(() => {}); ctx = new Context({ sampleRate: 48000 }); }
      masterGain = ctx.createGain();
      masterGain.gain.value = volume;
      masterGain.connect(ctx.destination);
    }
    ctx.resume().catch(() => {});
  }

  function stopAudio(silentNotice = false) {
    playing = false;
    cancelAnimationFrame(raf);
    if (activeGain && ctx) {
      try {
        activeGain.gain.setTargetAtTime(0, ctx.currentTime, 0.015);
        activeSource?.stop(ctx.currentTime + 0.06);
      } catch { /* 既に止まっている */ }
    }
    activeSource = null;
    activeGain = null;
    hush?.pause();
    updateTransport();
    drawWave(-1);
    if (silentNotice) say('停止しました');
  }

  function updateTransport() {
    const stopBtn = $('stop');
    const playBtn = $('play');
    if (stopBtn) stopBtn.disabled = !playing;
    if (playBtn) playBtn.setAttribute('aria-pressed', playing);
  }

  function synthesizeCurrent() {
    if (!engine) return null;
    const inst = byId(currentId);
    const key = keys[inst.id];
    const durTicks = lens[inst.id];
    const sr = ctx ? Math.round(ctx.sampleRate) : 48000;
    const r = engine.renderNote(inst, {
      key,
      velocity,
      durTicks,
      tailTicks: inst.tailTicks,
      room: roomMode,
      sampleRate: sr,
      tone: tones[inst.id]
    });
    const m = INST.measureWaveform(r.mono, r.sampleRate, INST.keyHz(key));
    lastRender = { ...r, ...m, inst, key };
    updateMetrics();
    drawWave(-1);
    return lastRender;
  }

  function playNote() {
    tell('');
    if (!engine) return tell('音源を読み込んでいます。少し待ってください。');
    try { wake(); } catch (e) { return tell(e.message); }
    try {
      stopAudio(false);
      const r = synthesizeCurrent();
      if (!r) return;
      const buf = ctx.createBuffer(2, r.frames, r.sampleRate);
      buf.copyToChannel(r.left, 0);
      buf.copyToChannel(r.right, 1);
      const src = ctx.createBufferSource();
      const noteGain = ctx.createGain();
      noteGain.gain.value = 1;
      src.buffer = buf;
      src.connect(noteGain);
      noteGain.connect(masterGain);
      const t0 = ctx.currentTime + 0.02;
      src.start(t0);
      activeSource = src;
      activeGain = noteGain;
      playing = true;
      beganAt = t0;
      lasts = r.seconds;
      updateTransport();
      const mine = src;
      src.onended = () => {
        if (activeSource === mine) {
          activeSource = null; activeGain = null; playing = false;
          cancelAnimationFrame(raf); hush?.pause(); updateTransport(); drawWave(-1);
        }
      };
      const step = () => {
        if (!playing || activeSource !== mine) return;
        const elapsed = ctx.currentTime - beganAt;
        if (elapsed >= lasts) {
          playing = false; activeSource = null; activeGain = null;
          hush?.pause(); updateTransport(); drawWave(-1); return;
        }
        drawWave(elapsed >= 0 ? elapsed : 0);
        raf = requestAnimationFrame(step);
      };
      raf = requestAnimationFrame(step);
    } catch (e) {
      tell('再生できませんでした: ' + e.message);
    }
  }

  // ---------------------------------------------------------------- 波形描画と計測表示
  function updateMetrics() {
    const box = $('metrics');
    if (!box) return;
    if (!lastRender) { box.textContent = '音源を読み込んでいます'; return; }
    const { inst, key, peak, t20ms, t40ms, scoreBytes } = lastRender;
    const hz = INST.keyHz(key).toFixed(1);
    const d20 = t20ms >= 0 ? `${t20ms} ms` : '継続';
    const d40 = t40ms >= 0 ? `${t40ms} ms` : '継続';
    box.replaceChildren(
      el('span', { textContent: `音高: ${INST.keyName(key)} (${hz} Hz)` }),
      el('span', { textContent: `GM ${inst.gm} (${inst.gmName})` }),
      el('span', { textContent: `ピーク: ${peak.toFixed(3)}` }),
      el('span', { textContent: `減衰 -20dB: ${d20} / -40dB: ${d40}` }),
      el('span', { textContent: `単音データ: ${scoreBytes} B` })
    );
  }

  function drawWave(t) {
    const c = $('wave');
    if (!c) return;
    const g = c.getContext('2d');
    const dpr = window.devicePixelRatio || 1;
    const w = (c.clientWidth * dpr) | 0, h = (c.clientHeight * dpr) | 0;
    if (!w || !h || !g) return;
    if (c.width !== w || c.height !== h) { c.width = w; c.height = h; }
    g.clearRect(0, 0, w, h);
    if (!lastRender) return;
    const x = lastRender.mono, peak = Math.max(0.05, lastRender.peak), sec = lastRender.seconds;
    // 目盛り線
    const tick = [0.25, 0.5, 1.0].find(v => sec / v <= (w / dpr < 460 ? 5 : 8)) || 1.0;
    g.font = `${12 * dpr}px sans-serif`;
    g.fillStyle = '#e3b9b4';
    for (let s = tick; s < sec * 0.98; s += tick) {
      const px = (s / sec) * w;
      g.globalAlpha = 0.3; g.fillRect(px, 0, dpr, h); g.globalAlpha = 1;
      g.fillText(`${+s.toFixed(2)} 秒`, px + 4 * dpr, 13 * dpr);
    }
    // 中央線
    g.globalAlpha = 0.25; g.fillRect(0, h / 2, w, dpr); g.globalAlpha = 1;
    // 波形
    g.fillStyle = '#fff4ee';
    const per = x.length / w;
    for (let i = 0; i < w; ++i) {
      let lo = 0, up = 0;
      const a = (i * per) | 0, b = Math.min(x.length, ((i + 1) * per) | 0);
      for (let k = a; k < b; ++k) { if (x[k] < lo) lo = x[k]; if (x[k] > up) up = x[k]; }
      const y1 = h / 2 - (up / peak) * h * 0.44;
      const y2 = h / 2 - (lo / peak) * h * 0.44;
      g.fillRect(i, y1, 1, Math.max(dpr, y2 - y1));
    }
    if (t >= 0) {
      g.fillStyle = '#ff7a4d';
      g.fillRect((t / sec) * w, 0, 2 * dpr, h);
    }
  }

  // ---------------------------------------------------------------- UI 構築
  function renderTabs() {
    $('list').replaceChildren(...INST.INSTRUMENTS.map(inst => {
      const b = el('button', {
        textContent: inst.label,
        onclick: () => selectInstrument(inst.id)
      });
      b.setAttribute('role', 'tab');
      b.setAttribute('aria-selected', inst.id === currentId);
      b.dataset.inst = inst.id;
      return b;
    }));
  }

  function renderHeader() {
    const inst = byId(currentId);
    $('name').textContent = inst.label;
    $('gm').textContent = `GM ${inst.gm} · ${inst.family}`;
    $('engine-info').textContent = inst.engine;
    $('summary').textContent = inst.summary;
    $('len').value = String(lens[inst.id]);
  }

  function renderPitch() {
    const inst = byId(currentId);
    const key = keys[inst.id];
    const oct = Math.floor(key / 12) - 1;
    const pc = ((key % 12) + 12) % 12;
    $('oct').replaceChildren(...inst.octaves.map(o => {
      const b = el('button', {
        textContent: `オクターブ ${o}`,
        onclick: () => {
          keys[inst.id] = (o + 1) * 12 + pc;
          renderPitch();
          if (engine) playNote();
        }
      });
      b.setAttribute('aria-pressed', o === oct);
      return b;
    }));
    $('notes').replaceChildren(...INST.NOTE_NAMES.map((n, idx) => {
      const k = (oct + 1) * 12 + idx;
      const b = el('button', {
        className: n.includes('#') ? 'sharp' : '',
        textContent: n + oct,
        onclick: () => {
          keys[inst.id] = k;
          renderPitch();
          if (engine) playNote();
        }
      });
      b.setAttribute('aria-pressed', idx === pc);
      b.setAttribute('aria-label', `${inst.label} ${n}${oct} (${INST.keyHz(k).toFixed(1)} Hz) を鳴らす`);
      return b;
    }));
  }

  function onToneCommit() {
    saveTones();
    synthesizeCurrent();
    if ($('auto')?.getAttribute('aria-pressed') === 'true' && ctx) playNote();
  }

  function renderToneControls() {
    const inst = byId(currentId);
    const t = tones[inst.id];
    $('presets').replaceChildren(...INST.PRESETS.map(([name, patch]) => {
      const b = el('button', {
        textContent: name,
        onclick: () => {
          const base = INST.plainTone();
          tones[inst.id] = { ...base, ...patch, partial_db: [...(patch.partial_db || base.partial_db)] };
          renderToneControls();
          onToneCommit();
        }
      });
      return b;
    }));
    $('partials').replaceChildren(...t.partial_db.map((v, i) => {
      const r = el('input', { type: 'range', min: -40, max: 24, step: 1, value: v, id: `inst-p${i}` });
      r.setAttribute('aria-label', `${inst.label} 部分音 ${i + 1}`);
      r.oninput = () => { t.partial_db[i] = +r.value; saveTones(); synthesizeCurrent(); };
      r.onchange = () => onToneCommit();
      return el('label', {}, r, i === 7 ? '8〜' : String(i + 1));
    }));
    $('knobs').replaceChildren(...INST.KNOBS.map(([k, label, min, max, step, , unit]) => {
      const valSpan = el('span');
      const r = el('input', { type: 'range', min, max, step, value: t[k], id: `inst-k-${k}` });
      const write = () => { valSpan.textContent = ` ${+(+r.value).toFixed(2)} ${unit}`; };
      write();
      r.oninput = () => { t[k] = +r.value; write(); saveTones(); synthesizeCurrent(); };
      r.onchange = () => onToneCommit();
      const inactive = k === 'beat_cents' && !inst.beatActive;
      const l = el('label', { className: inactive ? 'dim' : '' }, label, valSpan, r);
      if (inactive) l.append(el('small', { textContent: '※ この楽器モデルでは変化しません（鉄琴・木琴で有効）' }));
      return l;
    }));
  }

  function selectInstrument(id) {
    if (!INST.INSTRUMENTS.some(x => x.id === id)) return;
    currentId = id;
    stopAudio(false);
    renderTabs();
    renderHeader();
    renderPitch();
    renderToneControls();
    synthesizeCurrent();
  }

  // ---------------------------------------------------------------- イベント配線
  function bindEvents() {
    $('play').onclick = playNote;
    $('stop').onclick = () => stopAudio(true);
    const vol = $('volume'), volVal = $('vol-val');
    vol.value = String(Math.round(volume * 100));
    volVal.textContent = Math.round(volume * 100) + '%';
    vol.oninput = () => {
      volume = Math.max(0, Math.min(1, +vol.value / 100));
      volVal.textContent = Math.round(volume * 100) + '%';
      if (masterGain && ctx) masterGain.gain.setTargetAtTime(volume, ctx.currentTime, 0.015);
      saveVolume();
    };
    $('len').onchange = () => { lens[currentId] = +$('len').value; synthesizeCurrent(); if (ctx) playNote(); };
    $('vel').onchange = () => { velocity = +$('vel').value; synthesizeCurrent(); if (ctx) playNote(); };
    $('room').onchange = () => { roomMode = +$('room').value; synthesizeCurrent(); if (ctx) playNote(); };
    $('auto').onclick = () => $('auto').setAttribute('aria-pressed', $('auto').getAttribute('aria-pressed') !== 'true');
    $('reset').onclick = () => {
      tones[currentId] = INST.plainTone();
      saveTones();
      renderToneControls();
      synthesizeCurrent();
      say(`${byId(currentId).label} をもとに戻しました`);
    };
    $('reset-all').onclick = () => {
      for (const inst of INST.INSTRUMENTS) tones[inst.id] = INST.plainTone();
      saveTones();
      renderToneControls();
      synthesizeCurrent();
      say('6楽器すべての調整値をもとに戻しました');
    };
    $('copy').onclick = async () => {
      const plain = JSON.stringify(INST.plainTone());
      const changed = Object.fromEntries(Object.entries(tones).filter(([, t]) => JSON.stringify(t) !== plain));
      try {
        await navigator.clipboard.writeText(JSON.stringify(changed, null, 2));
        say('調整値をコピーしました');
      } catch {
        say('コピーできませんでした');
      }
    };
    window.addEventListener('sound-room:view', e => {
      if (e.detail?.id === 'inst') {
        if (!lastRender && engine) synthesizeCurrent();
        drawWave(-1);
      } else {
        stopAudio(false);
      }
    });
    window.addEventListener('resize', () => {
      if (!document.getElementById('inst-view').hidden) drawWave(-1);
    });
    window.addEventListener('keydown', e => {
      if (document.getElementById('inst-view').hidden || e.defaultPrevented || /INPUT|TEXTAREA|SELECT|BUTTON/.test(e.target.tagName)) return;
      if (e.key === ' ') { e.preventDefault(); playNote(); }
      else if (e.key === 'Escape') { e.preventDefault(); stopAudio(true); }
    });
  }

  async function boot() {
    loadSaved();
    bindEvents();
    renderTabs();
    renderHeader();
    renderPitch();
    renderToneControls();
    updateTransport();
    engine = await INST.createEngine(decode(BGM_ENGINE), { useCustomRecorder: true });
    $('play').disabled = false;
    synthesizeCurrent();
  }

  boot().catch(e => tell('楽器調整室を始められませんでした: ' + e.message));
}
