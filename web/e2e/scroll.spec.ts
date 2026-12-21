// Scroll effects on the home page (docs/DASHBOARD.md section 7.7): scroll-driven, home page only,
// none with reduced motion. Chromium supports scroll-driven animations, so the effects are present here.
import { expect, test, type Page } from '@playwright/test';

const MARKED = '.sx-recede, .sx-grow, .sx-rise';

/** For each marked element: how many animations it has, and whether they follow a view timeline. */
function timelines(page: Page) {
  return page.locator(MARKED).evaluateAll((els) =>
    els.map((e) => {
      const a = e.getAnimations();
      return { n: a.length, view: a.every((x) => x.timeline?.constructor.name === 'ViewTimeline') };
    }),
  );
}

test('the home page sections follow the scroll, and reach their final state in view', async ({ page }) => {
  await page.goto('/');
  await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
  const t = await timelines(page);
  expect(t.length).toBeGreaterThanOrEqual(7); // the opening, the video, 2 headings, 2 figures, 3 cards
  for (const x of t) expect(x).toEqual({ n: 1, view: true });

  // Below the fold, a card starts faded; once scrolled into the middle of the view it is fully there.
  const card = page.locator('article.sx-rise').last();
  expect(Number(await card.evaluate((e) => getComputedStyle(e).opacity))).toBeLessThan(1);
  await card.evaluate((e) => e.scrollIntoView({ block: 'center' }));
  await expect.poll(() => card.evaluate((e) => getComputedStyle(e).opacity)).toBe('1');
  await expect.poll(() => card.evaluate((e) => getComputedStyle(e).transform)).toMatch(/^(none|matrix\(1, 0, 0, 1, 0, 0\))$/);

  // The opening recedes once it scrolls off the top.
  const hero = page.locator('.sx-recede');
  expect(Number(await hero.evaluate((e) => getComputedStyle(e).opacity))).toBeLessThan(1);
});

test('with reduced motion nothing animates and everything is in place', async ({ page }) => {
  await page.emulateMedia({ reducedMotion: 'reduce' });
  await page.goto('/');
  await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
  for (const x of await timelines(page)) expect(x.n).toBe(0);
  for (const o of await page.locator(MARKED).evaluateAll((els) => els.map((e) => getComputedStyle(e).opacity))) expect(o).toBe('1');
});

test('the dashboard pages carry no scroll effects', async ({ page }) => {
  for (const path of ['/inbox', '/search', '/eval']) {
    await page.goto(path);
    await expect(page.locator('main')).toBeVisible();
    await expect(page.locator(MARKED)).toHaveCount(0);
  }
});
