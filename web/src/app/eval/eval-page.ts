import { ChangeDetectionStrategy, Component, computed, effect, ElementRef, signal, viewChild } from '@angular/core';
import { budgets, envelope, EvalPoint, EvalRun, linear, Located, nearest, pct, stepBand, stepPath, ticks } from '../core/chart';

/** The runs the page can show: web/public/eval-data/<dataset>-<split>.json, written by
 * eval/winnow_eval/web_eval_data.py. The drives are synthetic (eval/SPEC.md section 11) and always called so. */
const DATASETS = [
  { key: 'nexar', label: 'Nexar clips' },
  { key: 'nexar-cont1', label: 'Synthetic drives, 1 event/h' },
  { key: 'nexar-cont4', label: 'Synthetic drives, 4 events/h' },
] as const;
const SPLITS = [
  { key: 'test', label: 'Test split' },
  { key: 'tune', label: 'Tune split' },
] as const;
type DatasetKey = (typeof DATASETS)[number]['key'];
type SplitKey = (typeof SPLITS)[number]['key'];
type RunKey = `${DatasetKey}-${SplitKey}`;
/** The false-alarm budgets scored on the synthetic drives, per 8 h vehicle-day (SPEC section 11). */
const FA_BUDGETS = [1, 3, 5];

/** Fixed order and colour per method, whatever the file holds (colour follows the method). */
const METHODS: { key: string; name: string; colour: string }[] = [
  { key: 'winnow', name: 'Winnow (on the vehicle)', colour: 'var(--series-1)' },
  { key: 'frame_diff', name: 'Frame difference', colour: 'var(--series-2)' },
  { key: 'random', name: 'Random', colour: 'var(--series-base)' },
];
const UPLOAD_ALL = 'Upload everything';

// Plot geometry in viewBox units. The width is the plot's measured CSS width, so one unit is one
// pixel and the chart's text renders at the type scale (docs/BUGS.md #92); W is the width before
// the first measurement, and MIN_W keeps the plot readable in a narrow window.
const W = 720;
const MIN_W = 360;
const H = 360;
const M = { top: 16, right: 150, bottom: 44, left: 52 };

interface Hover {
  method: string;
  point: EvalPoint;
  ci?: { low: number; high: number };
  x: number;
  y: number;
}

