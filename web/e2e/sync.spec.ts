// S12 gate: the player draws boxes in sync, frame by frame (docs/DASHBOARD.md section 5).
// Needs the fixture from eval/winnow_eval/sync_fixture.py in e2e/.fixtures/sync.
import { expect, test } from '@playwright/test';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { PNG } from 'pngjs';

const FIX = join(process.cwd(), 'e2e/.fixtures/sync');
const BITS = 16;
const BLOCK = 40;
const W = 1280;
const H = 720;

interface Truth {
  id: string;
  fps: number;
  frames: { t: number; src: number; box: [number, number, number, number] }[];
}

/** Index from the barcode at (x, y): the middle half of each block, white >= 192, black <= 64. */
function readBarcode(png: PNG, x: number, y: number): number | null {
  let v = 0;
  for (let b = 0; b < BITS; b++) {
    let sum = 0;
    let n = 0;
    for (let yy = y + BLOCK / 4; yy < y + (3 * BLOCK) / 4; yy++) {
      for (let xx = x + b * BLOCK + BLOCK / 4; xx < x + b * BLOCK + (3 * BLOCK) / 4; xx++) {
        sum += png.data[(yy * png.width + xx) * 4];
        n++;
      }
    }
    const m = sum / n;
    if (m > 64 && m < 192) return null;
    v = (v << 1) | (m >= 192 ? 1 : 0);
  }
  return v;
}

function barcodeOf(png: PNG): number | null {
  const a = readBarcode(png, 0, 0);
  const b = readBarcode(png, W - BITS * BLOCK, H - BLOCK);
  return a !== null && a === b ? a : null;
}

/** The overlay box: rows and columns where the stroke colour runs long (80% of the box side). */
function findBox(png: PNG, rgb: number[], minW: number, minH: number): [number, number, number, number] | null {
  const match = (i: number) =>
    Math.abs(png.data[i] - rgb[0]) <= 3 && Math.abs(png.data[i + 1] - rgb[1]) <= 3 && Math.abs(png.data[i + 2] - rgb[2]) <= 3;
  const rows: number[] = [];
  const cols = new Array(png.width).fill(0);
  for (let y = 0; y < png.height; y++) {
    let n = 0;
    for (let x = 0; x < png.width; x++) {
      if (match((y * png.width + x) * 4)) {
        n++;
        cols[x]++;
      }
    }
    if (n >= minW) rows.push(y);
  }
  const colIdx = cols.flatMap((n, x) => (n >= minH ? [x] : []));
  const edges = (v: number[]): [number, number] | null => {
    if (v.length < 2) return null;
    const lo = v.filter((x) => x - v[0] < 4);
    const hi = v.filter((x) => v[v.length - 1] - x < 4);
    const mean = (a: number[]) => a.reduce((s, x) => s + x, 0) / a.length;
    // A 2 px stroke centred on the edge covers pixels edge-1 and edge: its mean + 0.5 is the edge.
    return [mean(lo) + 0.5, mean(hi) + 0.5];
  };
  const ys = edges(rows);
  const xs = edges(colIdx);
  return ys && xs ? [xs[0], ys[0], xs[1], ys[1]] : null;
}

test.skip(!existsSync(join(FIX, 'truth.json')), 'no sync fixture: run eval/winnow_eval/sync_fixture.py');

