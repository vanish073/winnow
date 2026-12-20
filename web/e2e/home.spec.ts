// The product home page (docs/DASHBOARD.md section 7.3): its figures are the committed test-split
// result, its clip is a confirmed one, the footage is credited, and its buttons reach the dashboard.
// No API: the app falls back to its bundled demo snapshot, as in the demo-mode walkthrough. That
// snapshot is never committed (CI has none), so the tests that need its clips skip without it, like
// demo.spec.ts (docs/BUGS.md #97); the figures and links are checked everywhere.
import { expect, test } from '@playwright/test';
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

// docs/DASHBOARD.md section 7.4: every inbox row's thumbnail draws a frame of its clip, two at a
// time, each letting go of its video so the page keeps its connections.
test('every inbox thumbnail draws a frame', async ({ page }) => {
  test.skip(noDemo, noDemoWhy);
  await page.goto('/inbox');
  const rows = page.getByTestId('clip-row');
  await expect(rows.first()).toBeVisible();
  const n = await rows.count();
  expect(n).toBeGreaterThan(0);
  await expect(page.locator('wn-clip-thumb[data-drawn]')).toHaveCount(n, { timeout: 30_000 });
  // Nothing is left holding a video once the frames are drawn.
  expect(await page.locator('video').count()).toBe(0);
});