/** Headline chart: recall of safety events against the share of bytes uploaded (docs/SEARCH.md section 4). */
@Component({
  selector: 'wn-eval-page',
  changeDetection: ChangeDetectionStrategy.OnPush,
  template: `
    <h1 class="text-4xl font-semibold tracking-tight">Evaluation</h1>
    <p class="mt-2 max-w-3xl text-lg text-muted">
      How many safety events each method catches for a given share of the footage uploaded. The vehicle should catch
      as many as it can while sending little; the frozen protocol is in <code>eval/SPEC.md</code>.
    </p>

    <div class="mt-5 flex flex-wrap items-center gap-3">
      <div role="radiogroup" aria-label="Data" class="flex rounded-full bg-raised p-0.5 text-sm">
        @for (r of datasets; track r.key) {
          <button
            type="button"
            role="radio"
            [attr.aria-checked]="dataset() === r.key"
            (click)="select(r.key, split())"
            class="rounded-full px-3.5 py-1 font-medium text-muted transition-colors duration-[var(--dur-fast)] hover:text-fg aria-checked:bg-surface aria-checked:text-fg aria-checked:shadow-1"
          >
            {{ r.label }}
          </button>
        }
      </div>
      <div role="radiogroup" aria-label="Split" class="flex rounded-full bg-raised p-0.5 text-sm">
        @for (r of splits; track r.key) {
          <button
            type="button"
            role="radio"
            [attr.aria-checked]="split() === r.key"
            (click)="select(dataset(), r.key)"
            class="rounded-full px-3.5 py-1 font-medium text-muted transition-colors duration-[var(--dur-fast)] hover:text-fg aria-checked:bg-surface aria-checked:text-fg aria-checked:shadow-1"
          >
            {{ r.label }}
          </button>
        }
      </div>
      <div role="radiogroup" aria-label="Range of the x axis" class="flex rounded-full bg-raised p-0.5 text-sm">
        <button
          type="button"
          role="radio"
          [attr.aria-checked]="!full()"
          (click)="full.set(false)"
          class="rounded-full px-3.5 py-1 font-medium text-muted transition-colors duration-[var(--dur-fast)] hover:text-fg aria-checked:bg-surface aria-checked:text-fg aria-checked:shadow-1"
        >
          Up to 10% uploaded
        </button>
        <button
          type="button"
          role="radio"
          [attr.aria-checked]="full()"
          (click)="full.set(true)"
          class="rounded-full px-3.5 py-1 font-medium text-muted transition-colors duration-[var(--dur-fast)] hover:text-fg aria-checked:bg-surface aria-checked:text-fg aria-checked:shadow-1"
        >
          Full range
        </button>
      </div>
    </div>

    @if (error()) {
      <div role="alert" class="mt-4 rounded-md bg-danger-subtle px-4 py-3 text-sm text-danger">
        Could not load the results: {{ error() }}
      </div>
    }

    @if (data(); as d) {
      <section class="mt-4 rounded-xl border border-border bg-surface p-4 shadow-1" data-testid="eval-chart" [class.opacity-60]="loading()">
        <h2 class="text-lg font-semibold tracking-tight">Recall of safety events against share of bytes uploaded</h2>
        <p class="mt-0.5 text-sm text-muted" data-testid="eval-label">
          @if (d.meta.synthetic) {
            <strong class="mr-1 rounded-sm bg-warn-subtle px-1.5 py-0.5 text-2xs font-medium text-warn" data-testid="eval-synthetic">Synthetic</strong>
          }
          {{ datasetName(d.meta.dataset) }} · {{ d.meta.split }} split · spec {{ d.meta.spec_version }} · commit
          <code>{{ d.meta.commit }}</code> · {{ d.meta.date }}
          @if (d.meta.videos) {
            · {{ d.meta.videos }} {{ d.meta.synthetic ? 'drives' : 'videos' }}, {{ d.meta.events }} events
          }
          @if (d.meta.partial) {
            · <strong class="text-warn">partial run</strong>
          }
        </p>
        @if (d.meta.synthetic && d.meta.drives; as dr) {
          <p class="mt-1 max-w-3xl text-sm text-muted" data-testid="eval-synthetic-note">
            Not real drives: Nexar {{ d.meta.split }} clips laid end to end, {{ dr.positives_per_drive }} clips with an event
            among the event-free ones in each of {{ dr.count }} drives ({{ dr.drive_hours_total.toFixed(1) }} h in all,
            {{ dr.achieved_events_per_hour.toFixed(2) }} events an hour; {{ dr.positives_left_out }} event clips left out).
            The drives share their event-free clips, so the intervals understate the uncertainty (eval/SPEC.md section 11).
          </p>
        }

        <ul class="mt-3 flex flex-wrap gap-x-5 gap-y-1 text-sm" aria-label="Legend">
          @for (s of series(); track s.key) {
            <li class="flex items-center gap-2">
              <svg aria-hidden="true" width="18" height="10"><line x1="1" y1="5" x2="17" y2="5" [attr.stroke]="s.colour" stroke-width="2" stroke-linecap="round" /></svg>
              {{ s.name }}
            </li>
          }
          @if (full() && uploadAll()) {
            <li class="flex items-center gap-2">
              <svg aria-hidden="true" width="18" height="10"><circle cx="9" cy="5" r="4" fill="var(--text-muted)" /></svg>
              {{ uploadAllName }}
            </li>
          }
          <li class="flex items-center gap-2 text-muted">
            <svg aria-hidden="true" width="18" height="10"><rect x="1" y="1" width="16" height="8" rx="2" fill="var(--series-base)" opacity="0.18" /></svg>
            Random: spread over {{ d.methods['random']?.seeds ?? '' }} seeds
          </li>
          <li class="flex items-center gap-2 text-muted">
            <svg aria-hidden="true" width="18" height="12"><line x1="9" y1="1" x2="9" y2="11" stroke="var(--text-muted)" stroke-width="1.5" /></svg>
            95% interval over {{ d.meta.synthetic ? 'drives' : 'videos' }}
          </li>
        </ul>

        <div class="relative mt-2" #plot>
          <svg
            [attr.viewBox]="'0 0 ' + w() + ' ' + H"
            class="block h-auto w-full select-none"
            role="img"
            [attr.aria-label]="'Line chart. ' + summaryText()"
            (pointermove)="move($event)"
            (pointerleave)="hover.set(null)"
          >
            <!-- grid and axes -->
            @for (t of yTicks(); track t) {
              <line [attr.x1]="M.left" [attr.x2]="w() - M.right" [attr.y1]="sy()(t)" [attr.y2]="sy()(t)" stroke="var(--border)" stroke-width="1" />
              <text [attr.x]="M.left - 8" [attr.y]="sy()(t)" text-anchor="end" dominant-baseline="middle" class="fill-muted text-[12px] tabular">{{ pctTick(t) }}</text>
            }
            @for (t of xTicks(); track t) {
              <line [attr.x1]="sx()(t)" [attr.x2]="sx()(t)" [attr.y1]="H - M.bottom" [attr.y2]="H - M.bottom + 4" stroke="var(--border)" stroke-width="1" />
              <text [attr.x]="sx()(t)" [attr.y]="H - M.bottom + 18" text-anchor="middle" class="fill-muted text-[12px] tabular">{{ pctTick(t) }}</text>
            }
            <text [attr.x]="(M.left + w() - M.right) / 2" [attr.y]="H - 6" text-anchor="middle" class="fill-muted text-[12px]">Share of bytes uploaded</text>
            <text [attr.x]="12" [attr.y]="(M.top + H - M.bottom) / 2" text-anchor="middle" class="fill-muted text-[12px]" [attr.transform]="'rotate(-90 12 ' + (M.top + H - M.bottom) / 2 + ')'">Recall of events</text>

            <!-- random's seed band, then the lines -->
            <path [attr.d]="randomBand()" fill="var(--series-base)" opacity="0.14" />
            @for (s of series(); track s.key) {
              <path [attr.d]="s.path" fill="none" [attr.stroke]="s.colour" stroke-width="2" stroke-linejoin="round" stroke-linecap="round" />
            }

            <!-- intervals at the headline budgets -->
            @for (c of intervals(); track c.key) {
              <line [attr.x1]="c.x" [attr.x2]="c.x" [attr.y1]="c.y1" [attr.y2]="c.y2" stroke="var(--text-muted)" stroke-width="1.5" />
              <line [attr.x1]="c.x - 4" [attr.x2]="c.x + 4" [attr.y1]="c.y1" [attr.y2]="c.y1" stroke="var(--text-muted)" stroke-width="1.5" />
              <line [attr.x1]="c.x - 4" [attr.x2]="c.x + 4" [attr.y1]="c.y2" [attr.y2]="c.y2" stroke="var(--text-muted)" stroke-width="1.5" />
              <circle [attr.cx]="c.x" [attr.cy]="c.y" r="4.5" [attr.fill]="c.colour" stroke="var(--surface)" stroke-width="2" />
            }

            <!-- upload everything: one point, full range only -->
            @if (full() && uploadAll(); as u) {
              <circle [attr.cx]="sx()(u.bytes_fraction)" [attr.cy]="sy()(u.recall)" r="4.5" fill="var(--text-muted)" stroke="var(--surface)" stroke-width="2" />
            }

            <!-- direct labels at the line ends -->
            @for (l of endLabels(); track l.text) {
              <text [attr.x]="l.x + 8" [attr.y]="l.y" dominant-baseline="middle" class="fill-fg text-[13px]">{{ l.text }}</text>
            }

            @if (hover(); as h) {
              <circle [attr.cx]="h.x" [attr.cy]="h.y" r="6" fill="none" stroke="var(--text)" stroke-width="2" />
            }
          </svg>

          @if (hover(); as h) {
            <div
              role="status"
              class="pointer-events-none absolute z-10 min-w-40 rounded-md border border-border bg-surface px-3 py-2 text-sm shadow-2"
              [style.left.%]="(h.x / w()) * 100"
              [style.top.%]="(h.y / H) * 100"
              style="transform: translate(12px, -110%)"
            >
              <div class="text-base font-medium tabular">{{ pct(h.point.recall) }} recall</div>
              <div class="text-muted">{{ h.method }}</div>
              <div class="tabular text-muted">{{ pct(h.point.bytes_fraction, 2) }} of bytes</div>
              @if (h.ci) {
                <div class="tabular text-muted">95% interval {{ pct(h.ci.low) }}–{{ pct(h.ci.high) }}</div>
              }
              @if (h.point.fa_per_vehicle_day !== undefined) {
                <div class="tabular text-muted">{{ h.point.fa_per_vehicle_day.toFixed(1) }} false alarms a day</div>
              }
            </div>
          }
        </div>
        <p class="mt-2 text-2xs text-muted">
          Each curve is the best recall a method reaches at or under each share of bytes: it steps up only at a measured
          operating point, and nothing between points is interpolated (eval/SPEC.md, Recall@B).
        </p>
      </section>

      <section class="mt-5 overflow-x-auto rounded-xl border border-border bg-surface shadow-1">
        <table class="w-full border-collapse text-left text-sm" data-testid="eval-table">
          <caption class="px-4 pb-1 pt-3 text-left font-medium">
            Recall at fixed shares of bytes uploaded, {{ d.meta.split }} split
          </caption>
          <thead class="border-b border-border text-2xs text-muted">
            <tr>
              <th scope="col" class="px-4 py-2.5 font-medium">Method</th>
              @for (b of headlineBudgets(); track b) {
                <th scope="col" class="px-4 py-2.5 text-right font-medium">at {{ pct(b, 0) }}</th>
              }
              <th scope="col" class="px-4 py-2.5 text-right font-medium"><abbr title="Area under the curve up to 10% uploaded, scaled to 0-1" class="no-underline">AUC to 10%</abbr></th>
            </tr>
          </thead>
          <tbody>
            @for (r of tableRows(); track r.name) {
              <tr class="border-b border-border last:border-0">
                <th scope="row" class="px-4 py-2.5 font-medium">{{ r.name }}</th>
                @for (c of r.cells; track $index) {
                  <td class="px-4 py-2.5 text-right tabular">
                    {{ c.value }}
                    @if (c.ci) {
                      <div class="text-2xs text-muted">{{ c.ci }}</div>
                    }
                  </td>
                }
              </tr>
            }
          </tbody>
        </table>
        <p class="border-t border-border px-4 py-2 text-2xs text-muted">
          Intervals: 95% bootstrap over {{ d.meta.synthetic ? 'drives' : 'videos' }}. Random is the mean over seeds. Upload everything sends all bytes, so it
          has no recall at any smaller share.
        </p>
      </section>

      @if (faRows().length) {
        <section class="mt-5 overflow-x-auto rounded-xl border border-border bg-surface shadow-1">
          <table class="w-full border-collapse text-left text-sm" data-testid="eval-fa-table">
            <caption class="px-4 pb-1 pt-3 text-left font-medium">
              Recall at a fixed number of false alarms per vehicle-day, {{ d.meta.split }} split (synthetic)
            </caption>
            <thead class="border-b border-border text-2xs text-muted">
              <tr>
                <th scope="col" class="px-4 py-2.5 font-medium">Method</th>
                @for (f of faBudgets; track f) {
                  <th scope="col" class="px-4 py-2.5 text-right font-medium">at {{ f }} a day</th>
                }
              </tr>
            </thead>
            <tbody>
              @for (r of faRows(); track r.name) {
                <tr class="border-b border-border last:border-0">
                  <th scope="row" class="px-4 py-2.5 font-medium">{{ r.name }}</th>
                  @for (c of r.cells; track $index) {
                    <td class="px-4 py-2.5 text-right tabular">{{ c }}</td>
                  }
                </tr>
              }
            </tbody>
          </table>
          <p class="border-t border-border px-4 py-2 text-2xs text-muted">
            A false alarm is an uploaded clip with no event in it; a vehicle-day is 8 hours of driving. Each cell is the
            best recall a method reaches at or under that many false alarms.
          </p>
        </section>
      }

      <details class="mt-4 rounded-xl border border-border bg-surface shadow-1">
        <summary class="cursor-pointer px-4 py-2.5 text-sm font-medium">Every operating point</summary>
        <table class="w-full border-collapse text-left text-sm">
          <thead class="border-y border-border text-2xs text-muted">
            <tr>
              <th scope="col" class="px-4 py-2 font-medium">Method</th>
              <th scope="col" class="px-4 py-2 text-right font-medium">Bytes uploaded</th>
              <th scope="col" class="px-4 py-2 text-right font-medium">Recall</th>
              @if (d.meta.synthetic) {
                <th scope="col" class="px-4 py-2 text-right font-medium">False alarms a day</th>
              }
            </tr>
          </thead>
          <tbody>
            @for (p of allPoints(); track $index) {
              <tr class="border-b border-border last:border-0">
                <td class="px-4 py-1.5">{{ p.name }}</td>
                <td class="px-4 py-1.5 text-right tabular">{{ pct(p.point.bytes_fraction, 2) }}</td>
                <td class="px-4 py-1.5 text-right tabular">{{ pct(p.point.recall) }}</td>
                @if (d.meta.synthetic) {
                  <td class="px-4 py-1.5 text-right tabular">{{ p.point.fa_per_vehicle_day?.toFixed(1) ?? '' }}</td>
                }
              </tr>
            }
          </tbody>
        </table>
      </details>
    }
  `,
})
export class EvalPage {
  protected readonly datasets = DATASETS;
  protected readonly splits = SPLITS;
  protected readonly faBudgets = FA_BUDGETS;
  /** The plot's width in CSS pixels (and viewBox units). */
  protected readonly w = signal(W);
  private readonly plot = viewChild<ElementRef<HTMLElement>>('plot');
  protected readonly H = H;
  protected readonly M = M;
  protected readonly pct = pct;
  protected readonly uploadAllName = UPLOAD_ALL;

