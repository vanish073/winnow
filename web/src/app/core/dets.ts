// The verifier's detections for one clip: a `video` line, then one line per sampled frame
// (docs/DASHBOARD.md section 3). Times are presentation times from the start of the clip.

export interface Box {
  cls: string;
  score: number;
  x0: number;
  y0: number;
  x1: number;
  y1: number;
}

export interface TrackBox extends Box {
  id: number;
  confirmed: boolean;
  vx: number;
  vy: number;
}

export interface Sample {
  index: number;
  t: number;
  risk: number;
  boxes: Box[];
  tracks: TrackBox[];
}

export interface Dets {
  width: number;
  height: number;
  fps: number;
  names: string[];
  samples: Sample[];
  /** Typical time between samples (the median gap), 1/detect_fps. */
  interval: number;
}

type RawBox = [string, number, number, number, number, number];
type RawTrack = [number, string, boolean, number, number, number, number, number?, number?];

export function parseDets(text: string): Dets {
  const lines = text.split('\n').filter((l) => l.trim() !== '');
  if (lines.length === 0) throw new Error('empty detections file');
  const head = JSON.parse(lines[0]);
  if (head.type !== 'video' || !(head.fps > 0) || !(head.width > 0) || !(head.height > 0)) {
    throw new Error('detections file must start with the video line');
  }
  const samples: Sample[] = [];
  for (const line of lines.slice(1)) {
    const r = JSON.parse(line);
    if (r.type !== 'det') continue;
    if (typeof r.t !== 'number') throw new Error('det line without t');
    samples.push({
      index: samples.length,
      t: r.t,
      risk: typeof r.risk === 'number' ? r.risk : 0,
      boxes: ((r.boxes ?? []) as RawBox[]).map(([cls, score, x0, y0, x1, y1]) => ({ cls, score, x0, y0, x1, y1 })),
      tracks: ((r.tracks ?? []) as RawTrack[]).map(([id, cls, confirmed, x0, y0, x1, y1, vx, vy]) => ({
        id,
        cls,
        confirmed,
        score: 1,
        x0,
        y0,
        x1,
        y1,
        vx: vx ?? 0,
        vy: vy ?? 0,
      })),
    });
  }
  for (let i = 1; i < samples.length; i++) {
    if (samples[i].t < samples[i - 1].t) throw new Error('det lines out of order');
  }
  return {
    width: head.width,
    height: head.height,
    fps: head.fps,
    names: head.names ?? [],
    samples,
    interval: medianGap(samples) ?? 1 / 5,
  };
}

function medianGap(s: Sample[]): number | null {
  if (s.length < 2) return null;
  const gaps = s.slice(1).map((x, i) => x.t - s[i].t).sort((a, b) => a - b);
  return gaps[Math.floor(gaps.length / 2)];
}

/** One of the verifier's confirmed tracks over the clip: the ids the overlay draws. */
export interface VerifierTrack {
  id: number;
  cls: string;
  /** Sampled frames the track is confirmed in. */
  frames: number;
  first: number;
  last: number;
}

/**
 * The verifier's confirmed tracks, by id. These, not the edge's track summaries, are what the
 * overlay draws: the two trackers number their tracks independently (docs/BUGS.md #74). A track's
 * class is its most frequent one.
 */
export function verifierTracks(d: Dets): VerifierTrack[] {
  const by = new Map<number, { cls: Map<string, number>; frames: number; first: number; last: number }>();
  for (const s of d.samples) {
    for (const t of s.tracks) {
      if (!t.confirmed) continue;
      const a = by.get(t.id) ?? { cls: new Map(), frames: 0, first: s.t, last: s.t };
      a.cls.set(t.cls, (a.cls.get(t.cls) ?? 0) + 1);
      a.frames++;
      a.last = s.t;
      by.set(t.id, a);
    }
  }
  return [...by.entries()]
    .map(([id, a]) => ({
      id,
      cls: [...a.cls.entries()].sort((x, y) => y[1] - x[1] || x[0].localeCompare(y[0]))[0][0],
      frames: a.frames,
      first: a.first,
      last: a.last,
    }))
    .sort((x, y) => x.id - y.id);
}
