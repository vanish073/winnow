// The product home page (docs/DASHBOARD.md section 7.3): its figures are the committed test-split
// result, its clip is a confirmed one, the footage is credited, and its buttons reach the dashboard.
// No API: the app falls back to its bundled demo snapshot, as in the demo-mode walkthrough. That
// snapshot is never committed (CI has none), so the tests that need its clips skip without it, like
// demo.spec.ts (docs/BUGS.md #97); the figures and links are checked everywhere.
import { expect, test, type Page } from '@playwright/test';
import { existsSync, readFileSync } from 'node:fs';

const noDemo = !existsSync('public/demo/clips.json');
const noDemoWhy = 'no demo snapshot: make demo-snapshot SNAPSHOT=<data run>/snapshot';

const run = JSON.parse(readFileSync('public/eval-data/nexar-test.json', 'utf8'));
const pct = (v: number) => `${(Math.round(v * 1000) / 10).toFixed(1)}%`;

test('the home page shows the committed result and links to the evaluation', async ({ page }) => {
  await page.goto('/');
  await expect(page.getByRole('heading', { level: 1 })).toHaveText('Only the seconds worth sending.');

  for (const [key, budget] of [
    ['5', '0.05'],
    ['10', '0.1'],
  ] as const) {
    await expect(page.getByTestId(`home-recall-${key}`)).toHaveText(pct(run.methods.winnow.summary[`recall@${budget}`]));
  }
  const result = page.locator('section[aria-labelledby="result-h"]');
  await expect(result).toContainText(`Random windows ${pct(run.methods.random.summary['recall@0.05'])}`);
  await expect(result).toContainText(`Frame differencing ${pct(run.methods.frame_diff.summary['recall@0.05'])}`);
  await expect(result).toContainText(`${run.meta.videos.toLocaleString('en')} real dashcam clips and ${run.meta.events} events`);

  // Exactly one current page in the navigation (bug 93), and it is the overview.
  await expect(page.getByRole('navigation', { name: 'Main' }).locator('[aria-current="page"]')).toHaveText('Overview');

  await page.getByTestId('home-eval').click();
  await expect(page).toHaveURL(/\/eval$/);
  await expect(page.getByTestId('eval-chart')).toBeVisible();
});

test('the home page shows a confirmed clip with its credit and opens the inbox', async ({ page }) => {
  test.skip(noDemo, noDemoWhy);
  await page.goto('/');
  const video = page.getByTestId('home-video');
  await expect(video).toHaveAttribute('data-status', 'confirmed');
  const credit = page.getByTestId('home-credit');
  await expect(credit).toContainText('© Nexar');
  await expect(credit).toContainText('Nexar Open Data License');
  await expect(credit).toContainText('blurred');

  await page.getByTestId('home-inbox').click();
  await expect(page).toHaveURL(/\/inbox$/);
  await expect(page.getByTestId('clip-row').first()).toBeVisible();
});

// docs/BUGS.md #95: an inbox link from before the move keeps its filter.
test('an old inbox link with a filter opens the inbox, filtered', async ({ page }) => {
  await page.goto('/?filter=confirmed');
  await expect(page).toHaveURL(/\/inbox\?filter=confirmed$/);
  await expect(page.getByRole('button', { name: 'Confirmed', pressed: true })).toBeVisible();
});

// docs/DASHBOARD.md section 7.4 and its second amendment (docs/BUGS.md #98): every inbox row's
// thumbnail draws its clip's first frame from one request of at most 256 KB, and nothing else of any
// clip is requested; on a 10 Mbit/s line every row draws within 15 s.
const THUMB_BYTES = 256 * 1024;

async function clipTraffic(page: Page) {
  const cdp = await page.context().newCDPSession(page);
  await cdp.send('Network.enable');
  const urls = new Map<string, string>();
  const bytes = new Map<string, number>();
  cdp.on('Network.requestWillBeSent', (e) => urls.set(e.requestId, e.request.url));
  cdp.on('Network.dataReceived', (e) => bytes.set(e.requestId, (bytes.get(e.requestId) ?? 0) + e.dataLength));
  const clips = () =>
    [...urls]
      .filter(([, u]) => /\.mp4(\?|$)|\/video(\?|$)/.test(u))
      .map(([id, u]) => ({ url: u, bytes: bytes.get(id) ?? 0 }));
  return { cdp, clips };
}

async function drawAll(page: Page, timeout: number) {
  await page.goto('/inbox');
  const rows = page.getByTestId('clip-row');
  await expect(rows.first()).toBeVisible();
  const n = await rows.count();
  expect(n).toBeGreaterThan(0);
  const t0 = Date.now();
  for (let i = 0; i < n; i++) await rows.nth(i).scrollIntoViewIfNeeded(); // thumbnails load near the viewport
  await expect(page.locator('wn-clip-thumb[data-drawn]')).toHaveCount(n, { timeout });
  return { n, ms: Date.now() - t0 };
}

// A clip's bytes come from `/demo/clips/<id>.mp4` in demo mode, and live from the store's presigned
// `…/clips/<id>.mp4?X-Amz-…` the API redirects to (the request keeps its id through the redirect).
function checkTraffic(list: { url: string; bytes: number }[], n: number) {
  const mp4 = list.filter((c) => /\.mp4(\?|$)/.test(c.url));
  expect(mp4).toHaveLength(n); // one request per row, nothing else
  expect(new Set(mp4.map((c) => c.url.split('?')[0])).size).toBe(n);
  for (const c of mp4) expect(c.bytes, c.url).toBeLessThanOrEqual(THUMB_BYTES);
  return mp4.reduce((a, c) => a + c.bytes, 0);
}

test('every inbox thumbnail draws a frame from at most 256 KB of its clip', async ({ page }) => {
  test.skip(noDemo, noDemoWhy);
  const { clips } = await clipTraffic(page);
  const { n, ms } = await drawAll(page, 30_000);
  await page.waitForTimeout(1000); // anything late would show here
  const total = checkTraffic(clips(), n);
  console.log(`thumbnails: ${n} drawn in ${ms} ms, ${total} bytes of video`);
  // Nothing is left holding a video once the frames are drawn.
  expect(await page.locator('video').count()).toBe(0);
});

test('on a 10 Mbit/s line every inbox thumbnail draws within 15 s', async ({ page }) => {
  test.skip(noDemo, noDemoWhy);
  const { cdp, clips } = await clipTraffic(page);
  await cdp.send('Network.emulateNetworkConditions', {
    offline: false,
    latency: 40,
    downloadThroughput: 10_000_000 / 8,
    uploadThroughput: 10_000_000 / 8,
  });
  const { n, ms } = await drawAll(page, 15_000);
  const total = checkTraffic(clips(), n);
  console.log(`thumbnails at 10 Mbit/s: ${n} drawn in ${ms} ms, ${total} bytes of video`);
});
