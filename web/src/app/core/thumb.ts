// Reading the start of a clip for its thumbnail (docs/DASHBOARD.md section 7.4, second amendment).

/** The most a thumbnail reads of its clip (section 7.4, second amendment; docs/BUGS.md #98). Every
 * clip the edge has cut so far has its index and first frame inside the first 87 KB. */
export const THUMB_BYTES = 256 * 1024;

/** The first `max` bytes of `url`, asked for as a range; a server that ignores the range is cut off at
 * `max`. */
export async function readHead(url: string, max: number, signal: AbortSignal): Promise<Uint8Array> {
  const res = await fetch(url, { headers: { Range: `bytes=0-${max - 1}` }, signal });
  if (!res.ok || !res.body) throw new Error(`thumbnail: ${res.status}`);
  const reader = res.body.getReader();
  const out = new Uint8Array(max);
  let n = 0;
  try {
    while (n < max) {
      const { done, value } = await reader.read();
      if (done) break;
      const take = Math.min(value.length, max - n);
      out.set(value.subarray(0, take), n);
      n += take;
    }
  } finally {
    reader.cancel().catch(() => undefined);
  }
  return out.subarray(0, n);
}
