// A tab opened before a deploy (docs/DASHBOARD.md section 7.6, bug 103): each page's code is a file
// whose name changes with every build, so after a deploy the old names are gone. When the router
// cannot load a page's code, the app opens that URL with a full page load, which fetches the current
// build; at most once per URL within RELOAD_WINDOW_MS, so a file that is really missing stays an error.

export const RELOAD_KEY = 'wn-reload';
export const RELOAD_WINDOW_MS = 10_000;

/** The wordings browsers use when a dynamically imported module cannot be loaded. */
const CHUNK_ERROR =
  /Failed to fetch dynamically imported module|error loading dynamically imported module|Importing a module script failed|is not a valid JavaScript MIME type|ChunkLoadError|Loading chunk [\w-]+ failed/i;

export function isChunkLoadError(e: unknown): boolean {
  if (!e) return false;
  const text = e instanceof Error ? `${e.name}: ${e.message}` : String(e);
  return CHUNK_ERROR.test(text);
}

/**
 * Opens `url` with a full page load unless the same URL was reloaded this way within the window.
 * Returns whether it reloaded.
 */
export function reloadOnce(
  url: string,
  storage: Pick<Storage, 'getItem' | 'setItem'>,
  assign: (url: string) => void,
  now = Date.now(),
): boolean {
  let last: { url?: string; at?: number } = {};
  try {
    last = JSON.parse(storage.getItem(RELOAD_KEY) ?? '{}');
  } catch {
    last = {};
  }
  if (last.url === url && typeof last.at === 'number' && now - last.at < RELOAD_WINDOW_MS) return false;
  storage.setItem(RELOAD_KEY, JSON.stringify({ url, at: now }));
  assign(url);
  return true;
}
