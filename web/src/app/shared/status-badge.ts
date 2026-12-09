import { ChangeDetectionStrategy, Component, computed, input } from '@angular/core';
import { ClipStatus } from '../core/models';

/** A clip's state as a label with an icon and colour: never colour alone (docs/DASHBOARD.md 1). */
@Component({
  selector: 'wn-status-badge',
  changeDetection: ChangeDetectionStrategy.OnPush,
  host: { class: 'inline-flex items-center gap-1.5 flex-wrap' },
  template: `
    <span
      class="inline-flex items-center gap-1 rounded-sm px-1.5 py-0.5 text-2xs font-semibold uppercase tracking-wide"
      [class]="tone()"
    >
      <svg aria-hidden="true" viewBox="0 0 12 12" class="size-3" fill="currentColor">
        @switch (status()) {
          @case ('confirmed') { <path d="M6 1 11 10H1z" /> }
          @case ('rejected') { <path d="M2 5h8v2H2z" /> }
          @case ('failed') { <path d="M3 2 6 5l3-3 1 1-3 3 3 3-1 1-3-3-3 3-1-1 3-3-3-3z" /> }
          @default { <circle cx="6" cy="6" r="3" /> }
        }
      </svg>
      {{ label() }}
    </span>
    @if (button()) {
      <span class="inline-flex items-center gap-1 rounded-sm bg-warn-subtle px-1.5 py-0.5 text-2xs font-semibold uppercase tracking-wide text-warn">
        <svg aria-hidden="true" viewBox="0 0 12 12" class="size-3" fill="currentColor"><rect x="2" y="2" width="8" height="8" rx="2" /></svg>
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
        return 'bg-danger-subtle text-danger';
      case 'rejected':
        return 'bg-neutral-subtle text-neutral';
      case 'failed':
        return 'bg-neutral-subtle text-neutral';
      default:
        return 'bg-info-subtle text-info';
    }
  });
}
