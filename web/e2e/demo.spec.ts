// M5: the 2-minute demo walkthrough (docs/SEARCH.md section 7). Each step asserts what it shows.
//
//   live:  WINNOW_API=http://127.0.0.1:8080 WINNOW_WALKTHROUGH=<work>/walkthrough.json npx playwright test demo.spec.ts
//   make demo (docs/RELEASE.md section 4): WINNOW_API=1 WINNOW_BASE_URL=http://127.0.0.1:8090 npx playwright test demo.spec.ts
//          the live stack with no vehicle uploading, so step 2 is skipped and named in the result.
//   public: WINNOW_API=1 WINNOW_BASE_URL=https://<deployment> npx playwright test demo.spec.ts   (the same)
//   demo:  npx playwright test demo.spec.ts      (no API; the build's bundled snapshot, web/public/demo)
//   video: WINNOW_RECORD=<out>.webm npx playwright test demo.spec.ts   (docs/RELEASE.md section 6)
//          the demo walkthrough recorded at 1280x720 with a caption per step and a longer pause to
//          read it; the 120 s limit does not apply to a recording.
//
// The app is the production build (npm run build) served by e2e/serve.mjs. Map tiles are routed to
// a local blank style, and every other request off this machine is refused.

import { execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname } from 'node:path';
import { expect, test } from '@playwright/test';
import { todOfHour } from '../src/app/core/search';

const live = !!process.env['WINNOW_API'];
const mode = live ? 'live' : 'demo';
const record = process.env['WINNOW_RECORD'];
/** A viewer's beat after each step. Part of the script: the walkthrough is not run faster to fit. */
const PAUSE_MS = record ? 4000 : 1500;
/** What the video says at each step (shown only when recording). */
const CAPTIONS: Record<number, string> = {
  1: 'The inbox: clips the vehicles chose to upload, each checked again in the cloud by a larger model',
  2: 'A driver presses the button: the clip arrives live',
  3: "A confirmed clip, with the detector's boxes drawn over the video",
  4: "Stepping to the event's peak frame",
  5: 'The incident report: sentences built only from recorded facts, with no finding of cause or fault',
  6: 'Search by event type, vehicle class and time of day',
  7: 'The results on the map (an illustrative route: the Nexar clips have no GPS)',
  8: 'Search this area',
  9: 'The evaluation: share of events caught against share of bytes uploaded',
};
const LIMIT_MS = 120_000;
const BLANK_STYLE = {
  version: 8,
  sources: {},
  layers: [{ id: 'bg', type: 'background', paint: { 'background-color': '#e9ebee' } }],
};
const BANNED = ['collision', 'crash', 'accident', 'fault', 'injur', 'speeding', 'km/h', 'mph'];
const ALLOWED = 'no finding of cause or fault';

interface Sentence {
  text: string;
  source: string;
  facts: Record<string, unknown>;
}

test.describe.configure({ timeout: 10 * 60_000 });
if (record) test.use({ viewport: { width: 1280, height: 720 }, video: { mode: 'on', size: { width: 1280, height: 720 } } });
// Demo mode needs the bundled snapshot, which is never committed (CI has none); like the sync gate's fixture.
test.skip(!live && !existsSync('public/demo/clips.json'), 'no demo snapshot: make demo-snapshot SNAPSHOT=<data run>/snapshot');

