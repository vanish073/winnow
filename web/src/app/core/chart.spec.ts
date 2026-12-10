import { describe, expect, it } from 'vitest';
import { budgets, envelope, linear, nearest, pct, stepBand, stepPath, ticks } from './chart';

describe('chart scales', () => {
  it('maps a domain onto a range, inverted for y', () => {
    const sx = linear(0, 0.1, 40, 640);
    expect(sx(0)).toBe(40);
    expect(sx(0.05)).toBeCloseTo(340);
    expect(sx(0.1)).toBeCloseTo(640);
    const sy = linear(0, 1, 300, 20);
    expect(sy(0)).toBe(300);
    expect(sy(1)).toBe(20);
    expect(sy(0.5)).toBe(160);
    expect(linear(1, 1, 0, 10)(1)).toBe(0);
  });

  it('picks round ticks that cover the maximum', () => {
    expect(ticks(1)).toEqual([0, 0.2, 0.4, 0.6, 0.8, 1]);
    expect(ticks(0.1)).toEqual([0, 0.02, 0.04, 0.06, 0.08, 0.1]);
    expect(ticks(0.25, 5)).toEqual([0, 0.05, 0.1, 0.15, 0.2, 0.25]);
    expect(ticks(0.3, 4)).toEqual([0, 0.1, 0.2, 0.3]);
    expect(ticks(0)).toEqual([0]);
    for (const m of [0.07, 0.13, 0.42, 0.9, 1]) {
      const t = ticks(m);
      expect(t[0]).toBe(0);
      expect(t[t.length - 1]).toBeGreaterThanOrEqual(m - 1e-12);
      expect(t.length).toBeLessThanOrEqual(9);
    }
  });

  it('draws the step-wise upper envelope, never interpolating (eval/SPEC.md Recall@B)', () => {
    const id = (v: number) => v * 100;
    const pts = [
      { bytes_fraction: 0.05, recall: 0.2, recall_low: 0.15, recall_high: 0.25 },
      { bytes_fraction: 0.01, recall: 0.1, recall_low: 0.05, recall_high: 0.15 },
      { bytes_fraction: 0.03, recall: 0.08 }, // dominated: no corner
      { bytes_fraction: 0.5, recall: 0.7, recall_low: 0.6, recall_high: 0.8 },
    ];
    expect(envelope(pts, 0.1)).toEqual([
      [0.01, 0.1],
      [0.05, 0.1],
      [0.05, 0.2],
      [0.1, 0.2],
    ]);
    // The envelope at any budget B is the spec's Recall@B.
    const at = (b: number) => Math.max(...pts.filter((p) => p.bytes_fraction <= b).map((p) => p.recall));
    const env = envelope(pts, 1);
    for (const b of [0.01, 0.02, 0.049, 0.05, 0.3, 0.5, 1]) {
      const y = env.filter(([x]) => x <= b + 1e-12).at(-1)![1];
      expect(y).toBe(at(b));
    }
    expect(stepPath(pts, id, id, 0.1)).toBe('M1.00,10.00L5.00,10.00L5.00,20.00L10.00,20.00');
    expect(stepBand(pts, id, id, 0.1)).toBe('M1.00,15.00L5.00,15.00L5.00,25.00L10.00,25.00L10.00,15.00L5.00,15.00L5.00,5.00L1.00,5.00Z');
    expect(stepBand([pts[0]], id, id, 1)).toBe('');
    expect(stepBand([{ bytes_fraction: 0, recall: 0 }, { bytes_fraction: 1, recall: 1 }], id, id, 1)).toBe('');
  });

  it('reads the headline budgets from a summary', () => {
    expect(budgets({ 'recall@0.1': 1, 'auc@0.1': 2, 'recall@0.01': 3, 'recall@0.05': 4 })).toEqual([0.01, 0.05, 0.1]);
  });

  it('finds the nearest point within the radius', () => {
    const c = [
      { item: 'a', x: 0, y: 0 },
      { item: 'b', x: 10, y: 0 },
    ];
    expect(nearest(c, 6, 0, 12)?.item).toBe('b');
    expect(nearest(c, 4, 0, 12)?.item).toBe('a');
    expect(nearest(c, 40, 40, 12)).toBeNull();
  });

  it('formats percentages', () => {
    expect(pct(0.2057)).toBe('20.6%');
    expect(pct(0.05, 0)).toBe('5%');
  });
});
