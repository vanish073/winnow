// Small helpers for the eval page's SVG chart (docs/SEARCH.md section 4). No chart library.

export interface EvalPoint {
  bytes_fraction: number;
  recall: number;
  recall_low?: number;
  recall_high?: number;
  /** False alarms per 8 h vehicle-day: synthetic continuous drives only (eval/SPEC.md section 11). */
  fa_per_vehicle_day?: number;
}

export interface Interval {
  value: number;
  low: number;
  high: number;
}

export interface EvalMethod {
  points: EvalPoint[];
  summary: Record<string, number>;
  summary_ci?: Record<string, Interval>;
  seeds?: number;
}

export interface EvalRun {
  meta: {
    dataset: string;
    split: string;
    spec_version?: string;
    commit: string;
    date: string;
    videos?: number;
    events?: number;
    partial?: boolean;
    /** Clips laid end to end into drives (eval/SPEC.md section 11): never a real drive. */
    synthetic?: boolean;
    drives?: {
      rate_per_hour: number;
      positives_per_drive: number;
      count: number;
      drive_hours_total: number;
      achieved_events_per_hour: number;
      positives_left_out: number;
    };
  };
  methods: Record<string, EvalMethod>;
}

/** A linear map from [d0, d1] to [r0, r1]. */
export function linear(d0: number, d1: number, r0: number, r1: number): (v: number) => number {
  const k = d1 === d0 ? 0 : (r1 - r0) / (d1 - d0);
  return (v) => r0 + (v - d0) * k;
}

/** Round ticks from 0 to at least max: steps of 1, 2 or 5 times a power of ten, about `count` of them. */
export function ticks(max: number, count = 5): number[] {
  if (!(max > 0)) return [0];
  const raw = max / count;
  const p = 10 ** Math.floor(Math.log10(raw));
  const step = [1, 2, 5, 10].map((m) => m * p).find((s) => s >= raw * 0.999) ?? 10 * p;
  const n = Math.ceil(max / step - 1e-9);
  // Integer multiples, rounded to the step's decimals, so 0.30000000000000004 never shows.
  const dec = Math.max(0, -Math.floor(Math.log10(step)));
  return Array.from({ length: n + 1 }, (_, i) => Number((i * step).toFixed(dec)));
}

/**
 * The step-wise upper envelope of a curve on [0, xMax] (eval/SPEC.md: Recall@B is the best recall
 * among operating points with bytes <= B, no interpolation): [x, y] corners, starting at the first
 * point, rising only at points, held flat to xMax. `value` picks the recall to use.
 */
export function envelope(points: EvalPoint[], xMax: number, value: (p: EvalPoint) => number | undefined = (p) => p.recall): [number, number][] {
  const pts = points
    .filter((p) => p.bytes_fraction <= xMax + 1e-12 && value(p) != null)
    .sort((a, b) => a.bytes_fraction - b.bytes_fraction);
  const out: [number, number][] = [];
  let best = -Infinity;
  for (const p of pts) {
    const v = value(p)!;
    if (v <= best) continue;
    if (out.length) out.push([p.bytes_fraction, best]); // flat to here, then up
    out.push([p.bytes_fraction, v]);
    best = v;
  }
  if (out.length && out[out.length - 1][0] < xMax) out.push([xMax, best]);
  return out;
}

function pathOf(c: [number, number][], sx: (v: number) => number, sy: (v: number) => number, first = 'M'): string {
  return c.map(([x, y], i) => `${i ? 'L' : first}${sx(x).toFixed(2)},${sy(y).toFixed(2)}`).join('');
}

/** The envelope as an SVG path. */
export function stepPath(points: EvalPoint[], sx: (v: number) => number, sy: (v: number) => number, xMax: number): string {
  return pathOf(envelope(points, xMax), sx, sy);
}

/** A closed band between the envelopes of recall_low and recall_high, for points that have both. */
export function stepBand(points: EvalPoint[], sx: (v: number) => number, sy: (v: number) => number, xMax: number): string {
  const both = points.filter((p) => p.recall_low != null && p.recall_high != null);
  if (both.length < 2) return '';
  const top = envelope(both, xMax, (p) => p.recall_high);
  const bottom = envelope(both, xMax, (p) => p.recall_low).reverse();
  return pathOf(top, sx, sy) + pathOf(bottom, sx, sy, 'L') + 'Z';
}

/** The headline budgets in a summary ("recall@0.05" -> 0.05), ascending. */
export function budgets(summary: Record<string, number>): number[] {
  return Object.keys(summary)
    .filter((k) => k.startsWith('recall@'))
    .map((k) => Number(k.slice('recall@'.length)))
    .filter((b) => Number.isFinite(b))
    .sort((a, b) => a - b);
}

export interface Located<T> {
  item: T;
  x: number;
  y: number;
}

/** The candidate closest to (px, py) in screen space, if within `radius` pixels. */
export function nearest<T>(cands: Located<T>[], px: number, py: number, radius: number): Located<T> | null {
  let best: Located<T> | null = null;
  let bd = radius * radius;
  for (const c of cands) {
    const d = (c.x - px) ** 2 + (c.y - py) ** 2;
    if (d <= bd) {
      bd = d;
      best = c;
    }
  }
  return best;
}

export function pct(v: number, digits = 1): string {
  return `${(v * 100).toFixed(digits)}%`;
}