  protected readonly dataset = signal<DatasetKey>('nexar');
  protected readonly split = signal<SplitKey>('test');
  protected readonly full = signal(false);
  protected readonly data = signal<EvalRun | null>(null);
  protected readonly loading = signal(false);
  protected readonly error = signal('');
  protected readonly hover = signal<Hover | null>(null);

  private readonly cache = new Map<RunKey, EvalRun>();

  constructor() {
    void this.select('nexar', 'test');
    // Follow the plot's width (it appears once data has loaded), so the chart is drawn in real pixels.
    effect((onCleanup) => {
      const el = this.plot()?.nativeElement;
      if (!el || typeof ResizeObserver === 'undefined') return;
      // set() without reading w(), so the effect depends on the element only (an equal value is a no-op).
      const measure = () => this.w.set(Math.max(MIN_W, Math.round(el.clientWidth)));
      measure();
      const ro = new ResizeObserver(measure);
      ro.observe(el);
      onCleanup(() => ro.disconnect());
    });
  }

  protected async select(dataset: DatasetKey, split: SplitKey): Promise<void> {
    const key: RunKey = `${dataset}-${split}`;
    this.dataset.set(dataset);
    this.split.set(split);
    this.hover.set(null);
    const hit = this.cache.get(key);
    if (hit) {
      this.data.set(hit);
      return;
    }
    this.loading.set(true);
    this.error.set('');
    try {
      const r = await fetch(`eval-data/${key}.json`);
      if (!r.ok) throw new Error(`HTTP ${r.status}`);
      const d = (await r.json()) as EvalRun;
      this.cache.set(key, d);
      if (`${this.dataset()}-${this.split()}` === key) this.data.set(d);
    } catch (e) {
      this.error.set(e instanceof Error ? e.message : String(e));
    } finally {
      this.loading.set(false);
    }
  }

