// Shapes of the ingest read API (docs/DASHBOARD.md section 3); the static snapshot uses the same.

export type ClipStatus = 'confirmed' | 'rejected' | 'pending' | 'failed';
export type InboxFilter = 'all' | 'confirmed' | 'driver' | 'rejected' | 'pending';
export const INBOX_FILTERS: readonly InboxFilter[] = ['all', 'confirmed', 'driver', 'rejected', 'pending'];

export interface ClipSummary {
  id: string;
  vehicle: string;
  drive: string;
  created_at: string;
  bytes: number;
  media_start: number | null;
  media_end: number | null;
  triggers: number[];
  value: number | null;
  button: boolean;
  config_version: number | null;
  status: ClipStatus;
  score: number | null;
  threshold: number | null;
  has_dets: boolean;
  alerts: string[];
  event_types: string[];
  /** RFC 3339 in the recording's own offset; null when the edge sent none (docs/SEARCH.md 1). */
  recorded_at: string | null;
  lat: number | null;
  lon: number | null;
  /** The position was assigned (a demo route), not measured. Always shown with a label. */
  location_illustrative: boolean;
}

export interface ClipPage {
  clips: ClipSummary[];
  next: string;
}

export interface RiskEvent {
  type: string;
  track: number;
  class: string;
  t_start: number;
  t_end: number;
  peak_t: number;
  peak: number;
}

export interface TrackSummary {
  track: number;
  class: string;
  first_t: number;
  last_t: number;
  frames: number;
  max_risk: number;
}

export interface Verification {
  model_sha256: string;
  detect_fps: number;
  frames: number;
  score: number;
  threshold: number;
  config_version: number;
  verdict: 'confirmed' | 'rejected';
  events: unknown[];
  run_ms: number;
  verified_at: string;
}

export interface ClipDetail extends ClipSummary {
  events: RiskEvent[];
  tracks: TrackSummary[];
  verification: Verification | null;
  alert_list: { id: number; kind: string; created_at: string }[];
}

export interface ReportSentence {
  text: string;
  source: string;
  facts: Record<string, unknown>;
}

/** The incident report (docs/SEARCH.md section 3). */
export interface Report {
  sentences: ReportSentence[];
  markdown: string;
}

export interface Alert {
  id: number;
  clip_id: string;
  kind: 'driver' | 'confirmed';
  vehicle: string;
  created_at: string;
}

export function matchesFilter(c: ClipSummary, f: InboxFilter): boolean {
  switch (f) {
    case 'all':
      return true;
    case 'driver':
      return c.button;
    case 'pending':
      return c.status === 'pending';
    default:
      return c.status === f;
  }
}
