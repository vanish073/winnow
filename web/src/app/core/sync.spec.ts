import { describe, expect, it } from 'vitest';
import { Sample } from './dets';
import { frameAt, frameSeekTime, pickSample, stepSeekTime } from './sync';

const at5fps = (n: number): Sample[] =>
  Array.from({ length: n }, (_, i) => ({ index: i, t: i * 0.2, risk: 0, boxes: [], tracks: [] }));

describe('pickSample', () => {
  const s = at5fps(10); // 0, 0.2, ..., 1.8
  const fps = 30;

  it('picks the sample of the frame itself', () => {
    expect(pickSample(s, 0.4, fps, 0.2)).toBe(2);
  });

  it('holds a sample until the next one', () => {
    expect(pickSample(s, 0.4 + 5 / 30, fps, 0.2)).toBe(2); // five frames later, before 0.6
    expect(pickSample(s, 0.6 - 1 / 30, fps, 0.2)).toBe(2);
  });

  it('takes a sample that is under half a frame ahead (float noise)', () => {
    expect(pickSample(s, 0.6 - 0.4 / 30, fps, 0.2)).toBe(3);
    expect(pickSample(s, 0.6 - 0.6 / 30, fps, 0.2)).toBe(2);
  });

  it('draws nothing before the first sample', () => {
    const late = s.map((x) => ({ ...x, t: x.t + 1 }));
    expect(pickSample(late, 0.5, fps, 0.2)).toBe(-1);
  });

  it('draws nothing when the latest sample is stale', () => {
    expect(pickSample(s, 1.8 + 0.2 + 0.4 / 30, fps, 0.2)).toBe(9); // within interval + half a frame
    expect(pickSample(s, 1.8 + 0.2 + 0.6 / 30, fps, 0.2)).toBe(-1);
    expect(pickSample([], 0, fps, 0.2)).toBe(-1);
  });

  it('matches every frame exactly when every frame is a sample', () => {
    const all: Sample[] = Array.from({ length: 600 }, (_, i) => ({ index: i, t: i / 30, risk: 0, boxes: [], tracks: [] }));
    for (let n = 0; n < 600; n++) expect(pickSample(all, n / 30, 30, 1 / 30)).toBe(n);
  });
});

describe('frames', () => {
  it('seeks to the middle of a frame and reads it back', () => {
    for (const n of [0, 1, 29, 30, 599]) {
      expect(frameAt(Math.floor(frameSeekTime(n, 30) * 30) / 30, 30)).toBe(n);
      expect(frameSeekTime(n, 30)).toBeCloseTo((n + 0.5) / 30, 12);
    }
    expect(frameAt(-0.01, 30)).toBe(0);
    expect(frameSeekTime(-3, 30)).toBeCloseTo(0.5 / 30, 12);
  });

  describe('stepSeekTime', () => {
    // 600 frames at 30 fps; the edge's clips end their duration at the last frame's start (bug 65).
    for (const duration of [599 / 30, 600 / 30]) {
      it(`reaches the last frame and stops there (duration ${duration.toFixed(4)})`, () => {
        let mt = 0;
        for (let n = 1; n <= 605; n++) {
          const t = stepSeekTime(mt, 1, 30, duration);
          expect(t).toBeLessThanOrEqual(duration);
          // The frame a seek to t shows: the last one whose start is at or before t, at most 599.
          mt = Math.min(599, Math.floor(t * 30 + 1e-6)) / 30;
          expect(frameAt(mt, 30)).toBe(Math.min(n, 599));
        }
        for (let n = 598; n >= 0; n--) {
          mt = Math.floor(stepSeekTime(mt, -1, 30, duration) * 30 + 1e-6) / 30;
          expect(frameAt(mt, 30)).toBe(n);
        }
        expect(stepSeekTime(0, -1, 30, duration)).toBeCloseTo(0.5 / 30, 12);
      });
    }
  });
});
