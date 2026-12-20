import { LiveAnnouncer } from '@angular/cdk/a11y';
import {
  ChangeDetectionStrategy,
  Component,
  DestroyRef,
  OnInit,
  computed,
  effect,
  inject,
  input,
  signal,
  untracked,
} from '@angular/core';
import { Router, RouterLink } from '@angular/router';
import { classLabel, eventLabel, fmtBytes, fmtScore, fmtWhen } from '../core/format';
import { Alert, ClipSummary, INBOX_FILTERS, InboxFilter } from '../core/models';
import { emptyQuery } from '../core/search';
import { CLIP_SOURCE } from '../core/source';
import { StatusBadge } from '../shared/status-badge';
import { VerdictGauge } from '../shared/verdict-gauge';
import { ClipThumb } from '../shared/clip-thumb';

const FILTER_LABELS: Record<InboxFilter, string> = {
  all: 'All',
  confirmed: 'Confirmed',
  driver: 'Driver',
  rejected: 'Rejected',
  pending: 'Pending',
};

/** Clips newest first, filtered; new alerts arrive live (docs/DASHBOARD.md section 2). */
@Component({
  selector: 'wn-inbox',
  imports: [RouterLink, StatusBadge, VerdictGauge, ClipThumb],
  changeDetection: ChangeDetectionStrategy.OnPush,
  templateUrl: './inbox.html',
})
export class Inbox implements OnInit {
  /** From the URL (`?filter=`), so a view can be shared. */
  readonly filter = input<string | undefined>();

  protected readonly source = inject(CLIP_SOURCE);
  private readonly router = inject(Router);
  private readonly announcer = inject(LiveAnnouncer);
  private readonly destroyRef = inject(DestroyRef);

  protected readonly filters = INBOX_FILTERS;
  protected readonly labels = FILTER_LABELS;
  protected readonly countKeys = [
    { key: 'all', label: 'Clips', dot: '' },
    { key: 'confirmed', label: 'Confirmed', dot: 'bg-danger' },
    { key: 'rejected', label: 'Rejected', dot: 'bg-neutral' },
    { key: 'pending', label: 'Pending', dot: 'bg-info' },
  ] as const;
  protected readonly clips = signal<ClipSummary[]>([]);
  protected readonly next = signal('');
  protected readonly loading = signal(true);
  protected readonly loadingMore = signal(false);
  protected readonly error = signal<string | null>(null);
  protected readonly live = signal<boolean | null>(null);
  protected readonly fresh = signal<ReadonlySet<string>>(new Set());
  protected readonly isSnapshot = this.source.kind === 'snapshot';
  /** Clips by status over all clips, from the search API's status facet (docs/DASHBOARD.md section 7.1);
   * null until loaded or when the call fails. Independent of the filter and of paging. */
  protected readonly counts = signal<Record<string, number> | null>(null);
  protected readonly total = computed(() => {
    const c = this.counts();
    return c ? Object.values(c).reduce((a, b) => a + b, 0) : null;
  });

  protected readonly active = computed<InboxFilter>(() => {
    const f = this.filter();
    return (INBOX_FILTERS as readonly string[]).includes(f ?? '') ? (f as InboxFilter) : 'all';
  });

  protected readonly fmtBytes = fmtBytes;
  protected readonly fmtScore = fmtScore;
  protected readonly fmtWhen = fmtWhen;
  protected readonly eventLabel = eventLabel;
  protected eventList(c: ClipSummary): string {
    return c.event_types.map(eventLabel).join(' · ');
  }
  protected readonly classLabel = classLabel;

  private loadedFilter: InboxFilter | null = null;

  constructor() {
    // Load the first page whenever the filter (from the URL) changes.
    effect(() => {
      const f = this.active();
      untracked(() => {
        this.loadedFilter = f;
        void this.load(f);
      });
    });
  }

  ngOnInit(): void {
    void this.loadCounts();
    const stop = this.source.watchAlerts(
      (a) => this.onAlert(a),
      (live) => this.live.set(live),
    );
    this.destroyRef.onDestroy(stop);
  }


  private async loadCounts(): Promise<void> {
    try {
      const r = await this.source.search(emptyQuery());
      this.counts.set(r?.facets?.status ?? null);
    } catch {
      this.counts.set(null);
    }
  }

  private async load(f: InboxFilter): Promise<void> {
    this.loading.set(true);
    this.error.set(null);
    try {
      const page = await this.source.list(f);
      if (this.loadedFilter !== f) return; // the filter changed while loading
      this.clips.set(page.clips);
      this.next.set(page.next);
    } catch (e) {
      this.error.set(e instanceof Error ? e.message : String(e));
    } finally {
      this.loading.set(false);
    }
  }

  protected async more(): Promise<void> {
    const f = this.active();
    this.loadingMore.set(true);
    try {
      const page = await this.source.list(f, this.next());
      const seen = new Set(this.clips().map((c) => c.id));
      this.clips.update((cs) => [...cs, ...page.clips.filter((c) => !seen.has(c.id))]);
      this.next.set(page.next);
    } catch (e) {
      this.error.set(e instanceof Error ? e.message : String(e));
    } finally {
      this.loadingMore.set(false);
    }
  }

  /** A new alert: reload the first page, mark the clip as new, and announce it politely. */
  private async onAlert(a: Alert): Promise<void> {
    const f = this.active();
    try {
      const page = await this.source.list(f);
      if (this.loadedFilter !== f) return;
      const known = new Map(this.clips().map((c) => [c.id, c]));
      const merged = [...page.clips, ...this.clips().filter((c) => !page.clips.some((p) => p.id === c.id))];
      merged.sort((x, y) => (x.created_at < y.created_at ? 1 : x.created_at > y.created_at ? -1 : x.id < y.id ? 1 : -1));
      this.clips.set(merged);
      if (!known.has(a.clip_id)) this.fresh.update((s) => new Set([...s, a.clip_id]));
    } catch {
      // the next alert or a reload will catch up
    }
    void this.loadCounts();
    const what = a.kind === 'confirmed' ? 'Confirmed event' : 'Driver report';
    void this.announcer.announce(`${what} from ${a.vehicle}`, 'polite');
  }

  protected setFilter(f: InboxFilter): void {
    void this.router.navigate([], { queryParams: { filter: f === 'all' ? null : f }, queryParamsHandling: 'merge' });
  }

  protected window(c: ClipSummary): string {
    if (c.media_start == null || c.media_end == null) return '';
    return `${(c.media_end - c.media_start).toFixed(0)} s`;
  }
}
