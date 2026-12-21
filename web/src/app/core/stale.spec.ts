import { describe, expect, it, vi } from 'vitest';
import { isChunkLoadError, RELOAD_KEY, RELOAD_WINDOW_MS, reloadOnce } from './stale';

function memory() {
  const m = new Map<string, string>();
  return { getItem: (k: string) => m.get(k) ?? null, setItem: (k: string, v: string) => void m.set(k, v), m };
}

describe('isChunkLoadError', () => {
  it('recognises the Chromium, Firefox and Safari wordings', () => {
    expect(isChunkLoadError(new TypeError('Failed to fetch dynamically imported module: https://x/chunk-ABC.js'))).toBe(true);
    expect(isChunkLoadError(new TypeError('error loading dynamically imported module: https://x/chunk-ABC.js'))).toBe(true);
    expect(isChunkLoadError(new TypeError('Importing a module script failed.'))).toBe(true);
    expect(
      isChunkLoadError(
        new TypeError("Failed to load module script: Expected a JavaScript module script but the server responded with a MIME type of \"text/html\". Strict MIME type checking is enforced for module scripts per HTML spec. is not a valid JavaScript MIME type"),
      ),
    ).toBe(true);
  });

  it('ignores other errors', () => {
    expect(isChunkLoadError(new Error('Cannot match any routes. URL Segment: x'))).toBe(false);
    expect(isChunkLoadError(new TypeError("Cannot read properties of undefined (reading 'id')"))).toBe(false);
    expect(isChunkLoadError(undefined)).toBe(false);
    expect(isChunkLoadError(null)).toBe(false);
  });
});

describe('reloadOnce', () => {
  it('loads the URL afresh the first time', () => {
    const s = memory();
    const assign = vi.fn();
    expect(reloadOnce('/eval', s, assign, 1000)).toBe(true);
    expect(assign).toHaveBeenCalledWith('/eval');
    expect(JSON.parse(s.m.get(RELOAD_KEY)!)).toEqual({ url: '/eval', at: 1000 });
  });

  it('does not reload the same URL again within the window', () => {
    const s = memory();
    const assign = vi.fn();
    reloadOnce('/eval', s, assign, 1000);
    expect(reloadOnce('/eval', s, assign, 1000 + RELOAD_WINDOW_MS - 1)).toBe(false);
    expect(assign).toHaveBeenCalledTimes(1);
  });

  it('reloads again after the window, or for another URL', () => {
    const s = memory();
    const assign = vi.fn();
    reloadOnce('/eval', s, assign, 1000);
    expect(reloadOnce('/inbox', s, assign, 1001)).toBe(true);
    expect(reloadOnce('/inbox', s, assign, 1001 + RELOAD_WINDOW_MS)).toBe(true);
    expect(assign).toHaveBeenCalledTimes(3);
  });

  it('survives an unreadable stored value', () => {
    const s = memory();
    s.m.set(RELOAD_KEY, 'not json');
    const assign = vi.fn();
    expect(reloadOnce('/eval', s, assign, 5)).toBe(true);
  });
});
