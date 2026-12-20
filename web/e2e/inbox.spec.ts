// Inbox and clip page against a mocked API (synthetic rows), plus light and dark screenshots
// (docs/DASHBOARD.md section 6). Screenshots of synthetic data only are kept in e2e/screens/.
import { expect, Page, test } from '@playwright/test';
import { existsSync, readFileSync } from 'node:fs';
import { join } from 'node:path';

/** The --bg value the token file sets for a scheme (light: :root; dark: the chosen-dark block). */
function tokenBg(scheme: 'light' | 'dark'): string {
  const css = readFileSync('src/styles/tokens.css', 'utf8');
  const sel = scheme === 'light' ? ':root {' : ":root[data-theme='dark'] {";
  const start = css.indexOf(sel);
  const body = css.slice(start, css.indexOf('}', start));
  const m = /--bg:\s*([^;]+);/.exec(body);
  if (start < 0 || !m) throw new Error(`no --bg for ${scheme} in tokens.css`);
  return m[1];
}

const now = Date.now();
const iso = (minAgo: number) => new Date(now - minAgo * 60_000).toISOString();

function row(i: number, over: Record<string, unknown>) {
  return {
    id: String(i).repeat(64).slice(0, 64),
    vehicle: `van-${100 + i}`,
    drive: `route-${(i % 3) + 1}`,
    created_at: iso(i * 7),
    bytes: 10_400_000 + i * 50_000,
    media_start: 100 + i * 60,
    media_end: 121 + i * 60,
    triggers: [115 + i * 60],
    value: 0.4 + (i % 5) * 0.1,
    button: false,
    config_version: 1,
    status: 'pending',
    score: null,
    threshold: null,
    has_dets: false,
    alerts: [],
    event_types: [],
    ...over,
  };
}

const rows = [
  row(1, { status: 'confirmed', score: 0.85, threshold: 0.39, alerts: ['confirmed'], event_types: ['cut_in'], has_dets: true }),
  row(2, { status: 'rejected', score: 0, threshold: 0.39, button: true, alerts: ['driver'] }),
  row(3, { status: 'confirmed', score: 0.54, threshold: 0.39, alerts: ['confirmed'], event_types: ['closing_fast', 'pedestrian_in_path'] }),
  row(4, { status: 'pending', event_types: ['closing_fast'] }),
  row(5, { status: 'rejected', score: 0.12, threshold: 0.39 }),
  row(6, { status: 'failed' }),
];
const newcomer = row(0, { created_at: iso(0), vehicle: 'van-777', status: 'confirmed', score: 0.91, threshold: 0.39, alerts: ['confirmed'], event_types: ['cut_in'] });

async function mockApi(page: Page, opts: { alertAfterFirstList: boolean }) {
  let lists = 0;
  // A healthy API, so a bundled demo snapshot is not chosen instead (docs/SEARCH.md section 6).
  await page.route('**/healthz', (r) => r.fulfill({ json: { status: 'ok', version: 'test' } }));
  await page.route('**/v1/clips?*', (r) => {
    lists++;
    const url = new URL(r.request().url());
    const f = url.searchParams.get('filter') ?? 'all';
    const all = opts.alertAfterFirstList && lists > 1 ? [newcomer, ...rows] : rows;
    const clips = all.filter((c) =>
      f === 'all' ? true : f === 'driver' ? c.button : f === 'pending' ? c.status === 'pending' : c.status === f,
    );
    return r.fulfill({ json: { clips, next: '' } });
  });
  await page.route('**/v1/alerts/stream', async (r) => {
    if (!opts.alertAfterFirstList) return r.fulfill({ status: 200, headers: { 'content-type': 'text/event-stream' }, body: ': quiet\n\n' });
    const alert = { id: 9, clip_id: newcomer.id, kind: 'confirmed', vehicle: 'van-777', created_at: iso(0) };
    return r.fulfill({
      status: 200,
      headers: { 'content-type': 'text/event-stream' },
      body: `retry: 60000\nid: 9\nevent: alert\ndata: ${JSON.stringify(alert)}\n\n`,
    });
  });
}

test.use({ viewport: { width: 1440, height: 900 } });