  protected readonly xMax = computed(() => (this.full() ? 1 : 0.1));

  protected readonly yMax = computed(() => {
    const d = this.data();
    if (!d || this.full()) return 1;
    let m = 0;
    for (const meth of Object.values(d.methods)) {
      for (const p of meth.points) if (p.bytes_fraction <= this.xMax() + 1e-12) m = Math.max(m, p.recall_high ?? p.recall);
      for (const c of Object.values(meth.summary_ci ?? {})) m = Math.max(m, c.high);
    }
    const t = ticks(Math.min(1, Math.max(m, 0.05)), 5);
    return t[t.length - 1];
  });

  protected readonly sx = computed(() => linear(0, this.xMax(), M.left, this.w() - M.right));
  protected readonly sy = computed(() => linear(0, this.yMax(), H - M.bottom, M.top));
  protected readonly xTicks = computed(() => ticks(this.xMax(), 5));
  protected readonly yTicks = computed(() => ticks(this.yMax(), 5));

  protected readonly series = computed(() => {
    const d = this.data();
    if (!d) return [];
    return METHODS.filter((m) => d.methods[m.key]).map((m) => ({
      ...m,
      path: stepPath(d.methods[m.key].points, this.sx(), this.sy(), this.xMax()),
    }));
  });

  protected readonly randomBand = computed(() => {
    const r = this.data()?.methods['random'];
    return r ? stepBand(r.points, this.sx(), this.sy(), this.xMax()) : '';
  });

