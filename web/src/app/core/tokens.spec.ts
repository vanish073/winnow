// WCAG AA for every text/background pair of the tokens, in both themes (docs/DASHBOARD.md section 1).
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { oklchContrast } from './color';

const css = readFileSync(resolve(process.cwd(), 'src/styles/tokens.css'), 'utf8');

function block(selector: string): Record<string, string> {
  const start = css.indexOf(selector + ' {');
  if (start < 0) throw new Error(`no block ${selector}`);
  const body = css.slice(start + selector.length + 2, css.indexOf('}', start));
  const out: Record<string, string> = {};
  for (const m of body.matchAll(/(--[\w-]+):\s*([^;]+);/g)) out[m[1]] = m[2].trim();
  return out;
}

const light = block(':root');
const dark = { ...light, ...block(":root[data-theme='dark']") };
const systemDark = block(":root:not([data-theme='light'])");

// [foreground, background, minimum ratio]
const pairs: [string, string, number][] = [
  ['--text', '--bg', 4.5],
  ['--text', '--surface', 4.5],
  ['--text', '--surface-raised', 4.5],
  ['--text-muted', '--bg', 4.5],
  ['--text-muted', '--surface', 4.5],
  ['--text-muted', '--surface-raised', 4.5],
  ['--accent', '--surface', 4.5],
  ['--accent', '--bg', 4.5],
  ['--accent', '--accent-subtle', 4.5],
  ['--on-accent', '--accent', 4.5],
  ['--danger', '--surface', 4.5],
  ['--danger', '--danger-subtle', 4.5],
  ['--warn', '--surface', 4.5],
  ['--warn', '--warn-subtle', 4.5],
  ['--warn', '--surface-raised', 4.5], // the demo notice's lead (docs/DASHBOARD.md section 7)
  ['--ok', '--surface', 4.5],
  ['--ok', '--ok-subtle', 4.5],
  ['--info', '--surface', 4.5],
  ['--info', '--info-subtle', 4.5],
  ['--neutral', '--surface', 4.5],
  ['--neutral', '--neutral-subtle', 4.5],
  ['--on-stage', '--stage', 4.5],
  ['--focus', '--bg', 3],
  ['--focus', '--surface', 3],
  ['--border-strong', '--surface', 3],
  // S18 (docs/DASHBOARD.md section 7.1): the sidebar's sunken surface, the accent on the raised
  // surface (the current page), and the Winnow line on the chart's surface.
  ['--text', '--surface-sunken', 4.5],
  ['--text-muted', '--surface-sunken', 4.5],
  ['--accent', '--surface-sunken', 4.5],
  ['--accent', '--surface-raised', 4.5],
  ['--series-1', '--surface', 3],
];

describe('tokens', () => {
  for (const [name, t] of [
    ['light', light],
    ['dark', dark],
  ] as const) {
    for (const [fg, bg, min] of pairs) {
      it(`${name}: ${fg} on ${bg} >= ${min}:1`, () => {
        expect(oklchContrast(t[fg], t[bg])).toBeGreaterThanOrEqual(min);
      });
    }
  }

  it('the system dark theme and the chosen dark theme are the same', () => {
    expect(systemDark).toEqual(block(":root[data-theme='dark']"));
  });

  it('every class colour stands out from its halo (3:1)', () => {
    const halo = light['--cls-halo'].replace(/\s*\/\s*[\d.]+\s*\)/, ')');
    const classes = Object.keys(light).filter((k) => k.startsWith('--cls-') && k !== '--cls-halo');
    expect(classes.length).toBe(9);
    for (const k of classes) expect(oklchContrast(light[k], halo), k).toBeGreaterThanOrEqual(3);
  });
});
