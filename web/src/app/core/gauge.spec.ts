import { describe, expect, it } from 'vitest';
import { gauge } from './gauge';

describe('gauge', () => {
  it('places the score and the threshold on a 0-1 track', () => {
    expect(gauge(0.54, 0.39)).toEqual({ fill: 54, tick: 39, over: true });
    expect(gauge(0, 0.39)).toEqual({ fill: 0, tick: 39, over: false });
  });
  it('counts a score equal to the threshold as reaching it', () => {
    expect(gauge(0.39, 0.39)?.over).toBe(true);
  });
  it('clamps to the track', () => {
    expect(gauge(1.2, -0.1)).toEqual({ fill: 100, tick: 0, over: true });
  });
  it('draws no tick without a threshold, and nothing without a score', () => {
    expect(gauge(0.6, null)).toEqual({ fill: 60, tick: null, over: false });
    expect(gauge(null, 0.39)).toBeNull();
    expect(gauge(Number.NaN, 0.39)).toBeNull();
  });
});
