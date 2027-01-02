'use strict';
// WAV を測り、数式の下書きにし、差を比べる部分。Officina の tools/fit.hpp と wav.hpp の写し。計算が重いので裏方 (se-worker.js) で動かす。
(function (root) {
const SE = root.SE || require('./se.js'), RATE = 48000, { clamp, levelAt, gainOf, Band } = SE, PI = Math.PI, abs = Math.abs;
const dbOf = r => r > 1e-8 ? 20 * Math.log10(r) : -160;
const median = a => Float64Array.from(a).sort()[a.length >> 1];

const turns = new Map();
function fft(re, im) {                           // その場で。長さは2の累乗
  const n = re.length;
  for (let i = 1, j = 0; i < n; ++i) { let bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }
  for (let len = 2; len <= n; len <<= 1) {
    const half = len / 2; let w = turns.get(len);
    if (!w) { w = [new Float64Array(half), new Float64Array(half)]; for (let k = 0; k < half; ++k) { w[0][k] = Math.cos(-2 * PI * k / len); w[1][k] = Math.sin(-2 * PI * k / len); } turns.set(len, w); }
    const [wr, wi] = w;
    for (let i = 0; i < n; i += len) for (let k = 0; k < half; ++k) { const a = i + k, b = a + half, xr = re[b] * wr[k] - im[b] * wi[k], xi = re[b] * wi[k] + im[b] * wr[k]; re[b] = re[a] - xr; im[b] = im[a] - xi; re[a] += xr; im[a] += xi; }
  }
}
function spectrum(x, from, n) {                  // ハン窓の電力。0〜n/2
  const re = new Float64Array(n), im = new Float64Array(n), p = new Float64Array(n / 2 + 1);
  for (let i = 0; i < n; ++i) { const k = from + i; if (k >= 0 && k < x.length) re[i] = x[k] * (.5 - .5 * Math.cos(2 * PI * i / n)); }
  fft(re, im); for (let i = 0; i < p.length; ++i) p[i] = re[i] * re[i] + im[i] * im[i];
  return p;
}
function power(x, n, half = n / 2) {             // 窓なしの電力
  const re = new Float64Array(n), im = new Float64Array(n), p = new Float64Array(half); re.set(x.subarray(0, Math.min(n, x.length)));
  fft(re, im); for (let i = 0; i < half; ++i) p[i] = re[i] * re[i] + im[i] * im[i];
  return p;
}
const best = (p, from = 0) => { let b = from; for (let i = from; i < p.length; ++i) if (p[i] > p[b]) b = i; return b; };

function look(x) {                               // 長さ、始まり、いちばん大きい 50 ms、40 dB 下がるまで、重心
  const N = x.length, l = { length: N / RATE, peak: SE.topOf(x) }; let on = 0;
  while (on + 1 < N && abs(x[on]) < .05 * l.peak) ++on;
  l.onset = on / RATE;
  const sum = new Float64Array(N + 1); for (let i = 0; i < N; ++i) sum[i + 1] = sum[i] + x[i] * x[i];
  const w = 2400, s = 240; let most = 0, last = on, top = 0;
  for (let i = 0; i < N; i += s / 2) { most = Math.max(most, (sum[Math.min(N, i + w)] - sum[i]) / w); top = Math.max(top, sum[Math.min(N, i + s)] - sum[i]); }
  for (let i = 0; i < N; i += s / 2) if (sum[Math.min(N, i + s)] - sum[i] > 1e-4 * top) last = Math.min(N, i + s);
  l.loud = 10 * Math.log10(most + 1e-16); l.fall = Math.max(0, last - on) / RATE;
  let n = 4096; while (n < N && n < 262144) n <<= 1;
  const p = power(x, n); let all = 1e-30, turn = 0; for (let i = 1; i < p.length; ++i) { all += p[i]; turn += p[i] * i * RATE / n; }
  l.centre = turn / all; return l;
}
// 24 の帯域と 10 ms きざみで、どちらかがいちばん大きい所から 45 dB 以内にある升の平均の差 (dB)。
const EDGE = Array.from({ length: 25 }, (_, i) => 60 * Math.pow(16000 / 60, i / 24));
function distanceAt(a, b, offset) {
  const N = 1024, shift = Math.sign(offset) * Math.round(abs(offset) * RATE), ga = [], gb = []; let top = 1e-20, sum = 0, count = 0;
  const cells = (x, from) => {
    const p = spectrum(x, from, N), c = new Float64Array(24);
    for (let k = 0; k < 24; ++k) { const lo = EDGE[k] * N / RATE, hi = EDGE[k + 1] * N / RATE; for (let i = Math.trunc(lo); i <= Math.trunc(hi) && i < p.length; ++i) c[k] += p[i] * Math.max(0, Math.min(hi, i + 1) - Math.max(lo, i)); top = Math.max(top, c[k]); }
    return c;
  };
  for (let i = -N / 2; i < Math.max(a.length, b.length); i += 480) { ga.push(cells(a, i)); gb.push(cells(b, i + shift)); }
  const floor = top * Math.pow(10, -4.5);
  for (let t = 0; t < ga.length; ++t) for (let k = 0; k < 24; ++k) { if (Math.max(ga[t][k], gb[t][k]) < floor) continue; sum += abs(10 * Math.log10(Math.max(floor * .1, ga[t][k]) / Math.max(floor * .1, gb[t][k]))); ++count; }
  return count ? sum / count : 0;
}
const distance = (a, b, d = look(b).onset - look(a).onset) => Math.min(...[0, d, d - .002, d + .002].map(o => distanceAt(a, b, o)));
function later(a, b) {                           // b が a より何秒遅いか
  const course = x => { const e = []; for (let i = 0; i < x.length; i += 48) { let s = 0; for (let j = i; j < Math.min(x.length, i + 240); ++j) s += x[j] * x[j]; e.push(Math.pow(s, .25)); } return Float64Array.from(e); };
  const ea = course(a), eb = course(b), match = lag => { let s = 0; for (let i = Math.max(0, -lag); i < ea.length && i + lag < eb.length; ++i) s += ea[i] * eb[i + lag]; return s; };
  const here = match(0); let top = here, at = 0;
  for (let lag = -ea.length; lag < eb.length; ++lag) { const m = match(lag); if (m > top) { top = m; at = lag; } }
  return top > 1.01 * here ? at * .001 : 0;
}
function lost(a, b) {                            // a ではっきり鳴っていて、b に無いか高さが違う音 (Hz)
  let n = 8192; while (n < 2 * Math.max(a.length, b.length) && n < 262144) n <<= 1;
  const pa = power(a, n), pb = power(b, n), bin = RATE / n, q = Float64Array.from(pa), out = []; pa[0] = pb[0] = q[0] = 0; let strongest = 0;
  for (let k = 0; k < 12; ++k) {
    const i = best(q, Math.trunc(60 / bin)); if (!k) strongest = q[i];
    if (q[i] <= 0 || q[i] < .01 * strongest) break;
    const hz = i * bin, near = []; for (let j = Math.trunc(.8 * hz / bin); j < pa.length && j * bin < 1.25 * hz; ++j) near.push(pa[j]);
    let l = i, r = i; while (l > 1 && pa[l - 1] > .25 * pa[i]) --l; while (r + 1 < pa.length && pa[r + 1] > .25 * pa[i]) ++r;
    const wide = .02 * hz + .5 * (r - l) * bin + bin; let ia = 0, ib = 0;
    for (let j = Math.trunc(Math.max(bin, hz - wide) / bin); j < pa.length && j * bin <= hz + wide; ++j) { ia += pa[j]; ib += pb[j]; }
    if (pa[i] > 63 * median(near) && (r - l) * bin < .05 * hz && ib < .1 * ia) out.push(hz);
    for (let j = Math.trunc(.95 * hz / bin); j < q.length && j * bin < 1.05 * hz; ++j) q[j] = 0;
  }
  return out;
}

// ---------------------------------------------------------------- WAV から数式へ
function simplified(curve, tolerance, most) {    // 直線で近いまま点を減らす
  if (curve.length < 3) return curve.map(p => [...p]);
  for (;; tolerance *= 1.25) {
    const keep = new Uint8Array(curve.length), open = [[0, curve.length - 1]]; keep[0] = keep[curve.length - 1] = 1;
    while (open.length) {
      const [a, b] = open.pop(); let worst = tolerance, at = 0;
      for (let i = a + 1; i < b; ++i) { const d = abs(curve[i][1] - (curve[a][1] + (curve[b][1] - curve[a][1]) * (curve[i][0] - curve[a][0]) / (curve[b][0] - curve[a][0]))); if (d > worst) { worst = d; at = i; } }
      if (at) { keep[at] = 1; open.push([a, at], [at, b]); }
    }
    const out = curve.filter((_, i) => keep[i]).map(p => [...p]); if (out.length <= most) return out;
  }
}
function around(x, hz, smooth, hop) {            // hz のまわりを 0 Hz に下ろし、ガウスでならす
  const reach = Math.trunc(3 * smooth * RATE), w = new Float64Array(2 * reach + 1), N = x.length, c = new Float64Array(N), s = new Float64Array(N), n = Math.trunc(N / hop) + 1, re = new Float64Array(n), im = new Float64Array(n); let sum = 0;
  for (let i = 0; i < w.length; ++i) { const d = (i - reach) / (smooth * RATE); sum += w[i] = Math.exp(-.5 * d * d); }
  for (let i = 0; i < N; ++i) { const a = 2 * PI * ((hz * i / RATE) % 1); c[i] = x[i] * Math.cos(a); s[i] = -x[i] * Math.sin(a); }
  for (let k = 0; k < n; ++k) { const mid = k * hop; let a = 0, b = 0; for (let i = Math.max(0, mid - reach); i <= Math.min(N - 1, mid + reach); ++i) { const g = w[i - mid + reach]; a += g * c[i]; b += g * s[i]; } re[k] = 2 * a / sum; im[k] = 2 * b / sum; }
  const mag = re.map((v, k) => Math.hypot(v, im[k])); return { n, re, im, mag };
}
const energy = x => { let s = 0; for (let i = 0; i < x.length; ++i) s += x[i] * x[i]; return s; };
const arg = (z, k) => Math.atan2(z.im[k] * z.re[k - 1] - z.re[k] * z.im[k - 1], z.re[k] * z.re[k - 1] + z.im[k] * z.im[k - 1]);   // z[k] * conj(z[k-1]) の角度
function partials(left, tones, most, brief, tell) {
  let n = 4096; while (n < left.length + 2048 && n < 131072) n <<= 1;
  const bin = RATE / n, whole = energy(left), used = new Uint8Array(n / 2 + 1), HOP = 48; let found = 0;
  for (let tries = 0; found < most && tries < 6 * most; ++tries) {
    tell(found / most);
    const p = power(left, n, n / 2 + 1); let b = 0;
    for (let i = Math.trunc(30 / bin); i < p.length && i * bin < 18000; ++i) if (!used[i] && p[i] > (b ? p[b] : 0)) b = i;
    if (!b) break;
    let hz = b * bin; const refuse = w => { for (let i = Math.trunc(Math.max(0, hz - w) / bin); i < used.length && i * bin <= hz + w; ++i) used[i] = 1; };
    const near = [], reach = Math.max(60, .12 * hz); for (let i = Math.trunc(Math.max(0, hz - reach) / bin); i < p.length && i * bin < hz + reach; ++i) near.push(p[i]);
    if (10 * Math.log10(p[b] / (median(near) + 1e-30)) < (hz < 200 || brief ? 9 : 15)) { refuse(.5 * reach / 6); continue; }
    const smooth = clamp(5 / hz, .0025, .020); let z = around(left, hz, smooth, HOP), top = best(z.mag), turn = 0, weight = 0;
    for (let k = 1; k < z.n; ++k) { const w = Math.min(z.mag[k] ** 2, z.mag[k - 1] ** 2); if (w < .05 * z.mag[top] ** 2) continue; turn += w * arg(z, k); weight += w; }
    const shift = weight > 0 ? turn / weight / (2 * PI) * RATE / HOP : 0;
    if (abs(shift) < .2 / smooth) { hz += shift; z = around(left, hz, smooth, HOP); }
    top = best(z.mag);
    const peak = dbOf(z.mag[top]); let a = top, e = top; while (a > 0 && dbOf(z.mag[a - 1]) > peak - 45) --a; while (e + 1 < z.n && dbOf(z.mag[e + 1]) > peak - 45) ++e;
    let curve = []; for (let k = a; k <= e; ++k) curve.push([k * HOP / RATE, dbOf(z.mag[k])]);
    let half = curve[0][0], full = top * HOP / RATE;
    for (let k = 1; k < curve.length && curve[k][0] <= top * HOP / RATE; ++k) if (curve[k - 1][1] < peak - 6 && curve[k][1] >= peak - 6) half = curve[k][0];
    for (let k = curve.length; k-- > 0;) if (curve[k][0] >= half && curve[k][0] <= full && curve[k][1] >= peak - 1) full = curve[k][0];
    const sudden = full - half < 1.7 * smooth;
    if (sudden) {
      const tail = curve.filter(q => q[0] >= half + 1.8 * smooth);
      if (tail.length >= 4) { const m = Math.max(3, Math.min(tail.length - 1, Math.trunc(2.5 * smooth * RATE / HOP))), slope = Math.min(0, (tail[m][1] - tail[0][1]) / (tail[m][0] - tail[0][0])); curve = [[half, Math.min(tail[0][1] - slope * (tail[0][0] - half), peak + 9)], ...tail]; }
    }
    const line = simplified(curve, 1.5, 8); let cents = 0, sway = 0, count = 0, mean = 0;
    for (let k = a + 1; k <= e; ++k) {
      if (z.mag[k] < .2 * z.mag[top] || k * HOP / RATE < half + 2.5 * smooth) continue;
      const c = 1200 * Math.log2(Math.max(.5, 1 + arg(z, k) / (2 * PI) * RATE / HOP / hz)), d = dbOf(z.mag[k]) - levelAt(line, k * HOP / RATE); cents += c * c; mean += c; ++count; sway += d * d;
    }
    const t = { kind: 'tone', hz, at: 0, wander: 0, flutter: 0, env: line.map(q => [...q]) };
    if (sudden) t.env.unshift([Math.max(0, half - .0007), line[0][1] - 45]);
    if (t.env.length > 1 && t.env[1][0] <= t.env[0][0]) t.env.shift();
    t.env.push([t.env[t.env.length - 1][0] + .01, t.env[t.env.length - 1][1] - 25]);
    if (count > 20) { t.wander = Math.min(60, Math.sqrt(Math.max(0, cents / count - (mean / count) ** 2))); t.flutter = Math.min(4, Math.sqrt(sway / count)); if (t.wander < 1) t.wander = 0; if (t.flutter < .4) t.flutter = 0; }
    { const k = Math.min(z.n - 1, Math.max(top, Math.trunc((half + 2 * smooth) * RATE / HOP))), turned = Math.atan2(z.im[k], z.re[k]) / (2 * PI) + .25 + hz * t.env[0][0]; t.phase = turned - Math.floor(turned); }
    const rest = Float64Array.from(left);
    for (let i = 0; i < rest.length; ++i) {
      const sec = i / RATE, g = gainOf(levelAt(t.env, sec)); if (g <= 0) continue;
      const pos = Math.max(sec, sudden ? half + 1.8 * smooth : 0) * RATE / HOP, k = Math.min(z.n - 1, Math.trunc(pos)), q = Math.min(z.n - 1, k + 1), f = Math.min(1, pos - k), vr = z.re[k] + (z.re[q] - z.re[k]) * f, vi = z.im[k] + (z.im[q] - z.im[k]) * f, m = Math.hypot(vr, vi);
      const size = m > 1e-12 ? (sec < half + 1.8 * smooth && sudden ? g : m) / m : 0, angle = 2 * PI * ((hz * sec) % 1); rest[i] -= size * (vr * Math.cos(angle) - vi * Math.sin(angle));
    }
    const gone = energy(left) - energy(rest), lasts = curve[curve.length - 1][0] - curve[0][0];
    if (gone < (brief ? .004 : .0004) * whole || lasts * hz < 5) { refuse(Math.max(2 * bin, .25 / smooth)); continue; }
    left = rest; tones.push(t); ++found;
  }
  return left;
}
const BANDS = [40, 90, 160, 260, 400, 600, 850, 1200, 1700, 2400, 3400, 4800, 6800, 9600, 13500, 19000], windowFor = lo => clamp(3 / lo, .0015, .025);
function course(x, lo, hi) {                     // 帯域の RMS の移り変わり
  const band = new Band(lo, hi, RATE), N = x.length, sq = new Float64Array(N + 1), out = [], w = Math.trunc(windowFor(lo) * RATE), h = Math.trunc(w / 2);
  for (let i = 0; i < N; ++i) { const y = band.run(x[i]); sq[i + 1] = sq[i] + y * y; }
  for (let i = 0; i < N; i += Math.max(1, h)) { const a = i > h ? i - h : 0, b = Math.min(N, i + h + 1); out.push([i / RATE, dbOf(Math.sqrt((sq[b] - sq[a]) / (b - a)))]); }
  return out;
}
function spikiness(x) {                          // 包絡を除いた後の尖り。0 はなめらかな雑音
  const band = new Band(1000, 12000, RATE), N = x.length, y = new Float64Array(N), sum = new Float64Array(N + 1), rms = new Float64Array(N), w = 960; let top = 0, m2 = 0, m4 = 0, n = 0, blows = 0, quiet = 0;
  for (let i = 0; i < N; ++i) { y[i] = band.run(x[i]); sum[i + 1] = sum[i] + y[i] * y[i]; }
  for (let i = 0; i < N; ++i) { const a = i > w ? i - w : 0, b = Math.min(N, i + w); top = Math.max(top, rms[i] = Math.sqrt((sum[b] - sum[a]) / (b - a))); }
  for (let i = 0; i < N; ++i) { if (rms[i] < .1 * top) continue; const v = y[i] / rms[i]; if (abs(v) > 4 && i >= quiet) { ++blows; quiet = i + 96; } m2 += v * v; m4 += v ** 4; ++n; }
  return { spiky: n ? m4 / n / (m2 / n) ** 2 - 3 : 0, blows };
}
// 計算は秒で進める。SE の描き方に渡すときだけ ms に直す。
const toMs = s => ({ name: s.name, sound: { length: s.length * 1000, peak: s.peak, seed: s.seed }, layers: [...s.tones, ...s.noises].map(({ ...e }) => ({ ...e, at: (e.at || 0) * 1000, env: e.env.map(p => [p[0] * 1000, p[1]]) })), room: {} });
function once(wav, name, most, brief, tell) {
  const peak = SE.topOf(wav); let a = 0, b = wav.length; while (a + 1 < b && abs(wav[a]) < peak * .003) ++a; while (b > a + 1 && abs(wav[b - 1]) < peak * .001) --b;
  const LEAD = 96, x = new Float64Array(LEAD + b - a); for (let i = 0; i < Math.min(LEAD, a); ++i) x[LEAD - 1 - i] = wav[a - 1 - i]; x.set(wav.subarray(a, b), LEAD); for (let i = 0; i < x.length; ++i) x[i] /= Math.max(1e-12, peak);
  const s = { name, length: x.length / RATE + .02, peak: clamp(peak, .001, 1), seed: 1, tones: [], noises: [] }, left = partials(x, s.tones, most, brief, v => tell(v * .5)), report = { tones: s.tones.length, share: clamp(1 - energy(left) / Math.max(1e-12, energy(x)), 0, 1), density: 0 };
  const want = []; let loudest = -160; for (let i = 0; i + 1 < BANDS.length; ++i) { want.push(course(left, BANDS[i], BANDS[i + 1])); for (const p of want[i]) loudest = Math.max(loudest, p[1]); }
  const floor = loudest - 48, only = seed => SE.renderRaw(toMs({ ...s, tones: [] }), RATE, seed);
  const build = density => {
    s.noises = []; const from = [];
    want.forEach((w, i) => {
      let top = -160, first = w.length, last = 0; w.forEach((p, k) => { top = Math.max(top, p[1]); if (p[1] > floor) { first = Math.min(first, k); last = k; } });
      if (top < floor + 6 || first >= last) return;
      const env = simplified(w.slice(first, last + 1).map(p => [p[0], Math.max(floor - 3, p[1])]), 2.5, 12), begin = env[0][0];
      if (begin > .0015) env.unshift([begin - .0015, env[0][1] - 30]);
      env.push([env[env.length - 1][0] + .01, env[env.length - 1][1] - 25]);
      s.noises.push({ kind: 'noise', lo: BANDS[i], hi: BANDS[i + 1], density, group: density > 0 ? 1 : 0, at: 0, env }); from.push(i);
    });
    for (let round = 0; round < 4; ++round) {
      const shift = new Float64Array(s.noises.length), seeds = density > 0 ? 8 : 3;
      for (let seed = 1; seed <= seeds; ++seed) {
        const made = only(seed);
        s.noises.forEach((e, k) => {
          const got = course(made, e.lo, e.hi), w = want[from[k]]; let sum = 0, weight = 0, pw = 1e-20, pg = 1e-20;
          for (let j = 0; j < Math.min(got.length, w.length); ++j) { if (w[j][1] <= floor) continue; const g = Math.pow(10, Math.max(floor, w[j][1]) / 20); sum += g * clamp(w[j][1] - got[j][1], -20, 20); weight += g; pw += Math.pow(10, w[j][1] / 10); pg += Math.pow(10, got[j][1] / 10); }
          if (density > 0) { sum = clamp(10 * Math.log10(pw / pg), -20, 20); weight = 1; }
          if (weight > 0) shift[k] += sum / weight / seeds;
        });
      }
      s.noises.forEach((e, k) => e.env.forEach(p => { p[1] += .8 * shift[k]; }));
    }
    s.noises.forEach(e => e.env.forEach(p => { p[1] = Math.max(-100, p[1]); }));
  };
  build(0); tell(.6);
  const crackle = spikiness(left);
  if (s.noises.length && crackle.spiky > 1.5 && crackle.blows >= 10) {
    let low = 1e9, chosen = 0;
    [0, 12000, 6000, 3000, 1500, 700, 350, 150].forEach((density, i) => {
      build(density); let got = 0, miss = 0; const made = [1, 2, 3].map(only); for (const m of made) got += spikiness(m).spiky / 3;
      miss = 3 * abs(Math.log((3 + Math.max(0, got)) / (3 + crackle.spiky))); for (const m of made) miss += distance(left, m) / 3;
      if (miss < low) { low = miss; chosen = density; } tell(.6 + .3 * (i + 1) / 8);
    });
    build(chosen); report.density = chosen;
  }
  for (const e of [...s.tones, ...s.noises]) {   // 先頭の標本から鳴るものも 1 ms かけて上げる
    const env = e.env; if (env[0][0] >= .001 || env[0][1] <= -60) continue;
    const level = levelAt(env, .001); while (env.length && env[0][0] <= .001) env.shift(); env.unshift([0, Math.min(-60, level - 40)], [.001, level]);
  }
  const lead = Math.max(0, a - LEAD) / RATE, loud = look(x).loud; let low = 1e9, own = 1; report.noises = s.noises.length;
  for (s.seed = 1; s.seed <= 12; ++s.seed) { const y = Float64Array.from(SE.render(toMs(s), RATE), v => v / s.peak), miss = distance(x, y) + .7 * abs(look(y).loud - loud); if (miss < low) { low = miss; own = s.seed; } tell(.9 + s.seed / 120); }
  s.seed = own; for (const e of [...s.tones, ...s.noises]) e.at += lead; s.length += lead;
  return { sound: toMs(s), report, miss: low + .02 * s.tones.length };
}
const round = s => {                             // 文字に書く桁に丸める
  const r = (v, d) => +(+v).toFixed(d);
  return { ...s, sound: { length: r(s.sound.length, 1), peak: r(s.sound.peak, 3), seed: s.sound.seed }, layers: s.layers.map(e => { let before = -1; const o = { kind: e.kind }; if (e.kind === 'tone') o.hz = r(e.hz, 2); else { o.lo = e.lo; o.hi = e.hi; }
    if (e.at > 0) o.at = r(e.at, 1); if (e.density > 0) o.density = e.density; if (e.group > 0) o.group = e.group; if (e.wander > 0) o.wander = r(e.wander, 1); if (e.flutter > 0) o.flutter = r(e.flutter, 1); if (e.phase > 0) o.phase = r(e.phase, 3);
    o.env = e.env.map(p => { before = Math.max(before, Math.round(p[0] * 10) / 10); return [before, r(p[1], 1)]; }); return o; }) };
};
function fromWav(x, name, most = 24, tell = () => {}) {
  if (x.length > 12 * RATE) throw new Error('12 秒より長い WAV です。1つの音だけを切り出してください');
  if (SE.topOf(x) <= 1e-5) throw new Error('音の入っていない WAV です');
  const short = look(x).fall <= .30, a = once(x, name, most, false, v => tell(short ? v / 2 : v)); let r = a;
  if (short) { const b = once(x, name, most, true, v => tell(.5 + v / 2)); if (b.miss < a.miss) r = b; }
  if (!r.report.tones && !r.report.noises) throw new Error('数式にできるほど続く音がありません。手で書いてください');
  return { sound: round(r.sound), report: r.report };
}
// WAV と数式の比べ。大きさはそろえてから比べる。
function compare(wav, s) {
  const level = x => { const t = SE.topOf(x); return Float64Array.from(x, v => t > 0 ? v * .7 / t : 0); }, seed = SE.seconds('sound', s.sound).seed;
  const want = level(wav), got = level(SE.render(s)), w = look(want), g = look(got), diff = distance(want, got), late = later(want, got), own = distance(level(SE.render(s, RATE, seed + 1)), level(SE.render(s, RATE, seed + 2))), limit = Math.max(6, own + .5), wrong = [];
  if (diff > limit) wrong.push('平均の差が目安を超えています');
  if (abs(w.fall - g.fall) > Math.max(.03, .25 * w.fall)) wrong.push('鳴っている長さが4分の1より違います');
  if (abs(late) > .010) wrong.push('鳴る時刻がずれています');
  for (const hz of lost(want, got)) wrong.push(`${Math.round(hz)} Hz の音が無いか、高さが違います`);
  for (const hz of lost(got, want)) wrong.push(`WAV に無い ${Math.round(hz)} Hz の音があります`);
  if (abs(w.loud - g.loud) > 3) wrong.push('大きさの感じが 3 dB より違います');
  return { diff, limit, own, late, fall: [w.fall, g.fall], loud: [w.loud, g.loud], centre: [w.centre, g.centre], wrong };
}
// 絵にするための表。横は時刻、縦は 60 Hz〜20 kHz (対数)。0〜255、70 dB の幅。
function picture(x, width, height, span) {
  const n = span > 24000 ? 2048 : 1024, per = span / width, cols = [], out = new Uint8Array(width * height); let most = 1e-20;
  for (let c = 0; c < width; ++c) { const p = spectrum(x, Math.trunc(c * per) - n / 2, n); cols.push(p); for (const v of p) most = Math.max(most, v); }
  for (let y = 0; y < height; ++y) { const bin = 60 * Math.pow(20000 / 60, 1 - y / (height - 1)) * n / RATE, k = Math.trunc(bin); for (let c = 0; c < width; ++c) { const p = cols[c][k] + (cols[c][k + 1] - cols[c][k]) * (bin - k); out[y * width + c] = 255 * clamp(1 + Math.log10(p / most + 1e-20) / 7, 0, 1); } }
  return out;
}
const FIT = { look, distance, later, lost, fromWav, compare, picture, fft, spectrum };
root.FIT = FIT; if (typeof module !== 'undefined') module.exports = FIT;
})(typeof self !== 'undefined' ? self : globalThis);
