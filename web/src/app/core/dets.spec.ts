import { describe, expect, it } from 'vitest';
import { parseDets, verifierTracks } from './dets';

const video = '{"type":"video","width":1280,"height":720,"fps":30,"names":["car"]}';

describe('parseDets', () => {
  it('reads the video line, samples, boxes and tracks', () => {
    const d = parseDets(
      [
        video,
        '{"type":"det","t":0,"boxes":[["car",0.9,1,2,3,4]],"tracks":[[7,"car",true,1,2,3,4,10,-5]],"risk":0.3}',
        '{"type":"det","t":0.2,"boxes":[],"tracks":[],"risk":0}',
        '{"type":"det","t":0.4,"boxes":[],"tracks":[],"risk":0}',
        '',
      ].join('\n'),
    );
    expect(d.fps).toBe(30);
    expect(d.samples.length).toBe(3);
    expect(d.samples[0].boxes[0]).toEqual({ cls: 'car', score: 0.9, x0: 1, y0: 2, x1: 3, y1: 4 });
    expect(d.samples[0].tracks[0]).toMatchObject({ id: 7, cls: 'car', confirmed: true, vx: 10, vy: -5 });
    expect(d.interval).toBeCloseTo(0.2, 12);
    expect(d.samples[2].index).toBe(2);
  });

  it('refuses a file without the video line, or out of order', () => {
    expect(() => parseDets('{"type":"det","t":0}')).toThrow();
    expect(() => parseDets('')).toThrow();
    expect(() => parseDets([video, '{"type":"det","t":1}', '{"type":"det","t":0.5}'].join('\n'))).toThrow();
  });
});

describe('verifierTracks', () => {
  it('summarises confirmed tracks by id, with their most frequent class', () => {
    const text = [
      JSON.stringify({ type: 'video', width: 100, height: 50, fps: 30, names: ['car'] }),
      JSON.stringify({ type: 'det', t: 0, tracks: [[3, 'car', true, 0, 0, 1, 1], [9, 'bus', false, 0, 0, 1, 1]] }),
      JSON.stringify({ type: 'det', t: 0.2, tracks: [[3, 'truck', true, 0, 0, 1, 1], [1, 'rider', true, 0, 0, 1, 1]] }),
      JSON.stringify({ type: 'det', t: 0.4, tracks: [[3, 'car', true, 0, 0, 1, 1]] }),
    ].join('\n');
    expect(verifierTracks(parseDets(text))).toEqual([
      { id: 1, cls: 'rider', frames: 1, first: 0.2, last: 0.2 },
      { id: 3, cls: 'car', frames: 3, first: 0, last: 0.4 },
    ]);
  });
});
