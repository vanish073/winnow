// Static server for the Playwright tests: the built app (SPA fallback to index.html) and snapshots
// from e2e/.fixtures at /snapshots/<name>/, with HTTP Range support (video seeking needs it).
// With WINNOW_API set (the M5 live walkthrough), /v1/* and /healthz are proxied to it, streamed, so
// the alert stream works; without it there is no API and the app falls back to its bundled demo.
import { createReadStream, existsSync, statSync } from 'node:fs';
import { createServer, request } from 'node:http';
import { extname, join, normalize, resolve } from 'node:path';

const root = resolve(import.meta.dirname, '..');
const app = join(root, 'dist/winnow-web/browser');
const fixtures = join(root, 'e2e/.fixtures');
const port = Number(process.env.PORT ?? 4300);
const types = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript',
  '.css': 'text/css',
  '.json': 'application/json',
  '.jsonl': 'application/x-ndjson',
  '.mp4': 'video/mp4',
  '.ico': 'image/x-icon',
  '.svg': 'image/svg+xml',
};

function send(req, res, file) {
  const size = statSync(file).size;
  const type = types[extname(file)] ?? 'application/octet-stream';
  const range = /^bytes=(\d*)-(\d*)$/.exec(req.headers.range ?? '');
  if (range) {
    let start = range[1] === '' ? size - Number(range[2]) : Number(range[1]);
    let end = range[1] !== '' && range[2] !== '' ? Number(range[2]) : size - 1;
    end = Math.min(end, size - 1);
    if (start > end || start < 0) {
      res.writeHead(416, { 'Content-Range': `bytes */${size}` });
      return res.end();
    }
    res.writeHead(206, {
      'Content-Type': type,
      'Content-Length': end - start + 1,
      'Content-Range': `bytes ${start}-${end}/${size}`,
      'Accept-Ranges': 'bytes',
    });
    return createReadStream(file, { start, end }).pipe(res);
  }
  res.writeHead(200, { 'Content-Type': type, 'Content-Length': size, 'Accept-Ranges': 'bytes' });
  if (req.method === 'HEAD') return res.end();
  createReadStream(file).pipe(res);
}

const api = process.env.WINNOW_API ? new URL(process.env.WINNOW_API) : null;

function proxy(req, res) {
  const up = request(
    { host: api.hostname, port: api.port, method: req.method, path: req.url, headers: { ...req.headers, host: api.host } },
    (r) => {
      res.writeHead(r.statusCode ?? 502, r.headers);
      r.pipe(res);
    },
  );
  up.on('error', () => {
    if (!res.headersSent) res.writeHead(502);
    res.end();
  });
  req.pipe(up);
  res.on('close', () => up.destroy());
}

createServer((req, res) => {
  const path = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  if (api && (path.startsWith('/v1/') || path === '/healthz')) return proxy(req, res);
  const [base, rel] = path.startsWith('/snapshots/') ? [fixtures, path.slice('/snapshots/'.length)] : [app, path.slice(1)];
  const file = normalize(join(base, rel));
  if (!file.startsWith(base)) {
    res.writeHead(403);
    return res.end();
  }
  if (existsSync(file) && statSync(file).isFile()) return send(req, res, file);
  if (base === fixtures || extname(path)) {
    res.writeHead(404);
    return res.end();
  }
  send(req, res, join(app, 'index.html')); // SPA route
}).listen(port, '127.0.0.1', () => console.log(`serving on http://127.0.0.1:${port}`));
