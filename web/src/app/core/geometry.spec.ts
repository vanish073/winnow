import { describe, expect, it } from 'vitest';
import { contentBox, videoToElement } from './geometry';

describe('contentBox', () => {
  it('is the whole element at the same aspect ratio', () => {
    expect(contentBox(1280, 720, 1280, 720)).toEqual({ x: 0, y: 0, w: 1280, h: 720 });
    expect(contentBox(640, 360, 1280, 720)).toEqual({ x: 0, y: 0, w: 640, h: 360 });
  });

  it('letterboxes a wide video in a tall element', () => {
    expect(contentBox(1280, 1000, 1280, 720)).toEqual({ x: 0, y: 140, w: 1280, h: 720 });
  });

  it('pillarboxes a video in a wide element', () => {
    expect(contentBox(1600, 720, 1280, 720)).toEqual({ x: 160, y: 0, w: 1280, h: 720 });
  });

  it('is empty before the video has a size', () => {
    expect(contentBox(800, 450, 0, 0)).toEqual({ x: 0, y: 0, w: 0, h: 0 });
  });
});

describe('videoToElement', () => {
  it('scales and offsets video pixels', () => {
    const b = contentBox(1600, 720, 1280, 720);
    expect(videoToElement(b, 1280, 720, 0, 0)).toEqual([160, 0]);
    expect(videoToElement(b, 1280, 720, 1280, 720)).toEqual([1440, 720]);
    const half = contentBox(640, 360, 1280, 720);
    expect(videoToElement(half, 1280, 720, 100, 50)).toEqual([50, 25]);
  });
});
