// Where the dashboard reads clips from: the ingest API, or a static snapshot with the same shapes
// (the S12 gate's fixture, S13's demo mode). docs/DASHBOARD.md sections 3 and 5.

import { InjectionToken } from '@angular/core';
import { Alert, ClipDetail, ClipPage, InboxFilter, matchesFilter } from './models';
import { Dets, parseDets } from './dets';

export interface ClipSource {
  readonly kind: 'api' | 'snapshot';
  readonly label: string;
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

/** A static snapshot: `clips.json`, `clips/<id>.json`, `clips/<id>.mp4`, `clips/<id>.dets.jsonl`. */
export class SnapshotSource implements ClipSource {
  readonly kind = 'snapshot' as const;
  readonly label: string;

  constructor(private readonly base: string) {
    this.label = `snapshot ${base}`;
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
