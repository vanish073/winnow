import { describe, expect, it } from 'vitest';
import { emptyQuery, parseQuery, queryParams, search, SearchQuery, SearchRow, todOfHour } from './search';

const row = (id: string, over: Partial<SearchRow>): SearchRow => ({
  id,
  created_at: '2026-12-09T00:00:00Z',
  vehicle: 'v1',
  status: 'pending',
  events: [],
  classes: [],
  tod: null,
  lat: null,
  lon: null,
  illustrative: false,
  ...over,
});

// Newest first, as the API orders them.
const rows: SearchRow[] = [
  row('a', { events: ['cut_in'], classes: ['car', 'bus'], tod: 'night', status: 'confirmed', lat: 12.9, lon: 77.6 }),
  row('b', { events: ['closing_fast', 'cut_in'], classes: ['car'], tod: 'morning', status: 'rejected', lat: 13.0, lon: 77.7, illustrative: true }),
  row('c', { events: [], classes: ['two_wheeler'], tod: null, status: 'pending', vehicle: 'v2' }),
  row('d', { events: ['pedestrian_in_path'], classes: ['pedestrian', 'car'], tod: 'night', status: 'failed', lat: 12.95, lon: 77.65 }),
];

const q = (over: Partial<SearchQuery>): SearchQuery => ({ ...emptyQuery(), ...over });

describe('search', () => {
  it('ORs values of one facet and ANDs facets', () => {
    expect(search(rows, q({ event: ['cut_in', 'pedestrian_in_path'] })).ids).toEqual(['a', 'b', 'd']);
    expect(search(rows, q({ event: ['cut_in'], class: ['bus'] })).ids).toEqual(['a']);
    expect(search(rows, q({ class: ['car'], tod: ['night'] })).ids).toEqual(['a', 'd']);
    expect(search(rows, q({ vehicle: 'v2' })).ids).toEqual(['c']);
    expect(search(rows, q({ event: ['no_such'] })).ids).toEqual([]);
  });

  it("counts each facet under every other filter but its own", () => {
    const r = search(rows, q({ event: ['cut_in'], tod: ['night'] }));
    expect(r.ids).toEqual(['a']);
    // Event counts ignore the event filter but keep tod = night: clips a and d.
    expect(r.facets.event).toEqual({ cut_in: 1, pedestrian_in_path: 1 });
    // Tod counts ignore tod but keep event = cut_in: clips a and b.
    expect(r.facets.tod).toEqual({ night: 1, morning: 1 });
    expect(r.facets.class).toEqual({ car: 1, bus: 1 });
    expect(r.facets.status).toEqual({ confirmed: 1 });
  });

  it('leaves clips with no recorded time out of every time-of-day value', () => {
    expect(search(rows, q({ tod: ['night', 'morning', 'afternoon', 'evening'] })).ids).toEqual(['a', 'b', 'd']);
    expect(search(rows, q({})).facets.tod).toEqual({ night: 2, morning: 1 });
  });

  it('treats the box as inclusive and keeps it out of the points', () => {
    const r = search(rows, q({ bbox: [77.6, 12.9, 77.65, 12.95] }));
    expect(r.ids).toEqual(['a', 'd']); // both on the edges
    expect(r.points.map((p) => p.id)).toEqual(['a', 'b', 'd']);
    expect(r.points[1]).toEqual({ id: 'b', lat: 13.0, lon: 77.7, status: 'rejected', illustrative: true });
    expect(search(rows, q({ bbox: [77.61, 12.9, 77.64, 12.94] })).ids).toEqual([]);
  });

  it('parses and writes the URL form, and refuses what the API refuses', () => {
    const p = new URLSearchParams('event=cut_in,closing_fast&tod=night&bbox=77.5,12.8,77.7,13.1&vehicle=v1');
    const parsed = parseQuery(p);
    expect(parsed).toEqual(q({ event: ['cut_in', 'closing_fast'], tod: ['night'], bbox: [77.5, 12.8, 77.7, 13.1], vehicle: 'v1' }));
    expect(queryParams(parsed)).toEqual({ event: 'cut_in,closing_fast', tod: 'night', bbox: '77.5,12.8,77.7,13.1', vehicle: 'v1' });
    for (const bad of ['tod=noon', 'status=done', 'bbox=1,2,3', 'bbox=10,0,5,1', 'bbox=0,0,1,91']) {
      expect(() => parseQuery(new URLSearchParams(bad)), bad).toThrow();
    }
  });

  it('buckets hours as the API does', () => {
    const want = ['night', 'night', 'night', 'night', 'night', 'morning', 'morning', 'morning', 'morning', 'morning', 'morning', 'morning',
      'afternoon', 'afternoon', 'afternoon', 'afternoon', 'afternoon', 'evening', 'evening', 'evening', 'evening', 'night', 'night', 'night'];
    expect(Array.from({ length: 24 }, (_, h) => todOfHour(h))).toEqual(want);
  });
});
