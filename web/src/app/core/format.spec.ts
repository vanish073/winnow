import { describe, expect, it } from 'vitest';
import { eventLabel, fmtBytes, fmtClock, fmtScore, fmtWhen } from './format';
import { matchesFilter, ClipSummary } from './models';

describe('format', () => {
  it('formats clock times, sizes and scores', () => {
    expect(fmtClock(0)).toBe('0:00.0');
    expect(fmtClock(75.25)).toBe('1:15.3');
    expect(fmtClock(null)).toBe('–');
    expect(fmtBytes(10_500_000)).toBe('10.0 MiB');
    expect(fmtBytes(512)).toBe('512 B');
    expect(fmtScore(0.8197)).toBe('0.82');
    expect(fmtScore(null)).toBe('–');
    expect(eventLabel('cut_in')).toBe('Cut-in');
    expect(eventLabel('new_thing')).toBe('new thing');
    expect(fmtWhen('nope')).toBe('–');
  });
});

describe('matchesFilter', () => {
  const c = (status: ClipSummary['status'], button = false) => ({ status, button }) as ClipSummary;
  it('maps filters to rows like the API', () => {
    expect(matchesFilter(c('confirmed'), 'confirmed')).toBe(true);
    expect(matchesFilter(c('rejected', true), 'driver')).toBe(true);
    expect(matchesFilter(c('rejected'), 'driver')).toBe(false);
    expect(matchesFilter(c('pending'), 'pending')).toBe(true);
    expect(matchesFilter(c('failed'), 'pending')).toBe(false);
    expect(matchesFilter(c('failed'), 'all')).toBe(true);
  });
});
