// The clip map (docs/SEARCH.md section 5): MapLibre GL, loaded only when a map is shown, points
// coloured by status with the design tokens, OpenFreeMap tiles. An illustrative position is never
// shown without its label.

import {
  afterNextRender,
  ChangeDetectionStrategy,
  Component,
  DestroyRef,
  effect,
  ElementRef,
  inject,
  input,
  output,
  signal,
  viewChild,
} from '@angular/core';
import type { GeoJSONSource, Map as MlMap } from 'maplibre-gl';
import { MapPoint } from '../core/search';

/** Tile styles; e2e tests route these to a local blank style. */
export const MAP_STYLES = {
  light: 'https://tiles.openfreemap.org/styles/positron',
  dark: 'https://tiles.openfreemap.org/styles/dark',
};

// As the status badges colour them.
const STATUS_TOKEN: Record<string, string> = {
  confirmed: '--danger',
  rejected: '--neutral',
  pending: '--info',
  failed: '--neutral',
};

/** A CSS colour token as rgb(), which every MapLibre version reads (it may not parse oklch). */
function tokenRgb(name: string): string {
  const c = document.createElement('canvas').getContext('2d');
  if (!c) return '#888';
  c.fillStyle = getComputedStyle(document.documentElement).getPropertyValue(name).trim() || '#888';
  c.fillRect(0, 0, 1, 1);
  const [r, g, b] = c.getImageData(0, 0, 1, 1).data;
  return `rgb(${r}, ${g}, ${b})`;
}

/** MapLibre's stylesheet, built as its own file (angular.json, inject: false) and added with the map only. */
function loadMapCss(): void {
  if (document.querySelector('link[data-maplibre]')) return;
  const l = document.createElement('link');
  l.rel = 'stylesheet';
  l.href = 'maplibre.css';
  l.dataset['maplibre'] = '';
  document.head.appendChild(l);
}

function darkNow(): boolean {
  const t = document.documentElement.dataset['theme'];
  return t === 'dark' || (t !== 'light' && matchMedia('(prefers-color-scheme: dark)').matches);
}

@Component({
  selector: 'wn-map-view',
  changeDetection: ChangeDetectionStrategy.OnPush,
  template: `
    <div class="relative h-full min-h-80 overflow-hidden rounded-lg border border-border bg-raised">
      <div
        #host
        style="position: absolute; inset: 0"
        data-testid="map"
        [attr.data-points]="points().length"
        [attr.data-ready]="ready()"
        [attr.data-rendered]="rendered()"
      ></div>
      @if (error()) {
        <p role="alert" class="absolute inset-x-3 top-3 rounded-md bg-danger-subtle px-3 py-2 text-sm text-danger">
          The map could not load: {{ error() }}
        </p>
      }
      @if (anyIllustrative()) {
        <p
          data-testid="illustrative-note"
          class="absolute bottom-8 left-2 max-w-80 rounded-md bg-surface/95 px-2.5 py-1.5 text-2xs text-fg shadow-1"
        >
          <strong class="font-semibold">Illustrative positions.</strong> These clips have no GPS; a demo route was
          assigned to place them.
        </p>
      }
      <button
        type="button"
        class="ctl absolute right-2 top-2 bg-surface shadow-1"
        (click)="searchArea()"
        [disabled]="!ready()"
        data-testid="search-area"
      >
        Search this area
      </button>
    </div>
  `,
})
export class MapView {
  readonly points = input.required<MapPoint[]>();
  readonly selected = input<string | null>(null);
  /** When this changes, the map fits the next points (a new set of filters, not a new area). */
  readonly fitKey = input('');
  /** The visible box, w,s,e,n, when "Search this area" is pressed. */
  readonly area = output<[number, number, number, number]>();
  readonly open = output<string>();

  protected readonly ready = signal(false);
  protected readonly error = signal('');
  /** Ids of the clip points drawn in view when the map last settled (for tests). */
  protected readonly rendered = signal('');
  protected readonly anyIllustrative = () => this.points().some((p) => p.illustrative);

  private readonly host = viewChild.required<ElementRef<HTMLDivElement>>('host');
  private map?: MlMap;
  private fittedFor: string | null = null;