test(`M5 walkthrough, ${mode}`, async ({ page }) => {
  const out: Record<string, unknown> = { mode, started: new Date().toISOString(), steps: [] as unknown[] };
  const steps = out['steps'] as { n: number; name: string; ms: number }[];
  const outPath = process.env['WINNOW_M5_OUT'] ?? `test-results/m5-${mode}.json`;
  const save = () => {
    mkdirSync(dirname(outPath), { recursive: true });
    writeFileSync(outPath, JSON.stringify(out, null, 1) + '\n');
  };

  // Nothing leaves the machine, except to the deployment under test (WINNOW_BASE_URL): tiles get a
  // blank style, anything else external is refused.
  // (Playwright runs the most recently registered matching route first.)
  // A recording loads the real map tiles, so the video shows streets; nothing else is let out.
  const site = process.env['WINNOW_BASE_URL'] ? new URL(process.env['WINNOW_BASE_URL']).origin : null;
  const tiles = 'https://tiles.openfreemap.org';
  await page.route(/^https?:\/\/(?!127\.0\.0\.1[:/])/, (r) => {
    const origin = new URL(r.request().url()).origin;
    return origin === site || (record && origin === tiles) ? r.fallback() : r.abort();
  });
  if (!record) await page.route(`${tiles}/**`, (r) => r.fulfill({ json: BLANK_STYLE }));

  // The caption survives navigation: it is kept in sessionStorage and redrawn on every page load.
  if (record) {
    await page.addInitScript(() => {
      const draw = () => {
        const text = sessionStorage.getItem('wn-caption');
        let el = document.getElementById('wn-caption');
        if (!text) return el?.remove();
        if (!el) {
          el = document.createElement('div');
          el.id = 'wn-caption';
          el.setAttribute('aria-hidden', 'true');
          el.style.cssText =
            'position:fixed;left:50%;bottom:28px;transform:translateX(-50%);z-index:2147483647;pointer-events:none;' +
            'max-width:80%;padding:10px 18px;border-radius:8px;background:rgba(17,20,24,.86);color:#fff;' +
            'font:500 20px/1.35 system-ui,sans-serif;text-align:center;box-shadow:0 4px 16px rgba(0,0,0,.3)';
          document.body.appendChild(el);
        }
        el.textContent = text;
      };
      (window as unknown as { __wnCaption: () => void }).__wnCaption = draw;
      if (document.body) draw();
      else document.addEventListener('DOMContentLoaded', draw);
    });
  }
  const caption = async (text: string) => {
    if (!record) return;
    await page.evaluate((t) => {
      sessionStorage.setItem('wn-caption', t);
      (window as unknown as { __wnCaption?: () => void }).__wnCaption?.();
    }, text);
  };

  const t0 = Date.now();
  const step = async (n: number, name: string, fn: () => Promise<void>) => {
    const s = Date.now();
    if (n > 1) await caption(CAPTIONS[n] ?? name);
    try {
      await fn();
    } catch (e) {
      out['failed_step'] = { n, name, error: String(e).replace(/\x1b\[[0-9;]*m/g, '') };
      out['total_ms'] = Date.now() - t0;
      save();
      throw e;
    }
    await page.waitForTimeout(PAUSE_MS);
    steps.push({ n, name, ms: Date.now() - s });
  };

  // 1. The inbox.
  await step(1, 'Open the inbox', async () => {
    await page.goto('/inbox'); // the inbox moved from / in S18 (docs/DASHBOARD.md section 7.3)
    await caption(CAPTIONS[1]);
    const banner = page.getByTestId('demo-banner');
    if (live) await expect(banner).toHaveCount(0);
    else {
      await expect(banner).toBeVisible();
      await expect(banner).toContainText('Nexar');
      await expect(banner).toContainText('Open Data License');
      await expect(banner).toContainText('illustrative');
    }
    await expect(page.locator('[data-testid=clip-row][data-status=confirmed]').first()).toBeVisible({ timeout: 15_000 });
    await expect(page.locator('[data-testid=clip-row] >> text=Confirmed').first()).toBeVisible();
    if (live) await expect(page.getByTestId('live')).toContainText('Live', { timeout: 15_000 });
  });

  // 2. A driver report arrives live (live stack only, with a held-back clip to upload).
  if (live && !process.env['WINNOW_WALKTHROUGH']) {
    out['skipped'] = [{ n: 2, name: 'A driver report arrives live', reason: 'no vehicle uploading during the walkthrough' }];
  } else if (live) {
    await step(2, 'A driver report arrives live', async () => {
      const walk = JSON.parse(readFileSync(process.env['WINNOW_WALKTHROUGH']!, 'utf8'));
      const before = await page.getByTestId('clip-row').count();
      const [cmd, ...args] = walk.held_upload as string[];
      execFileSync(cmd, args, { stdio: 'pipe', timeout: 60_000 });
      // The button clip's row arrives, marked New and as a driver report, and is announced.
      const link = page.locator(`[data-testid=clip-row] a[href="/clips/${walk.held_sha256}"]`);
      await expect(link).toBeVisible({ timeout: 20_000 });
      await expect(link).toHaveAttribute('aria-label', /driver report/);
      // `has` is resolved inside each row, so it takes the link's selector relative to the row.
      const row = page.locator('[data-testid=clip-row]', { has: page.locator(`a[href="/clips/${walk.held_sha256}"]`) });
      await expect(row).toContainText('New');
      await expect(page.locator('.cdk-live-announcer-element')).toContainText('Driver report from');
      // Every clip the held-back replay queued is uploaded (the clip may also hold an edge event).
      const held = walk.held_all as string[];
      await expect(page.getByTestId('clip-row')).toHaveCount(before + held.length, { timeout: 20_000 });
      out['held_clip'] = walk.held_sha256;
    });
  }

  // 3. The confirmed clip.
  let clipId = '';
  let reportJson: { sentences: Sentence[]; markdown: string } | null = null;
  await step(3, 'Open the confirmed clip', async () => {
    const row = page.locator('[data-testid=clip-row][data-status=confirmed]:not([data-events="0"])').first();
    const link = row.getByRole('link');
    clipId = ((await link.getAttribute('href')) ?? '').replace('/clips/', '');
    expect(clipId).toMatch(/^[0-9a-f]{64}$/);
    const rep = page.waitForResponse((r) => r.url().includes(clipId) && /\/report$|\.report\.json$/.test(r.url()));
    await link.click();
    reportJson = await (await rep).json();
    await expect(page.getByTestId('event-span').first()).toBeVisible();
    await page.getByTestId('play').click();
    await page.waitForFunction(() => {
      const v = document.querySelector('video');
      return !!v && !v.paused && v.currentTime > 0.5;
    }, undefined, { timeout: 15_000 });
    await expect(page.getByTestId('overlay')).toHaveAttribute('data-sample-index', /^\d+$/);
    out['clip'] = clipId;
  });

  // 4. The event's peak frame.
  let evClass = '';
  let evType = '';
  let evLabel = '';
  await step(4, "Step to the event's peak frame", async () => {
    const ev = page.getByTestId('event-peak').first();
    evClass = (await ev.getAttribute('data-class'))!;
    evType = (await ev.getAttribute('data-type'))!;
    evLabel = (await ev.getAttribute('data-label'))!;
    const peak = Number(await ev.getAttribute('data-peak'));
    await ev.click();
    await page.waitForFunction(
      (p) => {
        const v = document.querySelector('video');
        const c = document.querySelector('[data-testid=overlay]') as HTMLCanvasElement | null;
        return !!v && !!c && v.paused && !v.seeking && Math.abs(v.currentTime - p) < 0.05 && Math.abs(Number(c.dataset['mediaTime']) - v.currentTime) < 0.05;
      },
      peak,
      { timeout: 15_000 },
    );
    const tracks = ((await page.getByTestId('overlay').getAttribute('data-tracks')) ?? '').split(' ').filter(Boolean);
    out['peak'] = { t: peak, class: evClass, type: evType, overlay_tracks: tracks };
    expect(tracks.some((t) => t.endsWith(`:${evClass}`)), `a confirmed ${evClass} track drawn at the peak`).toBe(true);
  });

  // 5. The incident report.
  let recordedAt = '';
  await step(5, 'Read the incident report', async () => {
    const r = reportJson!;
    const panel = page.getByTestId('report');
    await expect(panel.locator('li').first()).toBeVisible();
    const shown = (await panel.locator('li').allInnerTexts()).map((t) => t.trim());
    expect(shown).toEqual(r.sentences.map((s) => s.text));
    const text = r.sentences.map((s) => s.text).join(' ').toLowerCase();
    expect(text).toContain(evLabel.toLowerCase());
    expect(text).toContain(evClass === 'two_wheeler' ? 'two-wheeler' : evClass.replace(/_/g, ' '));
    expect(text).toContain('confirmed');
    // Section 3: every number is in its sentence's facts; no banned word.
    for (const s of r.sentences) {
      for (const n of s.text.match(/\d+(\.\d+)?/g) ?? []) {
        expect(
          Object.values(s.facts).some((v) => typeof v === 'string' && v.includes(n)),
          `${n} in the facts of "${s.text}"`,
        ).toBe(true);
      }
    }
    const md = r.markdown.toLowerCase().replaceAll(ALLOWED, '');
    for (const b of BANNED) expect(md, `banned word ${b}`).not.toContain(b);
    await expect(page.getByTestId('report-closing')).toContainText(ALLOWED, { ignoreCase: true });
    recordedAt = String(r.sentences.find((s) => s.facts['recorded_at'])?.facts['recorded_at'] ?? '');
    expect(recordedAt).toMatch(/^\d{4}-\d{2}-\d{2}T\d{2}:/);
    // An illustrative position on screen carries its label.
    await expect(page.getByTestId('position')).toContainText('illustrative position');
  });

  // 6. Search by event type, vehicle class and time of day.
  const tod = todOfHour(Number(recordedAt.slice(11, 13)));
  await step(6, 'Search: event type + vehicle class + time of day', async () => {
    await page.getByRole('link', { name: 'Search', exact: true }).click();
    await expect(page.getByTestId('result-count')).toBeVisible({ timeout: 15_000 });
    for (const [facet, value] of [
      ['event', evType],
      ['class', evClass],
      ['tod', tod],
    ] as const) {
      const box = page.getByTestId(`facet-${facet}`).locator(`input[data-value="${value}"]`);
      await box.check();
      await expect(page).toHaveURL(new RegExp(`${facet}=${value}`));
      await expect(box).toBeChecked();
    }
    await expect(page.locator(`[data-testid=result-row] a[href="/clips/${clipId}"]`)).toHaveCount(1, { timeout: 15_000 });
    for (const [facet, value] of [
      ['event', evType],
      ['class', evClass],
      ['tod', tod],
    ]) {
      const count = page.getByTestId(`facet-${facet}`).locator('label', { has: page.locator(`input[data-value="${value}"]`) }).locator('span.tabular');
      await expect(count).toHaveText(/^[1-9]\d*$/);
    }
    out['search_url'] = page.url();
  });

  // 7. The map.
  await step(7, 'The map', async () => {
    const map = page.getByTestId('map');
    await expect(map).toHaveAttribute('data-ready', 'true', { timeout: 20_000 });
    await expect(map).toHaveAttribute('data-rendered', new RegExp(clipId), { timeout: 20_000 });
    await expect(page.getByTestId('illustrative-note')).toBeVisible();
  });

  // 8. Search this area.
  await step(8, '"Search this area"', async () => {
    await page.getByTestId('search-area').click();
    await expect(page).toHaveURL(/bbox=/);
    await expect(page.getByTestId('area-chip')).toBeVisible();
    const bbox = new URL(page.url()).searchParams.get('bbox')!.split(',').map(Number);
    const [w, s, e, n] = bbox;
    await expect(page.locator(`[data-testid=result-row] a[href="/clips/${clipId}"]`)).toHaveCount(1, { timeout: 15_000 });
    const rows = page.getByTestId('result-row');
    const k = await rows.count();
    expect(k).toBeGreaterThan(0);
    for (let i = 0; i < k; i++) {
      const m = /(-?\d+\.\d+), (-?\d+\.\d+)/.exec(await rows.nth(i).innerText());
      expect(m, 'every result has a position').not.toBeNull();
      const lat = Number(m![1]);
      const lon = Number(m![2]);
      // Shown to 4 decimals: allow half a unit of that rounding.
      expect(lat).toBeGreaterThanOrEqual(s - 5e-5);
      expect(lat).toBeLessThanOrEqual(n + 5e-5);
      expect(lon).toBeGreaterThanOrEqual(w - 5e-5);
      expect(lon).toBeLessThanOrEqual(e + 5e-5);
      await expect(rows.nth(i)).toContainText('illustrative position');
    }
    out['area'] = { bbox, results: k };
  });

  // 9. The eval page.
  await step(9, 'Eval page', async () => {
    await page.getByRole('link', { name: 'Evaluation', exact: true }).click();
    await expect(page.getByTestId('eval-label')).toContainText('Nexar');
    await expect(page.getByTestId('eval-label')).toContainText('split');
    await expect(page.getByTestId('eval-label')).toContainText('commit');
    await expect(page.getByTestId('eval-chart').locator('svg path[stroke-width="2"]')).toHaveCount(3);
    await expect(page.getByTestId('eval-table').locator('tbody tr')).toHaveCount(4);
  });

  out['total_ms'] = Date.now() - t0;
  out['pass'] = (out['total_ms'] as number) <= LIMIT_MS;
  save();
  if (record) {
    await caption('');
    await page.waitForTimeout(500);
    const video = page.video();
    await page.close();
    await video!.saveAs(record);
    return;
  }
  expect(out['total_ms'] as number, 'walkthrough within 120 s').toBeLessThanOrEqual(LIMIT_MS);
});
