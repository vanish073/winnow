import { describe, expect, it } from 'vitest';
import { eventLabel, fmtBytes, fmtClock, fmtRecorded, fmtScore, fmtWhen } from './format';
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

  it('gives received times in 24-hour form, with the date when not today (docs/DASHBOARD.md section 7)', () => {
    // Built in the local zone, so the test holds in any time zone.
    const now = new Date(2026, 11, 17, 23, 30, 0);
    expect(fmtWhen(new Date(2026, 11, 17, 21, 0, 55).toISOString(), now)).toBe('21:00:55');
    expect(fmtWhen(new Date(2026, 11, 17, 9, 3, 7).toISOString(), now)).toBe('09:03:07');
    expect(fmtWhen(new Date(2026, 11, 16, 21, 0, 55).toISOString(), now)).toBe('16 Dec 2026, 21:00:55');
    expect(fmtWhen(new Date(2025, 0, 2, 0, 0, 0).toISOString(), now)).toBe('2 Jan 2025, 00:00:00');
  });

  it('keeps recorded times in their own offset', () => {
    expect(fmtRecorded('2026-11-20T09:03:33+05:30')).toBe('20 Nov 2026, 09:03 (UTC+05:30)');
    expect(fmtRecorded('2026-11-20T03:33:00Z')).toBe('20 Nov 2026, 03:33 (UTC)');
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