  protected readonly uploadAll = computed(() => this.data()?.methods['upload_all']?.points[0] ?? null);

  protected readonly headlineBudgets = computed(() => {
    const w = this.data()?.methods['winnow'];
    return w ? budgets(w.summary) : [];
  });

  /** Interval whiskers at each headline budget, for the methods that have them. */
  protected readonly intervals = computed(() => {
    const d = this.data();
    if (!d) return [];
    const out: { key: string; x: number; y: number; y1: number; y2: number; colour: string }[] = [];
    for (const m of METHODS) {
      const ci = d.methods[m.key]?.summary_ci;
      if (!ci) continue;
      for (const b of this.headlineBudgets()) {
        const c = ci[`recall@${b}`];
        if (!c || b > this.xMax()) continue;
        out.push({ key: `${m.key}@${b}`, x: this.sx()(b), y: this.sy()(c.value), y1: this.sy()(c.high), y2: this.sy()(c.low), colour: m.colour });
      }
    }
    return out;
  });

  /** Each series named at its last point in view; labels too close vertically are pushed apart minimally. */
  protected readonly endLabels = computed(() => {
    const d = this.data();
    if (!d) return [];
    const labels: { text: string; x: number; y: number }[] = [];
    for (const m of METHODS) {
      const env = envelope(d.methods[m.key]?.points ?? [], this.xMax());
      const last = env[env.length - 1];
      if (last) labels.push({ text: shortName(m.key), x: this.sx()(last[0]) + 4, y: this.sy()(last[1]) });
    }
    const u = this.uploadAll();
    if (this.full() && u) labels.push({ text: UPLOAD_ALL, x: this.sx()(u.bytes_fraction), y: this.sy()(u.recall) });
    // Labels are never nudged off their line: where two would collide, the later one (in the
    // fixed order above) is left out, and the legend names it.
    const kept: typeof labels = [];
    for (const l of labels) {
      if (!kept.some((k) => Math.abs(k.y - l.y) < 14 && Math.abs(k.x - l.x) < 140)) kept.push(l);
    }
    return kept;
  });

