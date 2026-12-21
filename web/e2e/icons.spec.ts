// The tab icon (docs/DASHBOARD.md section 7.5): the page links the SVG, ICO and home-screen icons,
// each is served, the ICO holds 16, 32 and 48 px images and is not Angular's stock file, and the
// SVG is flat (no gradient or filter).
import { expect, test } from '@playwright/test';
import { createHash } from 'node:crypto';

const ANGULAR_STOCK_ICO_MD5 = '05bcfe9a02b93e1c5a5da14bfda8c41f';

test('the page links the Winnow tab icons, and each is served', async ({ page, request }) => {
  await page.goto('/');
  await expect(page.locator('link[rel="icon"][type="image/svg+xml"]')).toHaveAttribute('href', 'icon.svg');
  await expect(page.locator('link[rel="icon"][href="favicon.ico"]')).toHaveCount(1);
  await expect(page.locator('link[rel="apple-touch-icon"]')).toHaveAttribute('href', 'apple-touch-icon.png');

  const svg = await request.get('/icon.svg');
  expect(svg.status()).toBe(200);
  expect(svg.headers()['content-type']).toContain('image/svg+xml');
  const text = await svg.text();
  expect(text).toContain('<svg');
  expect(text).not.toMatch(/gradient|filter|feGaussian|opacity/i);

  const ico = await request.get('/favicon.ico');
  expect(ico.status()).toBe(200);
  const b = await ico.body();
  expect(createHash('md5').update(b).digest('hex')).not.toBe(ANGULAR_STOCK_ICO_MD5);
  expect(b.readUInt16LE(0)).toBe(0);
  expect(b.readUInt16LE(2)).toBe(1);
  const n = b.readUInt16LE(4);
  const sizes = Array.from({ length: n }, (_, i) => b[6 + 16 * i]);
  expect(sizes).toEqual([16, 32, 48]);

  const png = await request.get('/apple-touch-icon.png');
  expect(png.status()).toBe(200);
  const p = await png.body();
  expect(p.subarray(1, 4).toString('latin1')).toBe('PNG');
  expect([p.readUInt32BE(16), p.readUInt32BE(20)]).toEqual([180, 180]);
});
