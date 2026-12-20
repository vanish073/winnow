import { ChangeDetectionStrategy, Component, computed, input } from '@angular/core';
import { ClipStatus } from '../core/models';

/** A clip's state as a coloured glyph and word, no pill (docs/DASHBOARD.md 1 and 7.4): never colour alone. */
@Component({
  selector: 'wn-status-badge',
  changeDetection: ChangeDetectionStrategy.OnPush,
  host: { class: 'inline-flex items-center gap-x-3 gap-y-1 flex-wrap' },
  template: `
    <span
      class="inline-flex items-center gap-1.5 whitespace-nowrap text-sm font-medium"
      [class]="tone()"
    >
      <svg aria-hidden="true" viewBox="0 0 12 12" class="size-2.5" fill="currentColor">
        @switch (status()) {
          @case ('confirmed') { <path d="M6 1 11 10H1z" /> }
          @case ('rejected') { <path d="M2 5h8v2H2z" /> }
          @case ('failed') { <path d="M3 2 6 5l3-3 1 1-3 3 3 3-1 1-3-3-3 3-1-1 3-3-3-3z" /> }
          @default { <path d="M6 1a5 5 0 1 1 0 10A5 5 0 0 1 6 1m0 1.5a3.5 3.5 0 1 0 0 7 3.5 3.5 0 0 0 0-7M5.4 3.5h1.2v2.3l1.6 1-.6 1-2.2-1.4z" /> }
        }
      </svg>
      {{ label() }}
    </span>
    @if (button()) {
      <span class="inline-flex items-center gap-1.5 whitespace-nowrap text-sm font-medium text-warn">
        <svg aria-hidden="true" viewBox="0 0 12 12" class="size-2.5" fill="currentColor"><rect x="2" y="2" width="8" height="8" rx="2" /></svg>
        Driver
      </span>
    }
  `,
})
export class StatusBadge {
  readonly status = input.required<ClipStatus>();
  readonly button = input(false);

  protected readonly label = computed(() => {
    switch (this.status()) {
      case 'confirmed':
        return 'Confirmed';
      case 'rejected':
        return 'Rejected';
      case 'failed':
        return 'Failed';
      default:
        return 'Pending';
    }
  });

  protected readonly tone = computed(() => {
    switch (this.status()) {
      case 'confirmed':
        return 'text-danger';
      case 'rejected':
        return 'text-neutral';
      case 'failed':
        return 'text-neutral';
      default:
        return 'text-info';
    }
  });
}
