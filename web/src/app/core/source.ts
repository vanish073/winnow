// Where the dashboard reads clips from: the ingest API, or a static snapshot with the same shapes
// (the S12 gate's fixture, S13's demo mode). docs/DASHBOARD.md sections 3 and 5.

import { InjectionToken } from '@angular/core';
import { Alert, ClipDetail, ClipPage, ClipSummary, InboxFilter, matchesFilter, Report } from './models';
import { Dets, parseDets } from './dets';
import { FacetCounts, MapPoint, queryParams, search, SearchQuery, SearchRow } from './search';

export interface SearchResult {
  clips: ClipSummary[];
  next: string;
  facets: FacetCounts;
  points: MapPoint[];
}

export interface ClipSource {
  readonly kind: 'api' | 'snapshot';
  readonly label: string;
  /** A bundled demo snapshot, shown because the API could not be reached (or ?demo=1). */
  readonly demo: boolean;
  search(q: SearchQuery, before?: string): Promise<SearchResult>;
  report(id: string): Promise<Report>;
  list(filter: InboxFilter, before?: string): Promise<ClipPage>;
  get(id: string): Promise<ClipDetail>;
  videoUrl(id: string): string;
  /** The verifier's detections, or null when the clip has none. */
  dets(id: string): Promise<Dets | null>;
  /** Live alerts; returns a function that stops listening. Snapshots have none. */
  watchAlerts(onAlert: (a: Alert) => void, onState: (live: boolean) => void): () => void;
}

export const CLIP_SOURCE = new InjectionToken<ClipSource>('ClipSource');

export class NotFoundError extends Error {}

async function getJson<T>(url: string): Promise<T> {
  const r = await fetch(url, { headers: { Accept: 'application/json' } });
  if (r.status === 404) throw new NotFoundError(url);
  if (!r.ok) throw new Error(`${url}: HTTP ${r.status}`);
  return (await r.json()) as T;
}

export class ApiSource implements ClipSource {
  readonly kind = 'api' as const;
  readonly demo = false;
  readonly label: string;

  constructor(private readonly base: string) {
    this.label = base || 'this server';
  }

  list(filter: InboxFilter, before?: string): Promise<ClipPage> {
    const q = new URLSearchParams({ filter, limit: '50' });
    if (before) q.set('before', before);
    return getJson(`${this.base}/v1/clips?${q}`);
  }

  get(id: string): Promise<ClipDetail> {
    return getJson(`${this.base}/v1/clips/${encodeURIComponent(id)}`);
  }

  search(q: SearchQuery, before?: string): Promise<SearchResult> {
    const p = new URLSearchParams({ ...queryParams(q), limit: '50' });
    if (before) p.set('before', before);
    return getJson(`${this.base}/v1/search?${p}`);
  }

  report(id: string): Promise<Report> {
    return getJson(`${this.base}/v1/clips/${encodeURIComponent(id)}/report`);
  }

  videoUrl(id: string): string {
    return `${this.base}/v1/clips/${encodeURIComponent(id)}/video`;
  }

  async dets(id: string): Promise<Dets | null> {
    const r = await fetch(`${this.base}/v1/clips/${encodeURIComponent(id)}/dets`);
    if (r.status === 404) return null;
    if (!r.ok) throw new Error(`detections: HTTP ${r.status}`);
    return parseDets(await r.text());
  }

  watchAlerts(onAlert: (a: Alert) => void, onState: (live: boolean) => void): () => void {
    const es = new EventSource(`${this.base}/v1/alerts/stream`);
    es.onopen = () => onState(true);
    es.onerror = () => onState(false); // EventSource reconnects by itself, with Last-Event-ID
    es.addEventListener('alert', (e) => onAlert(JSON.parse((e as MessageEvent).data)));
    return () => es.close();
  }
}

/**
 * A static snapshot: `clips.json`, `clips/<id>.json`, `.mp4`, `.dets.jsonl`, `.report.json`, and
 * `search.json` for the in-browser search (docs/SEARCH.md section 6).
 */
export class SnapshotSource implements ClipSource {
  readonly kind = 'snapshot' as const;
  readonly label: string;
  private index?: Promise<{ rows: SearchRow[]; byId: Map<string, ClipSummary> }>;

