// The eval page: the Nexar clips and the synthetic continuous drives (eval/SPEC.md section 11).
// Reads the committed results in public/eval-data, so it needs no API and runs in CI.
import { expect, test } from '@playwright/test';
import { readFileSync } from 'node:fs';

const run = (key: string) => JSON.parse(readFileSync(`public/eval-data/${key}.json`, 'utf8'));
const pct = (v: number) => `${(v * 100).toFixed(1)}%`;

test.beforeEach(async ({ page }) => {
  await page.route('**/healthz', (r) => r.fulfill({ json: { status: 'ok', version: 'test' } }));
  await page.route('**/v1/**', (r) => r.fulfill({ json: { clips: [], next: '' } }));
});

test('the Nexar clips are not called synthetic and have no false-alarm table', async ({ page }) => {
  await page.goto('/eval');
  await expect(page.getByTestId('eval-label')).toContainText('Nexar collision prediction');
  await expect(page.getByTestId('eval-synthetic')).toHaveCount(0);
  await expect(page.getByTestId('eval-synthetic-note')).toHaveCount(0);
  await expect(page.getByTestId('eval-fa-table')).toHaveCount(0);
});

for (const [label, dataset] of [
  ['Synthetic drives, 1 event/h', 'nexar-cont1'],
  ['Synthetic drives, 4 events/h', 'nexar-cont4'],
] as const) {
  for (const split of ['test', 'tune'] as const) {
    test(`${dataset} ${split}: labelled synthetic, with the false-alarm table from its results`, async ({ page }) => {
      const d = run(`${dataset}-${split}`);
      await page.goto('/eval');
      await page.getByRole('radio', { name: label }).click();
      if (split === 'tune') await page.getByRole('radio', { name: 'Tune split' }).click();

      await expect(page.getByTestId('eval-synthetic')).toHaveText(/synthetic/i);
      await expect(page.getByTestId('eval-label')).toContainText(`${split} split`);
      await expect(page.getByTestId('eval-label')).toContainText(`${d.meta.videos} drives`);
      const note = page.getByTestId('eval-synthetic-note');
      await expect(note).toContainText('Not real drives');
      await expect(note).toContainText(`${d.meta.drives.count} drives`);
      await expect(note).toContainText(`${d.meta.drives.positives_left_out} event clips left out`);

      const rows = page.getByTestId('eval-fa-table').locator('tbody tr');
      await expect(rows).toHaveCount(3);
      const names = { winnow: 'Winnow (on the vehicle)', frame_diff: 'Frame difference', random: 'Random' };
      for (const [i, key] of (['winnow', 'frame_diff', 'random'] as const).entries()) {
        const s = d.methods[key].summary;
        await expect(rows.nth(i).locator('th')).toHaveText(names[key]);
        await expect(rows.nth(i).locator('td')).toHaveText([pct(s['recall@fa1']), pct(s['recall@fa3']), pct(s['recall@fa5'])]);
      }
    });
  }
}

// docs/BUGS.md #92: the chart is drawn in CSS pixels, so its text stays at the type scale at any width.
for (const width of [1920, 1100]) {
  test(`the chart's text renders at its set size at ${width} px wide`, async ({ page }) => {
    await page.setViewportSize({ width, height: 1200 });
    await page.goto('/eval');
    const svg = page.getByTestId('eval-chart').locator('svg[role="img"]');
    await expect(svg).toBeVisible();
    // One viewBox unit per CSS pixel, once the plot has been measured.
    await expect
      .poll(() => svg.evaluate((el: SVGSVGElement) => el.getBoundingClientRect().width / el.viewBox.baseVal.width))
      .toBeCloseTo(1, 2);
    const tick = svg.locator('text.tabular').first();
    const sizes = await tick.evaluate((el: SVGTextElement) => ({
      css: getComputedStyle(el).fontSize,
      rendered: el.getBoundingClientRect().height,
      local: el.getBBox().height,
    }));
    expect(sizes.css).toBe('12px');
    expect(sizes.rendered / sizes.local).toBeCloseTo(1, 2);
  });
}

// docs/BUGS.md #93: one current page in the navigation.
test('the navigation marks only the evaluation page as current', async ({ page }) => {
  await page.goto('/eval');
  const current = page.getByRole('navigation', { name: 'Main' }).locator('[aria-current="page"]');
  await expect(current).toHaveCount(1);
  await expect(current).toHaveText('Evaluation');
});
