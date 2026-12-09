// Where the picture is inside a <video> with object-fit: contain, and how video pixels map onto it.

export interface Rect {
  x: number;
  y: number;
  w: number;
  h: number;
}

/** The content box of a video of vw x vh drawn into an element of ew x eh (letterbox or pillarbox). */
export function contentBox(ew: number, eh: number, vw: number, vh: number): Rect {
  if (!(ew > 0 && eh > 0 && vw > 0 && vh > 0)) return { x: 0, y: 0, w: 0, h: 0 };
  const s = Math.min(ew / vw, eh / vh);
  const w = vw * s;
  const h = vh * s;
  return { x: (ew - w) / 2, y: (eh - h) / 2, w, h };
}

/** Maps a point in video pixels to the element's CSS pixels. */
export function videoToElement(box: Rect, vw: number, vh: number, x: number, y: number): [number, number] {
  return [box.x + (x * box.w) / vw, box.y + (y * box.h) / vh];
}
