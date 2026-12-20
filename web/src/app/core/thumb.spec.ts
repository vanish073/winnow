import { afterEach, describe, expect, it, vi } from 'vitest';
import { readHead, THUMB_BYTES } from './thumb';

// A response whose body arrives in chunks of `chunk` bytes, recording whether it was cancelled.
function body(total: number, chunk: number) {
  let sent = 0;
  const state = { cancelled: false, sent: () => sent };
  const stream = new ReadableStream<Uint8Array>({
    pull(c) {
      if (sent >= total) return c.close();
      const n = Math.min(chunk, total - sent);
      c.enqueue(new Uint8Array(n).fill(sent % 251));
      sent += n;
    },
    cancel() {
      state.cancelled = true;
    },
  });
  return { stream, state };
}

describe('readHead (docs/BUGS.md #98)', () => {
  afterEach(() => vi.unstubAllGlobals());

  it('asks for the first max bytes as a range', async () => {
    const { stream } = body(1000, 300);
    const f = vi.fn(async () => new Response(stream, { status: 206 }));
    vi.stubGlobal('fetch', f);
    const out = await readHead('/demo/clips/a.mp4', 1000, new AbortController().signal);
    expect(out.length).toBe(1000);
    const init = (f.mock.calls[0] as unknown as [string, RequestInit])[1];
    expect(new Headers(init.headers).get('Range')).toBe('bytes=0-999');
  });

  it('cuts off a server that ignores the range at max bytes and stops reading', async () => {
    const { stream, state } = body(10 * 1024 * 1024, 64 * 1024);
    vi.stubGlobal('fetch', async () => new Response(stream, { status: 200 }));
    const out = await readHead('/x.mp4', THUMB_BYTES, new AbortController().signal);
    expect(out.length).toBe(THUMB_BYTES);
    expect(state.cancelled).toBe(true);
    expect(state.sent()).toBeLessThanOrEqual(THUMB_BYTES + 2 * 64 * 1024);
  });

  it('returns a shorter file whole', async () => {
    const { stream } = body(5000, 4096);
    vi.stubGlobal('fetch', async () => new Response(stream, { status: 206 }));
    expect((await readHead('/x.mp4', THUMB_BYTES, new AbortController().signal)).length).toBe(5000);
  });

  it('fails on an error status', async () => {
    vi.stubGlobal('fetch', async () => new Response('no', { status: 404 }));
    await expect(readHead('/x.mp4', THUMB_BYTES, new AbortController().signal)).rejects.toThrow('404');
  });

  it('reads at most 256 KB', () => {
    expect(THUMB_BYTES).toBe(262144);
  });
});
