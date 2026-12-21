import { ChangeDetectionStrategy, Component, computed, inject, signal } from '@angular/core';
import { RouterLink } from '@angular/router';
import { EvalRun, pct } from '../core/chart';
import { HomeFigures, homeFigures } from '../core/figures';
import { eventLabel, fmtScore } from '../core/format';
import { ClipSummary } from '../core/models';
import { CLIP_SOURCE } from '../core/source';
import { VerdictGauge } from '../shared/verdict-gauge';

/** The product page (docs/DASHBOARD.md section 7.3): only facts the repository already states. */
@Component({
  selector: 'wn-home',
  imports: [RouterLink, VerdictGauge],
  changeDetection: ChangeDetectionStrategy.OnPush,
  template: `
    <!-- Hero -->
    <section class="sx-recede mx-auto max-w-4xl pt-6 text-center sm:pt-12">
      <p class="text-lg font-semibold text-accent sm:text-xl">Winnow</p>
      <h1 class="mt-3 text-5xl font-semibold leading-[1.05] tracking-[-0.03em] sm:text-7xl">Only the seconds worth sending.</h1>
      <p class="mx-auto mt-6 max-w-2xl text-lg leading-8 text-muted sm:text-[21px] sm:leading-[1.45]">
        Winnow watches dashcam video on the vehicle, keeps the moments that look risky, and uploads them within a
        daily byte budget. A larger model in the cloud checks every clip.
      </p>
      <div class="mt-9 flex flex-wrap items-center justify-center gap-x-8 gap-y-4">
        <a
          routerLink="/inbox"
          data-testid="home-inbox"
          class="rounded-full bg-accent px-6 py-3 text-[17px] font-medium text-on-accent transition-opacity duration-[var(--dur-fast)] hover:opacity-90"
          >Open the inbox</a
        >
        <a routerLink="/eval" data-testid="home-eval" class="text-[17px] text-accent hover:underline">See the evaluation ›</a>
      </div>
    </section>

    <figure class="mx-auto mt-14 max-w-5xl sm:mt-20">
      <div class="sx-grow aspect-video overflow-hidden rounded-[28px] bg-stage shadow-2">
        @if (clip(); as c) {
          <video
            class="size-full object-cover"
            data-testid="home-video"
            [attr.data-clip]="c.id"
            [attr.data-status]="c.status"
            [src]="source.videoUrl(c.id)"
            [autoplay]="!reducedMotion"
            [controls]="reducedMotion"
            [muted]="true"
            loop
            playsinline
            preload="metadata"
            [attr.aria-label]="'A confirmed demo clip: ' + events(c)"
          ></video>
        }
      </div>
      <figcaption class="mx-auto mt-4 max-w-3xl text-center text-2xs leading-5 text-muted" data-testid="home-credit">
        @if (clip(); as c) {
          A clip the cloud verifier confirmed: {{ events(c) }}, scored {{ fmtScore(c.score) }} against a threshold of
          {{ fmtScore(c.threshold) }}.
        }
        Footage © Nexar, used under the
        <a class="text-accent hover:underline" href="https://huggingface.co/datasets/empiricearth/nexar_collision_prediction" rel="noopener" target="_blank"
          >Nexar Open Data License</a
        >; faces and plates were blurred on the vehicle.
      </figcaption>
    </figure>

    <!-- The result -->
    <section class="mt-28 rounded-[28px] bg-surface px-6 py-16 text-center shadow-1 ring-1 ring-border sm:mt-36 sm:px-12 sm:py-20" aria-labelledby="result-h">
      <h2 id="result-h" class="sx-rise text-4xl font-semibold tracking-tight sm:text-5xl">More of the events, for less of the video.</h2>
      @if (figures(); as f) {
        <p class="mx-auto mt-5 max-w-2xl text-lg text-muted">
          The Nexar test split: {{ f.videos.toLocaleString('en') }} real dashcam clips and {{ f.events }} events, scored once,
          under a protocol written before any result.
        </p>
        <dl class="mx-auto mt-14 grid max-w-4xl gap-12 sm:grid-cols-2">
          @for (r of rows(f); track r.share; let i = $index) {
            <div class="sx-rise flex flex-col" [style.--sx-i]="i">
              <dt class="text-lg text-muted">of the events, uploading {{ r.share }} of the bytes</dt>
              <dd class="order-first">
                <span class="block text-7xl font-semibold tracking-[-0.03em] text-accent tabular sm:text-8xl" [attr.data-testid]="'home-recall-' + r.key">{{
                  pct(r.v.winnow)
                }}</span>
              </dd>
              <dd class="mt-3 text-sm text-muted tabular">
                Random windows {{ pct(r.v.random) }} · Frame differencing {{ pct(r.v.frameDiff) }}
              </dd>
            </div>
          }
        </dl>
        <p class="mx-auto mt-14 max-w-2xl text-sm leading-6 text-muted">
          The vehicle alone is a filter, not an alarm: at the 5% point it sends about 50 false clips per 8-hour
          vehicle-day, so the cloud verifier checks every clip.
          <a routerLink="/eval" class="text-accent hover:underline">Read the evaluation ›</a>
        </p>
      } @else {
        <p class="mt-5 text-muted">The result could not be loaded. <a routerLink="/eval" class="text-accent hover:underline">Open the evaluation ›</a></p>
      }
    </section>

    <!-- How it works -->
    <section class="mt-28 sm:mt-36" aria-labelledby="how-h">
      <h2 id="how-h" class="sx-rise text-center text-4xl font-semibold tracking-tight sm:text-5xl">From the road to the review.</h2>
      <div class="mt-14 grid gap-5 lg:grid-cols-3">
        <article style="--sx-i: 0" class="sx-rise flex flex-col rounded-[28px] bg-surface p-8 shadow-1 ring-1 ring-border sm:p-10">
          <p class="text-sm font-semibold text-accent">On the vehicle</p>
          <h3 class="mt-3 text-[28px] font-semibold leading-tight tracking-tight">A 3.3 MB detector that keeps up.</h3>
          <p class="mt-4 text-[17px] leading-7 text-muted">
            An 8-bit detector and a tracker run at 5 frames a second on one laptop core standing in for a vehicle box.
            Risk rules cut short clips, such as closing fast, cut-ins and pedestrians in the path, and faces and plates
            are blurred before anything leaves.
          </p>
          <a routerLink="/inbox" class="mt-auto pt-8 text-[17px] text-accent hover:underline">See the clips ›</a>
        </article>
        <article style="--sx-i: 1" class="sx-rise flex flex-col rounded-[28px] bg-surface p-8 shadow-1 ring-1 ring-border sm:p-10">
          <p class="text-sm font-semibold text-accent">In the cloud</p>
          <h3 class="mt-3 text-[28px] font-semibold leading-tight tracking-tight">A second opinion on every clip.</h3>
          <p class="mt-4 text-[17px] leading-7 text-muted">
            A larger model checks each clip with the same rules and confirms or rejects it against a threshold.
          </p>
          @if (clip(); as c) {
            <div class="mt-8 rounded-2xl bg-raised p-5">
              <div class="flex items-baseline justify-between">
                <span class="text-3xl font-semibold tracking-tight tabular">{{ fmtScore(c.score) }}</span>
                <span class="text-sm text-muted tabular">threshold {{ fmtScore(c.threshold) }}</span>
              </div>
              <wn-verdict-gauge class="mt-3 flex w-full" size="lg" [score]="c.score" [threshold]="c.threshold" [status]="c.status" />
            </div>
            <a [routerLink]="['/clips', c.id]" class="mt-auto pt-8 text-[17px] text-accent hover:underline">Open this clip ›</a>
          }
        </article>
        <article style="--sx-i: 2" class="sx-rise flex flex-col rounded-[28px] bg-surface p-8 shadow-1 ring-1 ring-border sm:p-10">
          <p class="text-sm font-semibold text-accent">Search and review</p>
          <h3 class="mt-3 text-[28px] font-semibold leading-tight tracking-tight">Find the moment, then read why.</h3>
          <p class="mt-4 text-[17px] leading-7 text-muted">
            Filter clips by event, vehicle type, time of day, verdict and place on a map. Every clip opens with its
            boxes drawn frame by frame and an incident report that restates what was recorded.
          </p>
          <a routerLink="/search" class="mt-auto pt-8 text-[17px] text-accent hover:underline">Search clips ›</a>
        </article>
      </div>
    </section>
  `,
})
export class Home {
  protected readonly source = inject(CLIP_SOURCE);
  protected readonly pct = pct;
  protected readonly fmtScore = fmtScore;
  protected readonly reducedMotion = typeof matchMedia === 'function' && matchMedia('(prefers-reduced-motion: reduce)').matches;

  /** The most recent confirmed clip from the data source. */
  protected readonly clip = signal<ClipSummary | null>(null);
  private readonly run = signal<EvalRun | null>(null);
  protected readonly figures = computed(() => {
    const r = this.run();
    return r ? homeFigures(r) : null;
  });

  constructor() {
    void this.source
      .list('confirmed')
      .then((p) => this.clip.set(p.clips[0] ?? null))
      .catch(() => this.clip.set(null));
    void fetch('eval-data/nexar-test.json')
      .then((r) => (r.ok ? r.json() : null))
      .then((d) => this.run.set(d))
      .catch(() => this.run.set(null));
  }

  protected rows(f: HomeFigures) {
    return [
      { key: '5', share: '5%', v: f.at5 },
      { key: '10', share: '10%', v: f.at10 },
    ];
  }

  protected events(c: ClipSummary): string {
    return c.event_types.map(eventLabel).join(', ').toLowerCase() || 'an event';
  }
}
