// A tab opened before a deploy (docs/DASHBOARD.md section 7.6, bug 103). The app is loaded, then the
// next page's code file answers as it would after a deploy removed it: 404 (the site from 7.6 on) or
// index.html as text/html (the site before). Following a link must still open that page, by a full
// page load, and only once.
import { expect, test } from '@playwright/test';

for (const gone of ['404', 'index.html'] as const) {
  test(`a page whose code is gone (${gone}) opens by a full page load`, async ({ page }) => {
    await page.goto('/');
    await expect(page.getByRole('heading', { level: 1 })).toBeVisible();
    await page.evaluate(() => ((window as unknown as { wnMarker: number }).wnMarker = 1));

    let failed = '';
    await page.route(/\.js(\?|$)/, async (route) => {
      if (failed) return route.continue();
      failed = route.request().url();
      if (gone === '404') return route.fulfill({ status: 404, body: 'Not found' });
      return route.fulfill({ status: 200, contentType: 'text/html; charset=utf-8', body: '<!doctype html><html></html>' });
    });

    await page.getByRole('navigation', { name: 'Main' }).getByRole('link', { name: 'Evaluation' }).click();
    await expect(page).toHaveURL(/\/eval$/);
    await expect(page.getByRole('radio', { name: 'Tune split' })).toBeVisible({ timeout: 15_000 });
    expect(failed, 'a code file was made to fail').toMatch(/\.js/);
    // A full load replaced the window: the marker set before the click is gone.
    expect(await page.evaluate(() => (window as unknown as { wnMarker?: number }).wnMarker)).toBeUndefined();
    const stored = JSON.parse((await page.evaluate(() => sessionStorage.getItem('wn-reload'))) ?? '{}');
    expect(stored.url).toBe('/eval');
  });
}
