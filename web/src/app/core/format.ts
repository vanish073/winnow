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

export function fmtWhen(iso: string, now: Date = new Date()): string {
  const d = new Date(iso);
  if (Number.isNaN(d.getTime())) return '–';
  const sameDay = d.toDateString() === now.toDateString();
  const time = d.toLocaleTimeString(undefined, { hour: '2-digit', minute: '2-digit', second: '2-digit' });
  return sameDay ? time : `${d.toLocaleDateString(undefined, { month: 'short', day: 'numeric' })} ${time}`;
}

const EVENT_LABELS: Record<string, string> = {
  closing_fast: 'Closing fast',
  cut_in: 'Cut-in',
  pedestrian_in_path: 'Pedestrian in path',
};

export function eventLabel(type: string): string {
  return EVENT_LABELS[type] ?? type.replace(/_/g, ' ');
}

export function classLabel(cls: string): string {
  return cls === 'two_wheeler' ? 'two-wheeler' : cls.replace(/_/g, ' ');
}
