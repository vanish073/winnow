import { afterNextRender, ChangeDetectionStrategy, Component, DestroyRef, ElementRef, inject, input, viewChild } from '@angular/core';
import { readHead, THUMB_BYTES } from '../core/thumb';

// At most two thumbnails load at once (docs/DASHBOARD.md section 7.4).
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

/** The clip's first frame, as a row's thumbnail (docs/DASHBOARD.md section 7.4 and its second
 * amendment). Once the row is near the viewport, the first 256 KB of the clip (the same URL the
 * player uses) are read, decoded from memory and drawn onto a canvas; nothing else of the clip is
 * requested. Decorative: the row's link names the clip. */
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
    let holding = false;
    let video: HTMLVideoElement | null = null;
    let blobUrl = '';
    let observer: IntersectionObserver | undefined;
    let timer: ReturnType<typeof setTimeout> | undefined;
    const abort = new AbortController();

    const finish = () => {
      if (done) return;
      done = true;
      observer?.disconnect();
      clearTimeout(timer);
      abort.abort();
      if (video) {
        video.removeAttribute('src');
        video.load();
        video = null;
      }
      if (blobUrl) URL.revokeObjectURL(blobUrl);
      if (holding) release();
    };
    const host = inject<ElementRef<HTMLElement>>(ElementRef).nativeElement;
    inject(DestroyRef).onDestroy(finish);

    const load = async () => {
      await acquire();
      if (done) return release(); // destroyed while waiting
      holding = true;
      timer = setTimeout(finish, 15_000);
      try {
        const head = await readHead(this.src(), THUMB_BYTES, abort.signal);
        if (done) return;
        blobUrl = URL.createObjectURL(new Blob([head as BlobPart], { type: 'video/mp4' }));
        const v = document.createElement('video');
        video = v;
        v.muted = true;
        v.preload = 'auto';
        v.playsInline = true;
        v.addEventListener(
          'loadeddata',
          () => {
            const c = this.canvas().nativeElement;
            c.getContext('2d')?.drawImage(v, 0, 0, c.width, c.height);
            host.setAttribute('data-drawn', '');
            finish();
          },
          { once: true },
        );
        v.addEventListener('error', finish, { once: true });
        v.src = blobUrl;
      } catch {
        finish();
      }
    };

    afterNextRender(() => {
      if (done) return;
      if (typeof IntersectionObserver === 'undefined') return void load();
      observer = new IntersectionObserver(
        (entries) => {
          if (entries.some((e) => e.isIntersecting)) {
            observer?.disconnect();
            void load();
          }
        },
        { rootMargin: '200px 0px' },
      );
      observer.observe(host);
    });
  }
}