  protected readonly tableRows = computed(() => {
    const d = this.data();
    if (!d) return [];
    const rows = [...METHODS.map((m) => ({ key: m.key, name: m.name })), { key: 'upload_all', name: UPLOAD_ALL }];
    return rows
      .filter((r) => d.methods[r.key])
      .map((r) => {
        const m = d.methods[r.key];
        const cell = (k: string) => {
          const ci = m.summary_ci?.[k];
          return { value: k.startsWith('auc') ? m.summary[k].toFixed(3) : pct(m.summary[k]), ci: ci ? `${fmt(k, ci.low)}–${fmt(k, ci.high)}` : '' };
        };
        return { name: r.name, cells: [...this.headlineBudgets().map((b) => cell(`recall@${b}`)), cell('auc@0.1')] };
      });
  });

  /** Recall at each false-alarm budget: only runs that scored false alarms (the synthetic drives) have it. */
  protected readonly faRows = computed(() => {
    const d = this.data();
    if (!d?.meta.synthetic) return [];
    return METHODS.filter((m) => d.methods[m.key]?.summary[`recall@fa${FA_BUDGETS[0]}`] !== undefined).map((m) => ({
      name: m.name,
      cells: FA_BUDGETS.map((f) => pct(d.methods[m.key].summary[`recall@fa${f}`])),
    }));
  });

