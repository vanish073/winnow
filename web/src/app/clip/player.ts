import {
  ChangeDetectionStrategy,
  Component,
  DestroyRef,
  ElementRef,
  afterNextRender,
  computed,
  model,
  inject,
  input,
  signal,
  viewChild,
} from '@angular/core';
import { Dets, Sample, TrackBox } from '../core/dets';
import { classLabel, fmtClock } from '../core/format';
import { contentBox } from '../core/geometry';
import { RiskEvent } from '../core/models';
import { frameAt, pickSample, stepSeekTime } from '../core/sync';

type DrawSource = 'rvfc' | 'seeked' | 'resize' | 'init';

/** Clip-relative span of a risk event, for the timeline. */
export interface Span {
  start: number;
  end: number;
  label: string;
  peak: number;
}

/**
 * Video with the verifier's boxes drawn over it, in sync frame by frame (docs/DASHBOARD.md section 4).
 * The overlay is redrawn from requestVideoFrameCallback with the presented frame's mediaTime; the
 * canvas carries what it drew (data-frame-index, data-sample-index, data-sample-t) for the S12 gate.
 */
@Component({
  selector: 'wn-player',
  changeDetection: ChangeDetectionStrategy.OnPush,
  templateUrl: './player.html',
  host: { class: 'block' },
})
export class Player {
  readonly src = input.required<string>();
  readonly dets = input<Dets | null>(null);
  readonly spans = input<Span[]>([]);
  readonly triggers = input<number[]>([]);
  readonly selectedTrack = input<number | null>(null);

  private readonly video = viewChild.required<ElementRef<HTMLVideoElement>>('video');
  private readonly canvas = viewChild.required<ElementRef<HTMLCanvasElement>>('overlay');
  private readonly stage = viewChild.required<ElementRef<HTMLDivElement>>('stage');

  protected readonly playing = signal(false);
  protected readonly time = signal(0);
  protected readonly duration = signal(0);
  protected readonly videoSize = signal<[number, number]>([0, 0]);
  protected readonly showBoxes = signal(true);
  /** Show the video at its own pixel size (the page gives the player the full width then). */
  readonly native = model(false);
  protected readonly error = signal<string | null>(null);

  protected readonly fps = computed(() => this.dets()?.fps ?? 30);
  protected readonly frame = computed(() => frameAt(this.time(), this.fps()));
  protected readonly aspect = computed(() => {
    const [w, h] = this.videoSize();
    return w > 0 && h > 0 ? `${w} / ${h}` : '16 / 9';
  });
  protected readonly fmtClock = fmtClock;

  private lastMediaTime = 0;
  /**
   * Frame a step is seeking to. Further steps count from it until a frame callback reports a frame
   * with no seek running: `seeked` can come before that callback, so `seeking` alone leaves a gap.
   */
  private pendingFrame: number | null = null;
  private colours = new Map<string, string>();
  private rvfc = 0;

  constructor() {
    const destroyRef = inject(DestroyRef);
    afterNextRender(() => {
      const v = this.video().nativeElement;
      const ro = new ResizeObserver(() => this.draw(this.lastMediaTime, 'resize'));
      ro.observe(this.stage().nativeElement);
      destroyRef.onDestroy(() => {
        ro.disconnect();
        if (this.rvfc && 'cancelVideoFrameCallback' in v) v.cancelVideoFrameCallback(this.rvfc);
      });
      if (!('requestVideoFrameCallback' in v)) {
        this.error.set('This browser cannot sync overlays to frames (no requestVideoFrameCallback).');
      }
    });
  }

  // ---- video events ----

  protected onMetadata(): void {
    const v = this.video().nativeElement;
    this.duration.set(v.duration);
    this.videoSize.set([v.videoWidth, v.videoHeight]);
    if ('requestVideoFrameCallback' in v && !this.rvfc) {
      const loop = (_now: number, md: VideoFrameCallbackMetadata) => {
        if (!v.seeking) this.pendingFrame = null;
        this.draw(md.mediaTime, 'rvfc');
        this.rvfc = v.requestVideoFrameCallback(loop);
      };
      this.rvfc = v.requestVideoFrameCallback(loop);
    }
    this.draw(0, 'init');
  }

