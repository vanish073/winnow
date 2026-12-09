// Overlay sync (docs/DASHBOARD.md section 4): which sample to draw for the frame on screen.

import { Sample } from './dets';

/**
 * Index of the sample to draw for the frame presented at `mediaTime`, or -1 for none.
 *
 * The sample is the latest one at or before the frame (within half a frame, so float noise in
 * presentation times cannot pick the previous sample), held until the next one; a sample more than
 * one detection interval (plus half a frame) old is not drawn.
 */
export function pickSample(samples: readonly Sample[], mediaTime: number, fps: number, interval: number): number {
  const h = 0.5 / fps;
  let lo = 0;
  let hi = samples.length - 1;
  let found = -1;
  while (lo <= hi) {
    const mid = (lo + hi) >> 1;
    if (samples[mid].t <= mediaTime + h) {
      found = mid;
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  if (found < 0) return -1;
  return mediaTime - samples[found].t > interval + h ? -1 : found;
}

/** The frame index presented at `mediaTime`. */
export function frameAt(mediaTime: number, fps: number): number {
  return Math.max(0, Math.round(mediaTime * fps));
}

/**
 * Where to seek to step `d` frames from the frame presented at `mediaTime`.
 *
 * A file's duration may end at the start of its last frame (the edge's clips do) or at its end, so
 * the last frame is not known from it: the target is clamped so the seek never passes the duration,
 * and a seek to the duration shows the last frame either way.
 */
export function stepSeekTime(mediaTime: number, d: number, fps: number, duration: number): number {
  const last = Math.floor(duration * fps + 1e-6);
  const n = Math.min(last, Math.max(0, frameAt(mediaTime, fps) + d));
  return Math.min(frameSeekTime(n, fps), duration);
}

/** Where to seek to show frame `n`: its middle, so rounding cannot land on a neighbour. */
export function frameSeekTime(n: number, fps: number): number {
  return (Math.max(0, n) + 0.5) / fps;
}
