// The SPA rewrite in vercel.json (docs/DASHBOARD.md section 7.6, bug 103): page URLs get index.html,
// file paths never do, so a missing file is a 404 rather than the page.
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';

const config = JSON.parse(readFileSync(resolve(process.cwd(), 'vercel.json'), 'utf8'));
const spa = config.rewrites.find((r: { destination: string }) => r.destination === '/index.html');
const matches = (path: string) => new RegExp(`^${spa.source}$`).test(path);

describe('the SPA rewrite', () => {
  it('serves index.html for page URLs', () => {
    for (const p of ['/', '/inbox', '/search', '/eval', '/clips/61f10d6664787c2ae5af0743aedfff8d3897d4cdf3eead5011ef001ac06b8856']) {
      expect(matches(p), p).toBe(true);
    }
  });

  it('never for a file path, so a missing file is a 404', () => {
    for (const p of ['/chunk-DZF6_hdl.js', '/main-LADXK3KN.js', '/styles-I2LI6SRD.css', '/media/inter-latin-400-normal-55WT6UWF.woff2', '/favicon.ico', '/icon.svg']) {
      expect(matches(p), p).toBe(false);
    }
  });

  it('never for the demo snapshot or the evaluation data', () => {
    for (const p of ['/demo/clips.json', '/demo/clips/x', '/eval-data/nexar-test.json']) {
      expect(matches(p), p).toBe(false);
    }
  });
});