  protected onSeeked(): void {
    // Only without requestVideoFrameCallback, which fires for the frame a seek presents with its real
    // mediaTime: currentTime is the seek target, inside the frame shown, so take that frame's start.
    // With the callback this would race it and could name a frame past the last (bug 65).
    const v = this.video().nativeElement;
    if (!this.rvfc && v.paused) this.draw(Math.floor(v.currentTime * this.fps() + 1e-6) / this.fps(), 'seeked');
  }

  protected onError(): void {
    const e = this.video().nativeElement.error;
    this.error.set(e ? `The video could not be played (code ${e.code}).` : 'The video could not be played.');
  }

  // ---- controls ----

  protected toggle(): void {
    const v = this.video().nativeElement;
    if (v.paused) void v.play();
    else v.pause();
  }

  protected step(d: number): void {
    const v = this.video().nativeElement;
    // Before the metadata there is no duration to clamp to, and the step would land on 0 (bug 69).
    if (v.readyState < HTMLMediaElement.HAVE_METADATA) return;
    v.pause();
    const fps = this.fps();
    // Steps pressed faster than seeks finish count from the frame being sought, not the one shown
    // (bug 69: five quick presses moved one frame).
    const from = this.pendingFrame !== null ? this.pendingFrame / fps : this.lastMediaTime;
    const t = stepSeekTime(from, d, fps, v.duration || this.duration());
    this.pendingFrame = Math.floor(t * fps + 1e-6); // the frame whose span holds t
    v.currentTime = t;
  }

  /** Pause and show the frame at media time t (seconds from the clip's start). */
  seekTo(t: number): void {
    const v = this.video().nativeElement;
    v.pause();
    this.seek(t);
  }

  protected seek(t: number): void {
    const v = this.video().nativeElement;
    this.pendingFrame = null;
    v.currentTime = Math.min(Math.max(0, t), this.duration() || 0);
  }

  protected seekFromBar(e: MouseEvent): void {
    const r = (e.currentTarget as HTMLElement).getBoundingClientRect();
    this.seek(((e.clientX - r.left) / r.width) * this.duration());
  }

  protected onKey(e: KeyboardEvent): void {
    const handled: Record<string, () => void> = {
      ' ': () => this.toggle(),
      k: () => this.toggle(),
      ',': () => this.step(-1),
      '.': () => this.step(1),
      ArrowLeft: () => this.step(-Math.round(this.fps())), // one second, in whole frames
      ArrowRight: () => this.step(Math.round(this.fps())),
      Home: () => this.seek(0),
      End: () => this.seek(this.duration()),
    };
    const f = handled[e.key];
    if (f && !e.altKey && !e.ctrlKey && !e.metaKey) {
      e.preventDefault();
      f();
    }
  }

  protected toggleBoxes(): void {
    this.showBoxes.update((v) => !v);
    this.draw(this.lastMediaTime, 'resize');
  }

  protected toggleNative(): void {
    this.native.update((v) => !v);
  }

  protected pct(t: number): number {
    const d = this.duration();
    return d > 0 ? Math.min(100, Math.max(0, (t / d) * 100)) : 0;
  }

  // ---- drawing ----

  private draw(mediaTime: number, source: DrawSource): void {
    this.lastMediaTime = mediaTime;
    this.time.set(mediaTime);
    const v = this.video().nativeElement;
    const canvas = this.canvas().nativeElement;
    const stage = this.stage().nativeElement;
    const dpr = window.devicePixelRatio || 1;
    const ew = stage.clientWidth;
    const eh = stage.clientHeight;
    if (canvas.width !== Math.round(ew * dpr) || canvas.height !== Math.round(eh * dpr)) {
      canvas.width = Math.round(ew * dpr);
      canvas.height = Math.round(eh * dpr);
    }
    const ctx = canvas.getContext('2d');
    if (!ctx) return;
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, ew, eh);