  protected readonly allPoints = computed(() => {
    const d = this.data();
    if (!d) return [];
    const rows = [...METHODS.map((m) => ({ key: m.key, name: m.name })), { key: 'upload_all', name: UPLOAD_ALL }];
    return rows.flatMap((r) => (d.methods[r.key]?.points ?? []).map((point) => ({ name: r.name, point })));
  });

  protected readonly summaryText = computed(() =>
    this.tableRows()
      .map((r) => `${r.name}: ${r.cells.at(-2)?.value ?? ''} recall at ${pct(this.headlineBudgets().at(-1) ?? 0, 0)} uploaded`)
      .join('. '),
  );

  protected datasetName(d: string): string {
    if (d === 'nexar') return 'Nexar collision prediction';
    const rate = /^nexar-cont(\d+)$/.exec(d);
    return rate ? `Nexar clips as continuous drives, ${rate[1]} ${rate[1] === '1' ? 'event' : 'events'} an hour targeted` : d;
  }

  protected pctTick(v: number): string {
    return `${Math.round(v * 1000) / 10}%`;
  }

  protected move(ev: PointerEvent): void {
    const svg = ev.currentTarget as SVGSVGElement;
    const r = svg.getBoundingClientRect();
    const px = ((ev.clientX - r.left) / r.width) * this.w();
    const py = ((ev.clientY - r.top) / r.height) * H;
    const d = this.data();
    if (!d) return;
    const cands: Located<Hover>[] = [];
    for (const m of METHODS) {
      const meth = d.methods[m.key];
      if (!meth) continue;
      for (const p of meth.points) {
        if (p.bytes_fraction > this.xMax() + 1e-12) continue;
        const x = this.sx()(p.bytes_fraction);
        const y = this.sy()(p.recall);
        cands.push({ x, y, item: { method: m.name, point: p, x, y } });
      }
      for (const b of this.headlineBudgets()) {
        const c = meth.summary_ci?.[`recall@${b}`];
        if (!c || b > this.xMax()) continue;
        const x = this.sx()(b);
        const y = this.sy()(c.value);
        cands.push({ x, y, item: { method: `${m.name}, at ${pct(b, 0)}`, point: { bytes_fraction: b, recall: c.value }, ci: c, x, y } });
      }
    }
    const u = this.uploadAll();
    if (u && this.full()) {
      const x = this.sx()(u.bytes_fraction);
      const y = this.sy()(u.recall);
      cands.push({ x, y, item: { method: UPLOAD_ALL, point: u, x, y } });
    }
    this.hover.set(nearest(cands, px, py, 24)?.item ?? null);
  }
}

function shortName(key: string): string {
  return key === 'winnow' ? 'Winnow' : key === 'frame_diff' ? 'Frame difference' : 'Random';
}

function fmt(k: string, v: number): string {
  return k.startsWith('auc') ? v.toFixed(3) : pct(v);
}
