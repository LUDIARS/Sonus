// ページを jsdom で動かす。音は AudioContext の身代わりに溜め、裏方の計算は本物の se-worker.js を vm で動かす。
const { JSDOM, VirtualConsole } = require('jsdom'), fs = require('fs'), path = require('path'), vm = require('vm');
const root = path.join(__dirname, '..', 'public'), read = f => fs.readFileSync(path.join(root, f), 'utf8'), sleep = ms => new Promise(r => setTimeout(r, ms));

class FakeAudio {
  constructor(played) { this.played = played; this.sampleRate = 48000; this.state = 'running'; this.destination = {}; this.began = Date.now(); }
  get currentTime() { return (Date.now() - this.began) / 1000 + .001; }
  async resume() {}
  async close() {}
  createBuffer(channels, frames) { const d = Array.from({ length: channels }, () => new Float32Array(frames)); return { d, copyToChannel(x, i) { d[i].set(x); } }; }
  createBufferSource() { const { played } = this, s = { connect() {}, start() { played.push(s.buffer.d[0]); }, stop() {} }; return s; }
  createGain() { return { gain: { value: 1, setTargetAtTime() {} }, connect() {}, disconnect() {} }; }
  createAnalyser() { return { connect() {}, getFloatTimeDomainData(x) { x.fill(0); } }; }
}

// host: host.js の代わりに読むファイル。claude: Artifact の中にいるときの window.claude。before: スクリプトの前に window へする細工。api: サーバーの身代わり (応答か undefined を返す)。
async function open({ hash = '', storage = {}, host = path.join(root, 'host.js'), claude, before, api } = {}) {
  const errors = [], played = [], files = [], log = new VirtualConsole();
  log.on('jsdomError', e => errors.push(String(e.detail?.stack || e.message))); log.on('error', (...a) => errors.push(a.join(' ')));
  const html = read('index.html').replace(/<script src="[^"]*"><\/script>/g, '').replace(/<link rel="stylesheet" href="https:[^>]*>/, '');
  const dom = new JSDOM(html, { url: 'https://page.test/' + hash, runScripts: 'outside-only', pretendToBeVisual: true, virtualConsole: log }), w = dom.window;
  for (const [k, v] of Object.entries(storage)) w.localStorage.setItem(k, v);
  w.fetch = async (u, o) => { const answer = await api?.(u, o); if (answer) return answer; const f = path.join(root, u); if (!fs.existsSync(f)) return { ok: false, status: 404 }; const b = fs.readFileSync(f); return { ok: true, json: async () => w.JSON.parse(b.toString()), arrayBuffer: async () => b.buffer.slice(b.byteOffset, b.byteOffset + b.length) }; };
  w.AudioContext = class extends FakeAudio { constructor() { super(played); } };
  w.Audio = class { async play() {} pause() {} };
  w.HTMLCanvasElement.prototype.getContext = function () { return this.pen ??= new Proxy({}, { get: (t, k) => k in t ? t[k] : k === 'createImageData' ? (a, b) => ({ data: new Uint8ClampedArray(a * b * 4) }) : () => {}, set: (t, k, v) => (t[k] = v, true) }); };
  for (const p of ['clientWidth', 'offsetWidth', 'clientHeight']) Object.defineProperty(w.HTMLElement.prototype, p, { get: () => 400 });
  w.Worker = class {
    constructor(f) { const c = this.c = vm.createContext({ console, Date, setTimeout, Math, BigInt }); c.self = c; c.postMessage = m => this.dead || setTimeout(() => this.onmessage?.({ data: m })); c.importScripts = (...all) => all.forEach(x => vm.runInContext(read(x), c)); vm.runInContext(read(f), c); }
    postMessage(m) { const data = structuredClone(m); setTimeout(() => this.dead || this.c.onmessage({ data })); }
    terminate() { this.dead = true; }
  };
  Object.assign(w, { TextEncoder, TextDecoder, WebAssembly, Blob }); w.navigator.clipboard = { async writeText() {} };
  w.URL.createObjectURL = b => { files.push({ blob: b }); return 'blob:' + files.length; }; w.URL.revokeObjectURL = () => {};
  w.HTMLAnchorElement.prototype.click = function () { files.at(-1).name = this.download; };
  if (claude) w.claude = claude; before?.(w);
  for (const f of ['engine.js', 'app.js', 'se.js', 'host.js', 'inst.js', 'inst-app.js', 'se-app.js']) vm.runInContext(f === 'host.js' ? fs.readFileSync(host, 'utf8') : read(f), dom.getInternalVMContext(), { filename: f });
  const until = async (what, ms = 60000) => { const t = Date.now(); while (!what()) { if (Date.now() - t > ms) throw new Error('待ち切れません: ' + what); await sleep(30); } };
  return { w, $: id => w.document.getElementById(id), errors, played, files, until };
}
module.exports = { open, sleep };
