// The verdict gauge's geometry (docs/DASHBOARD.md section 7.1): a score and its threshold on a 0-1 track.

export interface Gauge {
  /** Width of the score bar, percent of the track. */
  fill: number;
  /** Position of the threshold tick, percent of the track, or null when there is no threshold. */
  tick: number | null;
  /** The score reached the threshold (the verifier confirms at or above it). */
  over: boolean;
}

const pct = (v: number) => Math.round(Math.min(1, Math.max(0, v)) * 1000) / 10;

/** Null when there is no score to draw. */
export function gauge(score: number | null | undefined, threshold: number | null | undefined): Gauge | null {
  if (score == null || !Number.isFinite(score)) return null;
  const t = threshold != null && Number.isFinite(threshold) ? threshold : null;
  return { fill: pct(score), tick: t == null ? null : pct(t), over: t != null && score >= t };
}