  constructor() {
    const destroyRef = inject(DestroyRef);
    afterNextRender(async () => {
      try {
        loadMapCss();
        // maplibre-gl is a UMD bundle: a dynamic import gives it as the module's default export
        // (docs/BUGS.md #78).
        const mod = await import('maplibre-gl');
        const ml = ((mod as unknown as { default?: typeof mod }).default ?? mod) as typeof mod;
        const map = new ml.Map({
          container: this.host().nativeElement,
          style: darkNow() ? MAP_STYLES.dark : MAP_STYLES.light,
          center: [77.6, 12.97],
          zoom: 10,
          attributionControl: { compact: true },
        });
        map.addControl(new ml.NavigationControl({ showCompass: false }), 'bottom-right');
        this.map = map;
        map.on('style.load', () => {
          this.addLayers();
          this.ready.set(true);
        });
        map.on('error', (e) => {
          // Tile errors are not fatal; a style that never loads is.
          if (!this.ready()) this.error.set(e.error?.message ?? 'map error');
        });
        map.on('click', 'clips', (e) => {
          const id = e.features?.[0]?.properties?.['id'];
          if (typeof id === 'string') this.open.emit(id);
        });
        map.on('idle', () => {
          if (!map.getLayer('clips')) return;
          const ids = map.queryRenderedFeatures({ layers: ['clips'] }).map((f) => String(f.properties?.['id']));
          this.rendered.set([...new Set(ids)].sort().join(' '));
        });
        map.on('mouseenter', 'clips', () => (map.getCanvas().style.cursor = 'pointer'));
        map.on('mouseleave', 'clips', () => (map.getCanvas().style.cursor = ''));
        // Follow the theme: a manual choice or the system's.
        const restyle = () => {
          this.ready.set(false);
          map.setStyle(darkNow() ? MAP_STYLES.dark : MAP_STYLES.light);
        };
        const mo = new MutationObserver(restyle);
        mo.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
        const mq = matchMedia('(prefers-color-scheme: dark)');
        mq.addEventListener('change', restyle);
        destroyRef.onDestroy(() => {
          mo.disconnect();
          mq.removeEventListener('change', restyle);
          map.remove();
        });
      } catch (e) {
        this.error.set(e instanceof Error ? e.message : String(e));
      }
    });
    effect(() => {
      const pts = this.points();
      const sel = this.selected();
      const key = this.fitKey();
      if (this.ready()) this.update(pts, sel, key);
    });
  }

  private geojson(points: MapPoint[], selected: string | null) {
    return {
      type: 'FeatureCollection' as const,
      features: points.map((p) => ({
        type: 'Feature' as const,
        geometry: { type: 'Point' as const, coordinates: [p.lon, p.lat] },
        properties: { id: p.id, status: p.status, selected: p.id === selected },
      })),
    };
  }

  private addLayers(): void {
    const map = this.map!;
    map.addSource('clips', { type: 'geojson', data: this.geojson(this.points(), this.selected()) });
    const colour = ['match', ['get', 'status'], ...Object.entries(STATUS_TOKEN).flatMap(([s, t]) => [s, tokenRgb(t)]), tokenRgb('--neutral')];
    map.addLayer({
      id: 'clips',
      type: 'circle',
      source: 'clips',
      paint: {
        // eslint-disable-next-line @typescript-eslint/no-explicit-any
        'circle-color': colour as any,
        'circle-radius': ['case', ['get', 'selected'], 9, 6],
        'circle-stroke-width': ['case', ['get', 'selected'], 3, 1.5],
        'circle-stroke-color': tokenRgb('--surface'),
      },
    });
  }

  private update(points: MapPoint[], selected: string | null, key: string): void {
    const map = this.map!;
    (map.getSource('clips') as GeoJSONSource | undefined)?.setData(this.geojson(points, selected));
    if (this.fittedFor !== key && points.length) {
      this.fittedFor = key;
      const lons = points.map((p) => p.lon);
      const lats = points.map((p) => p.lat);
      map.fitBounds(
        [
          [Math.min(...lons), Math.min(...lats)],
          [Math.max(...lons), Math.max(...lats)],
        ],
        { padding: 48, maxZoom: 14, duration: 0 },
      );
    }
  }

  protected searchArea(): void {
    const b = this.map?.getBounds();
    if (!b) return;
    // Rounded outwards, so the box never loses a point on its edge; clamped to valid degrees.
    const down = (v: number) => Math.floor(v * 1e5) / 1e5;
    const up = (v: number) => Math.ceil(v * 1e5) / 1e5;
    const clamp = (v: number, lim: number) => Math.max(-lim, Math.min(lim, v));
    this.area.emit([
      clamp(down(b.getWest()), 180),
      clamp(down(b.getSouth()), 90),
      clamp(up(b.getEast()), 180),
      clamp(up(b.getNorth()), 90),
    ]);
  }
}
