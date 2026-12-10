// Search (docs/SEARCH.md section 2), run in the browser over a snapshot's search index. It must give
// the API's answers: values of one facet are ORed, facets are ANDed, and each facet's counts are
// taken under every other filter but its own. The M5 gate checks this against the API's own results
// for a grid of queries (search-check.json).

import { ClipStatus } from './models';

export const FACETS = ['event', 'class', 'tod', 'status'] as const;
export type Facet = (typeof FACETS)[number];
export const TODS = ['night', 'morning', 'afternoon', 'evening'] as const;
export const STATUSES: readonly ClipStatus[] = ['confirmed', 'rejected', 'pending', 'failed'];

export interface SearchQuery {
  event: string[];
  class: string[];
  tod: string[];
  status: string[];
  vehicle: string;
  /** w, s, e, n: an inclusive latitude/longitude rectangle. */
  bbox: [number, number, number, number] | null;
}

/** One clip's search values, as `search.json` holds them. */
export interface SearchRow {
  id: string;
  created_at: string;
  vehicle: string;
  status: ClipStatus;
  events: string[];
  classes: string[];
  tod: string | null;
  lat: number | null;
  lon: number | null;
  illustrative: boolean;
}

export interface MapPoint {
  id: string;
  lat: number;
  lon: number;
  status: ClipStatus;
  illustrative: boolean;
}

export type FacetCounts = Record<Facet, Record<string, number>>;

export const MAX_POINTS = 2000;

export function emptyQuery(): SearchQuery {
  return { event: [], class: [], tod: [], status: [], vehicle: '', bbox: null };
}

const list = (v: string | null): string[] =>
  (v ?? '')
    .split(',')
    .map((s) => s.trim())
    .filter((s) => s !== '');

/** Reads a query from URL parameters; throws on values the API would refuse. */
export function parseQuery(p: URLSearchParams): SearchQuery {
  const q: SearchQuery = {
    event: list(p.get('event')),
    class: list(p.get('class')),
    tod: list(p.get('tod')),
    status: list(p.get('status')),
    vehicle: p.get('vehicle') ?? '',
    bbox: null,
  };
  for (const t of q.tod) if (!(TODS as readonly string[]).includes(t)) throw new Error(`unknown time of day ${t}`);
  for (const s of q.status) if (!(STATUSES as readonly string[]).includes(s)) throw new Error(`unknown status ${s}`);
  const b = p.get('bbox');
  if (b) {
    const v = b.split(',').map((x) => Number(x.trim()));
    if (v.length !== 4 || v.some((x) => !Number.isFinite(x))) throw new Error('bbox must be four numbers');
    const [w, s, e, n] = v;
    if (w < -180 || e > 180 || s < -90 || n > 90 || w > e || s > n) throw new Error('bbox must be w,s,e,n in degrees');
    q.bbox = [w, s, e, n];
  }
  return q;
}

/** The query as URL parameters (only the filters that are set). */
export function queryParams(q: SearchQuery): Record<string, string> {
  const out: Record<string, string> = {};
  if (q.event.length) out['event'] = q.event.join(',');
  if (q.class.length) out['class'] = q.class.join(',');
  if (q.tod.length) out['tod'] = q.tod.join(',');
  if (q.status.length) out['status'] = q.status.join(',');
  if (q.vehicle) out['vehicle'] = q.vehicle;
  if (q.bbox) out['bbox'] = q.bbox.join(',');
  return out;
}

function anyOf(have: readonly string[], want: readonly string[]): boolean {
  return want.length === 0 || want.some((w) => have.includes(w));
}

/** Whether a row passes every filter except `skip` ('bbox' leaves out the box). */
export function matches(r: SearchRow, q: SearchQuery, skip: Facet | 'bbox' | '' = ''): boolean {
  if (skip !== 'event' && !anyOf(r.events, q.event)) return false;
  if (skip !== 'class' && !anyOf(r.classes, q.class)) return false;
  if (skip !== 'tod' && q.tod.length && (r.tod === null || !q.tod.includes(r.tod))) return false;
  if (skip !== 'status' && q.status.length && !q.status.includes(r.status)) return false;
  if (q.vehicle && r.vehicle !== q.vehicle) return false;
  if (skip !== 'bbox' && q.bbox) {
    const [w, s, e, n] = q.bbox;
    if (r.lat === null || r.lon === null || r.lon < w || r.lon > e || r.lat < s || r.lat > n) return false;
  }
  return true;
}

export interface LocalResult {
  ids: string[];
  facets: FacetCounts;
  points: MapPoint[];
}

/** The search over rows already in the API's order (newest first). */
export function search(rows: readonly SearchRow[], q: SearchQuery): LocalResult {
  const ids = rows.filter((r) => matches(r, q)).map((r) => r.id);
  const facets = { event: {}, class: {}, tod: {}, status: {} } as FacetCounts;
  for (const f of FACETS) {
    const counts = facets[f];
    for (const r of rows) {
      if (!matches(r, q, f)) continue;
      const values = f === 'event' ? r.events : f === 'class' ? r.classes : f === 'tod' ? (r.tod ? [r.tod] : []) : [r.status];
      // A clip counts once per value, however many of its tracks or events share it.
      for (const v of new Set(values)) counts[v] = (counts[v] ?? 0) + 1;
    }
  }
  const points: MapPoint[] = [];
  for (const r of rows) {
    if (points.length >= MAX_POINTS) break;
    if (r.lat !== null && r.lon !== null && matches(r, q, 'bbox')) {
      points.push({ id: r.id, lat: r.lat, lon: r.lon, status: r.status, illustrative: r.illustrative });
    }
  }
  return { ids, facets, points };
}

/** Time-of-day buckets as the API defines them, by local hour. */
export function todOfHour(h: number): (typeof TODS)[number] {
  if (h >= 21 || h < 5) return 'night';
  if (h < 12) return 'morning';
  if (h < 17) return 'afternoon';
  return 'evening';
}
