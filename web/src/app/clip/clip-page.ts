import { ChangeDetectionStrategy, Component, computed, effect, inject, input, signal, untracked } from '@angular/core';
import { RouterLink } from '@angular/router';
import { Dets } from '../core/dets';
import { classLabel, eventLabel, fmtBytes, fmtClock, fmtScore, fmtWhen } from '../core/format';
import { ClipDetail } from '../core/models';
import { CLIP_SOURCE, NotFoundError } from '../core/source';
import { StatusBadge } from '../shared/status-badge';
import { Player, Span } from './player';

/** One clip: player with overlays, timeline, verdict, tracks and meta (docs/DASHBOARD.md section 2). */
@Component({
  selector: 'wn-clip-page',
  imports: [RouterLink, StatusBadge, Player],
  changeDetection: ChangeDetectionStrategy.OnPush,
  templateUrl: './clip-page.html',
})
export class ClipPage {
  readonly id = input.required<string>();

  protected readonly source = inject(CLIP_SOURCE);
  protected readonly clip = signal<ClipDetail | null>(null);
  protected readonly dets = signal<Dets | null>(null);
  protected readonly state = signal<'loading' | 'ready' | 'missing' | 'error'>('loading');
  protected readonly error = signal('');
  protected readonly native = signal(new URLSearchParams(location.search).get('size') === 'native');
  protected readonly selected = signal<number | null>(null);

  protected readonly start = computed(() => this.clip()?.media_start ?? 0);
  /** Risk events relative to the clip's first frame. */
  protected readonly spans = computed<Span[]>(() =>
    (this.clip()?.events ?? []).map((e) => ({
      start: e.t_start - this.start(),
      end: e.t_end - this.start(),
      label: `${eventLabel(e.type)}, track ${e.track}`,
      peak: e.peak,
    })),
  );
  protected readonly triggers = computed(() => (this.clip()?.triggers ?? []).map((t) => t - this.start()));
  protected readonly margin = computed(() => {
    const v = this.clip()?.verification;
    return v ? v.score - v.threshold : null;
  });

  protected readonly fmtBytes = fmtBytes;
  protected readonly fmtClock = fmtClock;
  protected readonly fmtScore = fmtScore;
  protected readonly fmtWhen = fmtWhen;
  protected readonly eventLabel = eventLabel;
  protected readonly classLabel = classLabel;

  constructor() {
    effect(() => {
      const id = this.id();
      untracked(() => void this.load(id));
    });
  }

  private async load(id: string): Promise<void> {
    this.state.set('loading');
    this.clip.set(null);
    this.dets.set(null);
    this.selected.set(null);
    try {
      const [c, d] = await Promise.all([this.source.get(id), this.source.dets(id).catch(() => null)]);
      if (id !== this.id()) return;
      this.clip.set(c);
      this.dets.set(d);
      this.state.set('ready');
    } catch (e) {
      if (e instanceof NotFoundError) this.state.set('missing');
      else {
        this.error.set(e instanceof Error ? e.message : String(e));
        this.state.set('error');
      }
    }
  }

  protected select(track: number): void {
    this.selected.update((s) => (s === track ? null : track));
  }

  protected rel(t: number): string {
    return fmtClock(t - this.start());
  }
}