test('S12 gate: overlays in sync on every frame, stepping and playing', async ({ page }) => {
  test.setTimeout(90 * 60_000); // about 1 s per stepped frame: screenshot and pixel analysis
  const truth: Truth = JSON.parse(readFileSync(join(FIX, 'truth.json'), 'utf8'));
  const srcByT = new Map(truth.frames.map((f) => [String(f.t), f.src]));
  const report: Record<string, unknown> = { clip: truth.id, frames: truth.frames.length };

  await page.goto(`/clips/${truth.id}?snapshot=/snapshots/sync&size=native`);
  const overlay = page.getByTestId('overlay');
  const video = page.locator('video');
  await expect(overlay).toHaveAttribute('data-sample-index', /\d+/);
  await page.waitForFunction(() => (document.querySelector('video') as HTMLVideoElement).readyState >= 2);
  const box = await overlay.boundingBox();
  expect(box, 'overlay box').not.toBeNull();
  // 1 CSS px = 1 video px, on whole pixels, or the colours would be resampled.
  expect([box!.width, box!.height]).toEqual([W, H]);
  expect(Number.isInteger(box!.x) && Number.isInteger(box!.y), `stage at ${box!.x},${box!.y}`).toBe(true);
  // ... and all of it visible: nothing covers or clips the corners (bug 65: the side column did).
  const corners = await page.evaluate(
    ({ x, y, w, h }) =>
      [
        [x + 1, y + 1],
        [x + w - 2, y + 1],
        [x + 1, y + h - 2],
        [x + w - 2, y + h - 2],
      ].map(([cx, cy]) => document.elementFromPoint(cx, cy)?.tagName ?? null),
    { x: box!.x, y: box!.y, w: box!.width, h: box!.height },
  );
  expect(corners, 'what is at the stage corners').toEqual(['VIDEO', 'VIDEO', 'VIDEO', 'VIDEO']);
  const rgb = await page.evaluate(() => {
    const c = document.createElement('canvas').getContext('2d')!;
    c.fillStyle = getComputedStyle(document.documentElement).getPropertyValue('--cls-car').trim();
    c.fillRect(0, 0, 1, 1);
    return Array.from(c.getImageData(0, 0, 1, 1).data.slice(0, 3));
  });
  report['overlay_rgb'] = rgb;

  // ---- Stepping: every frame, from a screenshot ----
  await page.getByTestId('player').focus();
  const failures: unknown[] = [];
  const offsets: number[] = [];
  for (let i = 0; i < truth.frames.length; i++) {
    if (i > 0) {
      await page.keyboard.press('.');
    }
    const arrived = await page
      .waitForFunction(
        (n) => {
          const v = document.querySelector('video') as HTMLVideoElement;
          const c = document.querySelector('[data-testid=overlay]') as HTMLCanvasElement;
          return !v.seeking && c.dataset['frameIndex'] === String(n);
        },
        i,
        { timeout: 20_000 },
      )
      .then(() => true)
      .catch(() => false);
    if (!arrived) {
      // A frame the player never reaches is a failure, recorded; the steps after it would be off.
      const at = await overlay.getAttribute('data-frame-index');
      failures.push({ i, never_reached: true, frame_index_shown: at });
      break;
    }
    await page.evaluate(() => new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r))));
    const png = PNG.sync.read(await page.screenshot({ clip: box!, animations: 'allow' }));
    const code = barcodeOf(png);
    const sampleT = await overlay.getAttribute('data-sample-t');
    const drawnSrc = sampleT ? srcByT.get(sampleT) : undefined;
    const want = code === null ? null : truth.frames.find((f) => f.src === code)?.box;
    const found = findBox(png, rgb, 0.8 * 120, 0.8 * 80);
    const off = want && found ? Math.max(...found.map((v, k) => Math.abs(v - want[k]))) : Infinity;
    offsets.push(off);
    if (code === null || drawnSrc !== code || truth.frames[i].src !== code || !(off <= 2)) {
      failures.push({ i, barcode: code, drawn_src: drawnSrc ?? null, expected_src: truth.frames[i].src, found, want, off });
    }
    if (i % 100 === 0) console.log(`stepped ${i}/${truth.frames.length}, failures so far ${failures.length}`);
  }
  report['stepping'] = {
    frames: truth.frames.length,
    failures: failures.length,
    first_failures: failures.slice(0, 10),
    max_box_offset_px: Math.max(...offsets),
  };

  // ---- Playback at 1x: every presented frame, read in the page ----
  const play = await page.evaluate(async (frames) => {
    const srcByT = new Map(frames.map((f) => [String(f.t), f.src]));
    const v = document.querySelector('video') as HTMLVideoElement;
    const ov = document.querySelector('[data-testid=overlay]') as HTMLCanvasElement;
    // One copy of the frame at a quarter size (40 px blocks become 10 px): a full-size copy on every
    // callback starved playback (bug 67), and two copies can catch two frames (bug 68).
    const off = new OffscreenCanvas(320, 180);
    const ctx = off.getContext('2d', { willReadFrequently: true })!;
    const read = (img: ImageData, x: number, y: number) => {
      let val = 0;
      for (let b = 0; b < 16; b++) {
        let s = 0;
        let n = 0;
        for (let yy = y + 3; yy < y + 7; yy++)
          for (let xx = x + b * 10 + 3; xx < x + b * 10 + 7; xx++) {
            s += img.data[(yy * 320 + xx) * 4];
            n++;
          }
        const m = s / n;
        if (m > 64 && m < 192) return null;
        val = (val << 1) | (m >= 192 ? 1 : 0);
      }
      return val;
    };
    v.pause();
    v.currentTime = 0;
    await new Promise((r) => v.addEventListener('seeked', r, { once: true }));
    const rows: { mt: number; pf: number; barcode: number | null; drawn: number | null; sampleIndex: string }[] = [];
    const cb = (_now: number, md: VideoFrameCallbackMetadata) => {
      ctx.drawImage(v, 0, 0, 320, 180);
      const img = ctx.getImageData(0, 0, 320, 180);
      const a = read(img, 0, 0);
      const b = read(img, 160, 170);
      rows.push({
        mt: md.mediaTime,
        pf: md.presentedFrames,
        barcode: a !== null && a === b ? a : null,
        drawn: srcByT.get(ov.dataset['sampleT'] ?? '') ?? null,
        sampleIndex: ov.dataset['sampleIndex'] ?? '',
      });
      if (!v.ended) v.requestVideoFrameCallback(cb);
    };
    v.requestVideoFrameCallback(cb);
    const ended = new Promise((r) => v.addEventListener('ended', r, { once: true }));
    await v.play();
    await ended;
    return rows;
  }, truth.frames);
  // The player's contract: the sample drawn is the one for the frame at mediaTime (the frame on
  // screen, checked against its pixels while stepping). The barcode is copied after the callback
  // starts, so during play it can be a later frame but never an earlier one (bug 67).
  const atMt = (mt: number) => truth.frames[Math.round(mt * truth.fps)]?.src ?? null;
  const bad = play.filter((r) => r.drawn === null || r.drawn !== atMt(r.mt) || r.barcode === null || r.barcode < r.drawn);
  const lagged = play.filter((r) => r.barcode !== null && r.drawn !== null && r.barcode > r.drawn);
  const presented = play.length;
  const span = play.length ? truth.frames.length - 1 - 0 : 0;
  const seen = new Set(play.map((r) => Math.round(r.mt * truth.fps)));
  report['playback'] = {
    callbacks: presented,
    mismatches: bad.length,
    first_mismatches: bad.slice(0, 10),
    capture_later_than_mediatime: lagged.length,
    capture_lag_frames_max: Math.max(0, ...lagged.map((r) => r.barcode! - r.drawn!)),
    capture_lag_rows: lagged.slice(0, 50),
    distinct_frames_seen: seen.size,
    frames_in_clip: span + 1,
    skipped_by_browser: span + 1 - seen.size,
  };

  mkdirSync('test-results', { recursive: true });
  writeFileSync('test-results/sync-gate.json', JSON.stringify(report, null, 1));
  console.log(JSON.stringify({ stepping: report['stepping'], playback: { ...(report['playback'] as object), first_mismatches: undefined } }));
  expect(failures, 'stepping failures').toEqual([]);
  expect(bad, 'playback mismatches').toEqual([]);
  expect(presented).toBeGreaterThan(0);
  await expect(video).toBeVisible();
});
