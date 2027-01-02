// node film.js OUTDIR THREE_DIR [fps] [subframes] [t0,t1,...]   frames of scene.html, one JPEG per moment
const http = require('http'), fs = require('fs'), path = require('path');
const { chromium } = require('playwright');
const [out, three, fps = 24, sub = 1, only] = process.argv.slice(2);
const T = 8.0, type = { '.html': 'text/html', '.js': 'text/javascript', '.json': 'application/json' };
(async () => {
  const srv = http.createServer((q, r) => {
    const u = q.url.split('?')[0], f = u.startsWith('/three/') ? path.join(three, u.slice(7)) : u === '/shapes.json' ? path.join(out, 'shapes.json') : path.join(__dirname, 'scene.html');
    fs.readFile(f, (e, d) => { r.writeHead(e ? 404 : 200, { 'Content-Type': type[path.extname(f)] || 'text/plain' }); r.end(d || ''); });
  }).listen(0);
  const url = `http://127.0.0.1:${srv.address().port}/scene.html`;
  const times = only ? only.split(',').map(Number) : Array.from({ length: Math.round(T * fps) * sub }, (_, i) => (Math.floor(i / sub) + (i % sub) * 0.55 / sub) / fps);
  const workers = Math.min(4, times.length); let next = 0;
  const b = await chromium.launch({ args: ['--use-angle=swiftshader', '--enable-unsafe-swiftshader', '--ignore-gpu-blocklist'] });
  await Promise.all(Array.from({ length: workers }, async () => {
    const p = await b.newPage(); p.on('pageerror', e => console.log('page:', String(e))); p.on('console', m => m.type() === 'error' && console.log(m.text().slice(0, 400)));
    await p.goto(url); await p.waitForFunction('window.ready', null, { timeout: 60000 });
    while (next < times.length) { const i = next++; const d = await p.evaluate(t => window.shot(t), times[i]); fs.writeFileSync(path.join(out, `f${String(i).padStart(4, '0')}.jpg`), Buffer.from(d.split(',')[1], 'base64')); }
  }));
  await b.close(); srv.close();
})();