    const d = this.dets();
    const fps = this.fps();
    const idx = d ? pickSample(d.samples, mediaTime, fps, d.interval) : -1;
    const ds = canvas.dataset;
    ds['mediaTime'] = mediaTime.toFixed(6);
    ds['frameIndex'] = String(frameAt(mediaTime, fps));
    ds['sampleIndex'] = String(idx);
    ds['sampleT'] = idx >= 0 && d ? String(d.samples[idx].t) : '';
    ds['drawSource'] = source;
    // The confirmed tracks this frame draws, "id:class", for the M5 walkthrough.
    ds['tracks'] = d && idx >= 0 && this.showBoxes() ? d.samples[idx].tracks.filter((t) => t.confirmed).map((t) => `${t.id}:${t.cls}`).join(' ') : '';
    if (!d || idx < 0 || !this.showBoxes()) return;

    const vw = v.videoWidth || d.width;
    const vh = v.videoHeight || d.height;
    const box = contentBox(ew, eh, vw, vh);
    const s = box.w / vw;
    const map = (x0: number, y0: number, x1: number, y1: number) => {
      const X0 = Math.round(box.x + x0 * s);
      const Y0 = Math.round(box.y + y0 * s);
      return [X0, Y0, Math.round(box.x + x1 * s) - X0, Math.round(box.y + y1 * s) - Y0] as const;
    };
    this.drawSample(ctx, d.samples[idx], map);
  }

  private drawSample(
    ctx: CanvasRenderingContext2D,
    sample: Sample,
    map: (x0: number, y0: number, x1: number, y1: number) => readonly [number, number, number, number],
  ): void {
    const sel = this.selectedTrack();
    const confirmed = sample.tracks.filter((t) => t.confirmed);
    const halo = this.colour('halo');
    // Detections no confirmed track covers: thin, no label.
    for (const b of sample.boxes) {
      if (confirmed.some((t) => iou(t, b) >= 0.5)) continue;
      const [x, y, w, h] = map(b.x0, b.y0, b.x1, b.y1);
      ctx.globalAlpha = sel == null ? 0.75 : 0.3;
      ctx.lineWidth = 1;
      ctx.strokeStyle = this.colour(b.cls);
      ctx.strokeRect(x + 0.5, y + 0.5, w, h);
    }
    // Confirmed tracks: halo, 2 px stroke in the class colour, label.
    ctx.font = '600 11px ui-sans-serif, system-ui, sans-serif';
    ctx.textBaseline = 'middle';
    for (const t of confirmed) {
      const dim = sel != null && t.id !== sel;
      const [x, y, w, h] = map(t.x0, t.y0, t.x1, t.y1);
      const lw = t.id === sel ? 3 : 2;
      ctx.globalAlpha = dim ? 0.35 : 1;
      ctx.lineWidth = lw + 2;
      ctx.strokeStyle = halo;
      ctx.strokeRect(x, y, w, h);
      ctx.lineWidth = lw;
      ctx.strokeStyle = this.colour(t.cls);
      ctx.strokeRect(x, y, w, h);
      this.label(ctx, t, x, y, halo);
    }
    ctx.globalAlpha = 1;
  }

  private label(ctx: CanvasRenderingContext2D, t: TrackBox, x: number, y: number, halo: string): void {
    const text = `${t.id} ${classLabel(t.cls)}`;
    const w = Math.ceil(ctx.measureText(text).width) + 8;
    const h = 16;
    const ly = y >= h + 2 ? y - h - 2 : y + 3;
    ctx.fillStyle = halo;
    ctx.fillRect(x, ly, w, h);
    ctx.fillStyle = this.colour(t.cls);
    ctx.fillText(text, x + 4, ly + h / 2 + 0.5);
  }

  private colour(cls: string): string {
    let c = this.colours.get(cls);
    if (!c) {
      const css = getComputedStyle(document.documentElement);
      c = css.getPropertyValue(`--cls-${cls}`).trim() || css.getPropertyValue('--accent').trim() || '#fff';
      this.colours.set(cls, c);
    }
    return c;
  }
}

function iou(a: { x0: number; y0: number; x1: number; y1: number }, b: { x0: number; y0: number; x1: number; y1: number }): number {
  const ix = Math.max(0, Math.min(a.x1, b.x1) - Math.max(a.x0, b.x0));
  const iy = Math.max(0, Math.min(a.y1, b.y1) - Math.max(a.y0, b.y0));
  const inter = ix * iy;
  const u = (a.x1 - a.x0) * (a.y1 - a.y0) + (b.x1 - b.x0) * (b.y1 - b.y0) - inter;
  return u > 0 ? inter / u : 0;
}