test('the inbox lists clips, filters by the URL and inserts a streamed alert', async ({ page }) => {
  await mockApi(page, { alertAfterFirstList: true });
  await page.goto('/inbox');
  const rowsLoc = page.getByTestId('clip-row');
  await expect(rowsLoc).toHaveCount(7); // the alert made the list reload with the newcomer
  await expect(rowsLoc.first()).toContainText('van-777');
  await expect(rowsLoc.first()).toContainText('New');
  await expect(page.locator('.cdk-live-announcer-element')).toHaveText(/Confirmed event from van-777/);

  await page.getByRole('button', { name: 'Driver' }).click();
  await expect(page).toHaveURL(/filter=driver/);
  await expect(rowsLoc).toHaveCount(1);
  await expect(rowsLoc.first()).toContainText('van-102');
  await expect(page.getByRole('button', { name: 'Driver' })).toHaveAttribute('aria-pressed', 'true');
});

test('the theme follows the system and can be chosen; screenshots', async ({ page }) => {
  await mockApi(page, { alertAfterFirstList: false });
  // A stream that stays open, as the live API's does; a mocked response ends at once and the page
  // would show the reconnecting state in the screenshots.
  await page.addInitScript(() => {
    class OpenStream extends EventTarget {
      onopen: ((e: Event) => void) | null = null;
      onerror: ((e: Event) => void) | null = null;
      readyState = 0;
      constructor(readonly url: string) {
        super();
        setTimeout(() => {
          this.readyState = 1;
          this.onopen?.(new Event('open'));
        });
      }
      close() {
        this.readyState = 2;
      }
    }
    (window as unknown as { EventSource: unknown }).EventSource = OpenStream;
  });
  for (const scheme of ['light', 'dark'] as const) {
    await page.emulateMedia({ colorScheme: scheme, reducedMotion: 'reduce' });
    await page.goto('/inbox');
    await expect(page.getByTestId('clip-row')).toHaveCount(6);
    const bg = await page.evaluate(() => getComputedStyle(document.documentElement).getPropertyValue('--bg').trim());
    // Compare the numbers with the token file (the production build writes 0.97 as .97), so a palette
    // change needs no edit here (docs/DASHBOARD.md section 7.2).
    const nums = (s: string) => (s.match(/-?\d*\.?\d+/g) ?? []).map(Number);
    expect(nums(bg)).toEqual(nums(tokenBg(scheme)));
    await page.screenshot({ path: `e2e/screens/inbox-${scheme}.png` });
  }
  // A manual choice wins over the system and is remembered.
  await page.emulateMedia({ colorScheme: 'light' });
  await page.getByRole('radio', { name: 'Dark' }).click();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  await page.reload();
  await expect(page.locator('html')).toHaveAttribute('data-theme', 'dark');
  await page.getByRole('radio', { name: 'System' }).click();
  await expect(page.locator('html')).not.toHaveAttribute('data-theme', /.+/);
});

const FIX = join(process.cwd(), 'e2e/.fixtures/sync');

test('the clip page, keyboard only; screenshots', async ({ page }) => {
  test.skip(!existsSync(join(FIX, 'truth.json')), 'no sync fixture');
  const truth = JSON.parse(readFileSync(join(FIX, 'truth.json'), 'utf8'));
  for (const scheme of ['light', 'dark'] as const) {
    await page.emulateMedia({ colorScheme: scheme, reducedMotion: 'reduce' });
    await page.goto(`/inbox?snapshot=/snapshots/sync`); // the inbox moved from / in S18 (section 7.3)
    const first = page.getByTestId('clip-row').first();
    await expect(first).toContainText('sync-gate');
    await first.getByRole('link').focus();
    await page.keyboard.press('Enter');
    await expect(page).toHaveURL(new RegExp(`/clips/${truth.id}`));
    await expect(page.getByTestId('overlay')).toHaveAttribute('data-sample-index', '0');
    await expect(page.getByTestId('clock')).toContainText('/ 0:20.0'); // the video's metadata is in
    await page.getByTestId('player').focus();
    for (let i = 0; i < 5; i++) await page.keyboard.press('.');
    await expect(page.getByTestId('overlay')).toHaveAttribute('data-frame-index', '5');
    await page.keyboard.press(',');
    await expect(page.getByTestId('overlay')).toHaveAttribute('data-frame-index', '4');
    await page.keyboard.press('ArrowRight'); // +1 s
    await expect(page.getByTestId('overlay')).toHaveAttribute('data-frame-index', '34');
    await page.screenshot({ path: `e2e/screens/clip-${scheme}.png` });
  }
});
