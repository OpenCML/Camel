// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Renders the film in a headless browser on this machine's graphics card.
//   node render.cjs still  out.png  0.5,3,8       [--n 24] [--w 1920]      frames on one sheet
//   node render.cjs film   out.mp4  0-12          [--n 24] [--fps 60]      picture and sound, encoded by the browser
// Both need three.js r160 (MIT): --three path/to/three.min.js. The film also needs mp4-muxer (MIT): --muxer path/to/mp4-muxer.js
const http = require('http'), fs = require('fs'), path = require('path'), os = require('os');
const { spawn } = require('child_process');
const [mode, file, times] = process.argv.slice(2);
const opt = (k, d) => (process.argv.includes('--' + k) ? process.argv[process.argv.indexOf('--' + k) + 1] : d);
const job = { mode, times, n: +opt('n', mode === 'film' ? 24 : 8), w: +opt('w', 1920), fps: +opt('fps', 60) };
const browser = opt('browser', 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe');
const files = { '/film.js': 'film.js', '/acts.js': 'acts.js', '/word.svg': '../../assets/brand/camel-wordmark.svg', '/sound.js': 'sound.js', '/page.js': 'page.js' };
const page = `<!doctype html><meta charset="utf-8"><script>const JOB = ${JSON.stringify(job)}; const tell = (p, b) => fetch(p, { method: 'POST', body: b }); onerror = (m, f, l) => tell('/fail', m + ' ' + f + ':' + l); onunhandledrejection = (e) => tell('/fail', e.reason?.stack || String(e.reason));</script>
${['three', 'film', 'acts', 'sound'].map((s) => `<script src="/${s}.js"></script>`).join('')}${mode === 'film' ? '<script src="/muxer.js"></script>' : ''}<script src="/page.js"></script>`;
let child, tries = 0;
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'film-'));
const stop = (code) => { child?.kill(); setTimeout(() => { fs.rmSync(profile, { recursive: true, force: true, maxRetries: 5 }); process.exit(code); }, 800); };
const server = http.createServer((q, r) => {
    if (q.method === 'POST') {
        const parts = [];
        q.on('data', (d) => parts.push(d)).on('end', () => {
            const body = Buffer.concat(parts);
            r.end();
            if (q.url === '/say') console.log(body.toString());
            if (q.url === '/done') { fs.writeFileSync(file, body); console.log(`${file} ${body.length} bytes`); stop(0); }
            // a fresh browser may restart its graphics process once; start over then
            if (q.url === '/fail') { console.log(body.toString().slice(0, 600)); if (/lost|WebGL/.test(body) && tries++ < 9) { child.kill(); setTimeout(open, 1000); } else stop(1); }
        });
        return;
    }
    if (q.url === '/') return r.setHeader('content-type', 'text/html').end(page);
    const font = /^\/fonts\/[\w-]+\.ttf$/.test(q.url) && q.url.slice(1);
    const f = font ? path.join(__dirname, font) : q.url === '/muxer.js' ? opt('muxer') : q.url === '/three.js' ? opt('three') : files[q.url] && path.join(__dirname, files[q.url]);
    if (!f) { r.statusCode = 404; return r.end(); }
    r.setHeader('content-type', f.endsWith('.js') ? 'text/javascript' : 'application/octet-stream').end(fs.readFileSync(f));
});
const open = () => (child = spawn(browser, ['--headless=new', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=' + opt('angle', 'd3d11'), '--disable-background-timer-throttling', `--user-data-dir=${profile}`, '--remote-debugging-port=0', `http://127.0.0.1:${server.address().port}/`], { stdio: 'ignore' }));
server.listen(0, '127.0.0.1', open);
