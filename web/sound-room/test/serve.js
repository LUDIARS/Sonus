// node test/serve.js  … wrangler dev (Cloudflare と同じ配信の形) で出し、ヘッダーと中身を確かめる
const { spawn } = require('child_process'), fs = require('fs'), path = require('path'), root = path.join(__dirname, '..'), pub = path.join(root, 'public'), port = 8791, at = `http://127.0.0.1:${port}/`;
const check = (name, ok) => { console.log(ok ? 'ok  ' : 'NG  ', name); if (!ok) process.exitCode = 1; };
const server = spawn(process.execPath, [path.join(root, 'node_modules/wrangler/bin/wrangler.js'), 'dev', '--port', port, '--ip', '127.0.0.1', '--show-interactive-dev-session=false'], { cwd: root, env: { ...process.env, WRANGLER_SEND_METRICS: 'false' } });
let said = ''; server.stdout.on('data', d => said += d); server.stderr.on('data', d => said += d);

async function main() {
  for (let i = 0; ; ++i) { try { await fetch(at); break; } catch (e) { if (i > 120) throw new Error('配信が始まりません\n' + said); await new Promise(r => setTimeout(r, 250)); } }
  const types = { js: /javascript/, css: /^text\/css/, html: /^text\/html/, json: /^application\/json/, wav: /^audio\// };
  const files = fs.readdirSync(pub, { recursive: true }).filter(f => fs.statSync(path.join(pub, f)).isFile() && f !== '_headers');
  for (const f of files) {
    const r = await fetch(at + (f === 'index.html' ? '' : f.split(path.sep).join('/'))), body = Buffer.from(await r.arrayBuffer()), csp = r.headers.get('content-security-policy') ?? '';
    check(f, r.status === 200 && body.equals(fs.readFileSync(path.join(pub, f))) && types[f.split('.').pop()].test(r.headers.get('content-type')) && /default-src 'none'/.test(csp) && r.headers.get('x-content-type-options') === 'nosniff');
  }
  check('_headers は見えない', (await fetch(at + '_headers')).status === 404); check('無いページは 404', (await fetch(at + 'none')).status === 404);
  const head = (await fetch(at)).headers, tag = head.get('etag'); check('変わっていなければ 304', !!tag && (await fetch(at, { headers: { 'if-none-match': tag } })).status === 304);
  // CSP に引っかかる書き方がページに無いこと
  const html = fs.readFileSync(path.join(pub, 'index.html'), 'utf8'), code = files.filter(f => f.endsWith('.js')).map(f => fs.readFileSync(path.join(pub, f), 'utf8')).join('\n');
  check('インラインのスクリプト・style 属性・eval が無い', !/<script(?![^>]*src=)|<style|\sstyle=|\son\w+=/.test(html) && !/\beval\(|new Function|setAttribute\('style|innerHTML/.test(code));
  const away = [...new Set([...html.matchAll(/(?:src|href)="(https?:\/\/[^/"]+)/g)].map(m => m[1]))]; check('外から読むのは Google Fonts だけ: ' + away, away.join() === 'https://fonts.googleapis.com');
}
main().catch(e => { console.log('NG  ', e); process.exitCode = 1; }).finally(() => { server.once('exit', () => process.exit()); server.kill(); setTimeout(() => process.exit(), 5000); });
