import { EvalRun } from './chart';

/** The figures the home page shows, read from the committed test-split result (docs/DASHBOARD.md 7.3). */
export interface HomeFigures {
  videos: number;
  events: number;
  at5: { winnow: number; frameDiff: number; random: number };
  at10: { winnow: number; frameDiff: number; random: number };
}

export function homeFigures(run: EvalRun): HomeFigures | null {
  const s = (k: string, b: string) => run.methods[k]?.summary?.[`recall@${b}`];
  const row = (b: string) => ({ winnow: s('winnow', b), frameDiff: s('frame_diff', b), random: s('random', b) });
  const at5 = row('0.05');
  const at10 = row('0.1');
  const ok = (r: Record<string, number | undefined>) => Object.values(r).every((v) => typeof v === 'number');
  if (!ok(at5) || !ok(at10) || !run.meta.videos || !run.meta.events) return null;
  return { videos: run.meta.videos, events: run.meta.events, at5: at5 as HomeFigures['at5'], at10: at10 as HomeFigures['at10'] };
}
