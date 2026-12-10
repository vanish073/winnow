// Rendering helpers for the incident report (docs/SEARCH.md section 3). The server writes the text;
// the page only lays it out, so the words a reader sees and the words copied are the same.

import { Report } from './models';

/** A sentence's facts as "key: value", in a stable order, for the "Show sources" view. */
export function factsList(facts: Record<string, unknown>): string[] {
  return Object.keys(facts)
    .sort()
    .map((k) => `${k.replace(/_/g, ' ')}: ${String(facts[k])}`);
}

/** Where a sentence came from, in words: "clip", "event:0" -> "risk event 1", "track:12" -> "track 12". */
export function sourceLabel(source: string): string {
  const [kind, n] = source.split(':');
  switch (kind) {
    case 'event':
      return `risk event ${Number(n) + 1}`;
    case 'track':
      return `track ${n}`;
    case 'alert':
      return `alert ${n}`;
    case 'verification':
      return 'cloud verifier';
    default:
      return 'clip record';
  }
}

/** The report's closing paragraph (after the list), as the server wrote it. */
export function closingText(r: Report): string {
  const paras = r.markdown.trim().split(/\n\s*\n/);
  const last = paras[paras.length - 1] ?? '';
  return last.startsWith('- ') || last.startsWith('#') ? '' : last.trim();
}
