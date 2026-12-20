import { afterNextRender, ChangeDetectionStrategy, Component, DestroyRef, ElementRef, inject, input, viewChild } from '@angular/core';

// At most two thumbnails load at once, and each lets go of its video as soon as the frame is drawn:
// a <video> left in the page keeps a connection open, and over HTTP/1.1 a browser has six per host,
// which the API calls and the alert stream need (docs/DASHBOARD.md section 7.4).
const MAX_LOADING = 2;
let loading = 0;
const waiting: (() => void)[] = [];

function acquire(): Promise<void> {
  if (loading < MAX_LOADING) {
    loading++;
    return Promise.resolve();
  }
  return new Promise((resolve) => waiting.push(resolve));
}

function release(): void {
  const next = waiting.shift();
  if (next) next();
  else loading--;
}

/** A still of the clip's own footage at 1 s, as a row's thumbnail (docs/DASHBOARD.md section 7.4).
 * The same URL the player uses, read by a video element outside the page and drawn onto a canvas.
 * Decorative: the row's link names the clip. */
@Component({
  selector: 'wn-clip-thumb',
  changeDetection: ChangeDetectionStrategy.OnPush,
  host: { class: 'block shrink-0 overflow-hidden rounded-md bg-stage aspect-video', 'aria-hidden': 'true' },
  template: `<canvas #c width="192" height="108" class="block size-full"></canvas>`,
})
export class ClipThumb {
  readonly src = input.required<string>();
  private readonly canvas = viewChild.required<ElementRef<HTMLCanvasElement>>('c');

  constructor() {
    let done = false;
    let video: HTMLVideoElement | null = null;
    let timer: ReturnType<typeof setTimeout> | undefined;
    let holding = false;

    const finish = () => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      if (video) {
        video.removeAttribute('src');
        video.load(); // closes the connection
        video = null;
      }
      if (holding) release();
    };
    const host = inject<ElementRef<HTMLElement>>(ElementRef).nativeElement;
    inject(DestroyRef).onDestroy(finish);

    afterNextRender(async () => {
      await acquire();
      if (done) return release(); // destroyed while waiting
      holding = true;
      const v = document.createElement('video');
      video = v;
      v.muted = true;
      v.preload = 'auto';
      v.playsInline = true;
      v.addEventListener('loadedmetadata', () => (v.currentTime = Math.min(1, (v.duration || 2) / 2)), { once: true });
      v.addEventListener(
        'seeked',
        () => {
          const c = this.canvas().nativeElement;
          c.getContext('2d')?.drawImage(v, 0, 0, c.width, c.height);
          host.setAttribute('data-drawn', '');
          finish();
        },
        { once: true },
      );
      v.addEventListener('error', finish, { once: true });
      timer = setTimeout(finish, 15_000);
      v.src = this.src();
    });
  }
}
