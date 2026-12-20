import { ChangeDetectionStrategy, Component, computed, input } from '@angular/core';
import { gauge } from '../core/gauge';
import { fmtScore } from '../core/format';
import { ClipStatus } from '../core/models';

/** The verifier's score drawn against the clip's threshold (docs/DASHBOARD.md section 7.1).
 * The bar takes the verdict's colour; the badge next to it carries the verdict in words. */
@Component({
  selector: 'wn-verdict-gauge',
  changeDetection: ChangeDetectionStrategy.OnPush,
  host: { class: 'inline-flex items-center gap-3', role: 'img', '[attr.aria-label]': 'label()' },
  template: `
    @if (g(); as g) {
      <span
        aria-hidden="true"
        class="relative block shrink-0 rounded-full bg-neutral-subtle"
        [class]="size() === 'lg' ? 'h-2 w-full' : 'hidden h-1 w-16 sm:block'"
      >
        <span class="absolute inset-y-0 left-0 rounded-full" [class]="tone()" [style.width.%]="g.fill"></span>
        @if (g.tick != null) {
          <span
            class="absolute w-0.5 -translate-x-1/2 rounded-full bg-fg"
            [class]="size() === 'lg' ? '-inset-y-1.5' : '-inset-y-1'"
            [style.left.%]="g.tick"
            aria-hidden="true"
          ></span>
        }
      </span>
      @if (size() === 'sm') {
        <span class="tabular w-9 text-right" aria-hidden="true">{{ fmtScore(score()) }}</span>
      }
    } @else {
      <span class="tabular text-muted" aria-hidden="true">–</span>
    }
  `,
})
export class VerdictGauge {
  readonly score = input<number | null | undefined>(null);
  readonly threshold = input<number | null | undefined>(null);
  readonly status = input<ClipStatus>('pending');
  readonly size = input<'sm' | 'lg'>('sm');

  protected readonly fmtScore = fmtScore;
  protected readonly g = computed(() => gauge(this.score(), this.threshold()));
  protected readonly label = computed(() =>
    this.score() == null
      ? 'No verifier score'
      : `Verifier score ${fmtScore(this.score())}` + (this.threshold() != null ? ` against threshold ${fmtScore(this.threshold())}` : ''),
  );
  protected readonly tone = computed(() => {
    switch (this.status()) {
      case 'confirmed':
        return 'bg-danger';
      case 'pending':
        return 'bg-info';
      default:
        return 'bg-neutral';
    }
  });
}