  constructor(
    private readonly base: string,
    readonly demo = false,
  ) {
    this.label = demo ? 'demo snapshot' : `snapshot ${base}`;
  }

  private loadIndex() {
    this.index ??= Promise.all([
      getJson<{ rows: SearchRow[] }>(`${this.base}/search.json`),
      getJson<ClipPage>(`${this.base}/clips.json`),
    ]).then(([idx, list]) => ({ rows: idx.rows, byId: new Map(list.clips.map((c) => [c.id, c])) }));
    return this.index;
  }

  async search(q: SearchQuery): Promise<SearchResult> {
    const { rows, byId } = await this.loadIndex();
    const r = search(rows, q);
    return { clips: r.ids.map((id) => byId.get(id)!).filter(Boolean), next: '', facets: r.facets, points: r.points };
  }

  report(id: string): Promise<Report> {
    return getJson(`${this.base}/clips/${encodeURIComponent(id)}.report.json`);
  }

  async list(filter: InboxFilter): Promise<ClipPage> {
    const all = await getJson<ClipPage>(`${this.base}/clips.json`);
    return { clips: all.clips.filter((c) => matchesFilter(c, filter)), next: '' };
  }

  get(id: string): Promise<ClipDetail> {
    return getJson(`${this.base}/clips/${encodeURIComponent(id)}.json`);
  }

  videoUrl(id: string): string {
    return `${this.base}/clips/${encodeURIComponent(id)}.mp4`;
  }

  async dets(id: string): Promise<Dets | null> {
    const r = await fetch(`${this.base}/clips/${encodeURIComponent(id)}.dets.jsonl`);
    if (r.status === 404) return null;
    if (!r.ok) throw new Error(`detections: HTTP ${r.status}`);
    return parseDets(await r.text());
  }

  watchAlerts(): () => void {
    return () => {};
  }
}

const SNAPSHOT_KEY = 'winnow.snapshot';

/** Where the bundled demo snapshot is served from (web/public/demo, built by `make demo-snapshot`). */
export const DEMO_BASE = '/demo';

/**
 * Demo mode (D14, docs/SEARCH.md section 6): with ?demo=1, or when the API's /healthz doesn't answer
 * within 3 s and a bundled snapshot exists, the dashboard reads the demo snapshot.
 */
export async function chooseSource(loc: Location = window.location, timeoutMs = 3000): Promise<ClipSource> {
  const chosen = sourceFromLocation(loc);
  if (chosen.kind === 'snapshot') return chosen;
  const forced = new URLSearchParams(loc.search).get('demo') === '1';
  if (!forced && (await apiHealthy(timeoutMs))) return chosen;
  if (await jsonAt(`${DEMO_BASE}/clips.json`, timeoutMs)) return new SnapshotSource(DEMO_BASE, true);
  return chosen; // no demo bundled: the pages show the API's errors
}

/** The JSON at url, or null. A static host answers unknown paths with the app's HTML, which isn't JSON. */
async function jsonAt(url: string, timeoutMs: number): Promise<unknown> {
  try {
    const r = await fetch(url, { signal: AbortSignal.timeout(timeoutMs), cache: 'no-store' });
    return r.ok ? await r.json() : null;
  } catch {
    return null;
  }
}

async function apiHealthy(timeoutMs: number): Promise<boolean> {
  const h = (await jsonAt('/healthz', timeoutMs)) as { status?: string } | null;
  return h?.status === 'ok';
}

/** `?snapshot=/path` selects a snapshot for this tab; otherwise the API at the same origin. */
export function sourceFromLocation(loc: Location = window.location): ClipSource {
  const param = new URLSearchParams(loc.search).get('snapshot');
  let snap = param;
  try {
    if (param) sessionStorage.setItem(SNAPSHOT_KEY, param);
    else snap = sessionStorage.getItem(SNAPSHOT_KEY);
  } catch {
    // no session storage: the parameter applies to this page load only
  }
  if (snap && /^\/[\w./-]*$/.test(snap) && !snap.includes('..')) return new SnapshotSource(snap.replace(/\/$/, ''));
  return new ApiSource('');
}
