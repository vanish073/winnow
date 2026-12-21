// The page rewrites in vercel.json (docs/DASHBOARD.md section 7.6, amended; bug 103): the app's
// pages get index.html, nothing else does, so a missing file is Vercel's 404 rather than the page.
// Vercel's source syntax is path-to-regexp; the patterns here are kept to names and one `:id`, so
// they mean the same in JavaScript's regular expressions (a lookahead did not, see the amendment).
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { routes } from '../app.routes';

const config = JSON.parse(readFileSync(resolve(process.cwd(), 'vercel.json'), 'utf8'));
const pages: string[] = config.rewrites
  .filter((r: { destination: string }) => r.destination === '/index.html')
  .map((r: { source: string }) => r.source);
const toRegex = (source: string) => new RegExp(`^${source.replace(/:[a-z]+/g, '[^/]+')}/?$`);
const served = (path: string) => path === '/' || pages.some((s) => toRegex(s).test(path));

describe('the page rewrites', () => {
  it('run without Vercel\'s Angular preset, whose default routes send every path to index.html', () => {
    expect(config.framework).toBeNull();
  });

  it('use only plain names and one :id, no lookaheads or anchors', () => {
    for (const s of pages) expect(s, s).toMatch(/^\/(\([a-z|]+\)|[a-z]+\/:id)$/);
  });

  it('cover every page route of the app', () => {
    const paths = routes.map((r) => r.path).filter((p): p is string => p !== undefined && p !== '**');
    for (const p of paths) expect(served('/' + p.replace(':id', 'abc123')), p).toBe(true);
  });

  it('serve the app for page URLs', () => {
    for (const p of ['/', '/inbox', '/search', '/eval', '/clips/61f10d6664787c2ae5af0743aedfff8d3897d4cdf3eead5011ef001ac06b8856']) {
      expect(served(p), p).toBe(true);
    }
  });

  it('never for a file or a made-up path, so those are 404', () => {
    for (const p of ['/chunk-DZF6_hdl.js', '/main-LADXK3KN.js', '/styles-I2LI6SRD.css', '/media/x.woff2', '/nothing', '/demo/clips.json', '/eval-data/nexar-test.json', '/inboxes', '/clips/a/b']) {
      expect(served(p), p).toBe(false);
    }
  });
});
