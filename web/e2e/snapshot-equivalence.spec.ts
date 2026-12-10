// M5: the demo snapshot's in-browser search gives the API's answers (docs/SEARCH.md section 6).
// For every query in search-check.json (the API's results, written by `winnowctl export-snapshot`),
// core/search.ts over search.json must return the same ids in the same order, the same facet counts
// and the same map points.
//
//   npx playwright test snapshot-equivalence.spec.ts          (web/public/demo)
//   WINNOW_SNAPSHOT=<dir> npx playwright test snapshot-equivalence.spec.ts

import { existsSync, readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { expect, test } from '@playwright/test';
import { parseQuery, search, SearchRow } from '../src/app/core/search';

const dir = process.env['WINNOW_SNAPSHOT'] ?? resolve('public/demo') /* Playwright runs from web/ */;
const PAGE = 200; // the export's check queries ask the API for 200 clips

function nonZero(f: Record<string, Record<string, number>>): Record<string, Record<string, number>> {
  const out: Record<string, Record<string, number>> = {};
  for (const [k, m] of Object.entries(f ?? {})) out[k] = Object.fromEntries(Object.entries(m ?? {}).filter(([, n]) => n > 0));
  return out;
}

test('snapshot search equals the API on the check grid', () => {
  test.skip(!existsSync(join(dir, 'search-check.json')), `no snapshot at ${dir}`);
  const rows = (JSON.parse(readFileSync(join(dir, 'search.json'), 'utf8')) as { rows: SearchRow[] }).rows;
  expect(Array.isArray(rows), 'search.json holds {rows: [...]}').toBe(true);
  const check = JSON.parse(readFileSync(join(dir, 'search-check.json'), 'utf8')) as {
    skipped?: string;
    checks: { query: string; ids: string[]; facets: Record<string, Record<string, number>>; points: string[] }[];
  };
  expect(check.skipped, 'the export was not limited').toBeUndefined();
  expect(check.checks.length).toBeGreaterThan(10);
  for (const c of check.checks) {
    const got = search(rows, parseQuery(new URLSearchParams(c.query)));
    expect(got.ids.slice(0, PAGE), `ids for "${c.query}"`).toEqual(c.ids);
    expect(nonZero(got.facets), `facets for "${c.query}"`).toEqual(nonZero(c.facets));
    expect(got.points.map((p) => p.id), `points for "${c.query}"`).toEqual(c.points);
  }
  console.log(`${check.checks.length} queries over ${rows.length} clips: identical`);
});
