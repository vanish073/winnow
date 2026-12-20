// Formatting for times, sizes and scores (tabular, compact, unambiguous).

export function fmtClock(t: number | null | undefined): string {
  if (t == null || !Number.isFinite(t)) return '–';
  const s = Math.max(0, t);
  const m = Math.floor(s / 60);
  const r = s - m * 60;
  return `${m}:${r.toFixed(1).padStart(4, '0')}`;
}

export function fmtBytes(n: number | null | undefined): string {
  if (n == null || !Number.isFinite(n)) return '–';
  if (n < 1024) return `${n} B`;
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KiB`;
  return `${(n / (1024 * 1024)).toFixed(1)} MiB`;
}

export function fmtScore(v: number | null | undefined): string {
  return v == null || !Number.isFinite(v) ? '–' : v.toFixed(2);
}

const MONTHS = ['Jan', 'Feb', 'Mar', 'Apr', 'May', 'Jun', 'Jul', 'Aug', 'Sep', 'Oct', 'Nov', 'Dec'];
const pad2 = (n: number) => String(n).padStart(2, '0');

/** A server time in the browser's time zone, 24-hour: "21:00:55" today, "17 Dec 2026, 21:00:55"
 * otherwise, in the same order as fmtRecorded (docs/DASHBOARD.md section 7). */
export function fmtWhen(iso: string, now: Date = new Date()): string {
  const d = new Date(iso);
  if (Number.isNaN(d.getTime())) return '–';
  const time = `${pad2(d.getHours())}:${pad2(d.getMinutes())}:${pad2(d.getSeconds())}`;
  if (d.toDateString() === now.toDateString()) return time;
  return `${d.getDate()} ${MONTHS[d.getMonth()]} ${d.getFullYear()}, ${time}`;
}

// Every event type the edge raises (edge/src/risk.cpp), as the reports name them.
const EVENT_LABELS: Record<string, string> = {
  closing_fast: 'Closing fast',
  cut_in: 'Cut-in',
  pedestrian_in_path: 'Pedestrian in path',
  animal_on_road: 'Animal on the road',
  wrong_side: 'Wrong side',
  two_wheeler_weave: 'Two-wheeler weaving',
};

const CLASS_TITLES: Record<string, string> = { two_wheeler: 'Two-wheeler', autorickshaw: 'Auto-rickshaw' };

/** A class name as a title, for facet lists ("Two-wheeler"); classLabel is the in-sentence form. */
export function classTitle(c: string): string {
  return CLASS_TITLES[c] ?? c.charAt(0).toUpperCase() + c.slice(1).replace(/_/g, ' ');
}

const TOD_LABELS: Record<string, string> = {
  night: 'Night (21-05)',
  morning: 'Morning (05-12)',
  afternoon: 'Afternoon (12-17)',
  evening: 'Evening (17-21)',
};

export function todLabel(t: string): string {
  return TOD_LABELS[t] ?? t;
}

/** A recorded_at time as the driver saw it: in its own offset, which is written out. */
export function fmtRecorded(iso: string): string {
  const m = /^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2})(?::(\d{2}))?(?:\.\d+)?(Z|[+-]\d{2}:\d{2})$/.exec(iso);
  if (!m) return iso;
  const off = m[7] === 'Z' ? 'UTC' : `UTC${m[7]}`;
  return `${Number(m[3])} ${MONTHS[Number(m[2]) - 1]} ${m[1]}, ${m[4]}:${m[5]} (${off})`;
}

export function eventLabel(type: string): string {
  return EVENT_LABELS[type] ?? type.replace(/_/g, ' ');
}

export function classLabel(cls: string): string {
  return cls === 'two_wheeler' ? 'two-wheeler' : cls.replace(/_/g, ' ');
}
