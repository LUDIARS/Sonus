'use strict';
// 裏方。波形づくり、決まりの確認、WAV の解析を、画面を止めずに行う。
importScripts('se.js', 'fit.js');
const WORK = {
  render({ s, seed, width, height }) {
    const pcm = SE.render(s, 48000, seed), o = { pcm };
    if (width) { o.picture = FIT.picture(pcm, width, height, Math.max(1, pcm.length)); o.lanes = SE.shapes(s, 160); }
    return o;
  },
  check: ({ s, bytes }) => SE.check(s, bytes),
  fit: ({ wav, name, most }, tell) => FIT.fromWav(wav, name, most, tell),
  compare: ({ wav, s }) => FIT.compare(wav, s),
};
onmessage = ({ data: { id, op, data } }) => {
  let last = 0; const tell = v => { const t = Date.now(); if (t - last > 100) { last = t; postMessage({ id, progress: v }); } };
  try { const answer = WORK[op](data, tell); postMessage({ id, answer }, answer?.pcm ? [answer.pcm.buffer] : []); } catch (e) { postMessage({ id, error: e.message }); }
};
