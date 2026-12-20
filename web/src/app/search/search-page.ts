import { LiveAnnouncer } from '@angular/cdk/a11y';
import { ChangeDetectionStrategy, Component, computed, effect, inject, signal, untracked } from '@angular/core';
import { toSignal } from '@angular/core/rxjs-interop';
import { ActivatedRoute, Router, RouterLink } from '@angular/router';
import { classTitle, eventLabel, fmtRecorded, fmtScore, fmtWhen, todLabel } from '../core/format';
import { ClipSummary } from '../core/models';
import { Facet, FacetCounts, FACETS, MapPoint, parseQuery, queryParams, SearchQuery, STATUSES, TODS } from '../core/search';
import { CLIP_SOURCE } from '../core/source';
import { MapView } from '../shared/map-view';
import { StatusBadge } from '../shared/status-badge';
import { VerdictGauge } from '../shared/verdict-gauge';
import { ClipThumb } from '../shared/clip-thumb';

const FACET_TITLES: Record<Facet, string> = {
  event: 'Event',
  class: 'Vehicle type',
  tod: 'Time of day',
  status: 'Verdict',
};

const STATUS_LABELS: Record<string, string> = { confirmed: 'Confirmed', rejected: 'Rejected', pending: 'Pending', failed: 'Failed' };

/** Faceted search with a map (docs/SEARCH.md sections 2 and 5). The URL holds the query. */
@Component({
  selector: 'wn-search-page',
  imports: [RouterLink, StatusBadge, MapView, VerdictGauge, ClipThumb],
  changeDetection: ChangeDetectionStrategy.OnPush,
  templateUrl: './search-page.html',
})
export class SearchPage {
  protected readonly source = inject(CLIP_SOURCE);
  private readonly router = inject(Router);
  private readonly route = inject(ActivatedRoute);
  private readonly announcer = inject(LiveAnnouncer);

  private readonly params = toSignal(this.route.queryParamMap, { requireSync: true });
  protected readonly query = computed<SearchQuery | null>(() => {
    try {
      return parseQuery(new URLSearchParams(this.params().keys.map((k) => [k, this.params().get(k) ?? ''])));
    } catch {
      return null;
    }
  });

  protected readonly facets = FACETS;
  protected readonly titles = FACET_TITLES;
  protected readonly clips = signal<ClipSummary[]>([]);
  protected readonly counts = signal<FacetCounts>({ event: {}, class: {}, tod: {}, status: {} });
  protected readonly points = signal<MapPoint[]>([]);
  protected readonly next = signal('');
  protected readonly loading = signal(true);
  protected readonly error = signal<string | null>(null);

  protected readonly fmtWhen = fmtWhen;
  protected readonly fmtRecorded = fmtRecorded;
  protected readonly fmtScore = fmtScore;
  protected readonly eventLabel = eventLabel;

  private run = 0;

  constructor() {
    effect(() => {
      const q = this.query();
      untracked(() => (q ? this.load(q) : this.error.set('This search link is not valid.')));
    });
  }

  private async load(q: SearchQuery): Promise<void> {
    const run = ++this.run;
    this.loading.set(true);
    this.error.set(null);
    try {
      const r = await this.source.search(q);
      if (run !== this.run) return; // a newer search has started
      this.clips.set(r.clips);
      this.counts.set(r.facets);
      this.points.set(r.points);
      this.next.set(r.next);
      this.announcer.announce(`${r.clips.length}${r.next ? ' or more' : ''} clips found`, 'polite');
    } catch (e) {
      if (run === this.run) this.error.set(e instanceof Error ? e.message : String(e));
    } finally {
      if (run === this.run) this.loading.set(false);
    }
  }

  protected async more(): Promise<void> {
    const q = this.query();
    if (!q || !this.next()) return;
    const r = await this.source.search(q, this.next());
    this.clips.update((c) => [...c, ...r.clips]);
    this.next.set(r.next);
  }

  /** The values to list for a facet: those with clips, plus any ticked ones (so they can be unticked). */
  protected values(f: Facet): string[] {
    const q = this.query();
    const fixed: readonly string[] = f === 'tod' ? TODS : f === 'status' ? STATUSES : [];
    const present = Object.keys(this.counts()[f]);
    const ticked = q ? q[f] : [];
    const all = new Set([...present, ...ticked, ...(fixed.length ? fixed.filter((v) => present.includes(v) || ticked.includes(v)) : [])]);
    const order = fixed.length ? (v: string) => fixed.indexOf(v) : null;
    return [...all].sort((a, b) => (order ? order(a) - order(b) : this.label(f, a).localeCompare(this.label(f, b))));
  }

  protected label(f: Facet, v: string): string {
    switch (f) {
      case 'event':
        return eventLabel(v);
      case 'class':
        return classTitle(v);
      case 'tod':
        return todLabel(v);
      default:
        return STATUS_LABELS[v] ?? v;
    }
  }

  protected count(f: Facet, v: string): number {
    return this.counts()[f][v] ?? 0;
  }

  protected ticked(f: Facet, v: string): boolean {
    return this.query()?.[f].includes(v) ?? false;
  }

  protected toggle(f: Facet, v: string): void {
    const q = this.query();
    if (!q) return;
    const vals = q[f].includes(v) ? q[f].filter((x) => x !== v) : [...q[f], v];
    this.navigate({ ...q, [f]: vals });
  }

  protected setArea(b: [number, number, number, number]): void {
    const q = this.query();
    if (q) this.navigate({ ...q, bbox: b });
  }

  protected clearArea(): void {
    const q = this.query();
    if (q) this.navigate({ ...q, bbox: null });
  }

  protected clearAll(): void {
    void this.router.navigate([], { queryParams: {} });
  }

  protected hasFilters(): boolean {
    const p = this.params();
    return p.keys.length > 0;
  }

  protected openClip(id: string): void {
    void this.router.navigate(['/clips', id]);
  }

  private navigate(q: SearchQuery): void {
    void this.router.navigate([], { queryParams: queryParams(q) });
  }

  /** The filters without the area: the map refits when these change. */
  protected readonly fitKey = computed(() => {
    const q = this.query();
    return q ? JSON.stringify({ ...queryParams({ ...q, bbox: null }) }) : '';
  });

  protected events(c: ClipSummary): string {
    return c.event_types.map(eventLabel).join(' · ') || 'No edge events';
  }

  protected place(c: ClipSummary): string {
    return c.lat != null && c.lon != null ? `${c.lat.toFixed(4)}, ${c.lon.toFixed(4)}` : '';
  }
}
